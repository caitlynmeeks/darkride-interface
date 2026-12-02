//
//  ViewResetNotice.h
//  libraries/render/src/render
//
//  Created by rendering (Darkride) on 2026-12-02.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  What a visitor is told when a stored view setting was outside its range (render/ViewRange.h) and the app went
//  back to the standard one at its start: which of the three were put back gives one banner text, or none.
//  The field of view and the draw distance (the far clip) are named to the visitor. The near clip is not a setting
//  a visitor knows and the app has no control for it: it is never taken from the settings file at all, and a stored
//  one that differs from the default only gets a line in the log.
//

#pragma once
#ifndef hifi_render_ViewResetNotice_h
#define hifi_render_ViewResetNotice_h

namespace render {

// which stored view settings the start put back to the standard value
struct ViewResets {
    bool fieldOfView { false };
    bool farClip { false };
    bool nearClip { false };

    bool any() const { return fieldOfView || farClip || nearClip; }
};

constexpr const char* VIEW_RESET_BANNER_FIELD_OF_VIEW =
    "Your field of view is back to standard, because the saved one was outside what Darkride can use. "
    "You can change it in Settings > Displays.";

constexpr const char* VIEW_RESET_BANNER_DRAW_DISTANCE =
    "Your draw distance is back to standard, because the saved one was outside what Darkride can use. "
    "You can change it in Settings > Displays.";

constexpr const char* VIEW_RESET_BANNER_BOTH =
    "Your field of view and draw distance are back to standard, because the saved ones were outside what Darkride "
    "can use. You can change them in Settings > Displays.";

constexpr const char* VIEW_RESET_LOG_NEAR_CLIP =
    "Near clip is back to standard: Darkride doesn't keep it between sessions.";

// the banner's text for these resets, or nullptr when no banner is shown (nothing was put back, or only the near
// clip was)
inline const char* viewResetBannerText(const ViewResets& resets) {
    if (resets.fieldOfView && resets.farClip) {
        return VIEW_RESET_BANNER_BOTH;
    }
    if (resets.fieldOfView) {
        return VIEW_RESET_BANNER_FIELD_OF_VIEW;
    }
    if (resets.farClip) {
        return VIEW_RESET_BANNER_DRAW_DISTANCE;
    }
    return nullptr;
}

}

#endif // hifi_render_ViewResetNotice_h
