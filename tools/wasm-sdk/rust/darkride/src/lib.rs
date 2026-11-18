//
//  lib.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

//! Darkride scripts in Rust.
//!
//! A script is a library crate built for `wasm32-wasip1` as a `cdylib`; Darkride runs the `.wasm` file as it runs
//! a JavaScript script, under the same rules. This crate is the script's side of the scripting host interface
//! (ABI version 1): [`Object`] is a handle to one of the engine's objects (`MyAvatar`, `Entities`, ...),
//! [`Value`] is anything that crosses between the script and the engine, closures receive signals and callbacks,
//! and [`script!`] names the script's start and stop functions. A script attached to an entity is a type with
//! [`EntityScript`], named by [`entity_script!`].
//!
//! The typed API, per place a script runs: [`api`] for a visitor's client (a visitor's own scripts and a world's
//! entity scripts there), [`agent`] for an agent (a world's persistent scripts, a resident's body) and
//! [`entity_server`] for the entity script server (a world's entities' `serverScripts`). The objects the places
//! share are one definition.
//!
//! ```no_run
//! use darkride::{global, print};
//!
//! fn start() {
//!     let script = global("Script").unwrap();
//!     script.connect("update", |args| {
//!         let seconds = args[0].number();
//!         print!("a frame of {seconds:.3} s");
//!     });
//! }
//! darkride::script!(start);
//! ```
//!
//! A panic in a script is written to the script log with its file and line.
//!
//! On the developer's own computer (any target but wasm32) the engine is replaced by the stand-in of
//! [`testing`], so a script's logic can be tested with `cargo test`, without a client.

pub mod agent;
pub mod api;
mod cbor;
mod convert;
mod entity;
pub mod entity_server;
mod host;
mod memory;
mod properties;
mod types;
mod vec3;

#[cfg(not(target_arch = "wasm32"))]
pub mod testing;

use std::cell::RefCell;
use std::collections::HashMap;
use std::fmt;
use std::panic::Location;

pub use cbor::Value;
pub use convert::{argument, list, FromHost, Quat};
#[doc(hidden)]
pub use entity::{__entity_call, __entity_has, __entity_load, __entity_remote, __entity_unload};
pub use entity::EntityScript;
pub use properties::EntityProperties;
pub use types::{Collision, Color, PickRay, PointerEvent, Pose, RayToAvatarIntersectionResult, RayToEntityIntersectionResult, Vec2};
pub use vec3::Vec3;

/// The version of the host interface this crate speaks.
pub const ABI_VERSION: i32 = 1;

/// What the host refused or threw: the type's name ("Error", "TypeError", ...) and the message.
#[derive(Debug, Clone, PartialEq)]
pub struct Error {
    pub kind: String,
    pub message: String,
}

impl Error {
    pub fn new(kind: &str, message: &str) -> Error {
        Error { kind: kind.to_string(), message: message.to_string() }
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        write!(f, "{}: {}", self.kind, self.message)
    }
}

impl std::error::Error for Error {}

pub type Result<T> = std::result::Result<T, Error>;

/// A result from the host: an `{"@error": ...}` record becomes an `Err`.
fn result(bytes: Vec<u8>) -> Result<Value> {
    if bytes.is_empty() {
        return Ok(Value::Undefined);
    }
    let value = cbor::decode(&bytes);
    if let Some(record) = value.get("@error") {
        return Err(Error {
            kind: record.get("type").map(|v| v.text().to_string()).unwrap_or_else(|| "Error".into()),
            message: record.get("message").map(|v| v.text().to_string()).unwrap_or_default(),
        });
    }
    Ok(value)
}

// --- logging -----------------------------------------------------------------------------------------------------

/// The script log's levels.
pub mod level {
    pub const PRINT: i32 = 0;
    pub const INFO: i32 = 1;
    pub const WARNING: i32 = 2;
    pub const ERROR: i32 = 3;
    pub const DEBUG: i32 = 4;
}

pub fn log(level: i32, text: &str) {
    host::log(level, text)
}

