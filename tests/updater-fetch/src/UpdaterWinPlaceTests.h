//
//  UpdaterWinPlaceTests.h
//  tests/updater-fetch/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_UpdaterWinPlaceTests_h
#define hifi_UpdaterWinPlaceTests_h

#include <QtCore/QObject>

class UpdaterWinPlaceTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void testReleasesList();        // Velopack's releases.win.json: exactly one full package, as signed
    void testInstallPlace();        // <root>\current\<exe> with <root>\Update.exe; write access
    void testStageGood();           // the control: the two verified files, the list and the manifest agree
    void testStageRefusals();       // another file, a folder, the manifest's version, two manifests, not a zip
    void testStageRuntimes();       // a package naming runtimes to install first is refused; an empty list isn't
    void testStagedFilesUnchanged();   // the hand-over's re-hash: which staged file changed (code read 1, item 4)
    void testClearFolderKeepsWhatLinksName();
    void testPrepareHandOverChecks();  // the hand-over's checks in order; nothing ever starts off Windows
};

#endif // hifi_UpdaterWinPlaceTests_h
