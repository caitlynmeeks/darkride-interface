//
//  CollisionBakeTests.cpp
//  tests/collision-file/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "CollisionBakeTests.h"

#include <cmath>
#include <limits>

#include <cstdio>

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QUrl>

#include <AccountManager.h>
#include <AddressManager.h>
#include <AssimpSerializer.h>
#include <DependencyManager.h>
#include <FBXSerializer.h>
#include <NodeList.h>
#include <OBJSerializer.h>
#include <ResourceCache.h>
#include <ResourceManager.h>
#include <ResourceRequestObserver.h>
#include <StatTracker.h>
#include <hfm/CollisionFile.h>
#include <hfm/ModelFormatRegistry.h>
#include <model-networking/CollisionBake.h>
#include <model-networking/ModelLoader.h>

using namespace hfm;

namespace {
    void registerReaders() {
        // as AssimpSkinTests does: the glTF reader asks the resource manager to normalize the model's address, and the
        // resource manager needs a node list
        if (!DependencyManager::isSet<ResourceManager>()) {
            DependencyManager::registerInheritance<LimitedNodeList, NodeList>();
            DependencyManager::set<AccountManager>();
            DependencyManager::set<AddressManager>();
            DependencyManager::set<NodeList>(NodeType::Agent);
            DependencyManager::set<ResourceManager>();
            DependencyManager::set<ResourceRequestObserver>();
            DependencyManager::set<ResourceCacheSharedItems>();
            DependencyManager::set<StatTracker>();
        }
        if (!DependencyManager::isSet<ModelFormatRegistry>()) {
            auto registry = DependencyManager::set<ModelFormatRegistry>();
            registry->addFormat(FBXSerializer());
            registry->addFormat(OBJSerializer());
            registry->addFormat(AssimpSerializer());
        }
    }

    // a box from (x0, y0, z0) to (x1, y1, z1), as an OBJ file of twelve triangles
    QByteArray boxObj(float x0, float y0, float z0, float x1, float y1, float z1) {
        QByteArray obj;
        const float xs[2] = { x0, x1 };
        const float ys[2] = { y0, y1 };
        const float zs[2] = { z0, z1 };
        for (int i = 0; i < 8; ++i) {
            obj += QString("v %1 %2 %3\n").arg(xs[i & 1]).arg(ys[(i >> 1) & 1]).arg(zs[(i >> 2) & 1]).toLatin1();
        }
        obj += "f 1 3 4\nf 1 4 2\nf 5 6 8\nf 5 8 7\nf 1 2 6\nf 1 6 5\nf 3 7 8\nf 3 8 4\nf 1 5 7\nf 1 7 3\nf 2 4 8\nf 2 8 6\n";
        return obj;
    }

    // a ground of n x n squares (2 n n triangles) over 100 m x 100 m, as an OBJ file; rough = every point at a height
    // of its own (nothing can go without moving the surface), smooth = gentle hills over fine squares
    QByteArray groundObj(int n, bool rough) {
        QByteArray obj;
        obj.reserve(n * n * 60);
        quint32 seed = 12345;
        for (int z = 0; z <= n; ++z) {
            for (int x = 0; x <= n; ++x) {
                float y;
                if (rough) {
                    seed = seed * 1664525u + 1013904223u;
                    y = 3.0f * (float)(seed >> 8) / (float)(1u << 24);
                } else {
                    y = 0.5f * sinf(6.2831853f * (float)x / (float)n) * cosf(6.2831853f * (float)z / (float)n);
                }
                obj += "v " + QByteArray::number(100.0 * x / n, 'f', 4) + ' ' + QByteArray::number((double)y, 'f', 4) + ' ' +
                       QByteArray::number(100.0 * z / n, 'f', 4) + '\n';
            }
        }
        const int row = n + 1;
        for (int z = 0; z < n; ++z) {
            for (int x = 0; x < n; ++x) {
                const int a = z * row + x + 1;
                obj += "f " + QByteArray::number(a) + ' ' + QByteArray::number(a + row) + ' ' + QByteArray::number(a + row + 1) + '\n';
                obj += "f " + QByteArray::number(a) + ' ' + QByteArray::number(a + row + 1) + ' ' + QByteArray::number(a + 1) + '\n';
            }
        }
        return obj;
    }

