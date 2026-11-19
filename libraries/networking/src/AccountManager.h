//
//  AccountManager.h
//  libraries/networking/src
//
//  Created by Stephen Birarda on 2/18/2014.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_AccountManager_h
#define hifi_AccountManager_h

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkReply>
#include <QUrlQuery>

#include <DependencyManager.h>

#include "AccountSettings.h"
#include "DataServerAccountInfo.h"
#include "NetworkingConstants.h"
#include "NetworkAccessManager.h"
#include "SharedUtil.h"

class JSONCallbackParameters {
public:
    JSONCallbackParameters(QObject* callbackReceiver = nullptr,
        const QString& jsonCallbackMethod = QString(),
        const QString& errorCallbackMethod = QString(),
        const QJsonObject& callbackData = QJsonObject());

    bool isEmpty() const { return !callbackReceiver; }

    QObject* callbackReceiver;
    QString jsonCallbackMethod;
    QString errorCallbackMethod;
    QJsonObject callbackData;
};

namespace AccountManagerAuth {
enum Type {
    None,
    Required,
    Optional,
};
}

Q_DECLARE_METATYPE(AccountManagerAuth::Type);

const QByteArray ACCESS_TOKEN_AUTHORIZATION_HEADER = "Authorization";
const auto METAVERSE_SESSION_ID_HEADER = QString("HFM-SessionID").toLocal8Bit();

using UserAgentGetter = std::function<QString()>;

const auto DEFAULT_USER_AGENT_GETTER = []() -> QString { return TIVOLI_CLOUD_VR_USER_AGENT; };

class AccountManager : public QObject, public Dependency {
    Q_OBJECT
public:
    AccountManager(bool accountSettingsEnabled = false, UserAgentGetter userAgentGetter = DEFAULT_USER_AGENT_GETTER);

    QNetworkRequest createRequest(QString path, AccountManagerAuth::Type authType);
    Q_INVOKABLE void sendRequest(const QString& path,
                                 AccountManagerAuth::Type authType,
                                 QNetworkAccessManager::Operation operation = QNetworkAccessManager::GetOperation,
                                 const JSONCallbackParameters& callbackParams = JSONCallbackParameters(),
                                 const QByteArray& dataByteArray = QByteArray(),
                                 QHttpMultiPart* dataMultiPart = NULL,
                                 const QVariantMap& propertyMap = QVariantMap());

    void setIsAgent(bool isAgent) { _isAgent = isAgent; }
    /// The app's own sign-in: when the metaverse refuses our access token (401) and then its refresh, the sign-in has
    /// ended (signed out everywhere, a password change, an admin's sign-out): signInEnded, then logout(). Never on no
    /// answer. Off (today's behaviour) in the servers and for AI residents' key sign-ins.
    void setEndsRefusedSignIn(bool ends) { _endsRefusedSignIn = ends; }
    /// A 401 to a request another part of the app made with our access token (chat's token request): one refresh
    /// decides, as for AccountManager's own requests. A reply that carried an older sign-in's token is ignored.
    /// On AccountManager's thread (the main thread).
    void reportRefusedAccessToken(QNetworkReply* reply, const char* where);

    const QUrl& getAuthURL() const { return _authURL; }
    void setAuthURL(const QUrl& authURL);
    bool hasAuthEndpoint() { return !_authURL.isEmpty(); }

    bool isLoggedIn() { return !_authURL.isEmpty() && hasValidAccessToken(); }
    bool hasValidAccessToken();
    bool needsToRefreshToken();
    Q_INVOKABLE bool checkAndSignalForAccessToken();
    void setAccessTokenForCurrentAuthURL(const QString& accessToken);
    bool hasKeyPair() const;

    void requestProfile();

    DataServerAccountInfo& getAccountInfo() { return _accountInfo; }
    void setAccountInfo(const DataServerAccountInfo& newAccountInfo);

    static QJsonObject dataObjectFromResponse(QNetworkReply* requestReply);

    QUuid getSessionID() const { return _sessionID; }
    void setSessionID(const QUuid& sessionID);

    void setTemporaryDomain(const QUuid& domainID, const QString& key);
    const QString& getTemporaryDomainKey(const QUuid& domainID) { return _accountInfo.getTemporaryDomainKey(domainID); }

    QUrl getMetaverseServerURL() { return NetworkingConstants::METAVERSE_SERVER_URL(); }

    void removeAccountFromFile();

    // tokens given at launch (--tokens): signs in with a whole token answer; anything short of one (e.g. the test
    // harnesses' "{}") leaves the app signed out and says no failure. An answer with an "error" still fails.
    void setAccessTokens(const QString& response);

    // Why a sign-in failed, as loginFailedBecause says it just before loginFailed: the sign-in form has words for each
    // (LoginDialog). The numbers are the form's: never change one.
    enum LoginFailure {
        WrongNameOrPassword = 1,  // the sign-in server answered that these aren't an account's name and password
        CantReach = 2,            // no answer: no network, nothing answers at the address, or none within SIGN_IN_TIMEOUT_MS
        NotDarkride = 3,          // an answer, but not a sign-in server's (a web page, or a token answer missing its parts)
        ServerTrouble = 4,        // the sign-in server answered with trouble of its own
        TooManyTries = 5,         // the sign-in server asks the caller to wait (HTTP 429): about the caller, not the account
        Busy = 6                  // the sign-in server is busy for a moment (a 429 or 5xx answer whose "reason" is "busy")
    };
    // how long a sign-in request may take before it counts as no answer
    static const int SIGN_IN_TIMEOUT_MS = 15000;
    // With TooManyTries or Busy: how many seconds the sign-in server asks the caller to wait (its JSON answer's whole number
    // "retry_after", at most MAX_RETRY_AFTER_SECONDS), or 0 when it said none. Set just before loginFailedBecause; 0
    // after any other failure and from each new try. Only the number is kept, never the server's text.
    int loginRetryAfterSeconds() const { return _loginRetryAfterSeconds; }
    static const int MAX_RETRY_AFTER_SECONDS = 900;

