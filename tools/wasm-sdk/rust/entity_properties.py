#
#  entity_properties.py
#  tools/wasm-sdk/rust
#
#  Created by scripting on 2026-11-14.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
#  An entity's properties as types, for generate-api.py: read from the engine's own description of them (the
#  Entities.EntityProperties comments in libraries/entities/src/EntityItemProperties.cpp, which the API reference is
#  built from), written as one Rust record (a reader and a `with_` setter per property) and one TypeScript
#  interface. The names the engine's code really gives a script (its COPY_..._TO_QSCRIPTVALUE lines) are read too,
#  to say where the comments and the code disagree.
#

import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.join(HERE, "..", "..", "..", "libraries", "entities", "src", "EntityItemProperties.cpp")
OUT_RUST = os.path.join(HERE, "darkride", "src", "properties.rs")

ANY = ("Value", "any")
# the comment's type: (Rust, TypeScript). Named sets of texts ("Box", "enabled", ...) are text in both.
TYPES = {
    "number": ("f64", "number"), "boolean": ("bool", "boolean"), "string": ("String", "string"),
    "Uuid": ("String", "Uuid"), "Vec3": ("crate::Vec3", "Vec3"), "Quat": ("crate::Quat", "Quat"),
    "Vec2": ("crate::Vec2", "Vec2"), "Color": ("crate::Color", "Color"), "CollisionMask": ("f64", "number"),
    "Vec3[]": ("Vec<crate::Vec3>", "Vec3[]"), "Quat[]": ("Vec<crate::Quat>", "Quat[]"),
    "number[]": ("Vec<f64>", "number[]"), "boolean[]": ("Vec<bool>", "boolean[]"),
}
TEXT_SETS = {"Entities.EntityType", "Entities.EntityHostType", "Entities.EntityPriority", "Entities.RenderLayer",
             "Entities.PrimitiveMode", "Entities.ComponentMode", "Entities.AvatarPriorityMode",
             "Entities.ZoneCullingMode", "Entities.GizmoType", "Entities.TextEffect", "Entities.Shape", "BillboardMode",
             "ShapeType", "WebInputMode"}
# a field may not be named as a Rust keyword
RUST_NAMES = {"type": "entity_type"}


def snake(name):
    return re.sub(r"(?<=[a-z0-9])(?=[A-Z])|(?<=[A-Z])(?=[A-Z][a-z])", "_", name).lower()


def plain(text):
    """A comment's text without its markup."""
    text = re.sub(r"\{@link ([^|}]*)\|([^}]*)\}", r"\2", text)
    text = re.sub(r"\{@link ([^}]*)\}", r"\1", text)
    text = re.sub(r"<code>(.*?)</code>", r"`\1`", text)
    text = re.sub(r"<[^>]+>", "", text)
    for entity, char in (("&lt;", "<"), ("&gt;", ">"), ("&amp;", "&"), ("&mdash;", "-"), ("&nbsp;", " ")):
        text = text.replace(entity, char)
    return re.sub(r"\s+", " ", text).strip()


def first_sentence(text):
    match = re.match(r"(.*?[.!?])(\s|$)", text)
    return match.group(1) if match else text


def documented(source):
    """The properties the comments describe, in their order: one record per name, with the entity types that
    have it ([] for every type)."""
    found = {}
    order = []
    of_type = None
    current = None
    for line in source.splitlines():
        typedef = re.search(r"@typedef \{object\} Entities\.EntityProperties(?:-(\w+))?\s*$", line)
        if typedef:
            of_type = typedef.group(1) or ""
            current = None
            continue
        if "@typedef" in line or "*/" in line:
            of_type = None
            current = None
            continue
        if of_type is None:
            continue
        prop = re.search(r"@property \{([^}]*)\} \[?([\w.]+)\S*(?:\s+-\s+(.*))?$", line)
        if prop:
            kind, name, text = prop.group(1), prop.group(2), prop.group(3) or ""
            current = None
            if "." in name:
                continue
            if name not in found:
                found[name] = {"name": name, "kind": kind, "text": text, "types": [of_type] if of_type else []}
                order.append(name)
                current = found[name]
            else:
                known = found[name]
                if known["kind"] != kind:
                    known["kind"] = "*"
                if known["types"] and of_type:
                    known["types"].append(of_type)
                else:
                    known["types"] = []
            continue
        if current is not None:
            more = re.match(r"\s*\*\s{2,}(\S.*)$", line)
            if more and not more.group(1).startswith("@"):
                current["text"] += " " + more.group(1)
            else:
                current = None
    properties = []
    for name in order:
        entry = found[name]
        text = plain(entry["text"])
        entry["read_only"] = "Read-only." in text
        entry["text"] = first_sentence(text)
        entry["rust"], entry["typescript"] = (("String", "string") if entry["kind"] in TEXT_SETS
                                              else TYPES.get(entry["kind"], ANY))
        properties.append(entry)
    return properties


