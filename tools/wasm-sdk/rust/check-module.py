#!/usr/bin/env python3
#
#  check-module.py
#  tools/wasm-sdk/rust
#
#  Created by scripting on 2026-11-13.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
#  Says whether a .wasm file has the shape of a Darkride script module (ABI 1): it imports functions only from
#  "darkride" (and only ones the host has) and from WASI, and exports memory, alloc, script_start and the entry
#  points for signals and callbacks.
#      check-module.py <file.wasm> [more.wasm ...]
#  Exit status 0 when every file passes.
#
import sys

HOST = {"version", "globals", "describe", "call", "get", "set", "connect", "disconnect", "release", "log", "interrupted"}
WASI = "wasi_snapshot_preview1"
NEEDED = {"memory": 2, "alloc": 0, "script_start": 0, "on_signal": 0, "on_callback": 0, "call_callback": 0}
KINDS = {0: "function", 1: "table", 2: "memory", 3: "global", 4: "tag"}


class Reader:
    def __init__(self, data, at=0):
        self.data, self.at = data, at

    def byte(self):
        self.at += 1
        return self.data[self.at - 1]

    def u32(self):
        value, shift = 0, 0
        while True:
            b = self.byte()
            value |= (b & 0x7F) << shift
            if not b & 0x80:
                return value
            shift += 7

    def name(self):
        n = self.u32()
        self.at += n
        return self.data[self.at - n:self.at].decode("utf-8")

    def limits(self):
        flags = self.u32()
        self.u32()
        if flags & 1:
            self.u32()


def read(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x00asm\x01\x00\x00\x00":
        raise ValueError("not a WebAssembly module (version 1)")
    r, imports, exports = Reader(data, 8), [], {}
    while r.at < len(data):
        section, size = r.byte(), r.u32()
        end = r.at + size
        if section == 2:
            for _ in range(r.u32()):
                module, field, kind = r.name(), r.name(), r.byte()
                if kind == 0:
                    r.u32()
                elif kind == 1:
                    r.byte()
                    r.limits()
                elif kind == 2:
                    r.limits()
                elif kind == 3:
                    r.byte()
                    r.byte()
                else:
                    r.byte()
                    r.u32()
                imports.append((module, field, kind))
        elif section == 7:
            for _ in range(r.u32()):
                field, kind = r.name(), r.byte()
                r.u32()
                exports[field] = kind
        r.at = end
    return imports, exports


def check(path):
    imports, exports = read(path)
    problems = []
    for module, field, kind in imports:
        if module == "darkride":
            if kind != 0 or field not in HOST:
                problems.append(f"imports {KINDS.get(kind, kind)} darkride.{field}, which the host does not have")
        elif module != WASI:
            problems.append(f"imports {module}.{field}: only the scripting host and WASI can be imported")
    for field, kind in NEEDED.items():
        if field not in exports:
            problems.append(f"does not export {field}")
        elif exports[field] != kind:
            problems.append(f"exports {field} as a {KINDS.get(exports[field])}, not a {KINDS[kind]}")
    host = sorted(field for module, field, _ in imports if module == "darkride")
    wasi = sorted(field for module, field, _ in imports if module == WASI)
    print(f"{path}: host imports {', '.join(host) or 'none'}; WASI imports {len(wasi)}"
          f"{' (' + ', '.join(wasi) + ')' if wasi else ''}; exports {', '.join(sorted(exports))}")
    for problem in problems:
        print(f"  PROBLEM: {problem}")
    return not problems


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("usage: check-module.py <file.wasm> [more.wasm ...]")
    results = []
    for path in sys.argv[1:]:
        try:
            results.append(check(path))
        except (OSError, ValueError, IndexError) as e:
            print(f"{path}: {e}")
            results.append(False)
    sys.exit(0 if all(results) else 1)
