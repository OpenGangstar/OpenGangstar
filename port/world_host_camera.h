#pragma once

// OG-202 (HOST_INVENTORY.md cluster K24): RetailWorldCamera, the production camera host part of the
// world session: the RetailCameraHost callees whose owners are world objects (the Vehicle of
// VehicleCamera, the FPSCamera owner's PlayerTest, the CHudManager / CControlManager / MenuManager /
// TouchScreenBase singletons, libc lrand48, Explosion::s_cameraShakeTimer, SoundManager). It holds no
// camera state: the camera is the application's one RetailCameraManager, driven through the OG-173
// RetailPlayerCameraHost (retail_player_camera.h), into which RetailWorldSession binds this part
// (RetailPlayerCameraHost::bindWorld). See CAMERA.md "OG-202".
//
// The 16 K24 rows and their implementation:
//   sceneNodeZAxis       RetailPlayerCameraHost: the owner's scene node absolute matrix [8], [9], [10]
//                        (the Player's, or a LevelObject of this world)
//   followPhysicsHeight  RetailPlayerCameraHost: SetPhysicInfo(owner PhysicInfo[0]) + GetHeight on the
//                        manager's FollowCamera +0x24 (the Player, or a Character of this world)
//   velocityDirection    Vehicle::getVelDirec 0x311cdd (RetailVehicle::getVelDirec)
//   speed                LevelObject vt+0x58 GetSpeed: LevelObject::GetSpeed 0x2f1431 (0.0f) or
//                        Vehicle::GetSpeed 0x307ba5 (the K10 RetailWorldVehicleWorld::objectSpeed)
//   basisX / basisY      Vehicle +0x50 / +0x44 (RetailVehicle::motionState().basisX / basisY)
//   vehicleSettings      Vehicle +0x3a4..+0x3b4 (RetailVehicle::tuning().camera, Load's record words
//                        164, 152, 100, 144, 140)
//   vehicleCameraEnter   Vehicle::onCameraEnter 0x30a379: RetailVehicleRadio::onCameraEnter over the
//                        Vehicle's flags344 bits 23 / 24, SoundManager::playRadio 0x352f21 (the K12
//                        RetailAudio), CHudManager::hide / show and ScriptManager::isInCinematic (the
//                        session's RetailWorldVehicleRadioHost)
//   fpsEnter             FPSCamera::enter 0x333f71 after its flag test: CHudManager::sniping 0x323abd,
//                        PlayerTest::_SetTarget(NULL, false) 0x301261, PlayerTest::hideMesh 0x300d85,
//                        sceneNode (+0x10) vt+0x50 setVisible(false), CControlManager::unlock 0x32d445
//   fpsExit              FPSCamera::exit 0x3340c1 before its setFOV(50): CControlManager::exitSniping
//                        (false) 0x32d45d, PlayerTest::showMesh 0x301595, sceneNode setVisible(true)
//   menuConsumedCursors  MenuManager::consumedCursors 0x2e3f19: the +0x19c word (non-zero)
//   touchPoints          FPSCamera::updateTouchInputs 0x334389: TouchScreenBase vt+0x54
//                        getTouchIDList, then per id vt+0x44 getFirstTouchPoint (result unused) and
//                        vt+0x40 getTouchPoint (Application +0x2c)
//   rotatePlayer         FPSCamera::scroll 0x333e41: GetPlayer()->SetRotation (LevelObject vt+0x48
//                        0x316881) of GetRotation (vt+0x34 0x316899: sceneNode vt+0xa8, no NULL test)
//                        * quaternion().set(0, 0, angle)
//   lrand48              libc lrand48 (CameraManager::update 0x33283c..0x332848): the application's
//                        RetailRandom48 stream
//   cameraShakeTimer / setCameraShakeTimer   Explosion::s_cameraShakeTimer: the session's
//                        RetailExplosionGlobals (the word Explosion::drawExplosion 0x32f6dd sets)
// and the K12 row setListener: SoundManager::setListenerPos 0x352841, a `bx lr` on Android
// (RetailWorldSound::setListener, OG-199).
//
// Strict dependency: CHudManager::sniping 0x323abd swaps the active IHud to the CHudManager sniper
// (+0x10) or camera (+0x14) IHud by the Player's weapon type, which RetailHud does not model (K11,
// retail_hud.h); the session's hudSniping owner throws naming it, so fpsEnter stops there as the
// original's first callee.

#include "retail_object_views.h"
#include "retail_player_camera.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

class RetailControlManager;
class RetailLevelObject;
class RetailMenuManager;
class RetailPlayerObject;
class RetailRandom48;
class RetailVehicle;
class RetailVehicleRadioHost;
class RetailWorldSound;
class TouchScreenBase;
struct RetailExplosionGlobals;

