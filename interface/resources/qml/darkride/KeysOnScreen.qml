//
//  KeysOnScreen.qml
//  qml/darkride
//
//  View > Show Keys on Screen (ui/KeysOnScreen.h): the keys and clicks you press, as key caps in a row at the bottom
//  centre of the 3D view, oldest on the left. mary's look: team/mary/brand/keys-on-screen/LOOK.md (draft 3). What the
//  labels say and when they come and go is the row's (KeysOnScreenRow, ui/KeysOnScreenRow.h, on this item's own
//  context only); this file only draws them. (ScreenKeys.qml is another thing: the VR screen's keyboard.)
//
//  Cost (performance's read, KEYS-ON-SCREEN-PERF-REVIEW.md): made at the first key after it's turned on, gone when
//  it's turned off or a headset is in use. Nothing runs while nothing is shown: the only animation is a label's 0.25 s
//  fade when its time comes; labels appear and move into place at once. A held key's light is still.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

import QtQuick 2.15
import "panel"

Item {
    id: root
    objectName: "KeysOnScreen"
    anchors.fill: parent
    readonly property bool shouldReposition: false
    enabled: false   // never takes a click or the keyboard

    readonly property var row: typeof KeysOnScreenRow !== "undefined" ? KeysOnScreenRow : null
    readonly property real unit: Theme.unit

    // hidden with the rest of the 2D layer (Show Overlays off), which is how Snap keeps it out of its pictures
    readonly property bool layerHidden: parent !== null && parent.pinned === true
    visible: row !== null && row.count > 0 && !layerHidden

    // 32 px above the view's bottom, or 16 px above the floating bar when it's there (hifi/Desktop.qml's sysToolbar)
    readonly property var floatingBar: parent && parent.toolbars
        ? parent.toolbars["com.highfidelity.interface.toolbar.system"] : null
    readonly property real barTop: floatingBar && floatingBar.visible ? floatingBar.y : height
    readonly property real bottomGap: Math.max(32 * unit, height - barTop + 16 * unit)

    function escaped(words) {
        return words.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
    }

    // the "+" and the count in the secondary colour; on a held (lit) cap everything is the tint's text colour
    function styled(words, count, held) {
        var plus = held ? Theme.tintText : Theme.secondaryText;
        var text = escaped(words).split(" + ").join("<font color=\"" + plus + "\"> + </font>");
        if (count > 1) {
            text += "<font color=\"" + plus + "\"> ×" + count + "</font>";
        }
        return text;
    }

    Row {
        id: labels
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.bottomGap
        spacing: 8 * root.unit

        // never wider than 80% of the view: the oldest leaves early
        onWidthChanged: {
            if (root.row && root.row.count > 1 && width > root.width * 0.8) {
                root.row.dropOldest();
            }
        }

        // no slide when a label comes or goes: they jump into place. With the arrow keys steering, every key pushes
        // the oldest out, and a slide each time would redraw the 2D layer most frames (performance and mary, 11-29)

        Repeater {
            model: root.row
            delegate: Rectangle {
                id: cap
                height: 44 * root.unit
                width: Math.max(44 * root.unit, words.implicitWidth + 2 * Theme.cardPadding)
                radius: Theme.cardRadius
                color: model.held ? Theme.tintFill : Theme.card
                border.width: 1
                border.color: Theme.separator

                // appears at once; fades over 0.25 s once it's due (fadeSlow, shortened for the frame rate)
                opacity: model.fading ? 0 : 1
                Behavior on opacity {
                    enabled: model.fading
                    NumberAnimation { duration: 250 }
                }

                Text {
                    id: words
                    anchors.centerIn: parent
                    textFormat: Text.StyledText
                    text: root.styled(model.words, model.count, model.held)
                    color: model.held ? Theme.tintText : Theme.text
                    font.pixelSize: 20 * root.unit
                    font.weight: Theme.strongWeight
                }
            }
        }
    }
}
