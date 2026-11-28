//
//  KeyboardFocus.h
//  interface/src
//
//  Which entity has the keyboard, and the highlight drawn around it. setFocusedEntity() records the entity, gives
//  its renderable the window, takes the keyboard-mouse device's focus and starts the idle clock (while the sign-in
//  dialog is up, only that dialog may take the focus; an entity without a renderable yet is waited for);
//  deliverKeyEvent() sends a key event to the focused entity's handler and restarts the clock when it is accepted;
//  update(), once a frame, drops the focus after thirty idle seconds, moves the highlight with the entity, and
//  retries a focus that waited for its renderable; highlight() makes the highlight on demand, a local line-box
//  entity, and moves it; deleteHighlight() removes it at shutdown. Application owns one, reached by
//  getKeyboardFocus(); these were Application's getKeyboardFocusEntity, setKeyboardFocusEntity,
//  setKeyboardFocusHighlight and handleKeyEventForFocusedEntity, the frame loop's follow, the shutdown's deletion
//  and the globals of KeyboardFocusHighlight.h (ARCHITECTURE.md §5.4 step 4, the third owner class).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#pragma once
#ifndef hifi_KeyboardFocus_h
#define hifi_KeyboardFocus_h

#include <QtCore/QPointer>
#include <QtCore/QUuid>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <EntityItemID.h>
#include <ThreadSafeValueCache.h>

class QEvent;
class QObject;
class QQuickItem;
class QQuickWindow;
class QRectF;

class KeyboardFocus {
public:
    QUuid focusedEntity() const { return _focused.get(); }   // thread-safe
    void setFocusedEntity(const QUuid& id);
    void highlight(const glm::vec3& position, const glm::quat& rotation, const glm::vec3& dimensions);
    bool deliverKeyEvent(QEvent* event);   // to the focused entity's handler; true when it accepted the event
    void update();                          // once a frame
    void deleteHighlight();                 // at shutdown

    // The input method's events to the GL view (macOS's dead keys and press-and-hold accents, other systems'
    // composing): to the overlay's text field with the keyboard, else to the focused entity's page while one of its
    // text fields is in use, else left to the view, which takes no text. installInputMethodFilter() puts the filter
    // on the view once the overlay is up.
    void installInputMethodFilter(QObject* view);
    bool deliverInputMethodEvent(QEvent* event);   // true when a field answered it or took it

    // Where typed text goes now, decided in one place for the input method's events above and for the VR screen's
    // keyboard panel (its line and what it types): a text field of the overlay first, as the overlay takes the keys
    // first, else a text field in use on the focused entity's page, not while a sign-in page is shown; no field when
    // nothing takes text. Narrower than deliverKeyEvent's way on purpose: that one gives keys to the focused page
    // whether or not a field takes text (a page's own shortcuts), and stays as it is. Main thread only.
    struct TypingTarget {
        QPointer<QQuickItem> field;      // null: nothing takes text
        QPointer<QQuickWindow> window;   // the window the field is in: the overlay's, or the page's
        QUuid entity;                    // the page's entity; null for a field of the overlay
        bool operator==(const TypingTarget& other) const;   // the same field of the same entity's page
        bool operator!=(const TypingTarget& other) const { return !(*this == other); }
    };
    TypingTarget typingTarget() const;
    // An input method event to the target's field, or a key press or release to its window; true when it was taken
    // (a key the field didn't take, or a target that has gone, is dropped: it goes nowhere else). The target is checked
    // again first: the overlay not paused since, and for a page, its entity's handler still that window (none while
    // its failed-start card is shown, a new one once its surface is made again). Typing taken by a page keeps its
    // focus, as keys do. Main thread only.
    bool deliverTo(const TypingTarget& target, QEvent* event);

private:
    QRectF pageToView(const QRectF& rect, QQuickWindow* page) const;   // a page rectangle to the view's, or empty

    ThreadSafeValueCache<EntityItemID> _focused;
    quint64 _lastAcceptedKeyPress{ 0 };
    bool _waitingOnRenderable{ false };
    QUuid _highlightID;   // the highlight entity; UNKNOWN_ENTITY_ID when there is none
};

#endif // hifi_KeyboardFocus_h
