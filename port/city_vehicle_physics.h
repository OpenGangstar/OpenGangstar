#pragma once

// OG-425: the CityRender (default Play path) player car as the original drives it. The car is a
// RetailVehicle (retail_vehicle.h: Vehicle::Load 0x30ff41, CreateBody 0x30fac9, Update 0x313b01,
// UpdatePhysic 0x30d6c9, stepPhysic 0x3116dd, step 0x30c035, collision 0x313385), the same
// implementation the retail session runs, stepped by RetailWorldUpdate (GS3DStuff::update's fixed
// 1/60 s loop) in its own Box2D world: PhysicAttributes::s_world of the CityTerrain's heightmap
// context, initialised by PhysicAttributes::InitWorld 0x31a951 with the game's ContactListener /
// ContactFilter (retail_contacts.h / retail_physics.h) and holding GS3DStuff::CreateStaticBodies
// 0x2ddf79's Plane and Jump bodies. CityPlayback::drive (city_view.cpp) maps the drive input to
// Vehicle::accelerate 0x307d31 / brake 0x307d49 / turn 0x307d61 as CDrivingControlHandler does and
// reads the pose back. See VEHICLE.md "OG-425".
//
// This file has no CityRender types: the playback passes its words in and reads them back.
//
// OG-435: every CityRender car is a Vehicle of the same world. In the original every enabled or spawned Vehicle owns
// its bodies in PhysicAttributes::s_world (Vehicle::init 0x30fedd calls CreateBody when +632 is NULL; enable 0x30bb65
// and OnSpawn 0x30bbbd run init; clean 0x310dcd, from disable / OnDespawn, destroys them), and GS3DStuff::update
// 0x2e078d steps every eligible Vehicle in one fixed loop. CityVehicleWorld therefore holds all of the world's
// CityVehiclePhysics and steps them together; car-car contacts reach ContactListener::Add 0x320351, which calls
// Vehicle::collision 0x313385 on both cars (0x3204ee, 0x3207e4) and raises EvPlayer(22, 4) when a metatype-38 car
// touches the player's car (0x32096e..0x3209c2). See VEHICLE.md "OG-435".

#include "city_assets.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class b2Body;
class b2ContactFilter;
class b2ContactListener;
class b2World;
class CityVehiclePhysics;
class RetailAudio;
class RetailHeightTerrain;
class RetailIrrlichtRandomizer;
class RetailRandom48;
class RetailVehicle;
class RetailAiEvent;
class RetailAiManager;
class RetailEventManager;
class RetailAiNpc;
class RetailAiVehicle;
class RetailEventReceiver;
class RetailLevelObject;
class RetailHeightController;
struct RetailPhysicsOwnerState;
class RetailColladaAnimatorDatabase;

// OG-463: the AIManager singleton (AIManager::getInstance 0x2dbae9, AIManager() 0x340129) of one CityRender session and
// the application EventManager its controllers attach to. The original has one AIManager for every AI object: its NPC
// list (+4) holds the fight NPCs' controllers (city_view.cpp CityFightAi, OG-423) and its vehicle list (+12) the
// VehicleControllers of the CityRender cars (CityVehicleWorld, OG-441); one EventManager::raise 0x35494d reaches the
// WantedLevelManager and every controller in attach order. See VEHICLE.md "OG-463".
//  - The WantedLevelManager attaches 22, 16 and 19 in its constructor (world load, before any controller); the
//    manager attaches a forwarder for it first, which calls `wanted` (CityRender binds WantedLevelManager::onEvent
//    0x343141). Nothing is called while `wanted` is empty (unit tests without a WantedLevelManager).
//  - The controllers' RetailAiWorld is one world: PlayerTest's answers come from the installed Player (the
//    CityPlayback, PlayerScope), the NPC and Vehicle lookups from the side that holds the object.
//  - GetPlayer() + 4 is one LevelObject (`playerObject`), the identity every controller compares targets with; it has a
//    scene node (the root node of the player's model, `adoptPlayerScene`) once a vehicle pursuit needs its position.
class CityAiManager {
  public:
    // PlayerTest as the controllers read it.
    class Player {
      public:
        virtual ~Player() = default;
        virtual bool exists() = 0;            // GetPlayer() names a player (the CityPlayback player pose)
        virtual bool seated() = 0;            // PlayerTest +240 & 0x400 (the seat bit)
        virtual RetailVehicle *vehicle() = 0; // PlayerTest::getVehicle 0x301231 (vt+0x1c): the car's Vehicle or NULL
        // OG-499: PlayerTest's GetPosition (vt+0x30) as this player places it (the CityPlayback player pose); nullopt:
        // the player LevelObject's own GetPosition.
        virtual std::optional<std::array<float, 3>> position() { return std::nullopt; }
        // OG-531: PlayerTest +312 (nearVehicle), +368 (moveToTarget) and +372 (the car state word != 0), as
        // CopVehicleController::onEvent 0x341a3d's EvNPCVehicle 23 case and Vehicle::isDrivenByPlayer (playSiren's guard
        // in _processAIFlags 0x312c82) read them. An object word the AI sides hold no LevelObject for answers
        // CityAiManager::foreignObject (it equals no AI object, as the original's other pointer). Unbound: throws.
        virtual RetailLevelObject *object312();
        virtual RetailLevelObject *object368();
        virtual bool carState372();
    };
    // The objects of one side of the manager (the NPC list's or the vehicle list's).
    class Side {
      public:
        virtual ~Side() = default;
        virtual RetailAiNpc *npc(RetailLevelObject *) { return nullptr; }
        virtual RetailAiVehicle *vehicle(RetailLevelObject *) { return nullptr; }
        // vt+0x30 GetPosition of an object only this side knows (a fight NPC token); nullopt otherwise.
        virtual std::optional<std::array<float, 3>> objectPosition(RetailLevelObject *) { return std::nullopt; }
        // The application lrand48 stream as this side reaches it (NULL when it has none at this call).
        virtual RetailRandom48 *random48() { return nullptr; }
        // PlayerTest's position when this side has the player (the fight NPCs' CityPlayback player).
        virtual std::optional<std::array<float, 3>> playerPosition() { return std::nullopt; }
        // NPC +428 of an NPC this side knows (an EvNPC subject); nullopt otherwise.
        virtual std::optional<std::int32_t> npcCategory(RetailLevelObject *) { return std::nullopt; }
    };

    CityAiManager();
    ~CityAiManager();
    CityAiManager(const CityAiManager &) = delete;
    CityAiManager &operator=(const CityAiManager &) = delete;

