//
//  ClientTraitsHandler.cpp
//  libraries/avatars/src
//
//  Created by Stephen Birarda on 7/30/18.
//  Copyright 2018 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "ClientTraitsHandler.h"

#include <QtCore/QObject>

#include <NodeList.h>
#include <NLPacketList.h>

#include "AvatarData.h"

ClientTraitsHandler::ClientTraitsHandler(AvatarData* owningAvatar) :
    _owningAvatar(owningAvatar)
{
    auto nodeList = DependencyManager::get<NodeList>();
    QObject::connect(nodeList.data(), &NodeList::nodeAdded, this, [this](SharedNodePointer addedNode) {
        if (addedNode->getType() == NodeType::AvatarMixer) {
            resetForNewMixer();
        }
    });
}

void ClientTraitsHandler::markTraitUpdated(AvatarTraits::TraitType updatedTrait) {
    Lock lock(_traitLock);
    _traitStatuses[updatedTrait] = Updated;
    _hasChangedTraits = true;
}

void ClientTraitsHandler::markInstancedTraitUpdated(AvatarTraits::TraitType traitType, QUuid updatedInstanceID) {
    Lock lock(_traitLock);
    _traitStatuses.instanceInsert(traitType, updatedInstanceID, Updated);
    _hasChangedTraits = true;
}

void ClientTraitsHandler::markInstancedTraitDeleted(AvatarTraits::TraitType traitType, QUuid deleteInstanceID) {
    Lock lock(_traitLock);
    _traitStatuses.instanceInsert(traitType, deleteInstanceID, Deleted);
    _hasChangedTraits = true;
}

void ClientTraitsHandler::resetForNewMixer() {
    Lock lock(_traitLock);

    // re-set the current version to 0
    _currentTraitVersion = AvatarTraits::DEFAULT_TRAIT_VERSION;

    // mark that all traits should be sent next time
    _shouldPerformInitialSend = true;

    // reset the trait statuses
    _traitStatuses.reset();

    // pre-fill the instanced statuses that we will need to send next frame
    _owningAvatar->prepareResetTraitInstances();
}

int ClientTraitsHandler::sendChangedTraitsToMixer() {
    std::unique_lock<Mutex> lock(_traitLock);
    int bytesWritten = 0;

    if (hasChangedTraits() || _shouldPerformInitialSend) {
        // we have at least one changed trait to send

        auto nodeList = DependencyManager::get<NodeList>();
        auto avatarMixer = nodeList->soloNodeOfType(NodeType::AvatarMixer);
        if (!avatarMixer || !avatarMixer->getActiveSocket()) {
           // we don't have an avatar mixer with an active socket, we can't send changed traits at this time
           return 0;
        }

        // we have a mixer to send to, setup our set traits packet
        auto traitsPacketList = NLPacketList::create(PacketType::SetAvatarTraits, QByteArray(), true, true);

        // bump and write the current trait version to an extended header
        // the trait version is the same for all traits in this packet list
        traitsPacketList->writePrimitive(++_currentTraitVersion);

        // take a copy of the set of changed traits and clear the stored set
        auto traitStatusesCopy { _traitStatuses };
        _traitStatuses.reset();
        _hasChangedTraits = false;

        // if this was an initial send of all traits, consider it completed
        bool initialSend = _shouldPerformInitialSend;
        _shouldPerformInitialSend = false;

        // we can release the lock here since we've taken a copy of statuses
        // and will setup the packet using the information in the copy
        lock.unlock();

        auto simpleIt = traitStatusesCopy.simpleCBegin();
        while (simpleIt != traitStatusesCopy.simpleCEnd()) {
            // because the vector contains all trait types (for access using trait type as index)
            // we double check that it is a simple iterator here
            auto traitType = static_cast<AvatarTraits::TraitType>(std::distance(traitStatusesCopy.simpleCBegin(), simpleIt));

            if (initialSend || *simpleIt == Updated) {
                bytesWritten += AvatarTraits::packTrait(traitType, *traitsPacketList, *_owningAvatar);
            }

            ++simpleIt;
        }

        auto instancedIt = traitStatusesCopy.instancedCBegin();
        decltype(&*instancedIt) menuParameters = nullptr;
        while (instancedIt != traitStatusesCopy.instancedCEnd()) {
            if (instancedIt->traitType == AvatarTraits::AvatarMenuParameters) {
                menuParameters = &*instancedIt;  // sent below, in a packet of its own
                ++instancedIt;
                continue;
            }
            for (auto& instanceIDValuePair : instancedIt->instances) {
                if ((initialSend && instanceIDValuePair.value != Deleted)
                    || instanceIDValuePair.value == Updated) {
                    // this is a changed trait we need to send or we haven't send out trait information yet
                    // ask the owning avatar to pack it
                    bytesWritten += AvatarTraits::packTraitInstance(instancedIt->traitType, instanceIDValuePair.id,
                                                                    *traitsPacketList, *_owningAvatar);

                } else if (!initialSend && instanceIDValuePair.value == Deleted) {
                    // pack delete for this trait instance
                    bytesWritten += AvatarTraits::packInstancedTraitDelete(instancedIt->traitType, instanceIDValuePair.id,
                                                           *traitsPacketList);
                }
            }

            ++instancedIt;
        }

        if (bytesWritten > 0 || initialSend || !menuParameters) {
            nodeList->sendPacketList(std::move(traitsPacketList), *avatarMixer);
        }

        // The avatar's menu parameters go in a traits packet of their own: an avatar mixer that doesn't know the kind
        // stops reading a traits packet there, and would lose whatever came after it.
        if (menuParameters) {
            auto menuPacketList = NLPacketList::create(PacketType::SetAvatarTraits, QByteArray(), true, true);
            lock.lock();
            menuPacketList->writePrimitive(++_currentTraitVersion);
            lock.unlock();
            int menuBytesWritten = 0;
            for (auto& instanceIDValuePair : menuParameters->instances) {
                if ((initialSend && instanceIDValuePair.value != Deleted) || instanceIDValuePair.value == Updated) {
                    menuBytesWritten += AvatarTraits::packTraitInstance(menuParameters->traitType, instanceIDValuePair.id,
                                                                        *menuPacketList, *_owningAvatar);
                } else if (!initialSend && instanceIDValuePair.value == Deleted) {
                    menuBytesWritten += AvatarTraits::packInstancedTraitDelete(menuParameters->traitType,
                                                                               instanceIDValuePair.id, *menuPacketList);
                }
            }
            if (menuBytesWritten > 0) {
                nodeList->sendPacketList(std::move(menuPacketList), *avatarMixer);
                bytesWritten += menuBytesWritten;
            }
        }
    }

    return bytesWritten;
}
