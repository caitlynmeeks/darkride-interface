import QtQuick 2.7
import QtWebEngine 1.5
import QtWebChannel 1.0

import QtQuick.Controls 2.2

import stylesUit 1.0 as StylesUIt
import controlsUit 1.0 as ControlsUit

Item {
    id: flick

    property alias url: webViewCore.url
    property alias canGoBack: webViewCore.canGoBack
    property alias webViewCore: webViewCore
    property alias webViewCoreProfile: webViewCore.profile
    property string webViewCoreUserAgent

    property string userScriptUrl: ""
    property string urlTag: "noDownload=false";

    signal newViewRequestedCallback(var request)
    signal loadingChangedCallback(var loadRequest)


    width: parent.width

    property bool interactive: false

    property bool blurOnCtrlShift: true

    property bool transparentBackground: false

    // the colour under the page until its first load has finished (the tablet's is Darkride's navy, so a dark page
    // doesn't open white in the headset); after it, the web's usual white under a page that sets no colour of its own
    property color loadingBackground: "white"
    property bool firstLoadDone: false

    // security finding #54: a page a world's script opened. The tablet shows it under its own screen type (WorldWeb),
    // so no app's handler wires to it; it gets no EventBridge: at every main-frame navigation of the view, the first
    // included, the web channel is taken off the view (no transport for the document that follows), see below. Before
    // the first navigation the view's engine isn't live and a change to its channel doesn't take, which is why this
    // is done at navigation and not when the roots mark the view. A window the page asks for opens nowhere (below).
    // The page runs and talks to nothing.
    property bool worldPage: false

    // the app takes this page's first address (a world's, or a file that asks first: libraries/ui PageLinks.h). A
    // world's page hands it nothing: a Web entity's view (Web3DSurface.qml sets this false before its address) and a
    // world's tablet page (worldPage). Set once, before the first address; nothing binds to it
    property bool appTakesLinks: true

    // why a video or sound on this page can't play: "" for none, or one of three fixed codes ("mp4", "hls", "aac"),
    // with the file's name after a colon when it is 1 to 40 plain characters ("mp4:intro.mp4"). html/mediaProblems.js,
    // injected below, writes one fixed line to the page's console when the engine refuses a format it carries no
    // codec for, and only that whole line is matched here: anything else matches nothing (a longer or odder name is
    // never cut to fit). Build mode shows the reason on a Web entity (WebEntityRenderer::loadFailures), to builders
    // only. Cleared at each new page.
    property string mediaProblem: ""

    function noteConsoleMessage(message) {
        var found = /^darkride-media-problem:(mp4|hls|aac)(?::([A-Za-z0-9._-]{1,40}))?$/.exec(message);
        if (!found) {
            return;
        }
        var problem = found[1] + (found[2] ? ":" + found[2] : "");
        if (flick.mediaProblem !== problem) {
            flick.mediaProblem = problem;
            console.log("FlickableWebViewCore: a page's media can't play here (" + problem + "): " + webViewCore.url);
        }
    }

    function unwireEventBridge() {
        webViewCore.webChannel = null;
        console.log("FlickableWebViewCore: a world's page, no EventBridge (security finding #54): " + webViewCore.url);
    }

    onUrlChanged: {
        permissionPopupBackground.visible = false;
    }

    StylesUIt.HifiConstants {
        id: hifi
    }

    function stop() {
        webViewCore.stop();
    }

    Timer {
        id: delayedUnfocuser
        repeat: false
        interval: 200
        onTriggered: {

            // The idea behind this is to delay unfocusing, so that fast lower/raise will not result actual unfocusing.
            // Fast lower/raise happens every time keyboard is being re-raised (see the code below in OffscreenQmlSurface::setKeyboardRaised)
            //
            // if (raised) {
            //    item->setProperty("keyboardRaised", QVariant(!raised));
            // }
            //
            // item->setProperty("keyboardRaised", QVariant(raised));
            //

            webViewCore.runJavaScript("if (document.activeElement) document.activeElement.blur();", function(result) {
                console.log('unfocus completed: ', result);
            });
        }
    }

    function unfocus() {
        delayedUnfocuser.start();
    }

    function stopUnfocus() {
        delayedUnfocuser.stop();
    }

    function onLoadingChanged(loadRequest) {
        if (WebEngineView.LoadStartedStatus === loadRequest.status) {

            // Required to support clicking on "hifi://" links
            var url = loadRequest.url.toString();
            url = (url.indexOf("?") >= 0) ? url + urlTag : url + "?" + urlTag;
            if (flick.appTakesLinks && !flick.worldPage && urlHandler.canHandleUrl(url)) {
                if (urlHandler.handleUrl(url)) {
                    webViewCore.stop();
                }
            }
        }

        if (WebEngineView.LoadFailedStatus === loadRequest.status) {
            console.log("Tablet WebEngineView failed to load url: " + loadRequest.url.toString());
        }

        if (WebEngineView.LoadSucceededStatus === loadRequest.status) {
            //disable Chromium's scroll bars
        }
    }

    WebEngineView {
        id: webViewCore

        width: parent.width
        height: parent.height

        profile: TivoliWebEngineProfile;
        settings.pluginsEnabled: false
        settings.touchIconsEnabled: true
        settings.allowRunningInsecureContent: false
        // pages loaded from file:// (the tablet apps) call the metaverse API; Qt blocks that unless this is on
        settings.localContentCanAccessRemoteUrls: true

        // https://doc.qt.io/qt-5/qml-qtwebengine-webengineview.html#backgroundColor-prop
        backgroundColor: flick.transparentBackground ? "transparent" : flick.firstLoadDone ? "white" : flick.loadingBackground

        // creates a global EventBridge object.
        WebEngineScript {
            id: createGlobalEventBridge
            sourceCode: eventBridgeJavaScriptToInject
            injectionPoint: WebEngineScript.DocumentCreation
            worldId: WebEngineScript.MainWorld
        }

        // detects when to raise and lower virtual keyboard
        WebEngineScript {
            id: raiseAndLowerKeyboard
            injectionPoint: WebEngineScript.Deferred
            sourceUrl: resourceDirectoryUrl + "/html/raiseAndLowerKeyboard.js"
            worldId: WebEngineScript.MainWorld
        }

        // User script.
        WebEngineScript {
            id: userScript
            sourceUrl: flick.userScriptUrl
            injectionPoint: WebEngineScript.DocumentReady  // DOM ready but page load may not be finished.
            worldId: WebEngineScript.MainWorld
        }

        // says why a video can't play (see mediaProblem above); in its own script world, frames included
        WebEngineScript {
            id: mediaProblems
            sourceUrl: resourceDirectoryUrl + "/html/mediaProblems.js"
            injectionPoint: WebEngineScript.DocumentCreation
            runOnSubframes: true
            worldId: WebEngineScript.ApplicationWorld
        }

        userScripts: [ createGlobalEventBridge, raiseAndLowerKeyboard, userScript, mediaProblems ]

        Component.onCompleted: {
            webChannel.registerObject("eventBridge", eventBridge);
            webChannel.registerObject("eventBridgeWrapper", eventBridgeWrapper);

            if (webViewCoreUserAgent !== undefined) {
                webViewCore.profile.httpUserAgent = webViewCoreUserAgent
            } else {
                webViewCore.profile.httpUserAgent += " Darkride"; // TODO: add /<version>
            }
            // Ensure the JS from the web-engine makes it to our logging
            webViewCore.javaScriptConsoleMessage.connect(function(level, message, lineNumber, sourceID) {
                console.log("Web Entity JS message: " + sourceID + " " + lineNumber + " " +  message);
                flick.noteConsoleMessage(message);
            });
        }

        onFeaturePermissionRequested: {
            if (permissionPopupBackground.neverAllowed(feature)) {
                console.log("Web permission refused, a page never gets the microphone: " + securityOrigin);
                webViewCore.grantFeaturePermission(securityOrigin, feature, false);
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

        //disable popup
        onContextMenuRequested: {
            request.accepted = true;
        }

        onNewViewRequested: {
            if (flick.worldPage) {
                return;   // a world's page gets no window: the request is opened nowhere
            }
            newViewRequestedCallback(request)
        }

        // security finding #54: a world's page gets no EventBridge: at each main-frame navigation (the first included)
        // the channel comes off before the document exists (urlChanged comes once its scripts have started, too late)
        onNavigationRequested: function (request) {
            if (flick.worldPage && request.isMainFrame) {
                flick.unwireEventBridge();
            }
        }

        // Prior to 5.10, the WebEngineView loading property is true during initial page loading and then stays false
        // as in-page javascript adds more html content. However, in 5.10 there is a bug such that adding html turns
        // loading true, and never turns it false again. safeLoading provides a workaround, but it should be removed
        // when QT fixes this.
        property bool safeLoading: false
        property bool loadingLatched: false
        property var loadingRequest: null
        onLoadingChanged: function (loadRequest) {   // our own name for the parameter: Qt 6 calls it loadingInfo
            if (WebEngineView.LoadStartedStatus === loadRequest.status) {
                flick.mediaProblem = "";   // a new page: the last one's video problem goes with it
            }
            webViewCore.loadingRequest = loadRequest;
            webViewCore.safeLoading = webViewCore.loading && !loadingLatched;
            webViewCore.loadingLatched |= webViewCore.loading;
            if (!webViewCore.loading && webViewCore.loadingLatched) {
                flick.firstLoadDone = true;
            }
         }
        onSafeLoadingChanged: {
            flick.onLoadingChanged(webViewCore.loadingRequest)
            loadingChangedCallback(webViewCore.loadingRequest)
        }
    }

    AnimatedImage {
        //anchoring doesnt works here when changing content size
        x: flick.width/2 - width/2
        y: flick.height/2 - height/2
        source: "../../icons/loader-snake-64-w.gif"
        visible: webViewCore.safeLoading && /^(http.*|)$/i.test(webViewCore.url.toString())
        playing: visible
        z: 10000
    }

    Keys.onPressed: {
        if (blurOnCtrlShift && (event.modifiers & Qt.ShiftModifier) && (event.modifiers & Qt.ControlModifier)) {
            webViewCore.focus = false; 
        }
    }

    ControlsUit.PermissionPopupBackground {
        id: permissionPopupBackground
        onSendPermission: {
            webViewCore.grantFeaturePermission(securityOrigin, feature, shouldGivePermission);
        }
    }

}
