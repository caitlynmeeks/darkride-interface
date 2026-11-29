//
//  EmotePanel.qml
//  qml/darkride
//
//  Darkride's Emote panel, in the panels' look (darkride/panel), replacing the Emote web page (native panels for
//  1.1.5.1, item 2; mary's look: team/mary/brand/emote-panel/LOOK.md). Ten emote tiles, the one playing lit until it
//  ends or is stopped; and the Eyes card: the gaze style the avatar wears and "Follow my mood" (autoGaze.js).
//  scripts/system/emote.js opens it on the tablet (the desktop's tablet window, or the VR screen) and does everything
//  else: it plays the emotes, wears the styles and tells this panel what plays and what is worn. The panel only sends
//  ready, click and gaze, with the names emote.js knows; it loads nothing from anywhere.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

import QtQuick 2.15
import QtQuick.Layouts 1.15
import "panel"

Page {
    id: emote
    title: "Emote"

    signal sendToScript(var message)   // the tablet's loader connects it to emote.js

    // what emote.js says: the button of the emote playing ("" when none), the gaze style worn, auto on or off
    property string playing: ""
    property string gazeStyle: "calm"

    // the words shown, and the names emote.js knows (only what's shown changes: mary 11-29)
    readonly property var emotes: [
        { text: "Wave", name: "Waving" }, { text: "Clap", name: "Clapping" }, { text: "Cheer", name: "Cheering" },
        { text: "Love", name: "Love" }, { text: "Point", name: "Pointing" },
        { text: "Dance", name: "Dancing" }, { text: "Wow", name: "Surprised" }, { text: "Cry", name: "Crying" },
        { text: "Sit", name: "Sit" }, { text: "Fall", name: "Fall" }
    ]
    readonly property var styles: [
        { text: "Calm", value: "calm" }, { text: "Excited", value: "excited" }, { text: "Shy", value: "shy" },
        { text: "Sleepy", value: "sleepy" }, { text: "Focused", value: "intent" }
    ]
    // on the VR screen a tile under the laser also takes a ring (mary's VR rule)
    readonly property bool inHeadset: screenSlot !== null && screenSlot !== undefined

    function send(message) {
        sendToScript(message);
    }

    // emote.js's messages: {type: "gaze", data: the style worn, auto}; {type: "playing", data: the button or null}
    function fromScript(message) {
        if (!message || typeof message !== "object") {
            return;
        }
        if (message.type === "gaze") {
            gazeStyle = typeof message.data === "string" ? message.data : "calm";
            // set, not bound: a switch the visitor moved keeps its own value until told
            followMood.checked = !!message.auto;
        } else if (message.type === "playing") {
            playing = typeof message.data === "string" ? message.data : "";
        }
    }

    Component.onCompleted: send({ type: "ready" })

    GridLayout {
        Layout.fillWidth: true
        Layout.topMargin: 8 * Theme.unit
        columns: 5
        columnSpacing: 8 * Theme.unit
        rowSpacing: 8 * Theme.unit

        Repeater {
            model: emote.emotes
            delegate: Rectangle {
                id: tile
                readonly property bool lit: emote.playing === modelData.name
                Layout.fillWidth: true
                Layout.preferredWidth: 1   // the five share the width evenly
                Layout.preferredHeight: 44 * Theme.unit
                radius: Theme.cardRadius
                color: lit ? Theme.tintFill : Theme.card
                border.width: emote.inHeadset && press.containsMouse ? 2 * Theme.unit : 0
                border.color: Theme.tint

                // a tile stands on the page, so it takes a button's state layer, in every scheme and lit or not:
                // the text colour over it, 8 % under the pointer, 16 % pressed, at once (mary, COMPONENTS.md 11-29;
                // the rows' hover colour is the page's own in Daylight, and a tile vanished under the pointer)
                Rectangle {
                    anchors.fill: parent
                    radius: parent.radius
                    color: Theme.text
                    opacity: press.pressed ? 0.16 : press.containsMouse ? 0.08 : 0
                }

                Text {
                    anchors.centerIn: parent
                    width: parent.width - 8 * Theme.unit
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: modelData.text
                    textFormat: Text.PlainText
                    color: tile.lit ? Theme.tintText : Theme.text
                    font.pixelSize: Theme.bodySize
                    font.weight: tile.lit ? Theme.strongWeight : Font.Normal
                }

                MouseArea {
                    id: press
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: emote.send({ type: "click", data: modelData.name })
                }
            }
        }
    }

    Section {
        title: "Eyes"
        footer: "Your eyes can follow your mood: what you type, your emotes and how you move. Everyone sees them."

        PickerRow {
            label: "Style"
            model: emote.styles
            current: emote.gazeStyle
            // picking a style by hand turns Follow my mood off (emote.js), and the switch shows it when it's told
            onChosen: function (value) {
                emote.send({ type: "gaze", data: value });
            }
        }
        ListRow {
            label: "Follow my mood"
            Toggle {
                id: followMood
                // emote.js turns auto over and says what it is now (fromScript)
                onToggled: emote.send({ type: "gaze", data: "auto" })
            }
        }
    }
}
