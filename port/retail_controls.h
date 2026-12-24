#pragma once

// OG-125: the original input layer as a renderer-independent component. It ports
// CControlManager (CControlManager.cpp), the three IControlHandlers
// (COnFootControlHandler, CDrivingControlHandler, SniperControlHandler) and the
// touch controls that raise their events (AnalogStick, Wheel, VirtualButton,
// ToggleButton, SlideControl). Every function is a literal port of the matched
// original at the address in its comment. Events go through the canonical
// RetailEventManager (retail_events.h) with the original event ids and payloads;
// touches are read from the Win32-patched original TouchScreenBase that the native
// build compiles. Calls into objects outside this layer (PlayerTest, Vehicle,
// CHudManager, CameraManager, ScriptManager, SoundManager, MenuManager) are
// RetailControlHost calls at their original call points. RetailControlInput is the
// Win32 platform adaptation: keyboard, mouse, pen/touch pointers and the gamepad
// become original touches and original keyboard events. CONTROLS.md has the
// evidence and the integration contract.

#include "retail_camera.h"
#include "retail_events.h"
#include "retail_hud.h"

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

class TouchScreenBase;  // WIN32_GAME_SOURCE/input/TouchScreenBase.h (original, Win32-patched)

class RetailControlError : public std::logic_error {
public:
    using std::logic_error::logic_error;
};

// ---------------------------------------------------------------- events (original ids and payloads)
namespace RetailControlEventId {
inline constexpr int32_t keyboard = 0;           // EvKeyboard (Application::OnEvent)
inline constexpr int32_t accelerometer = 6;      // CDrivingControlHandler case 6 payload
inline constexpr int32_t stickMove = 7;          // EvStickMove
inline constexpr int32_t stickReleased = 8;      // EvStickReleased
inline constexpr int32_t leftRightMove = 9;      // EvLeftRightStickMove
inline constexpr int32_t leftRightReleased = 10; // EvLeftRightStickReleased
inline constexpr int32_t upDownMove = 11;        // EvUpDownStickMove
inline constexpr int32_t upDownReleased = 12;    // EvUpDownStickReleased
inline constexpr int32_t virtualButton = 13;     // EvVirtualButton
inline constexpr int32_t wheelTurn = 14;         // EvWheelTurn
inline constexpr int32_t wheelReleased = 15;     // EvWheelReleased
}

// EvKeyboard(character, key, pressed, shift, control): +8 wchar_t, +12 irr::EKEY_CODE, +16..+18.
struct RetailKeyboardEvent final : RetailEvent {
    RetailKeyboardEvent(uint32_t character, int32_t key, bool pressed, bool shift = false, bool control = false)
        : RetailEvent(RetailControlEventId::keyboard), character(character), key(key), pressed(pressed), shift(shift),
          control(control) {}
    uint32_t character;
    int32_t key;
    bool pressed, shift, control;
};
// The accelerometer payload (+8 x, +12 y, +16 z).
struct RetailAccelerometerEvent final : RetailEvent {
    RetailAccelerometerEvent(float x, float y, float z) : RetailEvent(RetailControlEventId::accelerometer), x(x), y(y), z(z) {}
    float x, y, z;
};
// EvStickMove (7) / EvStickReleased (8): +8 direction (radians), +12 magnitude.
struct RetailStickEvent final : RetailEvent {
    RetailStickEvent(int32_t id, float direction, float magnitude) : RetailEvent(id), direction(direction), magnitude(magnitude) {}
    float direction, magnitude;
};
// EvLeftRightStick* (9/10), EvUpDownStick* (11/12), EvWheelTurn (14) / EvWheelReleased (15):
// +8 bool positive, +12 float amount.
struct RetailAxisEvent final : RetailEvent {
    RetailAxisEvent(int32_t id, bool positive, float amount) : RetailEvent(id), positive(positive), amount(amount) {}
    bool positive;
    float amount;
};
// EvVirtualButton (13): +8 action, +12 EvVButton::ButtonType.
struct RetailVirtualButtonEvent final : RetailEvent {
    enum Action : int32_t { pressed = 0, held = 1, released = 2, canceled = 3 };
    RetailVirtualButtonEvent(int32_t action, int32_t buttonType)
        : RetailEvent(RetailControlEventId::virtualButton), action(action), buttonType(buttonType) {}
    int32_t action, buttonType;
};

// EvVButton::ButtonType values the handlers read (CHudManager::CHudManager, MiniMap, ScriptManager).
namespace RetailButtonType {
inline constexpr int32_t attack = 0, lock = 1, car = 2, shop = 3, accelerate = 4, brake = 5, weapon = 6,
                         pause = 7, radioToggle = 8, nextStation = 9, exitSight = 10, radio = 11, skip = 18;
}

