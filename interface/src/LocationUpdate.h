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
        QUuid placeID;            // left out of the body when null
        QUuid domainID;           // left out of the body when null
        QString networkAddress;
        int networkPort { 0 };
        QUuid nodeID;             // the person's session in the world
    };

    // The update's "location" object. Not discoverable: exactly "connected" (false) and "availability". Discoverable:
    // those two (connected as given) and the place.
    QJsonObject body(bool discoverable, bool connected, const QString& availability, const Place& place);

}

#endif // hifi_LocationUpdate_h
