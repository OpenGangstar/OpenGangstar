#pragma once

// OG-276 (HOST_INVENTORY.md K05 / K25 / K26 rows): the Player's attack functions and Vehicle::shoot,
// ported over the native owners.
//
//   retailPlayerGetAttackableTarget  PlayerTest::getAttackableTarget(LevelObject *self, Weapon *, LevelObject
//                                    *fallback) 0x303315 (static in effect: `self` is the asker, the Player's
//                                    Character base or a Vehicle)
//   retailPlayerAcquireTarget        PlayerTest::acquireTarget 0x3035d1
//   retailPlayerSnipe                PlayerTest::snipe(Weapon *) 0x30577d
//   retailPlayerPhoto                PlayerTest::photo(Weapon *) 0x303079
//   retailPlayerAttack               PlayerTest::attack(bool) 0x305a1d (the whole body: snipe / photo, then
//                                    acquireTarget and the gun / projectile / melee branches)
//   retailVehicleShoot               Vehicle::shoot 0x310909
//   (PlayerTest::shoot 0x303b6d is the K05 Player combat view's vt+0xa4 row, world_host_player_context.cpp:
//    Character::shoot 0x2f55d1 on the Player, then EventManager::raise(EvPlayer(22, 2)) when it shot.)
//
// Each is the original statement sequence. The PlayerTest words and the Character combat callees on the
// Player are RetailPlayerAttackSelf rows (production: the OG-143 retailCharacterReady / Kick / Punch /
// IsTargetInRange / ShowBloodSplash functions and the K05 self view's combatShoot / combatGoToIdle /
// combatPosition over the Player's K05 combat context); the K18 RetailCharacterCombatHost answers the
// LevelObject reads it owns (category, vt+0x9c shooted, lrand48, the device timer, CameraManager position /
// lookAt); the K19 RetailAttackableTargetWorld (the production getAttackableTarget world) answers the
// GameObjectManager list, the NPC words, the hostility inputs and LevelObject::isVisibleOnScreen; the rest is a
// RetailPlayerAttackWorld row, named below. The production world (RetailWorldPlayerAttack) resolves each
// row over its native owner; a row without one throws naming the original.
//
// GOT-resolved callees (GOT base 0x4b0048): +0x2278 irr::core::vector3d<float>::normalize 0x20a2d1
// (retailSceneNormalizeVector), +0x3edc NPC::isTargetable 0x3011e5 (ported: !isDead (vt+0x54) &&
// !Character::isDying 0x2f15a1 && LevelObject +4 bit 2), +0x47c8 Character::isDown 0x2f1581, +0x1214
// irr::core::array<NPC*>::push_back 0x300fe5 (the local candidate list), +0x15dc LevelObject::s_type.

#include "retail_character.h"

#include <cstddef>
#include <cstdint>
#include <functional>

class RetailAttackableTargetWorld;
class RetailCameraManager;
class RetailHudMessage;
class RetailLockInstance;
class RetailPlayerCombatSource;
class RetailPlayerFramePart;
class RetailPlayerObject;
class RetailVehicle;
class RetailWeaponAmmo;
class RetailWeaponManager;
class RetailWeaponState;
class RetailWorldAiSight;
class RetailWorldHud;

