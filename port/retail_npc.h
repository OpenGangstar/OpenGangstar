#pragma once

// Canonical NPC (OG-112): original NPC.cpp layered on the OG-111
// RetailCharacter. It composes the existing verified components (Character,
// retail_npc_path waypoint dispatch, retail_steering through
// Character::CheckDestination, the height controller's GetHeight, the GOM type
// counts, the scene pools and LevelObject showHighlight). AI controllers,
// events and every other unported callee are required interfaces that name
// their original addresses; none has a default. See NPC.md.

#include "retail_character.h"
#include "retail_contacts.h"
#include "retail_game_object_manager.h"
#include "retail_npc_path.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class RetailNpc;

// OG-489: NPC::isCop 0x2fd635 over a GetMetatype (48, 49, 111, 161, 162) and NPC::SetTarget 0x3009d1's alert line of a
// cop's first target: lrand48() % 5 (0x300a72): 2 -> 79, 4 -> 64, 0 -> 97; 1 and 3 (and any other value): none (-1).
// One definition for RetailNpc (isCop, setTarget) and CityRender's SpawnPoint pedestrians (city_view.cpp).
bool retailNpcIsCopMetatype(std::int32_t metatype);
std::int32_t retailNpcCopAlertSound(std::int32_t draw);

// PhysicAttributes::MATERIAL_TYPE_CLIFF (.data 5, read through GOT+0x2058 at
// 0x2fff56): a navigation buffer id that LoadArrays rewrites (the world session's
// runtime table, retail_physic_material_types.h). ONE application-owned instance
// shared by every NPC.
// OG-157: the AnimationInfo that NPC::setupSceneNode0x2fd8bd binds into a
// pooled scene's parameter words 0..3 (bindAnimation over that node). The
// existing RetailActorAnimationBinding requires a live clock and flags word;
// the original AnimationInfo has none, so the record carries its own.
// NPC::grabSceneNode0x2fd949 (OG-161) copies the words into the grabbing NPC
// and rebinds the binding to that NPC's clock and movement flags (the
// original's per-NPC AnimationInfo +164); NPC::dropSceneNode0x2fdbc5 returns
// it to this record's dormant clock and flags. Parameter word 0 holds this record's
// binding in place of the animator pointer: the animator itself is retained
// by the scene's bound list exactly as the original's dropped local reference.
struct RetailNpcPooledAnimation {
    std::unique_ptr<RetailActorAnimationSceneHost> scene;
    RetailAnimationClock clock{};
    std::uint32_t flags = 0;
    std::unique_ptr<RetailActorAnimationBinding> binding; // destroyed before `scene`
};

