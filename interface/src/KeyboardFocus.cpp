//
//  KeyboardFocus.cpp
//  interface/src
//
//  Which entity has the keyboard, and the highlight drawn around it (see KeyboardFocus.h). The code of
//  Application's setKeyboardFocusHighlight, setKeyboardFocusEntity and handleKeyEventForFocusedEntity, of the frame
//  loop's follow of the focused entity and of the shutdown's deletion of the highlight, with Application reached
//  through qApp for the window, the entities, the keyboard-mouse device and the sign-in dialog.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "KeyboardFocus.h"

#include <algorithm>
#include <cfloat>
#include <functional>

#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QThread>
#include <QtGui/QGuiApplication>
#include <QtGui/QInputMethod>
#include <QtGui/QInputMethodQueryEvent>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>

#include <EntityScriptingInterface.h>
#include <MainWindow.h>
#include <OffscreenUi.h>
#include <RenderableEntityItem.h>
#include <SharedUtil.h>
#include <ViewFrustum.h>
#include <WebEntityItem.h>
#include <input-plugins/KeyboardMouseDevice.h>

#include "Application.h"
#include "ui/LoginDialog.h"

static const float HIGHLIGHT_EXPANSION_FACTOR = 1.05f;   // the highlight's size relative to the entity's

namespace {
    // the GL view's filter for the input method's events (KeyboardFocus::installInputMethodFilter); the view owns it
    class InputMethodFilter : public QObject {
    public:
        InputMethodFilter(KeyboardFocus& focus, QObject* view) : QObject(view), _focus(focus) {}

        bool eventFilter(QObject*, QEvent* event) override {
            if (event->type() == QEvent::InputMethod || event->type() == QEvent::InputMethodQuery) {
                return _focus.deliverInputMethodEvent(event);
            }
            return false;
        }

    private:
        KeyboardFocus& _focus;
    };

    // a focused item that takes text: a text field, or a web page with a field in use
    bool takesText(QQuickItem* item) {
        return item && item->inputMethodQuery(Qt::ImEnabled).toBool();
    }

    // an input method query a field answered: its rectangles (the caret, the selection's anchor, the field's clip)
    // mapped from the field's own coordinates to the view's, where the system draws its accent chooser
    void mapRectangles(QInputMethodQueryEvent* query, const std::function<QRectF(const QRectF&)>& map) {
        for (auto which : { Qt::ImCursorRectangle, Qt::ImAnchorRectangle, Qt::ImInputItemClipRectangle }) {
            if (query->queries() & which) {
                QVariant value = query->value(which);
                if (value.isValid()) {
                    query->setValue(which, map(value.toRectF()));
                }
            }
        }
    }

    // the system's question goes to the field that answers for the view, and what it composed is delivered to it
    void deliverToField(QQuickItem* field, QEvent* event, const std::function<QRectF(const QRectF&)>& map) {
        QCoreApplication::sendEvent(field, event);
        if (event->type() == QEvent::InputMethodQuery) {
            mapRectangles(static_cast<QInputMethodQueryEvent*>(event), map);
        }
    }

    // the system's word half composed (a dead key pressed) ends with the field it was typed in, as the system does
    // between windows: only while the view itself has the system's focus, which is when its fields were answering
    void endComposing() {
        if (QGuiApplication::focusObject() == qApp->getPrimaryWidget()) {
            QGuiApplication::inputMethod()->reset();
        }
    }
}

// Installed on the view once, with the overlay up (Application::initializeUi). The view never says it takes text by
// itself (it has no Qt::WA_InputMethodEnabled, and must not: with it, a key held to walk would open the system's accent
// chooser); only this filter says yes, for a field. A field of the overlay leaving the keyboard ends a half-composed word.
void KeyboardFocus::installInputMethodFilter(QObject* view) {
    auto filter = new InputMethodFilter(*this, view);
    view->installEventFilter(filter);
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    if (QQuickWindow* overlay = offscreenUi ? offscreenUi->getWindow() : nullptr) {
        QObject::connect(overlay, &QQuickWindow::activeFocusItemChanged, filter, &endComposing);
    }
}

