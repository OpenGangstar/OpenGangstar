#include "retail_player_camera.h"

#include "retail_actor_physics.h"
#include "retail_actor_scene.h"
#include "retail_height.h"
#include "retail_player_object.h"

#include <stdexcept>
#include <string>

namespace {
[[noreturn]] void notOwned(const char *callee) {
    throw std::logic_error(std::string("RetailPlayerCameraHost: ") + callee +
                           " has no owner in the Player camera host (CAMERA.md \"OG-173\")");
}
} // namespace

RetailPlayerCameraHost::RetailPlayerCameraHost(RetailCameraManager &manager,
                                               const std::shared_ptr<RetailPlayerObject> &player)
    : camera(manager), playerTest(player) {}

RetailPlayerObject &RetailPlayerCameraHost::player(RetailCameraObject object) const {
    if (object != retailPlayerCameraObject)
        throw std::logic_error("RetailPlayerCameraHost: camera object " + std::to_string(object) +
                               " is not GS3DStuff::playerTest");
    // The cameras pass a NULL owner to no host call (FollowCamera::init's owner-NULL branch
    // 0x33379c -> 0x333880 reads nothing), so a Player query without a Player is a host misuse.
    if (!playerTest)
        throw std::logic_error("RetailPlayerCameraHost: a Player query while GS3DStuff::playerTest is NULL");
    return *playerTest;
}

RetailCameraObject RetailPlayerCameraHost::identity(RetailTargetEntity &object) const {
    if (playerTest && &object == static_cast<RetailTargetEntity *>(playerTest.get()))
        return retailPlayerCameraObject;
    throw std::logic_error("RetailPlayerCameraHost: a camera LevelObject other than GS3DStuff::playerTest");
}

void RetailPlayerCameraHost::enterPlayerMode() {
    if (!playerTest) {
        // GS3DStuff::load NULL-guards the PlayerTest -> LevelObject adjustment (0x2e035a..0x2e0362;
        // 0x2e04b4 passes r2 = 0): enterMode(0, NULL, 0, 0). FollowCamera::init takes its
        // owner-NULL branch; no attributes are needed (its tail is held until they are bound).
        camera.enterMode(*this, 0, retailCameraNull, 0.f, 0);
        return;
    }
    RetailPlayerObject &p = *playerTest;
    auto *attributes = p.characterPhysics();
    if (!attributes)
        throw std::runtime_error("RetailPlayerCameraHost: the Player has no PhysicAttributes (PlayerTest ctor)");
    if (!camera.follow.physics)
        camera.bindFollowPhysics(retailPlayerFollowCameraPhysics(p));
    else if (!camera.follow.physics->inContext(attributes->actor().heightController()))
        throw std::logic_error("RetailPlayerCameraHost: FollowCamera +0x24 belongs to a previous world; "
                               "GS3DStuff::unload's CameraManager::clean must run at its teardown");
    camera.enterMode(*this, 0, retailPlayerCameraObject, 0.f, 0);
}

std::shared_ptr<RetailFollowCameraPhysics> retailPlayerFollowCameraPhysics(RetailPlayerObject &player) {
    auto *attributes = player.characterPhysics();
    if (!attributes)
        throw std::runtime_error("RetailPlayerCameraHost: the Player has no PhysicAttributes (PlayerTest ctor)");
    auto &height = attributes->actor().heightController();
    return std::make_shared<RetailFollowCameraPhysics>(height.terrainContext(), height.physicsWorld());
}

