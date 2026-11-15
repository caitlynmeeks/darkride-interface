//
//  AudioLogging.h
//  libraries/audio/src
//
//  Created by Seth Alves on 4/6/15.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_AudioLogging_h
#define hifi_AudioLogging_h

#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(audio)
Q_DECLARE_LOGGING_CATEGORY(audiostream)
// the jitter buffer's counts, a line every 10 s a stream (InboundAudioStream): off unless switched on, e.g.
// QT_LOGGING_RULES="hifi.audio.jitter.debug=true" (the measuring kit does); an audio mixer has a stream a speaker
Q_DECLARE_LOGGING_CATEGORY(audiojitter)

#endif // hifi_AudioLogging_h
