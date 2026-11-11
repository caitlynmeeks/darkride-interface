//
//  HTTPManager.cpp
//  libraries/embedded-webserver/src
//
//  Created by Stephen Birarda on 1/16/14.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "HTTPManager.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDebug>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QMimeDatabase>
#include <QtCore/QRegularExpression>
#include <QtNetwork/QTcpSocket>

#include "HTTPConnection.h"
#include "HTTPRequestGuard.h"
#include "EmbeddedWebserverLogging.h"

const int SOCKET_ERROR_EXIT_CODE = 2;
const int SOCKET_CHECK_INTERVAL_IN_MS = 30000;

HTTPManager::HTTPManager(const QHostAddress& listenAddress, quint16 port, const QString& documentRoot, HTTPRequestHandler* requestHandler) :
    _listenAddress(listenAddress),
    _documentRoot(documentRoot),
    _requestHandler(requestHandler),
    _port(port)
{
    bindSocket();
    
    _isListeningTimer = new QTimer(this);
    connect(_isListeningTimer, &QTimer::timeout, this, &HTTPManager::isTcpServerListening);
    _isListeningTimer->start(SOCKET_CHECK_INTERVAL_IN_MS);
}

void HTTPManager::incomingConnection(qintptr socketDescriptor) {
    QTcpSocket* socket = new QTcpSocket(this);
    
    if (socket->setSocketDescriptor(socketDescriptor)) {
        new HTTPConnection(socket, this);
    } else {
        delete socket;
    }
}

bool HTTPManager::handleHTTPRequest(HTTPConnection* connection, const QUrl& url, bool skipSubHandler) {
    // Reject paths with embedded NULs
    if (url.path().contains(QChar(0x00))) {
        connection->respond(HTTPConnection::StatusCode400, "Embedded NULs not allowed in requests");
        qCWarning(embeddedwebserver) << "Received a request with embedded NULs";
        return true;
    }

    if (!skipSubHandler && requestHandledByRequestHandler(connection, url)) {
        // this request was handled by our request handler object
        // so we don't need to attempt to do so in the document root
        return true;
    }
    
    if (!_documentRoot.isEmpty()) {
        // check to see if there is a file to serve from the document root for this path
        QString subPath = url.path();

        // remove any slash at the beginning of the path
        if (subPath.startsWith('/')) {
            subPath.remove(0, 1);
        }

        QString absoluteDocumentRoot { QFileInfo(_documentRoot).absolutePath() };
        QString filePath;
        QFileInfo pathFileInfo { _documentRoot + subPath };
        QString absoluteFilePath { pathFileInfo.absoluteFilePath() };

        // The absolute path for this file isn't under the document root
        if (absoluteFilePath.indexOf(absoluteDocumentRoot) != 0) {
            qCWarning(embeddedwebserver) << absoluteFilePath << "is outside the document root";
            connection->respond(HTTPConnection::StatusCode400, "Requested path outside document root");
            return true;
        }

        if (pathFileInfo.isFile()) {
            filePath = absoluteFilePath;
        } else if (subPath.size() > 0 && !subPath.endsWith('/') && pathFileInfo.isDir()) {
            // this could be a directory with a trailing slash
            // send a redirect to the path with a slash so we can
            QString redirectLocation = '/' + subPath + '/';
            
            if (!url.query().isEmpty()) {
                redirectLocation += "?" + url.query();
            }
            
            QHash<QByteArray, QByteArray> redirectHeader;
            redirectHeader.insert(QByteArray("Location"), redirectLocation.toUtf8());
            
            connection->respond(HTTPConnection::StatusCode302, "", HTTPConnection::DefaultContentType, redirectHeader);
            return true;
        }
        
        // if the last thing is a trailing slash then we want to look for index file
        if (subPath.endsWith('/') || subPath.size() == 0) {
            QStringList possibleIndexFiles = QStringList() << "index.html" << "index.shtml";
            
            foreach (const QString& possibleIndexFilename, possibleIndexFiles) {
                if (QFileInfo(absoluteFilePath + possibleIndexFilename).exists()) {
                    filePath = absoluteFilePath + possibleIndexFilename;
                    break;
                }
            }
        }
        
        if (!filePath.isEmpty()) {
            // file exists, serve it
            static QMimeDatabase mimeDatabase;
            
            auto localFile = std::unique_ptr<QFile>(new QFile(filePath));
            localFile->open(QIODevice::ReadOnly);
            QByteArray localFileData;
            
            QFileInfo localFileInfo(filePath);
            
            if (localFileInfo.completeSuffix() == "shtml") {
                localFileData = localFile->readAll();
                // this is a file that may have some SSI statements
                // the only thing we support is the include directive, but check the contents for that
                
                // catches <!--#include virtual ... --> and <!--#include file .. --> directives; \s and \S as Unicode
                // classes, as QRegExp read them (libraries/networking RegexCompat.h; the Qt 6 move)
                const QString includeRegExpString = "<!--\\s*#include\\s+(virtual|file)\\s?=\\s?\"(\\S+)\"\\s*-->";
                static const QRegularExpression includeRegExp(includeRegExpString,
                    QRegularExpression::DotMatchesEverythingOption | QRegularExpression::UseUnicodePropertiesOption);
                QRegularExpressionMatch includeMatch;
                
                int matchPosition = 0;
                
                QString localFileString(localFileData);
                
                while ((includeMatch = includeRegExp.match(localFileString, matchPosition)).hasMatch()) {
                    matchPosition = includeMatch.capturedStart(0);
                    // check if this is a file or vitual include
                    bool isFileInclude = includeMatch.captured(1) == "file";
                    
                    // setup the correct file path for the included file
                    QString includeFilePath = isFileInclude
                    ? localFileInfo.canonicalPath() + "/" + includeMatch.captured(2)
                    : _documentRoot + includeMatch.captured(2);
                    
                    QString replacementString;
                    
                    if (QFileInfo(includeFilePath).isFile()) {
                        
                        QFile includedFile(includeFilePath);
                        includedFile.open(QIODevice::ReadOnly);
                        
                        replacementString = QString(includedFile.readAll());
                    } else {
                        qCDebug(embeddedwebserver) << "SSI include directive referenced a missing file:" << includeFilePath;
                    }
                    
                    // replace the match with the contents of the file, or an empty string if the file was not found
                    localFileString.replace(matchPosition, includeMatch.capturedLength(0), replacementString);
                    
                    // push the match position forward so we can check the next match
                    matchPosition += includeMatch.capturedLength(0);
                }
                
                localFileData = localFileString.toLocal8Bit();
            }

            // if this is an shtml file just make the MIME type match HTML so browsers aren't confused
            // otherwise use the mimeDatabase to look it up
            auto mimeType = localFileInfo.suffix() == "shtml"
                ? QString { "text/html" }
                : mimeDatabase.mimeTypeForFile(filePath).name();

            if (localFileData.isNull()) {
                connection->respond(HTTPConnection::StatusCode200, std::move(localFile), qPrintable(mimeType));
            } else {
                connection->respond(HTTPConnection::StatusCode200, localFileData, qPrintable(mimeType));
            }

            return true;
        }
    }
    
    // respond with a 404
    connection->respond(HTTPConnection::StatusCode404, "Resource not found.");
    
    return true;
}

