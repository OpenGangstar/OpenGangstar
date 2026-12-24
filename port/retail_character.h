#pragma once

// Canonical Character (OG-111): original Character.cpp layered on the OG-106
// RetailLevelObject. It COMPOSES the existing verified components instead of
// copying them: the common RetailCharacterTarget, the Character reload
// decision, the actor animation binding (setAnimation), the heading turns,
// the actor body (RetailActorPhysics), the LevelObject scene/list lifecycle and
// the shared getSpecificAnimation mapping. Unported callees are required
// interfaces naming their original addresses; none has a default.

#include "retail_actor_animation.h"
#include "retail_actor_controller.h"
#include "retail_actor_heading.h"
#include "retail_actor_physics.h"
#include "retail_character_reload.h"
#include "retail_factions.h"
#include "retail_level_object.h"
#include "retail_physic_material_types.h"
#include "retail_random_position.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>

class RetailCharacter;
class RetailActorSceneNode;
class b2Body;
class RetailActorAnimationGlobals;

// Original Character statics plus the PhysicAttributes material constant that
// Update reads. ONE application-owned instance shared by every Character.
struct RetailCharacterGlobals {
    bool bloodOn = true;                // Character::b_isBloodOn (.data 1)
    std::int32_t bloodPuddlePool = -1;  // Character::s_bloodpuddle (.data -1);
                                        // loadBloodObjects0x2f18b5 sets it (unported).
    // PhysicAttributes::MATERIAL_TYPE_* (DEATH_WATER here), read at the call site: the world
    // session's runtime table, which LoadArrays fills (retail_physic_material_types.h).
    const RetailPhysicMaterialTypes *materialTypes = &retailPhysicMaterialTypeDefaults();
    // Owner of Character::s_timelineController (.bss 0x4b7db4, NULL until the
    // first bindAnimation0x2f23fd retains its animator's timeline; in the
    // world load that is the Player's switchContext at step 9). setAnimation
    // 0x2f1d91 reads every accepted interval from it, also for pooled NPCs
    // that have no bound animator (OG-145). Unset (NULL), a Character with an
    // attached binding reads the binding's catalogue, the same clips the first
    // retained timeline aliases (ACTOR_ANIMATION_BINDING.md).
    const RetailActorAnimationGlobals *animation = nullptr;
};

// Vehicle (owned by OG-108). Every operation is the named original; a
// RetailVehicle must implement them with its genuine scene/door/driver state.
class RetailCharacterVehicle {
  public:
    virtual ~RetailCharacterVehicle() = default;
    virtual void setDriver(RetailCharacter *) = 0;                   // Vehicle::setDriver0x308e49
    virtual bool isLowVehicle() = 0;                                  // Vehicle::isLowVehicle0x308ef1
    virtual std::int32_t seatedAnimation() = 0;                       // Vehicle::getSeatedAnimation0x308f1d
    virtual RetailActorHeadingPoint getPosition() = 0;                // vehicle vt+0x30 GetPosition
    virtual RetailActorHeadingPoint getRight() = 0;                   // vehicle vt+0x38 GetRight
    virtual RetailActorHeadingPoint getFront() = 0;                   // vehicle vt+0x3c GetFront
    virtual RetailSceneMatrix absoluteTransformation() = 0;           // sceneNode(+16) vt+0x38
    virtual RetailActorHeadingPoint leftDoorAbsolutePosition() = 0;   // leftDoor(+316) vt+0xb8
    // OG-349 (Character::show 0x2f4659): rightDoor(+320) vt+0xb8, and Vehicle +696 (getDriver) as the
    // LevelObject identity show compares with the Character (0x2f473c `ldr [vehicle, #0x2b8]; cmp`).
    virtual RetailActorHeadingPoint rightDoorAbsolutePosition() = 0;  // rightDoor(+320) vt+0xb8
    virtual RetailLevelObject *driver() = 0;                          // Vehicle +696 (getDriver)
};

// Required unported owners. Each call resolves the genuine current owner.
class RetailCharacterHost {
  public:
    virtual ~RetailCharacterHost() = default;
    // PlayerTest::GetPlayer0x300dc9, adjusted to its Character base (+4).
    // Null when there is no Player (the original NULL-checks before +4).
    virtual RetailCharacter *player() = 0;
    // ScriptManager::isInCinematic0x33d04d, the setAnimation0x2f1d91 guard input.
    virtual bool inCinematic() = 0;
    // SoundManager::playEx0x352b69(id, NULL, false, 1.f, 0, true, 1.f, NULL),
    // always bracketed by SoundManager+140 = true / false.
    virtual void playSound(std::int32_t id) = 0;
    // Inlined CustomBillboardSceneNode::activateAnimation on Lock+8: byte
    // 0x1fc = 1 (Lock rendering is unported).
    virtual void activateLockBillboard() = 0;
    virtual void recordDeath(RetailCharacter &) = 0;   // AchievementManager::recordDeath0x345ba5
    // EventManager::raise0x35494d with EvNPC (type 16, state, npc) / EvPlayer
    // (type 22, code), constructed and destroyed on the stack.
    virtual void raiseNpcEvent(std::int32_t state, RetailCharacter &npc) = 0;
    virtual void raisePlayerEvent(std::int32_t code) = 0;
    // Character::showBloodPuddle0x2f2cd9, unported as a whole: when blood is on
    // it grabs the s_bloodpuddle pooled node (if none), sets material flags
    // 2/4/16, adds it under the scene, shows it, stops its attached timeline
    // loop, places it at (0,0,-13); then hides the shadow. It records the
    // puddle through RetailCharacter::recordBloodPuddle. The argument (the
    // shadow's absolute position) is unused by the original body.
    virtual void showBloodPuddle(RetailCharacter &, const RetailActorHeadingPoint &) = 0;
    virtual void reloadRocket(RetailWeapon &) = 0;    // Weapon::reloadRocket0x330581
};

// Original PhysicAttributes (+24) composed with the existing actor body
// backend (collisionBody +180, its saved filter and the one-slot height
// controller). Owned through RetailLevelObject's PhysicAttributes field.
class RetailCharacterPhysics : public RetailLevelObjectPhysics {
  public:
    RetailCharacterPhysics(RetailHeightTerrain &, b2World &, RetailPhysicsOwnerState &);
    RetailActorPhysics &actor() { return body; }
    // PhysicAttributes+8 -> PhysicInfo[0]+0: slot 0's selected buffer id.
    std::uint16_t selectedBuffer() const { return body.heightController().state(0).triangle.buffer; }
    // PhysicAttributes::ResetPhysicInfo0x319d65. Its PhysicInfo::Reset0x319cd5
    // is unported, so the genuine implementation is required.
    virtual void resetPhysicInfo() = 0;

  private:
    RetailActorPhysics body;
};

// Borrowed Character owners; all required and outliving every Character.
struct RetailCharacterWorld {
    RetailLevelObjectWorld &level;
    RetailCharacterGlobals &globals;
    RetailCharacterHost &host;
    RetailRandomPositionSource &random; // The application's one lrand48 stream.
    RetailWeaponAmmo &ammo;             // checkForWeaponReload owners.
    RetailWeaponReloadSound &reloadSound;
};

