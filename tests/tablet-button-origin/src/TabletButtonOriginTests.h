//
//  TabletButtonOriginTests.h
//  tests/tablet-button-origin/src
//
//  Who added a tablet button (libraries/ui/src/ui/TabletButtonOrigin.h), for the VR screen's Home (#334). Only the
//  app's own scripts (file:///~/, its cleaned path still under /~/) and calls with no script are the app's; every
//  other address is a visitor's, grouped by the address without user info, query or fragment, under a plain-text
//  heading that is never empty, holds no hidden or direction characters, and names a host in its xn-- form.
//
//  Created by vr on 2026-11-26.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_TabletButtonOriginTests_h
#define hifi_TabletButtonOriginTests_h

#include <QtTest/QtTest>

class TabletButtonOriginTests : public QObject {
    Q_OBJECT
private slots:
    void testNoScriptIsTheApp();
    void testTheAppsOwnScripts_data();
    void testTheAppsOwnScripts();
    void testEverythingElseIsTheVisitors_data();
    void testEverythingElseIsTheVisitors();
    void testHeadingAndGroup_data();
    void testHeadingAndGroup();
    void testNoUserInfoInTheRecord();
    void testLongHostKeepsItsEnd();
    void testLongNamesAreCut();
    void testTheCallingThreadsScript();
    void testWorldRefusedBeforeTheHop();
    void testNoScriptReadsTheRecord();
};

#endif // hifi_TabletButtonOriginTests_h
