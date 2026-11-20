//
//  AccountManager.cpp
//  libraries/networking/src
//
//  Created by Stephen Birarda on 2/18/2014.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include <cmath>
#include "AccountManager.h"

#include <memory>

#include <QtCore/QDataStream>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMap>
#include <QtCore/QStringList>
#include <QtCore/QStandardPaths>

#include <PathUtils.h>
#include <QtCore/QUrlQuery>
#include <QtCore/QThreadPool>
#include <QtNetwork/QHttpMultiPart>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QSslConfiguration>
#include <qthread.h>

#include <SettingHandle.h>

#include "NetworkLogging.h"
#include "NodeList.h"
#include "PrivateFileCache.h"
#include "udt/PacketHeaders.h"
#include "RSAKeypairGenerator.h"
#include "SharedUtil.h"
#include <shared/WireStream.h>


const bool VERBOSE_HTTP_REQUEST_DEBUGGING = false;

Q_DECLARE_METATYPE(OAuthAccessToken)
Q_DECLARE_METATYPE(DataServerAccountInfo)
Q_DECLARE_METATYPE(QNetworkAccessManager::Operation)
Q_DECLARE_METATYPE(JSONCallbackParameters)

const QString ACCOUNTS_GROUP = "accounts";

const int POST_SETTINGS_INTERVAL = 10 * MSECS_PER_SECOND;
const int PULL_SETTINGS_RETRY_INTERVAL = 2 * MSECS_PER_SECOND;
const int MAX_PULL_RETRIES = 10;

JSONCallbackParameters::JSONCallbackParameters(QObject* callbackReceiver,
    const QString& jsonCallbackMethod,
    const QString& errorCallbackMethod,
    const QJsonObject& callbackData) :
    callbackReceiver(callbackReceiver),
    jsonCallbackMethod(jsonCallbackMethod),
    errorCallbackMethod(errorCallbackMethod),
    callbackData(callbackData)
{

}

QJsonObject AccountManager::dataObjectFromResponse(QNetworkReply* requestReply) {
    QJsonObject jsonObject = QJsonDocument::fromJson(requestReply->readAll()).object();

    static const QString STATUS_KEY = "status";
    static const QString DATA_KEY = "data";

    if (jsonObject.contains(STATUS_KEY) && jsonObject[STATUS_KEY] == "success" && jsonObject.contains(DATA_KEY)) {
        return jsonObject[DATA_KEY].toObject();
    } else {
        return QJsonObject();
    }
}

AccountManager::AccountManager(bool accountSettingsEnabled, UserAgentGetter userAgentGetter) :
    _userAgentGetter(userAgentGetter),
    _authURL(),
    _accountSettingsEnabled(accountSettingsEnabled)
{
    qRegisterMetaType<OAuthAccessToken>("OAuthAccessToken");
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)  // Qt 6 registers the stream operators with the type
    qRegisterMetaTypeStreamOperators<OAuthAccessToken>("OAuthAccessToken");
#endif

    qRegisterMetaType<DataServerAccountInfo>("DataServerAccountInfo");
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)  // Qt 6 registers the stream operators with the type
    qRegisterMetaTypeStreamOperators<DataServerAccountInfo>("DataServerAccountInfo");
#endif

    qRegisterMetaType<QNetworkAccessManager::Operation>("QNetworkAccessManager::Operation");
    qRegisterMetaType<JSONCallbackParameters>("JSONCallbackParameters");

    qRegisterMetaType<QHttpMultiPart*>("QHttpMultiPart*");

    qRegisterMetaType<AccountManagerAuth::Type>();
    connect(this, &AccountManager::loginComplete, this, &AccountManager::uploadPublicKey);
    connect(this, &AccountManager::loginComplete, this, &AccountManager::requestAccountSettings);

    _pullSettingsRetryTimer = new QTimer(this);
    _pullSettingsRetryTimer->setSingleShot(true);
    _pullSettingsRetryTimer->setInterval(PULL_SETTINGS_RETRY_INTERVAL);
    connect(_pullSettingsRetryTimer, &QTimer::timeout, this, &AccountManager::requestAccountSettings);

    _postSettingsTimer = new QTimer(this);
    _postSettingsTimer->setInterval(POST_SETTINGS_INTERVAL);
    connect(this, SIGNAL(accountSettingsLoaded()), _postSettingsTimer, SLOT(start()));
    connect(this, &AccountManager::logoutComplete, _postSettingsTimer, &QTimer::stop);
    connect(_postSettingsTimer, &QTimer::timeout, this, &AccountManager::postAccountSettings);
    connect(qApp, &QCoreApplication::aboutToQuit, this, &AccountManager::postAccountSettings);
}

const QString ACCOUNT_MANAGER_REQUESTED_SCOPE = "owner";

void AccountManager::logout() {
    // the settings go up with the token they belong to; a token the metaverse has refused would only be refused again
    if (!_signInEnding) {
        postAccountSettings();
    }
    // a pull still retrying stops here: signed out, there are no settings of ours to fetch
    _pullSettingsRetryTimer->stop();
    _numPullRetries = 0;
    _refreshAfterRefusal = false;
    _tokenFromRefusalRefresh.clear();

    // the account's private files kept on this computer go with the sign-in (its own sign-out, or the metaverse ending
    // it: endSignIn), and no download uses them until the next profile answer
    PrivateFileCache::signedOut();

    // a logout means we want to delete the DataServerAccountInfo we currently have for this URL, in-memory and in file
    _accountInfo = DataServerAccountInfo();

    // remove this account from the account settings file
    removeAccountFromFile();

    emit logoutComplete();
    // the username has changed to blank
    emit usernameChanged(QString());

    _settings.loggedOut();
}

QString accountFileDir() {
#if defined(Q_OS_ANDROID)
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/../files";
#else
    // the application data directory, which a sandboxed server moves (PathUtils::getAppDataPath)
    QString dir = PathUtils::getAppDataPath();
    if (dir.endsWith('/')) {
        dir.chop(1);
    }
    return dir;
#endif
}

QString accountFilePath() {
    return accountFileDir() + "/AccountInfo.bin";
}

QVariantMap accountMapFromFile(bool& success) {
    QFile accountFile { accountFilePath() };

    if (accountFile.open(QIODevice::ReadOnly)) {
        // grab the current QVariantMap from the settings file
        QDataStream readStream(&accountFile);
        hifi::stream::pin(readStream);
        QVariantMap accountMap;

        readStream >> accountMap;

        // close the file now that we have read the data
        accountFile.close();

        success = true;

        return accountMap;
    } else {
        // failed to open file, return empty QVariantMap
        // there was only an error if the account file existed when we tried to load it
        success = !accountFile.exists();

        return QVariantMap();
    }
}

