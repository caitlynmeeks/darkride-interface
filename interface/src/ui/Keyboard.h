//
//  Keyboard.h
//  interface/src/scripting
//
//  Created by Dante Ruiz on 2018-08-27.
//  Copyright 2017 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_Keyboard_h
#define hifi_Keyboard_h

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include <QtCore/QObject>
#include <QTimer>
#include <QHash>
#include <QUuid>
#include <DependencyManager.h>
#include <Sound.h>
#include <shared/ReadWriteLockable.h>
#include <SettingHandle.h>

class PointerEvent;


class Key {
public:
    Key() = default;
    ~Key() = default;

    enum Type {
        CHARACTER,
        CAPS,
        CLOSE,
        LAYER,
        BACKSPACE,
        SPACE,
        ENTER
    };

    static Key::Type getKeyTypeFromString(const QString& keyTypeString);

    QUuid getID() const { return _keyID; }
    void setID(const QUuid& id) { _keyID = id; }

    void startTimer(int time);
    bool timerFinished();

    void setKeyString(QString keyString) { _keyString = keyString; }
    QString getKeyString(bool toUpper) const;
    int getScanCode(bool toUpper) const;

    bool isPressed() const { return _pressed; }
    void setIsPressed(bool pressed) { _pressed = pressed; }

    void setSwitchToLayerIndex(int layerIndex) { _switchToLayer = layerIndex; }
    int getSwitchToLayerIndex() const { return _switchToLayer; }

    Type getKeyType() const { return _type; }
    void setKeyType(Type type) { _type = type; }

    glm::vec3 getCurrentLocalPosition() const { return _currentLocalPosition; }

    void saveDimensionsAndLocalPosition();

    void scaleKey(float sensorToWorldScale);
private:
    Type _type { Type::CHARACTER };

    int _switchToLayer { 0 };
    bool _pressed { false };

    QUuid _keyID;
    QString _keyString;

    glm::vec3 _originalLocalPosition;
    glm::vec3 _originalDimensions;
    glm::vec3 _currentLocalPosition;
    bool _originalDimensionsAndLocalPositionSaved { false };

    std::shared_ptr<QTimer> _timer { std::make_shared<QTimer>() };
};

class Keyboard : public QObject, public Dependency, public ReadWriteLockable {
    Q_OBJECT
public:
    Keyboard();
    // start-up and Reload Content: clears a built keyboard; builds again only while a headset is on
    void reset();
    void registerKeyboardHighlighting();
    bool isRaised() const;
    /// Any thread: from another (a script's, through KeyboardScriptingInterface) it's queued to the main thread, where
    /// the keyboard's entities and the VR screen's keyboard panel are made and changed
    void setRaised(bool raised);
    /// The VR screen's keyboard panel (VrScreen): asked first at each raise and lower, on the main thread; true when it
    /// took it (the screen is up), and the 3D keyboard then stays as it is. Main thread
    void setPanelHandler(std::function<bool(bool raised)> handler);
    /// the keyboard panel's entity while it's shown (a press on it keeps the typing where it was); null otherwise
    void setPanelEntity(const QUuid& id);
    bool isPanelEntity(const QUuid& id) const;
    void setResetKeyboardPositionOnRaise(bool reset);
    bool isPassword() const;
    void setPassword(bool password);
    void enableRightMallet();
    void scaleKeyboard(float sensorToWorldScale);
    void enableLeftMallet();
    void disableRightMallet();
    void disableLeftMallet();

    void setLeftHandLaser(unsigned int leftHandLaser);
    void setRightHandLaser(unsigned int rightHandLaser);

    void setPreferMalletsOverLasers(bool preferMalletsOverLasers);
    bool getPreferMalletsOverLasers() const;

    bool getUse3DKeyboard() const;
    void setUse3DKeyboard(bool use);
    bool containsID(const QUuid& id) const;

