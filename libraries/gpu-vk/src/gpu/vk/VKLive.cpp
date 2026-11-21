//
//  VKLive.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  See VKLive.h. Reads no environment variable and writes no log line: the counters are read by the backend's
//  diagnostic line.
//
#include "VKLive.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <mutex>
#include <vector>

using namespace gpu;
using namespace gpu::vk;

static std::atomic<bool> liveClient { false };
// the lost flag (VKLive.h), alone on its cache line: the counters below are written every frame
struct alignas(64) LostFlag {
    std::atomic<bool> lost { false };
};
static LostFlag lostFlag;
static std::mutex trashMutex;                         // covers 'trash' alone
struct TrashEntry {
    uint64_t frame;   // frameNumber() when the object died: a frame up to this one may name it
    std::function<void()> destroy;
};
static std::vector<TrashEntry> trash;
static std::atomic<uint64_t> trashDone { 0 };
static std::atomic<uint64_t> trashRunCount { 0 };
static TrashRun trashLastRun;                          // written and read on the present thread (emptyTrash, lastTrashRun)
static std::atomic<uint64_t> framesBegun { 0 };
static std::atomic<uint64_t> framesFinished { 0 };   // noteFrameFinished: only ever rises
static std::mutex liveCountsMutex;
static LiveCounts liveCounts;
// the present thread only (noteFrameBegun, takeRemakeAllowance, noteRemade, takeRemakeCounts)
static uint32_t remakesThisFrame { 0 };
static uint64_t remakeBytesThisFrame { 0 };
static RemakeCounts remakeCounts;

void gpu::vk::setLive(bool live) {
    liveClient = live;
}

bool gpu::vk::isLive() {
    return liveClient.load(std::memory_order_relaxed);
}

bool gpu::vk::noteDeviceLost() {
    bool expected = false;
    return lostFlag.lost.compare_exchange_strong(expected, true, std::memory_order_relaxed);
}

bool gpu::vk::deviceIsLost() {
    return lostFlag.lost.load(std::memory_order_relaxed);
}

void gpu::vk::destroyLater(std::function<void()> destroy) {
    if (!isLive()) {
        destroy();
        return;
    }
    std::lock_guard<std::mutex> lock(trashMutex);
    trash.push_back({ frameNumber(), std::move(destroy) });
}

void gpu::vk::noteFrameFinished(uint64_t frame) {
    // the present thread is the one writer; the loop only keeps the number from ever falling
    uint64_t seen = framesFinished.load(std::memory_order_relaxed);
    while (frame > seen && !framesFinished.compare_exchange_weak(seen, frame, std::memory_order_release, std::memory_order_relaxed)) {
    }
}

uint64_t gpu::vk::lastFinishedFrame() {
    return framesFinished.load(std::memory_order_acquire);
}