// ---------------------------------------------------------------- touch controls
// AnalogStick (AnalogStick.cpp). Mode0: left/right only (driving), Mode1: up/down only,
// Mode2: both axes (walking). CHudManager::walking/driving switch it.
class RetailAnalogStick final : public RetailHudElement {
public:
    enum Mode : int32_t { horizontalMode = 0, verticalMode = 1, bothAxes = 2 };
    // AnalogStick::AnalogStick(ASprite*, int base, int handle) 0x326581.
    RetailAnalogStick(const RetailSprite& sprite, int32_t baseFrame, int32_t handleFrame, TouchScreenBase& screen,
                      RetailEventManager& events);
    void switchMode(Mode value) { mode = value; }  // 0x326341
    void reset() override;                         // 0x326431
    void update(double elapsed);                   // 0x326449
    void processTouch(int32_t id) override;        // 0x3268e1
    void processTouchRelease() override;           // 0x326d3d
    // AnalogStick::draw2d 0x326495: only while visible (flag 1). s_global_color is 0xbf33ffff while blinking
    // (flag 16) with blink timer bit 8, else 0x80ffffff while not used (flag 2; the hand flag is not read), else
    // unset; under it PaintFrame(frame, 0, 0, 0) then PaintFrame(stickFrame +0x68, (int)handleX, (int)handleY, 0)
    // (__aeabi_f2iz of +0x4c / +0x50); then s_global_color = NULL.
    void draw2d(RetailHudDrawList& out) const;

    int32_t stickRadius = 0;          // +60
    float angle = 0;                  // +64 EvStickMove direction
    bool positiveX = false;           // +68
    bool positiveY = false;           // +69
    float amount = 0;                 // +72 magnitude 0..1
    float handleX = 0, handleY = 0;   // +76 / +80: the drawn handle offset (dx, -dy)
    float drawOriginX = 0, drawOriginY = 0, drawPositionX = 0, drawPositionY = 0;  // +84..+96
    Mode mode = bothAxes;             // +100
    int32_t stickFrame;               // +104

private:
    TouchScreenBase& screen;
    RetailEventManager& events;
};

// Wheel (vehicles/Wheel.cpp): EvWheelTurn with the horizontal distance over 70 pixels.
class RetailWheel final : public RetailHudElement {
public:
    RetailWheel(const RetailSprite& sprite, int32_t frame, TouchScreenBase& screen, RetailEventManager& events); // 0x32cbe1
    void update(double elapsed);              // 0x32cba9
    void processTouch(int32_t id) override;   // 0x32cfcd
    void processTouchRelease() override;      // 0x32d131
    // Wheel::draw2d 0x32ccf5: only while visible (flag 1). Not used (flag 2): HudElement::draw2d 0x3288a1. Used:
    // Application +0x24 device vt+0x18 (getVideoDriver; the result is not read), then s_global_transform =
    // CMatrix4::setRotationRadians(0, 0, positiveDirection ? displacement : -displacement) 0x22f259 about the
    // centre of the frame's first module (its ldrsh width / height >> 1 plus the ldrsh part x / y), then
    // PaintFrame(frame, 0, 0, 0), then s_global_transform = identity.
    void draw2d(const RetailSprite& sprite, RetailHudDrawList& out) const;

    bool positiveDirection = false;   // +56
    float displacement = 0;           // +60
    float centerX = 0, centerY = 0;   // +64 / +68
    uint32_t maximumDisplacement = 70;  // +72

private:
    TouchScreenBase& screen;
    RetailEventManager& events;
};

// VirtualButton (ui/VirtualButton.cpp) and ToggleButton (ui/ToggleButton.cpp) are ported once, in retail_hud.h
// (RetailHudVirtualButton: ctor 0x32c4d1, update 0x32c475, processTouch 0x32c729, processTouchRelease 0x32c68d;
// RetailHudToggleButton: ctor 0x32c385, processTouch 0x32c249, processTouchRelease 0x32c369). OG-309: their
// touch paths reach the Application objects through a bound RetailHudInput; RetailControlHudInput is that input
// over the Win32-patched TouchScreenBase (Application +0x2c) and a RetailEventManager (Application +0x38).
class RetailControlHudInput final : public RetailHudInput {
public:
    RetailControlHudInput(TouchScreenBase& screen, RetailEventManager& events) : screen(screen), events(events) {}
    int32_t touchInitiatedIn(const std::array<float, 4>& region) override; // vt+0x38 getTouchIDInitiatedInRegion
    int32_t touchIn(const std::array<float, 4>& region) override;          // vt+0x3c getTouchIDInRegion
    int32_t swipeDirection(int32_t id) override;                           // vt+0x50 getSwipeDirection
    void clearTouchPoint(int32_t id) override;                             // TouchScreenBase::clearTouchPoint 0x34c3b9
    void raiseVirtualButton(int32_t action, int32_t buttonType) override;  // EventManager::raise 0x35494d (EvVirtualButton)
    // SoundManager::getInstance 0x2d40cd has no owner in this input: these throw RetailControlError naming the read.
    uint32_t soundFlags() override;
    int32_t radioStation() override;
    void lastRadioStation() override;
    void nextRadioStation() override;
    // StringManager::formatAmount 0x34b3c5 (Application +0x44) has no owner in this input: throws RetailControlError.
    std::string formatAmount(int32_t amount, bool html, bool currency) override;
    std::vector<int32_t> touchIds() override; // TouchScreenBase vt+0x54 getTouchIDList (RetailControlHudScreen)

private:
    TouchScreenBase& screen;
    RetailEventManager& events;
};

