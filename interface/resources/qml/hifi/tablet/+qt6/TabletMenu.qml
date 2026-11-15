import QtQuick 2.5
import QtQuick.Effects   // Qt 6: MultiEffect (precompiled shaders), not Qt5Compat.GraphicalEffects; the Qt 5 file is beside this +qt6 folder
import QtQml 2.2


import "qrc:///qml/hifi/tablet"
import stylesUit 1.0
import "qrc:///qml/controls"
import "qrc:///qml/desktop" as VrDesktop

FocusScope {
    id: tabletMenu
    objectName: "tabletMenu"

    width: parent.width
    height: parent.height

    property var rootMenu: VrDesktop.VrMenuEntry { objectName:"rootMenu" }
    property var point: Qt.point(50, 50);
    TabletMenuStack { id: menuPopperUpper }
    property string subMenu: ""
    signal sendToScript(var message);

    HifiConstants { id: hifi }

    Rectangle {
        id: bgNavBar
        height: 90
        z: 1
        gradient: Gradient {
            GradientStop {
                position: 0
                color: "#2b2b2b"
            }

            GradientStop {
                position: 1
                color: "#1e1e1e"
            }
        }
        anchors.right: parent.right
        anchors.rightMargin: 0
        anchors.left: parent.left
        anchors.leftMargin: 0
        anchors.topMargin: 0
        anchors.top: parent.top

        HiFiGlyphs {
            id: menuRootIcon
            text: breadcrumbText.text !== "Menu" ? hifi.glyphs.backward : ""
            size: 72
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            width: breadcrumbText.text === "Menu" ? 32 : 50
            visible: breadcrumbText.text !== "Menu"

            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                onEntered: iconColorOverlay.color = "#1fc6a6";
                onExited: iconColorOverlay.color = "#34a2c7";
                onClicked: {
                    menuPopperUpper.closeLastMenu();
                    tabletRoot.playButtonClickSound();
                }
            }
        }

        // Qt 6: ColorOverlay's look, mix(source, colour, colour's alpha), by MultiEffect: contrast -1 then brightness 0.5 make
        // each source pixel white at its own alpha, colorization then mixes it toward the colour by the colour's alpha (exact for
        // white icons and opaque colours; editor-ui's test-kit/multieffect, 11-15); a transparent colour redraws the source, as before
        MultiEffect {
            id: iconColorOverlay
            property color color: "#34a2c7"
            anchors.fill: menuRootIcon
            source: menuRootIcon
            contrast: color.a > 0 ? -1.0 : 0.0
            brightness: color.a > 0 ? 0.5 : 0.0
            colorization: color.a
            colorizationColor: Qt.rgba(color.r, color.g, color.b, 1)
        }

        RobotoBold {
            id: breadcrumbText
            text: "Menu"
            size: 26
            color: "#e3e3e3"
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: menuRootIcon.right
            anchors.leftMargin: 15
        }
    }

    function pop() {
        menuPopperUpper.closeLastMenu();
    }

    function setRootMenu(rootMenu, subMenu) {
        tabletMenu.subMenu = subMenu;
        tabletMenu.rootMenu = rootMenu;
        buildMenu()
    }

    function buildMenu() {
        // Build submenu if specified.
        if (subMenu !== "") {
            var index = 0;
            var found = false;
            while (!found && index < rootMenu.items.length) {
                found = rootMenu.items[index].title === subMenu;
                if (!found) {
                    index += 1;
                }
            }
            subMenu = "";  // Continue with full menu after initially displaying submenu.
            if (found) {
                menuPopperUpper.popup(rootMenu.items[index].items);
                return;
            }
        }

        // Otherwise build whole menu.
        menuPopperUpper.popup(rootMenu.items);
    }
}