void AccountManager::setAuthURL(const QUrl& authURL) {
    if (_authURL != authURL) {
        _authURL = authURL;

        qCDebug(networking) << "AccountManager URL for authenticated requests has been changed to" << qPrintable(_authURL.toString());

        // check if there are existing access tokens to load from settings
        QFile accountsFile { accountFilePath() };
        bool loadedMap = false;
        auto accountsMap = accountMapFromFile(loadedMap);

        if (accountsFile.exists() && loadedMap) {
            // pull out the stored account info and store it in memory
            _accountInfo = accountsMap[_authURL.toString()].value<DataServerAccountInfo>();

            qCDebug(networking) << "Found metaverse API account information for" << qPrintable(_authURL.toString());
        } else {
            qCWarning(networking) << "Unable to load account file. No existing account settings will be loaded.";
        }

        if (_isAgent && !_accountInfo.getAccessToken().token.isEmpty()) {
            // refresh the profile even when one is cached: the username may have changed on the metaverse
            requestProfile();
        }

        // prepare to refresh our token if it is about to expire
        if (needsToRefreshToken()) {
            refreshAccessToken();
        }

        if (isLoggedIn()) {
            emit loginComplete(_authURL);
        }

        // tell listeners that the auth endpoint has changed
        emit authEndpointChanged();
    }
}

void AccountManager::setSessionID(const QUuid& sessionID) {
    if (_sessionID != sessionID) {
        qCDebug(networking) << "Metaverse session ID changed to" << uuidStringWithoutCurlyBraces(sessionID);
        _sessionID = sessionID;
    }
}

QNetworkRequest AccountManager::createRequest(QString path, AccountManagerAuth::Type authType) {
    QNetworkRequest networkRequest;
    // requests that carry the account's token or secrets follow redirects only within the metaverse's own origin
    networkRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    networkRequest.setHeader(QNetworkRequest::UserAgentHeader, _userAgentGetter());

    networkRequest.setRawHeader(METAVERSE_SESSION_ID_HEADER,
                                uuidStringWithoutCurlyBraces(_sessionID).toLocal8Bit());

    QUrl requestURL = _authURL;

    if (requestURL.isEmpty()) {  // Assignment client doesn't set _authURL.
        requestURL = getMetaverseServerURL();
    }

    int queryStringLocation = path.indexOf("?");
    if (path.startsWith("/")) {
        requestURL.setPath(path.left(queryStringLocation));
    } else {
        requestURL.setPath("/" + path.left(queryStringLocation));
    }

    if (queryStringLocation >= 0) {
        QUrlQuery query(path.mid(queryStringLocation+1));
        requestURL.setQuery(query);
    }

    if (authType != AccountManagerAuth::None ) {
        if (hasValidAccessToken()) {
            networkRequest.setRawHeader(ACCESS_TOKEN_AUTHORIZATION_HEADER,
                                        _accountInfo.getAccessToken().authorizationHeaderValue());
        } else {
            if (authType == AccountManagerAuth::Required) {
                qCDebug(networking) << "No valid access token present. Bailing on invoked request to"
                    << path << "that requires authentication";
                return QNetworkRequest();
            }
        }
    }

    networkRequest.setUrl(requestURL);

    return networkRequest;
}

