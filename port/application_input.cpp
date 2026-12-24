#include "application_input.h"

#include "StateMachine.h"
#include "menu_navigation.h"
#include "menu_runtime.h"
#include "retail_application.h"
#include "retail_game_object_manager.h"
#include "retail_player_object.h"
#include "retail_visibility.h"
#include "win32_touch.h"
#include "world_host_npc_combat_binding.h"
#include "world_session.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {
// StateBase::isKindOf (vt+0x30): GS3DStuff, GSBlockingTutorial and GSFailure.
constexpr int kindGameplay = 1, kindBlockingTutorial = 2, kindFailure = 7;
// GSBustedMenu, GSCarRentalMenu, GSCarRepairMenu, GSInGameMenu, GSSideMissionMenu (which nothing in the game opens, as in
// the original) and GSWeaponShopMenu: a menu is all there is to operate.
constexpr std::array<int, 6> kindMenus{3, 4, 5, 16, 20, 23};

RetailControlTarget withSlot(RetailControlTarget target, uint16_t slot)
{
    target.slot = slot;
    return target;
}

std::optional<RetailControlTarget> controlTarget(const RetailHudElement* element, uint16_t slot)
{
    if (const auto* button = dynamic_cast<const RetailHudVirtualButton*>(element))
        return withSlot(retailControlTarget(*button), slot);
    if (const auto* stick = dynamic_cast<const RetailAnalogStick*>(element)) return withSlot(retailControlTarget(*stick), slot);
    if (const auto* wheel = dynamic_cast<const RetailWheel*>(element)) return withSlot(retailControlTarget(*wheel), slot);
    if (const auto* slide = dynamic_cast<const RetailSlideControl*>(element)) return withSlot(retailControlTarget(*slide), slot);
    if (const auto* radio = dynamic_cast<const RetailHudRadio*>(element)) return withSlot(retailControlTarget(*radio), slot);
    return std::nullopt;
}
} // namespace

void feedMenuKeys(MenuRuntime& menu, const Win32TouchInput& touch, const std::vector<PlayKeyEvent>& keys)
{
    for (const auto& event : keys) {
        if (event.kind == PlayKeyEvent::focusLost) menu.keys().releaseAll();
        else menu.keys().key(uint32_t(event.key), event.kind == PlayKeyEvent::down);
    }
    const auto pad = touch.normalizedGamepad();
    menu.keys().gamepad({pad.left[0], pad.left[1], pad.right[0], pad.right[1], pad.leftTrigger, pad.rightTrigger, pad.buttons});
}

bool stepMenuKeys(MenuRuntime& menu, Win32TouchInput& touch, double elapsedMs, bool active, bool scrollOnly)
{
    constexpr long fingerBase = 0x2000; // outside RetailControlInput's ids
    MenuKeyNavigation::Frame frame;
    frame.elapsedMs = elapsedMs;
    frame.active = active;
    frame.scrollOnly = scrollOnly;
    frame.pointer = touch.takePointer();
    frame.wait = touch.keyTouchDown();
    bool landed = false;
    for (const auto& finger : menu.keys().step(frame)) {
        const Point2D<short> at(finger.x, finger.y);
        switch (finger.kind) {
        case MenuKeyNavigation::Finger::down: landed |= touch.fingerBegan(fingerBase + finger.id, at); break;
        case MenuKeyNavigation::Finger::move: touch.fingerMoved(fingerBase + finger.id, at); break;
        case MenuKeyNavigation::Finger::up: touch.fingerEnded(fingerBase + finger.id); break;
        }
    }
    return landed;
}

ApplicationPlayInput::ApplicationPlayInput(const Owners& owners) : o(owners), cameraReceiver(owners.camera, owners.touch)
{
    o.touch.startPlayInput();
    o.menu.keys().releaseAll();
    o.hud.setDefaultReceiver(&cameraReceiver);
}

