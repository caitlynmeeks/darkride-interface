//
//  AddressManager.cpp
//  libraries/networking/src
//
//  Created by Stephen Birarda on 2014-09-10.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "AddressManager.h"

#include <QGuiApplication>
#include <QClipboard>
#include <QDebug>
#include <QJsonDocument>
#include <QMutex>
#include <QRegularExpression>
#include <QStringList>
#include <QThread>

#include <BuildInfo.h>
#include <GLMHelpers.h>
#include <NumericalConstants.h>
#include <SettingHandle.h>
#include <UUID.h>

#include "NodeList.h"
#include "NetworkLogging.h"
#include "RegexCompat.h"
#include "udt/PacketHeaders.h"

// the entry world: a name the metaverse resolves (Darkside today), so where newcomers land can change without a release.
// Tivoli's entry (Squirrel Nut Cafe's id) was retired and answered "not found"
const QString DEFAULT_HIFI_ADDRESS = "hifi://darkside";
const QString DEFAULT_HOME_ADDRESS = DEFAULT_HIFI_ADDRESS;
const QString REDIRECT_HIFI_ADDRESS = "file:///~/serverless/redirect.json";
const QString ADDRESS_MANAGER_SETTINGS_GROUP = "AddressManager";
const QString SETTINGS_CURRENT_ADDRESS_KEY = "address";

Setting::Handle<QUrl> currentAddressHandle(QStringList() << ADDRESS_MANAGER_SETTINGS_GROUP << "address", DEFAULT_HIFI_ADDRESS);

namespace {
QMutex beforeAddressChangeLock;     // the callback is set from one thread and run from another
std::function<void()> beforeAddressChangeCallback;
}

void AddressManager::setBeforeAddressChange(std::function<void()> callback) {
    QMutexLocker locker(&beforeAddressChangeLock);
    beforeAddressChangeCallback = std::move(callback);
}

void AddressManager::beforeAddressChange() {
    std::function<void()> callback;
    {
        QMutexLocker locker(&beforeAddressChangeLock);
        callback = beforeAddressChangeCallback;
    }
    if (callback) {
        callback();
    }
}

bool AddressManager::isConnected() {
    return DependencyManager::get<NodeList>()->getDomainHandler().isConnected();
}

QString AddressManager::getProtocol() const {
    return _domainURL.scheme();
}

QUrl AddressManager::currentAddress(bool domainOnly) const {
    QUrl hifiURL = _domainURL;

    if (!domainOnly && hifiURL.scheme() == URL_SCHEME_HIFI) {
        hifiURL.setPath(currentPath());
    }

    return hifiURL;
}

QUrl AddressManager::currentFacingAddress() const {
    auto hifiURL = currentAddress();
    if (hifiURL.scheme() == URL_SCHEME_HIFI) {
        hifiURL.setPath(currentFacingPath());
    }

    return hifiURL;
}

QUrl AddressManager::currentShareableAddress(bool domainOnly) const {
    if (!_shareablePlaceName.isEmpty()) {
        // if we have a shareable place name use that instead of whatever the current host is
        QUrl hifiURL;

        hifiURL.setScheme(URL_SCHEME_HIFI);
        hifiURL.setHost(_shareablePlaceName);

        if (!domainOnly) {
            hifiURL.setPath(currentPath());
        }

        return hifiURL;
    } else {
        return currentAddress(domainOnly);
    }
}

QUrl AddressManager::currentPublicAddress(bool domainOnly) const {
    // return an address that can be used by others to visit this client's current location.  If
    // in a serverless domain (which can't be visited) return an empty URL.
    QUrl shareableAddress = currentShareableAddress(domainOnly);
    if (shareableAddress.scheme() != URL_SCHEME_HIFI) {
        return QUrl(); // file: urls aren't public
    }
    return shareableAddress;
}


QUrl AddressManager::currentFacingShareableAddress() const {
    auto hifiURL = currentShareableAddress();
    if (hifiURL.scheme() == URL_SCHEME_HIFI) {
        hifiURL.setPath(currentFacingPath());
    }

    return hifiURL;
}

QUrl AddressManager::currentFacingPublicAddress() const {
    // return an address that can be used by others to visit this client's current location.  If
    // in a serverless domain (which can't be visited) return an empty URL.
    QUrl shareableAddress = currentFacingShareableAddress();
    if (shareableAddress.scheme() != URL_SCHEME_HIFI) {
        return QUrl(); // file: urls aren't public
    }
    return shareableAddress;
}

QUrl AddressManager::lastAddress() const {
    return _lastVisitedURL;
}

void AddressManager::loadSettings(const QString& lookupString) {
#if defined(USE_GLES) && defined(Q_OS_WIN)
    handleUrl(QUrl("hifi://127.0.0.0"), LookupTrigger::StartupFromSettings);
#else
    if (lookupString.isEmpty()) {
        handleUrl(currentAddressHandle.get(), LookupTrigger::StartupFromSettings);
    } else {
        handleUrl(lookupString, LookupTrigger::StartupFromSettings);
    }
#endif
}

void AddressManager::goBack() {
    if (_backStack.size() > 0) {
        // go to that address
        handleUrl(_backStack.pop(), LookupTrigger::Back);

        if (_backStack.size() == 0) {
            // the back stack is now empty so it is no longer possible to go back - emit that signal
            emit goBackPossible(false);
        }
    }
}

void AddressManager::goForward() {
    if (_forwardStack.size() > 0) {
        // pop a URL from the forwardStack and go to that address
        handleUrl(_forwardStack.pop(), LookupTrigger::Forward);

        if (_forwardStack.size() == 0) {
            // the forward stack is empty so it is no longer possible to go forwards - emit that signal
            emit goForwardPossible(false);
        }
    }
}

