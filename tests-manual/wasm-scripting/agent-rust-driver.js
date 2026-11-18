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
//  darkride.example.agent.js) once a second until each answers, looks for each one's avatar in AvatarList by the id
//  its pong came from (an agent that isn't signed in shows no display name), pings each again (its frame count must
//  have grown), then asks each to stop. Prints RUST-AGENT lines, a RESULT per agent, and "RUST-AGENT done".
//

(function () {
    var CHANNELS = { rust: "darkride.example.agent", js: "darkride.example.agent.js" };
    var LABELS = Object.keys(CHANNELS);
    var LIMIT_SECONDS = 40;
    var started = Date.now();
    var pongs = {};
    var avatar = {};
    var phase = "waiting";

    function log(text) {
        print("RUST-AGENT " + text);
    }
    function seconds() {
        return Math.round((Date.now() - started) / 1000);
    }
    function frames(text) {
        var match = /after (\d+) frames/.exec(text);
        return match ? Number(match[1]) : -1;
    }

    Agent.isAvatar = true;
    Avatar.position = { x: 2, y: 1, z: 0 };
    LABELS.forEach(function (label) {
        pongs[label] = [];
        avatar[label] = false;
        Messages.subscribe(CHANNELS[label]);
    });
    Messages.messageReceived.connect(function (channel, message, sender) {
        var label = LABELS.filter(function (l) { return CHANNELS[l] === channel; })[0];
        if (!label || message.indexOf("pong") !== 0 || Uuid.isEqual(sender, Agent.sessionUUID)) {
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
            var pass = pongs[label].length >= 2 && avatar[label] && counted;
            log("RESULT " + label + " " + (pass ? "PASS" : "FAIL") + ": " + pongs[label].length + " pongs, avatar in AvatarList "
                + (avatar[label] ? "yes" : "no") + ", frames counted " + (counted ? "yes" : "no")
                + (first ? ", id " + first.sender : ""));
        });
        log("driver " + Agent.sessionUUID);
        log("done");
    }

    var timer = Script.setInterval(function () {
        if (phase !== "waiting") {
            return;
        }
        var ids = AvatarList.getAvatarIdentifiers();
        LABELS.forEach(function (label) {
            if (pongs[label].length === 0) {
                Messages.sendMessage(CHANNELS[label], "ping");
            } else if (!avatar[label]) {
                var sender = pongs[label][0].sender;
                avatar[label] = ids.some(function (id) { return Uuid.isEqual(id, sender); });
                if (avatar[label]) {
                    log(label + " avatar in AvatarList at " + seconds() + " s");
                }
            }
        });
        var ready = LABELS.every(function (label) { return avatar[label]; });
        if (!ready && seconds() < LIMIT_SECONDS) {
            return;
        }
        phase = "again";
        Script.clearInterval(timer);
        log((ready ? "both answered and are avatars" : "gave up waiting") + " at " + seconds() + " s; " + ids.length + " avatar(s) in AvatarList");
        LABELS.forEach(function (label) { Messages.sendMessage(CHANNELS[label], "ping"); });
        Script.setTimeout(function () {
            phase = "stopping";
            LABELS.forEach(function (label) { Messages.sendMessage(CHANNELS[label], "stop"); });
            Script.setTimeout(finish, 3000);
        }, 2000);
    }, 1000);
}());
