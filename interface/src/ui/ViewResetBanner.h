//
//  ViewResetBanner.h
//  interface/src/ui
//
//  When the start found a stored field of view or draw distance it couldn't use and put the app's own back (the render
//  settings' load, render/ViewResetNotice.h), the visitor is told once, in a corner banner: after the world is first
//  shown, never over the loading screen. A start that reset nothing shows nothing.
//
//  Not in a headset (a desktop banner the wearer wouldn't see; the log says so). Costs nothing per frame: two signal
//  connections until the banner's moment, then none.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ViewResetBanner_h
#define hifi_ViewResetBanner_h

namespace viewresetbanner {

// At the start, on the main thread, once the Window scripting interface exists.
void install();

}

#endif // hifi_ViewResetBanner_h