// Character +196 (+0xc4) lastHitVehicle as the word its readers load and its clearers store 0 to: the
// Box2D owner identity (RetailVehicle::ownerIdentity) of the Vehicle whose contact last hit the
// Character, NULL when unset. Each Character has one owner of the word (OG-302): RetailCharacter's own
// word, or for an NPC its K20 RetailNpcVehicle view (RetailNpc::lastHitVehicle), which RetailNpc's
// overrides read and clear. Vehicle::notifyHitNPCofDespawn 0x30a311 loads and clears it directly.
class RetailCharacterLastHitVehicle {
  public:
    virtual RetailPhysicsOwnerState *lastHitVehicleIdentity() = 0; // ldr [Character, #0xc4]
    virtual void clearLastHitVehicle() = 0;                       // str 0 to [Character, #0xc4]

  protected:
    ~RetailCharacterLastHitVehicle() = default;
};

class RetailCharacter : public RetailLevelObject, public RetailCharacterLastHitVehicle {
  public:
    explicit RetailCharacter(RetailCharacterWorld &); // Character(int)0x2f3231
    // D2 0x2f2af5: with no node pool and a shadow, remove the shadow from the
    // global root; with a blood puddle, s_bloodpuddle = -1 and the field is
    // cleared; then LevelObject D2.
    ~RetailCharacter() override;

    // ---- LevelObject slot overrides (Character vtable 0x4aa030).
    void onSpawn() override;                                    // 0x18 0x2f2bb5
    void onDespawn() override;                                  // 0x1c 0x2f2a0d
    void setSpawnType(std::int32_t) override;                   // 0x20 0x2f1451
    std::int32_t getSpawnType() override;                       // 0x24 0x2f1449
    void setPosition(const std::array<float, 3> &) override;    // 0x40 0x2f2c61
    virtual std::int32_t getMaxHealth() { return maximumHealth; } // 0x4c 0x2f146d
    virtual std::int32_t getHealth() { return currentHealth; }    // 0x50 0x2f1475
    bool isDead() override;                                     // 0x54 0x2f1f1d
    void update(std::int32_t elapsed) override;                 // 0x6c 0x2f405d
    void enable() override;                                     // 0x74 0x2f19d9
    void disable() override;                                    // 0x78 0x2f19b9
    virtual void init();                                        // 0x7c 0x2f1715
    virtual void clean();                                       // 0x80 0x2f3039
    // Live s_type[getObjectType()] classification. Character overrides
    // getSpawnType with its own field, so levelCategory reads the table.
    std::int32_t levelCategory() override;

    // ---- Character slots.
    // 0x84 pure in Character (NPC 0x2fed91 / Player 0x301a28 implement it).
    virtual void applyDamage(std::int32_t amount, RetailLevelObject *source, bool flag) = 0;
    virtual void shooted(std::int32_t amount, RetailLevelObject *source); // 0x9c 0x2f6b31
    // 0xa0 0x2f1d91 through the attached existing animation binding.
    virtual bool setAnimation(std::int32_t id, float speed, bool loop, bool rootMotion, bool directional);
    // 0x8c Character::setAnimation(const char*, int, bool, bool, bool) 0x2f14f9 (OG-192; PlayerTest
    // does not override it): id = Character::s_timelineController vt+0x18 getClipIndex(name)
    // (CTimelineController::getClipIndex 0x2b2a21, RetailTimeline::clipIndex: -1 when absent),
    // then vt+0xa0 setAnimation(id, (float)speed, loop, rootMotion, directional). A NULL
    // controller (no bindAnimation has retained a timeline) is the original NULL dereference at
    // 0x2f1522 and throws.
    void setAnimationByName(const char *name, std::int32_t speed, bool loop, bool rootMotion, bool directional);
    virtual void die(bool animate);                                       // 0xa8 0x2f2d95
    virtual void setVehicle(std::shared_ptr<RetailCharacterVehicle>);     // 0xb8 0x2f14ad
    virtual std::shared_ptr<RetailCharacterVehicle> getVehicle();         // 0xbc 0x2f1459
    // 0xd0 / 0xd4: Character base bodies 0x2f400d / 0x2f3fa5 are reached only
    // through the Player wrappers (RetailDirectPlayerController::walkTo/runTo);
    // NPC overrides them (0x2fd7c5 / 0x2fd789). Required, no default.
    virtual void walkToLocation(const RetailActorHeadingPoint &) = 0;
    virtual void runToLocation(const RetailActorHeadingPoint &) = 0;
    // OG-721 (PLAYER.md): whether a turn (+0x120) waits for the end of a walk that needs its clip. No slot of the original.
    virtual bool turnWaitsForWalk() const { return false; }
    virtual RetailWeapon *getWeapon() = 0;                                // 0xd8, pure
    // 0xdc Character::SetTarget0x2f147d: raw store (Player overrides it).
    virtual void setTarget(const std::shared_ptr<RetailTargetEntity> &);
    // NPC word 428 (NPC only) and PlayerTest byte 384 (Player only); a
    // derived class must provide the genuine field.
    virtual std::int32_t npcCategory428() = 0;
    virtual void setNpcHitByCar(bool) = 0;   // NPC::setHitByCar0x2fef75
    virtual void setPlayerHitByCar() = 0;    // GetPlayer()->unknown384[0] = 1

    // ---- Non-virtual Character operations.
    void initInVehicle(std::shared_ptr<RetailCharacterVehicle>);           // 0x2f48b1
    void punched(std::int32_t animation, std::int32_t damage, RetailLevelObject *attacker); // 0x2f6c45
    void hitByCar(std::int32_t direction, float speed, RetailLevelObject *source); // 0x2f6299
    bool isPlayer();                                  // 0x2f1999
    bool isDown();                                    // 0x2f1581
    bool isDying();                                   // 0x2f15a1
    bool isCurrentAnimation(std::int32_t id) const { return movement.animation.animation == id; }
    std::int32_t getSpecificAnimation(std::int32_t request); // 0x2f1a31 (shared mapping)
    void goToIdle();                                  // 0x2f1cfd
    void turnToward(const RetailActorHeadingPoint &); // 0x2f3e99
    bool turnToward(RetailActorHeadingPoint direction, float step); // 0x2f22d5
    void checkForWeaponReload();                      // 0x2f207d
    void removeCollisions();                          // 0x2f2b69
    void resetCollisions();                           // 0x2f3091
    void cleanPhysic();                               // 0x2f2fe1
    void removeBloodPuddle();                         // 0x2f172d
    void hide();                                      // 0x2f31bd
    void show();                                      // 0x2f4659 (OG-349)
    // Character base bodies that derived overrides reach directly (OG-112 NPC).
    void setDestination(const RetailActorHeadingPoint &, std::int32_t limit); // 0x2f2105
    void characterWalkToLocation(const RetailActorHeadingPoint &);            // 0x2f400d
    void characterRunToLocation(const RetailActorHeadingPoint &);             // 0x2f3fa5
    void characterStop();                             // 0x2f1d3d (LevelObject::Stop is empty)
    void startTurn(float speed);                      // 0x2f1781
    // 0x2f2135: the shared retailCheckDestination (retail_steering.h); GetPosition's Z goes to the owner first.
    void checkDestination();
    bool hasAnimationBinding() const { return animation != nullptr; } // AnimationInfo +164 bound
    const RetailActorAnimationBinding *animationBinding() const { return animation; } // +164 (root +168)

