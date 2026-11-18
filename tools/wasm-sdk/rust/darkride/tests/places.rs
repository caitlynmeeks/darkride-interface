//
//  places.rs
//  tools/wasm-sdk/rust/darkride/tests
//
//  Created by scripting on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The typed API per place (src/agent.rs, src/entity_server.rs, generated) against the stand-in engine: an object a
//  server place shares with the client is the client's own definition, and an agent's own objects make the calls a
//  script would write by name.
//

use darkride::testing::{self, Call};
use darkride::{agent, api, entity_server, Value, Vec3};
use std::any::TypeId;

#[test]
fn a_shared_object_is_one_definition() {
    assert_eq!(TypeId::of::<agent::Messages>(), TypeId::of::<api::Messages>());
    assert_eq!(TypeId::of::<agent::Entities>(), TypeId::of::<api::Entities>());
    assert_eq!(TypeId::of::<entity_server::Entities>(), TypeId::of::<api::Entities>());
    assert_eq!(TypeId::of::<entity_server::Script>(), TypeId::of::<api::Script>());
    assert_eq!(TypeId::of::<entity_server::ScriptType>(), TypeId::of::<api::ScriptType>());
}

#[test]
fn an_agents_own_objects_make_the_calls_by_name() {
    let agent = testing::add_global("Agent");
    let avatar = testing::add_global("Avatar");
    let viewer = testing::add_global("EntityViewer");
    testing::on_call(|call: &Call| match call.method.as_str() {
        "setIsAvatar" | "queryOctree" | "setCenterRadius" => Ok(Value::Undefined),
        other => panic!("unexpected {other}"),
    });
    agent::Agent::set_is_avatar(true).unwrap();
    agent::EntityViewer::set_center_radius(50.0).unwrap();
    agent::EntityViewer::query_octree().unwrap();
    let calls = testing::calls();
    assert_eq!(calls[0], Call { object: agent, method: "setIsAvatar".into(), args: vec![Value::Bool(true)] });
    assert_eq!(calls[1], Call { object: viewer, method: "setCenterRadius".into(), args: vec![Value::Float(50.0)] });
    assert_eq!(calls[2], Call { object: viewer, method: "queryOctree".into(), args: vec![] });

    testing::set_property(agent, "sessionUUID", "{agent}");
    assert_eq!(agent::Agent::session_uuid().unwrap(), "{agent}");
    agent::Avatar::set_display_name("Tester").unwrap();
    agent::Avatar::set_position(Vec3::new(1.0, 0.0, 2.0)).unwrap();
    assert_eq!(testing::property(avatar, "displayName"), Value::from("Tester"));
    assert_eq!(Vec3::from_value(&testing::property(avatar, "position")), Some(Vec3::new(1.0, 0.0, 2.0)));
}

#[test]
fn a_global_the_agent_does_not_have_is_an_error_not_a_panic() {
    let error = agent::Agent::set_is_avatar(true).unwrap_err();
    assert_eq!(error.to_string(), "ReferenceError: this script has no Agent");
    assert!(agent::Avatar::on_display_name_changed(|| {}).is_none());
}
