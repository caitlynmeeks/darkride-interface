//
//  entity-server-rust-agent.js
//  tests-manual/wasm-scripting
//
//  Created by scripting on 2026-11-14.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The agent of entity-server-rust.sh: another computer's caller for the world's server scripts. It finds the
//  kit's boxes by name, reads what each server script wrote into its entity (name, colour), then calls `ping`
//  (which a remote caller may reach) and `describe` (which it may not) on each through
//  Entities.callEntityServerMethod, and reads the names again. Prints RUST-SERVER lines.
//

(function () {
    var LABELS = ["js", "c", "rust A", "rust B"];
    EntityViewer.setPosition({ x: 0, y: 0, z: 0 });
    EntityViewer.setCenterRadius(1000);
    EntityViewer.setBoundaryLevelAdjust(0);
    EntityViewer.queryOctree();
    var queryTimer = Script.setInterval(function () { EntityViewer.queryOctree(); }, 1000);

    var boxes = {};
    function find() {
        var near = Entities.findEntities({ x: 0, y: 0, z: 0 }, 1000);
        for (var i = 0; i < near.length; i++) {
            var description = Entities.getEntityProperties(near[i], ["description"]).description || "";
            var match = /^rust-server-proof: (.+)$/.exec(description);
            if (match) {
                boxes[match[1]] = near[i];
            }
        }
        return Object.keys(boxes).length;
    }
    function all(step) {
        LABELS.forEach(function (label) {
            var properties = boxes[label] ? Entities.getEntityProperties(boxes[label], ["name", "color"]) : null;
            var text = properties && properties.color
                ? properties.name + " | " + properties.color.red + "," + properties.color.green + "," + properties.color.blue : "NOT FOUND";
            print("RUST-SERVER " + label + " " + step + " = " + JSON.stringify(text));
        });
    }

    var tries = 0;
    var waiting = Script.setInterval(function () {
        tries += 1;
        if (find() < LABELS.length && tries < 20) {
            return;
        }
        Script.clearInterval(waiting);
        print("RUST-SERVER found " + Object.keys(boxes).length + " of " + LABELS.length + " boxes after " + tries + " s");
        // the server scripts have had their time to load since the servers started
        Script.setTimeout(function () {
            all("after load");
            LABELS.forEach(function (label) {
                if (boxes[label]) {
                    Entities.callEntityServerMethod(boxes[label], "clickDownOnEntity");
                    Entities.callEntityServerMethod(boxes[label], "describe");
                    Entities.callEntityServerMethod(boxes[label], "ping", ["hello " + label]);
                }
            });
            if (boxes["rust A"]) {
                Entities.callEntityServerMethod(boxes["rust A"], "ping", ["again"]);
            }
            Script.setTimeout(function () {
                all("after ping");
                print("RUST-SERVER caller " + Agent.sessionUUID);
                print("RUST-SERVER done");
                Script.clearInterval(queryTimer);
            }, 3000);
        }, 4000);
    }, 1000);
}());
