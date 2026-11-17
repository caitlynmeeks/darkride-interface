//
//  FileRequestPathTests.h
//
//  Created by servers on 2026-11-01.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_FileRequestPathTests_h
#define hifi_FileRequestPathTests_h

#include <QtTest/QtTest>

// Which file URLs name another machine, in the forms a world could write them; and what an address with no scheme
// becomes on its way to a file request (ResourceManager::normalizeURL).
class FileRequestPathTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void networkPaths_data();
    void networkPaths();
    void pathsWithoutScheme_data();
    void pathsWithoutScheme();
    void aPathStaysRefusedToANetworkScript();
    void inStepWithContentAddresses();
    void appResources();
};

#endif // hifi_FileRequestPathTests_h