    RetailAiManager &manager();
    RetailEventManager &eventManager(); // the controllers' EventManager (Application +0x38's)
    const RetailAiManager &manager() const;
    void raise(const RetailAiEvent &event); // EventManager::raise 0x35494d
    // The WantedLevelManager's onEvent 0x343141 (attached first for 22, 16 and 19).
    std::function<void(const RetailAiEvent &)> wanted;
    // OG-499: WantedLevelManager +8 and _processWantedLevel 0x342e05 as the cop units read them (RetailAiWorld::
    // wantedLevel / processWantedLevel: CopController 0x341381, CopVehicleController 0x341a3d). Unbound: the read
    // throws (no WantedLevelManager in this session).
    std::function<std::int32_t &()> wantedLevel;
    std::function<void()> processWantedLevel;
    // OG-499: the positions of the session's native stand-in cops that hold, in the original, a CopController (a
    // SpawnPoint NPC with +428 3: SpawnPoint::spawn's AIManager::addAI(npc, 0) 0x306966, until NPC::die's EvNPCDeath
    // or its despawn's EvNPCDespawn removes it) or a CopVehicleController (a cop traffic car: addAI(vehicle, 0)
    // 0x3069ba), in their attach order. On EvPlayer(22, 2) each one's onEvent runs the cops' rule
    // (retailCopHearsPlayerShot, then retailAiRaiseWantedLevel(1)); their pursuit stays the native stand-in.
    // Unbound with `wanted` bound: an EvPlayer(22, 2) throws (std::logic_error). OG-524 / OG-531: a cop with its own
    // controller (a SpawnPoint officer's CopController, a cop traffic car's CopVehicleController) is not listed: its
    // onEvent hears the shot itself.
    std::function<std::vector<std::array<float, 3>>()> nativeCops;
    // OG-531: libc lrand48's one application stream for a controller draw outside every side's scope (a police car's
    // CopVehicleController::onEvent 0x341a3d's pursue lrand48 in WantedLevelManager::_processWantedLevel's EvWantedLevelChanged raise,
    // outside a world frame). Asked after the sides; empty or NULL: the draw throws.
    std::function<RetailRandom48 *()> applicationRandom48;
    // NPC +428 of an EvNPC subject (the WantedLevelManager reads it), through the NPC side.
    std::int32_t npcCategory(RetailLevelObject *npc);
    // OG-531: a LevelObject no side of the manager knows, standing for a PlayerTest +312 / +368 object word that names a
    // CityRender object without an AI identity (Player::object312 / object368): it compares unequal to every AI object.
    RetailLevelObject *foreignObject();
    // OG-531: CopVehicleController::onEvent 0x341a3d's EvNPCVehicle 23 crew (GameObjectManager::spawnNPCInVehicle
    // 0x316331 of a FatCop, metatype 48, then Character::getOutOfVehicle(true, false) 0x2f4ead). OG-537: `spawnCrew`
    // (the renderer's crew slots, vulkan.cpp) spawns the FatCop NPC seated in the car and returns its AIManager NPC.
    // Without it, or when it answers NULL (no idle FatCop slot, counted by the renderer; the OPENGANGSTAR_OG537_NO_CREW
    // review diagnostic), the crew is held as before OG-537: the call returns a held crew NPC whose getOutOfVehicle is
    // counted here (crewHeld) and whose other members throw. The controller then runs the rest of its case (clearOnAlert,
    // +344 = 0, EvVehicleDeactivated). See WANTED.md "OG-537".
    std::function<RetailAiNpc *(RetailVehicle &)> spawnCrew;
    std::uint64_t crewHeld() const;

    void setNpcSide(Side *side);     // CityFightAi (one at a time)
    // OG-501: the SpawnPoint pedestrians' side (CityPedestrianAi, one at a time): the NPCs of their controllers
    // (SpawnPoint::spawn's AIManager::addAI(npc, 0) 0x306966), asked after the fight NPCs' side.
    void setPedestrianSide(Side *side);
    void setVehicleSide(Side *side); // a CityVehicleWorld (one at a time)
    Side *vehicleSide() const;
    // The Player the controllers read during a call (PlayerScope); `fallback` answers outside every scope (a manager a
    // CityVehicleWorld created for itself, without a CityPlayback).
    class PlayerScope {
      public:
        PlayerScope(CityAiManager &ai, Player &player);
        ~PlayerScope();
        PlayerScope(const PlayerScope &) = delete;
        PlayerScope &operator=(const PlayerScope &) = delete;

      private:
        CityAiManager &ai;
        Player *saved;
    };
    Player *fallback = nullptr;

    RetailLevelObject *playerObject(); // GetPlayer() + 4 (always the same object)
    RetailLevelObject *playerVehicleObject(); // the installed Player's getVehicle, NULL without one
    void adoptPlayerScene(const CityActor &player);
    bool playerHasScene() const;
    void placePlayer(const std::array<float, 3> &position); // LevelObject::SetPosition (vt+0x40), with a scene only

    struct Impl;

  private:
    std::unique_ptr<Impl> state;
};

// One GS3DStuff::CreateStaticBodies 0x2ddf79 body branch the default path's scene walk reached (a Plane or
// Jump mesh node with four vertices in an AddXRef'd scene), with the values that branch reads.
struct CityStaticBodySource {
    bool jump = false;
    std::string identity;      // a unique name for errors
    std::string ownerIdentity; // the CollisionBodyDef owner (one per AddXRef'd scene instance)
    std::string uid;           // the marker node's mesh UID
    std::array<std::array<float, 3>, 4> verticesCm{}; // getMeshBuffer(0)->getPosition(0..3), mesh-local
    std::array<std::uint16_t, 3> indices345{};        // getIndices()[3..5] (Plane branch)
    // RetailSceneMatrix words (retail_scene.h; this header stays free of Box2D for city_view.h's users).
    std::array<float, 16> current{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};   // the marker's getAbsoluteTransformation
    std::array<float, 16> placement{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // the transform node's (FindAMesh) absolute transformation
    std::array<std::array<float, 3>, 2> placementBox{}; // the transform node's getTransformedBoundingBox
};

// The world part: PhysicAttributes::InitWorld's ContactListener / ContactFilter over the default path's
// one vehicle, and the static bodies. Owned by the CityTerrain heightmap context, created before its
// b2World's first body (InitWorld requires an empty world).
class CityVehicleWorld {
  public:
    CityVehicleWorld();
    ~CityVehicleWorld();
    CityVehicleWorld(const CityVehicleWorld &) = delete;
    CityVehicleWorld &operator=(const CityVehicleWorld &) = delete;

