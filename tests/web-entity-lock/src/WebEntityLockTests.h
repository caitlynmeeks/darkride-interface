//
//  WebEntityLockTests.h
//  tests/web-entity-lock/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WebEntityLockTests_h
#define hifi_WebEntityLockTests_h

#include <QtCore/QObject>

class WebEntityLockTests : public QObject {
    Q_OBJECT
private slots:
    // the lock's rule: held for writing by a thread, it cannot be taken for reading by that thread
    void testWriteHolderCannotRead();
    // the renderer's source: the page surface is resized after the write lock is let go
    void testResizeOutsideTheLockBySource();
    // the renderer's source: on the main thread the event handler is answered without the lock
    void testEventHandlerOnMainBySource();
    // the renderer's source: the calls into the surface under the update's write lock are the listed ones
    void testSurfaceCallsUnderTheLockBySource();
};

#endif // hifi_WebEntityLockTests_h
