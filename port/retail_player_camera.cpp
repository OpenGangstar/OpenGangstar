#include "retail_player_camera.h"

#include "retail_actor_physics.h"
#include "retail_actor_scene.h"
#include "retail_character.h"
#include "retail_height.h"
#include "retail_level_object.h"
#include "retail_player_object.h"

#include <stdexcept>
#include <string>

namespace {
[[noreturn]] void notOwned(const char *callee) {
    throw std::logic_error(std::string("RetailPlayerCameraHost: ") + callee +
                           " has no owner in the Player camera host: no world is bound (CAMERA.md \"OG-173\", \"OG-202\")");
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

RetailPlayerCameraWorld &RetailPlayerCameraHost::world(const char *callee) const {
    if (!worldPart)
        notOwned(callee);
    return *worldPart;
}

std::shared_ptr<RetailLevelObject> RetailPlayerCameraHost::other(RetailCameraObject object, const char *callee) const {
    if (object == retailCameraNull)
        throw std::logic_error(std::string("RetailPlayerCameraHost: ") + callee +
                               " on a NULL LevelObject (original NULL dereference)");
    return world(callee).object(object);
}

RetailCameraObject RetailPlayerCameraHost::identity(RetailTargetEntity &object) const {
    if (playerTest && &object == static_cast<RetailTargetEntity *>(playerTest.get()))
        return retailPlayerCameraObject;
    // OG-202: any other camera LevelObject (VehicleCamera's Vehicle, a LockCamera target) is the
    // bound world's.
    auto *levelObject = dynamic_cast<RetailLevelObject *>(&object);
    if (!levelObject)
        throw std::logic_error("RetailPlayerCameraHost: a camera target that is not a LevelObject");
    if (!worldPart)
        throw std::logic_error("RetailPlayerCameraHost: a camera LevelObject other than GS3DStuff::playerTest "
                               "without a bound world (CAMERA.md \"OG-202\")");
    return worldPart->identity(*levelObject);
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
// where the original dereferences +0x10); any other LevelObject is the bound world's (OG-202).
RetailCameraVector RetailPlayerCameraHost::position(RetailCameraObject o) {
    return o == retailPlayerCameraObject ? player(o).getPosition() : other(o, "LevelObject::GetPosition")->getPosition();
}
RetailCameraVector RetailPlayerCameraHost::front(RetailCameraObject o) {
    return o == retailPlayerCameraObject ? player(o).getFront() : other(o, "LevelObject::GetFront")->getFront();
}
RetailCameraVector RetailPlayerCameraHost::right(RetailCameraObject o) {
    return o == retailPlayerCameraObject ? player(o).getRight() : other(o, "LevelObject::GetRight")->getRight();
}
bool RetailPlayerCameraHost::hasSceneNode(RetailCameraObject o) {
    if (o == retailPlayerCameraObject)
        return player(o).sceneNode() != nullptr;
    return other(o, "LevelObject +0x10")->sceneNode() != nullptr;
}
RetailCameraVector RetailPlayerCameraHost::sceneNodeZAxis(RetailCameraObject o) {
    // sceneNode(+0x10)->getAbsoluteTransformation() (vt+0x38) words [8], [9], [10]: the cached
    // absolute matrix LevelObject::GetFront / GetRight read too. FPSCamera::update 0x3344f5 is its
    // only caller, on the FPSCamera owner (the Player: FPSCamera::enter casts it to PlayerTest).
    std::shared_ptr<RetailLevelObject> held;
    RetailLevelObject *object = nullptr;
    if (o == retailPlayerCameraObject) {
        object = &player(o);
    } else {
        held = other(o, "LevelObject +0x10 getAbsoluteTransformation");
        object = held.get();
    }
    auto *scene = object->sceneNode();
    if (!scene)
        throw std::runtime_error("RetailPlayerCameraHost: the camera owner has no scene node (original NULL dereference)");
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
    // FollowCamera::init0x333789 0x3337c4..0x3337ea: SetPhysicInfo(*owner->getPhysicAttributes()->info, 0)
    // on the FollowCamera's own attributes, then GetHeight(position, 0, false). The owner is the Player
    // or (OG-202) another Character of the bound world: its PhysicAttributes is the Character's.
    std::shared_ptr<RetailLevelObject> held;
    RetailCharacter *owner = nullptr;
    if (o == retailPlayerCameraObject) {
        owner = &player(o);
    } else {
        held = other(o, "LevelObject::getPhysicAttributes (FollowCamera::init)");
        owner = dynamic_cast<RetailCharacter *>(held.get());
        if (!owner)
            throw std::logic_error("RetailPlayerCameraHost: FollowCamera::init0x333789 owner->getPhysicAttributes() "
                                   "of a LevelObject that is not a Character: its PhysicInfo[0] has no native height "
                                   "view (a Vehicle's is the K45 RetailVehiclePhysicAttributes; CAMERA.md \"OG-202\")");
    }
    if (!camera.follow.physics)
        throw std::logic_error("RetailPlayerCameraHost: FollowCamera +0x24 PhysicAttributes is not bound");
    auto *attributes = owner->characterPhysics();
    if (!attributes)
        throw std::runtime_error(
            "RetailPlayerCameraHost: owner->getPhysicAttributes() is NULL (original NULL dereference)");
    return camera.follow.physics->ownerHeight(attributes->actor().heightController().state(0), at);
}
RetailCameraObject RetailPlayerCameraHost::playerTarget(RetailCameraObject o) {
    const auto target = player(o).target().entity();
    return target ? identity(*target) : retailCameraNull;
}

// ---- the bound world's (OG-202): the K24 rows and the K12 listener row. Without a bound world the
// owners do not exist and the rows throw naming the original callee.
std::int32_t RetailPlayerCameraHost::velocityDirection(RetailCameraObject o) {
    return world("Vehicle::getVelDirec0x311cdd").velocityDirection(o);
}
float RetailPlayerCameraHost::speed(RetailCameraObject o) { return world("Vehicle::GetSpeed (vt+0x58)").speed(o); }
RetailCameraVector RetailPlayerCameraHost::basisX(RetailCameraObject o) { return world("Vehicle +0x50").basisX(o); }
RetailCameraVector RetailPlayerCameraHost::basisY(RetailCameraObject o) { return world("Vehicle +0x44").basisY(o); }
RetailCameraVehicleSettings RetailPlayerCameraHost::vehicleSettings(RetailCameraObject o) {
    return world("Vehicle +0x3a4..+0x3b4").vehicleSettings(o);
}
void RetailPlayerCameraHost::vehicleCameraEnter(RetailCameraObject o) {
    world("Vehicle::onCameraEnter0x30a379").vehicleCameraEnter(o);
}
// FPSCamera::enter / exit cast their owner (+0x1c) to PlayerTest (`subs r0, #4`).
void RetailPlayerCameraHost::fpsEnter(RetailCameraObject o) {
    auto &part = world("FPSCamera::enter0x333f71 callees");
    part.fpsEnter(player(o));
}
void RetailPlayerCameraHost::fpsExit(RetailCameraObject o) {
    auto &part = world("FPSCamera::exit0x3340c1 callees");
    part.fpsExit(player(o));
}
bool RetailPlayerCameraHost::menuConsumedCursors() { return world("MenuManager::consumedCursors").menuConsumedCursors(); }
std::vector<RetailCameraTouchPoint> RetailPlayerCameraHost::touchPoints() {
    return world("TouchScreenBase touch list").touchPoints();
}
void RetailPlayerCameraHost::rotatePlayer(float angle) { world("FPSCamera::scroll SetRotation").rotatePlayer(angle); }
void RetailPlayerCameraHost::setListener(const RetailCameraVector &position, const RetailCameraVector &lookAt,
                                         const RetailCameraVector &up) {
    world("SoundManager::setListenerPos").setListener(position, lookAt, up);
}
std::int32_t RetailPlayerCameraHost::lrand48() { return world("lrand48").lrand48(); }
float RetailPlayerCameraHost::cameraShakeTimer() { return world("Explosion::s_cameraShakeTimer").cameraShakeTimer(); }
void RetailPlayerCameraHost::setCameraShakeTimer(float value) {
    world("Explosion::s_cameraShakeTimer").setCameraShakeTimer(value);
}
