#pragma once

// OG-123: the original HUD manager as a renderer-independent component. It ports CHudManager
// (CHudManager.cpp), CWalkingHud/CDrivingHud show and hide, HudElement::draw2d, the Gauge
// family (HealthBar, ArmorBar, CarBar), Ammo::draw2d, TargetMarker::draw and the Message widget
// with its AnimObject. Every draw is the original ASprite::PaintFrame call with the global
// colour, clip rectangle and transform it is issued under; the sprite tables come from
// retail_sprite (readRetailSprite). HUD.md records the original-execution evidence.

#include "retail_sprite.h"
#include "retail_sprite_globals.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// One call the original makes while drawing the HUD, in issue order.
struct RetailHudCommand {
    enum class Op : uint8_t {
        paintFrame,          // ASprite::PaintFrame(frame, x, y, flags) 0x34a0f1
        resetWorldTransform, // IVideoDriver::setTransform(ETS_WORLD, identity) (Ammo::draw2d)
        external,            // a registered drawable whose own draw2d is outside this port
        // OG-124 Map::draw 0x328c49 (MiniMap): setTransform(ETS_TEXTURE_0, transform), or the
        // identity when transformed is false.
        setTextureTransform,
        // OG-124 Map::draw: draw2DImage(map texture, (x, y), source rectangle clip, no clip
        // rectangle, colour 0xffffffff, alpha channel true). OG-407: `texture` is Map +0.
        drawMapImage,
        // OG-277 Background::draw2d 0x327568: IVideoDriver::draw2DRectangle (vt+0xc8) with SColor
        // color[0] over `rectangle` (left, top, right, bottom) and a NULL clip rectangle.
        drawRectangle,
    };
    Op op = Op::paintFrame;
    int32_t frame = 0, x = 0, y = 0, flags = 0;
    bool tinted = false;                        // ASprite::s_global_color is set
    std::array<uint32_t, 4> color{};            // its four ARGB corners
    std::array<int32_t, 4> clip{0, 0, -1, -1};  // ASprite clip rectangle (+36..+48)
    bool transformed = false;                   // ASprite::s_global_transform is not the identity
    std::array<float, 16> transform{};          // irr::core::matrix4 column-major M[0..15]
    uint16_t component = 0;                     // external: CHudManager byte offset of the component
    std::array<int32_t, 4> rectangle{};         // drawRectangle: irr::core::rect<s32>
    uint64_t texture = 0;                       // drawMapImage: the video-driver texture identity (0 = NULL)
};
bool operator==(const RetailHudCommand& a, const RetailHudCommand& b); // floats compare bitwise
inline bool operator!=(const RetailHudCommand& a, const RetailHudCommand& b) { return !(a == b); }
using RetailHudDrawList = std::vector<RetailHudCommand>;

// MenuManager::setText(eText, int, int*) 0x2e564d or setText(eText, const char*, int*) 0x2e51fd.
struct RetailHudText {
    int32_t slot = 9;
    bool byId = true;
    int32_t id = -1;                 // byId
    std::optional<std::string> text; // !byId; empty is the null string pointer
};
bool operator==(const RetailHudText& a, const RetailHudText& b);

// ASprite::GetFrameWidth 0x2d4551, GetAnimDuration 0x349d81 and GetAFrame(int, int) 0x3499dd over
// the retail_sprite tables.
int32_t retailSpriteFrameWidth(const RetailSprite& sprite, int32_t frame);
int32_t retailSpriteAnimationDuration(const RetailSprite& sprite, int32_t animation);
int32_t retailSpriteAnimationFrameAt(const RetailSprite& sprite, int32_t animation, int32_t time);
// GetModule(GetFModule(GetFrame(frame)->firstModule)->module): the first part's module.
const RetailSpriteModule& retailSpriteFirstModule(const RetailSprite& sprite, int32_t frame);
// The ASprite::s_global_transform TargetMarker::draw and Wheel::draw2d 0x32ccf5 build: an identity matrix,
// irr::core::CMatrix4<float>::setRotationRadians((0, 0, angle)) 0x22f259 (in double, stored as float), then the
// translation (-cx, -cy, 0) rotated by it plus (cx, cy, 0), single-precision: a rotation about (cx, cy).
std::array<float, 16> retailHudRotationAbout(float angle, float cx, float cy);

// HudElement (HudElement.cpp, 56 bytes). flags: 1 visible, 2 used, 4 hand, 8 default, 16 blinking.
class RetailHudElement {
public:
    RetailHudElement(int32_t frame, bool hand); // HudElement::HudElement 0x32894d
    virtual ~RetailHudElement() = default;

    void hide() { flags &= ~3u; wasInRegionLastFrame = false; } // 0x325dfd
    void show() { flags |= 1; }                                 // 0x325e0d
    bool isVisible() const { return flags & 1; }
    bool isBlinking() const { return (flags >> 4) & 1; }
    virtual void reset() { flags &= ~2u; blinkTimer = 0; }      // 0x325e29 (vt+0x20; AnalogStick / SlideControl override)
    void setHand(bool value) { flags = value ? flags | 8 : flags & ~8u; }
    bool isUsed() const { return (flags >> 1) & 1; }
    void setUsed(bool value) { flags = value ? flags | 2 : flags & ~2u; }
    void blink(bool enabled, bool force);                       // 0x328819
    void updateBlinkTimer(int32_t elapsed) { blinkTimer += elapsed; }
    virtual void processTouch(int32_t) {}                       // HudElement defaults
    virtual void processTouchRelease() {}
    void draw2d(RetailHudDrawList& out) const;                  // HudElement::draw2d 0x3288a1

    // OG-503 (port only, no original field): the touch region on the port's screen, touchRegion (canvas units)
    // moved right by screenShiftX, the element's retailHudScreenShift (RetailHud::setScreenWidth). Every
    // touch-region test (the CHudManager routing pass, VirtualButton / AnalogStick / Wheel / SlideControl::update)
    // reads it; on the 568-wide canvas the shift is 0 and it is touchRegion.
    std::array<float, 4> screenRegion() const
    {
        return {touchRegion[0] + float(screenShiftX), touchRegion[1], touchRegion[2] + float(screenShiftX),
                touchRegion[3]};
    }

    uint32_t flags;
    std::array<float, 4> touchRegion{}; // SetElemRegion: left, top, right, bottom
    bool wasInRegionLastFrame = false;
    int32_t frame;
    int32_t blinkTimer = 0; // unknown52
    int32_t screenShiftX = 0; // OG-503 (port only): see screenRegion
};

// VirtualButton::VirtualButton 0x32c4d1: HudElement(sprite, frame, hand) plus the touch region of
// the frame's first module. Its draw2d is HudElement::draw2d (vtable 0x4ac8b0).
RetailHudElement retailHudVirtualButton(const RetailSprite& sprite, int32_t frame, bool hand);

// OG-141: the Application objects the CHudManager touch components (VirtualButton, ToggleButton, Radio) call:
// Application +0x2c TouchScreenBase, Application +0x38 EventManager and SoundManager::getInstance 0x2d40cd.
// RetailHud::bindInput binds one (world_host_hud.h RetailWorldHudInput in production). A component whose path
// reaches one while none is bound throws std::logic_error naming the original call.
class RetailHudInput {
public:
    virtual ~RetailHudInput() = default;
    virtual int32_t touchInitiatedIn(const std::array<float, 4>& region) = 0; // vt+0x38 getTouchIDInitiatedInRegion
    virtual int32_t touchIn(const std::array<float, 4>& region) = 0;          // vt+0x3c getTouchIDInRegion
    virtual int32_t swipeDirection(int32_t id) = 0;                           // vt+0x50 getSwipeDirection
    virtual void clearTouchPoint(int32_t id) = 0;                             // TouchScreenBase::clearTouchPoint 0x34c3b9
    // EventManager::raise 0x35494d of EvVirtualButton (event 13: +8 action, +12 EvVButton::ButtonType).
    virtual void raiseVirtualButton(int32_t action, int32_t buttonType) = 0;
    virtual uint32_t soundFlags() = 0;   // SoundManager +0x38
    virtual int32_t radioStation() = 0;  // SoundManager +0x34
    virtual void lastRadioStation() = 0; // SoundManager::lastRadioStation 0x353a35
    virtual void nextRadioStation() = 0; // SoundManager::nextRadioStation 0x353a55
    // OG-141b: Application +0x44 StringManager::formatAmount(int, bool html, bool currency) 0x34b3c5, the string
    // Cash::drawCash 0x327a71 paints (it calls formatAmount(amount, false, true)).
    virtual std::string formatAmount(int32_t amount, bool html, bool currency) = 0;
    // OG-141b: Application +0x2c TouchScreenBase vt+0x54, the active touch ids in list order (CHudManager::update
    // 0x32451e, after the resetElements routing pass).
    virtual std::vector<int32_t> touchIds() = 0;
};
// EvVirtualButton::Action (+8).
inline constexpr int32_t retailHudButtonPressed = 0, retailHudButtonHeld = 1, retailHudButtonReleased = 2,
                         retailHudButtonCanceled = 3;

