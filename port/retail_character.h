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
#include "retail_level_object.h"
#include "retail_random_position.h"

#include <cstdint>
#include <memory>
#include <optional>

class RetailCharacter;

// Original Character statics plus the PhysicAttributes material constant that
// Update reads. ONE application-owned instance shared by every Character.
struct RetailCharacterGlobals {
    bool bloodOn = true;                // Character::b_isBloodOn (.data 1)
    std::int32_t bloodPuddlePool = -1;  // Character::s_bloodpuddle (.data -1);
                                        // loadBloodObjects0x2f18b5 sets it (unported).
    // PhysicAttributes::MATERIAL_TYPE_DEATH_WATER (.data 7). LoadArrays reads it
    // from the navigation file: CityNavigation::materialBuffers[deathWater].
    std::int32_t deathWaterBuffer = 7;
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

class RetailCharacter : public RetailLevelObject {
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
    virtual void die(bool animate);                                       // 0xa8 0x2f2d95
    virtual void setVehicle(std::shared_ptr<RetailCharacterVehicle>);     // 0xb8 0x2f14ad
    virtual std::shared_ptr<RetailCharacterVehicle> getVehicle();         // 0xbc 0x2f1459
    // 0xd0 / 0xd4: Character base bodies 0x2f400d / 0x2f3fa5 are reached only
    // through the Player wrappers (RetailDirectPlayerController::walkTo/runTo);
    // NPC overrides them (0x2fd7c5 / 0x2fd789). Required, no default.
    virtual void walkToLocation(const RetailActorHeadingPoint &) = 0;
    virtual void runToLocation(const RetailActorHeadingPoint &) = 0;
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
    // Character base bodies that derived overrides reach directly (OG-112 NPC).
    void setDestination(const RetailActorHeadingPoint &, std::int32_t limit); // 0x2f2105
    void characterWalkToLocation(const RetailActorHeadingPoint &);            // 0x2f400d
    void characterRunToLocation(const RetailActorHeadingPoint &);             // 0x2f3fa5
    void characterStop();                             // 0x2f1d3d (LevelObject::Stop is empty)
    void startTurn(float speed);                      // 0x2f1781
    // 0x2f2135 over the existing three-output retailCanGoToPoint (STEERING.md).
    void checkDestination();
    bool hasAnimationBinding() const { return animation != nullptr; } // AnimationInfo +164 bound

    // ---- Producer boundaries (record a genuine producer's result; create nothing).
    // bindAnimation0x2f23fd result: the existing binding constructed over THIS
    // Character's movementState().animation/movementFlags, and its shadow.
    void attachAnimation(RetailActorAnimationBinding &, RetailActorSceneNode &shadow);
    // initPhysic0x2f4465 result: PhysicAttributes plus the initialized body.
    void adoptCharacterPhysics(std::unique_ptr<RetailCharacterPhysics>);
    void recordBloodPuddle(RetailActorScene *puddle) { bloodPuddle = puddle; }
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
    std::optional<std::int32_t> driverBehaviorValue() const { return driverBehavior; } // +240

    // ---- State.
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
    std::int32_t context212 = 0, maximumHealth = 100, currentHealth = 100;
    std::int32_t punchIndex = 0, kickIndex = 5;
    std::optional<std::int32_t> driverBehavior;  // +240; not written by the ctor.
    std::optional<std::int32_t> spawnType;       // +268; not written by the ctor.
    bool exitPending = false;                    // +256 (unknown256)
};
