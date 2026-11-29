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
//  This is the interface only. Nothing here starts Vulkan. The start reads the tick through vulkanSettingTicked()
//  (graphics/GraphicsBackendChoice.cpp, by the rules of graphics/VulkanStartDecision.h), and only on a platform
//  whose panels and menus are drawn in Vulkan (PANELS_DRAWN_IN_VULKAN below): elsewhere the item is not offered and
//  the key is never read. With the build option DARKRIDE_VULKAN_SETTING off (the default) the item is not offered,
//  no setting is named, read or stored, and nothing in this file runs unless a caller asks.
//
//  Everything here is plain C++ for the app's own code on the main thread. Nothing is invokable: no slot, no
//  property, no Q_INVOKABLE, and no object of this file is ever handed to a script engine or a QML context.
//
#ifndef hifi_VulkanSetting_h
#define hifi_VulkanSetting_h

#ifndef DARKRIDE_VULKAN_SETTING
#error "DARKRIDE_VULKAN_SETTING is defined as 0 or 1 by interface/CMakeLists.txt"
#endif

#include <functional>

#include <QtCore/QObject>
#include <QtCore/QStringList>

namespace graphics {

// "THIS PLATFORM'S PANELS AND MENUS ARE DRAWN IN VULKAN": one constant for the build. While it is false a tick
// could only give a 3D view with no menus over it, so the item is hidden and a start never reads the tick or the
// start mark. It turns true per platform, in that platform's own commit, when its panels step is in: the Mac with
// Qt 6 (master plan entry 61, the overlays and Web entities drawn in the Vulkan view), and Windows with Qt 6
// (entry 63, the same drawn through Direct3D 11's shared textures). A build with Qt 5 has no such step and stays
// false on both.
#if (defined(Q_OS_MACOS) || defined(Q_OS_WIN)) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
const bool PANELS_DRAWN_IN_VULKAN = true;
#else
const bool PANELS_DRAWN_IN_VULKAN = false;
#endif

// Whether this build shows the menu item at all: the build option is on, the platform is one the setting is
// offered on (macOS and Windows), and PANELS_DRAWN_IN_VULKAN. False = no item.
bool vulkanSettingOffered();

// The stored tick, as THIS version of the app reads it: a tick stored by another version reads as not ticked (an
// update unticks the box). Read when the menu is built or shown; never per frame or on a timer.
bool vulkanSettingTicked();

// Stores or clears the tick, with the app's version. Its one caller is the menu item's own click handler.
void setVulkanSettingTicked(bool ticked);

// THE ONE UNTICK THE APP MAKES BY ITSELF: clears the tick and SAVES it to the settings file before it returns (the
// settings' own writer is asked to write now and waited for: one small file write), so a process that ends right
// after starts on its usual graphics next time. The same private key as the functions above. Main thread. Its
// callers are the app's own failure paths and nothing else, all in graphics/GraphicsBackendChoice.cpp: a start
// that found the last one's mark, a probe that found no usable Vulkan, a view or a 2D layer panel that could not
// start, a start whose device stopped answering, and a picture lost during a run. A build without the setting:
// nothing is named, read or stored.
void untickVulkanSettingAndSave();

// The process's exit code after the picture was lost with Vulkan, whichever way the app closes: the closing dialog's
// button (the dialog's owner ends the loop with it) or at once. A runner stops on the code.
const int EXIT_CODE_AFTER_LOSS = 44;

// A lost picture's details for a person to pass on: the place, the result's number, the card and the driver. AT
// MOST FOUR lines, each ONE plain line of at most 120 characters: the card's and the driver's names are outside
// text, so what is not a printable character becomes a space, and what is too long is cut. Never a world's text, an
// address or a person's file path (the place is a fixed string of the app's own code).
QStringList lossDetails(const QString& place, int result, const QString& card, const QString& driver);

// What the person should be told about the last start, if anything. A value: settled before the Application exists
// and the same for the whole run. The kind picks the words (the words are not rendering's); the details are plain
// text lines (the step, the card, the driver, the time), a few at most.
struct BackendStartNotice {
    enum class Kind {
        None,                   // nothing to say (also when Vulkan was never asked for)
        NoVulkanHere,           // Vulkan was asked for and this computer has none
        CouldNotStart,          // Vulkan was asked for and could not start; the app is on its usual graphics
        HungLastTime,           // the last start with Vulkan hung; the box was unticked
        RunningWithoutPanels,   // Vulkan runs, in a build whose panels and menus are not drawn in its view yet
        StartedAgainAfterFailure,  // Vulkan could not go on during its start, and the app started again on its
                                   // usual graphics. Added after the first five: no earlier value moves. Nothing
                                   // returns it yet.
        SettingsNotSaved,          // the settings could not be saved before Vulkan was tried, so it was not tried:
                                   // the app is on its usual graphics and the box is as the person left it. Added
                                   // after the first six: no earlier value moves.
        // THE NEXT START AFTER A SILENT END (Windows: the last run with Vulkan was ended with no dialog because
        // graphics stopped responding; graphics/VulkanSilentEnd.h). Added last: no earlier value moves.
        SilentEndLastTime,         // once: the box is still on, and this start tries Vulkan again
        SilentEndAgain,            // the run after it ended the same way: this start has unticked the box
        SilentEndLastTimeNowOff    // once, and the box is off already (that run's own untick reached the disk)
    };
    Kind kind { Kind::None };
    QStringList details;
};

// What this start has to say: None until the start's decision sets something else.
BackendStartNotice backendStartNotice();

// THE CRASH-SAFE START'S WORDS IN THIS START'S DIALOG (ui/CrashStart.cpp, its only caller): one dialog says both.
// Main thread, before vulkanmenu::install() (the dialog is made when its timer fires and reads what was joined then).
// True when this start has a notice that makes a start dialog (vulkannotice::startDialogFor) and nothing has been
// joined yet: the paragraph goes under the notice's own words and the second button beside Continue, which stays
// the default. False otherwise (no such notice, a second call, or the dialog already made): the caller shows its own.
// onSecondButton runs only for that button (not Continue, Return, Escape or the close box), on the main thread from
// the event loop after the dialog has closed, never inside the closing, and not at all once the app's shutdown has
// begun. Defined in ui/VulkanMenuItem.cpp (DARKRIDE_VULKAN_SETTING builds only).
bool joinStartNotice(const QString& paragraph, const QString& secondButtonText, std::function<void()> onSecondButton);

// The start's decision sets it (graphics/GraphicsBackendChoice.cpp, its only caller): main thread, before the menu
// asks. The details are plain lines the caller has made from checked fields, a few at most.
void setBackendStartNotice(BackendStartNotice::Kind kind, const QStringList& details);

// The things that can happen DURING a run with Vulkan. Signals only. The app's one object is vulkanNotices()
// (below); a listener is written against the class and tested with its own object.
//
// A limit to know: a main thread stuck inside a graphics call when the GPU is lost cannot receive gpuLost. Whether
// that happens is not proven either way until the lost-device rehearsal.
class VulkanNotices : public QObject {
    Q_OBJECT
public:
    explicit VulkanNotices(QObject* parent = nullptr);

