//
//  CollisionFileTests.cpp
//  tests/collision-file/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "CollisionFileTests.h"

#include <cmath>
#include <cstring>
#include <limits>

#include <QtCore/QCryptographicHash>
#include <QtCore/QtEndian>

#include <hfm/CollisionFile.h>

QTEST_GUILESS_MAIN(CollisionFileTests)

using namespace hfm;
using collisionfile::ReadResult;

namespace {
    // a unit square of two triangles standing in the unit box
    CollisionMesh square() {
        CollisionMesh mesh;
        mesh.points = { { 0.0f, 0.5f, 0.0f }, { 1.0f, 0.5f, 0.0f }, { 1.0f, 0.5f, 1.0f }, { 0.0f, 0.5f, 1.0f } };
        mesh.indices = { 0, 1, 2, 0, 2, 3 };
        mesh.sourceMinimum = glm::vec3(-2.0f, 0.0f, -3.0f);
        mesh.sourceMaximum = glm::vec3(2.0f, 0.1f, 3.0f);
        mesh.simplifyError = 0.0f;
        mesh.bakeVersion = 7;
        return mesh;
    }
    QByteArray goodFile() {
        ReadResult result;
        QByteArray bytes = collisionfile::write(square(), &result);
        Q_ASSERT(result == ReadResult::Ok);
        return bytes;
    }
    void putU32(QByteArray& bytes, int offset, quint32 value) {
        qToLittleEndian<quint32>(value, reinterpret_cast<uchar*>(bytes.data() + offset));
    }
    void putF32(QByteArray& bytes, int offset, float value) {
        quint32 bits;
        memcpy(&bits, &value, sizeof(bits));
        putU32(bytes, offset, bits);
    }
    ReadResult readOf(const QByteArray& bytes) {
        CollisionMesh mesh;
        mesh.bakeVersion = 12345;   // a refused file leaves the mesh as it was
        const ReadResult result = collisionfile::read(bytes, mesh);
        if (result != ReadResult::Ok) {
            Q_ASSERT(mesh.bakeVersion == 12345 && mesh.points.empty());
        }
        return result;
    }
    const int POINTS = 72;
    const int INDICES = 72 + 4 * 12;
}

void CollisionFileTests::writtenFileReadsBackTheSame() {
    const CollisionMesh written = square();
    const QByteArray bytes = collisionfile::write(written);
    QVERIFY(!bytes.isEmpty());
    CollisionMesh read;
    QCOMPARE(collisionfile::read(bytes, read), ReadResult::Ok);
    QCOMPARE(read.points.size(), written.points.size());
    for (size_t i = 0; i < read.points.size(); ++i) {
        QVERIFY(read.points[i] == written.points[i]);
    }
    QVERIFY(read.indices == written.indices);
    QVERIFY(read.sourceMinimum == written.sourceMinimum);
    QVERIFY(read.sourceMaximum == written.sourceMaximum);
    QCOMPARE(read.bakeVersion, written.bakeVersion);
    QCOMPARE(read.simplifyError, written.simplifyError);
    QCOMPARE(read.numTriangles(), (size_t)2);
}

void CollisionFileTests::lengthIsHeaderPlusTwelveAPointPlusTwelveATriangle() {
    QCOMPARE(goodFile().size(), 72 + 12 * 4 + 12 * 2);
    QCOMPARE(goodFile().left(4), QByteArray("DRCM"));
}

void CollisionFileTests::weldJoinsSamePointsAndDropsFlatTrianglesAndUnusedPoints() {
    CollisionMesh mesh;
    // two triangles given with their own three points each (two of them shared), one flat triangle, one point unused
    mesh.points = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 1 },   { 0, 0, 0 }, { 1, 0, 1 }, { 0, 0, 1 },   { 0.5f, 0, 0.5f },
                    { 1, 0, 0 } };
    mesh.indices = { 0, 1, 2,   3, 4, 5,   1, 7, 2,   0, 1, 99 };
    QCOMPARE(collisionfile::weld(mesh), (size_t)2);
    QCOMPARE(mesh.points.size(), (size_t)4);
    QCOMPARE(mesh.indices.size(), (size_t)6);
    QVERIFY(mesh.indices[0] == mesh.indices[3]);    // the shared corner is one point now
    QVERIFY(mesh.indices[2] == mesh.indices[4]);
    QVERIFY(!collisionfile::write(mesh).isEmpty());
    // -0 and 0 are one place
    CollisionMesh zeros;
    zeros.points = { { 0.0f, 0, 0 }, { -0.0f, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 } };
    zeros.indices = { 0, 2, 3, 1, 2, 3 };
    QCOMPARE(collisionfile::weld(zeros), (size_t)2);
    QCOMPARE(zeros.points.size(), (size_t)3);
}

