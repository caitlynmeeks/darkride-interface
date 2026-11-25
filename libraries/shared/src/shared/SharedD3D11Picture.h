//
//  SharedD3D11Picture.h
//  libraries/shared/src/shared
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Windows with Qt 6 (master plan entry 63): the shared part of the panels drawn with Direct3D 11 for a Vulkan view.
//  Nothing here goes into the Qt 6 frozen files or the frozen vehicle list: those change only by entry 63's own
//  frozen commits.
//

#ifndef hifi_shared_SharedD3D11Picture_h
#define hifi_shared_SharedD3D11Picture_h

#include <cstdint>

// What a SharedSurfaceSource hands the 3D view ON WINDOWS for one picture (SharedSurfaceSource.h: there the pointer a
// take gives is an IOSurfaceRef on the Mac; on Windows it is a `const SharedD3D11Picture*` AND NOTHING ELSE).
// One of a panel's three shared Direct3D 11 textures, named so that the Vulkan backend can take it in and find
// it again at every later take. Plain values: no Windows header is needed to read it.
//
// THE RULES (entry 63's TW1 to TW3):
// - The object is made by the panel's own thread with the texture and never changes afterwards. The pointer a take
//   gives is good until the hold it came with has been given back.
// - `ntHandle` is an NT handle of the shared texture (no keyed mutex), made by the panel's Direct3D device: unnamed,
//   not inheritable. It BELONGS TO THE PANEL'S SIDE, which keeps it open for the texture's life and closes it when
//   the texture is let go. The reader never closes it, never duplicates it, never logs it and never passes it to
//   another process.
// - THE READER OPENS THE HANDLE ONLY WHILE THAT PICTURE'S HOLD IS OUT, once per import. It may take the same texture
//   in MORE THAN ONCE in the texture's life (it drops its imports when the panel's texture is named a new source, and
//   at a new generation), and it is never told of a last give-back.
// - AN IMPORT MAY OUTLIVE THE HANDLE AND THE PANEL'S TEXTURE (it goes at a new generation, at a new source or at the
//   panel's end). Two things keep that safe: (i) `serial` names the texture for the life of the process, never 0 and
//   never given twice, so an old import is never matched to another texture. NOTHING is ever keyed by the handle's
//   value or by this object's address: both are used again by the system. (ii) the system keeps the texture's memory
//   alive for the import. (ii) is shown on both laptop cards by a row with a control before the Windows merge line
//   (security's MUST 2): the panel's side closes the handle and lets its texture go while the import lives, the
//   import is read once more and let go; and the same with the panel's Direct3D device already ended.
// - `generation` counts the panel's sets of textures: every new size (every remake) is one more, and a set's three
//   textures carry the same number. At the FIRST picture of a generation it does not hold, the reader lets go what
//   it kept of the generation before (imports, recorded copies, refusals) and starts again: three imports a size
//   change, never a fourth.
// - `adapterLuidLow` / `adapterLuidHigh`: the graphics card the texture lives on, as the panel's device read it back.
//   The reader takes the picture in only when this is its own device's card (TW1: by the card's id, never by a
//   position in a list); a mismatch is a refused picture, not a copy through memory.
struct SharedD3D11Picture {
    void* ntHandle { nullptr };
    uint64_t serial { 0 };
    uint32_t generation { 0 };       // the panel's count of texture sets; never 0
    uint32_t width { 0 };
    uint32_t height { 0 };
    uint32_t dxgiFormat { 0 };       // a DXGI_FORMAT number: 28 = DXGI_FORMAT_R8G8B8A8_UNORM, the one format made today
    uint32_t adapterLuidLow { 0 };
    int32_t adapterLuidHigh { 0 };
};

#endif // hifi_shared_SharedD3D11Picture_h