    // ---- Producer boundaries (record a genuine producer's result; create nothing).
    // bindAnimation0x2f23fd result: the existing binding constructed over THIS
    // Character's movementState().animation/movementFlags, and its shadow.
    void attachAnimation(RetailActorAnimationBinding &, RetailActorSceneNode &shadow);
    // NPC::dropSceneNode0x2fdbc5 stores of 0 to AnimationInfo +164/+168 and
    // shadowNode +176 (the binding is not destroyed; its owner keeps it).
    void detachAnimation();
    // initPhysic0x2f4465 result: PhysicAttributes plus the initialized body.
    void adoptCharacterPhysics(std::unique_ptr<RetailCharacterPhysics>);
    void recordBloodPuddle(RetailActorScene *puddle) { bloodPuddle = puddle; }
    // Character +196 lastHitVehicle (OG-274; Character(int) 0x2f3231 stores 0 at 0x2f327e). Writers:
    // ContactListener::Add 0x320baa (K23 RetailWorldContactCharacters), Vehicle::notifyHitNPCofDespawn
    // 0x30a311 (K09) and Character::switchCombatAnimation 0x2f5542 (K18, the Player's clear). The word
    // below owns +196 for every Character but an NPC, whose +196 is its K20 RetailNpcVehicle view:
    // RetailNpc overrides all three accessors, so an NPC's +196 has that one owner (OG-302).
    RetailPhysicsOwnerState *lastHitVehicleIdentity() override { return lastHitVehicle; }
    void clearLastHitVehicle() override { lastHitVehicle = nullptr; }
    virtual RetailPhysicsOwnerState *&lastHitVehicleWord() { return lastHitVehicle; }
    // Script VM Follow / StopFollow (Script.cpp unknown264 writes).
    void setFollowTarget(const std::shared_ptr<RetailLevelObject> &);
    void setHealth(std::int32_t value) { currentHealth = value; }
    void setMaxHealth(std::int32_t value) { maximumHealth = value; }
    // Direct field reads (+216 / +220), not the virtual getters.
    std::int32_t maxHealthField() const { return maximumHealth; }
    std::int32_t healthField() const { return currentHealth; }
    void setAnimationContext(std::int32_t value) { context212 = value; }
    void setDriverBehavior(std::int32_t value) { driverBehavior = value; }
    void setExitPending(bool value) { exitPending = value; }
    bool &exitPendingWord() { return exitPending; } // +256, the store OG-158's Player car words bind
    bool &exitMarkWord() { return exitMark; } // +289 (OG-350: getOutOfVehicle stores 1, exitVehicle reads)
    std::optional<std::int32_t> driverBehaviorValue() const { return driverBehavior; } // +240
    // OG-143 combat words (Character(int)0x2f3231: 0, 0, 5, 0, -1, 100, 0.0).
    std::int32_t &punchIndexWord() { return punchIndex; }     // +224
    std::int32_t &punchLastWord() { return punchLast; }       // +228
    std::int32_t &kickIndexWord() { return kickIndex; }       // +232
    // +244 nextAnimation: the ONE native owner is movementState().animation.nextAnimation (OG-257).
    // Original accessors: Character(int)0x2f3231 stores -1 (0x2f32b0); setAnimation0x2f1d91
    // stores -1 on an accepted change (0x2f1dde); setNextAnimation0x2f1f35 stores the id unless
    // flags240 & 0x800 (0x2f1f40); switchAnimation0x2f6af1 reads, replays and stores -1
    // (0x2f6af4 / 0x2f6b16). The animation clock and combat code both bind this word.
    std::int32_t &nextAnimationWord() { return movement.animation.nextAnimation; }
    std::int32_t &accuracyWord() { return accuracy; }         // +252
    float height156Value() const { return height156; }        // +156
    void setHeight156(float v) { height156 = v; }
    std::int32_t currentAnimationId() const { return movement.animation.animation; } // +124

    // ---- State.
    // OG-618: Character +0x38 / +0x3c / +0x40, the stored direction (PlayerTest.h's "facing"), one owner for every
    // Character. Character(int) 0x2f3231 stores 0.0f into all three (0x2f3250, 0x2f3294, 0x2f3296). The only other
    // writers are PlayerTest's, through its Character base at PlayerTest +4 (PlayerTest +0x3c..+0x44):
    // ResetPlayerTest 0x3013d4 (GetFront), switchContext 0x301b9a (GetFront), orientTowards 0x302308 (GetFront),
    // moveTo(Vehicle) 0x302508 (GetFront),
    // move 0x30298a / 0x3029be / 0x302e38 / 0x302f08 (the move direction from GetFront /
    // GetRight) and updateCarInteraction 0x30440a / 0x304526 (-GetRight of the car). No NPC, controller or script
    // writes it. Its only reader is Character::updateAnimation's +150 directional branch (0x2f3784 / 0x2f378c: X, Y).
    std::array<float, 3> facing{};
    RetailDirectPlayerState &movementState() { return movement; } // flags240, turn, clock.
    std::uint32_t flags240() const { return movement.movementFlags; }
    RetailCharacterTarget &target() { return commonTarget; }
    std::shared_ptr<RetailLevelObject> followTarget() const;
    bool hasVehicleField() const { return vehicleKnown; }
    bool exitPendingFlag() const { return exitPending; }
    RetailActorScene *bloodPuddleNode() const { return bloodPuddle; }
    RetailActorSceneNode *shadowNode() const { return shadow; }
    RetailCharacterPhysics *characterPhysics() const;
    std::int32_t animationContext() const { return context212; }

  protected:
    RetailCharacterWorld &characterWorld() const { return owners; }
    // Direct Character+188 read / store (not the virtual getVehicle/setVehicle).
    std::shared_ptr<RetailCharacterVehicle> vehicleFieldValue() const;
    void storeVehicleField(std::shared_ptr<RetailCharacterVehicle>);

  private:
    struct Adapters;
    RetailCharacterPhysics &requirePhysics() const;
    RetailActorSceneNode &requireShadow() const;
    std::shared_ptr<RetailCharacterVehicle> vehicleField();
    RetailLevelObjectLock &lock() { return owners.level.targets.lock(); }
    std::int32_t tableCategory() const;

