#!/usr/bin/env python3
#
#  generate-api.py
#  tools/wasm-sdk/rust
#
#  Created by scripting on 2026-11-13.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
#  Writes the typed API from the engine's API list: the file Script.dumpApi writes
#  (tests-manual/wasm-scripting/dump-api.sh), which holds every global a script sees with its methods, properties,
#  signals and enums. One pass writes both
#      darkride/src/api.rs               the Rust API (darkride::api)
#      ../typescript/darkride.d.ts       the TypeScript definitions, for an editor's completion in JavaScript scripts
#  and, from the engine's own description of an entity's properties (entity_properties.py),
#      darkride/src/properties.rs        the Rust record of an entity's properties (darkride::EntityProperties)
#  with its TypeScript twin inside darkride.d.ts.
#
#      generate-api.py <client list .json> [<world-script list .json>] [--check]
#  --check writes nothing and exits 1 when a file in the tree differs from what the lists give now.
#  With the second list (the entity_client context: what a world's script may use), every member a world's script
#  does not have says so in its documentation.
#
#  Rust: one unit struct per global; a function per method, a reader (and a writer) per property, on_<signal> per
#  signal with the signal's arguments as the handler's typed arguments, an enum per enum. Rust has no overloads: of
#  several forms of one name the one with the fewest arguments keeps the name, the others add
#  _with_<the extra arguments>. A method whose name would be a signal's on_<signal> is call_<name>. A type this
#  file does not know crosses as a Value (TypeScript: any). Two members left with one name stop the run: name them
#  here.
#
import json
import os
import re
import sys

import entity_properties

HERE = os.path.dirname(os.path.abspath(__file__))
OUT_RUST = os.path.join(HERE, "darkride", "src", "api.rs")
OUT_TYPESCRIPT = os.path.join(HERE, "..", "typescript", "darkride.d.ts")

# C++ type -> (Rust argument type, how the argument becomes a Value, Rust result type, TypeScript type).
# No argument type: anything that becomes a Value. No result type: a Value.
INTO = "{}.into()"
TEXTS = "Value::Array({}.iter().map(|text| text.as_ref().into()).collect())"
LIST = "crate::list({})"


def text():
    return ("&str", INTO, "String", "string")


def uuid():
    return ("&str", INTO, "String", "Uuid")


def number(rust):
    return (rust, INTO, rust, "number")


def record(rust, typescript, argument=True):
    return (f"crate::{rust}" if argument else None, INTO, f"crate::{rust}", typescript)


def texts(typescript):
    return ("&[impl AsRef<str>]", TEXTS, "Vec<String>", typescript + "[]")


def numbers(rust):
    return (f"&[{rust}]", LIST, f"Vec<{rust}>", "number[]")


