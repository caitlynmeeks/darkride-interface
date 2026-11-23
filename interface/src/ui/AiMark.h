//
//  AiMark.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_ui_AiMark_h
#define hifi_ui_AiMark_h

#include <QtCore/QRegularExpression>
#include <QtCore/QString>

// The mark of an AI resident, the same words wherever one is shown (the name tag, Local Chat, the People panel's
// card): the sign, then "AI" with a separator of its own, then its host's own word for it: "✦ AI · tour guide";
// "✦ AI resident" when there is no word. The line says AI whatever the word says, and the word can't re-divide or
// reorder the line it is in:
//  - of the word only letters, digits, spaces, hyphens and apostrophes are drawn. Characters that can't be seen
//    (zero-width, direction marks) are taken out; anything else (a dot, a bullet, a bar, a bracket) becomes a space
//  - then a leading whole word "AI" is taken off (as a host typed it, or as the server sends it, "AI · tour guide"),
//    so "AI" is never said twice
//  - then it is cut to the length the server allows a word, with "…" when anything was cut.
// The server decides what a word may be; this is the app's own guard on what it draws. The one copy of the rule in
// the app: the panels call it through Panels.aiMark.
inline QString aiMark(const QString& hostsWord) {
    // as long as the server lets a host's word be
    const int WORD_MAX = 24;
    // a line break or a tab is a space, not a character that can't be seen
    static const QRegularExpression spaces("[\\s\\p{Z}]");
    static const QRegularExpression unseen("[\\p{Cc}\\p{Cf}\\p{Co}\\p{Cn}\\p{Zl}\\p{Zp}\\p{M}]");
    static const QRegularExpression notAllowed("[^\\p{L}\\p{N} '\\x{2019}-]");
    static const QRegularExpression leadingAi("^(ai(?![\\p{L}\\p{N}])[ '\\x{2019}-]*)+",
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression edges("^[ '\\x{2019}-]+|[ '\\x{2019}-]+$");
    // an accented letter as one letter where it can be (a mark left on its own after that is not drawn)
    QString word = hostsWord.normalized(QString::NormalizationForm_C);
    word = word.replace(spaces, " ").remove(unseen).replace(notAllowed, " ").simplified();
    word.remove(leadingAi);
    // a longer word than the server allows got past it: its start, and "…" to say it was cut
    const bool cut = word.length() > WORD_MAX;
    word = word.left(WORD_MAX).remove(edges);
    if (cut && !word.isEmpty()) {
        word += QChar(0x2026);
    }
    // no word, or the server's own "AI resident" for no word: the plain mark, without the separator
    if (word.isEmpty() || word.compare("resident", Qt::CaseInsensitive) == 0) {
        return QString::fromUtf8("✦ AI resident");
    }
    return QString::fromUtf8("✦ AI · ") + word;
}

#endif // hifi_ui_AiMark_h
