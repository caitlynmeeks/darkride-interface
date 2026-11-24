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

#ifndef hifi_TextureKeys_h
#define hifi_TextureKeys_h

#include <string>

#include <QtCore/QByteArray>
#include <QtCore/QCryptographicHash>
#include <QtCore/QUrl>

namespace texturekeys {

/// The tables' key for a KTX file fetched from `address` that carries the source name `carriedName` (its bytes as
/// they are in the file; empty when it carries none). 32 lowercase hex characters, as every key of the tables.
inline std::string forFetchedKtx(const QUrl& address, const QByteArray& carriedName) {
    static const QByteArray TAG = QByteArrayLiteral("darkride fetched ktx key 1");
    const QByteArray addressBytes = address.toEncoded();
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    // each part with its length in front, so no two different (address, name) pairs give the same bytes
    hasher.addData(TAG);
    hasher.addData(QByteArray::number(addressBytes.size()) + ':');
    hasher.addData(addressBytes);
    hasher.addData(QByteArray::number(carriedName.size()) + ':');
    hasher.addData(carriedName);
    return hasher.result().left(16).toHex().toStdString();
}

}  // namespace texturekeys

#endif  // hifi_TextureKeys_h