    b2ContactListener &listener();
    b2ContactFilter &filter();
    // GS3DStuff::CreateStaticBodies' CollisionBodyDef definitions of `sources` for `world`, once per world
    // (later calls with the same world return). No body exists until updateActive.
    void createStaticBodies(b2World &world, const std::vector<CityStaticBodySource> &sources);
    // GS3DStuff::updateVisibility 0x2dd7e1's body half: the bodies of each CollisionBodyDef exist while it is
    // visible. Deviation (VEHICLE.md OG-425): the default path has no GS3DStuff visibility octree; a
    // CollisionBodyDef counts as visible while its bodies' box meets the square of `halfExtentCm` around
    // `center` (the car), which CityVehiclePhysics::advance sizes from the camera's far plane (GS3DStuff::load
    // 9000) and calls each frame before the physics loop.
    void updateActive(const std::array<float, 3> &center, float halfExtentCm);
    std::size_t staticBodies() const;
    std::size_t vehicles() const; // OG-435: the CityVehiclePhysics registered in this world
    // OG-427: the Vehicles of the CityVehiclePhysics registered in this world, in registration order.
    std::vector<RetailVehicle *> vehicleList() const;
    // OG-487: the Vehicle of a CityVehiclePhysics registered in this world that is `object` (an address compare: a car
    // that left the world is not read), and the one whose physics owner `owner` is (a Box2D body's PhysicsBodyData
    // owner). NULL: none.
    RetailVehicle *vehicleOf(const RetailLevelObject *object) const;
    RetailVehicle *vehicleOfOwner(const RetailPhysicsOwnerState &owner) const;
    // OG-595: the CityVehiclePhysics registered in this world whose Vehicle is `car` (an address compare), as the shared
    // owner that holds it; NULL: none.
    std::shared_ptr<CityVehiclePhysics> physicsOf(const RetailVehicle &car) const;
    // OG-441: the AIManager vehicle controllers (VehicleController / CopVehicleController) that drive this world's
    // Vehicles (AIManager +12, the list AIManager::addAI(Vehicle*) 0x340305 appends to).
    std::size_t aiControllers() const;
    // OG-441: EventManager::raise(EvPlayer(state)) 0x35494d as the vehicle controllers receive it
    // (VehicleController::onEvent 0x342585 case 22: state 9 / 10 retarget a pursuit between the player and the
    // player's vehicle). PlayerTest raises 9 when the player gets in a car and 10 when he gets out.
    void raisePlayerEvent(std::int32_t state);
    // OG-441: the player's LevelObject position (the CityRender player pose) for an on-foot pursuit target
    // (CityVehiclePhysics::chasePlayer); ignored before a chase created it.
    void setPlayerPosition(const std::array<float, 3> &position);
    // OG-463: the session's one AIManager (CityPlayback::aiManager). A world that reaches the AI before any bind
    // creates a manager of its own (unit tests), whose Player is this world's driving car. Rebinding a world whose cars
    // hold controllers in another manager throws.
    void bindAi(std::shared_ptr<CityAiManager> manager);
    CityAiManager &aiManager();
    // OG-509: CColladaDatabase::constructAnimator 0x298068 for Vehicle::loadExplosion 0x309045 (the "./anim_car_explode.bdae"
    // animator, +952 / +956) of the cars created after this bind (the renderer's one animator database; NULL: none, the
    // explosion timeline stays NULL as for a missing resource). The database must outlive the world's cars.
    void setExplosionAnimators(RetailColladaAnimatorDatabase *database);
    // OG-472: called with each Vehicle of this world just before ~CityVehiclePhysics destroys it (the port frees
    // a car the original keeps: RetailWorldDriveWellVehicles::release). Empty: nothing is told.
    void setVehicleReleased(std::function<void(RetailVehicle &)> released);
    // OG-485: the world frames stepped so far (by any car's advance or stepCharacters).
    std::uint64_t frames() const;
    // OG-485: the Characters' bodies registered in this world (CityCharacterBody), the player's included.
    std::size_t characterBodies() const;
    // OG-644: PlayerTest::GetPlayer()'s Box2DUserInfo owner of this world (category 8), the live owner of the jump
    // state (RetailJumpController) of the player's PhysicAttributes, which are made before his body.
    RetailPhysicsOwnerState &playerPhysicsOwner();
    // OG-485: GS3DStuff::update 0x2e078d's physics part in a frame no car stepped the world: every Vehicle of the world
    // (Update, the fixed UpdatePhysic / b2World::Step / stepPhysic loop, step), then the player's velocity zeroed and
    // PlayerTest::UpdateSceneNode (CityCharacterBody::CharacterBodyHost::afterPhysics). `center` replaces the advancing
    // car's position for updateVisibility's static bodies (the player's). Throws without a registered car or Character.
    void stepCharacters(double deltaMs, const struct CityVehicleCallees &callees,
                        struct CityVehicleStatistics &statistics, const std::array<float, 3> &center);

    struct Impl;
    Impl &impl() { return *state; }

