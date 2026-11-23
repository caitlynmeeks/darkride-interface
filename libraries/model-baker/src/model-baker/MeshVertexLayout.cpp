//
//  MeshVertexLayout.cpp
//  libraries/model-baker/src/model-baker
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See MeshVertexLayout.h. The order and the offsets are BuildGraphicsMeshTask's, moved here unchanged.
//
#include "MeshVertexLayout.h"

gpu::Offset baker::setMeshVertexFormat(gpu::Stream::Format& format, const MeshVertexContent& content) {
    const gpu::uint8 channel = 0;
    gpu::Offset offset = 0;
    if (content.positions) {
        format.setAttribute(gpu::Stream::POSITION, channel, meshPositionElement(), offset);
        offset += meshPositionElement().getSize();
    }
    if (content.normals) {
        format.setAttribute(gpu::Stream::NORMAL, channel, meshNormalElement(), offset);
        offset += meshNormalElement().getSize();
        format.setAttribute(gpu::Stream::TANGENT, channel, meshNormalElement(), offset);
        offset += meshNormalElement().getSize();
    }
    if (content.colors) {
        format.setAttribute(gpu::Stream::COLOR, channel, meshColorElement(), offset);
        offset += meshColorElement().getSize();
    }
    if (content.texCoords) {
        format.setAttribute(gpu::Stream::TEXCOORD, channel, meshTexCoordElement(), offset);
        offset += meshTexCoordElement().getSize();
    }
    if (content.texCoords1) {
        format.setAttribute(gpu::Stream::TEXCOORD1, channel, meshTexCoordElement(), offset);
        offset += meshTexCoordElement().getSize();
    } else if (content.texCoords) {
        // no second set: TEXCOORD1 reads the first one
        format.setAttribute(gpu::Stream::TEXCOORD1, channel, meshTexCoordElement(), offset - meshTexCoordElement().getSize());
    }
    if (content.clusterIndices) {
        const gpu::Element element = meshClusterIndexElement(content.wideClusterIndices);
        format.setAttribute(gpu::Stream::SKIN_CLUSTER_INDEX, channel, element, offset);
        offset += element.getSize();
    }
    if (content.clusterWeights) {
        format.setAttribute(gpu::Stream::SKIN_CLUSTER_WEIGHT, channel, meshClusterWeightElement(), offset);
        offset += meshClusterWeightElement().getSize();
    }
    return offset;
}

gpu::Stream::FormatPointer baker::plainStaticMeshFormat(gpu::Offset& stride) {
    MeshVertexContent content;
    content.normals = true;
    content.texCoords = true;
    auto format = std::make_shared<gpu::Stream::Format>();
    stride = setMeshVertexFormat(*format, content);
    return format;
}