/// A line in the script log, as JavaScript's print(). The macro [`print!`] formats one.
pub fn print(text: &str) {
    log(level::PRINT, text)
}

pub fn warn(text: &str) {
    log(level::WARNING, text)
}

pub fn error(text: &str) {
    log(level::ERROR, text)
}

/// A formatted line in the script log: `darkride::print!("at {x:.2}")`.
#[macro_export]
macro_rules! print {
    ($($arg:tt)*) => { $crate::print(&format!($($arg)*)) };
}

/// The line a panic writes to the script log.
#[cfg_attr(not(any(target_arch = "wasm32", test)), allow(dead_code))]
fn panic_line(location: Option<(&str, u32, u32)>, message: &str) -> String {
    match location {
        Some((file, line, column)) => format!("panic at {file}:{line}:{column}: {message}"),
        None => format!("panic: {message}"),
    }
}

/// From here on a panic is written to the script log with its file and line. (Only in a script: a test on the
/// developer's computer keeps Rust's own panic output.)
fn log_panics() {
    #[cfg(target_arch = "wasm32")]
    {
        static ONCE: std::sync::Once = std::sync::Once::new();
        ONCE.call_once(|| {
            std::panic::set_hook(Box::new(|info| {
                let location = info.location().map(|l| (l.file(), l.line(), l.column()));
                error(&panic_line(location, info.payload_as_str().unwrap_or("")));
            }));
        });
    }
}

// --- objects -------------------------------------------------------------------------------------------------------

thread_local! {
    static GLOBALS: RefCell<Option<HashMap<String, i32>>> = const { RefCell::new(None) };
    static SIGNALS: RefCell<HashMap<i32, Slot<Box<dyn FnMut(&[Value])>>>> = RefCell::new(HashMap::new());
    static CALLBACKS: RefCell<HashMap<i32, Slot<Callback>>> = RefCell::new(HashMap::new());
    static NEXT_CALLBACK: RefCell<i32> = const { RefCell::new(1) };
}

/// A handler the host may call. It is taken out of its table while it runs, so that it may connect, disconnect
/// and register others (itself too); `dropped` says it was disconnected or forgotten meanwhile.
enum Slot<F> {
    Idle(F),
    Running { dropped: bool },
}

enum Callback {
    Once(Box<dyn FnOnce(&[Value]) -> Value>),
    Many(Box<dyn FnMut(&[Value]) -> Value>),
}

/// A handle to one of the engine's objects. Copying it copies the handle, not the object.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct Object(pub i32);

/// One of the script's globals by name ("Script", "MyAvatar", "Entities", ...); None when this script has none of
/// that name.
pub fn global(name: &str) -> Option<Object> {
    GLOBALS.with(|globals| {
        let mut globals = globals.borrow_mut();
        let globals = globals.get_or_insert_with(|| {
            let mut handles = HashMap::new();
            if let Value::Map(pairs) = cbor::decode(&host::globals()) {
                for (key, value) in pairs {
                    handles.insert(key.text().to_string(), value.number() as i32);
                }
            }
            handles
        });
        globals.get(name).copied().filter(|handle| *handle != 0).map(Object)
    })
}

impl Object {
    /// Calls one of the object's methods.
    pub fn call(&self, method: &str, args: &[Value]) -> Result<Value> {
        result(host::call(self.0, method, &cbor::encode_array(args)))
    }

    /// Reads one of the object's properties.
    pub fn get(&self, property: &str) -> Result<Value> {
        result(host::get(self.0, property))
    }

    /// Writes one of the object's properties.
    pub fn set(&self, property: &str, value: impl Into<Value>) -> Result<()> {
        result(host::set(self.0, property, &cbor::encode(&value.into()))).map(|_| ())
    }

    /// Runs `handler` each time the signal fires, with the signal's arguments, until the connection is
    /// disconnected. None when the object has no such signal. (A signal that fires again while its handler is
    /// still running is not delivered a second time into that handler.)
    pub fn connect(&self, signal: &str, handler: impl FnMut(&[Value]) + 'static) -> Option<Connection> {
        let connection = host::connect(self.0, signal);
        if connection == 0 {
            return None;
        }
        SIGNALS.with(|signals| signals.borrow_mut().insert(connection, Slot::Idle(Box::new(handler))));
        Some(Connection(connection))
    }

