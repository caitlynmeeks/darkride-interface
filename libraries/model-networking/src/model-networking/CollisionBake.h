//
//  CollisionBake.h
//  libraries/model-networking/src/model-networking
//
//  Makes a model's collision mesh (hfm/CollisionFile.h): the triangles of the model at rest, each mesh under its
//  joint's default pose, in the model's unit space. They are the triangles an avatar collides with in the app
//  (RenderableModelEntityItem's static mesh), before the entity's size and registration point are applied.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CollisionBake_h
#define hifi_CollisionBake_h

#include <QtCore/QString>

#include <hfm/CollisionFile.h>
#include <hfm/HFM.h>

namespace collisionbake {

// Counts the function below: a change to what it gives for the same model raises it.
const uint32_t BAKE_VERSION = 1;

// A model read straight from its file (ModelLoader::load), made ready for bake(): its meshes' triangle lists and its
// extents, the two things of the model baker's pass the bake reads. A model the app has loaded has them already.
void prepare(hfm::Model& model);

// The corners bake() writes into a mesh as sourceMinimum and sourceMaximum (the model's mesh extents under its own
// offset): the same model gives the same two, so a collision file's header can be held against a model without a
// bake. False when the model has no mesh. A model that carries no extents of its own has them worked out here from
// every shape: call it on a worker thread for a model of any size.
bool sourceExtents(const hfm::Model& model, glm::vec3& minimum, glm::vec3& maximum);

// The largest share of the model's largest extent a simplified mesh may lie from the full one, whatever is asked.
// Alone it is no limit for a surface a vehicle drives on (a thousandth of a 2 km road is 2 m): a caller gives bake()
// the share from simplifyErrorForSize().
const float MAX_SIMPLIFY_ERROR = 0.001f;
// The largest distance, in metres at the entity's size, a simplified driving surface may lie from the full one.
const float MAX_SIMPLIFY_DISTANCE = 0.02f;
// The share to give bake() for an entity whose largest dimension is this many metres: MAX_SIMPLIFY_DISTANCE at that
// size, and never more than MAX_SIMPLIFY_ERROR.
float simplifyErrorForSize(float largestDimension);

// The most triangles a model may have for bake() to try simplifying it: the simplifier's working memory grows with
// what goes in (some hundreds of bytes a point), not with the count it aims for.
const size_t MAX_SIMPLIFY_INPUT_TRIANGLES = 2000000;

// The words bake() gives when a model has more triangles than a collision file holds and cannot be brought under the
// count inside the error allowed, or has too many to try.
extern const char* const TOO_DETAILED;

// The model's collision mesh, welded and fit to write. False with the reason in error (plain words, for the builder)
// when the model gives none. The model is only read; hold its shared pointer while this runs. Call it on a worker
// thread, never the main one.
// A model of more triangles than a collision file holds (collisionfile::MAX_TRIANGLES) is simplified to that count,
// its surface kept within maxSimplifyError of the full one (a share of the model's largest extent, at most
// MAX_SIMPLIFY_ERROR whatever is asked); the error made is the mesh's simplifyError, 0 for a model that needed none.
// There is no default: every caller says how far the surface may move (simplifyErrorForSize), or 0 for "not at all".
// Two machines may simplify the same model a little differently (their arithmetic picks other triangles), each inside
// the limit: compare two bakes of a simplified model within the error, never triangle for triangle.
bool bake(const hfm::Model& model, hfm::CollisionMesh& mesh, QString& error, float maxSimplifyError);

}

#endif // hifi_CollisionBake_h
