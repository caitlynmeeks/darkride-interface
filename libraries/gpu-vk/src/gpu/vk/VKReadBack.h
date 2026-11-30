//
//  VKReadBack.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-30.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  Reading a framebuffer's colour picture back to memory (VKBackend::readFramebuffer): the rules that need no device,
//  kept apart so that they can be tested without one (tests/gpu-vk ReadBackTests).
//
//  THE RULE (security, 2026-11-30): a read-back writes EVERY byte of the region it was asked for, or it reports
//  failure and the caller has no picture. Nothing here or in VKBackend::readFramebuffer hands back a picture that is
//  partly written, and no refusal leaves the destination half filled: every test below comes before the first byte
//  is written, and the one step after it (the rows' copy) cannot stop half way.
//
//  As OpenGL's (GLBackend::downloadFramebuffer): the region is x, y, width, height in the framebuffer's own texels,
//  rows in the image's own order (this backend's images keep OpenGL's row order, so nothing is flipped here; callers
//  mirror as they do on OpenGL); the destination is a QImage of Format_ARGB32, at least as large as the region,
//  whose memory is blue, green, red, alpha a texel.
//
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <vk/Context.h>

namespace gpu { namespace vk {

// Why a read-back is refused before anything is asked of the device: a fixed string of this file (never a world's
// or a driver's text), or null when the sizes are fine. The source's size is the framebuffer's.
inline const char* readBackSizeProblem(int sourceWidth, int sourceHeight, int x, int y, int width, int height,
                                       int destinationWidth, int destinationHeight, bool destinationIsArgb32) {
    if (width <= 0 || height <= 0) {
        return "the region is empty";
    }
    if (x < 0 || y < 0) {
        return "the region starts outside the framebuffer";
    }
    // (64-bit sums: a region near INT_MAX must not wrap into a pass)
    if ((int64_t)x + width > sourceWidth || (int64_t)y + height > sourceHeight) {
        return "the framebuffer is too small for the region";
    }
    if (destinationWidth < width || destinationHeight < height) {
        return "the destination picture is too small for the region";
    }
    if (!destinationIsArgb32) {
        return "the destination picture is not ARGB32";
    }
    return nullptr;
}

// Which image formats are read back, and whether red and blue change places on the way to ARGB32's memory order
// (blue, green, red, alpha). Four bytes a texel, eight bits a channel, nothing else: a float or packed target is
// refused, never guessed at.
inline bool readBackFormat(VkFormat format, bool& swapRedBlue) {
    switch (format) {
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB:
            swapRedBlue = true;
            return true;
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_SRGB:
            swapRedBlue = false;
            return true;
        default:
            return false;
    }
}

static const size_t READ_BACK_TEXEL_BYTES = 4;

// the bytes the device's copy writes for a region: tightly packed rows (the copy is recorded with no row length)
inline uint64_t readBackBytes(int width, int height) {
    return (width > 0 && height > 0) ? (uint64_t)width * (uint64_t)height * READ_BACK_TEXEL_BYTES : 0;
}

// The rows' copy: 'from' holds height rows of width texels, tightly packed, as the device wrote them; row r goes to
// the first width texels of the destination's row r (destination + r * destinationStride). Every byte of the region
// is written; texels of a wider destination past the region are left as they were. No test inside: the caller has
// passed readBackSizeProblem and holds readBackBytes(width, height) bytes at 'from'.
inline void readBackRows(const uint8_t* from, int width, int height, bool swapRedBlue, uint8_t* destination, size_t destinationStride) {
    for (int row = 0; row < height; ++row) {
        const uint8_t* in = from + (size_t)row * (size_t)width * READ_BACK_TEXEL_BYTES;
        uint8_t* out = destination + (size_t)row * destinationStride;
        if (swapRedBlue) {
            for (int texel = 0; texel < width; ++texel, in += READ_BACK_TEXEL_BYTES, out += READ_BACK_TEXEL_BYTES) {
                out[0] = in[2];
                out[1] = in[1];
                out[2] = in[0];
                out[3] = in[3];
            }
        } else {
            memcpy(out, in, (size_t)width * READ_BACK_TEXEL_BYTES);
        }
    }
}

// since the start (the thread that reads back writes them; plain counters, read for a log line or a test)
struct ReadBackCounts {
    uint64_t done { 0 };        // pictures read back whole
    uint64_t refused { 0 };     // asks refused before anything was asked of the device
    uint64_t failed { 0 };      // asks the device did not complete (no picture)
    uint64_t bytes { 0 };       // texel bytes read back
    uint64_t nsMax { 0 };       // the longest one, its wait included
    uint64_t nsTotal { 0 };     // all of them together
    uint64_t timedOut { 0 };    // of the failed ones: the copy was handed over and not finished inside the bound
};

// THE BOUND on a read-back's wait for its copy: the frame's own (the display path waits two seconds for a frame it
// handed over). A copy not finished inside it is a failed read-back: no picture, counted apart (timedOut), and the
// caller's thread goes on. The wait is never for the whole queue and never without an end.
static const uint64_t READ_BACK_WAIT_NS = 2000000000ull;

} }