TYPES = {
    "void": (None, INTO, "()", "void"),
    "QString": text(), "QUrl": text(), "QUuid": uuid(), "EntityItemID": uuid(),
    "bool": ("bool", INTO, "bool", "boolean"),
    "int": number("i32"), "qint32": number("i32"), "uint": number("u32"), "quint32": number("u32"),
    "ushort": number("u32"), "qlonglong": number("i64"), "qint64": number("i64"), "qulonglong": number("i64"),
    "size_t": number("i64"), "float": number("f64"), "double": number("f64"), "qreal": number("f64"),
    # by their full path: the API has globals named Vec3 and Quat (the engine's math helpers)
    "glm::vec3": record("Vec3", "Vec3"), "glm::quat": record("Quat", "Quat"), "glm::vec2": record("Vec2", "Vec2"),
    "glm::vec4": (None, INTO, None, "Vec4"), "glm::mat4": (None, INTO, None, "Mat4"),
    "PickRay": record("PickRay", "PickRay"), "PointerEvent": record("PointerEvent", "PointerEvent"),
    "Collision": record("Collision", "Collision", argument=False),
    "controller::Pose": record("Pose", "Pose", argument=False), "Pose": record("Pose", "Pose", argument=False),
    "RayToEntityIntersectionResult": record("RayToEntityIntersectionResult", "RayToEntityIntersectionResult", False),
    "RayToAvatarIntersectionResult": record("RayToAvatarIntersectionResult", "RayToAvatarIntersectionResult", False),
    "QStringList": texts("string"), "QVector<QString>": texts("string"),
    "QVector<QUuid>": texts("Uuid"), "QVector<EntityItemID>": texts("Uuid"),
    "QVector<int>": numbers("i32"), "QVector<uint>": numbers("u32"), "QVector<float>": numbers("f64"),
    "QVector<glm::vec3>": ("&[crate::Vec3]", LIST, "Vec<crate::Vec3>", "Vec3[]"),
    "QVector<glm::quat>": ("&[crate::Quat]", LIST, "Vec<crate::Quat>", "Quat[]"),
    "QVariant": (None, INTO, None, "any"), "QVariantMap": (None, INTO, None, "{ [key: string]: any }"),
    "QJsonObject": (None, INTO, None, "{ [key: string]: any }"),
    "QVariantList": (None, INTO, "Vec<Value>", "any[]"),
    # an argument stays any value (a map by name works as before); what the engine returns is the typed record
    "EntityItemProperties": (None, INTO, "crate::EntityProperties", "EntityProperties"),
    "EntityItemProperties&": (None, INTO, "crate::EntityProperties", "EntityProperties"),
    "ScriptCallback": (None, INTO, None, "(...args: any[]) => void"),
    "KeyEvent": (None, INTO, None, "KeyEvent"), "MouseEvent": (None, INTO, None, "MouseEvent"),
    "WheelEvent": (None, INTO, None, "WheelEvent"),
    "InteractiveWindowPointer": (None, INTO, "Option<Object>", "object"),
    "SharedSoundPointer": ("Object", INTO, "Option<Object>", "object"),
}
UNKNOWN = (None, INTO, None, "any")
OBJECT = (None, INTO, "Option<Object>", "object")  # a pointer to one of the engine's objects

RUST_KEYWORDS = set("""as break const continue crate else enum extern false fn for if impl in let loop match mod move
mut pub ref return self Self static struct super trait true type unsafe use where while async await dyn abstract
become box do final macro override priv typeof unsized virtual yield try gen""".split())
TYPESCRIPT_KEYWORDS = set("""break case catch class const continue debugger default delete do else enum export extends
false finally for function if import in instanceof new null return super switch this throw true try typeof var void
while with let static yield await implements interface package private protected public arguments eval""".split())
RUST_TAKEN = {"Connection", "Error", "FromHost", "Object", "Result", "Value", "Option", "Vec", "String", "Self"}
CLIENT_ONLY = "Not for a world's script: only a script the visitor runs themselves has it."

# What the JavaScript runtime (tools/wasm-js/runtime.js, extraMembers) adds to an engine object by its class: the
# forms JavaScript scripts have always called, which the API list cannot show. TypeScript only: Rust calls the
# listed forms (findRayIntersectionVector, ...).
ITEM_LISTS = ["setIgnoreItems(uid: number, items: Uuid[]): void;", "setIncludeItems(uid: number, items: Uuid[]): void;"]
RUNTIME_ADDED = {
    "EntityScriptingInterface": [
        "findRayIntersection(ray: PickRay, precisionPicking?: boolean, entityIdsToInclude?: Uuid[], "
        "entityIdsToDiscard?: Uuid[], visibleOnly?: boolean, collidableOnly?: boolean): RayToEntityIntersectionResult;",
        "queryPropertyMetadata(entityID: Uuid, property: \"script\" | \"serverScripts\", "
        "callback: (error: Error | undefined, result: any) => void): any;",
        "getMultipleEntityProperties(entityIDs: Uuid[], desiredProperties?: string | string[]): EntityProperties[];",
    ],
    "AvatarManager": [
        "findRayIntersection(ray: PickRay, avatarsToInclude?: Uuid[], avatarsToDiscard?: Uuid[], "
        "pickAgainstMesh?: boolean): RayToAvatarIntersectionResult;",
        "setAvatarSortCoefficient(name: string, value: number): void;",
    ],
    "Overlays": [
        "findRayIntersection(ray: PickRay, precisionPicking?: boolean, include?: Uuid[], discard?: Uuid[], "
        "visibleOnly?: boolean, collidableOnly?: boolean): any;",
    ],
    "PickScriptingInterface": ITEM_LISTS, "RayPickScriptingInterface": ITEM_LISTS,
    "LaserPointerScriptingInterface": ITEM_LISTS, "PointerScriptingInterface": ITEM_LISTS,
}

