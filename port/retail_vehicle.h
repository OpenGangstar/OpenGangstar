#pragma once

#include "retail_actor_animation.h"
#include "retail_audio.h"
#include "retail_contacts.h"
#include "retail_level_object.h"
#include "retail_physic_material_types.h"
#include "retail_physics.h"
#include "retail_radio.h"
#include "retail_skin_bounds.h"
#include "retail_trail.h"
#include "retail_vehicle_explosion.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class RetailActorSceneAnimator;
class RetailActorSceneNode;
class RetailCharacter;
class RetailCharacterLastHitVehicle;
class RetailColladaAnimator;
class RetailDeformationMesh;
class RetailHeightController;
class RetailNpcPath;
class RetailTimeline;
class RetailVehicle;

using RetailVehiclePoint = std::array<float, 3>;

// Literal original Irrlicht helpers the vehicle core uses (shared with tests):
// quaternion::toEulerDegree0x24f841, operator*(quaternion)0x24eb35 and
// operator*(vector3d)0x251d99.
RetailVehiclePoint retailVehicleToEulerDegree(const RetailSceneQuaternion &);
RetailSceneQuaternion retailVehicleMultiply(const RetailSceneQuaternion &q, const RetailSceneQuaternion &o);
RetailVehiclePoint retailVehicleRotate(const RetailSceneQuaternion &, const RetailVehiclePoint &);

// Original controller-written Vehicle fields that UpdatePhysic0x30d6c9 reads.
// The caller feeds them explicitly before UpdatePhysic, the way the original
// Vehicle::accelerate/brake/turn setters and Vehicle::Update0x313b01 write
// them before GS3DStuff's physics pass. Deriving driveForce/coasting/speed from
// accelerate/brake amounts and the gear profile is RetailVehicle::update's job
// (OG-109); this structure does not compute or default them. It remains the
// physics-only replay input (OG-108); step() (OG-142) produces the flag/turn reset.
struct RetailVehicleControls {
    float driveForce = 0;     // +392: Update's throttle (positive) / brake or reverse (negative) force.
    bool coasting = false;    // +389: Update sets it when neither throttle nor brake is held.
    float speed = 0;          // +976: Update's |velocity| in m/s.
    float aiSpeed = 0;        // +776: setSpeed's AI cruise target (flags 0x800 drive limit).
    bool turnLeft = true;     // +336: turn(left, amount).
    float turnAmount = 0;     // +340: turn amount (0..1).
    // flags344 bits owned by the controller: 1 accelerating, 2 braking/handbrake,
    // 4 turning, 8 reverse brake, 0x20 stopped, 0x800 simple AI drive,
    // 0x10000000 race-chase speed limit. Other flags344 bits are preserved.
    std::uint32_t flags = 0;
    bool stopDrag = false;    // unknown511 bit0: stop-drag (collision/Update owned).
    std::int32_t direction = 0; // +132: Update's getVelDirec (1 forward, 2 lateral, 3 reverse).
    static constexpr std::uint32_t flagMask = 0x1u | 0x2u | 0x4u | 0x8u | 0x20u | 0x800u | 0x10000000u;
};

// Vehicle::step0x30c035 outputs read by UpdatePhysic and Update: current/
// previous body velocity (+116/+104) and the yaw basis (+68/+80) that step's
// _setYaw0x30a054 rotates. Produced only by step (read-only).
struct RetailVehicleMotion {
    RetailVehiclePoint velocity{};         // unknown116/120/124
    RetailVehiclePoint previousVelocity{}; // init104/108/112
    RetailVehiclePoint basisY{};           // basisY (+68), Update's heading drag input
    RetailVehiclePoint basisX{};           // basisX (+80), step's lateral load input
};

// Original AI-driving fields (Vehicle(int) leaves destination, adjusted
// destination, the reachable/driveToLocation bytes, sirenChannel, basisX/Y and
// +780 unwritten; native starts them at zero). Read-only view.
struct RetailVehicleAiState {
    RetailVehiclePoint destination{};         // +248 (flee / driveToLocation / pursuit)
    RetailVehiclePoint adjustedDestination{}; // +260 (CheckDestination)
    bool destinationReachable = false;        // +272
    bool driveToLocationFlag = false;         // +273
    std::int32_t waitElapsed = 0, waitDuration = 0; // +400 / +404
    std::int32_t sirenChannel = 0;            // +384 (playSiren)
    std::int32_t currentWaypoint = 0;         // +304
    const RetailNpcPath *pathToFollow = nullptr; // +300
    RetailLevelObject *aiTarget = nullptr;    // +140
    float unknown780 = 0;                     // +780 (written by the unported setSpeed0x30bccd)
    std::int32_t sensorContactCount = 0;      // +784 (ContactListener)
};

// Scene nodes the vehicle state machine passes to GS3DStuff helpers and
// virtual node calls. The host owns them (Load scene block / pool setup).
enum class RetailVehicleNode : std::uint8_t {
    scene,          // sceneNode (+16, the LevelObject scene root)
    shadow,         // enabledSceneNode (+672)
    interior,       // interior (+328)
    repairGlass,    // repairGlassNode (+816)
    repairLight,    // repairLightNode (+896)
    repairMaterial, // repairMaterialNode (+416)
    skin,           // pooledScene().skin (+324)
    siren,          // pooledNode884 (cop_lights.bdae pool node, grabSceneNode)
};

// ITimelineController startTime / endTime of a node's first animator.
struct RetailVehicleTimeline {
    std::int32_t start = 0, end = 0;
};

// Original Vehicle state written by Update0x313b01, collision0x313385,
// explode0x3130a1, repair0x30b9a5 and the drive/sound producers. Read-only.
struct RetailVehicleState {
    float driveForce = 0;            // init392
    bool coasting = false;           // init389
    float speed = 0;                 // +976
    std::int32_t direction = 0;      // unknown132 (getVelDirec)
    std::int32_t previousDirection = 0; // init136
    std::uint32_t gear = 1;          // +368
    float gearProgress = 0;          // +280
    float enginePitchSpeed = 0;      // +468
    float enginePitchFalloff = 1;    // +464
    float accelerationAmount = 0, brakeAmount = 0; // +356 / +360
    float brakeTimer = 0;            // init396
    std::int32_t stopTime = -1;      // init348
    std::int32_t driveSfxState = -1; // init364
    std::uint8_t airborneSound = 0;  // unknown510
    float impactSpeed = 0;           // unknown128
    RetailVehiclePoint impactFront{}; // init372..380
    RetailVehiclePoint heading{0, 1, 0}; // unknown56..64
    float energy = 0, energyDelta = 0; // unknown752 / unknown756
    float wheelSpin = 0;             // init980
    std::int32_t waitElapsed = 0;    // +400
    std::int32_t deathTimer = 0;     // unknown924
    std::int32_t fadeTimer = -5000;  // unknown960: the constructor leaves it uninitialised; repair and OnDespawn store -5000
    bool exploding = false, explosionFinished = false; // +900 / +901
    std::uint8_t explosionFlag = 0;  // +421
    bool skidSoundPlaying = false;   // +793
    bool damageTexture = false;      // repairFlag420
    bool immobilized = false;        // +1006
    std::int32_t health = 100, maxHealth = 100;
    std::array<float, 3> scriptedControls{}; // unknown984 / 988 / 992
};

// Original PhysicAttributes (5 PhysicInfo slots) as the vehicle reads it. Its
// genuine implementation is the shared terrain/height owner. Each call is a
// live read at the original call site; implementations must not snapshot.
class RetailVehiclePhysicAttributes : public RetailLevelObjectPhysics {
  public:
    virtual std::uint16_t materialType(std::size_t slot) = 0;  // info[slot].unknown0
    virtual bool hasHeightmap(std::size_t slot) = 0;            // info[slot].heightmap != NULL
    virtual RetailVehiclePoint normal(std::size_t slot) = 0;    // info[slot].vector48
    // GetHeight0x31ff49(point, slot, detailed) / GetHeightFrom0x320041(0, point, slot).
    virtual float height(const RetailVehiclePoint &, std::size_t slot, bool detailed) = 0;
    virtual float heightFrom(std::size_t source, const RetailVehiclePoint &, std::size_t target) = 0;
    virtual bool isPositionOnJump(const RetailVehiclePoint &) = 0; // 0x31a67d
    virtual std::int32_t jumpFlags() = 0;
    virtual void setIsOnGround(std::size_t slot, bool) = 0;        // SetIsOnGround0x319889
    virtual std::int32_t index() = 0;                              // getIndex (collision group - 1)
    // PhysicInfo +84 byte of a slot (_processAIFlags reads and clears slot 0).
    virtual bool infoFlag84(std::size_t slot) = 0;
    virtual void setInfoFlag84(std::size_t slot, bool) = 0;
};

