//
//  VulkanSetting.h
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-20.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  What the Developer > Render "Use Vulkan (experimental)" menu item builds against: whether this build offers the
//  item, the stored tick, the notice of the last start, and the two things that can happen during a run. The menu
//  never names the Settings key; it calls the functions below.
//
//  This is the interface only. Nothing here starts Vulkan and nothing reads the tick at start-up: a ticked box still
//  starts OpenGL until the Vulkan backend arrives. With the build option DARKRIDE_VULKAN_SETTING off (the default,
//  and every shipped build) the item is not offered, no setting is named, read or stored, and nothing in this file
//  runs unless a caller asks.
//
//  Everything here is plain C++ for the app's own code on the main thread. Nothing is invokable: no slot, no
//  property, no Q_INVOKABLE, and no object of this file is ever handed to a script engine or a QML context.
//
#ifndef hifi_VulkanSetting_h
#define hifi_VulkanSetting_h

#ifndef DARKRIDE_VULKAN_SETTING
#error "DARKRIDE_VULKAN_SETTING is defined as 0 or 1 by interface/CMakeLists.txt"
#endif

#include <QtCore/QObject>
#include <QtCore/QStringList>

namespace graphics {

// Whether this build shows the menu item at all: the build option is on and the platform is one the setting is
// offered on (macOS and Windows). False = no item.
bool vulkanSettingOffered();

// The stored tick, as THIS version of the app reads it: a tick stored by another version reads as not ticked (an
// update unticks the box). Read when the menu is built or shown; never per frame or on a timer.
bool vulkanSettingTicked();

// Stores or clears the tick, with the app's version. Its one caller is the menu item's own click handler.
void setVulkanSettingTicked(bool ticked);

// What the person should be told about the last start, if anything. A value: settled before the Application exists
// and the same for the whole run. The kind picks the words (the words are not rendering's); the details are plain
// text lines (the step, the card, the driver, the time), a few at most.
struct BackendStartNotice {
    enum class Kind {
        None,                   // nothing to say (also when Vulkan was never asked for)
        NoVulkanHere,           // Vulkan was asked for and this computer has none
        CouldNotStart,          // Vulkan was asked for and could not start; the app is on its usual graphics
        HungLastTime,           // the last start with Vulkan hung; the box was unticked
        RunningWithoutPanels    // Vulkan runs, in a build whose panels and menus are not drawn in its view yet
    };
    Kind kind { Kind::None };
    QStringList details;
};

// Until the Vulkan backend arrives: always None, with no details.
BackendStartNotice backendStartNotice();

// The two things that can happen DURING a run with Vulkan. Signals only. Until the Vulkan backend arrives nothing in
// the app makes one of these or connects to one; a listener is written against the class and tested with its own
// object.
//
// A limit to know: a main thread stuck inside a graphics call when the GPU is lost cannot receive gpuLost. Whether
// that happens is not proven either way until the lost-device rehearsal.
class VulkanNotices : public QObject {
    Q_OBJECT
public:
    explicit VulkanNotices(QObject* parent = nullptr);

    // How many of the builders' shaders are drawn plain in the shown world. Main thread.
    int shadersDrawnPlainCount() const { return _shadersDrawnPlain; }

    // The backend's side, main thread. noteShadersDrawnPlain keeps the count and sends shadersDrewPlain when the
    // count leaves zero (once per arrival: a count of zero arms it again). noteGpuLost sends gpuLost at most once
    // in a run.
    void noteShadersDrawnPlain(int count);
    void noteGpuLost(const QStringList& details);

signals:
    void shadersDrewPlain(int count);
    void gpuLost(const QStringList& details);

private:
    int _shadersDrawnPlain { 0 };
    bool _gpuLostSent { false };
};

}   // namespace graphics

#endif // hifi_VulkanSetting_h