struct RetailNpcGlobals {
    const RetailPhysicMaterialTypes *materialTypes = &retailPhysicMaterialTypeDefaults(); // MATERIAL_TYPE_CLIFF
    // Every pooled AnimationInfo bound by NPC::setupSceneNode (one per pool node).
    std::vector<std::unique_ptr<RetailNpcPooledAnimation>> pooledAnimations;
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

// OG-560: the NPC's walk to a car door and its arrival there, as one body for every NPC owner (the canonical RetailNpc
// below; CityRender's SpawnPoint MeleeNpc is the open follow-up, WANTED.md "OG-532"). The rows are the NPC words and
// self calls these bodies read, in the original's order (llvm-objdump --mcpu=arm1136jf-s, port/build/reviews/OG-560/arm):
//
//   NPC::goToVehicle(Vehicle*, bool left, bool run, bool force, bool flag) 0x2fe169   retailNpcGoToVehicle
//   NPC::Update 0x300178..0x300204 (the +356 0x800 / 0x2000 re-walk)                  retailNpcReapproachVehicle
//   NPC::Update 0x300560.. at the destination (the 0x800 / 0x2000 arrival:            retailNpcArriveAtVehicle
//       Character::enterVehicle 0x2f50c9 at the nearest door)
//
// CopController's arrest of a seated player (CopController.cpp 143 / 225, 0x341139 / 0x341381) is
// goToVehicle(playerVehicle, true, true, false, true): the run to the left door with +356 |= 0x2002, then at the door
// (speed <= 10) enterVehicle(the nearest door is the left one, false, true), whose door-open clip (22 / 23) ends in
// Character::switchMoveAnimation's throwOutDriver 0x2f4cf9 (retail_character.cpp, retail_character_vehicle.h). Offsets
// are evidence only. A row the original reaches with a NULL it dereferences must throw.
class RetailNpcVehicleApproach {
  public:
    using Point = RetailActorHeadingPoint;
    virtual ~RetailNpcVehicleApproach() = default;
    virtual bool isDead() = 0;                                     // vt+0x54 Character::isDead
    virtual std::uint32_t &flags356() = 0;                         // +356
    // Character +188 as the NPC's Vehicle (re-read at every call; NULL stays NULL).
    virtual std::shared_ptr<RetailNpcVehicle> vehicle() = 0;
    virtual bool vehicleIs(const std::shared_ptr<RetailNpcVehicle> &) = 0; // the raw +188 == argument compare
    virtual void setVehicle(const std::shared_ptr<RetailNpcVehicle> &) = 0; // vt+0xb8 setVehicle
    virtual void clearVehicleField() = 0;                          // raw +188 = 0 (NPC::Update 0x30018e / 0x3001d0)
    virtual const void *entryDoor() = 0;                           // Character +192
    virtual void setEntryDoor(const void *door) = 0;               // +192 store
    virtual void setDestination(const Point &, std::int32_t limit) = 0; // Character::setDestination 0x2f2105
    virtual Point adjustedDestination() = 0;                       // Character +104 (copied to the stack)
    virtual void runToLocation(const Point &) = 0;                 // Character::runToLocation 0x2f3fa5 (bl)
    virtual void walkToLocation(const Point &) = 0;                // Character::walkToLocation 0x2f400d (bl)
    virtual Point position() = 0;                                  // vt+0x30 GetPosition
    virtual void setPosition(const Point &) = 0;                   // vt+0x40 SetPosition
    // vt+0xe0 goToVehicle (NPC::goToVehicle for an NPC: the re-walk dispatches through the vtable).
    virtual void goToVehicle(const std::shared_ptr<RetailNpcVehicle> &, bool left, bool run, bool force, bool flag) = 0;
    virtual void enterVehicle(bool left, bool getIn, bool waitForDoor) = 0; // Character::enterVehicle 0x2f50c9
};

// 0x2fe169: isDead returns; +356 &= 0xffffbfe0, |= run ? 2 : 1; force: |= 0x800, &= ~0x2000; flag: |= 0x2000; the
// vehicle already +188, or NULL, returns; setVehicle(vehicle); door = +188's left (+316) or right (+320) dummy, +192 =
// door; setDestination(door absolute position (door vt+0xb8), 100); run: runToLocation(+104), else walkToLocation(+104).
// +188 NULL after setVehicle (the original's NULL dereference) throws.
void retailNpcGoToVehicle(RetailNpcVehicleApproach &, const std::shared_ptr<RetailNpcVehicle> &vehicle, bool left,
                          bool run, bool force, bool flag);
// 0x300178: +356 & 0x800: +188 set: +188 = 0, vt+0xe0 goToVehicle(it, +192 == its left door, +356 & 2, true, false);
// +188 NULL: +356 &= ~0x800. Then (+356 re-read) & 0x2000 the same with (…, false, true) and ~0x2000.
void retailNpcReapproachVehicle(RetailNpcVehicleApproach &);
// NPC::Update's arrival at the destination after +356 &= ~3 and Stop: +356 & 0x800 first, else & 0x2000. 0x800: +188
// set, not exploding (+421) and not exploded (+901): speed <= 10: +188 re-read set: door = getNearestDoorDummy(
// GetPosition()), SetPosition(door x, door y (a second door read), GetPosition() z), enterVehicle(door == the +188
// re-read's left door, true, false); faster with +188 still set keeps 0x800; otherwise 0x800 is cleared. 0x2000: the
// same arrival without the explosion test and with enterVehicle(…, false, true), a NULL +188 clearing it. Returns false
// when neither bit is set (the caller's +356 |= 0x4000, EvNPC 1 and startTurn(8) branch); true otherwise.
bool retailNpcArriveAtVehicle(RetailNpcVehicleApproach &);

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
    // ---- OG-157: the scene of the now-native pool-255 Load tail and
    // NPC::setupSceneNode0x2fd8bd. Character::bindAnimation0x2f23fd is the
    // existing RetailActorAnimationBinding; getSceneNodeFromUID0x273021 and
    // GS3DStuff::SetColor0x2ded05 are its scene operations. The host supplies
    // the existing RetailActorAnimationHost over the genuine retained scene
    // (its identities are that scene's actual RetailActorSceneNode addresses).
    virtual std::unique_ptr<RetailActorAnimationSceneHost> animationScene(RetailNpc &, RetailActorScene &) = 0;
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

// OG-245: the owner identity of the NPC's PhysicAttributes (+24, `new PhysicAttributes(1, 0)` by
// Character::initPhysic 0x2f4465), the native stand-in for the LevelObject the original's
// PhysicsBodyData names. It is the NPC's own (as RetailPlayerObject's owners.owner is the Player's),
// held by a base declared BEFORE RetailCharacter so it is destroyed after ~LevelObject deletes the
// PhysicAttributes (LevelObject D2 0x3172e5: `ldr r4, [r5, #0x18]` at 0x31733e, ~PhysicAttributes
// 0x321325 and operator delete at 0x317346 / 0x31734c, after the scene drop), whose DestroyBody
// contact Remove still reads it.
struct RetailNpcPhysicsIdentity {
    RetailPhysicsOwnerState npcPhysicsIdentity{0, 0, 0, 0};
};

class RetailNpc : private RetailNpcPhysicsIdentity, public RetailCharacter {
  public:
    using Point = RetailActorHeadingPoint;
    explicit RetailNpc(RetailNpcWorld &); // NPC(int)0x2fe3c9
    // D2 0x2fdb79: RemoveAndDestroy(weapon) when present, weapon = NULL, then
    // NPC::clean (virtual dispatch resolves to NPC in the original D2), then
    // Character D2. A rejection on that path (an invalid state the original
    // dereferences) is reported by retailTeardownAbort, never thrown out of
    // the destructor.
    ~RetailNpc() override;