// Genuine owners the vehicle core calls but does not implement. Every method is
// required; none has a silent default. Player-statistics, sound, light and
// trail effects belong to their own systems.
class RetailVehicleHost {
  public:
    virtual ~RetailVehicleHost() = default;
    // CreateBody's `new PhysicAttributes(5, body)` (owned by the LevelObject). OG-196: the Vehicle
    // (`this` of CreateBody) names the Box2DUserInfo owner whose live jump counter the
    // PhysicAttributes jump state uses (JUMP_PHYSICS.md).
    virtual std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &, int count,
                                                                                  b2Body &) = 0;
    // PlayerTest::GetPlayer0x300dc9 identity (the player's Character) and its
    // current vehicle. Both resolved at every original call site.
    virtual const RetailLevelObject *player() = 0;
    virtual RetailVehicle *playerVehicle() = 0;
    virtual void driftFinished() = 0;                  // PlayerTest::driftFinished0x301821
    virtual void jumpFinished() = 0;                   // PlayerTest::jumpFinished0x3017ed
    virtual void addDistanceDriven(float) = 0;         // 0x301855
    virtual void addCurrentDriftDistance(float) = 0;   // 0x300e2d
    virtual void addCurrentJumpDistance(float) = 0;    // 0x300e4d
    virtual void recordOnJump(std::int32_t flags) = 0; // AchievementManager::recordOnJump0x345905
    // UpdatePhysic's light/trail/siren tail. Calls carry the exact computed
    // values; the host owns the light/trail/siren nodes and timelines.
    virtual bool hasLightMounts(RetailVehicle &) = 0;   // sceneData848 && sceneData852
    virtual float rearDamage(RetailVehicle &) = 0;      // repairVisualState->block->value20
    virtual std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &) = 0; // sceneOffset856 / 868
    virtual void setLightMounts(RetailVehicle &, const RetailVehiclePoint &rear, const RetailVehiclePoint &front) = 0;
    virtual void selectLights(RetailVehicle &, std::int32_t direction) = 0; // unknown132 == 3 (reverse) / 1 (forward)
    virtual void lightsOff(RetailVehicle &) = 0;
    virtual void siren(RetailVehicle &, bool on) = 0;    // pooledNode884 siren lights (unknown240 == 3)
    // Load0x30ff41 non-pooled scene block and tail effects.
    // Before the physics lookups: repair visual record, door animators, door/
    // interior/material/shadow nodes and textures. After CreateBody:
    // enableSkinning(false), backface culling, toggleInterior(false), shadow addChild.
    virtual void loadScene(RetailVehicle &, RetailActorScene &, const CityVehicleDefinition &) = 0;
    virtual void finishLoadScene(RetailVehicle &, RetailActorScene &) = 0;
    // ---- OG-157: callees of the now-native Vehicle::loadExplosion0x309045,
    // Vehicle::setupSceneNode0x309a4d and the CarSounds Init binding.
    // CColladaDatabase::constructAnimator0x298069(resource, &DefaultFactory)
    // (GOT+0x4940): the Collada animator database is unported. The result is
    // the construction reference (NULL where the database returns NULL).
    virtual std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource) = 0;
    // ISceneNodeAnimator vt+0x44 getTimelineCtrl of an animator from
    // constructAnimator (loadExplosion's explosionTimeline +956).
    virtual const void *animatorTimeline(RetailActorSceneAnimator &) = 0;
    // Application device IVideoDriver vt+0x54 getTexture(name) (texture owner unported).
    virtual const void *texture(const std::string &name) = 0;
    // CRootSceneNode(node)+0x28 record +8 of a CarFactory scene: its
    // CCarMorphingMesh repairVisualState (ACTOR_DEFORMATION.md). The scene's
    // CarFactory composition is owned by the factory that constructed it.
    // OG-161: grabSceneNode stores this word as the vehicle's +908
    // repairVisualState, the RetailDeformationMesh that bindDamageMorph names,
    // so a non-NULL result must be that CarFactory morph.
    virtual void *rootRecord(RetailActorScene &) = 0;
    // The existing native ISceneNode/GS3DStuff operations over a pooled scene:
    // RetailActorAnimationHost(scene, graph, animation globals), whose
    // findNodeByUID / setFirstChildRenderingLayer / setColor / setMaterialFlag
    // are getSceneNodeFromUID0x273021, ISceneNode vt+0xec, GS3DStuff::SetColor
    // 0x2ded05 and SetMaterialFlag0x2dc0ed. The host only supplies the genuine
    // retained owner of that scene.
    virtual std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &, RetailActorScene &) = 0;
    // CGameFactory::getInstance (GOT+0x1070): the smoke/fire pools' factory.
    virtual RetailScenePoolFactory &gameFactory() = 0;
    // CarSounds::s_SoundCallbacks as Vehicle::RegisterCarSoundsCallbacks0x3083a5
    // installs them (RetailAudio::carSoundCallbacks).
    virtual CarSoundCallbacks &carSoundCallbacks() = 0;

    // ---- OG-109: Update / collision / explode / repair / ~Vehicle callees.
    // Node presence is the original pointer test; the operations are the
    // GS3DStuff helpers and virtual ISceneNode calls on that node.
    virtual bool hasNode(RetailVehicle &, RetailVehicleNode) = 0;
    virtual void setVisible(RetailVehicle &, RetailVehicleNode, bool) = 0;                      // ISceneNode::setVisible
    virtual void setMaterialType(RetailVehicle &, RetailVehicleNode, std::int32_t type) = 0;    // GS3DStuff::SetMaterialType0x2dc0a5
    virtual void setMaterialFlag(RetailVehicle &, RetailVehicleNode, std::int32_t flag, bool) = 0; // SetMaterialFlag0x2dc0ed
    virtual void setAlpha(RetailVehicle &, RetailVehicleNode, std::uint8_t alpha, std::int32_t color) = 0; // SetAlpha0x2df34d
    virtual void setColor(RetailVehicle &, RetailVehicleNode, std::uint32_t argb, std::int32_t color) = 0; // SetColor0x2ded05
    virtual void setMaterialFiltering(RetailVehicle &, RetailVehicleNode, bool, bool) = 0;      // SetMaterialFiltering0x2dc4a9
    // repairMaterialNode->getMaterial(0).setTexture(0, damaged ? damageTexture : repairTexture).
    virtual void setBodyTexture(RetailVehicle &, bool damaged) = 0;
    virtual void resetTransform(RetailVehicle &, RetailVehicleNode) = 0;                        // ISceneNode::resetTransform(true)
    // (*node->getAnimators().begin())->getTimelineCtrl(); empty when NULL.
    virtual std::optional<RetailVehicleTimeline> timeline(RetailVehicle &, RetailVehicleNode) = 0;
    virtual void jumpTimeline(RetailVehicle &, RetailVehicleNode, std::int32_t time) = 0;       // ITimelineController::jumpTo
    virtual void setTimelineScale(RetailVehicle &, RetailVehicleNode, float scale) = 0;         // ITimelineController::setScale
    // The vehicle scene toggles (explosionTimeline +956 is now the vehicle's own).
    virtual void enableSkinning(RetailVehicle &, bool) = 0;        // Vehicle::enableSkinning0x309171
    virtual void toggleInterior(RetailVehicle &, bool) = 0;        // Vehicle::toggleInterior0x307e2d
    virtual void enableBackfaceCulling(RetailVehicle &, bool) = 0; // Vehicle::enableBackfaceCulling0x308045
    // explode: sceneNode->addAnimator(explosionAnimator), setClip(0), setLoop(false),
    // jumpTo(startTime), callback = VehicleExplosionAnimCallback(this): the host
    // calls postExplosion() when the timeline reports the end.
    virtual void startExplosionAnimation(RetailVehicle &) = 0;
    virtual void removeExplosionAnimation(RetailVehicle &) = 0; // repair: sceneNode->removeAnimator(explosionAnimator)
    virtual void resetLights(RetailVehicle &) = 0;              // Vehicle::_resetLights0x30805d
    virtual void setWheelsVisible(RetailVehicle &, bool) = 0;   // showWheels0x309079 / hideWheels0x3090b1
    virtual void setDoorSoundSuppression(RetailVehicle &, std::int32_t) = 0; // doorSoundSuppression (+904)
    virtual bool isDoorOpened(RetailVehicle &, bool left) = 0;  // Vehicle::isDoorOpened0x307e59
    virtual bool doorInTransition(RetailVehicle &, bool left) = 0; // left/rightDoorTransition (+1004/+1005)
    virtual void closeDoor(RetailVehicle &, bool left) = 0;     // Vehicle::closeDoor0x30a58d
    // SoundManager (playEx(id, 0, loop, 1, 0, flag, 1, 0) with unknown140 set
    // around it; stop(id, -1, 0); isSoundPlaying), libc lrand48 and CarSounds.
    virtual bool isSoundPlaying(std::int32_t id) = 0;
    virtual std::int32_t playSound(std::int32_t id, bool loop, bool flag) = 0;
    virtual void stopSound(std::int32_t id) = 0;
    virtual std::int32_t lrand48() = 0;
    virtual void saveAndStopRadio(RetailVehicle &) = 0; // radio().savedStation = radioStation; stopRadio()
    virtual std::int32_t carSoundMode(RetailVehicle &) = 0; // +448 (RetailVehicleSoundFeed::mode)
    virtual void stopCarSounds(RetailVehicle &) = 0;        // carSoundMode = 2 (RetailVehicleSoundFeed::stopDriving)
    // Vehicle::UpdateCarSounds0x30822d inputs: the engine pitch speed and gear
    // this vehicle produced (RetailVehicleSoundFeed::update).
    virtual void updateCarSounds(RetailVehicle &, float enginePitchSpeed, std::uint32_t gear) = 0;
    // Unported game systems.
    virtual std::uint32_t realTime() = 0;                   // device->getTimer()->getRealTime()
    virtual void killPlayer() = 0;                          // PlayerTest::GetPlayer()->health = 0
    virtual void vehicleDestroyed(RetailVehicle &) = 0;     // EventManager::raise(EvVehicleDestroyed(this))
    // EventManager::raise(EvNPCVehicle(type, this)) (event 19, type +8, vehicle +12):
    // synchronous dispatch to the AI controllers, which may change this vehicle.
    virtual void raiseVehicleEvent(RetailVehicle &, std::int32_t type) = 0;
    virtual void displayOnMinimap(RetailVehicle &, bool, bool) = 0; // ScriptManager::displayOnMinimap0x33e975
    virtual void taggedKilled() = 0;                        // ScriptManager::taggedKilled0x33cfed
    virtual void recordVehicleSpeed(std::int32_t) = 0;      // AchievementManager 0x3458c5
    virtual void recordDamage(std::int32_t) = 0;            // AchievementManager 0x345881
    virtual void recordDestroyedVehicle(RetailVehicle &) = 0; // AchievementManager 0x345ae5
    virtual bool blockingCommandsSkipped() = 0;             // ScriptManager::areBlockingCommandsSkipped
    virtual void drawExplosion(const RetailVehiclePoint &position, const RetailVehiclePoint &size) = 0; // 0x32f6dd
    virtual void applyExplosionDamage(RetailVehicle &, const RetailVehiclePoint &, float radius, std::int32_t) = 0; // 0x32f769
    // OG-509: whether every object Explosion::applyExplosionDamage 0x32f769 would reach from the car's position has a native
    // owner, asked by explode's callee check before any callee runs (retail_vehicle_explosion.h: nothing is applied
    // partially); a host may throw the victim's stop itself. Default: owned.
    virtual bool explosionDamageOwned(RetailVehicle &, float radius) {
        (void)radius;
        return true;
    }
    // notifyHitNPCofDespawn0x30a311: the Character +196 (+0xc4) of every GameObjectManager::GetFirst(0)
    // object whose s_type is 5, in list order, then GetPlayer()'s (+0xc8, its Character base's +196).
    virtual std::vector<RetailCharacterLastHitVehicle *> characterLastHitVehicles() = 0;
    virtual RetailCharacterLastHitVehicle &playerLastHitVehicle() = 0;
    // ~Vehicle0x311499 Player and resource teardown.
    virtual const RetailVehicle *playerMoveTarget() = 0;    // PlayerTest+368
    // OG-661: its two pointer compares, getVehicle() == this (0x3114e0) and +368 == this (0x3114f0), which read nothing
    // through the Player's words. A host that holds plain pointers compares its two rows above. One whose words can
    // name a dead object (the world session) must override both: there the rows throw for such a word.
    virtual bool playerVehicleIs(const RetailVehicle &vehicle) { return playerVehicle() == &vehicle; }
    virtual bool playerMoveTargetIs(const RetailVehicle &vehicle) { return playerMoveTarget() == &vehicle; }
    // stopDriving(MovingOut, true), setVehicle(0), +312 = 0, setLastUsedVehicle(0).
    virtual void playerLeaveDestroyedVehicle() = 0;
    virtual void playerStopMovingTo() = 0;                  // initMoveTo(0), stopMoving(false), flags240 &= ~0x1000
    virtual void destroyCarSounds(RetailVehicle &) = 0;     // delete carSounds / carSoundParameters
    virtual void dropExplosionAnimator(RetailVehicle &) = 0; // explosionAnimator->drop()
    virtual void removeShadow(RetailVehicle &) = 0;         // root->removeChild(enabledSceneNode)
    // startDriving0x311149 tail: EvVehicleDeactivated and carSoundMode = 1 /
    // carSoundTrigger = true (RetailVehicleSoundFeed::startDriving). Its
    // TrailMgr::SetSegmentWidth is native over trailManager() (OG-161).
    virtual void vehicleDeactivated(RetailVehicle &) = 0;
    virtual void startCarSounds(RetailVehicle &) = 0;

    // ---- OG-142: step / _processAIFlags / CheckDestination / siren callees.
    // ISceneNode::setPosition (vt+0xb4) / setRotation (vt+0xac) of a host node
    // (step: the shadow node enabledSceneNode +672, which the original dereferences).
    virtual void setNodePosition(RetailVehicle &, RetailVehicleNode, const RetailVehiclePoint &) = 0;
    virtual void setNodeRotation(RetailVehicle &, RetailVehicleNode, const RetailSceneQuaternion &) = 0;
    virtual void stopSoundChannel(std::int32_t id, std::int32_t channel, std::int32_t fadeMs) = 0; // SoundManager::stop
    virtual void setSoundSourcePosition(std::int32_t id, std::int32_t channel, const RetailVehiclePoint &) = 0; // 0x35294d
    virtual bool canSeeLevelObject(RetailVehicle &, RetailLevelObject &target, RetailVehiclePoint &point) = 0; // 0x317381
    virtual float objectSpeed(RetailLevelObject &) = 0;      // LevelObject vt+0x58 GetSpeed of the AI target
    virtual std::int32_t randomizerRand() = 0;              // irr::os::Randomizer::rand0x1e07ed
    virtual const RetailLevelObject *playerUnknown312() = 0; // PlayerTest+312 (isDrivenByPlayer)
    virtual bool playerUnknown372() = 0;                    // PlayerTest+372 word != 0

    // ---- OG-161: tire trails and Vehicle::grabSceneNode0x310499.
    // GS3DStuff::GetTrailMgr0x2daced: the GS3DStuff-owned s_TrailMgr that
    // GS3DStuff::load creates (retailLoadGs3dTrailManager) and GS3DStuff::update
    // advances once per frame (RetailTrailManager::update, after the vehicles).
    // UpdateCarTireTrails, the UpdatePhysic stop, stopDriving / ~Vehicle
    // FreeTrail and startDriving SetSegmentWidth are native over it.
    virtual RetailTrailManager &trailManager() = 0;
    // ITimelineController::setLoop (vt+0x40) of the node's first animator
    // timeline (the grab's repair glass / light loop reset).
    virtual void setTimelineLoop(RetailVehicle &, RetailVehicleNode, bool loop) = 0;
    // mount->addChild(child) (ISceneNode vt+0x6c) of a grabbed pool scene under
    // a node of this vehicle's pooled scene (the smoke dummy and the
    // dummy_light_01/02 / cop_lights mounts): ISceneNode::addChild 0x273479,
    // RetailActorGraph's OG-244 nested scene edge (OG-248: the pooled scene
    // leaves its current parent and the mount's edge grabs it). A NULL child
    // is the original no-op and is never passed.
    virtual void addPooledChild(RetailVehicle &, RetailActorSceneNode &mount, RetailActorScene &child) = 0;
};

