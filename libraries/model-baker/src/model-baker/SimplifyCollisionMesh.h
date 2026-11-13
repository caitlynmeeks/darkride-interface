//
//  SimplifyCollisionMesh.h
//  libraries/model-baker/src/model-baker
//
//  Brings a collision mesh's triangles under a count, with the surface kept within a stated distance of the full one.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_baker_SimplifyCollisionMesh_h
#define hifi_baker_SimplifyCollisionMesh_h

#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace baker {

// Simplifies the triangles (three indices each, into points) to at most maxTriangles, moving the surface by no more
// than maxError, a share of the points' largest extent (0.001 = a thousandth of it). The points must be in the
// model's true proportions, and welded (points at the same place one point: the simplifier takes two points at
// one place for a seam and stops short). Points stay where they are: the triangles left name a subset of them. True with indices
// replaced and the error made in resultError (the same share) when the count was reached inside the limit; false,
// with indices as they were, when it was not: the surface's shape is never given up for the count.
bool simplifyCollisionMesh(const std::vector<glm::vec3>& points, std::vector<uint32_t>& indices, size_t maxTriangles,
                           float maxError, float& resultError);

}

#endif // hifi_baker_SimplifyCollisionMesh_h
