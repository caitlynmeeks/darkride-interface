//
//  api.rs
//  tools/wasm-sdk/rust/darkride/tests
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The typed API (src/api.rs, generated) against the stand-in engine: a typed function makes the call a script
//  would write by name, with the same arguments, and reads the result as its Rust type.
//

use darkride::api::{Entities, MyAvatar, Script};
use darkride::testing::{self, Call};
use darkride::{Value, Vec3};

#[test]
fn a_typed_call_is_the_call_by_name() {
    let entities = testing::add_global("Entities");
    testing::on_call(|call: &Call| match call.method.as_str() {
        "addEntity" => Ok("{1234}".into()),
        "deleteEntity" => Ok(Value::Undefined),
        other => panic!("unexpected {other}"),
    });
    let properties = Value::map([("type", "Box".into()), ("position", Vec3::UP.into())]);
    let id: String = Entities::add_entity(properties.clone()).unwrap();
    assert_eq!(id, "{1234}");
    Entities::delete_entity(&id).unwrap();

    let calls = testing::calls();
    assert_eq!(calls[0], Call { object: entities, method: "addEntity".into(), args: vec![properties] });
    assert_eq!(calls[1], Call { object: entities, method: "deleteEntity".into(), args: vec!["{1234}".into()] });
    assert_eq!(testing::buffers_outstanding(), 0);
}

#[test]
fn a_longer_form_of_a_method_has_its_own_name() {
    testing::add_global("Entities");
    testing::on_call(|_| Ok("{1}".into()));
    Entities::add_entity_with_avatar_entity(Value::map([]), true).unwrap();
    assert_eq!(testing::calls()[0].args, [Value::map([]), Value::Bool(true)]);
}

#[test]
fn properties_read_and_write_as_their_types() {
    let avatar = testing::add_global("MyAvatar");
    testing::set_property(avatar, "position", Vec3::new(1.0, 2.0, 3.0));
    testing::set_property(avatar, "displayName", "Tester");
    assert_eq!(MyAvatar::position().unwrap(), Vec3::new(1.0, 2.0, 3.0));
    assert_eq!(MyAvatar::display_name().unwrap(), "Tester");
    MyAvatar::set_position(Vec3::new(4.0, 5.0, 6.0)).unwrap();
    assert_eq!(Vec3::from_value(&testing::property(avatar, "position")), Some(Vec3::new(4.0, 5.0, 6.0)));
}

#[test]
fn a_signal_connects_by_its_typed_name() {
    let script = testing::add_global("Script");
    testing::add_signal(script, "update");
    let connection = Script::on_update(|args| darkride::print!("frame {}", args[0].number()));
    assert!(connection.is_some());
    testing::emit(script, "update", &[Value::Float(0.5)]);
    assert_eq!(testing::printed(), ["frame 0.5"]);
}

#[test]
fn a_global_the_script_does_not_have_is_an_error_not_a_panic() {
    let error = Entities::delete_entity("{1}").unwrap_err();
    assert_eq!(error.to_string(), "ReferenceError: this script has no Entities");
    assert!(Script::on_update(|_| {}).is_none());
}