// The field with the keyboard answers the system's questions (does it take text, its hints, its caret) and gets what
// was composed: a text field of the overlay first, as the overlay takes the keys first (its filter on the view), else
// the focused entity's page, not while a sign-in page is shown, as for the keys (Application::event). On the main
// thread, where the system sends them.
bool KeyboardFocus::deliverInputMethodEvent(QEvent* event) {
    return deliverTo(typingTarget(), event);
}

bool KeyboardFocus::TypingTarget::operator==(const TypingTarget& other) const {
    return field.data() == other.field.data() && entity == other.entity;
}

KeyboardFocus::TypingTarget KeyboardFocus::typingTarget() const {
    TypingTarget target;
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    if (offscreenUi && !offscreenUi->isPaused()) {
        QQuickWindow* overlay = offscreenUi->getWindow();
        QQuickItem* field = overlay ? overlay->activeFocusItem() : nullptr;
        if (takesText(field)) {
            target.field = field;   // so never a page's as well
            target.window = overlay;
            return target;
        }
    }

    const QUuid focused = _focused.get();
    if (focused == UNKNOWN_ENTITY_ID || LoginDialog::isShown()) {
        return target;
    }
    auto page = qobject_cast<QQuickWindow*>(qApp->getEntities()->getEventHandler(focused));
    QQuickItem* field = page ? page->activeFocusItem() : nullptr;
    if (takesText(field)) {
        target.field = field;
        target.window = page;
        target.entity = focused;
    }
    return target;
}

bool KeyboardFocus::deliverTo(const TypingTarget& target, QEvent* event) {
    QQuickItem* field = target.field.data();
    QQuickWindow* window = target.window.data();
    if (!field || !window) {
        return false;
    }
    const bool isKey = event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease;
    if (target.entity.isNull()) {
        // the overlay's field: only while the overlay still takes anything
        auto offscreenUi = DependencyManager::get<OffscreenUi>();
        if (!offscreenUi || offscreenUi->isPaused() || offscreenUi->getWindow() != window) {
            return false;
        }
        if (isKey) {
            event->setAccepted(false);
            QCoreApplication::sendEvent(window, event);
            return event->isAccepted();
        }
        // on a desktop the overlay's coordinates are the view's (the mouse comes in unmapped, mapToVirtualScreen)
        deliverToField(field, event, [field](const QRectF& rect) { return field->mapRectToScene(rect); });
        return true;
    }

    // a page's field: only while its entity's handler is still that window (none behind a failed-start card, where no
    // input reaches a page; a new one once the surface is made again), and not while a sign-in page is shown
    if (LoginDialog::isShown() || qApp->getEntities()->getEventHandler(target.entity) != window) {
        return false;
    }
    if (isKey) {
        event->setAccepted(false);
        QCoreApplication::sendEvent(window, event);
        if (!event->isAccepted()) {
            return false;
        }
        if (event->type() == QEvent::KeyPress) {
            _lastAcceptedKeyPress = usecTimestampNow();   // typing: the page keeps the keyboard (update())
        }
        return true;
    }
    deliverToField(field, event, [&](const QRectF& rect) { return pageToView(field->mapRectToScene(rect), window); });
    if (event->type() == QEvent::InputMethod) {
        _lastAcceptedKeyPress = usecTimestampNow();   // composing is typing: the page keeps the keyboard (update())
    }
    return true;
}

