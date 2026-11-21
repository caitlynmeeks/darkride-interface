//
//  SnapshotWords.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SnapshotWords.h"

namespace snapshotwords {

QString sentence(Failure failure) {
    switch (failure) {
        case Failure::NoPicture:
            return QStringLiteral("Couldn't take the snapshot: the window was changing size just then. Try again.");
        case Failure::NoPicture360:
            return QStringLiteral("Couldn't take the 360 snapshot just then. Try again.");
        case Failure::NoGifFrames:
            return QStringLiteral("Couldn't make the GIF: the window changed size while it recorded. Try again.");
        case Failure::NoSecondCamera360:
            return QStringLiteral("360 snapshots aren't available with Vulkan yet. To take one, untick Developer > "
                                  "Render > Use Vulkan (experimental) and restart Darkride.");
        case Failure::NoSecondCamera:
            return QStringLiteral("This kind of snapshot isn't available with Vulkan yet. To take it, untick "
                                  "Developer > Render > Use Vulkan (experimental) and restart Darkride.");
        case Failure::DiskFull:
            return QStringLiteral("Couldn't save the snapshot: this computer's disk is full.");
        case Failure::FolderNotWritable:
            return QStringLiteral("Couldn't save the snapshot: Darkride can't write to its folder. Choose another in "
                                  "Settings > Snapshots.");
        case Failure::NotSaved:
            return QStringLiteral("Couldn't save the snapshot. Check its folder in Settings > Snapshots.");
        case Failure::NotSavedHere:
            return QStringLiteral("Couldn't save the snapshot on this computer. Try again.");
        case Failure::None:
            break;
    }
    return QString();
}

Failure whyNotSaved(qint64 bytesFree, qint64 bytesNeeded, bool folderWritable) {
    if (bytesFree >= 0 && bytesFree < bytesNeeded) {
        return Failure::DiskFull;
    }
    return folderWritable ? Failure::NotSaved : Failure::FolderNotWritable;
}

}
