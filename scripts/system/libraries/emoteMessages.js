//
//  emoteMessages.js
//  scripts/system/libraries
//
//  Created on 2026-11-29 for the Emote panel (qml/darkride/EmotePanel.qml).
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
/* global module */

// The Emote panel's messages to emote.js, checked before emote.js changes anything. The tablet's QML messages reach
// every script listening on it, and other app pages send messages of their own, so emote.js acts only on a message that
// is one of the panel's: "ready"; "click" with one of the emotes; "gaze" with one of the avatar's gaze styles or "auto".
// Anything else is dropped. A pure check, so it is tested on its own, outside the app.

// the panel's emote buttons, in the panel's order; "Sit" plays one of three sitting clips
var EMOTES = ["Crying", "Surprised", "Dancing", "Cheering", "Waving", "Fall", "Pointing", "Clapping", "Sit", "Love"];
var AUTO_GAZE = "auto";

function isOneOf(list, value) {
    return typeof value === "string" && list.indexOf(value) !== -1;
}

// message: what the panel sent. gazeStyles: the avatar's gaze style names (MyAvatar.getGazeStyles()). Returns the
// message as emote.js acts on it, a new object holding only the checked fields, or null
function check(message, gazeStyles) {
    if (message === null || typeof message !== "object" || Array.isArray(message)) {
        return null;
    }
    switch (message.type) {
        case "ready":
            return { type: "ready" };
        case "click":
            return isOneOf(EMOTES, message.data) ? { type: "click", data: message.data } : null;
        case "gaze":
            if (message.data === AUTO_GAZE || isOneOf(Array.isArray(gazeStyles) ? gazeStyles : [], message.data)) {
                return { type: "gaze", data: message.data };
            }
            return null;
        default:
            return null;
    }
}

module.exports = {
    EMOTES: EMOTES,
    AUTO_GAZE: AUTO_GAZE,
    check: check
};