void AccountManager::sendRequest(const QString& path,
                                 AccountManagerAuth::Type authType,
                                 QNetworkAccessManager::Operation operation,
                                 const JSONCallbackParameters& callbackParams,
                                 const QByteArray& dataByteArray,
                                 QHttpMultiPart* dataMultiPart,
                                 const QVariantMap& propertyMap) {

    if (thread() != QThread::currentThread()) {
        QMetaObject::invokeMethod(this, "sendRequest",
                                  Q_ARG(const QString&, path),
                                  Q_ARG(AccountManagerAuth::Type, authType),
                                  Q_ARG(QNetworkAccessManager::Operation, operation),
                                  Q_ARG(const JSONCallbackParameters&, callbackParams),
                                  Q_ARG(const QByteArray&, dataByteArray),
                                  Q_ARG(QHttpMultiPart*, dataMultiPart),
                                  Q_ARG(QVariantMap, propertyMap));
        return;
    }

    QNetworkAccessManager& networkAccessManager = NetworkAccessManager::getInstance();

    QNetworkRequest networkRequest = createRequest(path, authType);

    if (VERBOSE_HTTP_REQUEST_DEBUGGING) {
        qCDebug(networking) << "Making a request to" << qPrintable(networkRequest.url().toString());

        if (!dataByteArray.isEmpty()) {
            qCDebug(networking) << "The POST/PUT body -" << QString(dataByteArray);
        }
    }

    QNetworkReply* networkReply = NULL;

    switch (operation) {
        case QNetworkAccessManager::GetOperation:
            networkReply = networkAccessManager.get(networkRequest);
            break;
        case QNetworkAccessManager::PostOperation:
        case QNetworkAccessManager::PutOperation:
            if (dataMultiPart) {
                if (operation == QNetworkAccessManager::PostOperation) {
                    networkReply = networkAccessManager.post(networkRequest, dataMultiPart);
                } else {
                    networkReply = networkAccessManager.put(networkRequest, dataMultiPart);
                }

                // make sure dataMultiPart is destroyed when the reply is
                connect(networkReply, &QNetworkReply::destroyed, dataMultiPart, &QHttpMultiPart::deleteLater);
            } else {
                networkRequest.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
                if (operation == QNetworkAccessManager::PostOperation) {
                    networkReply = networkAccessManager.post(networkRequest, dataByteArray);
                } else {
                    networkReply = networkAccessManager.put(networkRequest, dataByteArray);
                }
            }

            break;
        case QNetworkAccessManager::DeleteOperation:
            networkReply = networkAccessManager.sendCustomRequest(networkRequest, "DELETE");
            break;
        default:
            // other methods not yet handled
            break;
    }

    if (networkReply) {
        if (!propertyMap.isEmpty()) {
            // we have properties to set on the reply so the user can check them after
            foreach(const QString& propertyKey, propertyMap.keys()) {
                networkReply->setProperty(qPrintable(propertyKey), propertyMap.value(propertyKey));
            }
        }

        connect(networkReply, &QNetworkReply::finished, this, [this, networkReply] {
            // double check if the finished network reply had a session ID in the header and make
            // sure that our session ID matches that value if so
            if (networkReply->hasRawHeader(METAVERSE_SESSION_ID_HEADER)) {
                _sessionID = QUuid(networkReply->rawHeader(METAVERSE_SESSION_ID_HEADER));
            }
            // the metaverse refused the access token this request carried: one refresh decides (accessTokenRefused)
            if (_endsRefusedSignIn && refusesCurrentToken(networkReply)) {
                accessTokenRefused(qPrintable(networkReply->url().path()));
            }
        });


        if (callbackParams.isEmpty()) {
            connect(networkReply, &QNetworkReply::finished, networkReply, &QNetworkReply::deleteLater);
        } else {
            // There's a cleaner way to fire the JSON/error callbacks below and ensure that deleteLater is called for the
            // request reply - unfortunately it requires Qt 5.10 which the Android build does not support as of 06/26/18

            connect(networkReply, &QNetworkReply::finished, callbackParams.callbackReceiver,
                    [callbackParams, networkReply] {
                if (networkReply->error() == QNetworkReply::NoError) {
                    if (!callbackParams.jsonCallbackMethod.isEmpty()) {
                        bool invoked = false;
                        if (callbackParams.callbackData.isEmpty()) {
                            invoked = QMetaObject::invokeMethod(callbackParams.callbackReceiver,
                                qPrintable(callbackParams.jsonCallbackMethod),
                                Q_ARG(QNetworkReply*, networkReply));
                        } else {
                            invoked = QMetaObject::invokeMethod(callbackParams.callbackReceiver,
                                qPrintable(callbackParams.jsonCallbackMethod),
                                Q_ARG(QNetworkReply*, networkReply),
                                Q_ARG(QJsonObject, callbackParams.callbackData));
                        }

                        if (!invoked) {
                            QString error = "Could not invoke " + callbackParams.jsonCallbackMethod + " with QNetworkReply* "
                            + "on callbackReceiver.";
                            qCWarning(networking) << error;
                            Q_ASSERT_X(invoked, "AccountManager::passErrorToCallback", qPrintable(error));
                        }
                    } else {
                        if (VERBOSE_HTTP_REQUEST_DEBUGGING) {
                            qCDebug(networking) << "Received JSON response from metaverse API that has no matching callback.";
                            qCDebug(networking) << QJsonDocument::fromJson(networkReply->readAll());
                        }
                    }
                } else {
                    if (!callbackParams.errorCallbackMethod.isEmpty()) {
                        bool invoked = false;
                        if (callbackParams.callbackData.isEmpty()) {
                            invoked = QMetaObject::invokeMethod(callbackParams.callbackReceiver,
                                qPrintable(callbackParams.errorCallbackMethod),
                                Q_ARG(QNetworkReply*, networkReply));
                        }
                        else {
                            invoked = QMetaObject::invokeMethod(callbackParams.callbackReceiver,
                                qPrintable(callbackParams.errorCallbackMethod),
                                Q_ARG(QNetworkReply*, networkReply),
                                Q_ARG(QJsonObject, callbackParams.callbackData));
                        }

                        if (!invoked) {
                            QString error = "Could not invoke " + callbackParams.errorCallbackMethod + " with QNetworkReply* "
                            + "on callbackReceiver.";
                            qCWarning(networking) << error;
                            Q_ASSERT_X(invoked, "AccountManager::passErrorToCallback", qPrintable(error));
                        }

                    } else {
                        if (VERBOSE_HTTP_REQUEST_DEBUGGING) {
                            qCDebug(networking) << "Received error response from metaverse API that has no matching callback.";
                            qCDebug(networking) << "Error" << networkReply->error() << "-" << networkReply->errorString();
                            qCDebug(networking) << networkReply->readAll();
                        }
                    }
                }

                networkReply->deleteLater();
            });
        }
    }
}

bool writeAccountMapToFile(const QVariantMap& accountMap) {
    // re-open the file and truncate it
    QFile accountFile { accountFilePath() };

    // make sure the directory that will hold the account file exists
    QDir accountFileDirectory { accountFileDir() };
    accountFileDirectory.mkpath(".");

    if (accountFile.open(QIODevice::WriteOnly)) {
        // it holds the account's tokens and key: readable by this user only (where the system has such permissions),
        // set before anything is written
        accountFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);

        QDataStream writeStream(&accountFile);
        hifi::stream::pin(writeStream);

        // persist the updated account QVariantMap to file
        writeStream << accountMap;

        // close the file with the newly persisted settings
        accountFile.close();

        return true;
    } else {
        return false;
    }
}

void AccountManager::persistAccountToFile() {
    if (_keyLogin) {
        // a connection-key login lives only in this process (see requestAccessTokenWithKey)
        return;
    }

    qCDebug(networking) << "Persisting AccountManager accounts to" << accountFilePath();

    bool wasLoaded = false;
    auto accountMap = accountMapFromFile(wasLoaded);

    if (wasLoaded) {
        // replace the current account information for this auth URL in the account map
        accountMap[_authURL.toString()] = QVariant::fromValue(_accountInfo);

        // re-open the file and truncate it
        if (writeAccountMapToFile(accountMap)) {
            return;
        }
    }

    qCWarning(networking) << "Could not load accounts file - unable to persist account information to file.";
}

void AccountManager::removeAccountFromFile() {
    bool wasLoaded = false;
    auto accountMap = accountMapFromFile(wasLoaded);

    if (wasLoaded) {
        accountMap.remove(_authURL.toString());
        if (writeAccountMapToFile(accountMap)) {
            qCDebug(networking) << "Removed account info for" << _authURL << "from settings file.";
            return;
        }
    }

    qCWarning(networking) << "Count not load accounts file - unable to remove account information for" << _authURL
        << "from settings file.";
}

void AccountManager::setAccountInfo(const DataServerAccountInfo &newAccountInfo) {
    _accountInfo = newAccountInfo;
    _pendingPrivateKey.clear();
    if (_isAgent && !_accountInfo.getAccessToken().token.isEmpty()) {
        // refresh the profile even when one is cached: the username may have changed on the metaverse
        requestProfile();
    }

    // prepare to refresh our token if it is about to expire
    if (needsToRefreshToken()) {
        refreshAccessToken();
    }
}

bool AccountManager::hasValidAccessToken() {

    if (_accountInfo.getAccessToken().token.isEmpty() || _accountInfo.getAccessToken().isExpired()) {

        if (VERBOSE_HTTP_REQUEST_DEBUGGING) {
            qCDebug(networking) << "An access token is required for requests to" << qPrintable(_authURL.toString());
        }

        return false;
    } else {

        if (!_isWaitingForTokenRefresh && needsToRefreshToken()) {
            refreshAccessToken();
        }

        return true;
    }
}

