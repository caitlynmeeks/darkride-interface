//
//  VulkanSilentEnd.h
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-27.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  THE MARKER OF A SILENT END: a small file beside the settings file. On Windows with the Vulkan view, a picture
//  that is lost while the main thread cannot answer ends the app after a fixed time with no dialog and nothing
//  saved (GraphicsBackendChoice.cpp, "THE NUMBER"). The thread that ends the app leaves this file first, so the
//  next start can say what happened, and can switch Vulkan off when it happens in two runs in a row.
//
//  The file holds ONE line and nothing else: this build's version, the time, and a count that is 1 or 2.
//  No address, no name, no path, no card. It is written with the system's plain open, write and close: no Qt, no
//  lock, no allocation (the main thread may be stuck holding any of them).
//
//  This file is the record only: make ready, leave, take. Nothing here decides anything. The rules are
//  VulkanStartDecision's; the callers are in GraphicsBackendChoice.cpp.
//
#ifndef hifi_VulkanSilentEnd_h
#define hifi_VulkanSilentEnd_h

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QtGlobal>

namespace graphics {
namespace silentend {

// The file's name, in one place. No picture's ending: a snapshot can never be saved under it.
extern const char* const FILE_NAME;

// More than this is never read from the file, and a file that holds more is not a marker.
extern const int MAX_BYTES;

// A time in the file may be this far ahead of the reader's clock and no further.
extern const qint64 CLOCK_SKEW_SECONDS;

// What a start found. `found` is true ONLY for a file that held exactly one well-formed line of THIS version, with
// a time that fits and a count of 1 or 2, AND that was removed. Everything else reads as "no marker".
struct Found {
    bool found { false };
    int count { 0 };      // 1: one silent end. 2: the run after it ended the same way
    qint64 time { 0 };    // seconds since 1970 (UTC), as the ending thread's clock had it
};

// The marker's place for this settings file: the same folder, the fixed name. Empty for an empty name.
QString pathBeside(const QString& settingsFile);

// THE RULES OF THE LINE, without a file: `<version>|<time>|<count>` and one line end, nothing before or after.
// version: exactly `version` (this build's; letters, digits and . _ + - only, 40 at most). time: digits only,
// from 2020 to `now` + CLOCK_SKEW_SECONDS. count: "1" or "2".
Found parse(const QByteArray& bytes, const QByteArray& version, qint64 now);

// THE NEXT START'S READ, main thread: reads at most MAX_BYTES + 1 bytes of the file at `path`, REMOVES THE FILE
// whatever it held, and answers by parse(). So a marker is counted once at most: one that cannot be removed is not
// counted at all. Only a plain file is opened (never a link, never a folder).
// notAMarker (optional): set true when something was at `path` that did not count (too big, another version, any
// other bytes, a link, a file that could not be removed), for the caller's one log line. Nothing is shown for it.
Found take(const QString& path, const QByteArray& version, qint64 now, bool* notAMarker = nullptr);

// MAKE READY, main thread, ONCE in a process, long before any end: keeps the path and the line's fixed part in
// fixed storage that nothing changes afterwards. False (and nothing kept): a second call, a path that does not fit,
// a version that is not plain text, a count that is not 1 or 2.
bool makeReady(const QString& path, const QByteArray& version, int count);

// THE LINE, made by hand (no formatted printing, no allocation): writes `<version>|<now>|<count>` and a line end
// into `line` and answers its length; 0 and nothing written when `line` holds fewer than LINE_CAPACITY bytes. No
// end mark is written. A version longer than 40 characters is cut there; a time below 0 or of more than 12 digits
// is written as 0 (the reader counts neither). leave() calls it with what makeReady kept; a test calls it directly.
extern const int LINE_CAPACITY;   // 40 + 1 + 12 + 1 + 1 + 1: the longest line there is
int makeLine(char* line, int capacity, const char* version, long long now, int count) noexcept;

// LEAVE THE MARKER. ANY THREAD. The system's open, one write, close: no Qt, no lock of ours, no allocation, and
// nothing of the C library's formatted printing (its locale lock may be held by the stuck thread); the line is made
// by hand in a buffer on the caller's stack. Nothing when makeReady has not answered true.
// THE FILE IS MADE NEW OR NOT AT ALL: anything already at the path (a file, a link, a folder) is left exactly as
// it is, never opened, never followed, never cut, and then there is no marker. (The next start's take() removes
// whatever is at the path, so a marker's place is free again after one start.)
// True: this call made the file. A step that fails is the end of it: no second try, nothing said.
// It can take as long as the disk takes: the caller must not depend on its return (GraphicsBackendChoice.cpp's
// second thread ends the app whether or not this came back).
bool leave() noexcept;

// TAKE BACK THE MARKER THIS PROCESS JUST LEFT. ANY THREAD; the system's plain remove, nothing else. For the one
// caller whose end turned out not to be silent after all: leave() answered true, and by then the main thread had
// begun the end by itself. Call it only after leave() answered true.
void takeBack() noexcept;

}   // namespace silentend
}   // namespace graphics

#endif // hifi_VulkanSilentEnd_h