    bool bakeBytes(const QByteArray& data, const QUrl& url, CollisionMesh& mesh, QString& error) {
        hfm::Model::Pointer model = ModelLoader().load(data, hifi::VariantMultiHash(), url, std::string());
        if (!model) {
            error = "not a model file this build can read";
            return false;
        }
        collisionbake::prepare(*model);
        return collisionbake::bake(*model, mesh, error, collisionbake::MAX_SIMPLIFY_ERROR);
    }

    int bakeTool(const QString& input, const QString& folder) {
        QFile file(input);
        if (!file.open(QIODevice::ReadOnly)) {
            fprintf(stderr, "cannot read %s\n", qPrintable(input));
            return 2;
        }
        const QByteArray data = file.readAll();
        CollisionMesh mesh;
        QString error;
        if (!bakeBytes(data, QUrl::fromLocalFile(QFileInfo(input).absoluteFilePath()), mesh, error)) {
            fprintf(stderr, "no collision mesh: %s\n", qPrintable(error));
            return 3;
        }
        collisionfile::ReadResult result;
        const QByteArray bytes = collisionfile::write(mesh, &result);
        if (bytes.isEmpty()) {
            fprintf(stderr, "no collision file (%zu points, %zu triangles): %s\n", mesh.points.size(), mesh.numTriangles(),
                    collisionfile::describe(result));
            return 4;
        }
        const QString name = collisionfile::fileName(bytes);
        QDir().mkpath(folder);
        QFile out(QDir(folder).filePath(name));
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size()) {
            fprintf(stderr, "cannot write %s\n", qPrintable(out.fileName()));
            return 5;
        }
        out.close();
        printf("%s\n", qPrintable(name));
        fprintf(stderr, "%zu points, %zu triangles, %d bytes; the model's mesh from (%g, %g, %g) to (%g, %g, %g)\n",
                mesh.points.size(), mesh.numTriangles(), (int)bytes.size(),
                (double)mesh.sourceMinimum.x, (double)mesh.sourceMinimum.y, (double)mesh.sourceMinimum.z,
                (double)mesh.sourceMaximum.x, (double)mesh.sourceMaximum.y, (double)mesh.sourceMaximum.z);
        return 0;
    }
}

void CollisionBakeTests::initTestCase() {
    registerReaders();
}

void CollisionBakeTests::aBoxBakesToTheUnitBox() {
    CollisionMesh mesh;
    QString error;
    QVERIFY2(bakeBytes(boxObj(-2.0f, 0.0f, -3.0f, 2.0f, 0.5f, 3.0f), QUrl("file:///box.obj"), mesh, error), qPrintable(error));
    QCOMPARE(mesh.numTriangles(), (size_t)12);
    QCOMPARE(mesh.points.size(), (size_t)8);    // welded: a box has eight corners
    QCOMPARE(mesh.bakeVersion, collisionbake::BAKE_VERSION);
    glm::vec3 minimum(10.0f), maximum(-10.0f);
    for (const glm::vec3& point : mesh.points) {
        minimum = glm::min(minimum, point);
        maximum = glm::max(maximum, point);
        for (int axis = 0; axis < 3; ++axis) {
            QVERIFY(std::abs(point[axis]) < 1.0e-5f || std::abs(point[axis] - 1.0f) < 1.0e-5f);     // every corner at 0 or 1
        }
    }
    QVERIFY(glm::length(minimum) < 1.0e-5f);
    QVERIFY(glm::length(maximum - glm::vec3(1.0f)) < 1.0e-5f);
    QVERIFY(glm::length(mesh.sourceMinimum - glm::vec3(-2.0f, 0.0f, -3.0f)) < 1.0e-5f);
    QVERIFY(glm::length(mesh.sourceMaximum - glm::vec3(2.0f, 0.5f, 3.0f)) < 1.0e-5f);
    const QByteArray bytes = collisionfile::write(mesh);
    QCOMPARE(bytes.size(), 72 + 12 * 8 + 12 * 12);
}

void CollisionBakeTests::theUnitSpaceDoesNotDependOnTheModelsSizeOrPlace() {
    CollisionMesh small, large;
    QString error;
    QVERIFY2(bakeBytes(boxObj(0.0f, 0.0f, 0.0f, 1.0f, 2.0f, 4.0f), QUrl("file:///small.obj"), small, error), qPrintable(error));
    QVERIFY2(bakeBytes(boxObj(100.0f, -50.0f, 7.0f, 110.0f, -30.0f, 47.0f), QUrl("file:///large.obj"), large, error), qPrintable(error));
    QCOMPARE(small.points.size(), large.points.size());
    QVERIFY(small.indices == large.indices);
    for (size_t i = 0; i < small.points.size(); ++i) {
        QVERIFY(glm::length(small.points[i] - large.points[i]) < 1.0e-4f);
    }
}

