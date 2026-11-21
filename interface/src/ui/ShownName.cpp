//
//  ShownName.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ShownName.h"

#include <QtCore/QChar>
#include <QtCore/QVector>

namespace shownname {

namespace {

const uint ELLIPSIS = 0x2026;

// the straight one, the curly pair, and the ones that read like them: low and reversed quotes, the double prime, the
// full-width one
bool isDoubleQuote(uint point) {
    return point == '"' || point == 0x201C || point == 0x201D || point == 0x201E || point == 0x201F
        || point == 0x2033 || point == 0xFF02;
}

void append(QString& text, uint point) {
    if (QChar::requiresSurrogates(point)) {
        text.append(QChar(QChar::highSurrogate(point)));
        text.append(QChar(QChar::lowSurrogate(point)));
    } else {
        text.append(QChar(ushort(point)));
    }
}

}

QString plain(const QString& name) {
    QString line;
    line.reserve(name.size());
    const auto points = name.toUcs4();   // by character, so a pair of surrogates is never cut or judged by halves
    for (const auto point : points) {
        switch (QChar::category(point)) {
            case QChar::Other_Control:
            case QChar::Separator_Line:
            case QChar::Separator_Paragraph:
                line.append(QChar(' '));   // a line break or a tab parted two words
                break;
            case QChar::Other_Format:
            case QChar::Other_Surrogate:
            case QChar::Other_PrivateUse:
            case QChar::Other_NotAssigned:
                break;
            default:
                // the name's own double quotes become single ones: it can't close the quotes it stands in and
                // read on as the app's words
                append(line, isDoubleQuote(point) ? uint('\'') : uint(point));
        }
    }
    line = line.simplified();

    const auto kept = line.toUcs4();
    if (kept.size() <= MAX_LENGTH) {
        return line;
    }
    const int head = MAX_LENGTH / 2;
    const int tail = MAX_LENGTH - 1 - head;
    QString cut;
    for (int i = 0; i < head; i++) {
        append(cut, kept[i]);
    }
    append(cut, ELLIPSIS);
    for (int i = int(kept.size()) - tail; i < int(kept.size()); i++) {
        append(cut, kept[i]);
    }
    return cut;
}

QString quoted(const QString& name) {
    const QString line = plain(name);
    return line.isEmpty() ? QString() : QChar(0x201C) + line + QChar(0x201D);
}

QString scriptIn(const QString& thingName, bool serverScript) {
    const QString script = serverScript ? QStringLiteral("server script") : QStringLiteral("script");
    const QString thing = quoted(thingName);
    return thing.isEmpty() ? "a " + script : "the " + script + " in " + thing;
}

}
