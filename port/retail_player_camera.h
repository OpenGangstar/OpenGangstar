#pragma once

// OG-173: the RetailCameraHost over the canonical Player (GS3DStuff::playerTest, OG-158
// RetailPlayerObject), so that the world load's CameraManager::enterMode(0, player, 0, 0)
// 0x3322bd (GS3DStuff::load step 11) runs natively on the application RetailCameraManager.
//
// FollowCamera::init0x333789 reaches, on its owner (the PlayerTest LevelObject subobject;
// PlayerTest vtable 0x4aaf6c):
//   vt+0x30 LevelObject::GetPosition0x31684d   -> RetailLevelObject::getPosition (context scene)
//   vt+0x3c LevelObject::GetFront0x31782d      -> RetailLevelObject::getFront    (context scene)
//   +0x18->+8 PhysicInfo[0], SetPhysicInfo / GetHeight on FollowCamera +0x24
//                                              -> RetailFollowCameraPhysics::ownerHeight over the
//                                                 Player's PhysicAttributes height controller
//   vt+0xc8 Character::setCameraOffset0x2f1771 -> RetailPlayerObject::cameraOffset (+0x50)
// The scene node is the Player's current context scene (PlayerTest::switchContext stores it at
// +0x10); no position is cached or substituted here. The other LevelObject / Character reads the
// cameras make on the Player are answered from the same owner. Vehicle, FPS, touch, sound
// listener, lrand48 and explosion-shake callees are world owners this host does not have: until a
// world binds its RetailPlayerCameraWorld (OG-202, K24: the world session's RetailWorldCamera,
// world_host_camera.h) they throw std::logic_error naming the original callee (CAMERA.md "OG-173").
// With a world bound, the camera LevelObject arguments other than the Player (a Vehicle of
// VehicleCamera, a LockCamera target) have identities too, resolved by that world (CAMERA.md
// "OG-202").

#include "retail_camera.h"

#include <memory>

class RetailLevelObject;
class RetailPlayerObject;
class RetailTargetEntity;

// OG-202 (HOST_INVENTORY.md K24): the world-owned half of the camera callees, bound into
// RetailPlayerCameraHost by the world that owns their owners (RetailWorldSession binds its
// RetailWorldCamera). Object identities other than the Player's are the world's: identity() gives a
// LevelObject its camera identity (> retailPlayerCameraObject) and object() resolves it again (the
// original holds the LevelObject pointer itself). The rest are the RetailCameraHost rows of the same
// name (retail_camera.h); setListener is the K12 row (SoundManager::setListenerPos 0x352841).
class RetailPlayerCameraWorld {
  public:
    virtual ~RetailPlayerCameraWorld() = default;
    virtual RetailCameraObject identity(RetailLevelObject &) = 0;
    virtual std::shared_ptr<RetailLevelObject> object(RetailCameraObject) = 0;
    virtual std::int32_t velocityDirection(RetailCameraObject) = 0;
    virtual float speed(RetailCameraObject) = 0;
    virtual RetailCameraVector basisX(RetailCameraObject) = 0;
    virtual RetailCameraVector basisY(RetailCameraObject) = 0;
    virtual RetailCameraVehicleSettings vehicleSettings(RetailCameraObject) = 0;
    virtual void vehicleCameraEnter(RetailCameraObject) = 0;
    virtual void fpsEnter(RetailPlayerObject &owner) = 0;
    virtual void fpsExit(RetailPlayerObject &owner) = 0;
    virtual bool menuConsumedCursors() = 0;
    virtual std::vector<RetailCameraTouchPoint> touchPoints() = 0;
    virtual void rotatePlayer(float angleRadians) = 0;
    virtual void setListener(const RetailCameraVector &position, const RetailCameraVector &lookAt,
                             const RetailCameraVector &up) = 0;
    virtual std::int32_t lrand48() = 0;
    virtual float cameraShakeTimer() = 0;
    virtual void setCameraShakeTimer(float) = 0;
};

// The RetailCameraObject identity of GS3DStuff::playerTest in RetailPlayerCameraHost.
inline constexpr RetailCameraObject retailPlayerCameraObject = 0;

