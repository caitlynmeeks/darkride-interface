//
//  AudioDeviceChoiceTests.h
//  tests/audio/src
//
//  Created by audio on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_AudioDeviceChoiceTests_h
#define hifi_AudioDeviceChoiceTests_h

#include <QtTest/QtTest>

class AudioDeviceChoiceTests : public QObject {
    Q_OBJECT
private slots:
    void savedOutputPresentOpensIt();
    void savedOutputMissingOpensComputerDefault();
    void noSavedOutputOpensComputerDefault();
    void defaultNameMissingOpensDefaultEntry();
    void headsetContextFallsBackToHeadsetAudio();
    void savedInputMissingNeverOpensDefaultMicrophone();
    void savedInputPresentOpensIt();
    void namesCompareWithoutSurroundingSpaces();
    void otherContextNeverMatches();
    void noDevicesOpensNothing();
    void presentSavedDeviceIsTheNamedLookup();
};

#endif // hifi_AudioDeviceChoiceTests_h
