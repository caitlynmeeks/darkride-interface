//
//  WorldContentRuleTests.h
//
//  Created by servers on 2026-11-10.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_WorldContentRuleTests_h
#define hifi_WorldContentRuleTests_h

#include <QtTest/QtTest>

// A server's world content (ResourceManager::ruleWorldContent) and Darkride's own content hosts
// (NetworkingConstants::isOurContentHost, ResourceRequest::setOurHostsOnly).
class WorldContentRuleTests : public QObject {
    Q_OBJECT
private slots:
    void ourContentHosts_data();
    void ourContentHosts();
    void loginGoesOnlyToTheFilesHost();
    void worldContentSchemes();
    void ownerAddressAskedAsBefore();
    void ourHostsOnlyNeedsTheRule();
    void ourHostsOnlyJudgesEveryHop();
};

#endif // hifi_WorldContentRuleTests_h
