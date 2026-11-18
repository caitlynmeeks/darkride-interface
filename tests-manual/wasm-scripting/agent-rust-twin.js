//
//  agent-rust-twin.js
//  tests-manual/wasm-scripting
//
//  Created by scripting on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The control of agent-rust.sh: tools/wasm-sdk/examples/rust/agent in JavaScript, line for line, on a channel of its
//  own (darkride.example.agent.js) so the driver can tell the two apart. It comes in as an avatar at (0, 1, 0), counts
//  its frames, answers "ping" with "pong", stops itself on "stop", and says how it went when it stops.
//

(function () {
    var CHANNEL = "darkride.example.agent.js";
    var frames = 0;
    var pongs = 0;

    Agent.isAvatar = true;
    Avatar.position = { x: 0, y: 1, z: 0 };
    Messages.subscribe(CHANNEL);
    Messages.messageReceived.connect(function (channel, message, sender) {
        if (channel !== CHANNEL) {
            return;
        }
        if (message === "ping") {
            pongs += 1;
            Messages.sendMessage(CHANNEL, "pong " + pongs + " after " + frames + " frames");
            print("js agent: ping from " + sender + ", pong " + pongs);
        } else if (message === "stop") {
            print("js agent: asked to stop by " + sender);
            Script.stop();
        }
    });
    Script.update.connect(function () {
        frames += 1;
    });
    Script.scriptEnding.connect(function () {
        print("js agent: stopping after " + frames + " frames and " + pongs + " pongs");
    });
    print("js agent: started as " + Agent.sessionUUID + ", an avatar: " + Agent.isAvatar);
}());