  private:
    std::unique_ptr<Impl> state;
};

// OG-485: a Character's persistent Box2D body in PhysicAttributes::s_world (VEHICLE.md "OG-485").
//  - Character::initPhysic 0x2f4465 (an NPC at its Enable: NPC::init 0x2fdaad calls it when +4 has bit 0 or 0x80):
//    CreateBody 0x2f4514 at GetPosition() / 100 with allowSleep false (0x2f4502), a circle of radius 0.5
//    (0x3f000000), density 1, friction 0.3, restitution 0, filter category 4 (0x2f4572; 2 for the player, 0x2f45e6),
//    mask 0xffff, group = its PhysicAttributes' pool index + 1 (0x2f4580), SetMassFromShapes 0x2f45ac and its
//    Box2DUserInfo {the Character, FindAMesh(sceneNode)}.
//  - PlayerTest(b2World*) 0x303701: new PhysicAttributes(1, NULL) 0x3038c4, CreateBody 0x303900 at (0, 0) with
//    allowSleep true (the def's +0x28 byte is r9 = 1), the same circle with category 2 (0x303956), mask 0xffff
//    (r1 = -1, 0x303796) and group = PhysicAttributes index + 1 (0x303960..0x303966), SetMassFromShapes 0x303986,
//    then SetMass 0x3039a0 with {0.01 (0x3c23d70a), the shape centre, the shape inertia (+0x7c)}: a car pushes the
//    player and the player cannot push a car.
//  - Character::updatePosition 0x2f42cd: the Character's position is body +4 / +8 x 100 (0x2f42f6..0x2f4320) with the
//    scene Z kept; Character::cleanPhysic 0x2f2fe1 (Character::clean, from Character::disable 0x2f19b9) and NPC::Update's
//    dead release (0x2fffe0..0x30001a, animation -1) delete the user data and DestroyBody.
//  - Character::removeCollisions 0x2f2b69 / resetCollisions 0x2f3091: the shapes' filter zeroed (each shape whose mask
//    is set) and restored, each with b2World::Refilter.
// A body's CharacterBodyHost is the CityRender Character as ContactListener::Add 0x320351 and the world frame reach it;
// it is bound by its owner before every world frame (an unbound body reached by a contact or a frame throws).
// It is a port-side adapter, not an original interface: CityRender's Characters are playback words, no RetailCharacter.
// The retail session never makes a CityCharacterBody and must not bind this interface (OG-641, WORLD_LOAD.md): its
// NPC / PlayerTest objects own their bodies (RetailActorPhysics) and RetailWorldContactHost (world_host_contacts.h)
// answers the same ContactListener calls from the objects. host_inventory therefore lists these methods `adapter`.
class CityCharacterBody {
  public:
    // The Character as ContactListener::Add's characterVehicle and retarget reach it (K23 contacts, as
    // RetailContactHost's Character records) and the world frame's hooks.
    class CharacterBodyHost {
      public:
        virtual ~CharacterBodyHost() = default;
        // ContactListener::Add's characterVehicle (0x320a46..0x320bd0): LevelObject::GetFront / GetRight, isDying,
        // isDead, getHealth, Character::hitByCar 0x2f6299 (after the record's +196 store), the NPC's SetTarget(the car)
        // or, for the player, CControlManager::lock, and PlayerTest::onObjectKilled 0x304c05 of an NPC the player's
        // car killed.
        virtual std::array<float, 3> front() = 0;
        virtual std::array<float, 3> right() = 0;
        virtual bool dying() = 0;
        virtual bool dead() = 0;
        virtual std::int32_t health() = 0;
        virtual void hitByCar(std::int32_t direction, float amount, RetailVehicle &vehicle) = 0;
        virtual void setTarget(RetailVehicle &vehicle) = 0;
        virtual void lockPlayerControls() = 0;
        virtual void killedByPlayerVehicle() = 0;
        // PlayerTest +372 (Add's player guard, 0x320404), read at each record read; the player's body only.
        virtual std::uint32_t playerCarState372() = 0;
        // Add / Persist's NPC retarget against a body without an owner (retargetNpc): NPC +428, the path, +356, and the
        // destination calls. `position` is GetPosition.
        virtual std::int32_t npcCategory428() = 0;
        virtual bool npcHasPathToFollow() = 0;
        virtual std::uint32_t npcFlags356() = 0;
        virtual std::array<float, 3> position() = 0;
        virtual std::array<float, 3> destination() = 0;
        virtual void setDestination(const std::array<float, 3> &point, std::int32_t limitCm) = 0;
        virtual void runToLocation(const std::array<float, 3> &point) = 0;
        // The world frame's hooks: before the fixed loop (a pose another owner placed: Character::SetPosition's body
        // part, place) and after it (PlayerTest::UpdateSceneNode for the player; after the velocity reset).
        virtual void beforePhysics(CityCharacterBody &) {}
        virtual void afterPhysics(CityCharacterBody &) {}
    };

    // `attributes`: the Character's PhysicAttributes whose pool index + 1 is the shape's group (NULL: a one-slot
    // PhysicAttributes of the body's own, as initPhysic news one for an NPC without one, 0x2f45ea).
    CityCharacterBody(CityVehicleWorld &world, b2World &b2, RetailHeightTerrain &terrain, bool player,
                      const std::array<float, 3> &positionCm, const class RetailHeightController *attributes);
    ~CityCharacterBody();
    CityCharacterBody(const CityCharacterBody &) = delete;
    CityCharacterBody &operator=(const CityCharacterBody &) = delete;

