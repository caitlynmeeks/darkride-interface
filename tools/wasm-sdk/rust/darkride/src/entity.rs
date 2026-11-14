//
//  entity.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  Created by scripting on 2026-11-14.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Entity scripts: a module named by an entity's `script` (run by each visitor's client) or `serverScripts` (run by
//  the world's entity script server) property. The host loads ONE instance of the module for all the entities that
//  name it and tells it which entity each call is about; this file keeps one value of the script's type per
//  entity and hands each call to it.
//
//  The contract (the host's side is HostInterface.h): entity_load(ptr, len) -> i64 with {"entity", "url"},
//  entity_unload(ptr, len) with {"entity"}, entity_has(ptr, len) -> i32 with {"entity", "method"} and
//  entity_call(ptr, len) -> i64 with {"entity", "method", "args", "remoteCallerID"?}, and entity_remote(ptr, len)
//  -> i32 with {"entity", "method"}, which the host asks before a call from another computer; each payload is a
//  CBOR map the host placed in the module's memory. preload and unload arrive through entity_call like every method.
//

use std::any::Any;
use std::cell::RefCell;
use std::collections::HashMap;

use crate::{cbor, memory, Collision, FromHost, PointerEvent, Slot, Value};

/// A script attached to an entity. One value of the type is made for each entity that runs the script, and
/// dropped when that entity's script is unloaded; every method is told which entity it is called for.
///
/// ```no_run
/// use darkride::api::Entities;
/// use darkride::{EntityProperties, EntityScript, OrLog, PointerEvent};
///
/// struct Lamp {
///     on: bool,
/// }
///
/// impl EntityScript for Lamp {
///     fn new(_entity: &str) -> Lamp {
///         Lamp { on: false }
///     }
///
///     fn click_down_on_entity(&mut self, entity: &str, _event: &PointerEvent) {
///         self.on = !self.on;
///         Entities::edit_entity(entity, EntityProperties::new().with_visible(self.on)).or_log();
///     }
/// }
///
/// darkride::entity_script!(Lamp);
/// ```
///
/// The handlers have the names and arguments of a JavaScript entity script's methods. A method of the script's
/// own (one another script reaches with `Entities.callEntityMethod`, `callEntityServerMethod` or
/// `callEntityClientMethod`) is listed in [`METHODS`](EntityScript::METHODS) and answered by
/// [`call`](EntityScript::call).
pub trait EntityScript: 'static {
    /// The names of the script's own methods, which [`call`](EntityScript::call) answers.
    const METHODS: &'static [&'static str] = &[];

    /// The methods (own ones or handlers) that another computer may call: a client calling the script on the
    /// server, or the server calling it on a client. A call from another computer to any other method is
    /// refused, as it is for a JavaScript entity script's `remotelyCallable` list. `preload` and `unload` are
    /// never called from another computer, listed or not.
    const REMOTELY_CALLABLE: &'static [&'static str] = &[];

    /// The script is loaded for this entity.
    fn new(entity: &str) -> Self
    where
        Self: Sized;

    /// Called once, right after [`new`](EntityScript::new).
    fn preload(&mut self, _entity: &str) {}

    /// Called once before the script is unloaded for this entity (the entity is deleted, its script is changed,
    /// or the world is left). Disconnect here what this value connected. (When the script is unloaded while one
    /// of its methods runs, this is called as soon as that method returns.)
    fn unload(&mut self, _entity: &str) {}

    fn mouse_press_on_entity(&mut self, _entity: &str, _event: &PointerEvent) {}
    fn mouse_double_press_on_entity(&mut self, _entity: &str, _event: &PointerEvent) {}
    fn mouse_move_on_entity(&mut self, _entity: &str, _event: &PointerEvent) {}
    fn mouse_release_on_entity(&mut self, _entity: &str, _event: &PointerEvent) {}
    fn click_down_on_entity(&mut self, _entity: &str, _event: &PointerEvent) {}
    fn holding_click_on_entity(&mut self, _entity: &str, _event: &PointerEvent) {}
    fn click_release_on_entity(&mut self, _entity: &str, _event: &PointerEvent) {}
    fn hover_enter_entity(&mut self, _entity: &str, _event: &PointerEvent) {}
    fn hover_over_entity(&mut self, _entity: &str, _event: &PointerEvent) {}
    fn hover_leave_entity(&mut self, _entity: &str, _event: &PointerEvent) {}

    /// The visitor's avatar came inside the entity.
    fn enter_entity(&mut self, _entity: &str) {}
    /// The visitor's avatar left the entity.
    fn leave_entity(&mut self, _entity: &str) {}

    /// The entity touches `other` (an entity or an avatar).
    fn collision_with_entity(&mut self, _entity: &str, _other: &str, _collision: &Collision) {}

    /// One of the script's own methods ([`METHODS`](EntityScript::METHODS)) is called, with the caller's list of
    /// texts. `remote_caller` is the id of the avatar or server that called from another computer; None for a
    /// call from a script on this one. The result goes back to the host.
    fn call(&mut self, _entity: &str, _method: &str, _params: &[String], _remote_caller: Option<&str>) -> Value {
        Value::Undefined
    }
}

