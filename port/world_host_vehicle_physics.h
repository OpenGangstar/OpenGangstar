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
#include <vector>

class RetailActorSceneNode;
class RetailAiWorld;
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

// Character +196 lastHitVehicle for Vehicle::notifyHitNPCofDespawn 0x30a311, which calls
// npcLastHitVehicles() and then playerLastHitVehicle() (0x30a322..0x30a354) and clears each Character's
// +196 that names the Vehicle's owner identity as it reaches it.
class RetailVehicleLastHitCharacters {
  public:
    virtual ~RetailVehicleLastHitCharacters() = default;
    // The Character +196 of each GameObjectManager::GetFirst(0) object whose s_type is 5, in list order.
    virtual std::vector<RetailCharacterLastHitVehicle *> npcLastHitVehicles() = 0;
    // PlayerTest::GetPlayer 0x300dc9 +0xc8 (the Player's Character +196).
    virtual RetailCharacterLastHitVehicle &playerLastHitVehicle() = 0;
};

struct RetailWorldVehiclePhysicsOwners {
    RetailSpawnAiBindings &ai;                     // K21: AIManager::getInstance 0x2dbae9 and the Vehicle's AI view
    // K21 (OG-197 continuation): the PlayerTest +368 row (RetailAiWorld::playerUnknown368: the moveToTarget
    // name through the K04 vehicleObject and the seat view), the K10 +312 / +372 rows' owner.
    RetailAiWorld &aiWorld;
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
    // K23 (OG-274): the Character +196 words of Vehicle::notifyHitNPCofDespawn 0x30a311
    // (RetailWorldContactCharacters, world_host_contacts.h).
    RetailVehicleLastHitCharacters &lastHit;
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

    // ---- OG-197 continuation: the UpdatePhysic light / siren tail, _resetLights, enableSkinning and the
    // ~Vehicle 0x311499 Player teardown. The light nodes are the grabbed pool roots of +832..+844
    // (car_light_00 x2, car_light_01 x2; RetailVehiclePooledScene::lights) and +884 (cop_lights, siren);
    // a "first timeline" is (*node->getAnimators().begin())->getTimelineCtrl() (vt+0x44) with no size
    // test (retailFirstAnimatorTimeline). The material calls are GS3DStuff::SetMaterialFlag 0x2dc0ed /
    // SetMaterialType 0x2dc0a5 (setRetailActorMaterialFlag / setRetailActorMaterialType, OG-234).
    // Vehicle::_resetLights 0x30805d: for the pairs (+832, +836) and (+840, +844), when both are
    // non-NULL: SetMaterialFlag(a, 512, false), (b, 512, false), (a, 2, false), (b, 2, false),
    // SetMaterialType(a, 13), (b, 13), a / b vt+0x50 setVisible(false).
    void resetLights(RetailVehicle &);
    // UpdatePhysic 0x30e948: repairVisualState (+908) +0x3c entry word +0x14, the rear damage weight
    // (RetailVehicle::damageWeight(1)); a NULL +908 throws (the original dereferences it).
    float rearDamage(RetailVehicle &);
    // UpdatePhysic 0x30e9b6..0x30ea04: +848 vt+0xb4 setPosition(rear), then +852 setPosition(front).
    void setLightMounts(RetailVehicle &, const RetailVehiclePoint &rear, const RetailVehiclePoint &front);
    // UpdatePhysic 0x30f904 (+132 == 3, reverse) / 0x30f99c (+132 == 1, forward): setVisible over
    // +832..+844 in order (3: false, false, true, true; 1: true, true, false, false), then the shown
    // pair's first timelines tA, tB; when both are non-NULL: tA.jumpTo(tA +0x10), tB.jumpTo(tB +0x10),
    // tA.setScale(1), tB.setScale(1). Any other direction throws (UpdatePhysic calls only 3 and 1).
    void selectLights(RetailVehicle &, std::int32_t direction);
    // UpdatePhysic 0x30ea3a..0x30eb24 (flags344 bit 1 clear, both mounts present): +832..+844
    // setVisible(false); t0..t3 their first timelines; when all four are non-NULL: t0.jumpTo(t0 +0x10),
    // t1.jumpTo(t1 +0x10), t0 / t1 setScale(0), t2.jumpTo(t0 +0x10), t3.jumpTo(t1 +0x10) (the original
    // reads the first pair's starts), t2 / t3 setScale(0).
    void lightsOff(RetailVehicle &);
    // UpdatePhysic's +240 == 3 tail. On (flags344 bit 27, 0x30f266): when +884 vt+0x4c getVisibility
    // 0x272879 reads 0 (the effective visibility word +300): SetMaterialFlag(512, false),
    // SetMaterialFlag(2, false), SetMaterialType(13), setVisible(true), and its first timeline t:
    // setLoop(true), jumpTo(t +0x10), setScale(1). Off (0x30f1ee): setVisible(false), then t:
    // setLoop(false), jumpTo(t +0x10), setScale(0). A NULL +884 throws.
    void siren(RetailVehicle &, bool on);
    // Vehicle::enableSkinning 0x309171: +324 NULL -> nothing; else CSkinnedMeshSceneNode::
    // setIsSkinningEnabled 0x2b2575: its +0x14c mesh vt+0x38, CColladaSkinnedMesh::setIsSkinningEnabled
    // 0x2b1111 = RetailDeformationMesh::setSkinningEnabled of that skin's process in the vehicle scene's
    // live deformation composition (DEFORMATION.md). A NULL mesh, a mesh that is not a skin (another
    // vt+0x38) or a scene without a live composition throws.
    void enableSkinning(RetailVehicle &, bool);
    // ~Vehicle 0x3114e6: GetPlayer() +368 (initMoveTo's word, RetailPlayerScriptState::moveToTarget) as
    // the Vehicle it names (K21 RetailAiWorld::playerUnknown368).
    const RetailVehicle *playerMoveTarget();
    // ~Vehicle 0x3114e0 / 0x3114f0 on GetPlayer(): its words compared as identities, so one whose object died earlier (a
    // car that died while a cinematic hid it from getVehicle) is only unequal. No Player throws.
    bool playerVehicleIs(const RetailVehicle &);
    bool playerMoveTargetIs(const RetailVehicle &);
    // ~Vehicle 0x311690 on GetPlayer(): stopDriving(7, true) 0x304701, vt+0x10 setVehicle(0), +312 = 0,
    // setLastUsedVehicle(0) 0x301ebd. No Player throws (~Vehicle tests GetPlayer first).
    void playerLeaveDestroyedVehicle();
    // ~Vehicle 0x311674 on GetPlayer(): initMoveTo(0) 0x300dc1 (+368 = 0), stopMoving(false) 0x3019c9,
    // flags240 &= ~0x1000. No Player throws.
    void playerStopMovingTo();

