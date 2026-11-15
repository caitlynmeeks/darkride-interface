//
//  InputPeak.qml
//  qml/hifi/audio
//
//  Created by Zach Pomerantz on 6/20/2017
//  Copyright 2017 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

import QtQuick 2.5
import QtQuick.Effects

Item {
    property var peak;

    width: 70;
    height: 8;

    QtObject {
        id: colors;

        readonly property string unmuted: "#FFF";
        readonly property string muted: "#E2334D";
        readonly property string gutter: "#575757";
        readonly property string greenStart: "#39A38F";
        readonly property string greenEnd: "#1FC6A6";
        readonly property string yellow: "#C0C000";
        readonly property string red: colors.muted;
        readonly property string fill: "#55000000";
    }


    Text {
        id: status;

        anchors {
            horizontalCenter: parent.horizontalCenter;
            verticalCenter: parent.verticalCenter;
        }

        visible: AudioScriptingInterface.muted;
        color: colors.muted;

        text: "MUTED";
        font.pointSize: 10;
    }

    Item {
        id: bar;

        width: parent.width;
        height: parent.height;

        anchors { fill: parent }

        visible: !status.visible;

        Rectangle { // base
            radius: 4;
            anchors { fill: parent }
            color: colors.gutter;
        }

        Rectangle { // mask
            id: mask;
            width: parent.width * peak;
            radius: 5;
            anchors {
                bottom: parent.bottom;
                bottomMargin: 0;
                top: parent.top;
                topMargin: 0;
                left: parent.left;
                leftMargin: 0;
            }
        }

        // Qt 6: LinearGradient's look (the gradient across the whole bar, shown only where the level's rounded shape is) by a
        // plain gradient the bar's size and MultiEffect's mask; threshold 0.5 with spread 1 keeps the shape's soft edge
        // pixels soft (the defaults cut every mask pixel above 0 to fully shown). The shape above stays drawn under it, as before.
        Item {
            id: levelShape;
            anchors { fill: parent }
            visible: false;
            layer.enabled: true;   // MultiEffect's mask reads a layer or an image
            layer.smooth: true;    // read with smooth sampling, as the old effect read its mask

            Rectangle {
                width: mask.width;
                height: mask.height;
                radius: mask.radius;
            }
        }

        Rectangle {
            id: levelGradient;
            anchors { fill: parent }
            visible: false;
            gradient: Gradient {
                orientation: Gradient.Horizontal;
                GradientStop {
                    position: 0;
                    color: colors.greenStart;
                }
                GradientStop {
                    position: 0.5;
                    color: colors.greenEnd;
                }
                GradientStop {
                    position: 1;
                    color: colors.yellow;
                }
            }
        }

        MultiEffect {
            anchors { fill: parent }
            source: levelGradient;
            maskEnabled: true;
            maskSource: levelShape;
            maskThresholdMin: 0.5;
            maskSpreadAtMin: 1.0;
        }
    }
}
