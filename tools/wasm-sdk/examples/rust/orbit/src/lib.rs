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
//  prints what it does, fires a timer, and stops itself after a while. It is written against the typed API
//  (darkride::api): a name the engine does not have is a build error.
//

use darkride::api::{self, Entities, MyAvatar, Script, Test};
use darkride::{print, set_timeout, Color, Connection, EntityProperties, Vec3};
use std::cell::RefCell;
use std::rc::Rc;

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

/// Adds the entity to orbit around: false when there is no world to add it to yet (the id comes back empty).
fn add_entity(center: Vec3) -> bool {
    let position = Vec3::new(center.x, center.y + 1.0, center.z);
    let properties = EntityProperties::new()
        .with_entity_type("Box")
        .with_name("wasm-orbit-rust")
        .with_position(position)
        .with_dimensions(Vec3::new(0.3, 0.3, 0.3))
        .with_color(Color::new(0, 140, 255))
        .with_lifetime(120.0);
    match Entities::add_entity(properties) {
        Err(e) => {
            darkride::error(&format!("orbit: addEntity failed: {e}"));
            true // refused for good: not worth another try
        }
        Ok(id) if id.is_empty() => false,
        Ok(id) => {
            print!("orbit: added entity {id}");
            // what the engine now holds for it, read back as the typed record
            match Entities::get_entity_properties(&id) {
                Ok(read) => print!(
                    "orbit: read back type {:?}, name {:?}, color {:?}, dimensions {:?}, lifetime {:?}, locked {:?}",
                    read.entity_type(), read.name(), read.color(), read.dimensions(), read.lifetime(), read.locked()
                ),
                Err(e) => darkride::error(&format!("orbit: getEntityProperties failed: {e}")),
            }
            ORBIT.with(|o| o.borrow_mut().entity = Some(id));
            // the engine's own Vec3 (api::Vec3), to show a call that answers with a number
            print!("orbit: Vec3.distance to the entity = {:.3}", api::Vec3::distance(center, position).unwrap_or(0.0));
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

/// One frame; false when the script has run its time.
fn update(delta: f64) -> bool {
    let (position, frames, elapsed, center) = ORBIT.with(|o| {
        let mut o = o.borrow_mut();
        o.elapsed += delta;
        o.angle += delta * (2.0 * std::f64::consts::PI / TURN_SECONDS);
        o.frames += 1;
        let p = Vec3::new(o.center.x + RADIUS * o.angle.cos(), o.center.y, o.center.z + RADIUS * o.angle.sin());
        (p, o.frames, o.elapsed, o.center)
    });
    if let Err(e) = MyAvatar::set_position(position) {
        if frames == 1 {
            darkride::error(&format!("orbit: setting MyAvatar.position failed: {e}"));
        }
    }
    if frames % 120 == 0 {
        let calls = Script::statistics().ok().and_then(|s| s.get("calls").map(|c| c.number())).unwrap_or(0.0);
        print!("orbit: {elapsed:.1} s, {frames} frames, {:.1} Hz, {calls:.0} host calls", frames as f64 / elapsed);
    }
    if elapsed >= RUN_SECONDS {
        if let Ok(at) = MyAvatar::position() {
            let away = (at - center).horizontal().length();
            print!("orbit: done after {elapsed:.1} s and {frames} frames; the avatar is at ({:.2}, {:.2}, {:.2}), {away:.2} m from the centre", at.x, at.y, at.z);
        }
        return false;
    }
    true
}

fn start() {
    let center = match MyAvatar::position() {
        Ok(center) => center,
        Err(e) => {
            darkride::error(&format!("orbit: cannot read MyAvatar.position: {e}"));
            return;
        }
    };
    ORBIT.with(|o| o.borrow_mut().center = center);
    print!("orbit: starting at ({:.2}, {:.2}, {:.2}), radius {RADIUS:.1} m, one turn in {TURN_SECONDS:.0} s", center.x, center.y, center.z);
    // the entity is added a second from now, and each second after that until the world has loaded
    let _ = set_timeout(1000, timer);

    let connection: Rc<RefCell<Option<Connection>>> = Default::default();
    let mine = connection.clone();
    *connection.borrow_mut() = Script::on_update(move |delta_time| {
        if !update(delta_time) {
            if let Some(c) = mine.borrow_mut().take() {
                c.disconnect();
            }
            let _ = Script::stop();
        }
    });
    if connection.borrow().is_none() {
        darkride::error("orbit: cannot connect Script.update");
    }
}

fn stop() {
    if let Some(id) = ORBIT.with(|o| o.borrow_mut().entity.take()) {
        let _ = Entities::delete_entity(&id);
    }
    print!("orbit: bye");
    // under --testScript the Test object exists: quit the client, as the test scripts do
    let _ = Test::quit();
}

darkride::script!(start, stop);
