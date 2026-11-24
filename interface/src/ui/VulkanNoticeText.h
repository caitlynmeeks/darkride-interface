//
//  VulkanNoticeText.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The words and the rules of the "Use Vulkan (experimental)" notices, apart from the widgets that show them, so
//  they can be tested alone: which sentence each case gets (team/mary/brand/vulkan/VULKAN-WORDS.md: every sentence
//  here is from that file), the detail lines as capped plain text, and what the two things that can happen during a
//  run lead to (graphics::VulkanNotices). Nothing here is reachable from a script or from QML: plain C++, no slot,
//  no property, nothing invokable.
//
//  The whole file is empty unless the build has the setting (DARKRIDE_VULKAN_SETTING): a build without it carries
//  none of these sentences.
//

#ifndef hifi_VulkanNoticeText_h
#define hifi_VulkanNoticeText_h

#if DARKRIDE_VULKAN_SETTING

#include <functional>

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include "graphics/VulkanSetting.h"

namespace vulkannotice {

QString menuLabel();            // Developer > Render's item
QString tickedLine();           // the small notice after a tick
QString untickedLine();         // ... and after an untick
QString shadersPlainLine();     // a builder's shader drew plain

// A failure's dialog: a short title, one sentence, the detail lines behind Details, and ONE button that names what
// happens next.
struct Dialog {
    QString title;
    QString body;
    QString button;
};

// The dialog of a start that asked for Vulkan and didn't get it. False for the kinds that have none (None, and
// RunningWithoutPanels, which says nothing: no build offers the box without its panels drawn).
bool startDialogFor(graphics::BackendStartNotice::Kind kind, Dialog& dialog);

// The GPU was lost during a session: the app has to close. The setting is turned off before the dialog shows, so
// the body says what the next start will be.
Dialog gpuLostDialog();

// The view's picture could not be made again after a window or display change: the app has to close, the same way.
Dialog pictureLostDialog();

// A start with Vulkan failed late (the window was up already) and Darkride started again by itself, or the person
// opened it again: this launch runs on OpenGL and goes on. Not shown by any caller yet: the start that reports it
// comes with the panels step.
Dialog startedAgainDialog();

// A start with Vulkan failed late and Darkride could not start again: this launch has to close. It happens before the
// first picture and before any world, so this dialog is shown AS IT IS: no microphone sentence (nobody can hear the
// person yet) and no unsaved-scripts sentence (no script has been opened in this run). Not shown by any caller yet.
Dialog startCannotGoOnDialog();

// A dialog whose one button closes Darkride says, after its own sentences, whether the microphone is on: the view
// has stopped drawing, and the person can't see that people nearby still hear them. The state as the dialog opens.
QString microphoneLine(bool muted);
Dialog withMicrophone(const Dialog& dialog, bool muted);

// A dialog whose one button closes Darkride says, last in its body, what that loses: the Code panel's scripts with
// typing that isn't saved (worded as the quit check gives them: one is named, several are counted). "" and the
// dialog as it was when there are none. The terrain isn't named: it is saved before the app closes.
QString unsavedScriptsLine(const QStringList& names);
Dialog withUnsavedScripts(const Dialog& dialog, const QStringList& names);

// The detail lines as one plain text: at most MAX_DETAIL_LINES lines of at most MAX_DETAIL_LINE_LENGTH characters,
// control characters taken out (the lines carry text a driver supplies). Shown as plain text only.
const int MAX_DETAIL_LINES = 8;
const int MAX_DETAIL_LINE_LENGTH = 160;
QString detailsText(const QStringList& details);

// Listens to a run's notices and decides what is shown: the plain-shader line once a session, whatever the signal
// does (a world can cause that signal; it gets the fixed sentence and nothing of its own), and ONE closing dialog
// in a run: the lost GPU's or the lost picture's, whichever comes first (the app is closing after either). The
// showing itself is the caller's (two functions), so the rule is tested without a window.
class Listener : public QObject {
public:
    using ShowLine = std::function<void(const QString& line)>;
    using ShowClosing = std::function<void(const Dialog& dialog, const QString& details)>;

    Listener(ShowLine showLine, ShowClosing showClosing, QObject* parent = nullptr);

    // Called once per notices object, by the app's own start-up code.
    void listenTo(graphics::VulkanNotices* notices);

private:
    ShowLine _showLine;
    ShowClosing _showClosing;
    bool _shadersLineShown { false };
    bool _closingShown { false };
};

}   // namespace vulkannotice

#endif // DARKRIDE_VULKAN_SETTING

#endif // hifi_VulkanNoticeText_h
