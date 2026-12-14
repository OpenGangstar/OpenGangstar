#pragma once

// OG-272: the GS3DStuff::update 0x2e078d list-0 / proximity callees (OG-267 notes, GS3DStuff::update
// step table rows 1, 5, 5a, 10 and 11) and the NPC overrides behind GameObjectManager::despawn:
//
//   GS3DStuff::checkForDespawn(LevelObject*)            0x2dd0c1 (called at 0x2e0880)
//   GS3DStuff::checkVehicleProximity(vector<Vehicle*>&) 0x2dc715 (0x2e0c00)
//   GS3DStuff::checkPickableProximity(vector<Item*>&)   0x2deba1 (0x2e0a3c)
//   Item::pickup()                                     0x2fcff9 (checkPickableProximity's callee)
//   Vehicle::initializeDriver() / resetDriver()        0x30a8bd / 0x30a1fd (GS3DStuff::s_vehicle, 0x2e07ba)
//   NPC::OnDespawn()                                   0x2fee69 (vt+0x1c, GameObjectManager::despawn)
//   NPC::disable()                                     0x2fec29 (vt+0x78, GameObjectManager::despawn)
//
// Each is a free function with the original's call order and float operations (/fp:strict) over a
// callee interface whose rows are the original's reads and calls (one row per original call; a
// field read is a row only where the native owner keeps the word elsewhere). The test drives them
// against tests/world_host_gs3d_original.inc (port/build/reviews/OG-272/og272_oracle.py, the
// retail ARM code under unicorn).
//
// Production: RetailWorldGs3d implements RetailGs3dWorld and the Vehicle / Item callees over the
// world session's owners (GameObjectManager, LevelObject::s_type, SpawnPoint statics, Lock, the
// EventManager, the K11 RetailWorldHud, GS3DStuff::playerTest, the eligible vehicle and pickable
// vectors and the K21 RetailWorldAi). RetailNpc::onDespawn / disable (retail_npc.cpp) implement
// RetailNpcDespawnCallees over the NPC's own words and owners. Callees with no native owner throw
// (see "Strict stops" in world_host_gs3d.cpp):
//   Vehicle::isDoorClear(bool, b2Body*) 0x30a731 (OG-273: the native RetailVehicle::isDoorClear);
//   Item::isUsable 0x2fc495, Item::add 0x2fca3d, Item::playPickupSound 0x2fcef9 (K27 Item);
//   Character::positionInVehicle(bool) 0x2f4a79 of an NPC driver (K19), Character::show 0x2f4659 of
//   the Player as a driver.
//
// Native representation (OG-255): PlayerTest +312 / +316 / +368 are the Player's object words
// (RetailPlayerScriptState::nearVehicle / moveToTarget, RetailPlayerObject::lastUsedVehicle;
// RetailPlayerObjectWords). A pointer compare with one of them is RetailPlayerObjectWords::holds (no
// dereference: a dead word equals no object); the +312 store issues the Vehicle's word, named or
// spawned (SpawnGameObject 0x315a15 deletes spawned names).

#include "retail_player_object_word.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class RetailEventManager;
class RetailGameObjectListEntity;
class RetailGameObjectManager;
class RetailItem;
class RetailLevelObject;
class RetailLockInstance;
class RetailPlayerObject;
class RetailSpawnPointSystem;
class RetailVehicle;
class RetailWorldAi;
class RetailWorldEligibleVehicles;
class RetailWorldHud;
class RetailWorldPlayerHost;
struct RetailLevelObjectTables;

// A LevelObject* as the original passes it (NULL allowed where the original allows it).
using RetailGs3dObject = RetailGameObjectListEntity *;
using RetailGs3dPoint = std::array<float, 3>;