    // OG-245: this NPC's PhysicAttributes owner identity (the producer of its
    // PhysicAttributes binds it), and that identity while the NPC's
    // PhysicAttributes is bound to it (NULL before initPhysic).
    RetailPhysicsOwnerState &physicsIdentity() { return npcPhysicsIdentity; }
    const RetailPhysicsOwnerState *physicsOwner() const;

    // NPC::Load0x2fdcfd with the record of Structs::NPC::Read0x3153a5. The
    // factory is CGameFactory::getInstance (GOT+0x1070), not an argument.
    void load(RetailNpcRecord, RetailLevelObjectFactory &gameFactory);

    // ---- LevelObject / Character slot overrides (NPC vtable).
    void warmUp() override;                                           // 0x14 0x2fe395
    // 0x08 0x2fd8bd (OG-157): bindAnimation("Bip01-node", local info, node),
    // SetColor(node, ff3f3f3f, Color3), then the six words {binding (word 0,
    // see RetailNpcPooledAnimation), root, skin mesh, shadow, l_h_weapon-node,
    // r_h_weapon-node}.
    void setupSceneNode(int, RetailActorScene &, int, void **) override;
    // 0x00 0x2fd949 (OG-161): LevelObject::grabSceneNode(6, &words), then the
    // AnimationInfo (word 0, rebound to this NPC's clock/flags), skin mesh,
    // shadow (setVisible(true)) and the two hand nodes.
    RetailActorScene *grabSceneNode(std::int32_t, void ***) override;
    // 0x04 0x2fdbc5 (OG-161): LevelObject::dropSceneNode, then the word clears.
    void dropSceneNode() override;
    // Unported NPC overrides reject instead of silently running the base.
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
    // OG-721: walkToLocation (1) or runToLocation (2) is on. A path follower (4) recovers from the idle by itself (0x30029a).
    bool turnWaitsForWalk() const override { return (flags356 & 3u) && !(flags356 & 4u); }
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
    // OG-302: the NPC's Character +196 is this K20 view (lastHit below), its one owner. The
    // RetailCharacter accessors resolve through it: the word read is the view's Vehicle (its
    // RetailNpcVehicle::levelObject, a RetailVehicle) ownerIdentity, NULL when unset (a view whose
    // LevelObject is not a Vehicle throws); the clear resets the view (the 0 store); the
    // RetailCharacter word (lastHitVehicleWord) is never an NPC's and throws.
    RetailPhysicsOwnerState *lastHitVehicleIdentity() override;
    void clearLastHitVehicle() override;
    RetailPhysicsOwnerState *&lastHitVehicleWord() override;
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
    // OG-194: the LevelObject +4 store of ScriptManager::displayOnMinimap 0x33e975 (bit 0x20 set
    // or cleared on this NPC, RetailNpcHost::displayOnMinimap's producer).
    void storeFlags4(std::uint32_t value) { setFlags(value); }
    // OG-194: the scene operations of this NPC's own AnimationInfo (+164) bound by the pool-255
    // Load tail (NULL for a pooled NPC, whose operations are grabbedAnimation()->scene).
    RetailActorAnimationSceneHost *ownAnimationScene() const { return animationSceneHost.get(); }

