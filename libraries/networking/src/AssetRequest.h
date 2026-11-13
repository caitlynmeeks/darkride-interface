//
//  AssetRequest.h
//  libraries/networking/src
//
//  Created by Ryan Huffman on 2015/07/24
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_AssetRequest_h
#define hifi_AssetRequest_h

#include <QByteArray>
#include <QObject>
#include <QString>

#include "AssetClient.h"
#include "AssetUtils.h"

#include "ByteRange.h"

const QString ATP_SCHEME { "atp:" };

class AssetRequest : public QObject {
   Q_OBJECT
public:
    enum State {
        NotStarted = 0,
        WaitingForData,
        Finished
    };
    
    enum Error {
        NoError,
        NotFound,
        InvalidByteRange,
        InvalidHash,
        HashVerificationFailed,
        SizeVerificationFailed,
        NetworkError,
        UnknownError,
        TooLarge        // the file is larger than setMaxSize allows
    };
    Q_ENUM(Error)
    AssetRequest(const QString& hash, const ByteRange& byteRange = ByteRange());
    virtual ~AssetRequest() override;

    Q_INVOKABLE void start();

    // The most the file may be, in bytes (set before start; 0, the default, is no limit). A request for the whole
    // file then asks the asset server for at most maxSize + 1 bytes (ByteRange::upTo), so a file over the limit costs
    // no more than that to find out; a reply of maxSize bytes or fewer is the whole file and is checked against its
    // hash and kept in the cache as before. A larger file, from the server or from the cache, fails with TooLarge and
    // nothing of it is kept. With a byte range of the caller's own, the range is asked for as it is and only what
    // comes back is judged.
    void setMaxSize(int64_t maxSize) { _maxSize = maxSize > 0 ? maxSize : 0; }

    const QByteArray& getData() const { return _data; }
    const State& getState() const { return _state; }
    const Error& getError() const { return _error; }
    const QString getErrorString() const;
    QUrl getUrl() const { return AssetUtils::getATPUrl(_hash); }
    QString getHash() const { return _hash; }

    bool loadedFromCache() const { return _loadedFromCache; }

signals:
    void finished(AssetRequest* thisRequest);
    void progress(qint64 totalReceived, qint64 total);

private:
    int _requestID;
    State _state = NotStarted;
    Error _error = NoError;
    uint64_t _totalReceived { 0 };
    QString _hash;
    QByteArray _data;
    int _numPendingRequests { 0 };
    MessageID _assetRequestID { INVALID_MESSAGE_ID };
    const ByteRange _byteRange;
    int64_t _maxSize { 0 };
    bool _loadedFromCache { false };
};

#endif
