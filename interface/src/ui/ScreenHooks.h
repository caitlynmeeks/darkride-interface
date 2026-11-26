//
//  ScreenHooks.h
//  interface/src/ui
//
//  What the VR screen's own QML asks of the app, heard by small objects the app puts on the screen's items (Panels makes
//  them as it takes a slot, only in the screen's own window). They are not on Panels, which every script engine has:
//  no script can reach one.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ScreenHooks_h
#define hifi_ScreenHooks_h

#include <QtCore/QObject>

/// on the middle slot (ScreenSlot.qml): its close box
class ScreenSlotHook : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

public slots:
    /// the close box pressed: the screen put away as the menu button does (Panels::screenCloseWanted, vr's close)
    void closeWanted();
};

#endif // hifi_ScreenHooks_h
