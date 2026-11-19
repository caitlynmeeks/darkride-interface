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

bool LocationUpdate::isDiscoverable(bool accountAvailabilityKnown, bool settingIsNoOne, bool fileWorld) {
    return accountAvailabilityKnown && !settingIsNoOne && !fileWorld;
}

QJsonObject LocationUpdate::body(bool discoverable, bool connected, const QString& availability, const Place& place) {
    QJsonObject location;
    location.insert("connected", discoverable && connected);
    if (!availability.isEmpty()) {
        location.insert("availability", availability);
    }
    if (!discoverable) {
        // nothing about where the person is, on the first update as on every other
        return location;
    }
    // the place, as much of it as the metaverse reads: where in the world, which world, and the person's session
    location.insert("path", place.path);
    if (!place.domainID.isNull()) {
        location.insert("domain_id", uuidStringWithoutCurlyBraces(place.domainID));
    }
    location.insert("node_id", uuidStringWithoutCurlyBraces(place.nodeID));
    return location;
}

QJsonObject LocationUpdate::update(bool accountAvailabilityKnown, const QString& availability, bool fileWorld,
                                   bool connected, const Place& place) {
    // not known yet, or a setting that is none of the known ones (it has no word): nothing but "connected" false
    if (!accountAvailabilityKnown || availability.isEmpty()) {
        return body(false, false, QString(), Place());
    }
    return body(isDiscoverable(true, availability == "none", fileWorld), connected, availability, place);
}