void CollisionBakeTests::aModelWithNoTrianglesGivesNone() {
    CollisionMesh mesh;
    QString error;
    QVERIFY(!bakeBytes(QByteArray("v 0 0 0\nv 1 0 0\nv 0 1 0\n"), QUrl("file:///points.obj"), mesh, error));
    QVERIFY(!error.isEmpty());
    QVERIFY(mesh.points.empty());
}

void CollisionBakeTests::sourceExtentsAreTheCornersTheBakeWrites() {
    const QByteArray data = boxObj(-2.0f, 0.0f, -3.0f, 4.0f, 0.5f, 7.0f);
    hfm::Model::Pointer model = ModelLoader().load(data, hifi::VariantMultiHash(), QUrl("file:///box.obj"), std::string());
    QVERIFY(model);
    collisionbake::prepare(*model);
    CollisionMesh mesh;
    QString error;
    QVERIFY(collisionbake::bake(*model, mesh, error, 0.0f));
    glm::vec3 minimum, maximum;
    QVERIFY(collisionbake::sourceExtents(*model, minimum, maximum));
    QVERIFY(minimum == mesh.sourceMinimum);
    QVERIFY(maximum == mesh.sourceMaximum);
    // and they come back from the written file's header bit for bit
    const QByteArray bytes = collisionfile::write(mesh);
    QVERIFY(!bytes.isEmpty());
    collisionfile::Header header;
    QCOMPARE(collisionfile::readHeader(bytes.left((int)collisionfile::HEADER_BYTES), header), collisionfile::ReadResult::Ok);
    QVERIFY(header.sourceMinimum == minimum);
    QVERIFY(header.sourceMaximum == maximum);
    QCOMPARE(header.bakeVersion, collisionbake::BAKE_VERSION);

    hfm::Model empty;
    QVERIFY(!collisionbake::sourceExtents(empty, minimum, maximum));
}

void CollisionBakeTests::aSmoothModelOverTheCountIsSimplifiedInsideTheLimit() {
    // 330 x 330 squares = 217,800 triangles, over the 200,000 a file holds
    CollisionMesh mesh;
    QString error;
    QVERIFY2(bakeBytes(groundObj(330, false), QUrl("file:///hills.obj"), mesh, error), qPrintable(error));
    QVERIFY(mesh.numTriangles() <= collisionfile::MAX_TRIANGLES);
    QVERIFY(mesh.numTriangles() > 1000);   // simplified, not emptied
    QVERIFY(mesh.simplifyError > 0.0f);
    QVERIFY(mesh.simplifyError <= collisionbake::MAX_SIMPLIFY_ERROR);
    // every point left is a point of the full ground (the simplifier moves none): on the hills' own surface
    for (const glm::vec3& point : mesh.points) {
        const float x = point.x, z = point.z;   // the unit space: 0..1 across the ground
        const float y = 0.5f * sinf(6.2831853f * x) * cosf(6.2831853f * z);     // metres, from -0.5 to 0.5
        QVERIFY(fabsf((point.y - 0.5f) * 1.0f - y) < 0.001f);                    // the unit box's height is that 1 m
    }
    // and it writes and reads back, the error with it
    const QByteArray bytes = collisionfile::write(mesh);
    QVERIFY(!bytes.isEmpty());
    collisionfile::Header header;
    QCOMPARE(collisionfile::readHeader(bytes, header), collisionfile::ReadResult::Ok);
    QCOMPARE(header.simplifyError, mesh.simplifyError);
}

void CollisionBakeTests::aRoughModelOverTheCountIsRefusedNotFlattened() {
    CollisionMesh mesh;
    QString error;
    // 450 x 450 squares = 405,000 triangles, every point at its own height: half of them cannot go inside the limit
    QVERIFY(!bakeBytes(groundObj(450, true), QUrl("file:///rough.obj"), mesh, error));
    QCOMPARE(error, QString(collisionbake::TOO_DETAILED));
    QVERIFY(mesh.points.empty());
    // a caller that allows nothing gets the same answer for the smooth ground
    hfm::Model::Pointer model = ModelLoader().load(groundObj(330, false), hifi::VariantMultiHash(), QUrl("file:///hills.obj"), std::string());
    QVERIFY(model);
    collisionbake::prepare(*model);
    QVERIFY(!collisionbake::bake(*model, mesh, error, 0.0f));
    QCOMPARE(error, QString(collisionbake::TOO_DETAILED));
    // and asking for more than the limit gives no more than the limit
    QVERIFY(collisionbake::bake(*model, mesh, error, 0.5f));
    QVERIFY(mesh.simplifyError <= collisionbake::MAX_SIMPLIFY_ERROR);
}