// OG-141 VirtualButton (ui/VirtualButton.cpp, 60 bytes): the CHudManager button table entries and the base of
// ToggleButton +0x68. Its touch paths reach the bound RetailHudInput.
class RetailHudVirtualButton : public RetailHudElement {
public:
    // VirtualButton::VirtualButton(ASprite*, int, EvVButton::ButtonType::Type, bool) 0x32c4d1.
    RetailHudVirtualButton(const RetailSprite& sprite, int32_t frame, int32_t buttonType, bool hand);
    // VirtualButton::update(double) 0x32c475 (the argument is not read): only while visible, a touch initiated in
    // the region (vt+0x38) runs processTouch (vt+0x28); none runs processTouchRelease (vt+0x2c) while used
    // (vt+0x30); then wasInRegionLastFrame (+0x28) = getTouchIDInRegion (vt+0x3c) != -1.
    void update();
    // VirtualButton::processTouch(long) 0x32c729: only while visible; used: raise Held, else raise Pressed and set
    // used (flag 2).
    void processTouch(int32_t id) override;
    // VirtualButton::processTouchRelease 0x32c68d: only while visible and used: raise Released (wasInRegionLastFrame)
    // or Canceled, then clear used.
    void processTouchRelease() override;

    int32_t buttonType;              // +0x38 EvVButton::ButtonType
    RetailHudInput* input = nullptr; // RetailHud::bindInput
};

// OG-141b Cash (ui/Cash.cpp, 0x88 bytes; no decompilation, ported from the ARM). HudElement (0x38) and the stores
// of Cash::Cash(ASprite*, a, b, c, d, e) 0x327db1: HudElement(sprite, a, hand false); +0x40 = a, +0x44..+0x60 =
// a + 1 .. a + 8, +0x3c = a + 9 (the digit frames '0'..'9' at +0x3c + 4 * digit), +0x64 = a, +0x68 = b ('$'),
// +0x6c = c (','), +0x70 = d ('.'), +0x74 = e (the symbol frame; -1 none), +0x7c = 6, +0x80 = 97, +0x84 = 1.
// CHudManager +0xa0 is Cash(sprite, 87, 86, 97, 172, -1); the Reward +0x4c and Revive +0x18 build their own.
// (Moved here from world_host_mission_flow.h, where OG-221 declared the object without update / draw2d.)
class RetailHudCash : public RetailHudElement {
public:
    RetailHudCash(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e);
    void setCash(int32_t value) { amount = value; }             // SetCash 0x3279f1: +0x38
    int32_t getCash() const { return amount; }                  // GetCash 0x3279f5
    void setPosition(int32_t px, int32_t py) { x = px; y = py; } // SetPosition 0x3279e9: +0x7c, +0x80
    // AlignLeft 0x327a4d: +0x84 = 1; Application::GetScreenDimensions(w, h); +0x7c = w - +0x7c.
    void alignLeft(int32_t screenWidth);
    // AlignRight 0x327a29: +0x84 = 0; Application::GetScreenDimensions(w, h); +0x7c = w - +0x7c.
    void alignRight(int32_t screenWidth);
    // Cash::update(double) 0x327bbd: PlayerTest::GetPlayer() non-null (`playerCash` present) copies the Player's
    // cash (PlayerTest +0x1a4) into +0x38; a null Player leaves it.
    void update(std::optional<int32_t> playerCash);
    // Cash::draw2d 0x327be9: nothing without a Player (PlayerTest::GetPlayer() null: `playerPresent`) or while
    // hidden (flag 1). Else IVideoDriver::setTransform(ETS_WORLD, identity) (Application +0x24 vt+0x18, vt+0x3c),
    // x = +0x7c, then
    //   left aligned (+0x84): when +0x74 != -1, PaintFrame(+0x74, x, y, 0), x += 1 + GetFrameWidth(+0x74), the
    //                         same paint again, x += 1 + width; then drawCash(+0x38, x, +0x80);
    //   right aligned:        drawCash(+0x38, x, +0x80); then, when +0x74 != -1, x += 1 - width, paint, twice.
    // The StringManager formatAmount drawCash calls goes through `input` (an unbound one throws).
    void draw2d(const RetailSprite& sprite, bool playerPresent, RetailHudInput* input, RetailHudDrawList& out) const;
    // Cash::drawCash(int, const int*, int&, int) 0x327a71 (its table argument is overwritten before use: the digit
    // frames are always +0x3c): text = StringManager::formatAmount(amount, false, true); for each byte, in order:
    // '0'..'9' the digit frame; '$' +0x68, ',' +0x6c and '.' +0x70, each adding GetFrameWidth to `symbols`; ' ' a
    // gap (-1) adding 8 to `symbols`; any other byte nothing. Right aligned (+0x84 == 0): x -= symbols. Then each
    // entry in order: a frame paints at (x, y) and x += GetFrameWidth(frame); a gap moves x += 8. The 33-entry
    // stack table (0x84 bytes at sp+0x10) overflows past 33 entries: the port throws there.
    void drawCash(const RetailSprite& sprite, RetailHudInput& input, int32_t value, int32_t& penX, int32_t penY,
                  RetailHudDrawList& out) const;

    // +0x38: not stored by the constructor (operator new memory in the original); natively 0.
    int32_t amount = 0;
    std::array<int32_t, 10> characterFrames{}; // +0x3c..+0x60: the frames of '0'..'9'
    int32_t firstFrame;                        // +0x64
    int32_t unknown68, unknown6c, unknown70, unknown74; // '$', ',', '.' and the symbol frame (-1: none)
    int32_t x = 6, y = 97;                     // +0x7c / +0x80
    bool leftAligned = true;                   // +0x84
};

// Gauge (Gauge.cpp) with the HealthBar, ArmorBar and CarBar updates and draws.
class RetailHudBar : public RetailHudElement {
public:
    RetailHudBar(const RetailSprite& sprite, int32_t frame, int32_t fillFrame, int32_t overlayFrame); // 0x3280d1
    void drawGauge(RetailHudDrawList& out) const;                          // Gauge::draw2d 0x327ff9
    void drawBar(RetailHudDrawList& out) const { if (flags & 1) drawGauge(out); } // HealthBar/ArmorBar::draw2d
    void drawCarBar(bool playerPresent, bool inVehicle, RetailHudDrawList& out) const; // CarBar::draw2d 0x3279b5
    void updateHealth(int32_t health, int32_t maxHealth, double elapsedMs); // HealthBar::update 0x328221
    // ArmorBar::update 0x32728d: no armor value means PlayerTest::GetPlayer() returned null.
    void updateArmor(std::optional<int32_t> contextArmor, bool drivingHudActive);
    // CarBar::update 0x327735, with the player's +240 bit 10 and vehicle checks done by the caller.
    void updateCar(int32_t vehicleHealth, int32_t vehicleMaxHealth);
    // OG-242 Gauge::setPercentage 0x327f91: fillRight (+0x40) = (int)((float)fillWidth -
    // (float)fillWidth * percentage), single precision, truncated (__aeabi_f2iz).
    void setPercentage(float percentage);

    int32_t fillWidth = 0, fillLeft = 0, fillRight = -1;
    double blinkElapsed = 0;
    bool hideFill = false;
    int32_t fillFrame, overlayFrame;
};

