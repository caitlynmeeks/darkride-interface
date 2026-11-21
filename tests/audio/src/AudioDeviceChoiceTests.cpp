//
//  AudioDeviceChoiceTests.cpp
//  tests/audio/src
//
//  Created by audio on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// Which device the app opens for a saved device (#246): the saved output from the first sound, the computer's default
// output when it is missing, and never a microphone the person didn't choose.

#include "AudioDeviceChoiceTests.h"

#include <AudioDeviceChoice.h>

QTEST_MAIN(AudioDeviceChoiceTests)

using hifi::audio::NamedDevice;
using hifi::audio::indexForSavedDevice;
using hifi::audio::indexOfNamedDevice;

namespace {

// "default ", read when called: a file-level copy could be made before HifiAudioDeviceInfo's own string exists
QString defaultEntry() {
    return HifiAudioDeviceInfo::DEFAULT_DEVICE_NAME;
}

// a desktop list as the audio client builds it (getAvailableDevices): the default entry first, then every device
QList<NamedDevice> desktopOutputs() {
    return {
        { defaultEntry(), true, HifiAudioDeviceInfo::desktop },
        { "Mac Studio Speakers", false, HifiAudioDeviceInfo::both },
        { "LG ULTRAGEAR", false, HifiAudioDeviceInfo::both },
        { "AirPods Pro", false, HifiAudioDeviceInfo::both },
    };
}

// the same with a headset plugged in: its own entry goes first
QList<NamedDevice> withHeadset(QList<NamedDevice> devices, const QString& headsetDevice) {
    devices.push_front({ defaultEntry(), true, HifiAudioDeviceInfo::hmd });
    devices.push_back({ headsetDevice, false, HifiAudioDeviceInfo::both });
    return devices;
}

QList<NamedDevice> desktopInputs() {
    return {
        { defaultEntry(), true, HifiAudioDeviceInfo::desktop },
        { "Mac Studio Microphone", false, HifiAudioDeviceInfo::both },
        { "AirPods Pro", false, HifiAudioDeviceInfo::both },
    };
}

}

void AudioDeviceChoiceTests::savedOutputPresentOpensIt() {
    auto devices = desktopOutputs();
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, devices, "LG ULTRAGEAR", "Mac Studio Speakers", false), 2);
}

void AudioDeviceChoiceTests::savedOutputMissingOpensComputerDefault() {
    auto devices = desktopOutputs();
    // the computer's default output by its own name, as start-up opened it before
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, devices, "Bose QC45", "Mac Studio Speakers", false), 1);
}

void AudioDeviceChoiceTests::noSavedOutputOpensComputerDefault() {
    auto devices = desktopOutputs();
    // nothing saved: the settings hold "default ", the default entry
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, devices, defaultEntry(), "Mac Studio Speakers", false), 0);
    // no name at all (a client that never set one): the computer's default output
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, devices, QString(), "Mac Studio Speakers", false), 1);
}

void AudioDeviceChoiceTests::defaultNameMissingOpensDefaultEntry() {
    auto devices = desktopOutputs();
    // the system's default name not in the list (it happens on Windows): the default entry, never silence
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, devices, "Bose QC45", "Speakers (Realtek)", false), 0);
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, devices, "Bose QC45", QString(), false), 0);
}

void AudioDeviceChoiceTests::headsetContextFallsBackToHeadsetAudio() {
    auto devices = withHeadset(desktopOutputs(), "Headphones (Oculus Virtual Audio Device)");
    // the headset's saved output missing: the headset's own audio, not the computer's speakers
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, devices, "Bose QC45", "Mac Studio Speakers", true), 0);
    // a saved headset output that is present wins
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, devices, "AirPods Pro", "Mac Studio Speakers", true), 4);
    // no headset entry at all: the computer's default output
    auto noHeadset = desktopOutputs();
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, noHeadset, "Bose QC45", "Mac Studio Speakers", true), 1);
}

