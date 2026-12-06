//
//  UpdaterCommonTests.h
//  tests/updater-common/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_UpdaterCommonTests_h
#define hifi_UpdaterCommonTests_h

#include <QtCore/QObject>

class UpdaterCommonTests : public QObject {
    Q_OBJECT
private slots:
    // the notes link (security's MUST (e) and n1)
    void testNotesLinkKept_data();
    void testNotesLinkKept();
    void testNotesLinkDropped_data();
    void testNotesLinkDropped();
    // versions
    void testParseVersion_data();
    void testParseVersion();
    void testCompareVersions_data();
    void testCompareVersions();
    void testNotAVersionIsNeverLess();
    // the package number both platforms compare (D6)
    void testPackageVersion_data();
    void testPackageVersion();

    void testMacPlace_data();   // #514
    void testMacPlace();
};

#endif // hifi_UpdaterCommonTests_h
