#include "world_host_camera.h"

#include "retail_actor_scene.h"
#include "retail_controls.h"
#include "retail_level_object.h"
#include "retail_menu.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_vehicle.h"
#include "retail_weapon_effects.h"
#include "win32_touch.h"
#include "world_host_sound.h"

#include <stdexcept>
#include <string>

// OG-202 (K24): see world_host_camera.h. Every body is the original statement sequence of the callee
// over the native owner of its words; nothing here caches or substitutes camera state.

// ---- identities
RetailCameraObject RetailWorldCamera::identity(RetailLevelObject &object) {
    // RetailObjectViews rejects an object no shared owner holds and retires the identity of a dead
    // object whose address another object takes; make() runs only for an object without a live one.
    return ids.get(
        object,
        [&] {
            objects.push_back(object.weak_from_this());
            return std::make_unique<RetailCameraObject>(static_cast<RetailCameraObject>(objects.size()));
        },
        "RetailWorldCamera: camera LevelObject");
}

std::shared_ptr<RetailLevelObject> RetailWorldCamera::object(RetailCameraObject id) {
    if (id <= retailPlayerCameraObject || static_cast<std::size_t>(id) > objects.size())
        throw std::logic_error("RetailWorldCamera: camera object " + std::to_string(id) + " has no identity in this world");
    auto held = objects[static_cast<std::size_t>(id) - 1].lock();
    if (!held)
        throw std::logic_error("RetailWorldCamera: camera object " + std::to_string(id) +
                               " was destroyed (the original reads a dangling LevelObject pointer)");
    return held;
}

RetailVehicle &RetailWorldCamera::vehicle(RetailCameraObject id, std::shared_ptr<RetailLevelObject> &held,
                                          const char *callee) {
    held = object(id);
    auto *v = dynamic_cast<RetailVehicle *>(held.get());
    if (!v)
        throw std::logic_error(std::string("RetailWorldCamera: ") + callee +
                               " on a camera object that is not a Vehicle (VehicleCamera +0x1c is a Vehicle)");
    return *v;
}

// ---- Vehicle
std::int32_t RetailWorldCamera::velocityDirection(RetailCameraObject id) {
    std::shared_ptr<RetailLevelObject> held;
    return vehicle(id, held, "Vehicle::getVelDirec 0x311cdd").getVelDirec();
}

float RetailWorldCamera::speed(RetailCameraObject id) {
    // vt+0x58 GetSpeed of the LevelObject: LevelObject::GetSpeed 0x2f1431 or Vehicle::GetSpeed 0x307ba5.
    auto held = object(id);
    return o.objectSpeed(*held);
}

RetailCameraVector RetailWorldCamera::basisX(RetailCameraObject id) {
    std::shared_ptr<RetailLevelObject> held;
    return vehicle(id, held, "Vehicle +0x50").motionState().basisX; // step's yaw basis (+80)
}

RetailCameraVector RetailWorldCamera::basisY(RetailCameraObject id) {
    std::shared_ptr<RetailLevelObject> held;
    return vehicle(id, held, "Vehicle +0x44").motionState().basisY; // step's yaw basis (+68)
}

RetailCameraVehicleSettings RetailWorldCamera::vehicleSettings(RetailCameraObject id) {
    std::shared_ptr<RetailLevelObject> held;
    const auto &camera = vehicle(id, held, "Vehicle +0x3a4..+0x3b4").tuning().camera; // +932..+948
    RetailCameraVehicleSettings settings;
    settings.minDistance = camera[0];    // +0x3a4 (record +164)
    settings.sideDistance = camera[1];   // +0x3a8 (record +152)
    settings.positionHeight = camera[2]; // +0x3ac (record +100)
    settings.lookHeight = camera[3];     // +0x3b0 (record +144)
    settings.lookAhead = camera[4];      // +0x3b4 (record +140)
    return settings;
}

void RetailWorldCamera::vehicleCameraEnter(RetailCameraObject id) {
    // Vehicle::onCameraEnter 0x30a379. The radio words enabled / started are flags344 (+344) bits 23
    // (0x800000) and 24 (0x1000000) of this Vehicle: the body tests both and sets bit 24 after the
    // first playRadio (0x30a3d2..0x30a3d6); RetailVehicleRadio runs the statements over them.
    std::shared_ptr<RetailLevelObject> held;
    RetailVehicle &v = vehicle(id, held, "Vehicle::onCameraEnter 0x30a379");
    auto host = o.radioHost(v);
    if (!host)
        throw std::logic_error("RetailWorldCamera: no RetailVehicleRadioHost for Vehicle::onCameraEnter");
    std::uint32_t &flags = v.aiFlags();
    auto &radio = v.radio();
    radio.enabled = (flags & 0x800000u) != 0;
    radio.started = (flags & 0x1000000u) != 0;
    radio.onCameraEnter(o.sound.audio(), *host);
    if (radio.started)
        flags |= 0x1000000u;
}

