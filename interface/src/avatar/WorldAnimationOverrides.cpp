//
//  WorldAnimationOverrides.cpp
//  interface/src/avatar
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "WorldAnimationOverrides.h"

#include <map>
#include <optional>

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>
#include <QtCore/QThread>
#include <QtCore/QVariantList>

#include <DependencyManager.h>
#include <ScriptApiPolicy.h>

#include "AvatarManager.h"
#include "InterfaceLogging.h"
#include "MyAvatar.h"

namespace {

// who set an override last (a world, or 0 for the visitor's own scripts) and the clip it set
struct Setter {
    int world;
    QString url;
};

// the main thread's only
std::optional<Setter> mainSetter;
std::optional<Setter> handSetters[2];  // [0] the left hand's, [1] the right's
std::map<QString, Setter> roleSetters;

int handIndex(bool isLeft) {
    return isLeft ? 0 : 1;
}

// a script's call that went through, in the order they were made (each comes after its own call reached the avatar,
// which goes to the main thread the same way)
void note(int world, const QByteArray& method, const QVariantList& arguments) {
    auto text = [&](int index) { return index < arguments.size() ? arguments[index].toString() : QString(); };
    auto flag = [&](int index) { return index < arguments.size() && arguments[index].toBool(); };
    if (method == "overrideAnimation") {
        mainSetter = Setter { world, text(0) };
    } else if (method == "restoreAnimation") {
        mainSetter.reset();
    } else if (method == "overrideRoleAnimation") {
        roleSetters[text(0)] = Setter { world, text(1) };
    } else if (method == "restoreRoleAnimation") {
        roleSetters.erase(text(0));
    } else if (method == "overrideHandAnimation") {
        handSetters[handIndex(flag(0))] = Setter { world, text(1) };
    } else if (method == "restoreHandAnimation") {
        handSetters[handIndex(flag(0))].reset();
    }
}

}  // namespace

void WorldAnimationOverrides::start() {
    // on the script's thread: on to the main thread, as the call itself went
    ScriptApiPolicy::setCallNoter([](int world, const QByteArray& method, const QVariantList& arguments) {
        if (QCoreApplication* app = QCoreApplication::instance()) {  // none once the app is shutting down
            QMetaObject::invokeMethod(app, [world, method, arguments] {
                note(world, method, arguments);
            }, Qt::QueuedConnection);
        }
    });
}

void WorldAnimationOverrides::restoreWorld(int world) {
    if (world <= 0) {
        return;
    }
    auto myAvatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    auto skeleton = myAvatar ? myAvatar->getSkeletonModel() : nullptr;
    // only where the world set the override last and it still shows the world's clip: an override set since, by the
    // visitor's own scripts or the app, stays
    auto stillShows = [&](const Setter& setter, const QString& showing) {
        return setter.world == world && skeleton && showing == setter.url;
    };
    QStringList restored;
    if (mainSetter && mainSetter->world == world) {
        if (stillShows(*mainSetter, skeleton ? skeleton->getRig().getOverrideAnimationURL() : QString())) {
            myAvatar->restoreAnimation();
            restored << "the main override";
        }
        mainSetter.reset();
    }
    for (bool isLeft : { true, false }) {
        std::optional<Setter>& setter = handSetters[handIndex(isLeft)];
        if (setter && setter->world == world) {
            if (stillShows(*setter, skeleton ? skeleton->getRig().getHandAnimationURL(isLeft) : QString())) {
                myAvatar->restoreHandAnimation(isLeft);
                restored << (isLeft ? "the left hand's" : "the right hand's");
            }
            setter.reset();
        }
    }
    for (auto role = roleSetters.begin(); role != roleSetters.end();) {
        if (role->second.world != world) {
            ++role;
            continue;
        }
        if (stillShows(role->second, skeleton ? skeleton->getRig().getRoleAnimationURL(role->first) : QString())) {
            myAvatar->restoreRoleAnimation(role->first);
            restored << "role " + role->first;
        }
        role = roleSetters.erase(role);
    }
    if (!restored.isEmpty()) {
        qCDebug(interfaceapp) << "A world left: its animation overrides restored:" << restored.join(", ");
    }
}
