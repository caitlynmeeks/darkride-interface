"use strict";

//
//  emote.js
//  scripts/system/
//
//  Created by Brad Hefta-Gaub on 7 Jan 2018
//  Copyright 2018 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//
/* globals Script, Tablet */
/* eslint indent: ["error", 4, { "outerIIFEBody": 0 }] */

(function() { // BEGIN LOCAL_SCOPE


var EMOTE_ANIMATIONS = 
    ['Crying', 'Surprised', 'Dancing', 'Cheering', 'Waving', 'Fall', 'Pointing', 'Clapping', 'Sit1', 'Sit2', 'Sit3', 'Love'];
var ANIMATIONS = Array();

var eventMappingName = "io.highfidelity.away"; // restoreAnimation on hand controller button events, too
var eventMapping = Controller.newMapping(eventMappingName);

EMOTE_ANIMATIONS.forEach(function (name) {
    var animationURL = Script.resolvePath("assets/animations/" + name + ".fbx");
    var resource = AnimationCache.prefetch(animationURL);
    var animation = AnimationCache.getAnimation(animationURL);
    ANIMATIONS[name] = { url: animationURL, animation: animation, resource: resource};
});


// Darkride's own Emote panel (qml/darkride/EmotePanel.qml): on the desktop the tablet's window, in a headset the VR
// screen. It opens at once and loads nothing from outside (the web page it replaces fetched a font and jQuery from
// Google at every open)
var EMOTE_PANEL_URL = "qrc:///qml/darkride/EmotePanel.qml";
var emoteMessages = Script.require("/~/system/libraries/emoteMessages.js");
var EMOTE_LABEL = "Emote";
var EMOTE_APP_SORT_ORDER = 12;
var FPS = 60;
var MSEC_PER_SEC = 1000;
var FINISHED = 3; // see ScriptableResource::State

var onEmoteScreen = false;
var button;
var tablet = Tablet.getTablet("com.highfidelity.interface.tablet.system");
var activeTimer = false; // Used to cancel active timer if a user plays an animation while another animation is playing
var activeEmote = false; // To keep track of the currently playing emote

// Other scripts hear which emote this avatar plays: an AI resident's body reads it as body language (the Waving clip
// is a hand up for about a second, too short to read from the pose, and Dancing or Love have no one pose to read).
// {emote, seconds}: seconds is null for a sit, which holds until the user moves; {emote: null} when it stops early.
var EMOTE_CHANNEL = "tivoli.emote";
function announce(emoteName, seconds) {
    Messages.sendMessage(EMOTE_CHANNEL, JSON.stringify({ emote: emoteName, seconds: seconds }), false);
}

// The Eyes row: the gaze style the avatar wears, or "auto" (autoGaze.js: the eyes follow the owner's mood)
var autoGaze = Script.require("/~/system/libraries/autoGaze.js");
autoGaze.start();
function showGaze() {
    if (onEmoteScreen) {
        tablet.sendToQml({ type: "gaze", data: MyAvatar.gazeStyle, auto: autoGaze.isOn() });
    }
}

// The panel's button for a clip: the three sitting clips are its one Sit button
function buttonOf(clip) {
    return /^Sit\d$/.test(clip) ? "Sit" : clip;
}

// The panel marks the emote playing, until it ends, is stopped or the avatar moves out of a sit; null when none plays
function showPlaying() {
    if (onEmoteScreen) {
        tablet.sendToQml({ type: "playing", data: activeEmote ? buttonOf(activeEmote) : null });
    }
}

button = tablet.addButton({
    icon: "icons/tablet-icons/emote.svg",
    // activeIcon: "icons/tablet-icons/emote.svg",
    backgroundColor: "#4caf50", // green 500
    text: EMOTE_LABEL,
    sortOrder: EMOTE_APP_SORT_ORDER
});

function onClicked() {
    if (onEmoteScreen) {
        tablet.gotoHomeScreen();
    } else {
        tablet.loadQMLSource(EMOTE_PANEL_URL);
    }
}

// The Emote panel is shown when the tablet says so, by its exact address (never a prefix)
function onScreenChanged(type, url) {
    var wasShown = onEmoteScreen;
    onEmoteScreen = type === "QML" && url === EMOTE_PANEL_URL;
    button.editProperties({ isActive: onEmoteScreen });
    if (onEmoteScreen && !wasShown) {
        // the panel's own messages are connected only after it is made, so a "ready" it sent while being made is
        // never heard: it is told the gaze style and the emote playing now, when the tablet says it shows
        showGaze();
        showPlaying();
    }
}

// The Emote panel's messages. The tablet's QML messages reach every script listening, from whatever page it shows:
// only the Emote panel's own are heard, and only a message emoteMessages.js lets through, checked before anything
// changes (an unknown gaze style used to turn auto off before the style was refused)
function onPanelMessage(message) {
    if (!onEmoteScreen) {
        return;
    }
    var event = emoteMessages.check(message, MyAvatar.getGazeStyles());
    if (event === null) {
        return;
    }

    if (event.type === "ready") {
        // the panel marks the gaze style the avatar wears, auto, and the emote playing
        showGaze();
        showPlaying();
        return;
    }

    if (event.type === "gaze") {
        // one of the Eyes buttons: how the avatar's eyes behave, for everyone to see; a style picked by hand ends auto
        if (event.data === "auto") {
            autoGaze.setOn(!autoGaze.isOn());
        } else {
            autoGaze.setOn(false);
            MyAvatar.gazeStyle = event.data;
        }
        Script.setTimeout(showGaze, 50);
        return;
    }

    if (event.type === "click") {
        
        // Allow for a random sitting animation when a user selects sit
        var randSit = Math.floor(Math.random() * 3) + 1;
        
        var emoteName = event.data;
        
        if (emoteName === "Sit"){
            emoteName = event.data + randSit; // Sit1, Sit2, Sit3
        }
        if (EMOTE_ANIMATIONS.indexOf(emoteName) === -1) {
            return;
        }

        if (ANIMATIONS[emoteName].resource.state === FINISHED) {
            
            if (activeTimer !== false) {
                Script.clearTimeout(activeTimer);
            }
            
            // If the activeEmote is different from the chosen emote, then play the new emote
            // This is a second click on the same emote as the activeEmote, and we will just stop it. Compared by the
            // panel's button: Sit again while sitting stands up (it used to pick another sitting clip two times in three)
            if (buttonOf(activeEmote) !== event.data) {
                activeEmote = emoteName;
                
                            
                // Sit is the only animation currently that plays and then ends at the last frame
                if (emoteName.match(/^Sit.*$/)) {
                
                    // If user provides input during a sit, the avatar animation state should be restored
                    Controller.keyPressEvent.connect(restoreAnimation);
                    Controller.enableMapping(eventMappingName);
                    MyAvatar.overrideAnimation(ANIMATIONS[emoteName].url, FPS, false, 0, frameCount);
                    announce(emoteName, null);
                    showPlaying();

                } else {

                    activeEmote = emoteName;
                    var frameCount = ANIMATIONS[emoteName].animation.frames.length;
                    MyAvatar.overrideAnimation(ANIMATIONS[emoteName].url, FPS, false, 0, frameCount);
                    announce(emoteName, frameCount / FPS);
                    showPlaying();

                    var timeOut = MSEC_PER_SEC * frameCount / FPS;
                    activeTimer = Script.setTimeout(function () {
                        MyAvatar.restoreAnimation();
                        activeTimer = false;
                        activeEmote = false;
                        showPlaying();
                    }, timeOut);

                }

            } else if (buttonOf(activeEmote) === "Sit") {
                // stood up from the Sit button, as moving does: the keys and sticks are let go too
                restoreAnimation();
            } else {
                activeEmote = false;
                MyAvatar.restoreAnimation();
                announce(null, 0);
                showPlaying();
            }
        }
    }
}

// Restore the navigation animation states (idle, walk, run)
function restoreAnimation() {
    MyAvatar.restoreAnimation();
    announce(null, 0);
    // no emote plays now (a sit ended by moving used to stay "playing", so the next Sit click could do nothing)
    activeEmote = false;
    showPlaying();

    // Make sure the input is disconnected after animations are restored so it doesn't affect any emotes other than sit
    Controller.keyPressEvent.disconnect(restoreAnimation);
    Controller.disableMapping(eventMappingName);
}
                    
// Note peek() so as to not interfere with other mappings.
eventMapping.from(Controller.Standard.LeftPrimaryThumb).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.RightPrimaryThumb).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.LeftSecondaryThumb).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.RightSecondaryThumb).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.LB).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.LS).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.RY).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.RX).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.LY).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.LX).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.LeftGrip).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.RB).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.RS).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.RightGrip).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.Back).peek().to(restoreAnimation);
eventMapping.from(Controller.Standard.Start).peek().to(restoreAnimation);


button.clicked.connect(onClicked);
tablet.screenChanged.connect(onScreenChanged);
tablet.fromQml.connect(onPanelMessage);
MyAvatar.gazeStyleChanged.connect(showGaze);

Script.scriptEnding.connect(function () {
    if (onEmoteScreen) {
        tablet.gotoHomeScreen();
    }
    button.clicked.disconnect(onClicked);
    tablet.screenChanged.disconnect(onScreenChanged);
    tablet.fromQml.disconnect(onPanelMessage);
    MyAvatar.gazeStyleChanged.disconnect(showGaze);
    autoGaze.shutdown();
    if (tablet) {
        tablet.removeButton(button);
    }
    if (activeTimer !== false) {
        Script.clearTimeout(activeTimer);
        MyAvatar.restoreAnimation();
    }
});


}()); // END LOCAL_SCOPE
