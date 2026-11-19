//
//  DiscoverabilityManager.h
//  interface/src
//
//  Created by Stephen Birarda on 2015-03-09.
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_DiscoverabilityManager_h
#define hifi_DiscoverabilityManager_h

#include <atomic>

#include <QJsonObject>

#include <DependencyManager.h>
#include <SettingHandle.h>

class QNetworkReply;

namespace Discoverability {
    enum Mode {
        None,
        Friends,
        Connections,
        All
    };
}

Q_DECLARE_METATYPE(Discoverability::Mode);

class DiscoverabilityManager : public QObject, public Dependency {
    Q_OBJECT
    SINGLETON_DEPENDENCY
    
public slots:
    void updateLocation();
    void removeLocation();
    
    Discoverability::Mode getDiscoverabilityMode() { return static_cast<Discoverability::Mode>(_mode.get()); }
    void setDiscoverabilityMode(Discoverability::Mode discoverabilityMode);

    void setVisibility();
    void visibilityChanged(Discoverability::Mode discoverabilityMode);

signals:
    void discoverabilityModeChanged(Discoverability::Mode discoverabilityMode);

public:
    static QString findableByString(Discoverability::Mode discoverabilityMode);

    // Whether the account's own availability has been read from the metaverse since this sign-in (the friends
    // service's answer; chat/FriendsScriptingInterface keeps this in step, false again at sign-out and at a new
    // sign-in). Until it has, updateLocation says nothing about where the person is. Not a slot: the app's own code
    // only, never a script.
    void setAccountAvailabilityKnown(bool known);

private slots:
    void handleHeartbeatResponse(QNetworkReply* requestReply);
    void forgetLastLocation();
    
private:
    DiscoverabilityManager();
    
    Setting::Handle<int> _mode;
    std::atomic<bool> _accountAvailabilityKnown { false };
    QJsonObject _lastLocationObject;
};

#endif // hifi_DiscoverabilityManager_h
