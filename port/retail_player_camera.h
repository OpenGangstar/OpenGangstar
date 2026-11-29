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
// listener, lrand48 and explosion-shake callees are world owners this host does not have: they
// throw std::logic_error naming the original callee (CAMERA.md "OG-173").

#include "retail_camera.h"

#include <memory>

class RetailPlayerObject;
class RetailTargetEntity;

// The RetailCameraObject identity of GS3DStuff::playerTest in RetailPlayerCameraHost.
inline constexpr RetailCameraObject retailPlayerCameraObject = 0;

class RetailPlayerCameraHost final : public RetailCameraHost {
  public:
    // Borrowed: the application CameraManager and the GS3DStuff::playerTest slot (filled by
    // world-load step 9); both outlive the host.
    RetailPlayerCameraHost(RetailCameraManager &camera, const std::shared_ptr<RetailPlayerObject> &playerTest);

    // The camera identity of a camera call's LevelObject argument: the Player is
    // retailPlayerCameraObject; any other object has no identity here and throws.
    RetailCameraObject identity(RetailTargetEntity &object) const;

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
    // ---- not owned here (throw)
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
    RetailCameraManager &camera;
    const std::shared_ptr<RetailPlayerObject> &playerTest;
};

// The FollowCamera +0x24 PhysicAttributes(1, NULL) in the terrain context and world of the
// Player's own PhysicAttributes (the one native height context of the world).
std::shared_ptr<RetailFollowCameraPhysics> retailPlayerFollowCameraPhysics(RetailPlayerObject &player);