void CollisionFileTests::nameIsTheHashOfTheBytes() {
    const QByteArray bytes = goodFile();
    const QString name = collisionfile::fileName(bytes);
    QCOMPARE(name, QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) + ".collision");
    QString hash;
    QVERIFY(collisionfile::isFileName("/f/abc/collision/" + name, &hash));
    QCOMPARE(hash, name.left(64));
    QVERIFY(collisionfile::matchesName(bytes, "/collision/" + name));
    QByteArray other = bytes;
    other[80] = other[80] ^ 1;
    QVERIFY(!collisionfile::matchesName(other, "/collision/" + name));
    QVERIFY(!collisionfile::isFileName("/collision/road.collision"));
    QVERIFY(!collisionfile::isFileName("/collision/" + name.toUpper()));
    QVERIFY(!collisionfile::isFileName("/collision/" + name + ".fbx"));
    QVERIFY(!collisionfile::isFileName("/collision/x" + name));
    QVERIFY(!collisionfile::isFileName(name.left(64) + ".fbx"));
    QVERIFY(!collisionfile::isFileName(""));
}

void CollisionFileTests::refusesAFileShorterThanTheHeader() {
    QCOMPARE(readOf(QByteArray()), ReadResult::TooShort);
    QCOMPARE(readOf(goodFile().left(71)), ReadResult::TooShort);
    CollisionMesh mesh;
    QCOMPARE(collisionfile::read(nullptr, 1000, mesh), ReadResult::TooShort);
}

void CollisionFileTests::refusesAFileLongerThanTheLimit() {
    QByteArray bytes = goodFile();
    bytes.append(QByteArray((int)collisionfile::MAX_BYTES, '\0'));
    QCOMPARE(readOf(bytes), ReadResult::TooLong);
}

void CollisionFileTests::refusesAnotherKindOfFile() {
    QByteArray bytes = goodFile();
    bytes[0] = 'g';
    QCOMPARE(readOf(bytes), ReadResult::NotACollisionFile);
    QCOMPARE(readOf(QByteArray(200, 'A')), ReadResult::NotACollisionFile);
}

void CollisionFileTests::refusesAnUnknownVersion() {
    QByteArray bytes = goodFile();
    putU32(bytes, 4, 2);
    QCOMPARE(readOf(bytes), ReadResult::UnknownVersion);
    putU32(bytes, 4, 0);
    QCOMPARE(readOf(bytes), ReadResult::UnknownVersion);
}

void CollisionFileTests::refusesNoTriangles() {
    QByteArray bytes = goodFile();
    putU32(bytes, 16, 0);
    QCOMPARE(readOf(bytes), ReadResult::NoTriangles);
    bytes = goodFile();
    putU32(bytes, 12, 2);
    QCOMPARE(readOf(bytes), ReadResult::NoTriangles);
    CollisionMesh empty;
    ReadResult result = ReadResult::Ok;
    QVERIFY(collisionfile::write(empty, &result).isEmpty());
    QCOMPARE(result, ReadResult::NoTriangles);
}

void CollisionFileTests::refusesTooManyTriangles() {
    QByteArray bytes = goodFile();
    putU32(bytes, 16, collisionfile::MAX_TRIANGLES + 1);
    QCOMPARE(readOf(bytes), ReadResult::TooManyTriangles);
}

void CollisionFileTests::refusesMorePointsThanTrianglesCouldName() {
    QByteArray bytes = goodFile();
    putU32(bytes, 12, 7);   // two triangles name six points at most
    QCOMPARE(readOf(bytes), ReadResult::TooManyPoints);
}

void CollisionFileTests::refusesALengthThatIsNotWhatTheCountsGive() {
    QByteArray bytes = goodFile();
    bytes.append('\0');
    QCOMPARE(readOf(bytes), ReadResult::WrongLength);
    bytes = goodFile();
    bytes.chop(1);
    QCOMPARE(readOf(bytes), ReadResult::WrongLength);
    bytes = goodFile();
    putU32(bytes, 16, 3);   // one more triangle than the file holds
    QCOMPARE(readOf(bytes), ReadResult::WrongLength);
}

