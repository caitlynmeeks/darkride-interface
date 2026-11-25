//
//  LiveWebViews.h
//  interface/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_LiveWebViews_h
#define hifi_LiveWebViews_h

// How many web views (Qt's QQuickWebEngineView items) are alive in this process's Qt Quick windows right now.
// Counted from the views themselves, not from any book-keeping number of ours: every window Qt knows of
// (QGuiApplication::allWindows(): shown or not, so a Web entity's page, a panel's and a dock's are all in it), each
// Qt Quick window's content item, and every item under it by the visual tree (childItems()).
// NOT counted: a view that is in no window at that moment (no parent item), and a view of another process. That
// limit does not hide a page that was never destroyed: a page's root item and its Quick window are deleted in the
// same destructor (libraries/qml/src/qml/impl/SharedObject.cpp, ~SharedObject, :139-148 at 883ec87508), so such a
// page's view is still under its window, and the window still in Qt's list.
// The main thread only (the windows and their items live there); it changes nothing. -1: no application object.
int countLiveWebViews();

#endif // hifi_LiveWebViews_h
