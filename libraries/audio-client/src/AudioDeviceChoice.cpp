//
//  AudioDeviceChoice.cpp
//  libraries/audio-client/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "AudioDeviceChoice.h"

namespace hifi { namespace audio {

int indexOfNamedDevice(const QList<NamedDevice>& devices, const QString& name, bool isHmd) {
    const QString wanted = name.trimmed();
    if (wanted.isEmpty()) {
        return -1;
    }
    for (int i = 0; i < devices.size(); ++i) {
        const NamedDevice& device = devices.at(i);
        if (device.name.trimmed() != wanted) {
            continue;
        }
        bool otherContext = isHmd ? (device.type == HifiAudioDeviceInfo::desktop) : (device.type == HifiAudioDeviceInfo::hmd);
        if (!otherContext) {
            return i;
        }
    }
    return -1;
}

static int indexOfDefaultEntry(const QList<NamedDevice>& devices, HifiAudioDeviceInfo::DeviceType type) {
    for (int i = 0; i < devices.size(); ++i) {
        if (devices.at(i).isDefault && devices.at(i).type == type) {
            return i;
        }
    }
    return -1;
}

int indexForSavedDevice(QAudio::Mode mode, const QList<NamedDevice>& devices, const QString& savedName,
                        const QString& defaultName, bool isHmd) {
    if (!savedName.trimmed().isEmpty()) {
        int saved = indexOfNamedDevice(devices, savedName, isHmd);
        if (saved >= 0 || mode == QAudio::AudioInput) {
            return saved;
        }
    } else if (mode == QAudio::AudioInput) {
        return -1;
    }

    if (isHmd) {
        int headset = indexOfDefaultEntry(devices, HifiAudioDeviceInfo::hmd);
        if (headset >= 0) {
            return headset;
        }
    }
    int computerDefault = indexOfNamedDevice(devices, defaultName, false);
    if (computerDefault >= 0) {
        return computerDefault;
    }
    return indexOfDefaultEntry(devices, HifiAudioDeviceInfo::desktop);
}

} }
