//
//  EchoCancellerTests.h
//  tests/audio/src
//
//  Created by audio on 2026-12-10.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_EchoCancellerTests_h
#define hifi_EchoCancellerTests_h

#include <QtTest/QtTest>

class EchoCancellerTests : public QObject {
    Q_OBJECT
private slots:
    void supportedFormats_data();
    void supportedFormats();
    void farEndBlocks_data();
    void farEndBlocks();
    void farEndFormatChange();
    void nearEndOnlyTenMilliseconds();
    void echoTakenOut_data();
    void echoTakenOut();
};

#endif // hifi_EchoCancellerTests_h