    void loadKeyboardFile(const QString& keyboardFile);
    QSet<QUuid> getKeyIDs();
    QUuid getAnchorID();

public slots:
    // builds the keyboard if it isn't built yet (a headset came on, or the first raise); any thread
    void ensureCreated();
    void handleTriggerBegin(const QUuid& id, const PointerEvent& event);
    void handleTriggerEnd(const QUuid& id, const PointerEvent& event);
    void handleTriggerContinue(const QUuid& id, const PointerEvent& event);
    void handleHoverBegin(const QUuid& id, const PointerEvent& event);
    void handleHoverEnd(const QUuid& id, const PointerEvent& event);

private:
    struct Anchor {
        QUuid entityID;
        glm::vec3 originalDimensions;
    };

    struct BackPlate {
        QUuid entityID;
        glm::vec3 dimensions;
        glm::vec3 localPosition;
    };

    struct TextDisplay {
        float lineHeight;
        QUuid entityID;
        glm::vec3 localPosition;
        glm::vec3 dimensions;
    };

    void createKeyboard();
    void ensureMallets();
    void removeMallets();
    void raiseKeyboard(bool raise) const;
    void raiseKeyboardAnchor(bool raise) const;
    // the 3D keyboard itself up or down (its entities, mallets or lasers, selection lists); main thread
    void raise3D(bool raised);
    void applyWantedScale();
    void enableStylus();
    void disableStylus();
    void enableSelectionLists();
    void disableSelectionLists();

    void setLayerIndex(int layerIndex);
    void clearKeyboardKeys();
    void switchToLayer(int layerIndex);
    void updateTextDisplay();
    bool shouldProcessEntityAndPointerEvent(const PointerEvent& event) const;
    bool shouldProcessPointerEvent(const PointerEvent& event) const;
    bool shouldProcessEntity() const;
    void addIncludeItemsToMallets();

    void startLayerSwitchTimer();
    bool isLayerSwitchTimerFinished() const;

    bool _raised { false };   // what the visitor sees: the VR screen's keyboard panel or the 3D keyboard (under the lock)
    bool _raised3D { false };   // the 3D keyboard itself (main thread)
    // the avatar's sensor-to-world scale as last reported, and the one the keyboard's entities were last resized to
    // (0: not yet); they differ while the keyboard is down
    std::atomic<float> _wantedScale { 1.0f };
    std::atomic<float> _appliedScale { 0.0f };
    bool _resetKeyboardPositionOnRaise { true };
    bool _password { false };
    bool _capsEnabled { false };
    int _layerIndex { 0 };
    // The lasers type on the 3D keyboard unless the visitor chose mallets (Caity in the headset, 11-25: the lasers did
    // nothing on the keys and there were no mallets). A saved choice stays as it was
    Setting::Handle<bool> _preferMalletsOverLasers { "preferMalletsOverLaser", false };
    std::function<bool(bool raised)> _panelHandler;   // main thread only
    QUuid _panelEntity;                               // under the lock
    unsigned int _leftHandStylus { 0 };
    unsigned int _rightHandStylus { 0 };
    unsigned int _leftHandLaser { 0 };
    unsigned int _rightHandLaser { 0 };
    SharedSoundPointer _keySound { nullptr };
    std::shared_ptr<QTimer> _layerSwitchTimer { std::make_shared<QTimer>() };

    mutable ReadWriteLockable _use3DKeyboardLock;
    mutable ReadWriteLockable _handLaserLock;
    mutable ReadWriteLockable _preferMalletsOverLasersSettingLock;
    mutable ReadWriteLockable _ignoreItemsLock;

    Setting::Handle<bool> _use3DKeyboard { "use3DKeyboard", false };

    QString _typedCharacters;
    TextDisplay _textDisplay;
    Anchor _anchor;
    BackPlate _backPlate;

    QSet<QUuid> _itemsToIgnore;
    std::vector<QHash<QUuid, Key>> _keyboardLayers;

    // true from the start of a build until reset() or a failed load: one build at a time
    bool _created { false };
    // every key entity exists and is in the ignore set; read by setRaised from any thread
    std::atomic<bool> _built { false };
    // a raise asked before the keyboard was built; it shows when the build ends
    std::atomic<bool> _raiseWhenReady { false };
    // which keyboard file request is the current one; a reply from an older one is dropped
    std::atomic<int> _loadGeneration { 0 };
};

#endif
