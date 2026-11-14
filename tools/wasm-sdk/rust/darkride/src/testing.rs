//
//  testing.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

//! A stand-in for the engine, for testing a script with `cargo test` on the developer's own computer.
//!
//! It is not Darkride: it knows no avatars, entities or rules. It keeps the globals, signals and properties a
//! test gives it, records every call the script makes, answers calls through a function the test supplies, and
//! fires signals and callbacks into the script the way the engine does (the same bytes, through the same entry
//! points; a failed assertion inside a handler fails the test). Each test thread has its own.
//!
//! ```
//! use darkride::{global, testing, Value};
//!
//! let script = testing::add_global("Script");
//! testing::add_signal(script, "update");
//!
//! // what a script's start function would do
//! global("Script").unwrap().connect("update", |args| darkride::print!("frame {}", args[0].number()));
//!
//! testing::emit(script, "update", &[Value::Float(0.5)]);
//! assert_eq!(testing::printed(), ["frame 0.5"]);
//! ```

use std::cell::RefCell;
use std::collections::{HashMap, HashSet};

use crate::{cbor, memory, EntityScript, Error, Object, Result, Value};

/// A call the script made.
#[derive(Debug, Clone, PartialEq)]
pub struct Call {
    pub object: Object,
    pub method: String,
    pub args: Vec<Value>,
}

type CallHandler = Box<dyn FnMut(&Call) -> Result<Value>>;

struct State {
    version: i32,
    next_handle: i32,
    next_connection: i32,
    globals: Vec<(String, i32)>,
    signals: HashSet<(i32, String)>,
    connections: HashMap<i32, (i32, String)>,
    properties: HashMap<(i32, String), Value>,
    refused: HashMap<(i32, String), Error>,
    calls: Vec<Call>,
    log: Vec<(i32, String)>,
    released: Vec<Object>,
}

impl State {
    fn new() -> State {
        State {
            version: crate::ABI_VERSION,
            next_handle: 1,
            next_connection: 1,
            globals: Vec::new(),
            signals: HashSet::new(),
            connections: HashMap::new(),
            properties: HashMap::new(),
            refused: HashMap::new(),
            calls: Vec::new(),
            log: Vec::new(),
            released: Vec::new(),
        }
    }
}

thread_local! {
    static STATE: RefCell<State> = RefCell::new(State::new());
    static ON_CALL: RefCell<Option<CallHandler>> = const { RefCell::new(None) };
}

fn state<T>(f: impl FnOnce(&mut State) -> T) -> T {
    STATE.with(|state| f(&mut state.borrow_mut()))
}

/// Starts over: no globals, no connections, nothing recorded, and the script's side forgotten too.
pub fn reset() {
    state(|s| *s = State::new());
    ON_CALL.with(|handler| *handler.borrow_mut() = None);
    crate::reset();
}

/// The ABI version the stand-in says it speaks (1 unless set).
pub fn set_version(version: i32) {
    state(|s| s.version = version);
}

/// A new object the script can only reach when a call answers with it.
pub fn add_object() -> Object {
    state(|s| {
        let handle = s.next_handle;
        s.next_handle += 1;
        Object(handle)
    })
}

/// A global of that name; `darkride::global(name)` then finds it. Add globals before the script first asks.
pub fn add_global(name: &str) -> Object {
    let object = add_object();
    state(|s| s.globals.push((name.to_string(), object.0)));
    object
}

/// Gives the object a signal a script can connect to.
pub fn add_signal(object: Object, signal: &str) {
    state(|s| {
        s.signals.insert((object.0, signal.to_string()));
    });
}

/// Sets what a property reads as.
pub fn set_property(object: Object, property: &str, value: impl Into<Value>) {
    let value = value.into();
    state(|s| {
        s.properties.insert((object.0, property.to_string()), value);
    });
}

/// What a property holds now (Undefined when it was never set).
pub fn property(object: Object, property: &str) -> Value {
    state(|s| s.properties.get(&(object.0, property.to_string())).cloned().unwrap_or(Value::Undefined))
}

/// From now on a write to the property is refused with this error.
pub fn refuse_set(object: Object, property: &str, error: Error) {
    state(|s| {
        s.refused.insert((object.0, property.to_string()), error);
    });
}

/// The function that answers the script's calls; without one every call answers Undefined.
pub fn on_call(handler: impl FnMut(&Call) -> Result<Value> + 'static) {
    ON_CALL.with(|slot| *slot.borrow_mut() = Some(Box::new(handler)));
}

/// Every call the script made, in order.
pub fn calls() -> Vec<Call> {
    state(|s| s.calls.clone())
}

