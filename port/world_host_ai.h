#pragma once

// OG-209 (HOST_INVENTORY.md cluster K21): the production AI hosts over the native AI
// (retail_ai.h, OG-113 / OG-142 / OG-143) and the world's owners. See AI.md "OG-209".
//
//   RetailWorldAi                 the AIManager owner: AIManager::getInstance 0x2dbae9 (its
//                                 function-static `aim`, built by the first call: AIManager()
//                                 0x340129 attaches 17, 18, 20, 21), the RetailSpawnAiBindings
//                                 of OG-201 (K22) and the per-object AI views of NPCs and
//                                 Vehicles (RetailAiNpcBinding / RetailAiVehicleBinding).
//   RetailWorldAiWorld            RetailAiWorld (16)
//   RetailWorldAiVehicleHost      RetailAiVehicleBindingHost (3)
//   RetailWorldAiNpcHost          RetailAiNpcBindingHost (8)
//   RetailWorldAiCombatSfx        RetailAiCombatSfxHost (3 K21 + playSound, K12)
//   RetailWorldAiDetect           RetailAiDetectHost (8)
//
// Ported here (no native owner before OG-209):
//   GameObjectManager::spawnNPC(int, int, int) 0x316215   retailGameObjectManagerSpawnNpc
//   GameObjectManager::spawnNPCInVehicle 0x316331         retailGameObjectManagerSpawnNpcInVehicle
//   Vehicle::setDriver(Character*) 0x308e49               retailVehicleSetDriver
//
// Native owners: the session's EventManager, ScriptManager (isInCinematic), WantedLevelManager,
// GameObjectManager (RetailGameObjectManager / its lists), LevelObject::s_type
// (RetailLevelObjectTables), GS3DStuff::playerTest (RetailPlayerObject), the device timer, the
// application lrand48 stream (RetailRandom48), PhysicAttributes::GetNextRandomPos 0x31cf75
// (RetailRandomPosition over the terrain and a Character's RetailActorPhysics height controller).
// The callees of other clusters with no native owner yet are the constructor dependencies below
// (RetailWorldAiDependencies); each is the named original call, nothing here substitutes for it.
//
// Lifetime. The original `aim` is a function static: built by the first getInstance, never
// rebuilt, destroyed at exit (AIManager D2 0x340639 frees the list nodes only). GS3DStuff::unload
// 0x2de944 and GS3DStuff::tearDown 0x2df426 run getInstance()->clean() 0x3406a9 (delete every
// controller, detach 17 / 18 / 20 / 21; the instance stays detached afterwards). Natively the
// EventManager it attaches to is the world session's (RetailSessionHost::events), so this owner
// lives with the session: build it BEFORE the session (so it is destroyed after the session's
// EventManager) and call clean() where GS3DStuff::unload / tearDown do. OG-372: like every AI site of
// the original (Application::GetInstance()->GetEventManager() at the call, e.g. clean 0x34070c / 0x340710),
// the manager's EventManager binding resolves `events` per call, so one owner serves successive sessions.

#include "retail_ai.h"
#include "retail_object_views.h"
#include "retail_raycast.h"
#include "world_host_spawn.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class RetailCharacter;
class RetailCharacterVehicle;
class RetailEventManager;
class RetailGameObjectManager;
class RetailHeightController;
class RetailHeightTerrain;
class RetailLockInstance;
class RetailPlayerObject;
class RetailPlayerObjectHost;
class RetailRandom48;
class RetailRandomPosition;
class RetailRandomPositionSource;
class RetailScenePoolTimer;
class RetailVehicle;
class RetailVehiclePhysicAttributes;
class RetailWantedLevelManager;
struct RetailLevelObjectTables;

// ---------------------------------------------------------------- other-cluster callees
// K17 (NPC / Character): the Character operations the AI binding hosts reach.
class RetailWorldAiCharacterCallees {
  public:
    virtual ~RetailWorldAiCharacterCallees() = default;
    // The NPC's OG-143 combat context (its RetailNpcCombatBinding and the K17 combat world).
    virtual RetailNpcCombatContext combat(RetailNpc &) = 0;
    virtual void show(RetailNpc &) = 0;                               // Character::show 0x2f4659
    virtual void getOutOfVehicle(RetailNpc &, bool, bool) = 0;        // Character::getOutOfVehicle 0x2f4ead
};

// K20 (NPC / combat vehicle seats): the Vehicle as an NPC's / Character's vehicle (Character +188).
class RetailWorldAiSeats {
  public:
    virtual ~RetailWorldAiSeats() = default;
    virtual std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) = 0;
};

