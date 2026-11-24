//
//  BackendChoice.cpp
//  libraries/gpu/src/gpu
//
//  Created by rendering (Darkride) on 2026-11-20.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See BackendChoice.h.
//
#include "BackendChoice.h"

std::atomic<uint32_t>& gpu::ownTextProgramsDrawnPlain() {
    static std::atomic<uint32_t> count { 0 };
    return count;
}

gpu::BackendChoice& gpu::backendChoice() {
    static BackendChoice choice;   // made at the first call (start-up, main thread), never at library load
    return choice;
}