/// The calls of one method name.
pub fn calls_of(method: &str) -> Vec<Call> {
    state(|s| s.calls.iter().filter(|call| call.method == method).cloned().collect())
}

/// Every line the script logged, with its level.
pub fn log() -> Vec<(i32, String)> {
    state(|s| s.log.clone())
}

/// The lines the script printed (level PRINT).
pub fn printed() -> Vec<String> {
    lines(crate::level::PRINT)
}

/// The script's warnings.
pub fn warnings() -> Vec<String> {
    lines(crate::level::WARNING)
}

/// The script's error lines.
pub fn errors() -> Vec<String> {
    lines(crate::level::ERROR)
}

fn lines(level: i32) -> Vec<String> {
    state(|s| s.log.iter().filter(|(l, _)| *l == level).map(|(_, text)| text.clone()).collect())
}

/// The handles the script released.
pub fn released() -> Vec<Object> {
    state(|s| s.released.clone())
}

/// How many connections the script holds to a signal.
pub fn connections(object: Object, signal: &str) -> usize {
    state(|s| s.connections.values().filter(|(o, name)| *o == object.0 && name == signal).count())
}

/// How many buffers the stand-in placed in the script's memory that the script has not taken. 0 after every
/// call, signal and callback: a script that leaves one would leak in the engine.
pub fn buffers_outstanding() -> usize {
    memory::outstanding()
}

/// Runs a script's start function as the engine does (`darkride::script!(start)` names the same function).
pub fn start(start: fn()) {
    crate::__start(start);
}

/// Runs a script's stop function as the engine does.
pub fn stop(stop: fn()) {
    crate::__stop(stop);
}

/// Fires a signal: every connection the script holds to it gets the arguments. The number of connections.
pub fn emit(object: Object, signal: &str, args: &[Value]) -> usize {
    let mut fired: Vec<i32> = state(|s| {
        s.connections.iter().filter(|(_, (o, name))| *o == object.0 && name == signal).map(|(c, _)| *c).collect()
    });
    fired.sort();
    for connection in &fired {
        // one that an earlier handler disconnected is not fired
        if state(|s| s.connections.contains_key(connection)) {
            let (pointer, length) = place(&cbor::encode_array(args));
            crate::on_signal(*connection, pointer, length);
        }
    }
    fired.len()
}

/// Calls a function the script gave the host (a `Value::Callback` from a recorded call), using no result: a
/// timer firing, a request finishing.
pub fn notify(callback: &Value, args: &[Value]) {
    let Value::Callback(id) = callback else { panic!("not a function of the script: {callback:?}") };
    let (pointer, length) = place(&cbor::encode_array(args));
    crate::on_callback(*id, pointer, length);
}

/// Calls a function the script gave the host and reads its result.
pub fn invoke(callback: &Value, args: &[Value]) -> Value {
    let Value::Callback(id) = callback else { panic!("not a function of the script: {callback:?}") };
    let (pointer, length) = place(&cbor::encode_array(args));
    cbor::decode(&memory::read_returned(crate::call_callback(*id, pointer, length)))
}

/// Loads an entity script for an entity as the engine does: the script's value is made, then `preload` is called.
/// An error is what the script's module answered the load with.
pub fn load_entity<T: EntityScript>(entity: &str, url: &str) -> Result<()> {
    let (pointer, length) = place(&cbor::encode(&Value::map([("entity", entity.into()), ("url", url.into())])));
    crate::result(memory::read_returned(crate::__entity_load::<T>(pointer, length)))?;
    call_entity::<T>(entity, "preload", &[Value::Array(Vec::new())], None);
    Ok(())
}

/// Unloads an entity's script as the engine does: `unload` is called, then the script's value is dropped.
pub fn unload_entity<T: EntityScript>(entity: &str) {
    call_entity::<T>(entity, "unload", &[Value::Array(Vec::new())], None);
    let (pointer, length) = place(&cbor::encode(&Value::map([("entity", entity.into())])));
    crate::__entity_unload(pointer, length);
}

/// Whether the entity's script says it has the method.
pub fn entity_has<T: EntityScript>(entity: &str, method: &str) -> bool {
    let (pointer, length) = place(&cbor::encode(&Value::map([("entity", entity.into()), ("method", method.into())])));
    crate::__entity_has::<T>(pointer, length) != 0
}