// K45 (Vehicle PhysicAttributes): the RetailHeightController behind a Vehicle's +24 (the K45
// RetailVehiclePhysicAttributes), whose slot state PhysicAttributes::GetNextRandomPos reads.
class RetailWorldAiVehicleAttributes {
  public:
    virtual ~RetailWorldAiVehicleAttributes() = default;
    virtual RetailHeightController &heightController(RetailVehiclePhysicAttributes &) = 0;
};

// LevelObject::canSeeLevelObject 0x317381 (LevelObject.cpp; K10's RetailVehicleHost::
// canSeeLevelObject is the same original). OG-271: its production owner is RetailWorldLevelObjectSight
// below (retail_raycast.h: the b2World::Query / TestSegment loop over the PhysicsBodyData owners and
// PhysicAttributes::IntersectSegmentWithHeightMap 0x31da29 -> 0x31b9a9).
// castRay is LevelObject::CastRay 0x3179d5 (K18's RetailCharacterCombatHost::castRay reaches it
// through this owner): only the production owner answers it; a sight that is not the world's Box2D /
// height-map owner refuses it, naming the original.
class RetailWorldAiSight {
  public:
    virtual ~RetailWorldAiSight() = default;
    virtual bool canSeeLevelObject(RetailLevelObject &self, RetailLevelObject &other, RetailAiPoint &point) = 0;
    virtual bool castRay(RetailLevelObject &self, const RetailAiPoint &start, const RetailAiPoint &direction,
                         RetailAiPoint &point, RetailAiPoint &normal, RetailLevelObject *&object, bool detailed);
};

// OG-271: the owners LevelObject::canSeeLevelObject 0x317381 / CastRay 0x3179d5 read, resolved at each
// read (a world owner exists only once its load step has run).
struct RetailWorldSightOwners {
    std::function<b2World &()> world;                  // PhysicAttributes::s_world (InitWorld)
    std::function<RetailLevelObjectTables &()> tables; // LevelObject::s_type
    std::function<RetailPlayerObject *()> player;      // PlayerTest::GetPlayer 0x300dc9 (NULL before step 9)
    std::function<RetailLockInstance &()> lock;        // Lock::getInstance 0x2fd1cd (+4 target)
    // A PhysicsBodyData owner as its LevelObject (K23: RetailWorldContactHost::object).
    std::function<RetailLevelObject &(RetailPhysicsOwnerState &)> ownerObject;
    RetailSpawnSeatVehicles &seats;                    // K20: the Vehicle behind PlayerTest::getVehicle's seat
    RetailWorldAiVehicleAttributes &vehicleAttributes; // K45: the height controller behind a Vehicle's +24
};

// The production RetailWorldAiSight. A LevelObject's +24 PhysicAttributes is a Character's
// RetailCharacterPhysics height controller or a Vehicle's K45 controller (any other object's is
// refused); its PhysicsBodyData owner identity is the Character's actor owner state, the Vehicle's
// Box2DUserInfo owner or the Rocket's body owner (any other object has no body: no owner names it).
class RetailWorldLevelObjectSight final : public RetailWorldAiSight, private RetailRaycastHost {
  public:
    explicit RetailWorldLevelObjectSight(const RetailWorldSightOwners &);
    bool canSeeLevelObject(RetailLevelObject &self, RetailLevelObject &other, RetailAiPoint &point) override;
    bool castRay(RetailLevelObject &self, const RetailAiPoint &start, const RetailAiPoint &direction,
                 RetailAiPoint &point, RetailAiPoint &normal, RetailLevelObject *&object, bool detailed) override;

  private:
    b2World &world() override;
    RetailHeightPoint position(RetailRayObject) override;
    std::int32_t category(RetailRayObject) override;
    RetailHeightController &physicAttributes(RetailRayObject) override;
    const RetailPhysicsOwnerState *ownerIdentity(RetailRayObject) override;
    RetailRayObject ownerObject(const RetailPhysicsOwnerState &) override;
    RetailRayObject vehicleDriver(RetailRayObject) override;
    RetailRayObject player() override;
    RetailRayObject playerVehicle() override;
    RetailRayObject lockTarget() override;

    RetailWorldSightOwners o;
};