// A rectangle on the focused entity's page (its window's coordinates) to the GL view's: through the entity's face in
// the world and the camera, the inverse of a click's way in (RayPick::projectOntoXYPlane, ViewState::computePickRay).
// It is where the system draws its accent chooser, under the caret. Empty in a headset, for a page turned to the
// camera (a billboard) or with any corner behind the camera: the system then places the chooser itself. Asked only
// while a page's field is in use.
QRectF KeyboardFocus::pageToView(const QRectF& rect, QQuickWindow* page) const {
    auto entity = std::dynamic_pointer_cast<WebEntityItem>(qApp->getEntities()->getTree()->findEntityByID(_focused.get()));
    const glm::vec2 canvas(qApp->getCanvasSize());   // the view's size, as the mouse measures it
    if (!entity || entity->getBillboardMode() != BillboardMode::NONE || qApp->isHMDMode() || page->width() <= 0 ||
        page->height() <= 0 || canvas.x <= 0 || canvas.y <= 0) {
        return QRectF();
    }
    const glm::vec3 dimensions = entity->getScaledDimensions();
    const glm::vec3 registration = entity->getRegistrationPoint();
    const glm::vec3 position = entity->getWorldPosition();
    const glm::quat rotation = entity->getWorldOrientation();
    const bool mirrored = qApp->getViewState().mirrored();
    ViewFrustum frustum;
    qApp->getViewState().copyViewFrustum(frustum);

    float left = FLT_MAX, top = FLT_MAX, right = -FLT_MAX, bottom = -FLT_MAX;
    for (const QPointF& corner : { rect.topLeft(), rect.topRight(), rect.bottomLeft(), rect.bottomRight() }) {
        // the page point on the entity's face: across from its left, down from its top
        glm::vec3 normalized((float)(corner.x() / page->width()), 1.0f - (float)(corner.y() / page->height()), 0.5f);
        glm::vec3 world = position + rotation * ((normalized - registration) * dimensions);
        bool inView = false;
        glm::vec2 projected = frustum.projectPoint(world, inView);
        if (!inView) {
            return QRectF();
        }
        float x = (projected.x + 1.0f) * 0.5f;
        if (mirrored) {   // the picture is flipped left to right (the selfie view, the mirror camera)
            x = 1.0f - x;
        }
        x *= canvas.x;
        float y = (1.0f - projected.y) * 0.5f * canvas.y;
        left = std::min(left, x);
        right = std::max(right, x);
        top = std::min(top, y);
        bottom = std::max(bottom, y);
    }
    return QRectF(QPointF(left, top), QPointF(right, bottom));
}

void KeyboardFocus::highlight(const glm::vec3& position, const glm::quat& rotation, const glm::vec3& dimensions) {
    if (qApp->getLoginDialogPoppedUp()) {
        return;
    }

    auto entityScriptingInterface = DependencyManager::get<EntityScriptingInterface>();
    if (_highlightID == UNKNOWN_ENTITY_ID || !entityScriptingInterface->isAddedEntity(_highlightID)) {
        EntityItemProperties properties;
        properties.setType(EntityTypes::Box);
        properties.setAlpha(1.0f);
        properties.setColor({ 0xFF, 0xEF, 0x00 });
        properties.setPrimitiveMode(PrimitiveMode::LINES);
        properties.getPulse().setMin(0.5);
        properties.getPulse().setMax(1.0f);
        properties.getPulse().setColorMode(PulseMode::IN_PHASE);
        properties.setIgnorePickIntersection(true);
        _highlightID = entityScriptingInterface->addEntityInternal(properties, entity::HostType::LOCAL);
    }

    // Position focus
    EntityItemProperties properties;
    properties.setPosition(position);
    properties.setRotation(rotation);
    properties.setDimensions(dimensions);
    properties.setVisible(true);
    entityScriptingInterface->editEntity(_highlightID, properties);
}

// Entities.setKeyboardFocusEntity, called by name from a script's thread: the focus changes on the main thread, where
// the entity's renderable and the window are (setFocusedEntity)
void Application::setKeyboardFocusEntity(const QUuid& id) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "setKeyboardFocusEntity", Qt::QueuedConnection, Q_ARG(QUuid, id));
        return;
    }
    _keyboardFocus.setFocusedEntity(id);
}

// For a world's script taking the keyboard from its own entity: judged where the focus lives, so a page the visitor
// clicked in the meantime keeps it
void Application::clearKeyboardFocusEntityIf(const QUuid& expected) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "clearKeyboardFocusEntityIf", Qt::QueuedConnection, Q_ARG(QUuid, expected));
        return;
    }
    if (!expected.isNull() && _keyboardFocus.focusedEntity() == expected) {
        _keyboardFocus.setFocusedEntity(UNKNOWN_ENTITY_ID);
    }
}

