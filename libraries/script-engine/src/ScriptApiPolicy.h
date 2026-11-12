//
//  ScriptApiPolicy.h
//
//  Created by scripting on 2026-10-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  What a world's scripts may touch on a visitor's client. A world's entity scripts run on every visitor's computer;
//  they get what the world's content needs (the scene, the visitor's avatar and hands, sounds, local visuals,
//  messages, web requests under the network rule) and nothing that operates the visitor's app, acts as the
//  visitor, or touches their files, account or settings. Those stay with the visitor's own scripts (the app's and
//  the ones the visitor installs): a page gets the page, not the browser.
//
//  The policy is DEFAULT-DENY, in lists of what is allowed: the globals a world's engine gets (everything else is a
//  stand-in with the name and nothing more), the classes whose objects it may use however they were reached (an
//  object of any other class has no members for it, and the refusal is logged so a missing content class shows up
//  in testing), and for a few kept classes the members it may use. Two large classes (MyAvatar, Controller) list
//  the denied members instead, by design, and say so below. A new global, class or member is kept from a world's
//  scripts until it is added here.
//
//  The list is consulted on the HOST, where an engine registers its globals and where the WebAssembly host
//  describes and calls an object's members (and, on QtScript, in the guard object in front of every global), so
//  the gate holds whatever a script does on its side. One list, both engines. The entity engine
//  (ENTITY_CLIENT_SCRIPT) is the one held to it.
//

#ifndef hifi_ScriptApiPolicy_h
#define hifi_ScriptApiPolicy_h

#include <functional>

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QVariantList>

class QObject;
struct QMetaObject;

namespace ScriptApiPolicy {

    // A global a world's script gets. Any other registered global becomes a stand-in of the same name, so an old
    // script fails at the one call instead of at load.
    bool allowsGlobal(const QString& name);

    // A class whose objects a world's script may use, however the object was reached (a global, a value a method
    // hands back). The class's ancestry counts, so a subclass of an allowed class passes. Any other class: no
    // members at all.
    bool allowsClass(const QMetaObject* meta);

    // A method a world's script may not call on an allowed class: for a class with an allow-list, every method not
    // on it; for one with a deny-list, the listed ones. Walks the ancestry (a subclass inherits its base's lists).
    bool deniesMethod(const QMetaObject* meta, const QByteArray& name);

    // A method deniesMethod refuses a world's scripts that the scripts of the avatar the visitor wears may still call
    // (their engine is ScriptEngine::Type::AVATAR, and its gate asks this): what reaches only that avatar's own settings.
    bool allowsForWornAvatarScripts(const QMetaObject* meta, const QByteArray& name);

    // A property a world's script may not write (an allow-listed class: every property not listed as writable).
    bool deniesPropertyWrite(const QMetaObject* meta, const QByteArray& name);

    // A property a world's script may not read either (a list of the visitor's devices or buttons).
    bool deniesPropertyRead(const QMetaObject* meta, const QByteArray& name);
    /// A signal of an allowed class a world's script may not hear (nor fire, on QtScript): those that carry the
    /// visitor's own data, the microphone's samples, the paths of the files the visitor picks and what the tablet's
    /// pages send among them.
    bool deniesSignal(const QMetaObject* meta, const QByteArray& name);

    /// A signal of an allowed class whose deliveries to a world's script are checked one by one (holdsBackDelivery):
    /// those that carry an entity's id.
    bool checksDelivery(const QMetaObject* meta, const QByteArray& name);
    /// A delivery of such a signal a world's script doesn't get: one about an entity it may not see, or a Web entity's
    /// event from an entity that isn't the world's own. The arguments as the signal carries them (an id as an
    /// EntityItemID, a QUuid or its text). Runs on the world's script's thread when the delivery arrives.
    bool holdsBackDelivery(const QMetaObject* meta, const QByteArray& name, const QVariantList& arguments);
    /// A checked signal a world's script hears without its arguments: that it happened, not what it carried.
    bool deliversBare(const QMetaObject* meta, const QByteArray& name);

    /// The address a world's entity scripts read from the location object is the world's own: live while the
    /// visitor is there, and fixed from the moment the visitor's address is about to change.
    /// `world` is an entities engine's world (not an avatar's scripts' or Make's, which travel with the visitor and
    /// read the live address): listed, so that fixWorldAddresses reaches it. From the engine's start.
    void noteEntitiesWorld(int world);
    /// The address is about to change (AddressManager::setBeforeAddressChange; on the thread that changes it, the
    /// main thread or a script's own): every listed world that has no copy yet gets one of the address as it is
    /// now. A world's first copy stays.
    void fixWorldAddresses();
    /// A property of the location object that is read from the world's copy once it is fixed.
    bool fixesAddressRead(const QByteArray& name);
    bool worldAddressIsFixed(int world);
    /// Reads such a property for the calling world's script (ScriptCaller::world) into `value`: its world's fixed
    /// copy, or the live value while there is none. False: not one of them, read it as usual.
    bool readsWorldAddress(QObject* object, const QMetaObject* meta, const QByteArray& name, QVariant& value);

    // The line logged on a refusal.
    QString refusalLine(const QString& object, const QString& member);

    /// What a script of a world that was left may still use (security #32): the guards refuse every other call, read,
    /// write and signal of its. A short list, each entry with its reason.
    bool allowsAfterWorldLeft(const QMetaObject* meta, const QByteArray& name);

    /// The signals a script of a world that was left still hears (its own ending and its own sounds; its timers are the engine's own callbacks, not signals): every other
    /// delivery stops when its world is left.
    bool keepsDeliveryAfterWorldLeft(const QMetaObject* meta, const QByteArray& name);

    /// Whether a class's calls may be noted (HostInterface asks once per class): MyAvatar's.
    bool notesClass(const QMetaObject* meta);
    /// A script's call to such a class that went through (HostInterface's call note, every engine). The calls the app
    /// undoes for a world when the world is left (MyAvatar's animation overrides, and their restores) go to the noter,
    /// with the caller's world (ScriptCaller::world(): 0 for the visitor's own scripts and the app's) and the arguments
    /// as the call converted them.
    void noteCall(const QMetaObject* meta, const QByteArray& method, const QVariantList& arguments);
    using CallNoter = std::function<void(int world, const QByteArray& method, const QVariantList& arguments)>;
    /// Set once by the app at startup. Called on the script's thread, so it is quick and doesn't wait on another thread.
    void setCallNoter(CallNoter noter);

}

#endif // hifi_ScriptApiPolicy_h
