#pragma once

// Canonical NPC (OG-112): original NPC.cpp layered on the OG-111
// RetailCharacter. It composes the existing verified components (Character,
// retail_npc_path waypoint dispatch, retail_steering through
// Character::CheckDestination, the height controller's GetHeight, the GOM type
// counts, the scene pools and LevelObject showHighlight). AI controllers,
// events and every other unported callee are required interfaces that name
// their original addresses; none has a default. See NPC.md.

#include "retail_character.h"
#include "retail_game_object_manager.h"
#include "retail_npc_path.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

class RetailNpc;

// PhysicAttributes::MATERIAL_TYPE_CLIFF (.data 5, read through GOT+0x2058 at
// 0x2fff56). Like MATERIAL_TYPE_DEATH_WATER it is a navigation buffer id that
// LoadArrays may rewrite. ONE application-owned instance shared by every NPC.
struct RetailNpcGlobals {
    std::int32_t cliffBuffer = 5;
};

// Vehicle as the NPC reads it (owned by OG-108). Every operation is the named
// original read or call; a RetailVehicle must implement it with its genuine
// state. The base keeps the Character operations (setDriver, door, frames).
class RetailNpcVehicle : public RetailCharacterVehicle {
  public:
    using Point = RetailActorHeadingPoint;
    virtual bool isEnabled() = 0;              // LevelObject::isEnabled0x31683d
    virtual bool explosionFlag() = 0;          // Vehicle byte +421 (0x1a5)
    virtual bool explosionFinished() = 0;      // Vehicle byte +901 (0x385)
    virtual float getSpeed() = 0;              // vehicle vt+0x58 GetSpeed
    virtual const void *leftDoor() = 0;        // Vehicle+316 identity
    virtual const void *rightDoor() = 0;       // Vehicle+320 identity
    virtual Point doorAbsolutePosition(const void *door) = 0; // door vt+0xb8
    virtual const void *nearestDoorDummy(const Point &) = 0;  // getNearestDoorDummy0x30b22d
    // getCollisionRect0x30ae3d(corners, margin) over four corners that the
    // caller pre-zeroes (0x2fde70); the result is the corners after the call.
    virtual std::array<Point, 4> collisionRect(float margin) = 0;
    virtual Point wheelPosition(std::size_t wheel) = 0;               // +512 + 12*wheel
    virtual void setWheelGroundHeight(std::size_t wheel, float z) = 0; // +656 + 4*wheel
    // The same physical Vehicle as its LevelObject base (Vehicle derives from
    // LevelObject): the identity passed as a damage source / target.
    virtual RetailLevelObject &levelObject() = 0;
};

