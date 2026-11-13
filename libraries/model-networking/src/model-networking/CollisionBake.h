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
// bake. False when the model has no mesh.
bool sourceExtents(const hfm::Model& model, glm::vec3& minimum, glm::vec3& maximum);

// The largest share of the model's largest extent a simplified mesh may lie from the full one, unless the caller
// asks for less.
const float MAX_SIMPLIFY_ERROR = 0.001f;

// The words bake() gives when a model has more triangles than a collision file holds and cannot be brought under the
// count inside the error allowed.
extern const char* const TOO_DETAILED;

// The model's collision mesh, welded and fit to write. False with the reason in error (plain words, for the builder)
// when the model gives none. The model is only read; hold its shared pointer while this runs.
// A model of more triangles than a collision file holds (collisionfile::MAX_TRIANGLES) is simplified to that count,
// its surface kept within maxSimplifyError of the full one (a share of the model's largest extent, at most
// MAX_SIMPLIFY_ERROR whatever is asked); the error made is the mesh's simplifyError, 0 for a model that needed none.
// A caller that knows the entity's size passes the share a distance is at that size.
bool bake(const hfm::Model& model, hfm::CollisionMesh& mesh, QString& error, float maxSimplifyError = MAX_SIMPLIFY_ERROR);

}

#endif // hifi_CollisionBake_h
