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

#include <QtCore/QChar>
#include <QtCore/QRegularExpression>
#include <QtCore/QString>

// The mark of an AI resident, the same words wherever one is shown (the name tag, Local Chat, the People panel's
// card): the sign, then "AI" with a separator of its own, then its host's own word for it: "✦ AI · tour guide";
// "✦ AI resident" when there is no word. The line says AI whatever the word says, and the word can't re-divide or
// reorder the line it is in:
//  - of the word only letters, digits, spaces, hyphens and apostrophes are drawn. Each character is looked at on its
//    own (no pattern that a broken character could switch off): one that can't be seen (zero-width, a direction
//    mark, an accent left on its own) is taken out; a line break or any space is a space; anything else (a dot, a
//    bullet, a bar, a bracket, a broken character, a letter that is drawn as a dot or a bar) becomes a space
//  - then a leading whole word "AI" is taken off (as a host typed it, or as the server sends it, "AI · tour guide"),
//    so "AI" is never said twice
//  - then it is cut to the length the server allows a word, with "…" when anything was cut.
// The server decides what a word may be; this is the app's own guard on what it draws. The one copy of the rule in
// the app: the panels call it through Panels.aiMark.
inline QString aiMark(const QString& hostsWord) {
    // as long as the server lets a host's word be, in whole characters
    const int WORD_MAX = 24;
    const uint APOSTROPHE = 0x2019;

    // 1. character by character. toUcs4 gives whole characters (a broken half of a pair comes out as one that is no
    // letter, whatever its number); an accented letter is made one letter first where it can be
    // one whole character onto a text (two units for one past U+FFFF)
    auto append = [](QString& text, uint c) {
        if (QChar::requiresSurrogates(c)) {
            text += QChar(QChar::highSurrogate(c));
            text += QChar(QChar::lowSurrogate(c));
        } else {
            text += QChar(ushort(c));
        }
    };
    QString kept;
    const auto characters = hostsWord.normalized(QString::NormalizationForm_C).toUcs4();
    for (const auto character : characters) {
        const uint c = character;
        switch (QChar::category(character)) {
            case QChar::Letter_Uppercase:
            case QChar::Letter_Lowercase:
            case QChar::Letter_Titlecase:
            case QChar::Letter_Other:
                // letters that are drawn as a middle dot (U+A78F) or as bars (the click letters U+01C0 to U+01C3)
                if (c == 0xA78F || (c >= 0x01C0 && c <= 0x01C3)) {
                    kept += QLatin1Char(' ');
                } else {
                    append(kept, c);
                }
                break;
            case QChar::Number_DecimalDigit:
                if (c < 0x10000) {
                    kept += QChar(ushort(c));
                } else {
                    kept += QLatin1Char(' ');
                }
                break;
            case QChar::Mark_NonSpacing:
            case QChar::Mark_SpacingCombining:
            case QChar::Mark_Enclosing:
            case QChar::Other_Format:
            case QChar::Other_PrivateUse:
            case QChar::Other_NotAssigned:
                break;   // never drawn
            case QChar::Other_Control:
                // a tab or a line break is a space; the other control characters are never drawn
                if ((c >= 0x09 && c <= 0x0D) || c == 0x85) {
                    kept += QLatin1Char(' ');
                }
                break;
            default:
                // a hyphen and the two apostrophes stay; every other sign, space, modifier letter or broken
                // character is a space
                kept += (c == '-' || c == '\'' || c == APOSTROPHE) ? QChar(ushort(c)) : QChar(QLatin1Char(' '));
                break;
        }
    }
    QString word = kept.simplified();

    // 2. the leading "AI", as often as it is said (what is left holds only what step 1 let through)
    static const QRegularExpression leadingAi("^(ai(?![\\p{L}\\p{N}])[ '\\x{2019}-]*)+",
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression edges("^[ '\\x{2019}-]+|[ '\\x{2019}-]+$");
    word.remove(leadingAi);

    // 3. a longer word than the server allows got past it: its first whole characters, and "…" to say it was cut
    const auto whole = word.toUcs4();
    const bool cut = whole.size() > WORD_MAX;
    if (cut) {
        word.clear();
        for (int i = 0; i < WORD_MAX; i++) {
            append(word, whole[i]);
        }
    }
    word.remove(edges);
    if (cut && !word.isEmpty()) {
        word += QChar(0x2026);
    }

    // no word, or the server's own "AI resident" for no word: the plain mark, without the separator
    if (word.isEmpty() || word.compare(QLatin1String("resident"), Qt::CaseInsensitive) == 0) {
        return QString::fromUtf8("✦ AI resident");
    }
    return QString::fromUtf8("✦ AI · ") + word;
}

#endif // hifi_ui_AiMark_h
