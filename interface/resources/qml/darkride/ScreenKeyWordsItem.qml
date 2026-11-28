//
//  ScreenKeyWordsItem.qml
//  interface/resources/qml/darkride
//
//  The VR screen keyboard's suggestion words as an item, so ScreenKeys.qml can load them in the background (its
//  Loader, asynchronous): ScreenKeyWords.js and its list are read only when this is made. Nothing to show.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

import QtQuick 2.15
import "ScreenKeyWords.js" as Words

Item {
    visible: false

    // up to three words what's typed may become (ScreenKeyWords.suggest)
    function suggest(typed) {
        return Words.suggest(typed);
    }
}
