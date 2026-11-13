//
//  convert.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  What a call into the engine answers with, as a Rust type. The typed API (api.rs, generated) uses it.
//

use crate::{Object, Value, Vec3};

/// A Rust type read from a value the host gave. A value of another kind reads as the type's empty value (0, false,
/// "", zero), as the untyped readers of `Value` do.
pub trait FromHost: Sized {
    fn from_host(value: Value) -> Self;
}

impl FromHost for Value {
    fn from_host(value: Value) -> Value {
        value
    }
}

impl FromHost for () {
    fn from_host(_: Value) {}
}

impl FromHost for bool {
    fn from_host(value: Value) -> bool {
        value.truthy()
    }
}

impl FromHost for f64 {
    fn from_host(value: Value) -> f64 {
        value.number()
    }
}

impl FromHost for i32 {
    fn from_host(value: Value) -> i32 {
        value.number() as i32
    }
}

impl FromHost for u32 {
    fn from_host(value: Value) -> u32 {
        value.number() as u32
    }
}

impl FromHost for i64 {
    fn from_host(value: Value) -> i64 {
        match value {
            Value::Int(i) => i,
            other => other.number() as i64,
        }
    }
}

impl FromHost for String {
    fn from_host(value: Value) -> String {
        match value {
            Value::Text(text) => text,
            _ => String::new(),
        }
    }
}

impl FromHost for Vec3 {
    fn from_host(value: Value) -> Vec3 {
        Vec3::from_value(&value).unwrap_or_default()
    }
}

impl FromHost for Quat {
    fn from_host(value: Value) -> Quat {
        Quat::from_value(&value).unwrap_or_default()
    }
}

impl FromHost for Option<Object> {
    fn from_host(value: Value) -> Option<Object> {
        value.object()
    }
}

impl<T: FromHost> FromHost for Vec<T> {
    fn from_host(value: Value) -> Vec<T> {
        match value {
            Value::Array(items) => items.into_iter().map(T::from_host).collect(),
            _ => Vec::new(),
        }
    }
}

/// A signal's argument by its place, as a Rust type; the type's empty value when the signal gave fewer.
pub fn argument<T: FromHost>(args: &[Value], index: usize) -> T {
    T::from_host(args.get(index).cloned().unwrap_or(Value::Undefined))
}

/// A list of Rust values as one array value (`list(&["a", "b"])`, `list(&points)`).
pub fn list<T: Clone + Into<Value>>(items: &[T]) -> Value {
    Value::Array(items.iter().cloned().map(Into::into).collect())
}

/// A rotation, as the engine's `{x, y, z, w}`.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Quat {
    pub x: f64,
    pub y: f64,
    pub z: f64,
    pub w: f64,
}

impl Quat {
    /// No rotation.
    pub const IDENTITY: Quat = Quat { x: 0.0, y: 0.0, z: 0.0, w: 1.0 };

    pub const fn new(x: f64, y: f64, z: f64, w: f64) -> Quat {
        Quat { x, y, z, w }
    }

    /// A `{x, y, z, w}` value as a rotation; None when it is not one.
    pub fn from_value(value: &Value) -> Option<Quat> {
        Some(Quat {
            x: value.get("x")?.number(),
            y: value.get("y")?.number(),
            z: value.get("z")?.number(),
            w: value.get("w")?.number(),
        })
    }
}

impl Default for Quat {
    fn default() -> Quat {
        Quat::IDENTITY
    }
}

impl From<Quat> for Value {
    fn from(q: Quat) -> Value {
        Value::map([("x", q.x.into()), ("y", q.y.into()), ("z", q.z.into()), ("w", q.w.into())])
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn values_read_as_rust_types() {
        assert_eq!(i32::from_host(Value::Float(3.0)), 3);
        assert_eq!(i64::from_host(Value::Int(i64::MAX)), i64::MAX);
        assert_eq!(u32::from_host(Value::Int(7)), 7);
        assert_eq!(f64::from_host(Value::Int(2)), 2.0);
        assert!(bool::from_host(Value::Bool(true)) && !bool::from_host(Value::Null));
        assert_eq!(String::from_host(Value::Text("id".into())), "id");
        assert_eq!(String::from_host(Value::Null), "");
        assert_eq!(Vec3::from_host(Vec3::new(1.0, 2.0, 3.0).into()), Vec3::new(1.0, 2.0, 3.0));
        assert_eq!(Vec3::from_host(Value::Null), Vec3::ZERO);
        assert_eq!(Quat::from_host(Quat::new(0.0, 1.0, 0.0, 0.0).into()), Quat::new(0.0, 1.0, 0.0, 0.0));
        assert_eq!(Quat::from_host(Value::Null), Quat::IDENTITY);
        assert_eq!(Vec::<String>::from_host(Value::Array(vec!["a".into(), "b".into()])), ["a", "b"]);
        assert_eq!(Vec::<String>::from_host(Value::Null), Vec::<String>::new());
        assert_eq!(Option::<Object>::from_host(Value::Object(4)), Some(Object(4)));
        assert_eq!(Option::<Object>::from_host(Value::Null), None);
        assert_eq!(argument::<f64>(&[Value::Float(0.5)], 0), 0.5);
        assert_eq!(argument::<String>(&[Value::Float(0.5)], 1), "");
        assert_eq!(list(&["a", "b"]), Value::Array(vec!["a".into(), "b".into()]));
        assert_eq!(list(&[Vec3::UP]), Value::Array(vec![Vec3::UP.into()]));
    }
}