    bool player() const;
    bool alive() const; // false once the world went (its destructor destroyed the body)
    void bind(CharacterBodyHost *host);
    CharacterBodyHost *host() const;
    // Character::SetPosition 0x2f2c61's body part: SetXForm(position / 100, angle) and Refilter of every shape.
    void place(const std::array<float, 3> &positionCm);
    // OG-697: a step of a Character whose path another owner samples (the target of a SpyTarget). The original moves a
    // walking NPC's body by its velocity (Character::updateAnimation 0x2f3489), without a Refilter, so its contacts live on:
    // a car's sensor keeps counting him and _processAIFlags brakes. place() would end them in every frame.
    void walk(const std::array<float, 3> &positionCm);
    void setLinearVelocity(float x, float y); // m/s (b2Body::SetLinearVelocity: a member store, no wake)
    // NPC::Update 0x2ffe0d's reset of a live NPC's body (0x2ffef4..0x2ffefc): +0x48 (the angular velocity), then
    // +0x44 / +0x40 (the linear velocity) = 0, member stores without a wake.
    void zeroNpcVelocity();
    // Character::updateAnimation 0x2f3489's root-motion store: a non-zero velocity first wakes the body (the inlined
    // b2Body::WakeUp at 0x2f37cc..0x2f37d6: flags &= ~0x8 (e_sleepFlag), sleepTime = 0), then +0x40 / +0x44.
    void setRootVelocity(float x, float y);
    std::array<float, 2> linearVelocity() const;
    // OG-487: b2Body +0x48 (GetAngularVelocity / SetAngularVelocity, a member store without a wake), the word
    // zeroNpcVelocity resets first (a contact's friction spins a circle).
    float angularVelocity() const;
    void setAngularVelocity(float radiansPerSecond);
    void wakeUp();
    std::array<float, 2> positionCm() const; // Character::updatePosition: body +4 / +8 x 100
    void removeCollisions();
    void resetCollisions();
    bool collisionsRemoved() const;
    void setGroupIndex(std::int16_t group); // the player's PhysicAttributes created after the body (CityRender)
    // The Box2DUserInfo reads of ContactFilter::ShouldCollide 0x31dc7d: GetPosition().Z and the stored root height
    // (the category-5 / player interval), and the FindAMesh node's transformed box.
    void setVertical(float positionZCm, float rootHeightCm, float boxLowerCm, float boxUpperCm);
    float mass() const;
    std::int16_t groupIndex() const;
    std::uint16_t categoryBits() const;
    // The Box2DUserInfo owner (the player's: the world's PlayerTest identity, category 8; an NPC's: category 5).
    const RetailPhysicsOwnerState &owner() const;
    // OG-612: the b2Body (PlayerTest +184 collisionBody for the player; Character::initPhysic's body for an NPC), kept
    // with or without its collisions (removeCollisions zeroes the filter only). NULL once the world went.
    b2Body *collisionBody() const;
    // OG-612: Character::CheckDestination 0x2f2135 (PlayerTest::Update's call 0x304f5a passes the Character at
    // PlayerTest +4) over this body: LevelObject::canGoToPoint 0x317fb5 (retailCheckDestination, the one shared body)
    // with the Character as its LevelObject: s_type (+0x24 byte, the owner's category: 8 for the player, 5 for an NPC),
    // the Box2DUserInfo owner the candidate filter skips (this body's), `positionCm` = GetPosition (vt+0x30, stored as
    // the owner's positionZCm like RetailVehicle's steering actor) and the PhysicAttributes index (+0x18 ->[0], the
    // shape group - 1). `destinationCm` is Character +0x5c. Returns +0x74 (reachable); `adjustedCm` receives +0x68.
    // Throws without a body or with group 0 (port-side guard: no PhysicAttributes index bound yet; retail initPhysic
    // always allocates PhysicAttributes, and a NULL +0x18 would fault at 0x31821c on the first category-0 shape).
    bool checkDestination(const std::array<float, 3> &positionCm, const std::array<float, 3> &destinationCm,
                          std::array<float, 3> &adjustedCm);
    // OG-644: the jump state of the Character's PhysicAttributes, which ContactFilter::ShouldCollide's
    // SetCurrentJumpShape 0x31ccf1 writes when the body enters a Jump surface. `jump`: the one its height query
    // composes (the player's PhysicAttributes; its owner must be this body's); NULL: the one of the PhysicAttributes
    // initPhysic made for an NPC (0x2f45ea), whose heights then go through composeHeight. Until it is bound, entering a
    // Jump surface throws: a stored ramp that no height query reads would leave the Character under it.
    void bindJump(class RetailJumpController *jump);
    // PhysicAttributes::GetHeight 0x31ff49's jump part at `pointCm`, slot 0, over CityRender's ordinary ground height:
    // the ramp's height when it is above, else `ordinaryCm`; from 1500 cm it clears the ramp. No bound state: ordinaryCm.
    float composeHeight(const std::array<float, 3> &pointCm, float ordinaryCm);
    // ContactListener::Add's Character +196 (lastHitVehicle): set by characterVehicle, cleared by
    // Character::switchCombatAnimation's 164 end (the player's hit-by-car clear) here.
    bool hitByVehicle() const;
    void clearHitByVehicle();
    // OG-489: Character +196 as NPC::isUnderCar 0x2fde51 reads it: the Vehicle of this world whose owner the contact
    // stored. NULL: none (hitByVehicle false), the world went, or (hitByVehicle true) the car left the world: the
    // original's despawned pooled Vehicle, disabled (getCollisionRect leaves the caller's zeroed corners).
    RetailVehicle* lastHitVehicle() const;

    struct Impl;
    Impl &impl() { return *state; }

