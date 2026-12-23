#pragma once

// OG-212 (HOST_INVENTORY.md cluster K16): the production RetailRocketObjectHost, Rocket.cpp's callees
// outside Rocket / LevelObject, over the native owners. RetailRocketHost (retail_weapon_effects.h) is
// the RetailRocketObject's own Bridge (retail_rocket_object.cpp): its LevelObject rows (rocketObject,
// rocketPosition, rocketSetPosition, rocketRight, rocketFlags4, gomAdd) are the object's, and every other
// row is forwarded to the RetailRocketObjectHost below, so this one host binds all K16 rows.
//
//   rocketOwner              PlayerTest::GetPlayer 0x300dc9: the session's Player as its Character base
//                            (player + 4), NULL before load step 9
//   createPhysicAttributes   `new PhysicAttributes(1, NULL)` 0x31b29d: RetailWorldRocketPhysics, a
//                            one-slot RetailHeightController with no supplied body (the FollowCamera's
//                            PhysicAttributes(1, NULL), OG-173) in the world's terrain context, with its
//                            jump state (OG-644: RetailJumpController)
//   weaponNodeFromUID        ISceneNode::getSceneNodeFromUID 0x273021 of the weapon's scene (Weapon +0x10):
//                            the K14 host's sceneNodeFromUid. The RetailWeapon is the Player's current
//                            WeaponManager weapon (Rocket::Load's owner->getWeapon, PlayerTest::getWeapon
//                            0x301745); its LevelObject +16 is that RetailWeaponState's scene
//   attachToWeaponNode       node vt+0x6c addChild(rocket scene) (the K14 host's addChild: RetailActorGraph's
//                            nested scene edge), the scene's extra grab (Rocket::Load 0x32fb9e..0x32fbae: a
//                            RetailActorGraphReference the rocket's PhysicAttributes record holds), then
//                            vt+0x50 setVisible(true) on the rocket scene
//   setPhysicInfoFromOwner   PhysicAttributes::SetPhysicInfo 0x31eb15(owner +24 ->+8 PhysicInfo[0], 0):
//                            RetailHeightController::setPhysicInfo from the owner's RetailCharacterPhysics
//   setRotation / updateAbsolutePosition / setVisible
//                            the rocket scene's ISceneNode vt+0xac / vt+0xd0 / vt+0x50
//   physicsIndex             PhysicAttributes::getIndex (+0, the s_PoolID entry): groupIndex() - 1
//   setIsOnGround            PhysicAttributes::SetIsOnGround 0x319889 (setGroundState)
//   groundHeight             PhysicAttributes::GetHeight 0x31ff49(p, 0, false), over a ramp its height
//   rocketBodyData           `new PhysicsBodyData(this, GS3DStuff::FindAMesh(sceneNode))` (launch
//                            0x330210..0x330236: {+0 the Rocket, +4 the mesh node, +8..+0x14 0.0f, +0x18 /
//                            +0x19 0}): RetailPhysicsBodyData whose owner is the rocket's identity and
//                            whose live node read is FindAMesh's node (RetailActorSceneNode::findMesh)
//   ownerRocketLaunched      Character::onRocketLaunched 0x2f1d79 (retailCharacterOnRocketLaunched)
//   playSound                K12: the session's RetailWorldSound (SoundManager playEx, +140 bracket)
//   reparentToRootKeepingTransform
//                            Rocket::launch 0x33006a..0x3300a2: copy of getAbsoluteTransformation (vt+0x38),
//                            getRootSceneNode()->addChild (the K14 host's addToRoot), then
//                            ISceneNode::setRelativeTransformation 0x274185 (RetailActorSceneNode)

#include "retail_jump.h"
#include "retail_level_object.h"
#include "retail_rocket_object.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>

class RetailActorGraphReference;
class RetailHeightController;
class RetailHeightTerrain;
class RetailPlayerObject;
class RetailWorldSound;
class RetailWorldWeaponHost;
class b2World;
struct RetailLevelObjectTables;

// Character::onRocketLaunched 0x2f1d79: movementFlags (+236) = (flags & 0xefffffff) | 0x20000000.
std::uint32_t retailCharacterOnRocketLaunched(std::uint32_t flags);

class RetailWorldRocketHost;

// The Rocket's `new PhysicAttributes(1, NULL)` 0x31b29d (Rocket +24): one PhysicInfo slot over the
// world's height terrain, no body. It also keeps the Rocket's native per-object records whose lifetime
// is the Rocket's: its PhysicsBodyData owner identity and record (launch), and the extra scene grab of
// Rocket::Load. ~LevelObject deletes it after ~Rocket destroyed the body (DestroyBody) and after the
// scene's remove + drop, so the body never outlives its record.
class RetailWorldRocketPhysics final : public RetailLevelObjectPhysics {
  public:
    RetailWorldRocketPhysics(RetailWorldRocketHost &, RetailRocketObject &, RetailHeightTerrain &, b2World &);
    ~RetailWorldRocketPhysics() override;
    RetailWorldRocketPhysics(const RetailWorldRocketPhysics &) = delete;
    RetailWorldRocketPhysics &operator=(const RetailWorldRocketPhysics &) = delete;

