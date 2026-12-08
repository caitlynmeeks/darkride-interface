//
//  UpdaterFeedTests.h
//  tests/updater-common/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_UpdaterFeedTests_h
#define hifi_UpdaterFeedTests_h

#include <QtCore/QObject>

class UpdaterFeedTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    // the control: a good feed is an update, with its files
    void testGoodFeedIsAnUpdate();
    // the signature
    void testAByteChangedIsRefused();
    void testWrongKeyIsRefused();
    void testAllZeroKeyIsRefused();
    void testEnvelopeShapesAreRefused();
    void testOverSizeFeedIsRefused();
    // channel, platform, times
    void testOtherChannelIsRefused();
    void testOtherPlatformIsRefused();
    void testOlderThanSeenIsRefusedEqualIsNot();
    void testExpiredIsQuietAndKeepsTheTime();
    void testStopEntryIsQuietAndKeepsTheTime();
    // versions (security M1)
    void testEqualAndLowerVersionsAreUpToDate();
    void testPackageMismatchIsRefused();
    // files (security M3)
    void testFileRulesAreRefused();
    void testPackageIdNamesThePackage();
    void testNotesLinkIsFiltered();
};

#endif // hifi_UpdaterFeedTests_h