    // ---- State.
    std::uint32_t flags356Value() const { return flags356; }
    // OG-200 (K23): the ContactListener's NPC record over this NPC's own words. flags356 (+356) and
    // the +296 accumulated contact normal are the record's own fields; state428 (+428, the loaded
    // NPC's word) and hasPathToFollow (+440 != NULL, NPC::getPathToFollow 0x2fd4f8) are re-read at
    // every call, so the record never holds a stale copy when the listener reads it.
    RetailContactNpcState &contactState();
    const RetailNpcPathState &pathState() const { return path; }
    std::shared_ptr<RetailNpcVehicle> lastHitVehicle() const;
    std::shared_ptr<RetailNpcVehicle> avoidVehicle() const;
    const void *entryDoorIdentity() const { return entryDoor; }
    float shadowHeight() const { return shadowBaseHeight; }
    std::int32_t unknown448Value() const { return unknown448; }
    std::int32_t waitDurationValue() const { return waitDuration; }
    std::int32_t waitElapsedValue() const { return waitElapsed; }
    std::int32_t cleanTimerValue() const { return cleanTimer; } // +420
    std::optional<std::int32_t> weaponTypeValue() const { return weaponType; }
    const void *leftHandNode() const { return leftHand; }
    const void *rightHandNode() const { return rightHand; }
    RetailActorSceneNode *skinMeshNode() const { return skinMesh; } // Character+172
    // OG-161: the pooled AnimationInfo the current grab bound (NULL otherwise).
    const RetailNpcPooledAnimation *grabbedAnimation() const { return pooledAnimation; }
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
    struct VehicleApproach; // OG-560: retailNpcGoToVehicle / retailNpcReapproachVehicle / retailNpcArriveAtVehicle
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailActorScene &);
    std::unique_ptr<RetailActorAnimationBinding> bindAnimation(RetailActorAnimationSceneHost &, RetailAnimationClock &,
                                                               std::uint32_t &flags); // 0x2f23fd
    RetailActorSceneNode &bindingNode(RetailActorScene &, const void *identity, bool shadowSubtree);
    std::int32_t requireCategory428();
    std::shared_ptr<RetailNpcVehicle> npcVehicle(const std::shared_ptr<RetailCharacterVehicle> &) const;
    b2Body &requireBody();

