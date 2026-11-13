//
//  script.rs
//  tools/wasm-sdk/rust/darkride/tests
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The script's side of the host interface, run against the stand-in engine (darkride::testing): no client.
//  Every test ends with no buffer of the host's left in the script's memory.
//

use std::cell::{Cell, RefCell};
use std::rc::Rc;

use darkride::testing::{self, Call};
use darkride::{global, Connection, Error, Object, Value, Vec3};

fn nothing_left() {
    assert_eq!(testing::buffers_outstanding(), 0, "the script left a buffer of the host's untaken");
}

#[test]
fn globals_are_found_by_name() {
    let script = testing::add_global("Script");
    let avatar = testing::add_global("MyAvatar");
    assert_eq!(global("Script"), Some(script));
    assert_eq!(global("MyAvatar"), Some(avatar));
    assert_eq!(global("Entities"), None);
    nothing_left();
}

#[test]
fn a_call_carries_its_arguments_and_its_result() {
    let entities = testing::add_global("Entities");
    testing::on_call(|call: &Call| {
        assert_eq!(call.method, "addEntity");
        Ok(Value::Text("{1234}".into()))
    });
    let properties = Value::map([
        ("type", "Box".into()),
        ("position", Vec3::new(1.0, 2.5, -3.0).into()),
        ("lifetime", 120.into()),
        ("visible", true.into()),
        ("tags", Value::Array(vec!["a".into(), Value::Null])),
    ]);
    let id = entities.call("addEntity", &[properties.clone()]).unwrap();
    assert_eq!(id.text(), "{1234}");
    let calls = testing::calls();
    assert_eq!(calls.len(), 1);
    assert_eq!(calls[0].object, entities);
    assert_eq!(calls[0].args, vec![properties]);
    assert_eq!(Vec3::from_value(calls[0].args[0].get("position").unwrap()), Some(Vec3::new(1.0, 2.5, -3.0)));
    nothing_left();
}

#[test]
fn a_call_without_a_result_gives_undefined() {
    let script = testing::add_global("Script");
    assert_eq!(script.call("stop", &[]), Ok(Value::Undefined));
    nothing_left();
}

#[test]
fn a_refused_call_is_an_error_with_its_type_and_message() {
    let entities = testing::add_global("Entities");
    testing::on_call(|_| Err(Error::new("TypeError", "not here")));
    let error = entities.call("addEntity", &[]).unwrap_err();
    assert_eq!(error, Error::new("TypeError", "not here"));
    assert_eq!(error.to_string(), "TypeError: not here");
    nothing_left();
}

#[test]
fn a_call_can_answer_with_an_object() {
    let sounds = testing::add_global("SoundCache");
    let sound = testing::add_object();
    testing::on_call(move |_| Ok(sound.into()));
    let got = sounds.call("getSound", &["a.wav".into()]).unwrap().object();
    assert_eq!(got, Some(sound));
    got.unwrap().release();
    assert_eq!(testing::released(), [sound]);
    nothing_left();
}

#[test]
fn properties_are_read_and_written() {
    let avatar = testing::add_global("MyAvatar");
    testing::set_property(avatar, "position", Vec3::new(1.0, 2.0, 3.0));
    testing::set_property(avatar, "scale", 1.5);
    testing::set_property(avatar, "displayName", "Tester");
    testing::set_property(avatar, "hasAudio", true);
    assert_eq!(avatar.vec3("position"), Vec3::new(1.0, 2.0, 3.0));
    assert_eq!(avatar.number("scale"), 1.5);
    assert_eq!(avatar.text("displayName"), "Tester");
    assert!(avatar.flag("hasAudio"));
    assert_eq!(avatar.get("unknown"), Ok(Value::Undefined));
    assert_eq!(avatar.vec3("unknown"), Vec3::ZERO);

    avatar.set("position", Vec3::new(4.0, 5.0, 6.0)).unwrap();
    assert_eq!(Vec3::from_value(&testing::property(avatar, "position")), Some(Vec3::new(4.0, 5.0, 6.0)));
    nothing_left();
}

#[test]
fn a_refused_write_is_an_error_and_put_logs_it_with_the_scripts_line() {
    let avatar = testing::add_global("MyAvatar");
    testing::refuse_set(avatar, "sessionUUID", Error::new("Error", "read only"));
    assert_eq!(avatar.set("sessionUUID", "x"), Err(Error::new("Error", "read only")));

    let line = line!() + 1;
    avatar.put("sessionUUID", "x");
    assert_eq!(testing::warnings(), [format!("{}:{line}: sessionUUID =: Error: read only", file!())]);
    nothing_left();
}

