//
//  UpdateFailedBannerTests.h
//  tests/update-failed-banner/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_UpdateFailedBannerTests_h
#define hifi_UpdateFailedBannerTests_h

#include <QtCore/QObject>

class UpdateFailedBannerTests : public QObject {
    Q_OBJECT
private slots:
    // mary's words (SOFTWARE-UPDATE-WORDS.md draft 8; Expired from draft 9)
    void testWordsWithVersion();
    void testWordsWithoutVersion();
    void testExpiredWords();
    void testRefusedWords();
    // the banner says what Settings says: SoftwareUpdateSection.qml's InstallFailed, Expired and Refused lines and its
    // named(false)
    void testSettingsLineIsTheSame();
};

#endif  // hifi_UpdateFailedBannerTests_h