    RetailCharacterWorld &owners;
    std::unique_ptr<Adapters> adapters;
    RetailDirectPlayerState movement;            // flags240 +236, turn +272.., clock +124..
    RetailCharacterTarget commonTarget{*this};   // +260, known NULL.
    std::weak_ptr<RetailLevelObject> follow;     // +264 (unknown264), weak.
    bool followKnown = false;
    std::weak_ptr<RetailCharacterVehicle> vehicle; // +188
    bool vehicleKnown = false;
    RetailActorAnimationBinding *animation = nullptr;
    RetailActorSceneNode *shadow = nullptr;      // +176 shadowNode (global-root subtree).
    RetailActorScene *bloodPuddle = nullptr;     // +292 (pool-owned node).
    RetailPhysicsOwnerState *lastHitVehicle = nullptr; // +196 (never an NPC's; see lastHitVehicleWord)
    std::int32_t context212 = 0, maximumHealth = 100, currentHealth = 100;
    std::int32_t punchIndex = 0, kickIndex = 5;
    std::int32_t punchLast = 0;                  // +228 (unknown228)
    std::int32_t accuracy = 100;                 // +252 (unknown252)
    float height156 = 0.f;                       // +156 (unknown156)
    std::optional<std::int32_t> driverBehavior;  // +240; not written by the ctor.
    std::optional<std::int32_t> spawnType;       // +268; not written by the ctor.
    bool exitPending = false;                    // +256 (unknown256)
    bool exitMark = false;                       // +289 (unknown289); Character(int) 0x2f3231 stores 0
};

// ===========================================================================
// Character combat (OG-143): Character.cpp shoot 0x2f55d1, attack 0x2f7415,
// punch 0x2f710d, kick 0x2f6fb9, nextPunch 0x2f1635 / nextKick 0x2f1649,
// goToCombatIdle 0x2f2581, ready 0x2f26ad, switchAnimation 0x2f6af1,
// switchMoveAnimation 0x2f661d, switchCombatAnimation 0x2f517d,
// showBloodSplash 0x2f30d5, isFacingTarget 0x2f3b09, turnTowardTarget
// 0x2f3bd5 / 0x2f3d19, isTargetInRange 0x2f3d41 and runToTarget 0x2f39e1.
// Each is a free function over the Character as its combat code reaches it
// (RetailCharacterCombat) and the world it calls (RetailCharacterCombatHost).
// Calls between these ported functions are direct, as in the original
// (attack -> punch/kick/shoot, shoot -> switchCombatAnimation/ready, ...).
// Every other callee is a required interface naming its original address;
// none has a default. See COMBAT.md.
// ===========================================================================
using RetailCombatPoint = RetailActorHeadingPoint;
using RetailCombatObject = RetailLevelObject *; // LevelObject identity (NULL allowed)

class RetailCombatError : public std::logic_error {
  public:
    using std::logic_error::logic_error;
};

// A Weapon (GOM-owned LevelObject) as the combat code reaches it. The scalar
// getters are the plain Weapon field reads (+0x34 type, +0x3c clip, +0x40
// range, +0x44 cone, +0x48 damage, +0x58 bit0 double); the rest are calls.
class RetailCombatWeapon {
  public:
    virtual ~RetailCombatWeapon() = default;
    virtual std::int32_t weaponType() = 0;  // 0x330355
    virtual std::int32_t clip() = 0;        // 0x330361
    virtual std::int32_t range() = 0;       // 0x330365
    virtual std::int32_t cone() = 0;        // 0x330369
    virtual std::int32_t damage() = 0;      // 0x33036d
    virtual bool isDouble() = 0;            // 0x330389
    bool isGun();                           // 0x330399: type 1..6 or 8
    bool isProjectile() { return weaponType() == 7; } // 0x3303bd
    virtual bool isReady(bool npc) = 0;     // Weapon::isReady0x330a49
    virtual RetailCombatPoint position() = 0; // Weapon vt+0x30 LevelObject::GetPosition
    // Weapon::shoot0x331021(blocked, target, normal&).
    virtual void shoot(bool blocked, const RetailCombatPoint &target, RetailCombatPoint &normal) = 0;
    virtual void shootProjectile(const RetailCombatPoint &direction) = 0; // 0x330fc5
    virtual void reloadRocket() = 0;        // 0x330581
    // NPC::equipWeapon / NPC::die reads of the Weapon LevelObject.
    virtual void *sceneNode() = 0;          // LevelObject+16 (projectileSceneNode)
    virtual void *secondaryNode() = 0;      // Weapon+0x6c (secondarySceneNode)
    virtual std::uint32_t flags4() = 0;     // LevelObject+4 (bit 3: dropsOnNPCDeath)
    virtual std::int32_t metatype() = 0;    // LevelObject::GetMetatype0x316a51
};

// The Weapon calls RetailWeapon does not own (production RetailCombatWeapon).
class RetailWeaponCombatHost {
  public:
    virtual ~RetailWeaponCombatHost() = default;
    virtual bool isReady(RetailWeapon &, bool npc) = 0;                 // Weapon::isReady0x330a49
    virtual RetailCombatPoint position(RetailWeapon &) = 0;             // LevelObject::GetPosition
    virtual void shoot(RetailWeapon &, bool blocked, const RetailCombatPoint &, RetailCombatPoint &) = 0; // 0x331021
    virtual void shootProjectile(RetailWeapon &, const RetailCombatPoint &) = 0; // 0x330fc5
    virtual void reloadRocket(RetailWeapon &) = 0;                      // 0x330581
    virtual void *sceneNode(RetailWeapon &) = 0;                        // LevelObject+16
    virtual void *secondaryNode(RetailWeapon &) = 0;                    // Weapon+0x6c
    virtual std::uint32_t flags4(RetailWeapon &) = 0;                   // LevelObject+4
    virtual std::int32_t metatype(RetailWeapon &) = 0;                  // GetMetatype0x316a51
};

// RetailCombatWeapon over the sole loaded scalar/clip state (RetailWeapon).
class RetailCombatWeaponBinding final : public RetailCombatWeapon {
  public:
    RetailCombatWeaponBinding(RetailWeapon &w, RetailWeaponCombatHost &h) : weapon(w), host(h) {}
    RetailWeapon &retailWeapon() const { return weapon; }
    std::int32_t weaponType() override { return weapon.weaponType(); }
    std::int32_t clip() override { return weapon.clip(); }
    std::int32_t range() override { return weapon.range(); }
    std::int32_t cone() override { return weapon.cone(); }
    std::int32_t damage() override { return weapon.damage(); }
    bool isDouble() override { return weapon.isDouble(); }
    bool isReady(bool npc) override { return host.isReady(weapon, npc); }
    RetailCombatPoint position() override { return host.position(weapon); }
    void shoot(bool b, const RetailCombatPoint &t, RetailCombatPoint &n) override { host.shoot(weapon, b, t, n); }
    void shootProjectile(const RetailCombatPoint &d) override { host.shootProjectile(weapon, d); }
    void reloadRocket() override { host.reloadRocket(weapon); }
    void *sceneNode() override { return host.sceneNode(weapon); }
    void *secondaryNode() override { return host.secondaryNode(weapon); }
    std::uint32_t flags4() override { return host.flags4(weapon); }
    std::int32_t metatype() override { return host.metatype(weapon); }

