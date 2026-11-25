//
//  QtCardVariable.cpp
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-25.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//

#include "QtCardVariable.h"

#include <QtCore/QByteArray>
#include <QtCore/QtGlobal>

namespace {
struct Saved {
    bool pinned { false };
    bool launchHadIt { false };
    QByteArray launchText;
};
Saved& saved() {
    static Saved state;
    return state;
}
}

const char* const graphics::qtcard::VARIABLE = "QT_D3D_ADAPTER_INDEX";

bool graphics::qtcard::pin(int place) {
    if (place < 0) {
        return false;
    }
    Saved& state = saved();
    if (!state.pinned) {
        state.launchHadIt = qEnvironmentVariableIsSet(VARIABLE);
        state.launchText = state.launchHadIt ? qgetenv(VARIABLE) : QByteArray();
        state.pinned = true;
    }
    qputenv(VARIABLE, QByteArray::number(place));
    return true;
}

void graphics::qtcard::putBack() {
    Saved& state = saved();
    if (!state.pinned) {
        return;
    }
    if (state.launchHadIt) {
        qputenv(VARIABLE, state.launchText);
    } else {
        qunsetenv(VARIABLE);
    }
    state = Saved();
}

bool graphics::qtcard::pinned() {
    return saved().pinned;
}