def given_by_code(source):
    """The names the engine's code writes into the record a script reads."""
    names = set()
    for macro, arguments in re.findall(r"\b(COPY_(?:PROXY_)?PROPERTY_TO_QSCRIPTVALUE\w*)\(([^;]*)\);", source):
        parts = [part.strip() for part in arguments.split(",")]
        if macro.endswith("_GETTER_ALWAYS") or macro.endswith("_GETTER_NO_SKIP"):
            names.add(parts[0])
        elif macro.startswith("COPY_PROXY"):
            names.add(parts[2])
        elif len(parts) > 1:
            names.add(parts[1])
    return {name for name in names if re.fullmatch(r"[A-Za-z]\w*", name)}


def differences(properties, source):
    """(described but not given by the code's property lines, given but not described)."""
    described = {entry["name"] for entry in properties}
    given = given_by_code(source)
    return sorted(described - given), sorted(given - described)


def note(entry):
    lines = [entry["text"]] if entry["text"] else []
    if entry["types"]:
        lines.append(f"Of {', '.join(entry['types'])} entities.")
    if entry["read_only"] and "Read-only" not in " ".join(lines):
        lines.append("Read-only.")
    return " ".join(lines)


def rust(properties):
    out = []
    emit = out.append
    emit("""\
//
//  properties.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  GENERATED by tools/wasm-sdk/rust/generate-api.py from the engine's description of an entity's properties
//  (libraries/entities/src/EntityItemProperties.cpp). Do not edit: change the generator and run it again.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

use crate::{FromHost, Value};

/// An entity's properties. To add or edit an entity, name the ones you mean
/// (`EntityProperties::new().with_entity_type("Box").with_position(place)`); read from an entity, each is there
/// or not (`properties.position()` is an `Option`). A group of settings (`grab`, `key_light`, ...) is a `Value`
/// map. A property this list does not know can be set and read by its name (`with`, `get`).
///
/// Only the properties a script uses add to its module.
#[derive(Debug, Clone, PartialEq, Default)]
pub struct EntityProperties {
    pairs: Vec<(Value, Value)>,
}

impl From<EntityProperties> for Value {
    fn from(properties: EntityProperties) -> Value {
        Value::Map(properties.pairs)
    }
}

impl FromHost for EntityProperties {
    fn from_host(value: Value) -> EntityProperties {
        match value {
            Value::Map(pairs) => EntityProperties { pairs },
            _ => EntityProperties::default(),
        }
    }
}

impl EntityProperties {
    /// No property set.
    pub fn new() -> EntityProperties {
        EntityProperties::default()
    }

    /// The property of this name (the engine's name, such as `"modelURL"`), when it is there.
    pub fn get(&self, name: &str) -> Option<&Value> {
        self.pairs.iter().find(|(key, _)| key.text() == name).map(|(_, value)| value)
    }

    /// With the property of this name set (the engine's name), in place of an earlier value.
    pub fn with(mut self, name: &str, value: impl Into<Value>) -> EntityProperties {
        let value = value.into();
        match self.pairs.iter_mut().find(|(key, _)| key.text() == name) {
            Some(pair) => pair.1 = value,
            None => self.pairs.push((name.into(), value)),
        }
        self
    }

    /// The names that are set, in their order.
    pub fn names(&self) -> impl Iterator<Item = &str> {
        self.pairs.iter().map(|(key, _)| key.text())
    }

    fn typed<T: FromHost>(&self, name: &str) -> Option<T> {
        match self.get(name) {
            None | Some(Value::Undefined) | Some(Value::Null) => None,
            Some(found) => Some(T::from_host(found.clone())),
        }
    }""")
    for entry in properties:
        name = field(entry)
        kind = entry["rust"]
        text = note(entry)
        emit("")
        if text:
            emit(f"    /// {text}")
        emit(f"    pub fn {name}(&self) -> Option<{kind}> {{")
        emit(f"        self.typed({quoted(entry['name'])})")
        emit("    }")
        emit("")
        emit(f"    /// With `{entry['name']}` set.")
        if kind == "String":
            takes, gives = "&str", "value"
        elif kind.startswith("Vec<"):
            takes, gives = f"&[{kind[4:-1]}]", "crate::list(value)"
        elif kind == "Value":
            takes, gives = "impl Into<Value>", "value"
        else:
            takes, gives = kind, "value"
        emit(f"    pub fn with_{name}(self, value: {takes}) -> EntityProperties {{")
        emit(f"        self.with({quoted(entry['name'])}, {gives})")
        emit("    }")
    emit("}")
    return "\n".join(out) + "\n"


def field(entry):
    return RUST_NAMES.get(entry["name"], snake(entry["name"]))


def quoted(name):
    return '"' + name + '"'


def typescript(properties):
    out = ["/**",
           " * An entity's properties by name: `{ type: \"Box\", position: { x: 0, y: 1, z: 0 }, ... }`. Every one is",
           " * optional; a name not listed here is still let through.",
           " */",
           "interface EntityProperties {"]
    for entry in properties:
        text = note(entry).replace("*/", "* /")
        if text:
            out.append(f"    /** {text} */")
        readonly = "readonly " if entry["read_only"] else ""
        out.append(f"    {readonly}{entry['name']}?: {entry['typescript']};")
    out.append("    [property: string]: any;")
    out.append("}")
    return "\n".join(out)


def read_source():
    with open(SOURCE) as f:
        return f.read()
