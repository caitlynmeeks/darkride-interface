//
//  DropPoint.h
//  interface/src/editor
//
//  Where a drop the main window took is in the view: Build mode places what's dropped there.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_DropPoint_h
#define hifi_DropPoint_h

#include <QtCore/QPoint>
#include <QtCore/QRect>
#include <QtWidgets/QWidget>

namespace droppoint {

// A drag over the view reaches the main window, not the view (the view hands it to the app, which has no answer for
// it), and the window gives the drop its own coordinates. Both are in the widgets' own units (points), whatever the
// display's scale: tests/drop-point checks that at 100, 125 and 200 %.

// whether a point in the window's coordinates is over the view (the view shown, and in that window)
inline bool overView(const QWidget* window, const QWidget* view, const QPoint& inWindow) {
    return window && view && view->isVisible() && view->window() == window
        && QRect(view->mapTo(window, QPoint(0, 0)), view->size()).contains(inWindow);
}

// that point in the view's coordinates (the window holds the view: overView first)
inline QPoint inView(const QWidget* window, const QWidget* view, const QPoint& inWindow) {
    return view->mapFrom(window, inWindow);
}

}

#endif // hifi_DropPoint_h
