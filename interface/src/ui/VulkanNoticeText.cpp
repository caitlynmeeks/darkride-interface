//
//  VulkanNoticeText.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "VulkanNoticeText.h"

#if DARKRIDE_VULKAN_SETTING

namespace vulkannotice {

QString menuLabel() {
    return QStringLiteral("Use Vulkan (experimental)");
}

QString tickedLine() {
    return QStringLiteral("Vulkan takes effect the next time you start Darkride.");
}

QString untickedLine() {
    return QStringLiteral("The usual graphics (OpenGL) return the next time you start Darkride.");
}

QString shadersPlainLine() {
    return QStringLiteral("Shaders in this world show plain with Vulkan for now.");
}

QString panelCardTitle() {
    return QStringLiteral("Vulkan couldn't show this panel");
}

QString panelCardLine() {
    return QStringLiteral("To see it, untick Developer > Render > Use Vulkan (experimental) and restart Darkride.");
}

QString panelCouldNotShowLine(PanelKind kind) {
    if (kind == PanelKind::WebEntity) {
        return QStringLiteral("Vulkan couldn't show a page. To see it, use the usual graphics (OpenGL).");
    }
    return QStringLiteral("Vulkan couldn't show a panel. To see it, use the usual graphics (OpenGL).");
}

bool startDialogFor(graphics::BackendStartNotice::Kind kind, Dialog& dialog) {
    using Kind = graphics::BackendStartNotice::Kind;
    switch (kind) {
        case Kind::NoVulkanHere:
            dialog = { QStringLiteral("Vulkan isn't available on this computer"),
                       QStringLiteral("Darkride is using its usual graphics (OpenGL), and the Vulkan setting is off "
                                      "again."),
                       QStringLiteral("Continue") };
            return true;
        case Kind::CouldNotStart:
            dialog = { QStringLiteral("Vulkan couldn't start"),
                       QStringLiteral("Darkride is using its usual graphics (OpenGL), and the Vulkan setting is off "
                                      "again."),
                       QStringLiteral("Continue") };
            return true;
        case Kind::HungLastTime:
            dialog = { QStringLiteral("Vulkan couldn't start last time"),
                       QStringLiteral("Darkride didn't finish starting with Vulkan. It's using its usual graphics "
                                      "(OpenGL) now, and the Vulkan setting is off."),
                       QStringLiteral("Continue") };
            return true;
        case Kind::StartedAgainAfterFailure:
            dialog = startedAgainDialog();
            return true;
        case Kind::SettingsNotSaved:
            // the box is NOT said to be off: nothing of Vulkan's failed and the setting was left as it was
            dialog = { QStringLiteral("Vulkan couldn't start"),
                       QStringLiteral("Darkride couldn't save its settings, so it's using its usual graphics (OpenGL). "
                                      "Check that your disk isn't full, then restart Darkride."),
                       QStringLiteral("Continue") };
            return true;
        // the next start after a silent end (team/mary/brand/vulkan/VULKAN-WORDS.md, draft 41): one first sentence,
        // then what the setting is now
        case Kind::SilentEndLastTime:
            dialog = { QStringLiteral("Graphics stopped responding last time"),
                       QStringLiteral("Darkride had to close, and it couldn't say so at the time. The Vulkan setting is "
                                      "still on. If this happens again next time, Darkride turns it off."),
                       QStringLiteral("Continue") };
            return true;
        case Kind::SilentEndAgain:
            dialog = { QStringLiteral("Graphics stopped responding again"),
                       QStringLiteral("Darkride had to close, and it couldn't say so at the time. It's using its usual "
                                      "graphics (OpenGL) now, and the Vulkan setting is off."),
                       QStringLiteral("Continue") };
            return true;
        case Kind::SilentEndLastTimeNowOff:
            dialog = { QStringLiteral("Graphics stopped responding last time"),
                       QStringLiteral("Darkride had to close, and it couldn't say so at the time. It's using its usual "
                                      "graphics (OpenGL) now, and the Vulkan setting is off."),
                       QStringLiteral("Continue") };
            return true;
        case Kind::None:
        case Kind::RunningWithoutPanels:
            break;
    }
    return false;
}

// the closing dialogs' shared sentences: the setting is already off when one shows
static QString closingBody() {
    return QStringLiteral("Darkride needs to close. The Vulkan setting is now off, so when you open it again it uses its "
                          "usual graphics (OpenGL).");
}

Dialog gpuLostDialog() {
    return { QStringLiteral("Graphics stopped working"), closingBody(), QStringLiteral("Close Darkride") };
}

Dialog startedAgainDialog() {
    return { QStringLiteral("Vulkan couldn't start"),
             QStringLiteral("Darkride started again with its usual graphics (OpenGL), and the Vulkan setting is off."),
             QStringLiteral("Continue") };
}

Dialog startCannotGoOnDialog() {
    return { QStringLiteral("Vulkan couldn't start"), closingBody(), QStringLiteral("Close Darkride") };
}

Dialog pictureLostDialog() {
    return { QStringLiteral("Vulkan couldn't redraw the window"),
             QStringLiteral("This happened after the window or display changed. ") + closingBody(),
             QStringLiteral("Close Darkride") };
}

// the one closing dialog that leaves the setting on: its own sentences, never closingBody()'s. The menu item is
// named by its own label, so the two cannot drift apart
Dialog panelStoppedDialog() {
    return { QStringLiteral("A panel stopped responding"),
             QStringLiteral("Darkride needs to close. The Vulkan setting is still on, so when you open it again it uses "
                            "Vulkan. If this happens again, untick Developer > Render > %1.").arg(menuLabel()),
             QStringLiteral("Close Darkride") };
}

QString microphoneLine(bool muted) {
    return muted ? QStringLiteral("Your microphone is muted.")
                 : QStringLiteral("Your microphone is on: people nearby can hear you.");
}

// A closing dialog's body is two paragraphs: what happened and what comes next, then what it means right now (the
// microphone, the unsaved scripts), which sits just above the button. popup::Alert draws the break between them.
static QString paragraphBreak() {
    return QStringLiteral("\n\n");
}

Dialog withMicrophone(const Dialog& dialog, bool muted) {
    return { dialog.title, dialog.body + paragraphBreak() + microphoneLine(muted), dialog.button };
}

QString unsavedScriptsLine(const QStringList& names) {
    if (names.isEmpty()) {
        return QString();
    }
    // one script as the Code panel words it (its name already one plain short line in quotes); several counted
    const QString name = names.size() == 1 ? names.first() : QString();
    return QStringLiteral("Your changes to %1 since you last saved will be lost.")
        .arg(!name.isEmpty() ? name : names.size() == 1 ? QStringLiteral("1 script")
                                                         : QStringLiteral("%1 scripts").arg(names.size()));
}

Dialog withUnsavedScripts(const Dialog& dialog, const QStringList& names) {
    const QString line = unsavedScriptsLine(names);
    if (line.isEmpty()) {
        return dialog;
    }
    // after the microphone's sentence in the second paragraph; it starts that paragraph where there is none
    const QString join = dialog.body.contains(paragraphBreak()) ? QStringLiteral(" ") : paragraphBreak();
    return { dialog.title, dialog.body + join + line, dialog.button };
}

QString detailsText(const QStringList& details) {
    QStringList lines;
    for (const QString& detail : details) {
        if (lines.size() == MAX_DETAIL_LINES) {
            break;
        }
        QString line;
        line.reserve(qMin(detail.size(), MAX_DETAIL_LINE_LENGTH));
        for (const QChar c : detail) {
            if (line.size() == MAX_DETAIL_LINE_LENGTH) {
                break;
            }
            // one line stays one line: no line break, tab or other control character from outside
            line.append(c.isPrint() ? c : QChar(' '));
        }
        line = line.trimmed();
        if (!line.isEmpty()) {
            lines.append(line);
        }
    }
    return lines.join('\n');
}

Listener::Listener(ShowLine showLine, ShowClosing showClosing, QObject* parent) :
    QObject(parent), _showLine(std::move(showLine)), _showClosing(std::move(showClosing)) {
}

void Listener::listenTo(graphics::VulkanNotices* notices) {
    if (!notices) {
        return;
    }
    connect(notices, &graphics::VulkanNotices::shadersDrewPlain, this, [this](int) {
        // once a session, however often it is sent; the count stays in the log (rendering's)
        if (!_shadersLineShown) {
            _shadersLineShown = true;
            _showLine(shadersPlainLine());
        }
    });
    connect(notices, &graphics::VulkanNotices::gpuLost, this, [this](const QStringList& details) {
        if (!_closingShown) {
            _closingShown = true;
            _showClosing(gpuLostDialog(), detailsText(details));
        }
    });
    connect(notices, &graphics::VulkanNotices::pictureLost, this, [this](const QStringList& details) {
        if (!_closingShown) {
            _closingShown = true;
            _showClosing(pictureLostDialog(), detailsText(details));
        }
    });
    // a panel that stopped responding closes the app as the two losses do: the same way of showing
    connect(notices, &graphics::VulkanNotices::panelStoppedResponding, this, [this](const QStringList& details) {
        if (!_closingShown) {
            _closingShown = true;
            _showClosing(panelStoppedDialog(), detailsText(details));
        }
    });
    // a start that cannot go on is a closing dialog too, shown as it is: one in a run with the two losses
    connect(notices, &graphics::VulkanNotices::startCannotGoOn, this, [this](const QStringList& details) {
        if (!_closingShown) {
            _closingShown = true;
            const ShowClosing& show = _showStartCannotGoOn ? _showStartCannotGoOn : _showClosing;
            show(startCannotGoOnDialog(), detailsText(details));
        }
    });
    connect(notices, &graphics::VulkanNotices::panelCouldNotStart, this,
            [this](PanelKind kind) { panelCouldNotStart(kind); });
}

void Listener::panelCouldNotStart(PanelKind kind) {
    if (_panelLineShown || _closingShown) {
        return;
    }
    if (_panelLineHeld) {
        kind = _heldPanelKind;   // the line names the kind that failed first, whatever is told while it is held
    }
    if (_isLoading && _isLoading()) {
        _panelLineHeld = true;
        _heldPanelKind = kind;
        return;
    }
    _panelLineShown = true;
    _panelLineHeld = false;
    _showLine(panelCouldNotShowLine(kind));
}

void Listener::loadingEnded() {
    if (_panelLineHeld) {
        panelCouldNotStart(_heldPanelKind);   // shown now, or held on if a world is loading again already
    }
}

}   // namespace vulkannotice

#endif // DARKRIDE_VULKAN_SETTING
