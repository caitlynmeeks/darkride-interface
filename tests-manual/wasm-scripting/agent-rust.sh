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
# avatar in AvatarList, lets both run 30 s, pings again and asks both to stop. Each must answer, be an avatar, count
# its frames, say how it went when it stops, leave AvatarList, and answer again once the domain server has started it
# again (a persistent script: the module loads a second time). Agents need no development switch: the engine runs a
# .wasm persistent script as is. Also printed, not judged: each agent's CPU over the 30 s (its assignment client's
# CPU time, by its pid), the servers' warnings and errors of the run, and any crash report from them.
# Prints the RUST-AGENT lines and the agents' own, then PASS or FAIL; the logs of the run are in results/agent-rust/.
# The sandbox's settings are put back as they were; a sandbox that was running before is started again, plain, at
# the end.
#   tests-manual/wasm-scripting/agent-rust.sh [seconds to wait at most, 150]
# RUST_AGENT_BUILD names another checkout's build to run the servers from. RUST_AGENT_MODULE names another module to
# run in place of examples/rust/agent.wasm (a path inside this checkout).
set -e
WAIT=${1:-150}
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

# the pid of the assignment client that first ran a script (its log lines carry the pid)
agent_pid() {
    find "$ROOT/logs" -type f -newer "$MARK" -exec grep -hE "\] \[[0-9]+\] \[[^]]*\] \[$1\] .*starting:$1" {} + 2>/dev/null \
        | sort | head -1 | sed -E "s/^.*\] \[([0-9]+)\] \[[^]]*\] \[$1\].*$/\1/"
}

# a process's CPU time so far, in seconds (ps prints [[dd-]hh:]mm:ss.cc)
cpu_seconds() {
    ps -o time= -p "$1" 2>/dev/null | awk -F'[-:]' '{ s = 0; for (i = 1; i <= NF; i++) s = s * 60 + $i; printf "%.2f", s }'
}

# both agents' CPU time at "measure start" and "measure end"
RUST_PID= JS_PID= RUST_CPU0= JS_CPU0= RUST_CPU1= JS_CPU1= MEASURE0= MEASURE1=
measure() {
    if [ -z "$MEASURE0" ] && lines | grep -q "^RUST-AGENT measure start"; then
        RUST_PID=$(agent_pid agent.wasm)
        JS_PID=$(agent_pid agent-rust-twin.js)
        RUST_CPU0=$(cpu_seconds "$RUST_PID") JS_CPU0=$(cpu_seconds "$JS_PID") MEASURE0=$(date +%s)
    fi
    if [ -n "$MEASURE0" ] && [ -z "$MEASURE1" ] && lines | grep -q "^RUST-AGENT measure end"; then
        RUST_CPU1=$(cpu_seconds "$RUST_PID") JS_CPU1=$(cpu_seconds "$JS_PID") MEASURE1=$(date +%s)
    fi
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
    measure
    lines | grep -q "RUST-AGENT done" && break
done
sleep 2
lines > "$OUT/lines.txt"
find "$ROOT/logs" -type f -newer "$MARK" -exec cp {} "$OUT/" \;
find "$HOME/Library/Logs/DiagnosticReports" -newer "$MARK" \( -name "assignment-client*" -o -name "domain-server*" \) 2>/dev/null > "$OUT/crash-reports.txt" || true
stop_sandbox
settings off
RESTORE=0
if [ $WAS_RUNNING = 1 ]; then
    "$HOME/git/tivolicloud/domain-sandbox.sh" wasm "$BUILD" 43102 > /dev/null
fi
echo "== the lines:"
cat "$OUT/lines.txt"
echo "== the assignment client (pid) of each start: the same pid twice = the second load in one process"
for script in agent.wasm agent-rust-twin.js; do
    starts=$(find "$OUT" -type f \( -name "*-stdout.txt" -o -name "*.log" \) -exec grep -hE "\] \[[0-9]+\] \[[^]]*\] \[$script\] .*starting:$script" {} + 2>/dev/null \
        | sort | sed -E "s/^\[([^]]*)\] .*\] \[([0-9]+)\] \[[^]]*\] \[$script\].*$/\2 (\1)/" | paste -sd ',' - | sed 's/,/, then /g')
    echo "$script: ${starts:-no start found}" | tee -a "$OUT/starts.txt"
done
echo "== CPU over the measure window (each agent's assignment client, by pid):"
if [ -n "$MEASURE1" ] && [ -n "$RUST_CPU1" ] && [ -n "$JS_CPU1" ]; then
    python3 -I -c 'import sys
r0, r1, j0, j1, t0, t1, rp, jp = sys.argv[1:9]
t = int(t1) - int(t0)
for name, a, b, pid in (("rust agent", r0, r1, rp), ("js twin", j0, j1, jp)):
    used = float(b) - float(a)
    print(f"{name} (pid {pid}): {used:.2f} s of CPU in {t} s = {100 * used / t:.1f} % of a core")' \
        "$RUST_CPU0" "$RUST_CPU1" "$JS_CPU0" "$JS_CPU1" "$MEASURE0" "$MEASURE1" "$RUST_PID" "$JS_PID" | tee "$OUT/cpu.txt"
else
    echo "not measured (pids: rust '$RUST_PID', js '$JS_PID')" | tee "$OUT/cpu.txt"
fi
echo "== the servers' warnings and errors of the run (by message, most first):"
find "$OUT" -type f \( -name "*-stdout.txt" -o -name "*-stderr.txt" -o -name "*.log" \) \
    -exec grep -hE "\] \[(WARNING|CRITICAL|FATAL|ERROR)\] " {} + 2>/dev/null | grep -v '\\n' \
    | sed -E 's/^\[[^]]*\] //; s/\[[0-9]+\] //; s/[{(]?[0-9a-f]{8}-[0-9a-f-]{27}[})]?/<id>/g; s/[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+:[0-9]+/<address>/g' \
    | sort | uniq -c | sort -rn > "$OUT/warnings.txt" || true
echo "$(awk '{ n += $1 } END { print n + 0 }' "$OUT/warnings.txt") lines, $(wc -l < "$OUT/warnings.txt" | tr -d ' ') kinds; the first 15:"
head -15 "$OUT/warnings.txt" | cut -c1-220
echo "== crash reports of the servers since the start: $(wc -l < "$OUT/crash-reports.txt" | tr -d ' ')"
cat "$OUT/crash-reports.txt"
RESULT=PASS
for needed in "RUST-AGENT RESULT rust PASS" "RUST-AGENT RESULT js PASS" "rust agent: started as" "rust agent: stopping after" "js agent: stopping after"; do
    grep -q "^$needed" "$OUT/lines.txt" || { echo "missing: $needed"; RESULT=FAIL; }
done
echo "== agent-rust: $RESULT"
[ $RESULT = PASS ]
