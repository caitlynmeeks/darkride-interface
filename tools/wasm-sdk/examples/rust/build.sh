#!/bin/sh
# Builds the Rust examples into WebAssembly modules:
#   tools/wasm-sdk/examples/rust/build.sh
# Needs Rust with the wasm32-wasip1 target (rustup target add wasm32-wasip1). Each module is copied beside this
# script as <name>.wasm and checked: it must import only from the scripting host and WASI, and export what the
# host calls.
set -e
D=$(cd "$(dirname "$0")" && pwd)
for name in orbit faults clicks button agent; do
    (cd "$D/$name" && cargo build --release --target wasm32-wasip1)
    cp "$D/$name/target/wasm32-wasip1/release/$name.wasm" "$D/$name.wasm"
    echo "$name.wasm: $(wc -c < "$D/$name.wasm") bytes"
    python3 "$D/../../rust/check-module.py" "$D/$name.wasm"
done
