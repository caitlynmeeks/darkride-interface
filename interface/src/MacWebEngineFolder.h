//
//  MacWebEngineFolder.h
//  interface/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_MacWebEngineFolder_h
#define hifi_MacWebEngineFolder_h

#include <QtCore/QString>

// On macOS with Qt 6, QtWebEngine's renderer helpers make an empty folder inside the app the first time they show a page
// from the web: <app>/Contents/Frameworks/QtWebEngineCore.framework/Versions/Resources (Chromium's locale lookup takes
// the framework's Versions folder + "Resources" and creates it). An extra folder there breaks the app's code signature
// (codesign --verify --deep --strict: "embedded framework contains modified or invalid version"). Called before the web
// engine starts and again at quit, this removes exactly that folder when it is an empty real folder: never a link, never
// anything with content in it, never recursive, and quietly nothing when it can't (an app in a read-only place).
// Returns a line for the log when it removed the folder, else an empty string. Anywhere else, it does nothing.
QString removeWebEngineStrayFolder();

#endif // hifi_MacWebEngineFolder_h
