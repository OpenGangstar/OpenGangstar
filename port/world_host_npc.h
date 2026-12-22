#pragma once

// OG-194 (HOST_INVENTORY.md cluster K17): the production NPC / Character host. RetailWorldNpcHost
// is the facade owner of RetailNpcHost and RetailCharacterHost (HOST_INVENTORY.md "Implementation
// pattern") and implements the K17 methods of RetailAiBoundNpcHost, RetailNpcHost,
// RetailCharacterHost and RetailNpcRandomPosition over their native owners:
//
//   RetailCharacterHost
//     player                 PlayerTest::GetPlayer 0x300dc9: the session's GS3DStuff::playerTest
//     inCinematic            ScriptManager::isInCinematic 0x33d04d: RetailSessionHost::inCinematic
//     activateLockBillboard  Lock::getInstance()->billboard->activateAnimation (inlined, byte +0x1fc):
//                            RetailLockInstance::activateBillboardAnimation
//     raiseNpcEvent          EventManager::raise 0x35494d(EvNPC(16, state, npc)): RetailEventManager
//     raisePlayerEvent       EventManager::raise 0x35494d(EvPlayer(22, code))
//     showBloodPuddle        Character::showBloodPuddle 0x2f2cd9 (ported here; see the method)
//     reloadRocket           Weapon::reloadRocket 0x330581: RetailWeaponState::reloadRocket
//     playSound              K12 part          recordDeath   K13 RetailWorldAchievements 0x345ba5
//   RetailNpcHost
//     detect, attackTarget, attackCurrentTarget, triggerCombatSFX, removeAI, isTargetInRange,
//     switchAnimation, goToCombatIdle, die
//                            RetailAiBoundNpcHost's bodies (retail_ai.cpp) over the K21 owners and
//                            the NPC bindings this host owns (aiBinding / combat)
//     updateAnimation        Character::updateAnimation 0x2f3489 (retailCharacterUpdateAnimation)
//     updateSceneNode        NPC::UpdateSceneNode 0x2fd801 = updateRetailNpcSceneNode
//     enterVehicle, getOutOfVehicle   K20 part (Character vehicle transitions)
//     initPhysic             Character::initPhysic 0x2f4465 (ported here)
//     animationScene         NPC::setupSceneNode 0x2fd8bd / Load's scene operations:
//                            RetailActorAnimationHost over the scene's CGameFactory / CCarFactory
//                            construction, the session graph and the anim_ingame globals
//     setMaterialType        GS3DStuff::SetMaterialType 0x2dc0a5 = setRetailActorMaterialType (OG-234)
//     setAlpha               GS3DStuff::SetAlpha 0x2df34d = setRetailActorAlpha
//     forceDespawn           GS3DStuff::forceDespawn(LevelObject*) 0x2db721 = GameObjectManager::
//                            despawn 0x316579 (retailGameObjectDespawn, ported here)
//     displayOnMinimap       ScriptManager::displayOnMinimap 0x33e975 = retailDisplayOnMinimap
//     taggedKilled           K29 part (ScriptManager::taggedKilled 0x33cfed)
//     createWeapon           WeaponManager::createWeapon 0x33172d: RetailWeaponManager::createWeapon
//     removeAndDestroy       s_gom vt+0xc = GameObjectManager::RemoveAndDestroy 0x315f05
//     weaponCategory         LevelObject::s_type[weapon->getObjectType()]
//     randomPosition         the NPC's PhysicAttributes::GetNextRandomPos 0x31cf75 (RetailRandomPosition)
//     targetSpeed            LevelObject vt+0x58 GetSpeed: RetailLevelObject::getSpeed (0x2f1431 / Vehicle 0x307ba5)
//     targetVehicleHasDriver Vehicle +696 != NULL
//     recordRanOverPed       K13 RetailWorldAchievements 0x345a49
//   RetailAiBoundNpcHost
//     aiBinding              the NPC's RetailAiNpcBinding: RetailWorldAi::npcView (the K21 owner, OG-245)
//     combat                 the NPC's RetailNpcCombatBinding, owned here (same retirement as the AI views)
//   RetailNpcRandomPosition::getNextRandomPos   RetailWorldNpcRandomPosition (one per NPC)
//
// RetailNpcPathHost (physicAttributes, getPosition, goToLocation, goToIdle) is implemented by
// RetailNpc::PathHost (retail_npc.cpp) over THIS host's randomPosition; it has no host-side body.
//
// The other clusters' callees are constructor dependencies (RetailWorldNpcParts): K21 AI owners,
// K19 NPC combat hosts, K20 seats, K29 ScriptManager, K12 sound, K13 achievements. The session's
// owners are read through RetailWorldNpcSession at every call, as the original reads its
// singletons; RetailWorldSessionNpcView is that view over a RetailWorldSession.

