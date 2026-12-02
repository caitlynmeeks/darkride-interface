//
//  HeldButtons.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  When the app loses the front or comes back to it, the camera's device (KeyboardMouseDevice) lets go of every mouse
//  button it holds. The device turns the view while it holds one, and it hears of a release only from the app's own
//  handler: once the app has lost the front, a release goes to the app in front, and a button the device holds when
//  the app comes back was pressed where the view in front never saw it. Header only, so its test needs Qt alone
//  (tests/held-buttons, with a stand-in device). ui/FocusClick calls it.
//

#ifndef hifi_HeldButtons_h
#define hifi_HeldButtons_h

#include <QtCore/qnamespace.h>

namespace heldbuttons {

// The app's state went from `wasActive` to `isActive`. A change of front, either way, lets go of every button the
// device holds, whatever the system still reports down (a posted press can leave its button reported down for every
// move after); staying as it was (a drag in front, a change from one state in the back to another) keeps them.
// Returns the buttons let go. `Device` has forgetMouseButtonsNotIn(Qt::MouseButtons down), returning the buttons it
// forgot, as KeyboardMouseDevice
template <typename Device>
Qt::MouseButtons letGoOnFrontChange(Device& device, bool wasActive, bool isActive) {
    if (wasActive == isActive) {
        return Qt::NoButton;
    }
    return device.forgetMouseButtonsNotIn(Qt::NoButton);
}

}

#endif // hifi_HeldButtons_h
