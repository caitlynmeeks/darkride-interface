//
//  KeysOnScreenRow.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "KeysOnScreenRow.h"

#include <algorithm>
#include <cmath>

namespace {
    const int WHEEL_NOTCH = 120;   // Qt's angle delta for one notch of a mouse wheel

    // a button's source, apart from every key code (Qt's are positive)
    int buttonSource(Qt::MouseButton button) {
        return -static_cast<int>(button);
    }
}

KeysOnScreenRow::KeysOnScreenRow(System system, QObject* parent) : QAbstractListModel(parent), _system(system) {
}

// --- words ----------------------------------------------------------------------------------------------------------

Qt::KeyboardModifiers KeysOnScreenRow::modifierFlag(int key) {
    switch (key) {
        case Qt::Key_Shift: return Qt::ShiftModifier;
        case Qt::Key_Control: return Qt::ControlModifier;
        case Qt::Key_Meta: return Qt::MetaModifier;
        case Qt::Key_Alt: return Qt::AltModifier;
        default: return Qt::NoModifier;   // AltGr: Ctrl and Alt on Windows, never a shortcut's own
    }
}

bool KeysOnScreenRow::isModifierKey(int key) {
    return key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Meta || key == Qt::Key_Alt ||
           key == Qt::Key_AltGr;
}

// Qt on the Mac reports Command as Control and Control as Meta
QString KeysOnScreenRow::modifierKeyWords(int key) const {
    const bool mac = _system == System::Mac;
    switch (key) {
        case Qt::Key_Shift: return QStringLiteral("Shift");
        case Qt::Key_Control: return mac ? QStringLiteral("Cmd") : QStringLiteral("Ctrl");
        case Qt::Key_Meta: return mac ? QStringLiteral("Ctrl") : QStringLiteral("Win");
        case Qt::Key_Alt: return mac ? QStringLiteral("Opt") : QStringLiteral("Alt");
        case Qt::Key_AltGr: return QStringLiteral("AltGr");
        default: return QString();
    }
}

// in each system's own order: the Mac's menus say Control, Option, Shift, Command; Windows says Ctrl, Alt, Shift
QString KeysOnScreenRow::modifierWords(Qt::KeyboardModifiers modifiers) const {
    QStringList words;
    if (_system == System::Mac) {
        if (modifiers & Qt::MetaModifier) words << QStringLiteral("Ctrl");
        if (modifiers & Qt::AltModifier) words << QStringLiteral("Opt");
        if (modifiers & Qt::ShiftModifier) words << QStringLiteral("Shift");
        if (modifiers & Qt::ControlModifier) words << QStringLiteral("Cmd");
    } else {
        if (modifiers & Qt::ControlModifier) words << QStringLiteral("Ctrl");
        if (modifiers & Qt::AltModifier) words << QStringLiteral("Alt");
        if (modifiers & Qt::ShiftModifier) words << QStringLiteral("Shift");
        if (modifiers & Qt::MetaModifier) words << QStringLiteral("Win");
    }
    return words.join(QStringLiteral(" + "));
}

// The words on a key's label: its modifiers and the key as printed on it. Empty for a key with no name here (a dead
// key, a media key): it isn't shown.
QString KeysOnScreenRow::keyWords(int key, Qt::KeyboardModifiers modifiers) const {
    const bool mac = _system == System::Mac;
    QString name;
    switch (key) {
        case Qt::Key_Escape: name = QStringLiteral("Esc"); break;
        case Qt::Key_Tab:
        case Qt::Key_Backtab: name = QStringLiteral("Tab"); break;
        case Qt::Key_Backspace: name = mac ? QStringLiteral("Delete") : QStringLiteral("Backspace"); break;
        case Qt::Key_Delete: name = mac ? QStringLiteral("Forward Delete") : QStringLiteral("Delete"); break;
        case Qt::Key_Return: name = mac ? QStringLiteral("Return") : QStringLiteral("Enter"); break;
        case Qt::Key_Enter: name = QStringLiteral("Enter"); break;
        case Qt::Key_Insert: name = QStringLiteral("Insert"); break;
        case Qt::Key_Home: name = QStringLiteral("Home"); break;
        case Qt::Key_End: name = QStringLiteral("End"); break;
        case Qt::Key_PageUp: name = QStringLiteral("Page Up"); break;
        case Qt::Key_PageDown: name = QStringLiteral("Page Down"); break;
        case Qt::Key_Left: name = QString(QChar(0x2190)); break;
        case Qt::Key_Up: name = QString(QChar(0x2191)); break;
        case Qt::Key_Right: name = QString(QChar(0x2192)); break;
        case Qt::Key_Down: name = QString(QChar(0x2193)); break;
        case Qt::Key_Space: name = QStringLiteral("Space"); break;
        case Qt::Key_CapsLock: name = QStringLiteral("Caps Lock"); break;
        default:
            if (key >= Qt::Key_F1 && key <= Qt::Key_F35) {
                name = QStringLiteral("F%1").arg(key - Qt::Key_F1 + 1);
            } else if (key > Qt::Key_Space && key < 0x01000000) {
                // Qt's code for a key that prints is the character on it (a letter's capital)
                const char32_t code = static_cast<char32_t>(key);
                QString printed = QString::fromUcs4(&code, 1).toUpper();
                if (!printed.isEmpty() && printed.at(0).isPrint()) {
                    name = printed;
                }
            }
            break;
    }
    if (name.isEmpty()) {
        return QString();
    }
    // a symbol typed with Shift already says so ("!", not "Shift + !"); a letter keeps it ("Shift + A")
    Qt::KeyboardModifiers shown = modifiers & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    if (name.size() == 1 && !name.at(0).isLetter() && key != Qt::Key_Left && key != Qt::Key_Up && key != Qt::Key_Right &&
        key != Qt::Key_Down) {
        shown &= ~Qt::ShiftModifier;
    }
    const QString held = modifierWords(shown);
    return held.isEmpty() ? name : held + QStringLiteral(" + ") + name;
}

