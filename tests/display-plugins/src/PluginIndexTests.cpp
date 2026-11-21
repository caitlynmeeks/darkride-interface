//
//  PluginIndexTests.cpp
//  tests/display-plugins/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PluginIndexTests.h"

#include <climits>
#include <memory>
#include <vector>

#include <plugins/PluginIndex.h>

QTEST_GUILESS_MAIN(PluginIndexTests)

namespace {
    // stands in for a plugin: the lists in plugins/Forward.h are std::vector<std::shared_ptr<...>>
    using EntryList = std::vector<std::shared_ptr<int>>;

    EntryList listOf(int count) {
        EntryList list;
        for (int i = 0; i < count; ++i) {
            list.push_back(std::make_shared<int>(100 + i));
        }
        return list;
    }
}

void PluginIndexTests::anIndexInTheListGivesItsEntry() {
    const EntryList list = listOf(3);
    for (int i = 0; i < 3; ++i) {
        auto entry = pluginAtIndex(list, i);
        QVERIFY(entry);
        QCOMPARE(entry.get(), list[i].get());
        QCOMPARE(*entry, 100 + i);
    }
}

void PluginIndexTests::anIndexOutsideTheListGivesAnEmptyPointer() {
    const EntryList list = listOf(3);
    QVERIFY(!pluginAtIndex(list, 3));
    QVERIFY(!pluginAtIndex(list, 4));
    QVERIFY(!pluginAtIndex(list, INT_MAX));
    QVERIFY(!pluginAtIndex(list, -1));
    QVERIFY(!pluginAtIndex(list, INT_MIN));
}

void PluginIndexTests::shortListsAnswerTheSameWay() {
    const EntryList one = listOf(1);
    QVERIFY(pluginAtIndex(one, 0));
    QVERIFY(!pluginAtIndex(one, 1));
    QVERIFY(!pluginAtIndex(one, -1));

    const EntryList none;
    QVERIFY(!pluginAtIndex(none, 0));
    QVERIFY(!pluginAtIndex(none, 1));
    QVERIFY(!pluginAtIndex(none, -1));
}