void AddressManager::storeCurrentAddress() {
    auto url = currentAddress();

    if (url.scheme() == HIFI_URL_SCHEME_FILE ||
        url.scheme() == HIFI_URL_SCHEME_HTTP || url.scheme() == HIFI_URL_SCHEME_HTTPS ||
        (url.scheme() == URL_SCHEME_HIFI && !url.host().isEmpty())) {
        // TODO -- once Octree::readFromURL no-longer takes over the main event-loop, serverless-domain urls can
        // be loaded over http(s)
        // url.scheme() == HIFI_URL_SCHEME_HTTP ||
        // url.scheme() == HIFI_URL_SCHEME_HTTPS ||
        bool isInErrorState = DependencyManager::get<NodeList>()->getDomainHandler().isInErrorState();
        // the app saves every 5 s: say it once per spell without a world, not every time (after a refusal it went on
        // for as long as the app stayed open)
        static bool notConnectedLogged = false;
        if (isConnected()) {
            notConnectedLogged = false;
            if (isInErrorState) {
                // save the last address visited before the problem url.
                currentAddressHandle.set(lastAddress());
            } else {
                currentAddressHandle.set(url);
            }
        } else if (!notConnectedLogged) {
            notConnectedLogged = true;
            qCWarning(networking) << "Ignoring attempt to save current address because not connected to domain:" << url;
        }
    } else {
        qCWarning(networking) << "Ignoring attempt to save current address with an invalid url:" << url;
    }
}

QString AddressManager::currentPath(bool withOrientation) const {

    if (_positionGetter) {
        QString pathString = "/" + createByteArray(_positionGetter());

        if (withOrientation) {
            if (_orientationGetter) {
                QString orientationString = createByteArray(_orientationGetter());
                pathString += "/" + orientationString;
            } else {
                qCDebug(networking) << "Cannot add orientation to path without a getter for position."
                    << "Call AddressManager::setOrientationGetter to pass a function that will return a glm::quat";
            }

        }

        return pathString;
    } else {
        qCDebug(networking) << "Cannot create address path without a getter for position."
            << "Call AddressManager::setPositionGetter to pass a function that will return a const glm::vec3&";
        return QString();
    }
}

QString AddressManager::currentFacingPath() const {
    if (_positionGetter && _orientationGetter) {
        auto position = _positionGetter();
        auto orientation = _orientationGetter();

        // move the user a couple units away
        const float DISTANCE_TO_USER = 2.0f;
        position += orientation * Vectors::FRONT * DISTANCE_TO_USER;

        // rotate the user by 180 degrees
        orientation = orientation * glm::angleAxis(PI, Vectors::UP);

        return "/" + createByteArray(position) + "/" + createByteArray(orientation);
    } else {
        qCDebug(networking) << "Cannot create address path without a getter for position/orientation.";
        return QString();
    }
}


const JSONCallbackParameters& AddressManager::apiCallbackParameters() {
    static bool hasSetupParameters = false;
    static JSONCallbackParameters callbackParams;

    if (!hasSetupParameters) {
        callbackParams.callbackReceiver = this;
        callbackParams.jsonCallbackMethod = "handleAPIResponse";
        callbackParams.errorCallbackMethod = "handleAPIError";
    }

    return callbackParams;
}

