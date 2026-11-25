import QtQuick 2.5
import QtWebEngine 1.5

import "../dialogs/alert"

// A web page asks for the camera, the location or the screen (never the microphone: neverAllowed in
// PermissionPopupBackground ends that request before any question): the alert every popup uses, naming the
// site that asks, over the page.
AlertPanel {
    id: root
    anchors.centerIn: parent
    height: implicitHeight

    property string currentRequestedPermission
    property string requestingOrigin
    signal permissionButtonPressed(int buttonNumber)

    readonly property var permissionLanguage: ({
        [WebEngineView.MediaVideoCapture]: "wants to use your camera",
        [WebEngineView.Geolocation]: "wants to know your location",
        [WebEngineView.DesktopVideoCapture]: "wants to share your screen",
        [WebEngineView.DesktopAudioVideoCapture]: "wants to share your screen and its sound"
    })

    // the site's name, as "music.example.com", from its address
    readonly property string site: {
        var match = /^[a-z][a-z0-9+.-]*:\/\/([^\/:?#]+)/i.exec(requestingOrigin);
        return match ? match[1] : "This page";
    }

    title: site + " " + (permissionLanguage[currentRequestedPermission] || "wants to use a device on this computer")
    text: "Allow it only if you trust this site."
    buttons: [
        { text: "Don't Allow", value: 0, role: "plain", cancel: true },
        { text: "Allow", value: 1, role: "default" }
    ]
    onClicked: root.permissionButtonPressed(value)
}
