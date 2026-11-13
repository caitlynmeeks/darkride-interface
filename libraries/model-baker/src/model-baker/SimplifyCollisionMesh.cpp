//
//  SimplifyCollisionMesh.cpp
//  libraries/model-baker/src/model-baker
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SimplifyCollisionMesh.h"

#include <cmath>

#include <meshoptimizer.h>

namespace baker {

bool simplifyCollisionMesh(const std::vector<glm::vec3>& points, std::vector<uint32_t>& indices, size_t maxTriangles,
                           float maxError, float& resultError) {
    const size_t INDICES_PER_TRIANGLE = 3;
    if (indices.size() / INDICES_PER_TRIANGLE <= maxTriangles) {
        resultError = 0.0f;
        return true;
    }
    if (points.empty() || maxTriangles < 1 || !(maxError > 0.0f)) {
        return false;
    }
    // Positions only, the whole mesh at once (equal positions are joined by the simplifier itself), the error as a
    // share of the mesh's extent. Never the "sloppy" simplifier: it reaches any count by ignoring the surface.
    std::vector<uint32_t> simplified(indices.size());
    float error = 0.0f;
    const size_t count = meshopt_simplify(simplified.data(), indices.data(), indices.size(), &points[0].x, points.size(),
                                          sizeof(glm::vec3), maxTriangles * INDICES_PER_TRIANGLE, maxError, 0, &error);
    // it stops short of the count when the limit (or the mesh's topology) allows no more
    if (count < INDICES_PER_TRIANGLE || count / INDICES_PER_TRIANGLE > maxTriangles || !std::isfinite(error) || error > maxError) {
        return false;
    }
    simplified.resize(count);
    indices = std::move(simplified);
    resultError = error;
    return true;
}

}