// OG-242 SpyGauge (SpyGauge.cpp, 104 bytes): CHudManager +152 SpyGauge(sprite, 140, 141, 143, 109, 177),
// the DriveWell / StayBetween / ProtectCar / DriveBad gauge. A Gauge (+0x38 fillWidth .. +0x58
// overlayFrame) whose fill frame is one of three backgrounds: driveWellFrame +0x5c, driveBadFrame +0x60
// and spyFrame +0x64. Its draw2d paints no clipped fill: the frame, the whole background, the overlay
// and the cursor frame 142 at x = fillRight.
class RetailHudSpyGauge : public RetailHudBar {
public:
    // SpyGauge::SpyGauge 0x32ba31: Gauge(sprite, frame, spy, overlay) 0x3280d1 (fillFrame = spy), then
    // spyFrame +0x64 = spy, driveWellFrame +0x5c = driveWell, driveBadFrame +0x60 = driveBad.
    RetailHudSpyGauge(const RetailSprite& sprite, int32_t frame, int32_t spy, int32_t overlay, int32_t driveWell,
                      int32_t driveBad);
    void useDriveWellBG() { fillFrame = driveWellFrame; } // 0x32b905: +0x54 = +0x5c
    void useDriveBadBG() { fillFrame = driveBadFrame; }   // 0x32b90d: +0x54 = +0x60
    void useSpyBG() { fillFrame = spyFrame; }             // 0x32b915: +0x54 = +0x64
    // Gauge::setPercentage 0x327f91 is RetailHudBar::setPercentage: only fillRight (+0x40) keeps the
    // argument. Presenters draw the gauge from draw2d (OG-264: no presentation-only percentage).
    // SpyGauge::update(double) 0x32b901 is `bx lr`: the regUpdatableComponents entry does nothing.
    void update(double) {}
    // SpyGauge::draw2d 0x32b961: only with PlayerTest::GetPlayer() non-null (`playerPresent`) and flag 1:
    // HudElement::draw2d 0x3288a1, then PaintFrame(fillFrame, 0, 0, 0), PaintFrame(overlayFrame, 0, 0, 0)
    // and PaintFrame(142, fillRight, 0, 0).
    void draw2d(bool playerPresent, RetailHudDrawList& out) const;

    static constexpr int32_t cursorFrame = 142; // the `movs r1, #0x8e` of draw2d 0x32b9a0
    int32_t driveWellFrame, driveBadFrame, spyFrame;
};

// OG-242: the CHudManager spy-gauge surface (CHudManager +152) the mission conditions and the Script VM
// reach through Application::GetInstance()->GetHudManager() (Application +0x4c). RetailHud implements it;
// the reads are what a presenter of the one gauge needs.
class RetailSpyGaugeHud {
public:
    virtual ~RetailSpyGaugeHud() = default;
    // CHudManager::showSpyGauge 0x323841: CWalkingHud::showSpyGauge 0x325951 then CDrivingHud::showSpyGauge
    // 0x322fa1, each SpyGauge show (vt+0x10) / hide (vt+0xc) and IHud +8 bit 25 set / cleared.
    virtual void showSpyGauge(bool show) = 0;
    virtual void useSpyBGInSpyGauge() = 0;          // 0x323811: +152 useSpyBG
    virtual void useDriveBadBGInSpyGauge() = 0;     // 0x323821: +152 useDriveBadBG
    virtual void useDriveWellBGInSpyGauge() = 0;    // 0x323831: +152 useDriveWellBG
    virtual void setSpyGaugePercentage(float) = 0;  // the direct +152 (0x98) load and Gauge::setPercentage 0x327f91
    virtual const RetailHudSpyGauge& spyGaugeComponent() const = 0; // CHudManager +152
};

class RetailWeaponState; // retail_weapon_manager.h: the Weapon object Ammo +0x38 points to

// Ammo (Ammo.cpp): reserve and clip counters at the top right.
struct RetailHudWeaponAmmo {
    int32_t ammoType = -1; // Weapon::getAmmoType
    int32_t reserve = 0;   // WeaponManager::getAmmo(ammoType, -1)
    int32_t clip = 0;      // Weapon::getClip
};
class RetailHudAmmo : public RetailHudElement {
public:
    explicit RetailHudAmmo(int32_t firstFrame = 38); // Ammo::Ammo 0x326125
    // Ammo::draw2d 0x325f95; no weapon means Ammo::weapon is null.
    void draw2d(const RetailSprite& sprite, const std::optional<RetailHudWeaponAmmo>& weapon,
                RetailHudDrawList& out) const;

    std::array<int32_t, 10> reserveDigits{}; // +64, drawn at spacing -7
    std::array<int32_t, 10> clipDigits{};    // +104, drawn at spacing -4
    int32_t separatorFrame = 0;              // +144
    // OG-189: Ammo::setWeapon 0x325ed5 is `str r1, [r0, #0x38]`. The pointer is identity only here;
    // draw2d's Weapon / WeaponManager reads are its caller's (RetailWorldHud::ammoWeapon).
    void setWeapon(RetailWeaponState* value) { weapon = value; }
    RetailWeaponState* weapon = nullptr;     // +0x38
};


// TargetMarker (TargetMarker.cpp), the pause-map player arrow MiniMap initialises with frames 6/7.
struct RetailTargetMarker {
    int32_t markerFrame = 6, targetFrame = 7;
    float angle = 0;     // the +12 rotation (radians about z)
    int32_t x = 0, y = 0;
    bool enabled = true;
    void draw(const RetailSprite& sprite, RetailHudDrawList& out) const; // TargetMarker::draw 0x32be75
};

// AnimObject (AnimObject.cpp).
struct RetailAnimObject {
    float x = 0, y = 0, z = 0;
    int32_t animation = -1;
    float frame = 0;
    int32_t frameLimit = 0;
    float speed = 1;
    float frameStep = 0.5f;
    void setAnim(int32_t id);                                  // SetAnim(int) 0x3493d9
    void update(const RetailSprite& sprite);                   // Update 0x349639 -> UpdateFrame 0x3495b1
    bool isAnimOver(const RetailSprite& sprite) const;         // IsAnimOver 0x349445
    void draw(const RetailSprite& sprite, RetailHudDrawList& out) const; // Draw 0x34950d
};

// OG-189 AnimatedButton (AnimatedButton.cpp): VirtualButton(sprite, animation, type, hand = true) with
// an AnimObject at +0x3c. CHudManager builds three: weaponSelector +184 (15, -1),
// weaponSelectorExtra +188 (0, 6) and radioButton +128 (42, 11).
// OG-141b: an AnimatedButton is a VirtualButton (vtable 0x4abf98: vt+0x28 / +0x2c are VirtualButton::processTouch
// 0x32c729 / processTouchRelease 0x32c68d), so its touch paths are RetailHudVirtualButton's.
class RetailHudAnimatedButton : public RetailHudVirtualButton {
public:
    // AnimatedButton::AnimatedButton 0x3270f8: VirtualButton(sprite, animation, type, hand true) 0x32c4d1, the
    // AnimObject's SetAnim(animation), then the touch region of GetFrameFromAFrame(animation, 0)'s first part:
    // (x, y, x + width, y + height).
    RetailHudAnimatedButton(const RetailSprite& sprite, int32_t animation, int32_t buttonType);
    // OG-141b AnimatedButton::update(double) 0x327035: VirtualButton::update 0x32c475, then AnimObject::UpdateFrame
    // 0x3495b1 (whatever the visibility).
    void update(const RetailSprite& sprite);
    void setAnim(int32_t id) { animation.setAnim(id); } // AnimatedButton::setAnim 0x327024
    // AnimatedButton::setWeaponAnim 0x326fa0: weapon types 0..9 select animations
    // 15, 16, 23, 18, 21, 17, 22, 19, 20, 24; any other type leaves the animation unchanged.
    void setWeaponAnim(int32_t weaponType);
    void grayOut(bool gray) { flags = gray ? flags | 32u : flags & ~32u; } // 0x326e40
    // AnimatedButton::draw2d 0x327058: nothing while hidden; flag 32 tints 0xa0ffffff, else a
    // blinking button (flag 16) with blinkTimer bit 8 tints 0xff33ffff; then AnimObject::Draw.
    void draw2d(const RetailSprite& sprite, RetailHudDrawList& out) const;