bool AddressManager::handleUrl(const QUrl& lookupUrlIn, LookupTrigger trigger) {

    QUrl lookupUrl = asHifiAddress(lookupUrlIn);   // tivoli:// and darkride:// world links go where hifi:// goes

    if (!lookupUrl.host().isEmpty() && !lookupUrl.path().isEmpty()) {
        // Assignment clients ping for empty url until assigned. Don't spam.
        qCDebug(networking) << "Trying to go to URL" << lookupUrl.toString();
    }

    if (lookupUrl.scheme().isEmpty() && !lookupUrl.path().startsWith("/")) {
        // 'urls' without schemes are taken as domain names, as opposed to
        // simply a path portion of a url, so we need to set the scheme
        lookupUrl.setScheme(URL_SCHEME_HIFI);
    }

    static const QRegularExpression PORT_REGEX = regex_compat::exact("\\d{1,5}(\\/.*)?");
    if(!lookupUrl.scheme().isEmpty() && lookupUrl.host().isEmpty() && PORT_REGEX.match(lookupUrl.path()).hasMatch()) {
        // this is in the form somewhere:<port>, convert it to hifi://somewhere:<port>
        lookupUrl = QUrl(URL_SCHEME_HIFI + "://" + lookupUrl.toString());
    }
    // it should be noted that url's in the form
    // somewhere:<port> are not valid, as that
    // would indicate that the scheme is 'somewhere'
    // use hifi://somewhere:<port> instead

    if (lookupUrl.scheme() == URL_SCHEME_HIFI) {
        if (lookupUrl.host().isEmpty()) {
            // this was in the form hifi:/somewhere or hifi:somewhere.  Fix it by making it hifi://somewhere
            static const QRegularExpression HIFI_SCHEME_REGEX =
                regex_compat::search(URL_SCHEME_HIFI + ":\\/?($|\\w+)", Qt::CaseInsensitive);
            lookupUrl = QUrl(lookupUrl.toString().replace(HIFI_SCHEME_REGEX, URL_SCHEME_HIFI + "://\\1"));
        }

        DependencyManager::get<NodeList>()->flagTimeForConnectionStep(LimitedNodeList::ConnectionStep::LookupAddress);

        // there are 4 possible lookup strings

        // 1. global place name (name of domain or place) - example: sanfrancisco
        // 2. user name (prepended with @) - example: @philip
        // 3. location string (posX,posY,posZ/eulerX,eulerY,eulerZ)
        // 4. domain network address (IP or dns resolvable hostname)

        // use our regex'ed helpers to figure out what we're supposed to do with this
        if (handleUsername(lookupUrl.authority())) {
            // handled a username for lookup

            // save the last visited domain URL.
            _lastVisitedURL = lookupUrl;

            // in case we're failing to connect to where we thought this user was
            // store their username as previous lookup so we can refresh their location via API
            _previousAPILookup = lookupUrl;
        } else {
            // we're assuming this is either a network address or global place name
            // check if it is a network address first
            bool hostChanged;
            if (handleNetworkAddress(lookupUrl.host()
                                     + (lookupUrl.port() == -1 ? "" : ":" + QString::number(lookupUrl.port())), trigger, hostChanged)) {

                // save the last visited domain URL.
                _lastVisitedURL = lookupUrl;

                // a network address lookup clears the previous lookup since we don't expect to re-attempt it
                _previousAPILookup.clear();

                // If the host changed then we have already saved to history
                if (hostChanged) {
                    trigger = Internal;
                }

                // if we were not passed a path, use the index path
                auto path = lookupUrl.path();
                if (path.isEmpty()) {
                    path = INDEX_PATH;
                }

                // clear all domain info
                beforeAddressChange();
                _domainLabel = QString();
                _domainAuthor = QString();
                _domainDescription = QString();
                _domainRestriction = QString();

                // we may have a path that defines a relative viewpoint - if so we should jump to that now
                handlePath(path, trigger);
            } else if (handleDomainID(lookupUrl.host())){
                // save the last visited domain URL.
                _lastVisitedURL = lookupUrl;

                // store this domain ID as the previous lookup in case we're failing to connect and want to refresh API info
                _previousAPILookup = lookupUrl;

                // no place name - this is probably a domain ID
                // try to look up the domain ID on the metaverse API
                attemptDomainIDLookup(lookupUrl.host(), lookupUrl.path(), trigger);
            } else {
                // save the last visited domain URL.
                _lastVisitedURL = lookupUrl;

                // store this place name as the previous lookup in case we fail to connect and want to refresh API info
                _previousAPILookup = lookupUrl;

                // wasn't an address - lookup the place name
                // we may have a path that defines a relative viewpoint - pass that through the lookup so we can go to it after
                if (!lookupUrl.host().isNull() && !lookupUrl.host().isEmpty()) {
                    attemptPlaceNameLookup(lookupUrl.host(), lookupUrl.path(), trigger);
                }
            }
        }

        return true;

    } else if (lookupUrl.toString().startsWith('/')) {
        qCDebug(networking) << "Going to relative path" << lookupUrl.path();

        // a path lookup clears the previous lookup since we don't expect to re-attempt it
        _previousAPILookup.clear();

        // if this is a relative path then handle it as a relative viewpoint
        handlePath(lookupUrl.path(), trigger, true);
        emit lookupResultsFinished();

        return true;
    } else if (lookupUrl.scheme() == HIFI_URL_SCHEME_FILE || lookupUrl.scheme() == HIFI_URL_SCHEME_HTTPS
            || lookupUrl.scheme() == HIFI_URL_SCHEME_HTTP) {
               
        // Save the last visited domain URL.
        _lastVisitedURL = lookupUrl;

        _previousAPILookup.clear();
        beforeAddressChange();
        _shareablePlaceName.clear();
        setDomainInfo(lookupUrl, trigger);
        emit lookupResultsFinished();

        QString path = DOMAIN_SPAWNING_POINT;
        QUrlQuery queryArgs(lookupUrl);
        const QString LOCATION_QUERY_KEY = "location";
        if (queryArgs.hasQueryItem(LOCATION_QUERY_KEY)) {
            path = queryArgs.queryItemValue(LOCATION_QUERY_KEY);
        } else {
            path = DEFAULT_NAMED_PATH;
        }

        handlePath(path, LookupTrigger::Internal, false);
        return true;
    }

    return false;
}

static const QString LOCALHOST = "localhost";

bool isPossiblePlaceName(QString possiblePlaceName) {
    bool result { false };
    int length = possiblePlaceName.length();
    static const int MINIMUM_PLACENAME_LENGTH = 1;
    static const int MAXIMUM_PLACENAME_LENGTH = 64;
    if (possiblePlaceName.toLower() != LOCALHOST &&
        length >= MINIMUM_PLACENAME_LENGTH && length <= MAXIMUM_PLACENAME_LENGTH) {
        static const QRegularExpression PLACE_NAME_REGEX = regex_compat::search("^[0-9A-Za-z](([0-9A-Za-z]|-(?!-))*[^\\W_]$|$)");
        result = PLACE_NAME_REGEX.match(possiblePlaceName).capturedStart(0) == 0;
    }
    return result;
}

bool AddressManager::handleLookupString(const QString& lookupString, bool fromSuggestions) {
    QString sanitizedString = lookupString.trimmed();
    if (!sanitizedString.isEmpty()) {
        // make this a valid hifi URL and handle it off to handleUrl
        return handleUrl(sanitizedString, fromSuggestions ? Suggestions : UserInput);
    }
    return false;
}

const QString DATA_OBJECT_DOMAIN_KEY = "domain";


void AddressManager::handleAPIResponse(QNetworkReply* requestReply) {
    QJsonObject responseObject = QJsonDocument::fromJson(requestReply->readAll()).object();
    QJsonObject dataObject = responseObject["data"].toObject();

    // Lookup succeeded, don't keep re-trying it (especially on server restarts)
    _previousAPILookup.clear();

    // the kept place comes back only from a place or domain-id answer that takes us there (end of goToAddressFromObject);
    // a user's location, an offline place or an answer we can't read leaves none
    _placeDomain = PlaceDomain();

    if (!dataObject.isEmpty()) {
        goToAddressFromObject(dataObject.toVariantMap(), requestReply);
    } else if (responseObject.contains(DATA_OBJECT_DOMAIN_KEY)) {
        goToAddressFromObject(responseObject.toVariantMap(), requestReply);
    }

    emit lookupResultsFinished();
}

const char OVERRIDE_PATH_KEY[] = "override_path";
const char LOOKUP_TRIGGER_KEY[] = "lookup_trigger";
// what a lookup asks for, kept with the request so that a failure can say what it couldn't find
const char LOOKUP_NAME_KEY[] = "lookup_name";
const char LOOKUP_IS_USER_KEY[] = "lookup_is_user";