// The callees of the attack functions that neither the K18 combat host nor the K19 attackable-target world
// answers. Every argument object is a LevelObject identity (NULL allowed where the original allows it).
class RetailPlayerAttackWorld {
  public:
    virtual ~RetailPlayerAttackWorld() = default;
    // K19 RetailWorldNpcCombat::attackableWorld(): GameObjectManager::GetFirst(0) / +0xc, s_type, +4, vt+0x54,
    // vt+0x50, vt+0x30, NPC +424 / +356, Character +260, GetPlayer() +4, Factions, isVisibleOnScreen.
    virtual RetailAttackableTargetWorld &targets() = 0;
    virtual bool isDying(RetailCombatObject character) = 0;              // Character::isDying 0x2f15a1
    virtual std::int32_t npcCategory428(RetailCombatObject npc) = 0;     // NPC +428 (+0x1ac)
    virtual RetailCombatPoint front(RetailCombatObject object) = 0;      // vt+0x3c GetFront 0x31782d
    virtual bool isDown(RetailCombatObject character) = 0;               // Character::isDown 0x2f1581
    virtual void photographed(RetailCombatObject object) = 0;            // vt+0x60 photographed
    virtual bool isEnabled(RetailCombatObject object) = 0;               // LevelObject::isEnabled 0x31683d (+4 bit 0)
    // LevelObject::canSeeLevelObject(other, point&) 0x317381 on `self`.
    virtual bool canSeeLevelObject(RetailCombatObject self, RetailCombatObject other, RetailCombatPoint &point) = 0;
    // LevelObject::CastRay(start, direction, point&, normal&, object&, detailed) 0x3179d5 on `self`.
    virtual bool castRay(RetailCombatObject self, const RetailCombatPoint &start, const RetailCombatPoint &direction,
                         RetailCombatPoint &point, RetailCombatPoint &normal, RetailCombatObject &object,
                         bool detailed) = 0;
    virtual std::int32_t cameraMode() = 0;                               // CameraManager::getInstance +0x10
    virtual std::int32_t cameraFov() = 0;                                // CameraManager::getFOV 0x331db1
    // Message::setMessage(int, int, eText) 0x329189 on Application +0x4c CHudManager +0xac (message172).
    virtual void hudMessage(std::int32_t text, std::int32_t durationMs, std::int32_t slot) = 0;
    virtual void onObjectKilled(RetailCombatObject target) = 0;          // PlayerTest::onObjectKilled 0x304c05
    virtual RetailCombatObject lockTarget() = 0;                         // Lock::getInstance 0x2fd1cd ->+4
    virtual void lockSetTarget(RetailCombatObject target) = 0;           // Lock::setTarget 0x2fd205
    // OG-706: LevelObject +0x10 is not NULL. Only Vehicle::shoot asks; the CityRender worlds never shoot from a car here.
    virtual bool hasScene(RetailCombatObject) {
        throw std::logic_error("LevelObject +0x10 for Vehicle::shoot 0x310909: this RetailPlayerAttackWorld does not answer it.");
    }
    // EventManager::raise 0x35494d(EvPlayer(22, code)) on Application +0x38 (constructed / destroyed on the stack).
    virtual void raisePlayerEvent(std::int32_t code) = 0;
    // Application +0x50 WeaponManager: getCurrentWeapon 0x3314b9 (NULL stays NULL), getAmmo(type, -1) 0x331409
    // and the reserve store Weapon::reload 0x330bf9 reads.
    virtual RetailWeaponState *currentWeapon() = 0;
    virtual std::int32_t ammo(std::int32_t type) = 0;
    virtual RetailWeaponAmmo &ammoStore() = 0;
    // Character vt+0xd8 getWeapon (Vehicle::shoot's driver: PlayerTest::getWeapon 0x301745 / Character::getWeapon)
    // as its Weapon object; NULL stays NULL.
    virtual RetailWeaponState *characterWeapon(RetailCombatObject character) = 0;
    virtual std::int32_t characterAccuracy(RetailCombatObject character) = 0; // Character +252 (+0xfc)
    virtual RetailCombatObject vehicleDriver(RetailCombatObject vehicle) = 0; // Vehicle +0x2b8 (NULL stays NULL)
};

// The Player side of the attack functions: PlayerTest words and the Character combat callees on the Player
// (`this`). Production: RetailWorldPlayerAttack's view over the canonical RetailPlayerObject and its K05 combat
// context (the OG-143 retailCharacter* functions, the K05 self view).
class RetailPlayerAttackSelf {
  public:
    virtual ~RetailPlayerAttackSelf() = default;
    virtual RetailCombatObject self() = 0;           // this + 4 (the Character base as a LevelObject)
    virtual RetailCombatPoint position() = 0;        // vt+0x30 GetPosition (this + 4)
    virtual RetailCombatObject target() = 0;         // Character +260 (PlayerTest +0x108)
    // PlayerTest::_SetTarget(target, true) 0x301261; NULL (OG-706, the lock of a lost target): _SetTarget(NULL, false).
    virtual void setTarget(RetailCombatObject target) = 0;
    virtual void requestLock() = 0;                  // +0x161 = 1
    virtual bool targetLocked() = 0;                 // +0x162
    virtual bool isFacingTarget() = 0;               // PlayerTest::isFacingTarget 0x3025cd
    virtual std::uint32_t movementFlags() = 0;       // +0xf0
    // +0x1e4 / +0x1ec photo targets (read in place: the count is re-read each pass).
    virtual std::size_t photoTargetCount() = 0;
    virtual RetailCombatObject photoTarget(std::size_t index) = 0;
    virtual void ready(float speed) = 0;             // Character::ready 0x2f26ad
    virtual bool kick() = 0;                         // Character::kick 0x2f6fb9
    virtual bool punch() = 0;                        // Character::punch 0x2f710d
    virtual bool isTargetInRange(float range, float cone) = 0; // Character::isTargetInRange 0x2f3d41
    virtual void showBloodSplash(const RetailCombatPoint &point) = 0; // Character::showBloodSplash 0x2f30d5
    virtual void goToIdle() = 0;                     // Character::goToIdle 0x2f1cfd
    virtual bool shoot(float speed, bool pressed) = 0; // vt+0x14 PlayerTest::shoot 0x303b6d
};