/// Calls a method of an entity's script with the arguments the engine gives it: `[event]` for a pointer handler,
/// `[other, collision]` for collisionWithEntity, `[[text, ...]]` (see [`call_entity_method`]) for the rest.
/// `remote_caller` is the id of a caller on another computer. The method's result.
pub fn call_entity<T: EntityScript>(entity: &str, method: &str, args: &[Value], remote_caller: Option<&str>) -> Value {
    let mut pairs = vec![
        (Value::from("entity"), Value::from(entity)),
        (Value::from("method"), Value::from(method)),
        (Value::from("args"), Value::Array(args.to_vec())),
    ];
    if let Some(caller) = remote_caller {
        // the engine asks the module first, and makes the call only on a yes
        let question = cbor::encode(&Value::map([("entity", entity.into()), ("method", method.into())]));
        let (pointer, length) = place(&question);
        if crate::__entity_remote::<T>(pointer, length) != 1 {
            imports::log(crate::level::PRINT, &format!("Method [ {method} ] not remotely callable."));
            return Value::Undefined;
        }
        pairs.push((Value::from("remoteCallerID"), Value::from(caller)));
    }
    let (pointer, length) = place(&cbor::encode(&Value::Map(pairs)));
    cbor::decode(&memory::read_returned(crate::__entity_call::<T>(pointer, length)))
}

/// Calls a method as `Entities.callEntityMethod(entity, method, params)` does (and, with a remote caller, as
/// callEntityServerMethod or callEntityClientMethod from another computer).
pub fn call_entity_method<T: EntityScript>(entity: &str, method: &str, params: &[&str], remote_caller: Option<&str>) -> Value {
    call_entity::<T>(entity, method, &[Value::Array(params.iter().map(|text| (*text).into()).collect())], remote_caller)
}

/// Bytes placed in the script's memory, as the engine places them: through the script's alloc.
fn place(bytes: &[u8]) -> (u32, i32) {
    let pointer = crate::alloc(bytes.len() as i32);
    memory::write(pointer, bytes);
    (pointer, bytes.len() as i32)
}

fn answer(result: Result<Value>) -> i64 {
    let bytes = match result {
        Ok(Value::Undefined) => return 0,
        Ok(value) => cbor::encode(&value),
        Err(error) => cbor::encode(&Value::map([(
            "@error",
            Value::map([("type", error.kind.into()), ("message", error.message.into())]),
        )])),
    };
    let (pointer, length) = place(&bytes);
    memory::pack(pointer, length as usize)
}

/// The host's functions as the script's side calls them.
pub(crate) mod imports {
    use super::*;

    pub(crate) fn version() -> i32 {
        state(|s| s.version)
    }

    pub(crate) fn globals() -> i64 {
        let globals = state(|s| s.globals.clone());
        answer(Ok(Value::Map(globals.into_iter().map(|(name, handle)| (name.into(), handle.into())).collect())))
    }

    pub(crate) fn call(object: i32, method: &str, args: &[u8]) -> i64 {
        let args = match cbor::decode(args) {
            Value::Array(items) => items,
            other => panic!("a call's arguments must be an array, got {other:?}"),
        };
        let call = Call { object: Object(object), method: method.to_string(), args };
        state(|s| s.calls.push(call.clone()));
        // the handler is taken out while it runs: it may fire signals, which may make more calls
        let handler = ON_CALL.with(|slot| slot.borrow_mut().take());
        let result = match handler {
            Some(mut handler) => {
                let result = handler(&call);
                ON_CALL.with(|slot| {
                    let mut slot = slot.borrow_mut();
                    if slot.is_none() {
                        *slot = Some(handler);
                    }
                });
                result
            }
            None => Ok(Value::Undefined),
        };
        answer(result)
    }

    pub(crate) fn get(object: i32, property: &str) -> i64 {
        answer(Ok(super::property(Object(object), property)))
    }

    pub(crate) fn set(object: i32, property: &str, value: &[u8]) -> i64 {
        let key = (object, property.to_string());
        if let Some(error) = state(|s| s.refused.get(&key).cloned()) {
            return answer(Err(error));
        }
        let value = cbor::decode(value);
        state(|s| s.properties.insert(key, value));
        0
    }

    pub(crate) fn connect(object: i32, signal: &str) -> i32 {
        state(|s| {
            if !s.signals.contains(&(object, signal.to_string())) {
                return 0;
            }
            let connection = s.next_connection;
            s.next_connection += 1;
            s.connections.insert(connection, (object, signal.to_string()));
            connection
        })
    }

    pub(crate) fn disconnect(connection: i32) {
        state(|s| {
            s.connections.remove(&connection);
        });
    }

    pub(crate) fn release(object: i32) {
        state(|s| s.released.push(Object(object)));
    }

    pub(crate) fn log(level: i32, text: &str) {
        state(|s| s.log.push((level, text.to_string())));
    }
}
