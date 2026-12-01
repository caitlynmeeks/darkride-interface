//
//  ChosenFolder.h
//  interface/src/editor/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Where Build mode's file choosers open: Upload to My Files, the Inspector's Choose an Image and the terrain's Choose
//  a Brush Image share one folder, the one the last file was chosen from in any of them, so a builder working in one
//  folder finds it there every time. Kept for this run only, as Import Entities keeps its own; the home folder until
//  a file is chosen, or when the folder has gone since. The main thread's alone (the choosers are dialogs).
//

#pragma once

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QString>

namespace chosenfolder {

inline QString& last() {
    static QString folder;
    return folder;
}

// the folder a chooser opens at
inline QString start() {
    const QString& folder = last();
    return !folder.isEmpty() && QDir(folder).exists() ? folder : QDir::homePath();
}

// a file was chosen: its folder is where the next chooser opens
inline void remember(const QString& file) {
    if (!file.isEmpty()) {
        last() = QFileInfo(file).absolutePath();
    }
}

}  // namespace chosenfolder
