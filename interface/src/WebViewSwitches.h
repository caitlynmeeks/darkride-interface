//
//  WebViewSwitches.h
//  interface/src
//
//  Rules for the switches the web views are started with (Application's setWebViewSwitches). Plain functions of
//  what the start read, so tests/web-view-switches can ask them without a window, a card or a web engine.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WebViewSwitches_h
#define hifi_WebViewSwitches_h

#include <string>

namespace webviewswitches {

// The card's maker as OpenGL names it (GL_VENDOR). NVIDIA's driver says "NVIDIA Corporation". Capitals count.
inline bool vendorIsNvidia(const std::string& glVendor) {
    return glVendor.find("NVIDIA") != std::string::npos;
}

// PAGES DRAWN IN SOFTWARE. True = the web views are started with --disable-gpu: the web engine draws each page in
// plain memory and hands it over as a picture, and uses no card of its own. So on Windows, when the panels are
// drawn with OpenGL on any card but NVIDIA's: pages are drawn on the card only where that is known to work well,
// and a maker that could not be read (an empty text: no context current, or no OpenGL functions loaded) counts as
// not known. On other systems, and whenever the panels are drawn another way (the Vulkan view's panels on
// Windows), pages are drawn on the card as before.
//  onWindows: the system this build runs on.
//  panelsDrawnWithOpenGL: what the app's panels and pages are drawn with in this launch.
//  glVendor: GL_VENDOR of the context the panels share (the app's own OpenGL driver; the web engine's own choice
//   of card on a computer with two is not known here and not asked).
inline bool pagesDrawnInSoftware(bool onWindows, bool panelsDrawnWithOpenGL, const std::string& glVendor) {
    return onWindows && panelsDrawnWithOpenGL && !vendorIsNvidia(glVendor);
}

// THE WAY BACK. True = a launch where the rule above says software keeps its pages on the card: the text of the
// environment variable DARKRIDE_WEB_PAGES_ON_CARD is exactly "1". Anything else (not set, empty, "0", "true", a
// space around it) leaves the rule as it is. The caller asks only where the rule said software, so the variable
// can never turn software drawing ON, and it does nothing on a system or card the rule leaves alone.
inline bool pagesKeptOnCard(const std::string& wayBackText) {
    return wayBackText == "1";
}

}  // namespace webviewswitches

#endif // hifi_WebViewSwitches_h
