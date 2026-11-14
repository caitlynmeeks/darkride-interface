//
//  types.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The engine's small record types a script meets most (a pick ray, what a ray hit, a collision, a pointer event, a
//  controller pose), as Rust structs with the engine's field names in snake case. The typed API (api.rs,
//  generated) uses them; a field the engine did not give reads as its empty value.
//

use crate::{FromHost, Quat, Value, Vec3};

fn number(value: &Value, key: &str) -> f64 {
    value.get(key).map(|v| v.number()).unwrap_or(0.0)
}

fn flag(value: &Value, key: &str) -> bool {
    value.get(key).map(|v| v.truthy()).unwrap_or(false)
}

fn text(value: &Value, key: &str) -> String {
    value.get(key).map(|v| v.text().to_string()).unwrap_or_default()
}

fn vec3(value: &Value, key: &str) -> Vec3 {
    value.get(key).and_then(Vec3::from_value).unwrap_or_default()
}

fn any(value: &Value, key: &str) -> Value {
    value.get(key).cloned().unwrap_or(Value::Undefined)
}

/// A vector of two numbers, as the engine's `{x, y}`.
#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct Vec2 {
    pub x: f64,
    pub y: f64,
}

impl Vec2 {
    pub const fn new(x: f64, y: f64) -> Vec2 {
        Vec2 { x, y }
    }

    /// A `{x, y}` value as a vector; None when it is not one.
    pub fn from_value(value: &Value) -> Option<Vec2> {
        Some(Vec2 { x: value.get("x")?.number(), y: value.get("y")?.number() })
    }
}

impl From<Vec2> for Value {
    fn from(v: Vec2) -> Value {
        Value::map([("x", v.x.into()), ("y", v.y.into())])
    }
}

impl FromHost for Vec2 {
    fn from_host(value: Value) -> Vec2 {
        Vec2::from_value(&value).unwrap_or_default()
    }
}

/// A colour, as the engine's `{red, green, blue}`, each 0 to 255.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct Color {
    pub red: u8,
    pub green: u8,
    pub blue: u8,
}

impl Color {
    pub const fn new(red: u8, green: u8, blue: u8) -> Color {
        Color { red, green, blue }
    }

    /// A `{red, green, blue}` value as a colour; None when it is not one.
    pub fn from_value(value: &Value) -> Option<Color> {
        let part = |key: &str| Some(value.get(key)?.number().clamp(0.0, 255.0) as u8);
        Some(Color { red: part("red")?, green: part("green")?, blue: part("blue")? })
    }
}

impl From<Color> for Value {
    fn from(c: Color) -> Value {
        Value::map([("red", (c.red as i32).into()), ("green", (c.green as i32).into()), ("blue", (c.blue as i32).into())])
    }
}

impl FromHost for Color {
    fn from_host(value: Value) -> Color {
        Color::from_value(&value).unwrap_or_default()
    }
}

/// A ray to pick with: where it starts and the way it points.
#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct PickRay {
    pub origin: Vec3,
    pub direction: Vec3,
}

impl From<PickRay> for Value {
    fn from(ray: PickRay) -> Value {
        Value::map([("origin", ray.origin.into()), ("direction", ray.direction.into())])
    }
}

impl FromHost for PickRay {
    fn from_host(value: Value) -> PickRay {
        PickRay { origin: vec3(&value, "origin"), direction: vec3(&value, "direction") }
    }
}

/// What a ray hit among the entities (`Entities.findRayIntersection`).
#[derive(Debug, Clone, PartialEq, Default)]
pub struct RayToEntityIntersectionResult {
    /// Whether the ray hit an entity at all; the other fields mean something only then.
    pub intersects: bool,
    /// Whether the hit was tested against the entity's exact shape.
    pub accurate: bool,
    pub entity_id: String,
    /// Metres from the ray's origin.
    pub distance: f64,
    /// The side of the entity's box that was hit ("MIN_X_FACE", "MAX_Y_FACE", ...).
    pub face: String,
    /// The point that was hit.
    pub intersection: Vec3,
    pub surface_normal: Vec3,
    pub extra_info: Value,
}

