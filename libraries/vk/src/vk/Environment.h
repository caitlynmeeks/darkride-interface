//
//  libraries/vk/src/vk/Environment.h
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  THE VK_ AND MVK_ VARIABLES ARE REMOVED BEFORE ANYTHING ELSE RUNS (security's rule, team/security/reviews; the plan
//  team/rendering/step1-seam/MAC-LOADER-PLAN.md). A Vulkan loader and a driver read environment variables that tell
//  them which driver file to load, which layers to put between the app and the driver, and how the driver behaves.
//  In a product build none of that is the person's shell's to decide: every variable whose name starts with VK_ or
//  MVK_ is removed from the process once, as the first statement of main(), before any thread, child process or Qt
//  object exists, so the app's helper processes inherit none of them either.
//
//  FAIL CLOSED: the Vulkan library is opened only after the clearing has run and a second walk found none left
//  (Loader.cpp reads vulkanEnvironmentCleared()). A start that skipped it gets "no Vulkan library" and OpenGL.
//
//  THE TEST SHAPE (the build option DARKRIDE_VULKAN_SDK_LOADER, team machines only, refused in every package):
//  nothing is removed, so a test leg's validation layer and one-driver choice work; the same call sets the flag.
//
//  Nothing here includes or calls Vulkan, and nothing here uses Qt.
//
#pragma once

#include <cstddef>

namespace vkutil {

// Is this a name the clearing removes: one that starts with "VK_" or "MVK_". Case-blind where the platform's
// environment is (Windows), exact elsewhere. `length` is the name's length (no '=' and nothing after it).
bool isVulkanVariableName(const char* name, size_t length, bool caseBlind);

// This library was compiled in the test shape (DARKRIDE_VULKAN_SDK_LOADER=1).
bool sdkLoaderBuild();

// The text this library's file carries for that: "DARKRIDE-BUILD-SWITCH VK_LIBRARY_SDK_LOADER=0" (product) or "=1"
// (test shape). A package or test check reads it from the file with `strings`; sdkLoaderBuild() answers from it.
const char* sdkLoaderMarker();

// The first statement of main(), on the main thread, before any other thread exists (removing a variable races
// another thread's read of the environment). Product shape: removes every VK_ / MVK_ name, walks again, and sets
// the flag only when that second walk finds none. Test shape: removes nothing and sets the flag. A second call does
// nothing.
void clearVulkanEnvironment();

// The clearing has run and left no such name (or this is the test shape and the call was made).
bool vulkanEnvironmentCleared();

// How many names the clearing removed (0 before it ran, and in the test shape). The count only: no name or value
// is kept.
int vulkanVariablesRemoved();

// How many threads the process had when the clearing was called: 1 = the main thread alone, which is what removing
// a variable safely needs. -1 before the call, and where it is not read (every platform but the Mac).
int threadsAtClearing();

// How many VK_ / MVK_ names the process holds now (a walk; for the unit test and the clearing's own second look).
// -1 when the environment could not be read.
int countVulkanVariables();

}
