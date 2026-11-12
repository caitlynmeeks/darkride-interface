//
//  ServerMemory.h
//  assignment-client/src/physics
//
//  The physics server's allocator setting. Building a model road's or a terrain's mesh frees working memory several
//  times the size of what is kept, and glibc holds on to freed blocks for the life of the process: measured on a
//  Linux server, a 200,000-triangle road cost 45 MB at rest of which 32 MB was freed memory. With fixed thresholds
//  every block of 64 KB or more is taken from the system on its own and returned to it when freed, so what a mesh
//  costs at rest is what it holds (13 MB for that road), with the build's time and the step's rate unchanged.
//  Called once, before the server is made, in the physics server's own process; no other server is given it (their
//  buffers would each become a request to the system: that needs its own measurements). Nothing to do off glibc.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef darkride_ServerMemory_h
#define darkride_ServerMemory_h

#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace physicsServerMemory {
    // true when the thresholds were set (glibc), false where there is nothing to set
    inline bool returnFreedBlocks() {
#if defined(__GLIBC__)
        const int THRESHOLD = 64 * 1024;  // bytes: as measured (team/servers' rows, entry 35)
        // setting the first by hand also stops glibc raising it as large blocks are freed
        const bool mapped = mallopt(M_MMAP_THRESHOLD, THRESHOLD) == 1;
        const bool trimmed = mallopt(M_TRIM_THRESHOLD, THRESHOLD) == 1;
        return mapped && trimmed;
#else
        return false;
#endif
    }
}

#endif // darkride_ServerMemory_h