    /// Tells the host this handle is no longer used (objects a call returned; not needed for globals).
    pub fn release(self) {
        host::release(self.0)
    }

    /// A call made for its effect: a failure is written to the script log as a warning with the script's file and
    /// line, and the result is Undefined then.
    #[track_caller]
    pub fn run(&self, method: &str, args: &[Value]) -> Value {
        match self.call(method, args) {
            Ok(value) => value,
            Err(e) => {
                warn(&format!("{}: {method}: {e}", place(Location::caller())));
                Value::Undefined
            }
        }
    }

    /// A property write whose failure is written to the script log as a warning with the script's file and line.
    #[track_caller]
    pub fn put(&self, property: &str, value: impl Into<Value>) {
        if let Err(e) = self.set(property, value) {
            warn(&format!("{}: {property} =: {e}", place(Location::caller())));
        }
    }

    /// A property read as a vector; zero when it is not one.
    pub fn vec3(&self, property: &str) -> Vec3 {
        self.get(property).ok().as_ref().and_then(Vec3::from_value).unwrap_or_default()
    }

    /// A property read as a number; 0 when it is not one.
    pub fn number(&self, property: &str) -> f64 {
        self.get(property).map(|v| v.number()).unwrap_or(0.0)
    }

    /// A property read as a flag; false when it is not one.
    pub fn flag(&self, property: &str) -> bool {
        self.get(property).map(|v| v.truthy()).unwrap_or(false)
    }

    /// A property read as text; empty when it is not text.
    pub fn text(&self, property: &str) -> String {
        self.get(property).map(|v| v.text().to_string()).unwrap_or_default()
    }
}

/// For a typed call made for its effect, or whose failure the script can live with:
/// `MyAvatar::set_motor_velocity(v).or_log()`, `let feet = MyAvatar::feet_position().or_log();`.
pub trait OrLog<T> {
    /// The call's result; a failure is written to the script log as a warning with the script's file and line,
    /// and the type's empty value (0, false, "", zero) is the result then.
    fn or_log(self) -> T;
}

impl<T: Default> OrLog<T> for Result<T> {
    #[track_caller]
    fn or_log(self) -> T {
        match self {
            Ok(value) => value,
            Err(e) => {
                warn(&format!("{}: {e}", place(Location::caller())));
                T::default()
            }
        }
    }
}

fn place(location: &Location) -> String {
    format!("{}:{}", location.file(), location.line())
}

impl Value {
    /// The engine object this value is a handle to; None when it is not one.
    pub fn object(&self) -> Option<Object> {
        match self {
            Value::Object(handle) if *handle != 0 => Some(Object(*handle)),
            _ => None,
        }
    }
}

/// A signal's connection to a handler of this script.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct Connection(pub i32);

impl Connection {
    /// Ends the connection; its handler is dropped (after it returns, when it is the one running).
    pub fn disconnect(self) {
        host::disconnect(self.0);
        let handler = SIGNALS.with(|signals| {
            let mut signals = signals.borrow_mut();
            match signals.get_mut(&self.0) {
                Some(Slot::Running { dropped }) => {
                    *dropped = true;
                    None
                }
                Some(Slot::Idle(_)) => signals.remove(&self.0),
                None => None,
            }
        });
        drop(handler); // outside the table's borrow: what the handler owned may itself disconnect
    }
}

// --- functions of this script given to the host --------------------------------------------------------------------

/// A function of this script as a value to pass to the host (a timer's function, a request's callback): called
/// at most once, then forgotten.
pub fn callback_once(f: impl FnOnce(&[Value]) + 'static) -> Value {
    register(Callback::Once(Box::new(move |args| {
        f(args);
        Value::Undefined
    })))
}

