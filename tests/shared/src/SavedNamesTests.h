//
//  SavedNamesTests.h
//  tests/shared/src
//
//  Created by scripting on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_SavedNamesTests_h
#define hifi_SavedNamesTests_h

#include <QtTest/QtTest>

class SavedNamesTests : public QObject {
    Q_OBJECT
private slots:
    void noRecordLoadsEveryName();
    void aRecordLoadsItsNamesAndNoOther();
    void namesAreComparedExactly();
    void theStoredFormReadsBack();
    void theStoredFormSurvivesASettingsFile();
    void malformed_data();
    void malformed();
    void theBounds();
    void whatIsLeftOutOfTheStoredForm();
};

#endif // hifi_SavedNamesTests_h
