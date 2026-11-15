import QtQuick 2.5
import QtQuick.Effects
import TabletScriptingInterface 1.0
import DarkridePanels 1.0

Item {
    id: button

    property bool isTablet: false // is tablet
    readonly property int scale: isTablet ? 2 : 1 // make everything x time bigger

    readonly property int size: 48 * scale
    width: size
    height: size + (16 * scale) // text underneath

    // NOTE: These properties form part of the "TabletButtonProxy.ButtonProperties" type.
    // Keep the type's JSDoc up to date with any changes.
    // "libraries/ui/src/ui/TabletScriptingInterface.cpp"

    property color defaultCaptionColor: "#ffffff"
    property color captionColor: defaultCaptionColor
    property color backgroundColor: "#1d1f21"

    // a skin's bar button frame (SKINS.md "barButton", stage 2: "checked" while its app is open) and its text colour
    // on the floating bar; the tablet's buttons keep their own look
    readonly property var skinFrame: !isTablet && PanelTheme.skin && PanelTheme.skin.frames
        ? (PanelTheme.skin.frames.barButton || null) : null
    // the skin's text colour only where the skin draws behind the captions too (a "bar" or "barButton" frame): over
    // the bar's own dark ground, a light skin's dark text didn't show (10-25)
    readonly property bool skinDrawsBehind: !isTablet && !!PanelTheme.skin && !!PanelTheme.skin.frames
        && !!(PanelTheme.skin.frames.barButton || PanelTheme.skin.frames.bar)
    readonly property var skinText: skinDrawsBehind && PanelTheme.skin.colors ? PanelTheme.skin.colors.text : undefined

    property bool buttonEnabled: true
    property bool isActive: false
    property bool isEntered: false

    property int imageOffOut: 1
    property int imageOffIn: 3
    property int imageOnOut: 0
    property int imageOnIn: 2

    property string text: ""
    property string hoverText: button.text
    property string activeText: button.text
    property string activeHoverText: button.activeText

    property string icon: "icons/tablet-icons/blank.svg"
    property string hoverIcon: button.icon
    property string activeIcon: button.icon
    property string activeHoverIcon: button.activeIcon
    property int iconPadding: 8

    property int sortOrder: 100
    property int stableOrder: 0
    property var uuid;
    // a count waiting (the Chat button's unread mentions and direct messages): a red capsule at the top right
    property int badge: 0
    property bool muted: false   // the Audio button's microphone muted: the bar draws it red (BarButton.qml)

    signal clicked()

    // tablet only
    property bool inDebugMode: false // unused
    property var tabletRoot; 
    property var flickable: null // unused
    property var gridView: null 
    property int buttonIndex: -1 

    function changeProperty(key, value) {
        button[key] = value;
    }

    function urlHelper(src) {
        if (src.match(/\bhttp/) || src.match(/\bfile:/)) {
            return src;
        } else {
            return "qrc:///" + src;
        }
    }

    // function updateState() {
    //     if (buttonEnabled) {
    //         if (!button.isEntered && !button.isActive) {
    //             buttonState = imageOffOut;
    //         } else if (!button.isEntered && button.isActive) {
    //             buttonState = imageOnOut;
    //         } else if (button.isEntered && !button.isActive) {
    //             buttonState = imageOffIn;
    //         } else {
    //             buttonState = imageOnIn;
    //         }
    //     } else {
    //         buttonState = 0;
    //     }
    // }

    // onIsActiveChanged: updateState();
    // onButtonEnabledChanged: updateState();

    Timer {
        id: asyncClickSender
        interval: 10
        repeat: false
        running: false
        onTriggered: {
            button.clicked();
        }
    }

    MouseArea {
        id: mouseArea
        hoverEnabled: buttonEnabled
        anchors.fill: parent
        onClicked: {
            if (isTablet) {
                gridView.currentIndex = buttonIndex
                if (tabletRoot) {
                    Tablet.playSound(TabletEnums.ButtonClick);
                }
            }

            asyncClickSender.start();
        }
        onEntered: {
            if (isTablet) {
                gridView.currentIndex = buttonIndex
                Tablet.playSound(TabletEnums.ButtonHover);
            }

            button.isEntered = true;
            // updateState();
        }
        onExited: {
            button.isEntered = false;
            // updateState();
        }
    }

    // rounded icon mask
    Rectangle {
        id: roundedIconMask
        width: button.size
        height: button.size
        radius: isTablet ? 12 : 4
        visible: false
        // Qt 6: drawn only into its own layer, which the masks below read (MultiEffect's mask takes a layer or an image);
        // OpacityMask's look by MultiEffect's mask: threshold 0.5 with spread 1 keeps the soft edge pixels soft (the
        // defaults cut every mask pixel above 0 to fully shown). Smooth sampling, as OpacityMask read its mask: the active
        // state's smaller layers stretch this mask over themselves
        layer.enabled: true
        layer.smooth: true
    }

    // a skin's frame behind the whole button, icon and caption
    BorderImage {
        anchors.fill: parent
        visible: !!button.skinFrame
        source: !button.skinFrame ? ""
            : button.isActive && button.skinFrame.checked ? button.skinFrame.checked
            : button.isEntered && button.skinFrame.hover ? button.skinFrame.hover
            : button.skinFrame.source
        border.left: button.skinFrame ? button.skinFrame.slice[0] : 0
        border.top: button.skinFrame ? button.skinFrame.slice[1] : 0
        border.right: button.skinFrame ? button.skinFrame.slice[2] : 0
        border.bottom: button.skinFrame ? button.skinFrame.slice[3] : 0
    }

    // isactive background
    Rectangle {
        width: button.size
        height: button.size
        anchors.top: parent.top
        anchors.topMargin: 0
        anchors.horizontalCenter: parent.horizontalCenter
        
        color: Qt.rgba(0.6,0.6,0.6,0.6) // same as toolframedecoration handlecolor
        visible: isActive && !(button.skinFrame && button.skinFrame.checked)

        layer.enabled: true
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: roundedIconMask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
        }
    }

    readonly property int activePadding: 8 * scale
    readonly property int iconSize: (size - (iconPadding * 2 * scale)) 

    // icon background
    Rectangle {
        width: button.size - (!button.isActive ? 0 : button.activePadding)
        height: button.size - (!button.isActive ? 0 : button.activePadding)
        anchors.top: parent.top
        anchors.topMargin: 0 + (!button.isActive ? 0 : button.activePadding / 2)
        anchors.horizontalCenter: parent.horizontalCenter
        
        color: button.backgroundColor

        layer.enabled: true
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: roundedIconMask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
        }
    }

    // icon image
    Image {
        id: icon
        width: button.iconSize - (!button.isActive ? 0 : button.activePadding)
        height: button.iconSize - (!button.isActive ? 0 : button.activePadding)
        anchors.top: parent.top
        anchors.topMargin: (button.iconPadding * button.scale) + (!button.isActive ? 0 : button.activePadding / 2)
        anchors.horizontalCenter: parent.horizontalCenter
        
        smooth: true
        fillMode: Image.PreserveAspectFit
        source: urlHelper(
            button.isActive ? 
            (button.isEntered ? button.activeHoverIcon : button.activeIcon) :
            (button.isEntered ? button.hoverIcon : button.icon)
        )
        // svg antialiasing fix
        sourceSize.width: button.iconSize
        sourceSize.height: button.iconSize

        layer.enabled: iconPadding <= 0
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: roundedIconMask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
        }
    }

    // hover overlay
    Rectangle {
        width: button.size - (!button.isActive ? 0 : button.activePadding)
        height: button.size - (!button.isActive ? 0 : button.activePadding)
        anchors.top: parent.top
        anchors.topMargin: 0 + (!button.isActive ? 0 : button.activePadding / 2)
        anchors.horizontalCenter: parent.horizontalCenter
        
        color: Qt.rgba(1,1,1,0.2)
        visible: isEntered

        layer.enabled: true
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: roundedIconMask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
        }
    }

    // the count waiting, over the icon's top right corner, as the docked bar draws it (ui/SystemToolbar.cpp)
    Rectangle {
        visible: button.badge > 0
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.rightMargin: (button.width - button.size) / 2
        height: 18 * button.scale
        width: Math.max(height, badgeText.implicitWidth + 9 * button.scale)
        radius: height / 2
        color: "#ff3b30" // Apple's system red
        Text {
            id: badgeText
            anchors.centerIn: parent
            text: button.badge > 99 ? "99+" : button.badge
            color: "#ffffff"
            font.pixelSize: 12 * button.scale
            font.bold: true
        }
    }

    // caption
    Text {
        id: caption
        color: button.skinText !== undefined ? button.skinText : button.isActive ? "#fff" : captionColor
        text: (
            button.isActive ?
            (button.isEntered ? button.activeHoverText : button.activeText) :
            (button.isEntered ? button.hoverText : button.text)
        )
        font.family: "Roboto Condensed"
        font.pixelSize: isTablet ? 22 : 12
        anchors.bottom: parent.bottom
        anchors.bottomMargin: -1
        anchors.horizontalCenter: parent.horizontalCenter
        horizontalAlignment: Text.AlignHCenter
    }
}