/// As [`callback_once`], for a function the host may call many times (an interval's function); it stays until
/// [`forget_callback`].
pub fn callback(mut f: impl FnMut(&[Value]) + 'static) -> Value {
    register(Callback::Many(Box::new(move |args| {
        f(args);
        Value::Undefined
    })))
}

/// As [`callback`], for a function whose result the host uses (a filter, a comparison).
pub fn callback_returning(f: impl FnMut(&[Value]) -> Value + 'static) -> Value {
    register(Callback::Many(Box::new(f)))
}

fn register(callback: Callback) -> Value {
    let id = NEXT_CALLBACK.with(|next| {
        let mut next = next.borrow_mut();
        let id = *next;
        *next += 1;
        id
    });
    CALLBACKS.with(|callbacks| callbacks.borrow_mut().insert(id, Slot::Idle(callback)));
    Value::Callback(id)
}

/// Drops a function given to the host with [`callback`] (after it returns, when it is the one running).
pub fn forget_callback(value: &Value) {
    let Value::Callback(id) = value else { return };
    let callback = CALLBACKS.with(|callbacks| {
        let mut callbacks = callbacks.borrow_mut();
        match callbacks.get_mut(id) {
            Some(Slot::Running { dropped }) => {
                *dropped = true;
                None
            }
            Some(Slot::Idle(_)) => callbacks.remove(id),
            None => None,
        }
    });
    drop(callback);
}

fn no_script_global() -> Error {
    Error::new("Error", "this script has no Script global")
}

/// Script.setTimeout: `f` once, `milliseconds` from now. The result is the timer, for [`clear_timeout`].
pub fn set_timeout(milliseconds: u32, f: impl FnOnce() + 'static) -> Result<Value> {
    let script = global("Script").ok_or_else(no_script_global)?;
    script.call("setTimeout", &[callback_once(move |_| f()), Value::Int(milliseconds as i64)])
}

/// Script.clearTimeout.
pub fn clear_timeout(timer: &Value) -> Result<()> {
    let script = global("Script").ok_or_else(no_script_global)?;
    script.call("clearTimeout", &[timer.clone()]).map(|_| ())
}

/// Milliseconds since 1970, as JavaScript's Date.now().
pub fn now_ms() -> f64 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs_f64() * 1000.0).unwrap_or(0.0)
}

// --- what the host calls -----------------------------------------------------------------------------------------

#[doc(hidden)]
pub fn __start(start: fn()) {
    log_panics();
    let host = host::version();
    if host != ABI_VERSION {
        error(&format!("the host speaks ABI {host}, this script expects {ABI_VERSION}"));
        return;
    }
    start();
}

#[doc(hidden)]
pub fn __stop(stop: fn()) {
    stop();
}

/// The arguments the host placed for a signal or a callback: a CBOR array, taken.
fn arguments(pointer: u32, length: i32) -> Vec<Value> {
    match cbor::decode(&memory::take(pointer, length.max(0) as usize)) {
        Value::Array(items) => items,
        _ => Vec::new(),
    }
}

// Each entry point is a plain function with a thin exported wrapper: the stand-in engine of `testing` calls the
// plain one, so that a failed assertion inside a script's handler fails the test (a panic cannot pass through
// an exported function).

/// The host asks for `size` bytes of the module's memory, to place arguments or a result in.
#[export_name = "alloc"]
pub extern "C" fn darkride_alloc(size: i32) -> u32 {
    alloc(size)
}

pub(crate) fn alloc(size: i32) -> u32 {
    memory::alloc(size.max(0) as usize)
}

/// A signal this script connected to has fired.
#[export_name = "on_signal"]
pub extern "C" fn darkride_on_signal(connection: i32, pointer: u32, length: i32) {
    on_signal(connection, pointer, length)
}

