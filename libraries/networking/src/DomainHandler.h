//
//  DomainHandler.h
//  libraries/networking/src
//
//  Created by Stephen Birarda on 2/18/2014.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_DomainHandler_h
#define hifi_DomainHandler_h

#include <atomic>
#include <memory>

#include <QProcessEnvironment>

#include <QtCore/QJsonObject>
#include <QtCore/QMutex>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtCore/QUrl>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QHostInfo>

#include <shared/ReadWriteLockable.h>
#include <SettingHandle.h>

#include "HifiSockAddr.h"
#include "NetworkPeer.h"
#include "NLPacket.h"
#include "NLPacketList.h"
#include "Node.h"
#include "ReceivedMessage.h"
#include "NetworkingConstants.h"

const unsigned short DEFAULT_DOMAIN_SERVER_PORT = 
    QProcessEnvironment::systemEnvironment()
    .contains("HIFI_DOMAIN_SERVER_PORT")
        ? QProcessEnvironment::systemEnvironment()
            .value("HIFI_DOMAIN_SERVER_PORT")
            .toUShort()
        : 40102;

const unsigned short DEFAULT_DOMAIN_SERVER_DTLS_PORT = 
    QProcessEnvironment::systemEnvironment()
    .contains("HIFI_DOMAIN_SERVER_DTLS_PORT")
        ? QProcessEnvironment::systemEnvironment()
            .value("HIFI_DOMAIN_SERVER_DTLS_PORT")
            .toUShort()
        : 40103;

const quint16 DOMAIN_SERVER_HTTP_PORT = 
    QProcessEnvironment::systemEnvironment()
    .contains("HIFI_DOMAIN_SERVER_HTTP_PORT")
        ? QProcessEnvironment::systemEnvironment()
            .value("HIFI_DOMAIN_SERVER_HTTP_PORT")
            .toUInt()
        : 40100;

const quint16 DOMAIN_SERVER_HTTPS_PORT = 
    QProcessEnvironment::systemEnvironment()
    .contains("HIFI_DOMAIN_SERVER_HTTPS_PORT")
        ? QProcessEnvironment::systemEnvironment()
            .value("HIFI_DOMAIN_SERVER_HTTPS_PORT")
            .toUInt()
        : 40101;

const int MAX_SILENT_DOMAIN_SERVER_CHECK_INS = 25;

class DomainHandler : public QObject {
    Q_OBJECT
public:
    DomainHandler(QObject* parent = 0);

    void disconnect(QString reason);
    void clearSettings();

    const QUuid& getUUID() const { return _uuid; }
    void setUUID(const QUuid& uuid);

    Node::LocalID getLocalID() const { return _localID; }
    void setLocalID(Node::LocalID localID) { _localID = localID; }

    QString getHostname() const { return _domainURL.host(); }

    QUrl getErrorDomainURL(){ return _errorDomainURL; }
    void setErrorDomainURL(const QUrl& url);

    int getLastDomainConnectionError() { return _lastDomainConnectionError; }

    const QHostAddress& getIP() const { return _sockAddr.getAddress(); }
    void setIPToLocalhost() { _sockAddr.setAddress(QHostAddress(QHostAddress::LocalHost)); }

    const HifiSockAddr& getSockAddr() const { return _sockAddr; }
    void setSockAddr(const HifiSockAddr& sockAddr, const QString& hostname);

    // the id of the domain server's hostname lookup that is under way (QHostInfo::lookupHost), -1 when none
    int getHostLookupID() const { return _hostLookupID; }

    // whether a packet came from the domain server this client is talking to (its address and port)
    bool isFromDomainServer(ReceivedMessage& message) const;

    unsigned short getPort() const { return _sockAddr.getPort(); }
    void setPort(quint16 port) { _sockAddr.setPort(port); }
    // whether the domain's port was chosen (named in the URL, or given on an assignment client's command line);
    // a local domain named only "localhost" is otherwise found through shared memory (NodeList)
    bool hasExplicitPort() const { return _explicitPort; }
    void setExplicitPort(bool explicitPort) { _explicitPort = explicitPort; }

    const QUuid& getConnectionToken() const { return _connectionToken; }
    void setConnectionToken(const QUuid& connectionToken) { _connectionToken = connectionToken; }

    const QUuid& getAssignmentUUID() const { return _assignmentUUID; }
    void setAssignmentUUID(const QUuid& assignmentUUID) { _assignmentUUID = assignmentUUID; }

    const QUuid& getPendingDomainID() const { return _pendingDomainID; }

    const QUuid& getICEClientID() const { return _iceClientID; }

    bool requiresICE() const { return !_iceServerSockAddr.isNull(); }
    const HifiSockAddr& getICEServerSockAddr() const { return _iceServerSockAddr; }
    NetworkPeer& getICEPeer() { return _icePeer; }
    void activateICELocalSocket();
    void activateICEPublicSocket();

    bool isConnected() const { return _isConnected; }
    void setIsConnected(bool isConnected);
    bool isServerless() const { return _domainURL.scheme() != URL_SCHEME_HIFI; }