bool AccountManager::checkAndSignalForAccessToken() {
    bool hasToken = hasValidAccessToken();

    if (!hasToken) {
        // emit a signal so somebody can call back to us and request an access token given a username and password
        emit authRequired();
    }

    return hasToken;
}

bool AccountManager::needsToRefreshToken() {
    if (!_accountInfo.getAccessToken().token.isEmpty() && _accountInfo.getAccessToken().expiryTimestamp > 0) {
        static constexpr int MIN_REMAINING_MS = 1 * SECS_PER_HOUR * MSECS_PER_SECOND;  // 1 h
        auto expireThreshold = QDateTime::currentDateTimeUtc().addMSecs(MIN_REMAINING_MS).toMSecsSinceEpoch();
        return _accountInfo.getAccessToken().expiryTimestamp < expireThreshold;
    } else {
        return false;
    }
}

void AccountManager::setAccessTokenForCurrentAuthURL(const QString& accessToken) {
    // replace the account info access token with a new OAuthAccessToken
    OAuthAccessToken newOAuthToken;
    newOAuthToken.token = accessToken;

    if (!accessToken.isEmpty()) {
        qCDebug(networking) << "Setting new AccountManager OAuth token. F2C:" << accessToken.left(2) << "L2C:" << accessToken.right(2);
    } else if (!_accountInfo.getAccessToken().token.isEmpty()) {
        qCDebug(networking) << "Clearing AccountManager OAuth token.";
    }

    _accountInfo.setAccessToken(newOAuthToken);

    persistAccountToFile();
}

void AccountManager::setTemporaryDomain(const QUuid& domainID, const QString& key) {
    _accountInfo.setTemporaryDomain(domainID, key);
    persistAccountToFile();
}

void AccountManager::requestAccessToken(const QString& login, const QString& password) {
    _loginRetryAfterSeconds = 0;

    QNetworkAccessManager& networkAccessManager = NetworkAccessManager::getInstance();

    QNetworkRequest request;
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, _userAgentGetter());

    QUrl grantURL = _authURL;
    grantURL.setPath("/oauth/token");

    QByteArray postData;
    postData.append("grant_type=password&");
    postData.append("username=" + QUrl::toPercentEncoding(login) + "&");
    postData.append("password=" + QUrl::toPercentEncoding(password) + "&");
    postData.append(QString("scope=" + ACCOUNT_MANAGER_REQUESTED_SCOPE).toUtf8());

    request.setUrl(grantURL);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    request.setTransferTimeout(SIGN_IN_TIMEOUT_MS);   // no answer by then counts as none (CantReach)

    QNetworkReply* requestReply = networkAccessManager.post(request, postData);
    connect(requestReply, &QNetworkReply::finished, this, &AccountManager::requestAccessTokenFinished);
}

// An AI resident's body signs in with its account's connection key (AI-FIRST-CLIENT.md §10.3): the
// OAuth client-credentials grant, client_id = the username, client_secret = the key; the reply is the
// same token pair as for a password, and the profile fetch that follows gives the username. Nothing of
// this login is written to AccountInfo.bin: every resident process in one data directory would
// overwrite the same file, and a key should leave nothing on disk but the env file it came from.
void AccountManager::requestAccessTokenWithKey(const QString& username, const QString& key) {
    _loginRetryAfterSeconds = 0;
    _keyLogin = true;

    QNetworkAccessManager& networkAccessManager = NetworkAccessManager::getInstance();

    QNetworkRequest request;
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, _userAgentGetter());

    QUrl grantURL = _authURL.isEmpty() ? getMetaverseServerURL() : _authURL;
    grantURL.setPath("/oauth/token");

    QByteArray postData;
    postData.append("grant_type=client_credentials&");
    postData.append("client_id=" + QUrl::toPercentEncoding(username) + "&");
    postData.append("client_secret=" + QUrl::toPercentEncoding(key) + "&");
    postData.append(QString("scope=" + ACCOUNT_MANAGER_REQUESTED_SCOPE).toUtf8());

    request.setUrl(grantURL);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    request.setTransferTimeout(SIGN_IN_TIMEOUT_MS);   // no answer by then counts as none (CantReach)

    QNetworkReply* requestReply = networkAccessManager.post(request, postData);
    connect(requestReply, &QNetworkReply::finished, this, &AccountManager::requestAccessTokenFinished);
}

void AccountManager::requestAccessTokenWithAuthCode(const QString& authCode, const QString& clientId, const QString& clientSecret, const QString& redirectUri) {
    _loginRetryAfterSeconds = 0;
    QNetworkAccessManager& networkAccessManager = NetworkAccessManager::getInstance();

    QNetworkRequest request;
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, _userAgentGetter());

    QUrl grantURL = _authURL;
    grantURL.setPath("/oauth/token");

    QByteArray postData;
    postData.append("grant_type=authorization_code&");
    postData.append(QString("client_id=" + clientId + "&").toUtf8());
    postData.append(QString("client_secret=" + clientSecret + "&").toUtf8());
    postData.append(QString("code=" + authCode + "&").toUtf8());
    postData.append("redirect_uri=" + QUrl::toPercentEncoding(redirectUri));

    request.setUrl(grantURL);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    request.setTransferTimeout(SIGN_IN_TIMEOUT_MS);   // no answer by then counts as none (CantReach)

    QNetworkReply* requestReply = networkAccessManager.post(request, postData);
    connect(requestReply, &QNetworkReply::finished, this, &AccountManager::requestAccessTokenFinished);
}

void AccountManager::refreshAccessToken() {

    // we can't refresh our access token if we don't have a refresh token, so check for that first
    if (!_accountInfo.getAccessToken().refreshToken.isEmpty()) {
        qCDebug(networking) << "Refreshing access token since it will be expiring soon.";

        _isWaitingForTokenRefresh = true;

        QNetworkAccessManager& networkAccessManager = NetworkAccessManager::getInstance();

        QNetworkRequest request;
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
        request.setHeader(QNetworkRequest::UserAgentHeader, _userAgentGetter());

        QUrl grantURL = _authURL;
        grantURL.setPath("/oauth/token");

        QByteArray postData;
        postData.append("grant_type=refresh_token&");
        postData.append("refresh_token=" + QUrl::toPercentEncoding(_accountInfo.getAccessToken().refreshToken) + "&");
        postData.append(QString("scope=" + ACCOUNT_MANAGER_REQUESTED_SCOPE).toUtf8());

        request.setUrl(grantURL);
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");

        QNetworkReply* requestReply = networkAccessManager.post(request, postData);
        connect(requestReply, &QNetworkReply::finished, this, &AccountManager::refreshAccessTokenFinished);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)  // Qt 6 renamed the error signal; a string connect to the old name never fires
        connect(requestReply, SIGNAL(errorOccurred(QNetworkReply::NetworkError)), this, SLOT(refreshAccessTokenError(QNetworkReply::NetworkError)));
#else
        connect(requestReply, SIGNAL(error(QNetworkReply::NetworkError)), this, SLOT(refreshAccessTokenError(QNetworkReply::NetworkError)));
#endif
    } else {
        qCWarning(networking) << "Cannot refresh access token without refresh token."
            << "Access token will need to be manually refreshed.";
    }
}