AddressManager::PlaceDomain AddressManager::placeDomainFromLookup(const QVariantMap& dataObject, bool isUserLookup) {
    // a visit to a user goes where that user's own app says it is: another user's report, which could pair a known
    // world's id with their own server, so it keeps nothing
    const QString PLACE_KEY = "place";
    if (isUserLookup || !(dataObject.contains(PLACE_KEY) || dataObject.contains(DATA_OBJECT_DOMAIN_KEY))) {
        return PlaceDomain();
    }

    // read as goToAddressFromObject reads it: the place (the answer itself for a domain id), its root, its domain
    const QVariantMap locationMap = dataObject.contains(PLACE_KEY) ? dataObject[PLACE_KEY].toMap() : dataObject;
    const QString ONLINE_KEY = "online";
    if (locationMap.contains(ONLINE_KEY) && !locationMap[ONLINE_KEY].toBool()) {
        return PlaceDomain();
    }
    QVariantMap rootMap = locationMap["root"].toMap();
    if (rootMap.isEmpty()) {
        rootMap = locationMap;
    }
    const QVariantMap domainObject = rootMap[DATA_OBJECT_DOMAIN_KEY].toMap();

    PlaceDomain found;
    found.id = QUuid(domainObject["id"].toString());
    // the name goToAddressFromObject shows: the place's, else the domain's temporary or default place name
    found.name = rootMap["name"].toString();
    if (found.name.isEmpty()) {
        found.name = domainObject.contains("name") ? domainObject["name"].toString()
                                                   : domainObject["default_place_name"].toString();
    }
    if (found.id.isNull() || found.name.isEmpty()) {
        return PlaceDomain();
    }
    return found;
}

void AddressManager::goToAddressFromObject(const QVariantMap& dataObject, const QNetworkReply* reply) {

    const QString DATA_OBJECT_PLACE_KEY = "place";
    const QString DATA_OBJECT_USER_LOCATION_KEY = "location";

    QVariantMap locationMap;
    if (dataObject.contains(DATA_OBJECT_PLACE_KEY)) {
        locationMap = dataObject[DATA_OBJECT_PLACE_KEY].toMap();
    } else if (dataObject.contains(DATA_OBJECT_DOMAIN_KEY)) {
        locationMap = dataObject;
    } else {
        locationMap = dataObject[DATA_OBJECT_USER_LOCATION_KEY].toMap();
    }

    if (!locationMap.isEmpty()) {
        const QString LOCATION_API_ROOT_KEY = "root";
        const QString LOCATION_API_DOMAIN_KEY = "domain";
        const QString LOCATION_API_ONLINE_KEY = "online";

        if (!locationMap.contains(LOCATION_API_ONLINE_KEY)
            || locationMap[LOCATION_API_ONLINE_KEY].toBool()) {

            QVariantMap rootMap = locationMap[LOCATION_API_ROOT_KEY].toMap();
            if (rootMap.isEmpty()) {
                rootMap = locationMap;
            }

            QVariantMap domainObject = rootMap[LOCATION_API_DOMAIN_KEY].toMap();

            if (!domainObject.isEmpty()) {
                const QString DOMAIN_NETWORK_ADDRESS_KEY = "network_address";
                const QString DOMAIN_NETWORK_PORT_KEY = "network_port";
                const QString DOMAIN_ICE_SERVER_ADDRESS_KEY = "ice_server_address";

                DependencyManager::get<NodeList>()->flagTimeForConnectionStep(LimitedNodeList::ConnectionStep::HandleAddress);

                const QString DOMAIN_ID_KEY = "id";
                QString domainIDString = domainObject[DOMAIN_ID_KEY].toString();
                QUuid domainID(domainIDString);

                beforeAddressChange();
                _domainLabel = domainObject["label"].toString();
                _domainAuthor = domainObject["author"].toString();
                _domainDescription = domainObject["description"].toString();
                _domainRestriction = domainObject["restriction"].toString();

                if (domainObject.contains(DOMAIN_NETWORK_ADDRESS_KEY)) {
                    QString domainHostname = domainObject[DOMAIN_NETWORK_ADDRESS_KEY].toString();

                    quint16 domainPort = domainObject.contains(DOMAIN_NETWORK_PORT_KEY)
                        ? domainObject[DOMAIN_NETWORK_PORT_KEY].toUInt()
                        : DEFAULT_DOMAIN_SERVER_PORT;

                    qCDebug(networking) << "Possible domain change required to connect to" << domainHostname
                        << "on" << domainPort;
                    QUrl domainURL;
                    domainURL.setScheme(URL_SCHEME_HIFI);
                    domainURL.setHost(domainHostname);
                    if (domainPort > 0) {
                        domainURL.setPort(domainPort);
                    }
                    emit possibleDomainChangeRequired(domainURL, domainID);
                } else {
                    QString iceServerAddress = domainObject[DOMAIN_ICE_SERVER_ADDRESS_KEY].toString();

                    qCDebug(networking_ice) << "Possible domain change required to connect to domain with ID" << domainID
                        << "via ice-server at" << iceServerAddress;

                    emit possibleDomainChangeRequiredViaICEForID(iceServerAddress, domainID);
                }

                LookupTrigger trigger = (LookupTrigger) reply->property(LOOKUP_TRIGGER_KEY).toInt();


                // set our current root place id to the ID that came back
                const QString PLACE_ID_KEY = "id";
                _rootPlaceID = rootMap[PLACE_ID_KEY].toUuid();

                // set our current root place name to the name that came back
                const QString PLACE_NAME_KEY = "name";
                QString placeName = rootMap[PLACE_NAME_KEY].toString();

                if (placeName.isEmpty()) {
                    // we didn't get a set place name, check if there is a default or temporary domain name to use
                    const QString TEMPORARY_DOMAIN_NAME_KEY = "name";
                    const QString DEFAULT_DOMAIN_NAME_KEY = "default_place_name";

                    if (domainObject.contains(TEMPORARY_DOMAIN_NAME_KEY)) {
                        placeName = domainObject[TEMPORARY_DOMAIN_NAME_KEY].toString();
                    } else if (domainObject.contains(DEFAULT_DOMAIN_NAME_KEY)) {
                        placeName = domainObject[DEFAULT_DOMAIN_NAME_KEY].toString();
                    }
                }

                if (!placeName.isEmpty()) {
                    if (setHost(placeName, trigger)) {
                        trigger = LookupTrigger::Internal;
                    }
                } else {
                    if (setHost(domainIDString, trigger)) {
                        trigger = LookupTrigger::Internal;
                    }
                }

                // check if we had a path to override the path returned
                QString overridePath = reply->property(OVERRIDE_PATH_KEY).toString();

                if (!overridePath.isEmpty() && overridePath != "/") {
                    // make sure we don't re-handle an overriden path if this was a refresh of info from API
                    if (trigger != LookupTrigger::AttemptedRefresh) {
                        handlePath(overridePath, trigger);
                    }
                } else {
                    // take the path that came back
                    const QString PLACE_PATH_KEY = "path";
                    QString returnedPath = locationMap[PLACE_PATH_KEY].toString();

                    bool shouldFaceViewpoint = locationMap.contains(LOCATION_API_ONLINE_KEY);

                    if (!returnedPath.isEmpty()) {
                        if (shouldFaceViewpoint) {
                            // try to parse this returned path as a viewpoint, that's the only thing it could be for now
                            if (!handleViewpoint(returnedPath, shouldFaceViewpoint, trigger)) {
                                qCDebug(networking) << "Received a location path that was could not be handled as a viewpoint -"
                                    << returnedPath;
                            }
                        } else {
                            handlePath(returnedPath, trigger);
                        }
                    } else {
                        // we're going to hit the index path, set that as the _newHostLookupPath
                        _newHostLookupPath = INDEX_PATH;

                        // we didn't override the path or get one back - ask the DS for the viewpoint of its index path
                        // which we will jump to if it exists
                        // TODO: this doesnt always work
                        emit pathChangeRequired(INDEX_PATH);
                    }
                }

                // keep what the metaverse gave for this place, last: after this answer's own moves (setHost, the path),
                // so nothing on this path clears it again. A visit to a user keeps nothing.
                _placeDomain = placeDomainFromLookup(dataObject, reply && reply->property(LOOKUP_IS_USER_KEY).toBool());

            } else {
                qCDebug(networking) << "Received an address manager API response with no domain key. Cannot parse.";
                qCDebug(networking) << locationMap;
            }
        } else {
            // we've been told that this result exists but is offline, emit our signal so the application can handle
            emit lookupResultIsOffline(reply ? reply->property(LOOKUP_NAME_KEY).toString() : QString(),
                                       reply && reply->property(LOOKUP_IS_USER_KEY).toBool());
        }
    } else {
        qCDebug(networking) << "Received an address manager API response with no location key or place key. Cannot parse.";
        qCDebug(networking) << locationMap;
    }
}