class RetailPlayerCameraHost final : public RetailCameraHost {
  public:
    // Borrowed: the application CameraManager and the GS3DStuff::playerTest slot (filled by
    // world-load step 9); both outlive the host.
    RetailPlayerCameraHost(RetailCameraManager &camera, const std::shared_ptr<RetailPlayerObject> &playerTest);

    // The camera identity of a camera call's LevelObject argument: the Player is
    // retailPlayerCameraObject; any other LevelObject has the bound world's identity (without a
    // bound world, or for a target that is no LevelObject, it throws).
    RetailCameraObject identity(RetailTargetEntity &object) const;

    // OG-202: binds (or, with nullptr, unbinds) the world half of the callees. The world outlives
    // its binding; RetailWorldSession binds its RetailWorldCamera at construction and unbinds it in
    // its destructor.
    void bindWorld(RetailPlayerCameraWorld *world) { worldPart = world; }
    RetailPlayerCameraWorld *boundWorld() const { return worldPart; }

    // GS3DStuff::load step 11: CameraManager::getInstance0x332539, then
    // enterMode0x3322bd(0, playerTest, 0, 0) on the manager with this host; with playerTest
    // NULL the original passes a NULL owner (0x2e04b4) and so does this. When the manager's
    // FollowCamera +0x24 attributes are not bound yet (the native manager is built without a
    // height context), they are first bound from the Player's; attributes of another world
    // (no CameraManager::clean at its teardown) throw (CAMERA.md "OG-173").
    void enterPlayerMode();

    // ---- LevelObject
    RetailCameraVector position(RetailCameraObject) override;   // GetPosition0x31684d
    RetailCameraVector front(RetailCameraObject) override;      // GetFront0x31782d
    RetailCameraVector right(RetailCameraObject) override;      // GetRight0x317855
    bool hasSceneNode(RetailCameraObject) override;             // +0x10 != NULL
    RetailCameraVector sceneNodeZAxis(RetailCameraObject) override;
    // ---- Character
    float heightAboveGround(RetailCameraObject) override;       // +0x9c (Character +156)
    RetailCameraVector cameraOffset(RetailCameraObject) override;  // getCameraOffset0x2f1469
    void setCameraOffset(RetailCameraObject, const RetailCameraVector &) override; // 0x2f1771
    float followPhysicsHeight(RetailCameraObject owner, const RetailCameraVector &position) override;
    RetailCameraObject playerTarget(RetailCameraObject player) override; // _GetTarget0x300db9 (+264)
    // ---- the bound world's (OG-202, K24 / K12; without a bound world they throw)
    std::int32_t velocityDirection(RetailCameraObject) override;
    float speed(RetailCameraObject) override;
    RetailCameraVector basisX(RetailCameraObject) override;
    RetailCameraVector basisY(RetailCameraObject) override;
    RetailCameraVehicleSettings vehicleSettings(RetailCameraObject) override;
    void vehicleCameraEnter(RetailCameraObject) override;
    void fpsEnter(RetailCameraObject) override;
    void fpsExit(RetailCameraObject) override;
    bool menuConsumedCursors() override;
    std::vector<RetailCameraTouchPoint> touchPoints() override;
    void rotatePlayer(float) override;
    void setListener(const RetailCameraVector &, const RetailCameraVector &, const RetailCameraVector &) override;
    std::int32_t lrand48() override;
    float cameraShakeTimer() override;
    void setCameraShakeTimer(float) override;

  private:
    RetailPlayerObject &player(RetailCameraObject) const;
    RetailPlayerCameraWorld &world(const char *callee) const;
    // A LevelObject argument that is not the Player (the bound world's object; throws without one).
    std::shared_ptr<RetailLevelObject> other(RetailCameraObject, const char *callee) const;
    RetailCameraManager &camera;
    const std::shared_ptr<RetailPlayerObject> &playerTest;
    RetailPlayerCameraWorld *worldPart = nullptr;
};

// The FollowCamera +0x24 PhysicAttributes(1, NULL) in the terrain context and world of the
// Player's own PhysicAttributes (the one native height context of the world).
std::shared_ptr<RetailFollowCameraPhysics> retailPlayerFollowCameraPhysics(RetailPlayerObject &player);
