//
//  SettingSaveBeforeTeardownTests.h
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SettingSaveBeforeTeardownTests_h
#define hifi_SettingSaveBeforeTeardownTests_h

#include <QtCore/QObject>
#include <QtCore/QTemporaryDir>

// The quit's early settings save (Setting::saveBeforeQtTeardown): what is set before it is in the settings file while
// the application object still exists, and what is set after it is still written when the application object goes.
// No application object at the start: Setting::init() must run before one is made, as in main().
class SettingSaveBeforeTeardownTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void earlySaveThenTeardownSave();

private:
    QByteArray fileBytes() const;

    QTemporaryDir _folder;
    QString _fileName;
};

#endif // hifi_SettingSaveBeforeTeardownTests_h