// A key that types a character: a letter, a digit, a symbol or Space, with no shortcut modifier held. Shift types
// capitals; Option on the Mac and AltGr on Windows (Ctrl and Alt together) type symbols ("@" on a Spanish keyboard),
// and so do Windows' Alt codes (Alt held, keypad digits): all of them are typing. Command or Control on the Mac, and Ctrl, Alt or the Windows key alone on Windows, make it a
// shortcut, drawn at once.
bool KeysOnScreenRow::typesText(int key, const QString& text, Qt::KeyboardModifiers modifiers) const {
    if (_system == System::Mac) {
        if (modifiers & (Qt::ControlModifier | Qt::MetaModifier)) {
            return false;
        }
    } else {
        if (modifiers & Qt::MetaModifier) {
            return false;
        }
        const bool control = modifiers & Qt::ControlModifier;
        const bool alt = modifiers & Qt::AltModifier;
        // Alt held while keypad digits are typed is an Alt code: it types a character (Alt + 164 = ñ)
        if (alt && !control && (modifiers & Qt::KeypadModifier) && key >= Qt::Key_0 && key <= Qt::Key_9) {
            return true;
        }
        if (control != alt) {
            return false;
        }
    }
    if (key == Qt::Key_Space) {
        return true;
    }
    if (key >= Qt::Key_Escape) {
        return false;   // Qt's own codes, from 0x01000000: named keys (Esc, Tab, Return, the arrows, F-keys), modifiers
    }
    if (key > Qt::Key_Space) {
        return true;    // below them, Qt's code is the character the key prints
    }
    return !text.isEmpty() && text.at(0).isPrint() && !text.at(0).isSpace();
}

QString KeysOnScreenRow::withCount(const Label& label) {
    return label.count > 1 ? label.base + QStringLiteral(" ×") + QString::number(label.count) : label.base;
}

// --- the model ------------------------------------------------------------------------------------------------------

int KeysOnScreenRow::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : _labels.size();
}

QVariant KeysOnScreenRow::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= _labels.size()) {
        return QVariant();
    }
    const Label& label = _labels.at(index.row());
    switch (role) {
        case WordsRole: return label.base;
        case CountRole: return label.count;
        case HeldRole: return label.held;
        case FadingRole: return label.fading;
        default: return QVariant();
    }
}

QHash<int, QByteArray> KeysOnScreenRow::roleNames() const {
    return { { WordsRole, "words" }, { CountRole, "count" }, { HeldRole, "held" }, { FadingRole, "fading" } };
}

QStringList KeysOnScreenRow::shownForTest() const {
    QStringList shown;
    for (const Label& label : _labels) {
        shown << (label.held ? withCount(label) + QStringLiteral(" (held)") : withCount(label));
    }
    return shown;
}

void KeysOnScreenRow::changed(int row) {
    const QModelIndex at = index(row);
    emit dataChanged(at, at);
}

void KeysOnScreenRow::remove(int row) {
    beginRemoveRows(QModelIndex(), row, row);
    _labels.removeAt(row);
    endRemoveRows();
    emit countChanged();
}

