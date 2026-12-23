#pragma once

// OG-208 (HOST_INVENTORY.md cluster K20): the production NPC / Character / combat seat views of a
// Vehicle (Character +188 in the original holds the Vehicle* itself).
//
//   RetailWorldNpcVehicle    ONE view per RetailVehicle implementing RetailNpcVehicle (12), its base
//                            RetailCharacterVehicle (8) and RetailCombatSeatVehicle (11) over the
//                            genuine RetailVehicle / RetailLevelObject state.
//   RetailWorldNpcVehicles   the owner of those views (RetailObjectViews, OG-245 identity rules) and
//                            the K20 dependency of the other clusters: RetailWorldAiSeats (K21),
//                            RetailSpawnSeatVehicles (K09 / K21 / K22 / K27), and the seat lookups
//                            the K19 RetailNpcCombatBindingHost needs (combatSeat, vehicleOf).
//
// Ported here (no native owner before OG-208):
//   Vehicle::getCollisionRect(vector3d*, float) 0x30ae3d     retailVehicleCollisionRect
//   Vehicle::getNearestDoorDummy(vector3d) 0x30b22d          retailVehicleNearestDoorIsLeft
//
// Native owners: RetailVehicle (OG-108 / OG-109 / OG-142 / OG-157 / OG-161 / OG-197),
// RetailLevelObject (isEnabled 0x31683d, GetPosition 0x31684d, GetRight 0x317855, GetFront 0x31782d,
// the +28 name), Vehicle::setDriver 0x308e49 (retailVehicleSetDriver, OG-209), the pooled door
// dummies +316 / +320 (Vehicle::grabSceneNode 0x310499 words 3 / 4) and their cached absolute
// position (ISceneNode vt+0xb8 getAbsolutePosition).
// OG-252 closed the former explicit throws over their RetailVehicle / RetailLevelObject owners:
//   Vehicle::isLowVehicle 0x308ef1 / getSeatedAnimation 0x308f1d   RetailVehicle::isLowVehicle /
//       getSeatedAnimation over the Load enterAnim word (+284, Structs::Car +108)
//   Vehicle::mobilize 0x30a3e5   RetailVehicle::mobilize
//   LevelObject +4 |= 0x80 (Character::switchMoveAnimation 0x2f69c2..0x2f69c8)   RetailLevelObject::storeFlags4
//   NPC::UpdateCarPosIfUnderWheel 0x2fe785's Vehicle +656 + 4 * wheel store   RetailVehicle::setWheelGroundHeight
// Remaining RetailWorldNpcVehicleError rejections are the original NULL / range boundaries.

#include "retail_character.h"
#include "retail_npc.h"
#include "retail_object_views.h"
#include "world_host_ai.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

class RetailVehicle;
class b2Body;

class RetailWorldNpcVehicleError : public std::logic_error {
  public:
    using std::logic_error::logic_error;
};

// ---------------------------------------------------------------- ported Vehicle callees
// Vehicle::getCollisionRect 0x30ae3d after its LevelObject::isEnabled 0x31683d gate (a disabled
// Vehicle leaves the caller's corners untouched). The body (+632) shape list is walked to its end;
// the LAST shape's first four b2PolygonShape vertices, through the body transform, times 100, are
// the corners (z 0). Then GetRight / GetFront (passed in, evaluated by the caller after the walk):
//   c0 += front * margin * 3, += right * margin      c1 += front * margin * 3, -= right * margin
//   c2 -= front * margin * 3, -= right * margin      c3 -= front * margin * 3, += right * margin
// A body without shapes leaves the original's stack array unwritten (undefined): rejected. A last
// shape that is not a 4+ vertex polygon has no vertices +0x58..+0x74 to read: rejected. The shapes
// before the last one may be of any kind (OG-681: a car's caps and sensor).
std::array<RetailActorHeadingPoint, 4> retailVehicleCollisionCorners(b2Body &body);
void retailVehicleCollisionMargin(std::array<RetailActorHeadingPoint, 4> &corners, const RetailActorHeadingPoint &right,
                                  const RetailActorHeadingPoint &front, float margin);

// Vehicle::getNearestDoorDummy 0x30b22d: the argument's Z is set to 0, then (left absolute position
// first, then right) dL = (dx * dx + dy * dy) + z * z, dR = z * z + (dx * dx + dy * dy); the left
// door when dL < dR, otherwise the right one (a tie answers right).
bool retailVehicleNearestDoorIsLeft(const RetailActorHeadingPoint &left, const RetailActorHeadingPoint &right,
                                    const RetailActorHeadingPoint &point);

// OG-280 (OG-207 review): the one Character read the K19 RetailNpcCombatHost (objectVehicle /
// objectMovementFlags) and the K21 RetailAiDetectHost (NPC::_detect) share, over the K20 seat owner:
//   vt+0xbc getVehicle (Character::getVehicle 0x2f1459 / PlayerTest::getVehicle 0x301231): Character +188 as
//       the Vehicle LevelObject behind the seat (RetailSpawnSeatVehicles::vehicle); a NULL seat answers NULL
//   Character +236 movementFlags
// OG-280b: retailSeatVehicleObject is the one NULL-seat mapping (a Character +188 / PlayerTest +372 seat as its
// Vehicle LevelObject); RetailWorldAi::vehicleObject (K21) and retailCharacterVehicleObject (K19) both use it.
RetailLevelObject *retailSeatVehicleObject(RetailCharacterVehicle *seat, RetailSpawnSeatVehicles &);
RetailLevelObject *retailCharacterVehicleObject(RetailCharacter &, RetailSpawnSeatVehicles &);
std::uint32_t retailCharacterMovementFlags(RetailCharacter &);

