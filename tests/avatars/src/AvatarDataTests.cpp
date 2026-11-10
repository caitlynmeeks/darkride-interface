//
//  AvatarDataTests.cpp
//  tests/avatars/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "AvatarDataTests.h"

#include <glm/gtc/quaternion.hpp>

#include <AvatarData.h>
#include <BlendshapeConstants.h>
#include <GLMHelpers.h>

QTEST_MAIN(AvatarDataTests)

namespace {

float coefficientAt(int index) {
    return (float)(index % 100) / 100.0f;
}

const glm::quat JOINT_ROTATION = glm::angleAxis(0.5f, glm::normalize(glm::vec3(1.0f, 2.0f, 3.0f)));

// avatar data as a packet carries it: the flags, the face with numCoefficients coefficients, then one joint whose
// rotation is JOINT_ROTATION
QByteArray avatarDataWithFace(int numCoefficients) {
    QByteArray buffer;
    const AvatarDataPacket::HasFlags flags =
        AvatarDataPacket::PACKET_HAS_FACE_TRACKER_INFO | AvatarDataPacket::PACKET_HAS_JOINT_DATA;
    buffer.append(reinterpret_cast<const char*>(&flags), sizeof(flags));

    AvatarDataPacket::FaceTrackerInfo face {};
    face.numBlendshapeCoefficients = (uint8_t)numCoefficients;
    buffer.append(reinterpret_cast<const char*>(&face), sizeof(face));
    for (int i = 0; i < numCoefficients; i++) {
        const float coefficient = coefficientAt(i);
        buffer.append(reinterpret_cast<const char*>(&coefficient), sizeof(coefficient));
    }

    // one joint: its count, its rotation's validity bit, the rotation in six bytes, no translation, the translations' scale
    unsigned char joint[1 + 1 + 6 + 1 + sizeof(float)] {};
    joint[0] = 1;
    joint[1] = 1;
    packOrientationQuatToSixBytes(joint + 2, JOINT_ROTATION);
    joint[8] = 0;
    const float maxTranslationDimension = 1.0f;
    memcpy(joint + 9, &maxTranslationDimension, sizeof(maxTranslationDimension));
    buffer.append(reinterpret_cast<const char*>(joint), sizeof(joint));
    return buffer;
}

void verifyParsed(int numCoefficients) {
    const QByteArray buffer = avatarDataWithFace(numCoefficients);
    AvatarData avatar;
    QCOMPARE(avatar.parseDataFromBuffer(buffer), buffer.size());

    const QVector<float>& coefficients = avatar.getHeadData()->getBlendshapeCoefficients();
    QCOMPARE(coefficients.size(), std::min(numCoefficients, (int)Blendshapes::BlendshapeCount));
    for (int i = 0; i < coefficients.size(); i++) {
        QCOMPARE(coefficients[i], coefficientAt(i));
    }

    // the joint after the face is read from where it is
    QVERIFY(fabsf(glm::dot(avatar.getJointRotation(0), JOINT_ROTATION)) > 0.9999f);
}

}

void AvatarDataTests::faceCoefficientsTest() {
    verifyParsed((int)Blendshapes::BlendshapeCount);
}

void AvatarDataTests::moreFaceCoefficientsThanTheHeadHoldsTest() {
    // the head keeps the first BlendshapeCount, the rest are skipped
    verifyParsed(255);
}

void AvatarDataTests::noFaceCoefficientsTest() {
    verifyParsed(0);
}

static bool carriesAdditionalFlags(const QByteArray& bytes) {
    AvatarDataPacket::HasFlags flags = 0;
    memcpy(&flags, bytes.constData(), sizeof(flags));
    return (flags & AvatarDataPacket::PACKET_HAS_ADDITIONAL_FLAGS) != 0;
}

