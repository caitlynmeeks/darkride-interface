//
//  Field.qml
//  qml/darkride/panel
//
//  A text field in a row: a rounded fill, the text at the left as on the Mac (Caity 10-28: not right-justified as iOS
//  keeps a cell's value), blue edge while typing.
//
//  clearable (off unless asked): a clear button at the right, SearchBar's own, for a name, an address or words to find;
//  never a number, a password or a read-only field. It shows once there are words, and its room is kept from the start,
//  so the text never moves. A press empties the field and leaves the typing in it (in a headset: no long Backspace).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

import QtQuick 2.15
import QtQuick.Controls 2.15 as QQC2
import "."

QQC2.TextField {
    id: field

    implicitWidth: 80 * Theme.unit
    implicitHeight: Theme.controlHeight
    property bool clearable: false
    // whether this field may show the button at all: asked for, plain words (no password dots, no number rule), editable
    readonly property bool clearOffered: clearable && echoMode === TextInput.Normal && !readOnly && validator === null

    leftPadding: 8 * Theme.unit
    rightPadding: (clearOffered ? 32 : 8) * Theme.unit
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    horizontalAlignment: TextInput.AlignLeft
    color: Theme.text
    placeholderTextColor: Theme.tertiaryText
    selectionColor: Theme.tint
    selectedTextColor: "#ffffff"
    font.pixelSize: Theme.bodySize
    selectByMouse: true
    opacity: enabled ? 1 : 0.4

    background: Item {
        Rectangle {
            anchors.fill: parent
            visible: !fieldFrame.shown
            radius: 7 * Theme.unit
            color: Theme.fill
            border.width: field.activeFocus ? 1 : 0
            border.color: Theme.tint
        }
        // a skin's field frame, when it gives one ("checked" while typing)
        SkinFrame {
            id: fieldFrame
            part: "field"
            look: field.activeFocus ? "checked" : "image"
            anchors.fill: parent
        }
    }

    // the clear button (SearchBar's look); its press area is the field's whole right end, the full height
    Rectangle {
        id: clearButton
        objectName: "clearButton"
        visible: field.clearOffered && field.enabled && field.text !== ""
        anchors.right: parent.right
        anchors.rightMargin: 8 * Theme.unit
        anchors.verticalCenter: parent.verticalCenter
        width: 16 * Theme.unit
        height: width
        radius: width / 2
        color: Theme.tertiaryText
        Text {
            anchors.centerIn: parent
            text: "×"
            color: Theme.background
            font.pixelSize: 13 * Theme.unit
            font.bold: true
        }
    }
    MouseArea {
        visible: clearButton.visible
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 32 * Theme.unit
        cursorShape: Qt.ArrowCursor
        onClicked: {
            field.clear();
            field.forceActiveFocus();
        }
    }
}
