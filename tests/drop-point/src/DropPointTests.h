//
//  DropPointTests.h
//  tests/drop-point/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_DropPointTests_h
#define hifi_DropPointTests_h

#include <QtCore/QObject>

class QMainWindow;
class QWidget;

class DropPointTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void testScaleTookEffect();
    void testViewPointsComeBack();
    void testWindowPointIsNotTheViewPoint();
    void testOutsideTheView();
    void testHiddenView();

private:
    QMainWindow* _window { nullptr };
    QWidget* _view { nullptr };
};

#endif // hifi_DropPointTests_h
