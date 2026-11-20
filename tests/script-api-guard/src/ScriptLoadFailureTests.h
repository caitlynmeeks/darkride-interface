//
//  ScriptLoadFailureTests.h
//  tests/script-api-guard/src
//
//  Why a script didn't load, as the one word ScriptDiscoveryService.scriptLoadError gives, and which failed scripts
//  are listed as not running.
//
//  Created by scripting on 2026-11-20.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ScriptLoadFailureTests_h
#define hifi_ScriptLoadFailureTests_h

#include <QtCore/QObject>
#include <QtTest/QtTest>

class ScriptLoadFailureTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testReasonWords();
    void testAddressForLog();
    void testAFileThatIsNoScript();
    void testWhichFailedSavedScriptsStaySaved();
    void testAKeptScriptStartsOnceItsFileIsBack();
};

#endif // hifi_ScriptLoadFailureTests_h
