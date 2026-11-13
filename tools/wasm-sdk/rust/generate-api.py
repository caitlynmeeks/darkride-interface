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
#  Writes the typed Rust API (darkride/src/api.rs) from the engine's API list: the file Script.dumpApi writes
#  (tests-manual/wasm-scripting/dump-api.sh), which holds every global a script sees with its methods, properties
#  and signals.
#      generate-api.py <client list .json> [<world-script list .json>] [--check]
#  --check writes nothing and exits 1 when the api.rs in the tree differs from what the lists give now.
#  With the second list (the entity_client context: what a world's script may use), every function a world's
#  script does not have says so in its documentation.
#
#  One unit struct per global; a function per method, a reader (and a writer) per property, on_<signal> per
#  signal. Rust has no overloads: of several forms of one name the one with the fewest arguments keeps the name,
#  the others add _with_<the extra arguments>. A type this file does not know crosses as a Value.
#
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "darkride", "src", "api.rs")

# C++ type -> (Rust argument type, Rust result type)
TEXT = ("&str", "String")
TYPES = {
    "QString": TEXT, "QUuid": TEXT, "EntityItemID": TEXT, "QUrl": TEXT,
    "bool": ("bool", "bool"),
    "int": ("i32", "i32"), "uint": ("u32", "u32"), "quint32": ("u32", "u32"), "qint32": ("i32", "i32"),
    "qlonglong": ("i64", "i64"), "qint64": ("i64", "i64"),
    "float": ("f64", "f64"), "double": ("f64", "f64"), "qreal": ("f64", "f64"),
    # by their full path: the API has globals named Vec3 and Quat (the engine's math helpers)
    "glm::vec3": ("crate::Vec3", "crate::Vec3"), "glm::quat": ("crate::Quat", "crate::Quat"),
    "QStringList": (None, "Vec<String>"), "QVector<QString>": (None, "Vec<String>"),
    "QVector<QUuid>": (None, "Vec<String>"), "QVector<EntityItemID>": (None, "Vec<String>"),
    "void": (None, "()"),
}
KEYWORDS = set("""as break const continue crate else enum extern false fn for if impl in let loop match mod move mut
pub ref return self Self static struct super trait true type unsafe use where while async await dyn abstract become
box do final macro override priv typeof unsized virtual yield try gen""".split())


def snake(name):
    name = re.sub(r"[^0-9A-Za-z_]", "_", name)
    name = re.sub(r"([A-Z]+)([A-Z][a-z])", r"\1_\2", name)
    name = re.sub(r"([a-z0-9])([A-Z])", r"\1_\2", name).lower()
    name = re.sub(r"__+", "_", name).strip("_") or "value"
    if name[0].isdigit():
        name = "_" + name
    return name + "_" if name in KEYWORDS else name


def unique(name, used):
    candidate, n = name, 2
    while candidate in used:
        candidate, n = f"{name}_{n}", n + 1
    used.add(candidate)
    return candidate


def arguments(parameters):
    """The Rust parameter list and the expressions that turn each into a Value."""
    declared, passed, used = [], [], set()
    for i, parameter in enumerate(parameters):
        name = unique(snake(parameter["name"] or f"arg{i + 1}"), used)
        rust = TYPES.get(parameter["type"], (None, None))[0]
        declared.append(f"{name}: {rust or 'impl Into<Value>'}")
        passed.append(f"{name}.into()")
    return ", ".join(declared), ", ".join(passed)


def result_type(cpp):
    return TYPES.get(cpp, (None, "Value"))[1]


def method_names(methods):
    """(method, Rust name) for each form: the fewest arguments keep the name."""
    by_name = {}
    for method in methods:
        by_name.setdefault(method["name"], []).append(method)
    named = []
    for name, forms in by_name.items():
        forms.sort(key=lambda m: (len(m["parameters"]), m["index"]))
        base = {p["name"] for p in forms[0]["parameters"]}
        for i, form in enumerate(forms):
            if i == 0:
                named.append((form, snake(name)))
                continue
            extra = [snake(p["name"]).rstrip("_") for p in form["parameters"] if p["name"] and p["name"] not in base]
            if not extra:
                extra = [snake(p["type"]).rstrip("_") for p in form["parameters"]] or ["none"]
            named.append((form, f"{snake(name)}_with_{'_'.join(extra)}"))
    return named


CLIENT_ONLY = "    /// Not for a world's script: only a script the visitor runs themselves has it."


def members(world, global_name):
    """The methods (by signature), properties and signals a world's script has on a global; None without a list."""
    if world is None:
        return None
    meta = world["globals"].get(global_name, {}).get("meta") or {}
    return ({m["signature"] for m in meta.get("methods", [])}, {p["name"] for p in meta.get("properties", [])},
            {s["name"] for s in meta.get("signals", [])})


