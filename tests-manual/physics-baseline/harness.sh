# harness.sh: sourced by the physics-baseline runners (PHYSICS.md round 9), and the shared test launcher for any test
# that starts clients on a shared machine. The pieces every runner needs, written once: clients walled off from the
# user's own settings and identity, small in a corner, titled as tests and taking turns through the machine lock, the
# sandbox started and stopped by the pids it recorded, the earlier runs' entities taken out of its world, and each
# client's ktx cache deleted when it exits (0.3 to 1.5 GB each; forty of them filled the disk on 10-18). POSIX sh, so
# the sh runners (run.sh, run-pair.sh) and the zsh ones can all source it. The caller sets BIN (the client), R (the
# results dir), and if it likes SESSION (who runs the test: in the title and the lock), CLIENT_WINDOW, SANDBOX,
# DOMAIN_SANDBOX and MACHINE_LOCK before sourcing.
#
#   wall <name>                      $R/<name>-home with config, data and snaps, Interface.json seeded with the
#                                    snapshots folder (without it a folder dialog blocks the client) and the window's
#                                    place, CLIENT_WINDOW: 800 x 600 (the least the client takes) at the bottom right
#                                    of a 1920 x 1080 screen unless the caller says otherwise
#   client <name> <args...>          the client walled off in $R/<name>-home, --allowMultipleInstances (a second
#                                    client would otherwise hand its --url to one already running and exit) and
#                                    --tokens "{}" (no sign-in), stdout and stderr to $R/<name>.log; the ktx cache
#                                    and web folder are deleted when it exits (kept with KEEP_KTX=1, for a warm run of the same
#                                    client next). Titled "Darkride - $SESSION - TEST, not yours" ("QUIET TEST" while
#                                    the lock is held --quiet) unless the runner passes its own --clientLabel; the
#                                    client takes its Dock icon from those words (TestClientIcon.h). Takes the machine lock first (lock_take), unless
#                                    this run holds it already. Environment set by the caller (TIVOLI_PACKET_LOSS,
#                                    TIVOLI_PACKET_DELAY_MS) passes through. On macOS it starts in the background,
#                                    never in front of the window the user is typing in (see client_start).
#   client_start <log> <args...>     starts $BIN with its output in <log> and waits for it to quit. On macOS, through
#                                    `open -g -n -W` with Qt's activation switched off: a binary run straight from a
#                                    shell is brought to the front by macOS at launch and by Qt when it has launched,
#                                    and takes the keyboard. open passes on only the environment it's given, so the
#                                    TIVOLI_, HIFI_, DARKRIDE_, QT_, QSG_, XDG_, DYLD_ and CFFIXED_ variables are handed
#                                    over; the client's exit status isn't, so the system log's record of its end is
#                                    read instead (client_exit_line). That record stays in the log's memory for a few
#                                    seconds only, so a `log stream` started just before the launch catches it as it
#                                    happens, in <log>.ends (mode 600, the stream's pid in <log>.ends.pid; both deleted
#                                    after, and the client's own record is in the end line; see client_start's body for
#                                    a run killed before its end). CLIENT_END_STREAM=0 leaves the stream out.
#                                    A caller's set -e is switched off for the call and put back after it: one grep
#                                    finding nothing would otherwise end the caller before the end lines (11-18).
#                                    A release build (bundle id com.tivolicloud.interface: 1.0.x, PRODUCTION builds)
#                                    shares the installed Darkride's "Tivoli Cloud VR" folders, and 1.0.x writes its
#                                    log, QML cache and web data there whatever XDG_CONFIG_HOME and TIVOLI_APP_DATA_DIR
#                                    say: such a client gets CFFIXED_USER_HOME=<log>.home (where Foundation, and so Qt,
#                                    puts ~/Library; HOME doesn't move it) unless the caller set one, and once it has
#                                    quit, "WALLED OFF" or "NOT WALLED OFF" says whether ~/Library's Tivoli Cloud VR
#                                    folders changed while it ran. Its caches, the ktx cache too (unless KEEP_KTX=1),
#                                    are deleted after; its log stays. A dev or test build's folders are the user's too
#                                    ("Tivoli Cloud VR - dev"), and TIVOLI_APP_DATA_DIR doesn't move Qt's own caches: it
#                                    gets <the app's folder>/.wall-home, one per build tree, kept between runs so its QML
#                                    cache stays warm after the build's first launch. A caller's CFFIXED_USER_HOME is left
#                                    alone; CLIENT_REAL_HOME=1 keeps the real ~/Library: Caity's own hand tests only.
#                                    CLIENT_FOREGROUND=1 opens it in front
#                                    instead, still through open (a client someone plays, or a timing run that needs
#                                    the window on top). Elsewhere than macOS it runs the binary straight.
#                                    The client's pid goes in <log>.pid while it runs; CLIENT_TIMEOUT=<s> stops a
#                                    client still running after that long (SIGTERM, then SIGKILL after 5 s).
#                                    CLIENT_OPEN_URL=<url> (macOS) gives the starting client a link the way a browser
#                                    does (the get-URL Apple Event), to that bundle only; --url takes another path.
#                                    client_start also passes -NSAutoFillHeuristicsEnabled NO (AppKit's argument domain;
#                                    the client's own parser lists it as unknown and goes on): AutoFill starts a
#                                    SafariPlatformSupport.Helper when the app becomes active, and the helper outlives
#                                    the client; 422 of them used up launchservicesd and brought a Mac down
#                                    (2026-10-25). The background launch never activates it; this covers a click.
#                                    It passes --noAudioInput too (no microphone, so no macOS permission prompt over
#                                    the test); CLIENT_MIC=1 keeps the microphone for a test that needs it.
#                                    It exports DARKRIDE_AUTO_AVATAR_PICTURES=0 unless the caller set it: a test client
#                                    takes no automatic avatar pictures (their secondary camera would switch on in the
#                                    middle of a timing run); DARKRIDE_AUTO_AVATAR_PICTURES=1 for a test of the pictures.
#                                    When the client has quit, the macOS helper services it left running are stopped
#                                    (stop_client_helpers), whichever way it was launched.
#                                    The window, checked twice (editor-ui's kit check, 11-07): before the start, the size
#                                    the client was given (WindowGeometry in each Interface.json under XDG_CONFIG_HOME,
#                                    which wall writes) must be 800 x 600 to 1100 x 800, or it refuses to start ("WINDOW
#                                    REFUSED", status 1): under 800 x 600 the client throws the size away and opens on
#                                    the whole main screen, behind the user's apps. After it quits, the client's own
#                                    "main window at the start" line must say it opened where it was asked, or it ends
#                                    "WINDOW FAIL" (status 4). The 1100 x 800 limit is for clients in the background: a
#                                    run in front (CLIENT_FOREGROUND=1, with the lock --front) has its size as part of
#                                    the test, and CLIENT_BIG=1 lifts it for a background one (on Caity's word only).
#                                    Caity's own clients (label "Darkride - Caity - ...") aren't checked.
#   window_asked                     the size check alone: prints the rects asked, or why not (status 1)
#   stop_client_helpers <pid> <since> [<ends>]
#                                    stops the VT decoder and encoder services and the Safari helper whose own logs
#                                    name client <pid> since <since> ("YYYY-mm-dd HH:MM:SS"), and nothing else; <ends>,
#                                    client_start's live capture, is read beside the system log
#   client_exit_line <pid> <log> [<since>]
#                                    one line when client <pid> has gone (macOS): when, how it ended (its exit status,
#                                    or the signal that ended it, from launchd's record: client_start's live capture in
#                                    <log>.ends, else the system log since <since>, "YYYY-mm-dd HH:MM:SS", or the last 2
#                                    minutes) and when its log last wrote; printed, and added to the end of <log>. With
#                                    no record it says so, and whether the client's own log ends "Normal exit."
#   lock_take [purpose] [minutes] [--quiet]   (LOCK_FLAGS=--quiet or --front in the environment asks the same for every
#                                             take of the run, client_start's included)
#                                    waits for the machine lock and holds it until this runner exits (or lock_give):
#                                    one test with windows on the GPU at a time. --quiet for timing runs (no builds).
#                                    Without the lock script (another machine) it says so and goes on.
#   lock_give                        lets the machine lock go before the runner ends
#   sandbox_stop                     stops this sandbox's servers by the pids in $SANDBOX/*.pid, each checked to be a
#                                    domain-server or assignment-client of ours, and deletes the pid files
#   sandbox_clean_world <name>...    takes the entities whose name starts with (or is) one of the names out of the
#                                    sandbox's world file; an earlier run's entities (lifetime 600 s) would otherwise
#                                    still be in the world beside this run's
#   sandbox_start <build> <port>     turns the physics server on in the sandbox's config (off by default), starts the
#                                    sandbox from the build with domain-sandbox.sh and waits for the physics server
#                                    (the sandbox's monitor adds the seventh service at its spare check, up to 30 s)
#   build_check <binary> <build>     refuses a program older than a shared library it loads from the build: a ninja
#                                    run stopped halfway (10-30: crashes like memory corruption). client_start and
#                                    sandbox_start call it; FORCE=1 starts the program anyway
#   sandbox_copy_logs                copies the sandbox's assignment-client and domain-server logs beside the results
#                                    (a restart overwrites them)
#   wait_for_client <name> [s]       waits until the client's log says its physics is on (its loading screen has lifted:
#                                    the world is in), up to s seconds (180): the second client of a pair must not start
#                                    before the first has the world, or it misses the cabin (a cold cache under 5 % loss
#                                    took 90 s to load the sandbox's world on 10-19, 20 s without loss). The time a
#                                    client waits for the machine lock before it starts doesn't count.