// Required unported owners. Each call resolves the genuine current owner. The
// RetailCharacterHost (events, GetPlayer, cinematic, sounds) is shared.
class RetailNpcHost {
  public:
    virtual ~RetailNpcHost() = default;
    // ---- AI (OG-113: AIManager, controllers, detection, combat).
    virtual void detect(RetailNpc &) = 0;                                // NPC::_detect0x2ff181
    virtual void attackTarget(RetailNpc &, const std::shared_ptr<RetailTargetEntity> &) = 0; // 0x2fe339
    virtual bool attackCurrentTarget(RetailNpc &) = 0;                   // NPC::attackTarget()0x2ff5d1
    virtual void triggerCombatSFX(std::int32_t type) = 0;                // static 0x2fe615
    virtual void removeAI(RetailNpc &) = 0;                              // AIManager::removeAI0x3407e5
    // ---- Unported Character operations.
    virtual bool isTargetInRange(RetailNpc &, float range, float cone) = 0; // 0x2f3d41
    virtual bool updateAnimation(RetailNpc &, float elapsed) = 0;        // 0x2f3489
    virtual void switchAnimation(RetailNpc &) = 0;                       // 0x2f6af1
    virtual void goToCombatIdle(RetailNpc &) = 0;                        // 0x2f2581
    // NPC::UpdateSceneNode0x2fd801 = Character::updatePosition0x2f42cd(GetRotation()).
    virtual void updateSceneNode(RetailNpc &) = 0;
    virtual void enterVehicle(RetailNpc &, bool left, bool a, bool b) = 0; // 0x2f50c9
    virtual void getOutOfVehicle(RetailNpc &, bool a, bool b) = 0;       // 0x2f4ead
    // NPC::die0x2ff01d (events, weapon drop, cash). It begins with
    // Character::die, which the implementation reaches as npc.RetailCharacter::die.
    virtual void die(RetailNpc &, bool animate) = 0;
    // Character::initPhysic0x2f4465; the producer records its result through
    // RetailCharacter::adoptCharacterPhysics.
    virtual void initPhysic(RetailNpc &) = 0;
    // ---- Load tail / scene (pool 255): bindAnimation0x2f23fd("Bip01-node",
    // AnimationInfo at +164, NULL) records through attachAnimation and
    // attachSkinMesh; getSceneNodeFromUID0x273021 returns an identity.
    virtual void bindAnimation(RetailNpc &) = 0;
    virtual const void *sceneNodeFromUID(RetailActorScene &, const char *uid) = 0;
    virtual void setColor(RetailActorScene &, std::uint32_t argb, std::int32_t type) = 0; // 0x2ded05
    // NPC::setupSceneNode0x2fd8bd, reached by SceneNodeManager::manage.
    virtual void setupSceneNode(RetailNpc &, int poolID, RetailActorScene &, int count, void **parameters) = 0;
    // ---- Rendering helpers.
    virtual void setMaterialType(RetailActorScene &, std::int32_t type) = 0;               // 0x2dc0a5
    virtual void setAlpha(RetailActorScene &, std::uint8_t alpha, std::int32_t color) = 0; // 0x2df34d
    virtual void forceDespawn(RetailNpc &) = 0;                                            // 0x2db721
    // ---- ScriptManager.
    virtual void displayOnMinimap(RetailNpc &, bool shown, bool flag) = 0; // 0x33e975
    virtual void taggedKilled() = 0;                                       // 0x33cfed
    // ---- Weapons (Weapon is a GOM-owned LevelObject).
    virtual RetailWeapon *createWeapon(std::int32_t type) = 0;    // WeaponManager::createWeapon0x33172d
    virtual void removeAndDestroy(RetailWeapon &) = 0;             // s_gom vt+0xc RemoveAndDestroy
    virtual std::int32_t weaponCategory(RetailWeapon &) = 0;       // s_type[weapon->getObjectType()]
    // ---- Misc.
    virtual void recordRanOverPed() = 0;                           // AchievementManager0x345a49
    // PhysicAttributes::GetNextRandomPos0x31cf75 provider of THIS NPC's
    // PhysicAttributes (the existing RetailRandomPosition component).
    virtual RetailNpcRandomPosition &randomPosition(RetailNpc &) = 0;
    virtual float targetSpeed(RetailTargetEntity &) = 0;           // LevelObject vt+0x58 GetSpeed
    virtual bool targetVehicleHasDriver(RetailTargetEntity &) = 0; // category 3: Vehicle+696 != NULL
};

// Borrowed NPC owners; all required and outliving every NPC.
struct RetailNpcWorld {
    RetailCharacterWorld &character;
    RetailNpcGlobals &globals;
    RetailNpcHost &host;
};

class RetailNpc : public RetailCharacter {
  public:
    using Point = RetailActorHeadingPoint;
    explicit RetailNpc(RetailNpcWorld &); // NPC(int)0x2fe3c9
    // D2 0x2fdb79: RemoveAndDestroy(weapon) when present, weapon = NULL, then
    // NPC::clean (virtual dispatch resolves to NPC in the original D2), then
    // Character D2.
    ~RetailNpc() override;

    // NPC::Load0x2fdcfd with the record of Structs::NPC::Read0x3153a5. The
    // factory is CGameFactory::getInstance (GOT+0x1070), not an argument.
    void load(RetailNpcRecord, RetailLevelObjectFactory &gameFactory);

