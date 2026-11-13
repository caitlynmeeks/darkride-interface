//
//  host.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The host's functions (the imports from module "darkride", ABI version 1; tools/wasm-sdk/c/darkride.h is the
//  reference). In a script they are the engine's; in a test on the developer's computer they are the stand-in
//  host of `darkride::testing`.
//

use crate::memory;

#[cfg(target_arch = "wasm32")]
mod imports {
    #[link(wasm_import_module = "darkride")]
    extern "C" {
        #[link_name = "version"]
        fn dr_version() -> i32;
        #[link_name = "globals"]
        fn dr_globals() -> i64;
        #[link_name = "call"]
        fn dr_call(object: i32, method: *const u8, method_length: i32, args: *const u8, args_length: i32) -> i64;
        #[link_name = "get"]
        fn dr_get(object: i32, property: *const u8, property_length: i32) -> i64;
        #[link_name = "set"]
        fn dr_set(object: i32, property: *const u8, property_length: i32, value: *const u8, value_length: i32) -> i64;
        #[link_name = "connect"]
        fn dr_connect(object: i32, signal: *const u8, signal_length: i32) -> i32;
        #[link_name = "disconnect"]
        fn dr_disconnect(connection: i32);
        #[link_name = "release"]
        fn dr_release(object: i32);
        #[link_name = "log"]
        fn dr_log(level: i32, text: *const u8, length: i32);
    }

    pub(crate) fn version() -> i32 {
        unsafe { dr_version() }
    }
    pub(crate) fn globals() -> i64 {
        unsafe { dr_globals() }
    }
    pub(crate) fn call(object: i32, method: &str, args: &[u8]) -> i64 {
        unsafe { dr_call(object, method.as_ptr(), method.len() as i32, args.as_ptr(), args.len() as i32) }
    }
    pub(crate) fn get(object: i32, property: &str) -> i64 {
        unsafe { dr_get(object, property.as_ptr(), property.len() as i32) }
    }
    pub(crate) fn set(object: i32, property: &str, value: &[u8]) -> i64 {
        unsafe { dr_set(object, property.as_ptr(), property.len() as i32, value.as_ptr(), value.len() as i32) }
    }
    pub(crate) fn connect(object: i32, signal: &str) -> i32 {
        unsafe { dr_connect(object, signal.as_ptr(), signal.len() as i32) }
    }
    pub(crate) fn disconnect(connection: i32) {
        unsafe { dr_disconnect(connection) }
    }
    pub(crate) fn release(object: i32) {
        unsafe { dr_release(object) }
    }
    pub(crate) fn log(level: i32, text: &str) {
        unsafe { dr_log(level, text.as_ptr(), text.len() as i32) }
    }
}

#[cfg(not(target_arch = "wasm32"))]
use crate::testing::imports;

pub(crate) fn version() -> i32 {
    imports::version()
}

pub(crate) fn globals() -> Vec<u8> {
    memory::take_packed(imports::globals())
}

pub(crate) fn call(object: i32, method: &str, args: &[u8]) -> Vec<u8> {
    memory::take_packed(imports::call(object, method, args))
}

pub(crate) fn get(object: i32, property: &str) -> Vec<u8> {
    memory::take_packed(imports::get(object, property))
}

pub(crate) fn set(object: i32, property: &str, value: &[u8]) -> Vec<u8> {
    memory::take_packed(imports::set(object, property, value))
}

pub(crate) fn connect(object: i32, signal: &str) -> i32 {
    imports::connect(object, signal)
}

pub(crate) fn disconnect(connection: i32) {
    imports::disconnect(connection)
}

pub(crate) fn release(object: i32) {
    imports::release(object)
}

pub(crate) fn log(level: i32, text: &str) {
    imports::log(level, text)
}
