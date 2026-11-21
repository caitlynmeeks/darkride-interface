//
//  VKLive.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-17.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  What the backend needs to live through a client's session and not one saved frame. Not live (a tool that draws
//  one frame and waits for it), everything here does what a plain backend does: destroy at once, wait for set-up.
//
//  Live, set once when the client's backend is given its device:
//   - a device object (a buffer, an image, its views) that dies is not destroyed at once but when the trash is next
//     emptied, which the display path does only once the frame handed over last has finished: the frame being
//     recorded, or still on the GPU, may name it;
//   - a gpu::Buffer is read from its render copy and copied again when its pages are marked changed or its size changed;
//   - a stored texture that had no whole mip yet is asked for again (once a frame at most), and one made from a
//     smaller mip is made again once a larger mip has arrived, within a frame's allowance.
//
#pragma once

#include <cstdint>
#include <functional>

#include <vk/Context.h>

namespace gpu { namespace vk {

void setLive(bool live);
bool isLive();

// Runs destroy at once when not live; live, at the next emptyTrash. ANY THREAD (a gpu object dies on the thread
// that lets go of it last): the list is under a lock, and emptyTrash takes the list out under that lock before it
// runs anything.
void destroyLater(std::function<void()> destroy);
// The present thread. finishedFrame: the number (frameNumber()) of the last frame whose commands are KNOWN finished
// (the caller waited for them). Each entry carries the frame it died in and is destroyed only when that frame is
// finished: an object that died in a later frame may be named by commands still running, and stays for the next time.
// THE RULE THE TRASH RESTS ON (security, 11-19): it is emptied at ONE place (the display path, with none of this
// device's frames unfinished), and one device is live in the process (the list is the process's). A second emptying
// site or a second live device breaks it.
void emptyTrash(uint64_t finishedFrame);
uint64_t trashEmptied();   // objects destroyed through the trash so far
// times the trash was emptied so far, empty or not: each is a point with no frame of this device unfinished
uint64_t trashRuns();
// the last emptying: how many objects it destroyed and how long it took (0, 0 when it found the trash empty)
struct TrashRun { uint32_t objects { 0 }; uint64_t ns { 0 }; };
TrashRun lastTrashRun();

// frames begun so far (the backend's beginFrame calls noteFrameBegun)
uint64_t frameNumber();
void noteFrameBegun();

// Every set-up command buffer that is submitted and WAITED for (vkutil::Context::endOnce: submit, then wait for the
// queue). In the client that wait would be on the present thread, inside a frame: after start-up the count must
// read 0. Counted since the last take, by what asked for it; the time is endOnce's own.
enum class WaitedFor : uint32_t { StoredTexture, ClearedTexture, StandIn, NUM };
struct WaitedSubmits {
    uint32_t count { 0 };
    uint32_t byKind[(uint32_t)WaitedFor::NUM] {};
    uint32_t framesWithOne { 0 };   // frames that held at least one
    uint32_t maxInAFrame { 0 };
    uint64_t nsSum { 0 };
    uint64_t nsMax { 0 };
    uint64_t frameNsMax { 0 };      // the largest sum of waits inside one frame
};
bool endOnceCounted(const vkutil::Context& context, VkCommandBuffer commands, WaitedFor kind);
WaitedSubmits takeWaitedSubmits();   // the counts so far, and a reset

// Set-up work with nothing waited. In a client's frame the display path gives a second command buffer that it hands
// over BEFORE the frame's own, in the same submit: a texture's first upload and a stand-in's clear are recorded
// there, the frame's draws find them done, and the present thread waits for nothing. With no such buffer (a tool;
// work met outside a frame) the work goes through a command buffer of its own that is submitted and waited for,
// counted above. What recorded work reads (a staging buffer) must live until the frame is done: destroyLater.
struct SetupWork {
    VkCommandBuffer commands { VK_NULL_HANDLE };
    bool waited { true };   // a command buffer of its own: endSetup submits it and waits
};
void setSetupCommands(VkCommandBuffer commands);   // the present thread, round the recording of a frame; null after it
SetupWork beginSetup(const vkutil::Context& context);
bool endSetup(const vkutil::Context& context, const SetupWork& work, WaitedFor kind);
uint32_t takeSetupRecorded();   // pieces of set-up work recorded into a frame's set-up buffer since the last take

// since the last take: the trash's largest emptying (objects, ns)
struct LiveCounts {
    uint32_t trashObjectsMax { 0 };
    uint64_t trashNsMax { 0 };
};
LiveCounts takeLiveCounts();

// Stored textures made again from a larger mip: a frame's allowance, in count AND in bytes (performance, 11-21: four
// large textures made again in one frame would be a large upload inside a ride). takeRemakeAllowance is true while
// this frame has made fewer than REMAKES_A_FRAME again and its recorded bytes have not passed REMAKE_BYTES_A_FRAME;
// noteRemade adds one's bytes. The rest wait for a later frame. The present thread only.
// The byte figure is the size of the OpenGL backend's texture transfer buffer (GLVariableAllocationSupport::
// MAX_TRANSFER_SIZE, 1024 x 1024 texels of 4 bytes): a starting point, to be settled by an arrival leg.
static const uint32_t REMAKES_A_FRAME = 4;
static const uint64_t REMAKE_BYTES_A_FRAME = 4ull * 1024 * 1024;
bool takeRemakeAllowance();
void noteRemade(uint64_t bytes);
// since the last take: textures made again, their bytes, and the most bytes in one frame
struct RemakeCounts { uint32_t count { 0 }; uint64_t bytes { 0 }; uint64_t frameBytesMax { 0 }; };
RemakeCounts takeRemakeCounts();

} }
