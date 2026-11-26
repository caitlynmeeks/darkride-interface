//
//  ScreenKeysLineTests.h
//  tests/vr-screen-keys/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ScreenKeysLineTests_h
#define hifi_ScreenKeysLineTests_h

#include <QtCore/QObject>
#include <QtCore/QVariant>
#include <QtQuick/QQuickItem>

// A window in the overlay that answers showsWorldPage(), as WindowRoot.qml's does (an untyped QML function: its
// answer comes back as a QVariant).
class WorldPageWindow : public QQuickItem {
    Q_OBJECT
public:
    explicit WorldPageWindow(bool showsWorld, QQuickItem* parent = nullptr) : QQuickItem(parent), _showsWorld(showsWorld) {}
    Q_INVOKABLE QVariant showsWorldPage() const { return _showsWorld; }
private:
    bool _showsWorld;
};

// A window whose showsWorldPage() answers in a type the walk doesn't take (a bool, not a QVariant): not a world's page
// by that answer, so the walk goes on up.
class TypedAnswerWindow : public QQuickItem {
    Q_OBJECT
public:
    using QQuickItem::QQuickItem;
    Q_INVOKABLE bool showsWorldPage() const { return true; }
};

// A stand-in with the web view's class name (QtWebEngine isn't linked here): the walk (ScreenKeysLine::inWebView) asks
// only the class's name.
class QQuickWebEngineView : public QQuickItem {
    Q_OBJECT
public:
    using QQuickItem::QQuickItem;
};

/// The keyboard panel's line in a headset: what it says about where the typing goes (interface/src/ui/ScreenKeysLine.h).
class ScreenKeysLineTests : public QObject {
    Q_OBJECT
private slots:
    void testTheLineComparesEveryField();
    void testAFieldsHintsSayItsKind();
    void testTheSameFieldTurningIntoAPasswordBoxChangesTheLine();
    void testABoxAskingForNoWordsGetsNone();
    void testAWebViewsBoxIsOfferedWords();
    void testASuggestionReplacesOnlyWhatTheBoxShows();
    void testASuggestionInARealTextBox();
    void testAnOverlayFieldIsNeverOurs();
    void testAWorldsMarkIsAStringThatIsntEmpty();
    void testAWindowShowingAWorldsPage();
    void testTheNearestMarkOrWindowSays();
    void testTheWalkFollowsTheItemsItIsDrawnIn();
    void testOverlayTreesMadeInQml();
    void testAPageInThisWorld();
    void testASlotIsReadFromItsProperties();
    void testAWorldsPromptOverTheMiddleIsSaidAsTheWorlds();
    void testAWorldsPageInTheTabletsTab();
    void testAScriptsPage();
    void testOurOwnPanelsNames();
    void testASlotsBoxSaysPasswordOrNumbers();
    void testTheLineChangesWhenWhatIsInFrontChanges();
    void testVrScreenUsesTheseDecisions();
    void testTheSlotAndTheKeyboardHaveTheProperties();
    void testTheHookAsksTheBoxBeforeItReplaces();
    void testTheWordsLoadInTheBackground();
};

#endif // hifi_ScreenKeysLineTests_h