    RetailAnimObject animation; // +0x3c
};

// OG-141b Reward (Reward.cpp): CHudManager +0xb4 Reward(sprite, 13). Its state and Reward::update 0x32addd are
// retail_mission_lifecycle.h RetailReward over a RetailRewardHost; the production object is world_host_mission_flow.h
// RetailWorldRewardHost (its AnimObject +0x38 and Cash +0x4c). RetailHud::bindReward binds it so the HUD's
// regUpdatableComponents / regDrawableComponents slots run it.
class RetailHudRewardSource {
public:
    virtual ~RetailHudRewardSource() = default;
    virtual bool rewardActive() const = 0;                       // Reward +0x50
    virtual const RetailAnimObject& rewardAnimation() const = 0; // Reward +0x38
    virtual const RetailHudCash& rewardCash() const = 0;         // Reward +0x4c
    virtual void updateReward(double elapsedMs) = 0;             // Reward::update(double) 0x32addd
};
// Reward::draw2d 0x32adb1: only when ScriptManager::isInCinematic is false and +0x50 is set: AnimObject::Draw
// 0x34950d, then the Cash's draw2d (vt+0x3c, Cash::draw2d 0x327be9).
void retailHudRewardDraw2d(const RetailSprite& sprite, bool inCinematic, bool active, const RetailAnimObject& animation,
                           const RetailHudCash& cash, bool playerPresent, RetailHudInput* input, RetailHudDrawList& out);

// OG-189 HitWarning (HitWarning.cpp, 88 bytes): CHudManager +168 HitWarning(sprite, 116), the four
// directional damage flashes. Character::shoot stores 255 into timers[index] (retail_character.cpp).
class RetailHudHitWarning : public RetailHudElement {
public:
    explicit RetailHudHitWarning(int32_t firstFrame); // 0x3285e4: HudElement(sprite, first, hand true)
    void hit(int32_t index);                          // timers[index] = 255 (0..3; the original has no bound)
    // HitWarning::update(double) 0x3284e8: amount = (int)(elapsed * (double)0.51f); each positive
    // timer decreases by amount.
    void update(double elapsedMs);
    // HitWarning::draw2d 0x328640: no visibility test; each positive timer paints frames[i] at (0, 0)
    // tinted with alpha = the timer's low byte (r = g = b = 255).
    void draw2d(RetailHudDrawList& out) const;

    std::array<int32_t, 4> timers{}; // +0x38..+0x44
    std::array<int32_t, 4> frames;   // +0x48..+0x54: first .. first + 3
};

// OG-277 ToggleButton (ToggleButton.cpp, 68 bytes): CHudManager +0x68 ToggleButton(sprite, 145, 147), the
// driving HUD radio on/off button. OG-141: its touch processing (the EvVirtualButton raise through the bound
// RetailHudInput) is ported here too, so this is the CHudManager +0x68 object whole.
class RetailHudToggleButton : public RetailHudVirtualButton {
public:
    // ToggleButton::ToggleButton(ASprite*, int, int) 0x32c385: VirtualButton(sprite, frame, ButtonType 8,
    // hand false) 0x32c4d1 (the frame's first-module touch region), +0x3c = inactiveFrame, +0x40 = 1.
    RetailHudToggleButton(const RetailSprite& sprite, int32_t frame, int32_t inactiveFrame);
    // ToggleButton::draw2d 0x32c328: nothing while hidden; toggled draws HudElement::draw2d 0x3288a1, else
    // PaintFrame(inactiveFrame, 0, 0, 0) untinted.
    void draw2d(RetailHudDrawList& out) const;
    // OG-141 ToggleButton::processTouch(long) 0x32c249: `flags |= 2` only (no visibility test, no event).
    void processTouch(int32_t) override { flags |= 2u; }
    // OG-141 ToggleButton::processTouchRelease 0x32c369: only while visible: toggled (+0x40) ^= 1, then
    // VirtualButton::processTouchRelease 0x32c68d.
    void processTouchRelease() override;

    int32_t inactiveFrame;   // +0x3c
    bool toggled = true;     // +0x40
};

// OG-277 / OG-141 Radio (audio/Radio.cpp, 88 bytes): CHudManager +0x6c Radio(sprite, 144, 26, 32, 37, 146, 31),
// a SwipeButton (ui/SwipeButton.cpp) with an AnimObject. CHudManager::update 0x3243aa and
// CControlManager::enterCar 0x32d3ca keep +0x54 bit 0 the inverse of the radio toggle (bit 0 set: the radio is
// off; draw2d then paints offFrame +0x4c).
class RetailHudRadio : public RetailHudElement {
public:
    // Radio::Radio 0x32a815: SwipeButton::SwipeButton(sprite, frame) 0x32bcfd (HudElement(sprite, frame, hand
    // false), +0x38 = 0, the frame's first-module touch region), +0x3c = new AnimObject (sprite = the HUD
    // sprite), +0x40..+0x50 = the five words, +0x54 = 0.
    RetailHudRadio(const RetailSprite& sprite, const std::array<int32_t, 6>& args);
    // Radio::show 0x32a661 (IHud show, vt+0x10): flags |= 1; SoundManager +0x38 bit 5 set: SetAnim(+0x50), else
    // SetAnim(+0x40 + SoundManager +0x34).
    void show();
    // Radio::draw2d 0x32a7e1: only while visible: +0x54 bit 0 paints offFrame (+0x4c) at (0, 0); else
    // SwipeButton::draw2d 0x32bc69 (PaintFrame(frame, 0, 0, 0)) then AnimObject::Draw 0x34950d.
    void draw2d(const RetailSprite& sprite, RetailHudDrawList& out) const;
    // Radio::processTouch(long) 0x32a88d: nothing while hidden or with +0x54 bit 0; else
    // SwipeButton::processTouch 0x32bc9d (direction = getSwipeDirection(id); +0x38 = direction; a non-zero
    // one clears the touch point), then direction 1: lastRadioStation, 2: nextRadioStation, then, unless
    // SoundManager +0x38 bit 5, SetAnim(+0x40 + SoundManager +0x34).
    void processTouch(int32_t id) override;
    void processTouchRelease() override {} // SwipeButton::processTouchRelease 0x32bbdd is `bx lr`

    int32_t swipeDirection = 0; // +0x38 (SwipeButton)
    RetailAnimObject animation; // +0x3c
    int32_t stationAnimation;   // +0x40: SetAnim(+0x40 + SoundManager +0x34)
    int32_t animation44;        // +0x44 (not read by show / draw2d / processTouch)
    int32_t animation48;        // +0x48 (not read by show / draw2d / processTouch)
    int32_t offFrame;           // +0x4c
    int32_t animation50;        // +0x50: SetAnim when SoundManager +0x38 bit 5 is set
    uint32_t radioFlags = 0;    // +0x54
    RetailHudInput* input = nullptr; // RetailHud::bindInput
};

// OG-277 Background (Background.cpp, 64 bytes): CHudManager +0x74 Background(sprite, 131), the camera
// HUD frame and Weapon::photo's shutter. Weapon::photo 0x330ecd stores photoTaken = 1 (`strb 1, [+0x74,
// #0x38]`).
class RetailHudBackground : public RetailHudElement {
public:
    // Background::Background 0x32764c: HudElement(sprite, frame, hand false) 0x32894d, +0x3c = 0, +0x38 = 0.
    explicit RetailHudBackground(int32_t frame) : RetailHudElement(frame, false) {}
    // Background::update(double) 0x3274f0: only while photoTaken: timer = (int)((double)timer + elapsed)
    // (__aeabi_i2d, __aeabi_dadd, __aeabi_d2iz); over 250 both timer and photoTaken return to 0.
    void update(double elapsedMs);
    // Background::draw2d 0x327568: while photoTaken, IVideoDriver::draw2DRectangle(SColor 0xff000000,
    // rect(0, 0, width, height), NULL) over Application::GetScreenDimensions 0x2d483c; then
    // HudElement::draw2d 0x3288a1. No screen dimensions with photoTaken throws (the read the call makes).
    void draw2d(const std::optional<std::array<int32_t, 2>>& screenDimensions, RetailHudDrawList& out) const;

    bool photoTaken = false; // +0x38
    int32_t timer = 0;       // +0x3c
};

