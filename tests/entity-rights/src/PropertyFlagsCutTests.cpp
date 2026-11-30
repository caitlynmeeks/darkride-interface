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
//  across builds by hand). Entity edits cut short inside their type or update-delta field are not read either; those
//  rows place the edit's bytes so that the page after them can't be read, so a decode passes only by reading no byte
//  beyond the ones it is given.
//

#include "PropertyFlagsCutTests.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include <QElapsedTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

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

// the first `length` bytes of some data, copied so that they end where a page begins that may not be read or written
class BytesBeforeAnUnreadablePage {
public:
    BytesBeforeAnUnreadablePage(const QByteArray& data, int length) {
        Q_ASSERT(length >= 0 && length <= data.size());
#ifdef Q_OS_WIN
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        const size_t pageSize = info.dwPageSize;
#else
        const size_t pageSize = (size_t)sysconf(_SC_PAGESIZE);
#endif
        const size_t readablePages = ((size_t)length + pageSize - 1) / pageSize + 1;
        _size = (readablePages + 1) * pageSize;
        char* unreadable = nullptr;
#ifdef Q_OS_WIN
        _base = static_cast<char*>(VirtualAlloc(nullptr, _size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (_base) {
            unreadable = _base + readablePages * pageSize;
            DWORD before = 0;
            _ok = VirtualProtect(unreadable, pageSize, PAGE_NOACCESS, &before) != 0;
        }
#else
        void* mapped = mmap(nullptr, _size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (mapped != MAP_FAILED) {
            _base = static_cast<char*>(mapped);
            unreadable = _base + readablePages * pageSize;
            _ok = mprotect(unreadable, pageSize, PROT_NONE) == 0;
        }
#endif
        if (_ok) {
            _bytes = unreadable - length;
            memcpy(_bytes, data.constData(), (size_t)length);
        }
    }
    ~BytesBeforeAnUnreadablePage() {
        if (_base) {
#ifdef Q_OS_WIN
            VirtualFree(_base, 0, MEM_RELEASE);
#else
            munmap(_base, _size);
#endif
        }
    }
    BytesBeforeAnUnreadablePage(const BytesBeforeAnUnreadablePage&) = delete;
    BytesBeforeAnUnreadablePage& operator=(const BytesBeforeAnUnreadablePage&) = delete;

    bool ok() const { return _ok; }
    const unsigned char* bytes() const { return reinterpret_cast<const unsigned char*>(_bytes); }

private:
    char* _base { nullptr };
    size_t _size { 0 };
    char* _bytes { nullptr };
    bool _ok { false };
};

// a Box's edit as an app sends it, and where its type, update-delta and flags fields begin
struct BoxEdit {
    QByteArray buffer;
    int typeAt { 0 };
    int updateDeltaAt { 0 };
    int flagsAt { 0 };
};

BoxEdit boxEdit() {
    BoxEdit edit;
    EntityItemProperties properties = boxProperties();
    edit.buffer = QByteArray(NLPacket::maxPayloadSize(PacketType::EntityEdit) * 10, 0);
    EntityPropertyFlags didntFit;
    if (EntityItemProperties::encodeEntityEditPacket(PacketType::EntityEdit, EntityItemID(BOX_ID), properties, edit.buffer,
                                                     properties.getChangedProperties(), didntFit) != OctreeElement::COMPLETED) {
        edit.buffer.clear();
        return edit;
    }
    // the header before the type: the octal code, last edited, id
    edit.typeAt = (int)bytesRequiredForCodeLength(numberOfThreeBitSectionsInCode(bytes(edit.buffer), edit.buffer.size()));
    edit.typeAt += (int)sizeof(quint64) + NUM_BYTES_RFC4122_UUID;
    edit.updateDeltaAt = edit.typeAt + countCodedLength<quint32>(edit.buffer, edit.typeAt);
    edit.flagsAt = edit.updateDeltaAt + countCodedLength<quint64>(edit.buffer, edit.updateDeltaAt);
    return edit;
}

// whether an edit cut to each length from `from` up to (not including) `to`, placed before a page that may not be
// read, is not read
void checkEditsCutBetween(const BoxEdit& edit, int from, int to, const char* field) {
    for (int length = from; length < to; length++) {
        BytesBeforeAnUnreadablePage cut(edit.buffer, length);
        QVERIFY(cut.ok());
        EntityItemProperties properties;
        EntityItemID readID;
        int processed = 0;
        QVERIFY2(!EntityItemProperties::decodeEntityEditPacket(cut.bytes(), length, processed, readID, properties),
                 qPrintable(QString("cut to %1 bytes (%2 field at %3 to %4): read").arg(length).arg(QString::fromLatin1(field)).arg(from).arg(to)));
    }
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

void PropertyFlagsCutTests::aWholeEditBeforeAnUnreadablePageIsRead() {
    const BoxEdit edit = boxEdit();
    QVERIFY(!edit.buffer.isEmpty());
    BytesBeforeAnUnreadablePage whole(edit.buffer, edit.buffer.size());
    QVERIFY(whole.ok());
    EntityItemProperties read;
    EntityItemID readID;
    int processed = 0;
    QVERIFY(EntityItemProperties::decodeEntityEditPacket(whole.bytes(), edit.buffer.size(), processed, readID, read));
    QCOMPARE(QUuid(readID), BOX_ID);
    QCOMPARE(read.getName(), QString("a box"));
    QCOMPARE(processed, edit.buffer.size());
}

void PropertyFlagsCutTests::anEditCutInItsTypeFieldIsNotRead() {
    const BoxEdit edit = boxEdit();
    QVERIFY(!edit.buffer.isEmpty());
    QVERIFY(edit.updateDeltaAt > edit.typeAt);
    checkEditsCutBetween(edit, edit.typeAt, edit.updateDeltaAt, "type");
}

void PropertyFlagsCutTests::anEditCutInItsUpdateDeltaFieldIsNotRead() {
    const BoxEdit edit = boxEdit();
    QVERIFY(!edit.buffer.isEmpty());
    QVERIFY(edit.flagsAt > edit.updateDeltaAt);
    checkEditsCutBetween(edit, edit.updateDeltaAt, edit.flagsAt, "update-delta");
}
