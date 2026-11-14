#!/bin/zsh
#
#  dump-server-api.sh
#  tests-manual/wasm-scripting
#
#  Created by scripting on 2026-11-14.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
# Dump the API a script sees on the servers, in the wasm sandbox (domain-sandbox.sh's, ports 43100-43102), with no
# client and no window: an agent (dump-agent-api.js, a persistent script) and the entity script server (an entity in
# the sandbox's world whose server script is a few inline lines). The agent's script is served from this checkout on
# 127.0.0.1:43110 (http-echo.py). Writes results/api-agent.json and results/api-entity_server.json beside this
# script; the logs of the run are in results/dump-server-api/. The sandbox's world and settings are put back as they
# were; a sandbox that was running before is started again, plain, at the end.
#   tests-manual/wasm-scripting/dump-server-api.sh [seconds to wait at most, 60]
# DUMP_API_BUILD names another checkout's build to run the servers from.
set -e
WAIT=${1:-60}
D=$(cd "$(dirname "$0")" && pwd)
BUILD=$(cd "${DUMP_API_BUILD:-$D/../../build}" && pwd)
ROOT=$HOME/tivoli-sandboxes/wasm
SERVE=http://127.0.0.1:43110/tests-manual/wasm-scripting
OUT=$D/results/dump-server-api
WORLD=$ROOT/entities/models.json.gz
ENTITY_NAME=api-dump-server
# the entity's server script, as inline code: an entity server gives its script server no script from a private or
# loopback address, so the kit's own web server cannot serve this one
SERVER_SCRIPT="(function () { this.preload = function (entityID) { var ok = Script.dumpApi('api-entity_server.json'); print('WASM-API entity_server context ' + (ok ? 'written' : 'FAILED')); }; })"

settings() {
    python3 - "$ROOT/domain-config.json" "$1" "$SERVE/dump-agent-api.js" <<'PY'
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

# on: the sandbox's world is set aside and a world of one small invisible box takes its place, whose server script
# writes the list (so no other server script of the world runs beside it); off: the world is put back as it was.
# The domain-server keeps its own copy of the world and hands it to the entity server, so both files are swapped.
world() {
    python3 - "$1" "$ENTITY_NAME" "$SERVER_SCRIPT" "$WORLD" "$ROOT/appdata/entities/models.json.gz" <<'PY'
import gzip, json, os, shutil, sys, uuid
mode, name, script = sys.argv[1:4]
paths = sys.argv[4:]
KEPT = ".before-api-dump"
NONE = ".none-before-api-dump"
if mode == "off":
    for path in paths:
        if os.path.exists(path + KEPT):
            os.replace(path + KEPT, path)
        elif os.path.exists(path + NONE):
            os.remove(path + NONE)
            if os.path.exists(path):
                os.remove(path)
    sys.exit(0)
world = {"DataVersion": 0, "Entities": [], "Id": "{%s}" % uuid.uuid4(), "Version": 142}
for path in paths:
    if os.path.exists(path + KEPT) or os.path.exists(path + NONE):
        sys.exit("an earlier run's world is still set aside (%s%s): put it back first" % (path, KEPT))
if os.path.exists(paths[0]):
    with gzip.open(paths[0], "rt") as f:
        before = json.load(f)
    world.update({key: before[key] for key in ("Id", "Version", "DataVersion") if key in before})
world["DataVersion"] += 1
world["Entities"] = [{"id": "{%s}" % uuid.uuid4(), "type": "Box", "name": name, "visible": False,
                      "position": {"x": 0, "y": 0, "z": 0}, "dimensions": {"x": 0.1, "y": 0.1, "z": 0.1},
                      "collisionless": True, "serverScripts": script}]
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

# the printed WASM-API lines of the run (a log also quotes a script's source as it is downloaded)
lines() {
    find "$ROOT/logs" -type f -newer "$MARK" -exec grep -h "WASM-API" {} + 2>/dev/null | grep -v '\\n' \
        | sed 's/.*WASM-API /WASM-API /' | sort -u
}

[ -x "$BUILD/domain-server/domain-server" ] || { echo "no domain-server in $BUILD" >&2; exit 1; }
rm -rf "$OUT"
mkdir -p "$OUT" "$ROOT/logs"
python3 -I "$D/http-echo.py" 43110 "$D/../.." > /dev/null 2>&1 &
HTTP_PID=$!
MARK=$(mktemp)
RESTORE=0
trap 'kill $HTTP_PID 2>/dev/null; rm -f "$MARK"; [ $RESTORE = 1 ] && { stop_sandbox; world off; settings off; }' EXIT
WAS_RUNNING=0
[ -f "$ROOT/domain-server.pid" ] && kill -0 "$(cat "$ROOT/domain-server.pid")" 2>/dev/null && WAS_RUNNING=1
stop_sandbox
# lists of an earlier run must not pass for this one's
find "$ROOT/appdata" -path "*/api-dumps/api-*.json" -delete 2>/dev/null || true
RESTORE=1
world on
settings on
SANDBOX_ASSIGNMENTS=7 "$HOME/git/tivolicloud/domain-sandbox.sh" wasm "$BUILD" 43102 > /dev/null
for i in $(seq 1 "$WAIT"); do
    sleep 1
    [ "$(lines | grep -c "context")" -ge 2 ] && break
done
sleep 1
lines > "$OUT/lines.txt"
find "$ROOT/logs" -type f -newer "$MARK" -exec cp {} "$OUT/" \;
stop_sandbox
world off
settings off
RESTORE=0
FOUND=0
for context in agent entity_server; do
    file=$(find "$ROOT/appdata" -path "*/api-dumps/api-$context.json" 2>/dev/null | head -1)
    if [ -n "$file" ]; then
        mv "$file" "$D/results/api-$context.json"
        FOUND=$((FOUND + 1))
    else
        echo "no api-$context.json was written" >&2
    fi
done
if [ $WAS_RUNNING = 1 ]; then
    "$HOME/git/tivolicloud/domain-sandbox.sh" wasm "$BUILD" 43102 > /dev/null
fi
echo "== the lines:"
cat "$OUT/lines.txt"
ls -la "$D"/results/api-agent.json "$D"/results/api-entity_server.json 2>/dev/null || true
[ $FOUND = 2 ]
