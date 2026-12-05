//
//  WalkThroughWallsTests.h
//  tests/walk-through-walls/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WalkThroughWallsTests_h
#define hifi_WalkThroughWallsTests_h

#include <QtCore/QObject>
#include <QtCore/QTemporaryDir>

class WalkThroughWallsTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    // ticked by a click, then quit and start again: the next start is unticked, and nothing triggers the item
    void testATickIsNotKeptForTheNextStart();
    // unticked by a click, then quit and start again: unticked
    void testAnUntickIsNotKeptEither();
    // the tick follows the avatar (a seat, a vehicle, a script) as setChecked: no setting is written, the item's
    // handler doesn't run, and a save after it keeps no tick for the item
    void testAFollowWritesNothing();
    // a tick an older version saved (with the saved-ticks record naming it) is not loaded and triggers nothing
    void testAnOldSavedTickIsNotLoaded();

private:
    QTemporaryDir _settingsFolder;
    bool _walled { false };
};

#endif  // hifi_WalkThroughWallsTests_h
