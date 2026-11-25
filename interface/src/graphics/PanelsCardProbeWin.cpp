//
//  PanelsCardProbeWin.cpp
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-25.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See PanelsCardProbeWin.h. Never compiled before release's first Windows build of this branch.
//
#include "PanelsCardProbeWin.h"

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

// the two system libraries this file alone needs (no build file is changed for them)
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

using Microsoft::WRL::ComPtr;

bool graphics::panelsCardUsable(uint32_t luidLow, int32_t luidHigh, const char*& why, int& listPlace) {
    listPlace = -1;
    int found = -1;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || !factory) {
        why = "the list of graphics cards could not be read";
        return false;
    }
    // the card is found BY ITS ID: the list is walked only to meet that id, never to take "the first" or "the best"
    ComPtr<IDXGIAdapter1> card;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> one;
        if (factory->EnumAdapters1(i, &one) == DXGI_ERROR_NOT_FOUND || !one) {
            break;
        }
        DXGI_ADAPTER_DESC1 description {};
        if (FAILED(one->GetDesc1(&description))) {
            continue;   // it still counted its place: i goes on
        }
        if ((uint32_t)description.AdapterLuid.LowPart == luidLow && (int32_t)description.AdapterLuid.HighPart == luidHigh) {
            if (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
                why = "the 3D view's graphics card is a software one for Direct3D";
                return false;
            }
            card = one;
            found = (int)i;
            break;
        }
    }
    if (!card) {
        why = "Direct3D does not list the 3D view's graphics card";
        return false;
    }
    // a device on THAT card (an explicit card takes the driver type UNKNOWN); no debug layer, no software fallback,
    // feature level 11 or nothing. BGRA support is asked because Qt Quick's own device asks it.
    const D3D_FEATURE_LEVEL wanted[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;
    HRESULT made = D3D11CreateDevice(card.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, wanted, 2,
                                     D3D11_SDK_VERSION, &device, &got, &context);
    if (made == E_INVALIDARG) {
        // a system that does not know level 11_1 refuses the whole list: asked again with 11_0 alone
        made = D3D11CreateDevice(card.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, wanted + 1, 1,
                                 D3D11_SDK_VERSION, &device, &got, &context);
    }
    if (FAILED(made) || !device || !context) {
        why = "no Direct3D 11 device could be made on the 3D view's graphics card";
        return false;
    }
    // what the panels need of it: the Direct3D 11.4 fence (the panels' wait for the GPU; there is no second way)
    ComPtr<ID3D11Device5> device5;
    ComPtr<ID3D11DeviceContext4> context4;
    ComPtr<ID3D11Fence> fence;
    if (FAILED(device.As(&device5)) || FAILED(context.As(&context4)) ||
        FAILED(device5->CreateFence(0, D3D11_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))) || !fence) {
        why = "the 3D view's graphics card has no Direct3D 11.4 fence";
        return false;
    }
    why = "";
    listPlace = found;
    return true;   // everything made here is let go as the ComPtrs go out of scope: nothing is kept
}

#endif  // Windows with Qt 6