void AddressManager::handleAPIError(QNetworkReply* errorReply) {
    qCDebug(networking) << "AddressManager API error -" << errorReply->error() << "-" << errorReply->errorString();

    // a failed lookup keeps no place, even if we stay where we were
    _placeDomain = PlaceDomain();

    if (errorReply->error() == QNetworkReply::ContentNotFoundError) {
        // if this is a lookup that has no result, don't keep re-trying it
        _previousAPILookup.clear();

        emit lookupResultIsNotFound(errorReply->property(LOOKUP_NAME_KEY).toString(),
                                    errorReply->property(LOOKUP_IS_USER_KEY).toBool());
    } else if (errorReply->error() == QNetworkReply::AuthenticationRequiredError) {
        // refused (401): the sign-in has ended; AccountManager signs out and the sign-in screen comes back. Not
        // retried: the same lookup would be refused again until someone signs in
        _previousAPILookup.clear();

        emit lookupResultIsRefused(errorReply->property(LOOKUP_NAME_KEY).toString(),
                                   errorReply->property(LOOKUP_IS_USER_KEY).toBool());
    }

    emit lookupResultsFinished();
}

void AddressManager::attemptPlaceNameLookup(const QString& lookupString, const QString& overridePath, LookupTrigger trigger) {
    // assume this is a place name and see if we can get any info on it
    QString placeName = QUrl::toPercentEncoding(lookupString);

    QVariantMap requestParams;
    requestParams.insert(LOOKUP_NAME_KEY, lookupString);

    // if the user asked for a specific path with this lookup then keep it with the request so we can use it later
    if (!overridePath.isEmpty()) {
        requestParams.insert(OVERRIDE_PATH_KEY, overridePath);
    }

    // remember how this lookup was triggered for history storage handling later
    requestParams.insert(LOOKUP_TRIGGER_KEY, static_cast<int>(trigger));

    DependencyManager::get<AccountManager>()->sendRequest(GET_PLACE.arg(placeName),
                                              AccountManagerAuth::None,
                                              QNetworkAccessManager::GetOperation,
                                              apiCallbackParameters(),
                                              QByteArray(), NULL, requestParams);
}

const QString GET_DOMAIN_ID = "/api/v1/domains/%1";

void AddressManager::attemptDomainIDLookup(const QString& lookupString, const QString& overridePath, LookupTrigger trigger) {
    // assume this is a domain ID and see if we can get any info on it
    QString domainID = QUrl::toPercentEncoding(lookupString);

    QVariantMap requestParams;

    // if the user asked for a specific path with this lookup then keep it with the request so we can use it later
    if (!overridePath.isEmpty()) {
        requestParams.insert(OVERRIDE_PATH_KEY, overridePath);
    }

    // remember how this lookup was triggered for history storage handling later
    requestParams.insert(LOOKUP_TRIGGER_KEY, static_cast<int>(trigger));

    DependencyManager::get<AccountManager>()->sendRequest(GET_DOMAIN_ID.arg(domainID),
                                                AccountManagerAuth::None,
                                                QNetworkAccessManager::GetOperation,
                                                apiCallbackParameters(),
                                                QByteArray(), NULL, requestParams);
}

