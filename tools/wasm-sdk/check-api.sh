#!/bin/sh
#
#  check-api.sh
#  tools/wasm-sdk
#
#  Created by scripting on 2026-11-14.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
# The release-time check of the typed script API: do darkride::api, darkride::agent and darkride::entity_server
# (Rust) and the three .d.ts files (TypeScript) in this checkout match what the app and the servers really offer a
# script?
#   tools/wasm-sdk/check-api.sh                  fresh API lists: the app writes the client's two (one small walled
#                                                client, serverless, up to 90 s: tests-manual/wasm-scripting/dump-api.sh),
#                                                the servers the agent's and the entity script server's (the wasm
#                                                sandbox, no client, up to 60 s: dump-server-api.sh); then the check
#   tools/wasm-sdk/check-api.sh <folder>         no client, no servers: the check against api-client.json,
#                                                api-entity_client.json, api-agent.json and api-entity_server.json there
# CLIENT_APP names the Darkride.app to ask (a release candidate), DUMP_API_BUILD the build to run the servers from;
# without them, this checkout's build.
# Exits 0 when every file matches, 1 when one differs. To bring them up to date, run rust/generate-api.py with the
# same four lists and commit what it writes.
set -e
D=$(cd "$(dirname "$0")" && pwd)
LISTS=$1
if [ -z "$LISTS" ]; then
    KIT=$D/../../tests-manual/wasm-scripting
    rm -f "$KIT/results/api-client.json" "$KIT/results/api-entity_client.json" "$KIT/results/api-agent.json" "$KIT/results/api-entity_server.json"
    "$KIT/dump-api.sh"
    "$KIT/dump-server-api.sh"
    LISTS=$KIT/results
fi
for list in api-client.json api-entity_client.json api-agent.json api-entity_server.json; do
    [ -s "$LISTS/$list" ] || { echo "no $list in $LISTS" >&2; exit 1; }
done
python3 "$D/rust/generate-api.py" "$LISTS/api-client.json" "$LISTS/api-entity_client.json" "$LISTS/api-agent.json" \
    "$LISTS/api-entity_server.json" --check
