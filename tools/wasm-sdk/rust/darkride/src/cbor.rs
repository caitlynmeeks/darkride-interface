//
//  cbor.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The values a script and the host exchange, and their CBOR form.
//

/// A value as it crosses between a script and the host.
#[derive(Debug, Clone, PartialEq)]
pub enum Value {
    Undefined,
    Null,
    Bool(bool),
    Int(i64),
    Float(f64),
    Text(String),
    Bytes(Vec<u8>),
    Array(Vec<Value>),
    /// Key, value pairs in the order given (an object's properties).
    Map(Vec<(Value, Value)>),
    /// One of the engine's objects, by its handle.
    Object(i32),
    /// A function of this script, by its id.
    Callback(i32),
}

impl Default for Value {
    fn default() -> Value {
        Value::Undefined
    }
}

impl Value {
    /// A map from text keys.
    pub fn map<const N: usize>(pairs: [(&str, Value); N]) -> Value {
        Value::Map(pairs.into_iter().map(|(k, v)| (Value::Text(k.to_string()), v)).collect())
    }

    /// The value of a text key of a map; None when this is not a map or has no such key.
    pub fn get(&self, key: &str) -> Option<&Value> {
        match self {
            Value::Map(pairs) => pairs.iter().find(|(k, _)| matches!(k, Value::Text(t) if t == key)).map(|(_, v)| v),
            _ => None,
        }
    }

    /// The value as a number; 0 when it is not one.
    pub fn number(&self) -> f64 {
        match self {
            Value::Int(i) => *i as f64,
            Value::Float(f) => *f,
            Value::Bool(b) => *b as i32 as f64,
            _ => 0.0,
        }
    }

    /// The value as text; empty when it is not text.
    pub fn text(&self) -> &str {
        match self {
            Value::Text(t) => t,
            _ => "",
        }
    }

    /// The items of an array; empty when this is not one.
    pub fn items(&self) -> &[Value] {
        match self {
            Value::Array(items) => items,
            _ => &[],
        }
    }

    /// Null or undefined: what the host gives for a value it has none of.
    pub fn is_null(&self) -> bool {
        matches!(self, Value::Null | Value::Undefined)
    }

    pub fn truthy(&self) -> bool {
        match self {
            Value::Undefined | Value::Null => false,
            Value::Bool(b) => *b,
            Value::Int(i) => *i != 0,
            Value::Float(f) => *f != 0.0 && !f.is_nan(),
            Value::Text(t) => !t.is_empty(),
            _ => true,
        }
    }
}

impl From<bool> for Value { fn from(v: bool) -> Value { Value::Bool(v) } }
impl From<i32> for Value { fn from(v: i32) -> Value { Value::Int(v as i64) } }
impl From<i64> for Value { fn from(v: i64) -> Value { Value::Int(v) } }
impl From<u32> for Value { fn from(v: u32) -> Value { Value::Int(v as i64) } }
impl From<f64> for Value { fn from(v: f64) -> Value { Value::Float(v) } }
impl From<f32> for Value { fn from(v: f32) -> Value { Value::Float(v as f64) } }
impl From<&str> for Value { fn from(v: &str) -> Value { Value::Text(v.to_string()) } }
impl From<String> for Value { fn from(v: String) -> Value { Value::Text(v) } }
impl From<Vec<Value>> for Value { fn from(v: Vec<Value>) -> Value { Value::Array(v) } }
impl From<crate::Object> for Value { fn from(v: crate::Object) -> Value { Value::Object(v.0) } }
impl<T: Into<Value>> From<Option<T>> for Value {
    fn from(v: Option<T>) -> Value { v.map(Into::into).unwrap_or(Value::Null) }
}

// --- writing -----------------------------------------------------------------------------------------------------

fn head(out: &mut Vec<u8>, major: u8, value: u64) {
    let major = major << 5;
    if value < 24 {
        out.push(major | value as u8);
    } else if value <= 0xff {
        out.push(major | 24);
        out.push(value as u8);
    } else if value <= 0xffff {
        out.push(major | 25);
        out.extend_from_slice(&(value as u16).to_be_bytes());
    } else if value <= 0xffff_ffff {
        out.push(major | 26);
        out.extend_from_slice(&(value as u32).to_be_bytes());
    } else {
        out.push(major | 27);
        out.extend_from_slice(&value.to_be_bytes());
    }
}

