//
//  GraphicsBackendChoiceTests.h
//  tests/graphics-backend-choice/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The app's backend choice as a build that cannot run Vulkan compiles it (DARKRIDE_VULKAN_BACKEND=0): asking for
//  Vulkan is refused with one fixed sentence and the start-up line names OpenGL.
//
#ifndef hifi_GraphicsBackendChoiceTests_h
#define hifi_GraphicsBackendChoiceTests_h

#include <QtTest/QtTest>

class GraphicsBackendChoiceTests : public QObject {
    Q_OBJECT
private slots:
    void testNothingAskedIsOpenGL();
    void testOpenGLAskedIsOpenGL();
    void testVulkanAskedIsRefused_data();
    void testVulkanAskedIsRefused();
    void testAnUnknownNameIsOpenGL();
    void testTheStartUpLinesWords();
    void testTheStartUpNotes();
    void testTheCardGivenToQtIsPutBack_data();
    void testTheCardGivenToQtIsPutBack();
};

#endif // hifi_GraphicsBackendChoiceTests_h
