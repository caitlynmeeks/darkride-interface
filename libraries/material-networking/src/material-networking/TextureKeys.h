//
//  TextureKeys.h
//  libraries/material-networking/src/material-networking
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The key the texture cache's two tables (the live textures by key, and the KTX files on disk) hold a fetched KTX
//  file under. A picture the client processed itself is held under a hash of its bytes and options; a KTX file that
//  arrives ready-made is held under the key made here, from the address it was fetched from and the source name
//  the file carries. One rule, one place: every path that takes a ready-made KTX into the tables asks this function.
//
//  An address of the world's own files (atp:) does not name one file: it names whatever the world the client is
//  connected to holds there. Its key therefore also carries the connection's own value (made in this process at every
//  world connection, TextureCache.cpp), so it is a key of that one visit; and such an address is never put into or
//  looked up in the texture index.
//

#ifndef hifi_TextureKeys_h
#define hifi_TextureKeys_h

#include <string>

#include <QtCore/QByteArray>
#include <QtCore/QCryptographicHash>
#include <QtCore/QRandomGenerator>
#include <QtCore/QUrl>

namespace texturekeys {

/// Does this address name the same file whichever world the client is in? Not the world's own files.
inline bool namesOneFile(const QUrl& address) {
    return address.scheme().compare(QLatin1String("atp"), Qt::CaseInsensitive) != 0;
}

/// The tables' key for a KTX file fetched from `address` that carries the source name `carriedName` (its bytes as
/// they are in the file; empty when it carries none). 32 lowercase hex characters, as every key of the tables.
/// `connectionValue`: used only for an address that does not name one file (namesOneFile): the value of the world
/// connection the fetch belongs to. Given empty for such an address, a value made once for this process stands in,
/// so the key is still never one that another run or another machine could work out.
inline std::string forFetchedKtx(const QUrl& address, const QByteArray& carriedName, const QByteArray& connectionValue = QByteArray()) {
    static const QByteArray TAG = QByteArrayLiteral("darkride fetched ktx key 1");
    const QByteArray addressBytes = address.toEncoded();
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    // each part with its length in front, so no two different (address, name) pairs give the same bytes
    hasher.addData(TAG);
    hasher.addData(QByteArray::number(addressBytes.size()) + ':');
    hasher.addData(addressBytes);
    hasher.addData(QByteArray::number(carriedName.size()) + ':');
    hasher.addData(carriedName);
    if (!namesOneFile(address)) {
        static const QByteArray PROCESS_VALUE = [] {
            quint32 words[4];
            QRandomGenerator::system()->fillRange(words);
            return QByteArray(reinterpret_cast<const char*>(words), sizeof(words));
        }();
        const QByteArray& value = connectionValue.isEmpty() ? PROCESS_VALUE : connectionValue;
        hasher.addData(QByteArray::number(value.size()) + ':');
        hasher.addData(value);
    }
    return hasher.result().left(16).toHex().toStdString();
}

}  // namespace texturekeys

#endif  // hifi_TextureKeys_h