// A changed face flag goes in the next packet sent, not only in a full one (avatars, 11-10): a full packet over the
// packet size falls back to the minimum, so an avatar with many joints never sent a face switched on after it was
// worn, and nobody else saw that face. encodeAvatarDataPacket is the packet sendAvatarDataPacket sends.
void AvatarDataTests::changedFaceFlagGoesInTheNextPacketTest() {
    AvatarData sender;
    QVERIFY(carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::CullSmallData)));  // a first packet: they go
    QVERIFY(!carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::CullSmallData)));  // nothing changed: no

    sender.setHasScriptedBlendshapes(true);
    const QByteArray switchedOn = sender.encodeAvatarDataPacket(AvatarData::CullSmallData);
    QVERIFY(carriesAdditionalFlags(switchedOn));
    AvatarData mixerCopy;  // the avatar mixer's copy of the sender
    QVERIFY(mixerCopy.parseDataFromBuffer(switchedOn) > 0);
    QVERIFY(mixerCopy.getHasScriptedBlendshapes());

    QVERIFY(!carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::CullSmallData)));  // sent once, not again
    sender.setHasScriptedBlendshapes(true);  // the same value again, as a script might every frame: nothing to send
    QVERIFY(!carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::CullSmallData)));

    // a procedural face flag, switched off (HeadData's setters, as the receiving side and MyHead use them)
    sender.setHasAudioEnabledFaceMovement(!sender.getHasAudioEnabledFaceMovement());
    const QByteArray switchedOff = sender.encodeAvatarDataPacket(AvatarData::CullSmallData);
    QVERIFY(carriesAdditionalFlags(switchedOff));
    QVERIFY(mixerCopy.parseDataFromBuffer(switchedOff) > 0);
    QCOMPARE(mixerCopy.getHasAudioEnabledFaceMovement(), sender.getHasAudioEnabledFaceMovement());

    // a packet built but not sent (a bigger one tried first) doesn't count: only the one that goes out
    sender.setHasProceduralBlinkFaceMovement(!sender.getHasProceduralBlinkFaceMovement());
    sender.toByteArrayStateful(AvatarData::CullSmallData);
    QVERIFY(carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::CullSmallData)));
}

// The same for an avatar whose packets are over the packet size, as one from a Unity package with 200 joints and more
// (avatars, 11-10): the smaller packet that goes in place of the first try carries the change, and a full packet that
// doesn't fit still brings the flags again, as it does for a small avatar
void AvatarDataTests::changedFaceFlagGoesInAnOverSizePacketTest() {
    AvatarData sender;
    const int MANY_JOINTS = 205;
    for (int i = 0; i < MANY_JOINTS; i++) {
        sender.setJointData(i, JOINT_ROTATION, glm::vec3(0.0f, 0.01f * (float)i, 0.0f));
    }
    const int maximumSize = NLPacket::maxPayloadSize(PacketType::AvatarData) - (int)sizeof(AvatarDataSequenceNumber);
    // (no doneEncoding, so every try sends all the joints: every first try is over the size)
    QVERIFY(sender.toByteArrayStateful(AvatarData::CullSmallData).size() > maximumSize);
    QVERIFY(carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::CullSmallData)));  // a first packet
    QVERIFY(!carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::CullSmallData)));

    sender.setHasScriptedBlendshapes(true);
    const QByteArray switchedOn = sender.encodeAvatarDataPacket(AvatarData::CullSmallData);
    QVERIFY(!switchedOn.isEmpty() && switchedOn.size() <= maximumSize);  // the minimum went in its place
    QVERIFY(carriesAdditionalFlags(switchedOn));
    AvatarData mixerCopy;
    QVERIFY(mixerCopy.parseDataFromBuffer(switchedOn) > 0);
    QVERIFY(mixerCopy.getHasScriptedBlendshapes());
    QVERIFY(!carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::CullSmallData)));  // sent once

    sender.setHasAudioEnabledFaceMovement(!sender.getHasAudioEnabledFaceMovement());
    const QByteArray switchedOff = sender.encodeAvatarDataPacket(AvatarData::SendAllData);  // a full one this time
    QVERIFY(switchedOff.size() <= maximumSize);
    QVERIFY(carriesAdditionalFlags(switchedOff));
    QVERIFY(mixerCopy.parseDataFromBuffer(switchedOff) > 0);
    QCOMPARE(mixerCopy.getHasAudioEnabledFaceMovement(), sender.getHasAudioEnabledFaceMovement());

    // nothing changed: a full packet that doesn't fit still carries them (a lost packet's change comes back), an
    // ordinary one doesn't
    QVERIFY(carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::SendAllData)));
    QVERIFY(!carriesAdditionalFlags(sender.encodeAvatarDataPacket(AvatarData::CullSmallData)));
}

