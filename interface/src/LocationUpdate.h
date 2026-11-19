//
//  LocationUpdate.h
//  interface/src
//
//  The body of the app's location update to the metaverse (DiscoverabilityManager sends it), built in one function
//  that needs QtCore only, so a test can read every key of it. When the person is not discoverable (their setting
//  is "no one", or the world is a file on their own computer) the body carries their availability and nothing about
//  where they are.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_LocationUpdate_h
#define hifi_LocationUpdate_h

#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <QtCore/QUuid>

namespace LocationUpdate {

    // where the person is: used only when they are discoverable
    struct Place {
        QString path;
        QUuid domainID;   // the world; left out of the body when null
        QUuid nodeID;     // the person's session in the world
    };

    // Whether an update may say where the person is. Never before the account's own setting is known in this run
    // (the app's stored copy may be older than a change made on the website or in chat), never with the setting
    // "no one", never in a world that is a file on the person's own computer.
    bool isDiscoverable(bool accountAvailabilityKnown, bool settingIsNoOne, bool fileWorld);

    // The update's "location" object. Not discoverable: exactly "connected" (false) and "availability". Discoverable:
    // those two (connected as given) and the place: only what the metaverse reads ("path", "domain_id", "node_id").
    // An empty availability (not known yet) is left out: then the body is "connected" (false) alone.
    QJsonObject body(bool discoverable, bool connected, const QString& availability, const Place& place);

    // The whole rule, as the app sends it. Until the account's availability is known in this run the body is
    // "connected" (false) alone: neither a place nor the app's stored copy of the setting, which may be older than
    // the account's. The same when the setting has no word (an empty availability): never a place then. From then
    // on: body() with the setting, and the place only when isDiscoverable.
    QJsonObject update(bool accountAvailabilityKnown, const QString& availability, bool fileWorld, bool connected,
                       const Place& place);

}

#endif // hifi_LocationUpdate_h