// ---------------------------------------------------------------- the seat view
class RetailWorldNpcVehicle final : public RetailNpcVehicle, public RetailCombatSeatVehicle {
  public:
    // `identity` is the Vehicle's shared-ownership identity (its GameObjectManager owner): every
    // operation of a view whose Vehicle died rejects (the original reads freed memory).
    RetailWorldNpcVehicle(RetailVehicle &, std::weak_ptr<RetailLevelObject> identity);

    // RetailCharacterVehicle.
    void setDriver(RetailCharacter *) override;                      // Vehicle::setDriver 0x308e49
    bool isLowVehicle() override;                                     // Vehicle::isLowVehicle 0x308ef1
    std::int32_t seatedAnimation() override;                         // getSeatedAnimation 0x308f1d
    Point getPosition() override;                                     // vt+0x30 LevelObject::GetPosition 0x31684d
    Point getRight() override;                                        // vt+0x38 LevelObject::GetRight 0x317855
    Point getFront() override;                                        // vt+0x3c LevelObject::GetFront 0x31782d
    RetailSceneMatrix absoluteTransformation() override;              // sceneNode (+16) vt+0x38
    Point leftDoorAbsolutePosition() override;                        // leftDoor (+316) vt+0xb8
    Point rightDoorAbsolutePosition() override;                       // rightDoor (+320) vt+0xb8 (OG-349)
    // RetailNpcVehicle.
    bool isEnabled() override;                                        // LevelObject::isEnabled 0x31683d
    bool explosionFlag() override;                                    // +421
    bool explosionFinished() override;                                // +901
    float getSpeed() override;                                        // vt+0x58 Vehicle::GetSpeed 0x307ba5
    const void *leftDoor() override;                                  // +316
    const void *rightDoor() override;                                 // +320
    Point doorAbsolutePosition(const void *door) override;            // door vt+0xb8
    const void *nearestDoorDummy(const Point &) override;             // getNearestDoorDummy 0x30b22d
    std::array<Point, 4> collisionRect(float margin) override;        // getCollisionRect 0x30ae3d
    Point wheelPosition(std::size_t wheel) override;                  // +512 + 12 * wheel
    void setWheelGroundHeight(std::size_t wheel, float z) override;   // +656 + 4 * wheel
    RetailLevelObject &levelObject() override;
    // RetailCombatSeatVehicle (seatedAnimation is the shared override above).
    bool immobilized() override;                                      // +1006
    void mobilize() override;                                         // Vehicle::mobilize 0x30a3e5
    // getDriver (+696); also RetailCharacterVehicle::driver (Character::show 0x2f4659, OG-349).
    RetailCombatObject driver() override;
    bool named() override;                                            // LevelObject +28 != NULL
    void setFlags4Bit80() override;                                   // LevelObject +4 |= 0x80
    void setAiTarget(RetailCombatObject) override;                    // +140
    RetailCombatObject aiTarget() override;                           // +140
    std::uint32_t &flags344() override;                               // +344
    void copy188To776() override;                                     // +776 = +188
    RetailCombatObject object() override;                             // the Vehicle as LevelObject

    // The Vehicle behind this seat (rejects when it died).
    RetailVehicle &vehicle();

  private:
    RetailVehicle &target;
    std::weak_ptr<RetailLevelObject> identity;
};

// ---------------------------------------------------------------- the owner
class RetailWorldNpcVehicles final : public RetailWorldAiSeats, public RetailSpawnSeatVehicles {
  public:
    // The one seat view of `vehicle` (built on first use; a Vehicle no shared owner holds rejects).
    std::shared_ptr<RetailWorldNpcVehicle> seat(RetailVehicle &vehicle);
    // RetailWorldAiSeats (K21): the Vehicle as an NPC's / Character's vehicle (Character +188).
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &vehicle) override;
    // RetailSpawnSeatVehicles: the Vehicle behind a Character +188 seat this owner built.
    RetailVehicle &vehicle(RetailCharacterVehicle &seat) override;
    // K19 RetailNpcCombatBindingHost::seatVehicle: Character +188 as switchMoveAnimation reaches it.
    RetailCombatSeatVehicle &combatSeat(RetailCharacterVehicle &seat);
    // K19 RetailNpcCombatBindingHost::combatVehicleOf: the Vehicle a LevelObject identity designates
    // (NULL stays NULL; an identity that is not a Vehicle rejects).
    std::shared_ptr<RetailNpcVehicle> vehicleOf(RetailCombatObject object);

    std::size_t liveCount() const { return views.liveCount(); }

  private:
    struct Holder {
        std::shared_ptr<RetailWorldNpcVehicle> view;
    };
    RetailWorldNpcVehicle &own(RetailCharacterVehicle &seat);
    RetailObjectViews<Holder> views;
};
