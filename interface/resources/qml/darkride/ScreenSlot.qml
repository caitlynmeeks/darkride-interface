//
//  ScreenSlot.qml
//  interface/resources/qml/darkride
//
//  One slot of the VR screen (team/editor-ui/VR-SCREEN-PLAN.md): the host item in a surface of vr's, which the app's
//  panels' pages move into (Panels.screenSlotReady; Panels refuses a window that isn't the screen's). The middle slot
//  shows its panels' tabs along its top, the page in front under them. Pages are made once, in the desktop's QML
//  engine, and go back to their docks when the screen is hidden or the headset comes off.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

import QtQuick 2.15
import QtQuick.Window 2.15
import "panel"

Rectangle {
    id: root
    property string slot: ""
    property var tabs: []   // the middle slot's panels, the one in front last (Panels sets it)
    property var labels: ({})   // a tab's words where they aren't its name (the tablet's: what it shows)
    // up only for a world's dialog (Panels sets it): no tabs and no page, only the dialog (security's terms)
    property bool dialogOnly: false
    readonly property bool hasTabs: slot === "middle" && !dialogOnly
    // Home (ScreenHome.qml): the house at the left end of the tabs, always there; in front while the last of the tabs
    // is "Home" (Panels), which is never drawn as a tab of its own
    property var home: null   // ui/ScreenHome: the grid's list and its presses (Panels hands it to the middle slot)
    readonly property bool homeInFront: hasTabs && tabs.length > 0 && tabs[tabs.length - 1] === "Home"
    // The keyboard. A text box of a page in this slot that takes or leaves the keyboard sets these on the first item
    // above it that has keyboardRaised (OffscreenQmlSurface::setKeyboardRaised, the tablet's rule): this slot. The
    // app hears keyboardRaised (ui/ScreenHooks) and brings the screen's keyboard panel up or down in the headset;
    // the panel (vr's ScreenKeys.qml) reads the other two: no words are offered for a password, and a number box
    // starts on the numbers.
    property bool keyboardRaised: false
    property bool passwordField: false
    property bool punctuationMode: false
    // What the keyboard panel says it types into (vr's VrScreen reads these; Panels sets them as pages move):
    // pageName: Darkride's own name of the page in front of this slot ("People", "Explore", "Home", "Tablet" for a
    // script's page; "" with none), never a page's own title. pageScript: the file name of the script whose page is
    // in front, as Home's heading writes it; "" when it isn't a script's page or the script isn't known.
    // pageFromWorld: the page in front is one a world's script opened (the tablet's tab only).
    // pageWorld: not "" while a dialog a world asked for shows over this slot and takes the typing (the app's mark
    // of that world, for the log; the line never shows it).
    property bool pageFromWorld: false
    property string pageName: ""
    property string pageScript: ""
    property string pageWorld: ""
    // the screen is hidden in the headset with its slots kept (Panels sets it): nothing here is looked at
    property bool screenHidden: false
    // Home's list is kept up to date only while Home is in view (ui/ScreenHome's watched)
    readonly property bool homeWatched: homeInFront && !dialogOnly && !screenHidden
    function tellHome() {
        if (home) {
            home.watched = homeWatched;
        }
    }
    onHomeWatchedChanged: tellHome()
    onHomeChanged: tellHome()
    Component.onDestruction: {
        if (home) {
            home.watched = false;
        }
    }

    color: Theme.background

    // the close box, top right of the middle slot: the app hears it through an object of its own on this item
    // (ui/ScreenHooks.h) and puts the screen away as the menu button does
    signal closeWanted()

    // the tabs' row: twice the desktop tab's size, for a hand's laser (Caity's headset runs, 11-25; mary's
    // VR-HOME-2.png). The house at its left end and the close box at its right stay put; the panels' tabs between
    // them scroll sideways when there are more than fit
    Item {
        id: tabRow
        visible: root.hasTabs
        readonly property real tabHeight: 2 * Theme.controlHeight
        readonly property real tabText: 26 * Theme.unit
        readonly property real tabRadius: 14 * Theme.unit
        readonly property real target: 60 * Theme.unit   // the least a laser's target is, each way (mary)
        height: root.hasTabs ? tabHeight + 16 * Theme.unit : 0
        anchors { left: parent.left; right: parent.right; top: parent.top }

        // the house: filled while Home is in front. The word shows only if the picture fails
        Rectangle {
            id: house
            Accessible.role: Accessible.PageTab
            Accessible.name: "Home"
            anchors { left: parent.left; leftMargin: 12 * Theme.unit; verticalCenter: parent.verticalCenter }
            width: Math.max(tabRow.target, houseWord.visible ? houseWord.implicitWidth + 40 * Theme.unit : 0)
            height: tabRow.tabHeight
            radius: tabRow.tabRadius
            color: root.homeInFront || houseArea.pressed ? Theme.fill : "transparent"
            border.width: houseArea.containsMouse ? 2 * Theme.unit : 0
            border.color: Theme.tint
            Image {
                id: houseIcon
                anchors.centerIn: parent
                width: 28 * Theme.unit
                height: 28 * Theme.unit
                sourceSize: Qt.size(112, 112)
                // its tab's word colour (the components rule: mary)
                source: root.home ? root.home.icon("Home", root.homeInFront ? Theme.text : Theme.secondaryText) : ""
                visible: status === Image.Ready
            }
            Text {
                id: houseWord
                visible: !houseIcon.visible
                anchors.centerIn: parent
                text: "Home"
                textFormat: Text.PlainText
                color: root.homeInFront ? Theme.text : Theme.secondaryText
                font.pixelSize: tabRow.tabText
                font.weight: root.homeInFront ? Font.DemiBold : Font.Normal
            }
            MouseArea {
                id: houseArea
                anchors.centerIn: parent
                width: Math.max(parent.width, tabRow.target)
                height: Math.max(parent.height, tabRow.target)
                hoverEnabled: true
                onClicked: Panels.showHome()
            }
        }

        // between the house and the panels' tabs
        Rectangle {
            id: houseLine
            visible: tabList.count > 0
            anchors { left: house.right; leftMargin: 8 * Theme.unit; verticalCenter: parent.verticalCenter }
            width: Math.max(1, Theme.unit)
            height: tabRow.tabHeight * 0.6
            color: Theme.separator
        }

        ListView {
            id: tabList
            anchors {
                left: houseLine.right; leftMargin: 8 * Theme.unit
                right: closeBox.left; rightMargin: 8 * Theme.unit
                verticalCenter: parent.verticalCenter
            }
            height: tabRow.tabHeight
            orientation: ListView.Horizontal
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            spacing: 8 * Theme.unit
            // in the order they were first opened would shuffle as they come to the front: a steady order, the bar's
            // ("Home" in front is the house's, never a tab of its own)
            model: root.tabs.filter(function (name) { return name !== "Home"; }).sort()
            // the tab in front is brought into view as it changes
            readonly property string frontName: root.homeInFront || root.tabs.length === 0 ? ""
                : root.tabs[root.tabs.length - 1]
            onFrontNameChanged: showFront()
            onCountChanged: showFront()
            function showFront() {
                var at = model.indexOf(frontName);
                if (at >= 0) {
                    positionViewAtIndex(at, ListView.Contain);
                }
            }
            delegate: Rectangle {
                readonly property bool front: tabList.frontName === modelData
                width: tabLabel.implicitWidth + 40 * Theme.unit
                height: tabRow.tabHeight
                radius: tabRow.tabRadius
                color: front || tabArea.pressed ? Theme.fill : "transparent"
                border.width: tabArea.containsMouse ? 2 * Theme.unit : 0
                border.color: Theme.tint
                Text {
                    id: tabLabel
                    anchors.centerIn: parent
                    text: root.labels[modelData] || modelData
                    textFormat: Text.PlainText
                    color: parent.front ? Theme.text : Theme.secondaryText
                    font.pixelSize: tabRow.tabText
                    font.weight: parent.front ? Font.DemiBold : Font.Normal
                }
                MouseArea {
                    id: tabArea
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: Panels.open(modelData)
                }
            }
        }

        // the close box: the screen put away. Drawn (two strokes) in the theme's colour: no picture to miss
        Rectangle {
            id: closeBox
            anchors { right: parent.right; rightMargin: 12 * Theme.unit; verticalCenter: parent.verticalCenter }
            width: Math.max(tabRow.tabHeight, tabRow.target)
            height: tabRow.tabHeight
            radius: tabRow.tabRadius
            color: closeArea.pressed ? Theme.fill : "transparent"
            border.width: closeArea.containsMouse ? 2 * Theme.unit : 0
            border.color: Theme.tint
            Repeater {
                model: [45, -45]
                delegate: Rectangle {
                    anchors.centerIn: parent
                    width: 22 * Theme.unit
                    height: Math.max(2, 2.5 * Theme.unit)
                    radius: height / 2
                    rotation: modelData
                    antialiasing: true
                    color: Theme.secondaryText
                }
            }
            MouseArea {
                id: closeArea
                anchors.centerIn: parent
                width: Math.max(parent.width, tabRow.target)
                height: Math.max(parent.height, tabRow.target)
                hoverEnabled: true
                onClicked: root.closeWanted()
            }
        }
    }

    // the surface's pixels per layout pixel: vr sizes the surface from its own degrees-per-pixel number, the panels are
    // laid out in their own pixels (Panels.screenSlotSize), so a page is laid out at its size and drawn this much bigger
    property real pageScale: 1
    // the room a page leaves under its last row for the keyboard button (panel/Page.qml reads it): the button and
    // its margin above and below; none where there is no button
    // how much of this slot the keyboard panel hides from the visitor's head, from the bottom edge, in the layout
    // units of Panels.screenSlotSize (vr's VrScreen sets it at the keyboard's raise, at the end of a drag and at its
    // lower; 0 when nothing is hidden). panel/Page.qml reads it and keeps the box being typed in above that line.
    property real coveredBelow: 0
    readonly property real pageEndRoom: hasTabs ? (52 + 2 * 14) * Theme.unit : 0
    function updateScale() {
        var layout = Panels.screenSlotSize(slot);
        var scale = layout.width > 0 ? Math.max(1, width / layout.width) : 1;
        if (scale !== pageScale) {
            pageScale = scale;
            content.layoutPages();
        }
    }
    onWidthChanged: updateScale()
    Connections {
        target: Panels
        function onScreenSlotSizeChanged(changed) {
            if (changed === root.slot) {
                root.updateScale();
            }
        }
    }

    Item {
        id: content
        objectName: "content"
        visible: !root.dialogOnly
        anchors { left: parent.left; right: parent.right; top: tabRow.bottom; bottom: parent.bottom }
        // a page in it is laid out at its own size and scaled up to fill it; Qt Quick text stays sharp scaled, and a
        // panel with a web view counter-scales it (its screenScale) so the page's picture has the pixels
        function layoutPages() {
            for (var i = 0; i < children.length; i++) {
                var page = children[i];
                // a panel's own "anchors.fill: parent" follows it here and would size it to the slot's pixels, over
                // the size below (every page then drawn too big and cut off at the right and bottom); its dock's view
                // sizes it again at home (SizeRootObjectToView), so the anchor isn't needed back
                page.anchors.fill = undefined;
                page.transformOrigin = Item.TopLeft;
                page.scale = root.pageScale;
                page.width = width / root.pageScale;
                page.height = height / root.pageScale;
                if (page.screenScale !== undefined) {
                    page.screenScale = root.pageScale;
                }
            }
        }
        onWidthChanged: layoutPages()
        onHeightChanged: layoutPages()
        onChildrenChanged: layoutPages()
    }

    // Home, over the pages' place, at the slot's scale; made the first time it is in front and kept (nothing is
    // loaded for it before, and nothing in it runs while it's hidden)
    Loader {
        id: homePage
        property bool wanted: false
        active: wanted
        visible: root.homeInFront && !root.dialogOnly
        x: content.x
        y: content.y
        width: content.width / root.pageScale
        height: content.height / root.pageScale
        scale: root.pageScale
        transformOrigin: Item.TopLeft
        source: "qrc:///qml/darkride/ScreenHome.qml"
        onLoaded: item.home = Qt.binding(function () { return root.home; })
    }
    onHomeInFrontChanged: {
        if (homeInFront) {
            homePage.wanted = true;
        }
    }

    // the keyboard button, bottom right of the middle slot: up or down by hand (mary's E21: 72 x 52, 14 from the
    // edges, tokens only; raised = the tint plate, which says the keyboard is up)
    Rectangle {
        id: keyboardButton
        Accessible.role: Accessible.Button
        Accessible.name: root.keyboardRaised ? "Hide keyboard" : "Show keyboard"
        visible: root.hasTabs
        z: 7
        anchors { right: parent.right; bottom: parent.bottom; margins: 14 * Theme.unit }
        width: 72 * Theme.unit
        height: 52 * Theme.unit
        radius: 14 * Theme.unit
        // mary (11-26): raised = the tintFill plate with a tintText icon; under the laser a tint ring and the plate
        // stays as it is; pressed = cardPressed
        color: keyboardArea.pressed ? Theme.cardPressed : root.keyboardRaised ? Theme.tintFill : Theme.fill
        border.width: keyboardArea.containsMouse ? 2 * Theme.unit : 0
        border.color: Theme.tint
        Image {
            id: keyboardIcon
            anchors.centerIn: parent
            width: 32 * Theme.unit
            height: 32 * Theme.unit
            sourceSize: Qt.size(128, 128)
            source: root.home ? root.home.icon("Keyboard", root.keyboardRaised && !keyboardArea.pressed ? Theme.tintText : Theme.text) : ""
            visible: status === Image.Ready
        }
        Text {
            // only if the picture fails
            visible: !keyboardIcon.visible
            anchors.centerIn: parent
            text: "Keys"
            textFormat: Text.PlainText
            color: root.keyboardRaised && !keyboardArea.pressed ? Theme.tintText : Theme.text
            font.pixelSize: 18 * Theme.unit
        }
        MouseArea {
            id: keyboardArea
            // at least 60 tall for the laser
            anchors.centerIn: parent
            width: parent.width
            height: Math.max(parent.height, 60 * Theme.unit)
            hoverEnabled: true
            onClicked: root.keyboardRaised = !root.keyboardRaised
        }
    }

    // the app's dialogs over the middle slot (OffscreenUi's dialog host while the screen is up), over everything in it,
    // at the slot's scale
    Item {
        id: dialogs
        objectName: "dialogs"
        visible: root.slot === "middle"
        z: 10
        width: parent.width / root.pageScale
        height: parent.height / root.pageScale
        scale: root.pageScale
        transformOrigin: Item.TopLeft
    }

    // the surface puts the item in its window after the item is made: Panels checks that window. A warm surface (vr
    // makes the slots' surfaces ahead and keeps them paused while the screen is hidden: context property
    // screenSlotWarm) doesn't announce itself; vr's VrScreen announces it as the screen shows
    readonly property bool warm: typeof screenSlotWarm !== "undefined" && !!screenSlotWarm
    readonly property bool inWindow: root.Window.window !== null
    onInWindowChanged: {
        if (inWindow) {
            updateScale();
            if (!warm) {
                Panels.screenSlotReady(slot, root);
            }
        }
    }
    Component.onCompleted: {
        if (inWindow) {
            updateScale();
            if (!warm) {
                Panels.screenSlotReady(slot, root);
            }
        }
    }

    // what a Web entity's surface asks of its QML: nothing to send, nothing loading to stop
    signal sendToScript(var message)
    function stop() {}
}
