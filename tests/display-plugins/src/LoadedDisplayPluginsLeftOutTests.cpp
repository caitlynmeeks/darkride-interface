//
//  LoadedDisplayPluginsLeftOutTests.cpp
//  tests/display-plugins/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LoadedDisplayPluginsLeftOutTests.h"

#include <DependencyManager.h>
#include <plugins/PluginManager.h>

QTEST_GUILESS_MAIN(LoadedDisplayPluginsLeftOutTests)

namespace {
    int providerCalls = 0;
    int questionCalls = 0;
    int providerCallsWhenAsked = -1;
}

void LoadedDisplayPluginsLeftOutTests::initTestCase() {
    DependencyManager::set<PluginManager>();
    auto manager = PluginManager::getInstance();
    manager->setDisplayPluginProvider([] { ++providerCalls; return DisplayPluginList(); });
    manager->setLoadedDisplayPluginsWanted([] {
        ++questionCalls;
        providerCallsWhenAsked = providerCalls;
        return false;
    });
}

void LoadedDisplayPluginsLeftOutTests::theQuestionIsNotAskedBeforeTheListIsMade() {
    QCOMPARE(questionCalls, 0);
    QCOMPARE(providerCalls, 0);
    QVERIFY(PluginManager::getInstance()->getDisplayPluginNamesLeftOut().isEmpty());
}

void LoadedDisplayPluginsLeftOutTests::itIsAskedOnceAfterTheProviderAndTheListIsTheProvidersAlone() {
    const DisplayPluginList& list = PluginManager::getInstance()->getDisplayPlugins();
    QCOMPARE(providerCalls, 1);
    QCOMPARE(questionCalls, 1);
    QCOMPARE(providerCallsWhenAsked, 1);   // the provider had answered when the question was put
    QCOMPARE((int)list.size(), 0);         // the provider's (empty) list and nothing else
}

void LoadedDisplayPluginsLeftOutTests::laterCallsAskNothingAgain() {
    for (int i = 0; i < 3; ++i) {
        PluginManager::getInstance()->getDisplayPlugins();
    }
    QCOMPARE(providerCalls, 1);
    QCOMPARE(questionCalls, 1);
}
