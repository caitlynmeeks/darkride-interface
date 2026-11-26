//
//  ScreenKeyWords.js
//  interface/resources/qml/darkride
//
//  The VR screen keyboard's suggestion strip (ScreenKeys.qml): the words a typed start may become. The list itself
//  comes with a sourced word list (a public-domain or permissively licensed frequency list, its licence read by
//  release and security and its CREDITS.txt beside it); until then there is none, and the strip offers nothing.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

.pragma library

// most used first, lower case, each once
var WORDS = [];

// the first three words (most used first) that go on from what's typed, in its case: "He" gives "Hello". What's typed,
// if it's a word itself, comes first, so a press finishes it with a space
function suggest(typed) {
    if (!typed || WORDS.length === 0) {
        return [];
    }
    var lower = typed.toLowerCase();
    var found = [];
    for (var i = 0; i < WORDS.length && found.length < 3; i++) {
        var word = WORDS[i];
        if (word.length > lower.length && word.indexOf(lower) === 0) {
            found.push(typed + word.substring(typed.length));
        }
    }
    if (WORDS.indexOf(lower) >= 0) {
        found.unshift(typed);
        found = found.slice(0, 3);
    }
    return found;
}