ApplicationPlayInput::~ApplicationPlayInput()
{
    o.touch.stopPlayInput();
    if (o.hud.getDefaultReceiver() == &cameraReceiver) o.hud.setDefaultReceiver(nullptr);
}

bool ApplicationPlayInput::gameplayOnTop() const
{
    StateBase* const top = retailStateMachineTop(o.states);
    return top && top->isKindOf(kindGameplay) && o.session.gameState() && o.session.player();
}

bool ApplicationPlayInput::takesInput() const
{
    auto& host = o.session.host();
    return gameplayOnTop() && o.hud.isVisible() && !o.hud.isLocked() && !host.controlManager().isLocked() && !host.inCinematic();
}

bool ApplicationPlayInput::takesBack() const
{
    if (!gameplayOnTop()) return false;
    if (o.session.scriptManagerHost().skipButton().isVisible()) return true;
    return takesInput() && o.session.host().controlManager().active() == RetailControlHandlerKind::sniper &&
           o.hud.componentVisible(hudButton120);
}

bool ApplicationPlayInput::closesCaption() const
{
    if (input.confirmFinger()) return true;
    if (!gameplayOnTop()) return false;
    const auto fingers = o.touch.getTouchIDList();
    if (fingers.count == 0) return false;
    const auto close = o.menu.centreOf("btnClose");
    if (!close) return false;
    for (unsigned i = 0; i < fingers.count; ++i)
        if (const auto* at = o.touch.getTouchPoint(fingers.ids[i]);
            at && std::hypot(float(at->x) - float(close->first), float(at->y) - float(close->second)) < 40)
            return true;
    return false;
}

// Where Enter, Space or gamepad A goes while the game waits for a touch: the close button of the caption on the screen,
// or any point for a dialog or title that waits for ScriptManager's screen press.
std::optional<std::array<int16_t, 2>> ApplicationPlayInput::confirmPoint() const
{
    StateBase* const top = retailStateMachineTop(o.states);
    if (!top || !(top->isKindOf(kindGameplay) || top->isKindOf(kindBlockingTutorial) || top->isKindOf(kindFailure)))
        return std::nullopt;
    const auto size = o.screen();
    // OG-705: Menus::Tutorial's cross, or the button of Menus::BlockingTutorial.
    auto close = o.menu.centreOf("btnClose");
    if (!close && top->isKindOf(kindBlockingTutorial)) close = o.menu.centreOf("btnOk");
    if (close) {
        // A caption that still slides in has its button outside the screen, where no finger reaches it.
        if (close->first < 0 || close->second < 0 || close->first >= size[0] || close->second >= size[1]) return std::nullopt;
        return std::array<int16_t, 2>{int16_t(close->first), int16_t(close->second)};
    }
    if (takesInput()) return std::nullopt;
    return std::array<int16_t, 2>{int16_t(size[0] / 2), int16_t(size[1] / 2)};
}

RetailControlInput::Frame ApplicationPlayInput::frame(double elapsedMs) const
{
    RetailControlInput::Frame frame;
    auto& host = o.session.host();
    frame.handler = host.controlManager().active();
    frame.play = takesInput();
    frame.backButtons = gameplayOnTop();
    if (const auto* weapons = o.session.weaponManager())
        if (const auto* weapon = o.session.weaponManager()->getCurrentWeapon(); weapons && weapon)
            frame.sightWeapon = weapon->weaponType() == 8 || weapon->weaponType() == 9;
    frame.tiltSteering = host.controlManager().driving().accelerometer;
    frame.elapsedMs = elapsedMs;
    const auto size = o.screen();
    frame.screen = {int16_t(size[0]), int16_t(size[1])};
    for (const auto slot : retailHudResetElements)
        if (const auto target = controlTarget(o.hud.component(slot), slot)) frame.targets.push_back(*target);
    // The skip button is ScriptManager +0x48, outside CHudManager's components.
    frame.targets.push_back(retailControlTarget(o.session.scriptManagerHost().skipButton()));
    if (input.confirming()) {
        // OG-705: not while the Back or Menu key's touch is on its way to the pause: a caption that closes then would let
        // the pause close under its menu (CONTROLS.md "The pause over a caption").
        if (!keyTouch && !o.touch.keyTouchDown()) frame.confirm = confirmPoint();
        frame.captionMoves = !frame.confirm && gameplayOnTop() && o.menu.centreOf("btnClose").has_value();
    }
    frame.captionScrolls = o.menu.menuHost().depth() > 0 && !o.menu.keys().buttons(true).empty();
    frame.fingerDown = [this](int32_t id) { return o.touch.fingerDown(id); };
    return frame;
}

