//
//  TabletButtonOrigin.h
//  libraries/ui/src/ui
//
//  Who added a tablet button: the app, or which of the visitor's scripts (the VR screen's Home groups by it, #334).
//
//  Created by vr on 2026-11-26.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once
#ifndef hifi_TabletButtonOrigin_h
#define hifi_TabletButtonOrigin_h

#include <QtCore/QString>

/// Who added a tablet button: taken once in TabletProxy::addButton, on the calling thread, before its hop to the main
/// thread, and kept on the button for good (TabletButtonProxy::origin, groupKey, heading). C++ only, never a script's
/// property: no script can read which script added a button, or say who it is. The VR screen's Home (ScreenHome) puts
/// the app's own buttons first and groups the visitor's under the script that added them, with the heading the app
/// writes here. A world's script adds no button (refused before this is asked).
struct TabletButtonOrigin {
    static const QString APP;       // "app": the app itself (C++, its QML) or one of its own scripts (file:///~/)
    static const QString VISITOR;   // "visitor": a script the visitor runs (from disk, a web address, an asset)

    QString origin;     // APP or VISITOR
    QString groupKey;   // the adding script's address without user info, query or fragment; "" for the app's
    QString heading;    // plain text for Home's group heading, never "" for a visitor's: the file name, or
                        // "host · file name"; "" for the app's

    /// From the address of the script making the call ("" when no script makes it: the app's C++ or QML). Only an
    /// address on this computer whose cleaned path stays under /~/ (normalizeScriptURL's name for the app's own
    /// scripts folder) is the app's; anything else, any doubt included, is the visitor's.
    static TabletButtonOrigin ofScript(const QString& scriptUrl);
    /// The calling thread's script: the address ScriptEngine::runInThread puts on each script's own thread
    /// (its "scriptUrl" property). The main thread has none: the app's.
    static TabletButtonOrigin ofCallingThread();
};

#endif // hifi_TabletButtonOrigin_h