// A VirtualButton outside CHudManager that owns its input binding: the ScriptManager +0x48 skip button
// (ScriptManager setup 0x33ebac..0x33ebbe: operator new(0x3c), VirtualButton::VirtualButton 0x32c4d1 with the
// VirtualButton vtable, so update/processTouch/processTouchRelease are the 0x32c475 / 0x32c729 / 0x32c68d bodies).
class RetailVirtualButton final : public RetailHudVirtualButton {
public:
    RetailVirtualButton(const RetailSprite& sprite, int32_t frame, int32_t buttonType, bool hand, TouchScreenBase& screen,
                        RetailEventManager& events)
        : RetailHudVirtualButton(sprite, frame, buttonType, hand), binding(screen, events)
    {
        input = &binding;
    }
    RetailVirtualButton(const RetailVirtualButton&) = delete;
    RetailVirtualButton& operator=(const RetailVirtualButton&) = delete;

private:
    RetailControlHudInput binding;
};

// SlideControl (ui/SlideControl.cpp): Horizontal raises left/right events relative to the
// first touch point; Vertical raises up/down events relative to the knob centre.
class RetailSlideControl final : public RetailHudElement {
public:
    enum Mode : int32_t { horizontal = 0, vertical = 1 };
    RetailSlideControl(const RetailSprite& sprite, int32_t trackFrame, int32_t handleFrame, Mode mode,
                       TouchScreenBase& screen, RetailEventManager& events);  // 0x32b1f5
    void reset() override;                    // 0x32b1dd
    void update(double elapsed);              // 0x32b3e1
    void processTouch(int32_t id) override;   // 0x32b665
    void processTouchRelease() override;      // 0x32b5ad
    // SlideControl::draw2d 0x32b42d: AnalogStick::draw2d's body with the knob, PaintFrame(handleFrame +0x64,
    // (int)knobX +0x50, (int)knobY +0x54, 0).
    void draw2d(RetailHudDrawList& out) const;

    int32_t minimumX = 0, maximumX = 0, minimumY = 0, maximumY = 0;  // +56..+68
    Mode mode;                        // +72
    float amount = 0;                 // +76
    float knobX = 0, knobY = 0;       // +80 / +84 drawn knob offset
    float knobCenterX = 0, knobCenterY = 0;  // +88 / +92
    bool positiveY = false;           // +96 (upward)
    bool positiveX = false;           // +97 (rightward)
    bool firstRelative = false;       // +98 (set for Horizontal)
    int32_t handleFrame;              // +100

private:
    TouchScreenBase& screen;
    RetailEventManager& events;
};

// OG-328: CHudManager's control components as RetailHud::bindControls sees them: +0x24 the AnalogStick, +0x28 the
// Wheel, +0x50 / +0x54 the SlideControls. draw2d is the component's own (AnalogStick 0x326495, Wheel 0x32ccf5,
// SlideControl 0x32b42d) over the HUD sprite.
class RetailControlHudDrawables final : public RetailHudControls {
public:
    RetailControlHudDrawables(RetailAnalogStick& stick, RetailWheel& wheel, RetailSlideControl& slide80,
                              RetailSlideControl& slide84)
        : stick(stick), wheel(wheel), slide80(slide80), slide84(slide84) {}
    RetailHudElement* controlElement(uint16_t slot) const override;
    void draw2d(uint16_t slot, const RetailSprite& sprite, RetailHudDrawList& out) const override;

private:
    RetailAnalogStick& stick;
    RetailWheel& wheel;
    RetailSlideControl &slide80, &slide84;
};

// ---------------------------------------------------------------- host
using RetailControlObject = uintptr_t;  // host identity of a Vehicle; 0 is the original NULL
// CameraManager::enterMode's target argument as the control code passes it.
enum class RetailControlCameraTarget : int32_t { none = 0, player = 1, vehicle = 2 };
enum class RetailControlHandlerKind : int32_t { onFoot = 0, driving = 1, sniper = 2 };

