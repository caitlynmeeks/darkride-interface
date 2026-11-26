//
//  ScreenHome.qml
//  interface/resources/qml/darkride
//
//  The VR screen's Home (ScreenSlot.qml's middle slot shows it; ui/ScreenHome.h gives the list and takes the presses):
//  a grid of big tiles, Darkride's own first, then one group for each script the visitor runs, under a heading the
//  app writes. One press opens a thing as a tab, or presses a button as the bar does. Made the first time Home shows.
//  The look is mary's team/mary/brand/vr-next/VR-HOME-2.png: four tiles across the 760-wide middle, sized from
//  Caity's headset runs (11-25). Colours come from the theme only, so a scheme or a skin restyles it.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

import QtQuick 2.15
import "panel"

Item {
    id: root
    property var home: null   // ui/ScreenHome, from the slot

    readonly property int perRow: 4
    readonly property real cellWidth: (width - 2 * Theme.pageMargin) / perRow
    readonly property real plateSize: Math.min(113 * Theme.unit, cellWidth - 2 * Theme.gap)
    readonly property real labelSize: 24 * Theme.unit
    readonly property real cellHeight: plateSize + 2.2 * labelSize + 3 * Theme.gap

    Flickable {
        id: scroll
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: noticeBar.top }
        contentWidth: width
        contentHeight: groups.height + 2 * Theme.pageMargin
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        Column {
            id: groups
            x: Theme.pageMargin
            y: Theme.pageMargin
            width: scroll.width - 2 * Theme.pageMargin
            spacing: Theme.gap

            Repeater {
                model: root.home ? root.home.groups : []
                delegate: Column {
                    readonly property var group: modelData
                    width: groups.width
                    spacing: Theme.gap
                    visible: group.tiles.length > 0

                    // a group that isn't Darkride's own (the list's flag, never an empty heading): a line, then whose
                    // it is. The name is the app's, plain text whatever it holds
                    Rectangle {
                        visible: !group.own
                        width: parent.width
                        height: Math.max(1, Theme.unit)
                        color: Theme.separator
                    }
                    Text {
                        visible: !group.own
                        text: "FROM " + group.heading
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        width: parent.width
                        color: Theme.secondaryText
                        font.pixelSize: 18 * Theme.unit
                        font.letterSpacing: 0.6 * Theme.unit
                    }
                    Grid {
                        columns: root.perRow
                        spacing: 0

                        Repeater {
                            model: group.tiles
                            delegate: Item {
                                id: tile
                                width: root.cellWidth
                                height: root.cellHeight
                                readonly property bool desktopOnly: !!modelData.desktopOnly

                                Rectangle {
                                    id: plate
                                    anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: Theme.gap }
                                    width: root.plateSize
                                    height: root.plateSize
                                    radius: 28 * Theme.unit
                                    opacity: tile.desktopOnly ? Theme.dimmed : 1
                                    color: press.pressed ? Theme.cardPressed : Theme.card
                                    // under the pointer it lights at once: no animation (mary)
                                    border.width: press.containsMouse ? 3 * Theme.unit : 0
                                    border.color: Theme.tint
                                    // one of Darkride's line icons takes the theme's tint (a scheme or a skin
                                    // restyles it; never white on a light plate: mary)
                                    Image {
                                        id: tinted
                                        anchors.centerIn: parent
                                        width: parent.width * 0.48
                                        height: width
                                        // never decoded bigger than it is drawn at the screen's scale
                                        sourceSize: Qt.size(216, 216)
                                        fillMode: Image.PreserveAspectFit
                                        source: modelData.ownIcon && root.home ? root.home.icon(modelData.ownIcon, Theme.tint) : ""
                                    }
                                    // another picture as it is; and a line icon as its file if the coloured one
                                    // can't be shown, only on a dark plate (a white drawing)
                                    Image {
                                        anchors.fill: tinted
                                        sourceSize: Qt.size(216, 216)
                                        fillMode: Image.PreserveAspectFit
                                        asynchronous: true
                                        visible: !modelData.ownIcon || (tinted.status === Image.Error && Theme.card.hslLightness < 0.5)
                                        source: visible ? modelData.icon : ""
                                    }
                                    // a script's button with no picture Home may show (none given, or a web
                                    // address: never fetched for a button): the first letter or digit of its
                                    // words, as initials stand in for a picture (mary); none: an empty plate
                                    Text {
                                        anchors.centerIn: parent
                                        visible: !modelData.ownIcon && modelData.icon === ""
                                        text: modelData.letter || ""
                                        textFormat: Text.PlainText
                                        color: Theme.secondaryText
                                        font.pixelSize: parent.width * 0.4
                                        font.weight: Font.DemiBold   // (the theme has no strongWeight token yet)
                                    }
                                }
                                Text {
                                    id: label
                                    anchors { top: plate.bottom; topMargin: Theme.gap; left: parent.left; right: parent.right }
                                    horizontalAlignment: Text.AlignHCenter
                                    text: modelData.label
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    opacity: tile.desktopOnly ? Theme.dimmed : 1
                                    color: Theme.text
                                    font.pixelSize: root.labelSize
                                }
                                // why it's dimmed, at full strength (mary: "Desktop only", no badge)
                                Text {
                                    visible: tile.desktopOnly
                                    anchors { top: label.bottom; left: parent.left; right: parent.right }
                                    horizontalAlignment: Text.AlignHCenter
                                    text: "Desktop only"
                                    textFormat: Text.PlainText
                                    color: Theme.secondaryText
                                    font.pixelSize: 18 * Theme.unit
                                }
                                // open: a dot in the gap between the plate and the name, as a running app's mark
                                // (mary: about 8 px, tint; a different mark from the pointer's ring)
                                Rectangle {
                                    visible: !!modelData.open
                                    anchors { horizontalCenter: plate.horizontalCenter; verticalCenter: plate.bottom; verticalCenterOffset: Theme.gap / 2 }
                                    width: 8 * Theme.unit
                                    height: width
                                    radius: width / 2
                                    color: Theme.tint
                                }
                                MouseArea {
                                    id: press
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onClicked: root.home.press(modelData.id)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // a line of words after a press that can't do what was asked (a desktop-only tile): what, and where it works
    Rectangle {
        id: noticeBar
        readonly property string words: root.home ? root.home.notice : ""
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: words !== "" ? noticeText.implicitHeight + 2 * Theme.cardPadding : 0
        visible: height > 0
        color: Theme.card
        Text {
            id: noticeText
            anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: Theme.pageMargin }
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: noticeBar.words
            textFormat: Text.PlainText
            color: Theme.text
            font.pixelSize: 20 * Theme.unit
        }
    }
}
