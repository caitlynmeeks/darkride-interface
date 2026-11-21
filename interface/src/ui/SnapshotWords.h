//
//  SnapshotWords.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  What the person reads when a snapshot couldn't be taken or saved: one fixed sentence for each way it fails.
//  Apart from the capture so it can be tested alone.
//

#ifndef hifi_SnapshotWords_h
#define hifi_SnapshotWords_h

#include <QtCore/QString>

namespace snapshotwords {

enum class Failure {
    None,
    NoPicture,            // the view gave no picture for this frame
    NoPicture360,         // a 360 snapshot none of whose sides got a picture, where the second camera has them
    NoGifFrames,          // an animated snapshot with no frame to write
    NoSecondCamera360,    // a 360 snapshot where the graphics in use give the second camera no picture
    NoSecondCamera,       // a second-camera snapshot there
    DiskFull,
    FolderNotWritable,    // also: the person closed the chooser for another folder
    NotSaved,             // the file couldn't be written, for another reason
    NotSavedHere          // a snapshot on its way to the user's files couldn't wait in Darkride's own folder
};

// The sentence for a failure; empty for None. Fixed text: no path, name or address goes into it.
QString sentence(Failure failure);

// Why a picture that exists couldn't be written: DiskFull when fewer than `bytesNeeded` bytes are free
// (`bytesFree` below 0 = not known), else FolderNotWritable when the folder can't be written to, else NotSaved.
Failure whyNotSaved(qint64 bytesFree, qint64 bytesNeeded, bool folderWritable);

}

#endif // hifi_SnapshotWords_h