#include "retail_ai.h"
#include "retail_character.h"
#include "retail_npc.h"
#include "retail_object_views.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>

class b2Body;
class b2World;
class RetailActorAnimationGlobals;
class RetailActorGraph;
class RetailActorScene;
class RetailEventManager;
class RetailGameObjectManager;
class RetailHeightTerrain;
class RetailLockInstance;
class RetailMiniMap;
class RetailPlayerObject;
class RetailScenePoolManager;
class RetailSessionHost;
class RetailSpawnPointSystem;
class RetailWeaponManager;
class RetailWeaponState;
class RetailWorldAchievements;
class RetailWorldAi;
class RetailWorldSession;

// ------------------------------------------------------------------ ported free functions
// OG-614: the world session's host of the one Character::updateAnimation body (retail_character.h
// retailCharacterUpdateAnimation(RetailCharacterAnimationHost &, float)); it checks that `binding` drives
// `character`'s clock, then runs that body.
// Character::updateAnimation(float) 0x2f3489 on `character`, whose AnimationInfo (+164) is
// `binding` and whose animator is `pose` (the RetailActorAnimationHost's bound animator, the
// original's whole-animator evaluation at 0x2f3504; null samples the root channel only).
// 0x2f349a: AnimationInfo +168 (the binding's root) NULL returns true (0x2f3748) before any other
// read; 0x2f34a6: animation -1 returns true. The clock step is advanceRetailAnimation
// (over binding.rootChannel through RetailCharacterBoundAnimation, ANIMATION_POSE.md) with `body`
// (+180 collisionBody) present or not. The scene
// node (+16) is dereferenced only on the velocity path: its absolute matrix (vt+0x38 at 0x2f35de) is
// read when elapsed * rate > 0 (0x2f357a), byte +149 root motion (0x2f3584), not byte +150
// directional (0x2f359a) and +180 non-NULL (0x2f35b4); a NULL scene there is the original NULL
// dereference. (0x2f34f8 passes +16 to the animator's vt+0x10 as an argument; the native pose
// evaluator takes no node.) The application is 0x2f35d2..0x2f368a: WakeUp (flags &= ~8, sleepTime = 0), linear velocity
// (+0x40 / +0x44), +156 = the sampled root Z (RetailAnimationClock::rootHeight and the Character's
// combat copy of the same word), then the root node's local translation set to the step's
// visualRootTranslation (vt+0xb4). The byte +150 directional branch (0x2f374c, OG-618) reads the stored
// direction +56 / +60 from `character`.facing (RetailCharacterBoundAnimation::animationStoredDirection) and writes
// (length * direction) * (1.0f / (elapsed * 0.0001f)) with its own WakeUp test (0x2f37cc). Returns
// isAnimationLastFrame.
bool retailCharacterUpdateAnimation(RetailCharacter &character, RetailActorAnimationBinding &binding,
                                    float elapsed, RetailAnimationPoseEvaluator *pose, b2Body *body);