void CollisionFileTests::refusesCountsThatWouldWrapAThirtyTwoBitLength() {
    // counts whose byte length, taken in 32 bits, would come out as the file's real length
    QByteArray bytes = goodFile();
    putU32(bytes, 12, 0xFFFFFFFFu);
    putU32(bytes, 16, 0xFFFFFFFFu);
    QVERIFY(readOf(bytes) != ReadResult::Ok);
    bytes = goodFile();
    putU32(bytes, 12, 4 + 0x15555556u);     // 12 x that wraps to a little more than 12 x 4
    QVERIFY(readOf(bytes) != ReadResult::Ok);
    bytes = goodFile();
    putU32(bytes, 16, 2 + 0x15555556u);
    QCOMPARE(readOf(bytes), ReadResult::TooManyTriangles);
}

void CollisionFileTests::refusesHeaderNumbersThatCannotBeRight() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    QByteArray bytes = goodFile();
    putF32(bytes, 20, nan);
    QCOMPARE(readOf(bytes), ReadResult::BadHeaderNumber);
    bytes = goodFile();
    putF32(bytes, 20, -0.01f);
    QCOMPARE(readOf(bytes), ReadResult::BadHeaderNumber);
    bytes = goodFile();
    putF32(bytes, 20, 1.5f);
    QCOMPARE(readOf(bytes), ReadResult::BadHeaderNumber);
    for (int offset = 24; offset < 72; offset += 4) {
        bytes = goodFile();
        putF32(bytes, offset, nan);
        QCOMPARE(readOf(bytes), ReadResult::BadHeaderNumber);
        bytes = goodFile();
        putF32(bytes, offset, offset % 24 < 12 ? infinity : -infinity);
        QCOMPARE(readOf(bytes), ReadResult::BadHeaderNumber);
    }
    bytes = goodFile();
    putF32(bytes, 24, 5.0f);    // the model's smallest corner past its largest
    QCOMPARE(readOf(bytes), ReadResult::BadHeaderNumber);
    bytes = goodFile();
    putF32(bytes, 48, 1.5f);    // the points' smallest corner past their largest
    QCOMPARE(readOf(bytes), ReadResult::BadHeaderNumber);
}

void CollisionFileTests::refusesBoundsOutsideTheUnitBoxAndItsMargin() {
    QByteArray bytes = goodFile();
    putF32(bytes, 48, -1.5f);
    QCOMPARE(readOf(bytes), ReadResult::BoundsTooWide);
    bytes = goodFile();
    putF32(bytes, 60 + 8, 2.5f);
    QCOMPARE(readOf(bytes), ReadResult::BoundsTooWide);
    // inside the margin is read
    CollisionMesh mesh = square();
    mesh.points[0].x = -0.9f;
    mesh.points[2].z = 1.9f;
    QVERIFY(!collisionfile::write(mesh).isEmpty());
    mesh.points[2].z = 2.1f;
    ReadResult result = ReadResult::Ok;
    QVERIFY(collisionfile::write(mesh, &result).isEmpty());
    QCOMPARE(result, ReadResult::BoundsTooWide);
}

void CollisionFileTests::refusesAPointThatIsNotANumberOrOutsideTheBounds() {
    QByteArray bytes = goodFile();
    putF32(bytes, POINTS + 12 + 4, std::numeric_limits<float>::quiet_NaN());
    QCOMPARE(readOf(bytes), ReadResult::BadPoint);
    bytes = goodFile();
    putF32(bytes, POINTS + 24, std::numeric_limits<float>::infinity());
    QCOMPARE(readOf(bytes), ReadResult::BadPoint);
    bytes = goodFile();
    putF32(bytes, POINTS + 4, 0.75f);   // a number, but past the largest corner the header gives (y is 0.5 for all)
    QCOMPARE(readOf(bytes), ReadResult::BadPoint);
}

void CollisionFileTests::refusesAnIndexPastThePoints() {
    QByteArray bytes = goodFile();
    putU32(bytes, INDICES + 8, 4);
    QCOMPARE(readOf(bytes), ReadResult::BadIndex);
    bytes = goodFile();
    putU32(bytes, INDICES + 12, 0xFFFFFFFFu);
    QCOMPARE(readOf(bytes), ReadResult::BadIndex);
}

void CollisionFileTests::refusesATriangleNamingAPointTwice() {
    QByteArray bytes = goodFile();
    putU32(bytes, INDICES + 4, 0);
    QCOMPARE(readOf(bytes), ReadResult::FlatTriangle);
}

