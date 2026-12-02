//
//  SizeNoticeLine.cpp
//  interface/src/editor
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SizeNoticeLine.h"

#include <QtCore/QLocale>

namespace sizenoticeline {

Line forRefusal(bool isNew, const QString& property, int limit, const QString& sentence, bool byWorldScript) {
    Line line;
    if (byWorldScript) {
        return line;
    }
    line.show = true;
    if (!property.isEmpty()) {
        line.text = sentence;
        line.key = sentence;
        return line;
    }
    // one sentence on the bar, the why and what to do in its tooltip (mary 11-21)
    const QString most = QLocale(QLocale::English).toString(limit);
    line.text = isNew ? QString("Too big to wear: this item holds more than the %1 bytes an avatar can "
                                "carry.").arg(most)
                      : QString("Too big to save: this change would make the item hold more than the %1 "
                                "bytes an avatar can carry.").arg(most);
    line.tooltip = QString("Everything in a worn item travels with the avatar.\n"
                           "Shorten its User Data, Script or Description, or move a long "
                           "script into a file.\n") +
                   (isNew ? "Nothing was added." : "Nothing changed.");
    line.key = QString(isNew ? "new %1" : "change %1").arg(limit);
    return line;
}

QString forParentLoop(int refused, int moved, const QString& oneSentence) {
    if (refused <= 0) {
        return QString();
    }
    // each opens as the one-entity sentence does, so they read as a pair; the count in digits says how many to look for
    if (moved <= 0) {
        return refused == 1 ? oneSentence
                            : QString("Can't use that parent: it already moves with each of these. Nothing changed.");
    }
    return refused == 1
        ? QString("Can't use that parent for 1 of these: it already moves with that one. The rest now use it.")
        : QString("Can't use that parent for %1 of these: it already moves with them. The rest now use it.").arg(refused);
}

}