fn text(out: &mut Vec<u8>, t: &str) {
    head(out, 3, t.len() as u64);
    out.extend_from_slice(t.as_bytes());
}

fn write(out: &mut Vec<u8>, value: &Value) {
    match value {
        Value::Undefined => out.push(0xf7),
        Value::Null => out.push(0xf6),
        Value::Bool(b) => out.push(if *b { 0xf5 } else { 0xf4 }),
        Value::Int(i) if *i >= 0 => head(out, 0, *i as u64),
        Value::Int(i) => head(out, 1, !(*i) as u64),
        Value::Float(f) => {
            out.push(0xfb);
            out.extend_from_slice(&f.to_be_bytes());
        }
        Value::Text(t) => text(out, t),
        Value::Bytes(b) => {
            head(out, 2, b.len() as u64);
            out.extend_from_slice(b);
        }
        Value::Array(items) => {
            head(out, 4, items.len() as u64);
            for item in items {
                write(out, item);
            }
        }
        Value::Map(pairs) => {
            head(out, 5, pairs.len() as u64);
            for (k, v) in pairs {
                write(out, k);
                write(out, v);
            }
        }
        Value::Object(handle) => {
            head(out, 5, 1);
            text(out, "@object");
            write(out, &Value::Int(*handle as i64));
        }
        Value::Callback(id) => {
            head(out, 5, 1);
            text(out, "@callback");
            write(out, &Value::Int(*id as i64));
        }
    }
}

pub fn encode(value: &Value) -> Vec<u8> {
    let mut out = Vec::with_capacity(64);
    write(&mut out, value);
    out
}

pub fn encode_array(items: &[Value]) -> Vec<u8> {
    let mut out = Vec::with_capacity(64);
    head(&mut out, 4, items.len() as u64);
    for item in items {
        write(&mut out, item);
    }
    out
}

// --- reading -----------------------------------------------------------------------------------------------------

struct Reader<'a> {
    bytes: &'a [u8],
    at: usize,
}

impl<'a> Reader<'a> {
    fn take(&mut self, n: usize) -> Option<&'a [u8]> {
        let end = self.at.checked_add(n)?;
        let slice = self.bytes.get(self.at..end)?;
        self.at = end;
        Some(slice)
    }

    fn argument(&mut self, info: u8) -> Option<u64> {
        Some(match info {
            0..=23 => info as u64,
            24 => self.take(1)?[0] as u64,
            25 => u16::from_be_bytes(self.take(2)?.try_into().ok()?) as u64,
            26 => u32::from_be_bytes(self.take(4)?.try_into().ok()?) as u64,
            27 => u64::from_be_bytes(self.take(8)?.try_into().ok()?),
            _ => return None,
        })
    }

    fn value(&mut self, depth: u32) -> Option<Value> {
        if depth > 128 {
            return None;
        }
        let first = self.take(1)?[0];
        let (major, info) = (first >> 5, first & 31);
        Some(match major {
            0 => {
                let n = self.argument(info)?;
                if n <= i64::MAX as u64 { Value::Int(n as i64) } else { Value::Float(n as f64) }
            }
            1 => {
                let n = self.argument(info)?;
                if n <= i64::MAX as u64 { Value::Int(-1 - n as i64) } else { Value::Float(-1.0 - n as f64) }
            }
            2 => {
                let n = usize::try_from(self.argument(info)?).ok()?;
                Value::Bytes(self.take(n)?.to_vec())
            }
            3 => {
                let n = usize::try_from(self.argument(info)?).ok()?;
                Value::Text(String::from_utf8_lossy(self.take(n)?).into_owned())
            }
            4 => {
                let n = usize::try_from(self.argument(info)?).ok()?;
                let mut items = Vec::with_capacity(n.min(1024));
                for _ in 0..n {
                    items.push(self.value(depth + 1)?);
                }
                Value::Array(items)
            }
            5 => {
                let n = usize::try_from(self.argument(info)?).ok()?;
                let mut pairs = Vec::with_capacity(n.min(1024));
                for _ in 0..n {
                    let k = self.value(depth + 1)?;
                    let v = self.value(depth + 1)?;
                    pairs.push((k, v));
                }
                // {"@object": handle, "@class"?: name} is one of the engine's objects, {"@callback": id} a
                // function of this script
                let map = Value::Map(pairs);
                if let Some(handle) = map.get("@object") {
                    Value::Object(handle.number() as i32)
                } else if let Some(id) = map.get("@callback") {
                    Value::Callback(id.number() as i32)
                } else {
                    map
                }
            }
            6 => {
                self.argument(info)?;
                self.value(depth + 1)?
            }
            _ => match info {
                20 => Value::Bool(false),
                21 => Value::Bool(true),
                22 => Value::Null,
                23 => Value::Undefined,
                25 => {
                    let h = u16::from_be_bytes(self.take(2)?.try_into().ok()?);
                    Value::Float(half(h))
                }
                26 => Value::Float(f32::from_be_bytes(self.take(4)?.try_into().ok()?) as f64),
                27 => Value::Float(f64::from_be_bytes(self.take(8)?.try_into().ok()?)),
                _ => return None,
            },
        })
    }
}

