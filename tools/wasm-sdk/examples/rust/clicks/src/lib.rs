//
//  lib.rs
//  tools/wasm-sdk/examples/rust/clicks/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  clicks, in Rust: a signal's arguments as Rust types, and a script tested without a client. Each press of the
//  primary button on an entity gives that entity the next colour and says where it was pressed.
//  `cargo test` in this folder runs the test at the end against the library's stand-in engine.
//

use darkride::api::Entities;
use darkride::{print, PointerEvent, Value};
use std::cell::Cell;

const COLOURS: [(i32, i32, i32); 3] = [(255, 80, 60), (60, 200, 90), (0, 140, 255)];

thread_local! {
    static CLICKS: Cell<usize> = const { Cell::new(0) };
}

fn pressed(entity_id: String, event: PointerEvent) {
    if event.button != "Primary" {
        return;
    }
    let clicks = CLICKS.with(|clicks| {
        clicks.set(clicks.get() + 1);
        clicks.get()
    });
    let (red, green, blue) = COLOURS[clicks % COLOURS.len()];
    let colour = Value::map([("red", red.into()), ("green", green.into()), ("blue", blue.into())]);
    match Entities::edit_entity(&entity_id, Value::map([("color", colour)])) {
        Ok(_) => print!("clicks: {clicks}: {entity_id} at ({:.2}, {:.2}, {:.2})", event.pos_3d.x, event.pos_3d.y, event.pos_3d.z),
        Err(e) => darkride::warn(&format!("clicks: cannot colour {entity_id}: {e}")),
    }
}

fn start() {
    if Entities::on_mouse_press_on_entity(pressed).is_none() {
        darkride::error("clicks: cannot connect Entities.mousePressOnEntity");
    }
}

darkride::script!(start);

#[cfg(test)]
mod tests {
    use super::*;
    use darkride::{testing, Vec3};

    fn press(button: &str) -> Value {
        Value::map([("type", "Press".into()), ("button", button.into()), ("pos3D", Vec3::new(1.0, 2.0, 3.0).into())])
    }

    #[test]
    fn a_primary_press_colours_the_entity() {
        let entities = testing::add_global("Entities");
        testing::add_signal(entities, "mousePressOnEntity");
        testing::start(start);

        testing::emit(entities, "mousePressOnEntity", &["{door}".into(), press("Secondary")]);
        assert!(testing::calls().is_empty(), "another button does nothing");

        testing::emit(entities, "mousePressOnEntity", &["{door}".into(), press("Primary")]);
        let calls = testing::calls();
        assert_eq!((calls.len(), calls[0].method.as_str()), (1, "editEntity"));
        assert_eq!(calls[0].args[0], Value::from("{door}"));
        assert_eq!(calls[0].args[1].get("color").and_then(|c| c.get("green")).map(|g| g.number()), Some(200.0));
        assert_eq!(testing::printed(), ["clicks: 1: {door} at (1.00, 2.00, 3.00)"]);
    }
}