void AccountManager::setAccessTokens(const QString& response) {
    QJsonDocument jsonResponse = QJsonDocument::fromJson(response.toUtf8());
    const QJsonObject& rootObject = jsonResponse.object();

    if (!rootObject.contains("error")) {
        // construct an OAuthAccessToken from the json object

        if (!rootObject.contains("access_token") || !rootObject.contains("expires_in")
            || !rootObject.contains("token_type")) {
            // tokens given at launch (--tokens), not a sign-in: "{}" means start signed out with no sign-in screen
            // (the test harnesses), so nothing failed and no failure is said (#187)
            qCDebug(networking) << "Tokens given at launch are missing one or more expected values: not signed in.";
        } else {
            // clear the path from the response URL so we have the right root URL for this access token
            QUrl rootURL = rootObject.contains("url") ? rootObject["url"].toString() : _authURL;
            rootURL.setPath("");

            qCDebug(networking) << "Storing an account with access-token for" << qPrintable(rootURL.toString());

            _accountInfo = DataServerAccountInfo();
            _accountInfo.setAccessTokenFromJSON(rootObject);
            emit loginComplete(rootURL);

            persistAccountToFile();
            requestProfile();
        }
    } else {
        failSignIn(rootObject["error"].toString() == "invalid_grant" ? WrongNameOrPassword : ServerTrouble,
                   "an error in the answer to the grant: " + rootObject["error_description"].toString());
    }
}

void AccountManager::failSignIn(LoginFailure reason, const QString& detail, int retryAfterSeconds) {
    // the detail is text the answering server chose: kept short in the log
    const int MAX_DETAIL = 200;
    qCDebug(networking) << "Sign-in failed (reason" << (int)reason << "):" << detail.left(MAX_DETAIL);
    _loginRetryAfterSeconds = retryAfterSeconds;
    emit loginFailedBecause(reason);
    emit loginFailed();
}

void AccountManager::requestAccessTokenFinished() {
    QNetworkReply* requestReply = reinterpret_cast<QNetworkReply*>(sender());

    const int status = requestReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QJsonDocument jsonResponse = QJsonDocument::fromJson(requestReply->readAll());
    const QJsonObject& rootObject = jsonResponse.object();

    // every failure says why first (loginFailedBecause), so the sign-in form never shows the wrong sentence
    if (status == 0) {
        // no answer: no network, nothing answering at the address, a refused secure connection, or none in time
        failSignIn(CantReach, requestReply->errorString());
        return;
    }
    // the wait an answer asks: only a JSON answer's whole number of seconds, at most MAX_RETRY_AFTER_SECONDS; else none
    auto retryAfterAsked = [&]() {
        const QJsonValue asked = rootObject["retry_after"];
        if (jsonResponse.isObject() && asked.isDouble()) {
            const double seconds = asked.toDouble();
            if (seconds >= 1.0 && seconds == std::floor(seconds)) {
                return (int)std::min(seconds, (double)MAX_RETRY_AFTER_SECONDS);
            }
        }
        return 0;
    };
    if ((status == 429 || status >= 500) && jsonResponse.isObject() && rootObject["reason"].toString() == "busy") {
        // the sign-in server busy for a moment, as it says itself: nothing about the caller or the account
        failSignIn(Busy, QString("HTTP %1, busy").arg(status), retryAfterAsked());
        return;
    }
    if (status == 429) {
        // a limiter's answer, whatever its body (one in front of the server may not send JSON)
        failSignIn(TooManyTries, "HTTP 429", retryAfterAsked());
        return;
    }
    if (!jsonResponse.isObject()) {
        // an answer, but not a sign-in server's: a web page (a hotel's sign-in page, a wrong address) or a proxy's
        failSignIn(status >= 500 ? ServerTrouble : NotDarkride, QString("HTTP %1 without a sign-in answer").arg(status));
        return;
    }

    if (!rootObject.contains("error")) {
        // construct an OAuthAccessToken from the json object

        if (status >= 500) {
            failSignIn(ServerTrouble, QString("HTTP %1").arg(status));
        } else if (status == 400 || status == 401) {
            failSignIn(WrongNameOrPassword, QString("HTTP %1: ").arg(status) + rootObject["message"].toString());
        } else if (!rootObject.contains("access_token") || !rootObject.contains("expires_in")
            || !rootObject.contains("token_type")) {
            failSignIn(NotDarkride, "a token answer missing one or more expected values");
        } else {
            // clear the path from the response URL so we have the right root URL for this access token
            QUrl rootURL = requestReply->url();
            rootURL.setPath("");

            qCDebug(networking) << "Storing an account with access-token for" << qPrintable(rootURL.toString());

            _accountInfo = DataServerAccountInfo();
            _accountInfo.setAccessTokenFromJSON(rootObject);

            emit loginComplete(rootURL);

            persistAccountToFile();

            requestProfile();
        }
    } else {
        const bool refused = rootObject["error"].toString() == "invalid_grant" || status == 400 || status == 401;
        failSignIn(refused && status < 500 ? WrongNameOrPassword : ServerTrouble,
                   "an error in the answer to the grant: " + rootObject["error_description"].toString());
    }
}