// A new label, in the order the keys were pressed (a key that waited 300 ms goes before anything pressed after it); or
// the same words again soon after counted on the label before it; or a modifier held alone joined by the key pressed
// with it ("Cmd" becomes "Cmd + S")
void KeysOnScreenRow::show(Label label, qint64 now) {
    Q_UNUSED(now);
    int at = _labels.size();
    while (at > 0 && _labels.at(at - 1).lastPress > label.lastPress) {
        --at;
    }
    if (at > 0) {
        Label& before = _labels[at - 1];
        const bool joins = at == _labels.size() && before.kind == Kind::Modifier && before.held &&
                           label.kind != Kind::Typing && label.kind != Kind::Modifier && label.base.contains(before.base);
        if (joins) {
            before = label;
            changed(at - 1);
            return;
        }
        const bool repeats = before.kind == label.kind && before.base == label.base && label.kind != Kind::Typing &&
                             label.lastPress - before.lastPress <= REPEAT;
        if (repeats) {
            const int count = before.count + 1;
            before = label;
            before.count = count;
            changed(at - 1);
            return;
        }
    }
    // a seventh pushes the oldest out at once (and a new label older than all six isn't shown)
    if (_labels.size() >= MAX_LABELS) {
        if (at == 0) {
            return;
        }
        remove(0);
        --at;
    }
    beginInsertRows(QModelIndex(), at, at);
    _labels.insert(at, label);
    endInsertRows();
    emit countChanged();
}

void KeysOnScreenRow::release(int row, qint64 now) {
    Label& label = _labels[row];
    if (!label.held) {
        return;
    }
    label.held = false;
    label.releasedAt = now;
    label.fadeAt = now + STAY;
    changed(row);
}

void KeysOnScreenRow::scheduleFade(int row, qint64 now) {
    Label& label = _labels[row];
    label.fading = true;
    label.fadeAt = now;
    changed(row);
}

// --- typing ---------------------------------------------------------------------------------------------------------

void KeysOnScreenRow::extendTyping(qint64 now) {
    _typingUntil = now + TYPING_LATCH;
    for (int row = 0; row < _labels.size(); ++row) {
        Label& label = _labels[row];
        if (label.kind == Kind::Typing) {
            label.releasedAt = now;
            label.fadeAt = now + STAY;
            if (label.fading) {
                label.fading = false;
                changed(row);
            }
            return;
        }
    }
    Label typing;
    typing.kind = Kind::Typing;
    typing.base = QStringLiteral("Typing");
    typing.lastPress = now;
    typing.releasedAt = now;
    typing.fadeAt = now + STAY;
    show(typing, now);
}

// Two taps of different keys close together: nothing waiting is drawn, the taps drawn in that time go at once, and
// "Typing" shows instead
void KeysOnScreenRow::startTyping(qint64 now) {
    for (const Waiting& waiting : _waiting) {
        if (waiting.releasedAt < 0) {
            _absorbed.append(waiting.key);   // still down: its release is ignored
        }
    }
    _waiting.clear();
    _taps.clear();
    for (int row = _labels.size() - 1; row >= 0; --row) {
        if (_labels.at(row).tap && _labels.at(row).lastPress >= now - TAP_WINDOW) {
            remove(row);
        }
    }
    extendTyping(now);
}

void KeysOnScreenRow::drawWaiting(const Waiting& waiting, bool held, qint64 now) {
    Label label;
    label.kind = Kind::Key;
    label.base = waiting.words;
    label.source = waiting.key;
    label.held = held;
    label.tap = !held;
    label.lastPress = waiting.pressedAt;
    label.releasedAt = held ? -1 : waiting.releasedAt;
    label.fadeAt = held ? -1 : std::max(waiting.releasedAt + STAY, now);
    show(label, now);
}

// The keys that type, waiting: one still held at 300 ms is a control, drawn lit; a tap is drawn at 300 ms. Either
// waits while a different key pressed after it is still undecided (down for less than 300 ms): that one could still be
// the second tap that makes them typing. Oldest first, so the row keeps their order.
void KeysOnScreenRow::decideWaiting(qint64 now) {
    while (!_waiting.isEmpty()) {
        const Waiting first = _waiting.first();
        if (now < first.pressedAt + HOLD_BACK) {
            return;
        }
        for (int i = 1; i < _waiting.size(); ++i) {
            const Waiting& other = _waiting.at(i);
            if (other.key != first.key && other.releasedAt < 0 && now < other.pressedAt + HOLD_BACK) {
                return;   // undecided: wait for it (at most HOLD_BACK more)
            }
        }
        _waiting.removeFirst();
        drawWaiting(first, first.releasedAt < 0, now);
    }
}

