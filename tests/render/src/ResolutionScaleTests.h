//
//  ResolutionScaleTests.h
//  tests/render/src
//
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ResolutionScaleTests_h
#define hifi_ResolutionScaleTests_h

#include <QtTest/QtTest>

// The render scale is held to a sane range (render/ResolutionScale.h): a finite number from 0.1 to 2.0 is kept, and
// anything else gives the fallback.
class ResolutionScaleTests : public QObject {
    Q_OBJECT

private slots:
    void scalesInsideTheRangeAreKept();
    void theRangesEdgesAreKept();
    void scalesOutsideTheRangeGiveTheFallback();
    void valuesThatAreNoNumberGiveTheFallback();
    void storedValuesThatAreNoNumberGiveTheFallback();
    void theFallbackIsTheCallers();
    void theSettersTestRefusesWhatIsNotUsable();
};

#endif // hifi_ResolutionScaleTests_h