void ApplicationPlayInput::menuKeys(double elapsedMs)
{
    StateBase* const top = retailStateMachineTop(o.states);
    const bool active = top && std::any_of(kindMenus.begin(), kindMenus.end(), [&](int kind) { return top->isKindOf(kind); });
    const bool caption = top && !active && (top->isKindOf(kindGameplay) || top->isKindOf(kindBlockingTutorial));
    (void)stepMenuKeys(o.menu, o.touch, elapsedMs, active, caption);
}

void ApplicationPlayInput::beforeHud(double elapsedMs)
{
    const auto keys = o.touch.takePlayKeys();
    feedMenuKeys(o.menu, o.touch, keys);
    for (const auto& event : keys) {
        if (event.kind == PlayKeyEvent::focusLost) input.releaseAll();
        else input.key(uint32_t(event.key), event.kind == PlayKeyEvent::down);
    }
    const auto pad = o.touch.normalizedGamepad();
    input.gamepad({pad.left[0], pad.left[1], pad.right[0], pad.right[1], pad.leftTrigger, pad.rightTrigger, pad.buttons});
    o.touch.stepPlayMouse();
    menuKeys(elapsedMs);

    auto& host = o.session.host();
    const auto step = input.frame(frame(elapsedMs));
    keyTouch = o.touch.keyTouchDown();
    if (step.clearMovement && o.session.player()) host.controlManager().onFoot().releaseKeyboardKeys();
    for (const auto& event : step.keyboard) host.events().raise(event);
    for (const auto& event : step.buttons) host.events().raise(event);
    if (step.tilt) {
        // The reading CDrivingControlHandler::onEvent 0x32da91 turns into this steering: (|x| - 0.05) / 0.95 * 3, up to 1,
        // with the sign changed in the second landscape orientation.
        const float amount = *step.tilt == 0 ? 0.f : 0.05f + std::fabs(*step.tilt) * (0.95f / 3.f);
        const bool right = (*step.tilt > 0) != (host.controlManager().host.orientation() == 1);
        const float x = right ? amount : -amount;
        host.events().raise(RetailAccelerometerEvent(x, 0.f, std::sqrt(1.f - x * x)));
    }
    for (const auto& op : step.touches) {
        const Point2D<short> point(op.x, op.y);
        switch (op.kind) {
        // With all eight slots taken the finger does not land; the next frame sees it missing (fingerDown).
        case RetailControlTouchOp::began: (void)o.touch.fingerBegan(op.externalId, point); break;
        case RetailControlTouchOp::moved: o.touch.fingerMoved(op.externalId, point); break;
        case RetailControlTouchOp::ended: o.touch.fingerEnded(op.externalId); break;
        }
    }
    cameraReceiver.inputs = {o.session.camera().menuConsumedCursors(), host.inCinematic(), host.controlManager().host.realTime()};
    cameraReceiver.lastRelease.reset();
}

void ApplicationPlayInput::afterHud()
{
    const auto action = std::exchange(cameraReceiver.lastRelease, std::nullopt);
    if (!action || !o.session.gameState() || !o.session.player()) return;
    if (*action == RetailCameraReleaseAction::tap) tap(cameraReceiver.releasePoint);
    else if (*action == RetailCameraReleaseAction::doubleTap) doubleTap();
}