namespace {

const QUrl FIRST_AVATAR("https://example.com/avatars/first.fst");
const QUrl SECOND_AVATAR("https://example.com/avatars/second.fst");
const QUrl THIRD_AVATAR("https://example.com/avatars/third.fst");

// what the avatar mixer does with an identity it's sent (AvatarMixer::handleAvatarIdentityPacket)
void mixerTakes(AvatarData& mixerCopy, const QByteArray& identity) {
    QDataStream stream(identity);
    bool identityChanged = false;
    bool displayNameChanged = false;
    bool skeletonModelURLChanged = false;
    mixerCopy.processAvatarIdentity(stream, identityChanged, displayNameChanged, skeletonModelURLChanged);
}

// an agent's avatar sends its identity: the send numbers it (AvatarData::sendIdentityPacket)
QByteArray sent(AvatarData& own, const QUrl& avatar) {
    own.setSkeletonModelURL(avatar);
    own.pushIdentitySequenceNumber();
    return own.identityByteArray();
}

void ownEcho(AvatarData& own, const QByteArray& identity) {
    QDataStream stream(identity);
    own.processOwnIdentityEcho(stream);
}

}

// The mixer moves the identity's number on when it gives the avatar a session display name, and echoes it
// (AvatarMixer::manageIdentityData): the agent's avatar takes the echo, so its next change reaches the mixer's copy.
void AvatarDataTests::ownIdentityEchoTest() {
    AvatarData own;
    AvatarData mixerCopy;
    mixerTakes(mixerCopy, sent(own, FIRST_AVATAR));
    QCOMPARE(mixerCopy.getSkeletonModelURL(), FIRST_AVATAR);

    mixerCopy.pushIdentitySequenceNumber();
    ownEcho(own, mixerCopy.identityByteArray());
    QCOMPARE(own.getSkeletonModelURL(), FIRST_AVATAR);

    mixerTakes(mixerCopy, sent(own, SECOND_AVATAR));
    QCOMPARE(mixerCopy.getSkeletonModelURL(), SECOND_AVATAR);
}

// The fault the echo fixes: without it the avatar's next change goes out at the number the mixer already holds and
// is dropped as old; the change after it gets through.
void AvatarDataTests::withoutOwnIdentityEchoTest() {
    AvatarData own;
    AvatarData mixerCopy;
    mixerTakes(mixerCopy, sent(own, FIRST_AVATAR));
    mixerCopy.pushIdentitySequenceNumber();

    mixerTakes(mixerCopy, sent(own, SECOND_AVATAR));
    QCOMPARE(mixerCopy.getSkeletonModelURL(), FIRST_AVATAR);
    mixerTakes(mixerCopy, sent(own, THIRD_AVATAR));
    QCOMPARE(mixerCopy.getSkeletonModelURL(), THIRD_AVATAR);
}

// An echo that isn't newer than what the avatar has sent since (it was on its way) changes nothing: the first echo
// doesn't restart the avatar's count, and the avatar's next change still reaches the mixer's copy.
void AvatarDataTests::staleOwnIdentityEchoTest() {
    AvatarData own;
    AvatarData mixerCopy;
    mixerTakes(mixerCopy, sent(own, FIRST_AVATAR));
    const QByteArray oldEcho = mixerCopy.identityByteArray();
    mixerTakes(mixerCopy, sent(own, SECOND_AVATAR));

    ownEcho(own, oldEcho);
    QCOMPARE(own.getSkeletonModelURL(), SECOND_AVATAR);

    mixerTakes(mixerCopy, sent(own, THIRD_AVATAR));
    QCOMPARE(mixerCopy.getSkeletonModelURL(), THIRD_AVATAR);
}
