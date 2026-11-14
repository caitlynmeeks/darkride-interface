//
//  SanitizeText.h
//  libraries/shared/src
//
//  Text another computer or a world gives, made safe to show or print: one rule, by code point.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#pragma once
#ifndef hifi_SanitizeText_h
#define hifi_SanitizeText_h

#include <QtCore/QString>

/// `text` with line breaks kept, a tab as a space, and these dropped: control characters (C0, DEL, C1), the bidi
/// overrides, isolates and marks (U+202A-202E, U+2066-2069, U+200E, U+200F, U+061C), the line and paragraph separators
/// (U+2028, U+2029), zero-width and invisible format characters (U+200B-200D, U+2060-2064, U+206A-206F, U+FEFF,
/// U+FFF9-FFFB, U+180E), the soft hyphen and the Hangul fillers (U+00AD, U+115F, U+1160, U+3164, U+FFA0), the tag
/// characters (U+E0000-E007F: invisible, and able to carry hidden text), the variation
/// selectors supplement (U+E0100-E01EF) and every variation selector after the first in a run. By code point, so a
/// character outside the Basic Multilingual Plane is judged whole (an unpaired surrogate comes out as U+FFFD). Then at
/// most `maxCodePoints` code points when that is more than 0, never splitting a pair.
QString sanitizeText(const QString& text, int maxCodePoints = 0);

/// The same, for one line of a log or a message: a line break (and a tab) becomes a space, so the text can't start a
/// line of its own.
QString sanitizeTextOneLine(const QString& text, int maxCodePoints = 0);

#endif // hifi_SanitizeText_h
