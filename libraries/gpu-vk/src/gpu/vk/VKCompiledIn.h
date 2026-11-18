//
//  libraries/gpu-vk/src/gpu/vk/VKCompiledIn.h
//
//  Created by rendering (Darkride) on 2026-11-17.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  The one name the client uses from the Vulkan backend while it is compiled in and not selected: it makes the
//  backend a real part of the app on every platform (a static library nobody names is left out by the linker).
//  No other header comes with this one, on purpose: the file that includes it gains nothing at launch.
//
#pragma once

namespace gpu { namespace vk {

// the backend's name as its getVersion() gives it; calling this starts nothing
const char* compiledInName();

} }
