//
//  entity-scripts-rust.js
//  tests-manual/wasm-scripting
//
//  Created by scripting on 2026-11-14.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  An entity script written in Rust (tools/wasm-sdk/examples/rust/button.wasm, built by its build.sh) beside its
//  two twins as controls: the same script in C (tools/wasm-sdk/examples/c/entity.wasm) and in JavaScript
//  (embedded here). Serverless, on the client's entities engine. TWO boxes run the Rust module, to show one
//  instance of it keeping a state per entity. Each script writes what happened into its entity's name and
//  colour; this script reads them back and prints ENTITY-RUST lines. The modules' own lines ("button: ...",
//  "entity.wasm: ...") are in the log beside them.
//
//  Run (a module is an entity script only with the development switch set):
//    DARKRIDE_WASM_ENTITY_SCRIPTS=1 tests-manual/wasm-scripting/run-client.sh entity-scripts-rust 60 \
//        --url file://$PWD/tests-manual/wasm-scripting/world.json \
//        --testScript $PWD/tests-manual/wasm-scripting/entity-scripts-rust.js
//  Without the switch the three module boxes keep their "pending" names (the engine refuses them); the
//  JavaScript box behaves the same either way.
//

(function () {
    var lines = [];
    function report(name, value) { lines.push(name + " = " + JSON.stringify(value)); }

    var jsScript = "(function () {" +
        "  var clicks = 0;" +
        "  this.remotelyCallable = ['ping'];" +
        "  this.preload = function (id) { Entities.editEntity(id, { name: 'button: loaded' }); };" +
        "  this.clickDownOnEntity = function (id, event) {" +
        "    clicks += 1; var step = clicks * 70 % 256;" +
        "    Entities.editEntity(id, { color: { red: step, green: 120, blue: 255 - step }, name: 'button: ' + clicks + ' clicks' });" +
        "  };" +
        "  this.ping = function (id, params) {" +
        "    Entities.editEntity(id, { name: 'button: pinged with \"' + params[0] + '\" by ' + (Script.remoteCallerID || 'a local script') });" +
        "  };" +
        "  this.unload = function (id) { print('js button: unload ' + id + ' after ' + clicks + ' clicks'); };" +
        "})";
    var rustUrl = Script.resolvePath("../../tools/wasm-sdk/examples/rust/button.wasm");
    var cUrl = Script.resolvePath("../../tools/wasm-sdk/examples/c/entity.wasm");

    function box(name, x, script) {
        return Entities.addEntity({
            type: "Box", name: name, position: { x: x, y: 2, z: -3 }, dimensions: { x: 0.5, y: 0.5, z: 0.5 },
            color: { red: 120, green: 120, blue: 200 }, lifetime: 120, script: script
        });
    }

    function state(id) {
        var properties = Entities.getEntityProperties(id, ["name", "color"]);
        return properties.name + " | " + properties.color.red + "," + properties.color.green + "," + properties.color.blue;
    }

    function run() {
        var boxes = [
            { label: "js", id: box("js: pending", -2, jsScript) },
            { label: "c", id: box("c: pending", 0, cUrl) },
            { label: "rust A", id: box("rust A: pending", 2, rustUrl) },
            { label: "rust B", id: box("rust B: pending", 4, rustUrl) }
        ];
        function all(step) { boxes.forEach(function (b) { report(b.label + " " + step, state(b.id)); }); }
        function each(f) { boxes.forEach(function (b) { f(b.id, b.label); }); }

        Script.setTimeout(function () {
            all("after load");
            // a click, as the engine calls it; twice on rust A, so its count differs from rust B's
            each(function (id) { Entities.callEntityMethod(id, "clickDownOnEntity"); });
            Entities.callEntityMethod(boxes[2].id, "clickDownOnEntity");
            Script.setTimeout(function () {
                all("after click");
                each(function (id, label) { Entities.callEntityMethod(id, "ping", ["hello " + label]); });
                // a method none of them has: nothing happens, nothing breaks
                each(function (id) { Entities.callEntityMethod(id, "noSuchMethod", ["x"]); });
                Script.setTimeout(function () {
                    all("after ping");
                    each(function (id) { Entities.deleteEntity(id); });
                    Script.setTimeout(function () {
                        for (var i = 0; i < lines.length; i++) { print("ENTITY-RUST " + lines[i]); }
                        print("ENTITY-RUST done");
                        Test.quit();
                    }, 1500);
                }, 1500);
            }, 1500);
        }, 3000);
    }

    Script.setTimeout(run, 8000);
}());
