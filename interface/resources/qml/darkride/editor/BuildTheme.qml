//
//  BuildTheme.qml
//  qml/darkride/editor
//
//  Build mode's look for the QML docks that sit beside the Inspector (the Code panel, the Make panel): the greys of
//  interface/resources/styles/editor.qss, so a QML dock and the Qt widgets beside it read as one tool (Caity 11-07
//  "ok as drawn" for Code; mary's team/mary/brand/make-panel/MAKE-PANEL-LOOK.md for Make). The QML panels outside
//  Build mode (Settings, Explore, People, Avatar) keep panel/Theme.qml.
//
//  Under a skin (ui/Skins.h) each colour becomes the skin's colour of the same role, as Editor::applyStyle does for
//  editor.qss (its skinRoleForColor table: keep the two alike), and follows the skin as it changes. A skin may set
//  only some roles; the others keep the greys here.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

pragma Singleton

import QtQuick
import DarkridePanels 1.0

QtObject {
    // the skin's colours, or none
    readonly property var skinColors: (PanelTheme.skin && PanelTheme.skin.colors) || {}
    // The skin's colour for a role, or Darkride's own. A skin may give a see-through colour (a separator, a field's
    // fill); here each is a whole surface, so it is laid over the skin's background (Editor.cpp's solidOver).
    function skinned(role, own) {
        var value = skinColors[role];
        if (value === undefined || value === "") {
            return own;
        }
        var color = Qt.darker(value, 1.0);     // the text as a colour (Qt 5 has no Qt.color)
        if (!color || !color.valid) {
            return own;
        }
        var under = Qt.darker(skinColors.background !== undefined ? skinColors.background : own, 1.0);
        if (color.a >= 1 || !under || !under.valid) {
            return color;
        }
        return Qt.rgba(color.r * color.a + under.r * (1 - color.a), color.g * color.a + under.g * (1 - color.a),
                       color.b * color.a + under.b * (1 - color.a), 1);
    }

    // the panel and its parts
    readonly property color panel: skinned("background", "#383838")
    readonly property color field: skinned("fill", "#2a2a2a")        // fields and insets
    readonly property color fieldEdge: skinned("separator", "#1f1f1f")
    readonly property color fieldPressed: skinned("fill", "#323232")
    readonly property color edge: skinned("separator", "#232323")         // lines between rows and parts
    readonly property color hover: skinned("cardPressed", "#474747")
    readonly property color selection: skinned("tint", "#2c5d87")    // editor.qss's selection and keyboard focus
    readonly property color sectionBar: skinned("card", "#3c3c3c")   // the Inspector's section header
    readonly property color button: skinned("cardPressed", "#505050")       // BuildButton, a toggle that is on
    readonly property color buttonHover: skinned("segmentThumb", "#5a5a5a")
    readonly property color buttonDisabled: skinned("cardPressed", "#424242")
    readonly property color rowHover: skinned("cardPressed", "#404040")     // a list's row under the pointer
    readonly property color inset: skinned("fill", "#313131")               // a strip set into the panel
    readonly property color radio: skinned("tint", "#067dff")               // a radio that is chosen
    readonly property color sectionLine: skinned("separator", "#2b2b2b")
    // an empty page (a sentence where content will be): under a skin it sits on the panel's background, as every
    // empty state does, so the sentence reads; Darkride's own keeps the field colour
    readonly property color emptyPage: skinned("background", "#2a2a2a")

    // text
    readonly property color text: skinned("text", "#d2d2d2")
    readonly property color strongText: skinned("text", "#e2e2e2")
    readonly property color brightText: skinned("text", "#e8e8e8")
    readonly property color icon: skinned("text", "#c8c8c8")                  // a small drawn icon
    readonly property color faintText: skinned("tertiaryText", "#7a7a7a")
    // a sentence on an empty page (emptyPage behind it): a skin's tertiary text is too faint to read there
    readonly property color emptyText: skinned("secondaryText", "#7a7a7a")
    readonly property color minorText: skinned("secondaryText", "#b8b8b8")    // a minor section's disclosure
    readonly property color accentText: skinned("tint", "#8fb6de")   // a mark or a small heading in blue (the Code list's script colour)
    readonly property color mutedText: skinned("secondaryText", "#8f8f8f")    // notes, waiting
    readonly property color dimText: skinned("tertiaryText", "#6a6a6a")      // disabled
    readonly property color running: skinned("on", "#5fb760")      // connected, running, a tick
    readonly property color problem: skinned("destructive", "#ff6b6b")      // problems, deletes

    // sizes, in pixels
    readonly property int textSize: 12
    readonly property int titleSize: 13
    readonly property int noteSize: 11
    readonly property int radius: 3
    readonly property int padding: 8
    readonly property string mono: Qt.platform.os === "osx" ? "Menlo" : Qt.platform.os === "windows" ? "Consolas" : "monospace"
}