bool AddressManager::handleNetworkAddress(const QString& lookupString, LookupTrigger trigger, bool& hostChanged) {
    const QString IP_ADDRESS_REGEX_STRING = "^((?:(?:[0-9]|[1-9][0-9]|1[0-9]{2}|2[0-4][0-9]|25[0-5])\\.){3}"
        "(?:[0-9]|[1-9][0-9]|1[0-9]{2}|2[0-4][0-9]|25[0-5]))(?::(\\d{1,5}))?$";

    const QString HOSTNAME_REGEX_STRING = "^((?:[A-Z0-9]|[A-Z0-9][A-Z0-9\\-]{0,61}[A-Z0-9])"
        "(?:\\.(?:[A-Z0-9]|[A-Z0-9][A-Z0-9\\-]{0,61}[A-Z0-9]))+|localhost)(?::(\\d{1,5}))?$";

    static const QRegularExpression IP_ADDRESS_REGEX = regex_compat::search(IP_ADDRESS_REGEX_STRING);
    const QRegularExpressionMatch ipAddressMatch = IP_ADDRESS_REGEX.match(lookupString);

    if (ipAddressMatch.hasMatch()) {
        QString domainIPString = ipAddressMatch.captured(1);

        quint16 domainPort = 0;
        if (!ipAddressMatch.captured(2).isEmpty()) {
            domainPort = (quint16) ipAddressMatch.captured(2).toInt();
        }

        emit lookupResultsFinished();
        QUrl domainURL;
        domainURL.setScheme(URL_SCHEME_HIFI);
        domainURL.setHost(domainIPString);
        if (domainPort > 0) {
            domainURL.setPort(domainPort);
        }
        hostChanged = setDomainInfo(domainURL, trigger);

        return true;
    }

    static const QRegularExpression HOSTNAME_REGEX = regex_compat::search(HOSTNAME_REGEX_STRING, Qt::CaseInsensitive);
    const QRegularExpressionMatch hostnameMatch = HOSTNAME_REGEX.match(lookupString);

    if (hostnameMatch.hasMatch()) {
        QString domainHostname = hostnameMatch.captured(1);

        quint16 domainPort = 0;

        if (!hostnameMatch.captured(2).isEmpty()) {
            domainPort = (quint16)hostnameMatch.captured(2).toInt();
        }

        emit lookupResultsFinished();
        QUrl domainURL;
        domainURL.setScheme(URL_SCHEME_HIFI);
        domainURL.setHost(domainHostname);
        if (domainPort > 0) {
            domainURL.setPort(domainPort);
        }
        hostChanged = setDomainInfo(domainURL, trigger);

        return true;
    }

    hostChanged = false;

    return false;
}

bool AddressManager::handleDomainID(const QString& host) {
    const QString UUID_REGEX_STRING = "[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}";

    static const QRegularExpression DOMAIN_ID_REGEX = regex_compat::search(UUID_REGEX_STRING, Qt::CaseInsensitive);
    return DOMAIN_ID_REGEX.match(host).hasMatch();
}

void AddressManager::handlePath(const QString& path, LookupTrigger trigger, bool wasPathOnly) {
    if (!handleViewpoint(path, false, trigger, wasPathOnly)) {
        qCDebug(networking) << "User entered path could not be handled as a viewpoint - " << path <<
                            "- will attempt to ask domain-server to resolve.";

        if (!wasPathOnly) {
            // if we received a path with a host then we need to remember what it was here so we can not
            // double set add to the history stack once handle viewpoint is called with the result
            _newHostLookupPath = path;
        } else {
            // clear the _newHostLookupPath so it doesn't match when this return comes in
            _newHostLookupPath = QString();
        }

        emit pathChangeRequired(path);
    }
}

AddressManager::Viewpoint AddressManager::parseViewpoint(const QString& viewpointString) {
    const QString FLOAT_REGEX_STRING = "([-+]?[0-9]*\\.?[0-9]+(?:[eE][-+]?[0-9]+)?)";
    const QString SPACED_COMMA_REGEX_STRING = "\\s*,\\s*";
    const QString POSITION_REGEX_STRING = QString("\\/") + FLOAT_REGEX_STRING + SPACED_COMMA_REGEX_STRING +
        FLOAT_REGEX_STRING + SPACED_COMMA_REGEX_STRING + FLOAT_REGEX_STRING + "\\s*(?:$|\\/)";
    const QString QUAT_REGEX_STRING = QString("\\/") + FLOAT_REGEX_STRING + SPACED_COMMA_REGEX_STRING +
        FLOAT_REGEX_STRING + SPACED_COMMA_REGEX_STRING + FLOAT_REGEX_STRING + SPACED_COMMA_REGEX_STRING +
        FLOAT_REGEX_STRING + "\\s*$";

    static const QRegularExpression POSITION_REGEX = regex_compat::search(POSITION_REGEX_STRING);
    static const QRegularExpression QUAT_REGEX = regex_compat::search(QUAT_REGEX_STRING);
    const QRegularExpressionMatch positionMatch = POSITION_REGEX.match(viewpointString);

    Viewpoint viewpoint;

    if (positionMatch.hasMatch()) {
        // we have at least a position, so emit our signal to say we need to change position
        glm::vec3 newPosition(
            positionMatch.captured(1).toFloat(),
            positionMatch.captured(2).toFloat(),
            positionMatch.captured(3).toFloat()
        );

        if (!isNaN(newPosition)) {
            glm::quat newOrientation;

            const int positionLength = positionMatch.capturedLength(0);
            QRegularExpressionMatch orientationMatch;

            bool orientationChanged = false;

            // we may also have an orientation
            if (
                viewpointString[positionLength - 1] == QChar('/') &&
                (orientationMatch = QUAT_REGEX.match(viewpointString, positionLength - 1)).hasMatch()
            ) {
                newOrientation = glm::normalize(
                    glm::quat(
                        orientationMatch.captured(4).toFloat(),
                        orientationMatch.captured(1).toFloat(),
                        orientationMatch.captured(2).toFloat(),
                        orientationMatch.captured(3).toFloat()
                    )
                );

                if (
                    !isNaN(newOrientation.x) && !isNaN(newOrientation.y) &&
                    !isNaN(newOrientation.z) && !isNaN(newOrientation.w)
                ) {
                    orientationChanged = true;
                } else {
                    qCDebug(networking)
                        << "Orientation parsed from lookup string is invalid. Won't use for location change."
                        << viewpointString;
                }
            }

            viewpoint.success = true;
            viewpoint.position = newPosition;
            viewpoint.orientationChanged = orientationChanged;
            viewpoint.orientation = newOrientation;
            return viewpoint;

        } else {
            qCDebug(networking) << "Could not jump to position from lookup string because it has an invalid value.";

            viewpoint.success = false;
            return viewpoint;
        }
    } else {
        viewpoint.success = false;
        return viewpoint;
    }
}

