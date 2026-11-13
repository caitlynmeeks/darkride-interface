//
//  lib.rs
//  tools/wasm-sdk/examples/rust/orbit/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  orbit, in Rust: the same script as tools/wasm-sdk/examples/c/orbit.c. On each frame it moves the avatar on a
//  circle around where it started, adds an entity to orbit around, measures the distance to it with Vec3.distance,
//  prints what it does, fires a timer, and stops itself after a while.
//

use darkride::{global, print, set_timeout, Object, Value, Vec3};
use std::cell::RefCell;

const RADIUS: f64 = 2.0; // metres
const TURN_SECONDS: f64 = 8.0; // one orbit
const RUN_SECONDS: f64 = 12.0; // then the script stops itself
const ADD_TRIES: u32 = 10; // seconds to wait for the world before giving up on the entity

#[derive(Default)]
struct Orbit {
    center: Vec3,
    entity: Option<String>,
    elapsed: f64,
    angle: f64,
    frames: u32,
    add_tries: u32,
}

thread_local! {
    static ORBIT: RefCell<Orbit> = RefCell::new(Orbit::default());
}

/// Adds the entity to orbit around: false when there is no world to add it to yet (the id comes back null).
fn add_entity(center: Vec3) -> bool {
    let entities = global("Entities").unwrap();
    let position = Vec3::new(center.x, center.y + 1.0, center.z);
    let properties = Value::map([
        ("type", "Box".into()),
        ("name", "wasm-orbit-rust".into()),
        ("position", position.into()),
        ("dimensions", Vec3::new(0.3, 0.3, 0.3).into()),
        ("color", Value::map([("red", 0.into()), ("green", 140.into()), ("blue", 255.into())])),
        ("lifetime", 120.into()),
    ]);
    match entities.call("addEntity", &[properties]) {
        Err(e) => {
            darkride::error(&format!("orbit: addEntity failed: {e}"));
            true // refused for good: not worth another try
        }
        Ok(id) if id.is_null() => false,
        Ok(id) => {
            print!("orbit: added entity {}", id.text());
            ORBIT.with(|o| o.borrow_mut().entity = Some(id.text().to_string()));
            let distance = global("Vec3").unwrap().call("distance", &[center.into(), position.into()]);
            print!("orbit: Vec3.distance to the entity = {:.3}", distance.map(|d| d.number()).unwrap_or(0.0));
            true
        }
    }
}

fn timer() {
    let (elapsed, center) = ORBIT.with(|o| (o.borrow().elapsed, o.borrow().center));
    print!("orbit: the timer fired after {elapsed:.2} s");
    if !add_entity(center) {
        let tries = ORBIT.with(|o| {
            o.borrow_mut().add_tries += 1;
            o.borrow().add_tries
        });
        if tries < ADD_TRIES {
            print!("orbit: no world to add the entity to yet; trying again in a second");
            let _ = set_timeout(1000, timer);
        } else {
            print!("orbit: no world after {ADD_TRIES} s; going on without the entity");
        }
    }
}

fn update(script: Object, avatar: Object, delta: f64) -> bool {
    let (position, frames, elapsed, center) = ORBIT.with(|o| {
        let mut o = o.borrow_mut();
        o.elapsed += delta;
        o.angle += delta * (2.0 * std::f64::consts::PI / TURN_SECONDS);
        o.frames += 1;
        let p = Vec3::new(o.center.x + RADIUS * o.angle.cos(), o.center.y, o.center.z + RADIUS * o.angle.sin());
        (p, o.frames, o.elapsed, o.center)
    });
    if let Err(e) = avatar.set("position", position) {
        if frames == 1 {
            darkride::error(&format!("orbit: setting MyAvatar.position failed: {e}"));
        }
    }
    if frames % 120 == 0 {
        let calls = script.call("statistics", &[]).ok().and_then(|s| s.get("calls").map(|c| c.number())).unwrap_or(0.0);
        print!("orbit: {elapsed:.1} s, {frames} frames, {:.1} Hz, {calls:.0} host calls", frames as f64 / elapsed);
    }
    if elapsed >= RUN_SECONDS {
        if let Some(at) = avatar.get("position").ok().as_ref().and_then(Vec3::from_value) {
            let away = ((at.x - center.x).powi(2) + (at.z - center.z).powi(2)).sqrt();
            print!("orbit: done after {elapsed:.1} s and {frames} frames; the avatar is at ({:.2}, {:.2}, {:.2}), {away:.2} m from the centre", at.x, at.y, at.z);
        }
        return false;
    }
    true
}

fn start() {
    let (Some(script), Some(avatar), Some(_), Some(_)) = (global("Script"), global("MyAvatar"), global("Entities"), global("Vec3")) else {
        darkride::error("orbit: missing globals");
        return;
    };
    let Some(center) = avatar.get("position").ok().as_ref().and_then(Vec3::from_value) else {
        darkride::error("orbit: cannot read MyAvatar.position");
        return;
    };
    ORBIT.with(|o| o.borrow_mut().center = center);
    print!("orbit: starting at ({:.2}, {:.2}, {:.2}), radius {RADIUS:.1} m, one turn in {TURN_SECONDS:.0} s", center.x, center.y, center.z);
    // the entity is added a second from now, and each second after that until the world has loaded
    let _ = set_timeout(1000, timer);

    let connection: std::rc::Rc<RefCell<Option<darkride::Connection>>> = Default::default();
    let mine = connection.clone();
    *connection.borrow_mut() = script.connect("update", move |args| {
        let delta = args.first().map(|d| d.number()).unwrap_or(0.0);
        if !update(script, avatar, delta) {
            if let Some(c) = mine.borrow_mut().take() {
                c.disconnect();
            }
            let _ = script.call("stop", &[]);
        }
    });
    if connection.borrow().is_none() {
        darkride::error("orbit: cannot connect Script.update");
    }
}

fn stop() {
    if let Some(id) = ORBIT.with(|o| o.borrow_mut().entity.take()) {
        let _ = global("Entities").unwrap().call("deleteEntity", &[id.into()]);
    }
    print!("orbit: bye");
    // under --testScript the Test object exists: quit the client, as the test scripts do
    if let Some(test) = global("Test") {
        let _ = test.call("quit", &[]);
    }
}

darkride::script!(start, stop);