    // ---- OG-252: the door rows, over RetailVehicle's own door words and bodies.
    void setDoorSoundSuppression(RetailVehicle &, std::int32_t);   // +904 (RetailVehicle::setDoorSoundSuppression)
    bool isDoorOpened(RetailVehicle &, bool left);                 // Vehicle::isDoorOpened 0x307e59
    bool doorInTransition(RetailVehicle &, bool left);             // +1004 / +1005
    void closeDoor(RetailVehicle &, bool left);                    // Vehicle::closeDoor 0x30a58d

    // ---- OG-273: the body texture and the non-pooled Load / ~Vehicle scene rows.
    // repair 0x30ba7a / Update 0x314848 / explode: +416 (repairMaterialNode) vt+0x94 getMaterial(0)
    // (CColladaMeshSceneNode::getMaterial 0x2a29dc, mesh and skin nodes; any other class's 0x272920
    // returns NULL and a node without materials reads past its array: both throw), then
    // SMaterial::setTexture(0, damaged ? +412 : +408) 0x21d7e5 (RetailActorMaterial::setTexture).
    void setBodyTexture(RetailVehicle &, bool damaged);
    // Vehicle::Load 0x30ff41's non-pooled block / tail and ~Vehicle's root->removeChild(+672):
    // RetailVehicle::loadUnpooledScene / finishUnpooledScene / removeUnpooledShadow.
    void loadScene(RetailVehicle &, RetailActorScene &, const CityVehicleDefinition &);
    void finishLoadScene(RetailVehicle &, RetailActorScene &);
    void removeShadow(RetailVehicle &);

    // ---- Vehicle::notifyHitNPCofDespawn 0x30a311 (OG-274): the K23 owner's Character +196 words.
    std::vector<RetailCharacterLastHitVehicle *> characterLastHitVehicles(); // GetFirst(0) s_type 5 Characters
    RetailCharacterLastHitVehicle &playerLastHitVehicle();                   // GetPlayer() +0xc8

    // The scene node a RetailVehicleNode names on this vehicle (grabSceneNode's identities and the
    // LevelObject scene root); NULL throws (every K09 caller dereferences it).
    static RetailActorSceneNode &node(RetailVehicle &, RetailVehicleNode, const char *caller);

  private:
    RetailPlayerObject &requirePlayer(const char *caller);
    RetailWorldVehiclePhysicsOwners o;
};
