//
//  PluginIndexTests.h
//  tests/display-plugins/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PluginIndexTests_h
#define hifi_PluginIndexTests_h

#include <QtTest/QtTest>

// pluginAtIndex (plugins/PluginIndex.h): the entry of a plugin list at an index handed in from outside the app's own
// code. Window.getDisplayPluginName, Window.isDisplayPluginHmd and Window.setActiveDisplayPlugin read the display
// plugin list through it.
class PluginIndexTests : public QObject {
    Q_OBJECT
private slots:
    // the control: an index in the list gives that entry
    void anIndexInTheListGivesItsEntry();
    // an index past the end, far past it, or below zero gives an empty pointer
    void anIndexOutsideTheListGivesAnEmptyPointer();
    // a list with one entry, and an empty list
    void shortListsAnswerTheSameWay();
};

#endif // hifi_PluginIndexTests_h