SANDBOX=${SANDBOX:-$HOME/tivoli-sandboxes/physics}
DOMAIN_SANDBOX=${DOMAIN_SANDBOX:-$HOME/git/tivolicloud/domain-sandbox.sh}   # darkride-ops' sandbox starter
MACHINE_LOCK=${MACHINE_LOCK:-$HOME/git/tivolicloud/machine-lock.sh}         # darkride-ops' lock for the shared Mac
# who runs the test, in the window title and the machine lock; physics' runners came first and keep the default
[ -n "${SESSION:-}" ] || echo "harness.sh: SESSION not set, so titles and the machine lock say \"physics\" (set SESSION=<your session>)" >&2
SESSION=${SESSION:-physics}
CLIENT_WINDOW=${CLIENT_WINDOW:-@Rect(1110 470 800 600)}
# a walled client names no live host (security, 11-18): signed out, it would send a key to the live metaverse and look
# names up there. Test worlds are files or local sandboxes. A kit that needs the live metaverse (signed in, a place name,
# a lookup) sets HIFI_METAVERSE_URL=https://vr.darkride.ai itself, also for an app it opens on its own (this export
# reaches that app through `open`), AND checks the app's 'AccountManager URL ...' log line before anyone types
# (security 11-19; qa-darkside156's run.sh is the pattern)
[ -n "${HIFI_METAVERSE_URL:-}" ] ||
    echo "harness.sh: HIFI_METAVERSE_URL not set, so clients get http://127.0.0.1:9 (no metaverse; set https://vr.darkride.ai for the live one)" >&2
