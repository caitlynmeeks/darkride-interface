//
//  AiMark.h
//  interface/src/chat
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_chat_AiMark_h
#define hifi_chat_AiMark_h

#include <QtCore/QRegularExpression>
#include <QtCore/QString>

// The mark of an AI resident, the same words wherever one is shown (the name tag, Local Chat, the People panel's
// card): the sign, then "AI" with a separator of its own, then its host's own word for it: "✦ AI · tour guide";
// "✦ AI resident" when there is no word. The line says AI whatever the word says: a word that already starts with
// the whole word "AI" (with or without the separator, as the server may send it) has that taken off first, so "AI"
// is never said twice. PeoplePanel.qml's aiMark is the same rule.
inline QString aiMark(const QString& hostsWord) {
    static const QRegularExpression leadingAi("^(ai(?![A-Za-z0-9])[\\s\\x{00b7}\\-\\x{2013}\\x{2014}:,.;!?/|]*)+",
                                              QRegularExpression::CaseInsensitiveOption);
    QString word = hostsWord.trimmed();
    word.remove(leadingAi);
    word = word.trimmed();
    // no word, or the server's own "AI resident" for no word: the plain mark, without the separator
    if (word.isEmpty() || word.compare("resident", Qt::CaseInsensitive) == 0) {
        return QString::fromUtf8("✦ AI resident");
    }
    return QString::fromUtf8("✦ AI · ") + word;
}

#endif // hifi_chat_AiMark_h
