#!/bin/zsh
#
#  entity-server-rust.sh
#  tests-manual/wasm-scripting
#
#  Created by scripting on 2026-11-14.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
# An entity SERVER script written in Rust (tools/wasm-sdk/examples/rust/button.wasm) on the entity script server,
# in the wasm sandbox (domain-sandbox.sh's, ports 43100-43102), with no client and no window. Controls beside it:
# the same script in C (examples/c/entity.wasm) and in JavaScript (inline). Two boxes run the Rust module.
# The modules are served by the sandbox's own asset server (atp:/rust-server-proof/...): an entity server gives
# its script server no script from a private or loopback address. An agent (entity-server-rust-agent.js, served
# from this checkout on 127.0.0.1:43110) is the caller from another computer: `ping` is answered, with the
# caller's id; `describe` and the click handler are refused for it.
# Prints the RUST-SERVER lines and the scripts' own; the logs of the run are in results/entity-server-rust/.
# The sandbox's world, settings and assets are put back as they were; a sandbox that was running before is started
# again, plain, at the end.
#   tests-manual/wasm-scripting/entity-server-rust.sh [seconds to wait at most, 60]
# RUST_SERVER_BUILD names another checkout's build to run the servers from. RUST_SERVER_SWITCH=0 runs without
# the development switch (DARKRIDE_WASM_ENTITY_SCRIPTS=1): the modules are refused then, the JavaScript box works.
# RUST_SERVER_C_MODULE names another module to run on the "c" box in place of examples/c/entity.wasm.
set -e
WAIT=${1:-60}
D=$(cd "$(dirname "$0")" && pwd)
BUILD=$(cd "${RUST_SERVER_BUILD:-$D/../../build}" && pwd)
ROOT=$HOME/tivoli-sandboxes/wasm
SERVE=http://127.0.0.1:43110/tests-manual/wasm-scripting
OUT=$D/results/entity-server-rust
WORLD=$ROOT/entities/models.json.gz
EXAMPLES=$D/../../tools/wasm-sdk/examples
C_MODULE=${RUST_SERVER_C_MODULE:-$EXAMPLES/c/entity.wasm}

settings() {
    python3 - "$ROOT/domain-config.json" "$1" "$SERVE/entity-server-rust-agent.js" <<'PY'
import json, os, sys
path, mode, agent = sys.argv[1:4]
config = {}
if os.path.exists(path):
    with open(path) as f:
        config = json.load(f)
if mode == "on":
    config.setdefault("scripts", {})["persistent_scripts"] = [{"url": agent, "num_instances": 1, "pool": ""}]
else:
    config.get("scripts", {}).pop("persistent_scripts", None)
    if config.get("scripts") == {}:
        config.pop("scripts")
with open(path, "w") as f:
    json.dump(config, f, indent=2)
PY
}

# on: the two modules are added to the sandbox's asset server (a file named by its SHA-256, a line in map.json);
# off: map.json is put back, and a file this run added is removed.
assets() {
    python3 - "$1" "$ROOT/assets" "button.wasm=$EXAMPLES/rust/button.wasm" "entity.wasm=$C_MODULE" <<'PY'
import hashlib, json, os, shutil, sys
mode, root = sys.argv[1:3]
modules = sys.argv[3:]
mapping, kept, added = (os.path.join(root, name) for name in ("map.json", "map.json.before-rust-proof", "added-by-rust-proof.txt"))
if mode == "off":
    if os.path.exists(added):
        with open(added) as f:
            for name in f.read().split():
                path = os.path.join(root, "files", name)
                if os.path.exists(path):
                    os.remove(path)
        os.remove(added)
    if os.path.exists(kept):
        os.replace(kept, mapping)
    sys.exit(0)
if os.path.exists(kept):
    sys.exit("an earlier run's map.json is still set aside (%s): put it back first" % kept)
os.makedirs(os.path.join(root, "files"), exist_ok=True)
paths = {}
if os.path.exists(mapping):
    with open(mapping) as f:
        paths = json.load(f)
    shutil.copy2(mapping, kept)
else:
    with open(kept, "w") as f:
        json.dump({}, f)
new = []
for served, module in (pair.split("=", 1) for pair in modules):
    with open(module, "rb") as f:
        data = f.read()
    name = hashlib.sha256(data).hexdigest()
    target = os.path.join(root, "files", name)
    if not os.path.exists(target):
        with open(target, "wb") as f:
            f.write(data)
        new.append(name)
    paths["/rust-server-proof/" + served] = name
with open(added, "w") as f:
    f.write("\n".join(new))
with open(mapping, "w") as f:
    json.dump(paths, f, indent=1)
PY
}

