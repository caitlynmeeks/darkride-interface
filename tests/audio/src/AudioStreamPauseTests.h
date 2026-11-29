//
//  AudioStreamPauseTests.h
//
//  Created by audio on 2026-11-15.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_AudioStreamPauseTests_h
#define hifi_AudioStreamPauseTests_h

#include <QtTest/QtTest>

class AudioStreamPauseTests : public QObject {
    Q_OBJECT
private slots:
    void pauseLongerThanTheBufferStillPlays();
    void localPauseIsNotJitter_data();
    void localPauseIsNotJitter();
    void cleanup();
};

#endif // hifi_AudioStreamPauseTests_h
