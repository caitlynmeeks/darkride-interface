//
//  ClientOptionsTests.h
//  tests/client-options/src
//
//  A link starts Darkride with the link only. The system's link handler line is: Darkride -- "<link>". Whatever the
//  link holds, the client takes the first bare word as the
//  address and reads no option from the rest.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_ClientOptionsTests_h
#define hifi_ClientOptionsTests_h

#include <QtTest/QtTest>

class ClientOptionsTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    void testALinkAsABareWord();
    void testUrlOptionWins();
    void testUrlFromLink();
    void testOnlyALinkIsTakenAsABareWord();
    void testWordsAfterTheLinkAreNotOptions_data();
    void testWordsAfterTheLinkAreNotOptions();
    void testOptionsStillWorkWithUrl();
    void testTheTestHarnessLaunch();
    void testIgnoredStartWordsAreCounted();
    void testOptionWordCount();
    void testNothingAsked();
    void testOptionAndEnvironment();
    void testALinkCannotCarryTheOption_data();
    void testALinkCannotCarryTheOption();
};

#endif // hifi_ClientOptionsTests_h