class RetailControlHost {
public:
    virtual ~RetailControlHost() = default;
    // ScriptManager
    virtual bool inCinematic() = 0;                    // ScriptManager::isInCinematic 0x33d04d
    virtual bool raceStarting() = 0;                   // getRace() && Race::getState() == 1
    virtual bool tutorialsEnabled() = 0;               // ScriptManager +78
    // The locked-button skip (button 18 released), in order: SoundManager +140 = true,
    // playEx(214, 0, false, 1.0f, 0, true, 1.0f, 0), +140 = false, ScriptManager::skipCutscene,
    // ScriptManager::screenPressed = false.
    virtual void skipCutscene() = 0;
    virtual uint32_t realTime() = 0;                   // device->getTimer()->getRealTime()
    // PlayerTest / Character
    virtual bool playerExists() = 0;                   // PlayerTest::GetPlayer() != NULL (on-foot keys only)
    virtual uint32_t playerFlags240() = 0;             // +240
    virtual int32_t playerHealth() = 0;                // Character vt+0x50 getHealth
    virtual bool playerIsDown() = 0;                   // Character::isDown
    virtual bool playerTargetLocked() = 0;             // +0x162
    virtual bool playerCombatMode() = 0;               // +0x164
    virtual void setPlayerCombatMode(bool) = 0;
    virtual int32_t playerWeaponType() = 0;            // getWeapon() (vt+0x20)->getWeaponType 0x330355
    virtual int32_t currentWeaponType() = 0;           // WeaponManager::getCurrentWeapon()->getWeaponType
    virtual RetailControlObject playerVehicle() = 0;   // SavePrimaryInterface::getVehicle
    virtual void goFromCombatToIdle() = 0;             // Character::goFromCombatToIdle 0x2f27c9
    virtual void goToCombatIdle() = 0;                 // Character::goToCombatIdle
    virtual void startDriving() = 0;                   // PlayerTest::startDriving
    virtual void setMovementKey(int32_t index, bool value) = 0;  // movementKeys[index] (0 W, 1 A, 2 S, 3 D)
    virtual void stopMoving(bool fast) = 0;            // PlayerTest::stopMoving
    virtual void resumeAttacking() = 0;                // PlayerTest::resumeAttacking
    virtual void move(float direction, float magnitude) = 0;  // PlayerTest::move
    virtual void attack(bool first) = 0;               // PlayerTest::attack
    virtual void toggleLock() = 0;                     // PlayerTest::toggleLock
    virtual void initDriving(bool value) = 0;          // PlayerTest::initDriving 0x301911
    virtual void switchWeapon(bool value) = 0;         // PlayerTest::switchWeapon
    virtual bool hasClosestShop() = 0;                 // PlayerTest closestShop != NULL
    virtual void triggerClosestShop() = 0;             // closestShop->trigger(true)
    virtual void stopDriving(int32_t state, bool left) = 0;  // PlayerTest::stopDriving
    // The no-door exit, in order: stopDriving(MovingOut, true), GetRandomDestination(sidewalk,
    // vehicle position, 0, 0), SetPosition, rotationFromTo((0,0,1), node Z axis) * GetRotation,
    // physicAttributes->Init, GetHeight, SetPosition, _SetTarget(0, true), goToIdle.
    virtual void exitVehicleToSidewalk(RetailControlObject vehicle) = 0;
    virtual void rotatePlayer(float angleRadians) = 0; // SetRotation(GetRotation() * quaternion(0, 0, angle))
    // CHudManager
    virtual void hudWalking() = 0;                     // CHudManager::walking 0x323b01
    virtual void hudDriving() = 0;                     // CHudManager::driving
    virtual void hudSniping() = 0;                     // CHudManager::sniping
    virtual void minimapFollow(RetailControlCameraTarget) = 0;  // minimap->setFollowedObject when minimap != NULL
    virtual void setRadioToggle(bool toggled) = 0;     // radioToggle->toggled; radio +84 bit 0 = !toggled
    virtual bool radioToggleToggled() = 0;             // radioToggle +64
    // Vehicle
    virtual bool vehicleRadioOn(RetailControlObject) = 0;          // flags344 & 0x800000
    virtual void setVehicleRadioOn(RetailControlObject, bool) = 0;
    virtual void vehicleAccelerate(RetailControlObject, float) = 0;
    virtual void vehicleBrake(RetailControlObject, float) = 0;
    virtual void vehicleTurn(RetailControlObject, bool positive, float amount) = 0;
    virtual void vehicleShoot(RetailControlObject) = 0;
    virtual void setVehicleControl(RetailControlObject, int32_t index, float value) = 0;  // +984/+988/+992
    virtual bool vehicleExitBlocked(RetailControlObject) = 0;      // +510
    virtual bool vehicleCanExit(RetailControlObject, bool left) = 0;  // canGoToPoint(left/rightDoor abs position)
    // CameraManager
    virtual void cameraEnterMode(int32_t mode, RetailControlCameraTarget, float transition, int32_t flags) = 0;
    virtual void cameraUpdateUpVector(float angle) = 0;            // 0x332081
    virtual void fpsZoom(int32_t fov) = 0;                         // FPSCamera::zoom
    virtual void fpsIncVerticalAngle(float) = 0;                   // FPSCamera::incVerticalAngle
    virtual int32_t orientation() = 0;                             // GS3DStuff::s_orientation
    // SoundManager / StateMachine / MenuManager
    virtual void pauseAllSounds() = 0;
    virtual void pushInGameMenu() = 0;                 // StateMachine::pushState<GSInGameMenu>
    virtual void playRadio(int32_t station) = 0;
    virtual void stopRadio() = 0;
    virtual void nextRadioStation() = 0;
    virtual void setTutorialIds(int32_t text, int32_t title) = 0;
    virtual int32_t menuDepth() = 0;
    virtual void popAllMenus(bool) = 0;
    virtual void pushMenu(const char* name, bool) = 0;
    // The original's development keys (on-foot 'B','C','L','T',... driving '1'..'4','E','I',
    // F20..F23, sniper '1'..'4'): spawning, cash, camera tuning. Not ported; reported here.
    virtual void debugKey(RetailControlHandlerKind handler, int32_t key, bool pressed) = 0;
};

class RetailControlManager;