/// The handlers every entity script has (the trait gives each a body that does nothing).
const HANDLERS: [&str; 15] = [
    "preload",
    "unload",
    "mousePressOnEntity",
    "mouseDoublePressOnEntity",
    "mouseMoveOnEntity",
    "mouseReleaseOnEntity",
    "clickDownOnEntity",
    "holdingClickOnEntity",
    "clickReleaseOnEntity",
    "hoverEnterEntity",
    "hoverOverEntity",
    "hoverLeaveEntity",
    "enterEntity",
    "leaveEntity",
    "collisionWithEntity",
];

thread_local! {
    /// The script's value for each entity it is loaded for. A value is taken out of the table while one of its
    /// methods runs: the method may make calls that come back into this module, for another entity or this one.
    static ENTITIES: RefCell<HashMap<String, Slot<Box<dyn Any>>>> = RefCell::new(HashMap::new());
}

/// A contract payload, taken from the module's memory.
fn payload(pointer: u32, length: i32) -> Value {
    cbor::decode(&memory::take(pointer, length.max(0) as usize))
}

fn field(payload: &Value, key: &str) -> String {
    payload.get(key).map(|value| value.text().to_string()).unwrap_or_default()
}

fn pointer_event(args: &[Value]) -> PointerEvent {
    PointerEvent::from_host(args.first().cloned().unwrap_or_default())
}

fn dispatch<T: EntityScript>(script: &mut T, entity: &str, method: &str, args: &[Value], remote_caller: Option<&str>) -> Value {
    match method {
        "preload" => script.preload(entity),
        "unload" => script.unload(entity),
        "mousePressOnEntity" => script.mouse_press_on_entity(entity, &pointer_event(args)),
        "mouseDoublePressOnEntity" => script.mouse_double_press_on_entity(entity, &pointer_event(args)),
        "mouseMoveOnEntity" => script.mouse_move_on_entity(entity, &pointer_event(args)),
        "mouseReleaseOnEntity" => script.mouse_release_on_entity(entity, &pointer_event(args)),
        "clickDownOnEntity" => script.click_down_on_entity(entity, &pointer_event(args)),
        "holdingClickOnEntity" => script.holding_click_on_entity(entity, &pointer_event(args)),
        "clickReleaseOnEntity" => script.click_release_on_entity(entity, &pointer_event(args)),
        "hoverEnterEntity" => script.hover_enter_entity(entity, &pointer_event(args)),
        "hoverOverEntity" => script.hover_over_entity(entity, &pointer_event(args)),
        "hoverLeaveEntity" => script.hover_leave_entity(entity, &pointer_event(args)),
        "enterEntity" => script.enter_entity(entity),
        "leaveEntity" => script.leave_entity(entity),
        "collisionWithEntity" => {
            let other = args.first().map(|value| value.text()).unwrap_or_default();
            let collision = Collision::from_host(args.get(1).cloned().unwrap_or_default());
            script.collision_with_entity(entity, other, &collision)
        }
        _ if T::METHODS.contains(&method) => {
            // the caller's list of texts is the one argument
            let params: Vec<String> = args.first().map(|list| list.items().iter().map(|text| text.text().to_string()).collect()).unwrap_or_default();
            return script.call(entity, method, &params, remote_caller);
        }
        _ => {}
    }
    Value::Undefined
}

#[doc(hidden)]
pub fn __entity_load<T: EntityScript>(pointer: u32, length: i32) -> i64 {
    let payload = payload(pointer, length);
    let entity = field(&payload, "entity");
    if entity.is_empty() {
        let error = Value::map([("type", "Error".into()), ("message", "entity_load: no entity in the payload".into())]);
        return memory::lend(cbor::encode(&Value::map([("@error", error)])));
    }
    if ENTITIES.with(|entities| entities.borrow().contains_key(&entity)) {
        return 0;
    }
    let script: Box<dyn Any> = Box::new(T::new(&entity));
    ENTITIES.with(|entities| entities.borrow_mut().insert(entity, Slot::Idle(script)));
    0
}

#[doc(hidden)]
pub fn __entity_unload(pointer: u32, length: i32) {
    let entity = field(&payload(pointer, length), "entity");
    let script = ENTITIES.with(|entities| {
        let mut entities = entities.borrow_mut();
        match entities.get_mut(&entity) {
            Some(Slot::Running { dropped }) => {
                *dropped = true;
                None
            }
            Some(Slot::Idle(_)) => entities.remove(&entity),
            None => None,
        }
    });
    drop(script); // outside the table's borrow: dropping it may call the host
}

