//
//  ShaderBinaryTests.h
//  tests/shaders/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ShaderBinaryTests_h
#define hifi_ShaderBinaryTests_h

#include <QtTest/QtTest>

// Every source in the app's table of shader sources carries its SPIR-V binary as the build made it: the bytes of its
// file, whole words, beginning with SPIR-V's magic number. Up to 1.1.5 the loader copied the wrong way round and every binary in memory
// was zeros (OpenGL never reads them; a Vulkan backend makes its shaders from them). No window, no graphics context.
class ShaderBinaryTests : public QObject {
    Q_OBJECT

private slots:
    void everyBinaryIsSpirv();
};

#endif // hifi_ShaderBinaryTests_h