void AccountManager::refreshAccessTokenFinished() {
    QNetworkReply* requestReply = reinterpret_cast<QNetworkReply*>(sender());

    QJsonDocument jsonResponse = QJsonDocument::fromJson(requestReply->readAll());
    const QJsonObject& rootObject = jsonResponse.object();
    const int status = requestReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool afterRefusal = _refreshAfterRefusal;
    _refreshAfterRefusal = false;

    // the metaverse refused the refresh (400 or 401, an OAuth error such as invalid_grant): this sign-in is over.
    // No answer (status 0) or a server error leaves it as it is: the next refresh tries again
    if (_endsRefusedSignIn && (status == 400 || status == 401)) {
        qCWarning(networking).noquote() << "The metaverse refused this sign-in's refresh:" << status
                                        << rootObject["error"].toString();
        _isWaitingForTokenRefresh = false;
        endSignIn("signed-out-elsewhere");
        return;
    }

    if (!rootObject.contains("error")) {
        // construct an OAuthAccessToken from the json object

        if (!rootObject.contains("access_token") || !rootObject.contains("expires_in")
            || !rootObject.contains("token_type")) {
            // TODO: error handling - malformed token response
            qCDebug(networking) << "Received a response for refresh grant that is missing one or more expected values.";
        } else {
            // clear the path from the response URL so we have the right root URL for this access token
            QUrl rootURL = requestReply->url();
            rootURL.setPath("");

            qCDebug(networking) << "Storing an account with a refreshed access-token for" << qPrintable(rootURL.toString());

            _accountInfo.setAccessTokenFromJSON(rootObject);

            persistAccountToFile();

            if (afterRefusal) {
                // asked because the old token was refused: the profile check again, with the new one. Refused in
                // turn, the sign-in is over (accessTokenRefused)
                _tokenFromRefusalRefresh = _accountInfo.getAccessToken().token;
                _isWaitingForTokenRefresh = false;
                requestProfile();
                return;
            }
            if (_isAgent) {
                // the app: the account is named again for the new token (PrivateFileCache keys its folder by the
                // metaverse's answer for the token in use)
                requestProfile();
            }
        }
    } else {
        qCWarning(networking) << "Error in response for refresh grant - " << rootObject["error_description"].toString();
    }

    _isWaitingForTokenRefresh = false;
}

bool AccountManager::carriesCurrentToken(const QNetworkReply* reply) {
    // a reply for an older sign-in (before a sign-out and a new sign-in) says nothing about this one
    const QByteArray sent = reply->request().rawHeader(ACCESS_TOKEN_AUTHORIZATION_HEADER);
    return !sent.isEmpty() && !_accountInfo.getAccessToken().token.isEmpty() &&
           sent == _accountInfo.getAccessToken().authorizationHeaderValue();
}

bool AccountManager::refusesCurrentToken(QNetworkReply* reply) {
    if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 401 || !carriesCurrentToken(reply)) {
        return false;
    }
    // only the metaverse our token is for judges it (scheme, host and port of the auth URL), whoever reports the reply
    const QUrl url = reply->url();
    if (url.scheme() != _authURL.scheme() || url.host() != _authURL.host() || url.port() != _authURL.port()) {
        return false;
    }
    // MetaverseAuthGuard and UserOrDomainGuard answer 401 "Unverified" for a valid token whose account hasn't verified
    // its email: the sign-in stands
    return !isUnverifiedAnswer(reply);
}

bool AccountManager::isUnverifiedAnswer(QNetworkReply* reply) {
    // read with peek, so the reply's own callbacks still get the whole answer
    const QJsonObject answer = QJsonDocument::fromJson(reply->peek(reply->bytesAvailable())).object();
    return answer.value("message").toString() == QStringLiteral("Unverified") ||
           answer.value("reason").toString() == QStringLiteral("unverified");
}

void AccountManager::reportRefusedAccessToken(QNetworkReply* reply, const char* where) {
    if (_endsRefusedSignIn && reply && refusesCurrentToken(reply)) {
        accessTokenRefused(where);
    }
}

void AccountManager::accessTokenRefused(const char* where) {
    if (!_endsRefusedSignIn || _accountInfo.getAccessToken().token.isEmpty()) {
        return;
    }
    if (!_tokenFromRefusalRefresh.isEmpty() && _accountInfo.getAccessToken().token == _tokenFromRefusalRefresh) {
        // the token the metaverse gave just now, after a refusal, refused in turn
        qCWarning(networking) << "The metaverse refused this sign-in's new access token too:" << where;
        endSignIn("signed-out-elsewhere");
        return;
    }
    if (_accountInfo.getAccessToken().refreshToken.isEmpty()) {
        qCWarning(networking) << "The metaverse refused this sign-in's access token, and there is no refresh token:"
                              << where;
        endSignIn("no-refresh-token");
        return;
    }
    _refreshAfterRefusal = true;
    if (_isWaitingForTokenRefresh) {
        return;  // the refresh already running decides
    }
    qCWarning(networking) << "The metaverse refused this sign-in's access token:" << where << "- one refresh decides";
    refreshAccessToken();
}

void AccountManager::endSignIn(const QString& reason) {
    _refreshAfterRefusal = false;
    _tokenFromRefusalRefresh.clear();
    if (_accountInfo.getAccessToken().token.isEmpty()) {
        return;  // signed out already
    }
    qCWarning(networking).noquote() << "This sign-in has ended (" + reason + "): signing out, to sign in again";
    _signInEnding = true;
    // first, so that the sign-in screen the logout brings back knows why (editor-ui's SignInGate)
    emit signInEnded(reason);
    logout();
    _signInEnding = false;
}

void AccountManager::refreshAccessTokenError(QNetworkReply::NetworkError error) {
    // TODO: error handling
    qCDebug(networking) << "AccountManager: failed to refresh access token - " << error;
    _isWaitingForTokenRefresh = false;
}

void AccountManager::requestProfile() {
    QNetworkAccessManager& networkAccessManager = NetworkAccessManager::getInstance();

    QUrl profileURL = _authURL;
    profileURL.setPath("/api/v1/user/profile");

    QNetworkRequest profileRequest(profileURL);
    profileRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    profileRequest.setHeader(QNetworkRequest::UserAgentHeader, _userAgentGetter());
    profileRequest.setRawHeader(ACCESS_TOKEN_AUTHORIZATION_HEADER, _accountInfo.getAccessToken().authorizationHeaderValue());

    QNetworkReply* profileReply = networkAccessManager.get(profileRequest);
    connect(profileReply, &QNetworkReply::finished, this, &AccountManager::requestProfileFinished);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)  // Qt 6 renamed the error signal; a string connect to the old name never fires
    connect(profileReply, SIGNAL(errorOccurred(QNetworkReply::NetworkError)), this, SLOT(requestProfileError(QNetworkReply::NetworkError)));
#else
    connect(profileReply, SIGNAL(error(QNetworkReply::NetworkError)), this, SLOT(requestProfileError(QNetworkReply::NetworkError)));
#endif
}