    // ---- LevelObject / Character slot overrides (NPC vtable).
    void warmUp() override;                                           // 0x14 0x2fe395
    void setupSceneNode(int, RetailActorScene &, int, void **) override; // 0x08 host 0x2fd8bd
    // Unported NPC overrides reject instead of silently running the base.
    RetailActorScene *grabSceneNode(std::int32_t, void ***) override; // 0x00 0x2fd949
    void dropSceneNode() override;                                    // 0x04 0x2fdbc5
    void onDespawn() override;                                        // 0x1c 0x2fee69
    void disable() override;                                          // 0x78 0x2fec29
    Point getPosition() override;                                     // 0x30 0x2fd70d
    void update(std::int32_t elapsed) override;                       // 0x6c 0x2ffe0d
    virtual void stop();                                              // 0x70 0x2fd821
    void enable() override;                                           // 0x74 0x2fda85
    void init() override;                                             // 0x7c 0x2fdaad
    void clean() override;                                            // 0x80 0x2fd869
    void applyDamage(std::int32_t, RetailLevelObject *, bool) override; // 0x84 0x2fed91
    void die(bool animate) override;                                  // 0xa8 host 0x2ff01d
    void walkToLocation(const Point &) override;                      // 0xd0 0x2fd7c5
    void runToLocation(const Point &) override;                       // 0xd4 0x2fd789
    RetailWeapon *getWeapon() override { return weapon; }             // 0xd8 0x2fd441
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override; // 0xdc 0x3009d1
    virtual void goToVehicle(const std::shared_ptr<RetailNpcVehicle> &, bool left, bool run, bool force,
                             bool flag);                              // 0xe0 0x2fe169
    std::int32_t npcCategory428() override;                           // NPC word 428
    void setNpcHitByCar(bool) override;                               // 0x2fef75
    void setPlayerHitByCar() override;                                // Player-only: rejects.

    // ---- NPC operations.
    void updateCarPosIfUnderWheel(); // 0x2fe785
    bool isUnderCar();               // 0x2fde51
    bool isOutsideSearchRadius();    // 0x2fd565
    bool isCop();                    // 0x2fd635
    void notifyAttacked(RetailLevelObject *source); // 0x2fed45
    void goToLocation(const Point &);               // 0x2fd479
    void goToNextPoint(bool repeat);                // 0x2fe085 (retail_npc_path)
    void setPathToFollow(const RetailNpcPath *);    // 0x2fd539
    void loopPathToFollow(bool);                    // 0x2fd511
    void wait(std::int32_t duration);               // 0x2fd735
    void switchAnim();                              // 0x2fd995
    void tagForKill(bool);                          // 0x2fd661
    void setWeapon(std::int32_t type);              // SetWeapon0x2fda11
    void updateSceneNode() { npcOwners.host.updateSceneNode(*this); } // 0x2fd801

    // ---- Producer boundaries (record a genuine producer's result).
    // ContactListener's Character+196 (lastHitVehicle) write.
    void setLastHitVehicle(const std::shared_ptr<RetailNpcVehicle> &);
    // AI writes of NPC+320 (the vehicle to avoid / pursue).
    void setAvoidVehicle(const std::shared_ptr<RetailNpcVehicle> &);
    // Character+192 entryDoor (goToVehicle / Character vehicle transitions).
    void setEntryDoor(const void *door) { entryDoor = door; }
    // bindAnimation's skin node (Character+172): the producer's actual node.
    void attachSkinMesh(RetailActorSceneNode &node) { skinMesh = &node; }
    // AI/controller writes of the NPC words (AIManager and the controllers are
    // the original's friends and write them directly).
    std::uint32_t &flags356Word() { return flags356; }
    void setSearchOrigin(const Point &p) { searchOrigin = p; }
    void setSearchRadiusSquared(float v) { searchRadiusSquared = v; }
    void setCategory428(std::int32_t v) { category428 = v; }
    void setWeaponType(std::int32_t v) { weaponType = v; } // Load's +392 word
    void setUnknown412(std::int32_t v) { unknown412 = v; }
    void setAttackState452(bool v) { attackState452 = v; }
    void setCleanTimer(std::int32_t v) { cleanTimer = v; }
    void setUnknown448(std::int32_t v) { unknown448 = v; }
    void setWaitState(std::int32_t duration, std::int32_t elapsed) { waitDuration = duration, waitElapsed = elapsed; }