export HIFI_METAVERSE_URL=${HIFI_METAVERSE_URL:-http://127.0.0.1:9}

wall() {
    mkdir -p "$R/$1-home/data" "$R/$1-home/snaps"
    # a dev build keeps its settings under "Tivoli Cloud VR - dev", a PRODUCTION build under "Tivoli Cloud VR" (avatars)
    for _org in "Tivoli Cloud VR - dev" "Tivoli Cloud VR"; do
        mkdir -p "$R/$1-home/config/$_org"
        [ -f "$R/$1-home/config/$_org/Interface.json" ] ||
            echo "{\"snapshotsLocation\": \"$R/$1-home/snaps\", \"WindowGeometry\": \"$CLIENT_WINDOW\"}" \
                > "$R/$1-home/config/$_org/Interface.json"
    done
}

# --pid $$: the lock is this runner's ($$ is the runner's shell in a background client too) and is freed when it exits;
# LOCK_PID=<pid> ties it to another process instead (a launcher that returns while its client runs, as social's does)
lock_take() {
    if [ ! -x "$MACHINE_LOCK" ]; then
        [ -n "${_lock_said:-}" ] || echo "no machine lock at $MACHINE_LOCK: going on without one"
        _lock_said=1; return 0
    fi
    # LOCK_FLAGS=--quiet (or --front) in the environment asks for a quiet machine: builds through machine-lock.sh build
    # wait, and the take waits for running ones; empty = a plain take, as before (physics, 2026-11-04)
    "$MACHINE_LOCK" take "$SESSION" "${1:-test run $(basename "$R")}" "${2:-30}" --pid "${LOCK_PID:-$$}" ${3:+"$3"} ${LOCK_FLAGS:-}
}

lock_give() {
    [ ! -x "$MACHINE_LOCK" ] || "$MACHINE_LOCK" give "$SESSION"
}

# stop_client_helpers <client pid> <since>: stops the macOS helper services a client left running when it quit
# (performance, 2026-10-25): VTDecoderXPCService and VTEncoderXPCService (~31 MB a pair, from QtWebEngine checking the
# video formats at start-up, whichever way the client was launched), com.apple.SafariPlatformSupport.Helper, and
# MTLCompilerService (13-54 MB, left by a client that compiled shaders; performance, 10-25).
# Each logs "invalidated because the client process (pid N) ... exited" and stays alive. Only the helpers whose own log
# names this client are stopped, by pid, after checking the pid is still that service: never another app's.
# <ends> (client_start's live capture) holds those lines too, for any the system log kept in memory only (11-19).
stop_client_helpers() {
    _helpers=$( { [ -z "${3:-}" ] || grep -a "client process (pid $1)" "$3" 2>/dev/null
                  /usr/bin/log show --start "$2" --style compact --predicate \
        "(process == \"VTDecoderXPCService\" OR process == \"VTEncoderXPCService\" OR process == \"com.apple.SafariPlatformSupport.Helper\" OR process == \"MTLCompilerService\") AND eventMessage CONTAINS \"client process (pid $1)\"" \
        2>/dev/null; } |
        grep -oE '(VTDecoderXPCService|VTEncoderXPCService|com\.apple\.SafariPlatformSupport\.Helper|MTLCompilerService)\[[0-9]+' | sort -u)
    [ -n "$_helpers" ] || return 0
    # SIGTERM, then after 3 s SIGKILL for any that's still alive and still that service (social's fallback)
    for _signal in TERM KILL; do
        [ "$_signal" = TERM ] || sleep 3
        for _helper in $(printf '%s\n' "$_helpers"); do
            _service=${_helper%%\[*}; _hpid=${_helper##*\[}
            ps -o command= -p "$_hpid" 2>/dev/null | grep -q "$_service" || continue
            # a service can serve several processes (an MTLCompilerService serves WindowServer too): kept while any
            # peer of its own, other than this client, is still alive (performance's check, 10-25)
            if [ "$_signal" = TERM ]; then
                # (each "|| :": a caller's set -e must not end the run when a lookup finds nothing)
                _started=$(date -j -f "%a %b %d %T %Y" "$(ps -o lstart= -p "$_hpid")" '+%Y-%m-%d %H:%M:%S' 2>/dev/null) || :
                _others=$(/usr/bin/log show --start "${_started:-$2}" --style compact \
                    --predicate "processID == $_hpid AND eventMessage CONTAINS \"peer[\"" 2>/dev/null |
                    grep -oE 'peer\[[0-9]+' | grep -oE '[0-9]+' | sort -u | grep -vx "$1") || :
                _busy=""
                for _peer in $(printf '%s\n' "$_others"); do
                    # ps, not kill -0: a peer can be another user's (WindowServer), which kill -0 can't signal
                    ps -p "$_peer" > /dev/null 2>&1 && _busy="$_busy $_peer"
                done
                if [ -n "$_busy" ]; then
                    echo "kept $_service $_hpid: it also serves$_busy"
                    continue
                fi
            fi
            kill -"$_signal" "$_hpid" && echo "stopped $_service $_hpid ($_signal), left by client $1"
        done
    done
}

# How a client launched through open ended (performance, qa, 10-28): open's own status says nothing about the client,
# which isn't the runner's child. launchd reports each app's end to RunningBoard, which logs it as
# "[app<...>:<pid>] termination reported by launchd (<namespace>, <code>, <wait status>)": namespace 0 is the app's own
# exit (the status as wait gives it), 2 a signal (code = its number), 15 RunningBoard's own kill. Two clients that
# vanished with no crash report on 10-28 were SIGSEGV there.
# That line lives in the system log's memory for a few seconds and is never written to disk: `log show` after the
# client had gone missed it about one run in three under load (11-18/19: "no record of its end", the client's log
# ending "Normal exit."). client_start's `log stream` catches it live in <log>.ends, read first; `log show` stays as
# the fallback (a caller of this function alone, or a stream that didn't start).
client_exit_line() {
    _gone=$(date '+%H:%M:%S')
    _entry=""; _try=0
    if [ -f "$2.ends" ]; then
        # it can come a moment after open -W returns: up to 5 s
        while [ -z "$_entry" ] && [ "$_try" -lt 20 ]; do
            [ "$_try" = 0 ] || sleep 0.25
            _entry=$(grep -aE ":$1\] termination reported by launchd \([0-9-]+, [0-9-]+, [0-9-]+\)" "$2.ends" 2>/dev/null | tail -1)
            _try=$((_try + 1))
        done
        _try=0
    fi
    while [ -z "$_entry" ] && [ "$_try" -lt 5 ]; do
        [ "$_try" = 0 ] || sleep 1
        _entry=$(/usr/bin/log show --style compact --start "${3:-$(date -v-2M '+%Y-%m-%d %H:%M:%S')}" --predicate \
            "process == \"runningboardd\" AND eventMessage CONTAINS \":$1] termination reported by launchd\"" 2>/dev/null |
            grep -E 'termination reported by launchd \([0-9-]+, [0-9-]+, [0-9-]+\)' | tail -1)
        _try=$((_try + 1))
    done
    # the record's own time (compact style: "YYYY-mm-dd HH:MM:SS.mmm ..."), and its three numbers
    [ -z "$_entry" ] || _gone=$(printf '%s\n' "$_entry" | cut -c12-23)
    _record=$(printf '%s\n' "$_entry" | grep -oE 'launchd \([0-9-]+, [0-9-]+, [0-9-]+\)' | grep -oE '[0-9-]+, [0-9-]+, [0-9-]+') || :
    if [ -z "$_record" ]; then
        # never "exited with status 0" without the record; the client's own last line says whether it got to its end
        # (main.cpp's "Normal exit.", after which only Qt's shutdown warnings follow)
        if tail -n 20 "$2" 2>/dev/null | grep -aq '\] Normal exit\.$'; then
            _how="no record of its end in the system log; its own log ends \"Normal exit.\""
        else
            _how="no record of its end in the system log, and no \"Normal exit.\" at the end of its own log"
        fi
    else
        _ns=${_record%%,*}; _rest=${_record#*, }; _code=${_rest%%,*}; _wait=${_rest#*, }
        _sig=$((_wait & 127))
        if [ "$_ns" = 2 ]; then
            _sig=$_code
        fi
        if [ "$_ns" = 0 ] && [ "$_sig" = 0 ]; then
            _how="exited with status $((_wait >> 8))"
        elif [ "$_ns" = 0 ] || [ "$_ns" = 2 ]; then
            _how="ended by signal SIG$(kill -l "$_sig" 2>/dev/null || echo "$_sig")"
            case "$_sig" in
                4|5|6|7|8|10|11) _how="$_how, a crash" ;;
            esac
        elif [ "$_ns" = 15 ]; then
            _how="stopped by macOS (RunningBoard), wait status $_wait"
        else
            _how="ended (launchd's record: $_record)"
        fi
    fi
    _last=$(tail -n 400 "$2" 2>/dev/null | grep -aoE '^\[[0-9/]+ [0-9:]+\]' | tail -1)
    _line="client_start: client $1 gone at $_gone, $_how; its log's last line at ${_last:-(none)}"
    echo "$_line" >> "$2"
    case "$_how" in
        "exited with status 0") echo "$_line" ;;
        *) echo "$_line" >&2 ;;
    esac
}

window_asked() {
    [ -n "${XDG_CONFIG_HOME:-}" ] || { echo "no XDG_CONFIG_HOME: the client has no config of the test's own, so no window size"; return 1; }
    # the upper limit is for background clients: CLIENT_BIG=1 (her word) or a run in front lifts it
    _big=${CLIENT_BIG:-}; [ -z "${CLIENT_FOREGROUND:-}" ] || _big=1
    python3 -I - "$XDG_CONFIG_HOME" "$_big" <<'EOF'
import glob, json, re, sys
xdg, big = sys.argv[1], sys.argv[2] == "1"
files = sorted(glob.glob(glob.escape(xdg) + "/*/Interface.json"))
if not files:
    print("no Interface.json in", xdg, "(the client would open on the whole main screen)"); sys.exit(1)
rects = []
for f in files:
    try:
        geom = json.load(open(f)).get("WindowGeometry", "")
    except Exception as e:
        print("can't read", f, e); sys.exit(1)
    m = re.fullmatch(r"@Rect\((-?\d+) (-?\d+) (\d+) (\d+)\)", geom if isinstance(geom, str) else "")
    if not m:
        print(f, "has no WindowGeometry \"@Rect(x y w h)\" (the client would open on the whole main screen)"); sys.exit(1)
    x, y, w, h = map(int, m.groups())
    if w < 800 or h < 600:
        print("%s asks %d x %d: under 800 x 600, the client would open on the whole main screen" % (f, w, h)); sys.exit(1)
    if not big and (w > 1100 or h > 800):
        print("%s asks %d x %d: over 1100 x 800, too big for a client in the background (CLIENT_BIG=1 only on Caity's word)" % (f, w, h)); sys.exit(1)
    rects.append("%d %d %d %d" % (x, y, w, h))
print(", ".join(rects))
EOF
}

# after the client has quit: did it open where it was asked? Its log says so (builds from b3180e2ea3 on)
window_check_after() {
    [ -n "$_asked" ] || return 0
    _opened=$(grep -a -h -m1 "main window at the start" "$_log" 2>/dev/null | sed 's/.*main window at the start: //')
    case "$_opened" in
        *"where it was left"*) echo "client_start: window as asked ($_asked)" ;;
        "") echo "client_start: window unchecked (no \"main window at the start\" line in $_log: a build before b3180e2ea3, or it never opened)" >&2 ;;
        *) echo "client_start: WINDOW FAIL: asked $_asked, the client opened $_opened" >&2; _status=4 ;;
    esac
}