RetailCameraObject ApplicationPlayInput::tappedTarget(const RetailCameraTouchPoint& point)
{
    auto* const objects = o.session.loader().manager();
    // The frame that ends the load is not drawn, so a tap in it has no camera frustum to look through: it hits nothing.
    const auto& frustum = o.session.boundary().cameraViewFrustum();
    if (!objects || !frustum) return retailCameraNull;
    const auto size = o.screen();
    const auto ray = retailVisibilityRayFromScreen(*frustum, point.x, point.y, size[0], size[1]);
    std::vector<RetailCameraClickCandidate> candidates; // getClickedTarget 0x332cf5 walks GetFirst(0)
    std::vector<RetailLevelObject*> hits;
    for (auto* entry = objects->lists().first(0); entry; entry = entry->next()) {
        auto* const object = dynamic_cast<RetailLevelObject*>(entry);
        if (!object) continue;
        RetailCameraClickCandidate candidate;
        candidate.type = object->levelCategory();
        candidate.enabled = object->enabled();
        candidate.sceneNodeVisible = object->sceneNode() && object->sceneNode()->root().locallyVisible();
        candidate.clickable = (object->flags() & 4u) != 0;
        candidate.dead = object->isDead();
        // The tests have no side effect, so the mesh is read only for an object that passes the cheap ones.
        if (!candidate.enabled || !candidate.sceneNodeVisible || !candidate.clickable || candidate.dead) continue;
        auto* const mesh = retailWorldSkinMesh(*object);
        candidate.hasMesh = mesh != nullptr;
        if (!mesh) continue;
        candidate.visibleOnScreen =
            retailLevelObjectIsVisibleOnScreen(mesh, [&]() -> const RetailVisibilityFrustum& { return *frustum; });
        candidate.position = object->getPosition();
        candidate.box = mesh->boundingBox();
        candidate.transformedBox = mesh->transformedBoundingBox();
        candidate.object = static_cast<RetailCameraObject>(hits.size() + 1);
        hits.push_back(object);
        candidates.push_back(candidate);
    }
    const auto flags240 = o.session.player()->flags240();
    auto hit = retailCameraClickedTarget(candidates, ray, true, flags240);
    if (hit == retailCameraNull) hit = retailCameraClickedTarget(candidates, ray, false, flags240);
    return hit == retailCameraNull ? retailCameraNull : o.session.camera().identity(*hits.at(size_t(hit) - 1));
}

void ApplicationPlayInput::tap(const RetailCameraTouchPoint& point)
{
    const auto hit = tappedTarget(point);
    const auto object = hit == retailCameraNull ? nullptr : o.session.camera().object(hit);
    if (o.camera.mode == 2) { // 0x3331ea
        o.session.lock().setTarget(object);
        return;
    }
    if (o.camera.target != retailPlayerCameraObject) return; // 0x33317a
    const auto current = o.session.host().playerCameraHost().playerTarget(retailPlayerCameraObject);
    if (hit == current || hit == retailCameraNull) {
        if (current != retailCameraNull) o.session.player()->setPlayerTarget(nullptr, true); // 0x333188, 0x3331f8
        return;
    }
    o.session.player()->setPlayerTarget(object, true); // 0x333194
}

void ApplicationPlayInput::doubleTap()
{
    if (o.camera.mode != 2) {
        o.session.player()->setPlayerTarget(nullptr, true);
        return;
    }
    o.session.lock().setTarget(nullptr);
    const auto seat = o.session.player()->getVehicle();
    if (!seat) return; // 0x3331b2
    auto& host = o.session.host().playerCameraHost();
    const auto vehicle = o.session.camera().identity(o.session.npcVehicles().vehicle(*seat));
    if (host.velocityDirection(vehicle) == 0) o.camera.enterMode(host, 2, vehicle, 0.3f, 0); // 0x3331e2
}
