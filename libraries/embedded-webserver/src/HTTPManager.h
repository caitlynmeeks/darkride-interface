//
//  HTTPManager.h
//  libraries/embedded-webserver/src
//
//  Created by Stephen Birarda on 1/16/14.
//  Copyright 2014 High Fidelity, Inc.
//
//  Heavily based on Andrzej Kapolka's original HTTPManager class
//  found from another one of his projects.
//  https://github.com/ey6es/witgap/tree/master/src/cpp/server/http
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_HTTPManager_h
#define hifi_HTTPManager_h

#include <QtNetwork/QTcpServer>
#include <QtCore/QTimer>

class HTTPConnection;
class HTTPSConnection;

class HTTPRequestHandler {
public:
    /// Handles an HTTP request.
    virtual bool handleHTTPRequest(HTTPConnection* connection, const QUrl& url, bool skipSubHandler = false) = 0;
};

/// Handles HTTP connections
class HTTPManager : public QTcpServer, public HTTPRequestHandler {
   Q_OBJECT
public:
    /// Initializes the manager.
    HTTPManager(const QHostAddress& listenAddress, quint16 port, const QString& documentRoot, HTTPRequestHandler* requestHandler = nullptr);
    
    bool handleHTTPRequest(HTTPConnection* connection, const QUrl& url, bool skipSubHandler = false) override;

    /// Listens on another address, same port: closes the listening socket and listens again. Moving to a loopback
    /// address also closes every connection from another computer that hasn't had its answer yet. If the new listen
    /// fails, nothing listens (never the old address): a log line, and a try every 30 s, without quitting.
    bool setListenAddress(const QHostAddress& listenAddress);
    const QHostAddress& listenAddress() const { return _listenAddress; }

private slots:
    void isTcpServerListening();
    void queuedExit(QString errorMessage);
    
private:
    bool bindSocket();
    
protected:
    /// Accepts all pending connections
    virtual void incomingConnection(qintptr socketDescriptor) override;
    virtual bool requestHandledByRequestHandler(HTTPConnection* connection, const QUrl& url);
    
    QHostAddress _listenAddress;
    QString _documentRoot;
    HTTPRequestHandler* _requestHandler;
    QTimer* _isListeningTimer;
    const quint16 _port;
    bool _quitIfListenFails { true };  // at start, as before; not after setListenAddress()
};

#endif // hifi_HTTPManager_h
