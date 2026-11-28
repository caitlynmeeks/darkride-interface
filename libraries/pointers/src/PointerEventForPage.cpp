//
//  PointerEventForPage.cpp
//  libraries/pointers/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "PointerEventForPage.h"

#include <DependencyManager.h>

#include "PointerManager.h"

PointerEvent withNoButtonHeld(const PointerEvent& event) {
    PointerEvent plain(event.getType(), event.getID(), event.getPos2D(), event.getPos3D(), event.getNormal(),
                       event.getDirection(), PointerEvent::NoButtons, PointerEvent::NoButtons,
                       event.getKeyboardModifiers());
    plain.setShouldFocus(event.shouldFocus());
    plain.setMoveOnHoverLeave(event.sendMoveOnHoverLeave());
    return plain;
}

PointerEvent pointerEventForPage(const PointerEvent& event) {
    if (event.getType() != PointerEvent::Move ||
        (event.getButtons() == PointerEvent::NoButtons && event.getButton() == PointerEvent::NoButtons)) {
        return event;
    }
    auto pointers = DependencyManager::get<PointerManager>();
    if (!pointers || !pointers->isWorldPointer(event.getID())) {
        return event;
    }
    return withNoButtonHeld(event);
}