fn half(h: u16) -> f64 {
    let exponent = ((h >> 10) & 0x1f) as i32;
    let mantissa = (h & 0x3ff) as f64;
    let value = match exponent {
        0 => mantissa * 2f64.powi(-24),
        31 => if mantissa == 0.0 { f64::INFINITY } else { f64::NAN },
        _ => (mantissa + 1024.0) * 2f64.powi(exponent - 25),
    };
    if h & 0x8000 != 0 { -value } else { value }
}

/// The value the bytes hold; Undefined when they are empty or malformed.
pub fn decode(bytes: &[u8]) -> Value {
    if bytes.is_empty() {
        return Value::Undefined;
    }
    Reader { bytes, at: 0 }.value(0).unwrap_or(Value::Undefined)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn round_trip(value: Value) {
        assert_eq!(decode(&encode(&value)), value, "{value:?}");
    }

    #[test]
    fn integers_take_the_shortest_head() {
        assert_eq!(encode(&Value::Int(0)), [0x00]);
        assert_eq!(encode(&Value::Int(23)), [0x17]);
        assert_eq!(encode(&Value::Int(24)), [0x18, 24]);
        assert_eq!(encode(&Value::Int(255)), [0x18, 0xff]);
        assert_eq!(encode(&Value::Int(256)), [0x19, 0x01, 0x00]);
        assert_eq!(encode(&Value::Int(65536)), [0x1a, 0x00, 0x01, 0x00, 0x00]);
        assert_eq!(encode(&Value::Int(1 << 32)), [0x1b, 0, 0, 0, 1, 0, 0, 0, 0]);
        assert_eq!(encode(&Value::Int(-1)), [0x20]);
        assert_eq!(encode(&Value::Int(-25)), [0x38, 24]);
        assert_eq!(encode(&Value::Int(-500)), [0x39, 0x01, 0xf3]);
        for i in [0, 1, 23, 24, 255, 256, 65535, 65536, u32::MAX as i64, 1 << 32, i64::MAX, -1, -24, -25, -256, -257, i64::MIN] {
            round_trip(Value::Int(i));
        }
    }

    #[test]
    fn simple_values_and_floats() {
        assert_eq!(encode(&Value::Bool(false)), [0xf4]);
        assert_eq!(encode(&Value::Bool(true)), [0xf5]);
        assert_eq!(encode(&Value::Null), [0xf6]);
        assert_eq!(encode(&Value::Undefined), [0xf7]);
        assert_eq!(encode(&Value::Float(1.5)), [0xfb, 0x3f, 0xf8, 0, 0, 0, 0, 0, 0]);
        for f in [0.0, -0.0, 1.5, -2.25, 1e300, f64::MIN_POSITIVE, f64::INFINITY, f64::NEG_INFINITY] {
            round_trip(Value::Float(f));
        }
        assert!(matches!(decode(&encode(&Value::Float(f64::NAN))), Value::Float(f) if f.is_nan()));
    }

    #[test]
    fn shorter_floats_from_the_host_are_read() {
        assert_eq!(decode(&[0xf9, 0x3c, 0x00]), Value::Float(1.0)); // half
        assert_eq!(decode(&[0xf9, 0xc0, 0x00]), Value::Float(-2.0));
        assert_eq!(decode(&[0xf9, 0x00, 0x01]), Value::Float(5.960464477539063e-8)); // the smallest half
        assert_eq!(decode(&[0xf9, 0x7c, 0x00]), Value::Float(f64::INFINITY));
        assert_eq!(decode(&[0xfa, 0x3f, 0xc0, 0x00, 0x00]), Value::Float(1.5)); // single
    }

    #[test]
    fn text_bytes_arrays_and_maps() {
        assert_eq!(encode(&Value::Text("a".into())), [0x61, b'a']);
        round_trip(Value::Text(String::new()));
        round_trip(Value::Text("ñandú 🌋".into()));
        round_trip(Value::Text("x".repeat(70_000)));
        round_trip(Value::Bytes(vec![0, 1, 2, 255]));
        round_trip(Value::Array(vec![]));
        round_trip(Value::Array(vec![Value::Int(1), Value::Text("two".into()), Value::Array(vec![Value::Null])]));
        let map = Value::map([("type", "Box".into()), ("size", Value::map([("x", 1.0.into())])), ("on", true.into())]);
        assert_eq!(map.get("type").unwrap().text(), "Box");
        assert_eq!(map.get("size").unwrap().get("x").unwrap().number(), 1.0);
        assert!(map.get("missing").is_none());
        round_trip(map);
        assert_eq!(encode_array(&[Value::Int(1), Value::Int(2)]), encode(&Value::Array(vec![Value::Int(1), Value::Int(2)])));
    }

    #[test]
    fn objects_and_functions_cross_as_marked_maps() {
        // {"@object": 7}
        assert_eq!(encode(&Value::Object(7)), [0xa1, 0x67, b'@', b'o', b'b', b'j', b'e', b'c', b't', 0x07]);
        round_trip(Value::Object(7));
        round_trip(Value::Callback(3));
        // the host adds the class's name: {"@object": 7, "@class": "Sound"}
        let mut with_class = vec![0xa2, 0x67];
        with_class.extend_from_slice(b"@object");
        with_class.push(0x07);
        with_class.push(0x66);
        with_class.extend_from_slice(b"@class");
        with_class.push(0x65);
        with_class.extend_from_slice(b"Sound");
        assert_eq!(decode(&with_class), Value::Object(7));
    }

    #[test]
    fn a_tag_is_skipped_and_its_value_kept() {
        assert_eq!(decode(&[0xc1, 0x18, 0x2a]), Value::Int(42)); // tag 1 on 42
    }

    #[test]
    fn malformed_bytes_are_undefined_never_a_panic() {
        assert_eq!(decode(&[]), Value::Undefined);
        assert_eq!(decode(&[0x18]), Value::Undefined); // a head without its byte
        assert_eq!(decode(&[0x62, b'a']), Value::Undefined); // text shorter than it says
        assert_eq!(decode(&[0x82, 0x01]), Value::Undefined); // an array missing an item
        assert_eq!(decode(&[0xa1, 0x61, b'k']), Value::Undefined); // a map missing a value
        assert_eq!(decode(&[0x9b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff]), Value::Undefined); // a huge count
        assert_eq!(decode(&[0x5b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff]), Value::Undefined);
        assert_eq!(decode(&[0x1c]), Value::Undefined); // a reserved head
        assert_eq!(decode(&[0x9f, 0x01, 0xff]), Value::Undefined); // indefinite length: the host never sends it
        assert_eq!(decode(&[0x81; 200]), Value::Undefined); // nested deeper than the limit
        for seed in 0..2000u32 {
            // any bytes at all
            let mut x = seed.wrapping_mul(2654435761).wrapping_add(1);
            let bytes: Vec<u8> = (0..(seed % 40)).map(|_| { x ^= x << 13; x ^= x >> 17; x ^= x << 5; x as u8 }).collect();
            let _ = decode(&bytes);
        }
    }

    #[test]
    fn values_read_as_numbers_text_and_flags() {
        assert_eq!(Value::Int(3).number(), 3.0);
        assert_eq!(Value::Bool(true).number(), 1.0);
        assert_eq!(Value::Text("3".into()).number(), 0.0);
        assert_eq!(Value::Int(3).text(), "");
        assert!(Value::Null.is_null() && Value::Undefined.is_null() && !Value::Int(0).is_null());
        assert!(!Value::Int(0).truthy() && !Value::Float(f64::NAN).truthy() && !Value::Text(String::new()).truthy());
        assert!(Value::Text("0".into()).truthy() && Value::Array(vec![]).truthy());
        assert_eq!(Value::from(None::<i32>), Value::Null);
        assert_eq!(Value::from(Some("a")), Value::Text("a".into()));
        assert_eq!(Value::Int(1).items().len(), 0);
    }
}
