//
//  DiscoverabilityManager.cpp
//  interface/src
//
//  Created by Stephen Birarda on 2015-03-09.
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "DiscoverabilityManager.h"

#include <QtCore/QJsonDocument>
#include <QThread>

#include <AccountManager.h>
#include <AddressManager.h>
#include <DomainHandler.h>
#include <NodeList.h>
#include <UUID.h>

#include "LocationUpdate.h"
#include "Menu.h"

const Discoverability::Mode DEFAULT_DISCOVERABILITY_MODE = Discoverability::Connections;

DiscoverabilityManager::DiscoverabilityManager() :
    _mode("discoverabilityMode", DEFAULT_DISCOVERABILITY_MODE)
{
    qRegisterMetaType<Discoverability::Mode>("Discoverability::Mode");
}

const QString API_USER_LOCATION_PATH = "/api/v1/user/location";
const QString API_USER_HEARTBEAT_PATH = "/api/v1/user/heartbeat";

const QString SESSION_ID_KEY = "session_id";

void DiscoverabilityManager::updateLocation() {
    // since we store the last location and compare it to
    // the current one in this function, we need to do this in
    // the object's main thread (or use a mutex)
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "updateLocation");
        return;
    }
    auto accountManager = DependencyManager::get<AccountManager>();
    auto addressManager = DependencyManager::get<AddressManager>();
    auto& domainHandler = DependencyManager::get<NodeList>()->getDomainHandler();
    bool known = _accountAvailabilityKnown;   // read once: the place below and the body agree
    QString availability = findableByString(static_cast<Discoverability::Mode>(_mode.get()));
    // a stored setting that is none of the known ones has no word, and is never discoverable
    bool discoverable = !availability.isEmpty() &&
        LocationUpdate::isDiscoverable(known, _mode.get() == Discoverability::None, domainHandler.isServerless());


    if (accountManager->isLoggedIn()) {
        // the update's body (LocationUpdate.h): when not discoverable it carries the availability only, and until
        // the account's availability is known in this run not even that
        QJsonObject rootObject;

        LocationUpdate::Place place;
        if (discoverable) {
            place.path = addressManager->currentPath();
            place.domainID = domainHandler.getUUID();
            place.nodeID = DependencyManager::get<NodeList>()->getSessionUUID();
        }
        QJsonObject locationObject = LocationUpdate::update(
            known, availability, domainHandler.isServerless(), domainHandler.isConnected(), place);

        JSONCallbackParameters callbackParameters;
        callbackParameters.callbackReceiver = this;
        callbackParameters.jsonCallbackMethod = "handleHeartbeatResponse";

        // figure out if we'll send a fresh location or just a simple heartbeat
        auto apiPath = API_USER_HEARTBEAT_PATH;

        if (locationObject != _lastLocationObject) {
            // we have a changed location, send it now
            _lastLocationObject = locationObject;

            const QString LOCATION_KEY_IN_ROOT = "location";
            rootObject.insert(LOCATION_KEY_IN_ROOT, locationObject);

            apiPath = API_USER_LOCATION_PATH;
        }

        accountManager->sendRequest(apiPath, AccountManagerAuth::Required,
                                   QNetworkAccessManager::PutOperation,
                                   callbackParameters, QJsonDocument(rootObject).toJson());

    }
}

void DiscoverabilityManager::handleHeartbeatResponse(QNetworkReply* requestReply) {
    auto dataObject = AccountManager::dataObjectFromResponse(requestReply);

    if (!dataObject.isEmpty()) {
        auto sessionID = dataObject[SESSION_ID_KEY].toString();

        // give that session ID to the account manager
        auto accountManager = DependencyManager::get<AccountManager>();
        accountManager->setSessionID(QUuid::fromString(sessionID));
    }
}

void DiscoverabilityManager::removeLocation() {
    auto accountManager = DependencyManager::get<AccountManager>();
    accountManager->sendRequest(API_USER_LOCATION_PATH, AccountManagerAuth::Required, QNetworkAccessManager::DeleteOperation);
}

void DiscoverabilityManager::setAccountAvailabilityKnown(bool known) {
    if (_accountAvailabilityKnown.exchange(known) == known) {
        return;
    }
    if (known) {
        updateLocation();  // the place may go with the update from here on: right away
    } else {
        // signed out, or a new sign-in: the next update is compared with nothing of the sign-in before
        QMetaObject::invokeMethod(this, "forgetLastLocation");
    }
}

void DiscoverabilityManager::forgetLastLocation() {
    _lastLocationObject = QJsonObject();
}

void DiscoverabilityManager::setDiscoverabilityMode(Discoverability::Mode discoverabilityMode) {
    if (static_cast<Discoverability::Mode>(_mode.get()) != discoverabilityMode) {

        // update the setting to the new value
        _mode.set(static_cast<int>(discoverabilityMode));
        updateLocation();  // update right away

        emit discoverabilityModeChanged(discoverabilityMode);
    }
}


QString DiscoverabilityManager::findableByString(Discoverability::Mode discoverabilityMode) {
    if (discoverabilityMode == Discoverability::None) {
        return "none";
    } else if (discoverabilityMode == Discoverability::Friends) {
        return "friends";
    } else if (discoverabilityMode == Discoverability::Connections) {
        return "connections";
    } else if (discoverabilityMode == Discoverability::All) {
        return "all";
    } else {
        qDebug() << "GlobalServices findableByString called with an unrecognized value.";
        return "";
    }
}


void DiscoverabilityManager::setVisibility() {
    Menu* menu = Menu::getInstance();

    if (menu->isOptionChecked(MenuOption::VisibleToEveryone)) {
        this->setDiscoverabilityMode(Discoverability::All);
    } else if (menu->isOptionChecked(MenuOption::VisibleToFriends)) {
        this->setDiscoverabilityMode(Discoverability::Friends);
    } else if (menu->isOptionChecked(MenuOption::VisibleToNoOne)) {
        this->setDiscoverabilityMode(Discoverability::None);
    } else {
        qDebug() << "ERROR DiscoverabilityManager::setVisibility() called with unrecognized value.";
    }
}

void DiscoverabilityManager::visibilityChanged(Discoverability::Mode discoverabilityMode) {
    Menu* menu = Menu::getInstance();

    if (discoverabilityMode == Discoverability::All) {
        menu->setIsOptionChecked(MenuOption::VisibleToEveryone, true);
    } else if (discoverabilityMode == Discoverability::Friends) {
        menu->setIsOptionChecked(MenuOption::VisibleToFriends, true);
    } else if (discoverabilityMode == Discoverability::None) {
        menu->setIsOptionChecked(MenuOption::VisibleToNoOne, true);
    } else {
        qDebug() << "ERROR DiscoverabilityManager::visibilityChanged() called with unrecognized value.";
    }
}
