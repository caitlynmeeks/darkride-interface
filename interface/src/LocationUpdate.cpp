//
//  LocationUpdate.cpp
//  interface/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LocationUpdate.h"

#include <UUID.h>

QJsonObject LocationUpdate::body(bool discoverable, bool connected, const QString& availability, const Place& place) {
    QJsonObject location;
    location.insert("connected", discoverable && connected);
    location.insert("availability", availability);
    if (!discoverable) {
        // nothing about where the person is, on the first update as on every other
        return location;
    }
    location.insert("path", place.path);
    if (!place.placeID.isNull()) {
        location.insert("place_id", uuidStringWithoutCurlyBraces(place.placeID));
    }
    if (!place.domainID.isNull()) {
        location.insert("domain_id", uuidStringWithoutCurlyBraces(place.domainID));
    }
    // in case the place or the world isn't in the metaverse's database: the network address and port
    location.insert("network_address", place.networkAddress);
    location.insert("network_port", place.networkPort);
    location.insert("node_id", uuidStringWithoutCurlyBraces(place.nodeID));
    return location;
}
