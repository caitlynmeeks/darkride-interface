//
//  VrScreenLayout.h
//  interface/src/ui
//
//  Where the VR screen's pieces go: an arc of flat panels around the head, each facing it, and a grab bar under the
//  middle one. Arithmetic only, in the headset's play space (metres, the sensor frame), so it can be tested without one.
//  Also the stick scroll's rule for a change of seat (RiderSeat), plain values, tested the same way.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

#include <cmath>

#include <QtCore/QUuid>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace vrscreen {

const float DISTANCE = 1.2f;                     // from the head, a little over arm's length
const float GAP_DEGREES = 1.5f;                  // between panels
// Where the screen first comes up (Caity, 11-25: "a menu at a restaurant: you can still see your friends at the table"):
// low and tilted toward you like a menu held at the lap, the tops near the eye line, a little nearer than DISTANCE. The
// pitch is set at each show (faceHead); the distance only at the first, then it's where you put it (mary, 11-25).
const float DEFAULT_PITCH_DEGREES = -22.0f;
const float DEFAULT_DISTANCE = 1.15f;
const float PARKED_PITCH_DEGREES = 35.0f;        // let go above this, the screen is parked overhead
const float MIN_PITCH_DEGREES = -60.0f;          // low like a dashboard
const float MAX_PITCH_DEGREES = 75.0f;
const glm::vec2 BAR_SIZE { 0.24f, 0.035f };
// The bar's capsule (ScreenGrabBar.qml) is this much of the bar's height, centred on it; mary's 2 cm (11-02) is between
// the middle panel's bottom edge and the capsule's top, so the bar's own top (the laser's target) is a little nearer
const float CAPSULE_HEIGHT = 0.47f;
const float CAPSULE_GAP = 0.02f;
const float BAR_GAP = CAPSULE_GAP - BAR_SIZE.y * (1.0f - CAPSULE_HEIGHT) * 0.5f;

// How far the screen is: pushed away or pulled in with the hand on a drag (Caity, 11-02: 0.7x-1.5x of DISTANCE). The
// panels keep their size in metres and their pixels at any distance, so nearer looks bigger (and a little softer)
const float MIN_DISTANCE = 0.7f * DISTANCE;
const float MAX_DISTANCE = 1.5f * DISTANCE;
// the screen moves this much farther for each metre the hand moves away from the head: a whole arm's reach (about 0.3 m
// from pulled in to stretched out) covers the range
const float DEPTH_GAIN = 3.0f;

// the side panels' hinge: rounds of turning to face the head (arrange)
const int HINGE_ROUNDS = 6;

// A layout pixel's size by angle sets the type's size. The tablet's is 0.058 degrees (0.525 mm a pixel at about 0.515 m).
const float DEFAULT_DEGREES_PER_PIXEL = 0.058f;

// A panel's surface has more pixels than its layout, up to what the headset can show: its pixels per degree (Quest 3: 25,
// rendering's number; Part 2 asks the runtime). Panels scales the page by surface width / layout width.
const float DEFAULT_PIXELS_PER_DEGREE = 25.0f;

inline float textureScale(float degreesPerPixel, float pixelsPerDegree = DEFAULT_PIXELS_PER_DEGREE) {
    return std::fmax(1.0f, degreesPerPixel * pixelsPerDegree);
}