TYPESCRIPT_HEAD = """\
//
//  darkride.d.ts
//  tools/wasm-sdk/typescript
//
//  GENERATED by tools/wasm-sdk/rust/generate-api.py from the engine's API list. Do not edit: change the generator
//  and run it again.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The Darkride API for JavaScript scripts, as TypeScript definitions: an editor reads this file to complete names
//  and to show each call's arguments. A type the generator does not know is `any`.
//
//  Use it without the browser's definitions (TypeScript's "dom" library), which name other things Audio, File and
//  location; a script has no page. In jsconfig.json or tsconfig.json: "compilerOptions": { "lib": ["es2020"] }.
//

/** An entity's, an avatar's or a session's id: text like "{01234567-89ab-cdef-0123-456789abcdef}". */
type Uuid = string;

interface Vec2 { x: number; y: number; }
interface Vec3 { x: number; y: number; z: number; }
interface Vec4 { x: number; y: number; z: number; w: number; }
interface Quat { x: number; y: number; z: number; w: number; }
type Mat4 = { [element: string]: number };

interface Color { red: number; green: number; blue: number; }

@ENTITY_PROPERTIES@

/** A signal of the engine: `Script.update.connect(function (deltaTime) { ... })`. */
interface Signal<Handler extends (...args: any[]) => void> {
    connect(handler: Handler): void;
    connect(thisObject: object, handler: Handler | string): void;
    disconnect(handler: Handler): void;
    disconnect(thisObject: object, handler: Handler | string): void;
}

/** A ray to pick with: where it starts and the way it points. */
interface PickRay { origin: Vec3; direction: Vec3; }

/** What a ray hit among the entities. The other fields mean something only when `intersects`. */
interface RayToEntityIntersectionResult {
    intersects: boolean;
    accurate: boolean;
    entityID: Uuid;
    distance: number;
    face: string;
    intersection: Vec3;
    surfaceNormal: Vec3;
    extraInfo: { [key: string]: any };
}

/** What a ray hit among the avatars. The other fields mean something only when `intersects`. */
interface RayToAvatarIntersectionResult {
    intersects: boolean;
    avatarID: Uuid;
    distance: number;
    face: string;
    intersection: Vec3;
    surfaceNormal: Vec3;
    jointIndex: number;
    extraInfo: { [key: string]: any };
}

/** A collision. `type` is 0 when the contact starts, 1 while it goes on, 2 when it ends. */
interface Collision {
    type: number;
    idA: Uuid;
    idB: Uuid;
    penetration: Vec3;
    contactPoint: Vec3;
    velocityChange: Vec3;
}

/** A mouse, laser or stylus event on an entity or an overlay. */
interface PointerEvent {
    type: "Press" | "DoublePress" | "Release" | "Move";
    id: number;
    pos2D: Vec2;
    pos3D: Vec3;
    normal: Vec3;
    direction: Vec3;
    button: "None" | "Primary" | "Secondary" | "Tertiary";
    isPrimaryButton?: boolean;
    isLeftButton?: boolean;
    isSecondaryButton?: boolean;
    isRightButton?: boolean;
    isTertiaryButton?: boolean;
    isMiddleButton?: boolean;
    isPrimaryHeld: boolean;
    isSecondaryHeld: boolean;
    isTertiaryHeld: boolean;
    keyboardModifiers: number;
}

/** Where a controller or a tracked joint is and how it moves. The other fields are there only when `valid`. */
interface Pose {
    valid: boolean;
    translation?: Vec3;
    rotation?: Quat;
    velocity?: Vec3;
    angularVelocity?: Vec3;
}

interface KeyEvent {
    key: number;
    text: string;
    isShifted: boolean;
    isMeta: boolean;
    isControl: boolean;
    isAlt: boolean;
    isKeypad: boolean;
    isAutoRepeat: boolean;
}

interface MouseEvent {
    x: number;
    y: number;
    button: string;
    isLeftButton: boolean;
    isRightButton: boolean;
    isMiddleButton: boolean;
    isShifted: boolean;
    isMeta: boolean;
    isControl: boolean;
    isAlt: boolean;
}

interface WheelEvent {
    x: number;
    y: number;
    delta: number;
    orientation: string;
    isLeftButton: boolean;
    isRightButton: boolean;
    isMiddleButton: boolean;
    isShifted: boolean;
    isMeta: boolean;
    isControl: boolean;
    isAlt: boolean;
}

/** Writes a line to the script log. */
declare function print(...values: any[]): void;
"""