// K12 (SoundManager): NPC::triggerCombatSFX's `+140 = true; playEx(id, 0, false, 1.0f, 0, true,
// 1.0f, 0) 0x352b69; +140 = false` (RetailAudio does not model SoundManager +140).
class RetailWorldAiSound {
  public:
    virtual ~RetailWorldAiSound() = default;
    virtual void playCombatSfx(std::int32_t id) = 0;
};

struct RetailWorldAiDependencies {
    RetailWorldAiCharacterCallees &characters; // K17
    RetailWorldAiSeats &npcVehicles;           // K20
    RetailSpawnSeatVehicles &seats;            // K20: the Vehicle behind a Character +188 seat (OG-201)
    // K04: the Player's host (the session's RetailWorldPlayerHost, OG-190, built with the Player at
    // step 9), resolved per call: vehicleObject(name) for PlayerTest +312 / +368.
    std::function<RetailPlayerObjectHost &()> playerHost;
    RetailWorldAiVehicleAttributes &vehicleAttributes; // K45
    RetailWorldAiSight &sight;                 // LevelObject::canSeeLevelObject (K10 / K45)
    RetailWorldAiSound &sound;                 // K12
};

// ---------------------------------------------------------------- native owners
struct RetailWorldAiOwners {
    // Application::GetInstance() +0x38: the session's EventManager (RetailSessionHost::events).
    std::function<RetailEventManager &()> events;
    // PlayerTest::GetPlayer 0x300dc9: GS3DStuff::playerTest (NULL before GS3DStuff::load step 9).
    std::function<RetailPlayerObject *()> player;
    // WantedLevelManager::getInstance 0x2dba05 (RetailSessionHost::wantedInstance).
    std::function<RetailWantedLevelManager &()> wanted;
    // WantedLevelManager::_processWantedLevel 0x342e05 on that manager with the session's
    // RetailWantedHost (RetailSessionHost keeps it private).
    std::function<void()> processWantedLevel;
    // ScriptManager::getInstance()->isInCinematic() 0x33d04d (RetailSessionHost::inCinematic).
    std::function<bool()> inCinematic;
    // GameObjectManager::s_gom (GS3DStuff::load step 2; NULL before it).
    std::function<RetailGameObjectManager *()> gom;
    std::function<RetailLevelObjectTables &()> tables; // LevelObject::s_type
    // PhysicAttributes::s_heightmap / LoadArrays (GS3DStuff::load step 6; NULL before it).
    std::function<RetailHeightTerrain *()> terrain;
    std::function<RetailScenePoolTimer &()> timer;     // Application::GetDevice()->getTimer()
    RetailRandom48 &random;                            // libc lrand48: the application's one stream
    RetailWorldAiDependencies dependencies;
};

class RetailWorldAi;

// ---------------------------------------------------------------- ported callees
// GameObjectManager::spawnNPC(metatype, variant, chance) 0x316215: metatype -1 draws variant
// (lrand48() % 2 when -1), chance (lrand48() % 100 when -1) and a roll (lrand48() % 100) and maps
// them to a pedestrian metatype (or keeps -1); then SpawnGameObject(metatype) 0x315a15.
RetailLevelObject &retailGameObjectManagerSpawnNpc(RetailGameObjectManager &, RetailRandomPositionSource &, std::int32_t metatype,
                                                   std::int32_t variant, std::int32_t chance);
// The metatype spawnNPC selects (the part before SpawnGameObject), exposed for the oracle.
std::int32_t retailGameObjectManagerSpawnNpcMetatype(RetailRandomPositionSource &, std::int32_t metatype, std::int32_t variant,
                                                     std::int32_t chance);
// GameObjectManager::spawnNPCInVehicle(vehicle, metatype, behavior) 0x316331: spawnNPC(metatype,
// behavior, -1), npc vt+0x18 OnSpawn, Character::initInVehicle(vehicle) 0x2f48b1,
// AddGameObjectOfType(s_type[npc +36]) 0x314eed. initInVehicle's argument is the Vehicle as
// Character +188 (the K20 seat), resolved at that call.
RetailNpc &retailGameObjectManagerSpawnNpcInVehicle(RetailGameObjectManager &, RetailRandomPositionSource &,
                                                    RetailVehicle &, RetailWorldAiSeats &, std::int32_t metatype,
                                                    std::int32_t behavior);