  private:
    RetailWeapon &weapon;
    RetailWeaponCombatHost &host;
};

// The Vehicle in Character+188 as switchMoveAnimation's seat completion
// (animations 1..4) reaches it (owned by OG-108 / OG-142).
class RetailCombatSeatVehicle {
  public:
    virtual ~RetailCombatSeatVehicle() = default;
    virtual std::int32_t seatedAnimation() = 0;       // Vehicle::getSeatedAnimation0x308f1d
    virtual bool immobilized() = 0;                   // Vehicle immobilized byte
    virtual void mobilize() = 0;                      // Vehicle::mobilize0x30a3e5
    virtual RetailCombatObject driver() = 0;          // Vehicle::getDriver (Character as LevelObject)
    virtual bool named() = 0;                         // LevelObject+28 != NULL (unknown28)
    virtual void setFlags4Bit80() = 0;                // vehicle->unknown4 |= 0x80
    virtual void setAiTarget(RetailCombatObject) = 0; // Vehicle aiTarget
    virtual RetailCombatObject aiTarget() = 0;
    virtual std::uint32_t &flags344() = 0;            // Vehicle flags344
    virtual void copy188To776() = 0;                  // unknown776 = unknown188
    virtual RetailCombatObject object() = 0;          // the Vehicle as LevelObject
};

// The Character itself: its fields and the self calls its combat code makes.
class RetailCharacterCombat {
  public:
    virtual ~RetailCharacterCombat() = default;
    // ---- Fields (offsets are evidence only).
    virtual std::uint32_t &combatFlags240() = 0;     // +236 movementFlags
    virtual std::int32_t combatAnimation() = 0;      // +124 currentAnimation
    virtual std::int32_t &combatNextAnimation() = 0; // +244
    virtual std::int32_t &combatPunchIndex() = 0;    // +224
    virtual std::int32_t &combatPunchLast() = 0;     // +228
    virtual std::int32_t &combatKickIndex() = 0;     // +232
    virtual std::int32_t &combatAccuracy() = 0;      // +252
    virtual float combatHeight156() = 0;             // +156
    virtual RetailCombatObject combatSelf() = 0;     // this as LevelObject
    virtual RetailCombatObject combatTarget() = 0;   // +260
    virtual std::int32_t combatCategory() = 0;       // LevelObject::s_type[objectType]
    virtual std::int32_t combatCategory428() = 0;    // NPC+428 (read for category 5 only)
    virtual std::int32_t combatFaction() = 0;        // NPC+424 (read for category 5 only)
    virtual std::uint32_t combatFlags356() = 0;      // NPC+356 (read for category 5 only)
    // ---- Self calls.
    virtual bool combatSetAnimation(std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) = 0; // vt+0xa0
    // vt+0xa4 shoot (Character::shoot0x2f55d1 in the Character and NPC vtables;
    // PlayerTest overrides it). attack and switchCombatAnimation call it virtually.
    virtual bool combatShoot(float speed, bool pressed) = 0;
    virtual RetailCombatWeapon *combatWeaponOrNull() = 0; // vt+0xd8 getWeapon
    RetailCombatWeapon &combatWeapon();              // getWeapon() dereferenced: NULL throws
    virtual RetailCombatPoint combatPosition() = 0;  // vt+0x30
    virtual RetailCombatPoint combatFront() = 0;     // vt+0x3c
    virtual RetailCombatPoint combatRight() = 0;     // vt+0x38
    virtual RetailActorHeadingQuaternion combatRotation() = 0;                // sceneNode getRotation
    virtual void combatSetRotation(const RetailActorHeadingQuaternion &) = 0; // sceneNode setRotation
    virtual std::int32_t combatSpecificAnimation(std::int32_t) = 0;          // 0x2f1a31
    virtual bool combatIsPlayer() = 0;               // 0x2f1999
    virtual bool combatIsDead() = 0;                 // vt+0x54
    virtual void combatGoToIdle() = 0;               // 0x2f1cfd
    virtual void combatRunToLocation(const RetailCombatPoint &) = 0; // vt+0xd4
    virtual void combatRemoveCollisions() = 0;       // 0x2f2b69
    virtual void combatResetCollisions() = 0;        // 0x2f3091
    virtual void combatHide() = 0;                   // 0x2f31bd
    virtual void combatSetNpcHitByCar(bool) = 0;     // NPC::setHitByCar0x2fef75
    virtual void combatShadowSetVisible(bool) = 0;   // shadowNode setVisible
    // Unported Character vehicle transitions reached from switchMoveAnimation.
    virtual void combatHijacked() = 0;                       // 0x2f64b9
    virtual void combatPositionInVehicle(bool left) = 0;     // 0x2f4a79
    virtual void combatExitVehicle(bool left) = 0;           // 0x2f6001
    virtual void combatGetInVehicle(bool left) = 0;          // 0x2f390d
    virtual void combatCloseVehicleDoorFromInside(bool) = 0; // 0x2f1921
    virtual void combatThrowOutDriver(bool left) = 0;        // 0x2f4cf9
    virtual RetailCombatSeatVehicle &combatVehicle() = 0;    // Character+188 (dereferenced)
};

