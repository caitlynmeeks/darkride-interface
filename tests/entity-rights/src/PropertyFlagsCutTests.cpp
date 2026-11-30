//
//  PropertyFlagsCutTests.cpp
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Entity data and entity edits whose property flags field is cut short by the end of the buffer are not read, at
//  every length that ends inside that field; and the time one decode of a full-size field takes (printed, compared
//  across builds by hand).
//

#include "PropertyFlagsCutTests.h"

#include <algorithm>
#include <vector>

#include <QElapsedTimer>

#include <AccountManager.h>
#include <AddressManager.h>
#include <ByteCountCoding.h>
#include <EntityItem.h>
#include <EntityItemProperties.h>
#include <EntityTypes.h>
#include <NLPacket.h>
#include <NodeList.h>
#include <OctalCode.h>
#include <OctreePacketData.h>
#include <SharedUtil.h>
#include <udt/PacketHeaders.h>

QTEST_GUILESS_MAIN(PropertyFlagsCutTests)

namespace {

const QUuid BOX_ID("{d0000000-0000-0000-0000-000000000001}");

EntityItemProperties boxProperties() {
    EntityItemProperties properties;
    properties.setType(EntityTypes::Box);
    properties.setName("a box");
    properties.setDimensions(glm::vec3(0.2f));
    properties.setPosition(glm::vec3(1.0f, 2.0f, 3.0f));
    properties.setCollisionless(true);
    properties.setLastEdited(usecTimestampNow());
    return properties;
}

// a Box's data as the entity stream and a wearer's app carry it
QByteArray entityData() {
    EntityItemProperties properties = boxProperties();
    EntityItemPointer entity = EntityTypes::constructBaseEntityItem(EntityTypes::Box, EntityItemID(BOX_ID), properties);
    OctreePacketData packetData(false, 16384);
    EncodeBitstreamParams params;
    EntityTreeElementExtraEncodeDataPointer extra { nullptr };
    entity->appendEntityData(&packetData, params, extra);
    return QByteArray((const char*)packetData.getUncompressedData(), packetData.getUncompressedSize());
}

template <typename T>
int countCodedLength(const QByteArray& data, int at) {
    ByteCountCoded<T> coder = data.mid(at);
    return QByteArray(coder).size();
}

const unsigned char* bytes(const QByteArray& data) {
    return reinterpret_cast<const unsigned char*>(data.constData());
}

}

void PropertyFlagsCutTests::initTestCase() {
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
}

void PropertyFlagsCutTests::decodeTimeOfAFullField() {
    EntityPropertyFlags full;
    for (int flag = PROP_PAGED_PROPERTY; flag < PROP_AFTER_LAST_ITEM; flag++) {
        full.setHasProperty(static_cast<EntityPropertyList>(flag));
    }
    const QByteArray field = full.encode();
    const int DECODES = 20000;
    const int RUNS = 9;
    std::vector<double> perDecode;
    size_t sink = 0;
    for (int run = 0; run < RUNS; run++) {
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < DECODES; i++) {
            EntityPropertyFlags read;
            sink += read.decode(reinterpret_cast<const uint8_t*>(field.constData()), field.size());
        }
        perDecode.push_back((double)timer.nsecsElapsed() / DECODES);
    }
    QCOMPARE(sink, (size_t)field.size() * DECODES * RUNS);
    std::vector<double> sorted = perDecode;
    std::sort(sorted.begin(), sorted.end());
    QStringList runs;
    for (double ns : perDecode) {
        runs << QString::number(ns, 'f', 1);
    }
    qInfo().noquote() << QString("PROPERTY FLAGS DECODE TIMER: a %1-byte field (%2 flags), %3 runs of %4 decodes, ns per decode: %5; median %6")
        .arg(field.size()).arg(PROP_AFTER_LAST_ITEM - PROP_PAGED_PROPERTY).arg(RUNS).arg(DECODES)
        .arg(runs.join(" ")).arg(sorted[RUNS / 2], 0, 'f', 1);
}

void PropertyFlagsCutTests::entityDataCutInItsFlagsIsNotRead() {
    const QByteArray data = entityData();
    // the header before the flags: id, type, created, last edited, update delta, simulated delta
    int at = NUM_BYTES_RFC4122_UUID;
    at += countCodedLength<quint32>(data, at);
    at += 2 * (int)sizeof(quint64);
    at += countCodedLength<quint64>(data, at);
    at += countCodedLength<quint64>(data, at);
    EntityPropertyFlags whole = data.mid(at);
    const int flagsEnd = at + whole.getEncodedLength();
    QVERIFY(whole.getHasProperty(PROP_NAME) && whole.getHasProperty(PROP_DIMENSIONS));
    QVERIFY(flagsEnd - at > 2);

    EntityItemProperties read;
    QVERIFY(read.constructFromBuffer(bytes(data), data.size()));
    QCOMPARE(read.getName(), QString("a box"));
    for (int length = at; length < flagsEnd; length++) {
        EntityItemProperties cut;
        QVERIFY2(!cut.constructFromBuffer(bytes(data), length),
                 qPrintable(QString("cut to %1 bytes (flags at %2 to %3): read").arg(length).arg(at).arg(flagsEnd)));
    }
}

void PropertyFlagsCutTests::anEditCutInItsFlagsIsNotRead() {
    EntityItemProperties properties = boxProperties();
    QByteArray buffer(NLPacket::maxPayloadSize(PacketType::EntityEdit) * 10, 0);
    EntityPropertyFlags didntFit;
    QCOMPARE(EntityItemProperties::encodeEntityEditPacket(PacketType::EntityEdit, EntityItemID(BOX_ID), properties, buffer,
                                                          properties.getChangedProperties(), didntFit),
             OctreeElement::COMPLETED);
    // the header before the flags: the octal code, last edited, id, type, update delta
    int at = (int)bytesRequiredForCodeLength(numberOfThreeBitSectionsInCode(bytes(buffer), buffer.size()));
    at += (int)sizeof(quint64) + NUM_BYTES_RFC4122_UUID;
    at += countCodedLength<quint32>(buffer, at);
    at += countCodedLength<quint64>(buffer, at);
    EntityPropertyFlags whole = buffer.mid(at);
    const int flagsEnd = at + whole.getEncodedLength();
    QVERIFY(whole.getHasProperty(PROP_NAME) && whole.getHasProperty(PROP_DIMENSIONS));
    QVERIFY(flagsEnd - at > 2);

    EntityItemProperties read;
    EntityItemID readID;
    int processed = 0;
    QVERIFY(EntityItemProperties::decodeEntityEditPacket(bytes(buffer), buffer.size(), processed, readID, read));
    QCOMPARE(read.getName(), QString("a box"));
    for (int length = at; length < flagsEnd; length++) {
        EntityItemProperties cut;
        QVERIFY2(!EntityItemProperties::decodeEntityEditPacket(bytes(buffer), length, processed, readID, cut),
                 qPrintable(QString("cut to %1 bytes (flags at %2 to %3): read").arg(length).arg(at).arg(flagsEnd)));
    }
}