    RetailNpcWorld &npcOwners;
    std::unique_ptr<PathHost> pathHost;
    // OG-157 pool-255 Load tail: this NPC's own AnimationInfo (+164) binding
    // and the scene operations it borrows (binding destroyed first).
    std::unique_ptr<RetailActorAnimationSceneHost> animationSceneHost;
    std::unique_ptr<RetailActorAnimationBinding> ownAnimation;
    // OG-161: the pool node's AnimationInfo record that grabSceneNode rebound.
    RetailNpcPooledAnimation *pooledAnimation = nullptr;
    // Character fields that only derived owners use (Character(int)0x2f3231
    // stores 0 for each).
    float shadowBaseHeight = 0;                     // Character+160
    const void *entryDoor = nullptr;                // Character+192
    std::weak_ptr<RetailNpcVehicle> lastHit;        // Character+196
    bool lastHitKnown = false;
    RetailActorSceneNode *skinMesh = nullptr;       // Character+172
    // NPC fields (offsets are evidence only).
    // OG-200: the ContactListener record. accumulatedNormal is +296 (zeroed every Update) and
    // flags356 is +356 (the reference below); declared first so that reference binds to it.
    RetailContactNpcState contactRecord{0, false, 0, {0, 0, 0}};
    RetailWeapon *weapon = nullptr;                 // +308 (GOM-owned weapon object)
    const void *leftHand = nullptr, *rightHand = nullptr; // +324/+328, unwritten by the ctor
    std::weak_ptr<RetailNpcVehicle> avoid;          // +320
    bool avoidKnown = false;
    RetailNpcPathState path;                        // +332/+336/+440/+444
    std::int32_t unknown340 = 0, unknown344 = 0;
    std::int32_t waitDuration = 0, waitElapsed = -1; // +348/+352
    // OG-743 and OG-716, recorded deviations (AI.md): an order to go somewhere that waits until he is on his feet again.
    bool runOrderWaits = false;
    bool isOnErrand(); // OG-716: a script's actor who was told to go somewhere and has no fight, no path and no car to go to
    std::uint32_t &flags356 = contactRecord.flags356; // +356
    Point searchOrigin{}, unknown372{};             // +360/+372
    float searchRadiusScale = 1.f, searchRadiusSquared = 0.f; // +384/+388
    std::optional<std::int32_t> weaponType;         // +392
    std::int32_t unknown396 = 0, unknown400 = 0;
    std::optional<std::int32_t> unknown404, unknown408, unknown412, cashDrop, faction;
    // +420. OG-663, a recorded deviation (NPC.md "OG-663"): NPC::clean 0x2fd869 is the original's only writer besides
    // NPC::Update's own count; neither NPC(int) 0x2fe3c9 nor NPC::Load 0x2fdcfd stores it. The spawn pool's NPCs are
    // cleaned as they are made (0x3066c0), but those of spawnNPCInVehicle 0x316331 and SideMission::addNPC 0x346f05 are
    // not: the original counts such an NPC's fade from whatever its malloc block held. An NPC starts here with the value
    // clean stores, which is also what a block freed by another NPC still holds (~NPC runs clean).
    std::int32_t cleanTimer = -5000;
    std::optional<std::int32_t> category428;        // +428
    float unknown432 = 10.f;
    bool unknown436 = true;
    std::int32_t unknown448 = 0;
    bool attackState452 = false;
    RetailLevelObject *rememberedTarget = nullptr;  // +316 (raw identity, see setRememberedTarget)
    RetailLevelObject *targetingCharacter = nullptr; // +312

  public:
    // ---- OG-143 combat fields (offsets are evidence only).
    // +316: the target remembered while attacking its vehicle (a raw word in
    // the original; only NPC::attackTarget()0x2ff5d1 reads and writes it).
    RetailLevelObject *rememberedTargetValue() const { return rememberedTarget; }
    void setRememberedTarget(RetailLevelObject *v) { rememberedTarget = v; }
    // +312 targetingCharacter (NPC::notifyTargeted, unported, writes it).
    RetailLevelObject *targetingCharacterValue() const { return targetingCharacter; }
    void setTargetingCharacter(RetailLevelObject *v) { targetingCharacter = v; }
    std::int32_t &attackTimeWord() { return unknown340; }    // +340 last attack time
    std::int32_t &attackDelayWord() { return unknown344; }   // +344 attack delay
    std::int32_t &attackCountWord() { return unknown396; }   // +396
    std::int32_t &attackLimitWord() { return unknown400; }   // +400
    float &attackTurnStepWord() { return unknown432; }   // +432
    bool &attackRunWord() { return unknown436; }              // +436
    void setWeaponObject(RetailWeapon *value) { weapon = value; } // +308 store
    std::optional<std::int32_t> faction424() const { return faction; }
    void setFaction424(std::int32_t value) { faction = value; } // +424 store (Script opcodes 44 / 45, 0x33ac94 / 0x33acc0)
    std::optional<std::int32_t> cash416() const { return cashDrop; }
};