// GameObjectManager::despawn(LevelObject*) 0x316579 (the body GS3DStuff::forceDespawn 0x2db721
// calls):
//   Lock::getInstance()->target == object -> Lock::getInstance()->setTarget(0);
//   s_type 5 or 3 -> EventManager::raise(EvNPCDespawn(18, object));
//   object->name: object->disable() (vt+0x78), return object->next;
//   object->OnDespawn() (vt+0x1c); s_type (re-read) 5 or 3: SpawnPoint::releaseSpawnObject 0x306569
//   and GameObjectManager::Remove (the list unlink); otherwise RemoveAndDestroy 0x315f05.
// The return value (the next object) is the caller's; forceDespawn discards it.
// OG-490: `lock` is the Lock::getInstance() 0x2fd1cd identity read and setTarget (RetailLockInstance in the session;
// CityRender's item world passes its own, which never names an Item).
struct RetailDespawnOwners {
    RetailLevelObjectLock &lock;
    RetailEventManager &events;
    RetailLevelObjectTables &tables;
    RetailGameObjectManagerLists &gom;
    RetailSpawnPointSystem *spawnPoints; // SpawnPoint statics (NULL: a category 5 / 3 release throws)
};
RetailGameObjectListEntity *retailGameObjectDespawn(RetailLevelObject &object, const RetailDespawnOwners &);

// LevelObject vt+0x58 GetSpeed of a target (a LevelObject*): RetailLevelObject::getSpeed, i.e.
// LevelObject 0x2f1431 (0.0f, also every Character, Item, Weapon and Rocket slot and the PlayerTest
// +4 group's slot) and Vehicle::GetSpeed 0x307ba5 (+speed / 1000 * 3600).
float retailLevelObjectGetSpeed(RetailTargetEntity &target);

// ------------------------------------------------------------------ session owners
// The world-session owners K17 reaches, resolved at each call (the original's singletons and
// GS3DStuff statics). An owner that exists only after a load step answers NULL before it.
class RetailWorldNpcSession {
  public:
    virtual ~RetailWorldNpcSession() = default;
    virtual RetailActorGraph &graph() = 0;                    // device->getSceneManager() root
    virtual RetailActorAnimationGlobals &animation() = 0;     // Character's anim_ingame resources
    // The CGameFactory / CCarFactory construction that owns `scene` (null when none does).
    virtual std::shared_ptr<RetailActorScene> sceneOwner(RetailActorScene &scene) = 0;
    virtual RetailScenePoolManager &pools() = 0;               // SceneNodeManager::getInstance 0x321b21
    virtual RetailLevelObjectTables &tables() = 0;             // LevelObject::s_type
    virtual RetailCharacterGlobals &characterGlobals() = 0;    // Character statics
    virtual RetailCharacterCombatGlobals &combatGlobals() = 0; // Character combat statics
    virtual RetailGameObjectManager *manager() = 0;            // GameObjectManager::s_gom (step 2)
    virtual RetailSpawnPointSystem *spawnPoints() = 0;         // SpawnPoint statics (step 2)
    virtual RetailHeightTerrain *terrain() = 0;                // PhysicAttributes' arrays (step 6)
    virtual b2World &physicsWorld() = 0;                       // PhysicAttributes::s_world
    virtual RetailWeaponManager *weaponManager() = 0;          // Application +0x50 (natively step 9)
    virtual RetailPlayerObject *player() = 0;                  // PlayerTest::s_player (step 9)
    virtual RetailSessionHost &sessionHost() = 0;              // the session's ScriptManager state owner
    virtual RetailEventManager &events() = 0;                  // Application +0x38 EventManager
    virtual RetailLockInstance &lock() = 0;                    // Lock::s_lock
    virtual RetailMiniMap *minimap() = 0;                      // CHudManager +0x88 (may be NULL)
    virtual RetailRandomPositionSource &random() = 0;          // the application lrand48 stream
};

