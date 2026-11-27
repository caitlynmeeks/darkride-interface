//
//  PointerEventForPage.h
//  libraries/pointers/src
//
//  The pointer event a Web entity's page is given. A move keeps its held buttons when it comes from the real mouse or
//  from a pointer the app or the visitor's own scripts made; from any other pointer it arrives as a plain move, with
//  no button held, and everything else in it is kept. Presses, releases and moves with nothing held pass as they are.
//  Thread-safe (PointerManager's read lock, a look-up only).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_PointerEventForPage_h
#define hifi_PointerEventForPage_h

#include <PointerEvent.h>

PointerEvent pointerEventForPage(const PointerEvent& event);

/// The same event with no button held: its type, pointer, positions, normal, direction, modifiers and focus flags kept.
PointerEvent withNoButtonHeld(const PointerEvent& event);

#endif // hifi_PointerEventForPage_h