struct Pose {
    glm::vec3 position { 0.0f };
    glm::quat rotation { 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec2 size { 0.0f };   // metres
};

struct SlotPixels {
    glm::vec2 left { 0.0f };
    glm::vec2 middle { 0.0f };
    glm::vec2 right { 0.0f };   // zero while it's folded away (the radio off)
};

struct Arrangement {
    Pose left, middle, right, bar;
};

// a flat panel of this many degrees across, facing the head at this distance
inline float metresForDegrees(float degrees, float distance = DISTANCE) {
    return 2.0f * distance * std::tan(glm::radians(degrees) * 0.5f);
}

// the angle a flat width takes facing the head at this distance
inline float degreesForMetres(float metres, float distance) {
    return glm::degrees(2.0f * std::atan(metres * 0.5f / distance));
}

// The arc around a head at the origin, looking along -Z and level, at a distance from MIN_DISTANCE to MAX_DISTANCE. A
// panel's size in metres comes from its pixels at DISTANCE, whatever the distance (the same surface, nearer looks
// bigger), and the arc closes up around it, so the panels and their gaps stay side by side. The middle panel stays
// straight ahead whether or not the right one is folded, so nothing moves when the radio turns on or off. The tops line
// up. Each side panel hangs on the middle one's edge like a cupboard door, turned until it faces the head from its own
// middle (Caity in the headset, 11-25: standing on the arc by its own middle, a narrower panel's inner edge came nearer
// than the middle's edge, "pulled forward", worst on the narrow radio).
inline Arrangement arrange(const SlotPixels& pixels, float degreesPerPixel, float distance = DISTANCE) {
    const glm::vec3 UP { 0.0f, 1.0f, 0.0f };
    distance = glm::clamp(distance, MIN_DISTANCE, MAX_DISTANCE);
    auto size = [&](const glm::vec2& px) {
        return glm::vec2(metresForDegrees(px.x * degreesPerPixel), metresForDegrees(px.y * degreesPerPixel));
    };
    auto panel = [&](const glm::vec2& px, float yawDegrees, float top) {
        Pose pose;
        pose.size = size(px);
        pose.rotation = glm::angleAxis(glm::radians(yawDegrees), UP);
        pose.position = pose.rotation * glm::vec3(0.0f, top - pose.size.y * 0.5f, -distance);
        return pose;
    };
    const float gapDegrees = degreesForMetres(metresForDegrees(GAP_DEGREES), distance);
    const float middleDegrees = degreesForMetres(size(pixels.middle).x, distance);
    const float top = size(pixels.middle).y * 0.5f;

    // side: +1 the left panel, -1 the right. The hinge is the middle panel's edge; the door's inner edge stays the gap
    // from it. Its yaw is where its own middle lies seen from the head, which moves a little as the door turns: a few
    // rounds settle it (each round shrinks the error by about the door's half width over the distance, under a third)
    const float gapMetres = metresForDegrees(GAP_DEGREES);
    const float middleHalfWidth = size(pixels.middle).x * 0.5f;
    auto hinged = [&](const glm::vec2& px, float side, float yawDegrees) {
        Pose pose;
        pose.size = size(px);
        const glm::vec3 hinge(-side * middleHalfWidth, top - pose.size.y * 0.5f, -distance);
        const glm::vec3 fromHinge(-side * (gapMetres + pose.size.x * 0.5f), 0.0f, 0.0f);
        for (int round = 0; round < HINGE_ROUNDS; ++round) {
            const glm::vec3 position = hinge + glm::angleAxis(glm::radians(yawDegrees), UP) * fromHinge;
            yawDegrees = glm::degrees(std::atan2(-position.x, -position.z));
        }
        pose.rotation = glm::angleAxis(glm::radians(yawDegrees), UP);
        pose.position = hinge + pose.rotation * fromHinge;
        return pose;
    };

    Arrangement arrangement;
    arrangement.middle = panel(pixels.middle, 0.0f, top);
    const float leftDegrees = degreesForMetres(size(pixels.left).x, distance);
    arrangement.left = hinged(pixels.left, 1.0f, (middleDegrees + leftDegrees) * 0.5f + gapDegrees);
    const float rightDegrees = degreesForMetres(size(pixels.right).x, distance);
    arrangement.right = hinged(pixels.right, -1.0f, -((middleDegrees + rightDegrees) * 0.5f + gapDegrees));
    arrangement.bar.size = BAR_SIZE;
    arrangement.bar.position = arrangement.middle.position -
        glm::vec3(0.0f, arrangement.middle.size.y * 0.5f + BAR_GAP + BAR_SIZE.y * 0.5f, 0.0f);
    return arrangement;
}

// A piece of the arc, turned with the whole screen around the head: positive yaw is to the left, positive pitch is up.
// Turning around the head keeps every panel facing it, so a parked screen tilts down at you with no extra work.
inline Pose placed(const Pose& piece, const glm::vec3& head, float yawDegrees, float pitchDegrees) {
    const glm::quat turn = glm::angleAxis(glm::radians(yawDegrees), glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::angleAxis(glm::radians(pitchDegrees), glm::vec3(1.0f, 0.0f, 0.0f));
    Pose pose;
    pose.position = head + turn * piece.position;
    pose.rotation = turn * piece.rotation;
    pose.size = piece.size;
    return pose;
}

// a direction's yaw (positive to the left of -Z) and pitch (positive up), degrees
inline float yawOf(const glm::vec3& direction) {
    return glm::degrees(std::atan2(-direction.x, -direction.z));
}
inline float pitchOf(const glm::vec3& direction) {
    return glm::degrees(std::asin(glm::clamp(glm::normalize(direction).y, -1.0f, 1.0f)));
}

// the way the screen's middle faces out from the head, turned as placed() turns it
inline glm::vec3 directionOf(float yawDegrees, float pitchDegrees) {
    return glm::angleAxis(glm::radians(yawDegrees), glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::angleAxis(glm::radians(pitchDegrees), glm::vec3(1.0f, 0.0f, 0.0f)) * glm::vec3(0.0f, 0.0f, -1.0f);
}

// The distance on a drag: the hand's push, how much farther from the head it is than at the start (metres, negative
// for a pull), moves the screen DEPTH_GAIN times as far, within its bounds
inline float pushedDistance(float startDistance, float push) {
    return glm::clamp(startDistance + DEPTH_GAIN * push, MIN_DISTANCE, MAX_DISTANCE);
}

// Where a ray (a hand's laser) meets a flat piece: how far along the ray (in the ray direction's lengths), and the spot,
// -0.5 to 0.5 across (left to right, seen from its front) and up (bottom to top), past that in the margin
struct RayHit {
    float along { 0.0f };
    glm::vec2 spot { 0.0f };
    bool inside { false };   // on the piece itself, not only in its margin
};

// the ray on a flat piece, with a margin all round (metres): where the laser meets it, or past it
inline bool rayHit(const Pose& piece, const glm::vec3& origin, const glm::vec3& direction, float margin, RayHit& hit) {
    const glm::vec3 normal = piece.rotation * glm::vec3(0.0f, 0.0f, 1.0f);
    const float facing = glm::dot(direction, normal);
    if (std::fabs(facing) < 1.0e-4f || piece.size.x <= 0.0f || piece.size.y <= 0.0f) {
        return false;
    }
    const float along = glm::dot(piece.position - origin, normal) / facing;
    if (along <= 0.0f) {
        return false;
    }
    const glm::vec3 local = glm::inverse(piece.rotation) * (origin + direction * along - piece.position);
    const glm::vec2 half = piece.size * 0.5f;
    if (std::fabs(local.x) > half.x + margin || std::fabs(local.y) > half.y + margin) {
        return false;
    }
    hit.along = along;
    hit.spot = glm::vec2(local.x / piece.size.x, local.y / piece.size.y);
    hit.inside = std::fabs(local.x) <= half.x && std::fabs(local.y) <= half.y;
    return true;
}

inline bool rayHits(const Pose& piece, const glm::vec3& origin, const glm::vec3& direction, float margin = 0.0f) {
    RayHit hit;
    return rayHit(piece, origin, direction, margin, hit);
}

// The piece a laser points at, of count pieces (one not there is skipped): a piece it meets on itself before one it
// meets only in the margin (a laser on the bar's top is on the bar, not in the middle panel's margin above it, as the
// laser's own pick sees it), then the nearest along the ray (a piece in front of another). -1 when it meets none
inline int pointedAmong(const Pose* pieces, const bool* there, int count, const glm::vec3& origin, const glm::vec3& direction,
                        float margin, RayHit& pointed) {
    int found = -1;
    for (int piece = 0; piece < count; ++piece) {
        RayHit hit;
        if (!there[piece] || !rayHit(pieces[piece], origin, direction, margin, hit)) {
            continue;
        }
        const bool better = found < 0 || (hit.inside && !pointed.inside) ||
            (hit.inside == pointed.inside && hit.along < pointed.along);
        if (better) {
            found = piece;
            pointed = hit;
        }
    }
    return found;
}

// the shortest way between two yaws, degrees
inline float yawDifference(float to, float from) {
    float difference = std::fmod(to - from, 360.0f);
    if (difference > 180.0f) {
        difference -= 360.0f;
    } else if (difference < -180.0f) {
        difference += 360.0f;
    }
    return difference;
}

inline bool isParked(float pitchDegrees) {
    return pitchDegrees >= PARKED_PITCH_DEGREES;
}

// A held screen is sent again only once it is this far from where it was last sent (degrees around the head, metres in
// or out), so a hand held still costs no entity edits, and a moving one never shows a step: 0.02 degrees is half a
// pixel at a headset's 25 a degree, and 0.5 mm nearer changes a panel's size by under a quarter of a pixel
const float RESEND_DEGREES = 0.02f;
const float RESEND_METRES = 0.0005f;

// A press on the screen's pages that moves this far, in the page's pixels, is a drag and no longer a press: one number for
// Qt's own drag distance while the screen is up (it's 10; a trigger's pull tips the laser further) and for a scroll by a
// drag (V6, V7)
const int SCREEN_DRAG_DISTANCE = 40;

// A press's move (page pixels, from where it began) that becomes a scroll: past the drag distance up or down, and mostly
// up or down, so a slider's sideways drag that wobbles is never one
inline bool isScrollDrag(float dx, float dy, float dragDistance = (float)SCREEN_DRAG_DISTANCE) {
    return std::fabs(dy) > dragDistance && std::fabs(dy) >= 2.0f * std::fabs(dx);
}

// The stick scroll's speed (V8): the page's pixels a second for a stick from -1 (pushed up) to 1. A little play in the
// middle (the route reads the stick raw: standard.json's dead zones are on its own routes), then faster the further it
// goes. Positive shows what's above, as a wheel turned away from you does
const float STICK_DEAD_ZONE = 0.2f;
const float STICK_PIXELS_PER_SECOND = 1400.0f;

inline float stickScrollSpeed(float stick) {
    const float tilt = std::fmin(std::fabs(stick), 1.0f);
    if (tilt <= STICK_DEAD_ZONE) {
        return 0.0f;
    }
    const float speed = std::pow((tilt - STICK_DEAD_ZONE) / (1.0f - STICK_DEAD_ZONE), 1.5f) * STICK_PIXELS_PER_SECOND;
    return stick < 0.0f ? speed : -speed;
}

// Where the avatar sits or stands, as far as the stick scroll cares: the scroll keeps the one it came on with and turns
// itself off at any difference (physics' rule: "any change of seat turns it off"). The parent's id, not only whether
// there is one, so stepping from one parented frame straight into another (car to car, a deck into a car aboard it)
// is a change too (#368)
struct RiderSeat {
    bool seated { false };      // MyAvatar.beginSit (a chair's script)
    bool walkingOff { false };  // the avatar's own walking turned off (driving)
    QUuid parent;               // the car, deck or seat the avatar is parented to; null on foot
    bool operator==(const RiderSeat& other) const {
        return seated == other.seated && walkingOff == other.walkingOff && parent == other.parent;
    }
    bool operator!=(const RiderSeat& other) const { return !(*this == other); }
};

inline bool movedSinceSent(float yaw, float pitch, float distance, float sentYaw, float sentPitch, float sentDistance) {
    return std::fabs(yawDifference(yaw, sentYaw)) >= RESEND_DEGREES || std::fabs(pitch - sentPitch) >= RESEND_DEGREES ||
        std::fabs(distance - sentDistance) >= RESEND_METRES;
}

// Web entity sizes: the surface's pixels are a Web entity's metres x METRES_TO_INCHES x its whole-number dpi. The dpi is
// rounded from the wanted width, then the metres are set back from it, so the surface has exactly the pixels asked for.
const float METRES_TO_INCHES = 39.3701f;

inline float dpiForWidth(float pixels, float metres) {
    return std::fmax(1.0f, std::round(pixels / (metres * METRES_TO_INCHES)));
}
inline glm::vec2 metresForPixels(const glm::vec2& pixels, float dpi) {
    return pixels / (dpi * METRES_TO_INCHES);
}

}   // namespace vrscreen
