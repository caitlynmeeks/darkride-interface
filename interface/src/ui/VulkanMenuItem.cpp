//
//  VulkanMenuItem.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "VulkanMenuItem.h"

#if DARKRIDE_VULKAN_SETTING

#include <functional>
#include <vector>

#include <QtCore/QList>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QAction>   // Qt 6 keeps it in QtGui, Qt 5 in QtWidgets
#include <QtWidgets/QMenu>

#include <AudioScriptingInterface.h>
#include <DependencyManager.h>
#include <ui/Menu.h>

#include "Application.h"
#include "InterfaceLogging.h"
#include "MainWindow.h"
#include "scripting/Audio.h"
#include "scripting/WindowScriptingInterface.h"
#include "graphics/GraphicsBackendChoice.h"
#include "graphics/VulkanSetting.h"
#include "ui/MenuCut.h"
#include "ui/Popup.h"
#include "ui/QuitCheck.h"
#include "ui/VulkanQuitEventMac.h"
#include "ui/VulkanNoticeText.h"

// What the crash-safe start joined to this start's dialog (graphics::joinStartNotice): main thread only.
namespace {
struct JoinedStart {
    bool joined { false };
    bool dialogMade { false };   // the start's timer has fired: a join after it would never be shown
    QString paragraph;
    QString secondButton;
    std::function<void()> onSecondButton;
};
JoinedStart& joinedStart() {
    static JoinedStart joined;
    return joined;
}
}   // namespace

bool graphics::joinStartNotice(const QString& paragraph, const QString& secondButtonText,
                               std::function<void()> onSecondButton) {
    JoinedStart& joined = joinedStart();
    vulkannotice::Dialog dialog;
    if (joined.joined || joined.dialogMade || paragraph.isEmpty() || secondButtonText.isEmpty()
        || !vulkannotice::startDialogFor(graphics::backendStartNotice().kind, dialog)) {
        return false;
    }
    joined.joined = true;
    joined.paragraph = paragraph;
    joined.secondButton = secondButtonText;
    joined.onSecondButton = std::move(onSecondButton);
    // the fact only: the words are the caller's and fixed, and no place or link is in them
    qCDebug(interfaceapp) << "Vulkan notice: the crash-safe start's sentence and way back join the start dialog";
    return true;
}