impl FromHost for RayToEntityIntersectionResult {
    fn from_host(value: Value) -> Self {
        RayToEntityIntersectionResult {
            intersects: flag(&value, "intersects"),
            accurate: flag(&value, "accurate"),
            entity_id: text(&value, "entityID"),
            distance: number(&value, "distance"),
            face: text(&value, "face"),
            intersection: vec3(&value, "intersection"),
            surface_normal: vec3(&value, "surfaceNormal"),
            extra_info: any(&value, "extraInfo"),
        }
    }
}

/// What a ray hit among the avatars (`AvatarList.findRayIntersection`).
#[derive(Debug, Clone, PartialEq, Default)]
pub struct RayToAvatarIntersectionResult {
    /// Whether the ray hit an avatar at all; the other fields mean something only then.
    pub intersects: bool,
    pub avatar_id: String,
    /// Metres from the ray's origin.
    pub distance: f64,
    pub face: String,
    /// The point that was hit.
    pub intersection: Vec3,
    pub surface_normal: Vec3,
    /// The joint that was hit; -1 when none.
    pub joint_index: i32,
    pub extra_info: Value,
}

impl FromHost for RayToAvatarIntersectionResult {
    fn from_host(value: Value) -> Self {
        RayToAvatarIntersectionResult {
            intersects: flag(&value, "intersects"),
            avatar_id: text(&value, "avatarID"),
            distance: number(&value, "distance"),
            face: text(&value, "face"),
            intersection: vec3(&value, "intersection"),
            surface_normal: vec3(&value, "surfaceNormal"),
            joint_index: value.get("jointIndex").map(|v| v.number() as i32).unwrap_or(-1),
            extra_info: any(&value, "extraInfo"),
        }
    }
}

/// A collision between two entities, or an entity and an avatar (`Entities.collisionWithEntity`).
#[derive(Debug, Clone, PartialEq, Default)]
pub struct Collision {
    /// 0 when the contact starts, 1 while it goes on, 2 when it ends.
    pub kind: i32,
    pub id_a: String,
    pub id_b: String,
    /// How far the two overlap, as a vector.
    pub penetration: Vec3,
    pub contact_point: Vec3,
    pub velocity_change: Vec3,
}

impl Collision {
    pub const START: i32 = 0;
    pub const CONTINUE: i32 = 1;
    pub const END: i32 = 2;
}

impl FromHost for Collision {
    fn from_host(value: Value) -> Collision {
        Collision {
            kind: number(&value, "type") as i32,
            id_a: text(&value, "idA"),
            id_b: text(&value, "idB"),
            penetration: vec3(&value, "penetration"),
            contact_point: vec3(&value, "contactPoint"),
            velocity_change: vec3(&value, "velocityChange"),
        }
    }
}

/// A mouse, laser or stylus event on an entity or an overlay.
#[derive(Debug, Clone, PartialEq, Default)]
pub struct PointerEvent {
    /// "Press", "DoublePress", "Release" or "Move".
    pub kind: String,
    /// Which pointer: the mouse, or one of the lasers or styluses.
    pub id: u32,
    /// Where on the surface, in the surface's own two dimensions.
    pub pos_2d: Vec2,
    /// Where in the world.
    pub pos_3d: Vec3,
    pub normal: Vec3,
    pub direction: Vec3,
    /// The button this event is about: "None", "Primary", "Secondary" or "Tertiary".
    pub button: String,
    pub is_primary_held: bool,
    pub is_secondary_held: bool,
    pub is_tertiary_held: bool,
    pub keyboard_modifiers: u32,
}

impl FromHost for PointerEvent {
    fn from_host(value: Value) -> PointerEvent {
        PointerEvent {
            kind: text(&value, "type"),
            id: number(&value, "id") as u32,
            pos_2d: value.get("pos2D").and_then(Vec2::from_value).unwrap_or_default(),
            pos_3d: vec3(&value, "pos3D"),
            normal: vec3(&value, "normal"),
            direction: vec3(&value, "direction"),
            button: text(&value, "button"),
            is_primary_held: flag(&value, "isPrimaryHeld"),
            is_secondary_held: flag(&value, "isSecondaryHeld"),
            is_tertiary_held: flag(&value, "isTertiaryHeld"),
            keyboard_modifiers: number(&value, "keyboardModifiers") as u32,
        }
    }
}

