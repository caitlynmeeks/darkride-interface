//
//  AudioInjectorOffsetTests.h
//  tests/audio/src
//
//  A sound's start time (AudioInjectorOptions.secondOffset) becomes a start byte that is whole frames and inside the
//  sound (AudioInjector::byteOffsetFor).
//
//  Created by audio on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_AudioInjectorOffsetTests_h
#define hifi_AudioInjectorOffsetTests_h

#pragma once

#include <QtTest/QtTest>

class AudioInjectorOffsetTests : public QObject {
    Q_OBJECT
private slots:
    // the start byte for a start time (AudioInjector::byteOffsetFor)
    void startByteHonest();
    void startByteWholeFrames();
    void startBytePastTheEnd();
    void startByteNotAPositiveNumber();
};

#endif // hifi_AudioInjectorOffsetTests_h