// ---- FPSCamera
void RetailWorldCamera::fpsEnter(RetailPlayerObject &player) {
    // FPSCamera::enter 0x333f7e..0x333fbe (after the +0x3c test; RetailFpsCamera stores +0x3c / +0x20).
    o.hudSniping();                            // Application +0x4c CHudManager::sniping 0x323abd
    player.setPlayerTarget(nullptr, false);    // PlayerTest::_SetTarget(NULL, false) 0x301261
    player.hideMesh();                         // PlayerTest::hideMesh 0x300d85
    auto *scene = player.sceneNode();          // PlayerTest +0x14 (LevelObject +0x10), no NULL test
    if (!scene)
        throw std::runtime_error("FPSCamera::enter: the Player has no scene node (original NULL dereference)");
    scene->root().setVisible(false);           // vt+0x50 setVisible(false)
    o.controls().unlock();                     // Application +0x48 CControlManager::unlock 0x32d445
}

void RetailWorldCamera::fpsExit(RetailPlayerObject &player) {
    // FPSCamera::exit 0x3340c4..0x3340f2 (RetailFpsCamera clears +0x3c and runs setFOV(50)).
    o.controls().exitSniping(false);           // Application +0x48 CControlManager::exitSniping(false) 0x32d45d
    player.showMesh();                         // PlayerTest::showMesh 0x301595
    auto *scene = player.sceneNode();
    if (!scene)
        throw std::runtime_error("FPSCamera::exit: the Player has no scene node (original NULL dereference)");
    scene->root().setVisible(true);            // vt+0x50 setVisible(true)
}

bool RetailWorldCamera::menuConsumedCursors() {
    // MenuManager::consumedCursors 0x2e3f19: ldr r0, [r0, #0x19c]; the caller tests the word against 0.
    return o.menu.consumedCursorCount != 0;
}

std::vector<RetailCameraTouchPoint> RetailWorldCamera::touchPoints() {
    // FPSCamera::updateTouchInputs 0x3343b8..0x33440c: Application +0x2c; getTouchIDList (vt+0x54); for
    // each id in list order getFirstTouchPoint (vt+0x44, result unused) then getTouchPoint (vt+0x40),
    // whose Point2D<short>* is pushed onto the local list. The camera reads +4 / +6 of every pointer
    // it uses (scroll, zoom, the count-1 store): a NULL point throws here.
    TouchScreenBase &screen = o.touchScreen;
    const TouchIDList list = screen.getTouchIDList();
    std::vector<RetailCameraTouchPoint> points;
    for (unsigned i = 0; i < list.count; ++i) {
        const long id = list.ids[i];
        (void)screen.getFirstTouchPoint(id);
        const Point2D<short> *point = screen.getTouchPoint(id);
        if (!point)
            throw std::runtime_error("FPSCamera::updateTouchInputs: TouchScreenBase::getTouchPoint returned NULL for a "
                                     "listed touch id (original NULL dereference)");
        points.push_back(RetailCameraTouchPoint{point->x, point->y});
    }
    return points;
}

void retailWorldRotatePlayer(RetailPlayerObject &player, float angle, const char *caller) {
    auto *scene = player.sceneNode();
    if (!scene)
        throw std::runtime_error(std::string(caller) +
                                 ": LevelObject::GetRotation without a scene node (original NULL dereference)");
    player.setRotation(retailCameraFpsRotatePlayer(scene->root().rotation(), angle));
}

void RetailWorldCamera::rotatePlayer(float angle) {
    // FPSCamera::scroll 0x333e84..0x333ef2: GetPlayer() (+4 LevelObject) vt+0x48 SetRotation of
    // GetRotation * quaternion().set(0, 0, angle) (retailWorldRotatePlayer).
    RetailPlayerObject *player = o.player();
    if (!player)
        throw std::logic_error("FPSCamera::scroll: PlayerTest::GetPlayer() is NULL (original NULL dereference)");
    retailWorldRotatePlayer(*player, angle, "FPSCamera::scroll");
}

// ---- CameraManager::update
void RetailWorldCamera::setListener(const RetailCameraVector &position, const RetailCameraVector &lookAt,
                                    const RetailCameraVector &up) {
    o.sound.setListener(position, lookAt, up); // 0x3327d4 -> SoundManager::setListenerPos 0x352841 (`bx lr`)
}

std::int32_t RetailWorldCamera::lrand48() { return o.random.lrand48(); }

float RetailWorldCamera::cameraShakeTimer() { return o.explosion.cameraShakeTimer; }

void RetailWorldCamera::setCameraShakeTimer(float value) { o.explosion.cameraShakeTimer = value; }