void KeyboardFocus::setFocusedEntity(const QUuid& id) {
    if (_focused.get() != id) {
        if (qApp->getLoginDialogPoppedUp() && !qApp->getSignInGate().loginDialogID().isNull()) {
            if (id == qApp->getSignInGate().loginDialogID()) {
                emit qApp->getSignInGate().loginDialogFocusEnabled();
            } else if (!_waitingOnRenderable) {
                // that's the only entity we want in focus;
                return;
            }
        }

        // a word half composed (a dead key pressed) in the page that had the keyboard is dropped there, before the
        // focus moves, so it can't finish in the next page
        endComposing();
        _focused.set(id);

        auto entityScriptingInterface = DependencyManager::get<EntityScriptingInterface>();
        if (id != UNKNOWN_ENTITY_ID) {
            EntityPropertyFlags desiredProperties;
            desiredProperties += PROP_VISIBLE;
            desiredProperties += PROP_LOCALLY_VISIBLE; // TIVOLI new
            desiredProperties += PROP_SHOW_KEYBOARD_FOCUS_HIGHLIGHT;
            auto properties = entityScriptingInterface->getEntityProperties(id);
            if (properties.getVisible()) {
                auto entities = qApp->getEntities();
                auto entityId = _focused.get();
                auto entityItemRenderable = entities->renderableForEntityId(entityId);
                if (!entityItemRenderable) {
                    _waitingOnRenderable = true;
                } else if (entityItemRenderable->wantsKeyboardFocus()) {
                    entities->setProxyWindow(entityId, qApp->getWindow()->windowHandle());
                    auto keyboardMouseDevice = qApp->getKeyboardMouseDevice();
                    if (keyboardMouseDevice->isActive()) {
                        keyboardMouseDevice->pluginFocusOutEvent();
                    }
                    _lastAcceptedKeyPress = usecTimestampNow();

                    if (properties.getShowKeyboardFocusHighlight()) {
                        if (auto entity = entities->getEntity(entityId)) {
                            highlight(entity->getWorldPosition(), entity->getWorldOrientation(),
                                entity->getScaledDimensions() * HIGHLIGHT_EXPANSION_FACTOR);
                            return;
                        }
                    }
                }
            }
        }

        EntityItemProperties properties;
        properties.setVisible(false);
        entityScriptingInterface->editEntity(_highlightID, properties);
    }
}

bool KeyboardFocus::deliverKeyEvent(QEvent* event) {
    if (_focused.get() != UNKNOWN_ENTITY_ID) {
        switch (event->type()) {
            case QEvent::KeyPress:
            case QEvent::KeyRelease:
                {
                    auto eventHandler = qApp->getEntities()->getEventHandler(_focused.get());
                    if (eventHandler) {
                        event->setAccepted(false);
                        QCoreApplication::sendEvent(eventHandler, event);
                        if (event->isAccepted()) {
                            _lastAcceptedKeyPress = usecTimestampNow();
                            return true;
                        }
                    }
                    break;
                }
            default:
                break;
        }
    }

    return false;
}

void KeyboardFocus::update() {
    { // Update keyboard focus highlight
        if (!_focused.get().isInvalidID()) {
            const quint64 LOSE_FOCUS_AFTER_ELAPSED_TIME = 30 * USECS_PER_SECOND; // if idle for 30 seconds, drop focus
            quint64 elapsedSinceAcceptedKeyPress = usecTimestampNow() - _lastAcceptedKeyPress;
            if (elapsedSinceAcceptedKeyPress > LOSE_FOCUS_AFTER_ELAPSED_TIME) {
                setFocusedEntity(UNKNOWN_ENTITY_ID);
            } else {
                if (auto entity = qApp->getEntities()->getTree()->findEntityByID(_focused.get())) {
                    EntityItemProperties properties;
                    properties.setPosition(entity->getWorldPosition());
                    properties.setRotation(entity->getWorldOrientation());
                    properties.setDimensions(entity->getScaledDimensions() * HIGHLIGHT_EXPANSION_FACTOR);
                    DependencyManager::get<EntityScriptingInterface>()->editEntity(_highlightID, properties);
                }
            }
        }
    }

    {
        if (_waitingOnRenderable && qApp->getEntities()->renderableForEntityId(_focused.get())) {
            QUuid entityId = _focused.get();
            setFocusedEntity(UNKNOWN_ENTITY_ID);
            _waitingOnRenderable = false;
            setFocusedEntity(entityId);
        }
    }
}

void KeyboardFocus::deleteHighlight() {
    if (_highlightID != UNKNOWN_ENTITY_ID) {
        DependencyManager::get<EntityScriptingInterface>()->deleteEntity(_highlightID);
        _highlightID = UNKNOWN_ENTITY_ID;
    }
}
