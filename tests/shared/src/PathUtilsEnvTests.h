//
//  PathUtilsEnvTests.h
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PathUtilsEnvTests_h
#define hifi_PathUtilsEnvTests_h

#include <QtCore/QObject>

// The local data path under TIVOLI_APP_DATA_DIR (a walled test client or sandbox). Its own test: PathUtils reads
// the variable once, at the first call.
class PathUtilsEnvTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testLocalDataPathUnderEnv();
    void testRunningMarkerUnderEnv();
    void testOverrideBeatsEnv();
private:
    QString _dir;
};

#endif // hifi_PathUtilsEnvTests_h