# A program and the shared libraries it loads must come from one finished build. A ninja run stopped after a library
# relinked but before the program did leaves the program reading classes of another size, and it crashes at odd
# places, like memory corruption (10-30: four client crashes in the avatar's frame check, 24 bytes of a class apart,
# an hour of two sessions). The program, and for the client each plugin, must be newer than every library it loads
# from the build (otool -L, @rpath, followed through the libraries' own loads); a library the program doesn't load may
# be newer (ninja relinks only what depends on a change). Refuses with the list; FORCE=1 starts it anyway. A packaged
# app (no libraries folder beside it) and a machine without otool pass.
build_check() {
    _bin=$1; _tree=$2
    [ -n "$_tree" ] && [ -d "$_tree/libraries" ] && [ -f "$_bin" ] || return 0
    command -v otool >/dev/null 2>&1 || return 0
    _stale=$(python3 - "$_bin" "$_tree" <<'EOF'
import glob, os, re, subprocess, sys
binary, tree = sys.argv[1], sys.argv[2]
libraries = {}
for path in glob.glob(os.path.join(tree, "libraries", "*", "*.dylib")) + glob.glob(os.path.join(tree, "plugins", "*", "*.dylib")):
    libraries[os.path.basename(path)] = path
def loads(path):
    try:
        out = subprocess.run(["otool", "-L", path], capture_output=True, text=True).stdout
    except OSError:
        return []
    return re.findall(r"^\s*@rpath/(\S+\.dylib)", out, re.M)
programs = [binary]
if binary.endswith("/Darkride"):
    programs += glob.glob(os.path.join(tree, "plugins", "*", "*.dylib"))
for program in programs:
    built = os.path.getmtime(program)
    seen, todo = set(), [program]
    while todo:
        for name in loads(todo.pop()):
            if name in seen or name not in libraries:
                continue
            seen.add(name)
            path = libraries[name]
            if os.path.getmtime(path) > built:
                print("%s is older than %s" % (os.path.relpath(program, tree), os.path.relpath(path, tree)))
            todo.append(path)
EOF
)
    [ -n "$_stale" ] || return 0
    echo "build_check: in $_tree a build stopped before everything relinked (finish it with ninja, or FORCE=1 to start anyway):" >&2
    echo "$_stale" | sed 's/^/    /' >&2
    if [ -n "${FORCE:-}" ]; then
        echo "build_check: FORCE=1, starting it anyway" >&2
        return 0
    fi
    return 1
}

# Names that look like keys, tokens or passwords, and AI tools' session variables: never handed to a test client
# (security's finding, 2026-11-21: clients and their web helpers inherited the launching shell's whole environment;
# macOS open hands the app the caller's exports as well as its --env pairs). Matched against the NAME only, case
# blind. The client reads none of them (no getenv of such a name in interface/ or libraries/). Set here, not by the
# caller.
HARNESS_SECRET_NAMES='^(GH|AWS|HF)_|CLAUDE|ANTHROPIC|OPENAI|OPENROUTER|DEEPINFRA|HCLOUD|GITHUB|AZURE|GEMINI|HUGGING|KEY|TOKEN|SECRET|PASSW|PASSPHRASE|CREDENTIAL|COOKIE|AUTH|PRIVATE'

# Exceptions: whole names (exact, case and all, space between) that match HARNESS_SECRET_NAMES but are test settings a
# client must get. Each one is security's to add. TIVOLI_LAB_HOLD_KEY: the key a Vulkan lab build holds down in a
# forced-loss run (rendering's lab, p3-waiter.sh), a key name like W, not a secret. Set here, not by the caller.
HARNESS_PASS_NAMES='TIVOLI_LAB_HOLD_KEY'

# secret_env_names: the names in this shell's environment that match HARNESS_SECRET_NAMES and are not in
# HARNESS_PASS_NAMES, one a line. Every place below that keeps names from the client asks this function, so they all
# agree. A value with a line break can add a line that only reads as a name: unsetting that does nothing, and
# client_start then refuses (closed when unsure). An empty HARNESS_PASS_NAMES lets nothing through. Called through
# $(...) so zsh splits the result as sh does.
secret_env_names() {
    env | sed -n 's/^\([A-Za-z_][A-Za-z0-9_]*\)=.*/\1/p' | grep -i -E "$HARNESS_SECRET_NAMES" | sort -u | drop_pass_names
    return 0
}