// OG-121 WantedMeter (WantedMeter.cpp): CHudManager +164 WantedMeter(sprite, 1). Five star
// AnimObjects (+56..+72); update and draw2d read the WantedLevelManager singleton, whose +8 (level)
// and +72 (pursuing cops) the caller passes (retail_wanted.h, WANTED.md).
class RetailHudWantedMeter : public RetailHudElement {
public:
    RetailHudWantedMeter(const RetailSprite& sprite, int32_t animation); // 0x32c961
    void setWantedLevel(uint32_t value) { if (value <= 5) wantedLevel = value; } // inline
    void resetTimer() { timer = 0; }                                        // inline
    void update(const RetailSprite& sprite, int32_t copCount);              // update(double) 0x32c851
    void draw2d(const RetailSprite& sprite, int32_t level, RetailHudDrawList& out) const; // 0x32c7fd

    std::array<RetailAnimObject, 5> stars;
    uint32_t wantedLevel = 0; // +76
    uint32_t timer = 0;       // +80
};

// Message (Message.cpp, 120 bytes): CHudManager::message172 (eText 9, animations 12 OBJECTIVE and
// 14 OBJECTIVE_END) and message176 (eText 10, -2/-3).
class RetailHudMessage {
public:
    RetailHudMessage(int32_t textSlot, int32_t messageAnimation, int32_t defaultAnimation); // 0x329101
    void setMessage(int32_t textId, int32_t durationMs, int32_t slot); // setMessage(int, int, eText) 0x329189
    void setMessage(std::string_view text, int32_t durationMs);        // setMessage(const char*, int) 0x328e9d
    void setTimer(int32_t durationMs);                                 // 0x328e25
    void setAnim(int32_t animation);                                   // 0x328e6d
    void clearMessage(bool clearAnimation);                            // 0x328e7d
    void update(const RetailSprite& sprite, double elapsedMs, bool inCinematic,
                std::vector<RetailHudText>& texts);                    // Message::update 0x328f15
    void draw2d(const RetailSprite& sprite, RetailHudDrawList& out) const; // Message::draw2d 0x328ef9
    bool isDisplayed() const;                                          // 0x328df9

    RetailAnimObject animation;
    int32_t messageAnimation, defaultAnimation, textSlot;
    int32_t timer = -1;
    int32_t animationId = -1;
    int32_t textId = -1; // unknown80: -1 none, -2 the string below
    std::string messageText;
    bool timedDisplay = false, untimed = false, pendingMessage = false;
};

// CHudManager component table: the byte offset of each component pointer in the retail object.
enum RetailHudSlot : uint16_t {
    hudAnalogStick = 36, hudWheel = 40, hudButton44 = 44, hudButton48 = 48, hudButton52 = 52,
    hudButton56 = 56, hudButton60 = 60, hudButton64 = 64, hudEnterCar = 68, hudEnterShop = 72,
    hudAttack = 76, hudSlide80 = 80, hudSlide84 = 84, hudButton88 = 88, hudButton92 = 92,
    hudButton96 = 96, hudButton100 = 100, hudRadioToggle = 104, hudRadio = 108, hudSniperSight = 112,
    hudBackground = 116, hudButton120 = 120, hudButton124 = 124, hudRadioButton = 128,
    hudRetroEffect = 132, hudMinimap = 136, hudHealth = 140, hudArmor = 144, hudCarBar = 148,
    hudSpyGauge = 152, hudAmmo = 156, hudCash = 160, hudWanted = 164, hudHitWarning = 168,
    hudMessage = 172, hudMessage176 = 176, hudReward = 180, hudWeaponSelector = 184,
    hudWeaponSelectorExtra = 188,
};

struct RetailHudComponent {
    uint16_t slot;
    const char* className;
    std::array<int32_t, 6> args; // constructor arguments after the ASprite*
    uint8_t argCount;
};
// CHudManager::CHudManager 0x324c85, in construction order (after the four IHud objects and the
// "./huds.bsprite" ASprite, MakeImage(0, 0), unknown33 = false).
extern const std::array<RetailHudComponent, 39> retailHudComponents;
extern const std::array<uint16_t, 28> retailHudResetElements; // resetElements push order
extern const std::array<uint16_t, 39> retailHudDrawables;     // regDrawableComponents 0x323be9
extern const std::array<uint16_t, 16> retailHudUpdatables;    // regUpdatableComponents 0x32399d
inline constexpr uint32_t retailWalkingHudInitialFlags = 0x3000f1c1; // CWalkingHud::CWalkingHud
inline constexpr uint32_t retailDrivingHudInitialFlags = 0x19c0e198; // CDrivingHud::CDrivingHud
inline constexpr uint32_t retailSniperHudInitialFlags = 0x60007100; // CSniperHud::CSniperHud 0x325adc
inline constexpr uint32_t retailCameraHudInitialFlags = 0xa0005100; // CCameraHud::CCameraHud 0x322c14
inline constexpr int32_t retailHudInitialSteeringMode = 0x800000;
inline constexpr int32_t retailHudInitialThrottleMode = 0x30004;

// OG-277 CHudManager::setThrottleMode 0x2ebc9d's CDrivingHud (+0xc) flag edit for `mode` (the +0x1c store
// and the drivingHud vt+8 / vt+4 / vt+0 reshow are the caller's):
//   0x1c0000                |= 0x1c0000, &= 0xffbcfff3
//   0x400008 or 0x30004     flags bit 23 set: |= 0x400008, &= 0xffe0fffb; clear: |= 0x30004, &= 0xffa3fff7
//   any other mode          unchanged
uint32_t retailHudThrottleFlags(uint32_t drivingFlags, int32_t mode);
// OG-277 CHudManager::setSteeringMode 0x2ebd29's flag edit (+0x18 = mode first):
//   0x200000  |= mode, &= 0xff7ffffc     0x800000  |= mode, &= 0xffdffffc
//   2         |= 2, &= 0xff5ffffe        any other |= 1, &= 0xff5ffffd
// then, for 0x800000, a flag word holding all of 0x30004 calls setThrottleMode(0x400008); for any other mode
// one holding all of 0x400008 calls setThrottleMode(0x30004) (`throttle`: the test word is the other mode); then the reshow.
struct RetailSteeringFlags {
    uint32_t flags;
    std::optional<int32_t> throttle;
};
RetailSteeringFlags retailHudSteeringFlags(uint32_t drivingFlags, int32_t mode);
const char* retailHudSpritePath(int32_t windowWidth); // sWindowWidth > 800 ? huds : huds_2
const RetailHudComponent& retailHudComponent(uint16_t slot);