bool HTTPManager::requestHandledByRequestHandler(HTTPConnection* connection, const QUrl& url) {
    return _requestHandler && _requestHandler->handleHTTPRequest(connection, url);
}

void HTTPManager::isTcpServerListening() {
    if (!isListening()) {
        qCWarning(embeddedwebserver) << "Socket on port " << QString::number(_port) << " is no longer listening";
        bindSocket();
    }
}

bool HTTPManager::bindSocket() {
    qCDebug(embeddedwebserver) << "Attempting to bind TCP socket on port " << QString::number(_port);
    
    if (listen(_listenAddress, _port)) {
        qCDebug(embeddedwebserver) << "TCP socket is listening on" << serverAddress() << "and port" << serverPort();
        
        return true;
    } else if (_quitIfListenFails) {
        QString errorMessage = "Failed to open HTTP server socket: " + errorString() + ", can't continue";
        QMetaObject::invokeMethod(this, "queuedExit", Qt::QueuedConnection, Q_ARG(QString, errorMessage));
        return false;
    } else {
        qCCritical(embeddedwebserver) << "Can't listen on" << _listenAddress << "port" << _port << ":" << errorString()
            << "- nothing listens; trying again in" << SOCKET_CHECK_INTERVAL_IN_MS / 1000 << "s";
        return false;
    }
}

bool HTTPManager::setListenAddress(const QHostAddress& listenAddress) {
    if (listenAddress == _listenAddress && isListening()) {
        return true;
    }

    // the old address stops first: if the new listen fails, nothing listens
    close();
    _listenAddress = listenAddress;
    _quitIfListenFails = false;

    if (listenAddress.isLoopback()) {
        // a connection from another computer that hasn't had its answer goes now; one that has its answer and is
        // only sending it out finishes
        const auto connections = findChildren<HTTPConnection*>(QString(), Qt::FindDirectChildrenOnly);
        for (HTTPConnection* connection : connections) {
            QTcpSocket* socket = connection->socket();
            if (!http_request_guard::isLoopbackPeer(connection->peerAddress()) &&
                socket->state() == QAbstractSocket::ConnectedState) {
                qCDebug(embeddedwebserver) << "Closing a connection from" << connection->peerAddress()
                    << "on the move to" << listenAddress;
                socket->abort();
                connection->deleteLater();
            }
        }
    }

    return bindSocket();
}

void HTTPManager::queuedExit(QString errorMessage) {
    if (!errorMessage.isEmpty()) {
        qCCritical(embeddedwebserver) << qPrintable(errorMessage);
    }
    QCoreApplication::exit(SOCKET_ERROR_EXIT_CODE);
}