// ------------------------------------------------------------------ GS3DStuff callees
class RetailGs3dWorld {
  public:
    virtual ~RetailGs3dWorld() = default;
    // ---- LevelObject reads and slots
    virtual std::uint32_t flags4(RetailGs3dObject) = 0;          // LevelObject +4
    virtual std::int32_t category(RetailGs3dObject) = 0;         // LevelObject::s_type[byte +0x24]
    virtual bool isDead(RetailGs3dObject) = 0;                   // vt+0x54
    virtual RetailGs3dPoint position(RetailGs3dObject) = 0;      // vt+0x30 GetPosition
    virtual std::int32_t npcState428(RetailGs3dObject) = 0;      // NPC +428
    virtual std::uint32_t npcFlags356(RetailGs3dObject) = 0;     // NPC +356
    virtual std::int32_t vehicleKind240(RetailGs3dObject) = 0;   // Vehicle +240
    virtual std::uint32_t vehicleFlags344(RetailGs3dObject) = 0; // Vehicle +344
    virtual std::int32_t vehicleRadius928(RetailGs3dObject) = 0; // Vehicle +928 (proximity half-extent)
    // ---- the Player (PlayerTest::GetPlayer 0x300dc9 / GS3DStuff::playerTest, the same s_player)
    virtual bool getPlayer() = 0;                       // the call; true when the Player exists
    virtual RetailGs3dPoint playerPosition() = 0;       // (player + 4) vt+0x30 GetPosition
    enum class PlayerField { moveToTarget368, nearVehicle312, lastUsedVehicle316 };
    virtual bool playerFieldIs(PlayerField, RetailGs3dObject) = 0; // PlayerTest +368 / +312 / +316 == object
    virtual void setPlayerNearVehicle(RetailGs3dObject) = 0;       // PlayerTest +312 store
    virtual RetailGs3dObject playerMoveToTarget() = 0;             // PlayerTest +368
    virtual std::uint32_t playerFlags240() = 0;                    // PlayerTest +240 (Character +236)
    virtual bool playerHasVehicle() = 0;                // (player + 4) vt+0xbc Character::getVehicle != NULL
    // player vt+0x1c PlayerTest::getVehicle 0x301231, then that Vehicle's vt+0x30 GetPosition.
    virtual RetailGs3dPoint playerVehiclePosition() = 0;
    // ---- SpawnPoint statics, GameObjectManager
    virtual RetailGs3dPoint outerCenterCivilian() = 0;            // SpawnPoint::s_outterCenterCiv
    virtual RetailGs3dPoint outerCenterCar() = 0;                 // SpawnPoint::s_outterCenterCar
    virtual RetailGs3dObject despawn(RetailGs3dObject) = 0;       // GS3DStuff::gom->despawn 0x316579
    // ---- the two GS3DStuff::update vectors
    virtual std::size_t vehicleCount() = 0;
    virtual RetailGs3dObject vehicle(std::size_t) = 0;
    virtual std::size_t pickableCount() = 0;
    virtual RetailGs3dObject pickable(std::size_t) = 0;
    // ---- other callees
    // Vehicle::isDoorClear(left, GS3DStuff::playerTest +184 collisionBody) 0x30a731.
    virtual bool isDoorClear(RetailGs3dObject vehicle, bool left) = 0;
    virtual bool hudIsNearShop() = 0;  // Application +0x4c CHudManager::isNearShop 0x323a45
    virtual void hudNearCar() = 0;     // CHudManager::nearCar 0x323aa5
    virtual void hudNotNearCar() = 0;  // CHudManager::notNearCar 0x323a8d
    virtual bool isInCinematic() = 0;  // ScriptManager::getInstance()->isInCinematic() 0x33d04d
    virtual void pickup(RetailGs3dObject item) = 0; // Item::pickup 0x2fcff9
};

// GS3DStuff::checkForDespawn(LevelObject*) 0x2dd0c1: the object to go on with (itself when kept,
// otherwise GameObjectManager::despawn's answer).
RetailGs3dObject retailGs3dCheckForDespawn(RetailGs3dWorld &, RetailGs3dObject object);
// GS3DStuff::checkVehicleProximity(std::vector<Vehicle*>&) 0x2dc715 over vehicle(0..count-1).
void retailGs3dCheckVehicleProximity(RetailGs3dWorld &);
// GS3DStuff::checkPickableProximity(std::vector<Item*>&) 0x2deba1 over pickable(0..count-1).
void retailGs3dCheckPickableProximity(RetailGs3dWorld &);

