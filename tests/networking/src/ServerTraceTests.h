//
//  ServerTraceTests.h
//  tests/networking/src
//
//  A world server's trace, asked for on its command line (ServerTrace.h): the two options' checks, the file's name and
//  role, and the one write: what it holds, its permissions, and that it never replaces a file already there. No
//  network, no server: files in a private temporary folder only.
//
//  Created by servers on 2026-11-23.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ServerTraceTests_h
#define hifi_ServerTraceTests_h

#include <QtTest/QtTest>

class ServerTraceTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void wrongOptions_data();
    void wrongOptions();
    void neitherOptionIsNoTrace();
    void anExistingPathIsRefused();
    void anUnwritableFolderIsRefused();
    void rolesAndFileNames();
    void childArgumentsPassTheOptionOn();
    void notAskedStartsNothing();
    void theWriteHoldsTheTraceAndItsLabels();
    void theWriteNeverReplacesAFile();
    void theStartCheckLeavesNothing();
    void aTraceInASharedFolderIsStillPrivate();
    void aLinkAtTheTargetIsNeitherFollowedNorReplaced();
    void aWrittenTraceHidesWhereKeysLive();
    void tracesKeptForAnOutsideReader();
};

#endif // hifi_ServerTraceTests_h
