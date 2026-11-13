//
//  GroundProgress.h
//  assignment-client/src/physics
//
//  One counter for the physics server's start: every sign that the world's ground is still arriving (bytes of a
//  terrain's or a model's file received) adds to it, and the start's wait for the ground reads it, so a file that is
//  still coming in keeps the wait going however long it takes.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
// FROZEN: DARKRIDE VEHICLE PATH. DO NOT EDIT WITHOUT THE MASTER PLAN (see the note in PhysicsServer.cpp).
//

#ifndef hifi_GroundProgress_h
#define hifi_GroundProgress_h

#include <atomic>
#include <cstdint>

inline std::atomic<uint64_t>& groundProgressCounter() {
    static std::atomic<uint64_t> counter { 0 };
    return counter;
}

#endif // hifi_GroundProgress_h