    // ---- State.
    std::uint32_t flags356Value() const { return flags356; }
    const RetailNpcPathState &pathState() const { return path; }
    std::shared_ptr<RetailNpcVehicle> lastHitVehicle() const;
    std::shared_ptr<RetailNpcVehicle> avoidVehicle() const;
    const void *entryDoorIdentity() const { return entryDoor; }
    float shadowHeight() const { return shadowBaseHeight; }
    std::int32_t unknown448Value() const { return unknown448; }
    std::int32_t waitDurationValue() const { return waitDuration; }
    std::int32_t waitElapsedValue() const { return waitElapsed; }
    std::optional<std::int32_t> cleanTimerValue() const { return cleanTimer; }
    std::optional<std::int32_t> weaponTypeValue() const { return weaponType; }
    const void *leftHandNode() const { return leftHand; }
    const void *rightHandNode() const { return rightHand; }
    float searchRadiusSquaredValue() const { return searchRadiusSquared; }
    // OG-113 AI controller reads: GuardController runs to NPC+360 and
    // restores NPC+372 read as a quaternion (+372..+384, W = searchRadiusScale).
    Point searchOriginValue() const { return searchOrigin; }
    std::array<float, 4> rotation372() const { return {unknown372[0], unknown372[1], unknown372[2], searchRadiusScale}; }
    // Load-written words: cash +416, faction +424, +404, +408, +412.
    struct LoadedWords {
        std::optional<std::int32_t> cashDrop, faction, unknown404, unknown408, unknown412;
    };
    LoadedWords loadedWords() const { return {cashDrop, faction, unknown404, unknown408, unknown412}; }

  protected:
    RetailNpcWorld &npcWorld() const { return npcOwners; }

  private:
    struct PathHost;
    std::int32_t requireCategory428();
    std::shared_ptr<RetailNpcVehicle> npcVehicle(const std::shared_ptr<RetailCharacterVehicle> &) const;
    b2Body &requireBody();

    RetailNpcWorld &npcOwners;
    std::unique_ptr<PathHost> pathHost;
    // Character fields that only derived owners use (Character(int)0x2f3231
    // stores 0 for each).
    float shadowBaseHeight = 0;                     // Character+160
    const void *entryDoor = nullptr;                // Character+192
    std::weak_ptr<RetailNpcVehicle> lastHit;        // Character+196
    bool lastHitKnown = false;
    RetailActorSceneNode *skinMesh = nullptr;       // Character+172
    // NPC fields (offsets are evidence only).
    Point unknown296{};                             // +296, zeroed every Update
    RetailWeapon *weapon = nullptr;                 // +308 (GOM-owned weapon object)
    const void *leftHand = nullptr, *rightHand = nullptr; // +324/+328, unwritten by the ctor
    std::weak_ptr<RetailNpcVehicle> avoid;          // +320
    bool avoidKnown = false;
    RetailNpcPathState path;                        // +332/+336/+440/+444
    std::int32_t unknown340 = 0, unknown344 = 0;
    std::int32_t waitDuration = 0, waitElapsed = -1; // +348/+352
    std::uint32_t flags356 = 0;
    Point searchOrigin{}, unknown372{};             // +360/+372
    float searchRadiusScale = 1.f, searchRadiusSquared = 0.f; // +384/+388
    std::optional<std::int32_t> weaponType;         // +392
    std::int32_t unknown396 = 0, unknown400 = 0;
    std::optional<std::int32_t> unknown404, unknown408, unknown412, cashDrop, cleanTimer, faction;
    std::optional<std::int32_t> category428;        // +428
    float unknown432 = 10.f;
    bool unknown436 = true;
    std::int32_t unknown448 = 0;
    bool attackState452 = false;
};