// ------------------------------------------------------------------ Item::pickup
class RetailItemPickupCallees {
  public:
    virtual ~RetailItemPickupCallees() = default;
    virtual bool unlocked() = 0;        // Item::unlocked 0x2fc12d
    virtual bool isUsable() = 0;        // Item::isUsable 0x2fc495
    virtual void add() = 0;             // Item::add 0x2fca3d
    virtual void playPickupSound() = 0; // Item::playPickupSound 0x2fcef9
    virtual void lock() = 0;            // Item::lock 0x2fc67d
};
void retailItemPickup(RetailItemPickupCallees &); // Item::pickup 0x2fcff9
// OG-490: Item::pickup 0x2fcff9 over one canonical RetailItem: Item::unlocked, Item::isUsable, Item::add,
// Item::playPickupSound and Item::lock are the Item's own (retail_level_object_kinds.h, OG-348). The session's
// GS3DStuff::checkPickableProximity (RetailWorldGs3d::pickup) and CityRender's item world (city_items.h) call it.
void retailItemPickup(RetailItem &);

// ------------------------------------------------------------------ Vehicle::initializeDriver
class RetailVehicleDriverCallees {
  public:
    virtual ~RetailVehicleDriverCallees() = default;
    virtual std::uint32_t flags344() = 0;        // Vehicle +344
    virtual bool hasName() = 0;                  // LevelObject +28 != NULL
    virtual RetailGs3dObject driver() = 0;       // Vehicle +696
    virtual std::int32_t driverMetatype() = 0;   // Vehicle +968
    virtual std::int32_t driverBehavior() = 0;   // Vehicle +972
    // GameObjectManager::s_gom->spawnNPCInVehicle(this, metatype, behavior) 0x316331.
    virtual RetailGs3dObject spawnNpcInVehicle(std::int32_t metatype, std::int32_t behavior) = 0;
    virtual void setDriver(RetailGs3dObject) = 0;                       // Vehicle::setDriver 0x308e49
    virtual void positionInVehicle(RetailGs3dObject, bool left) = 0;    // Character::positionInVehicle 0x2f4a79
    virtual void show(RetailGs3dObject) = 0;                            // Character::show 0x2f4659
};
void retailVehicleResetDriver(RetailVehicleDriverCallees &);      // Vehicle::resetDriver 0x30a1fd
void retailVehicleInitializeDriver(RetailVehicleDriverCallees &); // Vehicle::initializeDriver 0x30a8bd

// ------------------------------------------------------------------ NPC::OnDespawn / NPC::disable
// The bodies are in retail_npc.cpp (RetailNpc::onDespawn / disable bind them to the NPC).
class RetailNpcDespawnCallees {
  public:
    virtual ~RetailNpcDespawnCallees() = default;
    virtual bool isEnabled() = 0;                       // LevelObject::isEnabled 0x31683d
    virtual bool hasWeapon() = 0;                       // +308 != NULL
    virtual void removeAndDestroyWeapon() = 0;          // s_gom vt+0xc RemoveAndDestroy(+308)
    virtual void clearWeapon() = 0;                     // +308 = 0
    virtual std::uint32_t &flags356() = 0;              // +356
    virtual void raiseNpcEvent(std::int32_t state) = 0; // Application +0x38 EventManager::raise(EvNPC(16, state, this))
    virtual void tagForKill(bool) = 0;                  // NPC::tagForKill 0x2fd661
    virtual void taggedKilled() = 0;                    // ScriptManager::taggedKilled 0x33cfed
    virtual void removeAI() = 0;                        // AIManager::getInstance()->removeAI(this) 0x3407e5
    virtual void clearPathToFollow() = 0;               // NPC::setPathToFollow(NULL) 0x2fd539
    virtual void clearActivePath() = 0;                 // +332 = 0, +336 = 0
    virtual void characterOnDespawn() = 0;              // Character::OnDespawn 0x2f2a0d
    virtual void characterDisable() = 0;                // Character::disable 0x2f19b9
    // GameObjectManager::s_gom->GetFirst(0) 0x314ff5 and the +0xc next link.
    virtual RetailGs3dObject firstObject() = 0;
    virtual RetailGs3dObject nextObject(RetailGs3dObject) = 0;
    virtual std::int32_t category(RetailGs3dObject) = 0;     // LevelObject::s_type[byte +0x24]
    virtual bool targetsSelf(RetailGs3dObject) = 0;          // Character +260 == this
    virtual void clearTarget(RetailGs3dObject) = 0;          // vt+0xdc SetTarget(NULL) (NPC::SetTarget 0x3009d1)
    virtual bool getPlayer() = 0;                            // PlayerTest::GetPlayer 0x300dc9 != NULL
    virtual bool playerTargetsSelf() = 0;                    // PlayerTest +264 == this
    virtual void playerClearTargetRaw() = 0;                 // (player + 4) vt+0xdc Character::SetTarget(NULL) 0x2f147d
    virtual void playerSetTargetNull() = 0;                  // PlayerTest::_SetTarget(NULL, true) 0x301261
};
void retailNpcOnDespawn(RetailNpcDespawnCallees &); // NPC::OnDespawn 0x2fee69
void retailNpcDisable(RetailNpcDespawnCallees &);   // NPC::disable 0x2fec29