bool AddressManager::handleViewpoint(const QString& viewpointString, bool shouldFace, LookupTrigger trigger,
                                     bool definitelyPathOnly, const QString& pathString) {

    Viewpoint viewpoint = parseViewpoint(viewpointString);
   
    if (!viewpoint.success) {
        return false;
    }

    // We need to use definitelyPathOnly, pathString and _newHostLookupPath to determine if the current address
    // should be stored in the history before we ask for a position/orientation change. A relative path that was
    // not associated with a host lookup should always trigger a history change (definitelyPathOnly) and a viewpointString
    // with a non empty pathString (suggesting this is the result of a lookup with the domain-server) that does not match
    // _newHostLookupPath should always trigger a history change.
    //
    // We use _newHostLookupPath to determine if the client has already stored its last address
    // before moving to a new host thanks to the information in the same lookup URL.

    if (definitelyPathOnly || (!pathString.isEmpty() && pathString != _newHostLookupPath)
        || trigger == Back || trigger == Forward) {
        addCurrentAddressToHistory(trigger);
    }

    emit locationChangeRequired(viewpoint.position, viewpoint.orientationChanged,
        trigger == LookupTrigger::VisitUserFromPAL ? cancelOutRollAndPitch(viewpoint.orientation): viewpoint.orientation,
        shouldFace
    );

    return true;
}

const QString GET_USER_LOCATION = "/api/v1/users/%1/location";

bool AddressManager::handleUsername(const QString& lookupString) {
    const QString USERNAME_REGEX_STRING = "^@(\\S+)";

    static const QRegularExpression USERNAME_REGEX = regex_compat::search(USERNAME_REGEX_STRING);
    const QRegularExpressionMatch usernameMatch = USERNAME_REGEX.match(lookupString);

    if (usernameMatch.hasMatch()) {
        goToUser(usernameMatch.captured(1));
        return true;
    }

    return false;
}

bool AddressManager::setHost(const QString& host, LookupTrigger trigger, quint16 port) {
    bool hostHasChanged = QString::compare(host, _domainURL.host(), Qt::CaseInsensitive);
    if (hostHasChanged || port != _domainURL.port()) {
        addCurrentAddressToHistory(trigger);

        beforeAddressChange();
        _domainURL = QUrl();
        _domainURL.setScheme(URL_SCHEME_HIFI);
        _domainURL.setHost(host);
        if (port > 0) {
            _domainURL.setPort(port);
        }

        // any host change should clear the shareable place name
        _shareablePlaceName.clear();

        if (hostHasChanged) {
            emit hostChanged(host);
        }

        return true;
    }

    return false;
}

bool AddressManager::setDomainInfo(const QUrl& domainURL, LookupTrigger trigger) {
    const QString hostname = domainURL.host();
    quint16 port = domainURL.port();
    bool emitHostChanged { false };
    // Check if domain handler is in error state. always emit host changed if true.
    bool isInErrorState = DependencyManager::get<NodeList>()->getDomainHandler().isInErrorState();

    if (domainURL != _domainURL || isInErrorState) {
        addCurrentAddressToHistory(trigger);
        emitHostChanged = true;
    }

    beforeAddressChange();
    _domainURL = domainURL;
    _shareablePlaceName.clear();

    // clear any current place information
    _rootPlaceID = QUuid();
    _placeDomain = PlaceDomain();  // an address, a local server or a file: no place lookup brought us here

    if (_domainURL.scheme() == URL_SCHEME_HIFI) {
        qCDebug(networking) << "Possible domain change required to connect to domain at" << hostname << "on" << port;
    } else {
        qCDebug(networking) << "Possible domain change required to serverless domain: " << domainURL.toString();
    }

    DependencyManager::get<NodeList>()->flagTimeForConnectionStep(LimitedNodeList::ConnectionStep::HandleAddress);

    if (emitHostChanged) {
        emit hostChanged(domainURL.host());
    }
    emit possibleDomainChangeRequired(_domainURL, QUuid());

    return emitHostChanged;
}


void AddressManager::goToUser(const QString& username, bool shouldMatchOrientation) {
    QString formattedUsername = QUrl::toPercentEncoding(username);

    // for history storage handling we remember how this lookup was triggered - for a username it's always user input
    QVariantMap requestParams;
    requestParams.insert(LOOKUP_TRIGGER_KEY, static_cast<int>(
        shouldMatchOrientation ? LookupTrigger::UserInput : LookupTrigger::VisitUserFromPAL
    ));
    requestParams.insert(LOOKUP_NAME_KEY, username);
    requestParams.insert(LOOKUP_IS_USER_KEY, true);
    // this is a username - pull the captured name and lookup that user's location
    DependencyManager::get<AccountManager>()->sendRequest(GET_USER_LOCATION.arg(formattedUsername),
                                              AccountManagerAuth::Optional,
                                              QNetworkAccessManager::GetOperation,
                                              apiCallbackParameters(),
                                              QByteArray(), nullptr, requestParams);
}

