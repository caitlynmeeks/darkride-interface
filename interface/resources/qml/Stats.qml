// FROZEN: DARKRIDE VEHICLE PATH (2026-10-31). DO NOT EDIT WITHOUT THE MASTER PLAN.
// Frozen here: the "Frame trace" box (root.frameTraceLines, the frame trace's live columns) only; the values
// behind the other lines are Stats.cpp's (see its note). The rest of this file is not frozen.
// This code is tuned to the millisecond. The monorail, karts and every ride depend on it, and small "harmless"
// changes here have broken the ride before (strobing, judder, frame drops). Before changing anything frozen:
//   1. the physics, performance and rendering owners work on it together, all three on Claude Fable (not a
//      lighter model), with one written master plan agreed before any code;
//   2. run the full vehicle check (team/VEHICLE-PERFORMANCE.md), ending with Caity's own ride at the display's
//      real rate in a heavy world;
//   3. release merges it only as checked.
// When unsure whether a change counts, it counts.
//
import Hifi 1.0 as Hifi
import QtQuick 2.3
import '.'

Item {
    id: stats

    anchors.leftMargin: 300
    objectName: "StatsItem"
    property int modality: Qt.NonModal
    // the boxes' size as drawn (row.fit: shrunk only when nothing else makes them fit the view)
    implicitHeight: row.implicitHeight * row.fit
    implicitWidth: row.implicitWidth * row.fit

    // The mic badge (AvatarInputsBar.qml: "Muted", "Hold T to talk", at the view's top left, draggable) is drawn over
    // Stats: when the boxes' left edge would sit under it, they start just below it (qa 11-07: "Muted" covered the
    // first box's top lines). Its widest is "Hold T to talk", about 5.5 times its height: that much is kept clear
    // whatever it shows now, so the boxes don't move as the person starts and stops talking. A badge dragged down the
    // view is clear of the boxes' top and leaves them where they are. This follows the badge's place and size and
    // the boxes' (never every frame); y and the room below follow it.
    property Item inputsBar: null
    readonly property real clearTop: {
        var bar = inputsBar;
        if (!bar || !bar.visible || !parent || bar.y > parent.height / 4) {
            return 0;
        }
        // the boxes' left edge at full size: a centred line, or near the view's left edge once they're in columns
        var left = row.columns ? 0 : (parent.width - row.oneLine) / 2;
        return left < bar.x + bar.height * 6 ? Math.ceil(bar.y + bar.height + 6) : 0;
    }
    y: clearTop
    // centred on the view, on whole pixels; boxes wider than the view even at half size keep their left edge (the
    // first box, the one docked panels cut off) and lose the right, never both sides
    x: parent ? Math.max(0, Math.floor((parent.width - width) / 2)) : 0

    function findInputsBar() {
        if (inputsBar || !parent) {
            return;
        }
        var items = parent.children;
        for (var i = 0; i < items.length; i++) {
            if (items[i].objectName === "AvatarInputsBar") {
                inputsBar = items[i];
                return;
            }
        }
    }

    Component.onCompleted: {
        stats.parentChanged.connect(fill);
        fill();
    }
    Component.onDestruction: {
        stats.parentChanged.disconnect(fill);
        if (watched) {
            watched.childrenChanged.disconnect(findInputsBar);
        }
    }
    // the overlay whose items are searched for the badge (made before or after Stats)
    property Item watched: null

    function fill() {
        if (watched !== parent) {
            if (watched) {
                watched.childrenChanged.disconnect(findInputsBar);
            }
            watched = parent;
            inputsBar = null;
            if (watched) {
                watched.childrenChanged.connect(findInputsBar);
            }
        }
        findInputsBar();
    }

    Hifi.Stats {
        id: root
        objectName: "Stats"
        implicitHeight: row.height
        implicitWidth: row.width

        expanded: true

        // The overlay is centred, so a box that narrowed as its numbers changed width would shift everything sideways
        // (Caity 10-28: it "judders as it updates"). Each box keeps its widest width; showing fewer lines lets them
        // narrow again, once the columns have laid out.
        onExpandedChanged: narrowAgain.restart()
        Timer {
            id: narrowAgain
            interval: 100
            onTriggered: {
                generalCol.widest = generalCol.width;
                pingCol.widest = pingCol.width;
                geoCol.widest = geoCol.width;
                octreeCol.widest = octreeCol.width;
                traceCol.widest = traceCol.width;
            }
        }

        // at the outer item's left edge, which is centred on the view or at its left edge (the outer item is as wide
        // as the boxes are drawn), scaled from the top left
        anchors.left: parent.left
        transformOrigin: Item.TopLeft
        scale: row.fit
        readonly property string bgColor: "#AA111111"

        // Every line inside the 3D view (Caity 11-07, via qa: docked panels cut the first box off). While the boxes fit
        // in one line, one centred line, as before. When docked panels leave the view narrower than that line, columns
        // as tall as the view, read top to bottom, then left to right. Only if even those don't fit, all of it drawn
        // smaller, just enough (down to half size). All of this follows the boxes' sizes, which change only when a
        // box's widest text grows, a line appears or Stats folds or unfolds, and the view's size: never every frame or
        // every update.
        Flow {
            id: row
            spacing: 8
            readonly property real room: stats.parent ? stats.parent.width : 0
            // the view's height below the mic badge, when the boxes start below it (stats.clearTop)
            readonly property real roomHeight: stats.parent ? Math.max(0, stats.parent.height - stats.clearTop) : 0
            // whether to go to columns: the width alone decides it (clearTop follows it)
            readonly property bool columns: room > 0 && stats.parent.height > 0 && oneLine > room
            // never smaller than half size, where it stops being readable: a view too small even for that keeps the
            // left edge and loses the right or the bottom
            readonly property real fit: room > 0 && roomHeight > 0 && implicitWidth > 0 && implicitHeight > 0 ?
                Math.max(0.5, Math.min(1, room / implicitWidth, roomHeight / implicitHeight)) : 1
            readonly property real oneLine: {
                var line = 0;
                var shown = 0;
                for (var i = 0; i < children.length; i++) {
                    if (children[i].visible) {
                        line += children[i].width;
                        shown++;
                    }
                }
                // rounded up, so a line that fits exactly never wraps by a rounding error
                return Math.ceil(line + spacing * Math.max(0, shown - 1));
            }
            flow: columns ? Flow.TopToBottom : Flow.LeftToRight
            width: columns ? implicitWidth : oneLine
            height: columns ? roomHeight : implicitHeight
            Rectangle {
                width: generalCol.widest + 8;
                height: generalCol.height + 8;
                color: root.bgColor;

                MouseArea {
                    anchors.fill: parent
                    onClicked: { root.expanded = !root.expanded; }
                    hoverEnabled: true
                }

                Column {
                    id: generalCol
                    property real widest: 0   // see narrowAgain
                    onWidthChanged: widest = Math.max(widest, width)
                    spacing: 4; x: 4; y: 4;
                    StatText {
                        text: "Servers: " + root.serverCount
                    }
                    StatText {
                        text: "Avatars: " + root.avatarCount
                    }
                    StatText {
                        visible: true
                        text: "Refresh: " + root.refreshRateRegime + " - " + root.refreshRateTarget
                    }
                    StatText {
                        visible: root.expanded
                        text:"    " + root.refreshRateMode + " - " + root.uxMode;
                    }
                    StatText {                        
                        text: "Bypass Priority Sorting: " + root.bypassPrioritySorting;
                    }
                    StatText {
                        visible: root.expanded
                        text: "Camera vs vehicle: step in the car max " + root.cameraRideStepMaxMm.toFixed(1) + " mm (last second); world step min/max " + root.cameraStepMinMm.toFixed(1) + "/" + root.cameraStepMaxMm.toFixed(1) + " mm"
                    }
                    StatText {
                        text: "Game Loop Rate (CPU): " + root.gameLoopRate
                    }
                    StatText {
                        visible: root.expanded
                        text: root.gameUpdateStats
                    }
                    StatText {
                        text: "Render Rate (FPS): " + root.renderrate.toFixed(2);
                    }
                    StatText {
                        text: "Present Rate (FPS): " + root.presentrate.toFixed(2);
                    }
                    StatText {
                        visible: root.expanded
                        text: "    Present New Rate: " + root.presentnewrate.toFixed(2);
                    }
                    StatText {
                        visible: root.expanded
                        text: "    Present Drop Rate: " + root.presentdroprate.toFixed(2);
                    }
                    StatText {
                        text: "Stutter Rate: " + root.stutterrate.toFixed(3);
                        visible: root.stutterrate != -1;
                    }
                    StatText {
                        text: "Missed Frame Count: " + root.appdropped;
                        visible: root.appdropped > 0;
                    }
                    StatText {
                        text: "Long Render Count: " + root.longrenders;
                        visible: root.longrenders > 0;
                    }
                    StatText {
                        text: "Long Submit Count: " + root.longsubmits;
                        visible: root.longsubmits > 0;
                    }
                    StatText {
                        text: "Long Frame Count: " + root.longframes;
                        visible: root.longframes > 0;
                    }
                    StatText {
                        text: "Packets In/Out: " + root.packetInCount + "/" + root.packetOutCount
                    }
                    StatText {
                        text: "Mbps In/Out: " + root.mbpsIn.toFixed(2) + "/" + root.mbpsOut.toFixed(2)
                    }
                    StatText {
                        visible: root.expanded
                        text: "Asset Mbps In/Out: " + root.assetMbpsIn.toFixed(2) + "/" + root.assetMbpsOut.toFixed(2)
                    }
                    StatText {
                        visible: root.expanded
                        text: "Avatars Updated: " + root.updatedAvatarCount
                    }
                    StatText {
                        visible: root.expanded
                        text: "Heroes Count/Updated: " + root.heroAvatarCount + "/" + root.updatedHeroAvatarCount
                    }
                    StatText {
                        visible: root.expanded
                        text: "Avatars NOT Updated: " + root.notUpdatedAvatarCount
                    }
                    StatText {
                        visible: root.expanded
                        text: "Total picks:\n    " +
                                    root.stylusPicksCount + " styluses\n    " +
                                    root.rayPicksCount + " rays\n    " +
                                    root.parabolaPicksCount + " parabolas\n    " +
                                    root.collisionPicksCount + " colliders"
                    }
                    StatText {
                        visible: root.expanded
                        text: "Intersection calls: Entities/Avatars/HUD\n    " +
                                    "Styluses:\t" + root.stylusPicksUpdated.x + "/" + root.stylusPicksUpdated.y + "/" + root.stylusPicksUpdated.z + "\n    " +
                                    "Rays:\t" + root.rayPicksUpdated.x + "/" + root.rayPicksUpdated.y + "/" + root.rayPicksUpdated.z + "\n    " +
                                    "Parabolas:\t" + root.parabolaPicksUpdated.x + "/" + root.parabolaPicksUpdated.y + "/" + root.parabolaPicksUpdated.z + "\n    " +
                                    "Colliders:\t" + root.collisionPicksUpdated.x + "/" + root.collisionPicksUpdated.y + "/" + root.collisionPicksUpdated.z
                    }
                    StatText {
                        visible: { root.eventQueueDebuggingOn && root.expanded }
                        text: { if (root.eventQueueDebuggingOn) {
                                    return "Event Queue Depth\n    " +
                                        "Main:\t" + root.mainThreadQueueDepth + "\n" +
                                        "NodeList:\t" + root.nodeListThreadQueueDepth;
                                } else {
                                    return "";
                                }
                            }
                    }
                }
            }

            Rectangle {
                width: pingCol.widest + 8
                height: pingCol.height + 8
                color: root.bgColor;
                visible: root.audioPing != -2
                MouseArea {
                    anchors.fill: parent
                    onClicked: { root.expanded = !root.expanded; }
                    hoverEnabled: true
                }
                Column {
                    id: pingCol
                    property real widest: 0   // see narrowAgain
                    onWidthChanged: widest = Math.max(widest, width)
                    spacing: 4; x: 4; y: 4;
                    StatText {
                        text: "Audio ping/loss: " + root.audioPing + "/" + root.audioPacketLoss + "%"
                    }
                    StatText {
                        text: "Avatar ping: " + root.avatarPing
                    }
                    StatText {
                        text: "Entities avg ping: " + root.entitiesPing
                    }
                    StatText {
                        text: "Asset ping: " + root.assetPing
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Messages max ping: " + root.messagePing
                    }
                }
            }

            Rectangle {
                width: geoCol.widest + 8
                height: geoCol.height + 8
                color: root.bgColor;
                MouseArea {
                    anchors.fill: parent
                    onClicked: { root.expanded = !root.expanded; }
                    hoverEnabled: true
                }
                Column {
                    id: geoCol
                    property real widest: 0   // see narrowAgain
                    onWidthChanged: widest = Math.max(widest, width)
                    spacing: 4; x: 4; y: 4;
                    StatText {
                        text: "Position: " + root.position.x.toFixed(1) + ", " +
                            root.position.y.toFixed(1) + ", " + root.position.z.toFixed(1)
                    }
                    StatText {
                        text: "Speed: " + root.speed.toFixed(1)
                    }
                    StatText {
                        text: "Yaw: " + root.yaw.toFixed(1)
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Avatar Mixer In: " + root.avatarMixerInKbps + " kbps, " +
                            root.avatarMixerInPps + " pps";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Avatar Mixer Out: " + root.avatarMixerOutKbps + " kbps, " +
                            root.avatarMixerOutPps + " pps, " +
                            root.myAvatarSendRate.toFixed(2) + " hz";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Audio Mixer In: " + root.audioMixerInKbps + " kbps, " +
                            root.audioMixerInPps + " pps";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Audio Mixer Out: " + root.audioMixerOutKbps + " kbps, " +
                        root.audioMixerOutPps + " pps";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Audio In Audio: " + root.audioInboundPPS + " pps, " +
                            "Silent: " + root.audioSilentInboundPPS + " pps";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Audio Out Mic: " + root.audioOutboundPPS + " pps, " +
                            "Silent: " + root.audioSilentOutboundPPS + " pps";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Audio Codec: " + root.audioCodec + ", Noise Gate: " +
                            root.audioNoiseGate;
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Injectors (Local/NonLocal): " + root.audioInjectors.x + "/" + root.audioInjectors.y;
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Entity Servers In: " + root.entityPacketsInKbps + " kbps";
                    }
                    StatText {
                        visible: !root.expanded
                        text: "Octree Elements Server: " + root.serverElements +
                            " Local: " + root.localElements;
                    }
                    StatText {
                        visible: root.expanded
                        text: "Octree Sending Mode: " + root.sendingMode;
                    }
                    StatText {
                        visible: root.expanded
                        text: "Octree Packets to Process: " + root.packetStats;
                    }
                    StatText {
                        visible: root.expanded
                        text: "Octree Elements - ";
                    }
                    StatText {
                        visible: root.expanded
                        text: "\tServer: " + root.serverElements +
                            " Internal: " + root.serverInternal +
                            " Leaves: " + root.serverLeaves;
                    }
                    StatText {
                        visible: root.expanded
                        text: "\tLocal: " + root.localElements +
                            " Internal: " + root.localInternal +
                            " Leaves: " + root.localLeaves;
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Downloads: " + root.downloads + "/" + root.downloadLimit +
                              ", Pending: " + root.downloadsPending;
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Processing: " + root.processing +
                              ", Pending: " + root.processingPending;
                    }
                    StatText {
                        visible: root.expanded && root.downloadUrls.length > 0;
                        text: "Download URLs:"
                    }
                    ListView {
                        width: geoCol.width
                        height: root.downloadUrls.length * 15

                        visible: root.expanded && root.downloadUrls.length > 0;

                        model: root.downloadUrls
                        delegate: StatText {
                            visible: root.expanded;
                            text: modelData.length > 30
                                ?  modelData.substring(0, 5) + "..." + modelData.substring(modelData.length - 22)
                                : modelData
                        }
                    }
                }
            }
            Rectangle {
                width: octreeCol.widest + 8
                height: octreeCol.height + 8
                color: root.bgColor;
                MouseArea {
                    anchors.fill: parent
                    onClicked: { root.expanded = !root.expanded; }
                    hoverEnabled: true
                }
                Column {
                    id: octreeCol
                    property real widest: 0   // see narrowAgain
                    onWidthChanged: widest = Math.max(widest, width)
                    spacing: 4; x: 4; y: 4;
                    StatText {
                        text: "Engine: " + root.engineFrameTime.toFixed(1) + " ms"
                    }
                    StatText {
                        text: "Batch: " + root.batchFrameTime.toFixed(1) + " ms"
                    }
                    StatText {
                        text: "GPU: " + root.gpuFrameTime.toFixed(1) + " ms"
                    }                    
                    StatText {
                        text: "GPU (Per pixel): " + root.gpuFrameTimePerPixel.toFixed(1) + " ns/pp"
                    }                    
                    StatText {
                        text: "GPU frame size: " + root.gpuFrameSize.x.toFixed(0) + " x " + root.gpuFrameSize.y.toFixed(0)
                    }
                    StatText {
                        text: "LOD Target: " + root.lodTargetFramerate + " Hz Angle: " + root.lodAngle + " deg"
                    }
                    StatText {
                        text: "Drawcalls: " + root.drawcalls
                    }
                    StatText {
                        text: "Triangles: " + root.triangles +
                            " / Material Switches: " + root.materialSwitches
                    }
                    StatText {
                        visible: root.expanded;
                        text: "GPU Free Memory: " + root.gpuFreeMemory + " MB";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "GPU Textures: ";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "  Count: " + root.gpuTextures;
                    }
                    StatText {
                        visible: root.expanded;
                        text: "  Pressure State: " + root.gpuTextureMemoryPressureState;
                    }
                    StatText {
                        visible: root.expanded;
                        property bool showIdeal: (root.gpuTextureResourceIdealMemory != root.gpuTextureResourceMemory);
                        text: "  Resource Allocated " + (showIdeal ? "(Ideal)" : "") + " / Populated / Pending: ";
                    }
                    StatText {
                        visible: root.expanded;
                        property bool showIdeal: (root.gpuTextureResourceIdealMemory != root.gpuTextureResourceMemory);
                        text: "       " + root.gpuTextureResourceMemory + (showIdeal ? ("(" +  root.gpuTextureResourceIdealMemory + ")") : "") + " / " + root.gpuTextureResourcePopulatedMemory + " / " + root.texturePendingTransfers + " MB";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "  Resident Memory: " + root.gpuTextureResidentMemory + " MB";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "  Framebuffer Memory: " + root.gpuTextureFramebufferMemory + " MB";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "  External Memory: " + root.gpuTextureExternalMemory + " MB";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "GPU Buffers: "
                    }
                    StatText {
                        visible: root.expanded;
                        text: "  Count: " + root.gpuBuffers;
                    }
                    StatText {
                        visible: root.expanded;
                        text: "  Memory: " + root.gpuBufferMemory + " MB";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "GL Swapchain Memory: " + root.glContextSwapchainMemory + " MB";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "QML Texture Memory: " + root.qmlTextureMemory + " MB";
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Items rendered / considered: " +
                            root.itemRendered + " / " + root.itemConsidered;
                    }
                    StatText {
                        visible: root.expanded;
                        text: " out of view: " + root.itemOutOfView +
                            " too small: " + root.itemTooSmall;
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Shadows rendered / considered: " +
                            root.shadowRendered + " / " + root.shadowConsidered;
                    }
                    StatText {
                        visible: root.expanded;
                        text: " out of view: " + root.shadowOutOfView +
                            " too small: " + root.shadowTooSmall;
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Light shadow maps drawn / lit: " +
                            root.localShadowMapsDrawn + " / " + root.localShadowMaps +
                            ", static redrawn: " + root.localShadowStaticMapsDrawn;
                    }
                    StatText {
                        visible: root.expanded;
                        text: "Mirrors drawn: " + root.mirrorsDrawn + ", pixels: " +
                            (root.mirrorPixels >= 1000000 ? (root.mirrorPixels / 1000000).toFixed(2) + " M"
                                                          : Math.round(root.mirrorPixels / 1000) + " k");
                    }
                    StatText {
                        visible: root.expanded
                        text: "LOD: " + root.lodStatus;
                    }
                    StatText {
                        visible: root.expanded
                        text: "Entity Updates: " + root.numEntityUpdates + " / " + root.numNeededEntityUpdates;
                    }
                }
            }

            // FROZEN (vehicle path): see the note at the top of this file.
            // The frame trace's columns, live (team/performance/INSTRUMENTS-PLAN.md item 1): shown while the trace is
            // on or holds records (Test.frameTrace, Developer > Recording Mode); an instrument's values appear here as
            // soon as its owner writes them, before it has Stats lines of its own. Collapsed: the heading only.
            Rectangle {
                width: traceCol.widest + 8
                height: traceCol.height + 8
                color: root.bgColor;
                visible: root.frameTraceLines.length > 0
                MouseArea {
                    anchors.fill: parent
                    onClicked: { root.expanded = !root.expanded; }
                    hoverEnabled: true
                }
                Column {
                    id: traceCol
                    property real widest: 0   // see narrowAgain
                    onWidthChanged: widest = Math.max(widest, width)
                    spacing: 4; x: 4; y: 4;
                    Repeater {
                        model: root.frameTraceLines
                        StatText {
                            visible: index === 0 || root.expanded
                            text: modelData
                        }
                    }
                }
            }
        }

        Rectangle {
            y: 250
            visible: root.timingExpanded
            width: perfText.width + 8
            height: perfText.height + 8
            color: root.bgColor;
            StatText {
                x: 4; y: 4
                id: perfText
                font.family: root.monospaceFont
                text: "------------------------------------------ Function " +
                    "--------------------------------------- --msecs- -calls--\n" +
                    root.timingStats;
            }
        }

        Connections {
            target: root.parent
            function onWidthChanged() {
                root.x = root.parent.width - root.width;
            }
        }
    }

}