struct RetailWorldCameraOwners {
    // PlayerTest::GetPlayer 0x300dc9 (GS3DStuff::playerTest; NULL before world-load step 9).
    std::function<RetailPlayerObject *()> player;
    RetailMenuManager &menu;             // MenuManager::getInstance 0x2e4895
    TouchScreenBase &touchScreen;        // Application::GetTouchScreen (Application +0x2c)
    RetailRandom48 &random;              // libc lrand48 (the application's stream)
    RetailExplosionGlobals &explosion;   // Explosion::s_cameraShakeTimer (the session's statics)
    RetailWorldSound &sound;             // K12: SoundManager (setListenerPos, playRadio)
    // Application +0x48 CControlManager (RetailSessionHost::controlManager()).
    std::function<RetailControlManager &()> controls;
    // CHudManager::sniping 0x323abd on Application +0x4c (K11; see the strict dependency above).
    std::function<void()> hudSniping;
    // The RetailVehicleRadioHost of Vehicle::onCameraEnter on `vehicle` (CHudManager::hide / show,
    // ScriptManager::isInCinematic): the session's RetailWorldVehicleRadioHost.
    std::function<std::unique_ptr<RetailVehicleRadioHost>(RetailVehicle &vehicle)> radioHost;
    // LevelObject vt+0x58 GetSpeed: the K10 RetailWorldVehicleWorld::objectSpeed.
    std::function<float(RetailLevelObject &)> objectSpeed;
};

class RetailWorldCamera final : public RetailPlayerCameraWorld {
  public:
    explicit RetailWorldCamera(const RetailWorldCameraOwners &owners) : o(owners) {}
    RetailWorldCamera(const RetailWorldCamera &) = delete;
    RetailWorldCamera &operator=(const RetailWorldCamera &) = delete;

    // ---- object identities (the original passes the LevelObject pointer). An object keeps its
    // identity while it lives (keyed by its address and shared-ownership identity in a
    // RetailObjectViews); identities are never reused, and resolving one whose object died throws
    // (the original reads a dangling pointer). Objects no shared owner holds are rejected.
    RetailCameraObject identity(RetailLevelObject &) override;
    std::shared_ptr<RetailLevelObject> object(RetailCameraObject) override;
    std::size_t identities() const { return objects.size(); }

    // ---- Vehicle (the VehicleCamera +0x1c object)
    std::int32_t velocityDirection(RetailCameraObject) override;     // Vehicle::getVelDirec 0x311cdd
    float speed(RetailCameraObject) override;                        // vt+0x58 GetSpeed
    RetailCameraVector basisX(RetailCameraObject) override;          // +0x50
    RetailCameraVector basisY(RetailCameraObject) override;          // +0x44
    RetailCameraVehicleSettings vehicleSettings(RetailCameraObject) override; // +0x3a4..+0x3b4
    void vehicleCameraEnter(RetailCameraObject) override;            // Vehicle::onCameraEnter 0x30a379
    // ---- FPSCamera (owner: the PlayerTest)
    void fpsEnter(RetailPlayerObject &owner) override;
    void fpsExit(RetailPlayerObject &owner) override;
    bool menuConsumedCursors() override;                             // MenuManager::consumedCursors 0x2e3f19
    std::vector<RetailCameraTouchPoint> touchPoints() override;      // updateTouchInputs' touch list
    void rotatePlayer(float angleRadians) override;                  // FPSCamera::scroll SetRotation
    // ---- CameraManager::update 0x332771
    void setListener(const RetailCameraVector &position, const RetailCameraVector &lookAt,
                     const RetailCameraVector &up) override;          // SoundManager::setListenerPos 0x352841
    std::int32_t lrand48() override;                                 // libc lrand48
    float cameraShakeTimer() override;                               // Explosion::s_cameraShakeTimer
    void setCameraShakeTimer(float) override;

  private:
    RetailVehicle &vehicle(RetailCameraObject, std::shared_ptr<RetailLevelObject> &held, const char *callee);
    RetailWorldCameraOwners o;
    // The identities are an OG-245 RetailObjectViews registry (address + shared-owner identity; an
    // object that died keeps its retired identity, never handed out again). objects[i] is the shared
    // owner of identity i + 1 (retailPlayerCameraObject is the Player's), which object() resolves.
    RetailObjectViews<RetailCameraObject> ids;
    std::vector<std::weak_ptr<RetailLevelObject>> objects;
};

// The Player's yaw step, one implementation for both original callers: LevelObject vt+0x48 SetRotation
// (LevelObject::SetRotation 0x316881) of vt+0x34 GetRotation (0x316899: sceneNode vt+0xa8, no NULL test)
// * quaternion().set(0, 0, angle) (retailCameraFpsRotatePlayer). FPSCamera::scroll 0x333e84..0x333ef2
// (RetailWorldCamera::rotatePlayer) and SniperControlHandler::onKeyboardEvent 0x32f2f4..0x32f328 'A' / 'D'
// (K25 RetailWorldControlsFoot::rotatePlayer) run the same statements. A Player without a scene node is
// the original NULL dereference (throws, naming `caller`).
void retailWorldRotatePlayer(RetailPlayerObject &player, float angleRadians, const char *caller);