// Vehicle::setDriver(Character*) 0x308e49: +696 = driver; then, for a non-NULL driver that is not
// the Player (Character::isPlayer 0x2f1999): +968 = GetMetatype() 0x316a51, +972 = Character +240.
// The native +696 store also carries the driver's physics identity (the contact record); +968 /
// +972 are RetailVehicle::setDriverRecord (Tuning::driverMetatype / driverBehavior).
void retailVehicleSetDriver(RetailVehicle &, RetailCharacter *driver);
// OG-693 (deviation, AI.md "The Player's stale driver word"): the Player leaves a Vehicle without one of the exits that
// run Vehicle::stopDriving 0x309189. PlayerTest::Respawn 0x3049e5 (a death or an arrest in the car) and
// Vehicle::OnDespawn 0x310e75 only store NULL in the Player's +192 (PlayerTest::setVehicle 0x301f01) and leave the
// Player in the Vehicle's +696. The original keeps that word through the SpawnPoint pool: the next cop car that is this
// object meets it at CopVehicleController::onEvent 0x341bda and disables the Player on foot. Here a Vehicle whose +696
// is the Player runs the stopDriving every other exit runs (its sounds, the tire trails, +696 = NULL, +344 bit 4, +4
// bit 4). Any other driver, and NULL, stay as they are.
// Returns whether the word was the Player's.
bool retailVehicleReleasePlayer(RetailVehicle &);

// ---------------------------------------------------------------- hosts
class RetailWorldAiWorld final : public RetailAiWorld {
  public:
    explicit RetailWorldAiWorld(RetailWorldAi &owner) : ai(owner) {}
    RetailAiObject player() override;                       // GetPlayer() +4, NULL without one
    std::uint32_t playerFlags240() override;                // PlayerTest +240 (Character +236)
    RetailAiObject playerVehicle() override;                // vt+0x1c PlayerTest::getVehicle 0x301231
    RetailAiPoint objectPosition(RetailAiObject) override;  // vt+0x30 GetPosition
    RetailAiObject playerUnknown312() override;             // PlayerTest +312 (nearVehicle)
    RetailAiObject playerUnknown368() override;             // PlayerTest +368 (moveToTarget)
    bool playerUnknown372() override;                       // PlayerTest +372 (car state) != 0
    std::int32_t &wantedLevel() override;                   // WantedLevelManager +8
    void processWantedLevel() override;                     // 0x342e05
    std::int32_t lrand48() override;
    RetailAiNpc *spawnNpcInVehicle(RetailAiVehicle &, std::int32_t metatype, std::int32_t flag) override; // 0x316331
    void gomRemove(RetailAiNpc &) override;                 // s_gom vt+0x8 Remove 0x314b29
    void gomAdd(RetailAiNpc &, std::int32_t) override;      // GameObjectManager::Add 0x31502d
    void invalidAiType(std::int32_t type) override;         // printf (AIManager::addAI 0x340455)
    RetailAiNpc *npc(RetailAiObject) override;
    RetailAiVehicle *vehicle(RetailAiObject) override;

  private:
    RetailWorldAi &ai;
};

class RetailWorldAiVehicleHost final : public RetailAiVehicleBindingHost {
  public:
    explicit RetailWorldAiVehicleHost(RetailWorldAi &owner) : ai(owner) {}
    RetailAiNpc *driverNpc(RetailVehicle &) override;               // Vehicle +696
    void setDriver(RetailVehicle &, RetailAiNpc *) override;        // Vehicle::setDriver 0x308e49
    RetailAiPoint nextRandomPos(RetailVehicle &, std::int32_t, std::int32_t, const RetailAiPoint &) override; // 0x31cf75

  private:
    RetailWorldAi &ai;
};

class RetailWorldAiNpcHost final : public RetailAiNpcBindingHost {
  public:
    explicit RetailWorldAiNpcHost(RetailWorldAi &owner) : ai(owner) {}
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailAiObject) override;  // K20
    RetailNpcCombatContext combat(RetailNpc &) override;                    // K17
    bool canSeeLevelObject(RetailNpc &, RetailAiObject, RetailAiPoint &) override; // 0x317381
    RetailAiPoint nextRandomPos(RetailNpc &, std::int32_t, std::int32_t, const RetailAiPoint &) override; // 0x31cf75
    bool sceneVisible(RetailNpc &) override;                                // +16 && isVisible
    void show(RetailNpc &) override;                                        // K17 0x2f4659
    void getOutOfVehicle(RetailNpc &, bool, bool) override;                 // K17 0x2f4ead
    void raiseNpcEvent(std::int32_t state, RetailNpc &) override;           // EvNPC(state, npc)

  private:
    RetailWorldAi &ai;
};

