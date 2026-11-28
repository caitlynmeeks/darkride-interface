//
//  ScreenKeyWords.js
//  interface/resources/qml/darkride
//
//  The VR screen keyboard's suggestion strip (ScreenKeys.qml): the words a typed start may become. The words are
//  SCOWLv2's with a few of Darkride's own (words/WordList.js, its CREDITS.txt and SCOWL's Copyright beside it), the
//  everyday ones first. Loaded in the background (ScreenKeyWordsItem.qml, by ScreenKeys.qml's Loader), never at the
//  keyboard's raise.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

.pragma library
.import "words/WordList.js" as List

// how many letters typed before Darkride's own words in List.FIRST come ahead of the rest
var FIRST_FROM = 4;

// made the first time a word starting with a letter is typed, one letter at a time: that letter's words in
// WordList.js's order, each in lower case beside it (for the compare), and each one known, for "is what's typed a word
// itself" (lower case to the word as it's offered: "tuesday" to "Tuesday"), except a capitalised one outside the
// everyday band (a name: "jan" isn't the name Jan)
var byLetter = Object.create(null);

function wordsFor(first) {
    var made = byLetter[first];
    if (made !== undefined) {
        return made;
    }
    made = { words: [], lower: [], known: Object.create(null) };
    if (Object.prototype.hasOwnProperty.call(List.LETTERS, first)) {
        var words = List.LETTERS[first].join(" ").split(" ");
        var everyday = Object.prototype.hasOwnProperty.call(List.EVERYDAY, first) ? List.EVERYDAY[first] : 0;
        for (var i = 0; i < words.length; i++) {
            if (words[i] !== "") {
                var lower = words[i].toLowerCase();
                if (made.words.length < everyday || lower === words[i]) {
                    made.known[lower] = words[i];
                }
                made.words.push(words[i]);
                made.lower.push(lower);
            }
        }
    }
    byLetter[first] = made;
    return made;
}

function listed(table, first) {
    return Object.prototype.hasOwnProperty.call(table, first) ? table[first] : [];
}

// a word under a root (List.SPELLED) waits until the typed letters spell that root in full
function waits(lowerWord, lowerTyped, roots) {
    for (var i = 0; i < roots.length; i++) {
        if (lowerWord.indexOf(roots[i]) === 0 && lowerTyped.indexOf(roots[i]) !== 0) {
            return true;
        }
    }
    return false;
}

// a word as it's offered for what's typed: a capitalised word whole, as it's written ("tue" gives "Tuesday", and
// ScreenKeys.qml re-cases the typed letters); typed in capitals (two letters or more), in capitals ("HEL" gives
// "HELLO"); otherwise what was typed, as typed, and the rest ("He" gives "Hello")
function offered(word, typed) {
    var shouting = typed.length > 1 && typed === typed.toUpperCase() && typed !== typed.toLowerCase();
    if (shouting) {
        return typed + word.substring(typed.length).toUpperCase();
    }
    if (word !== word.toLowerCase()) {
        return word;
    }
    return typed + word.substring(typed.length);
}

// the first three words that go on from what's typed. What's typed, if it's a word itself, comes first, so a press
// finishes it with a space; then, from the fourth letter, Darkride's own words (List.FIRST); then the rest in order
function suggest(typed) {
    if (!typed) {
        return [];
    }
    var lower = typed.toLowerCase();
    var first = lower.charAt(0);
    var letter = wordsFor(first);
    var roots = listed(List.SPELLED, first);
    var found = [];
    var seen = Object.create(null);
    function add(word, lowerWord) {
        if (found.length < 3 && seen[lowerWord] !== true && !waits(lowerWord, lower, roots)) {
            seen[lowerWord] = true;
            found.push(offered(word, typed));
        }
    }
    var exact = letter.known[lower];
    if (exact !== undefined) {
        add(exact, lower);
    }
    if (lower.length >= FIRST_FROM) {
        var ours = listed(List.FIRST, first);
        for (var j = 0; j < ours.length; j++) {
            var ourLower = ours[j].toLowerCase();
            if (ourLower.length > lower.length && ourLower.indexOf(lower) === 0) {
                add(ours[j], ourLower);
            }
        }
    }
    for (var i = 0; i < letter.words.length && found.length < 3; i++) {
        var lowerWord = letter.lower[i];
        if (lowerWord.length > lower.length && lowerWord.indexOf(lower) === 0) {
            add(letter.words[i], lowerWord);
        }
    }
    return found;
}
