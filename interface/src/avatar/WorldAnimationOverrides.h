//
//  WorldAnimationOverrides.h
//  interface/src/avatar
//
//  A world's animation overrides are undone when it is left: what its scripts set with MyAvatar.overrideAnimation,
//  overrideRoleAnimation or overrideHandAnimation. Each override (the main one, each role's, each hand's) remembers who
//  set it last, a world or the visitor's own scripts, from the script engines' call notes
//  (ScriptApiPolicy::setCallNoter); when a world is left, the overrides it set last, and that still show its clip, are
//  restored. An override your own scripts set, a seat's included, is never touched.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_WorldAnimationOverrides_h
#define hifi_WorldAnimationOverrides_h

namespace WorldAnimationOverrides {

// Takes the script engines' notes from now on. Once, on the main thread, before any script runs.
void start();

// Restores the overrides the world `world` set last that still show its clip, and forgets the world. On the main
// thread, when the world is left and again once its scripts have stopped (a note can come in between).
void restoreWorld(int world);

}

#endif  // hifi_WorldAnimationOverrides_h