namespace vulkanmenu {

// long enough to read a sentence; a click takes it away sooner
static const int LINE_MS = 7000;
// the window is up and its first picture drawn before a start's notice comes
static const int START_NOTICE_DELAY_MS = 2500;
// the longest a loading screen holds the "couldn't show a panel" line back: the screen's own longest stay is a world
// that is being started and then arrives (scripts/system/worldLoading.js: STARTING_LIMIT 660 s, then TIME_LIMIT 90 s),
// and a script that keeps one up for longer doesn't keep the line away. The card itself never waits.
static const int LOADING_HOLD_MS = (660 + 90 + 30) * 1000;

static void showLine(const QString& line) {
    // the sentence alone: no title
    new popup::Banner(popup::appIcon(), QString(), line, qApp->getWindow(), LINE_MS);
}

// THE CLOSING DIALOGS ON THE SCREEN (those whose answer closes the app), oldest first; main thread only. The newest
// live one is the dialog whose input still arrives after a lost picture (graphics::lossDialogIs), and on the Mac the
// one a quit from outside the app closes.
static QList<QPointer<QDialog>> closingDialogs;

static QDialog* newestClosingDialog() {
    for (auto it = closingDialogs.crbegin(); it != closingDialogs.crend(); ++it) {
        if (*it) {
            return it->data();
        }
    }
    return nullptr;
}

// A failure's dialog over the main window: it doesn't stop the app's loop (the view keeps drawing behind it).
// Shown with show(), modal as the alert makes itself: QDialog::open() would make it a sheet on macOS, with the
// system's frame in place of the popup's own.
// A second button (secondButton, onSecondButton) is the crash-safe start's way back on a start's notice
// (graphics::joinStartNotice); a closing dialog never has one.
static void showDialog(const vulkannotice::Dialog& dialog, const QString& details, std::function<void()> then = {},
                       const QString& secondButton = QString(), std::function<void()> onSecondButton = {}) {
    std::vector<popup::Button> buttons { { dialog.button, popup::Role::Default } };
    if (!secondButton.isEmpty()) {
        buttons.push_back({ secondButton, popup::Role::Plain });   // index 1; two buttons: it sits left of the default
    }
    auto alert = new popup::Alert(popup::appIcon(), dialog.title, dialog.body, details, buttons, qApp->getWindow());
    alert->setAttribute(Qt::WA_DeleteOnClose);
    if (onSecondButton && !secondButton.isEmpty()) {
        // only its own button runs it (Continue, Return, Escape and the close box leave answer() at 0 or -1); from the
        // event loop after the closing, and not once the app's shutdown has begun, for the reasons given for `then`
        QObject::connect(alert, &QDialog::finished, qApp, [alert, onSecondButton](int) {
            if (alert->answer() != 1) {
                return;
            }
            qCDebug(interfaceapp) << "Vulkan notice: the start dialog's second button";
            QMetaObject::invokeMethod(qApp, [onSecondButton]() {
                if (!qApp->isShutdownBegun()) {
                    onSecondButton();
                }
            }, Qt::QueuedConnection);
        });
    }
    if (then) {
        // WHAT FOLLOWS ITS CLOSING RUNS FROM THE EVENT LOOP, never inside the closing itself. A quit asked while
        // the dialog is up (the app's own, a script's, the Dock's) reaches Qt's "close every window before
        // quitting" step, which closes this modal dialog first. Run in line, what follows (the closing dialogs end
        // the app: an exit, which begins the app's shutdown there and then) would begin the shutdown INSIDE that
        // step: from then on the app's event filter lets no event through, the main window's close event among
        // them, so its close counts as accepted with nothing closed and Qt's step goes round for ever (the app ran
        // its clean-up and never ended). Queued, Qt's step goes on to the main window, whose own close ends the
        // app as at any quit; a press of the button meets no such step and ends the app one turn of the loop later.
        // ONCE THE APP'S SHUTDOWN HAS BEGUN IT DOES NOT RUN AT ALL: on that quit route the queued call is delivered
        // while the shutdown's own steps let events through, and a second exit asked there made Qt send its
        // about-to-quit signal a second time, so the shutdown ran again inside itself and the app crashed. The app
        // is closing already; there is nothing left for it to do.
        QObject::connect(alert, &QDialog::finished, qApp, [then](int) {
            QMetaObject::invokeMethod(qApp, [then]() {
                if (!qApp->isShutdownBegun()) {
                    then();
                }
            }, Qt::QueuedConnection);
        });
    }
    if (then) {
        // A CLOSING DIALOG IS THE ONE THING THAT STILL TAKES INPUT AFTER A LOST PICTURE: it is handed to the input
        // cut by its own object just before it is shown, and nothing else ever is (a start's notice, a line in the
        // corner). With several up, the newest live one is handed over, as it is the one on top; when one goes the
        // newest left is handed over again, and none when none is left (then nothing passes the cut). Before a loss
        // the hand-over changes nothing: there is no cut yet. Its own right-button menus go first (ui/MenuCut.h).
        menucut::noContextMenus(alert);
        closingDialogs.append(alert);
        graphics::lossDialogIs(alert);
#if defined(Q_OS_MACOS)
        // A QUIT ASKED FROM OUTSIDE THE APP WHILE THIS DIALOG IS UP CLOSES IT (the Dock's Quit, another app, a log
        // out). Such a quit is turned away while an application-modal dialog is on the screen, and this dialog's
        // one answer is to close the app, so the person is asking for the same thing. The app takes the quit event
        // while any such dialog is up (VulkanQuitEventMac.h) and closes the newest one from the event loop; what
        // follows is what follows its button. When the last one has gone, macOS's own handling is back.
        const bool taken = mac::takeQuitEvent([]() {
            QMetaObject::invokeMethod(qApp, []() {
                if (QDialog* newest = newestClosingDialog()) {
                    qCDebug(interfaceapp) << "Vulkan notice: a quit from outside the app closes the dialog";
                    newest->reject();
                }
            }, Qt::QueuedConnection);
        });
        qCDebug(interfaceapp) << "Vulkan notice: outside quit while the dialog is up:" << (taken ? "taken" : "not taken");
#endif
        // when it has gone, by its answer or, should it ever go without one, by its end: the hand-over moves to the
        // newest one left, and on the Mac the quit event is given back as soon as none is left (a second give-back
        // does nothing). The pointer is only compared.
        const QDialog* gone = alert;
        auto leave = [gone]() {
            for (int i = closingDialogs.size() - 1; i >= 0; --i) {
                if (!closingDialogs[i] || closingDialogs[i].data() == gone) {
                    closingDialogs.removeAt(i);
                }
            }
            graphics::lossDialogIs(newestClosingDialog());
#if defined(Q_OS_MACOS)
            if (closingDialogs.isEmpty()) {
                mac::giveBackQuitEvent();
            }
#endif
        };
        QObject::connect(alert, &QDialog::finished, qApp, [leave](int) { leave(); });
        QObject::connect(alert, &QObject::destroyed, qApp, [leave]() { leave(); });
    }
    // one line when it goes, by its button or any other way (a test tells a press that arrived from one that never
    // did). The same fixed title; nothing else.
    const QString title = dialog.title;
    QObject::connect(alert, &QDialog::finished, qApp, [title](int) {
        qCDebug(interfaceapp).noquote() << "Vulkan notice: dialog closed:" << title;
    });
    alert->show();
    // one line a test can wait on (debug: the client's log keeps it). The title is one of VulkanNoticeText's own
    // fixed titles; no detail and no name is written.
    qCDebug(interfaceapp).noquote() << "Vulkan notice: dialog shown:" << dialog.title;
}

// Whether the person has muted the microphone. The app registers its audio scripting object under the base class's
// name (ApplicationStartup: set<AudioScriptingInterface, scripting::Audio>), so it is asked for by that name and
// cast; asked for as scripting::Audio there is none. With no such object (never so once the app has started) only
// the loss's own mute is known.
static bool mutedByChoice(bool* found = nullptr) {
    const auto audio = qSharedPointerDynamicCast<scripting::Audio>(DependencyManager::get<AudioScriptingInterface>());
    if (found) {
        *found = !audio.isNull();
    }
    return audio && audio->isMuted();
}

// A closing dialog as it is shown: the microphone's state and the unsaved scripts are read from the app's own
// objects now. The one place they are asked for, so the check at the start (install) runs the very lookups a loss
// will run. muted: by the person's own choice, or for this run by the loss's handler (which leaves that choice alone).
static vulkannotice::Dialog closingDialog(const vulkannotice::Dialog& dialog, bool* muted = nullptr,
                                          bool* audioFound = nullptr) {
    const bool isMuted = mutedByChoice(audioFound) || graphics::vulkanNotices()->microphoneMutedForThisRun();
    if (muted) {
        *muted = isMuted;
    }
    return vulkannotice::withUnsavedScripts(vulkannotice::withMicrophone(dialog, isMuted),
                                            quitcheck::unsavedScriptNames());
}

void addItem(QAction* action) {
    auto menu = qobject_cast<QMenu*>(action->parent());
    if (!menu || !graphics::vulkanSettingOffered()) {
        delete action;
        return;
    }
    action->setText(vulkannotice::menuLabel());
    action->setCheckable(true);
    action->setChecked(graphics::vulkanSettingTicked());
    // The menu keeps no tick of its own for this item: without this the menu would save the tick under the item's
    // title at quit and, at the next start, trigger the item whenever that saved tick differed from the box, which
    // would store the setting with no click (and undo a start that turned it off).
    action->setProperty(ui::Menu::TICK_NOT_SAVED, true);
    // triggered(bool): a click or its keyboard equivalent in the menu, never setChecked from code. The only place
    // the tick is stored.
    QObject::connect(action, &QAction::triggered, action, [](bool checked) {
        graphics::setVulkanSettingTicked(checked);
        showLine(checked ? vulkannotice::tickedLine() : vulkannotice::untickedLine());
    });
    menu->addAction(action);
    // one line under it, apart from the options below. QMenu's own separator on the real menu: it has no name, so
    // it adds nothing a script can find (the menu's named separators go through Menu::addSeparator)
    menu->addSeparator();
}

void install() {
    // the run's notices, from the start: a loss with nothing listening closes the app with no dialog
    listenTo(graphics::vulkanNotices());

    // THE CLOSING DIALOG'S CHECK, once at each start: its text is made here from the app's real objects, with no
    // window, so an object it cannot find is said in the log at the start and not met at a loss. One fixed line.
    bool audioFound = false;
    const vulkannotice::Dialog made = closingDialog(vulkannotice::pictureLostDialog(), nullptr, &audioFound);
    if (audioFound && !made.body.isEmpty()) {
        qCDebug(interfaceapp) << "Vulkan notice: closing dialog check: ok";
    } else {
        qCWarning(interfaceapp) << "Vulkan notice: closing dialog check: FAILED:"
                                << (audioFound ? "no text was made" : "the audio object was not found");
    }

    const graphics::BackendStartNotice notice = graphics::backendStartNotice();
    if (notice.kind == graphics::BackendStartNotice::Kind::None) {
        return;
    }
    QTimer::singleShot(START_NOTICE_DELAY_MS, qApp, [notice]() {
        JoinedStart& joined = joinedStart();
        joined.dialogMade = true;
        vulkannotice::Dialog dialog;
        if (vulkannotice::startDialogFor(notice.kind, dialog)) {
            if (joined.joined) {
                // the crash-safe start's sentence as a paragraph of its own under the notice's, its way back beside
                // Continue (graphics::joinStartNotice)
                dialog = vulkannotice::withJoinedParagraph(dialog, joined.paragraph);
                showDialog(dialog, vulkannotice::detailsText(notice.details), {}, joined.secondButton, joined.onSecondButton);
            } else {
                showDialog(dialog, vulkannotice::detailsText(notice.details));
            }
        }
    });
}

void listenTo(graphics::VulkanNotices* notices) {
    static vulkannotice::Listener* listener = new vulkannotice::Listener(
        showLine,
        [](const vulkannotice::Dialog& dialog, const QString& details) {
            // the one button closes Darkride; so does closing the dialog any other way. The microphone's state and
            // the unsaved scripts are read now, as the dialog is made (closingDialog); the terrain still waiting is
            // saved first, as at any quit
            bool muted = false;
            const vulkannotice::Dialog closing = closingDialog(dialog, &muted);
            // which microphone sentence the dialog carries, for a test to compare with what the loss's handler
            // did: one of two fixed words, nothing else (written before the dialog's own line)
            qCDebug(interfaceapp) << "Vulkan notice: microphone sentence:" << (muted ? "muted" : "on");
            showDialog(closing, details, []() { quitcheck::closeAfterSaving(graphics::exitAfterLoss); });
        },
        qApp);
    // a start that cannot go on closes Darkride too, with its dialog as it is: nobody hears the person yet and no
    // script has been opened, so nothing is read or added (the terrain is saved first, as at any quit)
    listener->setShowStartCannotGoOn([](const vulkannotice::Dialog& dialog, const QString& details) {
        showDialog(dialog, details, []() { quitcheck::closeAfterSaving(graphics::exitAfterLoss); });
    });
    listener->listenTo(notices);

    // THE CORNER'S LINE FOR A PANEL VULKAN COULDN'T SHOW NEVER COMES WHILE A WORLD LOADS: held until the loading
    // screen goes. Whether one is up is the screen's own "up" (Window.setLoadingScreen, the system script's call);
    // only that one true-or-false is read, never the world's name, author or picture. A script can make that call
    // too, so "up" counts for LOADING_HOLD_MS at most: then the line shows, loading screen or not.
    static bool loadingScreenUp = false;
    static QTimer* holdLimit = nullptr;
    auto window = DependencyManager::get<WindowScriptingInterface>();
    if (holdLimit || !window) {
        if (!window) {
            qCWarning(interfaceapp) << "Vulkan notice: no loading screen to wait for";
        }
        return;
    }
    holdLimit = new QTimer(listener);
    holdLimit->setSingleShot(true);
    holdLimit->setInterval(LOADING_HOLD_MS);
    listener->setLoadingCheck([]() { return loadingScreenUp && holdLimit->isActive(); });
    QObject::connect(holdLimit, &QTimer::timeout, listener, [l = listener]() { l->loadingEnded(); });
    QObject::connect(window.data(), &WindowScriptingInterface::loadingScreenChanged, listener,
                     [l = listener](const QVariantMap& state) {
        const bool up = state.value(QStringLiteral("up")).toBool();
        if (up == loadingScreenUp) {
            return;
        }
        loadingScreenUp = up;
        if (up) {
            holdLimit->start();
        } else {
            holdLimit->stop();
            l->loadingEnded();
        }
    });
}

}   // namespace vulkanmenu

#endif // DARKRIDE_VULKAN_SETTING
