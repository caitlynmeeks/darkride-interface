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
# The release-time check of the typed script API: do darkride::api (Rust) and darkride.d.ts (TypeScript) in this
# checkout match what the app really offers a script?
#   tools/wasm-sdk/check-api.sh                  the app writes fresh API lists (one small walled client, serverless,
#                                                up to 90 s: tests-manual/wasm-scripting/dump-api.sh), then the check
#   tools/wasm-sdk/check-api.sh <folder>         no client: the check against api-client.json and
#                                                api-entity_client.json in that folder
# CLIENT_APP names the Darkride.app to ask (a release candidate); without it, this checkout's build.
# Exits 0 when both files match, 1 when one differs. To bring them up to date, run rust/generate-api.py with the
# same two lists and commit what it writes.
set -e
D=$(cd "$(dirname "$0")" && pwd)
LISTS=$1
if [ -z "$LISTS" ]; then
    KIT=$D/../../tests-manual/wasm-scripting
    rm -f "$KIT/results/api-client.json" "$KIT/results/api-entity_client.json"
    "$KIT/dump-api.sh"
    LISTS=$KIT/results
fi
for list in api-client.json api-entity_client.json; do
    [ -s "$LISTS/$list" ] || { echo "no $list in $LISTS" >&2; exit 1; }
done
python3 "$D/rust/generate-api.py" "$LISTS/api-client.json" "$LISTS/api-entity_client.json" --check
