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

// One panel Vulkan couldn't show while the rest draws: a card stands in the panel's place with a title and one line
// (the step that changes the cause), and the first such panel of a session also gets the corner's line, which only
// points. The card's title and line here are the docked panel's (ui/QmlDock.cpp); a Web entity's card says "this page"
// in its own pictures (the renderer's), and the corner's line names the kind that failed first.
QString panelCardTitle();
QString panelCardLine();
using PanelKind = graphics::VulkanNotices::PanelKind;
QString panelCouldNotShowLine(PanelKind kind);   // the corner's line: "a page" for a Web entity, "a panel" for a docked one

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

// A panel stopped responding during a session: the app has to close, and this is the ONE closing dialog whose
// setting is NOT turned off (nothing showed that the card cannot run Vulkan), so its body says the next start uses
// Vulkan again and how to turn it off. Shown as the two losses' dialogs are (the microphone, the unsaved scripts).
Dialog panelStoppedDialog();

// A start with Vulkan failed late (the window was up already) and Darkride started again by itself, or the person
// opened it again: this launch runs on OpenGL and goes on. The start notice's kind StartedAgainAfterFailure
// (startDialogFor).
Dialog startedAgainDialog();

// A start with Vulkan failed late and Darkride could not start again: this launch has to close. It happens before the
// first picture and before any world, so this dialog is shown AS IT IS: no microphone sentence (nobody can hear the
// person yet) and no unsaved-scripts sentence (no script has been opened in this run). The notices' startCannotGoOn
// (Listener).
Dialog startCannotGoOnDialog();

// A dialog whose one button closes Darkride says, after its own sentences, whether the microphone is on: the view
// has stopped drawing, and the person can't see that people nearby still hear them. The state as the dialog opens.
QString microphoneLine(bool muted);
Dialog withMicrophone(const Dialog& dialog, bool muted);

// A start's dialog with the crash-safe start's sentence as a paragraph of its own after the notice's words
// (graphics::joinStartNotice); the title and the button are the notice's.
Dialog withJoinedParagraph(const Dialog& dialog, const QString& paragraph);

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
// in a run: the lost GPU's, the lost picture's or the stopped panel's, whichever comes first (the app is closing
// after any of them). The
// showing itself is the caller's (two functions), so the rule is tested without a window.
class Listener : public QObject {
public:
    using ShowLine = std::function<void(const QString& line)>;
    using ShowClosing = std::function<void(const Dialog& dialog, const QString& details)>;

    Listener(ShowLine showLine, ShowClosing showClosing, QObject* parent = nullptr);

    // Called once per notices object, by the app's own start-up code.
    void listenTo(graphics::VulkanNotices* notices);

    // How the dialog of a start that cannot go on is shown: as it is, with no sentence added (startCannotGoOnDialog).
    // Not set: shown as the losses' dialogs are, so there is a dialog in any case.
    void setShowStartCannotGoOn(ShowClosing show) { _showStartCannotGoOn = std::move(show); }

    // The corner's line for a panel Vulkan couldn't show: once a session, and never while a world is loading. The
    // sender has already waited until a card stood 2 s (graphics::VulkanNotices), so a try that works at once says
    // nothing. Told while a world loads, the line is held and shown by loadingEnded(); the caller asks whether one
    // loads through setLoadingCheck (none set: never held) and calls loadingEnded() when the loading screen goes.
    // After a closing dialog nothing more is said: the app is closing.
    using IsLoading = std::function<bool()>;
    void setLoadingCheck(IsLoading isLoading) { _isLoading = std::move(isLoading); }
    void panelCouldNotStart(PanelKind kind);   // the line names the kind told first, held or not
    void loadingEnded();

private:
    ShowLine _showLine;
    ShowClosing _showClosing;
    ShowClosing _showStartCannotGoOn;
    IsLoading _isLoading;
    bool _shadersLineShown { false };
    bool _closingShown { false };
    bool _panelLineShown { false };
    bool _panelLineHeld { false };
    PanelKind _heldPanelKind { PanelKind::DockedPanel };   // read only while _panelLineHeld
};

}   // namespace vulkannotice

#endif // DARKRIDE_VULKAN_SETTING

#endif // hifi_VulkanNoticeText_h