    // The current connection to a world, as it was made: its id (0 while there is none; a fresh one, never reused in
    // this process, for each connection), the count of connections ended so far (the epoch, never lowered), where it
    // was made to (the domain's URL and the address and port then; a world file has its URL only) and whether it is a
    // world file. It is replaced whole when a connection begins or ends and never changed while it lasts (a later
    // address or port leaves it), so a copy read on any thread is one consistent state.
    struct Connection {
        quint64 epoch { 0 };
        quint64 id { 0 };
        QUrl url;
        QHostAddress address;
        quint16 port { 0 };
        bool serverless { false };
    };
    std::shared_ptr<const Connection> currentConnection() const;
    // How many times in this process the connection's copy has been replaced (a connection began or ended), never
    // lowered: one atomic read, for a test that must not take a lock (one made under the entity tree's lock) and only
    // asks whether the connection changed since an earlier read. There is one DomainHandler per process (NodeList's).
    static quint64 connectionChanges() { return _connectionChanges.load(std::memory_order_acquire); }
    // the connection ends: id 0 and the epoch one higher, once per connection (nothing when there is none); called
    // before anyone hears of the ending, and by NodeList::reset before its nodes are removed
    void endConnection();
    // NodeList takes a domain server's list: a domain connection's copy begins here when none stands (id 0) or a world
    // file's does, before the handler is marked connected; a domain copy already standing is kept
    void takeDomainList();

    // A world file (a serverless domain, or the error world) is loaded in three steps, each refused once the handler
    // has moved on: startWorldFileLoad when its download starts gives the load's number (0: the handler is no longer on
    // that file); beginServerless when it has arrived, before its content is handed to the entity tree, gives the new
    // connection's id (0: the handler moved elsewhere, or a newer load of the file was started, so the content is not
    // used); connectedToServerless after the hand-over marks that connection connected (false if it already ended).
    // A move elsewhere (hardReset) makes every load under way stale.
    quint64 startWorldFileLoad(const QUrl& url);
    quint64 beginServerless(const QUrl& url, quint64 load);
    bool connectedToServerless(quint64 connectionID, std::map<QString, QString> namedPaths);
    bool getInterstitialModeEnabled() const;
    void setInterstitialModeEnabled(bool enableInterstitialMode);

    void loadedErrorDomain(std::map<QString, QString> namedPaths);

    QString getViewPointFromNamedPath(QString namedPath);

    bool hasSettings() const { return !_settingsObject.isEmpty(); }
    void requestDomainSettings();
    const QJsonObject& getSettingsObject() const { return _settingsObject; }

    void setPendingPath(const QString& pendingPath) { _pendingPath = pendingPath; }
    const QString& getPendingPath() { return _pendingPath; }
    void clearPendingPath() { _pendingPath.clear(); }

    bool isSocketKnown() const { return !_sockAddr.getAddress().isNull(); }

    void softReset(QString reason);

    int getCheckInPacketsSinceLastReply() const { return _checkInPacketsSinceLastReply; }
    bool checkInPacketTimeout();
    void clearPendingCheckins() { _checkInPacketsSinceLastReply = 0; }

    // a world that lets in signed-in visitors only refused us while we're signed out: we check in only now and then
    // (SIGNED_OUT_CHECK_IN_MSECS) until the visitor signs in, the domain changes or the connection is reset
    bool holdCheckInForSignIn();
    bool signedIn();

    /**jsdoc
     * <p>The reasons that you may be refused connection to a domain are defined by numeric values:</p>
     * <table>
     *   <thead>
     *     <tr>
     *       <th>Reason</th>
     *       <th>Value</th>
     *       <th>Description</th>
     *     </tr>
     *   </thead>
     *   <tbody>
     *     <tr>
     *       <td><strong>Unknown</strong></td>
     *       <td><code>0</code></td>
     *       <td>Some unknown reason.</td>
     *     </tr>
     *     <tr>
     *       <td><strong>ProtocolMismatch</strong></td>
     *       <td><code>1</code></td>
     *       <td>The communications protocols of the domain and your Interface are not the same.</td>
     *     </tr>
     *     <tr>
     *       <td><strong>LoginError</strong></td>
     *       <td><code>2</code></td>
     *       <td>You could not be logged into the domain.</td>
     *     </tr>
     *     <tr>
     *       <td><strong>NotAuthorized</strong></td>
     *       <td><code>3</code></td>
     *       <td>You are not authorized to connect to the domain.</td>
     *     </tr>
     *     <tr>
     *       <td><strong>TooManyUsers</strong></td>
     *       <td><code>4</code></td>
     *       <td>The domain already has its maximum number of users.</td>
     *     </tr>
     *     <tr>
     *       <td><strong>TimedOut</strong></td>
     *       <td><code>5</code></td>
     *       <td>Connecting to the domain timed out.</td>
     *     </tr>
     *   </tbody>
     * </table>
     * @typedef {number} Window.ConnectionRefusedReason
     */
    enum class ConnectionRefusedReason : uint8_t {
        Unknown,
        ProtocolMismatch,
        LoginError,
        NotAuthorized,
        TooManyUsers,
        TimedOut
    };

public slots:
    /// leaves the domain and stops trying it, as before a first connection: disconnected, its address forgotten (no
    /// more check-ins), and no refresh of the last lookup. The next lookup connects afresh. The sign-in screen after a
    /// logout holds the client here, out of the world, until someone signs in (#34): with a plain disconnect the
    /// check-ins went on, and the refresh timer went back to the last world every 2.5 s
    void leave(QString reason);
    void setURLAndID(QUrl domainURL, QUuid id);
    void setIceServerHostnameAndID(const QString& iceServerHostname, const QUuid& id);

