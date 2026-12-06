//
//  CrashStartDecision.h
//  interface/src/ui
//
//  The crash-safe start's decision, with no app in it (so it is tested alone: tests/crash-start). After Darkride
//  closed unexpectedly, the next start doesn't go straight back to where it was: it opens Home, or Explore with no
//  world when Home itself is the risk or Darkride closed twice in a row, and says so in one dialog with a button to go
//  where the start would have gone.
//  A first run (nothing saved to go back to) and a typed --url (a launcher's or a kit's; a web page can't type one)
//  start as usual. A clicked link is not a typed --url (ClientOptions::urlFromLink).
//  It also takes the software update's come-back marker: after Restart to Update (Settings > General > Software
//  Update), the start goes back once to the address the app was at, unless Darkride closed unexpectedly, a link was
//  clicked, --url was typed or the marker is over 10 minutes old.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CrashStartDecision_h
#define hifi_CrashStartDecision_h

#include <QtCore/QString>
#include <QtCore/QUrl>

namespace crashstart {

// Which of the dialog's forms (mary's words, team/mary/brand/crash-start): where the start would have gone -> where it
// goes instead
enum class Form {
    None,                 // start as usual, no dialog
    LastPlaceToHome,      // "... opening Home instead of your last place." / Open Last Place
    LastPlaceToExplore,   // no Home saved: "... opening Explore instead of your last place." / Open Last Place
    HomeToExplore,        // it closed AT Home: "... opening Explore instead of Home." / Open Home
    LinkToHome,           // a clicked link: "... opening Home instead of the link." / Open Link
    LinkToExplore,        // a clicked link and Home is no safe place: "... opening Explore instead of the link."
    UpdateReturn          // no dialog: back to where Restart to Update was pressed (Settings' Software Update), once
};

// how long the software update's come-back marker counts: a restart that takes longer (an install left waiting, a
// computer put to sleep) starts as usual
const int UPDATE_RETURN_FRESH_SECONDS = 600;

struct Inputs {
    bool crashed { false };       // Interface.running was left behind by the last run
    bool skip { false };          // --testScript or --allowMultipleInstances, as PARSED (never an argv search)
    bool firstRun { false };
    bool typedUrl { false };      // --url typed on the command line (hasUrl && !urlFromLink)
    bool link { false };          // a clicked link: the link handler's bare word, or a link the Mac opened the app with
    QString linkAddress;
    // (Settings' Start in, Home or Last Place, is not an input: both give the same answer below, so the decision is made
    // before the menus' saved ticks are loaded)
    QString lastPlace;            // the saved last place
    QString home;                 // the Home bookmark; empty when none is saved
    int inARow { 0 };             // starts in a row that found the last run closed unexpectedly, this one included
    // the software update's come-back marker (private/: no world's script can write it), read once and cleared at this
    // start: the address the app was at when Restart to Update was pressed, and how many seconds ago that was (-1: none)
    QString updateReturn;
    int updateReturnAge { -1 };
};

struct Decision {
    Form form { Form::None };
    bool explore { false };   // join no world and open Explore
    QString goTo;             // the address to open instead (Home), when not Explore
    QString kept;             // where the start would have gone: the dialog's second button opens it
};

// The start's own flags, from the options AS PARSED (ClientOptions; security's rule: the parser stops at "--", where a
// clicked link's text stands, so no word in a link can switch the safe start off or pass for a typed --url). Options is
// ClientOptions (a template only so this header needs no app type); appScheme = URL_SCHEME_HIFIAPP, whose address
// opens an app, not a world
template <typename Options>
inline void takeOptions(Inputs& in, const Options& options, const QString& appScheme) {
    in.skip = !options.testScript.isEmpty() || options.allowMultipleInstances;
    in.typedUrl = options.hasUrl && !options.urlFromLink;
    in.link = false;
    in.linkAddress.clear();
    if (options.hasUrl && options.urlFromLink) {
        const QUrl url(options.url);
        if (url.scheme() != appScheme) {
            in.link = true;
            in.linkAddress = url.toString();
        }
    }
}

// The same world, wherever in it: a place name or a server's host and port; a file:// world by its path
inline bool sameWorld(const QString& a, const QString& b) {
    const QUrl first(a.trimmed());
    const QUrl second(b.trimmed());
    if (!first.isValid() || !second.isValid() || first.isEmpty() || second.isEmpty()) {
        return false;
    }
    if (first.isLocalFile() || second.isLocalFile()) {
        return first.isLocalFile() && second.isLocalFile() && first.toLocalFile() == second.toLocalFile();
    }
    if (first.host().isEmpty()) {
        return false;
    }
    return first.host().compare(second.host(), Qt::CaseInsensitive) == 0 && first.port() == second.port();
}

// a marker written under 10 minutes ago (a clock set back since gives a negative age: not fresh)
inline bool freshUpdateReturn(const Inputs& in) {
    return !in.updateReturn.trimmed().isEmpty() && in.updateReturnAge >= 0 &&
           in.updateReturnAge <= UPDATE_RETURN_FRESH_SECONDS;
}

inline Decision decide(const Inputs& in) {
    Decision out;
    if (in.skip || in.firstRun || in.typedUrl) {
        return out;
    }
    if (!in.crashed) {
        // after Restart to Update: back to the marker's own address, never the saved last place (a world's script can
        // write that one), whatever Start in says. A clicked link wins, as a typed --url does
        if (!in.link && freshUpdateReturn(in)) {
            out.form = Form::UpdateReturn;
            out.goTo = in.updateReturn.trimmed();
        }
        return out;
    }
    // an unexpected close wins over the marker: the crash-safe start's rules below
    const bool hasHome = !in.home.trimmed().isEmpty();
    // From the second unexpected close in a row, no world at all: a place where Darkride closes within seconds is never
    // saved as the last place (that is saved 5 s after a world connects), and Home or the last place may name one place
    // in two forms (a place name, a host and port), so either may be where it closes, start after start. The way back
    // still offers what the start would have opened.
    const bool again = in.inARow >= 2;
    // Home is no safe place when the last run closed there (security: Home can be a world too)
    const bool homeIsRisky = !hasHome || again || sameWorld(in.home, in.lastPlace);

    if (in.link) {
        out.kept = in.linkAddress;
        if (homeIsRisky || sameWorld(in.home, in.linkAddress)) {
            out.form = Form::LinkToExplore;
            out.explore = true;
        } else {
            out.form = Form::LinkToHome;
            out.goTo = in.home;
        }
        return out;
    }

    // the remembered start: Home (when chosen and saved), else the last place (also a "Start in: Home" with no Home)
    if (hasHome && (again || sameWorld(in.home, in.lastPlace))) {
        out.form = Form::HomeToExplore;
        out.explore = true;
        out.kept = in.home;
    } else if (hasHome) {
        out.form = Form::LastPlaceToHome;   // also "Start in: Home" after a close elsewhere: Home, with a way back
        out.goTo = in.home;
        out.kept = in.lastPlace;
    } else {
        out.form = Form::LastPlaceToExplore;
        out.explore = true;
        out.kept = in.lastPlace;
    }
    return out;
}

}   // namespace crashstart

#endif // hifi_CrashStartDecision_h
