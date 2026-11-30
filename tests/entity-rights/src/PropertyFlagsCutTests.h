//
//  PropertyFlagsCutTests.h
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PropertyFlagsCutTests_h
#define hifi_PropertyFlagsCutTests_h

#include <QtTest/QtTest>

class PropertyFlagsCutTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void decodeTimeOfAFullField();
    void entityDataCutInItsFlagsIsNotRead();
    void anEditCutInItsFlagsIsNotRead();
    void aWholeEditBeforeAnUnreadablePageIsRead();
    void anEditCutInItsTypeFieldIsNotRead();
    void anEditCutInItsUpdateDeltaFieldIsNotRead();
};

#endif // hifi_PropertyFlagsCutTests_h