// RetailWorldNpcSession over a RetailWorldSession: `resolve` answers the current session (the
// application's GS3DStuff; NULL throws). `minimap` and `random` are the application owners the
// session borrows (RetailWorldSessionOwners::minimap / random).
class RetailWorldSessionNpcView final : public RetailWorldNpcSession {
  public:
    RetailWorldSessionNpcView(std::function<RetailWorldSession *()> resolve, RetailMiniMap *minimap,
                              RetailRandomPositionSource &random);
    RetailActorGraph &graph() override;
    RetailActorAnimationGlobals &animation() override;
    std::shared_ptr<RetailActorScene> sceneOwner(RetailActorScene &) override;
    RetailScenePoolManager &pools() override;
    RetailLevelObjectTables &tables() override;
    RetailCharacterGlobals &characterGlobals() override;
    RetailCharacterCombatGlobals &combatGlobals() override;
    RetailGameObjectManager *manager() override;
    RetailSpawnPointSystem *spawnPoints() override;
    RetailHeightTerrain *terrain() override;
    b2World &physicsWorld() override;
    RetailWeaponManager *weaponManager() override;
    RetailPlayerObject *player() override;
    RetailSessionHost &sessionHost() override;
    RetailEventManager &events() override;
    RetailLockInstance &lock() override;
    RetailMiniMap *minimap() override { return map; }
    RetailRandomPositionSource &random() override { return stream; }

  private:
    RetailWorldSession &session();
    std::function<RetailWorldSession *()> current;
    RetailMiniMap *map;
    RetailRandomPositionSource &stream;
};

// ------------------------------------------------------------------ other-cluster parts
// K20: the Character vehicle transitions the NPC reaches (Vehicle doors, seats, PhysicAttributes).
class RetailNpcSeatPart {
  public:
    virtual ~RetailNpcSeatPart() = default;
    virtual void enterVehicle(RetailNpc &, bool left, bool getIn, bool waitForDoor) = 0; // Character::enterVehicle 0x2f50c9
    virtual void getOutOfVehicle(RetailNpc &, bool left, bool markExit) = 0;           // Character::getOutOfVehicle 0x2f4ead
    // Character::initPhysic 0x2f449a..0x2f44aa, with Character+188 set: PhysicAttributes::
    // SetPhysicInfo 0x31eb15(vehicle +24 ->info (+8), 0) on the NPC's PhysicAttributes.
    virtual void copyVehiclePhysicInfo(RetailNpc &, RetailCharacterVehicle &, RetailCharacterPhysics &) = 0;
};
// K29: the ScriptManager +96 tagged-kill count owner.
class RetailNpcScriptPart {
  public:
    virtual ~RetailNpcScriptPart() = default;
    virtual void taggedKilled() = 0; // ScriptManager::taggedKilled 0x33cfed
};
// K12: SoundManager::playEx 0x352b69 bracketed by SoundManager+140 (RetailCharacterHost::playSound).
class RetailNpcSoundPart {
  public:
    virtual ~RetailNpcSoundPart() = default;
    virtual void playSound(std::int32_t id) = 0;
};

struct RetailWorldNpcParts {
    // K21: AIManager::getInstance 0x2dbae9 (resolved per call, OG-280: the original's function static is
    // built by its first call), NPC::s_combatSXFTimer, the combat-SFX and detection worlds, and the owner of
    // the per-NPC AI views (OG-245: RetailWorldAi::npcView is every NPC's one RetailAiNpcBinding).
    std::function<RetailAiManager &()> aiManager;
    RetailAiGlobals &aiGlobals;
    RetailAiCombatSfxHost &combatSfx;
    RetailAiDetectHost &detection;
    RetailWorldAi &ai;
    // K19: the NPC combat code's weapon / vehicle views and world.
    RetailNpcCombatBindingHost &combatBindings;
    RetailNpcCombatHost &combatWorld;
    RetailNpcSeatPart &seats;           // K20
    RetailNpcScriptPart &script;        // K29
    RetailNpcSoundPart &sound;          // K12
    // K13 AchievementManager, resolved per call (OG-280: the session builds it after the loader whose
    // GSLoading::s_bGameLoaded word it reads, and after the canonical creators that borrow this host).
    std::function<RetailWorldAchievements &()> achievements;
};

