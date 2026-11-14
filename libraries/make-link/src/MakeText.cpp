//
//  MakeText.cpp
//  libraries/make-link/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "MakeText.h"

#include <SanitizeText.h>

QString MakeText::plain(const QString& text, int maxCodePoints) {
    // the one rule, kept in libraries/shared for every place that shows or prints another computer's text
    return sanitizeText(text, maxCodePoints);
}
