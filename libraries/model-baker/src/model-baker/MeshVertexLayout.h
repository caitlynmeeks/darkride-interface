//
//  MeshVertexLayout.h
//  libraries/model-baker/src/model-baker
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The vertex format of a model's mesh, decided in ONE place: BuildGraphicsMeshTask calls it for every mesh it
//  builds, and the pipeline build-ahead's fixed trio (entry 57; render-utils, BuildPipelinesAhead) calls it for
//  the format of a plain static mesh, so the two cannot drift apart. Plain values in, a gpu format out: nothing
//  here reads a file, a mesh or a world.
//
#ifndef hifi_baker_MeshVertexLayout_h
#define hifi_baker_MeshVertexLayout_h

#include <gpu/Format.h>
#include <gpu/Stream.h>
#include <hfm/HFM.h>

namespace baker {

// the elements of a model mesh's vertex attributes
inline gpu::Element meshPositionElement() { return gpu::Element(gpu::VEC3, gpu::FLOAT, gpu::XYZ); }
// (normal and tangent are always there together, each packed in one word)
inline gpu::Element meshNormalElement() { return HFM_NORMAL_ELEMENT; }
inline gpu::Element meshColorElement() { return HFM_COLOR_ELEMENT; }
// (texture coordinates are stored in 2 half floats)
inline gpu::Element meshTexCoordElement() { return gpu::Element(gpu::VEC2, gpu::HALF, gpu::UV); }
// (4 skinning clusters: the indices are uint8, uint16 with 255 deformers or more; the weights normalized 16 bits)
inline gpu::Element meshClusterIndexElement(bool wide) {
    return wide ? gpu::Element(gpu::VEC4, gpu::UINT16, gpu::XYZW) : gpu::Element(gpu::VEC4, gpu::UINT8, gpu::XYZW);
}
inline gpu::Element meshClusterWeightElement() { return gpu::Element(gpu::VEC4, gpu::NUINT16, gpu::XYZW); }

// which attributes a mesh has
struct MeshVertexContent {
    bool positions { true };
    bool normals { false };            // normals AND tangents (a mesh with normals always carries both)
    bool colors { false };
    bool texCoords { false };
    bool texCoords1 { false };         // a second set of its own (without one, TEXCOORD1 reads the first set)
    bool clusterIndices { false };
    bool clusterWeights { false };
    bool wideClusterIndices { false };
};

// Sets the attributes of `content` on `format`, all interleaved in channel 0 in this order: position, normal,
// tangent, colour, texture coordinates 0, 1, cluster indices, cluster weights. Returns one vertex's size, the
// channel's stride.
gpu::Offset setMeshVertexFormat(gpu::Stream::Format& format, const MeshVertexContent& content);

// The format of a plain static mesh: positions, normals (and tangents) and one set of texture coordinates, no
// colours, no skinning. What the interface's own overlay models and most world models have. `stride` gets the
// size of one vertex. A new object each call.
gpu::Stream::FormatPointer plainStaticMeshFormat(gpu::Offset& stride);

}

#endif // hifi_baker_MeshVertexLayout_h
