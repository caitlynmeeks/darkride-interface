//
//  ScreenKeysLine.h
//  interface/src/ui
//
//  What the VR screen's keyboard panel says about where the typing goes ("Typing in People", "Typing your answer to
//  this world", "Typing in a script's page"), whether it offers words, and how a suggestion that changes the case of
//  what was typed is committed: the decisions alone, with no window, no QML and no app, so a unit test can call them
//  (tests/vr-screen-keys). VrScreen::describeKeys reads the field the typing is delivered to
//  (KeyboardFocus::typingTarget) and hands its hints, its items and its slot to these; ScreenKeysHook::replaceWord
//  hands the box's own answers about its text and caret to commitFor. QtCore only.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ScreenKeysLine_h
#define hifi_ScreenKeysLine_h

#include <QtCore/QMetaObject>
#include <QtCore/QMetaType>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QVariant>
#include <QtCore/Qt>

#include "ScreenPageNames.h"

namespace ScreenKeysLine {

// What the keyboard's page is told (ScreenKeys.qml's properties of the same names). Every field counts in the compare:
// each key checks the line still says the same about its target, and a line that would say anything else is told
// again before the key goes anywhere (VrScreen::keysTargetCurrent).
struct Line {
    bool hasBox { false };        // false: "Choose a box to type in"
    bool password { false };      // no words offered, none kept
    bool numbers { false };       // no words offered
    bool multiLine { false };
    bool noWords { false };       // no words offered: the box asks for none (asksNoWords); the line and phrases stay
    bool worldDialog { false };   // "Typing your answer to this world"
    bool scriptPage { false };    // "Typing in a script's page" (with scriptName when the app knows its file)
    QString panelName;            // "Typing in <panelName>": only ever one of Darkride's own names, or "this panel"
    QString scriptName;
    bool operator==(const Line& other) const {
        return hasBox == other.hasBox && password == other.password && numbers == other.numbers &&
            multiLine == other.multiLine && noWords == other.noWords && worldDialog == other.worldDialog &&
            scriptPage == other.scriptPage &&
            panelName == other.panelName && scriptName == other.scriptName;
    }
    bool operator!=(const Line& other) const { return !(*this == other); }
};

inline const QString THIS_PANEL = QStringLiteral("this panel");

// Whether an item is a web view or part of one. The item with the focus in a web page is the view itself or an item the
// view made inside itself (which one is Qt's business and differs by version), so the item and everything above it are
// asked. Item is QQuickItem in the app (any QObject type with parentItem() in a test).
template <typename Item>
bool inWebView(const Item* item) {
    for (; item; item = item->parentItem()) {
        if (item->inherits("QQuickWebEngineView")) {
            return true;
        }
    }
    return false;
}

// A box that asks for no suggested words (Qt::ImhNoPredictiveText: a code, a name or an address box that says so):
// none are offered; the line and Quick Phrases stay, as on a phone. Not in a web view: Qt's web view says it of every
// box it has (QtWebEngine puts it in every box's hints, whatever the page asks), so there it says nothing, and a page's
// own autocomplete="off" can't be seen at all: a web box is offered words as any box is.
inline bool asksNoWords(int hints, bool inWebView) {
    return (hints & Qt::ImhNoPredictiveText) != 0 && !inWebView;
}

// A box to type in, its kind from its input method hints (Qt::ImHints), for our panels and web pages alike (Qt's
// password echo and QtWebEngine's <input> types set them): a password, numbers only, several lines. A password
// whenever anything says so (the safe side): hidden text, or sensitive data, which is all Qt 6's QML password box says
// (its TextInput takes hidden text off for the password echo modes and puts sensitive data on; Qt 5's said both); a
// box a page marks sensitive (a card number) gets no words either. A box asking for no words gets none (asksNoWords;
// inWebView: the box is in a web view). Nothing more is said yet: the box's place says the rest.
inline Line forField(int hints, bool inWebView = false) {
    Line line;
    line.hasBox = true;
    line.password = (hints & (Qt::ImhHiddenText | Qt::ImhSensitiveData)) != 0;
    line.numbers = (hints & (Qt::ImhDigitsOnly | Qt::ImhFormattedNumbersOnly | Qt::ImhDialableCharactersOnly)) != 0;
    line.multiLine = (hints & Qt::ImhMultiLine) != 0;
    line.noWords = asksNoWords(hints, inWebView);
    return line;
}

// A suggestion taken that changes the case of what was typed ("tue" gives "Tuesday"): the typed letters are replaced
// in the same commit, as an input method replaces them (QInputMethodEvent::setCommitString(text, -typed, typed)), only
// when the box itself shows them: its text around the caret (Qt::ImSurroundingText) has the typed letters, in any
// case, right before the caret (Qt::ImCursorPosition), nothing is selected (Qt::ImAnchorPosition at the caret; -1 when
// the box doesn't say), at most REPLACE_LIMIT of them, and the box isn't a password one. Otherwise the rest of the word
// is typed (the caret moved, a box that doesn't say its text); with text selected, or in a password box, nothing: a
// suggestion never types over what the visitor chose, nor into a password. Never a letter deleted that the keyboard
// didn't just type and the box doesn't show. The box's text is only compared here: never kept, logged or sent on.
inline const int REPLACE_LIMIT = 48;   // letters: a word, not a sentence

struct Commit {
    QString text;              // empty: nothing to commit
    int replaceFrom { 0 };     // from the caret: -typed when the typed letters are replaced
    int replaceLength { 0 };
};

inline bool replaceable(const QString& surrounding, int cursor, int anchor, const QString& word, int typed, int hints) {
    if (typed < 1 || typed > REPLACE_LIMIT || typed >= word.size() || forField(hints).password) {
        return false;
    }
    if (cursor != anchor || cursor < typed || cursor > surrounding.size()) {
        return false;
    }
    return QString::compare(surrounding.mid(cursor - typed, typed), word.left(typed), Qt::CaseInsensitive) == 0;
}

inline Commit commitFor(const QString& surrounding, int cursor, int anchor, const QString& word, int typed, int hints) {
    Commit commit;
    if (typed < 1 || typed >= word.size() || forField(hints).password) {
        return commit;   // not a word going on from what was typed, or a password box: nothing
    }
    if (anchor >= 0 && anchor != cursor) {
        return commit;   // text selected: nothing
    }
    if (replaceable(surrounding, cursor, anchor, word, typed, hints)) {
        commit.text = word;
        commit.replaceFrom = -typed;
        commit.replaceLength = typed;
    } else {
        commit.text = word.mid(typed);
    }
    return commit;
}

// The mark WorldDialogs puts on a dialog a world asked for: a string property "world", not empty. Anything else
// called "world" is not a mark (Explore's cards hold a world as an object; an empty string is the app's own dialog).
inline bool hasWorldMark(const QObject* item) {
    const QVariant mark = item->property("world");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const bool isString = mark.typeId() == QMetaType::QString;
#else
    const bool isString = mark.userType() == QMetaType::QString;
#endif
    return isString && !mark.toString().isEmpty();
}

// A window showing a page a world's script opened says so through its showsWorldPage() (Desktop.qml asks it).
inline bool showsWorldPage(QObject* item) {
    if (item->metaObject()->indexOfMethod("showsWorldPage()") < 0) {
        return false;
    }
    QVariant showsWorld;
    return QMetaObject::invokeMethod(item, "showsWorldPage", Q_RETURN_ARG(QVariant, showsWorld)) && showsWorld.toBool();
}

// A box in the app's overlay, walked from the box up through the items it is drawn in (parentItem(), nearest first).
// In a headset Darkride's own panels are the screen's slots, so an overlay box is never said as ours: inside a dialog
// a world asked for, the world's words; inside a window showing a world's page, a page in this world; otherwise a
// script's page (a script's own window in the overlay). Item is QQuickItem in the app (any QObject type with
// parentItem() in a test).
template <typename Item>
void describeOverlay(Line& line, Item* field) {
    for (Item* item = field; item; item = item->parentItem()) {
        if (hasWorldMark(item)) {
            line.worldDialog = true;
            return;
        }
        if (showsWorldPage(item)) {
            return;   // "Typing in a page in this world"
        }
    }
    line.scriptPage = true;
}

// A box in a page in this world (a Web entity that isn't one of the screen's slots): no name, a password also when
// Keyboard.password says so, as for the 3D keyboard.
inline void describeWorldPage(Line& line, bool keyboardSaysPassword) {
    line.password = line.password || keyboardSaysPassword;
}

// What one of the screen's slots holds (ScreenSlot.qml's root): what its box said as it took the keyboard
// (OffscreenQmlSurface::setKeyboardRaised: passwordField, punctuationMode) and what page is in front (Panels sets
// pageWorld, pageFromWorld, pageName from ScreenPageNames; pageScript; tabs).
struct Slot {
    bool passwordField { false };
    bool punctuationMode { false };
    QString pageWorld;        // the newest world's dialog over the middle; "" with none (never shown)
    bool pageFromWorld { false };
    QString pageName;
    QString pageScript;
    bool homeInFront { false };
    QStringList tabs;         // the middle's tabs, the one in front last
    bool middle { false };
};

inline Slot slotOf(const QObject* root) {
    Slot slot;
    slot.passwordField = root->property("passwordField").toBool();
    slot.punctuationMode = root->property("punctuationMode").toBool();
    slot.pageWorld = root->property("pageWorld").toString();
    slot.pageFromWorld = root->property("pageFromWorld").toBool();
    slot.pageName = root->property("pageName").toString();
    slot.pageScript = root->property("pageScript").toString();
    slot.homeInFront = root->property("homeInFront").toBool();
    slot.tabs = root->property("tabs").toStringList();
    slot.middle = root->property("slot").toString() == "middle";
    return slot;
}

// A box in one of the screen's own panels. In order: a world's dialog over the middle takes the typing whatever page
// is under it, said in our own words, never the world's name (a world names itself, and this line is the app's); a
// page a world's script opened in the tablet's tab: a page in this world; a script's page (its file name as Darkride
// writes it); Darkride's own name for the page in front, else Home, else the middle's tab in front; "this panel" if
// none says. The tablet's tab holds a script's page with no name.
inline void describeSlot(Line& line, const Slot& slot) {
    line.password = line.password || slot.passwordField;
    line.numbers = line.numbers || slot.punctuationMode;
    if (!slot.pageWorld.isEmpty()) {
        line.worldDialog = true;
        return;
    }
    if (slot.pageFromWorld) {
        return;   // "Typing in a page in this world"
    }
    if (!slot.pageScript.isEmpty()) {
        line.scriptPage = true;
        line.scriptName = slot.pageScript;
        return;
    }
    if (!slot.pageName.isEmpty()) {
        line.panelName = slot.pageName;
    } else if (slot.homeInFront) {
        line.panelName = ScreenPageNames::HOME;
    } else if (slot.middle && !slot.tabs.isEmpty()) {
        line.panelName = slot.tabs.last();
    }
    if (slot.middle && line.panelName == ScreenPageNames::TABLET) {
        line.scriptPage = true;
        line.panelName.clear();
    } else if (line.panelName.isEmpty()) {
        line.panelName = THIS_PANEL;
    }
}

}

#endif // hifi_ScreenKeysLine_h
