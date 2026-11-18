//
//  OutOfBoundsRespawn.h
//  interface/src/avatar
//
//  An out-of-bounds respawn: someone who walks or drives off the open edge of a world, and falls with nothing solid
//  below, comes back to the world's arrival point after a few seconds, with one plain notice, instead of falling for
//  ever. A downward ray decides (nothing solid below), not a fixed height, so a pit, a cave or a long drop onto a floor
//  never counts. Never while seated, flying or with the avatar's collisions off. A timer twice a second, outside the
//  frame loop: it reads a few values, and casts one ray only once someone has been falling for a while far below where
//  they last stood.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_OutOfBoundsRespawn_h
#define hifi_OutOfBoundsRespawn_h

#include <limits>

#include <QtCore/QObject>
#include <QtCore/QTimer>

#include <glm/glm.hpp>

#include <DependencyManager.h>

class OutOfBoundsRespawn : public QObject, public Dependency {
    Q_OBJECT
    SINGLETON_DEPENDENCY

public:
    OutOfBoundsRespawn();

private slots:
    void check();
    void restartFall();  // a teleport, a world change or an arrival: the fall's count starts again

private:
    bool solidBelow(const glm::vec3& position) const;

    QTimer _timer;
    bool _watchingAvatar { false };
    bool _arrived { false };          // the world has finished arriving (physics on)
    float _lastHeight { 0.0f };       // the avatar's height at the last check
    float _stoodHeight { 0.0f };      // where it last stood on something
    int _fallingChecks { 0 };         // checks in a row it was falling, each lower than the one before
    // got far below where it last stood while falling or seated (a vehicle carried it), not by flying down: a hover
    // there counts as lost too (the engine hovers an unsupported avatar by default; physics, 11-18)
    bool _droppedDeep { false };
    int _hoverChecks { 0 };           // checks in a row it hovered that deep
    // a long fall over something solid: the ray looks again only once the avatar is this low (performance, 11-17)
    float _nextLookHeight { std::numeric_limits<float>::max() };
    bool _respawnedSinceStanding { false };  // once, until the person stands on something again
};

#endif  // hifi_OutOfBoundsRespawn_h