class RetailWorldAiCombatSfx final : public RetailAiCombatSfxHost {
  public:
    explicit RetailWorldAiCombatSfx(RetailWorldAi &owner) : ai(owner) {}
    std::uint32_t realTime() override;
    std::int32_t sfxRand48() override;
    void playSound(std::int32_t id) override; // K12
    std::vector<RetailAiCombatNpc *> category5Objects() override;

  private:
    RetailWorldAi &ai;
};

class RetailWorldAiDetect final : public RetailAiDetectHost {
  public:
    explicit RetailWorldAiDetect(RetailWorldAi &owner) : ai(owner) {}
    bool inCinematic() override;
    bool objectHasSceneNode(RetailAiObject) override;
    std::int32_t objectCategory(RetailAiObject) override;
    std::uint32_t objectMovementFlags(RetailAiObject) override;
    RetailAiObject objectVehicle(RetailAiObject) override;
    RetailAiPoint objectPosition(RetailAiObject) override;
    RetailAiObject detectPlayer() override;
    std::uint32_t detectPlayerFlags240() override;

  private:
    RetailWorldAi &ai;
};

// ---------------------------------------------------------------- the owner
class RetailWorldAi final : public RetailSpawnAiBindings {
  public:
    explicit RetailWorldAi(const RetailWorldAiOwners &);
    ~RetailWorldAi() override;
    RetailWorldAi(const RetailWorldAi &) = delete;
    RetailWorldAi &operator=(const RetailWorldAi &) = delete;

    // AIManager::getInstance 0x2dbae9: the first call builds the manager (AIManager() 0x340129:
    // attach 17, 18, 20, 21 on the session's EventManager); every call returns the same one.
    RetailAiManager &manager() override;
    bool managerBuilt() const { return aiManager != nullptr; }
    // GS3DStuff::unload 0x2de944 / tearDown 0x2df426: AIManager::getInstance()->clean() 0x3406a9.
    void clean();

    // The AI views of a LevelObject (RetailSpawnAiBindings, K22): its RetailAiNpcBinding /
    // RetailAiVehicleBinding. A view lives as long as this owner (the controllers hold it); a view
    // whose object died is retired (kept, never reused) when another object takes its address, and
    // the retired views are released by clean(). The lookup answers during the object's own
    // destruction (NPC D2 -> NPC::clean -> removeAI), as retail_object_views.h describes.
    RetailAiNpc &npc(RetailLevelObject &) override;
    RetailAiVehicle &vehicle(RetailLevelObject &) override;
    RetailAiNpcBinding &npcView(RetailNpc &);
    RetailAiVehicleBinding &vehicleView(RetailVehicle &);

    RetailWorldAiWorld &world() { return worldHost; }
    RetailWorldAiVehicleHost &vehicleHost() { return vehicleBindingHost; }
    RetailWorldAiNpcHost &npcHost() { return npcBindingHost; }
    RetailWorldAiCombatSfx &combatSfx() { return combatHost; }
    RetailWorldAiDetect &detect() { return detectHost; }
    RetailAiGlobals &globals() { return aiGlobals; } // NPC::s_combatSXFTimer
    const RetailWorldAiOwners &owners() const { return o; }

    // Owner reads the hosts share (each throws naming the original NULL dereference).
    RetailPlayerObject *player() const;
    RetailPlayerObject &requirePlayer(const char *caller) const;
    RetailGameObjectManager &requireGom(const char *caller) const;
    RetailRandomPosition &randomPosition(const char *caller);
    RetailLevelObject *vehicleObject(RetailCharacterVehicle *seat);

  private:
    RetailWorldAiOwners o;
    RetailWorldAiWorld worldHost{*this};
    RetailWorldAiVehicleHost vehicleBindingHost{*this};
    RetailWorldAiNpcHost npcBindingHost{*this};
    RetailWorldAiCombatSfx combatHost{*this};
    RetailWorldAiDetect detectHost{*this};
    RetailAiGlobals aiGlobals;
    // OG-245: the one owner of the per-NPC / per-Vehicle AI views (the K17 NPC host's aiBinding
    // delegates to npcView); see retail_object_views.h for the identity and retirement rules.
    RetailObjectViews<RetailAiNpcBinding> npcViews;
    RetailObjectViews<RetailAiVehicleBinding> vehicleViews;
    const RetailHeightTerrain *randomTerrain = nullptr;
    std::unique_ptr<RetailRandomPosition> random;
    std::unique_ptr<RetailAiEventManagerBinding> events;
    std::unique_ptr<RetailAiManager> aiManager; // AIManager::getInstance()::aim
};