# drop_pass_names: copies the names on its input, one a line, leaving out each one in HARNESS_PASS_NAMES (the whole
# name, exactly). A function of its own because macOS's /bin/sh (bash 3.2) can't parse a case inside $(...)
drop_pass_names() {
    while IFS= read -r _sn; do
        case " $HARNESS_PASS_NAMES " in *" $_sn "*) ;; *) echo "$_sn" ;; esac
    done
    return 0
}

# client_env_line <pid>: one line naming how many variables the running client <pid> holds and which of them look
# like keys or tokens (HARNESS_SECRET_NAMES less HARNESS_PASS_NAMES), names only, never a value (security's proof,
# 11-21). From ps eww, which prints a process's environment after its command line; a value with a space can split
# into a word that is no name, which is not counted. "unreadable" when ps shows no environment (a system program's).
# A key-like name that launchd's own environment holds (launchctl getenv; SSH_AUTH_SOCK, the ssh agent's socket, for
# every app) reaches every app opened on this Mac whatever the runner does: it is named apart, not counted as the
# runner's. The runner's own value of such a name is still removed.
client_env_line() {
    _envwords=$(ps eww -o command= -p "$1" 2>/dev/null | tr ' ' '\n' | sed -n 's/^\([A-Za-z_][A-Za-z0-9_]*\)=.*/\1/p' | sort -u)
    if [ -z "$_envwords" ]; then
        echo "client_start: client environment: unreadable (pid $1)" >&2
        return 0
    fi
    _envn=$(echo "$_envwords" | wc -l | tr -d ' ')
    _envkeys=""; _envlaunchd=""
    for _sn in $(echo "$_envwords" | grep -i -E "$HARNESS_SECRET_NAMES" | drop_pass_names); do
        if [ -n "$(launchctl getenv "$_sn" 2>/dev/null)" ]; then
            _envlaunchd="$_envlaunchd $_sn"
        else
            _envkeys="$_envkeys $_sn"
        fi
    done
    _envnote=""
    [ -z "$_envlaunchd" ] || _envnote="; launchd's own, in every app:$_envlaunchd"
    if [ -z "$_envkeys" ]; then
        echo "client_start: client environment: $_envn names, 0 key-like from the runner$_envnote"
    else
        echo "client_start: client environment: $_envn names, KEY-LIKE from the runner:$_envkeys (names only)$_envnote" >&2
    fi
    return 0
}

# A caller's set -e (sh's errexit, zsh's ERR_EXIT) is switched off for the call and put back after it: in a client
# started in the background by such a runner, a grep that found nothing in the end path (status 1) ended it before the
# end lines, the helper stop and the walled-off check, and left <log>.started behind (scripting's run-client.sh, 11-18)
client_start() {
    case $- in *e*) _cs_errexit=1; set +e ;; *) _cs_errexit="" ;; esac
    _client_start_run "$@"
    _cs_status=$?
    [ -z "$_cs_errexit" ] || set -e
    return $_cs_status
}

