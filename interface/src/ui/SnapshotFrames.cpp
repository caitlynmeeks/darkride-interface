//
//  SnapshotFrames.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SnapshotFrames.h"

namespace snapshotframes {

QVector<int> usable(const QVector<QImage>& frames, QSize& size) {
    QVector<int> indices;
    size = QSize();
    for (int i = 0; i < frames.size(); i++) {
        const QImage& frame = frames[i];
        if (frame.isNull() || frame.width() <= 0 || frame.height() <= 0) {
            continue;
        }
        if (indices.isEmpty()) {
            size = frame.size();
        } else if (frame.size() != size) {
            continue;
        }
        indices.append(i);
    }
    return indices;
}

}