    AccountSettings& getAccountSettings() { return _settings; }

public slots:
    void requestAccessToken(const QString& login, const QString& password);
    // an AI resident's body: its username and its connection key (the client-credentials grant)
    void requestAccessTokenWithKey(const QString& username, const QString& key);
    void requestAccessTokenWithAuthCode(const QString& authCode,
                                        const QString& clientId,
                                        const QString& clientSecret,
                                        const QString& redirectUri);
    void refreshAccessToken();

    void requestAccessTokenFinished();
    void refreshAccessTokenFinished();
    void requestProfileFinished();
    void refreshAccessTokenError(QNetworkReply::NetworkError error);
    void requestProfileError(QNetworkReply::NetworkError error);
    void logout();
    void generateNewUserKeypair() { generateNewKeypair(); }
    void generateNewDomainKeypair(const QUuid& domainID) { generateNewKeypair(false, domainID); }

signals:
    void authRequired();
    void authEndpointChanged();
    void usernameChanged(const QString& username);
    void profileChanged();
    void loginComplete(const QUrl& authURL);
    /// Why a sign-in failed (a LoginFailure); always just before loginFailed(), on the same thread.
    void loginFailedBecause(int reason);
    void loginFailed();
    void logoutComplete();
    /// The metaverse ended this sign-in (setEndsRefusedSignIn); emitted just before the logout() that follows it.
    /// reason: a code, "signed-out-elsewhere" (the token and its refresh were refused) or "no-refresh-token"
    void signInEnded(const QString& reason);
    void newKeypair();
    void accountSettingsLoaded();

private slots:
    void handleKeypairGenerationError();
    void processGeneratedKeypair(QByteArray publicKey, QByteArray privateKey);
    void uploadPublicKey();
    void publicKeyUploadSucceeded(QNetworkReply* reply);
    void publicKeyUploadFailed(QNetworkReply* reply);
    void generateNewKeypair(bool isUserKeypair = true, const QUuid& domainID = QUuid());

    void requestAccountSettings();
    void requestAccountSettingsFinished();
    void requestAccountSettingsError(QNetworkReply::NetworkError error);
    void postAccountSettings();
    void postAccountSettingsFinished();
    void postAccountSettingsError(QNetworkReply::NetworkError error);

private:
    AccountManager(AccountManager const& other) = delete;
    void operator=(AccountManager const& other) = delete;

    void persistAccountToFile();
    // a sign-in that failed: why (with the wait asked, for TooManyTries), then loginFailed, back to back
    void failSignIn(LoginFailure reason, const QString& detail, int retryAfterSeconds = 0);
    int _loginRetryAfterSeconds { 0 };

    void passSuccessToCallback(QNetworkReply* reply);
    void passErrorToCallback(QNetworkReply* reply);

    // a reply to a request that carried our current access token came back 401 (setEndsRefusedSignIn)
    void accessTokenRefused(const char* where);
    void endSignIn(const QString& reason);
    bool carriesCurrentToken(const QNetworkReply* reply);
    // a 401 for our current token that is a refusal of the token: not the metaverse's "Unverified" (a valid token,
    // the account's email not verified yet), which a refresh can't change
    bool refusesCurrentToken(QNetworkReply* reply);
    // the metaverse took the token but the account's email isn't verified: message "Unverified", or reason
    // "unverified" where a route's filter rewrites the message (the instance routes' PeopleErrorsFilter)
    static bool isUnverifiedAnswer(QNetworkReply* reply);

    UserAgentGetter _userAgentGetter;

    QUrl _authURL;

    DataServerAccountInfo _accountInfo;
    bool _isWaitingForTokenRefresh { false };
    bool _isAgent { false };
    bool _keyLogin { false }; // signed in with a connection key: nothing is written to AccountInfo.bin
    bool _endsRefusedSignIn { false };    // setEndsRefusedSignIn
    bool _refreshAfterRefusal { false };  // the refresh running was asked because the access token was refused
    QString _tokenFromRefusalRefresh;     // the access token that refresh gave: refused too, the sign-in is over
    bool _signInEnding { false };         // endSignIn's logout: the refused token posts no settings

    bool _isWaitingForKeypairResponse { false };
    QByteArray _pendingPrivateKey;
    QByteArray _pendingPublicKey;

    QUuid _sessionID { QUuid::createUuid() };


    bool _accountSettingsEnabled { false };
    AccountSettings _settings;
    quint64 _currentSyncTimestamp { 0 };
    quint64 _lastSuccessfulSyncTimestamp { 0 };
    int _numPullRetries { 0 };
    QTimer* _pullSettingsRetryTimer { nullptr };
    QTimer* _postSettingsTimer { nullptr };
};

#endif  // hifi_AccountManager_h
