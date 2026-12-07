//
//  SoftwareUpdateSection.qml
//  qml/darkride
//
//  Settings > General's first section, Software Update (1.1.5.3), where macOS puts it: the app's version, one status
//  line by the Updater's state, one button (Check for Updates, or Restart to Update once an update is ready) and What's
//  New when the update gives notes. The words are mary's (team/mary/brand/ui-language/SOFTWARE-UPDATE-WORDS.md, one
//  source). The Updater (updater/Updater.h) and its helper (ui/SoftwareUpdate.h) are on the Settings dock's own context
//  alone; where they aren't (the tablet in a headset) the section isn't shown. Nothing here animates or polls: the
//  "checked ... ago" words move at most once a minute, and only while the section shows "Up to date".
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

import QtQuick 2.15
import DarkrideUpdater 1.0
import "panel"

Section {
    id: section
    objectName: "softwareUpdate"
    title: "Software Update"

    property var updater: null    // the Updater (SettingsPanel gives it; a test gives a stand-in)
    property var helper: null     // its helper: Restart to Update writes the come-back marker first
    property bool inHeadset: false
    // the clock for "checked ... ago"; a test sets followClock false and sets now itself
    property bool followClock: true
    property date now: new Date()

    visible: !!updater

    readonly property int phase: updater ? updater.state : UpdaterState.Unavailable
    readonly property int failure: updater ? updater.failureKind : UpdaterState.None
    readonly property string version: updater ? (updater.updateVersion || "") : ""
    // pressed once on the desktop: "Restarting...", greyed, until the app quits (or the Updater leaves Ready)
    property bool restarting: false
    onPhaseChanged: {
        if (phase !== UpdaterState.Ready) {
            restarting = false;
        }
        refreshClock();
    }
    onVisibleChanged: refreshClock()

    function refreshClock() {
        if (followClock) {
            now = new Date();
        }
    }

    // mary's time words: just now, a minute ago, 10 minutes ago, an hour ago, 5 hours ago, yesterday, 3 days ago
    function ago(when) {
        var seconds = Math.floor((section.now.getTime() - when.getTime()) / 1000);
        if (seconds < 60) {
            return "just now";
        }
        var minutes = Math.floor(seconds / 60);
        if (minutes < 2) {
            return "a minute ago";
        }
        if (minutes < 60) {
            return minutes + " minutes ago";
        }
        var hours = Math.floor(minutes / 60);
        if (hours < 2) {
            return "an hour ago";
        }
        if (hours < 24) {
            return hours + " hours ago";
        }
        var days = Math.floor(hours / 24);
        return days < 2 ? "yesterday" : days + " days ago";
    }

    // "Darkride 1.1.5.4" when the feed named the version, else "the update" (mary)
    function named(capital) {
        return version !== "" ? "Darkride " + version : (capital ? "The update" : "the update");
    }

    readonly property string versionLine: !updater ? ""
        : "Darkride " + updater.currentVersion + (updater.testChannel ? " · test updates" : "")

    readonly property string statusLine: {
        switch (phase) {
        case UpdaterState.CannotUpdateHere:
            if (Qt.platform.os !== "osx") {
                return "To get updates, install Darkride with the installer from darkride.ai.";
            }
            // a folder this account can't write (a Standard account, Darkride put in Applications by an
            // administrator): moving it wouldn't help, so the line names who can (mary's draft 8). Run from the disk
            // image or still where it was downloaded: drag it into Applications
            return updater.cannotWriteHere
                ? "To get updates, ask an administrator of this Mac to update Darkride."
                : "To get updates, quit Darkride, drag it into Applications, and open it from there.";
        case UpdaterState.NotChecked:
            return "Darkride checks for updates by itself every day.";
        case UpdaterState.Checking:
            return "Checking for updates…";
        case UpdaterState.UpToDate: {
            var when = updater.lastChecked;
            return when && !isNaN(when.getTime()) ? "Up to date · checked " + ago(when) : "Up to date";
        }
        case UpdaterState.Available:
            // found, waiting for a quiet moment before its download starts (mary's draft 5): no "Download Now", that
            // would undo the rule that keeps rides smooth
            return (version !== "" ? "Darkride " + version : "An update") + " is available. "
                + "It downloads when it won't slow anything down.";
        case UpdaterState.Downloading:
            return "Downloading " + named(false) + "… " + updater.progress + "%";
        case UpdaterState.Ready:
            return named(true) + " is ready. It installs "
                + (inHeadset ? "the next time you quit." : "when you restart or quit.");
        case UpdaterState.Failed:
            switch (failure) {
            case UpdaterState.CheckOffline:
                return "Couldn't check for updates: no internet connection.";
            case UpdaterState.DownloadOffline:
                return "Couldn't download " + named(false) + ": no internet connection.";
            case UpdaterState.DownloadServer:
                return "Couldn't download " + named(false) + ": Darkride's update server didn't answer.";
            case UpdaterState.Refused:
                return "Couldn't install " + named(false) + ": it didn't pass its safety check, so nothing changed.";
            case UpdaterState.InstallFailed:
                // the daily check runs after a failure too, so it is found and tried again (mary's draft 8); the corner
                // banner at the start says the same words (ui/UpdateFailedBanner.h, tests/update-failed-banner)
                return "Couldn't install " + named(false) + ", so nothing changed. Darkride will try again by itself.";
            case UpdaterState.Expired:
                // Windows: the staged update passed its feed's expiry before it could install (mary's draft 9); the
                // corner banner at the start says the same words after a quit that couldn't install it
                return "Couldn't install " + named(false) + ": the download expired, so nothing changed. Darkride will try again by itself.";
            default:
                return "Couldn't check for updates: Darkride's update server didn't answer.";
            }
        default:
            return "";   // Unavailable: the version line alone
        }
    }

    readonly property bool restartShown: phase === UpdaterState.Ready
    // a check can't help while one runs, once an update is found or downloading, or where it can't update from
    readonly property bool checkGreyed: phase === UpdaterState.Checking || phase === UpdaterState.Available
                                        || phase === UpdaterState.Downloading
                                        || phase === UpdaterState.CannotUpdateHere

    // the restart didn't happen (the unsaved-work question at quit answered Cancel): the button comes back
    // (Updater::restartCancelled; ignoreUnknownSignals keeps a stand-in without it quiet)
    Connections {
        target: section.updater
        ignoreUnknownSignals: true
        function onRestartCancelled() {
            section.restarting = false;
        }
    }

    // the "checked ... ago" words, once a minute while they show
    Timer {
        interval: 60000
        repeat: true
        running: section.visible && section.followClock && section.phase === UpdaterState.UpToDate
        onTriggered: section.refreshClock()
    }

    ListRow {
        objectName: "softwareUpdateVersion"
        label: section.versionLine
        // the library's text button (mary's .dr-button.is-text): the accent, no underline, as Explore's byline links
        detail: section.updater && section.updater.notesUrl.toString() !== ""
            ? "<style>a { color: " + Theme.tint + "; text-decoration: none; }</style><a href=\"notes\">What's New</a>" : ""
        detailFormat: Text.RichText
        // opened in the browser, as Settings' other outside links are; the Updater keeps only https links on our own
        // hosts and gives an empty one otherwise
        onLinkActivated: Qt.openUrlExternally(section.updater.notesUrl)
    }

    ListRow {
        objectName: "softwareUpdateStatus"
        visible: section.phase !== UpdaterState.Unavailable
        label: section.statusLine
        wrapLabel: true

        // Check for Updates (the plain button), or Restart to Update once ready: the default button, the one thing to do
        // (mary's .dr-button.is-default). Hidden in a headset: a restart comes back on the desktop
        Rectangle {
            id: button
            objectName: "softwareUpdateButton"
            visible: !(section.restartShown && section.inHeadset)
            readonly property string text: !section.restartShown ? "Check for Updates"
                                           : section.restarting ? "Restarting…" : "Restart to Update"
            readonly property bool greyed: section.restartShown ? section.restarting : section.checkGreyed
            // Restart to Update and Restarting... share the wider label's width, so the line beside doesn't reflow
            // under the pointer on the press (mary)
            implicitWidth: (section.restartShown ? Math.ceil(Math.max(restartWords.advanceWidth, restartingWords.advanceWidth))
                                                 : buttonLabel.implicitWidth) + 18 * Theme.unit
            implicitHeight: 26 * Theme.unit
            radius: 7 * Theme.unit
            color: section.restartShown ? Theme.tintFill : Theme.fill
            opacity: greyed ? 0.4 : 1

            TextMetrics {
                id: restartWords
                font: buttonLabel.font
                text: "Restart to Update"
            }
            TextMetrics {
                id: restartingWords
                font: buttonLabel.font
                text: "Restarting…"
            }

            function press() {
                if (greyed || !visible) {
                    return;
                }
                if (section.restartShown) {
                    if (!section.helper) {
                        return;
                    }
                    section.restarting = true;
                    section.helper.restartToUpdate();
                } else {
                    section.updater.check(true);
                }
            }

            Text {
                id: buttonLabel
                anchors.centerIn: parent
                text: button.text
                textFormat: Text.PlainText
                color: section.restartShown ? Theme.tintText : Theme.tint
                font.pixelSize: Theme.controlTextSize
                font.weight: section.restartShown ? Theme.strongWeight : Font.Normal
            }
            MouseArea {
                anchors.fill: parent
                enabled: !button.greyed
                onClicked: button.press()
            }
        }
    }
}
