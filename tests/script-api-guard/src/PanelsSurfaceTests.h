//
//  PanelsSurfaceTests.h
//  tests/script-api-guard/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PanelsSurfaceTests_h
#define hifi_PanelsSurfaceTests_h

#include <QtCore/QVariant>
#include <QtTest/QtTest>

/// stands for the app's Panels object with members a script could call (the VR screen's Home must never give such
/// members: its list and its presses are not on Panels)
class PanelsStandIn : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE QVariantList appButtons() const { return QVariantList(); }
    Q_INVOKABLE void pressAppButton(const QString&) {}
};

/// What scripts can reach of the window's panels (interface/src/ui/Panels.h): a world's scripts nothing at all, the
/// visitor's own scripts a fixed list of members, so a new one is added on purpose and read by security first.
class PanelsSurfaceTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testAWorldGetsAPanelsWithNoMembers();
    void testPanelsAndTheScreensObjectsAreOnNoWorldList();
    void testTheMemberReaderFindsEveryKind();
    void testPanelsScriptFacingMembersAreTheFixedList();
};

#endif // hifi_PanelsSurfaceTests_h
