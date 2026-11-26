//
//  MetalSurfacesLastReleaseTests.h
//  tests/metal-surfaces/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_MetalSurfacesLastReleaseTests_h
#define hifi_MetalSurfacesLastReleaseTests_h

#include <QtCore/QObject>

/// A panel's real shared surfaces when the 3D side's reference is the last one to go, after the panel's own.
class MetalSurfacesLastReleaseTests : public QObject {
    Q_OBJECT
private slots:
    void testTheHeldPictureGoesWithTheLastReference();
    void testAGiveBackAfterThePanelHasGone();
    void testAPanelThatNeverClosed();
};

#endif // hifi_MetalSurfacesLastReleaseTests_h
