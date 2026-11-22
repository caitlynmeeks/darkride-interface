//
//  LoadedDisplayPluginsListedTests.cpp
//  tests/display-plugins/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LoadedDisplayPluginsListedTests.h"

#include <DependencyManager.h>
#include <plugins/PluginManager.h>

QTEST_GUILESS_MAIN(LoadedDisplayPluginsListedTests)

namespace {
    int providerCalls = 0;
    int questionCalls = 0;
    int providerCallsWhenAsked = -1;
}

void LoadedDisplayPluginsListedTests::initTestCase() {
    DependencyManager::set<PluginManager>();
    auto manager = PluginManager::getInstance();
    manager->setDisplayPluginProvider([] { ++providerCalls; return DisplayPluginList(); });
    manager->setLoadedDisplayPluginsWanted([] {
        ++questionCalls;
        providerCallsWhenAsked = providerCalls;
        return true;
    });
}

void LoadedDisplayPluginsListedTests::itIsAskedOnceAfterTheProviderAndNothingIsLeftOut() {
    PluginManager::getInstance()->getDisplayPlugins();
    QCOMPARE(providerCalls, 1);
    QCOMPARE(questionCalls, 1);
    QCOMPARE(providerCallsWhenAsked, 1);
    QVERIFY(PluginManager::getInstance()->getDisplayPluginNamesLeftOut().isEmpty());
}

void LoadedDisplayPluginsListedTests::laterCallsAskNothingAgain() {
    for (int i = 0; i < 3; ++i) {
        PluginManager::getInstance()->getDisplayPlugins();
    }
    QCOMPARE(providerCalls, 1);
    QCOMPARE(questionCalls, 1);
}
