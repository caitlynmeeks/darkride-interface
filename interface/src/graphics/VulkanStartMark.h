//
//  VulkanStartMark.h
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  THE START MARK: a small record in the settings file that says "a start with Vulkan is under way". It is written
//  to disk before the first call into a Vulkan library and cleared once frames are really being shown, so a start
//  that hangs, crashes or is ended by force leaves it behind, and the next start can see that and use the usual
//  graphics (OpenGL).
//
//  This file is the record only: write, read, clear, and "does the start that wrote it still run". Nothing here
//  decides anything and nothing here touches Vulkan. Its callers are in graphics/GraphicsBackendChoice.cpp.
//
//  Plain C++ for the app's own code on the main thread. Nothing is invokable: no slot, no property, no object, and
//  the key sits under the settings' private group, which no script may write. With the build option
//  DARKRIDE_VULKAN_SETTING off, nothing is named, read or stored.
//
#ifndef hifi_VulkanStartMark_h
#define hifi_VulkanStartMark_h

#ifndef DARKRIDE_VULKAN_SETTING
#error "DARKRIDE_VULKAN_SETTING is defined as 0 or 1 by interface/CMakeLists.txt"
#endif

#include <QtCore/QString>
#include <QtCore/QtGlobal>

namespace graphics {

// How far the start had got when the mark was last written. A closed list: nothing else is ever stored or shown.
enum class StartStage {
    Probe,   // before the Vulkan library is opened
    View,    // before the view's start
    Frame    // the view started; frames are not yet known to be shown
};

// The stage's word as it is stored and shown: "probe", "view" or "frame".
const char* startStageWord(StartStage stage);

// What a read found. `found` is true for ANY stored value that is not empty, readable or not, this version's or
// another's. Each field is checked on its own and never passed on as it was stored: a field that does not fit
// reads as "unknown" (the texts) or 0 (the numbers).
struct StartMark {
    bool found { false };
    QString version { QStringLiteral("unknown") };   // letters, digits and . _ + - only, 40 characters at most
    QString stage { QStringLiteral("unknown") };     // one of the three stage words
    qint64 time { 0 };                               // seconds since 1970 (UTC) when it was written
    qint64 processId { 0 };                          // the process that wrote it
};

// Stores the mark for this stage, has the settings file written NOW and waits for it, then READS THE FILE BACK
// from disk. True only if the mark is in the file. False = the mark is not on disk (a folder that cannot be
// written, a full disk): the stored value is put back to what it was before the call (empty at a first write; the
// earlier stage's mark at a later one, so that mark is never erased by a write that failed), and the caller must
// not touch Vulkan. Main thread.
bool writeStartMark(StartStage stage);

// The mark as it is stored now. Main thread. One read of a setting already in memory: no file is opened.
StartMark readStartMark();

// Clears the mark (an empty value, not a removed key). saveNow true: written to the file and waited for, as
// writeStartMark does. False: left to the settings' usual writer, within a few seconds; nothing waits.
void clearStartMark(bool saveNow);

// Whether the start that wrote this mark is still running: a live process with the mark's id that IS this app
// (the same program file) and that started no later than the mark's time. False for everything else: an id of 1
// or less, this process's own id (no mark of ours is written before the first read, so that is an old mark and a
// reused id), another program's process, another user's, a process that started after the mark was written.
bool markWriterStillRuns(const StartMark& mark);

}   // namespace graphics

#endif // hifi_VulkanStartMark_h