void AudioDeviceChoiceTests::savedInputMissingNeverOpensDefaultMicrophone() {
    // security's row (11-21): a saved input name that is not present never opens the default microphone
    auto devices = desktopInputs();
    QCOMPARE(indexForSavedDevice(QAudio::AudioInput, devices, "Shure MV7", "Mac Studio Microphone", false), -1);
    QCOMPARE(indexForSavedDevice(QAudio::AudioInput, devices, "Shure MV7", "Mac Studio Microphone", true), -1);
    QCOMPARE(indexForSavedDevice(QAudio::AudioInput, devices, QString(), "Mac Studio Microphone", false), -1);
    auto headset = withHeadset(devices, "Microphone (Oculus Virtual Audio Device)");
    QCOMPARE(indexForSavedDevice(QAudio::AudioInput, headset, "Shure MV7", "Mac Studio Microphone", true), -1);
}

void AudioDeviceChoiceTests::savedInputPresentOpensIt() {
    auto devices = desktopInputs();
    QCOMPARE(indexForSavedDevice(QAudio::AudioInput, devices, "AirPods Pro", "Mac Studio Microphone", false), 2);
    // "default " saved (the person chose the computer's default microphone) still opens it
    QCOMPARE(indexForSavedDevice(QAudio::AudioInput, devices, defaultEntry(), "Mac Studio Microphone", false), 0);
}

void AudioDeviceChoiceTests::namesCompareWithoutSurroundingSpaces() {
    auto devices = desktopOutputs();
    QCOMPARE(indexOfNamedDevice(devices, "  LG ULTRAGEAR ", false), 2);
    QCOMPARE(indexOfNamedDevice(devices, "default", false), 0);
    QCOMPARE(indexOfNamedDevice(devices, "   ", false), -1);
    QCOMPARE(indexOfNamedDevice(devices, "lg ultragear", false), -1);  // case still counts
}

void AudioDeviceChoiceTests::otherContextNeverMatches() {
    auto devices = withHeadset(desktopOutputs(), "Headphones (Oculus Virtual Audio Device)");
    // "default " on the desktop skips the headset's entry (first in the list) for the computer's
    QCOMPARE(indexOfNamedDevice(devices, defaultEntry(), false), 1);
    QCOMPARE(indexOfNamedDevice(devices, defaultEntry(), true), 0);
    // a device marked desktop-only never matches in the headset's context
    QList<NamedDevice> desktopOnly { { "Desk Speakers", false, HifiAudioDeviceInfo::desktop } };
    QCOMPARE(indexOfNamedDevice(desktopOnly, "Desk Speakers", true), -1);
    QCOMPARE(indexOfNamedDevice(desktopOnly, "Desk Speakers", false), 0);
}

void AudioDeviceChoiceTests::noDevicesOpensNothing() {
    QList<NamedDevice> none;
    QCOMPARE(indexForSavedDevice(QAudio::AudioOutput, none, "LG ULTRAGEAR", "Mac Studio Speakers", false), -1);
    QCOMPARE(indexForSavedDevice(QAudio::AudioInput, none, "AirPods Pro", "Mac Studio Microphone", false), -1);
}

void AudioDeviceChoiceTests::presentSavedDeviceIsTheNamedLookup() {
    // the audio client looks the saved device up first and asks the system's default name only when it is missing
    // (AudioClient.cpp, savedAudioDeviceForMode): that holds only while a present saved device's answer is the plain
    // lookup's, in every mode and context
    QList<QList<NamedDevice>> lists { desktopOutputs(), withHeadset(desktopOutputs(), "Headphones (Oculus Virtual Audio Device)"),
                                      desktopInputs(), withHeadset(desktopInputs(), "Microphone (Oculus Virtual Audio Device)") };
    for (const auto& devices : lists) {
        for (const NamedDevice& device : devices) {
            for (QAudio::Mode mode : { QAudio::AudioOutput, QAudio::AudioInput }) {
                for (bool isHmd : { false, true }) {
                    int named = indexOfNamedDevice(devices, device.name, isHmd);
                    if (named >= 0) {
                        QCOMPARE(indexForSavedDevice(mode, devices, device.name, "Mac Studio Speakers", isHmd), named);
                    }
                }
            }
        }
    }
}