    // How many of the builders' shaders have been drawn plain so far. Main thread. (The app passes the backend's
    // count for the whole run, which never falls: GraphicsBackendChoice.cpp's once-a-second timer.)
    int shadersDrawnPlainCount() const { return _shadersDrawnPlain; }

    // The backend's side, main thread. noteShadersDrawnPlain keeps the count and sends shadersDrewPlain when the
    // count leaves zero (a count of zero arms it again; the app's caller never passes zero, so once a run). noteGpuLost sends gpuLost and
    // notePictureLost sends pictureLost: AT MOST ONE OF THE TWO, ONCE, in a run (after either, both do nothing).
    void noteShadersDrawnPlain(int count);
    void noteGpuLost(const QStringList& details);
    void notePictureLost(const QStringList& details);

    // A start with Vulkan that cannot go on after the app is up (its own panels and menus could not start): sends
    // startCannotGoOn. It is a closing kind like the two losses: AT MOST ONE of the three, ONCE, in a run. The
    // details are plain lines as lossDetails() makes them, never a world's text. Main thread. Its one caller is the
    // start's watch (graphics/GraphicsBackendChoice.cpp), and only by planAfterPanelFailure's answer.
    void noteStartCannotGoOn(const QStringList& details);

    // A panel stopped answering during a run and the app has to close, with the Vulkan setting LEFT AS IT IS (the
    // one closing kind that does not turn it off): sends panelStoppedResponding. A closing kind like the others: AT
    // MOST ONE of the four, ONCE, in a run. The details are plain lines the app's own code makes, never a world's
    // text. Main thread.
    void notePanelStoppedResponding(const QStringList& details);

    // A panel (a Web entity's in the world, or a docked one) could not start with Vulkan and shows its card: sends
    // panelCouldNotStart ONCE in a session, however many panels fail and whoever calls (the once is kept here), and
    // never after a closing signal. It carries the KIND of the first one that failed (the corner's line names it: "a
    // page" for a Web entity, "a panel" for a docked one) and nothing else: no entity, no address, no title. Main
    // thread.
    enum class PanelKind { DockedPanel, WebEntity };
    Q_ENUM(PanelKind)
    void notePanelCouldNotStart(PanelKind kind);

    // Whether anything is connected to that kind's signal now: with no receiver the app closes at once instead.
    // (for shadersDrewPlain: the app's caller waits to pass a count until something listens, so a count that left
    // zero before the corner text was connected at start-up is not sent to nobody)
    bool shadersDrewPlainHasReceiver() const;
    bool gpuLostHasReceiver() const;
    bool pictureLostHasReceiver() const;
    bool startCannotGoOnHasReceiver() const;
    bool panelStoppedRespondingHasReceiver() const;

    // A FACT FOR THE CLOSING DIALOG'S MICROPHONE LINE: true once the app's loss path has asked the audio client to
    // silence the microphone for the rest of this run and that request was accepted. Set by that path only, BEFORE
    // the loss's signal is sent, and never cleared; false until then and in every run without a loss. A plain bool
    // of the main thread: no Settings key, never saved, nothing a script, a QML page or a web page can write or
    // read. The saved mute setting is not touched by any of this.
    bool microphoneMutedForThisRun() const { return _microphoneMutedForThisRun; }
    void noteMicrophoneMutedForThisRun() { _microphoneMutedForThisRun = true; }

signals:
    void shadersDrewPlain(int count);
    void gpuLost(const QStringList& details);
    void pictureLost(const QStringList& details);
    void startCannotGoOn(const QStringList& details);
    void panelStoppedResponding(const QStringList& details);
    void panelCouldNotStart(graphics::VulkanNotices::PanelKind kind);

private:
    int _shadersDrawnPlain { 0 };
    bool _lossSent { false };
    bool _panelCouldNotStartSent { false };
    bool _microphoneMutedForThisRun { false };
};

// The app's one notices object: made at the first call (main thread, once the Application exists) and kept for the
// life of the process. Plain C++: never handed to a script engine or a QML context.
VulkanNotices* vulkanNotices();

}   // namespace graphics

#endif // hifi_VulkanSetting_h