def snake(name):
    name = re.sub(r"[^0-9A-Za-z_]", "_", name)
    name = re.sub(r"([A-Z]+)([A-Z][a-z])", r"\1_\2", name)
    name = re.sub(r"([a-z0-9])([A-Z])", r"\1_\2", name).lower()
    name = re.sub(r"__+", "_", name).strip("_") or "value"
    if name[0].isdigit():
        name = "_" + name
    return name + "_" if name in RUST_KEYWORDS else name


def camel(name):
    """An enum's value name as a Rust variant: DELTA_PITCH -> DeltaPitch, ForceSit stays."""
    if "_" in name or name.isupper():
        name = "".join(part.capitalize() for part in name.split("_") if part)
    name = name[0].upper() + name[1:]
    return "_" + name if name[0].isdigit() else name


def numbered(name, used):
    """A parameter's name, with a number when the list gave two of one name."""
    candidate, n = name, 2
    while candidate in used:
        candidate, n = f"{name}_{n}", n + 1
    used.add(candidate)
    return candidate


class Names:
    """The member names of one Rust struct; two members of one name are a fault of this file's naming rules."""

    def __init__(self, struct, clashes):
        self.struct, self.clashes, self.used = struct, clashes, {"object"}

    def take(self, name, what):
        if name in self.used:
            self.clashes.append(f"{self.struct}::{name} ({what})")
        self.used.add(name)
        return name


class Enums:
    """Every enum of the list, each under one Rust and TypeScript name."""

    def __init__(self, api, structs):
        found = {}  # enum name -> [(global, values)]
        for global_name, struct in structs:
            for enum in api["globals"][global_name]["meta"].get("enums", []):
                found.setdefault(enum["name"], []).append((global_name, struct, enum["values"]))
        self.by_global, self.by_name, self.all = {}, {}, []
        struct_names = {struct for _, struct in structs}
        for name, places in sorted(found.items()):
            same = all(values == places[0][2] for _, _, values in places)
            words = len(re.findall(r"[A-Z][a-z0-9]+|[A-Z]+(?![a-z])", name))
            for i, (global_name, struct, values) in enumerate(places):
                if same and i > 0:
                    self.by_global[(global_name, name)] = self.by_global[(places[0][0], name)]
                    continue
                # a one-word name (Type, Flags), or one of two different enums, carries its global's name
                rust = name if same and words > 1 else struct + name
                if rust in struct_names or rust in RUST_TAKEN:
                    sys.exit(f"the enum {global_name}.{name} would be named {rust}, which is taken: name it in Enums")
                self.by_global[(global_name, name)] = rust
                if same:
                    self.by_name[name] = rust
                owners = [g for g, _, _ in places] if same else [global_name]
                self.all.append((rust, name, owners, values))
        self.all.sort()

    def named(self, global_name, cpp):
        return self.by_global.get((global_name, cpp)) or self.by_name.get(cpp)