// OG-308 (K33, the Script VM disable row): the callees of Vehicle::disable 0x310fa9 (vt+0x78) and
// Vehicle::cleanTargets 0x30a491 (vt+0xa0) that are neither this Vehicle's own state nor the RetailVehicleHost rows ~Vehicle 0x311499 already reads
// (player / playerVehicle / playerLastHitVehicle / playerMoveTarget / playerUnknown312 / vehicleDeactivated).
// Every Player row is on PlayerTest::GetPlayer 0x300dc9, which the original never NULL-tests (disable
// dereferences it): a host without a Player throws. Each row is the named original; none has a default.
class RetailVehicleDisableHost {
  public:
    virtual ~RetailVehicleDisableHost() = default;
    // ---- Vehicle::disable, GetPlayer()->getVehicle() == this (0x311094..0x3110ce)
    // Application +0x4c CHudManager +0x88 MiniMap: when non-NULL, its +0x44 (followed object) = GetPlayer() + 4.
    virtual void minimapFollowPlayer() = 0;
    virtual std::uint32_t playerFlags240() = 0; // PlayerTest +0xf0 (the Character's movementFlags)
    // GetPlayer() + 4 vt+0xbc (the thunk to PlayerTest::getVehicle 0x301231) != NULL.
    virtual bool playerHasVehicle() = 0;
    virtual void playerStopDriving(std::int32_t state, bool left) = 0; // PlayerTest::stopDriving 0x304701
    // GetPlayer() + 4 vt+0xa0: Character::setAnimation(int, float, bool, bool, bool) 0x2f1d91.
    virtual void playerSetAnimation(std::int32_t id, float speed, bool a, bool b, bool c) = 0;
    virtual void hudWalking() = 0;            // Application +0x4c: CHudManager::walking 0x323b01
    virtual void exitCar(bool restore) = 0;   // Application +0x48: CControlManager::exitCar 0x32d501
    // CameraManager::getInstance 0x332539 ->enterMode(mode, GetPlayer() + 4, transition, flag) 0x3322bd.
    virtual void cameraEnterMode(std::int32_t mode, float transition, std::int32_t flag) = 0;
    virtual void playerClearVehicle() = 0;    // GetPlayer() vt+0x10: PlayerTest::setVehicle(NULL) 0x301f01
    // ---- Vehicle::disable, the PlayerTest words that name this Vehicle (0x310fd8..0x310ffe)
    virtual void playerSetTarget(bool changeCamera) = 0; // PlayerTest::_SetTarget(NULL, changeCamera) 0x301261
    virtual void playerClearMoveTarget() = 0;  // PlayerTest +0x170 (+368) = NULL
    virtual void playerClearNearVehicle() = 0; // PlayerTest +0x138 (+312) = NULL
    // ---- Vehicle::clean 0x310dcd (vt+0x80), its first statement
    virtual void removeAI(RetailVehicle &) = 0; // AIManager::getInstance 0x2dbae9 ->removeAI(Vehicle*) 0x340671
    // ---- Vehicle::cleanTargets 0x30a491, on a category-5 GameObjectManager list-0 object
    // (Character +0xc4, +196 lastHitVehicle, is the Character's own RetailCharacterLastHitVehicle word, OG-336.)
    // Character vt+0xbc getVehicle (Character::getVehicle 0x2f1459 / PlayerTest::getVehicle 0x301231) as the
    // Vehicle it names (NULL: none).
    virtual RetailVehicle *characterVehicle(RetailCharacter &) = 0;
};

// OG-613: one category-5 object (a Character: an NPC, s_type 5) of GameObjectManager list 0 as Vehicle::cleanTargets
// 0x30a491 reads and clears it for the despawned / disabled Vehicle. Each row is the original word or call; none has a
// default. A Character's +0x104 (Character +260) naming the Vehicle is cleared only here in the original (no event or
// notification of the despawn reaches it: AIManager::onEvent 0x340741's 0x12 / 0x15 remove only AIs), and after the
// despawn LevelObject::GetPosition 0x31684d of that Vehicle reads +0x10, which Vehicle::dropSceneNode 0x309f0d ->
// LevelObject::dropSceneNode 0x316e1d set to NULL (a pooled SpawnPoint car): the original never reads a despawned
// car target. The world session's RetailVehicle::cleanTargets runs it over native RetailCharacters; a renderer whose
// NPCs are not native RetailCharacters (CityRender's CityMeleeState) answers the rows over its own words.
class RetailVehicleCleanTargetsCharacter {
  public:
    virtual ~RetailVehicleCleanTargetsCharacter() = default;
    virtual bool targets(const RetailVehicle &) = 0;            // +0x104 (Character +260) == this Vehicle
    virtual void setTargetNull() = 0;                           // vt+0xdc SetTarget(NULL) (NPC::SetTarget 0x3009d1)
    virtual RetailCharacterLastHitVehicle &lastHitVehicle() = 0; // +0xc4 (Character +196)
    virtual RetailVehicle *vehicle() = 0;                       // vt+0xbc getVehicle (NULL: none)
    virtual void setVehicleNull() = 0;                          // vt+0xb8 setVehicle(NULL)
};
// OG-613: Vehicle::cleanTargets 0x30a491's category-5 body (0x30a4c8..0x30a4f2) for `vehicle` on one Character:
// +0x104 == this: vt+0xdc SetTarget(NULL) (0x30a512); +0xc4 == the Vehicle's Box2DUserInfo owner identity: = NULL
// (0x30a50c); vt+0xbc getVehicle == this: vt+0xb8 setVehicle(NULL) (0x30a4e8). In that order, each test read after
// the previous store.
void retailVehicleCleanCharacterTargets(RetailVehicle &vehicle, RetailVehicleCleanTargetsCharacter &character);
// OG-613: its category-3 body (0x30a4fe..0x30a508): another Vehicle's +0x8c (aiTarget) == this: = NULL.
void retailVehicleCleanVehicleTarget(const RetailVehicle &vehicle, RetailVehicle &other);

// OG-606: the door dummies' UIDs. Vehicle::Load's GOT-relative literals 0x310344 / 0x31034c and
// Vehicle::setupSceneNode's 0x309cec / 0x309cf4 hold the same words (0xfff6f578 / 0xfff6f594), so both
// read the one pair of strings at 0x41f5c0 / 0x41f5dc. The +316 / +320 words are these nodes.
constexpr const char *retailVehicleDoorNodeUid(bool left) {
    return left ? "dummy_door_front_left-node" : "dummy_door_front_right-node";
}

