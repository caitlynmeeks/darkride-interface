//
//  TraceWriteTests.h
//  tests/shared/src
//
//  Created by servers on 2026-12-01.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_TraceWriteTests_h
#define hifi_TraceWriteTests_h

#include <QtCore/QObject>

class TraceWriteTests : public QObject {
    Q_OBJECT
private slots:
    void aTraceWithoutAddressesIsWrittenAsBefore();
    void theFileAndTheBytesAreTheSame();
    void addressesLoseTheirPrivateParts();
};

#endif // hifi_TraceWriteTests_h