void AccountManager::requestProfileFinished() {
    QNetworkReply* profileReply = reinterpret_cast<QNetworkReply*>(sender());

    // the profile check refused our access token (at start, the saved sign-in's first use): one refresh decides
    if (_endsRefusedSignIn && refusesCurrentToken(profileReply)) {
        accessTokenRefused("profile");
        return;
    }
    // the profile check got past the token and stopped only at the unverified email: the token stands, so a later
    // refusal of it (a route whose filter hides "Unverified") gets its own refresh, not the end at once
    if (profileReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401 &&
        carriesCurrentToken(profileReply) && isUnverifiedAnswer(profileReply)) {
        _tokenFromRefusalRefresh.clear();
    }

    QJsonDocument jsonResponse = QJsonDocument::fromJson(profileReply->readAll());
    const QJsonObject& rootObject = jsonResponse.object();

    if (rootObject.contains("status") && rootObject["status"].toString() == "success") {
        _accountInfo.setProfileInfoFromJSON(rootObject);
        // the token stands: a later 401 for it gets its own refresh again (not the end at once)
        _tokenFromRefusalRefresh.clear();

        // the account this login is (the metaverse's answer for the token in use, never a typed name): its private
        // files are kept in its own folder (PrivateFileCache). Only for the login this request carried, if still in use
        if (carriesCurrentToken(profileReply)) {
            PrivateFileCache::accountAnswered(rootObject["data"].toObject()["user"].toObject()["id"].toString(),
                                              profileReply->request().rawHeader(ACCESS_TOKEN_AUTHORIZATION_HEADER));
        }

        emit profileChanged();

        // the username has changed to whatever came back
        emit usernameChanged(_accountInfo.getUsername());

        // store the whole profile into the local settings
        persistAccountToFile();

    } else {
        // TODO: error handling
        qCDebug(networking) << "Error in response for profile";
    }
}

void AccountManager::requestProfileError(QNetworkReply::NetworkError error) {
    // TODO: error handling
    qCDebug(networking) << "AccountManager requestProfileError - " << error;
}

void AccountManager::requestAccountSettings() {
    if (!_accountSettingsEnabled) {
        return;
    }
    if (_accountInfo.getAccessToken().token.isEmpty()) {
        // signed out: a request without a token is only refused, so nothing goes and nothing retries
        _pullSettingsRetryTimer->stop();
        return;
    }

    qCDebug(networking) << "Requesting the Account Settings from the Metaverse API";

    QNetworkAccessManager& networkAccessManager = NetworkAccessManager::getInstance();

    QUrl lockerURL = _authURL;
    lockerURL.setPath("/api/v1/user/locker");

    QNetworkRequest lockerRequest(lockerURL);
    lockerRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    lockerRequest.setHeader(QNetworkRequest::UserAgentHeader, _userAgentGetter());
    lockerRequest.setRawHeader(ACCESS_TOKEN_AUTHORIZATION_HEADER, _accountInfo.getAccessToken().authorizationHeaderValue());

    QNetworkReply* lockerReply = networkAccessManager.get(lockerRequest);
    connect(lockerReply, &QNetworkReply::finished, this, &AccountManager::requestAccountSettingsFinished);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)  // Qt 6 renamed the error signal; a string connect to the old name never fires
    connect(lockerReply, SIGNAL(errorOccurred(QNetworkReply::NetworkError)), this, SLOT(requestAccountSettingsError(QNetworkReply::NetworkError)));
#else
    connect(lockerReply, SIGNAL(error(QNetworkReply::NetworkError)), this, SLOT(requestAccountSettingsError(QNetworkReply::NetworkError)));
#endif

    _settings.startedLoading();
}

void AccountManager::requestAccountSettingsFinished() {
    QNetworkReply* lockerReply = reinterpret_cast<QNetworkReply*>(sender());

    QJsonDocument jsonResponse = QJsonDocument::fromJson(lockerReply->readAll());
    const QJsonObject& rootObject = jsonResponse.object();

    if (rootObject.contains("status") && rootObject["status"].toString() == "success") {
        if (rootObject.contains("data") && rootObject["data"].isObject()) {
            _settings.unpack(rootObject["data"].toObject());
            _lastSuccessfulSyncTimestamp = _settings.lastChangeTimestamp();

            qCDebug(networking) << "Received the Account Settings from the Metaverse API";

            emit accountSettingsLoaded();
        } else {
            qCDebug(networking) << "Error in response for account settings: no data object";
            if (!_pullSettingsRetryTimer->isActive() && _numPullRetries < MAX_PULL_RETRIES) {
                ++_numPullRetries;
                _pullSettingsRetryTimer->start();
            }
        }
    } else {
        qCDebug(networking) << "Error in response for account settings" << lockerReply->errorString();
        if (!_pullSettingsRetryTimer->isActive() && _numPullRetries < MAX_PULL_RETRIES) {
            ++_numPullRetries;
            _pullSettingsRetryTimer->start();
        }
    }
}

void AccountManager::requestAccountSettingsError(QNetworkReply::NetworkError error) {
    qCWarning(networking) << "Account settings request encountered an error" << error;
    if (!_pullSettingsRetryTimer->isActive() && _numPullRetries < MAX_PULL_RETRIES) {
        ++_numPullRetries;
        _pullSettingsRetryTimer->start();
    }
}

void AccountManager::postAccountSettings() {
    if (!_accountSettingsEnabled) {
        return;
    }

    if (_settings.lastChangeTimestamp() <= _lastSuccessfulSyncTimestamp && _lastSuccessfulSyncTimestamp != 0) {
        // Nothing changed, skipping settings post
        return;
    }
    if (!isLoggedIn()) {
        qCWarning(networking) << "Can't post account settings: Not logged in";
        return;
    }

    qCDebug(networking) << "Account Settings have changed, pushing them to the Metaverse API";

    QNetworkAccessManager& networkAccessManager = NetworkAccessManager::getInstance();

    QUrl lockerURL = _authURL;
    lockerURL.setPath("/api/v1/user/locker");

    QNetworkRequest lockerRequest(lockerURL);
    lockerRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    lockerRequest.setHeader(QNetworkRequest::UserAgentHeader, _userAgentGetter());
    lockerRequest.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    lockerRequest.setRawHeader(ACCESS_TOKEN_AUTHORIZATION_HEADER, _accountInfo.getAccessToken().authorizationHeaderValue());

    _currentSyncTimestamp = _settings.lastChangeTimestamp();
    QJsonObject dataObj;
    dataObj.insert("locker", _settings.pack());

    auto postData = QJsonDocument(dataObj).toJson(QJsonDocument::Compact);

    QNetworkReply* lockerReply = networkAccessManager.put(lockerRequest, postData);
    connect(lockerReply, &QNetworkReply::finished, this, &AccountManager::postAccountSettingsFinished);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)  // Qt 6 renamed the error signal; a string connect to the old name never fires
    connect(lockerReply, SIGNAL(errorOccurred(QNetworkReply::NetworkError)), this, SLOT(postAccountSettingsError(QNetworkReply::NetworkError)));