// Vehicle::grabSceneNode0x310499 copies of the 19 pool parameter words that
// Vehicle::setupSceneNode0x309a4d stored, and the light / smoke / siren nodes
// it grabs from their own pools. Every identity is the actual pool-owned
// object; dropSceneNode0x309f0d clears them (the pool ids and the light
// offsets survive). A production host answers hasNode / setVisible /
// setMaterialType / setMaterialFlag / timeline for repairGlass, repairLight,
// repairMaterial, shadow and siren of a pooled vehicle from these identities.
struct RetailVehiclePooledScene {
    void *repairVisualState = nullptr;                   // +908 word 0 (also the damage morph)
    void *leftDoorAnimator = nullptr, *rightDoorAnimator = nullptr; // words 1 / 2
    RetailActorSceneNode *leftDoor = nullptr, *rightDoor = nullptr; // +316 / +320 words 3 / 4
    RetailActorSceneNode *skin = nullptr;                // +324 word 5
    RetailActorSceneNode *interior = nullptr;            // +328 word 6
    const void *repairTexture = nullptr, *damageTexture = nullptr; // +408 / +412 words 7 / 8
    RetailActorSceneNode *repairMaterial = nullptr;      // +416 word 9
    RetailActorSceneNode *shadow = nullptr;              // +672 word 10 (enabledSceneNode)
    std::array<RetailActorSceneNode *, 4> wheels{};      // +676 words 11..14
    RetailActorSceneNode *exterior = nullptr;            // +692 word 15
    RetailActorSceneNode *smokeDummy = nullptr;          // +820 word 16
    RetailActorSceneNode *lightMountRear = nullptr;      // +848 dummy_light_01-node
    RetailActorSceneNode *lightMountFront = nullptr;     // +852 dummy_light_02-node
    RetailActorSceneNode *sirenMount = nullptr;          // +888 cop_lights-node
    RetailVehiclePoint lightOffsetRear{}, lightOffsetFront{}; // +856 / +868
    // Pool ids (Vehicle(int) -1; written by grab only, never cleared).
    int smokePool = -1, firePool = -1;                   // +812 / +892 words 17 / 18
    int lightPool0 = -1, lightPool1 = -1, sirenPool = -1; // +824 / +828 / +880
    RetailActorScene *repairGlass = nullptr;             // +816 grab(smokePool)
    RetailActorScene *repairLight = nullptr;             // +896 grab(firePool)
    std::array<RetailActorScene *, 4> lights{};          // +832..+844 grab(light pools)
    RetailActorScene *siren = nullptr;                   // +884 grab(sirenPool)
};

class RetailColladaAnimator;
class RetailTimeline;

// OG-294 (additive component, flagged for review): the Vehicle explosion stage, Vehicle::explode
// 0x3130a1 -> VehicleExplosionAnimCallback 0x30a2d1 -> Vehicle::postExplosion 0x30a2ad, over the
// vehicle's +900 (exploding) / +901 (explosionFinished) bytes and its loadExplosion 0x309045
// animator (+952) / timeline (+956).
//
// RetailVehicle::explode's +900 gate and store are its RetailStageExplodeHost exploding() / `stage` call
// (retailExplodeStageVehicle, OG-356); RetailVehicle::postExplosion runs its +900 / +901 stores through the
// static finish, and RetailVehicle is its own Host (OG-356: Vehicle::immobilize / hideWheels are
// its methods), so postExplosion is the one static postExplosion below. A vehicle body that is not a
// RetailVehicle (the CityRender path's mission car, a CityVehiclePose; vulkan.cpp CityMissionCarExplosion)
// holds one stage instance, which owns the same bytes (a RetailVehicleState) and the explosion animator,
// and reaches postExplosion's two callees through its Host:
//  * explode(): explode's +900 gate and store (0x3130b2..0x3130c6), then, with an explosion
//    timeline, startExplosionAnimation's timeline calls (0x313138 setClip(0), 0x313142
//    setLoop(false), 0x31314c jumpTo(+0x10), 0x31315e / 0x313160 callbackData = this, callback =
//    VehicleExplosionAnimCallback). A vehicle whose loadExplosion found no animator (+956 NULL) skips
//    them, so it never reaches postExplosion and +901 stays 0, as natively.
//  * animate(time): the scene node's OnAnimate of the attached animator (CSceneNodeAnimator::
//    animateNode 0x2af0a1 -> applyAnimationValues 0x2af335 -> updateTime 0x2b3300), from the frame
//    of explode on (sceneNode->addAnimator 0x31312a). The animator's slots are not bound to a scene
//    here (the production car has no actor scene), so only the timeline advances.
//  * the timeline's end: VehicleExplosionAnimCallback -> postExplosion: +900 = 0, +901 = 1, then
//    Host::immobilize (Vehicle::immobilize 0x30a230) and Host::hideWheels (Vehicle::hideWheels 0x3090b0).
class RetailVehicleExplosionStage {
  public:
    class Host {
      public:
        virtual ~Host() = default;
        virtual void immobilize() = 0; // Vehicle::immobilize 0x30a230
        virtual void hideWheels() = 0; // Vehicle::hideWheels 0x3090b0
    };

    // explode 0x3130b2..0x3130c6: an exploding vehicle (+900 != 0) returns (false); else +900 = 1.
    static bool begin(RetailVehicleState &);
    // postExplosion 0x30a2ae..0x30a2bc: +900 = 0, +901 = 1 (the caller then runs immobilize / hideWheels).
    static void finish(RetailVehicleState &);
    // Vehicle::postExplosion 0x30a2ad: finish (0x30a2ae..0x30a2bc), then 0x30a2be bl Vehicle::immobilize
    // 0x30a230 and 0x30a2c4 bl Vehicle::hideWheels 0x3090b0 of the vehicle (its Host). The one body behind
    // RetailVehicle::postExplosion and the stage's timeline end (VehicleExplosionAnimCallback).
    static void postExplosion(RetailVehicleState &, Host &);
    // startExplosionAnimation's timeline calls after 0x31312a addAnimator: 0x313138 setClip(0), 0x313142
    // setLoop(false), 0x31314c jumpTo(+0x10), 0x31315e / 0x313160 callbackData, callback. Shared with
    // RetailWorldVehicleScene::startExplosionAnimation.
    static void startTimeline(RetailTimeline &, void (*callback)(RetailTimeline &, void *), void *callbackData);

    // `animator` is loadExplosion's constructAnimator("./anim_car_explode.bdae") result (NULL allowed).
    RetailVehicleExplosionStage(std::shared_ptr<RetailColladaAnimator> animator, Host &);
    RetailVehicleExplosionStage(const RetailVehicleExplosionStage &) = delete;
    RetailVehicleExplosionStage &operator=(const RetailVehicleExplosionStage &) = delete;
    ~RetailVehicleExplosionStage();

    // Vehicle::explode's stage part; false when the vehicle was already exploding.
    bool explode();
    // The OnAnimate of the attached explosion animator with the device time (nothing before explode:
    // the animator is not on the scene node yet).
    void animate(std::uint32_t timeMs);
    const RetailVehicleState &state() const { return bytes; }
    bool animatorAttached() const { return attached; }
    const RetailColladaAnimator *animator() const { return explosionAnimator.get(); }

  private:
    static void callback(RetailTimeline &, void *stage); // VehicleExplosionAnimCallback 0x30a2d1

    std::shared_ptr<RetailColladaAnimator> explosionAnimator; // +952
    Host &host;
    RetailVehicleState bytes; // only +900 / +901 are this stage's
    bool attached = false;    // sceneNode->addAnimator(+952) by explode
};

// OG-425: gameloft::vehicle::gear_profiles::profiles (Vehicle.cpp static initializer 0x30b59d) as Vehicle::Update
// and _shiftGears read them: a profile's gear count, accelerationFactors[index] and shiftSpeeds[index] (km/h).
std::uint32_t retailVehicleGearCount(std::int32_t profile);
float retailVehicleGearAcceleration(std::int32_t profile, std::uint32_t index);
std::uint32_t retailVehicleGearShiftKmh(std::int32_t profile, std::uint32_t index);

