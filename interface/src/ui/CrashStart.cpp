//
//  CrashStart.cpp
//  interface/src/ui
//
//  The crash-safe start, in the app (CrashStart.h).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "CrashStart.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <memory>

#include <QtCore/QDateTime>
#include <QtCore/QTimer>
#include <QtCore/QUrl>

#include <AddressManager.h>
#include <DependencyManager.h>
#include <MessagesClient.h>
#include <NetworkingConstants.h>
#include <NodeList.h>
#include <SettingHandle.h>
#include <shared/GlobalAppProperties.h>

#include "Application.h"
#include "ClientOptions.h"
#include "InterfaceLogging.h"
#include "LocationBookmarks.h"
#include "MainWindow.h"
#include "ui/CrashStartDecision.h"
#include "ui/Panels.h"
#include "ui/Popup.h"
#if DARKRIDE_VULKAN_SETTING
#include "graphics/VulkanSetting.h"
#endif

namespace crashstart {

// how many starts in a row found the last run closed unexpectedly: the title says "again" from the second. private/:
// no world's script can read or change it
static const QString IN_A_ROW_SETTING = "private/crashStart/inARow";
// the software update's come-back marker (markUpdateReturn): private/, so no world's script can read or write it
static const QString UPDATE_RETURN_ADDRESS_SETTING = "private/softwareUpdate/returnAddress";
static const QString UPDATE_RETURN_TIME_SETTING = "private/softwareUpdate/returnTime";
// the loading screen's channel (scripts/system/worldLoading.js): "noWorld" lifts the start's screen
static const QString LOADING_CHANNEL = "Darkride-Hop";

namespace {

// main thread only
struct State {
    bool prepared { false };
    bool acted { false };       // the start has gone somewhere (or nowhere): the dialog's button goes at once from now
    Inputs inputs;
    Decision decision;          // as prepared
    bool joined { false };      // a Vulkan start notice carries the dialog
    QString chosenEarly;        // the joined dialog's way back, pressed before the start acted: the start goes there
    int inARow { 0 };
};
State state;

std::atomic<bool> noWorld { false };

}   // namespace

// mary's words (CRASH-START-WORDS.md, draft 7)
static QString sentence(Form form) {
    switch (form) {
        case Form::LastPlaceToHome:
            return QStringLiteral("To be safe, Darkride is opening Home instead of your last place.");
        case Form::LastPlaceToExplore:
            return QStringLiteral("To be safe, Darkride is opening Explore instead of your last place.");
        case Form::HomeToExplore:
            return QStringLiteral("To be safe, Darkride is opening Explore instead of Home.");
        case Form::LinkToHome:
            return QStringLiteral("To be safe, Darkride is opening Home instead of the link.");
        case Form::LinkToExplore:
            return QStringLiteral("To be safe, Darkride is opening Explore instead of the link.");
        case Form::UpdateReturn:
        case Form::None:
            break;
    }
    return QString();
}

static QString secondButton(Form form) {
    switch (form) {
        case Form::LastPlaceToHome:
        case Form::LastPlaceToExplore:
            return QStringLiteral("Open Last Place");
        case Form::HomeToExplore:
            return QStringLiteral("Open Home");
        case Form::LinkToHome:
        case Form::LinkToExplore:
            return QStringLiteral("Open Link");
        case Form::UpdateReturn:
        case Form::None:
            break;
    }
    return QString();
}

// the second paragraph under a Vulkan notice's own sentence: the button beside it says where the other way goes
static QString joinedParagraph(const Decision& decision) {
    return decision.explore ? QStringLiteral("Darkride is opening Explore, to be safe.")
                            : QStringLiteral("Darkride is opening Home, to be safe.");
}

// for the log: the form only, never an address, a world's name or a link
static const char* formName(Form form) {
    switch (form) {
        case Form::LastPlaceToHome: return "Home instead of the last place";
        case Form::LastPlaceToExplore: return "Explore instead of the last place (no Home)";
        case Form::HomeToExplore: return "Explore instead of Home";
        case Form::LinkToHome: return "Home instead of the link";
        case Form::LinkToExplore: return "Explore instead of the link";
        case Form::UpdateReturn: return "back where Restart to Update was pressed";
        case Form::None: break;
    }
    return "no change";
}

// the crash forms have a dialog; the software update's way back has none
static bool hasDialog(Form form) {
    return form != Form::None && form != Form::UpdateReturn;
}

// the come-back marker, read once and cleared whatever this start decides (a second start never follows it)
static void takeUpdateReturn(Inputs& in) {
    Setting::Handle<QString> address(UPDATE_RETURN_ADDRESS_SETTING, QString());
    Setting::Handle<qint64> time(UPDATE_RETURN_TIME_SETTING, 0);
    const QString marked = address.get();
    const qint64 when = time.get();
    address.remove();
    time.remove();
    if (marked.isEmpty() || when <= 0) {
        return;
    }
    const qint64 age = QDateTime::currentSecsSinceEpoch() - when;
    in.updateReturn = marked;
    in.updateReturnAge = age < 0 ? -1 : (int)std::min<qint64>(age, std::numeric_limits<int>::max());
}

void markUpdateReturn(const QString& address) {
    Setting::Handle<QString> marked(UPDATE_RETURN_ADDRESS_SETTING, QString());
    Setting::Handle<qint64> time(UPDATE_RETURN_TIME_SETTING, 0);
    if (address.trimmed().isEmpty()) {
        marked.remove();
        time.remove();
        return;
    }
    marked.set(address);
    time.set(QDateTime::currentSecsSinceEpoch());
    qCDebug(interfaceapp) << "software update: the way back marked for the next start";   // never the address
}

// what the way back goes to, for the start's fallback when it goes there: the last place and Home fall back to the
// entry world if they don't answer, as at any start; a link doesn't
static QString fallbackFor(Form form) {
    switch (form) {
        case Form::LastPlaceToHome:
        case Form::LastPlaceToExplore:
            return QStringLiteral("last");
        case Form::HomeToExplore:
            return QStringLiteral("home");
        default:
            return QString();
    }
}

static void countInARow() {
    if (state.inputs.skip) {
        return;     // a second copy (it found the first one's marker) or a test run: not this computer's count
    }
    Setting::Handle<int> inARow(IN_A_ROW_SETTING, 0);
    const int before = inARow.get();
    if (state.inputs.crashed) {
        state.inARow = std::min(before, 1000) + 1;
        inARow.set(state.inARow);
    } else if (before != 0) {
        inARow.set(0);  // a normal start writes only when there is something to reset (performance)
    }
}

// the way back, chosen in the dialog
static void openWayBack(const QString& kept) {
    if (kept.isEmpty() || qApp->isShutdownBegun()) {
        return;
    }
    if (!state.acted) {
        // the joined dialog answered before the start went anywhere (it can show over the sign-in screen): the start
        // goes there itself
        state.chosenEarly = kept;
        qCDebug(interfaceapp) << "crash start: the way back chosen before the start";
        return;
    }
    qCDebug(interfaceapp) << "crash start: the way back chosen";
    DependencyManager::get<AddressManager>()->handleLookupString(kept);
}

void prepare() {
    if (state.prepared) {
        return;
    }
    state.prepared = true;
    const ClientOptions& options = ClientOptions::get();
    Inputs& in = state.inputs;
    in.crashed = qApp->property(hifi::properties::CRASHED).toBool();
    // the flags as PARSED, and the link handler's bare word (Windows, Linux); a link the Mac opened the app with comes
    // as an event, which may come later: startingPlace() takes it then
    takeOptions(in, options, URL_SCHEME_HIFIAPP);
    in.firstRun = qApp->firstRun().get();
    in.lastPlace = Setting::Handle<QUrl>(QStringList() << "AddressManager" << "address", QUrl(DEFAULT_HIFI_ADDRESS))
                       .get().toString();
    in.home = DependencyManager::get<LocationBookmarks>()->addressForBookmark(LocationBookmarks::HOME_BOOKMARK);
    countInARow();
    in.inARow = state.inARow;
    takeUpdateReturn(in);
    state.decision = decide(in);
    if (!in.updateReturn.isEmpty()) {
        qCDebug(interfaceapp) << "software update: a way-back marker" << in.updateReturnAge << "s old;" <<
            formName(state.decision.form);
    }
    if (in.crashed) {
        qCDebug(interfaceapp) << "crash start:" << formName(state.decision.form) <<
            (in.skip ? "(test run or second copy)" : in.firstRun ? "(first run)" : in.typedUrl ? "(typed --url)" : "") <<
            "; in a row:" << state.inARow;
    }
#if DARKRIDE_VULKAN_SETTING
    if (hasDialog(state.decision.form)) {
        // one dialog: a Vulkan notice this start will show carries the sentence and the way back
        const QString kept = state.decision.kept;
        state.joined = graphics::joinStartNotice(joinedParagraph(state.decision), secondButton(state.decision.form),
                                                 [kept]() { openWayBack(kept); });
        if (state.joined) {
            qCDebug(interfaceapp) << "crash start: the Vulkan start notice carries the dialog";
        }
    }
#endif
}

static void showDialog(const Decision& decision) {
    const QString title = state.inARow >= 2 ? QStringLiteral("Darkride closed unexpectedly again")
                                            : QStringLiteral("Darkride closed unexpectedly");
    // no Details: the time it closed isn't recorded anywhere, and nothing else belongs there (an address can name a
    // private world, and Details get pasted in public: mary, security)
    auto alert = new popup::Alert(popup::appIcon(), title, sentence(decision.form), QString(),
                                  { { secondButton(decision.form), popup::Role::Plain },
                                    { QStringLiteral("Continue"), popup::Role::Default } },
                                  qApp->getWindow());
    alert->setAttribute(Qt::WA_DeleteOnClose);
    // NOT modal: neither answer is needed for anything else (the safe place is loading already), and on the Mac an
    // application-modal dialog would turn away a quit from the Dock until it is answered
    alert->setWindowModality(Qt::NonModal);
    const QString kept = decision.kept;
    QObject::connect(alert, &QDialog::finished, qApp, [alert, kept](int) {
        if (alert->answer() != 0) {
            return;     // Continue, Escape, or closed by a quit: the safe place stays
        }
        // from the event loop, never inside the closing
        QTimer::singleShot(0, qApp, [kept]() { openWayBack(kept); });
    });
    // show(), never open(): open() makes it a sheet on macOS, with the system's frame in place of the popup's own
    alert->show();
}

Start startingPlace(const QString& link) {
    if (state.acted) {
        return {};  // once a run: signing in again later starts as usual
    }
    if (!state.prepared) {
        prepare();  // not expected: the start-up prepares it before the Vulkan notice
    }
    state.acted = true;

    Inputs in = state.inputs;
    if (!link.isEmpty()) {
        in.link = true;
        in.linkAddress = link;
    }
    const Decision decision = decide(in);
    if (decision.form == Form::None) {
        return {};
    }

    Start start;
    if (decision.form == Form::UpdateReturn) {
        // through AddressManager's normal lookup and checks (DomainSession's loadSettings), no dialog; a saved world
        // that doesn't answer falls back as at any start
        qCDebug(interfaceapp) << "software update: going back where Restart to Update was pressed";
        start.goTo = decision.goTo;
        start.fallback = in.home.trimmed().isEmpty() ? QStringLiteral("last") : QStringLiteral("home");
        start.why = QStringLiteral("back where Restart to Update was pressed (software update)");
        return start;
    }

    if (!state.chosenEarly.isEmpty()) {
        // the visitor chose the way back in the joined dialog before the start acted: there, as asked (a link the Mac
        // brought in after that answer isn't followed: the way back named the place it opens)
        start.goTo = state.chosenEarly;
        start.fallback = fallbackFor(state.decision.form);
        start.why = QStringLiteral("the way back, chosen in the dialog (crash-safe start)");
        if (decision.form != state.decision.form) {
            qCDebug(interfaceapp) << "crash start: a link came after the way back was chosen; not followed";
        }
        return start;
    }

    qCDebug(interfaceapp) << "crash start: going to" << formName(decision.form);
    if (decision.explore) {
        start.explore = true;
        start.why = QStringLiteral("no world, Explore (crash-safe start)");
        noWorld = true;
        // any world asked for from now on (one picked in Explore, the way back) is an arrival again
        auto asked = std::make_shared<QMetaObject::Connection>();
        const DomainHandler& domainHandler = DependencyManager::get<NodeList>()->getDomainHandler();
        *asked = QObject::connect(&domainHandler, &DomainHandler::domainURLChanged, qApp, [asked](QUrl) {
            noWorld = false;
            QObject::disconnect(*asked);
        });
        // the loading screen, if its script is up already, lifts (it reads startsWithNoWorld() when it starts later)
        DependencyManager::get<MessagesClient>()->sendLocalMessage(LOADING_CHANNEL, QStringLiteral("{\"type\":\"noWorld\"}"));
        QTimer::singleShot(0, qApp, []() {
            if (!qApp->isShutdownBegun()) {
                DependencyManager::get<Panels>()->open(QStringLiteral("Explore"));
            }
        });
    } else {
        start.goTo = decision.goTo;
        start.fallback = QStringLiteral("home");
        start.why = QStringLiteral("home location (crash-safe start)");
    }

    // the dialog, unless a Vulkan notice carries these very words (a Mac link that came after the notice took the
    // words changes the form: then this dialog says the link's, and the notice's button still opens what it named)
    if (!state.joined || decision.form != state.decision.form) {
        QTimer::singleShot(0, qApp, [decision]() {
            if (!qApp->isShutdownBegun()) {
                showDialog(decision);
            }
        });
    }
    return start;
}

bool startsWithNoWorld() {
    return noWorld;
}

}   // namespace crashstart