// ---- LevelObject: the Player's current context scene (RetailLevelObject throws without one,
// where the original dereferences +0x10).
RetailCameraVector RetailPlayerCameraHost::position(RetailCameraObject o) { return player(o).getPosition(); }
RetailCameraVector RetailPlayerCameraHost::front(RetailCameraObject o) { return player(o).getFront(); }
RetailCameraVector RetailPlayerCameraHost::right(RetailCameraObject o) { return player(o).getRight(); }
bool RetailPlayerCameraHost::hasSceneNode(RetailCameraObject o) { return player(o).sceneNode() != nullptr; }
RetailCameraVector RetailPlayerCameraHost::sceneNodeZAxis(RetailCameraObject o) {
    // sceneNode(+0x10)->getAbsoluteTransformation() (vt+0x38) words [8], [9], [10]: the cached
    // absolute matrix LevelObject::GetFront / GetRight read too.
    auto *scene = player(o).sceneNode();
    if (!scene)
        throw std::runtime_error("RetailPlayerCameraHost: the Player has no scene node (original NULL dereference)");
    const auto &m = scene->root().absolute();
    return {m[8], m[9], m[10]};
}

// ---- Character
float RetailPlayerCameraHost::heightAboveGround(RetailCameraObject o) { return player(o).height156Value(); }
RetailCameraVector RetailPlayerCameraHost::cameraOffset(RetailCameraObject o) { return player(o).cameraOffset; }
void RetailPlayerCameraHost::setCameraOffset(RetailCameraObject o, const RetailCameraVector &value) {
    player(o).cameraOffset = value;
}
float RetailPlayerCameraHost::followPhysicsHeight(RetailCameraObject o, const RetailCameraVector &at) {
    RetailPlayerObject &p = player(o);
    if (!camera.follow.physics)
        throw std::logic_error("RetailPlayerCameraHost: FollowCamera +0x24 PhysicAttributes is not bound");
    auto *attributes = p.characterPhysics();
    if (!attributes)
        throw std::runtime_error(
            "RetailPlayerCameraHost: owner->getPhysicAttributes() is NULL (original NULL dereference)");
    return camera.follow.physics->ownerHeight(attributes->actor().heightController().state(0), at);
}
RetailCameraObject RetailPlayerCameraHost::playerTarget(RetailCameraObject o) {
    const auto target = player(o).target().entity();
    return target ? identity(*target) : retailCameraNull;
}

// ---- not owned here
std::int32_t RetailPlayerCameraHost::velocityDirection(RetailCameraObject) { notOwned("Vehicle::getVelDirec0x311cdd"); }
float RetailPlayerCameraHost::speed(RetailCameraObject) { notOwned("Vehicle::GetSpeed (vt+0x58)"); }
RetailCameraVector RetailPlayerCameraHost::basisX(RetailCameraObject) { notOwned("Vehicle +0x50"); }
RetailCameraVector RetailPlayerCameraHost::basisY(RetailCameraObject) { notOwned("Vehicle +0x44"); }
RetailCameraVehicleSettings RetailPlayerCameraHost::vehicleSettings(RetailCameraObject) {
    notOwned("Vehicle +0x3a4..+0x3b4");
}
void RetailPlayerCameraHost::vehicleCameraEnter(RetailCameraObject) { notOwned("Vehicle::onCameraEnter0x30a379"); }
void RetailPlayerCameraHost::fpsEnter(RetailCameraObject) { notOwned("FPSCamera::enter0x333f71 callees"); }
void RetailPlayerCameraHost::fpsExit(RetailCameraObject) { notOwned("FPSCamera::exit0x3340c1 callees"); }
bool RetailPlayerCameraHost::menuConsumedCursors() { notOwned("MenuManager::consumedCursors"); }
std::vector<RetailCameraTouchPoint> RetailPlayerCameraHost::touchPoints() { notOwned("TouchScreenBase touch list"); }
void RetailPlayerCameraHost::rotatePlayer(float) { notOwned("FPSCamera::scroll SetRotation"); }
void RetailPlayerCameraHost::setListener(const RetailCameraVector &, const RetailCameraVector &,
                                         const RetailCameraVector &) {
    notOwned("SoundManager::setListenerPos");
}
std::int32_t RetailPlayerCameraHost::lrand48() { notOwned("lrand48"); }
float RetailPlayerCameraHost::cameraShakeTimer() { notOwned("Explosion::s_cameraShakeTimer"); }
void RetailPlayerCameraHost::setCameraShakeTimer(float) { notOwned("Explosion::s_cameraShakeTimer"); }
