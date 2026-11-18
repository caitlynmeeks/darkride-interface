# Darkride scripts in Rust

`darkride/` is the Rust library a script is written against. A script is a small library crate built into one
WebAssembly module (`.wasm`); Darkride runs it as it runs a JavaScript script, under the same rules.

Status: in development. The library, the typed API, entity scripts, agent scripts and five examples are here; a
starter template and the docs are still to come.

The typed API has a struct per global and a Rust function per call, so the editor completes names and a typo or a
wrong argument is a build error. A call can still be made by name (`entities.call("addEntity", &[properties])`).
Functions a script does not use add nothing to its module. There is a module per place a script runs:

| module | the place |
|---|---|
| `darkride::api` | a visitor's client: a visitor's own scripts, and a world's entity scripts there |
| `darkride::agent` | an agent: a script the world's assignment client runs (a world's persistent scripts, a resident's body) |
| `darkride::entity_server` | the entity script server: the server scripts of a world's entities (`serverScripts`) |

An object two places share (`Entities`, `Messages`, `Script`, ...) is one definition: `darkride::agent::Entities` is
`darkride::api::Entities`. A server module has only what that place has, so `MyAvatar` from `darkride::agent` is a
build error; a member of a shared object a server lacks (a few of `Audio`'s and `AvatarList`'s) says so in its
documentation.

## A script

```rust
use darkride::api::{Entities, MyAvatar, Script};
use darkride::{print, OrLog};

fn start() {
    Script::on_update(|seconds| {
        let position = MyAvatar::position().or_log();
        print!("{seconds:.3} s, at {:.1} {:.1} {:.1}", position.x, position.y, position.z);
    });
    Entities::on_mouse_press_on_entity(|entity_id, event| {
        print!("{} on {entity_id} at {:.2} m up", event.button, event.pos_3d.y);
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
shape of a Darkride script. The examples in `../examples/rust`: `orbit` is a whole script on the typed API, `clicks`
shows a signal's typed arguments and a script's own test, `faults` shows calls by name, a refused call and a panic,
`button` is an entity script, `agent` is an agent script.
`../examples/rust/build.sh` builds them, and `../examples/rust/run-check.js` runs the first three in a test client
(`--testScript`).

## The typed API

The three modules are generated from the engine's API lists, one per place (`Script.dumpApi` writes them), by
`generate-api.py <client list> <entity_client list> <agent list> <entity_server list>` (`--check` says whether the
files in the tree still match the lists; `../check-api.sh` asks an app and the servers for fresh lists and runs that
check, as a release does). For each global:

- a function per method: `Entities::add_entity(properties)?`, `Vec3::distance(a, b)?`. Rust has no overloads: the
  form with the fewest arguments keeps the name, a longer one adds `_with_<the extra arguments>`.
- a reader and a writer per property: `MyAvatar::position()?`, `MyAvatar::set_position(p)?`.
- `on_<signal>` per signal; the handler takes the signal's arguments as Rust types:
  `Entities::on_collision_with_entity(|id_a, id_b, collision| ...)`.
- the engine's enums as Rust enums: `MyAvatar::get_raw_drive_key(DriveKeys::TranslateZ)?`.
- an entity's properties as one record, `darkride::EntityProperties`: a `with_<property>` setter and a reader per
  property, written from the engine's own description of the properties (the one the API reference is built
  from). Set the ones you mean to add or edit an entity; read them as their types from
  `Entities::get_entity_properties(id)?` (each an `Option`: there or not). Only the properties a script uses add to
  its module. A map by name (`Value::map([...])`) is still accepted wherever properties are an argument, and a
  property the record does not list goes by name (`with("name", value)`, `get("name")`).

```rust
let lamp = Entities::add_entity(
    EntityProperties::new()
        .with_entity_type("Light")
        .with_position(Vec3::new(0.0, 2.0, 0.0))
        .with_color(Color::new(255, 200, 120)),
)?;
let place = Entities::get_entity_properties(&lamp)?.position();
```

Every call gives a `Result`. `.or_log()` on it gives the value, or writes the failure to the script log with the
script's file and line and gives the type's empty value. A call that a world's script does not have says so in its
documentation.

Types: text and ids are `&str` going in and `String` coming out; numbers are `f64`, `i32`, `u32`, `i64`; `Vec3`,
`Quat`, `Vec2`; `PickRay`, `RayToEntityIntersectionResult`, `RayToAvatarIntersectionResult`, `Collision`,
`PointerEvent`, `Pose`, `Color` as structs; lists as slices going in and `Vec` coming out; one of the engine's objects
as `Option<Object>`. Anything else (a group of an entity's settings, such as `grab`, among them) is a `Value`.

The same pass writes `../typescript/darkride.d.ts`: the API as TypeScript definitions, for an editor's completion
in JavaScript scripts; and `darkride-agent.d.ts` and `darkride-entity-server.d.ts`, each with only that place's
globals, for a JavaScript agent script or server script.

## What the library gives

- `global("Name")`: one of the script's globals as an `Object`.
- `Object`: `call`, `get`, `set` (each a `Result`), `connect` for signals; `run` and `put` for calls and writes made
  for their effect (a failure is written to the script log with the script's file and line); `vec3`, `number`, `flag`,
  `text` to read a property as that type.
- `Value`: anything that crosses between the script and the engine (numbers, text, arrays, maps, engine objects,
  functions of the script). `Value::map([("type", "Box".into()), ...])` builds an object's properties.
- `Vec3`, with its arithmetic done inside the script (no call into the engine); `Quat`, `Vec2` and the record
  types above.
- `set_timeout`, `callback`, `callback_once`, `callback_returning`: functions of the script the engine calls.
- `print!`, `warn`, `error`: the script log.

A panic is written to the script log with its file and line (`panic at src/lib.rs:40:29: index out of bounds ...`);
the engine then stops that script and runs its stop function. Other scripts go on. `../examples/rust/faults` shows it.

## Entity scripts

A script attached to an entity (its `script` property, run by each visitor's client, or `serverScripts`, run by the
world's entity script server) is a type with the `EntityScript` trait, named once with `entity_script!`:

```rust
use darkride::api::Entities;
use darkride::{EntityProperties, EntityScript, OrLog, PointerEvent, Value};

