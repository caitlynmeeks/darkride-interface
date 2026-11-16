//
//  AlertShadow.qml
//  interface/resources/qml/dialogs/alert
//
//  Created on 2026-10-19 for Darkride's popups.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

import QtQuick 2.12
import QtQuick.Effects

// A desktop alert's window frame: no decoration, only the soft shadow that lifts the panel off the world behind it.
Item {
    anchors.fill: parent

    // Qt 6: RectangularGlow's look by RectangularShadow (a rounded rectangle's shadow drawn in one pass, no blur pass);
    // blur 40 with spread 4 is the closest match in editor-ui's picture kit (test-kit/multieffect run3.sh, 11-16)
    RectangularShadow {
        anchors.fill: parent
        anchors.topMargin: 16
        anchors.bottomMargin: -16
        radius: 12
        color: Qt.rgba(0, 0, 0, 0.5)
        blur: 40
        spread: 4
        cached: true
    }
}