#[test]
fn run_logs_a_failed_call_with_the_scripts_line() {
    let entities = testing::add_global("Entities");
    testing::on_call(|call: &Call| if call.method == "editEntity" { Err(Error::new("Error", "locked")) } else { Ok(7.into()) });
    assert_eq!(entities.run("count", &[]), Value::Int(7));
    assert!(testing::warnings().is_empty());

    let line = line!() + 1;
    assert_eq!(entities.run("editEntity", &[]), Value::Undefined);
    assert_eq!(testing::warnings(), [format!("{}:{line}: editEntity: Error: locked", file!())]);
    nothing_left();
}

#[test]
fn a_signal_reaches_its_handler_until_disconnected() {
    let script = testing::add_global("Script");
    testing::add_signal(script, "update");
    assert!(script.connect("nothing", |_| {}).is_none());

    let total = Rc::new(Cell::new(0.0));
    let sum = total.clone();
    let connection = script.connect("update", move |args| sum.set(sum.get() + args[0].number())).unwrap();
    assert_eq!(testing::connections(script, "update"), 1);

    assert_eq!(testing::emit(script, "update", &[Value::Float(0.25)]), 1);
    assert_eq!(testing::emit(script, "update", &[Value::Float(0.5)]), 1);
    assert_eq!(total.get(), 0.75);

    connection.disconnect();
    assert_eq!(testing::connections(script, "update"), 0);
    assert_eq!(testing::emit(script, "update", &[Value::Float(1.0)]), 0);
    assert_eq!(total.get(), 0.75);
    nothing_left();
}

#[test]
fn a_handler_may_disconnect_itself_and_is_dropped_then() {
    let script = testing::add_global("Script");
    testing::add_signal(script, "update");

    struct Witness(Rc<Cell<bool>>);
    impl Drop for Witness {
        fn drop(&mut self) {
            self.0.set(true);
        }
    }
    let dropped = Rc::new(Cell::new(false));
    let witness = Witness(dropped.clone());

    let fired = Rc::new(Cell::new(0));
    let count = fired.clone();
    let connection: Rc<RefCell<Option<Connection>>> = Default::default();
    let mine = connection.clone();
    *connection.borrow_mut() = script.connect("update", move |_| {
        let _held = &witness;
        count.set(count.get() + 1);
        if let Some(connection) = mine.borrow_mut().take() {
            connection.disconnect();
        }
    });

    testing::emit(script, "update", &[Value::Float(0.1)]);
    assert_eq!(fired.get(), 1);
    assert!(dropped.get(), "a handler that disconnected itself is dropped when it returns");
    testing::emit(script, "update", &[Value::Float(0.1)]);
    assert_eq!(fired.get(), 1);
    assert_eq!(testing::connections(script, "update"), 0);
    nothing_left();
}

#[test]
fn a_handler_may_connect_and_call_while_it_runs() {
    let script = testing::add_global("Script");
    let avatar = testing::add_global("MyAvatar");
    testing::add_signal(script, "update");
    testing::add_signal(script, "scriptEnding");

    let ending = Rc::new(Cell::new(false));
    let seen = ending.clone();
    script.connect("update", move |_| {
        let seen = seen.clone();
        script.connect("scriptEnding", move |_| seen.set(true));
        avatar.run("goToLocation", &[Vec3::UP.into()]);
    });

    testing::emit(script, "update", &[Value::Float(0.1)]);
    assert_eq!(testing::calls_of("goToLocation").len(), 1);
    testing::emit(script, "scriptEnding", &[]);
    assert!(ending.get());
    nothing_left();
}

#[test]
fn the_host_may_fire_a_signal_while_the_script_is_in_a_call() {
    // Entities.deleteEntity fires deletingEntity before it returns: the script is entered while it waits
    let entities = testing::add_global("Entities");
    testing::add_signal(entities, "deletingEntity");
    testing::on_call(move |call: &Call| {
        if call.method == "deleteEntity" {
            testing::emit(call.object, "deletingEntity", &[call.args[0].clone()]);
        }
        Ok(Value::Bool(true))
    });

    let deleted: Rc<RefCell<Vec<String>>> = Default::default();
    let list = deleted.clone();
    entities.connect("deletingEntity", move |args| list.borrow_mut().push(args[0].text().to_string()));

    assert_eq!(entities.call("deleteEntity", &["{abc}".into()]), Ok(Value::Bool(true)));
    assert_eq!(*deleted.borrow(), ["{abc}"]);
    nothing_left();
}