pub(crate) fn on_signal(connection: i32, pointer: u32, length: i32) {
    let args = arguments(pointer, length);
    let handler = SIGNALS.with(|signals| {
        let mut signals = signals.borrow_mut();
        match signals.get_mut(&connection) {
            Some(slot @ Slot::Idle(_)) => match std::mem::replace(slot, Slot::Running { dropped: false }) {
                Slot::Idle(handler) => Some(handler),
                Slot::Running { .. } => None,
            },
            _ => None,
        }
    });
    let Some(mut handler) = handler else { return };
    handler(&args);
    let kept = SIGNALS.with(|signals| {
        let mut signals = signals.borrow_mut();
        match signals.remove(&connection) {
            Some(Slot::Running { dropped: false }) => {
                signals.insert(connection, Slot::Idle(handler));
                None
            }
            _ => Some(handler),
        }
    });
    drop(kept);
}

fn run_callback(id: i32, args: &[Value]) -> Value {
    let callback = CALLBACKS.with(|callbacks| {
        let mut callbacks = callbacks.borrow_mut();
        match callbacks.remove(&id) {
            Some(Slot::Idle(callback)) => {
                if matches!(callback, Callback::Many(_)) {
                    callbacks.insert(id, Slot::Running { dropped: false });
                }
                Some(callback)
            }
            Some(running) => {
                callbacks.insert(id, running);
                None
            }
            None => None,
        }
    });
    match callback {
        Some(Callback::Once(f)) => f(args),
        Some(Callback::Many(mut f)) => {
            let value = f(args);
            let kept = CALLBACKS.with(|callbacks| {
                let mut callbacks = callbacks.borrow_mut();
                match callbacks.remove(&id) {
                    Some(Slot::Running { dropped: false }) => {
                        callbacks.insert(id, Slot::Idle(Callback::Many(f)));
                        None
                    }
                    _ => Some(f),
                }
            });
            drop(kept);
            value
        }
        None => Value::Undefined,
    }
}

/// The host calls a function this script gave it, and uses no result.
#[export_name = "on_callback"]
pub extern "C" fn darkride_on_callback(id: i32, pointer: u32, length: i32) {
    on_callback(id, pointer, length)
}

pub(crate) fn on_callback(id: i32, pointer: u32, length: i32) {
    let args = arguments(pointer, length);
    run_callback(id, &args);
}

/// The host calls a function this script gave it, and reads its result.
#[export_name = "call_callback"]
pub extern "C" fn darkride_call_callback(id: i32, pointer: u32, length: i32) -> i64 {
    call_callback(id, pointer, length)
}

pub(crate) fn call_callback(id: i32, pointer: u32, length: i32) -> i64 {
    let args = arguments(pointer, length);
    match run_callback(id, &args) {
        Value::Undefined => 0,
        value => memory::lend(cbor::encode(&value)),
    }
}

/// Names the script's start function, and its stop function when it has one:
/// `darkride::script!(start);` or `darkride::script!(start, stop);`
#[macro_export]
macro_rules! script {
    ($start:path) => {
        #[export_name = "script_start"]
        pub extern "C" fn __darkride_script_start() {
            $crate::__start($start);
        }
    };
    ($start:path, $stop:path) => {
        $crate::script!($start);
        #[export_name = "script_stop"]
        pub extern "C" fn __darkride_script_stop() {
            $crate::__stop($stop);
        }
    };
}

#[cfg(not(target_arch = "wasm32"))]
pub(crate) fn reset() {
    GLOBALS.with(|globals| *globals.borrow_mut() = None);
    let signals = SIGNALS.with(|signals| std::mem::take(&mut *signals.borrow_mut()));
    drop(signals);
    let callbacks = CALLBACKS.with(|callbacks| std::mem::take(&mut *callbacks.borrow_mut()));
    drop(callbacks);
    NEXT_CALLBACK.with(|next| *next.borrow_mut() = 1);
    entity::reset();
    memory::reset();
}

#[cfg(test)]
mod tests {
    #[test]
    fn a_panic_line_names_file_and_line() {
        assert_eq!(super::panic_line(Some(("src/lib.rs", 12, 5)), "no rail"), "panic at src/lib.rs:12:5: no rail");
        assert_eq!(super::panic_line(None, "no rail"), "panic: no rail");
    }
}
