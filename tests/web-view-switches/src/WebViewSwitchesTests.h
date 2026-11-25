//
//  WebViewSwitchesTests.h
//  tests/web-view-switches/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WebViewSwitchesTests_h
#define hifi_WebViewSwitchesTests_h

#include <QtCore/QObject>

/// When the web views are started with software page drawing (interface/src/WebViewSwitches.h).
class WebViewSwitchesTests : public QObject {
    Q_OBJECT
private slots:
    void testTheVendorNames();
    void testSoftwarePagesOnEveryCardButNvidias();
    void testOnlyOnWindowsWithOpenGLPanels();
    void testTheWayBackIsExactlyOne();
};

#endif // hifi_WebViewSwitchesTests_h
