//
//  SnapshotFrames.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Which of an animated Snap's captured frames go into its file: every frame in it has the size of the first one.
//  Apart from the capture so it can be tested alone.
//

#ifndef hifi_SnapshotFrames_h
#define hifi_SnapshotFrames_h

#include <QtCore/QSize>
#include <QtCore/QVector>
#include <QtGui/QImage>

namespace snapshotframes {

// The indices of the frames to write, in order: the frames that hold a picture of exactly the size of the first one
// that holds any. `size` is that size. Empty (and an empty size) when no frame holds a picture: no file is written.
// A frame of another size (the window changed shape during the capture) or with no picture is left out.
QVector<int> usable(const QVector<QImage>& frames, QSize& size);

}

#endif // hifi_SnapshotFrames_h
