//
//  CrashStart.h
//  interface/src/ui
//
//  The crash-safe start, in the app. After Darkride closed unexpectedly (a crash, a force quit, a power cut: the
//  running marker was left behind), the next start doesn't go straight back to where it was: it opens Home, or Explore
//  with no world joined when Home itself may be the risk, and says so in one dialog whose second button goes where the
//  start would have gone. A first run and a typed --url start as usual. The decision is CrashStartDecision.h (no app
//  in it, tested alone in tests/crash-start); the words are mary's (team/mary/brand/crash-start).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CrashStart_h
#define hifi_CrashStart_h

#include <QtCore/QString>

namespace crashstart {

// Once, on the main thread, at start-up right before the Vulkan start notice is made (ApplicationStartup.cpp, before
// vulkanmenu::install()): decides from what the start knows already (the parsed options, the saved last place and
// Home), counts the unexpected closes in a row, and hands the dialog's words to a Vulkan start notice when one will
// show, so the visitor sees one dialog, not two.
void prepare();

// Where the start goes instead, when it goes somewhere else
struct Start {
    bool explore { false };   // join no world: Explore opens (the start's own time-out must not run)
    QString goTo;             // else the address to open instead; "" = start as usual
    QString fallback;         // for goTo: ConnectionMonitor::setStartUpFallback's "home" or "last", or "" for none
    QString why;              // for the start's log line: never an address
};

// In DomainSession::goToStartingLocation's "not first run" branch, before anything is loaded; main thread. link = the
// world address of a clicked link this start would go to ("" when none). Acts only once per run (signing in again
// later starts as usual). When the start goes elsewhere and no Vulkan notice carries the dialog, the dialog shows
// once the start has acted.
Start startingPlace(const QString& link);

// For the loading screen (DomainSession::getWorldLoadingState, any thread): this start joined no world on purpose, so
// there is no arrival to wait for. False again once any world is asked for.
bool startsWithNoWorld();

// Settings' Restart to Update (ui/SoftwareUpdate.cpp), just before the Updater quits: the address the app is at now
// (AddressManager's live address, never its saved setting) and the time, under private/ where no world's script can
// write. The next start goes there once if it comes within 10 minutes and nothing else wins (CrashStartDecision.h);
// it clears the marker whatever it decides. An empty address clears it.
void markUpdateReturn(const QString& address);

}   // namespace crashstart

#endif // hifi_CrashStart_h
