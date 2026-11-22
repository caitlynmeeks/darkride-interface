//
//  HTTPResourceRequest.h
//  libraries/networking/src
//
//  Created by Ryan Huffman on 2015/07/23
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_HTTPResourceRequest_h
#define hifi_HTTPResourceRequest_h

#include <QNetworkReply>
#include <QUrl>
#include <QTimer>

#include "ResourceRequest.h"
#include "ScriptNetworkPolicy.h"

class HTTPResourceRequest : public ResourceRequest {
    Q_OBJECT
public:
    HTTPResourceRequest(
        const QUrl& url,
        const bool isObservable = true,
        const qint64 callerId = -1,
        const QString& = ""
    ) : ResourceRequest(url, isObservable, callerId) { }
    ~HTTPResourceRequest();

protected:
    virtual void doSend() override;

private slots:
    void onTimeout();
    void onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void onRequestFinished();

private:
    void setupTimer();
    void cleanupTimer();
    // a ruled download (setNetworkRule): judged, then sent to the checked address; a redirect is the next hop
    void judgeAndSend();
    void sendNow();
    bool followRedirect();
    void finishRefused(const QString& reason);
    // the player's private copies (PrivateFileCache) may serve this request: the app turned them on, the request may
    // use a cache, it asks for the whole file, and it isn't a script's own download
    bool mayUsePrivateCopies() const;
    // the sign-in a login download was sent with is still the one in use (the same account's folder, or else the same
    // login): a download that ends after a sign-out or another sign-in is neither kept nor handed out
    bool sameSignIn() const;
    // everything a login ask set, so the request can start over without it
    void forgetLogin();
    // the request's end: its reply let go, finished, counted
    void finishReply();
    // a login download's address in a log line: without its query
    QString loggedUrl(const QUrl& url) const;

    QTimer* _sendTimer { nullptr };
    QNetworkReply* _reply { nullptr };
    QUrl _requestUrl;                     // _url, or the target RedirectCache remembers for it, or _accessTokenUrl
    QUrl _hopUrl;                         // a ruled download: the address it goes to now, by its name
    ScriptNetworkPolicy::Decision _hopDecision;
    int _hops { 0 };
    int _judging { 0 };                   // moves on when the request ends, so a judgement that comes late is dropped
    bool _viaRedirectCache { false };
    bool _triedOriginal { false };        // the remembered target failed and the original URL was asked
    bool _askedWithoutCache { false };    // a "not modified" came with no stored copy: asked once more without the cache
    bool _withAccessToken { false };      // our files host refused it without the player's login: asked again with it
    QUrl _accessTokenUrl;                 // the files-host URL that refused it: the only one asked with the login
    // the player's private copies (PrivateFileCache)
    bool _loginFirst { false };           // asked with the login at once: this account keeps a copy of the address
    bool _loginFirstTried { false };      // not again in this request
    bool _restartedForSignIn { false };   // the sign-in changed during a login download: started over once
    QString _privateKey;                  // the account whose copies this login download uses, or empty: none
    QByteArray _sentAuthorization;        // the login this request sent
    bool _sentConditional { false };      // asked "if modified" with a kept copy's validators
    QByteArray _sentEtag;
    QByteArray _sentLastModified;
};

#endif