// The one body of both emptyings: entries at or under `upTo` AND at or under the last finished frame go. The
// second test is what makes a wrong argument harmless: no caller can free an entry of an unfinished frame.
static void destroyUpTo(uint64_t upTo) {
    if (deviceIsLost()) {
        return;   // the device was seen lost: nothing more is asked of it, not even a destroy (VKLive.h)
    }
    const uint64_t finishedFrame = std::min(upTo, lastFinishedFrame());
    // The entries of frames up to finishedFrame are taken out under the lock, the later ones stay (in their order,
    // moved down in place); what dies while these run goes into the list, for the next time. A round that finds
    // nothing ready allocates nothing and runs nothing (this is called every round of the present loop).
    std::vector<TrashEntry> dead;
    {
        std::lock_guard<std::mutex> lock(trashMutex);
        size_t kept = 0;
        for (size_t index = 0; index < trash.size(); ++index) {
            if (trash[index].frame <= finishedFrame) {
                dead.push_back(std::move(trash[index]));
            } else {
                if (kept != index) {
                    trash[kept] = std::move(trash[index]);
                }
                ++kept;
            }
        }
        trash.erase(trash.begin() + (std::ptrdiff_t)kept, trash.end());
    }
    if (dead.empty()) {
        ++trashRunCount;
        trashLastRun = TrashRun();
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    for (auto& entry : dead) {
        entry.destroy();
    }
    trashDone += dead.size();
    ++trashRunCount;   // after the destroying: a reader that sees the new number sees a finished run
    const uint64_t took = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
    trashLastRun.objects = (uint32_t)dead.size();
    trashLastRun.ns = took;
    std::lock_guard<std::mutex> lock(liveCountsMutex);
    liveCounts.trashObjectsMax = std::max(liveCounts.trashObjectsMax, (uint32_t)dead.size());
    liveCounts.trashNsMax = std::max(liveCounts.trashNsMax, took);
}

void gpu::vk::recycleFinished() {
    destroyUpTo(lastFinishedFrame());
}

void gpu::vk::emptyTrash(uint64_t finishedFrame) {
    destroyUpTo(finishedFrame);
}

LiveCounts gpu::vk::takeLiveCounts() {
    std::lock_guard<std::mutex> lock(liveCountsMutex);
    const LiveCounts counts = liveCounts;
    liveCounts = LiveCounts();
    return counts;
}

uint64_t gpu::vk::trashEmptied() {
    return trashDone.load();
}

uint64_t gpu::vk::trashRuns() {
    return trashRunCount.load();
}

TrashRun gpu::vk::lastTrashRun() {
    return trashLastRun;
}

uint64_t gpu::vk::frameNumber() {
    return framesBegun.load(std::memory_order_relaxed);
}

void gpu::vk::noteFrameBegun() {
    ++framesBegun;
    remakesThisFrame = 0;
    remakeBytesThisFrame = 0;
}

bool gpu::vk::takeRemakeAllowance() {
    if (remakesThisFrame >= REMAKES_A_FRAME || remakeBytesThisFrame >= REMAKE_BYTES_A_FRAME) {
        return false;
    }
    ++remakesThisFrame;
    return true;
}

void gpu::vk::noteRemade(uint64_t bytes) {
    remakeBytesThisFrame += bytes;
    ++remakeCounts.count;
    remakeCounts.bytes += bytes;
    remakeCounts.frameBytesMax = std::max(remakeCounts.frameBytesMax, remakeBytesThisFrame);
}

RemakeCounts gpu::vk::takeRemakeCounts() {
    const RemakeCounts counts = remakeCounts;
    remakeCounts = RemakeCounts();
    return counts;
}

static std::mutex waitedMutex;
static WaitedSubmits waited;
static uint64_t waitedFrame { ~0ULL };
static uint32_t waitedInFrame { 0 };
static uint64_t waitedFrameNs { 0 };

bool gpu::vk::endOnceCounted(const vkutil::Context& context, VkCommandBuffer commands, WaitedFor kind) {
    const auto start = std::chrono::steady_clock::now();
    const bool ok = context.endOnce(commands);
    const uint64_t took = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
    if (context.dry) {
        return ok;   // recorded only: nothing was handed over or waited for
    }
    std::lock_guard<std::mutex> lock(waitedMutex);
    const uint64_t frame = frameNumber();
    if (frame != waitedFrame) {
        waitedFrame = frame;
        waitedInFrame = 0;
        waitedFrameNs = 0;
        ++waited.framesWithOne;
    }
    ++waitedInFrame;
    waitedFrameNs += took;
    ++waited.count;
    ++waited.byKind[(uint32_t)kind];
    waited.maxInAFrame = std::max(waited.maxInAFrame, waitedInFrame);
    waited.nsSum += took;
    waited.nsMax = std::max(waited.nsMax, took);
    waited.frameNsMax = std::max(waited.frameNsMax, waitedFrameNs);
    return ok;
}

static VkCommandBuffer frameSetupCommands { VK_NULL_HANDLE };   // the present thread only
static std::atomic<uint32_t> setupRecorded { 0 };

void gpu::vk::setSetupCommands(VkCommandBuffer commands) {
    frameSetupCommands = commands;
}

SetupWork gpu::vk::beginSetup(const vkutil::Context& context) {
    SetupWork work;
    if (frameSetupCommands != VK_NULL_HANDLE && !context.dry) {
        work.commands = frameSetupCommands;
        work.waited = false;
    } else {
        work.commands = context.beginOnce();
    }
    return work;
}

bool gpu::vk::endSetup(const vkutil::Context& context, const SetupWork& work, WaitedFor kind) {
    if (work.waited) {
        return endOnceCounted(context, work.commands, kind);
    }
    ++setupRecorded;
    return true;
}

uint32_t gpu::vk::takeSetupRecorded() {
    return setupRecorded.exchange(0);
}

WaitedSubmits gpu::vk::takeWaitedSubmits() {
    std::lock_guard<std::mutex> lock(waitedMutex);
    const WaitedSubmits counts = waited;
    waited = WaitedSubmits();
    waitedFrame = ~0ULL;   // a frame that goes on past the reset counts again as a frame with one
    return counts;
}
