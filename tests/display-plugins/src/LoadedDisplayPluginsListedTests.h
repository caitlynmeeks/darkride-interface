//
//  LoadedDisplayPluginsListedTests.h
//  tests/display-plugins/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_LoadedDisplayPluginsListedTests_h
#define hifi_LoadedDisplayPluginsListedTests_h

#include <QtTest/QtTest>

// PluginManager::setLoadedDisplayPluginsWanted, answering TRUE (the other answer: LoadedDisplayPluginsLeftOutTests,
// which says what these two programs can and cannot show): asked once, after the provider, the list made as on every
// launch, and no name kept as left out.
class LoadedDisplayPluginsListedTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void itIsAskedOnceAfterTheProviderAndNothingIsLeftOut();
    void laterCallsAskNothingAgain();
};

#endif // hifi_LoadedDisplayPluginsListedTests_h
