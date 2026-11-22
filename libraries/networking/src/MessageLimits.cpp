//
//  MessageLimits.cpp
//  libraries/networking/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "MessageLimits.h"

#include <algorithm>

#include "Node.h"

MessageLimit MessageLimit::upTo(qint64 maxBytes, qint64 senderBytes) {
    MessageLimit limit;
    limit._maxBytes = std::max<qint64>(maxBytes, 0);
    limit._senderBytes = senderBytes;
    return limit;
}

MessageLimit MessageLimit::bySender(BySender bySender, qint64 senderBytes) {
    MessageLimit limit;
    limit._bySender = std::move(bySender);
    limit._senderBytes = senderBytes;
    return limit;
}

MessageLimit MessageLimit::fromAddress(std::function<HifiSockAddr()> trustedAddress, qint64 maxBytes) {
    return bySender([trustedAddress, maxBytes](const HifiSockAddr& senderAddress, const Node*) -> qint64 {
        auto address = trustedAddress();
        return !address.isNull() && senderAddress == address ? maxBytes : 0;
    });
}

MessageLimit MessageLimit::fromNodeType(NodeType_t nodeType, qint64 maxBytes, qint64 senderBytes) {
    return bySender([nodeType, maxBytes](const HifiSockAddr& senderAddress, const Node* node) -> qint64 {
        return node && node->getType() == nodeType && sentByNode(node, senderAddress) ? maxBytes : 0;
    }, senderBytes);
}

MessageLimit MessageLimit::fromNodeTypes(std::initializer_list<std::pair<NodeType_t, qint64>> maxBytesByType,
                                         qint64 senderBytes) {
    std::vector<std::pair<NodeType_t, qint64>> byType(maxBytesByType);
    return bySender([byType](const HifiSockAddr& senderAddress, const Node* node) -> qint64 {
        if (!node || !sentByNode(node, senderAddress)) {
            return 0;
        }
        for (auto& type : byType) {
            if (type.first == node->getType()) {
                return type.second;
            }
        }
        return 0;
    }, senderBytes);
}

MessageLimit MessageLimit::fromAssignmentClient(qint64 maxBytes) {
    return bySender([maxBytes](const HifiSockAddr& senderAddress, const Node* node) -> qint64 {
        return node && node->getType() != NodeType::Agent && sentByNode(node, senderAddress) ? maxBytes : 0;
    });
}

MessageLimit MessageLimit::fromAssetWriters(std::function<qint64()> fileSizeLimit) {
    auto limit = bySender([fileSizeLimit](const HifiSockAddr&, const Node* node) -> qint64 {
        return node && node->getCanWriteToAssetServer()
            ? fileSizeLimit() + message_limits::ASSET_UPLOAD_HEADER_BYTES : 0;
    });
    limit._senderExtraBytes = message_limits::ASSET_UPLOADS_BESIDE_ONE_BYTES;
    return limit;
}

bool sentByNode(const Node* node, const HifiSockAddr& senderAddress) {
    if (!node || senderAddress.isNull()) {
        return false;
    }
    auto active = node->getActiveSocket();
    return (active && *active == senderAddress) || node->getPublicSocket() == senderAddress ||
        node->getLocalSocket() == senderAddress;
}

qint64 MessageLimit::forSender(const HifiSockAddr& senderAddress, const Node* sourceNode, bool verifiedSource) const {
    if (_bySender) {
        return std::max<qint64>(_bySender(senderAddress, sourceNode), 0);
    }
    // a plain number is for verified nodes only: no verified sender, no big message
    return verifiedSource && sourceNode ? _maxBytes : 0;
}

qint64 MessageLimit::senderBudget(qint64 maxBytes) const {
    return std::max(_senderBytes, maxBytes + _senderExtraBytes);
}