// ---- OG-503: the HUD screen mapping, shared by CityRender and the retail session (HUD.md "Screen mapping").
// The original has no per-element anchoring. appInit 0x2d2758 creates the device at (sWindowWidth / 1.5,
// sWindowHeight / 1.5) (__aeabi_ddiv by 1.5 at 0x2d279c / 0x2d27b4, d2iz; ELF default 854 x 480, so 569 x 320);
// GetScreenDimensions 0x2d483d returns that size, every HUD PaintFrame lands 1:1 on it (s_global_transform is
// Application::Init's (-0.375, -0.375, 0) translation) and appOnTouch 0x2d2510 scales touch points by 1 / 1.5
// (0x2d2544 / 0x2d2558) into the same units, where the touch regions (the frames' module rectangles) are tested.
// The layout follows the screen only through the sprite choice, CHudManager::CHudManager 0x324d0a..0x324d12:
// sWindowWidth > 800 loads huds.bsprite (authored for a 568 x 320 canvas: splash.bsprite / interrupt.bsprite's
// full-screen frame is 0..568 x 0..319), otherwise huds_2.bsprite (the same frames re-placed by hand for a narrower
// screen: right-side frames 21..37 px left, left-side frames 0..16 px). Apart from that, only Background::draw2d
// 0x327568 (the full-screen rectangle) and Cash::AlignLeft 0x327a4d / AlignRight 0x327a29 (x = width - x) read the
// screen size, and the port gives them its own screen size.
//
// PORT-ONLY RECONSTRUCTION, not original behaviour. The port's HUD screen is 480 x 320 (a port deviation: the original
// has no 480-wide device screen), narrower than either layout, and keeps huds.bsprite (OG-398). The port maps each
// CHudManager component from the 568-wide canvas onto that screen by a port anchor, inferred from the component's
// place on the canvas and supported by huds_2.bsprite's re-placement (which follows no single rule): a right-anchored
// component moves by screenWidth - 568, a centred one by half of it, a left-anchored one stays. The faithful
// presentation (the HUD on sWindowWidth / 1.5 x sWindowHeight / 1.5, every shift 0) is an open item (HUD.md
// "OG-503: Screen mapping"). The shift applies to the component's paints and to its touch region alike (touch
// points and paints share one coordinate space, as in the original).
inline constexpr int32_t retailHudCanvasWidth = 568;
enum class RetailHudAnchor : uint8_t { left, centre, right };
// The anchor of a CHudManager component slot (RetailHudSlot); an unknown slot throws std::out_of_range.
RetailHudAnchor retailHudAnchor(uint16_t slot);
// The x shift from the 568-wide canvas to a screen screenWidth wide: 0, (screenWidth - 568) / 2 (truncated toward
// zero), screenWidth - 568. screenWidth 568 gives 0 for every anchor.
int32_t retailHudScreenShift(RetailHudAnchor anchor, int32_t screenWidth);
int32_t retailHudScreenShift(uint16_t slot, int32_t screenWidth);
// One HUD draw command moved right by `shift` on the screen: a paintFrame's x (its s_global_transform translation
// when transformed, so a rotated paint moves as a whole), a drawMapImage's x and a drawRectangle's left / right.
// resetWorldTransform, setTextureTransform and external commands are returned unchanged.
RetailHudCommand retailHudScreenCommand(const RetailHudCommand& command, int32_t shift);
// CHudManager::blink 0x323705 (OG-277; OG-404 moved here from RetailWorldHud::blink so the switch-off CityRender
// HUD shares it): above 6 (unsigned) it returns; otherwise every HudElement of the element's jump-table case,
// resolved through `component` (nullptr: the binding holds no such object, a std::logic_error before any
// blink), gets HudElement::blink(true, force) 0x328819.
void retailHudBlink(int32_t element, const std::function<RetailHudElement*(uint16_t slot)>& component);

// IHud::show/hide component calls, in call order.
std::vector<uint16_t> retailWalkingHudShow(uint32_t flags); // CWalkingHud::show 0x3256dd
std::vector<uint16_t> retailWalkingHudHide();               // CWalkingHud::hide 0x325809
struct RetailDrivingHudVisibility {
    std::vector<uint16_t> components;
    bool queriesVehicle = false;    // bit 4: PlayerTest vehicle metatype test for the radio button
    bool accelerometer = false;     // bit 23: drivingHandler +16 = true / disableAccelerometer
};
// CDrivingHud::show 0x3230ad. vehicleMetatype is the occupied vehicle's metatype, if any.
RetailDrivingHudVisibility retailDrivingHudShow(uint32_t flags, std::optional<int32_t> vehicleMetatype);
RetailDrivingHudVisibility retailDrivingHudHide(uint32_t flags); // CDrivingHud::hide 0x323301
// OG-277 CSniperHud::show 0x325b24 / hide 0x325c78 and CCameraHud::show 0x322c5c / hide 0x322dd4: the
// walking-HUD chain (bits 0, 5, 26, 6, 7, 12, 29, 27, 13, 15, 14, 8, 25, 28) then bit 30 (sniper: +0x70
// sniper sight, +0x78, +0x7c) or bit 31 (camera: +0x74 Background, +0x78, +0x7c).
std::vector<uint16_t> retailSniperHudShow(uint32_t flags);
std::vector<uint16_t> retailSniperHudHide();
std::vector<uint16_t> retailCameraHudShow(uint32_t flags);
std::vector<uint16_t> retailCameraHudHide();

// CHudManager::update 0x324399.
uint32_t retailHudRadioFlags(bool radioToggled, uint32_t radioFlags); // radio +84 bit 0
// The driving-HUD menu rule (activeHud == drivingHud && visible). reshow: hide() then show().
struct RetailDrivingMenuFlags {
    uint32_t flags;
    bool reshow;
};
RetailDrivingMenuFlags retailDrivingHudMenuFlags(uint32_t flags, int32_t menuDepth, bool blockingTutorialCurrent);
struct RetailHudTouchScreen {
    virtual ~RetailHudTouchScreen() = default;
    virtual int32_t touchInitiatedIn(const std::array<float, 4>& region) = 0; // -1: none
    virtual int32_t touchIn(const std::array<float, 4>& region) = 0;
    virtual std::vector<int32_t> touchIds() = 0;
};
struct RetailHudTouchReceiver {
    virtual ~RetailHudTouchReceiver() = default;
    virtual void processTouch(int32_t id) = 0;
    virtual void processTouchRelease() = 0;
    virtual bool isUsed() const = 0;
};
// The unlocked touch-routing pass over resetElements, in order.
void retailHudRouteTouches(const std::vector<RetailHudElement*>& elements, RetailHudTouchScreen& screen,
                           RetailHudTouchReceiver* defaultReceiver, double elapsedMs);

// OG-328: CHudManager +0x24 AnalogStick, +0x28 Wheel, +0x50 / +0x54 SlideControl live in retail_controls.h
// (RetailControlHudDrawables). Bound (RetailHud::bindControls), the IHud show / hide, component() and
// componentVisible reach their HudElement and RetailHud::draw paints each with its own draw2d; unbound, the four
// slots stay external commands.
class RetailHudControls {
public:
    virtual ~RetailHudControls() = default;
    virtual RetailHudElement* controlElement(uint16_t slot) const = 0; // nullptr: not one of the four slots
    virtual void draw2d(uint16_t slot, const RetailSprite& sprite, RetailHudDrawList& out) const = 0;
};

class RetailMiniMap;          // retail_minimap.h (OG-124)
struct RetailMapState;        // the Map singleton MiniMap drives
struct RetailMinimapScene;    // what MiniMap::update/draw2d read outside the MiniMap object