// ===========================================================================
// NPC combat (OG-143): NPC::attackTarget() 0x2ff5d1 (the 2,108-byte combat
// loop), equipWeapon 0x2fe269 with attachWeaponToHand 0x2fd4bd,
// acquireTarget 0x2fd839, _arrest 0x2fd6c1, freeze 0x2fe999, flee(point)
// 0x2fea79, flee() 0x2feb49 and die 0x2ff01d. Free functions over the NPC as
// its combat code reaches it; they call the Character combat functions
// (retail_character.h) directly, as the original does. See COMBAT.md.
// ===========================================================================
class RetailNpcCombat : public RetailCharacterCombat {
  public:
    using Point = RetailCombatPoint;
    virtual std::uint32_t &npcFlags356() = 0;                 // +356
    virtual RetailCombatWeapon *npcWeaponField() = 0;          // +308 read
    // s_gom vt+0xc RemoveAndDestroy(+308) (the current value, possibly NULL), then +308 = 0.
    virtual void npcRemoveAndDestroyWeapon() = 0;
    virtual void npcCreateWeapon(std::int32_t type) = 0;       // +308 = WeaponManager::createWeapon0x33172d(type)
    virtual std::int32_t npcWeaponType() = 0;                  // +392 (unwritten: throws)
    virtual void *npcLeftHand() = 0;                           // +324
    virtual void *npcRightHand() = 0;                          // +328
    virtual RetailCombatObject npcRememberedTarget() = 0;      // +316
    virtual void npcSetRememberedTarget(RetailCombatObject) = 0;
    virtual RetailCombatObject npcTargetingCharacter() = 0;    // +312
    virtual std::int32_t &npcAttackTime() = 0;                 // +340
    virtual std::int32_t &npcAttackDelay() = 0;                // +344
    virtual std::int32_t &npcAttackCount() = 0;                // +396
    virtual std::int32_t &npcAttackLimit() = 0;                // +400
    virtual std::int32_t npcDelayMinimum() = 0;                // +404 (unwritten: throws)
    virtual std::int32_t npcDelayMaximum() = 0;                // +408 (unwritten: throws)
    virtual float &npcTurnStep() = 0;                          // +432
    virtual bool &npcRun436() = 0;                             // +436
    virtual std::int32_t npcCashDrop() = 0;                    // +416 (unwritten: throws)
    virtual std::int32_t npcDriverBehavior() = 0;              // Character+240 (unwritten: throws)
    virtual void npcStoreTarget(RetailCombatObject) = 0;       // raw Character+260 store
    virtual void npcSetTarget(RetailCombatObject) = 0;         // vt+0xdc NPC::SetTarget0x3009d1
    virtual void npcGoToVehicle(RetailCombatObject vehicle, bool, bool, bool, bool) = 0; // vt+0xe0 0x2fe169
    virtual bool npcIsOutsideSearchRadius() = 0;               // 0x2fd565
    virtual void npcCharacterDie(bool) = 0;                    // Character::die0x2f2d95
    virtual void npcSetDestination(const Point &, std::int32_t limit) = 0; // 0x2f2105
    virtual void npcCharacterRunToLocation(const Point &) = 0; // Character::runToLocation0x2f3fa5
    virtual void npcTurnToward(const Point &) = 0;             // Character::turnToward0x2f3e99
};

class RetailNpcCombatHost : public RetailCharacterCombatHost {
  public:
    virtual RetailCombatObject attackableTarget(RetailCombatObject npc) = 0; // GameObjectManager::getAttackableTarget0x3160d9
    virtual void handRemoveAll(void *hand) = 0;                 // ISceneNode::removeAll
    virtual void handAddChild(void *hand, void *model) = 0;     // ISceneNode::addChild
    // WeaponManager::getWeaponInList0x3314d5(0, -1)->getRange(): the unarmed weapon's range.
    virtual std::int32_t unarmedRange() = 0;
    virtual std::int32_t objectHealth(RetailCombatObject) = 0;              // vt+0x50 getHealth
    virtual RetailCombatObject objectVehicle(RetailCombatObject) = 0;       // vt+0xbc Character::getVehicle
    virtual std::uint32_t objectMovementFlags(RetailCombatObject) = 0;      // Character+236
    virtual RetailCombatObject vehicleDriver(RetailCombatObject vehicle) = 0; // Vehicle::getDriver
    virtual void raiseNpcDeath(RetailCombatObject npc) = 0;                 // EvNPCDeath (17)
    virtual void dropItem(std::int32_t metatype, const RetailCombatPoint &, std::int32_t amount) = 0; // Item::drop0x2fc851
    // NPC::_arrest0x2fd6c1 on PlayerTest::GetPlayer (dereferenced).
    virtual bool playerUnknown417() = 0;
    virtual void setPlayerUnknown424(bool) = 0;
    virtual void playerClearTarget() = 0;                       // PlayerTest::_SetTarget0x301261(0, true)
};