_client_start_run() {
    _log=$1; shift
    case "$BIN" in
        */Contents/MacOS/*) _app=${BIN%/Contents/MacOS/*} ;;
        *) _app="" ;;
    esac
    # only a Darkride.app: build trees can still hold a pre-rename interface.app whose binary no longer matches the
    # tree's libraries, and it crashes at load with a dialog in front (10-25 13:49); CLIENT_ANY_APP=1 to allow another
    case "$_app" in
        */Darkride.app|"") ;;
        *) [ -n "${CLIENT_ANY_APP:-}" ] || { echo "client_start: $_app isn't a Darkride.app (a stale build?); CLIENT_ANY_APP=1 to start it anyway" >&2; return 1; } ;;
    esac
    # open takes only absolute paths: a relative app is "Unable to find application", and nothing starts (physics)
    if [ -n "$_app" ]; then
        _app=$(cd "$_app" 2>/dev/null && pwd) || { echo "client_start: no app at $BIN" >&2; return 1; }
        # a build tree's app sits at <tree>/interface/Darkride.app
        build_check "$_app/Contents/MacOS/Darkride" "$(cd "$_app/../.." 2>/dev/null && pwd)" || return 1
    fi
    case "$_log" in /*) ;; *) _log="$(pwd)/$_log" ;; esac
    # the window it was given (see the header); not Caity's own clients
    _caity=""; _prev=""
    case "${DARKRIDE_CLIENT_LABEL:-}" in "Darkride - Caity - "*) _caity=1 ;; esac
    for _a in "$@"; do
        if [ "$_prev" = --clientLabel ]; then case "$_a" in "Darkride - Caity - "*) _caity=1 ;; esac; fi
        _prev=$_a
    done
    _asked=""
    if [ -z "$_caity" ]; then
        _asked=$(window_asked) || {
            echo "client_start: WINDOW REFUSED: $_asked. Not starting (800 x 600 to 1100 x 800 in the background; bigger in front, CLIENT_FOREGROUND=1, or with CLIENT_BIG=1 on Caity's word)" >&2
            return 1
        }
    fi
    # no key-like name reaches the client (HARNESS_SECRET_NAMES): each launch below removes them all in its own
    # subshell first; here, before anything starts, the same removal is tried and the client refused if a name is left.
    # The last line must be the end word: zsh ends the whole subshell at an unset it can't do (a read-only variable),
    # which would otherwise look like "nothing left"
    _left=$( (for _n in $(secret_env_names); do unset "$_n" 2>/dev/null; done; secret_env_names; echo "names-removed") )
    if [ "$_left" != names-removed ]; then
        echo "client_start: REFUSED: names that look like keys or tokens can't be taken out of the environment, so no client starts: $(echo "$_left" | grep -v -x names-removed | tr '\n' ' ')(the removal itself stops at a read-only one)" >&2
        return 1
    fi
    # the names kept from this client, once, never their values
    _secrets=" $(secret_env_names | tr '\n' ' ')"
    # CLIENT_SINGLE_INSTANCE=darkride-<kit> (the single-instance start under test; see the --args line below): the
    # name is checked before anything is made: darkride- and then only lower-case letters, digits and '-'
    if [ -n "${CLIENT_SINGLE_INSTANCE:-}" ]; then
        case "$CLIENT_SINGLE_INSTANCE" in
            darkride-*) ;;
            *) echo "client_start: REFUSED: CLIENT_SINGLE_INSTANCE must be darkride-<kit> (the client's single-instance name), so no client starts" >&2; return 1 ;;
        esac
        if [ -z "${CLIENT_SINGLE_INSTANCE#darkride-}" ] || [ -n "$(printf '%s' "${CLIENT_SINGLE_INSTANCE#darkride-}" | tr -d 'a-z0-9-')" ]; then
            echo "client_start: REFUSED: CLIENT_SINGLE_INSTANCE may hold only lower-case letters, digits and '-' after darkride-, so no client starts" >&2
            return 1
        fi
        if [ -z "$_app" ] || [ "$(uname)" != Darwin ]; then
            echo "client_start: REFUSED: CLIENT_SINGLE_INSTANCE is for a Mac .app started through open, so no client starts" >&2
            return 1
        fi
    fi
    # CLIENT_EXTRA_ENV="NAME=value ...": exact pairs from a fixed list go to this one client through open's --env (handed
    # over below, with open's other --env words), and any other word refuses the start. Checked here, before anything is
    # made (no wall home, no .started mark). Unset or empty: no change at all. The list:
    #   MallocStackLogging=lite   macOS's malloc records call stacks in this client, for a test that places memory; it
    #                             costs the client memory and time, so a timing run never sets it.
    # Split by a command substitution, as sh and zsh both split those (zsh doesn't split a plain $NAME).
    # Every word is checked before any is handed over.
    if [ -n "${CLIENT_EXTRA_ENV:-}" ]; then
        for _pair in $(printf '%s\n' "$CLIENT_EXTRA_ENV" | tr ' ' '\n'); do
            case "$_pair" in
                MallocStackLogging=lite) ;;
                *) echo "client_start: REFUSED: CLIENT_EXTRA_ENV holds a word not on its list (MallocStackLogging=lite), so no client starts" >&2
                   return 1 ;;
            esac
        done
        if [ -z "$_app" ] || [ "$(uname)" != Darwin ]; then
            echo "client_start: REFUSED: CLIENT_EXTRA_ENV is for a Mac .app started through open, so no client starts" >&2
            return 1
        fi
    fi
    [ "$_secrets" = " " ] || echo "client_start: not passed to the client (names only):$_secrets"
    # --noAudioInput: the client opens no microphone, so a rebuilt (ad-hoc signed) build raises no macOS microphone
    # prompt in front of the test; CLIENT_MIC=1 for a test that needs the microphone. Older builds list the option as
    # unknown and go on
    [ -n "${CLIENT_MIC:-}" ] || set -- --noAudioInput "$@"
    # no automatic avatar pictures (AvatarThumbnails.cpp reads "0"): their secondary camera would cost a timing run
    # frame time. Exported here, before both launches below: the open loop hands DARKRIDE_ variables over, and a
    # binary run straight inherits them. A caller's own value (1 for a test of the pictures) stays
    export DARKRIDE_AUTO_AVATAR_PICTURES="${DARKRIDE_AUTO_AVATAR_PICTURES:-0}"
    _since=$(date '+%Y-%m-%d %H:%M:%S')
    # a home of its own, away from the user's ~/Library (see the header); the user's folders are checked after
    _wallhome=""; _dropcaches=""
    if [ -n "$_app" ] && [ -z "${CFFIXED_USER_HOME:-}" ] && [ -z "${CLIENT_REAL_HOME:-}" ]; then
        if [ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$_app/Contents/Info.plist" 2>/dev/null)" = com.tivolicloud.interface ]; then
            _wallhome="$_log.home"; _dropcaches=1
        else
            _wallhome="$(dirname "$_app")/.wall-home"
        fi
        mkdir -p "$_wallhome"
    fi
    [ -z "$_wallhome${CFFIXED_USER_HOME:-}" ] || : > "$_log.started"
    if [ -z "$_app" ] || [ "$(uname)" != Darwin ]; then
        ( for _n in $(secret_env_names); do unset "$_n" 2>/dev/null; done; exec "$BIN" "$@" ) > "$_log" 2>&1 &
        _cpid=$!
        wait $_cpid
        _status=$?
        [ "$(uname)" != Darwin ] || stop_client_helpers "$_cpid" "$_since"
        window_check_after
        return $_status
    fi
    # -DarkrideTestRun <log> marks this client's command line (an AppKit default nothing reads), so its pid can be
    # found while it runs: open's own pid is $!, and pgrep for the binary alone could find someone else's client
    # --allowMultipleInstances always: without it a client hands its arguments to a Darkride already running and quits.
    # The caller's words come right after it and the two AppKit pairs last: the client takes a start link only as its
    # first plain word (or after "--"), and the pairs' values ("<log>", "NO") are plain words to its parser, so before
    # the caller's words they would hide a link given that way. AppKit reads the pairs wherever they stand, "--" too.
    # CLIENT_SINGLE_INSTANCE=darkride-<kit> (a test of the single-instance start itself: editor-ui's crash-safe start,
    # security 11-29): --allowMultipleInstances is left out, and the client's single-instance name is walled instead.
    # The name is "Tivoli Cloud VR - " + the client's USERNAME (SharedUtil.cpp getInterfaceSharedMemoryName); USERNAME
    # is unset for a Darkride started on the Mac the usual way, so this client gets USERNAME=<the option's value>
    # through open's --env (below), and neither it nor anyone's own Darkride can take the other's start. (The option
    # carries the name itself because a zsh caller can't export USERNAME: zsh keeps it as the login name.)
    if [ -n "${CLIENT_SINGLE_INSTANCE:-}" ]; then
        echo "client_start: single instance: no --allowMultipleInstances; the client's single-instance name is walled by USERNAME=$CLIENT_SINGLE_INSTANCE"
        set -- --args "$@" -DarkrideTestRun "$_log" -NSAutoFillHeuristicsEnabled NO
    else
        set -- --args --allowMultipleInstances "$@" -DarkrideTestRun "$_log" -NSAutoFillHeuristicsEnabled NO
    fi
    # CLIENT_OPEN_URL=<url>: open hands the URL to this bundle as a link clicked in a browser does (the get-URL Apple
    # Event, a QFileOpenEvent in the client) while it starts, whichever app the scheme's links go to and whether or not
    # the bundle claims the scheme
    [ -z "${CLIENT_OPEN_URL:-}" ] || set -- "$CLIENT_OPEN_URL" "$@"
    set -- -a "$_app" "$@"
    for _var in $(env | grep -E '^(TIVOLI|HIFI|DARKRIDE|QT|QSG|XDG|DYLD|CFFIXED)_[A-Za-z0-9_]*=' | cut -d= -f1); do
        case "$_secrets " in *" $_var "*) continue ;; esac
        eval "_value=\${$_var}"
        set -- --env "$_var=$_value" "$@"
    done
    [ -z "$_wallhome" ] || set -- --env "CFFIXED_USER_HOME=$_wallhome" "$@"
    # the single-instance wall (CLIENT_SINGLE_INSTANCE, above), with open's other --env words, before the app
    [ -z "${CLIENT_SINGLE_INSTANCE:-}" ] || set -- --env "USERNAME=$CLIENT_SINGLE_INSTANCE" "$@"
    # CLIENT_EXTRA_ENV's pairs (checked before anything was made, above): handed over here, with open's other --env words
    if [ -n "${CLIENT_EXTRA_ENV:-}" ]; then
        for _pair in $(printf '%s\n' "$CLIENT_EXTRA_ENV" | tr ' ' '\n'); do
            set -- --env "$_pair" "$@"
            echo "client_start: extra environment handed over: ${_pair%%=*} (CLIENT_EXTRA_ENV)"
        done
    fi
    # RunningBoard's record of the client's end, and its helpers' lines, as they happen (see client_exit_line): every
    # app's end record goes in, as the client's pid isn't known yet; the file is deleted once read. Started before the
    # launch, and the launch waits (up to 3 s) for its first line, so even a client that quits at once is caught.
    # Bounded for a runner killed before its end step (security, 11-19): the file is the user's alone (mode 600), the
    # stream ends by itself 2 minutes after CLIENT_TIMEOUT (60 minutes without one, performance's MUST; a longer
    # client's record then comes from `log show`), and the next client_start in the same folder stops a stream whose
    # shell has gone (re-parented to launchd, pid 1) and removes its file; a live one (another client of the same run)
    # is left alone. CLIENT_END_STREAM=0: no stream and no file, the record from `log show` alone (performance, to take
    # it out of one side of a pair without a code change)
    find "$(dirname "$_log")" -maxdepth 1 -name '*.ends.pid' 2>/dev/null | while IFS= read -r _old; do
        _opid=$(cat "$_old" 2>/dev/null) || :
        if [ -n "$_opid" ] && ps -ww -o command= -p "$_opid" 2>/dev/null | grep -q '^/usr/bin/log stream .*termination reported by launchd'; then
            [ "$(ps -o ppid= -p "$_opid" 2>/dev/null | tr -d ' ')" = 1 ] || continue
            kill "$_opid" 2>/dev/null && echo "client_start: stopped log stream $_opid, left running by an earlier client_start killed before its end step" >&2
        fi
        rm -f "${_old%.pid}" "$_old" && echo "client_start: removed ${_old%.pid}, left by an earlier client_start killed before its end step" >&2
    done
    _streamer=""; _streamwatch=""
    if [ "${CLIENT_END_STREAM:-1}" != 0 ]; then
        (umask 077 && : > "$_log.ends")
        /usr/bin/log stream --style compact --timeout "$(( ${CLIENT_TIMEOUT:-3480} + 120 ))s" --predicate \
            '(process == "runningboardd" AND eventMessage CONTAINS "termination reported by launchd") OR ((process == "VTDecoderXPCService" OR process == "VTEncoderXPCService" OR process == "com.apple.SafariPlatformSupport.Helper" OR process == "MTLCompilerService") AND eventMessage CONTAINS "client process (pid ")' \
            > "$_log.ends" 2>/dev/null &
        _streamer=$!
        echo "$_streamer" > "$_log.ends.pid"
        # a runner stopped while its client runs must not leave the stream behind until its timeout (qa, 11-19: a
        # `client ... &` whose shell went with the runner's TERM): a watcher ends it and removes its files once the
        # shell running this function has gone (its pid: a child that execs sh has it as its parent; $$ would be the
        # runner's). It looks every 5 s (performance: few process starts beside a timing ride), stops the pid only while
        # it is still a `log` (security: never a reused pid), and its sleeps write nowhere (see the client's watcher)
        _shell=$(exec sh -c 'echo $PPID')
        ( while kill -0 "$_shell" 2>/dev/null && kill -0 "$_streamer" 2>/dev/null; do sleep 5; done
          case "$(ps -o comm= -p "$_streamer" 2>/dev/null)" in */log|log) kill "$_streamer" 2>/dev/null ;; *) exit 0 ;; esac
          rm -f "$_log.ends" "$_log.ends.pid" ) >/dev/null 2>&1 &
        _streamwatch=$!
        _i=0
        while [ ! -s "$_log.ends" ] && [ "$_i" -lt 30 ] && kill -0 "$_streamer" 2>/dev/null; do _i=$((_i + 1)); sleep 0.1; done
    fi
    : > "$_log"
    if [ -n "${CLIENT_FOREGROUND:-}" ]; then
        # in front, for a client someone plays: macOS and Qt activate it as a normal launch would
        ( for _n in $(secret_env_names); do unset "$_n" 2>/dev/null; done
          exec open -n -W --stdout "$_log" --stderr "$_log" "$@" ) &
    else
        ( for _n in $(secret_env_names); do unset "$_n" 2>/dev/null; done
          QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM=1; QT_MAC_SET_RAISE_PROCESS=0
          export QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM QT_MAC_SET_RAISE_PROCESS
          exec open -g -n -W --env QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM=1 --env QT_MAC_SET_RAISE_PROCESS=0 \
              --stdout "$_log" --stderr "$_log" "$@" ) &
    fi
    _opener=$!
    _cpid=""; _i=0
    while [ -z "$_cpid" ] && [ "$_i" -lt 120 ] && kill -0 $_opener 2>/dev/null; do
        # never open's own pid: its command line carries the flag too, and pgrep lists it first. By name, not by $!, which
        # is another process when zsh sources this file (qa's client.log.pid held open's pid under zsh, 2026-11-05)
        _cpid=""
        for _p in $(pgrep -f -- "-DarkrideTestRun $_log"); do
            case "$(ps -o comm= -p "$_p" 2>/dev/null)" in
                */open|open|"") ;;
                *) _cpid=$_p; break ;;
            esac
        done
        _i=$((_i + 1)); sleep 0.5
    done
    # the client's pid beside its log, and CLIENT_TIMEOUT=<s>: SIGTERM after that long, SIGKILL 5 s later (the client
    # has been seen to ignore SIGTERM); open -W alone would wait for ever (scripting's run-client.sh does the same).
    # The watcher's sleeps write nowhere and are stopped with it: a sleep left behind holding the runner's stdout
    # made a runner piped into tail wait up to CLIENT_TIMEOUT after the client quit
    _watch=""
    if [ -n "$_cpid" ]; then
        echo "$_cpid" > "$_log.pid"
        client_env_line "$_cpid"
        if [ -n "${CLIENT_TIMEOUT:-}" ]; then
            ( _nap=""; trap '[ -z "$_nap" ] || kill "$_nap" 2>/dev/null; exit 0' TERM
              sleep "$CLIENT_TIMEOUT" >/dev/null 2>&1 & _nap=$!; wait "$_nap"; _nap=""
              kill -0 "$_cpid" 2>/dev/null || exit 0
              echo "client_start: client $_cpid still running after ${CLIENT_TIMEOUT}s: stopping it" >&2
              kill -TERM "$_cpid"; sleep 5 >/dev/null 2>&1 & _nap=$!; wait "$_nap"; _nap=""
              kill -0 "$_cpid" 2>/dev/null && kill -KILL "$_cpid" ) &
            _watch=$!
        fi
    fi
    wait $_opener
    _status=$?
    [ -z "$_watch" ] || kill "$_watch" 2>/dev/null
    [ -z "$_cpid" ] || client_exit_line "$_cpid" "$_log" "$_since"
    [ -z "$_cpid" ] || stop_client_helpers "$_cpid" "$_since" "$_log.ends"
    if [ -n "$_streamer" ]; then
        kill "$_streamwatch" 2>/dev/null
        kill "$_streamer" 2>/dev/null; wait "$_streamer" 2>/dev/null
        rm -f "$_log.ends" "$_log.ends.pid"
    fi
    if [ -z "$_cpid" ]; then
        echo "client_start: no client started from $_app (open's status $_status); see above and $_log" >&2
        [ "$_status" != 0 ] || _status=1
    fi
    if [ -n "$_wallhome" ] || [ -n "${CFFIXED_USER_HOME:-}" ]; then
        # all the user's Tivoli folders: a dev build's are "Tivoli Cloud VR - dev", which a check of the plain name misses
        _touched=$(find "$HOME/Library/Application Support/Tivoli Cloud VR"* "$HOME/Library/Caches/Tivoli Cloud VR"* \
                       -newer "$_log.started" -type f 2>/dev/null | wc -l | tr -d ' ')
        if [ "$_touched" = 0 ]; then
            echo "client_start: WALLED OFF: nothing in ~/Library's Tivoli Cloud VR folders changed"
        else
            echo "client_start: NOT WALLED OFF: $_touched files in ~/Library's Tivoli Cloud VR folders changed while" \
                 "client ${_cpid:-?} ran (or the user's own Darkride wrote them): find them with -newermt \"$_since\"" >&2
        fi
        rm -f "$_log.started"
        # its caches (QML, web, and the ktx cache, 0.3 to 1.5 GB, which 1.0.x keeps beside its log in Application
        # Support; KEEP_KTX=1 keeps it): the log stays, in $_wallhome/Library/Application Support
        if [ -n "$_dropcaches" ]; then
            rm -rf "$_wallhome/Library/Caches"
            [ -n "${KEEP_KTX:-}" ] || find "$_wallhome" -type d -name ktx_cache -prune -exec rm -rf {} +
        fi
    fi
    window_check_after
    return $_status
}

