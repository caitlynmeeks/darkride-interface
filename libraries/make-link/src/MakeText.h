//
//  MakeText.h
//  libraries/make-link/src
//
//  Words as plain text, for Make's panel and its channel to Claude Code: the one rule both walls use (the dock's
//  clean() and the link's channel event; security C2/C5, S1 11-07). By code point, never by UTF-16 unit, so a tag
//  character (a surrogate pair) is seen whole and a cut never splits a pair.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#pragma once
#ifndef hifi_MakeText_h
#define hifi_MakeText_h

#include <QtCore/QString>

class MakeText {
public:
    /// sanitizeText (libraries/shared/src/SanitizeText.h): line breaks kept, a tab as a space; control, bidi, separator,
    /// zero-width, tag and extra variation-selector characters dropped, by code point; at most `maxCodePoints` when more
    /// than 0.
    static QString plain(const QString& text, int maxCodePoints = 0);
};

#endif // hifi_MakeText_h
