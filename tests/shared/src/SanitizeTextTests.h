//
//  SanitizeTextTests.h
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_SanitizeTextTests_h
#define hifi_SanitizeTextTests_h

#include <QtCore/QObject>

class SanitizeTextTests : public QObject {
    Q_OBJECT
private slots:
    void testInvisibleCharactersDropped();
    void testLineBreaksAndTabs();
    void testVariationSelectors();
    void testCapCountsCodePoints();
    void testSplitPairs();
};

#endif // hifi_SanitizeTextTests_h