def qt5_spelling(cpp):
    """The name a Qt 5 app's list gives a type, from a Qt 6 app's: Qt 6 lists QVector<T> as QList<T> (one class
    there), QVariantList and QVariantMap by what they stand for, size_t as ulong (macOS) and glm::vec3 by its
    template (glm::vec<3,float>)."""
    cpp = cpp.strip()
    if cpp.startswith("QList<"):
        cpp = "QVector<" + cpp[len("QList<"):]
    cpp = cpp.replace("glm::vec<3,float>", "glm::vec3").replace("glm::qua<float>", "glm::quat")
    return {"ulong": "size_t", "QVector<QVariant>": "QVariantList", "QMap<QString,QVariant>": "QVariantMap"}.get(cpp, cpp)


def type_of(enums, global_name, cpp):
    """(Rust argument type, argument-to-Value pattern, Rust result type, TypeScript type) of a C++ type."""
    cpp = qt5_spelling(cpp)
    if cpp in TYPES:
        return TYPES[cpp]
    enum = enums.named(global_name, cpp)
    if enum:
        return (enum, INTO, f"Option<{enum}>", enum)
    if cpp.endswith("*") and cpp not in ("void*", "char*"):
        return OBJECT
    return UNKNOWN


def rust_arguments(enums, global_name, parameters):
    """The Rust parameter list, the expressions that turn each into a Value, and the names."""
    declared, passed, names, used = [], [], [], set()
    for i, parameter in enumerate(parameters):
        name = numbered(snake(parameter["name"] or f"arg{i + 1}"), used)
        rust, pattern, _, _ = type_of(enums, global_name, parameter["type"])
        declared.append(f"{name}: {rust or 'impl Into<Value>'}")
        passed.append(pattern.format(name))
        names.append(name)
    return ", ".join(declared), ", ".join(passed), names


def typescript_arguments(enums, global_name, parameters):
    declared, used = [], set()
    for i, parameter in enumerate(parameters):
        name = re.sub(r"[^0-9A-Za-z_$]", "_", parameter["name"] or f"arg{i + 1}")
        name = numbered(name + "_" if name in TYPESCRIPT_KEYWORDS else name, used)
        declared.append(f"{name}: {type_of(enums, global_name, parameter['type'])[3]}")
    return ", ".join(declared)


def own_methods(meta):
    """The methods a script calls: QObject's own left out, and of a form declared again by a derived class only
    the derived one."""
    by_signature = {}
    for method in meta["methods"]:
        if method.get("declaringClass") != "QObject":
            kept = by_signature.get(method["signature"])
            if kept is None or method["index"] > kept["index"]:
                by_signature[method["signature"]] = method
    return sorted(by_signature.values(), key=lambda m: m["index"])


def own_signals(meta):
    """One form per signal name (a connection is by name): the one with the most arguments."""
    by_name = {}
    for signal in meta["signals"]:
        if signal.get("declaringClass") != "QObject":
            kept = by_name.get(signal["name"])
            if kept is None or len(signal["parameters"]) > len(kept["parameters"]):
                by_name[signal["name"]] = signal
    return list(by_name.values())


def method_names(methods, signal_names):
    """(method, Rust name) for each form: the fewest arguments keep the name."""
    by_name = {}
    for method in methods:
        by_name.setdefault(method["name"], []).append(method)
    named = []
    for name, forms in by_name.items():
        forms.sort(key=lambda m: (len(m["parameters"]), m["index"]))
        base = {p["name"] for p in forms[0]["parameters"]}
        for i, form in enumerate(forms):
            rust = snake(name)
            if i > 0:
                extra = [snake(p["name"]).rstrip("_") for p in form["parameters"] if p["name"] and p["name"] not in base]
                if not extra:
                    extra = [snake(p["type"]).rstrip("_") for p in form["parameters"]] or ["none"]
                rust = f"{rust}_with_{'_'.join(extra)}"
            # onPrintedMessage beside the signal printedMessage: the signal keeps on_printed_message
            named.append((form, "call_" + rust if rust in signal_names else rust))
    return named


def members(world, global_name):
    """The methods (by signature), properties and signals a world's script has on a global; None without a list."""
    if world is None:
        return None
    meta = world["globals"].get(global_name, {}).get("meta") or {}
    return ({m["signature"] for m in meta.get("methods", [])}, {p["name"] for p in meta.get("properties", [])},
            {s["name"] for s in meta.get("signals", [])})


