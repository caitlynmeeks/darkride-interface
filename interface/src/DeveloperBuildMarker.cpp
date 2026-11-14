//
//  DeveloperBuildMarker.cpp
//  interface/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  A build with Make's developer mode (the DARKRIDE_DEVELOPER_MAKE option: team and test builds only) carries the fixed
//  text below in its program file, so the release tools can refuse it: the package check, the publish script and the
//  update feed look for it and stop. Nothing reads it while the app runs. A build without the mode compiles this file
//  empty, so its program never contains the text.
//

#ifndef DARKRIDE_DEVELOPER_MAKE
#error "DARKRIDE_DEVELOPER_MAKE must be defined as 0 or 1 (interface/CMakeLists.txt)"
#endif

#if DARKRIDE_DEVELOPER_MAKE

// Kept by the linker although nothing refers to it: "used" (on macOS it also stops dead-stripping) and, for MSVC's
// /OPT:REF in release builds, the /include line.
extern "C" {
#if defined(_MSC_VER)
#pragma comment(linker, "/include:darkrideDeveloperMakeBuild")
extern const char darkrideDeveloperMakeBuild[];
const char darkrideDeveloperMakeBuild[] = "DARKRIDE-DEVELOPER-MAKE-BUILD: team and test use only, never a release";
#else
extern const char darkrideDeveloperMakeBuild[];
__attribute__((used)) const char darkrideDeveloperMakeBuild[] =
    "DARKRIDE-DEVELOPER-MAKE-BUILD: team and test use only, never a release";
#endif
}

#endif