#[test]
fn a_timeout_runs_once() {
    let script = testing::add_global("Script");
    let fired = Rc::new(Cell::new(0));
    let count = fired.clone();
    testing::on_call(|_| Ok(Value::Int(41)));
    let timer = darkride::set_timeout(250, move || count.set(count.get() + 1)).unwrap();
    assert_eq!(timer, Value::Int(41));

    let call = &testing::calls_of("setTimeout")[0];
    assert_eq!(call.object, script);
    assert_eq!(call.args[1], Value::Int(250));
    let function = call.args[0].clone();
    assert!(matches!(function, Value::Callback(_)));

    testing::notify(&function, &[]);
    testing::notify(&function, &[]); // the engine never does; the script must not run it twice
    assert_eq!(fired.get(), 1);

    darkride::clear_timeout(&timer).unwrap();
    assert_eq!(testing::calls_of("clearTimeout")[0].args, [Value::Int(41)]);
    nothing_left();
}

#[test]
fn a_callback_runs_many_times_until_forgotten_even_by_itself() {
    let fired = Rc::new(Cell::new(0));
    let count = fired.clone();
    let function = darkride::callback(move |args| count.set(count.get() + args[0].number() as i32));
    testing::notify(&function, &[2.into()]);
    testing::notify(&function, &[3.into()]);
    assert_eq!(fired.get(), 5);
    darkride::forget_callback(&function);
    testing::notify(&function, &[100.into()]);
    assert_eq!(fired.get(), 5);

    let runs = Rc::new(Cell::new(0));
    let count = runs.clone();
    let own: Rc<RefCell<Value>> = Rc::new(RefCell::new(Value::Undefined));
    let mine = own.clone();
    let function = darkride::callback(move |_| {
        count.set(count.get() + 1);
        darkride::forget_callback(&mine.borrow());
    });
    *own.borrow_mut() = function.clone();
    testing::notify(&function, &[]);
    testing::notify(&function, &[]);
    assert_eq!(runs.get(), 1);
    nothing_left();
}

#[test]
fn the_host_reads_a_callbacks_result() {
    let longer_first = darkride::callback_returning(|args| Value::Bool(args[0].text().len() > args[1].text().len()));
    assert_eq!(testing::invoke(&longer_first, &["rail".into(), "a".into()]), Value::Bool(true));
    assert_eq!(testing::invoke(&longer_first, &["a".into(), "rail".into()]), Value::Bool(false));

    let nothing = darkride::callback(|_| {});
    assert_eq!(testing::invoke(&nothing, &[]), Value::Undefined);

    // a result the size of a small world's entity list
    let big = darkride::callback_returning(|_| Value::Array((0..5000).map(Value::Int).collect()));
    assert_eq!(testing::invoke(&big, &[]).items().len(), 5000);
    assert_eq!(testing::invoke(&longer_first, &["rail".into(), "a".into()]), Value::Bool(true));
    nothing_left();
}

#[test]
#[should_panic(expected = "no rail here")]
fn a_panic_in_a_handler_fails_the_test_that_fired_it() {
    let script = testing::add_global("Script");
    testing::add_signal(script, "update");
    script.connect("update", |_| panic!("no rail here"));
    testing::emit(script, "update", &[]);
}

fn start_script() {
    let script = global("Script").unwrap();
    script.connect("update", |_| darkride::print("frame"));
    darkride::print("started");
}

fn stop_script() {
    darkride::print("bye");
}

#[test]
fn start_and_stop_run_as_the_engine_runs_them() {
    let script = testing::add_global("Script");
    testing::add_signal(script, "update");
    testing::start(start_script);
    testing::emit(script, "update", &[Value::Float(0.016)]);
    testing::stop(stop_script);
    assert_eq!(testing::printed(), ["started", "frame", "bye"]);
    nothing_left();
}

#[test]
fn a_script_does_not_start_on_another_abi_version() {
    testing::add_global("Script");
    testing::set_version(2);
    testing::start(start_script);
    assert!(testing::printed().is_empty());
    assert_eq!(testing::errors(), ["the host speaks ABI 2, this script expects 1"]);
    nothing_left();
}

#[test]
fn reset_starts_over() {
    let script = testing::add_global("Script");
    testing::add_signal(script, "update");
    global("Script").unwrap().connect("update", |_| darkride::print("frame"));
    darkride::print("one");
    testing::reset();
    assert_eq!(global("Script"), None);
    assert!(testing::log().is_empty());
    let script: Object = testing::add_global("Script");
    assert_eq!(testing::emit(script, "update", &[]), 0);
    nothing_left();
}
