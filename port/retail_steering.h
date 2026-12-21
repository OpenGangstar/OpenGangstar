#pragma once

#include "retail_physics.h"

struct RetailSteeringPoint {
    float x, y, z;
};

// Borrowed live owner identity and position. XY is centimetres, as is the
// owner's existing positionZCm. physicsIndex is the actual PhysicAttributes
// pool index; owner.levelCategory is live s_type, not shape categoryBits.
struct RetailSteeringActor {
    RetailPhysicsOwnerState& owner;
    b2Vec2 positionXYCm;
    std::int32_t physicsIndex;
};

// Native counterparts of retail LevelObject::canGoToPoint at 0x00318be5 and
// 0x00317fb5. The overloads intentionally retain different query/filter rules.
// A clear three-output query always writes hitCm but leaves adjustedCm alone.
// Original missing metadata and insufficient/unmatched polygon geometry are
// invalid native host bindings and throw; callers must not substitute a slide.
bool retailCanGoToPoint(b2World& world, const RetailSteeringActor& actor,
                       const RetailSteeringPoint& destinationCm);
bool retailCanGoToPoint(b2World& world, const RetailSteeringActor& actor,
                       const RetailSteeringPoint& destinationCm,
                       RetailSteeringPoint& hitCm, RetailSteeringPoint& adjustedCm);

// OG-612: Character::CheckDestination 0x002f2135 (Character +0x5c destination,
// +0x68 adjustedDestination, +0x74 reachable byte; PlayerTest's Character is at
// +4, so +0x60 / +0x6c / +0x78 there). Both canGoToPoint outputs start at zero
// (0x2f2136..0x2f2146); the call is the three-output 0x00317fb5 above. Clear:
// +0x74 = 1 and adjusted = destination; else +0x74 = 0 and adjusted = the
// query's adjusted output (its zero when no shape was selected).
struct RetailSteeringDestination {
    bool reachable;
    RetailSteeringPoint adjustedCm;
};
RetailSteeringDestination retailCheckDestination(b2World& world, const RetailSteeringActor& actor,
                                                 const RetailSteeringPoint& destinationCm);