void CollisionBakeTests::aModelUnderTheCountIsNeverSimplified() {
    // 300 x 300 squares = 180,000 triangles: all of them stay
    CollisionMesh mesh;
    QString error;
    QVERIFY2(bakeBytes(groundObj(300, false), QUrl("file:///hills.obj"), mesh, error), qPrintable(error));
    QCOMPARE(mesh.numTriangles(), (size_t)180000);
    QCOMPARE(mesh.simplifyError, 0.0f);
}

void CollisionBakeTests::theShareForASizeIsTwoCentimetresAndNeverOverTheLimit() {
    QCOMPARE(collisionbake::simplifyErrorForSize(600.0f), 0.02f / 600.0f);     // a 600 m road: 2 cm
    QCOMPARE(collisionbake::simplifyErrorForSize(20.0f), 0.001f);              // 20 m: the limit, 2 cm
    QCOMPARE(collisionbake::simplifyErrorForSize(2.0f), 0.001f);               // 2 m: the limit, 2 mm
    QCOMPARE(collisionbake::simplifyErrorForSize(0.0f), 0.0f);
    QCOMPARE(collisionbake::simplifyErrorForSize(-1.0f), 0.0f);
    QCOMPARE(collisionbake::simplifyErrorForSize(std::numeric_limits<float>::quiet_NaN()), 0.0f);
}

void CollisionBakeTests::aModelOfTooManyTrianglesToTryIsRefused() {
    // four points and one triangle more than the simplifier is given: refused in the same plain words
    QByteArray obj("v 0 0 0\nv 1 0 0\nv 1 0 1\nv 0 1 1\n");
    const QByteArray faces[2] = { "f 1 2 3\n", "f 1 3 4\n" };
    const int count = (int)collisionbake::MAX_SIMPLIFY_INPUT_TRIANGLES + 1;
    obj.reserve(obj.size() + count * 8);
    for (int i = 0; i < count; ++i) {
        obj += faces[i & 1];
    }
    CollisionMesh mesh;
    QString error;
    QVERIFY(!bakeBytes(obj, QUrl("file:///many.obj"), mesh, error));
    QCOMPARE(error, QString(collisionbake::TOO_DETAILED));
    QVERIFY(mesh.points.empty());
}