    RetailHeightController &attributes() { return *controller; }
    // OG-644: the PhysicAttributes' jump state (+0x34..+0x74), which ContactFilter::ShouldCollide's
    // SetCurrentJumpShape 0x31ccf1 writes and attributes().height composes.
    RetailJumpController &jumpController() { return jump; }
    RetailPhysicsOwnerState &ownerIdentity() { return identity; }
    const RetailPhysicsBodyData *bodyData() const { return record.get(); }
    bool holdsSceneGrab() const { return static_cast<bool>(grab); }

  private:
    friend class RetailWorldRocketHost;
    RetailWorldRocketHost &host;
    RetailRocketObject &rocket;
    RetailPhysicsOwnerState identity{0, 0.f, 0.f, 0}; // destroyed after the record and the controller
    std::unique_ptr<RetailPhysicsBodyData> record;
    std::unique_ptr<RetailActorGraphReference> grab;
    RetailJumpController jump{identity}; // borrowed by the controller, over the Rocket's live counter
    std::unique_ptr<RetailHeightController> controller;
};

// The owners the K16 host borrows; all outlive it and every Rocket. The Player (step 9) and the height
// terrain (step 6) are resolved at each call.
struct RetailWorldRocketOwners {
    RetailWorldWeaponHost &weaponScenes;  // K14: getSceneNodeFromUID / addChild on weapon scene identities
    b2World &world;                       // PhysicAttributes::s_world
    RetailLevelObjectTables &tables;      // LevelObject::s_type (the PhysicsBodyData owner's category)
    RetailWorldSound &sound;              // K12 SoundManager
    std::function<RetailHeightTerrain *()> terrain; // PhysicAttributes' arrays (LoadArrays, step 6)
    std::function<RetailPlayerObject *()> player;   // GS3DStuff::playerTest (step 9)
};

class RetailWorldRocketHost final : public RetailRocketObjectHost {
  public:
    explicit RetailWorldRocketHost(const RetailWorldRocketOwners &);
    ~RetailWorldRocketHost() override;
    RetailWorldRocketHost(const RetailWorldRocketHost &) = delete;
    RetailWorldRocketHost &operator=(const RetailWorldRocketHost &) = delete;

    RetailCharacter *rocketOwner() override;
    std::unique_ptr<RetailLevelObjectPhysics> createPhysicAttributes(RetailRocketObject &) override;
    const void *weaponNodeFromUID(RetailWeapon &, const char *uid) override;
    void attachToWeaponNode(RetailRocketObject &, const void *node) override;
    void setPhysicInfoFromOwner(RetailRocketObject &, RetailCharacter &owner) override;
    void reparentToRootKeepingTransform(RetailRocketObject &) override;
    void setRotation(RetailRocketObject &, const RetailActorHeadingQuaternion &) override;
    void updateAbsolutePosition(RetailRocketObject &, bool) override;
    void setVisible(RetailRocketObject &, bool) override;
    std::int32_t physicsIndex(RetailRocketObject &) override;
    void setIsOnGround(RetailRocketObject &, std::int32_t slot, bool) override;
    float groundHeight(RetailRocketObject &, const RetailEffectPoint &) override;
    RetailPhysicsBodyData *rocketBodyData(RetailRocketObject &) override;
    void ownerRocketLaunched(RetailCharacter &owner) override;
    void playSound(RetailRocketObject &, std::int32_t id) override; // K12

    // SetPhysicInfo 0x31eb15(info, 0) from an owner's PhysicAttributes (the owner's PhysicInfo[0]).
    void copyPhysicInfo(RetailRocketObject &, const RetailHeightController &owner);
    // The Rocket whose PhysicsBodyData owner identity is `owner` (PhysicsBodyData +0 is the Rocket
    // itself in the original), NULL for an identity no live Rocket PhysicAttributes holds.
    RetailRocketObject *rocketOfOwner(const RetailPhysicsOwnerState &owner) const;
    // The Rocket's PhysicAttributes as this host built it (throws for a Rocket without one).
    RetailWorldRocketPhysics &physics(RetailRocketObject &, const char *call);

  private:
    friend class RetailWorldRocketPhysics;
    RetailWorldRocketOwners o;
    std::map<const RetailPhysicsOwnerState *, RetailRocketObject *> owners;
};