// The world the combat code calls.
class RetailCharacterCombatHost {
  public:
    virtual ~RetailCharacterCombatHost() = default;
    virtual std::int32_t combatRand48() = 0;                   // lrand48
    // SoundManager: unknown140 = true; playEx(id, 0, false, 1.0f, 0, true, 1.0f, 0); unknown140 = false.
    virtual void combatPlaySound(std::int32_t id) = 0;
    virtual std::uint32_t combatRealTime() = 0;                // device->getTimer()->getRealTime()
    // ---- Other objects (each a LevelObject identity).
    virtual std::int32_t objectCategory(RetailCombatObject) = 0;      // s_type[objectType]
    virtual RetailCombatPoint objectPosition(RetailCombatObject) = 0; // vt+0x30
    virtual std::int32_t objectAnimation(RetailCombatObject) = 0;     // Character+124
    virtual bool objectIsDead(RetailCombatObject) = 0;                // vt+0x54
    virtual std::uint32_t objectFlags4(RetailCombatObject) = 0;       // LevelObject+4
    virtual std::int32_t objectFaction(RetailCombatObject) = 0;       // NPC+424
    virtual void objectPunched(RetailCombatObject, std::int32_t animation, std::int32_t damage,
                               RetailCombatObject attacker) = 0;      // Character::punched0x2f6c45
    virtual void objectApplyDamage(RetailCombatObject, std::int32_t amount, RetailCombatObject source,
                                   bool flag) = 0;                    // vt+0x84
    virtual void objectShooted(RetailCombatObject, std::int32_t damage, RetailCombatObject source) = 0; // vt+0x9c
    // LevelObject::CastRay0x3179d5(source, ray, point&, normal&, hit&, false) on this Character.
    virtual bool castRay(RetailCombatObject self, const RetailCombatPoint &source, const RetailCombatPoint &ray,
                         RetailCombatPoint &point, RetailCombatPoint &normal, RetailCombatObject &hit) = 0;
    // PlayerTest::GetPlayer0x300dc9 reads (dereferenced: no Player throws).
    virtual RetailCombatObject playerObject() = 0;             // GetPlayer() as LevelObject (+4)
    virtual RetailCombatObject playerVehicle() = 0;            // GetPlayer()->getVehicle() (vt+0xbc)
    virtual std::int32_t playerUnknown372() = 0;               // PlayerTest+372
    virtual std::uint32_t playerFlags240() = 0;                // PlayerTest+240
    virtual void playerClearHitByCar() = 0;                    // lastHitVehicle = 0; unknown384[0] = 0
    // Factions::s_factions: the ONE application RetailFactions (the table RetailPlayerWorld::factions
    // borrows, initialised by the PlayerTest ctor). shoot's Factions::isFactionFriendly0x2fc009 call
    // (0x2f5ce0) reads it; a host returns that table, never a relation of its own (OG-181).
    virtual const RetailFactions &factions() = 0;
    virtual RetailCombatPoint cameraPosition() = 0;            // CameraManager::getPosition0x331ff1
    virtual RetailCombatPoint cameraLookAt() = 0;              // CameraManager::getLookAt0x332001
    virtual void hitWarning(std::int32_t index) = 0;           // CHudManager component168 timers[index] = 255
    virtual void controlUnlock() = 0;                          // ControlManager::unlock
    virtual void addNpcAi(RetailCombatObject npc, std::int32_t state) = 0;         // AIManager::addAI(NPC*)0x340455
    virtual void addVehicleAi(RetailCombatObject vehicle, std::int32_t state) = 0; // AIManager::addAI(Vehicle*)0x340305
    virtual void raiseNpcEvent(std::int32_t state, RetailCombatObject npc) = 0;    // EvNPC (16)
    virtual void raiseNpcDespawn(RetailCombatObject npc) = 0;                      // EvNPCDespawn (18)
    // ---- Blood splash scene (showBloodSplash0x2f30d5).
    virtual void *grabBloodSplash(std::int32_t pool) = 0;      // SceneNodeManager::grab(pool, 0, 0, 0)
    virtual void setMaterialFlag(void *node, std::uint32_t flag, bool value) = 0; // GS3DStuff::SetMaterialFlag
    virtual void addToRoot(void *node) = 0;                    // root scene node addChild
    virtual void setNodeVisible(void *node, bool) = 0;
    virtual void setNodePosition(void *node, const RetailCombatPoint &) = 0;
    virtual void updateNodeAbsolutePosition(void *node, bool) = 0;
    // The first animator's getTimelineCtrl(); when present: setLoop(false),
    // jumpTo(startTime), setScale(1.0f), callback = BloodSplashAnimCallback,
    // callbackData = node. Returns whether a controller exists.
    virtual bool restartBloodSplashTimeline(void *node) = 0;
};

// Character::s_bloodsplash, m_bloodSplash and s_fistsCombatSequence (ONE per
// application). b_isBloodOn is RetailCharacterGlobals::bloodOn.
struct RetailCharacterCombatGlobals {
    std::int32_t bloodSplashPool = -1; // s_bloodsplash (.data -1; loadBloodObjects0x2f18b5 sets it)
    void *bloodSplash = nullptr;       // m_bloodSplash
    std::array<std::int32_t, 7> fistsCombatSequence{}; // .bss; its producer is unported
};

struct RetailCharacterCombatContext {
    RetailCharacterCombat &self;
    RetailCharacterCombatHost &host;
    RetailCharacterGlobals &character;
    RetailCharacterCombatGlobals &globals;
};

bool retailCharacterShoot(RetailCharacterCombatContext, float speed, bool pressed); // 0x2f55d1
bool retailCharacterAttack(RetailCharacterCombatContext);          // 0x2f7415
bool retailCharacterKick(RetailCharacterCombatContext);            // 0x2f6fb9
bool retailCharacterPunch(RetailCharacterCombatContext);           // 0x2f710d
// Character::punch 0x2f710d's target filter on Character +260 (0x2f71b2..0x2f71dc, 0x2f73d0), shared by
// retailCharacterPunch and the CityPlayback player's punch (OG-447): NULL -> none; the Player (s_type 8) ->
// character unless PlayerTest +372 is set (none); any other target needs LevelObject +4 bit 2 (0x2f71cc, else
// none), then s_type 5 -> character (isTargetInRange, then punched), s_type 3 -> vehicle (applyDamage(5)),
// anything else -> none.
enum class RetailPunchTarget { none, character, vehicle };
RetailPunchTarget retailCharacterPunchTarget(RetailCharacterCombatHost &, RetailCombatObject target);
void retailCharacterGoToCombatIdle(RetailCharacterCombatContext);  // 0x2f2581
void retailCharacterReady(RetailCharacterCombatContext, float speed); // 0x2f26ad
void retailCharacterSwitchAnimation(RetailCharacterCombatContext); // 0x2f6af1
bool retailCharacterSwitchMoveAnimation(RetailCharacterCombatContext);   // 0x2f661d
bool retailCharacterSwitchCombatAnimation(RetailCharacterCombatContext); // 0x2f517d
void retailCharacterShowBloodSplash(RetailCharacterCombatContext, const RetailCombatPoint &position); // 0x2f30d5
bool retailCharacterIsFacingTarget(RetailCharacterCombatContext, RetailCombatObject); // 0x2f3b09
bool retailCharacterTurnTowardTarget(RetailCharacterCombatContext, RetailCombatObject, float step); // 0x2f3bd5
void retailCharacterTurnTowardTarget(RetailCharacterCombatContext, float step); // 0x2f3d19
bool retailCharacterIsTargetInRange(RetailCharacterCombatContext, float range, float degrees); // 0x2f3d41
void retailCharacterRunToTarget(RetailCharacterCombatContext, std::int32_t distance); // 0x2f39e1

// OG-415: Character::punched(int animation, int damage, LevelObject*) 0x2f6c45 over the victim as it reaches it, shared
// by RetailCharacter::punched and the CityPlayback melee AI's victims (the player and the fight opponents).
class RetailCharacterPunchedVictim {
  public:
    virtual ~RetailCharacterPunchedVictim() = default;
    virtual std::uint32_t movementFlags() = 0;                     // +236 (0x10000: no reaction)
    virtual void applyDamage(std::int32_t amount, RetailLevelObject *source, bool flag) = 0; // vt+0x84
    virtual bool isPlayer() = 0;                                   // Character::isPlayer 0x2f1999
    virtual std::int32_t lrand48() = 0;
    virtual std::int32_t driverBehavior() = 0;                     // +240 (read only for a non-player voice draw)
    virtual void setAnimation(std::int32_t id) = 0;                // vt+0xa0(id, 1.0f, false, false, false)
    virtual void playSound(std::int32_t id) = 0;                   // SoundManager playEx
    virtual std::int32_t tableCategory() = 0;                      // LevelObject::s_type[objectType]
    virtual void raiseNpcEvent8() = 0;                             // EvNPC(8) (category 5)
    virtual std::int32_t npcCategory428() = 0;                     // NPC +428 (category 5)
    virtual void raisePlayerEvent(std::int32_t category) = 0;      // EvPlayer (NPC +428 == 3)
    virtual bool lockTargetsSelf() = 0;                            // the player's Lock targets this Character
    virtual void activateLockBillboard() = 0;
};
void retailCharacterPunched(RetailCharacterPunchedVictim &, std::int32_t animation, std::int32_t damage,
                            RetailLevelObject *attacker); // 0x2f6c45