def globals_of(api):
    """(global name, struct name) of every global that is one of the engine's objects, in the files' order."""
    found = []
    for global_name in sorted(api["globals"], key=str.lower):
        entry = api["globals"][global_name]
        if entry.get("kind") == "qobject" and entry.get("meta") and re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", global_name):
            found.append((global_name, global_name[0].upper() + global_name[1:]))
    return found


def rust_enum(emit, rust, name, owners, values):
    by_value, aliases = {}, []
    for key, value in sorted(values.items(), key=lambda pair: (pair[1], pair[0])):
        if value in by_value:
            aliases.append((key, by_value[value]))
        else:
            by_value[value] = key
    where = ", ".join(f"`{owner}.{name}`" for owner in owners)
    emit("")
    emit(f"/// {where}.")
    emit("#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]")
    emit("#[repr(i32)]")
    emit(f"pub enum {rust} {{")
    for value, key in by_value.items():
        emit(f"    /// `{key}`")
        emit(f"    {camel(key)} = {value},")
    emit("}")
    emit("")
    emit(f"impl {rust} {{")
    for key, first in aliases:
        emit(f"    /// `{key}`, the same value as `{first}`.")
        emit(f"    pub const {snake(key).upper()}: {rust} = {rust}::{camel(first)};")
        emit("")
    emit("    /// The value by its number; None when the enum has no such number.")
    emit(f"    pub fn from_number(number: i32) -> Option<{rust}> {{")
    emit("        match number {")
    for value, key in by_value.items():
        emit(f"            {value} => Some({rust}::{camel(key)}),")
    emit("            _ => None,")
    emit("        }")
    emit("    }")
    emit("}")
    emit("")
    emit(f"impl From<{rust}> for Value {{")
    emit(f"    fn from(value: {rust}) -> Value {{")
    emit("        Value::Int(value as i64)")
    emit("    }")
    emit("}")
    emit("")
    emit(f"impl FromHost for Option<{rust}> {{")
    emit(f"    fn from_host(value: Value) -> Option<{rust}> {{")
    emit("        match value {")
    emit(f"            Value::Int(_) | Value::Float(_) => {rust}::from_number(value.number() as i32),")
    emit("            _ => None,")
    emit("        }")
    emit("    }")
    emit("}")


