//
//  CollisionFile.h
//  libraries/hfm/src/hfm
//
//  The collision file of a Model entity: the triangles a vehicle meets, made once by the builder's app from the model
//  (or from a collision model the builder chose) and read by the physics server in place of the model itself. One
//  flat layout, little-endian, nothing compressed, no text, nothing that points at anything else:
//
//      offset  0  char[4]   "DRCM"
//              4  uint32    the layout's version (1)
//              8  uint32    the version of the function that made the points (bakeVersion)
//             12  uint32    the number of points, N
//             16  uint32    the number of triangles, T
//             20  float32   how far the surface may lie from the model's own, as a fraction of the model's largest
//                           side (0: the model's own triangles)
//             24  float32   x 3: the smallest corner of the model's mesh, in the model's own units
//             36  float32   x 3: its largest corner (the unit space below was cut from these two)
//             48  float32   x 3: the smallest corner of the points below
//             60  float32   x 3: their largest corner
//             72  float32   x 3 x N: the points, in the model's unit space: (0, 0, 0) is the smallest corner of the
//                           model's mesh and (1, 1, 1) its largest, so the entity's size never enters the file
//      72 + 12 N  uint32    x 3 x T: the triangles, three point numbers each
//
//  The file's length is exactly 72 + 12 N + 12 T bytes. Its name is the SHA-256 of its bytes, in hexadecimal, with
//  ".collision" after it, so an address names one content for ever.
//
//  read() takes nothing on trust: every length is checked in 64 bits before any memory is taken, and a file that
//  breaks any rule is refused whole.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_hfm_CollisionFile_h
#define hifi_hfm_CollisionFile_h

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include <QtCore/QByteArray>
#include <QtCore/QString>

namespace hfm {

struct CollisionMesh {
    std::vector<glm::vec3> points;      // in the model's unit space
    std::vector<uint32_t> indices;      // three to a triangle
    glm::vec3 sourceMinimum { 0.0f };   // the model's mesh extents the unit space was cut from
    glm::vec3 sourceMaximum { 0.0f };
    float simplifyError { 0.0f };
    uint32_t bakeVersion { 0 };

    size_t numTriangles() const { return indices.size() / 3; }
};

namespace collisionfile {

const uint32_t LAYOUT_VERSION = 1;
const size_t HEADER_BYTES = 72;
const size_t BYTES_PER_POINT = 12;
const size_t BYTES_PER_TRIANGLE = 12;
const uint32_t MAX_TRIANGLES = 200000;
const size_t MAX_BYTES = 8 * 1024 * 1024;
// how far outside the unit box a point may lie (a part of a model can reach past the box its extents were taken from)
const float UNIT_SPACE_MARGIN = 1.0f;
extern const char* const FILE_ENDING;   // ".collision"

enum class ReadResult {
    Ok,
    TooShort,           // shorter than the header
    TooLong,            // longer than MAX_BYTES
    NotACollisionFile,  // the first four bytes
    UnknownVersion,
    NoTriangles,        // T is 0, or N is under 3
    TooManyTriangles,   // T over MAX_TRIANGLES
    TooManyPoints,      // N over 3 T: points no triangle could name
    WrongLength,        // not exactly 72 + 12 N + 12 T bytes
    BadHeaderNumber,    // a number of the header that is not finite, an error under 0 or over 1, a smallest corner
                        // past its largest
    BoundsTooWide,      // the points' corners outside the unit box and its margin
    BadPoint,           // a point that is not finite, or outside the corners the header gives
    BadIndex,           // a triangle naming a point the file does not have
    FlatTriangle        // a triangle naming the same point twice
};
const char* describe(ReadResult result);

// Reads and checks a whole file. mesh is filled only when the result is Ok.
ReadResult read(const char* data, size_t size, CollisionMesh& mesh);
inline ReadResult read(const QByteArray& data, CollisionMesh& mesh) { return read(data.constData(), (size_t)data.size(), mesh); }

// What a file's first HEADER_BYTES say, for a caller that wants to know what a file was baked from without reading
// its points.
struct Header {
    uint32_t bakeVersion { 0 };
    uint32_t numPoints { 0 };
    uint32_t numTriangles { 0 };
    float simplifyError { 0.0f };
    glm::vec3 sourceMinimum { 0.0f };
    glm::vec3 sourceMaximum { 0.0f };
    size_t fileBytes { 0 };             // the length a whole file with these counts has
};

// Reads and checks the header alone, with every check read() makes on it but the file's length (data may be only the
// file's first HEADER_BYTES). header is filled only when the result is Ok. Ok here says nothing of the points and
// triangles: only read() does.
ReadResult readHeader(const char* data, size_t size, Header& header);
inline ReadResult readHeader(const QByteArray& data, Header& header) { return readHeader(data.constData(), (size_t)data.size(), header); }

// Makes the mesh fit to write: points that are the same become one, triangles that name a point twice go, points no
// triangle names go, and the points' corners are measured. Returns the number of triangles left.
size_t weld(CollisionMesh& mesh);

// The file for a welded mesh; empty when the mesh would not be read back (read() is run on the bytes before they are
// given), with the reason in result when asked for.
QByteArray write(const CollisionMesh& mesh, ReadResult* result = nullptr);

// "<64 hexadecimal digits>.collision" for these bytes
QString fileName(const QByteArray& bytes);
// true when the last part of the path has that form; the 64 digits (lower case) in hash when asked for
bool isFileName(const QString& path, QString* hash = nullptr);
// true when the bytes are the content their name promises
bool matchesName(const QByteArray& bytes, const QString& path);

}   // namespace collisionfile
}   // namespace hfm

#endif // hifi_hfm_CollisionFile_h