// ------------------------------------------------------------------ CollisionBodyDef (OG-279)
// GS3DStuff::CreateStaticBodies 0x2ddf79's definitions and GS3DStuff::updateVisibility 0x2dd7e1's
// activation of them. One entry per CollisionBodyDef (CollisionBodyDef::CollisionBodyDef 0x2db83d:
// bodies +0, bodyDefinitions +4, polygonDefinitions +8; the +0xd active byte is RetailVisibilityPass's
// flag), indexed as RetailVisibilityGraphNode::collision. The definitions are built from the step-4
// city's CreateStaticBodies markers (RetailVisibilityWorld::staticBodies) in the original's call order:
// a Plane marker by retailStaticPlaneDefinition, a Jump marker by RetailJumpSurfaceCatalog::append
// (which consumes the function-local static ID, retailGs3dCreateStaticBodiesID). The session owns one
// instance; its b2World is PhysicAttributes::s_world, which must outlive it.
//
// create(collision) is updateVisibility 0x2ddd0e..0x2ddd72: for each definition i, b2World::CreateBody
// (bodyDefinitions[i]), b2Body::CreateShape(polygonDefinitions[i]) (no SetMassFromShapes: a static body),
// bodies.push_back. destroy(collision) is 0x2dda52..0x2ddaf8: b2World::DestroyBody of every body, then
// bodies.used = 0. Reviewed safety adaptation (as retail_height.cpp's cliffs and RetailJumpSurfaceCatalog):
// a polygon whose AABB is outside the world's proxy range throws before any body of that CollisionBodyDef
// is created (Box2D 2.0.1 Release would keep a shape with no proxy). Strict stop: a definition whose values
// rest on a construction-time AbsoluteTransformation the city model does not reconstruct (none retail, OG-279b)
// is built (a Jump one still consumes its ID, in order) but create() / definition() throw for it.
class b2Body;
class b2World;
class RetailJumpSurfaceCatalog;
class RetailJumpSurfaceSequence;
struct RetailJumpSurfaceDefinition;
struct RetailVisibilityWorld;

// The function-local static `ID` of CreateStaticBodies (.bss 0x4b6a8c,
// _ZZN9GS3DStuff18CreateStaticBodiesEPN3irr5scene10ISceneNodeES3_S3_S3_E2ID): one per process, it
// persists across worlds and reloads.
RetailJumpSurfaceSequence &retailGs3dCreateStaticBodiesID();

class RetailGs3dCollisionBodies {
  public:
    RetailGs3dCollisionBodies(const RetailVisibilityWorld &, RetailJumpSurfaceSequence &, b2World &);
    ~RetailGs3dCollisionBodies(); // DestroyBody of the live bodies (the world outlives this)
    RetailGs3dCollisionBodies(const RetailGs3dCollisionBodies &) = delete;
    RetailGs3dCollisionBodies &operator=(const RetailGs3dCollisionBodies &) = delete;

    std::size_t size() const { return defs.size(); } // CollisionBodyDefs
    std::size_t definitions(std::int32_t collision) const;
    // False for a marker whose values the city model cannot determine
    // (RetailVisibilityWorld::StaticBodyMarker::freshPlacement): definition() and create() throw for it.
    bool fresh(std::int32_t collision, std::size_t index) const;
    const RetailJumpSurfaceDefinition &definition(std::int32_t collision, std::size_t index) const;
    const std::vector<b2Body *> &bodies(std::int32_t collision) const;
    void create(std::int32_t collision);
    void destroy(std::int32_t collision);

  private:
    struct Def {
        std::vector<const RetailJumpSurfaceDefinition *> order; // bodyDefinitions / polygonDefinitions
        std::vector<std::unique_ptr<RetailJumpSurfaceDefinition>> planes;
        std::unique_ptr<RetailJumpSurfaceCatalog> jumps;
        std::vector<b2Body *> bodies;
        std::vector<bool> fresh; // per definition
    };
    void requireFresh(const Def &, std::size_t index) const;
    Def &at(std::int32_t collision);
    const Def &at(std::int32_t collision) const;
    b2World &world;
    std::vector<Def> defs;
};

