//
//  dump-agent-api.js
//  tests-manual/wasm-scripting
//
//  Created by scripting on 2026-11-14.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The agent of dump-server-api.sh: writes the API an assignment-client script sees (api-agent.json). An agent has
//  no Test API, so the file lands under the application's data folder, in api-dumps/.
//

Script.setTimeout(function () {
    var ok = Script.dumpApi("api-agent.json");
    print("WASM-API agent context " + (ok ? "written" : "FAILED"));
}, 3000);
