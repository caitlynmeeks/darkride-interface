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
    return QStringLiteral("Darkride goes back to its usual graphics (OpenGL) the next time it starts.");
}

QString withoutPanelsLine() {
    return QStringLiteral("Drawing with Vulkan (experimental). The panels over the view and web pages in worlds "
                          "don't show yet.");
}

QString shadersPlainLine() {
    return QStringLiteral("Shaders in this world show plain with Vulkan for now.");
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
            dialog = { QStringLiteral("Vulkan stopped answering last time"),
                       QStringLiteral("Darkride closed while starting with Vulkan. It's using its usual graphics "
                                      "(OpenGL) now, and the Vulkan setting is off."),
                       QStringLiteral("Continue") };
            return true;
        case Kind::None:
        case Kind::RunningWithoutPanels:
            break;
    }
    return false;
}

Dialog gpuLostDialog() {
    return { QStringLiteral("Graphics stopped working"),
             QStringLiteral("Darkride needs to close. Open it again to carry on with its usual graphics (OpenGL)."),
             QStringLiteral("Close Darkride") };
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

Listener::Listener(ShowLine showLine, ShowGpuLost showGpuLost, QObject* parent) :
    QObject(parent), _showLine(std::move(showLine)), _showGpuLost(std::move(showGpuLost)) {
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
        if (!_gpuLostShown) {
            _gpuLostShown = true;
            _showGpuLost(gpuLostDialog(), detailsText(details));
        }
    });
}

}   // namespace vulkannotice

#endif // DARKRIDE_VULKAN_SETTING