    void processSettingsPacketList(QSharedPointer<ReceivedMessage> packetList);
    void processICEPingReplyPacket(QSharedPointer<ReceivedMessage> message);
    void processDTLSRequirementPacket(QSharedPointer<ReceivedMessage> dtlsRequirementPacket);
    void processICEResponsePacket(QSharedPointer<ReceivedMessage> icePacket);
    void processDomainServerConnectionDeniedPacket(QSharedPointer<ReceivedMessage> message);

    // sets domain handler in error state.
    void setRedirectErrorState(QUrl errorUrl, QString reasonMessage = "", int reason = -1, const QString& extraInfo = "");

    bool isInErrorState() { return _isInErrorState; }

private slots:
    void completedHostnameLookup(const QHostInfo& hostInfo);
    void completedIceServerHostnameLookup();

signals:
    void domainURLChanged(QUrl domainURL);

    // NOTE: the emission of completedSocketDiscovery does not mean a connection to DS is established
    // It means that, either from DNS lookup or ICE, we think we have a socket we can talk to DS on
    void completedSocketDiscovery();

    void resetting();
    void connectedToDomain(QUrl domainURL);
    void disconnectedFromDomain();

    void iceSocketAndIDReceived();
    void icePeerSocketsReceived();

    void settingsReceived(const QJsonObject& domainSettingsObject);
    void settingsReceiveFail();

    void domainConnectionRefused(QString reasonMessage, int reason, const QString& extraInfo);
    void redirectToErrorDomainURL(QUrl errorDomainURL);
    void redirectErrorStateChanged(bool isInErrorState);

    void limitOfSilentDomainCheckInsReached();
    /// leave() is done: out of the domain on purpose, with nothing to time out (ConnectionMonitor)
    void left();

private:
    bool reasonSuggestsLogin(ConnectionRefusedReason reasonCode);
    void sendDisconnectPacket();
    void hardReset(QString reason);
    void endHostLookup();
    void markConnected(bool isConnected);
    void setWorldFileURL(const QUrl& url);

    bool isHardRefusal(int reasonCode);

    QUuid _uuid;
    Node::LocalID _localID;
    QUrl _domainURL;
    QUrl _errorDomainURL;
    HifiSockAddr _sockAddr;
    int _hostLookupID { -1 };     // the hostname lookup under way for _domainURL, -1 when none
    QString _hostLookupHost;      // the host that lookup was asked for
    // written on NodeList's thread, the main thread (a world file's connection, the app quitting) or an assignment's
    // thread, read on any: replaced whole under the lock, never changed in place
    mutable QMutex _connectionLock;
    std::shared_ptr<const Connection> _connection { std::make_shared<const Connection>() };
    static std::atomic<quint64> _connectionChanges;  // one higher each time _connection is replaced, under the lock
    QUrl _worldFileURL;          // under the lock: the world file the handler is on, empty when none
    quint64 _worldFileLoad { 0 };  // under the lock: the number of that file's load under way, 0 when none
    bool _explicitPort { false };
    QUuid _assignmentUUID;
    QUuid _connectionToken;
    QUuid _pendingDomainID; // ID of domain being connected to, via ICE or direct connection
    QUuid _iceClientID;
    HifiSockAddr _iceServerSockAddr;
    NetworkPeer _icePeer;
    bool _isConnected { false };
    bool _isInErrorState { false };
    QJsonObject _settingsObject;
    QString _pendingPath;
    QTimer _settingsTimer;
    mutable ReadWriteLockable _interstitialModeSettingLock;
#ifdef Q_OS_ANDROID
    Setting::Handle<bool> _enableInterstitialMode{ "enableInterstitialMode", false };
#else
    Setting::Handle<bool> _enableInterstitialMode { "enableInterstitialMode", false };
#endif

    QSet<QString> _domainConnectionRefusals;
    bool _hasCheckedForAccessToken { false };
    int _connectionDenialsSinceKeypairRegen { 0 };
    int _checkInPacketsSinceLastReply { 0 };
    // atomic: on assignment clients the check-in runs on its timer's thread, refusals on the NodeList's
    std::atomic<bool> _waitingForSignIn { false };
    std::atomic<quint64> _lastSignedOutCheckIn { 0 };

    QTimer _apiRefreshTimer;

    std::map<QString, QString> _namedPaths;

    // domain connection error upon connection refusal.
    int _lastDomainConnectionError{ -1 };
};

const QString DOMAIN_SPAWNING_POINT { "/0, -10, 0" };
const QString DEFAULT_NAMED_PATH { "/" };

#endif // hifi_DomainHandler_h