// The HUD components this port draws, in CHudManager's registration order, with the visibility the
// IHud objects drive. Components whose draw2d is unported stay in the list as external commands.
class RetailHud final : public RetailSpyGaugeHud {
public:
    explicit RetailHud(const RetailSprite& sprite);
    ~RetailHud() override;
    RetailHud(RetailHud&&) noexcept;
    RetailHud& operator=(RetailHud&&) noexcept;
    struct Frame {
        int32_t health = 200, maxHealth = 200;
        std::optional<int32_t> contextArmor;              // null: no player
        bool playerPresent = true;
        bool inVehicle = false;                           // PlayerTest +240 bit 10 and a vehicle
        int32_t vehicleHealth = 0, vehicleMaxHealth = 1;
        std::optional<RetailHudWeaponAmmo> weapon;
        bool inCinematic = false;
        double elapsedMs = 0;
        // MiniMap inputs (followed object, camera, tracked objects). Null: MiniMap +68 is null, so
        // MiniMap::update and draw2d return at once.
        const RetailMinimapScene* minimap = nullptr;
        // OG-121: WantedLevelManager +8 (level) and +72 (pursuing cops) for the WantedMeter.
        int32_t wantedLevel = 0;
        int32_t wantedCopCount = 0;
        // OG-277: Application::GetScreenDimensions 0x2d483c (width, height), read by Background::draw2d
        // only while a photo is being taken. Not supplied then: draw throws.
        std::optional<std::array<int32_t, 2>> screenDimensions;
        // OG-141b: PlayerTest +0x1a4 (the Player's cash), which Cash::update 0x327bbd copies while playerPresent.
        int32_t playerCash = 0;
    };
    void show(std::optional<int32_t> vehicleMetatype = std::nullopt); // CHudManager::show 0x3235b1
    void hide();                                                      // CHudManager::hide 0x323d69
    void walking(std::optional<int32_t> vehicleMetatype = std::nullopt); // 0x323b01
    void driving(std::optional<int32_t> vehicleMetatype = std::nullopt); // 0x323b35
    bool drivingActive() const { return active == &drivingHud; }
    // ---- OG-189: the CHudManager entry points the world hosts reach (HOST_INVENTORY.md K11). OG-277 adds
    // the sniper (+0x10) and camera (+0x14) IHud objects: the active IHud is one of the four.
    enum class ActiveHud : uint8_t { walking, driving, sniper, camera };
    ActiveHud activeHud() const;
    bool isVisible() const { return active->visible; }        // CHudManager::isVisible 0x3235d4
    uint32_t activeFlags() const { return active->flags; }     // the active IHud +8 flag word
    uint32_t walkingFlags() const { return walkingHud.flags; } // CWalkingHud +8
    uint32_t drivingFlags() const { return drivingHud.flags; } // CDrivingHud +8
    uint32_t sniperFlags() const { return sniperHud.flags; }   // CSniperHud +8
    uint32_t cameraFlags() const { return cameraHud.flags; }   // CCameraHud +8
    // OG-277 CHudManager::sniping 0x323abd: wasVisible = activeHud vt+8; activeHud vt+4 hide;
    // PlayerTest::GetPlayer() vt+0x20 getWeapon, Weapon::getWeaponType 0x330355 (`weaponType`, read after
    // the hide); activeHud = type 9 ? cameraHud +0x14 : sniperHud +0x10; vt+0 show when it was visible. The
    // analog stick keeps its mode. CDrivingHud::hide's accelerometer call is the caller's (RetailWorldHud).
    void sniping(const std::function<int32_t()>& weaponType);
    // ---- OG-277 CHudManager +0x18 steering / +0x1c throttle words (Preferences::SampleAndSave 0x34395a /
    // 0x34396a) and the flag-word halves of setSteeringMode 0x2ebd29 / setThrottleMode 0x2ebc9d. The
    // drivingHud reshow (vt+8 isVisible, vt+4 hide, vt+0 show) and the throttle call are RetailWorldHud's.
    int32_t steeringMode() const { return steering; }
    int32_t throttleMode() const { return throttle; }
    void storeThrottleMode(int32_t mode);                  // +0x1c = mode, retailHudThrottleFlags
    std::optional<int32_t> storeSteeringMode(int32_t mode); // +0x18 = mode, retailHudSteeringFlags
    // The CDrivingHud object's own IHud calls (whatever the active IHud): isVisible vt+8, hide vt+4
    // (CDrivingHud::hide 0x323301) and show vt+0 (CDrivingHud::show 0x3230ad, vehicleMetatype as for
    // show()).
    bool drivingHudVisible() const { return drivingHud.visible; }
    // OG-141b: the CDrivingHud +8 stores of CHudManager::update's menu rule (0x3245a8 / 0x324642).
    void setDrivingFlags(uint32_t flags) { drivingHud.flags = flags; }
    void hideDrivingHud() { hideHud(drivingHud); }
    void showDrivingHud(std::optional<int32_t> vehicleMetatype) { showHud(drivingHud, vehicleMetatype); }
    // ---- OG-277 CControlManager::enterCar 0x32d3ca / 0x32d42c: ToggleButton +0x68 toggled (+0x40) =
    // toggled, then Radio +0x6c +0x54 &= ~1 (toggled) or |= 1. CHudManager::update 0x3243aa..0x3243ee
    // applies the same +0x54 rule from the toggle every frame (updateRadioFlags).
    void setRadioToggle(bool toggled);
    bool radioToggleToggled() const { return radioToggle.toggled; } // `ldrb [+0x68, #0x40]`
    void updateRadioFlags() { radio.radioFlags = retailHudRadioFlags(radioToggle.toggled, radio.radioFlags); }
    // OG-141: the TouchScreenBase / EventManager / SoundManager the touch components call (every VirtualButton,
    // ToggleButton +0x68 and Radio +0x6c). nullptr unbinds; a call reaching an unbound input throws.
    void bindInput(RetailHudInput* input);
    // OG-361: the bound input (nullptr when unbound): StringManager::formatAmount for a Cash drawn outside CHudManager
    // (Revive +0x18's Cash::draw2d 0x327be9 in ScriptManager::draw).
    RetailHudInput* inputBinding() const { return input; }
    // OG-141b: the CHudManager +0xb4 Reward object (RetailWorldRewardHost in production). nullptr unbinds: the
    // Reward slot then stays an `external` draw command and RetailHud::update does not run Reward::update (the
    // Reward state lives outside RetailHud).
    void bindReward(RetailHudRewardSource* reward) { rewardSource = reward; }
    // OG-141b CHudManager::lock 0x3235e5 / unlock 0x3235ed / isLocked 0x3235f5: the +0xd0 byte (GSBlockingTutorial
    // and GSInGameMenu ctor / dtor).
    void lock() { locked = true; }
    void unlock() { locked = false; }
    bool isLocked() const { return locked; }
    // OG-141b CHudManager::update 0x324399 up to the driving-HUD menu rule (RetailWorldHud::update runs that):
    // radio +0x54 bit 0 from the toggle (updateRadioFlags); then, unless locked, the routing pass
    // (retailHudRouteTouches) over the 28 resetElements in push order through the bound input's TouchScreenBase
    // reads. `control` supplies the four elements RetailHud does not own (+0x24 AnalogStick, +0x28 Wheel,
    // +0x50 / +0x54 SlideControl); a missing one throws before any routing. The default receiver is +0xcc.
    void updateManager(double elapsedMs, const std::function<RetailHudElement*(uint16_t)>& control);
    // OG-141b CHudManager +0xcc, the routing pass's default receiver. The library has three stores: the ctor and
    // CHudManager::init 0x3235a5 (NULL), and CameraManager::CameraManager 0x332512 (`str this, [hud, #0xcc]`:
    // retail_controls.h RetailControlCameraReceiver is that receiver).
    void setDefaultReceiver(RetailHudTouchReceiver* receiver) { defaultReceiver = receiver; }
    RetailHudTouchReceiver* getDefaultReceiver() const { return defaultReceiver; }
    // OG-141b CHudManager::init 0x3235a5 (GS3DStuff::unload 0x2de97c): +0xcc = NULL; activeHud (+4) = +8 (walking).
    void init()
    {
        defaultReceiver = nullptr;
        active = &walkingHud;
    }
    // OG-328: the four control components (RetailHudControls). CHudManager::CHudManager builds them before any
    // IHud show, so binding while an IHud is visible throws std::logic_error; nullptr unbinds.
    void bindControls(RetailHudControls* value);
    // OG-398: the control components' owner (vulkan.cpp ApplicationWorld) ends before this application-lifetime
    // CHudManager: the binding is dropped whatever IHud is visible; the slots then read no control element
    // (controlElement nullptr), as before bindControls.
    void releaseControls() { controls = nullptr; }
    // The HudElement of a CHudManager component slot this HUD owns (nullptr: AnalogStick, Wheel,
    // SlideControl unless bound (bindControls), Reward and the Messages, whose HudElement part is not here).
    RetailHudElement* component(uint16_t slot) { return element(slot); }
    const RetailHudElement* component(uint16_t slot) const { return element(slot); }
    // CHudManager::isNearShop 0x323a44 / nearShop 0x323a74 / notNearShop 0x323a5c, nearCar 0x323aa4 /
    // notNearCar 0x323a8c: only while the walking HUD is active (IHud vt+0xc isWalkingHud), then
    // CWalkingHud::isNearShop 0x325920 (enterShop +72 visible), nearShop 0x3258fc (show enterShop
    // when the walking HUD is visible; flag bit 26), notNearShop 0x325934 (hide; clear bit 26),
    // nearCar 0x3258c0 / notNearCar 0x3258e4 (enterCar +68, bit 5).
    bool isNearShop() const;
    void nearShop();
    void notNearShop();
    void nearCar();
    void notNearCar();
    // CHudManager::toggleWeaponSelector 0x3236e8: CWalkingHud 0x3259ac then CDrivingHud 0x322ffc,
    // each: bit 8 and weaponSelector +184 / weaponSelectorExtra +188, then bit 13 and ammo +156,
    // set and shown (or cleared and hidden) whatever that IHud's visibility.
    void toggleWeaponSelector(bool show);
    bool isWeaponVisible() const { return weaponSelector.isVisible(); } // 0x323634
    // CHudManager::showCash 0x3237e0: the active IHud's bit 15 (CWalkingHud 0x32598c / CDrivingHud
    // 0x322fdc). Only the flag word changes; Cash +160 follows at the next show().
    void showCash(bool show);
    // CHudManager::retroEffect 0x3235fc: RetroEffect +132 show (vt+0x10) or hide (vt+0xc), both
    // HudElement's.
    void retroEffect(bool enabled);
    // CHudManager::toggleRadioCB 0x3237bc: radioButton +128 setAnim(enabled ? 43 : 42).
    void toggleRadio(bool enabled) { radioButton.setAnim(enabled ? 43 : 42); }
    // ---- OG-242: the CHudManager +152 SpyGauge calls (RetailSpyGaugeHud). showSpyGauge changes both
    // IHud flag words and the element whatever the IHud visibility; a later IHud show re-shows the
    // gauge from bit 25 and an IHud hide hides it (retailWalkingHudShow / retailDrivingHudShow).
    void showSpyGauge(bool show) override;
    void useSpyBGInSpyGauge() override { spyGauge.useSpyBG(); }
    void useDriveBadBGInSpyGauge() override { spyGauge.useDriveBadBG(); }
    void useDriveWellBGInSpyGauge() override { spyGauge.useDriveWellBG(); }
    void setSpyGaugePercentage(float percentage) override { spyGauge.setPercentage(percentage); }
    const RetailHudSpyGauge& spyGaugeComponent() const override { return spyGauge; }
    // The per-frame updatables this port covers: MiniMap, HealthBar, ArmorBar, CarBar, Cash (OG-141b), WantedMeter,
    // SpyGauge (empty), HitWarning, button120 / button124 (OG-141 VirtualButton::update 0x32c475), Background,
    // radioButton (OG-141b AnimatedButton::update 0x327035), message172, message176 and the bound Reward
    // (OG-141b), in regUpdatableComponents order. Ammo::update 0x325ed9 (+0x9c) is `bx lr`.
    void update(const Frame& frame, std::vector<RetailHudText>& texts);
    // Application's HUD pass over regDrawableComponents, each component's own calls in issue order. A paintFrame
    // command records only what its widget sets itself: s_global_color around its paints (tinted), and the
    // rotation TargetMarker::draw / Wheel::draw2d store in s_global_transform (transformed). Every other paint
    // runs under whatever s_global_transform the application holds (OG-337: Application::Init's (-0.375, -0.375, 0)
    // translation until the first TargetMarker::draw / Wheel::draw2d); draw(frame, spriteGlobals) resolves that.
    RetailHudDrawList draw(const Frame& frame) const;
    // OG-337: the same pass against the application's ASprite statics (RetailApplication::spriteGlobals): every
    // paintFrame that sets no transform of its own carries spriteGlobals' s_global_transform when it is not the
    // identity, and the enabled TargetMarker::draw (the last two MiniMap paints) and a used Wheel::draw2d (bound
    // controls, flags 1 and 2) store the identity back into spriteGlobals after their paints. Throws for a set
    // s_global_color (no widget leaves it set: not modelled) and for a visible Wheel slot without bound controls
    // (its s_global_transform write is unknown).
    RetailHudDrawList draw(const Frame& frame, RetailSpriteGlobals& spriteGlobals) const;
    // OG-503: the same pass, also recording in `issuers` the CHudManager slot of each command (index-aligned with the
    // returned list), so that a presenter can apply retailHudScreenShift per component.
    RetailHudDrawList draw(const Frame& frame, RetailSpriteGlobals& spriteGlobals, std::vector<uint16_t>& issuers) const;
    // OG-503: the screen the HUD is presented on (retailHudCanvasWidth until set). Every component's HudElement,
    // the bound control elements included (bindControls), gets screenShiftX = retailHudScreenShift(slot, width), so
    // the touch-region tests read the regions where the components are drawn. A width of 0 or less throws.
    void setScreenWidth(int32_t width);
    int32_t screenWidth() const { return presentedWidth; }
    RetailHudMessage& message() { return message172; }
    const RetailHudMessage& message() const { return message172; }
    bool componentVisible(uint16_t slot) const;