impl From<PointerEvent> for Value {
    fn from(event: PointerEvent) -> Value {
        Value::map([
            ("type", event.kind.into()),
            ("id", event.id.into()),
            ("pos2D", event.pos_2d.into()),
            ("pos3D", event.pos_3d.into()),
            ("normal", event.normal.into()),
            ("direction", event.direction.into()),
            ("button", event.button.into()),
            ("isPrimaryHeld", event.is_primary_held.into()),
            ("isSecondaryHeld", event.is_secondary_held.into()),
            ("isTertiaryHeld", event.is_tertiary_held.into()),
            ("keyboardModifiers", event.keyboard_modifiers.into()),
        ])
    }
}

/// Where a controller or a tracked joint is and how it moves. The other fields mean something only when `valid`.
#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct Pose {
    pub valid: bool,
    pub translation: Vec3,
    pub rotation: Quat,
    pub velocity: Vec3,
    pub angular_velocity: Vec3,
}

impl FromHost for Pose {
    fn from_host(value: Value) -> Pose {
        Pose {
            valid: flag(&value, "valid"),
            translation: vec3(&value, "translation"),
            rotation: value.get("rotation").and_then(Quat::from_value).unwrap_or_default(),
            velocity: vec3(&value, "velocity"),
            angular_velocity: vec3(&value, "angularVelocity"),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_ray_hit_reads_by_the_engines_field_names() {
        let hit = RayToEntityIntersectionResult::from_host(Value::map([
            ("intersects", true.into()),
            ("accurate", true.into()),
            ("entityID", "{1}".into()),
            ("distance", 2.5.into()),
            ("face", "MAX_Y_FACE".into()),
            ("intersection", Vec3::new(1.0, 2.0, 3.0).into()),
            ("surfaceNormal", Vec3::UP.into()),
            ("extraInfo", Value::map([("subMeshIndex", 4.into())])),
        ]));
        assert!(hit.intersects && hit.accurate);
        assert_eq!((hit.entity_id.as_str(), hit.distance, hit.face.as_str()), ("{1}", 2.5, "MAX_Y_FACE"));
        assert_eq!((hit.intersection, hit.surface_normal), (Vec3::new(1.0, 2.0, 3.0), Vec3::UP));
        assert_eq!(hit.extra_info.get("subMeshIndex").map(|v| v.number()), Some(4.0));
        assert_eq!(RayToEntityIntersectionResult::from_host(Value::Null), RayToEntityIntersectionResult::default());
    }

    #[test]
    fn a_pick_ray_and_a_pointer_event_cross_both_ways() {
        let ray = PickRay { origin: Vec3::new(0.0, 1.0, 0.0), direction: Vec3::new(0.0, 0.0, -1.0) };
        assert_eq!(PickRay::from_host(ray.into()), ray);
        let event = PointerEvent {
            kind: "Press".into(),
            id: 1,
            pos_2d: Vec2::new(0.25, 0.5),
            pos_3d: Vec3::new(1.0, 2.0, 3.0),
            normal: Vec3::UP,
            direction: Vec3::new(0.0, -1.0, 0.0),
            button: "Primary".into(),
            is_primary_held: true,
            is_secondary_held: false,
            is_tertiary_held: false,
            keyboard_modifiers: 0,
        };
        assert_eq!(PointerEvent::from_host(event.clone().into()), event);
    }

    #[test]
    fn a_collision_and_a_pose_read() {
        let collision = Collision::from_host(Value::map([
            ("type", 2.into()),
            ("idA", "{a}".into()),
            ("idB", "{b}".into()),
            ("contactPoint", Vec3::new(1.0, 0.0, 0.0).into()),
        ]));
        assert_eq!((collision.kind, collision.id_a.as_str(), collision.id_b.as_str()), (Collision::END, "{a}", "{b}"));
        assert_eq!((collision.contact_point, collision.penetration), (Vec3::new(1.0, 0.0, 0.0), Vec3::ZERO));
        let pose = Pose::from_host(Value::map([("valid", false.into())]));
        assert!(!pose.valid && pose.rotation == Quat::IDENTITY);
        assert_eq!(RayToAvatarIntersectionResult::from_host(Value::Null).joint_index, -1);
    }
}