def generate_rust(api, world, enums, counts, clashes):
    out = []
    emit = out.append
    emit("//")
    emit("//  api.rs")
    emit("//  tools/wasm-sdk/rust/darkride/src")
    emit("//")
    emit("//  GENERATED by tools/wasm-sdk/rust/generate-api.py from the engine's API list. Do not edit: change the")
    emit("//  generator and run it again.")
    emit("//")
    emit("//  Copyright 2026 Darkride.")
    emit("//")
    emit("//  Distributed under the MIT License.")
    emit("//")
    emit("")
    emit("//! The Darkride API, typed: a struct per global (`Entities`, `MyAvatar`, `Script`, ...), a function per method,")
    emit("//! a reader and a writer per property, `on_<signal>` per signal (the handler takes the signal's arguments), an")
    emit("//! enum per enum. A global this script does not have answers every call with an error.")
    emit("")
    emit("#![allow(clippy::too_many_arguments)]")
    emit("")
    emit("use crate::{Connection, Error, FromHost, Object, Result, Value};")
    emit("")
    emit("fn object(name: &str) -> Result<Object> {")
    emit('    crate::global(name).ok_or_else(|| Error::new("ReferenceError", &format!("this script has no {name}")))')
    emit("}")
    for rust, name, owners, values in enums.all:
        counts["enums"] += 1
        rust_enum(emit, rust, name, owners, values)
    for global_name, struct in globals_of(api):
        meta = api["globals"][global_name]["meta"]
        counts["globals"] += 1
        emit("")
        emit(f"/// `{global_name}` ({meta['class']}).")
        emit(f"pub struct {struct};")
        emit("")
        emit(f"impl {struct} {{")
        emit(f"    /// The engine's object behind `{global_name}`.")
        emit("    pub fn object() -> Result<Object> {")
        emit(f'        object("{global_name}")')
        emit("    }")
        names = Names(struct, clashes)
        has = members(world, global_name)
        signals = own_signals(meta)
        signal_names = {"on_" + snake(s["name"]).rstrip("_") for s in signals}
        for method, name in method_names(own_methods(meta), signal_names):
            name = names.take(name, method["signature"])
            declared, passed, _ = rust_arguments(enums, global_name, method["parameters"])
            result = type_of(enums, global_name, method["returns"])[2] or "Value"
            counts["methods"] += 1
            emit("")
            emit(f"    /// `{global_name}.{method['signature']}`")
            if has and method["signature"] not in has[0]:
                counts["client only"] += 1
                emit(f"    /// {CLIENT_ONLY}")
            emit(f"    pub fn {name}({declared}) -> Result<{result}> {{")
            emit(f'        Ok(FromHost::from_host(Self::object()?.call("{method["name"]}", &[{passed}])?))')
            emit("    }")
        for prop in [p for p in meta["properties"] if p.get("declaringClass") != "QObject"]:
            counts["properties"] += 1
            rust, pattern, result, _ = type_of(enums, global_name, prop["type"])
            # a method of the same name does the same: the property's own reader or writer is left out then
            reader, writer = snake(prop["name"]), "set_" + snake(prop["name"]).rstrip("_")
            if prop.get("readable", True) and reader not in names.used:
                names.take(reader, "property")
                emit("")
                emit(f"    /// Reads `{global_name}.{prop['name']}`.")
                if has and prop["name"] not in has[1]:
                    emit(f"    /// {CLIENT_ONLY}")
                emit(f"    pub fn {reader}() -> Result<{result or 'Value'}> {{")
                emit(f'        Ok(FromHost::from_host(Self::object()?.get("{prop["name"]}")?))')
                emit("    }")
            if prop.get("writable") and writer not in names.used:
                names.take(writer, "property")
                emit("")
                emit(f"    /// Writes `{global_name}.{prop['name']}`.")
                if has and prop["name"] not in has[1]:
                    emit(f"    /// {CLIENT_ONLY}")
                emit(f"    pub fn {writer}(value: {rust or 'impl Into<Value>'}) -> Result<()> {{")
                emit(f'        Self::object()?.set("{prop["name"]}", {pattern.format("value").removesuffix(".into()")})')
                emit("    }")
        for signal in signals:
            counts["signals"] += 1
            name = names.take("on_" + snake(signal["name"]).rstrip("_"), "signal")
            _, _, argument_names = rust_arguments(enums, global_name, signal["parameters"])
            types = [type_of(enums, global_name, p["type"])[2] or "Value" for p in signal["parameters"]]
            described = ", ".join(f"{n}: {t.replace('crate::', '')}" for n, t in zip(argument_names, types))
            read = ", ".join(f"crate::argument(args, {i})" for i in range(len(types)))
            emit("")
            emit(f"    /// Runs `handler` each time `{global_name}.{signal['name']}` fires"
                 + (f", with its arguments ({described})." if types else "."))
            emit("    /// None when this script has no such global or signal.")
            if has and signal["name"] not in has[2]:
                emit(f"    /// {CLIENT_ONLY}")
            emit(f"    pub fn {name}(mut handler: impl FnMut({', '.join(types)}) + 'static) -> Option<Connection> {{")
            emit(f'        Self::object().ok()?.connect("{signal["name"]}", move |{"args" if types else "_"}| handler({read}))')
            emit("    }")
        emit("}")
    return "\n".join(out) + "\n"


