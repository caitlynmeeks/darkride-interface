//
//  PanelsCardProbeWin.h
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-25.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  Windows with Qt 6 (master plan entry 63): the early probe's Windows half. When a start asked for Vulkan and the
//  Vulkan probe has picked its graphics card, the panels and menus are drawn by Qt Quick with Direct3D 11 on THAT
//  card and handed to the Vulkan view. This asks, before Qt Quick is told its graphics API: can such a device be made
//  there? Nothing is kept. On every other system and Qt this header declares nothing.
//
#ifndef hifi_graphics_PanelsCardProbeWin_h
#define hifi_graphics_PanelsCardProbeWin_h

#include <cstdint>

#include <QtCore/QtGlobal>

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

namespace graphics {

// Can the panels' Direct3D 11 device be made on the card with this id (the Vulkan device's LUID, low and high part)?
// A device is made on that card and on no other, asked for the Direct3D 11.4 fence (the panels' wait for the GPU),
// and let go before the call returns. MAIN THREAD, ONCE A LAUNCH, only on a start that asked for Vulkan.
// `why`: a fixed text of ours for the log (never a driver's or a card's own words); nothing here shows anything to
// the person. `listPlace`: the card's place in Windows' list of cards (IDXGIFactory1::EnumAdapters1, counted from 0,
// a card whose description cannot be read still counts its place): the same list and order Qt walks when it picks a
// Direct3D 11 card, so the place can be given to Qt (QT_D3D_ADAPTER_INDEX) and Qt's web engine then draws on the
// same card. -1 unless the answer is true.
bool panelsCardUsable(uint32_t luidLow, int32_t luidHigh, const char*& why, int& listPlace);

}  // namespace graphics

#endif  // Windows with Qt 6

#endif  // hifi_graphics_PanelsCardProbeWin_h