  private:
    std::unique_ptr<Impl> state;
};

// The playback words a frame reads and writes (CityVehiclePose and CityPlayback's statistics).
struct CityVehicleFrame {
    std::array<float, 3> position{}; // cm, LevelObject::GetPosition
    float yawDegrees = 0;            // CityRender heading (sin yaw, -cos yaw) = the body's front, -R.col2
    float speed = 0;                 // cm/s, +976 signed by the travel direction (getVelDirec)
    float steeringDegrees = 0;       // the steering joint angle (Vehicle::Update's front wheel rotation)
    std::int32_t gear = 1;           // +368, -1 while reversing (the playback's gear word)
    std::int32_t health = 0;         // Vehicle +health after Vehicle::collision
    bool airborne = false;           // unknown505
    std::int32_t physicsSteps = 0;   // the frame's fixed 1/60 s UpdatePhysic / b2World::Step iterations
    // OG-434: Vehicle +901 (explosionFinished). Vehicle::Update's death-water branch sets it (with health 0 and +421)
    // instead of exploding; the explosion's postExplosion 0x30a2ad is its other writer.
    bool explosionFinished = false;
    std::array<float, 2> deformation{}; // OG-435: the front / rear damage words (CityVehiclePhysics::deformation)
};

// PlayerTest's statistics and the AchievementManager calls the Vehicle reaches (the playback words).
struct CityVehicleStatistics {
    std::int32_t distanceDriven = 0;  // PlayerTest +472
    std::int32_t driftDistance = 0;   // PlayerTest +476
    std::int32_t jumpDistance = 0;    // PlayerTest +480
    std::uint32_t kilometers = 0;     // AchievementManager::recordKmDriven count
    std::int32_t longestJumpMeters = 0;  // AchievementManager::recordJump (setMaxStat 16)
    std::vector<std::int32_t> drifts;    // AchievementManager::recordDrift(metres), one per finished drift
    std::uint32_t jumpMask = 0;          // AchievementManager::recordOnJump (updateMaskStat 41)
    unsigned highestSpeedKmh = 0;        // AchievementManager::recordVehicleSpeed
    std::int32_t peakDamage = 0;         // AchievementManager::recordDamage
    std::uint32_t destroyedVehicles = 0; // AchievementManager::recordDestroyedVehicle calls (death water)
};

// The CityRender callees of the Vehicle (the application lrand48 stream and SoundManager).
struct CityVehicleCallees {
    RetailRandom48 *random48 = nullptr; // libc lrand48 (impact sounds); required when reached
    RetailAudio *audio = nullptr;       // SoundManager; null: CityRender has no audio device, nothing plays
    // OG-441: irr::os::Randomizer::rand 0x1e07ed (the application's one Randomizer), which Vehicle::_processAIFlags
    // 0x312081 draws for a pursuit's side offset (flags344 0x100000); required when reached.
    RetailIrrlichtRandomizer *randomizer = nullptr;
    std::function<void()> killPlayer;   // PlayerTest::GetPlayer()->health = 0; required when reached
    // OG-435: EventManager::raise(EvPlayer(state)) 0x35494d of ContactListener::Add 0x32099e..0x3209c2 (state 4: a
    // metatype-38 car touched the player's car); required when reached.
    std::function<void(std::int32_t)> raisePlayerEvent;
    // OG-509: the parts of Vehicle::explode 0x3130a1 that reach other objects, for a car whose own explode runs
    // (CityVehiclePhysics::setOwnsExplosion; Vehicle::Update 0x313b01's dead timer, 0x313c32..0x313c60):
    //  - Explosion::applyExplosionDamage 0x32f769 (0x31325a: the source, its GetPosition, radius 700, damage 800) over the
    //    CityRender LevelObjects; `explosionPreflight` first answers whether every victim the query returns has an owner
    //    (Vehicle::explode's callees are checked before any of them runs, retail_vehicle_explosion.h): it throws the
    //    victim's RetailScriptError stop itself;
    //  - Explosion::drawExplosion 0x32f6dd (0x313240: the position and (50, 50, 50)): the one explosion node and
    //    Explosion::s_cameraShakeTimer = 1000.
    // Required when reached (an exploding world car without them throws std::logic_error).
    std::function<void(RetailVehicle &source, const std::array<float, 3> &position, float radius, std::int32_t damage)>
        applyExplosionDamage;
    std::function<void(RetailVehicle &source, const std::array<float, 3> &position, float radius)> explosionPreflight;
    std::function<void(const std::array<float, 3> &position, const std::array<float, 3> &size)> drawExplosion;
    // OG-484: PlayerTest::getVehicle 0x301231 returns NULL in this frame: ScriptManager::isInCinematic (0x301238), the
    // player's +0x178 clear (0x301244; PlayerTest::stopDriving clears it, finishedStopDriving and setVehicle set it
    // again) and no skipped blocking commands (0x301254). Every getVehicle read of the world frame (Vehicle::Update's
    // speed, jump and damage records, the explosion's killPlayer, the collision sound, a pursuit's race limit, the
    // ContactListener's player car) then finds no player car, though the car still drives (`driving`).
    bool playerVehicleHidden = false;
    // OG-541 review: ScriptManager::areBlockingCommandsSkipped 0x33d03d in this frame (the mission cinematics' +0x14,
    // CityPlayback::blockingCommandsSkipped): Vehicle::immobilize 0x30a23e / mobilize 0x30a3f4 leave the masses alone.
    bool blockingCommandsSkipped = false;
};

class CityVehiclePhysics : public std::enable_shared_from_this<CityVehiclePhysics> {
  public:
    // Vehicle(int) + Vehicle::Load 0x30ff41 of the car's Structs::Car record (objectType 3) over the actor's
    // model and skins, CreateBody in `heightmap`'s world, then the pose: SetRotation / SetPosition and
    // PhysicAttributes::Init 0x3200f9 on the ground triangle. `navigation` is the heightmap's nav_mesh_arrays.bin:
    // its materialBuffers are PhysicAttributes::MATERIAL_TYPE_* after LoadArrays 0x319ed5 (the values UpdatePhysic's
    // water / cliff and Update's death-water tests read), not the pre-LoadArrays .data image.
    CityVehiclePhysics(const CityActor &actor, const CityVehicleDefinition &record, RetailHeightTerrain &terrain,
                       const CityNavigation &navigation,
                       b2World &world, CityVehicleWorld &contacts, const std::array<float, 3> &position,
                       float yawDegrees, std::optional<CityNavigation::TriangleRef> ground, std::int32_t health);
    ~CityVehiclePhysics();
    CityVehiclePhysics(const CityVehiclePhysics &) = delete;
    CityVehiclePhysics &operator=(const CityVehiclePhysics &) = delete;

    // A pose another owner placed (a script MoveTo / teleport, a staging): SetRotation, SetPosition (Vehicle::
    // SetPosition 0x30bc4d resets the bodies), Stop 0x309ead and PhysicAttributes::Init on the ground triangle.
    void teleport(const std::array<float, 3> &position, float yawDegrees,
                  std::optional<CityNavigation::TriangleRef> ground);
    // OG-495: a placement with only vt+0x48 SetRotation (Vehicle::SetRotation 0x30b649) and vt+0x40 SetPosition
    // (Vehicle::SetPosition 0x30bc4d), as ScriptManager::setState's last-used car relocation does (0x33f47c / 0x33f48a):
    // no Stop, no body wake-up and no PhysicAttributes::Init (the height controller keeps its triangle).
    void place(const std::array<float, 3> &position, float yawDegrees);
    // OG-495: PhysicAttributes::GetHeight 0x31ff49 (point, slot 0, detailed false) of the car's PhysicAttributes (+0x18).
    float height(const std::array<float, 3> &point);
    void stop();                       // Vehicle::Stop 0x309ead
    void setHealth(std::int32_t value); // Vehicle +health (another owner's damage)
    // Vehicle::setDriver(player) + startDriving 0x311149 / stopDriving 0x309189.
    void setDriving(bool driving);
    bool driving() const { return isDriving; }
    // One game frame: the drive input (CDrivingControlHandler: throttle > 0 accelerate, < 0 brake; steer
    // turn(steer > 0, |steer|)), then the world's frame: RetailWorldUpdate::advance over every Vehicle of the world
    // (Update, then the fixed UpdatePhysic / Step / stepPhysic loop; OG-435: GS3DStuff::update's eligible vector, in
    // registration order) and each Vehicle's step. The CityPlayback car is the car that advances its world.
    CityVehicleFrame advance(double deltaMs, float throttle, float steer, const CityVehicleCallees &callees,
                             CityVehicleStatistics &statistics);
    // OG-435: the pose the world's last frame left (no step).
    CityVehicleFrame frame() const;
    // OG-435 adapter (VEHICLE.md "OG-435"): a car whose drive is a CityRender mover (the SpawnPoint traffic's
    // CityAmbientDrive, the race rival's CityRace, the Cooper's pursuit), not the vehicle AI that drives it in the
    // original. While it follows, each call places the Vehicle at the mover's pose (SetRotation / SetPosition, as
    // teleport, PhysicAttributes::Init when the ground triangle changed) and gives its three bodies the mover's
    // velocity over `deltaMs` (a rigid motion, so the contacts see it move); the world's next frame then steps it
    // as every other Vehicle. The car stops following (held) while
    //  - Vehicle::collision marked it hit (+511 bit 0, 0x313532: a non-player car above 10 km/h): UpdatePhysic's
    //    stop-drag (+511 bit 0 at 0x30decc skips the drive; 0x30eefc.. damps the wheel bodies; vt+0x70 Stop and
    //    +511 = 0 at 0x30efe6..0x30eff2) then brakes it to Stop, as the original's AI car loses its drive until then;
    //  - it is dead (health <= 0);
    //  - its chassis touches a Vehicle that is not a following car (it cannot drive through it).
    // A held car is not placed: the world steps it alone. Returns false while held, when the caller's mover must
    // take the Vehicle's pose instead of moving; once the hold ends, resynchronize() tells the mover to continue from
    // the Vehicle's pose.
    bool follow(const std::array<float, 3> &position, float yawDegrees, double deltaMs,
                std::optional<CityNavigation::TriangleRef> ground);
    void setFollowing(bool value); // a car that follows a mover (false: parked, the Vehicle alone)
    bool following() const;
    bool held() const;   // following and held (see follow)
    bool resynchronize(); // whether the hold ended since the last call (the mover continues from the Vehicle's pose)
    std::size_t worldVehicles() const; // the Vehicles of this car's world (CityVehicleWorld::vehicles)

