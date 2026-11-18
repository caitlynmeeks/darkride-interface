#!/bin/zsh
#
#  agent-rust.sh
#  tests-manual/wasm-scripting
#
#  Created by scripting on 2026-11-18.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
# An AGENT script written in Rust (tools/wasm-sdk/examples/rust/agent.wasm, on the typed API of darkride::agent) in
# the wasm sandbox (domain-sandbox.sh's, ports 43100-43102), with no client and no window. Three persistent scripts,
# served from this checkout on 127.0.0.1:43110 (http-echo.py): the Rust agent, its JavaScript twin
# (agent-rust-twin.js, the control) and a JavaScript driver (agent-rust-driver.js) that pings both, finds each one's
# avatar in AvatarList, pings again and asks both to stop. Each must answer, be an avatar, count its frames and say
# how it went when it stops. Agents need no development switch: the engine runs a .wasm persistent script as is.
# Prints the RUST-AGENT lines and the agents' own, then PASS or FAIL; the logs of the run are in results/agent-rust/.
# The sandbox's settings are put back as they were; a sandbox that was running before is started again, plain, at
# the end.
#   tests-manual/wasm-scripting/agent-rust.sh [seconds to wait at most, 75]
# RUST_AGENT_BUILD names another checkout's build to run the servers from. RUST_AGENT_MODULE names another module to
# run in place of examples/rust/agent.wasm (a path inside this checkout).
set -e
WAIT=${1:-75}
D=$(cd "$(dirname "$0")" && pwd)
CHECKOUT=$(cd "$D/../.." && pwd)
BUILD=$(cd "${RUST_AGENT_BUILD:-$CHECKOUT/build}" && pwd)
ROOT=$HOME/tivoli-sandboxes/wasm
SERVE=http://127.0.0.1:43110
OUT=$D/results/agent-rust
MODULE=$(cd "$(dirname "${RUST_AGENT_MODULE:-$CHECKOUT/tools/wasm-sdk/examples/rust/agent.wasm}")" && pwd)/$(basename "${RUST_AGENT_MODULE:-agent.wasm}")

case $MODULE in
    "$CHECKOUT"/*) ;;
    *) echo "the module must be inside this checkout (served from it): $MODULE" >&2; exit 1 ;;
esac

settings() {
    python3 - "$ROOT/domain-config.json" "$1" "$SERVE/${MODULE#$CHECKOUT/}" \
        "$SERVE/tests-manual/wasm-scripting/agent-rust-twin.js" "$SERVE/tests-manual/wasm-scripting/agent-rust-driver.js" <<'PY'
import json, os, sys
path, mode = sys.argv[1:3]
scripts = sys.argv[3:]
KEPT = path + ".before-agent-rust"
if mode == "off":
    if os.path.exists(KEPT):
        os.replace(KEPT, path)
    sys.exit(0)
if os.path.exists(KEPT):
    sys.exit("an earlier run's settings are still set aside (%s): put them back first" % KEPT)
config = {}
if os.path.exists(path):
    with open(path) as f:
        config = json.load(f)
    with open(KEPT, "w") as f:
        json.dump(config, f, indent=2)
else:
    with open(KEPT, "w") as f:
        json.dump({}, f)
config.setdefault("scripts", {})["persistent_scripts"] = [{"url": url, "num_instances": 1, "pool": ""} for url in scripts]
with open(path, "w") as f:
    json.dump(config, f, indent=2)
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

# the lines of the run: the driver's and the two agents' own (a log also quotes a script's source as it is
# downloaded, with \n in it)
lines() {
    find "$ROOT/logs" -type f -newer "$MARK" -exec grep -hE "RUST-AGENT|rust agent: |js agent: |panic|ERROR Loading module|Cannot compile|No module to run" {} + 2>/dev/null \
        | grep -v '\\n' | sed -E 's/^.*\] (\[[^]]*\] )?(RUST-AGENT|rust agent: |js agent: )/\2/' | awk '!seen[$0]++'
}

[ -x "$BUILD/domain-server/domain-server" ] || { echo "no domain-server in $BUILD" >&2; exit 1; }
[ -f "$MODULE" ] || { echo "no $MODULE: build the examples first (tools/wasm-sdk/examples/rust/build.sh)" >&2; exit 1; }
rm -rf "$OUT"
mkdir -p "$OUT" "$ROOT/logs"
python3 -I "$D/http-echo.py" 43110 "$CHECKOUT" > /dev/null 2>&1 &
HTTP_PID=$!
MARK=$(mktemp)
RESTORE=0
trap 'kill $HTTP_PID 2>/dev/null; rm -f "$MARK"; [ $RESTORE = 1 ] && { stop_sandbox; settings off; }' EXIT
WAS_RUNNING=0
[ -f "$ROOT/domain-server.pid" ] && kill -0 "$(cat "$ROOT/domain-server.pid")" 2>/dev/null && WAS_RUNNING=1
stop_sandbox
RESTORE=1
settings on
# the sandbox's seven servers (the six standard ones and its physics server) and the three agents: with one fewer,
# the last agent waits about 30 s for a free assignment client
SANDBOX_ASSIGNMENTS=10 "$HOME/git/tivolicloud/domain-sandbox.sh" wasm "$BUILD" 43102 > /dev/null
for i in $(seq 1 "$WAIT"); do
    sleep 1
    lines | grep -q "RUST-AGENT done" && break
done
sleep 2
lines > "$OUT/lines.txt"
find "$ROOT/logs" -type f -newer "$MARK" -exec cp {} "$OUT/" \;
stop_sandbox
settings off
RESTORE=0
if [ $WAS_RUNNING = 1 ]; then
    "$HOME/git/tivolicloud/domain-sandbox.sh" wasm "$BUILD" 43102 > /dev/null
fi
echo "== the lines:"
cat "$OUT/lines.txt"
RESULT=PASS
for needed in "RUST-AGENT RESULT rust PASS" "RUST-AGENT RESULT js PASS" "rust agent: started as" "rust agent: stopping after" "js agent: stopping after"; do
    grep -q "^$needed" "$OUT/lines.txt" || { echo "missing: $needed"; RESULT=FAIL; }
done
echo "== agent-rust: $RESULT"
[ $RESULT = PASS ]
