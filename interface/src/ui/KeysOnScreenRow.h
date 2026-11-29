//
//  KeysOnScreenRow.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  View > Show Keys on Screen: the row of labels itself, what it says and when (the app's half is KeysOnScreen.h, the
//  drawing darkride/KeysOnScreen.qml). Fed the keys, clicks and wheel the app hands it, with the time of each; it keeps
//  at most six labels, oldest first. It knows no window, no setting and no clock of its own, so a test feeds it exact
//  times (tests/keys-on-screen).
//
//  TYPED TEXT IS NEVER DRAWN. A key that types a character with no shortcut modifier (a letter, a digit, a symbol,
//  Space; with Shift, Option on the Mac or AltGr on Windows too) waits 300 ms before it's drawn, because the first letter
//  of a word looks like a one-key shortcut until the next one comes:
//  - still held at 300 ms: a control (W to walk), drawn lit; two held together are both drawn;
//  - let go before 300 ms: a tap. A tap is drawn at 300 ms, once no other such key is still undecided;
//  - two taps of different keys within 2 s: "Typing". Nothing undecided is drawn, a tap drawn in those 2 s goes at
//    once, and from then on no such key, tapped or held, is drawn until 2 s after the last one (each extends it).
//  What's left (accepted): a word typed slowly can show its first letter for about a second, and letters more than
//  2 s apart each show. Shortcuts (Cmd or Ctrl), named keys (Esc, Tab, Return, the arrows), clicks and the wheel are
//  drawn at once. Nothing here is stored or written to a log: the labels exist only while they are drawn.
//
//  Cost (performance's read, KEYS-ON-SCREEN-PERF-REVIEW.md): each change redraws the 2D layer, so a label changes only
//  on a press or a release; key repeats are dropped; the wheel counts in place on a 100 ms beat; fades due within
//  0.3 s of each other start together; with nothing shown, no deadline is due and nothing changes.
//

#ifndef hifi_KeysOnScreenRow_h
#define hifi_KeysOnScreenRow_h

#include <QtCore/QAbstractListModel>
#include <QtCore/QString>
#include <QtCore/QVector>

class KeysOnScreenRow : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    // the key names and the order of the modifiers are each system's own (mary's LOOK.md)
    enum class System { Mac, Windows };

    // words: the label without its count ("Cmd + S"); count: 1, or how many times ("×3" is drawn from it)
    enum Role { WordsRole = Qt::UserRole + 1, CountRole, HeldRole, FadingRole };

    // milliseconds, as the row reads them (mary's LOOK.md draft 3, security's rulings, performance's read)
    static constexpr qint64 HOLD_BACK = 300;     // a key that types waits this long before it's drawn
    static constexpr qint64 TAP_WINDOW = 2000;   // two taps of different keys this close are typing
    static constexpr qint64 TYPING_LATCH = 2000; // after typing, nothing that types is drawn for this long
    static constexpr qint64 STAY = 2000;         // a label stays this long after its key is let go
    static constexpr qint64 FADE = 250;          // then fades out over this long
    static constexpr qint64 FADE_TOGETHER = 300; // fades due this close to each other start together
    static constexpr qint64 REPEAT = 900;        // the same key again this soon counts on the same label
    static constexpr qint64 WHEEL_BEAT = 100;    // a scroll's count changes at most this often
    static constexpr int MAX_LABELS = 6;

    explicit KeysOnScreenRow(System system, QObject* parent = nullptr);

    // A key pressed or let go: Qt's key code, its text (what it types, if anything) and the modifiers held. A repeat
    // (a key held down) is dropped, press and release.
    void keyPress(int key, const QString& text, Qt::KeyboardModifiers modifiers, bool autoRepeat, qint64 now);
    void keyRelease(int key, bool autoRepeat, qint64 now);

    // A mouse button pressed (a double click is a second press) or let go
    void buttonPress(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, qint64 now);
    void buttonRelease(Qt::MouseButton button, qint64 now);

    // The wheel turned: Qt's angle delta, up positive (120 a notch); a trackpad's small steps add up to notches
    void wheel(int angleDelta, Qt::KeyboardModifiers modifiers, qint64 now);

    // Whatever is due by `now` happens: a waiting key drawn, a label fading or gone
    void advance(qint64 now);

    // When advance() next has something to do; -1 when nothing is due (nothing is shown or waiting)
    qint64 nextDeadline() const;

    // Every label and every waiting key gone at once (text focus, the sign-in page, a headset, turned off)
    void clear();

    // The row is wider than the view allows: its oldest label goes at once
    Q_INVOKABLE void dropOldest();

    int count() const { return _labels.size(); }

    // what the row shows now, oldest first; a held label ends in " (held)" (for tests)
    QStringList shownForTest() const;

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void countChanged();
    void nextDeadlineChanged();

private:
    enum class Kind { Key, Modifier, Button, Wheel, Typing };

    struct Label {
        Kind kind { Kind::Key };
        QString base;            // the words without a count
        int source { 0 };        // the key or button that holds it lit (0: none)
        int count { 1 };
        bool held { false };
        bool fading { false };
        bool tap { false };         // drawn from a tap of a key that types: removed if typing starts
        qint64 lastPress { 0 };
        qint64 releasedAt { -1 };   // -1 while held
        qint64 fadeAt { -1 };       // when it starts to fade; -1 while held
        int wheelSign { 0 };
        int wheelSum { 0 };         // the angle turned, for the count
        int wheelShown { 0 };       // the count shown
        qint64 wheelLastShown { 0 };
    };

    // a key that types, not yet drawn
    struct Waiting {
        int key { 0 };
        QString words;
        qint64 pressedAt { 0 };
        qint64 releasedAt { -1 };   // -1 while held
    };

    struct Tap {
        int key { 0 };
        qint64 pressedAt { 0 };
    };

    QString keyWords(int key, Qt::KeyboardModifiers modifiers) const;
    QString modifierWords(Qt::KeyboardModifiers modifiers) const;
    QString modifierKeyWords(int key) const;
    bool typesText(int key, const QString& text, Qt::KeyboardModifiers modifiers) const;
    static bool isModifierKey(int key);
    static Qt::KeyboardModifiers modifierFlag(int key);
    static QString withCount(const Label& label);

    bool typingLatched(qint64 now) const { return now < _typingUntil; }
    void startTyping(qint64 now);
    void extendTyping(qint64 now);
    void decideWaiting(qint64 now);
    void drawWaiting(const Waiting& waiting, bool held, qint64 now);

    // the row's changes, as the model reports them
    void show(Label label, qint64 now);
    void changed(int row);
    void remove(int row);
    void release(int row, qint64 now);
    void scheduleFade(int row, qint64 now);
    int newest() const { return _labels.size() - 1; }

    const System _system;
    QVector<Label> _labels;
    QVector<Waiting> _waiting;
    QVector<Tap> _taps;
    QVector<int> _absorbed;     // keys taken as typing: their releases are ignored
    qint64 _typingUntil { -1 };
    qint64 _lastDeadline { -1 };
    qint64 _now { 0 };          // the latest time it was given
    void deadlineMaybeChanged();
};

#endif  // hifi_KeysOnScreenRow_h