void CollisionFileTests::everyCutOfAGoodFileIsRefused() {
    const QByteArray bytes = goodFile();
    for (int length = 0; length < bytes.size(); ++length) {
        QVERIFY(readOf(bytes.left(length)) != ReadResult::Ok);
    }
}

void CollisionFileTests::everySingleByteChangeIsReadSafely() {
    // Not a proof, a sweep: each byte of a good file set to each of a few values. The reader must answer (Ok or a
    // refusal) without reading outside the file; what it accepts must hold together.
    const QByteArray good = goodFile();
    const uchar VALUES[] = { 0x00, 0x01, 0x7F, 0x80, 0xFF };
    int accepted = 0;
    for (int i = 0; i < good.size(); ++i) {
        for (uchar value : VALUES) {
            QByteArray bytes = good;
            bytes[i] = (char)value;
            CollisionMesh mesh;
            if (collisionfile::read(bytes, mesh) == ReadResult::Ok) {
                ++accepted;
                QVERIFY(mesh.points.size() >= 3 && mesh.indices.size() >= 3 && mesh.indices.size() % 3 == 0);
                for (uint32_t index : mesh.indices) {
                    QVERIFY(index < mesh.points.size());
                }
                for (const glm::vec3& point : mesh.points) {
                    QVERIFY(std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z));
                    QVERIFY(point.x >= -1.0f && point.x <= 2.0f && point.y >= -1.0f && point.y <= 2.0f && point.z >= -1.0f && point.z <= 2.0f);
                }
            }
        }
    }
    QVERIFY(accepted > 0);   // the unchanged values among them
}

void CollisionFileTests::headerAloneGivesWhatTheFileWasBakedFrom() {
    const QByteArray bytes = goodFile();
    const CollisionMesh written = square();
    // the whole file, and only its first 72 bytes: the same answer
    for (const QByteArray& given : { bytes, bytes.left((int)collisionfile::HEADER_BYTES) }) {
        collisionfile::Header header;
        QCOMPARE(collisionfile::readHeader(given, header), ReadResult::Ok);
        QCOMPARE(header.bakeVersion, (uint32_t)7);
        QCOMPARE(header.numPoints, (uint32_t)4);
        QCOMPARE(header.numTriangles, (uint32_t)2);
        QCOMPARE(header.simplifyError, 0.0f);
        QVERIFY(header.sourceMinimum == written.sourceMinimum);
        QVERIFY(header.sourceMaximum == written.sourceMaximum);
        QCOMPARE(header.fileBytes, (size_t)bytes.size());
    }
}

void CollisionFileTests::headerIsRefusedAsReadRefusesIt() {
    collisionfile::Header header;
    header.bakeVersion = 12345;   // a refused header leaves it as it was
    QCOMPARE(collisionfile::readHeader(nullptr, 1000, header), ReadResult::TooShort);
    QCOMPARE(collisionfile::readHeader(goodFile().left(71), header), ReadResult::TooShort);
    // every single-byte change of the header: the header alone is refused exactly when the whole file is refused for
    // its header, and a change read() takes is taken here too
    const QByteArray good = goodFile();
    for (int offset = 0; offset < (int)collisionfile::HEADER_BYTES; ++offset) {
        for (int value : { 0x00, 0x01, 0x7f, 0x80, 0xff }) {
            QByteArray bytes = good;
            if ((uchar)bytes[offset] == (uchar)value) {
                continue;
            }
            bytes[offset] = (char)value;
            CollisionMesh mesh;
            const ReadResult whole = collisionfile::read(bytes, mesh);
            const ReadResult alone = collisionfile::readHeader(bytes.left((int)collisionfile::HEADER_BYTES), header);
            // the checks only the whole file can fail: its length, and its points and triangles
            const bool wholeOnly = whole == ReadResult::WrongLength || whole == ReadResult::BadPoint ||
                                   whole == ReadResult::BadIndex || whole == ReadResult::FlatTriangle;
            if (wholeOnly) {
                // a changed count gives another length: the header alone may pass, or fail a later header check
                QVERIFY(alone == ReadResult::Ok || alone == ReadResult::BadHeaderNumber || alone == ReadResult::BoundsTooWide);
            } else {
                QCOMPARE(alone, whole);
            }
            if (alone != ReadResult::Ok) {
                QCOMPARE(header.bakeVersion, (uint32_t)12345);
            } else {
                header.bakeVersion = 12345;
            }
        }
    }
}