// The ported functions' context: the K18 host, the Player side and the attack world.
struct RetailPlayerAttackContext {
    RetailCharacterCombatHost &host;
    RetailPlayerAttackSelf &player;
    RetailPlayerAttackWorld &world;
};

// NPC::isTargetable 0x3011e5: vt+0x54 isDead -> false; Character::isDying -> false; else LevelObject +4 bit 2.
bool retailNpcIsTargetable(RetailPlayerAttackWorld &, RetailCombatObject npc);
// NPC::isHostileTo(other) 0x2fe0e9 of the category-5 `npc`: retailWorldNpcIsHostileTo
// (world_host_npc_combat_binding.h, shared with GameObjectManager::getDistanceFromAttackableTarget).

// PlayerTest::getAttackableTarget 0x303315:
//   melee = weapon->getWeaponType() == 0
//   candidates: list 0 objects with s_type 5, NPC::isTargetable, isVisibleOnScreen and (isHostileTo(self) or melee)
//   range = (float)getRange() (doubled for melee); range2 = range * range; self vt+0x30 GetPosition
//   no candidate: fallback. Otherwise for each: d2 = (dx*dx + dy*dy) + dz*dz (self - candidate);
//   melee skips range2 < d2; n = normalize(candidate - self); f = self vt+0x3c GetFront;
//   score = ((n.x*f.x + n.y*f.y) + n.z*f.z) * (1.0f - d2 / range2) * (NPC +428 == 1 ? 0.6f : 1.0f);
//   the first candidate, then only a strictly greater score, is kept. None kept: fallback.
// A NULL weapon throws (the original reads its type).
RetailCombatObject retailPlayerGetAttackableTarget(RetailCharacterCombatHost &, RetailPlayerAttackWorld &,
                                                   RetailCombatObject self, RetailWeaponState *weapon,
                                                   RetailCombatObject fallback);

// PlayerTest::acquireTarget 0x3035d1: weapon = WeaponManager::getCurrentWeapon(); Character +260 set: return;
// t = getAttackableTarget(this + 4, weapon, NULL); t && t != +260: _SetTarget(t, true), +0x161 = 1.
void retailPlayerAcquireTarget(RetailPlayerAttackContext);
// PlayerTest::snipe(Weapon *) 0x30577d (returns 1).
bool retailPlayerSnipe(RetailPlayerAttackContext, RetailWeaponState &weapon);
// PlayerTest::photo(Weapon *) 0x303079 (returns 1).
bool retailPlayerPhoto(RetailPlayerAttackContext, RetailWeaponState &weapon);
// PlayerTest::attack(bool first) 0x305a1d; the result is the original r0.
bool retailPlayerAttack(RetailPlayerAttackContext, bool first);
// PlayerTest::attack 0x305a1d's melee tail (0x305ae6..0x305b64, a weapon neither gun nor projectile), shared by
// retailPlayerAttack and the CityPlayback player (OG-453): a category 5 / 8 target that Character::isDown, within
// isTargetInRange(range * 2, cone), is kicked (Character::kick 0x2f6fb9, 0x305b4e); otherwise `first` runs
// Character::goToIdle 0x2f1cfd (0x305b60) and Character::punch 0x2f710d is called (0x305b0c; PlayerTest has no punch
// override: the call is a direct bl).
bool retailPlayerAttackMelee(RetailPlayerAttackContext, RetailWeaponState &weapon, bool first);
// PlayerTest::attack 0x305a1d's gun / projectile tail (0x305a5a..0x305ae4, a weapon isGun 0x330399 or isProjectile
// 0x3303bd), shared by retailPlayerAttack and the CityPlayback player (OG-496): speed = first ? 2.0f : 1.0f; without
// +0xf0 0x04000000 and not `first`, Character::ready(speed) 0x2f26ad and 0; a held lock (+0x162) not facing its
// target (PlayerTest::isFacingTarget 0x3025cd) returns 0; else vt+0x14 PlayerTest::shoot(speed, first) 0x303b6d.
// OG-706: a held lock without a target is released first (setTarget(NULL)); the original dereferences NULL.
bool retailPlayerAttackArmed(RetailPlayerAttackContext, bool first);
// PlayerTest::resumeAttacking 0x3015b9 (OG-461: shared by RetailWorldControlsFoot and the CityPlayback player):
// PlayerTest +0x148 = 1 (0x3015c0), then +0xf0 (Character +236 movementFlags) &= 0xfffffdff (0x3015c8).
inline void retailPlayerResumeAttacking(std::int32_t &resumeAttack, std::uint32_t &movementFlags) {
    resumeAttack = 1;
    movementFlags &= 0xfffffdffu;
}
// Vehicle::shoot 0x310909 on `vehicle` (its driver +0x2b8 is the world's vehicleDriver row).
void retailVehicleShoot(RetailCharacterCombatHost &, RetailPlayerAttackWorld &, RetailCombatObject vehicle);

