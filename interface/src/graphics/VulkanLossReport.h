//
//  VulkanLossReport.h
//  interface/src/graphics
//
//  Created by scripting (Darkride) on 2026-11-25.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  THE REPORT OF A LOSS, where more than one place can report it (Windows with the Vulkan view: the display path and
//  the panels' Direct3D code). The RULES ONLY: three facts, each one atomic, and the three questions asked of them.
//  Nothing here makes a thread, a timer or a dialog, ends the app or calls Qt: the callers are in
//  graphics/GraphicsBackendChoice.cpp, and each rule is tested with plain calls (tests/vulkan-start-decision).
//
//  Any thread may call any function. Every member is a std::atomic<bool> with a constant initializer and a trivial
//  destructor: an object of this type at namespace scope is ready before any code runs and stays valid for a thread
//  that outlives the main function's return.
//
#ifndef hifi_VulkanLossReport_h
#define hifi_VulkanLossReport_h

#include <atomic>

namespace graphics {
namespace lossreport {

class Reports {
public:
    // A REPORT (any thread). True for the first report of a process and for no other: the caller that gets true
    // hands the loss on, every other caller returns. A card that is pulled can be seen by the display path and by a
    // panel, in either order: one loss, one dialog. Never true once the quit has begun, and such a report is not
    // counted either: the app is closing already and goes on closing.
    bool takeReport() {
        if (_quitBegun.load(std::memory_order_acquire)) {
            return false;
        }
        return !_reported.exchange(true, std::memory_order_acq_rel);
    }

    // THE QUIT HAS BEGUN (main thread, the shutdown's first step). Never cleared.
    void noteQuitBegun() { _quitBegun.store(true, std::memory_order_release); }

    // THE END IS UNDER WAY (main thread). Not "the main thread took the call": between taking it and this point lie
    // a waited save and, during a start, a wait for the event loop that has no end of its own. The caller says this
    // only where every path that follows cuts the view's input and shows the closing dialog, or asks the exit
    // (security's MUST on draft 2: "the end or the notice follows, bounded by a number"). Never cleared.
    void noteTheEndIsUnderWay() { _endUnderWay.store(true, std::memory_order_release); }

    // MAY THE WAIT FOR THE MAIN THREAD BEGIN? Asked by the report that got true, before it makes the waiting thread:
    // the quit may have begun between its two questions. A quit takes no more events after its loop has ended, so
    // the queued call may never be taken, and the quit is itself the main thread at work.
    bool waitMayBegin() const { return !_quitBegun.load(std::memory_order_acquire); }

    // AFTER THE WAIT: must the process be ended from the waiting thread? Only when the end is not under way AND no
    // quit has begun in the meantime. That covers a main thread that never took the loss, one that took it and stuck
    // in the save, and a start that never reached its event loop. A quit that began during the wait (the person
    // closed the window, or the loss's own exit) is left to finish by itself: its saves are running or about to.
    bool mustEndAfterTheWait() const {
        return !_endUnderWay.load(std::memory_order_acquire) && !_quitBegun.load(std::memory_order_acquire);
    }

private:
    std::atomic<bool> _reported { false };
    std::atomic<bool> _quitBegun { false };
    std::atomic<bool> _endUnderWay { false };
};

}   // namespace lossreport
}   // namespace graphics

#endif // hifi_VulkanLossReport_h
