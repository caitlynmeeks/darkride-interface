//
//  lib.rs
//  tools/wasm-sdk/examples/rust/button/src
//
//  Created by scripting on 2026-11-14.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  button, in Rust: an entity script, the same as tools/wasm-sdk/examples/c/entity.c. Set an entity's `script`
//  (run by each visitor's client) or `serverScripts` (run by the world's entity script server) property to this
//  module's URL (button.wasm): the engine loads one instance of the module, and the library keeps one `Button`
//  for every entity that names it. A click gives the entity its next colour and writes the count into its
//  name; a collision is counted; `ping` is the one method a caller on another computer may reach; `describe`
//  answers a local script with the counts.
//  In this release the engine runs a module as an entity script only where DARKRIDE_WASM_ENTITY_SCRIPTS=1 is set
//  in the client's or server's environment (for development).
//  `cargo test` in this folder runs the tests at the end against the library's stand-in engine.
//

use darkride::api::Entities;
use darkride::{print, Collision, Color, EntityProperties, EntityScript, OrLog, PointerEvent, Value};

struct Button {
    clicks: u32,
    collisions: u32,
}

fn rename(entity: &str, name: &str) {
    Entities::edit_entity(entity, EntityProperties::new().with_name(name)).or_log();
}

impl EntityScript for Button {
    const METHODS: &'static [&'static str] = &["ping", "describe"];
    const REMOTELY_CALLABLE: &'static [&'static str] = &["ping"];

    fn new(_entity: &str) -> Button {
        Button { clicks: 0, collisions: 0 }
    }

    fn preload(&mut self, entity: &str) {
        print!("button: preload {entity}");
        rename(entity, "button: loaded");
    }

    fn unload(&mut self, entity: &str) {
        print!("button: unload {entity} after {} clicks and {} collisions", self.clicks, self.collisions);
    }

    fn click_down_on_entity(&mut self, entity: &str, _event: &PointerEvent) {
        self.clicks += 1;
        // the colour cycles with the clicks
        let step = (self.clicks * 70 % 256) as u8;
        let properties = EntityProperties::new()
            .with_color(Color::new(step, 120, 255 - step))
            .with_name(&format!("button: {} clicks", self.clicks));
        Entities::edit_entity(entity, properties).or_log();
    }

    fn collision_with_entity(&mut self, entity: &str, _other: &str, collision: &Collision) {
        if collision.kind == Collision::START {
            self.collisions += 1;
            rename(entity, &format!("button: {} collisions", self.collisions));
        }
    }

    fn call(&mut self, entity: &str, method: &str, params: &[String], remote_caller: Option<&str>) -> Value {
        match method {
            "ping" => {
                let text = params.first().map(String::as_str).unwrap_or("");
                rename(entity, &format!("button: pinged with \"{text}\" by {}", remote_caller.unwrap_or("a local script")));
                "pong".into()
            }
            "describe" => Value::map([("clicks", self.clicks.into()), ("collisions", self.collisions.into())]),
            _ => Value::Undefined,
        }
    }
}

fn start() {
    print!("button: module started");
}

darkride::entity_script!(Button, start);

#[cfg(test)]
mod tests {
    use super::*;
    use darkride::testing;

    const URL: &str = "file:///button.wasm";

    fn names() -> Vec<String> {
        testing::calls_of("editEntity").iter().filter_map(|call| call.args[1].get("name").map(|name| name.text().to_string())).collect()
    }

    #[test]
    fn clicks_are_counted_per_entity() {
        testing::add_global("Entities");
        testing::load_entity::<Button>("{red}", URL).unwrap();
        testing::load_entity::<Button>("{blue}", URL).unwrap();
        for entity in ["{red}", "{red}", "{blue}"] {
            testing::call_entity::<Button>(entity, "clickDownOnEntity", &[Value::map([("button", "Primary".into())])], None);
        }
        assert_eq!(names()[2..], ["button: 1 clicks", "button: 2 clicks", "button: 1 clicks"]);
        let last = testing::calls_of("editEntity").pop().unwrap();
        assert_eq!(last.args[0], Value::from("{blue}"));
        assert_eq!(Color::from_value(last.args[1].get("color").unwrap()), Some(Color::new(70, 120, 185)));
        let counts = testing::call_entity_method::<Button>("{red}", "describe", &[], None);
        assert_eq!(counts.get("clicks").map(|clicks| clicks.number()), Some(2.0));
    }

    #[test]
    fn another_computer_may_ping_but_not_describe() {
        testing::add_global("Entities");
        testing::load_entity::<Button>("{red}", URL).unwrap();
        assert_eq!(testing::call_entity_method::<Button>("{red}", "ping", &["hello"], Some("{visitor}")), Value::from("pong"));
        assert_eq!(names().last().unwrap(), "button: pinged with \"hello\" by {visitor}");
        assert_eq!(testing::call_entity_method::<Button>("{red}", "describe", &[], Some("{visitor}")), Value::Undefined);
        assert_eq!(testing::printed().last().unwrap(), "Method [ describe ] not remotely callable.");
    }
}
