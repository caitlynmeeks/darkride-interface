//
//  WebViewSwitchesTests.cpp
//  tests/web-view-switches/src
//
//  The rule the app's start asks before it sets the web views' switches: pages are drawn in software on Windows
//  when the panels are drawn with OpenGL on any card but NVIDIA's, and nowhere else; and the text that keeps them
//  on the card in such a launch.
//
//  WHAT THE ROWS SHOW: the rule's answers for the vendor texts the drivers give and for each of its three inputs.
//  WHAT THEY DO NOT SHOW: that the app passes it what it read, that the web engine takes the switch, or anything
//  drawn. No window, no card, no web engine.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WebViewSwitchesTests.h"

#include <QtTest/QtTest>

#include "WebViewSwitches.h"

using namespace webviewswitches;

void WebViewSwitchesTests::testTheVendorNames() {
    QVERIFY(vendorIsNvidia("NVIDIA Corporation"));
    QVERIFY(!vendorIsNvidia("ATI Technologies Inc."));
    QVERIFY(!vendorIsNvidia("Advanced Micro Devices, Inc."));
    QVERIFY(!vendorIsNvidia("AMD"));
    QVERIFY(!vendorIsNvidia("Intel"));
    QVERIFY(!vendorIsNvidia("Intel Corporation"));
    QVERIFY(!vendorIsNvidia("Microsoft Corporation"));
    QVERIFY(!vendorIsNvidia("nvidia"));   // capitals count: only the driver's own spelling is the known one
    QVERIFY(!vendorIsNvidia(""));
}

void WebViewSwitchesTests::testSoftwarePagesOnEveryCardButNvidias() {
    const char* const others[] = { "ATI Technologies Inc.", "AMD", "Intel", "Microsoft Corporation", "a maker nobody has seen" };
    for (const char* vendor : others) {
        QVERIFY2(pagesDrawnInSoftware(true, true, vendor), vendor);
    }
    QVERIFY(pagesDrawnInSoftware(true, true, ""));   // a maker that could not be read is not known good
    QVERIFY(!pagesDrawnInSoftware(true, true, "NVIDIA Corporation"));
}

void WebViewSwitchesTests::testOnlyOnWindowsWithOpenGLPanels() {
    const char* const vendors[] = { "NVIDIA Corporation", "ATI Technologies Inc.", "Intel", "Apple", "" };
    for (const char* vendor : vendors) {
        QVERIFY2(!pagesDrawnInSoftware(false, true, vendor), vendor);    // not Windows
        QVERIFY2(!pagesDrawnInSoftware(true, false, vendor), vendor);    // the panels are not drawn with OpenGL
        QVERIFY2(!pagesDrawnInSoftware(false, false, vendor), vendor);
    }
}

void WebViewSwitchesTests::testTheWayBackIsExactlyOne() {
    QVERIFY(pagesKeptOnCard("1"));
    const char* const others[] = { "", "0", "2", "11", "true", "yes", "on", " 1", "1 ", "1\n", "-1" };
    for (const char* text : others) {
        QVERIFY2(!pagesKeptOnCard(text), text);
    }
}

QTEST_GUILESS_MAIN(WebViewSwitchesTests)
