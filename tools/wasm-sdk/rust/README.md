# Darkride scripts in Rust

`darkride/` is the Rust library a script is written against. A script is a small library crate built into one
WebAssembly module (`.wasm`); Darkride runs it as it runs a JavaScript script, under the same rules.

Status: in development. The library, a first cut of the typed API and two examples are here; entity scripts, a
starter template and the docs are still to come.

The typed API (`darkride::api`) has a struct per global and a Rust function per call, so the editor completes names
and a typo is a build error: `Entities::add_entity(properties)?`, `MyAvatar::position()?`, `Script::on_update(|args|
...)`. It is generated from the engine's API lists by `generate-api.py <client list> <world-script list>` (`--check`
says whether the file in the tree still matches them); a call that a world's script does not have says so in its
documentation. A call can also be made by name: `entities.call("addEntity", &[properties])`.
Functions a script does not use add nothing to its module.

## A script

```rust
use darkride::{global, print};

fn start() {
    let script = global("Script").unwrap();
    let avatar = global("MyAvatar").unwrap();
    script.connect("update", move |args| {
        let seconds = args[0].number();
        let position = avatar.vec3("position");
        print!("{seconds:.3} s, at {:.1} {:.1} {:.1}", position.x, position.y, position.z);
    });
}

darkride::script!(start);
```

`Cargo.toml`:

```toml
[lib]
crate-type = ["cdylib"]

[dependencies]
darkride = { path = "<this folder>/darkride" }

[profile.release]
opt-level = "s"
lto = true
panic = "abort"
strip = true
```

Build (once: `rustup target add wasm32-wasip1`):

```
cargo build --release --target wasm32-wasip1
```

The script is `target/wasm32-wasip1/release/<name>.wasm`. `check-module.py <file.wasm>` says whether a file has the
shape of a Darkride script. `../examples/rust/orbit` is a whole script; `../examples/rust/build.sh` builds the
examples, and `../examples/rust/run-check.js` runs them in a test client (`--testScript`).

## What the library gives

- `global("Name")`: one of the script's globals as an `Object`.
- `Object`: `call`, `get`, `set` (each a `Result`), `connect` for signals; `run` and `put` for calls and writes made
  for their effect (a failure is written to the script log with the script's file and line); `vec3`, `number`, `flag`,
  `text` to read a property as that type.
- `Value`: anything that crosses between the script and the engine (numbers, text, arrays, maps, engine objects,
  functions of the script). `Value::map([("type", "Box".into()), ...])` builds an object's properties.
- `Vec3`, with its arithmetic done inside the script (no call into the engine).
- `set_timeout`, `callback`, `callback_once`, `callback_returning`: functions of the script the engine calls.
- `print!`, `warn`, `error`: the script log.

A panic is written to the script log with its file and line (`panic at src/lib.rs:40:29: index out of bounds ...`);
the engine then stops that script and runs its stop function. Other scripts go on. `../examples/rust/faults` shows it.

## Testing a script without a client

On your own computer (any target but wasm32) the engine is replaced by a stand-in, `darkride::testing`: give it
globals, signals and properties, run the script's functions, fire signals, and read back the calls the script made
and the lines it logged. `cargo test` then tests a script's logic in a second. It is not Darkride (it knows no
avatars, entities or rules); a script is proven in a world.

```rust
#[test]
fn greets_on_the_first_frame() {
    use darkride::{testing, Value};
    let script = testing::add_global("Script");
    testing::add_signal(script, "update");
    testing::start(start);
    testing::emit(script, "update", &[Value::Float(0.016)]);
    assert_eq!(testing::printed().len(), 1);
}
```

The library's own tests: `cargo test` in `darkride/`.