#else
    connect(lockerReply, SIGNAL(error(QNetworkReply::NetworkError)), this, SLOT(postAccountSettingsError(QNetworkReply::NetworkError)));
#endif
}

void AccountManager::postAccountSettingsFinished() {
    QNetworkReply* lockerReply = reinterpret_cast<QNetworkReply*>(sender());

    QJsonDocument jsonResponse = QJsonDocument::fromJson(lockerReply->readAll());
    const QJsonObject& rootObject = jsonResponse.object();

    if (rootObject.contains("status") && rootObject["status"].toString() == "success") {
        _lastSuccessfulSyncTimestamp = _currentSyncTimestamp;
    } else {
        qCDebug(networking) << "Error in response for account settings post" << lockerReply->errorString();
    }
}

void AccountManager::postAccountSettingsError(QNetworkReply::NetworkError error) {
    qCWarning(networking) << "Post encountered an error" << error;
}

void AccountManager::generateNewKeypair(bool isUserKeypair, const QUuid& domainID) {

    if (thread() != QThread::currentThread()) {
        QMetaObject::invokeMethod(this, "generateNewKeypair", Q_ARG(bool, isUserKeypair), Q_ARG(QUuid, domainID));
        return;
    }

    if (!isUserKeypair && domainID.isNull()) {
        qCWarning(networking) << "AccountManager::generateNewKeypair called for domain keypair with no domain ID. Will not generate keypair.";
        return;
    }

    // Ensure openssl/Qt config is set up.
    QSslConfiguration::defaultConfiguration();

    // make sure we don't already have an outbound keypair generation request
    if (!_isWaitingForKeypairResponse) {
        _isWaitingForKeypairResponse = true;

        // clear the current private key
        qCDebug(networking) << "Clearing current private key in DataServerAccountInfo";
        _accountInfo.setPrivateKey(QByteArray());

        // Create a runnable keypair generated to create an RSA pair and exit.
        RSAKeypairGenerator* keypairGenerator = new RSAKeypairGenerator;

        if (!isUserKeypair) {
            _accountInfo.setDomainID(domainID);
        }

        // handle success or failure of keypair generation
        connect(keypairGenerator, &RSAKeypairGenerator::generatedKeypair, this,
            &AccountManager::processGeneratedKeypair);
        connect(keypairGenerator, &RSAKeypairGenerator::errorGeneratingKeypair, this,
            &AccountManager::handleKeypairGenerationError);

        static constexpr int RSA_THREAD_PRIORITY = 1;
        qCDebug(networking) << "Starting worker thread to generate 2048-bit RSA keypair, priority"
            << RSA_THREAD_PRIORITY << "- QThreadPool::maxThreadCount =" << QThreadPool::globalInstance()->maxThreadCount();
        // Start on Qt's global thread pool.
        QThreadPool::globalInstance()->start(keypairGenerator, RSA_THREAD_PRIORITY);
    }
}

void AccountManager::processGeneratedKeypair(QByteArray publicKey, QByteArray privateKey) {

    qCDebug(networking) << "Generated 2048-bit RSA keypair.";

    // hold the private key to later set our metaverse API account info if upload succeeds
    _pendingPublicKey = publicKey;
    _pendingPrivateKey = privateKey;
    uploadPublicKey();
}

void AccountManager::uploadPublicKey() {
    if (_pendingPrivateKey.isEmpty()) {
        return;
    }

    qCDebug(networking) << "Attempting upload of public key";

    // upload the public key so data-web has an up-to-date key
    const QString USER_PUBLIC_KEY_UPDATE_PATH = "api/v1/user/public_key";
    const QString DOMAIN_PUBLIC_KEY_UPDATE_PATH = "api/v1/domains/%1/public_key";

    QString uploadPath;
    const auto& domainID = _accountInfo.getDomainID();
    if (domainID.isNull()) {
        uploadPath = USER_PUBLIC_KEY_UPDATE_PATH;
    } else {
        uploadPath = DOMAIN_PUBLIC_KEY_UPDATE_PATH.arg(uuidStringWithoutCurlyBraces(domainID));
    }

    // setup a multipart upload to send up the public key
    QHttpMultiPart* requestMultiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);

    QHttpPart publicKeyPart;
    publicKeyPart.setHeader(QNetworkRequest::ContentTypeHeader, QVariant("application/octet-stream"));

    publicKeyPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                        QVariant("form-data; name=\"public_key\"; filename=\"public_key\""));
    publicKeyPart.setBody(_pendingPublicKey);
    requestMultiPart->append(publicKeyPart);

    // Currently broken? We don't have the temporary domain key.
    if (!domainID.isNull()) {
        const auto& key = getTemporaryDomainKey(domainID);
        QHttpPart apiKeyPart;
        publicKeyPart.setHeader(QNetworkRequest::ContentTypeHeader, QVariant("application/octet-stream"));
        apiKeyPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                            QVariant("form-data; name=\"api_key\""));
        apiKeyPart.setBody(key.toUtf8());
        requestMultiPart->append(apiKeyPart);
    }

    // setup callback parameters so we know once the keypair upload has succeeded or failed
    JSONCallbackParameters callbackParameters;
    callbackParameters.callbackReceiver = this;
    callbackParameters.jsonCallbackMethod = "publicKeyUploadSucceeded";
    callbackParameters.errorCallbackMethod = "publicKeyUploadFailed";

    sendRequest(uploadPath, AccountManagerAuth::Optional, QNetworkAccessManager::PutOperation,
                callbackParameters, QByteArray(), requestMultiPart);
}

void AccountManager::publicKeyUploadSucceeded(QNetworkReply* reply) {
    qCDebug(networking) << "Uploaded public key to Metaverse API. RSA keypair generation is completed.";

    // public key upload complete - store the matching private key and persist the account to settings
    _accountInfo.setPrivateKey(_pendingPrivateKey);
    _pendingPublicKey.clear();
    _pendingPrivateKey.clear();
    persistAccountToFile();

    // clear our waiting state
    _isWaitingForKeypairResponse = false;

    emit newKeypair();
}

void AccountManager::publicKeyUploadFailed(QNetworkReply* reply) {
    // the public key upload has failed
    qCritical() << "PAGE: Public key upload failed from AccountManager to" << reply->url() << reply->errorString();

    // we aren't waiting for a response any longer
    _isWaitingForKeypairResponse = false;
}

void AccountManager::handleKeypairGenerationError() {
    qCritical() << "Error generating keypair - this is likely to cause authentication issues.";

    // reset our waiting state for keypair response
    _isWaitingForKeypairResponse = false;
}

bool AccountManager::hasKeyPair() const {
    return _accountInfo.hasPrivateKey();
}
