//
//  MicBar.qml
//  qml/hifi/audio
//
//  Created by Zach Pomerantz on 6/14/2017
//  Copyright 2017 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//
//  Darkride's microphone pill (look A, Caity 10-28), in the bar's look: the mic alone in a small dark circle while it's
//  on and you're quiet; a short cyan level beside it while you speak; a red "Muted" pill while muted; "Hold T to talk"
//  with push to talk; a cyan "Playing a recording" while a recording plays on your own avatar (it's heard whether or
//  not the microphone is muted, so it wins over "Muted", which stays as a small red crossed mic at the pill's end: cyan
//  means people can hear something from you; mary, 11-19). A click mutes or unmutes, as before. At the view's top left (AvatarInputsBar.qml, which drags it)
//  and on the VR tablet's top line (TabletHome.qml).
//

import QtQuick 2.5
import QtQuick.Effects   // Qt 6: MultiEffect (precompiled shaders), not Qt5Compat.GraphicalEffects; the Qt 5 file is beside this +qt6 folder

import QtQuick.Controls 2.3 as QQC2
import TabletScriptingInterface 1.0

Item {
    id: micBar

    // "AudioScriptingInterface ? … : …": as the app quits the audio object goes a moment before this bar does, and
    // each binding below re-ran on nothing (ten "Cannot read property … of null" lines in every log)
    property bool muted: AudioScriptingInterface ? AudioScriptingInterface.muted : false
    readonly property real level: AudioScriptingInterface ? AudioScriptingInterface.inputLevel : 0
    readonly property bool clipping: AudioScriptingInterface ? AudioScriptingInterface.clipping : false
    property bool pushToTalk: AudioScriptingInterface ? AudioScriptingInterface.pushToTalk : false
    property bool pushingToTalk: AudioScriptingInterface ? AudioScriptingInterface.pushingToTalk : false
    property bool gated: false
    // a recording is playing on your own avatar and its sound goes out, muted or not (false where the engine has no
    // such property)
    readonly property bool playingRecording: !!AudioScriptingInterface
                                             && AudioScriptingInterface.playingRecording === true

    // the bar's own properties by its id: unqualified, a write from these handlers (called later, by C++ signals) went
    // to the global object instead ("Invalid write to global property gated", a flood on Windows as the noise gate
    // opens and closes; windowz, 10-28)
    Component.onCompleted: {
        AudioScriptingInterface.noiseGateOpened.connect(function() { micBar.gated = false; });
        AudioScriptingInterface.noiseGateClosed.connect(function() { micBar.gated = true; });
        // (the tablet's home page is made once before the HMD object is there)
        if (micBar.hasHMD) {
            HMD.displayModeChanged.connect(function() {
                micBar.muted = AudioScriptingInterface.muted;
                micBar.pushToTalk = AudioScriptingInterface.pushToTalk;
            });
        }
        AudioScriptingInterface.mutedChanged.connect(function() {
            micBar.muted = AudioScriptingInterface.muted;
        });
        AudioScriptingInterface.pushToTalkChanged.connect(function() {
            micBar.pushToTalk = AudioScriptingInterface.pushToTalk;
        });
        AudioScriptingInterface.pushingToTalkChanged.connect(function() {
            micBar.pushingToTalk = AudioScriptingInterface.pushingToTalk;
        });
    }

    readonly property bool hasHMD: typeof HMD !== "undefined" && HMD !== null
    property bool standalone: false   // the view's own (AvatarInputsBar.qml), not the tablet's
    property var dragTarget: null
    property real scale: 1

    // what it shows: "recording" (a recording is playing: it wins, sound is going out), "waiting" (push to talk, not
    // held), "muted", "speaking" or "quiet"
    readonly property bool waitingToTalk: pushToTalk && !pushingToTalk
    readonly property bool voice: !muted && !waitingToTalk && !gated && level > 0.05
    // the level stays out 1.5 s after the voice stops, so the pill doesn't open and close between words
    property bool speaking: false
    onVoiceChanged: {
        if (voice) {
            quietTimer.stop();
            speaking = true;
        } else {
            quietTimer.restart();
        }
    }
    Timer {
        id: quietTimer
        interval: 1500
        onTriggered: micBar.speaking = false
    }
    // the bars the level lights, sampled ~15 times a second and only while the bars show: the input's level changes at
    // its 100 Hz, and each change redrew the whole desktop surface, the bars hidden or not, standing still (performance's
    // entry 32, OPTIMIZE-LIST 36). A whole number, so a sample that lights the same bars changes nothing.
    property int litBars: 0
    property bool shownClipping: false
    Timer {
        interval: 66
        repeat: true
        triggeredOnStart: true
        running: micBar.mode === "speaking" && micBar.visible
        onTriggered: {
            micBar.litBars = Math.ceil(micBar.level * 7);
            micBar.shownClipping = micBar.clipping;
        }
        onRunningChanged: {
            if (!running) {
                micBar.litBars = 0;
                micBar.shownClipping = false;
            }
        }
    }
    readonly property string mode: playingRecording ? "recording" : waitingToTalk ? "waiting" : muted ? "muted" : speaking ? "speaking" : "quiet"

    readonly property string tip: mode !== "recording" ? ""
        : muted ? "Your microphone is muted, but people nearby can hear the recording."
        : "Playing a recording. People nearby hear it instead of your microphone until it ends."

    readonly property color iconColor: mode === "recording" ? "#00afff" : mode === "muted" ? "#ff5555" : mode === "waiting" ? "#9aa1bd"
        : mode === "quiet" ? Qt.rgba(244 / 255, 246 / 255, 248 / 255, 0.75) : "#f4f6f8"

    width: pill.width
    height: pill.height

    Rectangle {
        id: pill
        height: 30 * micBar.scale
        width: micBar.mode === "quiet" ? height : content.width + 22 * micBar.scale
        radius: height / 2
        clip: true
        // solid: a see-through fill went pale over a bright sky and the words lost their contrast
        color: micBar.mode === "muted" ? "#3c121c" : "#171b2d"
        border.width: 1
        border.color: micBar.mode === "muted" ? (mouseArea.containsMouse ? "#ff8a8a" : Qt.rgba(1, 85 / 255, 85 / 255, 0.55))
            : (mouseArea.containsMouse ? "#4a5175" : "#262c47")
        Behavior on width { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }

        Row {
            id: content
            anchors.verticalCenter: parent.verticalCenter
            x: micBar.mode === "quiet" ? (pill.height - icon.width) / 2 : 11 * micBar.scale
            spacing: 8 * micBar.scale

            Item {
                id: icon
                anchors.verticalCenter: parent.verticalCenter
                width: 18 * micBar.scale
                height: 18 * micBar.scale
                Image {
                    id: glyph
                    anchors.fill: parent
                    visible: false   // drawn in its colour below
                    smooth: true
                    sourceSize.width: 36 * micBar.scale
                    sourceSize.height: 36 * micBar.scale
                    source: micBar.mode === "recording" ? "qrc:///icons/bar/playing.svg"
                        : micBar.mode === "muted" || micBar.mode === "waiting"
                        ? "qrc:///icons/bar/audio-muted.svg" : "qrc:///icons/bar/audio.svg"
                }
                // Qt 6: ColorOverlay's look, mix(source, colour, colour's alpha), by MultiEffect: contrast -1 then brightness 0.5 make
                // each source pixel white at its own alpha, colorization then mixes it toward the colour by the colour's alpha (exact for
                // white icons and opaque colours; editor-ui's test-kit/multieffect, 11-15); a transparent colour redraws the source, as before
                MultiEffect {
                    property color color: micBar.iconColor
                    anchors.fill: parent
                    source: glyph
                    contrast: color.a > 0 ? -1.0 : 0.0
                    brightness: color.a > 0 ? 0.5 : 0.0
                    colorization: color.a
                    colorizationColor: Qt.rgba(color.r, color.g, color.b, 1)
                }
            }

            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: micBar.mode === "recording" || micBar.mode === "muted" || micBar.mode === "waiting"
                text: micBar.mode === "recording" ? "Playing a recording" : micBar.mode === "muted" ? "Muted" : micBar.hasHMD && HMD.active ? "Hold to talk" : "Hold T to talk"
                color: micBar.mode === "recording" ? "#00afff" : micBar.mode === "muted" ? "#ff5555" : "#9aa1bd"
                font.pixelSize: 13 * micBar.scale
                font.weight: micBar.mode === "recording" || micBar.mode === "muted" ? Font.DemiBold : Font.Normal
            }

            // the microphone is muted as well: the small red crossed mic, so both facts read at once (your voice is off,
            // the recording is on)
            Item {
                anchors.verticalCenter: parent.verticalCenter
                visible: micBar.mode === "recording" && micBar.muted
                width: 14 * micBar.scale
                height: 14 * micBar.scale
                Image {
                    id: mutedGlyph
                    anchors.fill: parent
                    visible: false   // drawn in its colour below
                    smooth: true
                    sourceSize.width: 28 * micBar.scale
                    sourceSize.height: 28 * micBar.scale
                    source: "qrc:///icons/bar/audio-muted.svg"
                }
                MultiEffect {
                    anchors.fill: parent
                    source: mutedGlyph
                    contrast: -1.0
                    brightness: 0.5
                    colorization: 1.0
                    colorizationColor: "#ff5555"
                }
            }

            // the level: seven bars lit up to it, cyan, the loudest two red while the microphone clips
            Row {
                anchors.verticalCenter: parent.verticalCenter
                visible: micBar.mode === "speaking"
                spacing: 2 * micBar.scale
                Repeater {
                    model: [5, 9, 13, 10, 8, 6, 5]
                    Rectangle {
                        readonly property bool lit: index < micBar.litBars
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3 * micBar.scale
                        height: modelData * micBar.scale
                        radius: width / 2
                        color: !lit ? "#3b4262" : micBar.shownClipping && index >= 5 ? "#ff5555" : "#00afff"
                    }
                }
            }
        }
    }

    MouseArea {
        id: mouseArea
        anchors.fill: pill
        hoverEnabled: true
        scrollGestureEnabled: false
        drag.target: micBar.dragTarget
        QQC2.ToolTip.visible: containsMouse && micBar.tip !== ""
        QQC2.ToolTip.delay: 600
        QQC2.ToolTip.text: micBar.tip
        onClicked: {
            if (micBar.pushToTalk) {
                return;
            }
            AudioScriptingInterface.muted = !micBar.muted;
            Tablet.playSound(TabletEnums.ButtonClick);
        }
        onContainsMouseChanged: {
            if (containsMouse) {
                Tablet.playSound(TabletEnums.ButtonHover);
            }
        }
    }
}
