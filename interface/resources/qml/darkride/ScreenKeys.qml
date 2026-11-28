//
//  ScreenKeys.qml
//  interface/resources/qml/darkride
//
//  The VR screen's keyboard: one page on a panel of its own (VrScreen's Keys piece), under and in front of the middle.
//  Every key shows at once and takes the lasers' presses as any panel does; the grip on it moves it on its own. What
//  it types goes through the app's hook on this item (ui/ScreenHooks: ScreenKeysHook, which Panels puts here only in
//  the screen's own window): text whole, as an input method commits it, and the few keys that aren't text. Nothing
//  here is callable by a script, and no typed word is kept anywhere but in `word` below, until the next space. The
//  suggestion words (ScreenKeyWords.js and its list) load in the background after the page is first shown.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

import QtQuick 2.15
import QtQuick.Window 2.15
import "panel"

Rectangle {
    id: root
    // laid out for 680 x 300; the surface may have more pixels than that (VrScreen's texture scale)
    readonly property real k: height / 300
    // the panels' colours and corners (mary's roles, VR-KEYBOARD.png 11-11); the surface clears see-through
    color: Theme.background
    radius: 18 * k

    // Where the typing goes, set by the app at each raise and after each press while it's up (VrScreen::tellKeys):
    // whether a text box has it at all; Darkride's own panel's name when it's ours; a script's page in one of our panels
    // (with the script's file name as Darkride writes it, or ""); a world's dialog over the middle panel (its name never
    // said: the world chooses it); otherwise a page in this world. And the box's kind: a password, a number box, a box of
    // several lines, a box asking for no suggested words (ScreenKeysLine::asksNoWords)
    property bool hasBox: true
    property bool worldDialog: false
    property string panelName: ""
    property bool scriptPage: false
    property string scriptName: ""
    property bool password: false
    property bool numbers: false
    property bool multiLine: false
    property bool noWords: false

    signal commitText(string text)
    // a suggestion that changes the case of the typed letters ("tue" gives "Tuesday "): the app replaces those letters
    // only if the box shows them right before its caret, else it types the rest (ScreenKeysHook::replaceWord)
    signal replaceWord(string text, int typed)
    signal keyPressed(int key, int modifiers)
    signal hideWanted()

    // back to the letters, nothing shifted, no word: the app calls it at each raise
    function reset() {
        shifted = false;
        capsLock = false;
        symbols = false;
        phrases = false;
        padOff = false;
        word = "";
    }
    onPasswordChanged: { word = ""; phrases = false; }
    onNumbersChanged: { padOff = false; symbols = false; phrases = false; }

    property bool shifted: false
    property bool capsLock: false
    property bool symbols: false
    property bool phrases: false
    property int phraseGroup: 0
    property bool padOff: false   // a number box's "ABC": the letters for once
    readonly property bool upper: shifted || capsLock
    readonly property bool showPad: numbers && !padOff && !phrases

    // the line at the strip's left end: where the typing goes, in Darkride's words only (never a page's own title;
    // a script's file name in curly quotes, as Home's "From" headings write it; mary 11-26)
    // WHERE first, then "a password" for a password box: a box that isn't ours always says whose it is, so a world or a
    // script asking for a password can't hide behind "Typing a password" (mary 11-26, team/mary/brand/vr-next/README.md)
    readonly property string scriptWhere: scriptName !== "" ? "a page from \u201c" + scriptName + "\u201d" : "a script's page"
    readonly property string whereLine: !hasBox ? "Choose a box to type in" :
        worldDialog ? (password ? "Typing a password for this world" : "Typing your answer to this world") :
        scriptPage ? (password ? "Typing a password in " : "Typing in ") + scriptWhere :
        panelName !== "" ? (password ? "Typing a password" : "Typing in " + panelName) :
        (password ? "Typing a password in a page in this world" : "Typing in a page in this world")

    // the word being typed, as this keyboard typed it (a press in the box elsewhere isn't seen: a space, Enter or a
    // stop starts a new word), and the words it may become. None for a password (nothing it types is kept), none for
    // a box asking for none, and none until the words are loaded (no spinner: the strip is just empty)
    property string word: ""
    readonly property var suggestions: password || noWords || !hasBox || !words.ready ? [] : words.item.suggest(word)

    // Quick Phrases (mary's draft 2, team/mary/brand/vr-next/QUICK-PHRASES.md, until Caity's own list): one line each,
    // by group, typed whole on a press
    readonly property var phraseGroups: [
        { name: "Hello", phrases: ["Hi everyone! 👋", "Hey!", "Nice to meet you!", "Welcome!", "Thank you!"] },
        { name: "Together", phrases: ["Follow me!", "Want to ride together?", "Hop on!", "Where's everyone going?", "Wait for me!"] },
        { name: "Away", phrases: ["Be right back", "See you later!", "Typing in a headset, one sec!"] },
        { name: "Fun", phrases: ["Wheeeee!", "So cool!", "lol", "<3", "¯\\_(ツ)_/¯"] }
    ]

    function type(text) {
        root.commitText(text);
    }
    function key(code, modifiers) {
        root.keyPressed(code, modifiers || 0);
    }
    function shownText(text) {
        return upper && !symbols ? text.toUpperCase() : text;
    }

    // the box may have changed, or its caret moved, since the word began (the app calls it whenever it tells the page
    // where the typing goes: a raise, a press on a panel, a panel's focus moving)
    function clearWord() {
        word = "";
    }

    // a suggestion taken: the rest of the word and a space are typed. Every suggestion begins with what was typed, in
    // some case (ScreenKeyWords.suggest): as typed, only the rest is typed; in another case ("tue" gives "Tuesday"),
    // the app is asked to replace the typed letters, which it does only when the box shows them right before its caret
    // (else it types the rest). Either way, if the box changed unseen, the visitor gets a few letters too many, never
    // their own text gone
    function take(suggestion) {
        if (suggestion.toLowerCase().indexOf(word.toLowerCase()) !== 0) {
            return;
        }
        if (suggestion.indexOf(word) === 0) {
            type(suggestion.substring(word.length) + " ");
        } else {
            root.replaceWord(suggestion + " ", word.length);
        }
        word = "";
        if (shifted && !capsLock) {
            shifted = false;
        }
    }

    function press(spec) {
        if (typeof spec === "string" || spec.text !== undefined) {
            var text = shownText(typeof spec === "string" ? spec : spec.text);
            type(text);
            // letters, digits and an apostrophe make a word; anything else ends it
            word = password ? "" : /^[A-Za-z0-9']$/.test(text) ? word + text : "";
            if (shifted && !capsLock) {
                shifted = false;
            }
            return;
        }
        switch (spec.kind) {
            case "backspace": key(Qt.Key_Backspace); word = word.substring(0, Math.max(0, word.length - 1)); break;
            case "enter": key(Qt.Key_Return); word = ""; break;
            case "space": type(" "); word = ""; break;
            // what's selected in the box (a drag of the laser selects), as Ctrl+C and Ctrl+V do on the desktop
            case "copy": key(Qt.Key_C, Qt.ControlModifier); break;
            case "paste": key(Qt.Key_V, Qt.ControlModifier); word = ""; break;
            // the whole box emptied: all of it selected, then deleted
            case "clear": key(Qt.Key_A, Qt.ControlModifier); key(Qt.Key_Backspace); word = ""; break;
            case "shift":
                // a second press while shifted locks the capitals; a third lets them go
                if (capsLock) {
                    capsLock = false;
                    shifted = false;
                } else if (shifted) {
                    capsLock = true;
                } else {
                    shifted = true;
                }
                break;
            case "symbols": symbols = !symbols; break;
            case "phrases": phrases = !phrases; break;
            case "letters": phrases = false; symbols = false; padOff = numbers; break;
            case "pad": padOff = false; symbols = false; phrases = false; break;
            case "hide": word = ""; root.hideWanted(); break;
        }
    }

    // The rows. A plain key is its text; any other is an object: text (typed as it is), or a kind with its label; span =
    // how many key widths (a row is at most 12). The bottom row is the same on every page but the number pad's
    readonly property var bottomRow: [
        symbols ? { label: "abc", kind: "symbols", span: 1.5 } : phrases ? { label: "abc", kind: "letters", span: 1.5 } :
            numbers ? { label: "123", kind: "pad", span: 1.5, name: "Number pad" } : { label: "?123", kind: "symbols", span: 1.5 },
        { label: "Copy", kind: "copy", span: 1.25, needsBox: true },
        { label: "Paste", kind: "paste", span: 1.25, needsBox: true },
        { label: "", kind: "space", span: password ? 3.75 : 2.75 }
    ].concat(password ? [] : [{ label: "★", kind: "phrases", span: 1, name: "Quick Phrases" }]).concat([
        phrases ? { label: "Enter", kind: "enter", span: 1 } : symbols ? "/" : "@",
        { label: "Clear", kind: "clear", span: 1.25, needsBox: true },
        { label: "Done", kind: "hide", span: 1.5, name: "Put the keyboard away" }
    ])
    readonly property var letterRows: [
        ["1", "2", "3", "4", "5", "6", "7", "8", "9", "0", { label: "⌫", kind: "backspace", span: 1.5, name: "Delete" }],
        ["q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "-"],
        ["a", "s", "d", "f", "g", "h", "j", "k", "l", "'", { label: "Enter", kind: "enter", span: 1.5 }],
        [{ label: "⇧", kind: "shift", span: 1.5, name: "Shift" }, "z", "x", "c", "v", "b", "n", "m", ",", ".", "?"],
        bottomRow
    ]
    readonly property var symbolRows: [
        ["1", "2", "3", "4", "5", "6", "7", "8", "9", "0", { label: "⌫", kind: "backspace", span: 1.5, name: "Delete" }],
        ["!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "_"],
        ["~", "`", "+", "=", "{", "}", "[", "]", "\\", "|", { label: "Enter", kind: "enter", span: 1.5 }],
        [{ label: "⇧", kind: "shift", span: 1.5, name: "Shift" }, "<", ">", ";", ":", "\"", "€", "£", ",", ".", "?"],
        bottomRow
    ]
    // a number box: the numbers large, as a phone's number pad
    readonly property var padRows: [
        [{ text: "1", span: 2.5 }, { text: "2", span: 2.5 }, { text: "3", span: 2.5 }, { label: "⌫", kind: "backspace", span: 3, name: "Delete" }],
        [{ text: "4", span: 2.5 }, { text: "5", span: 2.5 }, { text: "6", span: 2.5 }, { label: "Enter", kind: "enter", span: 3 }],
        [{ text: "7", span: 2.5 }, { text: "8", span: 2.5 }, { text: "9", span: 2.5 }, { text: "-", span: 3 }],
        [{ text: ".", span: 2.5 }, { text: "0", span: 2.5 }, { text: ",", span: 2.5 }, { label: "Done", kind: "hide", span: 3, name: "Put the keyboard away" }],
        [{ label: "ABC", kind: "letters", span: 2.5 }, { label: "Copy", kind: "copy", span: 2.5, needsBox: true },
            { label: "Paste", kind: "paste", span: 2.5, needsBox: true }, { label: "Clear", kind: "clear", span: 3, needsBox: true }]
    ]
    readonly property var rows: showPad ? padRows : phrases ? [bottomRow] : symbols ? symbolRows : letterRows

    readonly property real pad: 12 * k
    readonly property real gap: 6 * k
    readonly property real keyWidth: (width - 2 * pad - 11 * gap) / 12
    readonly property real stripHeight: 48 * k
    readonly property real keyHeight: (height - 2 * pad - 5 * gap - stripHeight) / 5
    readonly property real ring: 2 * k   // the tint ring under the laser

    Column {
        anchors { fill: parent; margins: root.pad }
        spacing: root.gap

        // the strip: where the typing goes at the left, then the suggestions (three, the likeliest in the middle as
        // the iPhone has them), or Quick Phrases' groups
        Item {
            width: parent.width
            height: root.stripHeight

            Text {
                id: whereText
                anchors { left: parent.left; leftMargin: 8 * root.k; verticalCenter: parent.verticalCenter }
                // the whole strip when it has no words to share it with (Quick Phrases' groups still need their part)
                width: root.password || (root.noWords && !root.phrases) ? parent.width - 16 * root.k :
                    Math.min(implicitWidth, parent.width * 0.38)
                text: root.whereLine
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.secondaryText
                font.pixelSize: 18 * root.k
            }

            Row {
                id: strip
                visible: !root.password && !root.noWords && !root.phrases
                anchors { left: whereText.right; leftMargin: 8 * root.k; right: parent.right; top: parent.top; bottom: parent.bottom }
                readonly property var shown: root.suggestions.length === 3
                    ? [root.suggestions[1], root.suggestions[0], root.suggestions[2]] : root.suggestions
                Repeater {
                    model: 3
                    delegate: Item {
                        width: strip.width / 3
                        height: strip.height
                        readonly property string suggestion: index < strip.shown.length ? strip.shown[index] : ""
                        Rectangle {
                            anchors { fill: parent; margins: 2 * root.k }
                            radius: 8 * root.k
                            color: suggestionArea.pressed && suggestion !== "" ? Theme.cardPressed : "transparent"
                            border.width: suggestionArea.containsMouse && suggestion !== "" ? root.ring : 0
                            border.color: Theme.tint
                        }
                        Text {
                            anchors.centerIn: parent
                            width: parent.width - 16 * root.k
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            text: suggestion
                            textFormat: Text.PlainText
                            color: Theme.text
                            font.pixelSize: root.stripHeight * 0.46
                            font.weight: suggestion === root.suggestions[0] ? Font.DemiBold : Font.Normal
                        }
                        // the thin lines between them
                        Rectangle {
                            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
                            width: Math.max(1, root.k)
                            height: parent.height * 0.5
                            color: Theme.separator
                        }
                        MouseArea {
                            id: suggestionArea
                            anchors.fill: parent
                            enabled: suggestion !== ""
                            hoverEnabled: true
                            onPressed: root.take(suggestion)
                        }
                    }
                }
            }

            // Quick Phrases' groups, in place of the suggestions
            Row {
                id: groups
                visible: root.phrases
                anchors { left: whereText.right; leftMargin: 8 * root.k; right: parent.right; top: parent.top; bottom: parent.bottom }
                spacing: root.gap
                Repeater {
                    model: root.phraseGroups
                    delegate: Rectangle {
                        width: (groups.width - 3 * root.gap) / 4
                        height: groups.height
                        radius: 8 * root.k
                        readonly property bool current: index === root.phraseGroup
                        color: groupArea.pressed ? Theme.cardPressed : current ? Theme.card : "transparent"
                        border.width: groupArea.containsMouse ? root.ring : 0
                        border.color: Theme.tint
                        Accessible.role: Accessible.PageTab
                        Accessible.name: modelData.name
                        Text {
                            anchors.centerIn: parent
                            text: modelData.name
                            textFormat: Text.PlainText
                            color: current ? Theme.text : Theme.secondaryText
                            font.pixelSize: 18 * root.k
                            font.weight: current ? Font.DemiBold : Font.Normal
                        }
                        MouseArea {
                            id: groupArea
                            anchors.fill: parent
                            hoverEnabled: true
                            onPressed: root.phraseGroup = index
                        }
                    }
                }
            }
        }

        // Quick Phrases: the group's, two to a row (no list to scroll: a phrase types on its press)
        Grid {
            id: phraseGrid
            visible: root.phrases
            columns: 2
            spacing: root.gap
            Repeater {
                model: root.phrases ? root.phraseGroups[root.phraseGroup].phrases : []
                delegate: Rectangle {
                    width: (phraseGrid.parent.width - root.gap) / 2
                    height: root.keyHeight
                    radius: 10 * root.k
                    color: phraseArea.pressed ? Theme.cardPressed : Theme.card
                    border.width: phraseArea.containsMouse ? root.ring : 0
                    border.color: Theme.tint
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData
                    Text {
                        anchors { fill: parent; leftMargin: 14 * root.k; rightMargin: 14 * root.k }
                        verticalAlignment: Text.AlignVCenter
                        text: modelData
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.text
                        font.pixelSize: root.keyHeight * 0.4
                    }
                    MouseArea {
                        id: phraseArea
                        anchors.fill: parent
                        enabled: root.hasBox
                        hoverEnabled: true
                        onPressed: { root.type(modelData); root.word = ""; }
                    }
                }
            }
        }
        // the phrases' rows that aren't used keep the bottom row at the bottom
        Item {
            visible: root.phrases
            width: 1
            height: Math.max(0, 4 * (root.keyHeight + root.gap) - phraseGrid.height - 2 * root.gap)
        }

        Repeater {
            model: root.rows
            delegate: Row {
                readonly property var keys: modelData
                spacing: root.gap
                anchors.horizontalCenter: parent.horizontalCenter
                Repeater {
                    model: keys
                    // A key: letters, digits and the space bar on the card; the others on the fill; Enter the one filled with the tint.
                    // Under the laser it gets the tint ring at once, pressed the pressed card; nothing animates (performance: no
                    // picture is drawn while nothing changes)
                    delegate: Rectangle {
                        id: keyItem
                        readonly property var spec: modelData
                        readonly property bool special: typeof spec !== "string" && spec.text === undefined
                        readonly property string kind: special ? spec.kind : ""
                        readonly property real span: typeof spec === "string" ? 1 : spec.span
                        readonly property bool usable: !(typeof spec !== "string" && spec.needsBox) || root.hasBox
                        readonly property bool lit: (kind === "shift" && root.upper) || (kind === "phrases" && root.phrases)
                        // the key that finishes what's typed: Enter in a one-line box; in a box of several lines
                        // Enter is a new line and no key is filled (mary 11-26). Done is never filled
                        readonly property bool filled: kind === "enter" && !root.multiLine
                        readonly property string label: special ? spec.label : root.shownText(typeof spec === "string" ? spec : spec.text)
                        width: root.keyWidth * span + root.gap * (span - 1)
                        height: root.keyHeight
                        radius: 10 * root.k
                        opacity: usable ? 1 : Theme.dimmed
                        color: keyArea.pressed ? (filled ? Qt.darker(Theme.tint, 1.25) : Theme.cardPressed) :
                            filled ? Theme.tint : special && kind !== "space" ? Theme.fill : Theme.card
                        border.width: keyArea.containsMouse && usable ? root.ring : 0
                        border.color: Theme.tint
                        Accessible.role: Accessible.Button
                        Accessible.name: special && spec.name ? spec.name : special && kind === "space" ? "Space" : label

                        Text {
                            anchors.centerIn: parent
                            text: keyItem.kind === "shift" && root.capsLock ? "⇪" : keyItem.label
                            textFormat: Text.PlainText
                            color: keyItem.filled ? Theme.background : keyItem.lit ? Theme.tint : Theme.text
                            font.pixelSize: keyItem.special && keyItem.label.length > 2 ? root.keyHeight * 0.34 : root.keyHeight * 0.46
                            font.weight: Font.DemiBold
                        }
                        // the space bar's own mark (no build number on it)
                        Rectangle {
                            visible: keyItem.kind === "space"
                            anchors.centerIn: parent
                            width: parent.width * 0.4
                            height: 3 * root.k
                            radius: height / 2
                            color: Theme.tertiaryText
                        }
                        MouseArea {
                            id: keyArea
                            anchors.fill: parent
                            enabled: keyItem.usable
                            hoverEnabled: true
                            // on the press, as a keyboard types
                            onPressed: root.press(keyItem.spec)
                        }
                    }
                }
            }
        }
    }

    // The suggestion words (ScreenKeyWords.js and words/WordList.js, about 400 KB of script): loaded in the background,
    // a moment after this page is made and first shown at the keyboard's first raise, never in the raise's own turn
    // (performance 11-26), so the keys come up at once; until they're in, the strip is empty. Loaded once: the page
    // stays made while the keyboard goes up and down
    Loader {
        id: words
        readonly property bool ready: status === Loader.Ready && item !== null
        asynchronous: true
        active: false
        source: "ScreenKeyWordsItem.qml"
    }
    Timer {
        id: wordsLater
        interval: 250
        onTriggered: words.active = true
    }

    // as a screen slot does: in its window, it tells Panels, which puts the app's hook for its keys on it only in the
    // screen's own window. It's never made ahead, so it always tells
    readonly property bool inWindow: root.Window.window !== null
    onInWindowChanged: {
        if (inWindow) {
            Panels.screenSlotReady("keys", root);
            wordsLater.start();
        }
    }
    Component.onCompleted: {
        if (inWindow) {
            Panels.screenSlotReady("keys", root);
            wordsLater.start();
        }
    }

    // what a Web entity's surface asks of its QML: nothing to send, nothing loading to stop
    signal sendToScript(var message)
    function stop() {}
}
