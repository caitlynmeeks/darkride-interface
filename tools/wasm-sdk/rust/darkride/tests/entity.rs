//
//  entity.rs
//  tools/wasm-sdk/rust/darkride/tests
//
//  Created by scripting on 2026-11-14.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Entity scripts against the stand-in engine (darkride::testing): one value per entity, the handlers with their
//  arguments as Rust types, the script's own methods, the rule for callers on another computer, and calls that
//  come back into the module while one of its methods runs.
//

use darkride::testing;
use darkride::{print, Collision, EntityScript, PointerEvent, Value, Vec3};

const DOOR: &str = "{door}";
const GATE: &str = "{gate}";

struct Counter {
    clicks: i64,
}

impl EntityScript for Counter {
    const METHODS: &'static [&'static str] = &["count", "add", "poke"];
    const REMOTELY_CALLABLE: &'static [&'static str] = &["count", "clickDownOnEntity"];

    fn new(entity: &str) -> Counter {
        print!("new {entity}");
        Counter { clicks: 0 }
    }

    fn preload(&mut self, entity: &str) {
        print!("preload {entity}");
    }

    fn unload(&mut self, entity: &str) {
        print!("unload {entity} after {}", self.clicks);
    }

    fn click_down_on_entity(&mut self, entity: &str, event: &PointerEvent) {
        self.clicks += 1;
        print!("click {entity} {} at {:.1}", event.button, event.pos_3d.y);
    }

    fn enter_entity(&mut self, entity: &str) {
        print!("enter {entity}");
    }

    fn collision_with_entity(&mut self, entity: &str, other: &str, collision: &Collision) {
        print!("{entity} hit {other} kind {}", collision.kind);
    }

    fn call(&mut self, entity: &str, method: &str, params: &[String], remote_caller: Option<&str>) -> Value {
        match method {
            "count" => self.clicks.into(),
            "add" => {
                self.clicks += params.iter().filter_map(|text| text.parse::<i64>().ok()).sum::<i64>();
                print!("add by {}", remote_caller.unwrap_or("a local script"));
                Value::Undefined
            }
            // calls back into the module, as a host call can: its own entity (dropped) and another (answered)
            "poke" => {
                let own = testing::call_entity_method::<Counter>(entity, "count", &[], None);
                let other = testing::call_entity_method::<Counter>(&params[0], "count", &[], None);
                Value::Array(vec![own, other])
            }
            _ => Value::Undefined,
        }
    }
}

fn press(button: &str) -> Value {
    Value::map([("type", "Press".into()), ("button", button.into()), ("pos3D", Vec3::new(0.0, 1.5, 0.0).into())])
}

fn nothing_left() {
    assert_eq!(testing::buffers_outstanding(), 0, "the script left a buffer of the host's untaken");
}

#[test]
fn each_entity_has_its_own_value() {
    testing::load_entity::<Counter>(DOOR, "file:///counter.wasm").unwrap();
    testing::load_entity::<Counter>(GATE, "file:///counter.wasm").unwrap();
    assert_eq!(testing::printed(), ["new {door}", "preload {door}", "new {gate}", "preload {gate}"]);

    testing::call_entity::<Counter>(DOOR, "clickDownOnEntity", &[press("Primary")], None);
    testing::call_entity::<Counter>(DOOR, "clickDownOnEntity", &[press("Secondary")], None);
    testing::call_entity::<Counter>(GATE, "clickDownOnEntity", &[press("Primary")], None);
    assert_eq!(testing::printed()[4..], ["click {door} Primary at 1.5", "click {door} Secondary at 1.5", "click {gate} Primary at 1.5"]);
    assert_eq!(testing::call_entity_method::<Counter>(DOOR, "count", &[], None), Value::Int(2));
    assert_eq!(testing::call_entity_method::<Counter>(GATE, "count", &[], None), Value::Int(1));

    testing::unload_entity::<Counter>(DOOR);
    assert_eq!(testing::printed().last().unwrap(), "unload {door} after 2");
    assert_eq!(testing::call_entity_method::<Counter>(DOOR, "count", &[], None), Value::Undefined, "unloaded: no answer");
    assert_eq!(testing::call_entity_method::<Counter>(GATE, "count", &[], None), Value::Int(1), "the other entity goes on");
    nothing_left();
}

#[test]
fn a_second_load_keeps_the_value() {
    testing::load_entity::<Counter>(DOOR, "file:///counter.wasm").unwrap();
    testing::call_entity::<Counter>(DOOR, "clickDownOnEntity", &[press("Primary")], None);
    testing::load_entity::<Counter>(DOOR, "file:///counter.wasm").unwrap();
    assert_eq!(testing::call_entity_method::<Counter>(DOOR, "count", &[], None), Value::Int(1));
    nothing_left();
}

#[test]
fn a_load_without_an_entity_is_an_error() {
    let error = testing::load_entity::<Counter>("", "file:///counter.wasm").unwrap_err();
    assert_eq!(error.kind, "Error");
    assert!(testing::printed().is_empty(), "no value was made");
    nothing_left();
}