// OG-422: Character::shooted 0x2f6b31 over the Character it hits (RetailCharacter::shooted and the CityPlayback
// victims of an armed NPC share this one body, as retailCharacterPunched above). The order is the original's:
// isDying 0x2f15a1, isCurrentAnimation(164) (+0x7c == 0xa4), isDead vt+0x54, +236 bit 0x10000 (0x2f6b62); then
// applyDamage vt+0x84(amount, source, false) (0x2f6b7c); a non-player selects 162 when isDown, else lrand48 & 1 ?
// 85 : 84; the player plays sound 129 (0x2f6bd0); the Lock billboard when the player's Lock targets this Character.
class RetailCharacterShootedVictim {
  public:
    virtual ~RetailCharacterShootedVictim() = default;
    virtual bool isDying() = 0;                                    // 0x2f15a1: 86 or 175
    virtual std::int32_t currentAnimation() = 0;                   // +0x7c
    virtual bool isDead() = 0;                                     // vt+0x54
    virtual std::uint32_t movementFlags() = 0;                     // +236 (0x10000: no damage)
    virtual void applyDamage(std::int32_t amount, RetailLevelObject *source, bool flag) = 0; // vt+0x84
    virtual bool isPlayer() = 0;                                   // Character::isPlayer 0x2f1999
    virtual bool isDown() = 0;                                     // 0x2f1581
    virtual std::int32_t lrand48() = 0;
    virtual void setAnimation(std::int32_t id) = 0;                // vt+0xa0(id, 1.0f, false, false, false)
    virtual void playSound(std::int32_t id) = 0;                   // SoundManager playEx
    virtual bool lockTargetsSelf() = 0;                            // Lock::getInstance()->+4 == this
    virtual void activateLockBillboard() = 0;                      // Lock +8 billboard byte +0x1fc = 1
};
void retailCharacterShooted(RetailCharacterShootedVictim &, std::int32_t amount, RetailLevelObject *source); // 0x2f6b31

// OG-485: Character::hitByCar 0x2f6299 over the Character it runs on (RetailCharacter::hitByCar and CityRender's
// Characters, reached from ContactListener::Add's characterVehicle).
class RetailHitByCarVictim {
  public:
    virtual ~RetailHitByCarVictim() = default;
    virtual std::uint32_t movementFlags() = 0;                     // Character +236
    virtual bool isPlayer() = 0;                                   // Character::isPlayer 0x2f1999
    virtual std::int32_t maxHealth() = 0;                          // vt+0x4c getMaxHealth
    virtual void applyDamage(std::int32_t amount, bool bypass) = 0; // vt+0x84 (the source is the car)
    virtual std::int32_t health() = 0;                             // Character +220 (after the damage)
    virtual void setAnimation(std::int32_t id, float speed) = 0;   // vt+0xa0(id, speed, false, true, false)
    virtual void die() = 0;                                        // vt+0xa8 die(false)
    virtual void setNpcHitByCar() = 0;                             // NPC::setHitByCar(true) 0x2fef75
    virtual void setPlayerHitByCar() = 0;                          // GetPlayer() +384 = 1
    virtual void playSound(std::int32_t id) = 0;                   // SoundManager::playEx(id, ...)
    virtual std::int32_t lrand48() = 0;                            // the application lrand48 stream
};
void retailCharacterHitByCar(RetailHitByCarVictim &, std::int32_t direction, float speed); // 0x2f6299

// OG-489: Character::die(bool animate) 0x2f2d95 over its Character (RetailCharacter::die's body; CityRender's NPCs):
// the follow target (+264) cleared; a non-player the Lock targets clears the Lock (Lock::setTarget(NULL)); animate and
// none of 86, 162, 175, 24, 25, 17..21 current: 175 (86 with +236 0x08000000) and +236 |= 0x2000, else +236 |= 0x4000;
// showBloodPuddle at the shadow node's absolute position; the player's removeBloodPuddle; AchievementManager::recordDeath.
class RetailCharacterDieVictim {
  public:
    virtual ~RetailCharacterDieVictim() = default;
    virtual void clearFollow() = 0;                              // +264 (and its known word) cleared
    virtual bool isPlayer() = 0;                                 // Character::isPlayer 0x2f1999
    virtual bool lockTargetsSelf() = 0;                          // Lock::getInstance()->target == this
    virtual void clearLockTarget() = 0;                          // Lock::setTarget(NULL)
    virtual std::int32_t currentAnimation() = 0;                 // Character +124 (isCurrentAnimation)
    virtual std::uint32_t &movementFlags() = 0;                  // Character +236
    virtual void setAnimation(std::int32_t id) = 0;              // vt+0xa0(id, 1.0f, false, false, false)
    virtual RetailActorHeadingPoint shadowAbsolutePosition() = 0; // shadowNode vt+0xb8
    virtual void showBloodPuddle(const RetailActorHeadingPoint &) = 0; // Character::showBloodPuddle 0x2f2cd9
    virtual void removeBloodPuddle() = 0;                        // Character::removeBloodPuddle 0x2f172d
    virtual void recordDeath() = 0;                              // AchievementManager::recordDeath 0x345ba5
};
void retailCharacterDie(RetailCharacterDieVictim &, bool animate); // 0x2f2d95

// Character::positionInVehicle 0x2f4a79's arithmetic (OG-318; checked against the original under unicorn on the
// Player, tests/world_host_player_script_seat.inc, and on an NPC, tests/world_host_npc_combat_binding_seat.inc).
// OG-326: the one definition of the seat rotation / position: the K07 Player body (RetailWorldPlayerScript::
// positionInVehicle), the K19 NPC body (RetailWorldNpcCombatBindings::positionInVehicle) and Character::
// initInVehicle 0x2f48b1 (the same GOT +0x33c8 / +0x4130 / +0x4964 rotation, the left door and 111 / 11, 118 / 21).
// 0x2f4c70..0x2f4cb4 (left == false only): quaternion = the Vehicle absolute transformation (CMatrix4 copy,
// quaternion::operator=), then quaternion::set(0, 0, 1.5707964f) * it.
std::array<float, 4> retailCharacterSeatRotation(const std::array<float, 16> &vehicleAbsolute);
// 0x2f4ab2..0x2f4b7c / 0x2f4bd4..0x2f4c6e: side = isLowVehicle ? 111 : 118, ahead = isLowVehicle ? 11 : 21;
// the right side negates GetRight (`adds rN, rN, #0x80000000`); position = (side * right + door) + ahead * front.
std::array<float, 3> retailCharacterSeatPosition(bool left, bool lowVehicle, const std::array<float, 3> &door,
                                                 const std::array<float, 3> &right, const std::array<float, 3> &front);

