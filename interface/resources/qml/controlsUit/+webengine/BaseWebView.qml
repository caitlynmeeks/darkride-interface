//
//  WebView.qml
//
//  Created by Bradley Austin Davis on 12 Jan 2016
//  Copyright 2016 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

import QtQuick 2.7
import QtWebEngine 1.5
import controlsUit 1.0 as ControlsUit

WebEngineView {
    settings.localContentCanAccessRemoteUrls: true
    id: root
    Component.onCompleted: {
        console.log("Connecting JS messaging to Hifi Logging")
        // Ensure the JS from the web-engine makes it to our logging
        root.javaScriptConsoleMessage.connect(function(level, message, lineNumber, sourceID) {
            console.log("Web Window JS message: " + sourceID + " " + lineNumber + " " +  message);
        });
    }

    onUrlChanged: {
        permissionPopupBackground.visible = false;
    }

    onLoadingChanged: function (loadRequest) {   // our own name for the parameter: Qt 6 calls it loadingInfo
        // Required to support clicking on "hifi://" links
        if (WebEngineView.LoadStartedStatus == loadRequest.status) {
            var url = loadRequest.url.toString();
            if (urlHandler.canHandleUrl(url)) {
                if (urlHandler.handleUrl(url)) {
                    root.stop();
                }
            }
        }
    }

    WebSpinner { }

    onFeaturePermissionRequested: {
        if (permissionPopupBackground.neverAllowed(feature)) {
            console.log("Web permission refused, a page never gets the microphone: " + securityOrigin);
            root.grantFeaturePermission(securityOrigin, feature, false);
            return;
        }
        if (permissionPopupBackground.visible === true) {
            console.log("Browser engine requested a new permission, but user is already being presented with a different permission request. Aborting request for new permission...");
            return;
        }
        permissionPopupBackground.securityOrigin = securityOrigin;
        permissionPopupBackground.feature = feature;

        permissionPopupBackground.visible = true;
    }

    ControlsUit.PermissionPopupBackground {
        id: permissionPopupBackground
        z: 100
        unit: 1
        onSendPermission: {
            root.grantFeaturePermission(securityOrigin, feature, shouldGivePermission);
        }
    }

    onContextMenuRequested: {
        request.accepted = true;
    }
}
