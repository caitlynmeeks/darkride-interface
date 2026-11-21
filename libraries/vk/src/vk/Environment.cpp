//
//  libraries/vk/src/vk/Environment.cpp
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  See Environment.h.
//
#include "Environment.h"

#ifndef DARKRIDE_VULKAN_SDK_LOADER
#error "DARKRIDE_VULKAN_SDK_LOADER is defined as 0 or 1 by libraries/vk/CMakeLists.txt"
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdlib>
#include <cwchar>
#else
#include <cstdlib>
#include <cstring>
#if defined(__APPLE__)
#include <crt_externs.h>   // a shared library has no `environ` on the Mac: _NSGetEnviron()
#include <mach/mach.h>
#else
extern char** environ;
#endif
#endif

#include <atomic>
#include <string>
#include <vector>

// The shape this LIBRARY was compiled in, written into the library's own file in BOTH states, so a check that holds
// only the library (a shared libtivoli-vk on the Mac and Linux) reads a positive "=0" and refuses "=1" or neither.
// The app's program file carries its own "VULKAN_SDK_LOADER" line (GraphicsBackendChoice.cpp); this one has another
// name on purpose: where the library is linked into the program (Windows) both lines stand in one file, and each
// still says which code it speaks for. sdkLoaderBuild() answers from this text.
extern "C" {
#if defined(_MSC_VER)
#pragma comment(linker, "/include:darkrideBuildSwitchVkLibrarySdkLoader")
extern const char darkrideBuildSwitchVkLibrarySdkLoader[];
#if DARKRIDE_VULKAN_SDK_LOADER
const char darkrideBuildSwitchVkLibrarySdkLoader[] = "DARKRIDE-BUILD-SWITCH VK_LIBRARY_SDK_LOADER=1";
#else
const char darkrideBuildSwitchVkLibrarySdkLoader[] = "DARKRIDE-BUILD-SWITCH VK_LIBRARY_SDK_LOADER=0";
#endif
#else
extern const char darkrideBuildSwitchVkLibrarySdkLoader[];
#if DARKRIDE_VULKAN_SDK_LOADER
__attribute__((used)) const char darkrideBuildSwitchVkLibrarySdkLoader[] = "DARKRIDE-BUILD-SWITCH VK_LIBRARY_SDK_LOADER=1";
#else
__attribute__((used)) const char darkrideBuildSwitchVkLibrarySdkLoader[] = "DARKRIDE-BUILD-SWITCH VK_LIBRARY_SDK_LOADER=0";
#endif
#endif
}

namespace vkutil {

namespace {

std::atomic<bool> cleared { false };
std::atomic<bool> called { false };
std::atomic<int> removedCount { 0 };
std::atomic<int> threadsThen { -1 };

// How many threads the process has now; -1 where it is not read. The Mac only: Windows' way (a toolhelp snapshot)
// walks every thread of the whole system, milliseconds at every start, so it is shown there once by a test instead.
int threadsNow() {
#if defined(__APPLE__)
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t count = 0;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) {
        return -1;
    }
    for (mach_msg_type_number_t i = 0; i < count; ++i) {
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(mach_task_self(), (vm_address_t)threads, count * sizeof(thread_act_t));
    return (int)count;
#else
    return -1;
#endif
}

// ASCII only: the two prefixes are ASCII, and a letter outside ASCII never equals one of theirs
template <typename Char>
bool startsWith(const Char* name, size_t length, const char* prefix, bool caseBlind) {
    size_t i = 0;
    for (; prefix[i] != '\0'; ++i) {
        if (i >= length) {
            return false;
        }
        Char c = name[i];
        if (caseBlind && c >= Char('a') && c <= Char('z')) {
            c = Char(c - Char('a') + Char('A'));
        }
        if (c != Char(prefix[i])) {
            return false;
        }
    }
    return true;
}

template <typename Char>
bool isName(const Char* name, size_t length, bool caseBlind) {
    return startsWith(name, length, "VK_", caseBlind) || startsWith(name, length, "MVK_", caseBlind);
}

#if defined(_WIN32)
using Name = std::wstring;

// The Win32 environment block, which is what the Vulkan loader reads. An entry is "name=value"; the entries
// Windows keeps for its drives begin with '=' and their name is found from the second character on.
bool collect(std::vector<Name>& names) {
    names.clear();
    const LPWCH block = GetEnvironmentStringsW();
    if (!block) {
        return false;
    }
    for (const wchar_t* entry = block; *entry != L'\0'; entry += wcslen(entry) + 1) {
        const wchar_t* const equals = wcschr(entry + 1, L'=');
        const size_t length = equals ? (size_t)(equals - entry) : wcslen(entry);
        if (isName(entry, length, true)) {
            names.emplace_back(entry, length);
        }
    }
    FreeEnvironmentStringsW(block);
    return true;
}

// from BOTH copies: the Win32 block (the loader's GetEnvironmentVariable) and the C runtime's own (getenv, Qt)
[[maybe_unused]] void removeOne(const Name& name) {
    SetEnvironmentVariableW(name.c_str(), nullptr);
    _wputenv_s(name.c_str(), L"");
}
#else
using Name = std::string;

char** environment() {
#if defined(__APPLE__)
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

bool collect(std::vector<Name>& names) {
    names.clear();
    char** const entries = environment();
    for (char** entry = entries; entries && *entry; ++entry) {
        const char* const equals = strchr(*entry, '=');
        const size_t length = equals ? (size_t)(equals - *entry) : strlen(*entry);
        if (isName(*entry, length, false)) {
            names.emplace_back(*entry, length);
        }
    }
    return true;
}

[[maybe_unused]] void removeOne(const Name& name) {
    unsetenv(name.c_str());
}
#endif

}   // namespace

bool isVulkanVariableName(const char* name, size_t length, bool caseBlind) {
    return name != nullptr && isName(name, length, caseBlind);
}

bool sdkLoaderBuild() {
    // read from the marker itself, so the answer and the text in the file cannot differ
    return sdkLoaderMarker()[sizeof(darkrideBuildSwitchVkLibrarySdkLoader) - 2] == '1';
}

const char* sdkLoaderMarker() {
    return darkrideBuildSwitchVkLibrarySdkLoader;
}

int countVulkanVariables() {
    std::vector<Name> names;
    return collect(names) ? (int)names.size() : -1;
}

void clearVulkanEnvironment() {
    if (called.exchange(true)) {
        return;
    }
    threadsThen.store(threadsNow());   // the call's promise is "no other thread yet": said in the start's line
#if DARKRIDE_VULKAN_SDK_LOADER
    cleared.store(true);   // the test shape: every name stays, for the SDK's loader and its layers
#else
    // Collect, then remove (never while walking the block that is being changed). A name the block holds twice
    // may need a second pass on some systems, so: until a walk finds none, a few passes at most. Whatever is still
    // there after that (an entry with no '=', a block that cannot be read) leaves the flag unset: no Vulkan.
    static const int PASSES = 4;
    int removed = 0;
    std::vector<Name> names;
    bool readable = collect(names);
    for (int pass = 0; readable && !names.empty() && pass < PASSES; ++pass) {
        for (const Name& name : names) {
            removeOne(name);
        }
        removed += (int)names.size();
        readable = collect(names);
    }
    removedCount.store(removed);
    cleared.store(readable && names.empty());
#endif
}

bool vulkanEnvironmentCleared() {
    return cleared.load();
}

int vulkanVariablesRemoved() {
    return removedCount.load();
}

int threadsAtClearing() {
    return threadsThen.load();
}

}
