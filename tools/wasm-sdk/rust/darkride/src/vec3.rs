//
//  vec3.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  A vector of three numbers, with its arithmetic done in the script (no call into the engine).
//

use crate::Value;

#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct Vec3 {
    pub x: f64,
    pub y: f64,
    pub z: f64,
}

impl Vec3 {
    pub const ZERO: Vec3 = Vec3::new(0.0, 0.0, 0.0);
    pub const UP: Vec3 = Vec3::new(0.0, 1.0, 0.0);

    pub const fn new(x: f64, y: f64, z: f64) -> Vec3 {
        Vec3 { x, y, z }
    }

    /// A `{x, y, z}` value as a vector; None when it is not one.
    pub fn from_value(value: &Value) -> Option<Vec3> {
        Some(Vec3 { x: value.get("x")?.number(), y: value.get("y")?.number(), z: value.get("z")?.number() })
    }

    pub fn dot(self, other: Vec3) -> f64 {
        self.x * other.x + self.y * other.y + self.z * other.z
    }

    pub fn cross(self, other: Vec3) -> Vec3 {
        Vec3::new(
            self.y * other.z - self.z * other.y,
            self.z * other.x - self.x * other.z,
            self.x * other.y - self.y * other.x,
        )
    }

    pub fn length(self) -> f64 {
        self.dot(self).sqrt()
    }

    pub fn distance(self, other: Vec3) -> f64 {
        (self - other).length()
    }

    /// The vector at length 1; zero stays zero.
    pub fn normalized(self) -> Vec3 {
        let length = self.length();
        if length > 0.0 {
            self * (1.0 / length)
        } else {
            self
        }
    }

    /// The point `t` of the way from this vector to the other (0 = this, 1 = the other).
    pub fn lerp(self, other: Vec3, t: f64) -> Vec3 {
        self * (1.0 - t) + other * t
    }

    /// The part across the ground (y = 0).
    pub fn horizontal(self) -> Vec3 {
        Vec3::new(self.x, 0.0, self.z)
    }
}

impl From<Vec3> for Value {
    fn from(v: Vec3) -> Value {
        Value::map([("x", Value::Float(v.x)), ("y", Value::Float(v.y)), ("z", Value::Float(v.z))])
    }
}

impl std::ops::Add for Vec3 {
    type Output = Vec3;
    fn add(self, other: Vec3) -> Vec3 {
        Vec3::new(self.x + other.x, self.y + other.y, self.z + other.z)
    }
}

impl std::ops::Sub for Vec3 {
    type Output = Vec3;
    fn sub(self, other: Vec3) -> Vec3 {
        Vec3::new(self.x - other.x, self.y - other.y, self.z - other.z)
    }
}

impl std::ops::Mul<f64> for Vec3 {
    type Output = Vec3;
    fn mul(self, factor: f64) -> Vec3 {
        Vec3::new(self.x * factor, self.y * factor, self.z * factor)
    }
}

impl std::ops::Neg for Vec3 {
    type Output = Vec3;
    fn neg(self) -> Vec3 {
        Vec3::new(-self.x, -self.y, -self.z)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn arithmetic() {
        let a = Vec3::new(1.0, 2.0, 3.0);
        let b = Vec3::new(4.0, -5.0, 6.0);
        assert_eq!(a + b, Vec3::new(5.0, -3.0, 9.0));
        assert_eq!(a - b, Vec3::new(-3.0, 7.0, -3.0));
        assert_eq!(a * 2.0, Vec3::new(2.0, 4.0, 6.0));
        assert_eq!(-a, Vec3::new(-1.0, -2.0, -3.0));
        assert_eq!(a.dot(b), 12.0);
        assert_eq!(Vec3::new(1.0, 0.0, 0.0).cross(Vec3::UP), Vec3::new(0.0, 0.0, 1.0));
        assert_eq!(Vec3::new(3.0, 4.0, 0.0).length(), 5.0);
        assert_eq!(Vec3::new(3.0, 4.0, 0.0).distance(Vec3::ZERO), 5.0);
        assert_eq!(Vec3::new(0.0, 0.0, 9.0).normalized(), Vec3::new(0.0, 0.0, 1.0));
        assert_eq!(Vec3::ZERO.normalized(), Vec3::ZERO);
        assert_eq!(a.lerp(b, 0.0), a);
        assert_eq!(a.lerp(b, 1.0), b);
        assert_eq!(a.horizontal(), Vec3::new(1.0, 0.0, 3.0));
    }

    #[test]
    fn to_and_from_a_value() {
        let v = Vec3::new(1.0, 2.5, -3.0);
        assert_eq!(Vec3::from_value(&v.into()), Some(v));
        // integers, as the host sends whole numbers
        assert_eq!(Vec3::from_value(&Value::map([("x", 1.into()), ("y", 2.into()), ("z", 3.into())])), Some(Vec3::new(1.0, 2.0, 3.0)));
        assert_eq!(Vec3::from_value(&Value::map([("x", 1.into()), ("y", 2.into())])), None);
        assert_eq!(Vec3::from_value(&Value::Int(1)), None);
    }
}
