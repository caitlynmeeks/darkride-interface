//
//  LoadedDisplayPluginsLeftOutTests.h
//  tests/display-plugins/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_LoadedDisplayPluginsLeftOutTests_h
#define hifi_LoadedDisplayPluginsLeftOutTests_h

#include <QtTest/QtTest>

// PluginManager::setLoadedDisplayPluginsWanted, answering FALSE (a launch whose graphics backend the loaded
// libraries' OpenGL display plugins cannot draw with): the question is asked once, inside the list's one-time making,
// after the provider has answered, and the list is the provider's alone. The plugin manager makes its list once per
// process, so the other answer has its own test program (LoadedDisplayPluginsListedTests). No plugin library is
// loaded beside a test program, so what these two show is the question's place and count and the provider's half of
// the list; the libraries' half is shown on a computer with a headset runtime (the kit rows).
class LoadedDisplayPluginsLeftOutTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void theQuestionIsNotAskedBeforeTheListIsMade();
    void itIsAskedOnceAfterTheProviderAndTheListIsTheProvidersAlone();
    void laterCallsAskNothingAgain();
};

#endif // hifi_LoadedDisplayPluginsLeftOutTests_h