struct RetailNpcCombatContext {
    RetailNpcCombat &npc;
    RetailNpcCombatHost &host;
    RetailCharacterGlobals &character;
    RetailCharacterCombatGlobals &globals;
    RetailCharacterCombatContext characterContext() const { return {npc, host, character, globals}; }
};

void retailNpcAttachWeaponToHand(RetailNpcCombatContext, void *hand, void *model); // 0x2fd4bd
void retailNpcEquipWeapon(RetailNpcCombatContext, bool forceUnarmed, bool swapHands); // 0x2fe269
void retailNpcAcquireTarget(RetailNpcCombatContext);                 // 0x2fd839
void retailNpcArrest(RetailNpcCombatContext);                        // 0x2fd6c1
void retailNpcFreeze(RetailNpcCombatContext);                        // 0x2fe999
void retailNpcFlee(RetailNpcCombatContext, const RetailCombatPoint &); // 0x2fea79
void retailNpcFleeDefault(RetailNpcCombatContext);                   // 0x2feb49
void retailNpcDie(RetailNpcCombatContext, bool flag);                // 0x2ff01d
bool retailNpcAttackCurrentTarget(RetailNpcCombatContext);           // 0x2ff5d1

// NPC::isHostileTo(LevelObject*) 0x2fe0e9 (OG-181), the NPC's read of the faction relations:
//   !(+356 & 0x40)                           -> false
//   target == Character +260                  -> true
//   target == PlayerTest::GetPlayer() (+4)    -> Factions::isFactionEnemy(+424) (0x2fe14e)
//   s_type[target objectType] != 5            -> false
//   +424 == 2 -> target +424 == 1; +424 == 1 -> target +424 == 2; otherwise false.
// GetPlayer() NULL compares as a NULL identity (the original's `player ? player + 4 : 0`).
// Its original callers (GameObjectManager::getDistanceFromAttackableTarget 0x315fa8 / 0x316056,
// PlayerTest::getAttackableTarget 0x3033a2, Vehicle::shoot 0x310a18 / 0x310d28) are unported.
struct RetailNpcHostility {
    std::uint32_t flags356 = 0;                     // NPC +356
    const RetailLevelObject *target260 = nullptr;   // Character +260
    std::optional<std::int32_t> faction424;         // NPC +424 (read only when reached)
};
struct RetailNpcHostilityTarget {
    const RetailLevelObject *object = nullptr;      // the LevelObject asked about
    std::int32_t category = 0;                      // LevelObject::s_type[objectType] (+0x24 byte)
    std::optional<std::int32_t> faction424;         // its NPC +424 (read only for category 5)
};
bool retailNpcIsHostileTo(const RetailNpcHostility &npc, const RetailNpcHostilityTarget &target,
                          const RetailLevelObject *playerObject, const RetailFactions &factions); // 0x2fe0e9

// Owners of NPC combat state that the canonical RetailNpc does not hold. Each
// is the named original; none has a default.
class RetailNpcCombatBindingHost {
  public:
    virtual ~RetailNpcCombatBindingHost() = default;
    // The combat view of a GOM-owned Weapon object (its scene nodes, LevelObject
    // flags/metatype/position, isReady/shoot/shootProjectile/reloadRocket).
    virtual RetailCombatWeapon &combatWeapon(RetailWeapon &) = 0;
    // The Vehicle a LevelObject identity designates (OG-108), for NPC::goToVehicle.
    virtual std::shared_ptr<RetailNpcVehicle> combatVehicleOf(RetailCombatObject) = 0;
    // Character+188 as switchMoveAnimation's seat completion reaches it.
    virtual RetailCombatSeatVehicle &seatVehicle(RetailNpc &) = 0;
    // Unported Character vehicle transitions (switchMoveAnimation callees).
    virtual void hijacked(RetailNpc &) = 0;                       // 0x2f64b9
    virtual void positionInVehicle(RetailNpc &, bool left) = 0;   // 0x2f4a79
    virtual void exitVehicle(RetailNpc &, bool left) = 0;         // 0x2f6001
    virtual void getInVehicle(RetailNpc &, bool left) = 0;        // 0x2f390d
    virtual void closeVehicleDoorFromInside(RetailNpc &, bool) = 0; // 0x2f1921
    virtual void throwOutDriver(RetailNpc &, bool left) = 0;      // 0x2f4cf9
};