    // ---- OG-441: the original vehicle AI (VEHICLE.md "OG-441"). A car the AI drives is not a follower: its own
    // Vehicle::Update 0x313b01 runs Vehicle::_processAIFlags 0x312081 (accelerate / brake / turn towards +248 through
    // CheckDestination 0x309429's adjusted point), and the controller (retail_ai.h) answers its EvNPCVehicle raises.
    // Race::addOpponent 0x3387f9's Vehicle part: +776 = speedKmh * 1000 / 3600, setPathToFollow 0x307f69 (a Path of
    // `waypoints`, Path::Load's signed integer XYZ), AIManager::removeAI 0x340671, addAI(vehicle, RaceDriving = 1)
    // 0x340305, Vehicle::setSpeed 0x30bccd, then +344 |= 0x10000000. showHighlight(0) and displayOnMinimap are the
    // caller's (CityRender's race marker and minimap).
    void raceOpponent(const std::vector<std::array<float, 3>> &waypoints, float speedKmh);
    // Race::evaluate 0x338891's opponent test: getPathToFollow() && getSize() == getCurrentWaypoint().
    bool racePathFinished() const;
    // VehicleChasePlayer 0x33afda's Vehicle part (after the driver's initInVehicle): removeAI, addAI(vehicle, 8),
    // +140 = the player's vehicle when PlayerTest +240 has 0x400 and getVehicle answers one, else the player;
    // +344 |= 0x400800, then |= (lrand48() & 1 ? 0x100000 : 0x200000); with a target +776 = +188 and +344 |= 0x1000.
    // PlayerTest +240 & 0x400 with getVehicle is the world's driving car (CityPlayback's seated car). The on-foot
    // target is the player's LevelObject: `player`'s model as its scene node (CityRender draws the player from that
    // actor), placed at `playerPosition` (setPlayerPosition each frame).
    void chasePlayer(RetailRandom48 &random, const CityActor &player, const std::array<float, 3> &playerPosition);
    // CityVehicleWorld::setPlayerPosition of this car's world (the on-foot target's pose for the next world frame).
    void placePlayer(const std::array<float, 3> &position);
    // OG-531: GetPlayer() + 4 with its scene node (CityAiManager::adoptPlayerScene) at `position`, as chasePlayer's: the
    // on-foot target of a CopVehicleController pursuit (_processAIFlags reads its GetPosition and its scene node).
    void adoptPlayerScene(const CityActor &player, const std::array<float, 3> &position);
    // SpawnPoint::spawn 0x3067d5's traffic part (group 3, after PhysicAttributes::Init): Vehicle::setSpeed 0x30bccd
    // (+776 = lanes * maxSpeed / 5 and the bodies' velocity along the front), then AIManager::addAI(vehicle, 0).
    void spawnTraffic(RetailRandom48 &random); // the application lrand48 stream addAI's GetNextRandomPos draws
    // AIManager::removeAI(Vehicle*) 0x340671 (Vehicle::clean / disable / OnDespawn run it first).
    void removeAi();
    // The controller's state (VehicleController +4), none when no controller drives this car.
    std::optional<std::uint32_t> aiState() const;
    std::size_t worldAiControllers() const; // CityVehicleWorld::aiControllers of this car's world
    // The world frames stepped so far (any car's advance). An AI car's owner steps the world itself (advance with no
    // input: the car does not drive) in a frame no CityPlayback car stepped it, as GS3DStuff::update steps every
    // Vehicle whether or not the player has one.
    std::uint64_t worldFrames() const;
    // OG-524 / OG-531: UpdatePhysic's siren tail calls of this kind-3 (police) car (0x30f1ee off, 0x30f266 on; every
    // UpdatePhysic step of a kind-3 car takes one of them).
    std::uint64_t sirenOffCalls() const;
    std::uint64_t sirenOnCalls() const;
    // OG-531: Vehicle::playSiren 0x312021 calls (SoundManager::playEx(241, loop) of the siren) of this car.
    std::uint64_t sirenPlays() const;
    // The CityVehiclePose deformation words the collisions of the last advance raised (Vehicle::collision's
    // repairVisualState branch 0x3134c0: front target 0 when the impact faces the front, else rear 1).
    std::array<float, 2> deformation() const;
    void setDeformation(const std::array<float, 2> &frontRear);
    std::uint32_t collisions() const; // Vehicle::collision calls so far (ContactListener::Add dispatches)
    // PhysicInfo[0]'s selected s_heightmap triangle (none before the first selection).
    std::optional<CityNavigation::TriangleRef> groundTriangle() const;

    RetailVehicle &vehicle();
    const RetailVehicle &vehicle() const;
    // OG-595: the Vehicle as an owner that a seat view (RetailWorldNpcVehicle, Character +188) can watch.
    std::weak_ptr<RetailVehicle> vehicleIdentity() const;

    // ---- OG-546: the doors (VEHICLE.md "OG-546"). They are RetailVehicle's own: openDoor 0x313a7d, openDoorFromInside
    // 0x3139f9, closeDoor 0x30a58d and doorTransitionCallback 0x313955 over the two animators Vehicle::Load adds to the
    // scene root; the world's frame advances their timelines. The Vehicle's sounds reach the SoundManager of the world
    // frame's callees: a caller that opens a door outside one (inWorldFrame false) plays sound 122 itself.
    bool inWorldFrame() const;
    // False without the world's animator database (setExplosionAnimators): opening a door then throws.
    bool hasDoorAnimators() const;
    // The clip a door that is not closed (+1002 / +1003) stands in, and the time in it; none for a closed door.
    struct DoorClip {
        std::string name;
        std::uint32_t timeMs = 0;
    };
    std::optional<DoorClip> movedDoor(bool left) const;