// Original Box2D user data: Box2DUserInfo{owner, skin node, heights, flags} is
// the existing RetailPhysicsBodyData, so the shared ContactFilter reads it.
// The live owner/node reads are this vehicle's GetPosition and skin bounds.
// OG-356: a RetailVehicle is the RetailVehicleExplosionStage::Host of its own postExplosion and the
// RetailStageExplodeHost of its own Vehicle::explode (retail_vehicle_explosion.h): every callee is one of
// its native methods or a RetailVehicleHost row, so it owns them all.
class RetailVehicle : public RetailLevelObject,
                      public RetailVehicleExplosionStage::Host,
                      public RetailStageExplodeHost {
  public:
    // Original Vehicle(int)0x30a955 defaults. World must outlive the vehicle.
    RetailVehicle(RetailLevelObjectWorld &, b2World &, RetailVehicleHost &);
    ~RetailVehicle() override;
    // OG-661: the start of Vehicle D2 0x311499, up to and including its Player block (0x3114f0): _cleanupSounds,
    // stopSiren, the target's highlight and minimap icon, then the Player's stopDriving / setVehicle(0) for its own car
    // and initMoveTo(0) / stopMoving for its +368 target. The Player's callees reach this Vehicle through references
    // that expire with its last owner, so whoever is about to destroy it calls this first, once, while it still owns it
    // (RetailWorldSession: GameObjectManager's setDestroying). The destructor runs it for a Vehicle nobody began, and
    // ends the process with the reason if the Player still names that Vehicle.
    void beginDestruction();
    // PhysicAttributes::MATERIAL_TYPE_CLIFF / _WATER / _DEATH_WATER, read at each call site: the
    // world session's runtime table (LoadArrays fills it). Unbound: the .data image.
    void bindMaterialTypes(const RetailPhysicMaterialTypes &table) { materialTypes = &table; }

    // Vehicle::Load0x30ff41 with Structs::Car decoded by readCityVehicleDefinition
    // (the existing metatype decoder) and CCarFactory.
    void load(const CityMetatypeRecord &, RetailLevelObjectFactory &carFactory);
    void load(const CityVehicleDefinition &, std::int32_t objectType, RetailLevelObjectFactory &carFactory);

    void createBody();                        // CreateBody0x30fac9 (calls CreateWheels)
    void updatePhysic(float elapsed);         // UpdatePhysic0x30d6c9
    void stepPhysic();                        // stepPhysic0x3116dd
    // OG-108 physics-only replay input (controller-owned fields before UpdatePhysic).
    void applyControls(const RetailVehicleControls &);
    // OG-370: writes the one +324 skin, +676..+688 wheel and +692 exterior (car_body-node) words,
    // pooledScene().skin / wheels / exterior, which grabSceneNode (pool words 5, 11..15) and
    // loadUnpooledScene (Vehicle::Load's UID lookups) write directly. A RetailVehicleHost::loadScene
    // that stands in for loadUnpooledScene (test hosts) binds them through this.
    void bindSceneNodes(RetailActorSceneNode *skin, const std::array<RetailActorSceneNode *, 4> &wheels,
                        RetailActorSceneNode *exterior);

    // Overrides with original Vehicle behavior.
    void setPosition(const std::array<float, 3> &) override; // Vehicle::SetPosition0x30bc4d
    void setRotation(const RetailSceneQuaternion &) override; // Vehicle::SetRotation0x30b649
    std::int32_t getSpawnType() override { return spawnType; }
    void setSpawnType(std::int32_t value) override { spawnType = value; }
    bool isDead() override { return health <= 0; }
    // OG-136: Vehicle::WarmUp0x30a1c9 (LevelObject::WarmUp, then
    // SceneNodeManager::manage(s_nodePoolID[type], this, 19) when pooled) and
    // the pool setup slot 0x08 it reaches. OG-157: Vehicle::setupSceneNode
    // 0x309a4d is native. It fills the node's 19 parameter words, which
    // grabSceneNode0x310499 (OG-161) copies into the vehicle:
    //  0 the root record (host rootRecord), 1/2 the left/right door animators
    //  (RetailActorSceneAnimator*, retained by the scene root's animator list),
    //  3/4 door dummies, 5 skin, 6 interior, 7/8 car_texture / damage textures
    //  (host handles), 9 the skin again (repair material node), 10 the shadow
    //  node (now a global-root child), 11..14 wheels, 15 car_body-node, 16 the
    //  smoke dummy and, when it is present, 17/18 the p_smoke_00 / p_fire_00
    //  pool ids (minimum 5, CGameFactory) stored as integers.
    void warmUp() override;
    void setupSceneNode(int poolID, RetailActorScene &, int count, void **parameters) override;
    // OG-161: Vehicle::grabSceneNode0x310499 (LevelObject::grabSceneNode(19),
    // the word copies, the smoke/fire/light/siren pool grabs and their host
    // scene operations, CreateBody when enabled, then enableSkinning(false),
    // enableBackfaceCulling(true), toggleInterior(false)) and
    // Vehicle::dropSceneNode0x309f0d (shadow hide, LevelObject::dropSceneNode,
    // the word clears, the seven pool drops).
    RetailActorScene *grabSceneNode(std::int32_t id, void ***params) override;
    void dropSceneNode() override;
    const RetailVehiclePooledScene &pooledScene() const { return pooled; }
    // UpdateCarTireTrails' wheelTrails (+796..+808), allocated from trailManager().
    const std::array<RetailTrail *, 4> &tireTrails() const { return wheelTrails; }
    virtual void stop();                      // Vehicle::Stop0x309ead
    // OG-197 (K09): Vehicle::clean0x310dcd (vt+0x80) after its first statement,
    // AIManager::getInstance()->removeAI(this)0x340671, which the caller runs first (the AI
    // manager is not a vehicle owner). With a body (+632): DestroyWheels0x309e69, delete the
    // body's Box2DUserInfo and NULL it, DestroyBody, body = NULL, node +672 vt+0x50
    // setVisible(false) (host setVisible(shadow); the original has no NULL test), delete
    // PhysicAttributes +24, then EventManager::raise(EvVehicleDeactivated(this))
    // (host vehicleDeactivated). Without a body nothing else runs.
    void clean();
    // OG-197 (K09): Vehicle::setSpeed0x30bccd. physicInfo is this vehicle's PhysicAttributes
    // (+24) as the shared height owner: lanes = s_neighborsWrongWay >> 6 of PhysicInfo[0] (0
    // counts as 1); kind +240 == 6: speed (+976) = 0, +780 = +776; otherwise +776 = +976 = +780 =
    // float(lanes) * maxSpeed (+188) / 5. The three bodies' linear velocity = speed * GetFront()
    // XY (no NULL tests in the original: an absent body throws), the velocity history XY (+116 /
    // +120) = the body's, then the PhysicInfo[0] lane ordinal from GetPosition()
    // (RetailHeightController::setLaneOrdinalFromPosition).
    void setSpeed(RetailHeightController &physicInfo);
    // OG-197: the vehicle-owned PhysicAttributes (+24, CreateBody's createPhysicAttributes; NULL
    // before CreateBody and after clean / ~Vehicle). Read-only identity for its owner (K45).
    // OG-339: the one LevelObject +24 word (RetailLevelObject::physics, adopted by CreateBody), so every
    // LevelObject +24 reader of a Vehicle (AIManager GetNextRandomPos, the sight ray) sees it.
    RetailVehiclePhysicAttributes *physicAttributesObject() const {
        return static_cast<RetailVehiclePhysicAttributes *>(physics());
    }

    // ---- OG-109 vehicle state machine.
    void update(std::int32_t elapsed) override; // Vehicle::Update0x313b01
    // Controller inputs (original setters): accelerate0x307d31, brake0x307d49,
    // turn0x307d61, and the scripted/AI amounts Update applies (+984/+988/+992).
    void accelerate(float amount);
    void brake(float amount);
    void turn(bool left, float amount);
    void setScriptedControls(float throttle, float steer, float steerExtra);
    // collision0x313385 (impact cm/s, other category or -1), including the
    // damage-weight paths 0x3134c0 and the sound path 0x31385c.
    void collision(const RetailVehiclePoint &impact, std::int32_t type);
    void applyDamage(std::int32_t amount);    // applyDamage0x30a2e1
    // explode0x3130a1: retailExplodeStageVehicle over this vehicle (OG-356).
    void explode();
    void postExplosion();                     // postExplosion0x30a2ad (explosion timeline callback)
    // OG-356: Vehicle::explode 0x3130a1's callees (RetailStageExplodeHost): +900 (0x3130b2); every callee
    // owned; call runs the one callee (retail_vehicle_explosion.h order).
    bool exploding() override { return vehicleState.exploding; }
    // OG-509: applyExplosionDamage asks the host (explosionDamageOwned, radius 700; the host reads GetPosition itself).
    bool owns(RetailStageExplodeCallee callee) override;
    void call(RetailStageExplodeCallee) override;
    void repair();                            // repair0x30b9a5
    void notifyHitNPCofDespawn();             // 0x30a311
    void startDriving();                      // startDriving0x311149
    void stopDriving();                       // stopDriving0x309189
    std::int32_t getVelDirec();               // getVelDirec0x311cdd

    // ---- OG-142: AI driving and the post-physics pose.
    // step0x30c035 (GS3DStuff::update calls it after the fixed physics loop):
    // tire trails, the flags344 &= ~15 / turn reset, velocity history, yaw basis,
    // suspension load transfer, exterior/wheel/shadow node poses.
    void step();
    void checkDestination();                  // CheckDestination0x309429 (canGoToPoint0x317fb5)
    // LevelObject::canGoToPoint(point) 0x318be5 on this Vehicle: its GetPosition, Box2DUserInfo owner
    // identity and PhysicAttributes (+24) index over PhysicAttributes::s_world (the Vehicle's physics world).
    // NULL PhysicAttributes (before CreateBody) throws, as checkDestination.
    bool canGoToPoint(const RetailVehiclePoint &point);
    void processAIFlags();                    // _processAIFlags0x312081
    void wait(std::int32_t seconds);          // wait0x307ed5
    void freeze();                            // freeze0x307f05
    void flee(const RetailVehiclePoint &);    // flee0x3093c5
    void driveToLocation(const RetailVehiclePoint &, bool); // driveToLocation0x3093f1
    void clearOnAlert();                      // clearOnAlert0x3108d5
    void playSiren();                         // playSiren0x312021
    void stopSiren();                         // stopSiren0x308171
    void setPathToFollow(const RetailNpcPath *); // setPathToFollow0x307f69
    const RetailNpcPath *pathToFollow() const { return path; } // getPathToFollow0x307f29
    void setCurrentWaypoint(std::int32_t value) { currentWaypoint = value; } // 0x307f31
    std::int32_t getCurrentWaypoint() const { return currentWaypoint; }     // 0x307f39
    void loopPathToFollow(bool);              // loopPathToFollow0x307f41
    bool isLoopingOnPathToFollow() const { return (flags344 & 0x04000000u) != 0; } // 0x307f85
    RetailLevelObject *aiTarget() const { return target140; } // +140
    void setAiTarget(RetailLevelObject *value) { target140 = value; }
    void setAiSpeed(float value) { unknown776 = value; } // +776
    float unknown188() const { return tune.maxSpeed; }  // +188
    float unknown780() const { return value780; }       // +780
    std::int32_t kind240() const { return unknown240; }
    std::uint32_t &aiFlags() { return flags344; }        // +344 as the AI controllers write it
    // The live ContactListener record (sensor count +784, horn byte +792,
    // flags344, driver +696, rocket word +924); the listener's host returns it.
    RetailContactVehicleState &contactState() { return contactRecord; }
    RetailVehicleAiState aiState() const;
    // Original CCarMorphingMesh repairVisualState: the damage weights are its
    // entry words +12 (front) and +20 (rear), native morph targets 0 and 1.
    void bindDamageMorph(RetailDeformationMesh *morph) { damageMorph = morph; }
    // OG-197 continuation: repairVisualState (+908) +0x3c entry word +12 (target 0, front) / +20
    // (target 1, rear), as collision 0x3134c0, repair 0x30ba34 and UpdatePhysic 0x30e948 read it.
    // A NULL +908 throws (each original read dereferences it).
    bool hasDamageMorph() const { return damageMorph != nullptr; }
    float damageWeight(std::size_t target) const;
    RetailVehicleState state() const;
    RetailPhysicsOwnerState &ownerIdentity() { return ownerState; } // Box2DUserInfo owner identity
    std::uint32_t driveFlags() const { return flags344; }
    bool steeringLeft() const { return turnLeft; }
    float steeringAmount() const { return turnAmount; }
    const RetailVehicleMotion &motionState() const { return motion; }
    float aiSpeed() const { return unknown776; }
    float getSpeedKmh() const { return speed / 1000.0f * 3600.0f; } // GetSpeed0x307ba5
    // vt+0x58 Vehicle::GetSpeed 0x307ba5 (ldr +976; __aeabi_fdiv 1000.0f; __aeabi_fmul 3600.0f).
    float getSpeed() const override { return getSpeedKmh(); }

    // Original field state (named; ARM offsets in comments are evidence only).
    struct Spring { float mass, offset, velocity; }; // init748[i] X/Y/Z
    b2Body *body() const { return collisionBody; }
    b2Body *frontWheelBody() const { return leftCollisionBody; }
    b2Body *rearWheelBody() const { return rightCollisionBody; }
    b2Joint *steeringJoint() const { return wheelJoint; }
    b2Joint *rearJoint() const { return rearWheelJoint; }
    const std::array<Spring, 4> &springs() const { return spring; }
    const std::array<RetailVehiclePoint, 4> &wheelPositions() const { return wheelPosition; }
    const std::array<RetailVehiclePoint, 4> &wheelOffsets() const { return wheelOffset; }
    const RetailVehiclePoint &wheelCenter() const { return bodyOffset; }
    const std::array<float, 4> &suspension() const { return suspensionNow; }      // init700..712
    const std::array<float, 4> &previousSuspension() const { return suspensionPrev; } // init716..728
    const std::array<float, 4> &wheelVelocity() const { return wheelVerticalVelocity; } // init732..744
    const std::array<float, 4> &groundHeights() const { return wheelGroundHeights; }
    const std::array<bool, 4> &wheelContacts() const { return contact; }        // unknown506..509
    bool airborne() const { return unknown505; }
    float skid() const { return skidAmount; }
    float objectGroundHeight() const { return init652; }
    float settleTimer() const { return init1008; }
    bool onJump() const { return init388; }
    std::uint32_t vehicleFlags() const { return flags344; }
    std::uint8_t stopFlags() const { return unknown511; }
    // OG-219: the +511 byte store of MissionConditionDriveWell::evaluate 0x336e11 (0x3370b4 bics /
    // 0x3370b6 strb: +511 &= ~2 once a run-over pedestrian is counted).
    void setStopFlags(std::uint8_t value) { unknown511 = value; }
    const RetailVehiclePoint &previousPosition() const { return previousPos; }
    float yawDegrees() const { return rotationZ; }
    const RetailVehiclePoint &eulerDegrees() const { return euler; }

    // Decoded Structs::Car fields as Load stores them.
    struct Tuning {
        std::int32_t vehicleIndex = -1, value928 = 0, kind = -1, gearProfile = -1;
        float forwardForce = 0, brakeForce = 0, reverseForce = 0; // init156 / init160 / init164
        std::uint32_t mass = 0;
        float weight = 0, coastDrag = 0, steeringLimit = 0, skidThreshold = 0, maxSpeed = 0;
        std::int32_t defaultRadioStation = 0;
        std::uint32_t sensorWidth = 0, sensorLength = 0;           // init200 / init204
        float springRate = 0, damping = 0, upperTravel = 0, lowerTravel = 0; // init208..220
        std::uint32_t tireWidth = 0, tireLength = 0;               // +224 / +228
        std::int32_t repairPrice = 0;
        float steerSpeedFactor = 0, steerScale = 1;                 // init232 / init236
        float damageFactor = 0;                                     // +912
        std::int32_t maxHealth = 100, health = 100;
        std::array<std::int32_t, 5> camera{};                       // 932..948
        float entryAnimationScale = 0, doorAnimationScale = 0;
        std::int32_t driverMetatype = -1, driverBehavior = -1;
        std::string leftDoorAnimation, rightDoorAnimation; // init768 / init772 (record +132 / +172)
    };
    const Tuning &tuning() const { return tune; }
    // OG-209: Vehicle::setDriver 0x308e49's stores for a non-Player driver: +968 = GetMetatype()
    // (0x308e72) and +972 = Character +240 (0x308e7c), the words Load writes as driverMetatype /
    // driverBehavior (0x310410..0x31045c). retailVehicleSetDriver (world_host_ai.h) calls it.
    void setDriverRecord(std::int32_t metatype, std::int32_t behavior) {
        tune.driverMetatype = metatype;
        tune.driverBehavior = behavior;
    }
    // Original setDriver identity (Character) compared with the host player, and
    // the same Character's physics owner identity (the contact record's +696).
    void setDriver(const RetailLevelObject *value, RetailPhysicsOwnerState *identity) {
        driver = value;
        contactRecord.driver = identity;
    }
    const RetailLevelObject *driverObject() const { return driver; }
    void setHealth(std::int32_t value) { health = value; }
    // OG-509: +924 (Vehicle::Update's dead timer), for the CityRender hand-over of one Vehicle between the CityPlayback
    // car's timer (CityVehiclePose::destroyedMs) and its own.
    void setDeathTimer(std::int32_t value) { deathTimer = value; }
    std::int32_t getHealth() const { return health; }       // OG-487: Vehicle::getHealth 0x307b69 (+0x398)
    std::int32_t getMaxHealth() const { return maxHealth; } // OG-487: Vehicle::getMaxHealth 0x307b61
    // OG-157 Load tail owners: loadExplosion0x309045's explosionAnimator (+952,
    // the construction reference ~Vehicle drops) and explosionTimeline (+956);
    // the CarSounds (+428) that Init*Sounds initialised and the Vehicle-side
    // sound words (mode +448, parameters +432, the Init*Sounds RPM words) as
    // the existing RetailVehicleSoundFeed.
    const std::shared_ptr<RetailActorSceneAnimator> &explosionAnimatorObject() const { return explosionAnimator; }
    const void *explosionTimelineObject() const { return explosionTimeline; }
    RetailCarSounds *carSoundsObject() const { return carSounds.get(); }
    const RetailVehicleSoundFeed &soundFeed() const { return sounds; }
    RetailVehicleSoundFeed &soundFeed() { return sounds; }
    std::optional<std::int32_t> soundMaximumRpmValue() const { return soundMaximumRpm; }
    // OG-193 (K08): the Vehicle's radio words, the OG-165 RetailVehicleRadio (retail_radio.h). Its
    // savedStation is +196 (Vehicle(int) 0x30a9dc stores 0): RetailVehicleRadio::saveAndStopRadio, the
    // 0x309124 statements of _cleanupSounds (host saveAndStopRadio), stores SoundManager +0x34 into it and
    // RetailVehicleRadio::onCameraEnter 0x30a379 replays it. defaultStation is +0x128 (Load stores the
    // record +96 word). Not yet bound: enabled / started are flags344 bits 23 / 24 (OnSpawn is
    // unported; Vehicle::enable 0x30bb65, OG-329, clears only bit 28), and carSoundMode / sound119Playing
    // are this vehicle's soundFeed().mode (+448) and state().skidSoundPlaying (+793), which RetailVehicle's own _cleanupSounds port writes.
    RetailVehicleRadio &radio() { return radioWords; }
    const RetailVehicleRadio &radio() const { return radioWords; }
    // OG-193 (K08): ~Vehicle 0x311566 `delete carSounds` and 0x3115e6 `explosionAnimator->drop()` run in
    // the host (destroyCarSounds / dropExplosionAnimator); these move the +428 owner and the +952
    // construction reference out to it (NULL afterwards, so ~Vehicle's own resets release nothing more).
    std::unique_ptr<RetailCarSounds> takeCarSounds() { return std::move(carSounds); }
    std::shared_ptr<RetailActorSceneAnimator> takeExplosionAnimator() { return std::move(explosionAnimator); }

    // ---- OG-252: the Load door-animation words, the door state words, immobilize / mobilize and
    // the NPC wheel ground height store.
    // Vehicle::Load 0x310078 / 0x310080 / 0x310088 stores the Structs::Car text words +108 / +116 / +84
    // as enterAnim (+284), exitAnim (+288) and closeDoorAnim (+292) (getEnterAnim 0x307e15 /
    // getExitAnim 0x307e1d / getCloseDoorAnim 0x307e25). Vehicle(int) 0x30a955 leaves them unwritten:
    // empty before Load.
    const std::optional<std::string> &enterAnim() const { return enterAnimText; }
    const std::optional<std::string> &exitAnim() const { return exitAnimText; }
    const std::optional<std::string> &closeDoorAnim() const { return closeDoorAnimText; }
    // isLowVehicle 0x308ef1: strcmp("car_enter_car_low", enterAnim) == 0 (before Load the original
    // strcmp reads an unwritten word: throws). getSeatedAnimation 0x308f1d: isLowVehicle ? 25 : 24.
    bool isLowVehicle() const;
    std::int32_t getSeatedAnimation() const;
    // Vehicle::immobilize 0x30a231 / mobilize 0x30a3e5: unless ScriptManager::areBlockingCommandsSkipped
    // (host blockingCommandsSkipped), the three bodies' SetMassFromShapes / SetMass (immobilize: a zero
    // b2MassData; mobilize: {mass +168 / 3, the body's GetLocalCenter, GetInertia}, the front wheel's
    // data reused for the rear) and immobilized (+1006) = 1 / 0; then vt+0x70 Stop 0x309ead.
    void immobilize() override;
    void mobilize();
    // Vehicle::hideWheels 0x3090b0: GS3DStuff::SetVisibility(false) of the four wheel nodes (+676..+688),
    // the host's setWheelsVisible(false) (OG-356: RetailVehicleExplosionStage::Host).
    void hideWheels() override;
    // NPC::UpdateCarPosIfUnderWheel 0x2fe785's store (0x2fe824 `str r11, [r5, #656]`) of a wheel ground
    // height (+656 + 4 * wheel, groundHeights(), the word UpdatePhysic 0x30e2fe writes). wheel < 4.
    void setWheelGroundHeight(std::size_t wheel, float height);
    // Door words: leftDoorClosed / rightDoorClosed (+1002 / +1003, Vehicle(int) 1), the transition bytes
    // (+1004 / +1005, Vehicle(int) 0), doorSoundSuppression (+904, Vehicle(int) 0; repair 0x30b9a5 stores
    // 2) and animationClipIndex (+964, Vehicle(int) 999999; setDoorAnim stores the door clip index).
    bool isDoorOpened(bool left) const { return !doorClosed[left ? 0 : 1]; } // 0x307e59
    bool isDoorClosed(bool left) const { return doorClosed[left ? 0 : 1]; }  // 0x307e79
    bool doorInTransition(bool left) const { return doorTransition[left ? 0 : 1]; }
    std::int32_t doorSoundSuppression() const { return doorSoundSuppressionWord; }
    void setDoorSoundSuppression(std::int32_t value) { doorSoundSuppressionWord = value; }
    std::int32_t animationClipIndex() const { return clipIndex964; }
    // openDoor 0x313a7d / openDoorFromInside 0x3139f9: the side's closed word = 0, toggleInterior(true),
    // enableSkinning(true), enableBackfaceCulling(false), setDoorAnim("car_open_door" / "car_exit_car"),
    // then SoundManager playEx(122, 0, false, 1, 0, true, 1, 0) with +0x8c set around it (host playSound).
    void openDoor(bool left);
    void openDoorFromInside(bool left);
    // closeDoor 0x30a58d: the side's transition byte = 1, then setDoorAnim("car_close_door").
    void closeDoor(bool left);
    // setDoorAnim 0x30a52d over the door animator (+760 left / +764 right): +964 = vt+0x38
    // getAnimationClipIndex(name) (ISceneNodeAnimator 0x288239: timeline +8 vt+0x18 getClipIndex),
    // vt+0x30 setAnimationClip(+964) (0x288219: timeline vt+0x10 setClip(int)), then when vt+0x44
    // getTimelineCtrl is non-NULL: vt+0x48 setScale(doorAnimationScale +312), +0xc = this,
    // +8 = doorTransitionCallback 0x313955. The animator is a RetailColladaAnimator construction.
    void setDoorAnim(const char *name, bool left);
    // isDoorAnim 0x307e95: getAnimationClipIndex(name) == getTimelineCtrl()->getCurrentClipIndex().
    bool isDoorAnim(const char *name, bool left) const;
    // onDoorClosed 0x3138d5: both doors closed (isDoorClosed(false) first): toggleInterior(false),
    // enableSkinning(false), enableBackfaceCulling(true); then +904 != 0: --+904, else playEx(113, ...)
    // bracketed by +0x8c (host playSound(113, false, true)).
    void onDoorClosed();
    // The non-pooled Vehicle::Load 0x310190 / 0x31019e stores of the two door animators (+760 / +764,
    // the constructAnimator results that host loadScene constructs and adds to the scene); a pooled
    // vehicle's grabSceneNode copies them from its pool words 1 / 2. Borrowed: the scene root's
    // animator list retains them.
    void bindDoorAnimators(RetailActorSceneAnimator *left, RetailActorSceneAnimator *right) {
        pooled.leftDoorAnimator = left;
        pooled.rightDoorAnimator = right;
    }

    // ---- OG-273: the non-pooled Vehicle::Load 0x30ff41 scene block and tail, ~Vehicle's shadow
    // removeChild and Vehicle::isDoorClear. A non-pooled vehicle keeps the same words a pooled one
    // copies from its pool parameters (pooledScene()).
    // Vehicle::Load 0x31016a..0x310394 (s_nodePoolID[metatype] == 0xff; the K09 body of
    // RetailVehicleHost::loadScene) on this vehicle's LevelObject scene (+16):
    //   +908 = CRootSceneNode(+16) +0x28 record +8 (host rootRecord; also the damage morph);
    //   +760 / +764 = constructAnimator(+768 / +772, DefaultFactory) (host constructAnimator), then
    //     +16 vt+0x7c addAnimator and drop of each (the root's animator list retains it; bindDoorAnimators);
    //   +316 / +320 / +324 / +328 = getSceneNodeFromUID("dummy_door_front_left-node" /
    //     "dummy_door_front_right-node" / "car_body-mesh-morpher-skin" / "interior-node");
    //   +408 / +412 = driver vt+0x54 getTexture("./car_texture.tga" / "./car_texture_damage.tga");
    //   +416 = getSceneNodeFromUID("car_body-mesh-morpher-skin"); +672 = ("shadow-node");
    //   (*shadow->getChildren().begin()) vt+0xec setRenderingLayer(1); SetColor(shadow, 0xff000000, 3),
    //     (0xffffffff, 0), (0xffffffff, 1), (0xffffffff, 2); SetMaterialFlag(shadow, 0x400, false),
    //     (0x200, false), (4, true);
    //   +676..+688 = the four wheel nodes, +692 = "car_body-node".
    // A NULL door animator (the original drops it) or a NULL / childless shadow-node (getChildren is
    // dereferenced) throws. The scene must be this vehicle's +16.
    void loadUnpooledScene(RetailActorScene &);
    // OG-606: Vehicle::Load 0x3101d6..0x3101f8, the door statements of that block (loadUnpooledScene runs
    // them in place): `ldr r0, [this, #0x10]; bl getSceneNodeFromUID(retailVehicleDoorNodeUid(true))`
    // (0x3101de), `str r0, [this, #0x13c]` (+316, 0x3101e8); then the same for the right door (0x3101ee)
    // into +320 (0x3101f8). A missing dummy stores NULL, as getSceneNodeFromUID returns it. The words are
    // pooledScene().leftDoor / rightDoor, the ones grabSceneNode 0x3104dc..0x3104ea copies from pool words
    // 3 / 4 for a pooled vehicle (which never reaches this block: a pooled vehicle throws). A
    // RetailVehicleHost::loadScene that stands in for loadUnpooledScene stores the doors through this.
    // The scene must be this vehicle's +16. Both throws (a foreign scene, a pooled vehicle) are port-side
    // guards with no retail counterpart: the original reads +16 itself and only reaches the block when
    // s_nodePoolID == 0xff, so neither case exists there; the port stops instead of writing other words.
    void loadDoorNodes(RetailActorScene &);
    // Vehicle::Load 0x310396..0x3103c6 (after the flags4 bit 0 CreateBody): enableSkinning(false),
    // enableBackfaceCulling(true), toggleInterior(false) (host), then device->getSceneManager()->
    // getRootSceneNode()->addChild(+672): the shadow subtree moves under the global root
    // (RetailActorGraph::registerShadow, as setupSceneNode does for a pooled vehicle). The K09 body
    // of RetailVehicleHost::finishLoadScene.
    void finishUnpooledScene(RetailActorScene &);
    // ~Vehicle 0x311608..0x31162c (pool 0xff, +672 non-NULL; the K09 body of RetailVehicleHost::
    // removeShadow): getRootSceneNode() vt+0x70 removeChild(+672), then +672 = 0.
    void removeUnpooledShadow();
    // Vehicle::isDoorClear(bool left, b2Body *ignore) const 0x30a731: the door dummy (+316 left / +320
    // right) vt+0xb8 getAbsolutePosition (x, y) / 100 as (x, y) in metres; the AABB (x - 0.5, y - 0.5)
    // .. (x + 0.5, y + 0.5); PhysicAttributes::s_world (this vehicle's world) Query(aabb, shapes, 20)
    // into a zeroed array, read until a NULL entry. A shape is skipped when: its categoryBits are 0 and
    // (its groupIndex != PhysicAttributes(+24)->index() + 1 or its maskBits are 0); it is a sensor; its
    // body is `ignore` (when non-NULL) or this vehicle's main body (+632). Otherwise TestSegment(body
    // xf, &lambda, &normal, s, 1.0f) of the diagonal (x - 0.5, y - 0.5)-(x + 0.5, y + 0.5) and then of
    // (x + 0.5, y - 0.5)-(x - 0.5, y + 0.5): a hit (non-zero) returns false. true at the
    // end. A NULL door dummy throws (the original dereferences it).
    bool isDoorClear(bool left, b2Body *ignore) const;
    // Vehicle::tagForKill(bool) 0x30a8f5. true: +344 |= 1 << 25, +4 |= 4, ScriptManager::displayOnMinimap
    // (this, true, true) 0x33e975, LevelObject::showHighlight(0) 0x316d09 (whose icon path RetailLevelObject
    // rejects). false: +344 &= ~(1 << 25), displayOnMinimap(this, false, true), showHighlight(-1).
    void tagForKill(bool tagged);
    // OG-326: Vehicle::getUniqueId 0x307fb5: `ldr [r0, #0x1a8]` (Tuning::vehicleIndex) + 0xffffcfd1 (literal
    // 0x307fc0), a wrapping add of -12335.
    std::int32_t getUniqueId() const {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(tune.vehicleIndex) + 0xffffcfd1u);
    }
    // Vehicle::resetPreviousPos 0x309d2d (public for PlayerTest::justStoleCar 0x301759, OG-326): the sceneNode
    // vt+0x38 absolute transformation, the body (+632) position * 100 and the mean wheel height. A NULL body
    // (before CreateBody) throws: the original dereferences +632.
    void resetPreviousPos();
    // OG-308: Vehicle::disable 0x310fa9 (vt+0x78), verified against the original ARM execution
    // (port/build/reviews/OG-308/og308_oracle.py, tests/world_host_vehicle_disable_original.inc). Not enabled
    // (+4 bit 0): returns. +344 bit 25 (tagged): tagForKill(false). With p = GetPlayer() (host.player(), no
    // NULL test: throws): p->getVehicle() == this (host.playerVehicle()): minimapFollowPlayer; then when
    // p +0xf0 & 0x400 and p+4 vt+0xbc getVehicle: stopDriving(7, true), setAnimation(165, 1.0f, 0, 0, 0),
    // CHudManager::walking, CControlManager::exitCar(true), else CameraManager::enterMode(0, p+4, 0.3f, 0);
    // then setVehicle(NULL). p +0xc8 (Character +196, host.playerLastHitVehicle()) == this: = NULL. p +0x108
    // (the Player's Character target, RetailLevelObjectWorld::targets.player()) == this: the raw
    // Character::SetTarget(0) (vt+0xdc) and _SetTarget(0, true). p +0x170 (host.playerMoveTarget()) == this:
    // = NULL; p +0x138 (host.playerUnknown312()) == this: = NULL. Then stopSiren, _cleanupSounds,
    // cleanupTargetDetection, repair, Stop (vt+0x70), clean (vt+0x80: removeAI(this), then clean()),
    // cleanTargets (vt+0xa0), +0x8c (aiTarget) = NULL, EventManager::raise(EvVehicleDeactivated(this))
    // (host.vehicleDeactivated), +344 = 0x800000 (the whole word) and LevelObject::disable 0x316e81.
    // OG-336: disable() below (the vt+0x78 override) runs this over the host bound at creation.
    void disableVehicle(RetailVehicleDisableHost &);
    // OG-336: vt+0x78 of a Vehicle is Vehicle::disable 0x310fa9 (_ZTV7Vehicle 0x4ab1f8 slot +0x78; LevelObject's
    // 0x316e81 is reached only as its tail): disableVehicle over the RetailVehicleDisableHost bound at creation
    // (RetailCanonicalGameObjectFactory::createVehicle). Unbound, it throws (no LevelObject::disable fallback).
    void disable() override;
    void bindDisableHost(RetailVehicleDisableHost &value) { disableHost = &value; }
    // OG-329: Vehicle::enable 0x30bb65 (vt+0x74 of a Vehicle; OG-336: the override, _ZTV7Vehicle 0x4ab1f8 slot
    // +0x74), verified against the original ARM execution
    // (port/build/reviews/OG-329/og329_oracle.py, tests/world_host_vehicle_enable_original.inc).
    // wasEnabled = LevelObject::isEnabled 0x31683d (+4 bit 0); LevelObject::enable 0x316f55; +344 &= ~(1 << 28)
    // (0xefffffff); when it was not enabled: vt+0x7c Vehicle::init 0x30fedd (init() below), the shadow node
    // (+672) vt+0x50 setVisible(true) (host setVisible(shadow); no NULL test) and +4 |= 4; then repair
    // 0x30b9a5 and the +504 byte (hasBeenStolen) = 0. Every callee is Vehicle state or an existing
    // RetailVehicleHost row (no further host).
    void enable() override;
    // OG-339: Vehicle::OnSpawn 0x30bbbd (vt+0x18), the SpawnPoint::spawn 0x3067d5 pool re-use. When the metatype
    // is pooled (LevelObject::s_nodePoolID[+0x24 byte] != 0xff) and +0x10 (sceneNode) is NULL: vt+0x00
    // grabSceneNode(0, NULL) (Vehicle::grabSceneNode 0x310499). Then +504 (hasBeenStolen) = 0, +344 |= 1 << 23,
    // +4 |= 2, LevelObject::OnSpawn 0x317819 (+4 |= 0x81), vt+0x7c Vehicle::init 0x30fedd, sceneNode vt+0x50
    // setVisible(true) (no NULL test: throws), Vehicle::ResetBodyPosition 0x30b68d, +672 vt+0x50 setVisible(true),
    // +4 |= 4, Vehicle::_resetLights 0x30805d, +344 &= ~2.
    void onSpawn() override;
    // OG-339: Vehicle::OnDespawn 0x310e75 (vt+0x1c) over the RetailVehicleDisableHost bound at creation (OG-336;
    // AIManager::removeAI of vt+0x80 clean, cleanTargets, the PlayerTest stores), so GameObjectManager::despawn
    // 0x316579's vt+0x1c reaches it. Unbound: throws naming it, never falls back to LevelObject::OnDespawn.
    void onDespawn() override;
    // Vehicle::OnDespawn 0x310e75: LevelObject::OnDespawn 0x31780d (+4 &= ~1); +960 = -5000; +4 &= ~0x800;
    // stopSiren 0x308171 (through the GOT); cleanupTargetDetection 0x310881; repair 0x30b9a5; vt+0x70 Stop
    // 0x309ead; vt+0x80 clean 0x310dcd (removeAI(this), then clean()); vt+0xa0 cleanTargets 0x30a491; +0x8c
    // (aiTarget) = NULL. Then p = PlayerTest::GetPlayer 0x300dc9 (no NULL test: throws): p +0xc8 == this: = NULL;
    // p +0x108 == this: p+4 vt+0xdc SetTarget(NULL) and PlayerTest::_SetTarget(NULL, true) 0x301261; p vt+0x1c
    // getVehicle == this: p vt+0x10 setVehicle(NULL); p +0x170 == this: = NULL; p +0x138 == this: = NULL.
    // EventManager::raise(EvVehicleDeactivated(this)) 0x310f18; +344 = 0x800000; pooled: vt+0x04 dropSceneNode
    // 0x309f0d, else sceneNode vt+0x50 setVisible(false). Unlike disable 0x310fa9: no tagForKill, no
    // minimap / exit-car / camera rows, no _cleanupSounds and no LevelObject::disable.
    void despawnVehicle(RetailVehicleDisableHost &);
    void forgetRent(); // OG-692: the deviation of disable 0x310fa9 / OnDespawn 0x310e75 for a rented car
    // Vehicle::getHasBeenStolen 0x307fad / setHasBeenStolen 0x307fa1: the +504 byte (Vehicle(int) 0x30ab1e
    // stores 0; setHasBeenStolen stores 1; Vehicle::enable 0x30bbb2 stores 0).
    bool hasBeenStolen() const { return beenStolen; }
    void setHasBeenStolen() { beenStolen = true; }
    // Test-only (OG-336): pre-sets the bytes / word around Vehicle::init 0x30fedd that a unit rig has no
    // production writer for (+505 airborne, +506..+509 wheel contacts, +510 airborne sound, +793
    // skidSoundPlaying, +780), so the OG-329 oracle's "allwords" scenarios run natively.
    void presetInitWordsForTest(bool airborne505, const std::array<bool, 4> &contacts506, std::uint8_t sound510,
                                bool skid793, float word780) {
        unknown505 = airborne505;
        contact = contacts506;
        vehicleState.airborneSound = sound510;
        vehicleState.skidSoundPlaying = skid793;
        value780 = word780;
    }
    // OG-308: Vehicle::cleanTargets 0x30a491 (vt+0xa0): GameObjectManager::GetFirst(s_gom, 0) 0x314ff5 and the
    // LevelObject +0xc chain; per object LevelObject::s_type[+0x24 byte] (RetailLevelObjectTables::category of
    // cachedMetatype): 5 (a Character): +0x104 (its Character target) == this: vt+0xdc SetTarget(NULL); +0xc4
    // == this: = NULL; vt+0xbc getVehicle == this: vt+0xb8 setVehicle(NULL). 3 (a Vehicle): +0x8c (aiTarget)
    // == this: = NULL. Other categories are skipped.
    void cleanTargets(RetailVehicleDisableHost &);

  private:
    // doorTransitionCallback 0x313955 (timeline callback, data = the Vehicle): without both door
    // animators it returns; left = (leftDoorAnimator vt+0x44 == timeline) (the right one's vt+0x44 is
    // also read); when isDoorAnim("car_close_door") or isDoorAnim("car_exit_car") of that side: its
    // closed word = 1, transition byte = 0, onDoorClosed.
    static void doorTransitionCallback(RetailTimeline &, void *vehicle);
    RetailColladaAnimator &doorAnimator(bool left, const char *caller) const;
    RetailTimeline &doorTimeline(bool left, const char *caller) const;
    void openDoorWithClip(const char *clip, bool left);
    // OG-329: Vehicle::init 0x30fedd (vt+0x7c; LevelObject's slot is 0x3168ad): +632 (body) NULL: CreateBody
    // 0x30fac9; then the bytes +506..+509 (wheel contacts), +511 (stop flags), +792 (turnSoundPlaying), +793
    // (skidSoundPlaying) = 0 and the words +784 (sensorContactCount), +924 (the rocket / death word), +976
    // (speed, 0.0f), +776 (AI speed, 0.0f) = 0. Only Vehicle::enable reaches it.
    void init();
    const RetailPhysicMaterialTypes *materialTypes = &retailPhysicMaterialTypeDefaults();
    void loadExplosion(const char *name);       // loadExplosion0x309045
    void initSounds(std::int32_t type);         // Init4CylNa/V6na/V6Turbo/V8Z06Sounds
    class CollisionReads;
    void shiftGears(std::uint32_t speed);       // _shiftGears0x311da9
    float adjustEnginePitch(std::uint32_t speed); // _adjustEnginePitch0x307bcd
    void playDriveSfx(std::uint32_t speed);     // playDriveSfx0x312d19
    void cleanupSounds();                       // _cleanupSounds0x3090e9
    void cleanupTargetDetection();              // 0x310881
    void timelineMiddle(RetailVehicleNode);
    void timelineStart(RetailVehicleNode);
    void createWheels();
    void updateCarTireTrails(std::uint8_t alpha); // UpdateCarTireTrails0x309601 (first argument unused)
    void freeTireTrails();                        // TrailMgr::FreeTrail loop (stopDriving / ~Vehicle)
    void setYaw(float radians);                 // _setYaw0x30a054
    void pursuitDestination();                  // _processAIFlags' shared aiTarget destination block
    bool isDrivenByPlayer();                    // file-local isDrivenByPlayer (Vehicle.cpp)
    void resetBodyPosition();
    RetailVehiclePhysicAttributes &attributes();
    const RetailSceneMatrix &absolute();
    bool hasSceneNodePool();
    bool driverIsPlayer();

    b2World &physicsWorld;
    RetailVehicleHost &host;
    Tuning tune;
    std::int32_t &health = tune.health;
    std::int32_t &maxHealth = tune.maxHealth;
    // OG-370: the skin (+324), wheel (+676..+688) and exterior (+692) scene identities are the
    // pooled words (pooled.skin / wheels / exterior), one field per original offset.
    // Physics.
    b2Body *collisionBody = nullptr, *leftCollisionBody = nullptr, *rightCollisionBody = nullptr;
    b2Joint *wheelJoint = nullptr, *rearWheelJoint = nullptr;
    RetailPhysicsOwnerState ownerState{};
    std::unique_ptr<RetailPhysicsBodyData> bodyData;
    b2FilterData collisionFilter{};
    // Vehicle fields.
    RetailVehiclePoint euler{}; // rotationX/Y/Z (+148/+152/+144)
    float &rotationZ = euler[2];
    float speed = 0, unknown776 = 0, driveForce = 0, skidAmount = 0, init652 = 0, init1008 = 1000.0f;
    float turnAmount = 0;
    bool turnLeft = true, coasting = false, init388 = false, unknown505 = false;
    std::uint8_t unknown511 = 0;
    // ContactListener record: sensorContactCount +784, turnSoundPlaying +792,
    // flags344 (Vehicle(int) 8388608), driver identity, rocket word +924.
    RetailContactVehicleState contactRecord{0, false, 8388608u, nullptr, 0};
    std::uint32_t &flags344 = contactRecord.flags344;
    std::int32_t &deathTimer = contactRecord.rocketContactWord924;
    std::int32_t spawnType = -1, unknown132 = 0, unknown240 = -1;
    RetailVehicleMotion motion{};
    std::array<RetailVehiclePoint, 4> wheelPosition{}, wheelOffset{};
    RetailVehiclePoint bodyOffset{}, previousPos{};
    std::array<float, 4> wheelGroundHeights{}, suspensionNow{}, suspensionPrev{}, wheelVerticalVelocity{};
    std::array<bool, 4> contact{};
    std::array<Spring, 4> spring{};
    const RetailLevelObject *driver = nullptr;
    // OG-109 state (Vehicle(int) defaults; see RetailVehicleState).
    RetailVehicleState vehicleState;
    RetailDeformationMesh *damageMorph = nullptr;
    // OG-142 AI fields (see RetailVehicleAiState).
    RetailVehiclePoint destination{}, adjustedDestination{};
    bool destinationReachable = false, driveToLocationFlag = false;
    std::int32_t waitDuration = 0, sirenChannel = 0, currentWaypoint = 0;
    const RetailNpcPath *path = nullptr;
    RetailLevelObject *target140 = nullptr;
    float value780 = 0;
    // OG-157 Load tail.
    std::shared_ptr<RetailActorSceneAnimator> explosionAnimator; // +952
    const void *explosionTimeline = nullptr;                     // +956
    std::unique_ptr<RetailCarSounds> carSounds;                  // +428
    RetailVehicleSoundFeed sounds;                               // +432..+488
    std::optional<std::int32_t> soundMaximumRpm;                 // soundMaximumRpm, written by Init*Sounds only
    RetailVehicleRadio radioWords;                               // +196 savedStation, +0x128 (OG-193)
    // OG-161.
    std::array<RetailTrail *, 4> wheelTrails{};                  // +796..+808 (Vehicle(int) NULL)
    RetailVehiclePooledScene pooled;
    // OG-252 (Vehicle(int) 0x30a955 values: 0x30adca / 0x30add4..0x30addc / 0x30ad42 / 0x30ad9a).
    std::optional<std::string> enterAnimText, exitAnimText, closeDoorAnimText; // +284 / +288 / +292
    std::array<bool, 2> doorClosed{true, true};      // +1002 left / +1003 right
    std::array<bool, 2> doorTransition{false, false}; // +1004 left / +1005 right
    std::int32_t doorSoundSuppressionWord = 0;       // +904
    std::int32_t clipIndex964 = 999999;              // +964 animationClipIndex
    bool beenStolen = false;                         // +504 (OG-329; Vehicle(int) 0x30ab1e stores 0)
    RetailVehicleDisableHost *disableHost = nullptr; // OG-336: vt+0x78's callees, bound at creation
    bool destructionBegun = false;                   // OG-661: beginDestruction ran (port state)
};

// OG-441: Vehicle::playHorn 0x312fb9 up to its SoundManager call, shared by the world session's ContactListener host
// (world_host_contacts.h retailVehiclePlayHorn) and CityRender's (city_vehicle_physics.cpp): column = lrand48() % 7
// (0x312fc4..0x312fca); +972 == -1 draws lrand48() & 0x80000001 sign-fixed (% 2) and stores it to +972 (0x313068..
// 0x313076); the sound id is row (+972 == 0 ? {226, 239, 230, 232, 229, 244, 243} : {226, 239, 230, 232, 236, 227,
// 234})[column] (the switch tables .rodata 0x41f7c8 / 0x41f7ac). The caller then plays it (+0x8c = 1; playEx(id, NULL,
// false, 1.0f, 0, true, 1.0f, NULL); +0x8c = 0) and stores +792 = 1 (0x31301e).
std::int32_t retailVehicleHornSound(RetailVehicle &vehicle, const std::function<std::int32_t()> &lrand48);