// OG-504: the CControlManager side of sniping, which CControlManager::enterSniping 0x32d299, exitSniping 0x32d45d,
// the SniperControlHandler (0x32f0d5..0x32f421) and CControlManager::update 0x32d72d's sniper exit (0x32d748..0x32d76a)
// use: the lock word (+0x14) and lock / unlock, combatTimestamp (+0x18) and enterCombat, the active handler (+0) and its
// switch between the sniper (+0xc) and on-foot (+4) handlers. Those statements have this one implementation; its owners
// are RetailControlManager (the world session's CControlManager) and the CityRender player (city_view.cpp
// CitySnipingControls, over CityPlayback's COnFootControlHandler / CControlManager words, CityPlayback::AttackControl).
class RetailSnipingControls {
public:
    virtual ~RetailSnipingControls() = default;
    virtual RetailControlHost& snipingHost() = 0;     // the callees outside CControlManager (`host`)
    virtual RetailEventManager& snipingEvents() = 0;  // Application +0x38 EventManager (the handlers' attach / detach)
    virtual void lock() = 0;                          // CControlManager::lock 0x32d1bd
    virtual void unlock() = 0;                        // CControlManager::unlock 0x32d445
    virtual bool isLocked() const = 0;                // CControlManager::isLocked 0x32d1e9 (+0x14)
    virtual void enterCombat() = 0;                   // CControlManager::enterCombat 0x32d4cd
    virtual void setCombatTimestamp(uint32_t now) = 0; // +0x18 = now
    virtual bool snipingActive() const = 0;           // +0 == +0xc (the sniper handler is the active one)
    // `activeHandler->deactivate(); activeHandler = sniper (+0xc) / on foot (+4); activeHandler->activate();`
    virtual void switchToSniper() = 0;
    virtual void switchToOnFoot() = 0;
    // CControlManager::enterSniping 0x32d299: CHudManager::sniping, Character::goToCombatIdle, enterMode(4, player,
    // 0.3, 0) when changeCamera, the switch to the sniper handler, then the sniper / camera tutorial (weapon 8 / 9).
    void enterSniping(bool changeCamera);
    // CControlManager::exitSniping 0x32d45d: only with the sniper handler active: lock, CHudManager::walking,
    // Character::goFromCombatToIdle, enterMode(0, player, 0.3, 0) when restoreCamera, the switch to the on-foot
    // handler, unlock.
    void exitSniping(bool restoreCamera);
    // CControlManager::update 0x32d72d after its cinematic return (0x32d742): with the sniper handler active, the
    // Player's death bits (+240 0x4000 / 0x2000), getHealth <= 0 or Character::isDown end the sniping
    // (exitSniping(!isInCinematic)).
    void updateSniping();
};

// OG-525: the CControlManager side CDrivingControlHandler reads (0x32d8bd..0x32e4b9): the handler's owner (+0xc), whose
// isLocked 0x32d1e9 onEvent 0x32da91 tests first (0x32dab2), the Application +0x38 EventManager its activate 0x32d98d /
// deactivate 0x32d9e5 attach to and detach from, and the callees outside CControlManager. Those statements have one
// implementation (RetailDrivingControlHandler); its owners are RetailControlManager (the world session's CControlManager)
// and the CityRender player (vulkan.cpp CityDrivingControls, over CityPlayback's CControlManager lock word).
class RetailDrivingControls {
public:
    virtual ~RetailDrivingControls() = default;
    virtual RetailControlHost& drivingHost() = 0;     // the callees outside CControlManager (`host`)
    virtual RetailEventManager& drivingEvents() = 0;  // Application +0x38 EventManager (activate / deactivate)
    virtual bool isLocked() const = 0;                // CControlManager::isLocked 0x32d1e9 (+0x14)
};

// IControlHandler: an IEventReceiver with activate/deactivate/releaseKeyboardKeys.
class RetailControlHandler : public RetailEventReceiver {
public:
    virtual void activate() = 0;
    virtual void deactivate() = 0;
    virtual void releaseKeyboardKeys() = 0;
};

class RetailOnFootControlHandler final : public RetailControlHandler {
public:
    explicit RetailOnFootControlHandler(RetailControlManager& manager);  // 0x32eef1
    ~RetailOnFootControlHandler() override { deactivate(); }              // 0x32f06d
    void init();                                                          // 0x32e521
    void onEvent(const RetailEvent& event, RetailEventManager&) override; // 0x32ed5d
    void activate() override;                                             // 0x32e665: attach 7, 8, 13, 0
    void deactivate() override;                                           // 0x32e7fd
    void releaseKeyboardKeys() override;                                  // 0x32e55d
    void onKeyboardEvent(const RetailKeyboardEvent& event);               // 0x32e835

    bool stickEnabled = true;   // +12 (unknown12): stick and movement keys act
    bool stickMoved = false;    // +13
    int32_t attackState = 0;    // +16: 0 idle, 1 pressed, 2 held

private:
    friend class RetailControlManager;
    void handleEnterCarPressed();     // 0x32e5d9
    void handleEnterShopPressed();    // 0x32e5bd
    void handleLockPressed();         // 0x32e59d
    void handleStickReleased(bool fast);  // 0x32e5ed
    void handleStickMove(const RetailStickEvent&);  // 0x32e615
    void handleAttackReleased();      // 0x32e69d
    void handleAttackHeld();          // 0x32e6f9
    void handleAttackPressed();       // 0x32e76d
    void handleWeaponSwitched();      // 0x32e589
    RetailControlManager& manager;
};

class RetailDrivingControlHandler final : public RetailControlHandler {
public:
    // OG-525: over the CControlManager side of driving (RetailControlManager or the CityRender player's).
    explicit RetailDrivingControlHandler(RetailDrivingControls& manager);  // 0x32da55
    ~RetailDrivingControlHandler() override { deactivate(); }              // 0x32e4b9
    void init();                                                           // 0x32da31
    void onEvent(const RetailEvent& event, RetailEventManager&) override;  // 0x32da91
    void activate() override;            // 0x32d98d: vehicle = player->getVehicle(); attach 9, 11, 14, 13, 0, 6
    void deactivate() override;          // 0x32d9e5
    void releaseKeyboardKeys() override; // 0x32d8bd
    void disableAccelerometer();         // 0x32d945