bool AddressManager::canGoBack() const {
    return (_backStack.size() > 0);
}

bool AddressManager::canGoForward() const {
    return (_forwardStack.size() > 0);
}

void AddressManager::reconnect() {
    LookupTrigger trigger = LookupTrigger::Internal;
    QUrl urlToRefresh = currentAddress(); // _lastVisitedURL;
    handleUrl(EMPTY_HIFI_ADDRESS, trigger);
    QTimer::singleShot(1000, [=](){
        handleUrl(urlToRefresh , trigger);
    });
}

void AddressManager::refreshPreviousLookup() {
    // if we have a non-empty previous lookup, fire it again now (but don't re-store it in the history)
    if (!_previousAPILookup.isEmpty()) {
        handleUrl(_previousAPILookup, LookupTrigger::AttemptedRefresh);
    } else {
        handleUrl(currentAddress(), LookupTrigger::AttemptedRefresh);
    }
}

void AddressManager::copyAddress() {
    if (QThread::currentThread() != qApp->thread()) {
        QMetaObject::invokeMethod(qApp, "copyToClipboard", Q_ARG(QString, currentShareableAddress().toString()));
        return;
    }
    // assume that the address is being copied because the user wants a shareable address
    QGuiApplication::clipboard()->setText(currentShareableAddress().toString());
}

void AddressManager::copyPath() {
    if (QThread::currentThread() != qApp->thread()) {
        QMetaObject::invokeMethod(qApp, "copyToClipboard", Q_ARG(QString, currentPath()));
        return;
    }

    QGuiApplication::clipboard()->setText(currentPath());
}

QString AddressManager::getDomainID() const {
    return DependencyManager::get<NodeList>()->getDomainHandler().getUUID().toString();
}

void AddressManager::handleShareableNameAPIResponse(QNetworkReply* requestReply) {
    // make sure that this response is for the domain we're currently connected to
    auto domainID = DependencyManager::get<NodeList>()->getDomainHandler().getUUID();

    if (requestReply->url().toString().contains(uuidStringWithoutCurlyBraces(domainID))) {
        // check for a name or default name in the API response

        QJsonObject responseObject = QJsonDocument::fromJson(requestReply->readAll()).object();
        QJsonObject domainObject = responseObject["domain"].toObject();

        const QString DOMAIN_NAME_KEY = "name";
        const QString DOMAIN_DEFAULT_PLACE_NAME_KEY = "default_place_name";

        bool shareableNameChanged { false };

        if (domainObject[DOMAIN_NAME_KEY].isString()) {
            _shareablePlaceName = domainObject[DOMAIN_NAME_KEY].toString();
            shareableNameChanged = true;
        } else if (domainObject[DOMAIN_DEFAULT_PLACE_NAME_KEY].isString()) {
            _shareablePlaceName = domainObject[DOMAIN_DEFAULT_PLACE_NAME_KEY].toString();
            shareableNameChanged = true;
        }

        if (shareableNameChanged) {
            qCDebug(networking) << "AddressManager shareable name changed to" << _shareablePlaceName;
        }
    }
}

void AddressManager::lookupShareableNameForDomainID(const QUuid& domainID) {

    // if we get to a domain via IP/hostname, often the address is only reachable by this client
    // and not by other clients on the LAN or Internet

    // to work around this we use the ID to lookup the default place name, and if it exists we
    // then use that for the copiable address

    // it only makes sense to lookup a shareable default name if we don't have a place name
    if (getPlaceName().isEmpty()) {
        JSONCallbackParameters callbackParams;

        // no error callback handling
        // in the case of an error we simply assume there is no default place name
        callbackParams.callbackReceiver = this;
        callbackParams.jsonCallbackMethod = "handleShareableNameAPIResponse";

        DependencyManager::get<AccountManager>()->sendRequest(GET_DOMAIN_ID.arg(uuidStringWithoutCurlyBraces(domainID)),
                                                              AccountManagerAuth::None,
                                                              QNetworkAccessManager::GetOperation,
                                                              callbackParams);
    }
}

void AddressManager::addCurrentAddressToHistory(LookupTrigger trigger) {

    // if we're cold starting and this is called for the first address (from settings) we don't do anything
    if (trigger != LookupTrigger::StartupFromSettings
        && trigger != LookupTrigger::DomainPathResponse
        && trigger != LookupTrigger::AttemptedRefresh) {

        if (trigger == LookupTrigger::Back) {
            // we're about to push to the forward stack
            // if it's currently empty emit our signal to say that going forward is now possible
            if (_forwardStack.size() == 0) {
                emit goForwardPossible(true);
            }

            // when the user is going back, we move the current address to the forward stack
            // and do not but it into the back stack
            _forwardStack.push(currentAddress());
        } else {
            if (trigger == LookupTrigger::UserInput || trigger == LookupTrigger::VisitUserFromPAL) {
                // anyime the user has actively triggered an address we know we should clear the forward stack
                _forwardStack.clear();

                emit goForwardPossible(false);
            }

            // we're about to push to the back stack
            // if it's currently empty emit our signal to say that going backward is now possible
            if (_backStack.size() == 0) {
                emit goBackPossible(true);
            }

            // unless this was triggered from the result of a named path lookup, add the current address to the history
            _backStack.push(currentAddress());
        }
    }
}

QString AddressManager::getPlaceName() const {
    if (!_shareablePlaceName.isEmpty()) {
        return _shareablePlaceName;
    }
    if (isPossiblePlaceName(_domainURL.host())) {
        return _domainURL.host();
    }
    return QString();
}