// --- input ----------------------------------------------------------------------------------------------------------

void KeysOnScreenRow::keyPress(int key, const QString& text, Qt::KeyboardModifiers modifiers, bool autoRepeat, qint64 now) {
    _now = std::max(_now, now);
    if (autoRepeat) {
        return;
    }
    if (isModifierKey(key)) {
        // Shift alone while typing is part of the typing (a capital)
        if (key == Qt::Key_Shift && typingLatched(now)) {
            return;
        }
        Label label;
        label.kind = Kind::Modifier;
        label.source = key;
        label.held = true;
        label.lastPress = now;
        // a second modifier joins one already held alone ("Cmd + Shift"); some systems leave a modifier key's own
        // flag off its press
        if (!_labels.isEmpty() && _labels.last().kind == Kind::Modifier && _labels.last().held) {
            Label& last = _labels.last();
            last.base = modifierWords(modifiers | modifierFlag(key));
            last.source = key;
            last.lastPress = now;
            changed(newest());
            deadlineMaybeChanged();
            return;
        }
        label.base = modifierKeyWords(key);
        show(label, now);
        deadlineMaybeChanged();
        return;
    }

    const QString words = keyWords(key, modifiers);
    if (words.isEmpty()) {
        return;
    }
    if (typesText(key, text, modifiers)) {
        if (typingLatched(now)) {
            _absorbed.append(key);
            extendTyping(now);
        } else {
            Waiting waiting;
            waiting.key = key;
            waiting.words = words;
            waiting.pressedAt = now;
            _waiting.append(waiting);
        }
        deadlineMaybeChanged();
        return;
    }

    Label label;
    label.kind = Kind::Key;
    label.base = words;
    label.source = key;
    label.held = true;
    label.lastPress = now;
    show(label, now);
    deadlineMaybeChanged();
}

void KeysOnScreenRow::keyRelease(int key, bool autoRepeat, qint64 now) {
    _now = std::max(_now, now);
    if (autoRepeat) {
        return;
    }
    const int absorbed = _absorbed.indexOf(key);
    if (absorbed >= 0) {
        _absorbed.removeAt(absorbed);
        deadlineMaybeChanged();
        return;
    }
    for (int i = 0; i < _waiting.size(); ++i) {
        Waiting& waiting = _waiting[i];
        if (waiting.key == key && waiting.releasedAt < 0) {
            // let go before its 300 ms: a tap. With a tap of a different key in the last 2 s, it's typing.
            waiting.releasedAt = now;
            const qint64 pressedAt = waiting.pressedAt;
            _taps.erase(std::remove_if(_taps.begin(), _taps.end(),
                                       [pressedAt](const Tap& tap) { return tap.pressedAt < pressedAt - TAP_WINDOW; }),
                        _taps.end());
            const bool typing = std::any_of(_taps.begin(), _taps.end(), [key](const Tap& tap) { return tap.key != key; });
            if (typing) {
                startTyping(now);
            } else {
                _taps.append({ key, pressedAt });
                decideWaiting(now);
            }
            deadlineMaybeChanged();
            return;
        }
    }
    for (int row = newest(); row >= 0; --row) {
        if (_labels.at(row).source == key && _labels.at(row).held) {
            release(row, now);
            break;
        }
    }
    deadlineMaybeChanged();
}

void KeysOnScreenRow::buttonPress(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, qint64 now) {
    _now = std::max(_now, now);
    QString name;
    switch (button) {
        case Qt::LeftButton: name = QStringLiteral("Click"); break;
        case Qt::RightButton: name = QStringLiteral("Right Click"); break;
        case Qt::MiddleButton: name = QStringLiteral("Middle Click"); break;
        default: return;
    }
    const QString held = modifierWords(modifiers);
    Label label;
    label.kind = Kind::Button;
    label.base = held.isEmpty() ? name : held + QStringLiteral(" + ") + name;
    label.source = buttonSource(button);
    label.held = true;
    label.lastPress = now;
    show(label, now);
    deadlineMaybeChanged();
}

void KeysOnScreenRow::buttonRelease(Qt::MouseButton button, qint64 now) {
    _now = std::max(_now, now);
    const int source = buttonSource(button);
    for (int row = newest(); row >= 0; --row) {
        if (_labels.at(row).source == source && _labels.at(row).held) {
            release(row, now);
            break;
        }
    }
    deadlineMaybeChanged();
}