    RetailControlObject vehicle = 0;     // +8
    bool accelerometer = false;          // +16 (unknown16)
    bool unknown17 = true;               // +17
    int32_t cameraSetting = -1;          // +20 (F20/F21 debug selection)
    std::array<float, 6> filter{};       // +24: gravity (low-pass) and its residual

private:
    RetailControlObject requireVehicle() const;
    RetailDrivingControls& manager;
};

class RetailSniperControlHandler final : public RetailControlHandler {
public:
    // OG-504: over the CControlManager side of sniping (RetailControlManager or the CityRender player's).
    explicit RetailSniperControlHandler(RetailSnipingControls& manager);  // 0x32f1e5
    ~RetailSniperControlHandler() override { deactivate(); }              // 0x32f5a9
    void init() { attackState = 0; }                                      // 0x32f0d5
    void onEvent(const RetailEvent& event, RetailEventManager&) override; // 0x32f391
    void activate() override;            // 0x32f1ad: attach 7, 8, 13, 0
    void deactivate() override;          // 0x32f121
    void releaseKeyboardKeys() override {}  // 0x32f0dd
    void onKeyboardEvent(const RetailKeyboardEvent& event);  // 0x32f201

    int32_t attackState = 0;   // +12
    int32_t fov = 50;          // the file-static `fov` of SniperControlHandler.cpp (never reset)

private:
    void handleExitSightReleased();  // 0x32f0e9
    void handleAttackReleased();     // 0x32f18d
    void handleAttackHeld();         // 0x32f0f9
    void handleAttackPressed();      // 0x32f159
    RetailSnipingControls& manager;
};

class RetailControlManager final : public RetailSnipingControls, public RetailDrivingControls {
public:
    // CControlManager::CControlManager 0x32d235: the three handlers, then init().
    RetailControlManager(RetailControlHost& host, RetailEventManager& events);
    ~RetailControlManager();  // 0x32d6f5 (handler destructors deactivate)
    RetailControlManager(const RetailControlManager&) = delete;
    RetailControlManager& operator=(const RetailControlManager&) = delete;

    void init();                          // 0x32d201
    void lock() override;                 // 0x32d1bd
    void unlock() override;               // 0x32d445
    bool isLocked() const override { return locked; }  // 0x32d1e9
    void enterCombat() override;          // 0x32d4cd
    void exitCombat();                    // 0x32d1ed
    // enterSniping 0x32d299 / exitSniping 0x32d45d: RetailSnipingControls' (OG-504: the one implementation).
    void enterCar(bool changeCamera);     // 0x32d38d
    void exitCar(bool restoreCamera);     // 0x32d501
    void update();                        // 0x32d72d
    RetailControlHandlerKind active() const;

    RetailOnFootControlHandler& onFoot() { return *onFootHandler; }
    RetailDrivingControlHandler& driving() { return *drivingHandler; }
    RetailSniperControlHandler& sniper() { return *sniperHandler; }
    RetailControlHost& host;
    RetailEventManager& events;

    // State (CControlManager offsets).
    bool locked = false;                  // +0x14
    uint32_t combatTimestamp = 0;         // +0x18
    uint32_t attackReleaseTime = 0;       // +0x1c (unknown28[0]): ranged release, auto-fire stop timer
    uint32_t attackPressTimestamp = 0;    // +0x20 (unknown28[1])
    uint32_t meleeReleaseTime = 0;        // +0x24 (unknown28[2]; resetStickState clears it)
    int32_t meleeCombo = 0;               // +0x28 (unknown28[3])
    bool meleePressRaised = false;        // +0x2c (unknown44)
    bool meleeRecent = false;             // +0x2d (unknown45)
    bool attackHeldLong = false;          // +0x2e (unknown46)
    static bool sniperTutorialShown;      // s_sniperTutorial
    static bool cameraTutorialShown;      // s_cameraTutorial

    // ---- RetailSnipingControls (OG-504)
    RetailControlHost& snipingHost() override { return host; }
    RetailEventManager& snipingEvents() override { return events; }
    void setCombatTimestamp(uint32_t now) override { combatTimestamp = now; }
    // ---- RetailDrivingControls (OG-525)
    RetailControlHost& drivingHost() override { return host; }
    RetailEventManager& drivingEvents() override { return events; }
    bool snipingActive() const override { return activeHandler == sniperHandler.get(); }
    void switchToSniper() override;
    void switchToOnFoot() override;

private:
    friend class RetailOnFootControlHandler;
    RetailControlHandler* activeHandler = nullptr;  // +0
    std::unique_ptr<RetailOnFootControlHandler> onFootHandler;
    std::unique_ptr<RetailDrivingControlHandler> drivingHandler;
    std::unique_ptr<RetailSniperControlHandler> sniperHandler;
};

// ---------------------------------------------------------------- CHudManager::update bindings
// retailHudRouteTouches' touch screen over the original TouchScreenBase:
// getTouchIDInitiatedInRegion, getTouchIDInRegion and getTouchIDList.
class RetailControlHudScreen final : public RetailHudTouchScreen {
public:
    explicit RetailControlHudScreen(TouchScreenBase& screen) : screen(screen) {}
    int32_t touchInitiatedIn(const std::array<float, 4>& region) override;
    int32_t touchIn(const std::array<float, 4>& region) override;
    std::vector<int32_t> touchIds() override;

private:
    TouchScreenBase& screen;
};