client() {
    _name=$1; shift
    wall "$_name"
    lock_take || return 1
    # QUIET in the title (and the Dock icon) while this run holds the machine lock for a quiet timing run
    _test="TEST"
    [ ! -x "$MACHINE_LOCK" ] || ! "$MACHINE_LOCK" quiet || _test="QUIET TEST"
    DARKRIDE_CLIENT_LABEL=${DARKRIDE_CLIENT_LABEL:-"Darkride - $SESSION - $_test, not yours"} \
    XDG_CONFIG_HOME="$R/$_name-home/config" TIVOLI_APP_DATA_DIR="$R/$_name-home/data" \
        client_start "$R/$_name.log" --allowMultipleInstances --tokens "{}" "$@"
    _status=$?
    # the web views' folder goes with it: a walled client keeps its web storage and cache there
    [ -n "${KEEP_KTX:-}" ] || rm -rf "$R/$_name-home/data/ktx_cache" "$R/$_name-home/data/QtWebEngine"
    return $_status
}

sandbox_stop() {
    for _pidfile in $(find "$SANDBOX" -maxdepth 1 -name '*.pid' 2>/dev/null); do
        _pid=$(cat "$_pidfile" 2>/dev/null)
        if [ -n "$_pid" ] && ps -o command= -p "$_pid" 2>/dev/null | grep -q "domain-server\|assignment-client"; then
            kill "$_pid" 2>/dev/null || true
        fi
        rm -f "$_pidfile"
    done
    sleep 3
}

