//
//  AudioDeviceChoice.h
//  libraries/audio-client/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// Which audio device to open for a device the person saved by name, from the devices present. Kept apart from the
// audio client's device lists so the rule can be tested without real devices.

#ifndef hifi_AudioDeviceChoice_h
#define hifi_AudioDeviceChoice_h

#include <QtCore/QList>
#include <QtCore/QString>

#include "AudioQtCompat.h"
#include "HifiAudioDeviceInfo.h"

namespace hifi { namespace audio {

// One entry of a device list: the name the settings keep (HifiAudioDeviceInfo::deviceName(), "default " for a default
// entry), whether it is a default entry, and the context it belongs to.
struct NamedDevice {
    QString name;
    bool isDefault { false };
    HifiAudioDeviceInfo::DeviceType type { HifiAudioDeviceInfo::both };
};

// The index of the device called `name` for the desktop (isHmd false) or the headset's context, or -1 when it isn't
// present (or `name` is blank). Names compare without surrounding spaces; a device that belongs to the other context
// never matches.
int indexOfNamedDevice(const QList<NamedDevice>& devices, const QString& name, bool isHmd);

// The device to open for the person's saved device:
//  - present: that device;
//  - missing (or nothing saved), output: the headset's own audio in the headset's context when there is one, otherwise
//    the computer's default output (found by `defaultName`, else the default entry), so sound keeps playing, as when
//    headphones are unplugged; -1 only when there is no output at all;
//  - missing, input: -1, so the dummy input stands in and a microphone the person didn't choose never opens.
int indexForSavedDevice(QAudio::Mode mode, const QList<NamedDevice>& devices, const QString& savedName,
                        const QString& defaultName, bool isHmd);

} }

#endif // hifi_AudioDeviceChoice_h