def generate(api, world=None):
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
    emit("//! a reader and a writer per property, `on_<signal>` per signal. A global this script does not have answers")
    emit("//! every call with an error.")
    emit("")
    emit("#![allow(clippy::too_many_arguments)]")
    emit("")
    emit("use crate::{Connection, Error, FromHost, Object, Result, Value};")
    emit("")
    emit("fn object(name: &str) -> Result<Object> {")
    emit('    crate::global(name).ok_or_else(|| Error::new("ReferenceError", &format!("this script has no {name}")))')
    emit("}")
    counts = {"globals": 0, "methods": 0, "client only": 0, "properties": 0, "signals": 0}
    for global_name in sorted(api["globals"], key=str.lower):
        record = api["globals"][global_name]
        meta = record.get("meta")
        if record.get("kind") != "qobject" or not meta or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", global_name):
            continue
        struct = global_name[0].upper() + global_name[1:]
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
        used = {"object"}
        has = members(world, global_name)
        own = lambda member: member.get("declaringClass") != "QObject"
        for method, name in method_names([m for m in meta["methods"] if own(m)]):
            name = unique(name, used)
            declared, passed = arguments(method["parameters"])
            counts["methods"] += 1
            emit("")
            emit(f"    /// `{global_name}.{method['signature']}`")
            if has and method["signature"] not in has[0]:
                counts["client only"] += 1
                emit(CLIENT_ONLY)
            emit(f"    pub fn {name}({declared}) -> Result<{result_type(method['returns'])}> {{")
            emit(f'        Ok(FromHost::from_host(Self::object()?.call("{method["name"]}", &[{passed}])?))')
            emit("    }")
        for prop in [p for p in meta["properties"] if own(p)]:
            counts["properties"] += 1
            # a method of the same name does the same: the property's own reader or writer is left out then
            if prop.get("readable", True) and snake(prop["name"]) not in used:
                name = unique(snake(prop["name"]), used)
                emit("")
                emit(f"    /// Reads `{global_name}.{prop['name']}`.")
                if has and prop["name"] not in has[1]:
                    emit(CLIENT_ONLY)
                emit(f"    pub fn {name}() -> Result<{result_type(prop['type'])}> {{")
                emit(f'        Ok(FromHost::from_host(Self::object()?.get("{prop["name"]}")?))')
                emit("    }")
            if prop.get("writable") and "set_" + snake(prop["name"]).rstrip("_") not in used:
                name = unique("set_" + snake(prop["name"]).rstrip("_"), used)
                rust = TYPES.get(prop["type"], (None, None))[0] or "impl Into<Value>"
                emit("")
                emit(f"    /// Writes `{global_name}.{prop['name']}`.")
                if has and prop["name"] not in has[1]:
                    emit(CLIENT_ONLY)
                emit(f"    pub fn {name}(value: {rust}) -> Result<()> {{")
                emit(f'        Self::object()?.set("{prop["name"]}", value)')
                emit("    }")
        seen = set()
        for signal in [s for s in meta["signals"] if own(s)]:
            if signal["name"] in seen:
                continue  # a signal's forms share one connection by name
            seen.add(signal["name"])
            counts["signals"] += 1
            name = unique("on_" + snake(signal["name"]).rstrip("_"), used)
            names = ", ".join(p["name"] or p["type"] for p in signal["parameters"])
            emit("")
            emit(f"    /// Runs `handler` each time `{global_name}.{signal['name']}` fires, with its arguments ({names or 'none'}).")
            emit("    /// None when this script has no such global or signal.")
            if has and signal["name"] not in has[2]:
                emit(CLIENT_ONLY)
            emit(f"    pub fn {name}(handler: impl FnMut(&[Value]) + 'static) -> Option<Connection> {{")
            emit(f'        Self::object().ok()?.connect("{signal["name"]}", handler)')
            emit("    }")
        emit("}")
    return "\n".join(out) + "\n", counts


if __name__ == "__main__":
    paths = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(paths) not in (1, 2):
        sys.exit("usage: generate-api.py <client list .json> [<world-script list .json>] [--check]")
    text, counts = generate(*[json.load(open(path)) for path in paths])
    summary = ", ".join(f"{n} {what}" for what, n in counts.items())
    if "--check" in sys.argv:
        same = os.path.exists(OUT) and open(OUT).read() == text
        print(f"api.rs {'matches' if same else 'DIFFERS FROM'} the lists ({summary})")
        sys.exit(0 if same else 1)
    open(OUT, "w").write(text)
    print(f"wrote {OUT}: {summary}, {len(text.splitlines())} lines")
