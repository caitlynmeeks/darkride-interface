//
//  LoggingInBody.qml
//
//  Created by Wayne Chen on 10/18/18
//  Copyright 2018 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

import Hifi 1.0
import QtQuick 2.7

import controlsUit 1.0 as HifiControlsUit
import stylesUit 1.0 as HifiStylesUit

Item {
    id: loggingInBody
    clip: true
    height: root.height
    width: root.width
    property int textFieldHeight: 31
    property string fontFamily: "Roboto"
    property int fontSize: 15
    property bool fontBold: true

    readonly property bool loginDialogPoppedUp: loginDialog.getLoginDialogPoppedUp()

    QtObject {
        id: d
        readonly property int minWidth: 480
        property int maxWidth: root.width
        readonly property int minHeight: 120
        property int maxHeight: root.height

        function resize() {
            // the desktop's and the headset's pages fill their window or surface: only the tablet's dialog fits its
            // content (as LinkAccountBody.qml; here each fit made the page a step taller, in a binding loop)
            if (!root.isTablet) {
                return;
            }
            maxWidth = root.width;
            maxHeight = root.height;
            var targetWidth = Math.max(titleWidth, mainContainer.width);
            var targetHeight =  hifi.dimensions.contentSpacing.y + mainContainer.height +
                    4 * hifi.dimensions.contentSpacing.y;

            var newWidth = Math.max(d.minWidth, Math.min(d.maxWidth, targetWidth));
            if (!isNaN(newWidth)) {
                parent.width = root.width = newWidth;
            }

            parent.height = root.height = Math.max(d.minHeight, Math.min(d.maxHeight, targetHeight)) + hifi.dimensions.contentSpacing.y;
        }
    }

    // timer to kill the dialog upon login success
    Timer {
        id: successTimer
        interval: 1000;
        running: false;
        repeat: false;
        onTriggered: {
            if (loggingInBody.loginDialogPoppedUp) {
                loginDialog.dismissLoginDialog();
            }
            root.tryDestroy();
        }
    }

    // The wait has an end (#168): when the sign-in server can't be reached the account manager may never answer, and
    // this page sat on its spinner for good. After this long with no answer the form comes back, saying so.
    Timer {
        id: noAnswerTimer
        interval: 20000
        running: false
        repeat: false
        onTriggered: loggingInBody.backToTheForm(loggingInBody.failureWords("cantReach"))
    }
    // a long wait says what it's waiting for
    Timer {
        id: stillWaitingTimer
        interval: 10000
        running: false
        repeat: false
        onTriggered: loggingInText.text = "Still waiting for Darkride's sign-in server…"
    }
    // opened by the form when a sign-in it had given up on came through after all: straight to the result
    property bool alreadySignedIn: false
    // the name as typed, kept for the form should the sign-in fail (the password is never kept)
    property string typedName: ""

    // The form's sentence for each reason a sign-in failed (mary's words, ERROR-MESSAGES.md: what happened, why, what
    // to do next). Only these sentences are shown: nothing a server sent.
    //   "refused": the server answered and refused the name or the password
    //   "cantReach": no connection, the server not found, or no answer in time
    //   "notDarkride": something in between answered in the server's place (a network's own sign-in page, a proxy)
    //   "serverTrouble": the server answered with an error of its own
    //   "tooManyTries": the server is refusing sign-ins for a while after too many in a short time; waitMinutes is
    //       the wait it asked (LoginDialog.failureWaitMinutes: 1 to 15), 0 or left out when it said none
    //   "busy": the sign-in server is busy for a moment and asks for another try shortly; waitMinutes as above,
    //       where 0 or left out means under half a minute
    function failureWords(reason, waitMinutes) {
        switch (reason) {
            case "cantReach":
                return "Couldn't reach Darkride to sign in. Check your internet connection, then try again.";
            case "notDarkride":
                return "Couldn't sign in: this network answered instead of Darkride. If it's a hotel or café network, "
                    + "open your browser and join it first, then try again.";
            case "serverTrouble":
                return "Couldn't sign in: Darkride's server had a problem on its side. Try again in a minute. If it "
                    + "happens again, ask for help on the Darkride Discord.";
            case "tooManyTries":
                // the website's own sentence, so a person reads one message wherever they sign in; it says nothing
                // of whether the password was right. The number is the dialog's own whole number, never text
                var minutes = Math.floor(Number(waitMinutes));
                var wait = !(minutes >= 1) ? "Wait a few minutes"
                    : minutes === 1 ? "Wait a minute" : "Wait " + Math.min(minutes, 15) + " minutes";
                return "Couldn't sign in: too many tries in a short time. " + wait
                    + ", then try again, or reset your password from darkride.ai.";
            case "busy":
                // nothing wrong with the name or password, and nothing to fix: only a short wait
                var busyMinutes = Math.floor(Number(waitMinutes));
                var busyWait = !(busyMinutes >= 1) ? "Wait a few seconds"
                    : busyMinutes === 1 ? "Wait a minute" : "Wait " + Math.min(busyMinutes, 15) + " minutes";
                return "Couldn't sign in: Darkride's sign-in is busy right now. " + busyWait + ", then try again.";
            default:
                return "Username or password is incorrect.";
        }
    }

    function backToTheForm(words) {
        noAnswerTimer.stop();
        stillWaitingTimer.stop();
        loggingInSpinner.visible = false;
        bodyLoader.setSource("LinkAccountBody.qml", { "loginDialog": loginDialog, "root": root, "bodyLoader": bodyLoader,
            "errorString": words, "typedName": typedName });
    }

    function init() {
        // For the process of logging in.
        noAnswerTimer.restart();
        stillWaitingTimer.restart();
        loggingInText.wrapMode = Text.NoWrap;
        loggingInText.text = "Signing in…";
        loggingInText.anchors.centerIn = loggingInHeader;
        loggingInSpinner.visible = true;
    }
    function loadingSuccess() {
        noAnswerTimer.stop();
        stillWaitingTimer.stop();
        loggingInSpinner.visible = false;
        // no success message: in progress, then the result (mary's voice guide). The name while the page closes
        loggingInText.text = Account.username ? "Signed in as " + Account.username + "." : "Signed in.";
        // the avatar's name is the account's username, set by the viewer when the username arrives (Application)
        successTimer.start();
    }

    Item {
        id: mainContainer
        anchors.fill: parent
        onHeightChanged: d.resize(); onWidthChanged: d.resize();

        Item {
            id: loggingInContainer
            anchors.fill: parent
            onHeightChanged: d.resize(); onWidthChanged: d.resize();

            Item {
                id: loggingInHeader
                width: parent.width
                height: loggingInText.height
                // under the banner (0.18 of the height down, OverlayLoginDialog.qml), not across it
                anchors {
                    top: parent.top
                    topMargin: 0.18 * parent.height + root.bannerHeight + 0.08 * parent.height
                    left: parent.left
                }
                TextMetrics {
                    id: loggingInTextMetrics;
                    font: loggingInText.font;
                    text: loggingInText.text;
                }
                Text {
                    id: loggingInText;
                    // plain text only: this line can show the account's name, which a server sends
                    textFormat: Text.PlainText
                    width: loggingInTextMetrics.width
                    anchors.verticalCenter: parent.verticalCenter
                    // the sign-in form's type: Roboto, as the website and chat set it
                    color: "#f4f6f8";
                    font.family: loggingInBody.fontFamily
                    font.pixelSize: 20
                    font.weight: Font.Medium
                    wrapMode: Text.NoWrap
                    verticalAlignment: Text.AlignVCenter
                    horizontalAlignment: Text.AlignHCenter
                    text: "Signing in…"
                }
            }
            Item {
                id: loggingInFooter
                width: parent.width
                height: 0.5 * parent.height
                anchors {
                    top: loggingInHeader.bottom
                    topMargin: 2 * hifi.dimensions.contentSpacing.y
                }
                AnimatedImage {
                    id: loggingInSpinner
                    source: "images/loader-snake-256.gif"
                    width: 64
                    height: width
                    anchors.left: parent.left;
                    anchors.leftMargin: (parent.width - width) / 2;
                    anchors.top: parent.top
                    anchors.topMargin: hifi.dimensions.contentSpacing.y
                }
            }
        }
    }

    Component.onCompleted: {
        d.resize();
        loggingInBody.init();
        if (alreadySignedIn) {
            loggingInBody.loadingSuccess();
        }
    }

    Connections {
        target: loginDialog

        function onHandleLoginCompleted() {
            console.log("Login Succeeded");
            loggingInBody.loadingSuccess();
        }

        function onHandleLoginFailed() {
            // why, where the dialog knows it (LoginDialog.failureReason, set from the account manager's reason before
            // this signal); a dialog that doesn't say is a refusal, as before
            var reason = typeof loginDialog.failureReason === "string" && loginDialog.failureReason !== ""
                ? loginDialog.failureReason : "refused";
            console.log("Login Failed:", reason)
            var waitMinutes = typeof loginDialog.failureWaitMinutes === "number" ? loginDialog.failureWaitMinutes : 0;
            loggingInBody.backToTheForm(loggingInBody.failureWords(reason, waitMinutes));
        }
    }
}
