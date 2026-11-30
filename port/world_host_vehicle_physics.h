#pragma once

// OG-197 (HOST_INVENTORY.md cluster K09): RetailWorldVehiclePhysics, the vehicle-physics part of
// the world hosts. It is
//
//   * the production RetailSpawnVehicleCallees and RetailSpawnPhysicCallees of OG-201's K22 host
//     (world_host_spawn.h): Vehicle::clean 0x310dcd, Vehicle::setSpeed 0x30bccd,
//     PhysicAttributes::Init 0x3200f9 and PhysicAttributes::GetHeight(p, 0, false) 0x31ff49 on the
//     spawned Vehicle or NPC;
//   * the K09 part of RetailVehicleHost that the K08 facade (world_host_vehicle.h) forwards to:
//     each method below is named after the RetailVehicleHost override it answers.
//
// The Vehicle-side bodies are RetailVehicle::clean / setSpeed (retail_vehicle.h) and the
// PhysicInfo bodies are RetailHeightController::init / setLaneOrdinalFromPosition
// (retail_height.h). The callees owned by other clusters are constructor dependencies: the
// AIManager and the AI views (K21, OG-201's RetailSpawnAiBindings) and the RetailHeightController
// behind a Vehicle's PhysicAttributes (K45, RetailVehicleAttributeControllers). See VEHICLE.md
// "OG-197".

#include "retail_vehicle.h"
#include "world_host_spawn.h"

#include <array>
#include <cstdint>
#include <functional>

class RetailActorSceneNode;
class RetailEventManager;
class RetailHeightController;
class RetailPlayerObject;
class RetailRandom48;
class RetailScenePoolTimer;
class RetailTrailManager;

// K45 (Vehicle PhysicAttributes): the shared height owner that the K45 RetailVehiclePhysicAttributes
// (RetailVehicleHost::createPhysicAttributes(5, body), Vehicle +24) is built over. PhysicAttributes
// ::Init, ::GetHeight and Vehicle::setSpeed read and write its PhysicInfo[0] state.
class RetailVehicleAttributeControllers {
  public:
    virtual ~RetailVehicleAttributeControllers() = default;
    virtual RetailHeightController &heightController(RetailVehiclePhysicAttributes &) = 0;
};

struct RetailWorldVehiclePhysicsOwners {
    RetailSpawnAiBindings &ai;                     // K21: AIManager::getInstance 0x2dbae9 and the Vehicle's AI view
    RetailSpawnSeatVehicles &seats;                // K20: the Vehicle behind the Player's seat (OG-201)
    RetailVehicleAttributeControllers &attributes; // K45
    // Application::GetInstance() +0x38: the session's EventManager (RetailSessionHost::events).
    std::function<RetailEventManager &()> events;
    // GS3DStuff::s_TrailMgr (RetailSessionHost::trailManager; NULL before GS3DStuff::load step 12).
    std::function<RetailTrailManager *()> trails;
    RetailRandom48 &random;                        // libc lrand48: the application's one stream
    // PlayerTest::GetPlayer 0x300dc9: GS3DStuff::playerTest (NULL before GS3DStuff::load step 9).
    std::function<RetailPlayerObject *()> player;
    std::function<RetailScenePoolTimer &()> timer; // Application::GetDevice()->getTimer()
};

// GS3DStuff::SetVisibility 0x2dc039 (no native owner; ported here): node vt+0x98
// getMaterialCount() != 0 -> vt+0x50 setVisible(visible); then every child in list order.
void retailGs3dSetVisibility(RetailActorSceneNode &, bool visible);

class RetailWorldVehiclePhysics final : public RetailSpawnVehicleCallees, public RetailSpawnPhysicCallees {
  public:
    explicit RetailWorldVehiclePhysics(const RetailWorldVehiclePhysicsOwners &);
    RetailWorldVehiclePhysics(const RetailWorldVehiclePhysics &) = delete;
    RetailWorldVehiclePhysics &operator=(const RetailWorldVehiclePhysics &) = delete;

    // ---- RetailSpawnVehicleCallees (K22)
    // Vehicle::clean 0x310dcd: AIManager::getInstance()->removeAI(this) 0x340671 over the K21
    // manager and view, then RetailVehicle::clean.
    void clean(RetailVehicle &) override;
    // Vehicle::setSpeed 0x30bccd: RetailVehicle::setSpeed over the K45 controller of its +24.
    void setSpeed(RetailVehicle &) override;

    // ---- RetailSpawnPhysicCallees (K22): LevelObject +24 of the spawned object.
    void init(RetailLevelObject &, std::uint16_t material, std::uint16_t triangle,
              const RetailSpawnVector &position) override; // RetailHeightController::init
    float height(RetailLevelObject &, const RetailSpawnVector &position) override; // height(p, 0, false)
    // The height owner of LevelObject +24: a Vehicle's K45 controller, a Character's
    // RetailCharacterPhysics controller. Anything else (or a NULL +24) throws.
    RetailHeightController &physicInfo(RetailLevelObject &);

    // ---- K09 part of RetailVehicleHost (the K08 facade forwards these overrides)
    // GetPlayer()->getVehicle() (vt+0x1c PlayerTest::getVehicle 0x301231): NULL when the Player has
    // no vehicle (or a cinematic hides it), else the K20 seat's Vehicle. Every original call site
    // tests GetPlayer() first: no Player throws.
    RetailVehicle *playerVehicle();
    // UpdatePhysic's light mounts: Vehicle +848 && +852 (grabSceneNode's dummy_light_01/02-node;
    // Load never writes them) and their +856 / +868 offsets.
    bool hasLightMounts(RetailVehicle &);
    std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &);
    void toggleInterior(RetailVehicle &, bool);        // Vehicle::toggleInterior 0x307e2d
    void enableBackfaceCulling(RetailVehicle &, bool); // Vehicle::enableBackfaceCulling 0x308045
    void setWheelsVisible(RetailVehicle &, bool);      // Vehicle::showWheels 0x309079 / hideWheels 0x3090b1
    std::int32_t lrand48();                            // libc lrand48
    std::int32_t carSoundMode(RetailVehicle &);        // +448 (RetailVehicleSoundFeed::mode)
    std::uint32_t realTime();                          // device->getTimer()->getRealTime()
    // EventManager::raise(EvVehicleDeactivated(this)) 0x35494d (startDriving 0x311180, clean 0x310e50).
    void vehicleDeactivated(RetailVehicle &);
    void startCarSounds(RetailVehicle &);              // startDriving 0x3111c0: +448 = 1, +452 = 1
    // ISceneNode vt+0xac setRotation(quaternion) 0x272a05 of a vehicle node (step: the shadow +672).
    void setNodeRotation(RetailVehicle &, RetailVehicleNode, const RetailSceneQuaternion &);
    RetailTrailManager &trailManager();                // GS3DStuff::GetTrailMgr 0x2daced

    // The scene node a RetailVehicleNode names on this vehicle (grabSceneNode's identities and the
    // LevelObject scene root); NULL throws (every K09 caller dereferences it).
    static RetailActorSceneNode &node(RetailVehicle &, RetailVehicleNode, const char *caller);

  private:
    RetailWorldVehiclePhysicsOwners o;
};