    RetailHudBar health, armor, carBar;
    RetailHudSpyGauge spyGauge; // CHudManager +152 (OG-242)
    RetailHudAmmo ammo;
    RetailHudMessage message172, message176;
    RetailHudWantedMeter wanted; // CHudManager +164 (OG-121)
    // OG-189: weaponSelector +184 AnimatedButton(15, -1) and weaponSelectorExtra +188
    // AnimatedButton(0, 6), drawn natively. OG-141b: radioButton +128 AnimatedButton(42, 11) is drawn natively
    // too, and RetailHud::update runs its AnimatedButton::update 0x327035 (a regUpdatableComponents entry).
    RetailHudAnimatedButton weaponSelector, weaponSelectorExtra, radioButton;
    RetailHudCash cash; // OG-141b CHudManager +0xa0 Cash(sprite, 87, 86, 97, 172, -1)
    RetailHudHitWarning hitWarning; // CHudManager +168 HitWarning(sprite, 116)
    // OG-277: CHudManager +0x68 ToggleButton(sprite, 145, 147), +0x6c Radio(sprite, 144, 26, 32, 37, 146,
    // 31) and +0x74 Background(sprite, 131). The +0x78 / +0x7c VirtualButtons are VirtualButton table entries.
    RetailHudToggleButton radioToggle;
    RetailHudRadio radio;
    RetailHudBackground background;
    RetailHudElement sniperSight; // +0x70 HudElement(sprite, 130, hand false)
    // CHudManager +132 RetroEffect::RetroEffect 0x32aa98: HudElement(NULL, 0, hand true) with a
    // SMaterial over "./effect.tga". Only the HudElement part is ported; its draw2d 0x32abe8 (video
    // driver material and lrand48 draws) stays an external command.
    RetailHudElement retroEffectElement;
    // CHudManager +136 MiniMap(sprite, 5, 6, 7, 22), the TargetMarker singleton it initialises and
    // draws, and the Map singleton it fills.
    RetailMiniMap& minimap() { return *minimapComponent; }
    const RetailMiniMap& minimap() const { return *minimapComponent; }
    RetailMapState& map() { return *mapState; }
    const RetailMapState& map() const { return *mapState; }
    RetailTargetMarker& targetMarker() { return *targetMarkerState; }

private:
    std::unique_ptr<RetailTargetMarker> targetMarkerState;
    std::unique_ptr<RetailMapState> mapState;
    std::unique_ptr<RetailMiniMap> minimapComponent;
    struct HudState {
        uint32_t flags;
        bool visible = false;
    };
    RetailHudElement* element(uint16_t slot);
    const RetailHudElement* element(uint16_t slot) const;
    void drawSlot(uint16_t slot, const Frame& frame, RetailHudDrawList& out) const; // one regDrawableComponents entry
    void setVisible(const std::vector<uint16_t>& slots, bool visible);
    void showHud(HudState& hud, std::optional<int32_t> vehicleMetatype);
    void hideHud(HudState& hud);
    void showActive(std::optional<int32_t> vehicleMetatype) { showHud(*active, vehicleMetatype); }
    void hideActive() { hideHud(*active); }
    const RetailSprite* sprite;
    std::array<std::optional<RetailHudVirtualButton>, 192 / 4> buttons; // the VirtualButton table entries
    std::array<bool, 192 / 4> externalVisible{};
    RetailHudControls* controls = nullptr; // OG-328 bindControls
    HudState walkingHud{retailWalkingHudInitialFlags}, drivingHud{retailDrivingHudInitialFlags};
    HudState sniperHud{retailSniperHudInitialFlags}, cameraHud{retailCameraHudInitialFlags};
    HudState* active = &walkingHud;
    int32_t steering = retailHudInitialSteeringMode; // +0x18
    int32_t throttle = retailHudInitialThrottleMode; // +0x1c
    bool locked = false;                             // +0xd0
    RetailHudTouchReceiver* defaultReceiver = nullptr; // +0xcc
    RetailHudInput* input = nullptr;                 // bindInput (Cash::draw2d's StringManager, the routing pass)
    RetailHudRewardSource* rewardSource = nullptr;   // bindReward
    int32_t presentedWidth = retailHudCanvasWidth;   // OG-503 setScreenWidth
    void applyScreenShifts();                        // OG-503: every component element's screenShiftX
};
