//
//  Created by Bradley Austin Davis on 2015/06/19
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

import Hifi 1.0 as Hifi
import QtQuick 2.5
import QtQuick.Effects   // Qt 6: MultiEffect (precompiled shaders), not Qt5Compat.GraphicalEffects; the Qt 5 file is beside this +qt6 folder

import "qrc:///qml/hifi/audio" as HifiAudio

import TabletScriptingInterface 1.0

Rectangle {
    id: bubbleRect
    width: bubbleIcon.width + 10
    height: bubbleIcon.height + 10
    radius: 5;
    property var dragTarget: null;
    property bool ignoreRadiusEnabled: AvatarInputs.ignoreRadiusEnabled;

    function updateOpacity() {
        var rectOpacity = ignoreRadiusEnabled ? 1.0 : (mouseArea.containsMouse ? 1.0 : 0.7);
        bubbleRect.opacity = rectOpacity;
    }

    Component.onCompleted: {
        updateOpacity();
        AvatarInputs.ignoreRadiusEnabledChanged.connect(function() {
            ignoreRadiusEnabled = AvatarInputs.ignoreRadiusEnabled;
        });
    }

    onIgnoreRadiusEnabledChanged: {
        updateOpacity();
    }

    color: "#00000000";
    border {
        width: mouseArea.containsMouse || mouseArea.containsPress ? 2 : 0;
        color: "#80FFFFFF";
    }
    anchors {
        left: dragTarget ? dragTarget.right : undefined
        top: dragTarget ? dragTarget.top : undefined
    }

    // borders are painted over fill, so reduce the fill to fit inside the border
    Rectangle {
        color: "#55000000";
        width: 40;
        height: 40;

        radius: 5;

        anchors {
            verticalCenter: parent.verticalCenter;
            horizontalCenter: parent.horizontalCenter;
        }
    }

    MouseArea {
        id: mouseArea;
        anchors.fill: parent

        hoverEnabled: true;
        scrollGestureEnabled: false;
        onClicked: {
            Tablet.playSound(TabletEnums.ButtonClick);
            Users.toggleIgnoreRadius();
        }
        drag.target: dragTarget;
        onContainsMouseChanged: {
            if (containsMouse) {
                Tablet.playSound(TabletEnums.ButtonHover);
            }
            var rectOpacity = ignoreRadiusEnabled ? 1.0 : (mouseArea.containsMouse ? 1.0 : 0.7);
            bubbleRect.opacity = rectOpacity;
        }
    }
    Image {
        id: bubbleIcon
        source: "qrc:///icons/tablet-icons/bubble-i.svg";
        sourceSize: Qt.size(32, 32);
        smooth: true;
        anchors.top: parent.top
        anchors.topMargin: (parent.height - bubbleIcon.height) / 2
        anchors.left: parent.left
        anchors.leftMargin: (parent.width - bubbleIcon.width) / 2
    }
    // Qt 6: ColorOverlay's look, mix(source, colour, colour's alpha), by MultiEffect: contrast -1 then brightness 0.5 make
    // each source pixel white at its own alpha, colorization then mixes it toward the colour by the colour's alpha (exact for
    // white icons and opaque colours; editor-ui's test-kit/multieffect, 11-15); a transparent colour redraws the source, as before
    MultiEffect {
        id: bubbleIconOverlay
        property color color: "#FFFFFF"
        anchors.fill: bubbleIcon
        source: bubbleIcon
        contrast: color.a > 0 ? -1.0 : 0.0
        brightness: color.a > 0 ? 0.5 : 0.0
        colorization: color.a
        colorizationColor: Qt.rgba(color.r, color.g, color.b, 1)
    }
}