// ------------------------------------------------------------------ production
struct RetailWorldGs3dOwners {
    std::function<RetailPlayerObject *()> player;            // GS3DStuff::playerTest (NULL before step 9)
    std::function<RetailGameObjectManager *()> gom;          // GS3DStuff::gom (NULL before step 2)
    RetailLevelObjectTables &tables;                         // LevelObject::s_type
    std::function<RetailSpawnPointSystem *()> spawnPoints;   // SpawnPoint statics (NULL before step 2)
    RetailLockInstance &lock;                                // Lock::s_lock (GameObjectManager::despawn)
    std::function<RetailEventManager &()> events;            // Application +0x38
    RetailWorldHud &hud;                                     // Application +0x4c CHudManager
    std::function<bool()> inCinematic;                       // ScriptManager::isInCinematic 0x33d04d
    RetailWorldEligibleVehicles &vehicles;                   // GS3DStuff::update's vector<Vehicle*>
    const std::vector<std::weak_ptr<RetailLevelObject>> &pickables; // its vector<Item*>
    // K21: spawnNPCInVehicle's lrand48 stream and K20 seat view, Character::show of an NPC (K17).
    RetailWorldAi &ai;
    // K04 (step 9): Character::positionInVehicle of the Player (RetailPlayerHost::positionInVehicle).
    std::function<RetailWorldPlayerHost *()> playerHost;
};

class RetailWorldGs3d final : public RetailGs3dWorld {
  public:
    explicit RetailWorldGs3d(const RetailWorldGs3dOwners &owners) : o(owners) {}
    RetailWorldGs3d(const RetailWorldGs3d &) = delete;
    RetailWorldGs3d &operator=(const RetailWorldGs3d &) = delete;

    // GS3DStuff::update's rows.
    RetailGs3dObject checkForDespawn(RetailGs3dObject object) { return retailGs3dCheckForDespawn(*this, object); }
    void checkVehicleProximity() { retailGs3dCheckVehicleProximity(*this); }
    void checkPickableProximity() { retailGs3dCheckPickableProximity(*this); }
    // GS3DStuff::s_vehicle->initializeDriver() 0x30a8bd: s_vehicle is the session's Player object word (OG-255).
    void initializeDriver(RetailPlayerObjectWord vehicle);

    std::uint32_t flags4(RetailGs3dObject) override;
    std::int32_t category(RetailGs3dObject) override;
    bool isDead(RetailGs3dObject) override;
    RetailGs3dPoint position(RetailGs3dObject) override;
    std::int32_t npcState428(RetailGs3dObject) override;
    std::uint32_t npcFlags356(RetailGs3dObject) override;
    std::int32_t vehicleKind240(RetailGs3dObject) override;
    std::uint32_t vehicleFlags344(RetailGs3dObject) override;
    std::int32_t vehicleRadius928(RetailGs3dObject) override;
    bool getPlayer() override;
    RetailGs3dPoint playerPosition() override;
    bool playerFieldIs(PlayerField, RetailGs3dObject) override;
    void setPlayerNearVehicle(RetailGs3dObject) override;
    RetailGs3dObject playerMoveToTarget() override;
    std::uint32_t playerFlags240() override;
    bool playerHasVehicle() override;
    RetailGs3dPoint playerVehiclePosition() override;
    RetailGs3dPoint outerCenterCivilian() override;
    RetailGs3dPoint outerCenterCar() override;
    RetailGs3dObject despawn(RetailGs3dObject) override;
    std::size_t vehicleCount() override;
    RetailGs3dObject vehicle(std::size_t) override;
    std::size_t pickableCount() override;
    RetailGs3dObject pickable(std::size_t) override;
    bool isDoorClear(RetailGs3dObject vehicle, bool left) override;
    bool hudIsNearShop() override;
    void hudNearCar() override;
    void hudNotNearCar() override;
    bool isInCinematic() override;
    void pickup(RetailGs3dObject item) override;

  private:
    RetailPlayerObject &requirePlayer(const char *callee);
    RetailGameObjectManager &requireGom(const char *callee);
    RetailSpawnPointSystem &requireSpawnPoints(const char *callee);
    RetailWorldGs3dOwners o;
};