# on: the sandbox's world is set aside and a world of the four boxes takes its place (so no other server script
# of the world runs beside them); off: the world is put back as it was. The domain-server keeps its own copy of
# the world and hands it to the entity server, so both files are swapped.
world() {
    python3 - "$1" "$WORLD" "$ROOT/appdata/entities/models.json.gz" <<'PY'
import gzip, json, os, shutil, sys, uuid
mode = sys.argv[1]
paths = sys.argv[2:]
KEPT = ".before-rust-proof"
NONE = ".none-before-rust-proof"
if mode == "off":
    for path in paths:
        if os.path.exists(path + KEPT):
            os.replace(path + KEPT, path)
        elif os.path.exists(path + NONE):
            os.remove(path + NONE)
            if os.path.exists(path):
                os.remove(path)
    sys.exit(0)
JS = ("(function () { var clicks = 0; this.remotelyCallable = ['ping'];"
      " this.preload = function (id) { print('js button: preload ' + id); Entities.editEntity(id, { name: 'button: loaded' }); };"
      " this.clickDownOnEntity = function (id) { clicks += 1; Entities.editEntity(id, { name: 'button: ' + clicks + ' clicks' }); };"
      " this.describe = function (id) { Entities.editEntity(id, { name: 'button: described' }); };"
      " this.ping = function (id, params) { Entities.editEntity(id, { name: 'button: pinged with \"' + params[0] + '\" by ' + (Script.remoteCallerID || 'a local script') }); };"
      " })")
SCRIPTS = [("js", JS), ("c", "atp:/rust-server-proof/entity.wasm"),
           ("rust A", "atp:/rust-server-proof/button.wasm"), ("rust B", "atp:/rust-server-proof/button.wasm")]
world = {"DataVersion": 0, "Entities": [], "Id": "{%s}" % uuid.uuid4(), "Version": 142}
for path in paths:
    if os.path.exists(path + KEPT) or os.path.exists(path + NONE):
        sys.exit("an earlier run's world is still set aside (%s%s): put it back first" % (path, KEPT))
if os.path.exists(paths[0]):
    with gzip.open(paths[0], "rt") as f:
        before = json.load(f)
    world.update({key: before[key] for key in ("Id", "Version", "DataVersion") if key in before})
world["DataVersion"] += 1
for index, (label, script) in enumerate(SCRIPTS):
    world["Entities"].append({"id": "{%s}" % uuid.uuid4(), "type": "Box", "name": label + ": pending",
                              "description": "rust-server-proof: " + label, "visible": False,
                              "position": {"x": index, "y": 0, "z": 0}, "dimensions": {"x": 0.1, "y": 0.1, "z": 0.1},
                              "color": {"red": 120, "green": 120, "blue": 200}, "collisionless": True,
                              "serverScripts": script})
for path in paths:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path):
        shutil.copy2(path, path + KEPT)
    else:
        open(path + NONE, "w").close()
    with gzip.open(path, "wt") as f:
        json.dump(world, f)
PY
}

stop_sandbox() {
    for part in domain-server assignment-client; do
        [ -f "$ROOT/$part.pid" ] && kill "$(cat "$ROOT/$part.pid")" 2>/dev/null || true
        rm -f "${ROOT:?}/${part:?}.pid"
    done
    for i in $(seq 1 15); do
        pgrep -f "$BUILD/(domain-server|assignment-client)" > /dev/null || return 0
        sleep 1
    done
    echo "servers of $BUILD still running after 15 s" >&2
}

# the lines of the run: the agent's and the server scripts' own (a log also quotes a script's source as it is
# downloaded, with \n in it)
lines() {
    find "$ROOT/logs" -type f -newer "$MARK" -exec grep -hE "RUST-SERVER|button: |entity\.wasm: |not remotely callable|not enabled|panic" {} + 2>/dev/null \
        | grep -v '\\n' | sed -E 's/^.*\] (\[[^]]*\] )?(RUST-SERVER|js button: |button: |entity\.wasm: |Method )/\2/' | awk '!seen[$0]++'
}

[ -x "$BUILD/domain-server/domain-server" ] || { echo "no domain-server in $BUILD" >&2; exit 1; }
for module in "$EXAMPLES/rust/button.wasm" "$C_MODULE"; do
    [ -f "$module" ] || { echo "no $module: build the examples first" >&2; exit 1; }
done
rm -rf "$OUT"
mkdir -p "$OUT" "$ROOT/logs"
python3 -I "$D/http-echo.py" 43110 "$D/../.." > /dev/null 2>&1 &
HTTP_PID=$!
MARK=$(mktemp)
RESTORE=0
trap 'kill $HTTP_PID 2>/dev/null; rm -f "$MARK"; [ $RESTORE = 1 ] && { stop_sandbox; world off; assets off; settings off; }' EXIT
WAS_RUNNING=0
[ -f "$ROOT/domain-server.pid" ] && kill -0 "$(cat "$ROOT/domain-server.pid")" 2>/dev/null && WAS_RUNNING=1
stop_sandbox
RESTORE=1
world on
assets on
settings on
if [ "${RUST_SERVER_SWITCH:-1}" = 1 ]; then
    export DARKRIDE_WASM_ENTITY_SCRIPTS=1
fi
SANDBOX_ASSIGNMENTS=7 "$HOME/git/tivolicloud/domain-sandbox.sh" wasm "$BUILD" 43102 > /dev/null
for i in $(seq 1 "$WAIT"); do
    sleep 1
    lines | grep -q "RUST-SERVER done" && break
done
sleep 1
lines > "$OUT/lines.txt"
find "$ROOT/logs" -type f -newer "$MARK" -exec cp {} "$OUT/" \;
stop_sandbox
world off
assets off
settings off
RESTORE=0
if [ $WAS_RUNNING = 1 ]; then
    ( unset DARKRIDE_WASM_ENTITY_SCRIPTS; "$HOME/git/tivolicloud/domain-sandbox.sh" wasm "$BUILD" 43102 > /dev/null )
fi
echo "== the lines:"
cat "$OUT/lines.txt"
grep -q "RUST-SERVER done" "$OUT/lines.txt"
