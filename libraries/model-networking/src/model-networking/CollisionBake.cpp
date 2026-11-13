//
//  CollisionBake.cpp
//  libraries/model-networking/src/model-networking
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "CollisionBake.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/component_wise.hpp>

#include <AnimPose.h>
#include <AnimSkeleton.h>
#include <Extents.h>
#include <hfm/HFMModelMath.h>
#include <model-baker/SimplifyCollisionMesh.h>

namespace collisionbake {

void prepare(hfm::Model& model) {
    std::vector<hfm::TriangleListMesh> triangleListMeshes;
    triangleListMeshes.reserve(model.meshes.size());
    for (auto& mesh : model.meshes) {
        if (mesh.triangleListMesh.vertices.empty()) {
            mesh.triangleListMesh = hfm::generateTriangleListMesh(std::vector<glm::vec3>(mesh.vertices.begin(), mesh.vertices.end()), mesh.parts);
        }
        triangleListMeshes.push_back(mesh.triangleListMesh);
    }
    for (auto& shape : model.shapes) {
        if (!shape.transformedExtents.isValid()) {
            hfm::calculateExtentsForShape(shape, triangleListMeshes, model.joints);
        }
    }
    if (!model.meshExtents.isValid()) {
        hfm::calculateExtentsForModel(model.meshExtents, model.shapes);
    }
}

const char* const TOO_DETAILED = "Too detailed to drive on: choose a simpler Collision Model";

float simplifyErrorForSize(float largestDimension) {
    if (!(largestDimension > 0.0f)) {
        return 0.0f;
    }
    return glm::min(MAX_SIMPLIFY_ERROR, MAX_SIMPLIFY_DISTANCE / largestDimension);
}

bool sourceExtents(const hfm::Model& model, glm::vec3& minimum, glm::vec3& maximum) {
    Extents meshExtents = model.meshExtents;
    if (!meshExtents.isValid()) {
        hfm::calculateExtentsForModel(meshExtents, model.shapes);
    }
    if (!meshExtents.isValid()) {
        return false;
    }
    const glm::vec3 one = glm::vec3(model.offset * glm::vec4(meshExtents.minimum, 1.0f));
    const glm::vec3 other = glm::vec3(model.offset * glm::vec4(meshExtents.maximum, 1.0f));
    minimum = glm::min(one, other);
    maximum = glm::max(one, other);
    return true;
}

namespace {
    // model's triangles in the unit space cut from the corners minimum and maximum
    bool bakeInto(const hfm::Model& model, const glm::vec3& minimum, const glm::vec3& maximum, uint32_t bakeVersion,
                  const char* outsideWords, hfm::CollisionMesh& mesh, QString& error, float maxSimplifyError);
}

bool bake(const hfm::Model& model, hfm::CollisionMesh& mesh, QString& error, float maxSimplifyError) {
    Extents meshExtents = model.meshExtents;
    if (!meshExtents.isValid()) {
        hfm::calculateExtentsForModel(meshExtents, model.shapes);
    }
    if (!meshExtents.isValid()) {
        error = "The model has no mesh.";
        return false;
    }

    // The unit space: the app fits the model's mesh extents (under the model's own offset) to the entity's
    // dimensions; here they are fitted to a box of side 1 with its smallest corner at the origin.
    const glm::vec3 minimum = glm::vec3(model.offset * glm::vec4(meshExtents.minimum, 1.0f));
    const glm::vec3 maximum = glm::vec3(model.offset * glm::vec4(meshExtents.maximum, 1.0f));
    return bakeInto(model, minimum, maximum, BAKE_VERSION, "Part of the model lies far outside its own bounds.", mesh, error,
                    maxSimplifyError);
}

bool bakeCollisionModel(const hfm::Model& collisionModel, const glm::vec3& visibleMinimum, const glm::vec3& visibleMaximum,
                        hfm::CollisionMesh& mesh, QString& error, float maxSimplifyError) {
    if (!glm::all(glm::lessThanEqual(visibleMinimum, visibleMaximum)) ||
        glm::any(glm::isnan(visibleMinimum)) || glm::any(glm::isinf(visibleMinimum)) ||
        glm::any(glm::isnan(visibleMaximum)) || glm::any(glm::isinf(visibleMaximum))) {
        error = "The model has no mesh.";
        return false;
    }
    return bakeInto(collisionModel, visibleMinimum, visibleMaximum, BAKE_VERSION | FROM_COLLISION_MODEL,
                    "Part of its Collision Model lies far outside the model: check that the two line up.", mesh, error, maxSimplifyError);
}

namespace {
bool bakeInto(const hfm::Model& model, const glm::vec3& minimum, const glm::vec3& maximum, uint32_t bakeVersion,
              const char* outsideWords, hfm::CollisionMesh& mesh, QString& error, float maxSimplifyError) {
    const glm::vec3 MIN_MESH_DIMENSIONS { 1.0e-6f };
    const glm::vec3 meshDimensions = glm::max(maximum - minimum, MIN_MESH_DIMENSIONS);
    // The fit is applied to the finished points, as one matrix after the joints': it stretches each axis by its own
    // amount, and a pose (one turn, one scale, one move) cannot carry such a stretch in front of a joint's turn.
    const glm::mat4 toUnitSpace = glm::scale(glm::mat4(1.0f), glm::vec3(1.0f) / meshDimensions) * glm::translate(glm::mat4(1.0f), -minimum);
    const AnimPose geometryOffset(model.offset);

    // the joints at rest, from the file's own default poses: never a pose the model happens to be shown in
    std::vector<glm::mat4> jointTransforms;
    {
        AnimSkeleton skeleton(model);
        const int numJoints = skeleton.getNumJoints();
        std::vector<AnimPose> absolutePoses((size_t)numJoints);
        jointTransforms.resize((size_t)numJoints);
        for (int i = 0; i < numJoints; ++i) {
            const int parentIndex = skeleton.getParentIndex(i);
            if (parentIndex >= 0 && parentIndex < i) {
                absolutePoses[i] = absolutePoses[parentIndex] * skeleton.getRelativeDefaultPose(i);
            } else {
                absolutePoses[i] = geometryOffset * skeleton.getRelativeDefaultPose(i);
            }
            jointTransforms[i] = (glm::mat4)absolutePoses[i];
        }
    }

    std::vector<glm::vec3> points;
    std::vector<int32_t> indices;
    const hfm::StaticMeshPointsResult collected = hfm::collectStaticMeshPoints(model, jointTransforms, toUnitSpace, points, indices, true);
    if (collected == hfm::StaticMeshPointsResult::TooManyInstances) {
        error = "The model has too many separate meshes.";
        return false;
    }
    if (collected == hfm::StaticMeshPointsResult::TooManyVertices) {
        error = "The model has too many vertices.";
        return false;
    }

    hfm::CollisionMesh result;
    result.bakeVersion = bakeVersion;
    result.sourceMinimum = glm::min(minimum, maximum);
    result.sourceMaximum = glm::max(minimum, maximum);
    result.points = std::move(points);
    result.indices.assign(indices.begin(), indices.end());
    if (hfm::collisionfile::weld(result) < 1) {
        error = "The model has no triangles.";
        return false;
    }
    if (result.numTriangles() > hfm::collisionfile::MAX_TRIANGLES) {
        // refused before anything is taken for the simplifier
        if (result.numTriangles() > MAX_SIMPLIFY_INPUT_TRIANGLES) {
            error = TOO_DETAILED;
            return false;
        }
        // The simplifier measures in the model's true proportions, not in the unit space's (each axis stretched by
        // its own amount). It moves no point, so the unit-space points stay and only the triangles change.
        std::vector<glm::vec3> modelPoints(result.points.size());
        for (size_t i = 0; i < modelPoints.size(); ++i) {
            modelPoints[i] = result.points[i] * meshDimensions;
        }
        const float allowed = glm::clamp(maxSimplifyError, 0.0f, MAX_SIMPLIFY_ERROR);
        // The share asked and the share written are of the box the unit space was cut from (the model the entity
        // shows): the same distance whichever model the triangles came from. The simplifier counts in shares of its
        // own points' largest extent, which for a Collision Model is another length.
        float toPointsShare = 1.0f;
        if (bakeVersion & FROM_COLLISION_MODEL) {
            glm::vec3 low = modelPoints[0], high = modelPoints[0];
            for (const glm::vec3& point : modelPoints) {
                low = glm::min(low, point);
                high = glm::max(high, point);
            }
            const float pointsExtent = glm::compMax(high - low);
            const float boxExtent = glm::compMax(meshDimensions);
            if (pointsExtent > 0.0f && boxExtent > 0.0f) {
                toPointsShare = boxExtent / pointsExtent;
            }
        }
        float made = 0.0f;
        if (!baker::simplifyCollisionMesh(modelPoints, result.indices, hfm::collisionfile::MAX_TRIANGLES, allowed * toPointsShare, made)) {
            error = TOO_DETAILED;
            return false;
        }
        result.simplifyError = glm::min(made / toPointsShare, allowed);
        // the points no triangle names any more go
        if (hfm::collisionfile::weld(result) < 1) {
            error = "The model has no triangles.";
            return false;
        }
    }
    const glm::vec3 lowest(-hfm::collisionfile::UNIT_SPACE_MARGIN);
    const glm::vec3 highest(1.0f + hfm::collisionfile::UNIT_SPACE_MARGIN);
    for (const glm::vec3& point : result.points) {
        if (glm::any(glm::lessThan(point, lowest)) || glm::any(glm::greaterThan(point, highest))) {
            error = outsideWords;
            return false;
        }
    }
    mesh = std::move(result);
    return true;
}
}   // namespace

}
