//
//  run-check.js
//  tools/wasm-sdk/examples/rust
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Starts the built Rust examples (orbit.wasm and faults.wasm beside this file, from build.sh) in a test client
//  (--testScript), prints which scripts are running along the way, and quits the client (orbit quits it first when
//  it ends, after 12 s). The lines to read in the client's log start with "orbit:", "faults:", "panic at" and
//  "RUST-CHECK": faults is stopped by its panic within a second, orbit runs to its "bye".
//
(function () {
    function running() {
        return ScriptDiscoveryService.getRunning().map(function (s) { return s.name; }).filter(function (n) {
            return /\.wasm$/.test(n);
        }).join(", ");
    }
    ["faults.wasm", "orbit.wasm"].forEach(function (name) {
        ScriptDiscoveryService.loadScript(Script.resolvePath(name));
        print("RUST-CHECK loaded " + name);
    });
    Script.setTimeout(function () { print("RUST-CHECK running after 2 s: " + running()); }, 2000);
    Script.setTimeout(function () { print("RUST-CHECK running after 8 s: " + running()); }, 8000);
    Script.setTimeout(function () {
        print("RUST-CHECK running after 16 s: " + running());
        print("RUST-CHECK done");
        if (typeof Test !== "undefined") {
            Test.quit();
        }
    }, 16000);
})();