struct Lamp {
    on: bool,
}

impl EntityScript for Lamp {
    const METHODS: &'static [&'static str] = &["isOn"];
    const REMOTELY_CALLABLE: &'static [&'static str] = &["isOn"];

    fn new(_entity: &str) -> Lamp {
        Lamp { on: false }
    }

    fn click_down_on_entity(&mut self, entity: &str, _event: &PointerEvent) {
        self.on = !self.on;
        Entities::edit_entity(entity, EntityProperties::new().with_visible(self.on)).or_log();
    }

    fn call(&mut self, _entity: &str, _method: &str, _params: &[String], _remote_caller: Option<&str>) -> Value {
        self.on.into()
    }
}

darkride::entity_script!(Lamp);
```

- The engine loads the module once for all the entities that name it; the library makes one `Lamp` per entity
  (`new`, then `preload`) and drops it when that entity's script is unloaded (after `unload`). Every method is told
  which entity it is called for.
- The handlers have a JavaScript entity script's names and arguments, as Rust types: `preload`, `unload`, the mouse,
  click and hover handlers (`&PointerEvent`), `enter_entity`, `leave_entity`, `collision_with_entity` (the other's
  id and a `&Collision`). Write the ones the script needs.
- `METHODS` names the script's own methods, the ones other scripts reach with `Entities.callEntityMethod`,
  `callEntityServerMethod` or `callEntityClientMethod`; `call` answers them.
- `REMOTELY_CALLABLE` names what a caller on another computer may reach, as `remotelyCallable` does in JavaScript.
  Anything not listed is refused for such a caller; `preload` and `unload` always are.
- While one of an entity's methods runs, another call for the same entity is not delivered into it (a method that
  makes the engine call back into its own entity); calls for other entities are.
- `entity_script!(Lamp, start)` or `(Lamp, start, stop)` also names functions that run once for the module.

In this release the engine runs a module as an entity script only where `DARKRIDE_WASM_ENTITY_SCRIPTS=1` is set in
the client's or server's environment (for development). `../examples/rust/button` is a whole one with its tests
(`testing::load_entity`, `call_entity`, `call_entity_method`, `unload_entity`).

## Agent scripts

An agent is a script the world's assignment client runs, with no visitor: one of a world's persistent scripts (its
domain settings, Scripts) or a resident's body. A Rust agent is a script as above (`script!(start)` or
`script!(start, stop)`) on `darkride::agent`; its URL ends in `.wasm`. No development switch is needed.

```rust
use darkride::agent::{Agent, Messages, Script};
use darkride::{print, OrLog};

fn start() {
    Agent::set_is_avatar(true).or_log();
    Messages::subscribe("my.channel").or_log();
    Messages::on_message_received(|channel, message, sender, _, _| {
        if channel == "my.channel" && message == "ping" {
            Messages::send_message("my.channel", "pong").or_log();
            print!("answered {sender}");
        }
    });
}

darkride::script!(start);
```

An agent that isn't signed in shows no display name to others; find its avatar in `AvatarList` by its session id.
`../examples/rust/agent` is a whole one with its test; `tests-manual/wasm-scripting/agent-rust.sh` runs it on a
world's servers beside the same agent in JavaScript.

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