// ------------------------------------------------------------------ RetailNpcRandomPosition
// PhysicAttributes::GetNextRandomPos 0x31cf75 of ONE NPC's PhysicAttributes (+24): the shared
// RetailRandomPosition over that PhysicAttributes' own height controller slot.
class RetailWorldNpcRandomPosition final : public RetailNpcRandomPosition {
  public:
    RetailWorldNpcRandomPosition(RetailNpc &, RetailWorldNpcSession &, std::unique_ptr<RetailRandomPosition> &shared);
    RetailNpcPathPoint getNextRandomPos(std::int32_t slot, std::int32_t mode, const RetailNpcPathPoint &position) override;

  private:
    RetailNpc &npc;
    RetailWorldNpcSession &session;
    std::unique_ptr<RetailRandomPosition> &search;
};

// ------------------------------------------------------------------ the facade
class RetailWorldNpcHost final : public RetailAiBoundNpcHost, public RetailCharacterHost {
  public:
    RetailWorldNpcHost(RetailWorldNpcSession &, const RetailWorldNpcParts &);
    ~RetailWorldNpcHost() override;
    RetailWorldNpcHost(const RetailWorldNpcHost &) = delete;
    RetailWorldNpcHost &operator=(const RetailWorldNpcHost &) = delete;

    // ---- RetailAiBoundNpcHost
    RetailAiNpcBinding &aiBinding(RetailNpc &) override;
    RetailNpcCombatContext combat(RetailNpc &) override;
    // ---- RetailNpcHost (the AI / combat rows are RetailAiBoundNpcHost's final bodies)
    bool updateAnimation(RetailNpc &, float elapsed) override;
    void updateSceneNode(RetailNpc &) override;
    void enterVehicle(RetailNpc &, bool left, bool a, bool b) override;
    void getOutOfVehicle(RetailNpc &, bool a, bool b) override;
    void initPhysic(RetailNpc &) override;
    std::unique_ptr<RetailActorAnimationSceneHost> animationScene(RetailNpc &, RetailActorScene &) override;
    void setMaterialType(RetailActorScene &, std::int32_t type) override;
    void setAlpha(RetailActorScene &, std::uint8_t alpha, std::int32_t color) override;
    void forceDespawn(RetailNpc &) override;
    void displayOnMinimap(RetailNpc &, bool shown, bool flag) override;
    void taggedKilled() override;
    RetailWeapon *createWeapon(std::int32_t type) override;
    void removeAndDestroy(RetailWeapon &) override;
    std::int32_t weaponCategory(RetailWeapon &) override;
    void recordRanOverPed() override;
    RetailNpcRandomPosition &randomPosition(RetailNpc &) override;
    float targetSpeed(RetailTargetEntity &) override;
    bool targetVehicleHasDriver(RetailTargetEntity &) override;
    // ---- RetailCharacterHost
    RetailCharacter *player() override;
    bool inCinematic() override;
    void playSound(std::int32_t id) override;
    void activateLockBillboard() override;
    void recordDeath(RetailCharacter &) override;
    void raiseNpcEvent(std::int32_t state, RetailCharacter &npc) override;
    void raisePlayerEvent(std::int32_t code) override;
    void showBloodPuddle(RetailCharacter &, const RetailActorHeadingPoint &) override;
    void reloadRocket(RetailWeapon &) override;

    // The Weapon object behind a RetailWeapon this world's createWeapon (WeaponManager::createWeapon
    // 0x33172d) or WeaponManager lists produced; any other RetailWeapon throws. K19's
    // RetailWorldNpcCombatBindingOwners::weapon (combatWeapon) resolves through it.
    RetailWeaponState &weaponState(RetailWeapon &);

  private:
    struct Npc; // the per-NPC combat / random-position records this host owns
    Npc &record(RetailNpc &);

    RetailWorldNpcSession &session;
    RetailWorldNpcParts parts;
    // OG-245: keyed by the NPC's address and shared-ownership identity with the AI views' retirement
    // (retail_object_views.h): an NPC constructed later at a dead NPC's address gets a fresh record.
    RetailObjectViews<Npc> npcs;
    // The Weapon objects createWeapon produced (RetailWeapon is the scalar record inside them).
    std::map<const RetailWeapon *, RetailWeaponState *> created;
    std::unique_ptr<RetailRandomPosition> randomSearch; // PhysicAttributes' GetNextRandomPos tables
};
