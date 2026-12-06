//
//  CrashStartTests.h
//  tests/crash-start/src
//
//  The crash-safe start: after Darkride closed unexpectedly, where the next start goes instead (Home, or Explore with
//  no world) and which dialog says so; a normal start, a first run and a typed --url change nothing. The flags are
//  taken from the real option parser, so a clicked link can't carry a word that switches the safe start off.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CrashStartTests_h
#define hifi_CrashStartTests_h

#include <QtTest/QtTest>

class CrashStartTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    void testDecision_data();
    void testDecision();
    void testSameWorld();
    void testALinkCannotSwitchItOff();
    void testALinkIsNotATypedUrl();
    void testTypedOptions();
    void testUpdateReturn();
    void testUpdateReturnGivesWay();
};

#endif // hifi_CrashStartTests_h
