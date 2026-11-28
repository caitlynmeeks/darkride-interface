//
//  LossInputCutTests.h
//  tests/loss-input-cut/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_LossInputCutTests_h
#define hifi_LossInputCutTests_h

#include <QtCore/QObject>

class LossInputCutTests : public QObject {
    Q_OBJECT
private slots:
    // ONE test for the filter: it is installed once in a run (a process) and never taken off, so the rows before
    // the install (the controls) and after it read the same objects, in order
    void testTheCut();
    // the app's source: the menus are cut beside the install, before the closing dialog is sent
    void testTheInstallsPlaceBySource();
    // the app's source: an address handed over by another launch asks the cut first
    void testTheHandOffsGuardBySource();
    // the app's source: the filters installed on the application object are the known three, no other
    void testTheAppObjectsFiltersBySource();
    // the app's source: the microphone stays muted for the rest of the run, however an unmute is asked
    void testTheMicrophoneLatchBySource();
};

#endif // hifi_LossInputCutTests_h
