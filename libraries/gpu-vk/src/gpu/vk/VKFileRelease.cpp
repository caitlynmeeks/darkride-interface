//
//  VKFileRelease.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-12-04.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
#include "VKFileRelease.h"

#include <gpu/Texture.h>

#include <QtCore/QDebug>
#include <QtCore/QThread>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <vector>

using namespace gpu::vk;

namespace {

std::atomic<uint64_t> _makes { 0 };
std::atomic<uint64_t> _makesUnderWay { 0 };
std::atomic<uint64_t> _releases { 0 };
std::atomic<uint64_t> _releasesAfterMakes { 0 };
std::atomic<uint64_t> _heldBack { 0 };
std::atomic<uint64_t> _forced { 0 };
std::atomic<uint64_t> _armedCount { 0 };
std::atomic<uint64_t> _starts { 0 };
std::atomic<uint64_t> _joins { 0 };
std::atomic<uint64_t> _worstUs { 0 };
std::atomic<bool> _running { false };

// The thread's own sleep. Taken by the arm, the stop and the thread; NEVER BY THE PRESENT THREAD.
std::mutex _mutex;
std::condition_variable _wake;

uint64_t nowMs() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

class FileReleaseThread : public QThread {
public:
    // THIS thread's own stop, under _mutex: set once by the stop that ends it and never put back, so an arm that
    // comes right after starts a new thread without touching it
    bool _stop { false };

protected:
    void run() override {
        FileReleaseWatch watch;
        uint32_t heldLooks = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(_mutex);
                if (_wake.wait_for(lock, std::chrono::milliseconds(fileReleaseSleepMs(heldLooks)), [this] { return _stop; })) {
                    return;
                }
            }
            // no lock of ours is held from here: the letting-go takes the gpu library's own (the list's, then each
            // file's in turn) and may wait behind a loader thread that is writing a level
            const uint64_t makes = _makes.load(std::memory_order_relaxed);
            const uint64_t now = nowMs();
            if (!watch.due(makes, now)) {
                heldLooks = 0;
                continue;
            }
            bool forced = false;
            if (_makesUnderWay.load(std::memory_order_acquire) != 0) {
                // a stored make is reading its bytes: not now (a make may still begin after this read)
                if (watch.holdBack(now)) {
                    if (heldLooks <= FILE_RELEASE_HELD_LOOKS) {
                        ++heldLooks;
                    }
                    _heldBack.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                forced = true;   // held back long enough: it goes anyway
            }
            heldLooks = 0;
            const bool afterMakes = watch.madeSince(makes) != 0;
            const auto before = std::chrono::steady_clock::now();
            gpu::Texture::KtxStorage::releaseOpenKtxFiles();
            const uint64_t us = (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - before).count();
            watch.released(makes, now);
            if (us > _worstUs.load(std::memory_order_relaxed)) {
                _worstUs.store(us, std::memory_order_relaxed);
            }
            const uint64_t releases = _releases.fetch_add(1, std::memory_order_relaxed) + 1;
            if (afterMakes) {
                _releasesAfterMakes.fetch_add(1, std::memory_order_relaxed);
            }
            const uint64_t forcedSoFar = forced ? _forced.fetch_add(1, std::memory_order_relaxed) + 1
                                                : _forced.load(std::memory_order_relaxed);
            if (afterMakes || forced) {
                qDebug().noquote() << QString("Vulkan: the texture cache's open files were let go%1 (%2 ms; %3 times so far; %4 stored makes so far; %5 forced so far)")
                    .arg(forced ? QStringLiteral(", FORCED with a make under way") : QString())
                    .arg((double)us / 1000.0, 0, 'f', 2).arg(releases).arg(makes).arg(forcedSoFar);
            }
        }
    }
};

// under _mutex: the armed backends' keys, and the one thread while any is armed
std::vector<const void*> _armed;
FileReleaseThread* _thread { nullptr };

}

void gpu::vk::armFileRelease(const void* backend) {
    std::lock_guard<std::mutex> lock(_mutex);
    for (const void* key : _armed) {
        if (key == backend) {
            return;
        }
    }
    _armed.push_back(backend);
    _armedCount.store(_armed.size(), std::memory_order_relaxed);
    if (_thread) {
        return;
    }
    _thread = new FileReleaseThread();
    _thread->setObjectName(QStringLiteral("Vulkan texture file release"));
    _thread->start(QThread::NormalPriority);
    _starts.fetch_add(1, std::memory_order_relaxed);
    _running.store(true, std::memory_order_release);
}

void gpu::vk::stopFileRelease(const void* backend) {
    FileReleaseThread* thread = nullptr;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        bool wasArmed = false;
        for (size_t at = 0; at < _armed.size(); ++at) {
            if (_armed[at] == backend) {
                _armed.erase(_armed.begin() + at);
                wasArmed = true;
                break;
            }
        }
        if (!wasArmed) {
            return;
        }
        _armedCount.store(_armed.size(), std::memory_order_relaxed);
        if (!_armed.empty()) {
            return;
        }
        thread = _thread;
        _thread = nullptr;
        if (thread) {
            thread->_stop = true;
        }
    }
    if (!thread) {
        return;
    }
    _wake.notify_all();
    thread->wait();
    delete thread;
    _joins.fetch_add(1, std::memory_order_relaxed);
    {
        // an arm may have started a new thread meanwhile: say what is true now
        std::lock_guard<std::mutex> lock(_mutex);
        _running.store(_thread != nullptr, std::memory_order_release);
    }
}

void gpu::vk::beginStoredMake() {
    _makes.fetch_add(1, std::memory_order_relaxed);
    _makesUnderWay.fetch_add(1, std::memory_order_release);
}

void gpu::vk::endStoredMake() {
    _makesUnderWay.fetch_sub(1, std::memory_order_release);
}

FileReleaseCounts gpu::vk::fileReleaseCounts() {
    FileReleaseCounts counts;
    counts.makes = _makes.load(std::memory_order_relaxed);
    counts.makesUnderWay = _makesUnderWay.load(std::memory_order_relaxed);
    counts.releases = _releases.load(std::memory_order_relaxed);
    counts.releasesAfterMakes = _releasesAfterMakes.load(std::memory_order_relaxed);
    counts.heldBack = _heldBack.load(std::memory_order_relaxed);
    counts.forced = _forced.load(std::memory_order_relaxed);
    counts.armed = _armedCount.load(std::memory_order_relaxed);
    counts.starts = _starts.load(std::memory_order_relaxed);
    counts.joins = _joins.load(std::memory_order_relaxed);
    counts.worstUs = _worstUs.load(std::memory_order_relaxed);
    counts.running = _running.load(std::memory_order_relaxed);
    return counts;
}