// One label a scroll, counted in notches, its count changed at most every 100 ms
void KeysOnScreenRow::wheel(int angleDelta, Qt::KeyboardModifiers modifiers, qint64 now) {
    _now = std::max(_now, now);
    if (angleDelta == 0) {
        return;
    }
    const int sign = angleDelta > 0 ? 1 : -1;
    const QString held = modifierWords(modifiers);
    const QString name = sign > 0 ? QStringLiteral("Scroll Up") : QStringLiteral("Scroll Down");
    const QString words = held.isEmpty() ? name : held + QStringLiteral(" + ") + name;
    if (!_labels.isEmpty()) {
        Label& last = _labels.last();
        if (last.kind == Kind::Wheel && last.base == words && now - last.lastPress <= REPEAT) {
            last.wheelSum += std::abs(angleDelta);
            last.lastPress = now;
            last.releasedAt = now;
            last.fadeAt = now + STAY;
            const bool wasFading = last.fading;
            last.fading = false;
            if (wasFading) {
                changed(newest());
            }
            advance(now);   // the count, if its beat has come
            return;
        }
    }
    Label label;
    label.kind = Kind::Wheel;
    label.base = words;
    label.wheelSign = sign;
    label.wheelSum = std::abs(angleDelta);
    label.wheelShown = 1;
    label.wheelLastShown = now;
    label.lastPress = now;
    label.releasedAt = now;
    label.fadeAt = now + STAY;
    show(label, now);
    deadlineMaybeChanged();
}

// --- time -----------------------------------------------------------------------------------------------------------

void KeysOnScreenRow::advance(qint64 now) {
    _now = std::max(_now, now);
    decideWaiting(now);

    for (int row = 0; row < _labels.size(); ++row) {
        Label& label = _labels[row];
        if (label.kind != Kind::Wheel) {
            continue;
        }
        const int notches = std::max(1, static_cast<int>(std::lround(static_cast<double>(label.wheelSum) / WHEEL_NOTCH)));
        if (notches != label.wheelShown && now >= label.wheelLastShown + WHEEL_BEAT) {
            label.wheelShown = notches;
            label.count = notches;
            label.wheelLastShown = now;
            changed(row);
        }
    }

    // fades: every label whose fade is due, and with it every one due within 0.3 s, start fading together
    bool due = false;
    for (const Label& label : _labels) {
        if (!label.fading && !label.held && label.fadeAt >= 0 && label.fadeAt <= now) {
            due = true;
            break;
        }
    }
    if (due) {
        for (int row = 0; row < _labels.size(); ++row) {
            const Label& label = _labels.at(row);
            if (!label.fading && !label.held && label.fadeAt >= 0 && label.fadeAt <= now + FADE_TOGETHER) {
                scheduleFade(row, now);
            }
        }
    }
    for (int row = _labels.size() - 1; row >= 0; --row) {
        const Label& label = _labels.at(row);
        if (label.fading && label.fadeAt + FADE <= now) {
            remove(row);
        }
    }
    deadlineMaybeChanged();
}

qint64 KeysOnScreenRow::nextDeadline() const {
    qint64 next = -1;
    auto consider = [&next](qint64 at) {
        if (at >= 0 && (next < 0 || at < next)) {
            next = at;
        }
    };
    // a waiting key already past its 300 ms is waiting for a later key (decideWaiting): that one's time is next
    for (const Waiting& waiting : _waiting) {
        if (waiting.pressedAt + HOLD_BACK > _now) {
            consider(waiting.pressedAt + HOLD_BACK);
        }
    }
    for (const Label& label : _labels) {
        if (label.fading) {
            consider(label.fadeAt + FADE);
        } else if (!label.held) {
            consider(label.fadeAt);
        }
        if (label.kind == Kind::Wheel) {
            const int notches = std::max(1, static_cast<int>(std::lround(static_cast<double>(label.wheelSum) / WHEEL_NOTCH)));
            if (notches != label.wheelShown) {
                consider(label.wheelLastShown + WHEEL_BEAT);
            }
        }
    }
    return next;
}

void KeysOnScreenRow::deadlineMaybeChanged() {
    const qint64 next = nextDeadline();
    if (next != _lastDeadline) {
        _lastDeadline = next;
        emit nextDeadlineChanged();
    }
}

void KeysOnScreenRow::clear() {
    // nothing shown: no reset, so the 2D layer isn't redrawn for nothing
    if (!_labels.isEmpty()) {
        beginResetModel();
        _labels.clear();
        endResetModel();
        emit countChanged();
    }
    // keys down now are let go later: their releases find nothing and are ignored
    _waiting.clear();
    _taps.clear();
    deadlineMaybeChanged();
}

void KeysOnScreenRow::dropOldest() {
    if (!_labels.isEmpty()) {
        remove(0);
        deadlineMaybeChanged();
    }
}