#[doc(hidden)]
pub fn __entity_has<T: EntityScript>(pointer: u32, length: i32) -> i32 {
    let payload = payload(pointer, length);
    let method = field(&payload, "method");
    let loaded = ENTITIES.with(|entities| entities.borrow().contains_key(&field(&payload, "entity")));
    (loaded && (HANDLERS.contains(&method.as_str()) || T::METHODS.contains(&method.as_str()))) as i32
}

/// Whether a caller on another computer may call the method: the host asks before each such call.
#[doc(hidden)]
pub fn __entity_remote<T: EntityScript>(pointer: u32, length: i32) -> i32 {
    let method = field(&payload(pointer, length), "method");
    remotely_callable::<T>(&method) as i32
}

fn remotely_callable<T: EntityScript>(method: &str) -> bool {
    // preload and unload are the host's own calls: never another computer's, whatever the script lists
    method != "preload" && method != "unload" && T::REMOTELY_CALLABLE.contains(&method)
}

#[doc(hidden)]
pub fn __entity_call<T: EntityScript>(pointer: u32, length: i32) -> i64 {
    let payload = payload(pointer, length);
    let entity = field(&payload, "entity");
    let method = field(&payload, "method");
    let remote_caller = Some(field(&payload, "remoteCallerID")).filter(|caller| !caller.is_empty());
    // the host has asked entity_remote already; the same rule here, for a host that does not
    if remote_caller.is_some() && !remotely_callable::<T>(&method) {
        crate::print(&format!("Method [ {method} ] not remotely callable."));
        return 0;
    }
    let script = ENTITIES.with(|entities| {
        let mut entities = entities.borrow_mut();
        match entities.get_mut(&entity) {
            Some(slot @ Slot::Idle(_)) => match std::mem::replace(slot, Slot::Running { dropped: false }) {
                Slot::Idle(script) => Some(script),
                Slot::Running { .. } => None,
            },
            _ => None,
        }
    });
    // not loaded for this entity, or one of its methods is running now (a call that came back into it)
    let Some(mut script) = script else { return 0 };
    let value = match script.downcast_mut::<T>() {
        Some(script) => dispatch(script, &entity, &method, payload.get("args").map(|args| args.items()).unwrap_or_default(), remote_caller.as_deref()),
        None => Value::Undefined,
    };
    let unloaded = ENTITIES.with(|entities| {
        let mut entities = entities.borrow_mut();
        match entities.remove(&entity) {
            Some(Slot::Running { dropped: false }) => {
                entities.insert(entity, Slot::Idle(script));
                None
            }
            _ => {
                // unloaded while its method ran: the host's `unload` call was not delivered then, so it is now
                if let Some(script) = script.downcast_mut::<T>() {
                    script.unload(&entity);
                }
                Some(script)
            }
        }
    });
    drop(unloaded);
    match value {
        Value::Undefined => 0,
        value => memory::lend(cbor::encode(&value)),
    }
}

/// Names the type that runs as this module's entity script, and exports what the host calls for it:
/// `darkride::entity_script!(Lamp);`. The module's own start function, and its stop function, may follow
/// (`darkride::entity_script!(Lamp, start, stop);`): they run once for the module, not per entity, and take the
/// place of [`script!`](crate::script).
#[macro_export]
macro_rules! entity_script {
    ($type:ty) => {
        fn __darkride_entity_module_start() {}
        $crate::entity_script!($type, __darkride_entity_module_start);
    };
    ($type:ty, $($script:path),+) => {
        $crate::script!($($script),+);
        #[export_name = "entity_load"]
        pub extern "C" fn __darkride_entity_load(pointer: u32, length: i32) -> i64 {
            $crate::__entity_load::<$type>(pointer, length)
        }
        #[export_name = "entity_unload"]
        pub extern "C" fn __darkride_entity_unload(pointer: u32, length: i32) {
            $crate::__entity_unload(pointer, length)
        }
        #[export_name = "entity_has"]
        pub extern "C" fn __darkride_entity_has(pointer: u32, length: i32) -> i32 {
            $crate::__entity_has::<$type>(pointer, length)
        }
        #[export_name = "entity_remote"]
        pub extern "C" fn __darkride_entity_remote(pointer: u32, length: i32) -> i32 {
            $crate::__entity_remote::<$type>(pointer, length)
        }
        #[export_name = "entity_call"]
        pub extern "C" fn __darkride_entity_call(pointer: u32, length: i32) -> i64 {
            $crate::__entity_call::<$type>(pointer, length)
        }
    };
}

#[cfg(not(target_arch = "wasm32"))]
pub(crate) fn reset() {
    let entities = ENTITIES.with(|entities| std::mem::take(&mut *entities.borrow_mut()));
    drop(entities);
}