// OG-614: the Character words Character::updateAnimation(float) 0x2f3489 reads and writes, for the one body
// (retailCharacterUpdateAnimation below). The world session's Characters (world_host_npc.cpp: the NPC and the Player
// through RetailCharacter + RetailActorAnimationBinding) and CityRender's player each supply one.
class RetailCharacterAnimationHost {
  public:
    virtual ~RetailCharacterAnimationHost() = default;
    // Character +0x7c.. (animation, start, end, cursor, rate, +148 loop / +149 root motion / +150 directional,
    // cache +0x44..+0x4c, +156): the live clock, advanced in place.
    virtual RetailAnimationClock &animationClock() = 0;
    // AnimationInfo +168 (the animated root, bound by UID) is not NULL (0x2f349a).
    virtual bool animationRootBound() = 0;
    // The bound root's local-translation channel of `animation` (the clip the timeline names; read only when the
    // clock holds an animation other than -1).
    virtual const CityAnimationChannel &animationRootChannel(std::int32_t animation) = 0;
    // The animator AnimationInfo +164 holds (vt+0x10 at 0x2f3504 / 0x2f36b2 / 0x2f3720). NULL: the root channel alone
    // is sampled (ROOT_MOTION.md; no animator period).
    virtual RetailAnimationPoseEvaluator *animationPose() = 0;
    // +180 collisionBody is not NULL (0x2f35b4).
    virtual bool animationBodyPresent() = 0;
    // sceneNode (+16) vt+0x38 getAbsoluteTransformation (0x2f35de), column-major. Read only on the velocity path;
    // a host without a scene node throws the original NULL dereference.
    virtual std::array<float, 16> animationAbsoluteTransformation() = 0;
    // OG-618: Character +0x38 / +0x3c (RetailCharacter::facing X / Y), the stored direction the +150 directional branch
    // reads at 0x2f3784 / 0x2f378c. Read only on that branch (advance > 0, +149, +150), whether +180 is there or not.
    virtual std::array<float, 2> animationStoredDirection() = 0;
    // 0x2f35d2..0x2f35dc / 0x2f37cc..0x2f37d6: b2Body::WakeUp (flags &= ~8, sleepTime +0x8c = 0).
    virtual void wakeAnimationBody() = 0;
    // 0x2f3656 / 0x2f3658 (0x2f37e0 / 0x2f37dc on the +150 branch): b2Body linearVelocity +0x40 / +0x44 (m/s).
    virtual void setAnimationBodyVelocity(float x, float y) = 0;
    // 0x2f3670..0x2f3678: Character +156 = the root's local Z after the evaluation.
    virtual void setAnimationRootHeight(float z) = 0;
    // 0x2f367a..0x2f368a: the root's vt+0xb4 setPosition (the step's visual root translation: 0, 0, 0).
    virtual void setAnimationRootPosition(const std::array<float, 3> &position) = 0;
};

// OG-614: Character::updateAnimation(float) 0x2f3489, the one body (verified statement by statement against
// llvm-objdump --mcpu=arm1136jf-s, port/build/reviews/OG-614/arm/):
//   0x2f349a: AnimationInfo +168 NULL -> return true (0x2f3748), nothing else read.
//   0x2f34a6: animation (+0x7c) -1 -> return true.
//   0x2f34b4..0x2f34ce: advance = elapsed * rate (+0x90); last = isAnimationLastFrame(advance); cursor += advance.
//   0x2f34d8..0x2f3572 (not last) / 0x2f369c..0x2f3746 (last: end - 1, a loop's start and head): the animator samples
//   the root, displacement += (root - cache) * 0.001f per segment (advanceRetailAnimation, ROOT_MOTION.md).
//   0x2f357a: advance > 0, 0x2f3584 +149 root motion, 0x2f359a +150 directional (below), 0x2f35b4 +180 body: the
//   velocity path.
//   0x2f35b6..0x2f35dc: inverse = 1 / (elapsed * 0.0001f); dX * inverse != 0 or dY * inverse != 0 -> WakeUp.
//   0x2f35de..0x2f3658: m = sceneNode vt+0x38; velocity = ((dX m0 + dY m4 + dZ m8) / (elapsed * 0.0001f),
//   (dX m1 + dY m5 + dZ m9) / (elapsed * 0.0001f)) into +0x40 / +0x44.
//   OG-618, 0x2f374c..0x2f37f0 (+150 set): length = (float)sqrt((double)((dX dX + dY dY) + dZ dZ)); vx = (length *
//   +0x38) * inverse, vy = (length * +0x3c) * inverse, inverse = 1.0f / (elapsed * 0.0001f) (the stored direction,
//   host.animationStoredDirection, read before the +180 test at 0x2f37a6). +180 NULL: nothing written. vx != 0 or
//   vy != 0 (0x2f37c4 / 0x2f37e8): WakeUp (0x2f37cc..0x2f37d6); then +0x44 = vy, +0x40 = vx (0x2f37dc / 0x2f37e0).
//   No scene-node read on this branch.
//   0x2f365a..0x2f3668: cache = the sampled root; 0x2f3670..0x2f3678: +156 = the root's Z;
//   0x2f367a..0x2f368a: root->setPosition(0, 0, 0). Returns `last`.
// Every call is through `host`; the body keeps no state of its own.
bool retailCharacterUpdateAnimation(RetailCharacterAnimationHost &host, float elapsed);

// OG-614: a canonical Character (RetailCharacter, its AnimationInfo `binding` and +180 `body`) as the host of that body:
// the world session's NPC and Player (world_host_npc.cpp retailCharacterUpdateAnimation(RetailCharacter &, ...)).
// `binding` must drive `character`'s clock (checked). `pose`: the animator +164 holds (NULL: root channel only).
class RetailCharacterBoundAnimation final : public RetailCharacterAnimationHost {
  public:
    RetailCharacterBoundAnimation(RetailCharacter &character, RetailActorAnimationBinding &binding,
                                  RetailAnimationPoseEvaluator *pose, b2Body *body);
    RetailAnimationClock &animationClock() override;
    bool animationRootBound() override;
    const CityAnimationChannel &animationRootChannel(std::int32_t animation) override;
    RetailAnimationPoseEvaluator *animationPose() override;
    bool animationBodyPresent() override;
    std::array<float, 16> animationAbsoluteTransformation() override;
    std::array<float, 2> animationStoredDirection() override; // character.facing X / Y
    void wakeAnimationBody() override;
    void setAnimationBodyVelocity(float x, float y) override;
    void setAnimationRootHeight(float z) override;
    void setAnimationRootPosition(const std::array<float, 3> &position) override;

  private:
    RetailCharacter &character;
    RetailActorAnimationBinding &binding;
    RetailAnimationPoseEvaluator *pose;
    b2Body *body;
    RetailActorSceneNode *root;
};
