import QtQuick 2.3
import QtQuick.Effects   // Qt 6: MultiEffect (precompiled shaders), not Qt5Compat.GraphicalEffects; the Qt 5 file is beside this +qt6 folder

import "qrc:///qml/hifi/overlays"

Overlay {
    id: root

    AnimatedImage {
        id: image
        property bool scaleFix: true
        property real xStart: 0
        property real yStart: 0
        property real xSize: 0
        property real ySize: 0
        property real imageScale: 1.0
        property var resizer: Timer {
            interval: 50
            repeat: false
            running: false
            onTriggered: {
               recalculateMargins();
            }
        }

        onSourceSizeChanged: {
            if (sourceSize.width !== 0 && sourceSize.height !== 0 && progress === 1.0 && scaleFix) {
                scaleFix = false;
                resizer.start();
            }
        }

        anchors.fill: parent
    }

    function recalculateMargins() {
        if (image.xSize === 0) {
            image.xSize = image.sourceSize.width - image.xStart;
        }
        if (image.ySize === 0) {
            image.ySize = image.sourceSize.height - image.yStart;
        }

        image.anchors.leftMargin = -image.xStart * root.width / image.xSize;
        image.anchors.topMargin = -image.yStart * root.height / image.ySize;
        image.anchors.rightMargin = (image.xStart + image.xSize - image.sourceSize.width) * root.width / image.xSize;
        image.anchors.bottomMargin = (image.yStart + image.ySize - image.sourceSize.height) * root.height / image.ySize;
    }

    // Qt 6: ColorOverlay's look, mix(source, colour, colour's alpha), by MultiEffect: contrast -1 then brightness 0.5 make
    // each source pixel white at its own alpha, colorization then mixes it toward the colour by the colour's alpha (exact for
    // white icons and opaque colours; editor-ui's test-kit/multieffect, 11-15); a transparent colour redraws the source, as before
    MultiEffect {
        id: color
        property color color: "transparent"   // ColorOverlay's default: nothing drawn until a script sets one
        anchors.fill: image
        source: image
        // the image is drawn underneath too: a colour with alpha is the full tint at that opacity over it (exact inside
        // the image, its soft edges a little different: no single MultiEffect mixes toward the image's own colours; at most
        // 32 levels on a soft white image, only for a half-transparent colour; mary chose this over the five tints' recipe,
        // which flattens a two-tone image, 11-16)
        contrast: color.color.a > 0 ? -1.0 : 0.0
        brightness: color.color.a > 0 ? 0.5 : 0.0
        colorization: color.color.a > 0 ? 1.0 : 0.0
        colorizationColor: Qt.rgba(color.color.r, color.color.g, color.color.b, 1)   // id color, its property color
        opacity: color.color.a > 0 ? color.color.a : 1.0
    }

    function updateSubImage(subImage) {
        var keys = Object.keys(subImage);
        for (var i = 0; i < keys.length; ++i) {
            var key = keys[i];
            var value = subImage[key];
            switch (key) {
                case "x": image.xStart = value; break;
                case "y": image.yStart = value; break;
                case "width": image.xSize = value; break;
                case "height": image.ySize = value; break;
            }
        }
        recalculateMargins();
    }

    function updatePropertiesFromScript(properties) {
        var keys = Object.keys(properties);
        for (var i = 0; i < keys.length; ++i) {
            var key = keys[i];
            var value = properties[key];
            switch (key) {
                case "height": root.height = value; break;
                case "width": root.width = value; break;
                case "x": root.x = value; break;
                case "y": root.y = value; break;
                case "visible": root.visible = value; break;
                case "alpha": root.opacity = value; break;
                case "imageURL": image.source = value; break;
                case "subImage": updateSubImage(value); break;
                case "color": color.color = Qt.rgba(value.red / 255, value.green / 255, value.blue / 255, root.opacity); break;
                case "bounds": break; // The bounds property is handled in C++.
                default: console.log("OVERLAY Unhandled image property " + key);
            }
        }
    }
}