sandbox_clean_world() {
    # both the entity server's file and the domain-server's copy (appdata/entities), which replaces the entity
    # server's at start when its data version is newer (see run-loading.sh)
    python3 - "$SANDBOX/entities/models.json.gz" "$SANDBOX/appdata/entities/models.json.gz" "$@" <<'PY'
import gzip, json, os, sys
paths, names = sys.argv[1:3], sys.argv[3:]
for path in paths:
    if not os.path.exists(path):
        continue
    try:
        world = json.load(gzip.open(path))
    except Exception as e:
        print("no world file to clean at", path, ":", e); continue
    before = len(world.get("Entities", []))
    world["Entities"] = [e for e in world.get("Entities", [])
                         if not any(str(e.get("name", "")).startswith(n) for n in names)]
    with gzip.open(path, "wt") as f:
        json.dump(world, f)
    print("world cleaned of earlier runs' test entities:", before - len(world["Entities"]), "removed,", len(world["Entities"]), "kept, in", path)
PY
}

sandbox_start() {
    _build=$1; _port=$2
    build_check "$_build/domain-server/domain-server" "$_build" || return 1
    build_check "$_build/assignment-client/assignment-client" "$_build" || return 1
    python3 -c 'import json, os, sys; p = sys.argv[1]; c = json.load(open(p)) if os.path.exists(p) else {}; c.setdefault("physics_server", {})["enabled"] = True; json.dump(c, open(p, "w"), indent=2)' "$SANDBOX/domain-config.json"
    # the sandbox's name is its folder's (domain-sandbox.sh keeps ~/tivoli-sandboxes/<name>), so sandbox_stop and
    # sandbox_clean_world, which use $SANDBOX, act on the same one (skunkworks, 10-25: it was always "physics")
    "$DOMAIN_SANDBOX" "$(basename "$SANDBOX")" "$_build" "$_port"
    _i=0
    while [ "$_i" -lt 90 ]; do
        _i=$((_i + 1))
        curl -s "http://localhost:$((_port - 2))/nodes.json" 2>/dev/null | grep -q '"physics-server"' && break
        sleep 1
    done
    echo "physics-server in the domain after ${_i}s"
}

wait_for_client() {
    _name=$1; _limit=${2:-180}; _i=0
    # the log appears when the client starts, after its turn at the machine lock: the wait for that doesn't count
    _w=0
    while [ ! -f "$R/$_name.log" ] && [ "$_w" -lt 7200 ]; do _w=$((_w + 1)); sleep 1; done
    while [ "$_i" -lt "$_limit" ]; do
        grep -q "Physics enabled" "$R/$_name.log" 2>/dev/null && break
        _i=$((_i + 1)); sleep 1
    done
    echo "$_name has the world after ${_i}s"
}

sandbox_copy_logs() {
    cp "$SANDBOX/logs/assignment-client.log" "$R/sandbox-assignment-client.log" 2>/dev/null || true
    cp "$SANDBOX/logs/domain-server.log" "$R/sandbox-domain-server.log" 2>/dev/null || true
}