#[test]
fn handlers_get_their_arguments_as_rust_types() {
    testing::load_entity::<Counter>(DOOR, "file:///counter.wasm").unwrap();
    testing::call_entity::<Counter>(DOOR, "enterEntity", &[Value::Array(Vec::new())], None);
    let collision = Value::map([("type", 2.into()), ("idA", DOOR.into()), ("idB", GATE.into())]);
    testing::call_entity::<Counter>(DOOR, "collisionWithEntity", &[GATE.into(), collision], None);
    assert_eq!(testing::printed()[2..], ["enter {door}", "{door} hit {gate} kind 2"]);
    // a handler the script did not write, and a name it does not know, do nothing
    testing::call_entity::<Counter>(DOOR, "hoverOverEntity", &[press("None")], None);
    assert_eq!(testing::call_entity_method::<Counter>(DOOR, "noSuchMethod", &["1"], None), Value::Undefined);
    assert_eq!(testing::printed().len(), 4);
    nothing_left();
}

#[test]
fn has_knows_handlers_and_own_methods() {
    assert!(!testing::entity_has::<Counter>(DOOR, "preload"), "not loaded yet");
    testing::load_entity::<Counter>(DOOR, "file:///counter.wasm").unwrap();
    assert!(testing::entity_has::<Counter>(DOOR, "preload"));
    assert!(testing::entity_has::<Counter>(DOOR, "clickDownOnEntity"));
    assert!(testing::entity_has::<Counter>(DOOR, "add"));
    assert!(!testing::entity_has::<Counter>(DOOR, "noSuchMethod"));
    assert!(!testing::entity_has::<Counter>(GATE, "add"));
    nothing_left();
}

#[test]
fn another_computer_reaches_only_what_is_listed() {
    testing::load_entity::<Counter>(DOOR, "file:///counter.wasm").unwrap();
    // local: any own method
    testing::call_entity_method::<Counter>(DOOR, "add", &["3", "4"], None);
    assert_eq!(testing::printed().last().unwrap(), "add by a local script");
    // remote: "add" is not listed, "count" and the click handler are
    assert_eq!(testing::call_entity_method::<Counter>(DOOR, "add", &["100"], Some("{visitor}")), Value::Undefined);
    assert_eq!(testing::printed().last().unwrap(), "Method [ add ] not remotely callable.");
    testing::call_entity::<Counter>(DOOR, "unload", &[], Some("{visitor}"));
    assert_eq!(testing::printed().last().unwrap(), "Method [ unload ] not remotely callable.");
    assert_eq!(testing::call_entity_method::<Counter>(DOOR, "count", &[], Some("{visitor}")), Value::Int(7));
    testing::call_entity::<Counter>(DOOR, "clickDownOnEntity", &[press("Primary")], Some("{visitor}"));
    assert_eq!(testing::call_entity_method::<Counter>(DOOR, "count", &[], None), Value::Int(8));
    nothing_left();
}

#[test]
fn a_call_that_comes_back_into_the_module() {
    testing::load_entity::<Counter>(DOOR, "file:///counter.wasm").unwrap();
    testing::load_entity::<Counter>(GATE, "file:///counter.wasm").unwrap();
    testing::call_entity::<Counter>(GATE, "clickDownOnEntity", &[press("Primary")], None);
    // while the door's method runs, a call for the door itself is not delivered; one for the gate is
    let answer = testing::call_entity_method::<Counter>(DOOR, "poke", &[GATE], None);
    assert_eq!(answer, Value::Array(vec![Value::Undefined, Value::Int(1)]));
    // and the door's value is back in place afterwards
    assert_eq!(testing::call_entity_method::<Counter>(DOOR, "count", &[], None), Value::Int(0));
    nothing_left();
}

struct Careless;

impl EntityScript for Careless {
    const REMOTELY_CALLABLE: &'static [&'static str] = &["preload", "unload", "enterEntity"];

    fn new(_entity: &str) -> Careless {
        Careless
    }

    fn preload(&mut self, _entity: &str) {
        print!("preload");
    }

    fn unload(&mut self, _entity: &str) {
        print!("unload");
    }

    fn enter_entity(&mut self, _entity: &str) {
        print!("enter");
    }
}

#[test]
fn preload_and_unload_are_never_another_computers() {
    testing::load_entity::<Careless>(DOOR, "file:///careless.wasm").unwrap();
    testing::call_entity::<Careless>(DOOR, "preload", &[], Some("{visitor}"));
    testing::call_entity::<Careless>(DOOR, "unload", &[], Some("{visitor}"));
    testing::call_entity::<Careless>(DOOR, "enterEntity", &[], Some("{visitor}"));
    assert_eq!(
        testing::printed(),
        ["preload", "Method [ preload ] not remotely callable.", "Method [ unload ] not remotely callable.", "enter"]
    );
    nothing_left();
}

struct Leaver;

impl EntityScript for Leaver {
    const METHODS: &'static [&'static str] = &["leave"];

    fn new(_entity: &str) -> Leaver {
        Leaver
    }

    fn unload(&mut self, entity: &str) {
        print!("unload {entity}");
    }

    // unloaded while its own method runs (the method deleted its entity): the value lives until the method
    // returns, and unload is called then
    fn call(&mut self, entity: &str, _method: &str, _params: &[String], _remote_caller: Option<&str>) -> Value {
        testing::unload_entity::<Leaver>(entity);
        print!("still here");
        "left".into()
    }
}

impl Drop for Leaver {
    fn drop(&mut self) {
        print!("dropped");
    }
}

#[test]
fn unloaded_while_its_method_runs() {
    testing::load_entity::<Leaver>(DOOR, "file:///leaver.wasm").unwrap();
    assert_eq!(testing::call_entity_method::<Leaver>(DOOR, "leave", &[], None), Value::from("left"));
    assert_eq!(testing::printed(), ["still here", "unload {door}", "dropped"]);
    assert!(!testing::entity_has::<Leaver>(DOOR, "leave"));
    nothing_left();
}
