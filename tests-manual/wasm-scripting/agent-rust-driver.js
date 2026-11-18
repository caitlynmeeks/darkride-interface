//
//  agent-rust-driver.js
//  tests-manual/wasm-scripting
//
//  Created by scripting on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The driver of agent-rust.sh: a third agent, an avatar itself so it hears the avatar mixer. It pings the Rust agent
//  (tools/wasm-sdk/examples/rust/agent, channel darkride.example.agent) and its JavaScript twin (agent-rust-twin.js,
//  darkride.example.agent.js) once a second until each answers, and looks for each one's avatar in AvatarList by the
//  id its pong came from (an agent that isn't signed in shows no display name). Then 30 s with both running (the kit
//  reads each one's CPU time over them: "measure start" to "measure end"), a second ping (its frame count must have
//  grown), and "stop" to each. Each one's avatar must leave AvatarList, and the domain server starts each again (a
//  persistent script): the restarted one must answer a ping under a new id. Prints RUST-AGENT lines, a RESULT per
//  agent, and "RUST-AGENT done".
//

(function () {
    var CHANNELS = { rust: "darkride.example.agent", js: "darkride.example.agent.js" };
    var LABELS = Object.keys(CHANNELS);
    var LIMIT_SECONDS = 40;      // for each wait: the first answers, the leaving, the restarted answers
    var MEASURE_SECONDS = 30;
    var started = Date.now();
    var phaseStarted = Date.now();
    var phase = "waiting";
    var pongs = {};
    var avatar = {};
    var left = {};
    var restarted = {};

    function log(text) {
        print("RUST-AGENT " + text);
    }
    function seconds() {
        return Math.round((Date.now() - started) / 1000);
    }
    function phaseSeconds() {
        return (Date.now() - phaseStarted) / 1000;
    }
    function next(name) {
        phase = name;
        phaseStarted = Date.now();
    }
    function frames(text) {
        var match = /after (\d+) frames/.exec(text);
        return match ? Number(match[1]) : -1;
    }
    function firstId(label) {
        return pongs[label].length ? pongs[label][0].sender : null;
    }
    function inList(ids, id) {
        return ids.some(function (other) { return Uuid.isEqual(other, id); });
    }
    function all(record) {
        return LABELS.every(function (label) { return record[label]; });
    }
    function sendAll(text) {
        LABELS.forEach(function (label) { Messages.sendMessage(CHANNELS[label], text); });
    }

    Agent.isAvatar = true;
    Avatar.position = { x: 2, y: 1, z: 0 };
    LABELS.forEach(function (label) {
        pongs[label] = [];
        avatar[label] = false;
        left[label] = false;
        restarted[label] = null;
        Messages.subscribe(CHANNELS[label]);
    });
    Messages.messageReceived.connect(function (channel, message, sender) {
        var label = LABELS.filter(function (l) { return CHANNELS[l] === channel; })[0];
        if (!label || message.indexOf("pong") !== 0 || Uuid.isEqual(sender, Agent.sessionUUID)) {
            return;
        }
        var first = firstId(label);
        if (first && !Uuid.isEqual(sender, first)) {
            if ((phase === "restart" || phase === "finished") && !restarted[label]) {
                restarted[label] = { sender: sender, text: message };
                log(label + " restarted as " + sender + ", pong at " + seconds() + " s: " + message);
            }
            return;
        }
        pongs[label].push({ sender: sender, text: message });
        log(label + " pong from " + sender + " at " + seconds() + " s: " + message);
    });

    function finish() {
        LABELS.forEach(function (label) {
            var first = pongs[label][0];
            var last = pongs[label][pongs[label].length - 1];
            var counted = first && last !== first && frames(last.text) > frames(first.text);
            var pass = pongs[label].length >= 2 && avatar[label] && counted && left[label] && restarted[label];
            log("RESULT " + label + " " + (pass ? "PASS" : "FAIL") + ": " + pongs[label].length + " pongs, avatar in AvatarList "
                + (avatar[label] ? "yes" : "no") + ", frames counted " + (counted ? "yes" : "no")
                + ", left AvatarList on stop " + (left[label] ? "yes" : "no")
                + ", answered after its restart " + (restarted[label] ? "yes" : "no")
                + (first ? ", id " + first.sender : "") + (restarted[label] ? ", then " + restarted[label].sender : ""));
        });
        log("driver " + Agent.sessionUUID);
        log("done");
    }

    var timer = Script.setInterval(function () {
        var ids = AvatarList.getAvatarIdentifiers();
        if (phase === "waiting") {
            LABELS.forEach(function (label) {
                if (pongs[label].length === 0) {
                    Messages.sendMessage(CHANNELS[label], "ping");
                } else if (!avatar[label] && inList(ids, firstId(label))) {
                    avatar[label] = true;
                    log(label + " avatar in AvatarList at " + seconds() + " s");
                }
            });
            if (all(avatar) || phaseSeconds() >= LIMIT_SECONDS) {
                log((all(avatar) ? "both answered and are avatars" : "gave up waiting") + " at " + seconds() + " s; "
                    + ids.length + " avatar(s) in AvatarList");
                log("measure start");
                next("measuring");
            }
        } else if (phase === "measuring") {
            if (phaseSeconds() >= MEASURE_SECONDS) {
                log("measure end");
                sendAll("ping");
                next("again");
            }
        } else if (phase === "again") {
            if (phaseSeconds() >= 2) {
                sendAll("stop");
                next("leaving");
            }
        } else if (phase === "leaving") {
            LABELS.forEach(function (label) {
                if (!left[label] && firstId(label) && !inList(ids, firstId(label))) {
                    left[label] = true;
                    log(label + " avatar left AvatarList at " + seconds() + " s");
                }
            });
            if (all(left) || phaseSeconds() >= LIMIT_SECONDS) {
                next("restart");
            }
        } else if (phase === "restart") {
            LABELS.forEach(function (label) {
                if (!restarted[label]) {
                    Messages.sendMessage(CHANNELS[label], "ping");
                }
            });
            if (all(restarted) || phaseSeconds() >= LIMIT_SECONDS) {
                Script.clearInterval(timer);
                // the restarted agents' pongs to this last round's pings arrive within the second
                Script.setTimeout(finish, 1000);
                next("finished");
            }
        }
    }, 1000);
}());
