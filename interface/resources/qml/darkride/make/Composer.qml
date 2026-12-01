//
//  Composer.qml
//  qml/darkride/make
//
//  The foot of the Make dock. While Claude works: Stop, and how long and how much so far. On your API key route: the
//  text box (Return sends, Shift+Return is a new line, Esc gives the keyboard back to the world), the pictures you
//  add for it (the file chooser, or a drop on the Now view: MakeDock answers with picturesAdded), and Send; the only
//  place a request is sent from. On the Terminal route: where you talk to Claude instead. When a session has used its
//  spending limit (the `limit` state): MakeDock's line and Connect, which starts a fresh session.
//
//  The clock runs only while Claude works. While it works the box stays live: what you send then waits in line in
//  MakeDock (Caity 11-14), shown above the box, dim, with an × each, and goes the moment Make finishes, one at a time;
//  Stop, a disconnect or the spending limit puts the waiting ones back into the box instead (words: mary 13:59).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import "../editor"
import "format.js" as Format

Rectangle {
    id: composer

    property var dock: null
    property var pictures: []   // waiting pictures' ids (picturesAdded), sent with the next request
    property string pictureNote: ""   // why a picture wasn't added (pictureRefused)
    property real workingSince: 0
    property real now: 0
    signal sent()

    readonly property bool connected: dock ? dock.state === "connected" : false
    readonly property bool atLimit: dock ? dock.state === "limit" : false
    readonly property bool working: dock ? dock.working : false
    readonly property bool terminalRoute: dock ? dock.route === "terminal" : false
    // the Claude-plan route chats here too when the person chose "in Darkride" (the channel), not "in Terminal"
    readonly property bool typesHere: !terminalRoute || (!!dock && dock.chat === true)
    readonly property bool canSend: connected && (input.text.trim() !== "" || pictures.length > 0) &&
        (!terminalRoute || (!!dock && dock.channelFlag !== "off"))
    readonly property var waiting: dock && dock.waiting ? dock.waiting : []

    // the "in Darkride" choice: the last message sent, until Claude takes it up; if Claude never gets it (the 30 s
    // notice) it comes back into the empty box, to copy into Terminal instead of retyping (mary 19:27 11-07)
    property string notYetTaken: ""

    implicitHeight: column.implicitHeight + 16
    color: BuildTheme.panel

    Connections {
        target: composer.dock
        function onChannelChanged() {
            if (!composer.dock || composer.notYetTaken === "") {
                return;
            }
            if (composer.dock.notGotIt === true) {
                // a later message (the chat worked this Connect) is still queued in Claude Code and may yet be picked
                // up: not put back, or a second send would reach Claude twice (mary 11-11); a first one is put back
                if (input.text === "" && composer.dock.notGotItLater !== true) {
                    input.text = composer.notYetTaken;   // not the keyboard: they may be walking by now
                    input.cursorPosition = input.length;
                }
                composer.notYetTaken = "";
            } else if (composer.dock.sentWaiting !== true) {
                composer.notYetTaken = "";   // taken up
            }
        }
    }

    function prefill(text) {
        input.text = text;
        input.cursorPosition = input.length;
        input.forceActiveFocus();
    }
    function send() {
        if (!canSend) {
            return;
        }
        var text = input.text.trim();
        if (working) {
            // in line until Make finishes (its place, or 0 when MakeDock refused it: then the text stays)
            if (dock.queue(text, pictures) > 0) {
                input.text = "";
                pictures = [];
                pictureNote = "";
            }
            return;
        }
        // the request's number, or 0 when MakeDock refused it: then the text and the pictures stay
        if (dock.send(text, pictures) > 0) {
            notYetTaken = terminalRoute && dock.chat === true ? text : "";
            input.text = "";
            pictures = [];
            pictureNote = "";
            sent();
        }
    }
    // the waiting messages MakeDock gave back (Stop, Disconnect, another world, account or route, a refused send):
    // into the box, before what's in it, their pictures with them; nothing of them was sent
    function putBack(items) {
        if (!items || items.length === 0) {
            return;
        }
        var texts = [];
        var pics = [];
        for (var i = 0; i < items.length; i++) {
            if (items[i].text !== "") {
                texts.push(items[i].text);
            }
            pics = pics.concat(Array.prototype.slice.call(items[i].pictures || []));
        }
        if (input.text.trim() !== "") {
            texts.push(input.text);
        }
        input.text = texts.join("\n\n");
        input.cursorPosition = input.length;
        pictures = pics.concat(pictures);
    }
    // one out of line, back into the box (after what's in it)
    function cancelWaiting(index) {
        var item = dock ? dock.unqueue(index) : null;
        if (item && item.text !== undefined) {
            input.text = input.text.trim() === "" ? item.text : input.text + "\n\n" + item.text;
            input.cursorPosition = input.length;
            pictures = pictures.concat(Array.prototype.slice.call(item.pictures || []));
        }
    }
    function addPictures() {
        pictureNote = "";
        if (dock) {
            dock.addPictures();   // the file chooser; the answer comes as picturesAdded or pictureRefused
        }
    }

    Connections {
        target: composer.dock
        ignoreUnknownSignals: true
        function onPicturesAdded(ids) {
            composer.pictureNote = "";
            composer.pictures = composer.pictures.concat(Array.prototype.slice.call(ids || []));
        }
        function onPictureRefused(reason) {
            composer.pictureNote = reason;
        }
        function onWaitingSent(text) {
            composer.notYetTaken = composer.terminalRoute && composer.dock.chat === true ? text : "";
            composer.sent();
        }
        function onWaitingReturned(items) {
            composer.putBack(items);
        }
    }

    onWorkingChanged: {
        if (working) {
            workingSince = Date.now();
            now = workingSince;
        }
    }
    Timer {
        interval: 1000
        repeat: true
        running: composer.working && composer.visible
        onTriggered: composer.now = Date.now()
    }

    Rectangle {
        width: parent.width
        height: 1
        color: BuildTheme.edge
    }

    ColumnLayout {
        id: column
        x: 10
        y: 8
        width: parent.width - 20
        spacing: 6

        // while Claude works: Stop, and how long and how much so far
        RowLayout {
            Layout.fillWidth: true
            visible: composer.working
            spacing: 10
            MakeButton {
                kind: "stop"
                text: "Stop"
                // what waited comes back into the box (MakeDock's waitingReturned): Stop never sends something next
                onClicked: if (composer.dock) composer.dock.stop()
            }
            Text {
                Layout.fillWidth: true
                text: {
                    var parts = ["Working for " + Format.duration(composer.now - composer.workingSince)];
                    var cost = Format.cost(composer.dock ? composer.dock.costSoFar : -1);
                    if (cost !== "") {
                        parts.push(cost + " so far");
                    }
                    return parts.join(" · ");
                }
                textFormat: Text.PlainText
                color: BuildTheme.mutedText
                font.pixelSize: BuildTheme.noteSize
                elide: Text.ElideRight
            }
        }

        // what waits for Make to finish, in order, each with its × (back into the box)
        Repeater {
            model: composer.typesHere && !composer.atLimit ? composer.waiting : []
            delegate: RowLayout {
                id: waitingRow
                required property var modelData
                required property int index
                objectName: "makeWaiting" + index
                Layout.fillWidth: true
                spacing: 6
                Text {
                    objectName: "makeWaitingText"
                    Layout.fillWidth: true
                    text: {
                        var words = String(waitingRow.modelData.text).replace(/\s+/g, " ");
                        var count = waitingRow.modelData.pictures ? waitingRow.modelData.pictures.length : 0;
                        var images = count === 0 ? "" : count === 1 ? "1 image" : count + " images";
                        return words === "" ? images : images === "" ? words : words + " (+" + images + ")";
                    }
                    textFormat: Text.PlainText
                    color: BuildTheme.mutedText
                    font.pixelSize: BuildTheme.noteSize
                    elide: Text.ElideRight
                    maximumLineCount: 1
                }
                Text {
                    text: "×"
                    textFormat: Text.PlainText
                    color: BuildTheme.mutedText
                    font.pixelSize: 14
                    Accessible.role: Accessible.Button
                    Accessible.name: "Don't Send"
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -4
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: composer.cancelWaiting(waitingRow.index)
                        QQC2.ToolTip.visible: containsMouse
                        QQC2.ToolTip.text: "Don't Send"
                        QQC2.ToolTip.delay: 600
                    }
                }
            }
        }
        Text {
            objectName: "makeWaitingNote"
            Layout.fillWidth: true
            visible: composer.typesHere && !composer.atLimit && composer.waiting.length > 0
            text: composer.waiting.length > 1 ? "These send in order when Make finishes." : "Sends when Make finishes."
            textFormat: Text.PlainText
            color: BuildTheme.dimText
            font.pixelSize: BuildTheme.noteSize
        }

        // the pictures going with the next request, as thumbnails (MakeDock.pictureView), each with its ×
        Flow {
            Layout.fillWidth: true
            visible: composer.typesHere && !composer.atLimit && composer.pictures.length > 0
            spacing: 6
            Repeater {
                model: composer.pictures
                delegate: Rectangle {
                    id: thumb
                    required property string modelData
                    required property int index
                    width: 64
                    height: 48
                    radius: BuildTheme.radius
                    color: BuildTheme.field
                    clip: true
                    Image {
                        anchors.fill: parent
                        source: composer.dock ? Format.picture(composer.dock.pictureView(thumb.modelData)) : ""
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.width: 128
                        Accessible.role: Accessible.Graphic
                        Accessible.name: "Image " + (thumb.index + 1)
                    }
                    // remove it: a round × in the corner
                    Rectangle {
                        anchors.top: parent.top
                        anchors.right: parent.right
                        anchors.margins: 3
                        width: 16
                        height: 16
                        radius: width / 2
                        color: "#99000000"
                        Accessible.role: Accessible.Button
                        Accessible.name: "Remove image " + (thumb.index + 1)
                        Text {
                            anchors.centerIn: parent
                            text: "×"
                            textFormat: Text.PlainText
                            color: "#ffffff"
                            font.pixelSize: 12
                        }
                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -4
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                var list = composer.pictures.slice();
                                list.splice(thumb.index, 1);
                                composer.pictures = list;
                            }
                        }
                    }
                }
            }
        }

        // the session's spending limit is used: MakeDock's line, and Connect for a fresh session
        RowLayout {
            Layout.fillWidth: true
            visible: composer.atLimit
            spacing: 10
            Text {
                Layout.fillWidth: true
                text: composer.dock ? composer.dock.reason : ""
                textFormat: Text.PlainText
                color: BuildTheme.text
                font.pixelSize: BuildTheme.textSize
                wrapMode: Text.Wrap
            }
            MakeButton {
                kind: "primary"
                text: "Connect"
                onClicked: if (composer.dock) composer.dock.connect()
            }
        }

        // where Make keeps its work (Caity 11-08: My Files by default, a link that works in any world; the world's own
        // files a choice): one row above the box, as a Save sheet's "Where:" (mary 15:36). A pop-up only where this world
        // offers its files and no request is working (a change mid-request would leave half the work in each place);
        // plain words otherwise. Signed out, the band's "Sign in to keep Make's work in My Files." covers it
        RowLayout {
            id: placeRow
            objectName: "makeFilesPlace"
            Layout.fillWidth: true
            visible: !!composer.dock && composer.dock.filesPlace !== undefined
            spacing: 6
            readonly property bool choice: !!composer.dock && composer.dock.filesChoice === true && !composer.working
            readonly property string placeWords: !!composer.dock && composer.dock.filesPlace === "world"
                ? "This World's Files" : "My Files"
            Text {
                objectName: "makeFilesPlaceWords"
                text: placeRow.choice ? "Keep Make's work in:" : "Keep Make's work in: " + placeRow.placeWords
                textFormat: Text.PlainText
                color: BuildTheme.mutedText
                font.pixelSize: 12
            }
            BuildButton {
                id: placeButton
                objectName: "makeFilesPlaceButton"
                visible: placeRow.choice
                text: placeRow.placeWords + " \u25BE"
                onPressed: {
                    var at = placeButton.mapToGlobal(0, placeButton.height + 2);
                    composer.dock.showFilesPlaceMenu(at.x, at.y);
                }
            }
            Item {
                Layout.fillWidth: true
            }
        }

        // the text box, add a picture, send: the API key route, and the Claude-plan route's chat
        RowLayout {
            Layout.fillWidth: true
            visible: composer.typesHere && !composer.atLimit
            spacing: 8

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(Math.max(input.implicitHeight, 23), 120)
                radius: BuildTheme.radius
                color: BuildTheme.field
                border.width: 1
                border.color: input.activeFocus ? BuildTheme.selection : BuildTheme.fieldEdge

                QQC2.ScrollView {
                    anchors.fill: parent
                    QQC2.TextArea {
                        id: input
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.Wrap
                        placeholderText: composer.connected ? "Make…" : "Make starts when your Claude is ready"
                        placeholderTextColor: BuildTheme.dimText
                        color: BuildTheme.text
                        selectionColor: BuildTheme.selection
                        selectedTextColor: "#ffffff"
                        font.pixelSize: BuildTheme.textSize
                        leftPadding: 7
                        rightPadding: 7
                        topPadding: 4
                        bottomPadding: 4
                        enabled: composer.connected
                        background: null
                        Accessible.name: "Ask Make"
                        Keys.onReturnPressed: function (event) {
                            if (event.modifiers & Qt.ShiftModifier) {
                                event.accepted = false;
                            } else {
                                composer.send();
                            }
                        }
                        Keys.onEnterPressed: function (event) { composer.send(); }
                        Keys.onEscapePressed: if (composer.dock) composer.dock.giveBackKeyboard()
                    }
                }
            }
            MakeButton {
                Layout.alignment: Qt.AlignBottom
                text: "+"
                tip: "Add an image"
                Accessible.name: "Add an image"
                enabled: composer.connected
                onClicked: composer.addPictures()
            }
            MakeButton {
                Layout.alignment: Qt.AlignBottom
                kind: "primary"
                text: "Make"
                tip: composer.working ? "Sends when Make finishes." : ""
                enabled: composer.canSend
                onClicked: composer.send()
            }
        }
        Text {
            Layout.fillWidth: true
            visible: composer.typesHere && !composer.atLimit && (composer.pictures.length > 0 || composer.pictureNote !== "")
            text: composer.pictureNote !== "" ? composer.pictureNote : "Images you add are sent to Claude to guide the build."
            textFormat: Text.PlainText
            color: BuildTheme.dimText
            font.pixelSize: BuildTheme.noteSize
            wrapMode: Text.Wrap
        }

        // typing in Terminal (the fallback): you talk to Claude there
        Text {
            Layout.fillWidth: true
            visible: !composer.typesHere && !composer.atLimit
            text: "Ask Claude in Terminal. Its work shows here."
            textFormat: Text.PlainText
            color: BuildTheme.mutedText
            font.pixelSize: BuildTheme.noteSize
            wrapMode: Text.Wrap
        }
    }
}