def generate_typescript(api, world, enums):
    out = [TYPESCRIPT_HEAD]
    emit = out.append

    def documented(indent, lines):
        lines = [line for line in lines if line]
        if len(lines) == 1:
            emit(f"{indent}/** {lines[0]} */")
        elif lines:
            emit(f"{indent}/**")
            for line in lines:
                emit(f"{indent} * {line}")
            emit(f"{indent} */")

    for rust, name, owners, values in enums.all:
        listed = ", ".join(f"{key} = {value}" for key, value in sorted(values.items(), key=lambda pair: (pair[1], pair[0])))
        documented("", [f"{', '.join(f'{owner}.{name}' for owner in owners)}: {listed}."])
        emit(f"type {rust} = number;")
        emit("")
    for name in sorted(api["globals"], key=str.lower):
        entry = api["globals"][name]
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name) or name.startswith("__"):
            continue
        constants = entry.get("members") or {}
        if entry.get("kind") == "object" and constants and all(kind == "number" for kind in constants.values()):
            fields = " ".join(f"readonly {key}: number;" for key in sorted(constants))
            emit(f"declare const {name}: {{ {fields} }};")
            emit("")
        elif entry.get("kind") == "number" and name.isupper():
            emit(f"declare const {name}: number;")
            emit("")
    for global_name, struct in globals_of(api):
        meta = api["globals"][global_name]["meta"]
        has = members(world, global_name)
        used = set()
        emit(f"interface {struct}Api {{")
        for method in own_methods(meta):
            used.add(method["name"])
            declared = typescript_arguments(enums, global_name, method["parameters"])
            documented("    ", [CLIENT_ONLY if has and method["signature"] not in has[0] else ""])
            emit(f"    {method['name']}({declared}): {type_of(enums, global_name, method['returns'])[3]};")
        for added in RUNTIME_ADDED.get(meta["class"], []):
            name = added.split("(")[0]
            if name not in used:
                used.add(name)
                emit(f"    {added}")
        for signal in own_signals(meta):
            if signal["name"] in used:
                continue
            used.add(signal["name"])
            declared = typescript_arguments(enums, global_name, signal["parameters"])
            documented("    ", [CLIENT_ONLY if has and signal["name"] not in has[2] else ""])
            emit(f"    readonly {signal['name']}: Signal<({declared}) => void>;")
        for prop in [p for p in meta["properties"] if p.get("declaringClass") != "QObject"]:
            if prop["name"] in used:
                continue
            used.add(prop["name"])
            documented("    ", [CLIENT_ONLY if has and prop["name"] not in has[1] else ""])
            readonly = "" if prop.get("writable") else "readonly "
            emit(f"    {readonly}{prop['name']}: {type_of(enums, global_name, prop['type'])[3]};")
        emit("}")
        emit(f"/** `{global_name}` ({meta['class']}). */")
        emit(f"declare const {global_name}: {struct}Api;")
        emit("")
    return "\n".join(out).rstrip("\n") + "\n"


def generate(api, world=None):
    """The two files' text and the counts."""
    counts = {"globals": 0, "methods": 0, "client only": 0, "properties": 0, "signals": 0, "enums": 0}
    clashes = []
    enums = Enums(api, globals_of(api))
    rust = generate_rust(api, world, enums, counts, clashes)
    if clashes:
        sys.exit("two members of one name; name them in generate-api.py:\n  " + "\n  ".join(clashes))
    source = entity_properties.read_source()
    properties = entity_properties.documented(source)
    counts["entity properties"] = len(properties)
    typescript = generate_typescript(api, world, enums).replace("@ENTITY_PROPERTIES@", entity_properties.typescript(properties))
    return {OUT_RUST: rust, entity_properties.OUT_RUST: entity_properties.rust(properties), OUT_TYPESCRIPT: typescript}, counts


if __name__ == "__main__":
    paths = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(paths) not in (1, 2):
        sys.exit("usage: generate-api.py <client list .json> [<world-script list .json>] [--check]")
    files, counts = generate(*[json.load(open(path)) for path in paths])
    summary = ", ".join(f"{n} {what}" for what, n in counts.items())
    if "--check" in sys.argv:
        differing = [os.path.relpath(path, HERE) for path, text in files.items()
                     if not os.path.exists(path) or open(path).read() != text]
        print(f"{'DIFFERS FROM the lists: ' + ', '.join(differing) if differing else 'api.rs, properties.rs and darkride.d.ts match the lists'} ({summary})")
        sys.exit(1 if differing else 0)
    for path, text in files.items():
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, "w").write(text)
        print(f"wrote {os.path.relpath(path, HERE)}: {len(text.splitlines())} lines")
    print(summary)
