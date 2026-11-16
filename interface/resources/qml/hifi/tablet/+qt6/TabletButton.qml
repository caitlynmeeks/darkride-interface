import QtQuick 2.0
import QtQuick.Effects
import TabletScriptingInterface 1.0

Item {
    id: tabletButton

    // NOTE: These properties form part of the "TabletButtonProxy.ButtonProperties" type.
    // Keep the type's JSDoc up to date with any changes.

    property color defaultCaptionColor: "#ffffff"
    property color captionColor: defaultCaptionColor

    property var uuid;
    property string icon: "icons/tablet-icons/edit-i.svg"
    property string hoverIcon: tabletButton.icon
    property string activeIcon: tabletButton.icon
    property string activeHoverIcon: tabletButton.activeIcon
    property string text: "EDIT"
    property string hoverText: tabletButton.text
    property string activeText: tabletButton.text
    property string activeHoverText: tabletButton.activeText
    property bool isActive: false
    property bool inDebugMode: false  // tablet only
    property bool isEntered: false
    property double sortOrder: 100
    property int stableOrder: 0
    property int badge: 0  // a count waiting (the Chat button's unread messages), as hifi/toolbars/ToolbarButton.qml
    property bool muted: false   // the Audio button's microphone muted (the bar draws it red; the tablet, its own icon)
    property var tabletRoot;  // tablet only
    property var flickable: null  // tablet only
    property var gridView: null  // tablet only

    property int buttonIndex: -1  // tablet only

    width: 129
    height: 129

    signal clicked()

    Connections {
        target: flickable
        function onMovingChanged() {
            //when flick/move started, and hover is on, clean hove state
            if (flickable.moving && tabletButton.state.indexOf("hover") !== -1) {
                tabletButton.state = (tabletButton.isActive) ? "active state" : "base state";
            }
        }
    }

    function changeProperty(key, value) {
        tabletButton[key] = value;
    }

    onIsActiveChanged: {
        if (tabletButton.isEntered) {
            tabletButton.state = (tabletButton.isActive) ? "hover active state" : "hover state";
        } else {
            tabletButton.state = (tabletButton.isActive) ? "active state" : "base state";
        }
    }

    Rectangle {
        id: buttonBg
        color: "#000000"
        opacity: 0.1
        radius: 8
        anchors.right: parent.right
        anchors.rightMargin: 0
        anchors.left: parent.left
        anchors.leftMargin: 0
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 0
        anchors.top: parent.top
        anchors.topMargin: 0
    }

    Rectangle {
        id: buttonOutline
        color: "#00000000"
        opacity: 0.2
        radius: 8
        z: 1
        border.width: 2
        border.color: "#ffffff"
        anchors.right: parent.right
        anchors.rightMargin: 0
        anchors.left: parent.left
        anchors.leftMargin: 0
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 0
        anchors.top: parent.top
        anchors.topMargin: 0
    }

    // Qt 6: DropShadow's white glow by MultiEffect's shadow (the states below show it); blurMax 48 with shadowBlur 0.7 is
    // the closest match to radius 20 in editor-ui's picture kit (test-kit/multieffect run3.sh, 11-16)
    MultiEffect {
        id: glow
        visible: false
        anchors.fill: parent
        source: buttonOutline
        z: -1
        shadowEnabled: true
        shadowColor: "#ffffff"
        shadowHorizontalOffset: 0
        shadowVerticalOffset: 0
        shadowBlur: 0.7
        blurMax: 48
        blurMultiplier: 0
        autoPaddingEnabled: true
    }

    function urlHelper(src) {
        if (src.match(/\bhttp/) || src.match(/\bfile:/)) {
            return src;
        } else {
            return "qrc:///" + src;
        }
    }

    Image {
        id: icon
        width: 50
        height: 50
        anchors.bottom: text.top
        anchors.bottomMargin: 5
        anchors.horizontalCenter: parent.horizontalCenter
        fillMode: Image.Stretch
        source: tabletButton.urlHelper(tabletButton.icon)
    }

    // the count waiting, over the icon's top right corner
    Rectangle {
        visible: tabletButton.badge > 0
        z: 2
        anchors.verticalCenter: icon.top
        anchors.horizontalCenter: icon.right
        height: 30
        width: Math.max(height, badgeText.implicitWidth + 14)
        radius: height / 2
        color: "#ff3b30" // Apple's system red
        Text {
            id: badgeText
            anchors.centerIn: parent
            text: tabletButton.badge > 99 ? "99+" : tabletButton.badge
            color: "#ffffff"
            font.pixelSize: 18
            font.bold: true
        }
    }

    Text {
        id: text
        color: captionColor
        text: tabletButton.text
        font.bold: true
        font.pixelSize: 18
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        anchors.horizontalCenter: parent.horizontalCenter
        horizontalAlignment: Text.AlignHCenter
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        enabled: true
        preventStealing: false
        onClicked: {
            gridView.currentIndex = buttonIndex

            if (tabletButton.inDebugMode) {
                if (tabletButton.isActive) {
                    tabletButton.isActive = false;
                } else {
                    tabletButton.isActive = true;
                }
            }

            tabletButton.clicked();
            if (tabletRoot) {
                Tablet.playSound(TabletEnums.ButtonClick);
            }
        }

        onEntered: {
            gridView.currentIndex = buttonIndex
            tabletButton.isEntered = true;
            Tablet.playSound(TabletEnums.ButtonHover);

            if (tabletButton.isActive) {
                tabletButton.state = "hover active state";
            } else {
                tabletButton.state = "hover state";
            }
        }
        onExited: {
            tabletButton.isEntered = false;
            if (tabletButton.isActive) {
                tabletButton.state = "active state";
            } else {
                tabletButton.state = "base state";
            }
        }
    }

    states: [
        State {
            name: "hover state"

            PropertyChanges {
                target: buttonOutline
                border.color: "#1fc6a6"
                opacity: 1
            }

            PropertyChanges {
                target: glow
                visible: true
            }

            PropertyChanges {
                target: text
                color: captionColor
                text: tabletButton.hoverText
            }

            PropertyChanges {
                target: icon
                source: tabletButton.urlHelper(tabletButton.hoverIcon)
            }
        },
        State {
            name: "active state"

            PropertyChanges {
                target: buttonOutline
                border.color: "#1fc6a6"
                opacity: 1
            }

            PropertyChanges {
                target: buttonBg
                color: "#1fc6a6"
                opacity: 1
            }

            PropertyChanges {
                target: text
                color: captionColor !== defaultCaptionColor ? captionColor : "#333333"
                text: tabletButton.activeText
            }

            PropertyChanges {
                target: icon
                source: tabletButton.urlHelper(tabletButton.activeIcon)
            }
        },
        State {
            name: "hover active state"

            PropertyChanges {
                target: glow
                visible: true
            }

            PropertyChanges {
                target: buttonOutline
                border.color: "#ffffff"
                opacity: 1
            }

            PropertyChanges {
                target: buttonBg
                color: "#1fc6a6"
                opacity: 1
            }

            PropertyChanges {
                target: text
                color: captionColor !== defaultCaptionColor ? captionColor : "#333333"
                text: tabletButton.activeHoverText
            }

            PropertyChanges {
                target: icon
                source: tabletButton.urlHelper(tabletButton.activeHoverIcon)
            }
        }
    ]
}