// ------------------------------------------------------------------ the production world and owner
struct RetailWorldPlayerAttackOwners {
    RetailCharacterCombatHost &combat;             // K18 RetailWorldCharacterCombat
    RetailAttackableTargetWorld &targets;          // K19 RetailWorldNpcCombat::attackableWorld()
    RetailWorldAiSight &sight;                     // K21 LevelObject::canSeeLevelObject / CastRay
    RetailCameraManager &camera;                   // CameraManager (the application's)
    std::function<RetailWorldHud &()> hud;         // K11: Application +0x4c CHudManager
    std::function<RetailLockInstance &()> lock;    // K03: Lock::s_lock
    RetailPlayerFramePart &frame;                  // K05: PlayerTest::onObjectKilled 0x304c05
    RetailCharacterHost &events;                   // K17: EventManager::raise(EvPlayer)
    std::function<RetailPlayerObject *()> player;  // PlayerTest::GetPlayer 0x300dc9 (NULL before step 9)
    RetailPlayerCombatSource &playerCombat;        // K05: the Player's combat view
    std::function<RetailWeaponManager *()> weapons; // Application +0x50 WeaponManager (NULL before step 9)
    // K17: the Weapon object of an NPC driver's RetailWeapon (RetailWorldNpcCombatBindings' owner).
    std::function<RetailWeaponState &(RetailWeapon &)> npcWeapon;
};

class RetailWorldPlayerAttack final : public RetailPlayerAttackWorld {
  public:
    explicit RetailWorldPlayerAttack(const RetailWorldPlayerAttackOwners &owners) : o(owners) {}
    RetailWorldPlayerAttack(const RetailWorldPlayerAttack &) = delete;
    RetailWorldPlayerAttack &operator=(const RetailWorldPlayerAttack &) = delete;

    // The Player functions on PlayerTest::GetPlayer() (NULL throws: the original's `this`).
    bool attack(bool first);   // PlayerTest::attack 0x305a1d
    void acquireTarget();      // PlayerTest::acquireTarget 0x3035d1
    void vehicleShoot(RetailVehicle &vehicle); // Vehicle::shoot 0x310909

    // ---- RetailPlayerAttackWorld
    RetailAttackableTargetWorld &targets() override;
    bool isDying(RetailCombatObject) override;
    std::int32_t npcCategory428(RetailCombatObject) override;
    RetailCombatPoint front(RetailCombatObject) override;
    bool isDown(RetailCombatObject) override;
    void photographed(RetailCombatObject) override;
    bool isEnabled(RetailCombatObject) override;
    bool canSeeLevelObject(RetailCombatObject self, RetailCombatObject other, RetailCombatPoint &point) override;
    bool castRay(RetailCombatObject self, const RetailCombatPoint &start, const RetailCombatPoint &direction,
                 RetailCombatPoint &point, RetailCombatPoint &normal, RetailCombatObject &object, bool detailed) override;
    std::int32_t cameraMode() override;
    std::int32_t cameraFov() override;
    void hudMessage(std::int32_t text, std::int32_t durationMs, std::int32_t slot) override;
    void onObjectKilled(RetailCombatObject target) override;
    RetailCombatObject lockTarget() override;
    void lockSetTarget(RetailCombatObject target) override;
    bool hasScene(RetailCombatObject object) override;
    void raisePlayerEvent(std::int32_t code) override;
    RetailWeaponState *currentWeapon() override;
    std::int32_t ammo(std::int32_t type) override;
    RetailWeaponAmmo &ammoStore() override;
    RetailWeaponState *characterWeapon(RetailCombatObject character) override;
    std::int32_t characterAccuracy(RetailCombatObject character) override;
    RetailCombatObject vehicleDriver(RetailCombatObject vehicle) override;

  private:
    RetailPlayerObject &player(const char *callee);
    RetailWeaponManager &weaponManager(const char *callee);
    RetailWorldPlayerAttackOwners o;
};