// CHudManager's default receiver: CameraManager::processTouch(id) / processTouchRelease with
// the TouchScreenBase reads the original makes (getTouchDisplacement, getTouchPoint).
// processTouch stores the touch point each frame, so after a release `releasePoint` is the
// last point of the touch: the point tappedTarget builds its ray from on a `tap`.
class RetailControlCameraReceiver final : public RetailHudTouchReceiver {
public:
    struct Inputs {
        bool menuConsumedCursors = false;  // MenuManager::consumedCursors
        bool inCinematic = false;          // ScriptManager::isInCinematic
        uint32_t realTime = 0;             // device timer getRealTime
    };
    RetailControlCameraReceiver(RetailCameraManager& camera, TouchScreenBase& screen) : camera(camera), screen(screen) {}
    void processTouch(int32_t id) override;
    void processTouchRelease() override;
    bool isUsed() const override { return camera.isUsed(); }

    Inputs inputs;  // set by the host before each CHudManager::update
    // The last processTouchRelease decision and the camera's stored touch point at that time.
    std::optional<RetailCameraReleaseAction> lastRelease;
    RetailCameraTouchPoint releasePoint;

private:
    RetailCameraManager& camera;
    TouchScreenBase& screen;
};

// The original's invalid-touch printf ("AnalogStick::processTouch: received invalid touchID: %i\n",
// and the Wheel and SlideControl equivalents); nullptr ignores it.
extern void (*retailControlInvalidTouch)(int32_t id);

// ---------------------------------------------------------------- Win32 platform adaptation
// One touch-screen operation for the original TouchScreenBase (Win32TouchInput):
// getID(externalId), then touchBegan / touchMoved / touchEnded at the point.
struct RetailControlTouchOp {
    enum Kind : int32_t { began = 0, moved = 1, ended = 2 };
    Kind kind;
    int32_t externalId;
    int16_t x, y;  // device-screen landscape coordinates (OG-508)
};
bool operator==(const RetailControlTouchOp&, const RetailControlTouchOp&);

// A control a keyboard or gamepad finger can press (built from the HUD's element objects).
struct RetailControlTarget {
    enum Kind : int32_t { button = 0, stick = 1, wheel = 2, slideHorizontal = 3, slideVertical = 4, swipe = 5 };
    Kind kind = button;
    int32_t buttonType = -1;           // button: EvVButton::ButtonType
    bool visible = false;              // HudElement flags & 1
    std::array<float, 4> region{};     // touchRegion (left, top, right, bottom)
    std::array<float, 2> origin{};     // where the finger lands
    std::array<float, 2> reach{};      // stick/wheel/slide: offset for a full deflection (x right, y down)
    uint16_t slot = 0;                 // the element's CHudManager offset, which tells two buttons of one type apart
};
RetailControlTarget retailControlTarget(const RetailHudVirtualButton&);
RetailControlTarget retailControlTarget(const RetailAnalogStick&);
RetailControlTarget retailControlTarget(const RetailWheel&);
RetailControlTarget retailControlTarget(const RetailSlideControl&);
RetailControlTarget retailControlTarget(const RetailHudRadio&); // the SwipeButton: a finger that swipes across it

// Win32TouchInput's client-to-touch conversion: coordinate * bound / extent, -1 off the left/top.
int16_t retailControlTouchCoordinate(int32_t client, int16_t bound, int32_t extent);

// Keyboard and gamepad input as original events and fingers (CONTROLS.md lists the mapping, one table for both). Win32
// virtual-key codes equal the Irrlicht EKEY_CODE values EvKeyboard carries. Where the original's handlers take a key
// (EvKeyboard on foot and in the sights) the key goes out as that event; a control that the original has only as touch
// gets a finger on its button. Two kinds of control:
//  * Held ones (walk, steer, pedals, camera) follow the key. When the game takes no input for a while (a lock, a
//    cinematic, a menu) they let go, and go on by themselves if the key is still down afterwards.
//  * Presses (car, weapon, attack, ...) need a key press made while the game takes input. One press is one press of
//    the button, however long the key stays down.
class RetailControlInput {
public:
    // External ids of the synthetic fingers (Win32TouchInput uses 1 for the left mouse button and 2 for the right one).
    static constexpr int32_t mouseLeftId = 1, mouseRightId = 2, pointerIdBase = 0x100, keyFingerBase = 0x1000;
    static constexpr int32_t cameraFingerId = keyFingerBase + 8; // the right stick's (roleCamera)
    struct Frame {
        RetailControlHandlerKind handler = RetailControlHandlerKind::onFoot;
        std::vector<RetailControlTarget> targets;  // CHudManager resetElements order, then the skip button
        // The HUD routes touches and the active handler acts on events: gameplay is the running state, the HUD is
        // shown and unlocked, CControlManager is not locked and no cinematic runs.
        bool play = true;
        bool backButtons = true;          // gameplay is the running state: skip and exit sight take the back key
        bool sightWeapon = false;         // weapon 8 or 9 in hand: on foot the attack button opens its sight
        bool tiltSteering = false;        // the options steer by the accelerometer (CDrivingControlHandler +16)
        double elapsedMs = 1000.0 / 30;
        std::array<int16_t, 2> screen{480, 320};           // the touch screen (the device screen, OG-508)
        std::optional<std::array<int16_t, 2>> confirm;     // where a confirm press goes now (nowhere without one)
        bool captionMoves = false; // a caption slides in or out, its button off the screen: gamepad A is not the car button
        bool captionScrolls = false; // a caption is up, whose text the D-pad's up and down scroll (OG-705)
        std::function<bool(int32_t)> fingerDown;           // the touch screen still has this finger (none: yes)
    };
    struct Gamepad {
        float leftX = 0, leftY = 0, rightX = 0, rightY = 0;  // normalized, dead zone applied, +y up
        float leftTrigger = 0, rightTrigger = 0;             // 0..1 past the threshold
        uint16_t buttons = 0;                                // XINPUT_GAMEPAD_* bits
    };
    // One frame's input, applied in this order before CHudManager::update.
    struct Step {
        bool clearMovement = false;                    // COnFootControlHandler::releaseKeyboardKeys 0x32e55d
        std::vector<RetailKeyboardEvent> keyboard;     // EventManager::raise
        std::vector<RetailVirtualButtonEvent> buttons; // EventManager::raise: a button the retail HUD never shows
        std::optional<float> tilt;                     // -1..1 (right): the accelerometer's steering
        std::vector<RetailControlTouchOp> touches;
    };