void CollisionBakeTests::aCollisionModelSitsWhereItWasMadeInTheVisibleModelsBox() {
    // the visible model: a road with its lamp posts, 40 m x 6 m x 20 m from (-20, 0, -10); the collision model: only
    // the road's slab, 40 m x 0.5 m x 10 m from (-20, 0, -5), made in the same coordinates
    hfm::Model::Pointer visible = ModelLoader().load(boxObj(-20.0f, 0.0f, -10.0f, 20.0f, 6.0f, 10.0f), hifi::VariantMultiHash(),
                                                     QUrl("file:///road.obj"), std::string());
    hfm::Model::Pointer slab = ModelLoader().load(boxObj(-20.0f, 0.0f, -5.0f, 20.0f, 0.5f, 5.0f), hifi::VariantMultiHash(),
                                                  QUrl("file:///slab.obj"), std::string());
    QVERIFY(visible && slab);
    collisionbake::prepare(*visible);
    collisionbake::prepare(*slab);
    glm::vec3 minimum, maximum;
    QVERIFY(collisionbake::sourceExtents(*visible, minimum, maximum));
    CollisionMesh mesh;
    QString error;
    QVERIFY2(collisionbake::bakeCollisionModel(*slab, minimum, maximum, mesh, error, 0.0f), qPrintable(error));
    QCOMPARE(mesh.numTriangles(), (size_t)12);
    // not stretched to the box: the slab fills its width, a twelfth of its height and the middle half of its depth
    glm::vec3 low(10.0f), high(-10.0f);
    for (const glm::vec3& point : mesh.points) {
        low = glm::min(low, point);
        high = glm::max(high, point);
    }
    QVERIFY(glm::length(low - glm::vec3(0.0f, 0.0f, 0.25f)) < 1.0e-5f);
    QVERIFY(glm::length(high - glm::vec3(1.0f, 0.5f / 6.0f, 0.75f)) < 1.0e-5f);
    // the file names the visible model's corners and says where its triangles came from
    QVERIFY(mesh.sourceMinimum == minimum);
    QVERIFY(mesh.sourceMaximum == maximum);
    QVERIFY(collisionbake::isFromCollisionModel(mesh.bakeVersion));
    QCOMPARE(collisionbake::versionOf(mesh.bakeVersion), collisionbake::BAKE_VERSION);
    const QByteArray bytes = collisionfile::write(mesh);
    QVERIFY(!bytes.isEmpty());
    collisionfile::Header header;
    QCOMPARE(collisionfile::readHeader(bytes, header), collisionfile::ReadResult::Ok);
    QVERIFY(collisionbake::isFromCollisionModel(header.bakeVersion));
    // a model's own bake does not carry the mark
    QVERIFY(collisionbake::bake(*visible, mesh, error, 0.0f));
    QVERIFY(!collisionbake::isFromCollisionModel(mesh.bakeVersion));

    // a collision model made somewhere else entirely is refused, in words about the Collision Model
    hfm::Model::Pointer far = ModelLoader().load(boxObj(500.0f, 0.0f, 0.0f, 540.0f, 0.5f, 10.0f), hifi::VariantMultiHash(),
                                                 QUrl("file:///far.obj"), std::string());
    QVERIFY(far);
    collisionbake::prepare(*far);
    CollisionMesh none;
    QVERIFY(!collisionbake::bakeCollisionModel(*far, minimum, maximum, none, error, 0.0f));
    QVERIFY(error.contains("Collision Model"));
    QVERIFY(none.points.empty());
    // corners that are no box are refused
    QVERIFY(!collisionbake::bakeCollisionModel(*slab, maximum, minimum, none, error, 0.0f));
}

void CollisionBakeTests::aCollisionModelsSimplifyShareIsOfTheVisibleModel() {
    // a 100 m ground of 217,800 triangles as the Collision Model of a visible model 1 km across: a share of the
    // visible model is ten times that share of the ground
    hfm::Model::Pointer ground = ModelLoader().load(groundObj(330, false), hifi::VariantMultiHash(), QUrl("file:///hills.obj"), std::string());
    QVERIFY(ground);
    collisionbake::prepare(*ground);
    const glm::vec3 minimum(-450.0f, -1.0f, -450.0f), maximum(550.0f, 5.0f, 550.0f);
    CollisionMesh mesh, alone;
    QString error;
    // alone, the ground needs some error to reach the count
    QVERIFY(collisionbake::bake(*ground, alone, error, collisionbake::MAX_SIMPLIFY_ERROR));
    QVERIFY(alone.simplifyError > 0.0f);
    qInfo("the ground alone: simplified within %g of its extent", (double)alone.simplifyError);
    // as a Collision Model, the same distance reads as a tenth of the share
    QVERIFY2(collisionbake::bakeCollisionModel(*ground, minimum, maximum, mesh, error, collisionbake::MAX_SIMPLIFY_ERROR), qPrintable(error));
    QVERIFY(mesh.numTriangles() <= collisionfile::MAX_TRIANGLES);
    QVERIFY(mesh.simplifyError > 0.0f);
    QVERIFY(mesh.simplifyError <= collisionbake::MAX_SIMPLIFY_ERROR);
    QVERIFY(mesh.simplifyError < alone.simplifyError);
    // and a limit under that distance refuses, although the same number would pass as a share of the ground
    const float tight = alone.simplifyError * 0.05f;    // of 1 km: half the distance the ground needed
    QVERIFY(!collisionbake::bakeCollisionModel(*ground, minimum, maximum, mesh, error, tight));
    QCOMPARE(error, QString(collisionbake::TOO_DETAILED));
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList arguments = app.arguments();
    const int at = arguments.indexOf("--bake");
    if (at >= 0) {
        if (arguments.size() < at + 3) {
            fprintf(stderr, "usage: --bake <model file> <folder>\n");
            return 1;
        }
        registerReaders();
        return bakeTool(arguments[at + 1], arguments[at + 2]);
    }
    CollisionBakeTests tests;
    return QTest::qExec(&tests, argc, argv);
}
