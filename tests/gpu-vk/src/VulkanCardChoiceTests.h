//
//  VulkanCardChoiceTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  Which graphics card Vulkan uses (vkutil::pickCard, libraries/vk CardChoice.h): the rule with nothing asked, a
//  card asked for by name, and that a card that isn't there is never replaced by another. Plain functions only: no
//  Vulkan library is opened.
//
#ifndef hifi_VulkanCardChoiceTests_h
#define hifi_VulkanCardChoiceTests_h

#include <QtTest/QtTest>

class VulkanCardChoiceTests : public QObject {
    Q_OBJECT
private slots:
    void testTheRuleWithNothingAsked();
    void testACardAskedForByName();
    void testWhichTextsMayBeAsked();
    void testTheNamesInALine();
};

#endif // hifi_VulkanCardChoiceTests_h
