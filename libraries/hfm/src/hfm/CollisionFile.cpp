//
//  CollisionFile.cpp
//  libraries/hfm/src/hfm
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "CollisionFile.h"

#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include <QtCore/QCryptographicHash>
#include <QtCore/QtEndian>

namespace hfm {
namespace collisionfile {

const char* const FILE_ENDING = ".collision";

namespace {
    const char MAGIC[4] = { 'D', 'R', 'C', 'M' };
    const int HASH_DIGITS = 64;

    uint32_t readU32(const char* at) {
        return qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(at));
    }
    float readF32(const char* at) {
        const uint32_t bits = readU32(at);
        float value;
        memcpy(&value, &bits, sizeof(value));
        return value;
    }
    glm::vec3 readVec3(const char* at) {
        return glm::vec3(readF32(at), readF32(at + 4), readF32(at + 8));
    }
    void writeU32(char* at, uint32_t value) {
        qToLittleEndian<quint32>(value, reinterpret_cast<uchar*>(at));
    }
    void writeF32(char* at, float value) {
        uint32_t bits;
        memcpy(&bits, &value, sizeof(bits));
        writeU32(at, bits);
    }
    void writeVec3(char* at, const glm::vec3& value) {
        writeF32(at, value.x);
        writeF32(at + 4, value.y);
        writeF32(at + 8, value.z);
    }
    bool isFinite(const glm::vec3& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    }
    bool isOrdered(const glm::vec3& minimum, const glm::vec3& maximum) {
        return minimum.x <= maximum.x && minimum.y <= maximum.y && minimum.z <= maximum.z;
    }
    bool isWithin(const glm::vec3& value, const glm::vec3& minimum, const glm::vec3& maximum) {
        return value.x >= minimum.x && value.y >= minimum.y && value.z >= minimum.z &&
               value.x <= maximum.x && value.y <= maximum.y && value.z <= maximum.z;
    }
}

const char* describe(ReadResult result) {
    switch (result) {
        case ReadResult::Ok: return "read";
        case ReadResult::TooShort: return "shorter than a collision file's header";
        case ReadResult::TooLong: return "longer than a collision file may be";
        case ReadResult::NotACollisionFile: return "not a collision file";
        case ReadResult::UnknownVersion: return "a collision file of a version this build does not read";
        case ReadResult::NoTriangles: return "no triangle in it";
        case ReadResult::TooManyTriangles: return "more triangles than a collision file may hold";
        case ReadResult::TooManyPoints: return "more points than its triangles could name";
        case ReadResult::WrongLength: return "its length is not what its counts give";
        case ReadResult::BadHeaderNumber: return "a number of its header cannot be right";
        case ReadResult::BoundsTooWide: return "its points reach too far outside the model's box";
        case ReadResult::BadPoint: return "a point that is not a number, or outside the box its header gives";
        case ReadResult::BadIndex: return "a triangle names a point the file does not have";
        case ReadResult::FlatTriangle: return "a triangle names the same point twice";
    }
    return "unknown";
}

namespace {
    // The header's checks, in read()'s order. fileSize is the whole file's length when the caller holds the whole
    // file, null when it holds only the header.
    ReadResult parseHeader(const char* data, size_t size, const uint64_t* fileSize, Header& header,
                           glm::vec3& minimum, glm::vec3& maximum) {
        if (!data || size < HEADER_BYTES) {
            return ReadResult::TooShort;
        }
        if (fileSize && *fileSize > MAX_BYTES) {
            return ReadResult::TooLong;
        }
        if (memcmp(data, MAGIC, sizeof(MAGIC)) != 0) {
            return ReadResult::NotACollisionFile;
        }
        if (readU32(data + 4) != LAYOUT_VERSION) {
            return ReadResult::UnknownVersion;
        }
        const uint32_t bakeVersion = readU32(data + 8);
        const uint64_t numPoints = readU32(data + 12);
        const uint64_t numTriangles = readU32(data + 16);
        if (numTriangles < 1 || numPoints < 3) {
            return ReadResult::NoTriangles;
        }
        if (numTriangles > MAX_TRIANGLES) {
            return ReadResult::TooManyTriangles;
        }
        if (numPoints > 3 * numTriangles) {
            return ReadResult::TooManyPoints;
        }
        // 64 bits: the counts are checked above, so this cannot wrap
        const uint64_t expected = (uint64_t)HEADER_BYTES + (uint64_t)BYTES_PER_POINT * numPoints + (uint64_t)BYTES_PER_TRIANGLE * numTriangles;
        if (fileSize && expected != *fileSize) {
            return ReadResult::WrongLength;
        }
        const float simplifyError = readF32(data + 20);
        const glm::vec3 sourceMinimum = readVec3(data + 24);
        const glm::vec3 sourceMaximum = readVec3(data + 36);
        minimum = readVec3(data + 48);
        maximum = readVec3(data + 60);
        if (!std::isfinite(simplifyError) || simplifyError < 0.0f || simplifyError > 1.0f ||
            !isFinite(sourceMinimum) || !isFinite(sourceMaximum) || !isOrdered(sourceMinimum, sourceMaximum) ||
            !isFinite(minimum) || !isFinite(maximum) || !isOrdered(minimum, maximum)) {
            return ReadResult::BadHeaderNumber;
        }
        if (!isWithin(minimum, glm::vec3(-UNIT_SPACE_MARGIN), glm::vec3(1.0f + UNIT_SPACE_MARGIN)) ||
            !isWithin(maximum, glm::vec3(-UNIT_SPACE_MARGIN), glm::vec3(1.0f + UNIT_SPACE_MARGIN))) {
            return ReadResult::BoundsTooWide;
        }
        header.bakeVersion = bakeVersion;
        header.numPoints = (uint32_t)numPoints;
        header.numTriangles = (uint32_t)numTriangles;
        header.simplifyError = simplifyError;
        header.sourceMinimum = sourceMinimum;
        header.sourceMaximum = sourceMaximum;
        header.fileBytes = (size_t)expected;
        return ReadResult::Ok;
    }
}

ReadResult readHeader(const char* data, size_t size, Header& header) {
    Header result;
    glm::vec3 minimum, maximum;
    const ReadResult parsed = parseHeader(data, size, nullptr, result, minimum, maximum);
    if (parsed == ReadResult::Ok) {
        header = result;
    }
    return parsed;
}

ReadResult read(const char* data, size_t size, CollisionMesh& mesh) {
    Header header;
    glm::vec3 minimum, maximum;
    const uint64_t fileSize = (uint64_t)size;
    const ReadResult parsed = parseHeader(data, size, &fileSize, header, minimum, maximum);
    if (parsed != ReadResult::Ok) {
        return parsed;
    }
    const uint64_t numPoints = header.numPoints;
    const uint64_t numTriangles = header.numTriangles;

    // The points and the triangles are checked where they lie; memory is taken only for a file that passes.
    const char* pointData = data + HEADER_BYTES;
    for (uint64_t i = 0; i < numPoints; ++i) {
        const glm::vec3 point = readVec3(pointData + BYTES_PER_POINT * i);
        if (!isFinite(point) || !isWithin(point, minimum, maximum)) {
            return ReadResult::BadPoint;
        }
    }
    const char* indexData = pointData + BYTES_PER_POINT * numPoints;
    for (uint64_t i = 0; i < numTriangles; ++i) {
        const char* at = indexData + BYTES_PER_TRIANGLE * i;
        const uint32_t a = readU32(at);
        const uint32_t b = readU32(at + 4);
        const uint32_t c = readU32(at + 8);
        if (a >= numPoints || b >= numPoints || c >= numPoints) {
            return ReadResult::BadIndex;
        }
        if (a == b || b == c || a == c) {
            return ReadResult::FlatTriangle;
        }
    }

    CollisionMesh result;
    result.bakeVersion = header.bakeVersion;
    result.simplifyError = header.simplifyError;
    result.sourceMinimum = header.sourceMinimum;
    result.sourceMaximum = header.sourceMaximum;
    result.points.resize((size_t)numPoints);
    for (size_t i = 0; i < (size_t)numPoints; ++i) {
        result.points[i] = readVec3(pointData + BYTES_PER_POINT * i);
    }
    result.indices.resize((size_t)numTriangles * 3);
    for (size_t i = 0; i < result.indices.size(); ++i) {
        result.indices[i] = readU32(indexData + 4 * i);
    }
    mesh = std::move(result);
    return ReadResult::Ok;
}

size_t weld(CollisionMesh& mesh) {
    struct Key {
        std::array<uint32_t, 3> bits;
        bool operator==(const Key& other) const { return bits == other.bits; }
    };
    struct KeyHash {
        size_t operator()(const Key& key) const {
            uint64_t hash = 1469598103934665603ULL;
            for (uint32_t part : key.bits) {
                hash = (hash ^ part) * 1099511628211ULL;
            }
            return (size_t)hash;
        }
    };
    auto keyOf = [](const glm::vec3& point) {
        Key key;
        // -0 and 0 are the same place
        const glm::vec3 clean = point + glm::vec3(0.0f);
        memcpy(key.bits.data(), &clean, sizeof(float) * 3);
        return key;
    };

    const size_t numTriangles = mesh.indices.size() / 3;
    std::unordered_map<Key, uint32_t, KeyHash> seen;
    seen.reserve(mesh.points.size());
    std::vector<glm::vec3> points;
    std::vector<uint32_t> indices;
    indices.reserve(numTriangles * 3);
    auto place = [&](uint32_t index) {
        const glm::vec3& point = mesh.points[index];
        auto inserted = seen.emplace(keyOf(point), (uint32_t)points.size());
        if (inserted.second) {
            points.push_back(point);
        }
        return inserted.first->second;
    };
    for (size_t i = 0; i < numTriangles; ++i) {
        const uint32_t a = mesh.indices[3 * i];
        const uint32_t b = mesh.indices[3 * i + 1];
        const uint32_t c = mesh.indices[3 * i + 2];
        if (a >= mesh.points.size() || b >= mesh.points.size() || c >= mesh.points.size()) {
            continue;
        }
        const glm::vec3& pa = mesh.points[a];
        const glm::vec3& pb = mesh.points[b];
        const glm::vec3& pc = mesh.points[c];
        if (!isFinite(pa) || !isFinite(pb) || !isFinite(pc)) {
            continue;
        }
        // the same place twice: no triangle (decided before a point is kept, so no point is left without one)
        if (keyOf(pa) == keyOf(pb) || keyOf(pb) == keyOf(pc) || keyOf(pa) == keyOf(pc)) {
            continue;
        }
        indices.push_back(place(a));
        indices.push_back(place(b));
        indices.push_back(place(c));
    }
    mesh.points = std::move(points);
    mesh.indices = std::move(indices);
    return mesh.indices.size() / 3;
}

QByteArray write(const CollisionMesh& mesh, ReadResult* result) {
    auto answer = [&](ReadResult value) {
        if (result) {
            *result = value;
        }
        return QByteArray();
    };
    const uint64_t numPoints = mesh.points.size();
    const uint64_t numTriangles = mesh.indices.size() / 3;
    if (numTriangles < 1 || numPoints < 3 || mesh.indices.size() % 3 != 0) {
        return answer(ReadResult::NoTriangles);
    }
    if (numTriangles > MAX_TRIANGLES) {
        return answer(ReadResult::TooManyTriangles);
    }
    if (numPoints > 3 * numTriangles) {
        return answer(ReadResult::TooManyPoints);
    }
    glm::vec3 minimum = mesh.points[0];
    glm::vec3 maximum = mesh.points[0];
    for (const glm::vec3& point : mesh.points) {
        minimum = glm::min(minimum, point);
        maximum = glm::max(maximum, point);
    }
    const size_t size = HEADER_BYTES + BYTES_PER_POINT * (size_t)numPoints + BYTES_PER_TRIANGLE * (size_t)numTriangles;
    QByteArray bytes((int)size, '\0');
    char* data = bytes.data();
    memcpy(data, MAGIC, sizeof(MAGIC));
    writeU32(data + 4, LAYOUT_VERSION);
    writeU32(data + 8, mesh.bakeVersion);
    writeU32(data + 12, (uint32_t)numPoints);
    writeU32(data + 16, (uint32_t)numTriangles);
    writeF32(data + 20, mesh.simplifyError);
    writeVec3(data + 24, mesh.sourceMinimum);
    writeVec3(data + 36, mesh.sourceMaximum);
    writeVec3(data + 48, minimum);
    writeVec3(data + 60, maximum);
    char* at = data + HEADER_BYTES;
    for (const glm::vec3& point : mesh.points) {
        writeVec3(at, point);
        at += BYTES_PER_POINT;
    }
    for (uint32_t index : mesh.indices) {
        writeU32(at, index);
        at += 4;
    }
    // what is given out is what the reader takes
    CollisionMesh check;
    const ReadResult readBack = read(bytes, check);
    if (result) {
        *result = readBack;
    }
    return readBack == ReadResult::Ok ? bytes : QByteArray();
}

QString fileName(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) + FILE_ENDING;
}

bool isFileName(const QString& path, QString* hash) {
    const QString name = path.mid(path.lastIndexOf('/') + 1);
    const int endingLength = (int)strlen(FILE_ENDING);
    if (name.size() != HASH_DIGITS + endingLength || !name.endsWith(FILE_ENDING)) {
        return false;
    }
    for (int i = 0; i < HASH_DIGITS; ++i) {
        const ushort c = name.at(i).unicode();
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    if (hash) {
        *hash = name.left(HASH_DIGITS);
    }
    return true;
}

bool matchesName(const QByteArray& bytes, const QString& path) {
    QString hash;
    return isFileName(path, &hash) && fileName(bytes).left(HASH_DIGITS) == hash;
}

}   // namespace collisionfile
}   // namespace hfm
