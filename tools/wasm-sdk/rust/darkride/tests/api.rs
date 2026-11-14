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

use darkride::api::{DriveKeys, Entities, MyAvatar, Performance, PerformancePreset, Script, ScriptDiscoveryService};
use darkride::testing::{self, Call};
use darkride::{Collision, Color, EntityProperties, Error, OrLog, PickRay, Value, Vec3};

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
    let connection = Script::on_update(|delta_time| darkride::print!("frame {delta_time}"));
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

#[test]
fn a_signals_arguments_arrive_as_their_types() {
    let entities = testing::add_global("Entities");
    testing::add_signal(entities, "collisionWithEntity");
    Entities::on_collision_with_entity(|id_a, id_b, collision| {
        darkride::print!("{id_a} hit {id_b}: kind {} at x {}", collision.kind, collision.contact_point.x)
    })
    .unwrap();
    let collision = Value::map([("type", Collision::START.into()), ("contactPoint", Vec3::new(3.0, 0.0, 0.0).into())]);
    testing::emit(entities, "collisionWithEntity", &["{a}".into(), "{b}".into(), collision]);
    // a signal that gives fewer arguments than its list says: the missing ones read as empty
    testing::emit(entities, "collisionWithEntity", &["{a}".into()]);
    assert_eq!(testing::printed(), ["{a} hit {b}: kind 0 at x 3", "{a} hit : kind 0 at x 0"]);
}

#[test]
fn an_enum_crosses_as_its_number() {
    let avatar = testing::add_global("MyAvatar");
    testing::add_global("Performance");
    testing::on_call(|call: &Call| match call.method.as_str() {
        "getRawDriveKey" => Ok(Value::Float(0.75)),
        "getPerformancePreset" => Ok(Value::Int(2)),
        "getRefreshRateProfile" => Ok(Value::Int(99)),
        other => panic!("unexpected {other}"),
    });
    assert_eq!(MyAvatar::get_raw_drive_key(DriveKeys::TranslateZ).unwrap(), 0.75);
    assert_eq!(testing::calls()[0], Call { object: avatar, method: "getRawDriveKey".into(), args: vec![Value::Int(2)] });
    assert_eq!(Performance::get_performance_preset().unwrap(), PerformancePreset::from_number(2));
    assert!(PerformancePreset::from_number(2).is_some());
    // a number the enum does not have is None, not a wrong value
    assert_eq!(Performance::get_refresh_rate_profile().unwrap(), None);
}

#[test]
fn a_ray_hit_and_lists_are_typed() {
    testing::add_global("Entities");
    testing::on_call(|call: &Call| match call.method.as_str() {
        "findRayIntersectionVector" => Ok(Value::map([("intersects", true.into()), ("entityID", "{7}".into()), ("distance", 4.into())])),
        "findEntities" => Ok(Value::Array(vec!["{1}".into(), "{2}".into()])),
        other => panic!("unexpected {other}"),
    });
    let ray = PickRay { origin: Vec3::ZERO, direction: Vec3::UP };
    let near: Vec<String> = Entities::find_entities(Vec3::ZERO, 10.0).unwrap();
    assert_eq!(near, ["{1}", "{2}"]);
    // a list of ids goes in from owned or borrowed text
    let hit = Entities::find_ray_intersection_vector(ray, true, &near, &["{9}"], true, false).unwrap();
    assert!(hit.intersects);
    assert_eq!((hit.entity_id.as_str(), hit.distance), ("{7}", 4.0));
    let ids = |ids: &[&str]| Value::Array(ids.iter().map(|id| Value::from(*id)).collect());
    assert_eq!(testing::calls()[1].args, [ray.into(), true.into(), ids(&["{1}", "{2}"]), ids(&["{9}"]), true.into(), false.into()]);
}

#[test]
fn a_method_named_like_a_signals_handler_is_call() {
    let discovery = testing::add_global("ScriptDiscoveryService");
    testing::add_signal(discovery, "printedMessage");
    testing::on_call(|_| Ok(Value::Undefined));
    ScriptDiscoveryService::on_printed_message(|message, script| darkride::print!("{script}: {message}")).unwrap();
    ScriptDiscoveryService::call_on_printed_message("hello", "a.js").unwrap();
    assert_eq!(testing::calls()[0].method, "onPrintedMessage");
    testing::emit(discovery, "printedMessage", &["hello".into(), "a.js".into()]);
    assert_eq!(testing::printed(), ["a.js: hello"]);
}

#[test]
fn or_log_gives_the_result_or_logs_the_failure_with_the_scripts_line() {
    testing::add_global("MyAvatar");
    testing::on_call(|call: &Call| if call.method == "isInAir" { Ok(true.into()) } else { Err(Error::new("Error", "not now")) });
    assert!(MyAvatar::is_in_air().or_log());
    assert!(testing::warnings().is_empty());

    let line = line!() + 1;
    let index: i32 = MyAvatar::get_joint_index("Hips").or_log();
    assert_eq!(index, 0);
    assert_eq!(testing::warnings(), [format!("{}:{line}: Error: not now", file!())]);
}

#[test]
fn an_entitys_properties_are_a_typed_record() {
    let entities = testing::add_global("Entities");
    testing::on_call(|call: &Call| match call.method.as_str() {
        "addEntity" => Ok("{1}".into()),
        "getEntityProperties" => Ok(Value::map([
            ("type", "Light".into()),
            ("position", Vec3::UP.into()),
            ("color", Color::new(255, 128, 0).into()),
            ("intensity", 2.5.into()),
            ("visible", false.into()),
            ("grab", Value::map([("grabbable", true.into())])),
        ])),
        other => panic!("unexpected {other}"),
    });
    // only the properties that are set are sent, under the engine's names, in the order they were set
    let lamp = EntityProperties::new()
        .with_entity_type("Light")
        .with_name("lamp")
        .with_position(Vec3::UP)
        .with_color(Color::new(1, 2, 3))
        .with_color(Color::new(255, 128, 0)) // in place of the first
        .with_is_spotlight(true)
        .with("notListed", 7);
    assert_eq!(lamp.names().collect::<Vec<_>>(), ["type", "name", "position", "color", "isSpotlight", "notListed"]);
    Entities::add_entity(lamp).unwrap();
    let sent = &testing::calls()[0];
    assert_eq!(sent.object, entities);
    assert_eq!(sent.args, vec![Value::Map(vec![
        ("type".into(), "Light".into()),
        ("name".into(), "lamp".into()),
        ("position".into(), Vec3::UP.into()),
        ("color".into(), Color::new(255, 128, 0).into()),
        ("isSpotlight".into(), true.into()),
        ("notListed".into(), 7.into()),
    ])]);

    // what the engine gives comes back typed; what it did not give is None
    let read = Entities::get_entity_properties("{1}").unwrap();
    assert_eq!(read.entity_type().as_deref(), Some("Light"));
    assert_eq!(read.position(), Some(Vec3::UP));
    assert_eq!(read.color(), Some(Color { red: 255, green: 128, blue: 0 }));
    assert_eq!(read.intensity(), Some(2.5));
    assert_eq!(read.visible(), Some(false));
    assert_eq!(read.grab().and_then(|grab| grab.get("grabbable").map(|v| v.truthy())), Some(true));
    assert_eq!(read.name(), None);
    assert_eq!(read.model_url(), None);
    assert_eq!(read.get("intensity").map(|v| v.number()), Some(2.5));
    assert_eq!(testing::buffers_outstanding(), 0);
}
