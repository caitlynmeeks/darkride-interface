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

}