    // WM_KEYDOWN / WM_KEYUP. Every change of a key is seen for at least one frame, so a key that goes down and up
    // between two frames is a press and a release.
    void key(uint32_t virtualKey, bool down);
    // Mouse buttons (left: id 1, right: id 2) and touch/pen pointers (pointerIdBase + id).
    static RetailControlTouchOp pointer(RetailControlTouchOp::Kind kind, int32_t externalId, int16_t x, int16_t y)
    {
        return {kind, externalId, x, y};
    }
    void gamepad(const Gamepad& state);
    // The window lost the focus: every key and gamepad control is let go. A button under a finger is not pressed by it:
    // the finger slides off it first (VirtualButton's Canceled).
    void releaseAll();
    // The confirm keys are down or have just been pressed (Frame::confirm is only read then).
    bool confirming() const;
    // A confirm press is on its way to its button, or its finger is still down.
    bool confirmFinger() const { return armed[roleConfirm] || fingers[roleConfirm].down; }
    Step frame(const Frame& frame);

private:
    enum Role : int32_t { roleSteer, roleAccelerate, roleBrake, roleCar, roleAttack, roleWeapon, roleBack, roleRadio,
                          roleCamera, roleConfirm, roleStation, roleCount };
    static constexpr uint32_t padBase = 256; // gamepad button bit n is key padBase + n
    struct Key {
        bool down = false;    // the last message
        bool seen = false;    // as the frames see it
        bool pressed = false; // went down in this frame
        uint8_t changes = 0;  // changes no frame has seen yet
        uint8_t repeats = 0;  // WM_KEYDOWN messages since the last frame (auto-repeat included)
    };
    struct Finger {
        int32_t id = 0;
        RetailControlTarget target;
        std::array<int16_t, 2> at{};
        bool down = false;
        bool nudged = false;
        enum { onButton, slideOff, slidOff } leaving = onButton; // slides off its button in one frame, lifts in the next
        int32_t frames = 0;
    };
    struct Want {
        bool active = false;
        const RetailControlTarget* target = nullptr;
        std::array<float, 2> deflection{};  // -1..1 of the target's reach (x right, y down)
    };
    template <class Predicate> static const RetailControlTarget* find(const Frame&, Predicate);
    static const RetailControlTarget* button(const Frame&, int32_t type);
    bool held(std::initializer_list<uint32_t> list) const;
    bool pressed(std::initializer_list<uint32_t> list) const;
    void keyboardEvents(const Frame&, Step&, bool standStill);
    void press(Role, bool isPressed, bool isHeld, bool allowed, const RetailControlTarget*, int32_t minimumFrames,
               const Frame&, Step&);
    void follow(Role, const Want&, const Frame&, Step&);
    void camera(const Frame&, Step&);
    void station(const Frame&, Step&);
    void lift(Finger&, Step&);
    bool lost(const Finger&, const Frame&) const;

    std::array<Key, padBase + 16> keys{};
    Gamepad pad;
    std::array<bool, 4> moveSent{};       // W A S D: a press went to the on-foot handler and no release yet
    bool movementCleared = false;
    bool walkCut = false;                 // a walk ended while the on-foot handler did not listen
    bool stickWalked = false;             // the stick finger was down at the start of the last frame on foot
    std::optional<RetailControlHandlerKind> attackSent; // who got the attack key's press and no release yet
    bool attackHeld = false;              // that press is still the current one
    std::array<bool, roleCount> armed{};  // a press that has not reached its button yet
    std::array<Finger, roleCount> fingers = [] {
        std::array<Finger, roleCount> list{};
        for (int32_t role = 0; role < roleCount; ++role) list[size_t(role)].id = keyFingerBase + role;
        return list;
    }();
    std::array<float, 2> cameraRest{};    // the camera finger's movement below one pixel
    int32_t doubleTap = 0;                // frames left of a double tap with the camera finger
    int32_t stations = 0;                 // swipes still to do, right (+) or left (-)
    int32_t stationFrame = 0;
    int32_t tiltFrames = 0;               // the accelerometer reads on until the camera is level again
};
