//
//  SizeNoticeLine.h
//  interface/src/editor
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  What Build mode's status bar says when an add or an edit was refused for its size (EntitySizeNotices::refused):
//  whether anything is said, the line and its tooltip. Apart from the Editor so it can be tested alone.
//

#ifndef hifi_SizeNoticeLine_h
#define hifi_SizeNoticeLine_h

#include <QtCore/QString>

namespace sizenoticeline {

struct Line {
    bool show { false };   // false: nothing goes on the status bar (a world's own script's refusal stays in the log)
    QString text;          // the status bar's line
    QString tooltip;       // empty: the line is its own tooltip
    QString key;           // the same for two refusals that show the same line; compared only, never shown
};

// `property` empty = a worn item that would hold more than an avatar can carry (`limit` bytes); `isNew` = the item was
// being made (no id yet). With a property, `sentence` is the notice's own.
Line forRefusal(bool isNew, const QString& property, int limit, const QString& sentence, bool byWorldScript);

}

#endif // hifi_SizeNoticeLine_h