    // ---- OG-509: the car's own dead timer and explode (VEHICLE.md "OG-509"). A CityRender car that is not the
    // CityPlayback car (a SpawnPoint traffic or parked car, the race rival, the Cooper's car) runs Vehicle::Update
    // 0x313b01's damage and dead branches and Vehicle::explode 0x3130a1 itself: its repairGlass (+816, p_smoke_00) and
    // repairLight (+896, p_fire_00) nodes exist when its model has dummy_p_smoke_00-node (Vehicle::grabSceneNode
    // 0x310499's pool grabs), so hasNode(repairLight) answers true and the 5000 ms timer explodes the dead car. The
    // CityPlayback car's are CityVehiclePose::updateExplosion / CityMissionCarExplosion (vulkan.cpp): false.
    void setOwnsExplosion(bool value);
    bool ownsExplosion() const;
    // SpawnPoint::spawn 0x3067d5's tail (0x306904..0x306916): LevelObject +28 delete[] (an unnamed object; Vehicle::Update's fade
    // 0x313b1e tests it).
    void releaseName();
    // The node and scene words Vehicle::Update and explode wrote (the renderer draws from them).
    struct EffectNode {
        bool visible = false;           // ISceneNode vt+0x50 setVisible
        bool lighting = true;           // GS3DStuff::SetMaterialFlag(node, 2 EMF_LIGHTING, value) 0x2dc0ed
        std::int32_t materialType = 0;  // GS3DStuff::SetMaterialType 0x2dc0a5
        std::int32_t timelineMs = 0;    // ITimelineController::jumpTo (vt+0xc)
        float timelineScale = 0;        // ITimelineController::setScale (vt+0x48)
        std::uint32_t jumps = 0;        // jumpTo calls (each one restarts the node's animation there)
        // OG-511: the controller's range (getStartTime / getEndTime) Vehicle::Update read before its jump: the node's
        // timeline runs from the jump at timelineScale and holds at these ends (a one-shot: loop off at the grab).
        std::int32_t timelineStartMs = 0, timelineEndMs = 0;
    };
    struct Effects {
        EffectNode glass, light;           // repairGlass (p_smoke_00) / repairLight (p_fire_00); none: no smoke dummy
        bool hasEffectNodes = false;       // the model's dummy_p_smoke_00-node (grabSceneNode +816 / +896 exist)
        // OG-531: +884, the cop_lights.bdae pool node Vehicle::grabSceneNode 0x310499 grabs with the smoke and fire nodes
        // (SetMaterialFlag(siren, 2, false), setVisible(false)) and hangs under the model's cop_lights-node; UpdatePhysic's
        // siren tail of a kind-3 car writes its words (on 0x30f266: SetMaterialFlag 0x200 / 2 false, SetMaterialType 13,
        // setVisible(true), timeline setLoop(true) / jumpTo(start) / setScale(1), only while it is hidden; off 0x30f1ee:
        // setVisible(false), setLoop(false), jumpTo(start), setScale(0)). It exists with the smoke dummy (hasSirenNode).
        EffectNode siren;
        bool hasSirenNode = false;
        bool sirenBackfaceCulling = true;  // SetMaterialFlag(siren, 0x200 EMF_BACK_FACE_CULLING, false) of the on tail
        bool sirenLooping = false;         // ITimelineController::setLoop of the on (true) / off (false) tail
        bool sceneLighting = true;         // SetMaterialFlag(scene, 2, false) of explode's effects (0x3130ec)
        std::optional<std::uint32_t> sceneColor, interiorColor; // GS3DStuff::SetColor (explode: 0xff231919)
        std::int32_t sceneMaterialType = 0; // Update's fade: SetMaterialType(scene, 25)
        std::optional<std::uint8_t> sceneAlpha; // Update's fade: GS3DStuff::SetAlpha(scene, alpha, 0)
        bool wheelsHidden = false;         // Vehicle::hideWheels 0x3090b0 (postExplosion)
        bool skinning = false, interiorShown = false, backfaceCulling = true; // explode's, repair's and the doors' toggles
        bool explosionAnimation = false;   // the +952 animator added to the scene (explode's 0x31312a)
        std::uint32_t fireSounds = 0;      // SoundManager::playEx(119, loop) calls (the dead branch's fire sound)
    };
    const Effects &effects() const;
    // OG-511: the Vehicle scene's node `uid` (the car model's node of that name, under the scene root +16) while explode's
    // +952 animator runs on that scene (Effects::explosionAnimation): its relative transformation
    // (getRelativeTransformation 0x2738b1: the animator's position / rotation tracks), and its own visible flag (the
    // CVisibility tracks; Vehicle::hideWheels 0x3090b0's GS3DStuff::SetVisibility 0x2dc038 reaches the wheel mesh nodes
    // through the renderer's wheel ranges instead). None while no explosion animation runs or the scene has no such node.
    // OG-546: also, while a door is open (Effects::skinning), a node that a door animator's track names.
    struct SceneNodeWords {
        std::array<float, 16> relative{}; // a RetailSceneMatrix
        bool visible = true;
    };
    std::optional<SceneNodeWords> explosionSceneNode(const std::string &uid) const;
    // OG-537: the Vehicle words Character::initInVehicle 0x2f48b1, positionInVehicle 0x2f4a79 and positionAtDoor read:
    // the scene node's (+16) absolute transformation (vt+0x38 getAbsoluteTransformation, EM4CONST_COPY), the left or
    // right door dummy's (+316 / +320, dummy_door_front_left / right-node), GetPosition, GetRight / GetFront and
    // isLowVehicle 0x308ef1. Each node's absolute transformation is its parent chain's product of the relative ones the
    // car's last UpdateSceneNode left (ISceneNode::updateAbsolutePosition), as the render pass leaves the cached words.
    // Throws without the scene or the dummy (the original's NULL dereference).
    struct SeatFrame {
        std::array<float, 16> absolute{}, door{}; // RetailSceneMatrix
        std::array<float, 3> position{}, right{}, front{};
        bool low = false;
    };
    SeatFrame seatFrame(bool left) const;
    // The +4 word (bit 0x800: Vehicle::Update's fade end, checkForDespawn despawns at once).
    std::uint32_t flags4() const;

    struct Impl;

  private:
    std::unique_ptr<Impl> state;
    bool isDriving = false;
};

// CityRender heading of a body angle (radians): the body's front -R.col2 = (sin a, -cos a).
float cityVehicleYawDegrees(float bodyAngle);
