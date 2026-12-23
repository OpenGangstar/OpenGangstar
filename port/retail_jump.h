#pragma once

#include "retail_physics.h"

#include <array>
#include <cstddef>
#include <cstdint>

struct RetailJumpState {
    std::array<std::array<float, 3>, 4> quadCm{};
    std::array<float, 3> centreCm{};
    bool enabled = false;
    std::uint8_t opaqueJumpFlag = 0;
};

// Snapshot reconstruction of PhysicAttributes' jump surface. The live owner must
// outlive this object; currentJumpState has one authoritative home in that owner.
// setCurrentShape requires a real four-vertex Box2D polygon whose body user data
// is a live RetailPhysicsBodyData. Geometry/heights/flag are copied immediately;
// neither the shape, its body nor its metadata is retained after that call.
class RetailJumpController {
  public:
    // Represents original PhysicAttributes construction and initializes the
    // owner's currentJumpState to zero. Construct once with the actor lifetime;
    // attaching an existing instance to terrain does not reset that live state.
    explicit RetailJumpController(RetailPhysicsOwnerState&);
    RetailJumpController(const RetailJumpController&) = delete;
    RetailJumpController& operator=(const RetailJumpController&) = delete;
    void setCurrentShape(b2Shape&);
    // Like original GetJumpHeight, this direct query is not gated by enabled.
    // The original constructor's zero quad can therefore yield NaN and increment.
    // slot is retained for source correspondence; the original does not use it.
    float height(const std::array<float, 3>& pointCm, std::size_t slot = 0);
    // OG-196: original PhysicAttributes::IsPositionOnJump0x31a67d. Disabled (byte112 zero) returns
    // false; otherwise ((dx*dx+dy*dy)+dz*dz) relative to the stored centre (+100..+108) must be
    // strictly below 90000, the squared 300cm radius (fcmplt: NaN is false). No quad, counter or
    // enabled state is read or written. The state overload is the same body over a snapshot.
    bool isPositionOnJump(const std::array<float, 3>& pointCm) const;
    static bool isPositionOnJump(const RetailJumpState&, const std::array<float, 3>& pointCm);
    // PhysicAttributes::GetHeight 0x31ff49's jump part after a successful ordinary query (0x31ffd8..0x32000c):
    // disabled: `ordinary`. Otherwise slot 0 zeroes the live counter, GetJumpHeight runs, and its height
    // wins when it is above `ordinary` and not noHeight. RetailHeightController::height calls it; OG-644:
    // so does an owner whose ordinary height comes from another query (CityCharacterBody).
    float selectSuccessfulTerrainHeight(const std::array<float, 3>& pointCm, float ordinary, std::size_t slot);
    const RetailJumpState& state() const { return snapshot; }
    const RetailPhysicsOwnerState& ownerState() const { return owner; }

  private:
    RetailPhysicsOwnerState& owner;
    RetailJumpState snapshot;
};
