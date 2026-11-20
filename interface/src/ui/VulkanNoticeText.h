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
QString withoutPanelsLine();    // a Vulkan run in a build whose panels aren't drawn in its view yet
QString shadersPlainLine();     // a builder's shader drew plain

// A failure's dialog: a short title, one sentence, the detail lines behind Details, and ONE button that names what
// happens next.
struct Dialog {
    QString title;
    QString body;
    QString button;
};

// The dialog of a start that asked for Vulkan and didn't get it. False for the kinds that have none (None, and
// RunningWithoutPanels, which is a small notice: withoutPanelsLine).
bool startDialogFor(graphics::BackendStartNotice::Kind kind, Dialog& dialog);

// The GPU was lost during a session: the app has to close.
Dialog gpuLostDialog();

// The detail lines as one plain text: at most MAX_DETAIL_LINES lines of at most MAX_DETAIL_LINE_LENGTH characters,
// control characters taken out (the lines carry text a driver supplies). Shown as plain text only.
const int MAX_DETAIL_LINES = 8;
const int MAX_DETAIL_LINE_LENGTH = 160;
QString detailsText(const QStringList& details);

// Listens to a run's notices and decides what is shown: the plain-shader line once a session, whatever the signal
// does (a world can cause that signal; it gets the fixed sentence and nothing of its own), and the lost-GPU dialog
// once. The showing itself is the caller's (two functions), so the rule is tested without a window.
class Listener : public QObject {
public:
    using ShowLine = std::function<void(const QString& line)>;
    using ShowGpuLost = std::function<void(const Dialog& dialog, const QString& details)>;

    Listener(ShowLine showLine, ShowGpuLost showGpuLost, QObject* parent = nullptr);

    // Called once per notices object, by the app's own start-up code.
    void listenTo(graphics::VulkanNotices* notices);

private:
    ShowLine _showLine;
    ShowGpuLost _showGpuLost;
    bool _shadersLineShown { false };
    bool _gpuLostShown { false };
};

}   // namespace vulkannotice

#endif // DARKRIDE_VULKAN_SETTING

#endif // hifi_VulkanNoticeText_h
