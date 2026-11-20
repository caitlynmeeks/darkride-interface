//
//  PathUtilsNoAppTests.h
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PathUtilsNoAppTests_h
#define hifi_PathUtilsNoAppTests_h

#include <QtCore/QObject>

// The local data path with no application object: main() writes the running marker before it makes one.
class PathUtilsNoAppTests : public QObject {
    Q_OBJECT
private slots:
    void testNoApplicationObject();
    void testDefaultPathUnchanged();
    void testOverrideNamedAtStart();
    void testRunningMarkerFollowsOverride();
};

#endif // hifi_PathUtilsNoAppTests_h
