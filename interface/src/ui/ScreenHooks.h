//
//  ScreenHooks.h
//  interface/src/ui
//
//  What the VR screen's own QML asks of the app, heard by small objects the app puts on the screen's items (Panels makes
//  them as it takes a slot, only in the screen's own window). They are not on Panels, which every script engine has:
//  no script can reach one.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ScreenHooks_h
#define hifi_ScreenHooks_h

#include <QtCore/QObject>
#include <QtCore/QString>

/// on each of the VR screen's slots (ScreenSlot.qml): its keyboard, and the middle's close box
class ScreenSlotHook : public QObject {
    Q_OBJECT
public:
    explicit ScreenSlotHook(QObject* slot);
    ~ScreenSlotHook();

    /// every slot's keyboardRaised put to false (the keyboard was put away from its own panel)
    static void lowerAll();

public slots:
    /// the close box pressed: the screen put away as the menu button does (Panels::screenCloseWanted, vr's close)
    void closeWanted();
    /// the slot's keyboardRaised changed (a text box took or left the keyboard, or the keyboard button was pressed):
    /// in the headset the keyboard comes up or goes down with it
    void keyboardRaisedChanged();
};

/// on the VR screen's keyboard panel (vr's ScreenKeys.qml, in the screen's own window): what its keys ask of the app.
/// Nothing a script can call: the hook is a child of the panel's own item, made by Panels for that item alone.
class ScreenKeysHook : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

public slots:
    /// text typed (a letter, a phrase, a suggestion, an emoji): committed whole to the text box that has the
    /// keyboard, as an input method commits it. With no such box, nothing happens
    void commitText(const QString& text);
    /// a suggestion taken that changes the case of the letters typed ("tue" gives "Tuesday "): the box's last `typed`
    /// letters replaced by `text` in one commit, only if the box shows those letters right before its caret, nothing
    /// selected and not a password box (ScreenKeysLine::commitFor, asked of the box in the same turn); otherwise the
    /// rest of `text` is typed, and nothing over a selection or into a password box. Never a letter deleted the box
    /// doesn't show. With no such box, nothing happens
    void replaceWord(const QString& text, int typed);
    /// a key that isn't text: Backspace, Delete, Return, the arrows, and Select All, Copy, Cut, Paste with Ctrl. Any
    /// other key or modifier is dropped, and so is every key while no text box has the keyboard
    void keyPressed(int key, int modifiers);
    /// the keyboard's own "put away"
    void hideWanted();
};

#endif // hifi_ScreenHooks_h