// The canonical RetailNpc as its combat code reaches it (production binding).
// The NPC vtable's shoot slot is Character::shoot (0x2f55d1), so combatShoot
// runs the ported shoot.
class RetailNpcCombatBinding final : public RetailNpcCombat {
  public:
    RetailNpcCombatBinding(RetailNpc &, RetailNpcHost &, RetailNpcCombatBindingHost &, RetailNpcCombatHost &,
                           RetailCharacterGlobals &, RetailCharacterCombatGlobals &);
    RetailNpcCombatContext context() { return {*this, world, characterGlobals, combatGlobals}; }
    RetailNpc &npcObject() const { return npc; }
    // RetailCharacterCombat
    std::uint32_t &combatFlags240() override;
    std::int32_t combatAnimation() override;
    std::int32_t &combatNextAnimation() override;
    std::int32_t &combatPunchIndex() override;
    std::int32_t &combatPunchLast() override;
    std::int32_t &combatKickIndex() override;
    std::int32_t &combatAccuracy() override;
    float combatHeight156() override;
    RetailCombatObject combatSelf() override;
    RetailCombatObject combatTarget() override;
    std::int32_t combatCategory() override;
    std::int32_t combatCategory428() override;
    std::int32_t combatFaction() override;
    std::uint32_t combatFlags356() override;
    bool combatSetAnimation(std::int32_t, float, bool, bool, bool) override;
    bool combatShoot(float speed, bool pressed) override;
    RetailCombatWeapon *combatWeaponOrNull() override;
    RetailCombatPoint combatPosition() override;
    RetailCombatPoint combatFront() override;
    RetailCombatPoint combatRight() override;
    RetailActorHeadingQuaternion combatRotation() override;
    void combatSetRotation(const RetailActorHeadingQuaternion &) override;
    std::int32_t combatSpecificAnimation(std::int32_t) override;
    bool combatIsPlayer() override;
    bool combatIsDead() override;
    void combatGoToIdle() override;
    void combatRunToLocation(const RetailCombatPoint &) override;
    void combatRemoveCollisions() override;
    void combatResetCollisions() override;
    void combatHide() override;
    void combatSetNpcHitByCar(bool) override;
    void combatShadowSetVisible(bool) override;
    void combatHijacked() override;
    void combatPositionInVehicle(bool) override;
    void combatExitVehicle(bool) override;
    void combatGetInVehicle(bool) override;
    void combatCloseVehicleDoorFromInside(bool) override;
    void combatThrowOutDriver(bool) override;
    RetailCombatSeatVehicle &combatVehicle() override;
    // RetailNpcCombat
    std::uint32_t &npcFlags356() override;
    RetailCombatWeapon *npcWeaponField() override;
    void npcRemoveAndDestroyWeapon() override;
    void npcCreateWeapon(std::int32_t) override;
    std::int32_t npcWeaponType() override;
    void *npcLeftHand() override;
    void *npcRightHand() override;
    RetailCombatObject npcRememberedTarget() override;
    void npcSetRememberedTarget(RetailCombatObject) override;
    RetailCombatObject npcTargetingCharacter() override;
    std::int32_t &npcAttackTime() override;
    std::int32_t &npcAttackDelay() override;
    std::int32_t &npcAttackCount() override;
    std::int32_t &npcAttackLimit() override;
    std::int32_t npcDelayMinimum() override;
    std::int32_t npcDelayMaximum() override;
    float &npcTurnStep() override;
    bool &npcRun436() override;
    std::int32_t npcCashDrop() override;
    std::int32_t npcDriverBehavior() override;
    void npcStoreTarget(RetailCombatObject) override;
    void npcSetTarget(RetailCombatObject) override;
    void npcGoToVehicle(RetailCombatObject, bool, bool, bool, bool) override;
    bool npcIsOutsideSearchRadius() override;
    void npcCharacterDie(bool) override;
    void npcSetDestination(const RetailCombatPoint &, std::int32_t) override;
    void npcCharacterRunToLocation(const RetailCombatPoint &) override;
    void npcTurnToward(const RetailCombatPoint &) override;

  private:
    RetailNpc &npc;
    RetailNpcHost &npcHost;
    RetailNpcCombatBindingHost &bindings;
    RetailNpcCombatHost &world;
    RetailCharacterGlobals &characterGlobals;
    RetailCharacterCombatGlobals &combatGlobals;
};
