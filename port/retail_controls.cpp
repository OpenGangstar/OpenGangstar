#include "retail_controls.h"

#include "TouchScreenBase.h"
#include "win32_touch.h"
#include "retail_libgcc.h"
#include "../core/Rect.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

// Float operations keep the original single-precision operand order (CONTROLS.md).

namespace {
// GetFModule(GetFrame(frame) ldrsh +0x14 first part): the frame's first part.
const RetailSpritePart& firstPart(const RetailSprite& sprite, int32_t frame)
{
    if (frame < 0 || size_t(frame) >= sprite.frames.size()) throw RetailControlError("sprite frame out of range");
    const int32_t first = int16_t(sprite.frames[size_t(frame)].first);
    if (first < 0)
        throw RetailControlError("ASprite::GetFrame +0x14 (ldrsh) of frame " + std::to_string(frame) +
                                 " is negative: the original reads before the part table.");
    return sprite.parts.at(size_t(first));
}
// GetModule(part module) as the controls read it: ldrsh width (+6) / height (+8), retailSpriteModuleRect.
RetailSpriteModuleRect moduleRect(const RetailSprite& sprite, const RetailSpritePart& part)
{
    return retailSpriteModuleRect(sprite.modules.at(part.index));
}

// ASprite::s_global_color as AnalogStick / SlideControl::draw2d store it: four equal SColor corners.
std::array<uint32_t, 4> controlColor(uint32_t argb) { return {argb, argb, argb, argb}; }

// AnalogStick::draw2d 0x326495 and SlideControl::draw2d 0x32b42d (the same instructions over different knob
// fields): visible only; blink (flag 16, timer bit 8) 0xbf33ffff, else not used (flag 2 clear) 0x80ffffff; the
// base frame at (0, 0), then the knob frame at the truncated (__aeabi_f2iz) offset, both under that colour.
void drawWithKnob(const RetailHudElement& element, int32_t knobFrame, float knobX, float knobY, RetailHudDrawList& out)
{
    if (!(element.flags & 1u)) return;
    RetailHudCommand base;
    base.frame = element.frame;
    if ((element.flags & 16u) && (element.blinkTimer & 256)) {
        base.tinted = true;
        base.color = controlColor(0xbf33ffffu);
    } else if (!(element.flags & 2u)) {
        base.tinted = true;
        base.color = controlColor(0x80ffffffu);
    }
    RetailHudCommand knob = base;
    knob.frame = knobFrame;
    knob.x = retailF2iz(knobX); // 0x3264d2 / 0x32b46a
    knob.y = retailF2iz(knobY); // 0x3264da / 0x32b472
    out.push_back(base);
    out.push_back(knob);
}

irr::core::rect<float> touchRect(const std::array<float, 4>& region)
{
    return irr::core::rect<float>(region[0], region[1], region[2], region[3]);
}
int32_t initiatedIn(TouchScreenBase& screen, const std::array<float, 4>& region)
{
    return int32_t(screen.getTouchIDInitiatedInRegion(touchRect(region)));
}
int32_t touchedIn(TouchScreenBase& screen, const std::array<float, 4>& region)
{
    return int32_t(screen.getTouchIDInRegion(touchRect(region)));
}
} // namespace

void (*retailControlInvalidTouch)(int32_t id) = nullptr;

// ================================================================ AnalogStick
RetailAnalogStick::RetailAnalogStick(const RetailSprite& sprite, int32_t baseFrame, int32_t handleFrame, TouchScreenBase& screen,
                                     RetailEventManager& events)
    : RetailHudElement(baseFrame, true), stickFrame(handleFrame), screen(screen), events(events)
{
    const auto& base = firstPart(sprite, baseFrame);
    const auto baseRect = moduleRect(sprite, base);
    const int32_t baseWidth = baseRect.width, baseHeight = baseRect.height;
    const float left = float(base.x - 70 + baseWidth / 2);
    const float top = float(base.y - 70 + baseHeight / 2);
    const float right = float(base.x - 70 + baseWidth / 2) + 140.0f;
    touchRegion = {left, top, right, top + 140.0f};
    const auto& handle = firstPart(sprite, handleFrame);
    const auto handleRect = moduleRect(sprite, handle);
    const int32_t handleWidth = handleRect.width, handleHeight = handleRect.height;
    drawOriginX = float((handleWidth >> 1) + handle.x);
    drawOriginY = float((handleHeight >> 1) + handle.y);
    stickRadius = int32_t(float((baseWidth >> 1) - (handleWidth >> 1)) + 30.0f);
}

void RetailAnalogStick::reset()
{
    flags &= ~2u;
    angle = 0.0f;
    amount = 0.0f;
    handleX = 0.0f;
    handleY = 0.0f;
}

void RetailAnalogStick::update(double)
{
    if (!(flags & 1u)) return;
    const int32_t id = initiatedIn(screen, touchRegion);
    if (id != -1)
        processTouch(id);
    else
        processTouchRelease();
}

void RetailAnalogStick::processTouch(int32_t id)
{
    if (!(flags & 1u)) return;
    const Point2D<short>* current = screen.getTouchPoint(id);
    if (!current) {  // printf("AnalogStick::processTouch: received invalid touchID: %i\n")
        if (retailControlInvalidTouch) retailControlInvalidTouch(id);
        return;
    }
    const Point2D<short> delta = screen.getTouchDisplacement(id);
    if (!(flags & 2u)) {
        if (std::abs(int32_t(delta.x)) > 1 && std::abs(int32_t(delta.y)) > 1) return;
        if (delta.x == 0 && delta.y == 0) return;
    }
    const Point2D<short>* first = screen.getFirstTouchPoint(id);
    if (!first) first = current;
    // The original subtracts the first point's x from the current y.
    const float positionY = float(current->y - first->x) + drawOriginY;
    drawPositionX = drawOriginX + float(current->x - first->x);
    drawPositionY = positionY;
    int32_t dx = current->x - first->x;
    int32_t dy = 0;
    const auto horizontalArm = [&] {
        const int32_t length = dx < 0 ? -dx : dx;
        const int32_t radius = stickRadius;
        if (length > radius) {
            const float sign = positiveX ? 1.0f : -1.0f;
            dx = int32_t(sign * float(radius));
            amount = 1.0f;
        } else {
            const float offset = float(dx), extent = float(radius);
            const float fraction = offset / extent;
            amount = fraction > 0.0f ? fraction : -offset / extent;
        }
        angle = dx > 0 ? -1.5707964f : 1.5707964f;
    };
    if (mode == horizontalMode) {
        positiveX = dx > 0;
        positiveY = false;
        dy = 0;
        if (dx == 0) return;
        horizontalArm();
    } else {
        if (mode == verticalMode) dx = 0;
        dy = first->y - current->y;
        positiveX = dx > 0;
        positiveY = dy > 0;
        if (dy == 0) {
            if (dx == 0) return;
            horizontalArm();
        } else if (dx == 0) {
            const int32_t length = dy < 0 ? -dy : dy;
            const int32_t radius = stickRadius;
            if (length > radius) {
                const float sign = positiveY ? 1.0f : -1.0f;
                dy = int32_t(sign * float(radius));
                amount = 1.0f;
            } else {
                const float offset = float(dy), extent = float(radius);
                const float fraction = offset / extent;
                amount = fraction > 0.0f ? fraction : -offset / extent;
            }
            angle = dy > 0 ? 0.0f : 3.1415927f;
        } else {
            const float radius = float(stickRadius);
            const float offsetY = float(dy);
            float squares = offsetY * offsetY;
            const float offsetX = float(dx);
            squares += offsetX * offsetX;
            const float length = std::sqrt(squares);
            if (radius < length) {
                const float scale = radius / length;
                amount = 1.0f;
                dy = int32_t(offsetY * scale);
                dx = int32_t(offsetX * scale);
            } else {
                amount = length / radius;
            }
            angle = -std::atan2(float(dx), float(dy));
        }
    }
    if (mode == horizontalMode)
        events.raise(RetailAxisEvent(RetailControlEventId::leftRightMove, positiveX, amount));
    else if (mode == verticalMode)
        events.raise(RetailAxisEvent(RetailControlEventId::upDownMove, positiveY, amount));
    else
        events.raise(RetailStickEvent(RetailControlEventId::stickMove, angle, amount));
    handleX = float(dx);
    handleY = float(-dy);
    flags |= 2u;
}

void RetailAnalogStick::processTouchRelease()
{
    if (!(flags & 1u)) return;
    if (flags & 2u) {
        if (mode == horizontalMode)
            events.raise(RetailAxisEvent(RetailControlEventId::leftRightReleased, positiveX, amount));
        else if (mode == verticalMode)
            events.raise(RetailAxisEvent(RetailControlEventId::upDownReleased, positiveY, amount));
        else
            events.raise(RetailStickEvent(RetailControlEventId::stickReleased, angle, amount));
    }
    handleX = 0.0f;
    handleY = 0.0f;
    flags &= ~2u;
}

void RetailAnalogStick::draw2d(RetailHudDrawList& out) const
{
    drawWithKnob(*this, stickFrame, handleX, handleY, out);
}

// ================================================================ Wheel
RetailWheel::RetailWheel(const RetailSprite& sprite, int32_t frameIndex, TouchScreenBase& screen, RetailEventManager& events)
    : RetailHudElement(frameIndex, true), screen(screen), events(events)
{
    const auto& part = firstPart(sprite, frameIndex);
    const auto rect = moduleRect(sprite, part);
    const int32_t width = rect.width, height = rect.height;
    const float left = float(part.x - 30);
    const float top = float(part.y - 30);
    const float right = left + float(width + 30);
    touchRegion = {left, top, right, top + float(height + 30)};
    maximumDisplacement = 70;
    centerY = float(part.y + (height >> 1));
    centerX = float(part.x + int32_t(maximumDisplacement));
}

void RetailWheel::update(double)
{
    if (!(flags & 1u)) return;
    const int32_t id = initiatedIn(screen, touchRegion);
    if (id != -1)
        processTouch(id);
    else
        processTouchRelease();
}

void RetailWheel::processTouchRelease()
{
    if (!(flags & 1u)) return;
    if (flags & 2u) events.raise(RetailAxisEvent(RetailControlEventId::wheelReleased, positiveDirection, displacement));
    flags &= ~2u;
}

void RetailWheel::processTouch(int32_t id)
{
    if (!(flags & 1u)) return;
    const Point2D<short>* touch = screen.getTouchPoint(id);
    if (!touch) {  // printf("Wheel::processTouch: received invalid touchID: %i\n")
        if (retailControlInvalidTouch) retailControlInvalidTouch(id);
        return;
    }
    const Point2D<short> movement = screen.getTouchDisplacement(id);
    if (!(flags & 2u)) {
        if (std::abs(int32_t(movement.x)) > 1 && std::abs(int32_t(movement.y)) > 1) return;
        if (movement.x == 0 && movement.y == 0) return;
    }
    const Point2D<short>* firstTouch = screen.getFirstTouchPoint(id);
    if (!firstTouch) return;
    int32_t distance = touch->x - firstTouch->x;
    if (!distance) return;
    if (distance > 0) {
        positiveDirection = true;
    } else {
        positiveDirection = false;
        distance = -distance;
    }
    displacement = float(distance) / float(maximumDisplacement);
    if (displacement > 1.0f) displacement = 1.0f;
    events.raise(RetailAxisEvent(RetailControlEventId::wheelTurn, positiveDirection, displacement));
    flags |= 2u;
}

void RetailWheel::draw2d(const RetailSprite& sprite, RetailHudDrawList& out) const
{
    if (!(flags & 1u)) return;
    if (!(flags & 2u)) {
        RetailHudElement::draw2d(out); // HudElement::draw2d 0x3288a1
        return;
    }
    // Application::GetInstance()->+0x24 vt+0x18 (0x32cd1a..0x32cd24): the video driver is fetched and not read.
    // 0x32cd26..0x32cd34: the angle is +0x3c with its sign bit flipped when +0x38 is clear.
    const float angle = positiveDirection ? displacement : -displacement;
    // The rotation centre: ldrsh module width / height (asrs #1) plus the ldrsh part x / y (0x32cd56..0x32cd76).
    const auto& part = firstPart(sprite, frame);
    const auto rect = moduleRect(sprite, part);
    const float centerX = float((rect.width >> 1) + part.x);
    const float centerY = float((rect.height >> 1) + part.y);
    // irr::core::CMatrix4<float>::setRotationRadians((0, 0, angle)) 0x22f259 on an identity matrix, then
    // (0x32cdb6..0x32ce66) (-cx, -cy, 0) rotated by the matrix plus (cx, cy, 0) is the translation.
    const auto m = retailHudRotationAbout(angle, centerX, centerY);
    // Stored in s_global_transform (definitelyIdentityMatrix false), PaintFrame(frame, 0, 0, 0) 0x34a0f1, then the
    // identity is stored back (0x32ce92..0x32ceb6; into the application's statics by RetailHud::draw(frame,
    // spriteGlobals), OG-337). As for TargetMarker::draw, a matrix equal to the identity draws untransformed.
    const bool identity = m == RetailSpriteGlobals::identity;
    RetailHudCommand command;
    command.frame = frame;
    command.transformed = !identity;
    if (!identity) command.transform = m;
    out.push_back(command);
}

// ================================================================ VirtualButton / ToggleButton input (OG-309)
// The button bodies are retail_hud.cpp RetailHudVirtualButton / RetailHudToggleButton; this is their input.
int32_t RetailControlHudInput::touchInitiatedIn(const std::array<float, 4>& region) { return initiatedIn(screen, region); }
int32_t RetailControlHudInput::touchIn(const std::array<float, 4>& region) { return touchedIn(screen, region); }
int32_t RetailControlHudInput::swipeDirection(int32_t id) { return int32_t(screen.getSwipeDirection(id)); }
void RetailControlHudInput::clearTouchPoint(int32_t id) { screen.clearTouchPoint(id); }

void RetailControlHudInput::raiseVirtualButton(int32_t action, int32_t buttonType)
{
    events.raise(RetailVirtualButtonEvent(action, buttonType));
}

uint32_t RetailControlHudInput::soundFlags()
{
    throw RetailControlError("SoundManager +0x38 (SoundManager::getInstance 0x2d40cd): no SoundManager is bound to "
                             "this RetailControlHudInput.");
}
int32_t RetailControlHudInput::radioStation()
{
    throw RetailControlError("SoundManager +0x34 (SoundManager::getInstance 0x2d40cd): no SoundManager is bound to "
                             "this RetailControlHudInput.");
}
void RetailControlHudInput::lastRadioStation()
{
    throw RetailControlError("SoundManager::lastRadioStation 0x353a35: no SoundManager is bound to this "
                             "RetailControlHudInput.");
}
void RetailControlHudInput::nextRadioStation()
{
    throw RetailControlError("SoundManager::nextRadioStation 0x353a55: no SoundManager is bound to this "
                             "RetailControlHudInput.");
}

std::string RetailControlHudInput::formatAmount(int32_t, bool, bool)
{
    throw RetailControlError("StringManager::formatAmount 0x34b3c5 (Cash::drawCash 0x327a71): no Application +0x44 "
                             "StringManager is bound to this RetailControlHudInput.");
}

std::vector<int32_t> RetailControlHudInput::touchIds() { return RetailControlHudScreen(screen).touchIds(); }

// ================================================================ SlideControl
RetailSlideControl::RetailSlideControl(const RetailSprite& sprite, int32_t trackFrame, int32_t handle, Mode slideMode,
                                       TouchScreenBase& screen, RetailEventManager& events)
    : RetailHudElement(trackFrame, true), mode(slideMode), handleFrame(handle), screen(screen), events(events)
{
    const auto& track = firstPart(sprite, trackFrame);
    const auto trackRect = moduleRect(sprite, track);
    const int32_t trackWidth = trackRect.width, trackHeight = trackRect.height;
    const auto& knob = firstPart(sprite, handleFrame);
    const auto knobRect = moduleRect(sprite, knob);
    const int32_t knobWidth = knobRect.width, knobHeight = knobRect.height;
    knobCenterY = float((knobHeight >> 1) + knob.y);
    knobCenterX = float((knobWidth >> 1) + knob.x);
    if (mode == horizontal) {
        firstRelative = true;
        const int32_t halfHeightDifference = (trackHeight - knobHeight) >> 1;
        minimumX = knob.x - track.x - halfHeightDifference;
        maximumX = track.x + trackWidth - knob.x - knobWidth - halfHeightDifference;
        const float left = float(track.x);
        const float top = float(track.y - 20);
        const float right = left + float(trackWidth);
        touchRegion = {left, top, right, top + float((trackHeight + 20) << 1)};
    } else {
        firstRelative = false;
        const int32_t halfWidthDifference = (trackWidth - knobWidth) >> 1;
        minimumY = knob.y - track.y - halfWidthDifference;
        maximumY = track.y + trackHeight - knob.y - knobHeight - halfWidthDifference;
        const float left = float(track.x - 16);
        const float top = float(track.y);
        const float right = left + float((trackWidth + 16) << 1);
        touchRegion = {left, top, right, top + float(int16_t(trackHeight))};
    }
}

void RetailSlideControl::reset()
{
    flags &= ~2u;
    amount = 0.0f;
    knobX = 0.0f;
    knobY = 0.0f;
}

void RetailSlideControl::draw2d(RetailHudDrawList& out) const
{
    drawWithKnob(*this, handleFrame, knobX, knobY, out);
}

// ================================================================ CHudManager control slots (OG-328)
RetailHudElement* RetailControlHudDrawables::controlElement(uint16_t slot) const
{
    switch (slot) {
    case hudAnalogStick: return &stick;
    case hudWheel: return &wheel;
    case hudSlide80: return &slide80;
    case hudSlide84: return &slide84;
    default: return nullptr;
    }
}

void RetailControlHudDrawables::draw2d(uint16_t slot, const RetailSprite& sprite, RetailHudDrawList& out) const
{
    switch (slot) {
    case hudAnalogStick: stick.draw2d(out); return;
    case hudWheel: wheel.draw2d(sprite, out); return;
    case hudSlide80: slide80.draw2d(out); return;
    case hudSlide84: slide84.draw2d(out); return;
    default:
        throw RetailControlError("CHudManager +" + std::to_string(slot) +
                                 " is not an AnalogStick, Wheel or SlideControl slot.");
    }
}

void RetailSlideControl::update(double)
{
    if (!(flags & 1u)) return;
    const int32_t id = initiatedIn(screen, touchRegion);
    if (id != -1)
        processTouch(id);
    else
        processTouchRelease();
}

void RetailSlideControl::processTouchRelease()
{
    if (!(flags & 1u)) return;
    if (flags & 2u) {
        if (mode == horizontal)
            events.raise(RetailAxisEvent(RetailControlEventId::leftRightReleased, positiveX, amount));
        else
            events.raise(RetailAxisEvent(RetailControlEventId::upDownReleased, positiveY, amount));
    }
    knobX = 0.0f;
    knobY = 0.0f;
    flags &= ~2u;
}

void RetailSlideControl::processTouch(int32_t id)
{
    if (!(flags & 1u)) return;
    const Point2D<short>* current = screen.getTouchPoint(id);
    if (!current) {  // printf("SlideControl::processTouch: received invalid touchID: %i\n")
        if (retailControlInvalidTouch) retailControlInvalidTouch(id);
        return;
    }
    const Point2D<short>* first = screen.getFirstTouchPoint(id);
    int32_t x, y;
    if (firstRelative) {
        x = current->x - first->x;
        y = current->y - first->y;
    } else {
        x = int32_t(float(current->x) - knobCenterX);
        y = int32_t(float(current->y) - knobCenterY);
    }
    if (mode == horizontal) y = 0;
    if (mode == vertical || !x) {
        if (!y) return;
        x = 0;
    }
    float xOffset, yOffset;
    if (mode == horizontal) {
        if (x < 0) {
            positiveX = false;
            const int32_t negX = -x;
            const int32_t limit = minimumX;
            if (negX > limit) {
                amount = 1.0f;
                xOffset = float(-limit);
                yOffset = float(y);
            } else {
                xOffset = float(x);
                const float extent = float(limit);
                const float fraction = xOffset / extent;
                amount = fraction > 0.0f ? fraction : -xOffset / extent;
                yOffset = float(y);
            }
        } else {
            positiveX = true;
            if (x > maximumX) {
                amount = 1.0f;
                xOffset = float(maximumX);
                yOffset = float(y);
            } else {
                const float offset = float(x);
                const float extent = float(maximumX);
                const float fraction = offset / extent;
                amount = fraction > 0.0f ? fraction : -offset / extent;
                xOffset = offset;
                yOffset = float(y);
            }
        }
    } else if (y < 0) {
        positiveY = true;
        const int32_t negY = -y;
        const int32_t limit = minimumY;
        if (negY > limit) {
            amount = 1.0f;
            xOffset = float(x);
            yOffset = float(-limit);
        } else {
            amount = float(negY) / float(limit);
            xOffset = float(x);
            yOffset = float(y);
        }
    } else {
        const int32_t limit = maximumY;
        positiveY = false;
        if (y > limit) {
            amount = 1.0f;
            xOffset = float(x);
            yOffset = float(limit);
        } else {
            yOffset = float(y);
            amount = yOffset / float(limit);
            xOffset = float(x);
        }
    }
    if (mode == horizontal)
        events.raise(RetailAxisEvent(RetailControlEventId::leftRightMove, positiveX, amount));
    else
        events.raise(RetailAxisEvent(RetailControlEventId::upDownMove, positiveY, amount));
    knobX = xOffset;
    knobY = yOffset;
    flags |= 2u;
}

// ================================================================ COnFootControlHandler
RetailOnFootControlHandler::RetailOnFootControlHandler(RetailControlManager& owner) : manager(owner) { init(); }

void RetailOnFootControlHandler::init()
{
    stickEnabled = true;
    stickMoved = false;
    attackState = 0;
}

void RetailOnFootControlHandler::activate()
{
    for (const int32_t id : {7, 8, 13, 0}) manager.events.attach(id, this);
}

void RetailOnFootControlHandler::deactivate()
{
    for (const int32_t id : {7, 8, 13, 0}) manager.events.detach(id, this);
}

void RetailOnFootControlHandler::releaseKeyboardKeys()
{
    for (int32_t i = 0; i < 4; ++i) manager.host.setMovementKey(i, false);
}

void RetailOnFootControlHandler::handleWeaponSwitched() { manager.host.switchWeapon(false); }
void RetailOnFootControlHandler::handleEnterCarPressed() { manager.host.initDriving(true); }

void RetailOnFootControlHandler::handleEnterShopPressed()
{
    if (manager.host.hasClosestShop()) manager.host.triggerClosestShop();
}

void RetailOnFootControlHandler::handleLockPressed()
{
    if (manager.host.playerTargetLocked()) manager.combatTimestamp = 0;  // resetCombatTimestamp
    manager.host.toggleLock();
}

void RetailOnFootControlHandler::handleStickReleased(bool fast)
{
    manager.host.stopMoving(fast);
    if (manager.host.playerCombatMode()) manager.host.resumeAttacking();
    stickMoved = false;
}

void RetailOnFootControlHandler::handleStickMove(const RetailStickEvent& event)
{
    if (event.magnitude > 0.0f) {
        manager.host.move(event.direction, event.magnitude);
        stickMoved = true;
        manager.meleeReleaseTime = 0;  // resetStickState
    }
}

void RetailOnFootControlHandler::handleAttackReleased()
{
    attackState = 0;
    manager.combatTimestamp = manager.host.realTime();
    if (manager.host.playerWeaponType() == 0) {
        if (manager.meleePressRaised && manager.meleeCombo == 1) {
            manager.meleePressRaised = false;
            manager.meleeCombo = 0;
        }
        manager.meleeReleaseTime = manager.combatTimestamp;
    } else {
        manager.attackReleaseTime = manager.combatTimestamp;
    }
}

void RetailOnFootControlHandler::handleAttackHeld()
{
    attackState = 2;
    if (manager.host.playerWeaponType() == 0) return;
    manager.combatTimestamp = manager.host.realTime();
    if (manager.combatTimestamp >= manager.attackPressTimestamp + 500u) manager.attackHeldLong = true;
    if (stickEnabled) {
        handleStickReleased(true);
        stickEnabled = false;
        manager.host.attack(true);
    } else {
        manager.host.attack(false);
    }
}

void RetailOnFootControlHandler::handleAttackPressed()
{
    attackState = 1;
    if (manager.host.currentWeaponType() != 0) {
        manager.attackReleaseTime = 0;
        manager.attackHeldLong = false;
        manager.attackPressTimestamp = manager.combatTimestamp;
    } else if ((manager.host.playerFlags240() & 0x10000000u) && !manager.meleePressRaised) {
        manager.meleeCombo = 1;
    }
    manager.combatTimestamp = manager.host.realTime();
    handleStickReleased(true);
    manager.host.attack(!manager.meleeRecent || stickMoved);
    stickEnabled = false;
    manager.enterCombat();
}

void RetailOnFootControlHandler::onKeyboardEvent(const RetailKeyboardEvent& keyboard)
{
    auto& host = manager.host;
    if (!host.playerExists()) return;
    const int32_t key = keyboard.key;
    if (keyboard.pressed) {
        switch (key) {
        case 37: case 'A': host.setMovementKey(1, stickEnabled); break;
        case 38: case 'W': host.setMovementKey(0, stickEnabled); break;
        case 39: case 'D': host.setMovementKey(3, stickEnabled); break;
        case 40: case 'S': host.setMovementKey(2, stickEnabled); break;
        case 'F':
            if (attackState == 0)
                handleAttackPressed();
            else
                handleAttackHeld();
            break;
        case 125: case 'L': case '2': case 'P': case 'T': case 'U': case 'V': case 'Y': case 'X': case 122: case 'Z':
        case 126: case 128: case 133: case 134: case '0': case '1': case 'B': case 'C': case 'G': case '6': case '7':
        case '5': case '8': case '9': case '4': case '3': case 'H': case 'J': case 'M':
            host.debugKey(RetailControlHandlerKind::onFoot, key, true);
            break;
        }
    } else {
        switch (key) {
        case 'G': case 'J': case 'H': case 'Y':
            host.debugKey(RetailControlHandlerKind::onFoot, key, false);
            break;
        case 'F': handleAttackReleased(); break;
        case 37: case 'A': host.setMovementKey(1, false); host.stopMoving(false); break;
        case 38: case 'W': host.setMovementKey(0, false); host.stopMoving(false); break;
        case 39: case 'D': host.setMovementKey(3, false); host.stopMoving(false); break;
        case 40: case 'S': host.setMovementKey(2, false); host.stopMoving(false); break;
        }
    }
}

namespace {
// The locked/cinematic branch shared by the on-foot and driving handlers.
void lockedButton(RetailControlHost& host, const RetailEvent& event)
{
    if (event.eventId() != RetailControlEventId::virtualButton) return;
    const auto& button = static_cast<const RetailVirtualButtonEvent&>(event);
    if (button.buttonType == RetailButtonType::skip && button.action == RetailVirtualButtonEvent::released) host.skipCutscene();
}
}

void RetailOnFootControlHandler::onEvent(const RetailEvent& event, RetailEventManager&)
{
    auto& host = manager.host;
    if (manager.isLocked() || host.inCinematic()) {
        lockedButton(host, event);
        return;
    }
    switch (event.eventId()) {
    case RetailControlEventId::keyboard:
        onKeyboardEvent(static_cast<const RetailKeyboardEvent&>(event));
        break;
    case RetailControlEventId::stickMove:
        if (stickEnabled) handleStickMove(static_cast<const RetailStickEvent&>(event));
        break;
    case RetailControlEventId::stickReleased:
        if (stickEnabled) handleStickReleased(false);
        break;
    case RetailControlEventId::virtualButton: {
        const auto& button = static_cast<const RetailVirtualButtonEvent&>(event);
        switch (button.buttonType) {
        case RetailButtonType::attack:
            switch (button.action) {
            case RetailVirtualButtonEvent::pressed: {
                const int32_t weapon = host.currentWeaponType();
                if (weapon == 8 || weapon == 9) {
                    manager.lock();
                    manager.enterSniping(true);
                } else {
                    handleAttackPressed();
                }
                break;
            }
            case RetailVirtualButtonEvent::held: handleAttackHeld(); break;
            case RetailVirtualButtonEvent::released:
            case RetailVirtualButtonEvent::canceled: handleAttackReleased(); break;
            }
            break;
        case RetailButtonType::lock:
            if (button.action == RetailVirtualButtonEvent::pressed) handleLockPressed();
            break;
        case RetailButtonType::car:
            if (button.action == RetailVirtualButtonEvent::released) handleEnterCarPressed();
            break;
        case RetailButtonType::shop:
            if (button.action == RetailVirtualButtonEvent::released) handleEnterShopPressed();
            break;
        case RetailButtonType::weapon:
            if (button.action == RetailVirtualButtonEvent::released) handleWeaponSwitched();
            break;
        case RetailButtonType::pause:
            if (button.action == RetailVirtualButtonEvent::released) {
                host.pauseAllSounds();
                host.pushInGameMenu();
            }
            break;
        }
        break;
    }
    }
}

// ================================================================ CDrivingControlHandler
RetailDrivingControlHandler::RetailDrivingControlHandler(RetailDrivingControls& owner) : manager(owner) { init(); }

void RetailDrivingControlHandler::init()
{
    vehicle = 0;
    accelerometer = false;
    filter = {};
    unknown17 = true;
    cameraSetting = -1;
}

void RetailDrivingControlHandler::activate()
{
    vehicle = manager.drivingHost().playerVehicle();
    for (const int32_t id : {9, 11, 14, 13, 0, 6}) manager.drivingEvents().attach(id, this);
}

void RetailDrivingControlHandler::deactivate()
{
    for (const int32_t id : {9, 11, 14, 13, 0, 6}) manager.drivingEvents().detach(id, this);
}

void RetailDrivingControlHandler::releaseKeyboardKeys()
{
    if (vehicle) {
        manager.drivingHost().setVehicleControl(vehicle, 0, 0.0f);
        manager.drivingHost().setVehicleControl(vehicle, 1, 0.0f);
    }
}

void RetailDrivingControlHandler::disableAccelerometer()
{
    accelerometer = false;
    releaseKeyboardKeys();
    if (vehicle) manager.drivingHost().setVehicleControl(vehicle, 2, 0.0f);
    manager.drivingHost().cameraUpdateUpVector(0.0f);
}

RetailControlObject RetailDrivingControlHandler::requireVehicle() const
{
    // The original dereferences CDrivingControlHandler::vehicle (+8) without a test.
    if (!vehicle) throw RetailControlError("CDrivingControlHandler: NULL vehicle");
    return vehicle;
}

void RetailDrivingControlHandler::onEvent(const RetailEvent& event, RetailEventManager&)
{
    auto& host = manager.drivingHost();
    if (manager.isLocked() || host.inCinematic() || host.raceStarting()) {
        lockedButton(host, event);
        return;
    }
    switch (event.eventId()) {
    case RetailControlEventId::accelerometer:
        if (accelerometer) {
            const auto& accel = static_cast<const RetailAccelerometerEvent&>(event);
            const float x = accel.x, y = accel.y, z = accel.z;
            const RetailControlObject car = requireVehicle();
            float steer = (std::fabs(x) - 0.05f) * (1.0f / 0.95f) * 3.0f;
            if (steer > 1.0f) steer = 1.0f;
            if (host.orientation() == 1) steer = -steer;
            if (x > 0.05f)
                host.setVehicleControl(car, 2, steer);
            else if (x < -0.05f)
                host.setVehicleControl(car, 2, -steer);
            else
                host.setVehicleControl(car, 2, 0.0f);
            const float currentX = x * 0.3f, currentY = y * 0.3f, currentZ = z * 0.3f;
            const float previousX = 0.7f * filter[0], previousY = 0.7f * filter[1], previousZ = 0.7f * filter[2];
            const float gravityZ = currentZ + previousZ;
            filter[0] = currentX + previousX;
            filter[1] = currentY + previousY;
            filter[2] = gravityZ;
            const float gravityX = filter[0], gravityY = filter[1];
            filter[3] = x - gravityX;
            filter[4] = y - gravityY;
            filter[5] = z - gravityZ;
            float tiltAngle = std::atan2(gravityX, std::sqrt(gravityY * gravityY + gravityZ * gravityZ));
            if (host.orientation() == 1) tiltAngle = -tiltAngle;
            const float tilt = tiltAngle * 0.5f;
            host.cameraUpdateUpVector(-tilt);
        }
        break;
    case RetailControlEventId::keyboard: {
        const auto& keyboard = static_cast<const RetailKeyboardEvent&>(event);
        const int32_t key = keyboard.key;
        if (!keyboard.pressed) {
            switch (key) {
            case 37: case 'A': {
                const auto car = requireVehicle();
                host.setVehicleControl(car, 2, 0.0f);
                host.setVehicleControl(car, 1, -0.5f);
                break;
            }
            case 38: case 'W': host.setVehicleControl(requireVehicle(), 1, 0.0f); break;
            case 39: case 'D': {
                const auto car = requireVehicle();
                host.setVehicleControl(car, 2, 0.0f);
                host.setVehicleControl(car, 1, 0.5f);
                break;
            }
            case 40: case 'S': host.setVehicleControl(requireVehicle(), 0, -1.0f); break;
            case 131:  // F20: previous camera setting; settings 0 and 1 write the vehicle camera distance
                if (--cameraSetting < 0) cameraSetting = 4;
                if (cameraSetting == 0 || cameraSetting == 1) host.debugKey(RetailControlHandlerKind::driving, key, false);
                break;
            case 132:  // F21: next camera setting
                if (++cameraSetting > 4) cameraSetting = 0;
                if (cameraSetting == 0 || cameraSetting == 1) host.debugKey(RetailControlHandlerKind::driving, key, false);
                break;
            case 133: case 134:  // F22/F23: adjust the selected vehicle camera setting
                if (cameraSetting >= 0 && cameraSetting <= 4) host.debugKey(RetailControlHandlerKind::driving, key, false);
                break;
            case '1': case '2': case '3': case '4': case 'E': case 'I':
                host.debugKey(RetailControlHandlerKind::driving, key, false);
                break;
            }
        } else {
            switch (key) {
            case 37: case 'A': case 39: case 'D': host.setVehicleControl(requireVehicle(), 1, 0.0f); break;
            case 38: case 'W': case 40: case 'S': host.setVehicleControl(requireVehicle(), 0, 0.0f); break;
            }
        }
        break;
    }
    case RetailControlEventId::leftRightMove:
    case RetailControlEventId::wheelTurn: {
        const auto& stick = static_cast<const RetailAxisEvent&>(event);
        host.vehicleTurn(requireVehicle(), stick.positive, stick.amount);
        break;
    }
    case RetailControlEventId::upDownMove: {
        const auto& stick = static_cast<const RetailAxisEvent&>(event);
        if (stick.positive)
            host.vehicleAccelerate(requireVehicle(), stick.amount);
        else
            host.vehicleBrake(requireVehicle(), stick.amount);
        break;
    }
    case RetailControlEventId::virtualButton: {
        const auto& button = static_cast<const RetailVirtualButtonEvent&>(event);
        switch (button.buttonType) {
        case RetailButtonType::attack:
            // handleAttackPressed/Held shoot; handleAttackReleased is empty.
            if (button.action == RetailVirtualButtonEvent::pressed || button.action == RetailVirtualButtonEvent::held)
                host.vehicleShoot(requireVehicle());
            break;
        case RetailButtonType::car:
            if (button.action == RetailVirtualButtonEvent::released) {
                const auto car = requireVehicle();
                if (!host.vehicleExitBlocked(car)) {
                    if (host.vehicleCanExit(car, true)) {
                        host.cameraUpdateUpVector(0.0f);
                        host.stopDriving(6, true);
                    } else if (host.vehicleCanExit(car, false)) {
                        host.cameraUpdateUpVector(0.0f);
                        host.stopDriving(6, false);
                    } else {
                        host.exitVehicleToSidewalk(car);
                    }
                }
            }
            break;
        case RetailButtonType::accelerate: host.vehicleAccelerate(requireVehicle(), 1.0f); break;
        case RetailButtonType::brake: host.vehicleBrake(requireVehicle(), 1.0f); break;
        case RetailButtonType::weapon:
            if (button.action == RetailVirtualButtonEvent::released) host.switchWeapon(false);
            break;
        case RetailButtonType::pause:
            if (button.action == RetailVirtualButtonEvent::released) {
                host.pauseAllSounds();
                host.pushInGameMenu();
            }
            break;
        case RetailButtonType::radioToggle:
            if (button.action == RetailVirtualButtonEvent::released) {
                if (host.radioToggleToggled()) {
                    host.playRadio(-1);
                    host.setVehicleRadioOn(host.playerVehicle(), true);
                } else {
                    host.stopRadio();
                    host.setVehicleRadioOn(host.playerVehicle(), false);
                }
            }
            break;
        case RetailButtonType::nextStation:
            if (button.action == RetailVirtualButtonEvent::pressed) host.nextRadioStation();
            break;
        }
        break;
    }
    }
}

// ================================================================ SniperControlHandler
RetailSniperControlHandler::RetailSniperControlHandler(RetailSnipingControls& owner) : manager(owner) { init(); }

void RetailSniperControlHandler::activate()
{
    for (const int32_t id : {7, 8, 13, 0}) manager.snipingEvents().attach(id, this);
}

void RetailSniperControlHandler::deactivate()
{
    for (const int32_t id : {7, 8, 13, 0}) manager.snipingEvents().detach(id, this);
}

void RetailSniperControlHandler::handleExitSightReleased() { manager.exitSniping(true); }

void RetailSniperControlHandler::handleAttackReleased()
{
    attackState = 0;
    manager.setCombatTimestamp(manager.snipingHost().realTime());
}

void RetailSniperControlHandler::handleAttackHeld()
{
    attackState = 2;
    manager.setCombatTimestamp(manager.snipingHost().realTime());
    manager.snipingHost().attack(false);
}

void RetailSniperControlHandler::handleAttackPressed()
{
    attackState = 1;
    manager.setCombatTimestamp(manager.snipingHost().realTime());
    manager.snipingHost().attack(false);
    manager.enterCombat();
}

void RetailSniperControlHandler::onEvent(const RetailEvent& event, RetailEventManager&)
{
    if (manager.isLocked()) return;
    switch (event.eventId()) {
    case RetailControlEventId::keyboard:
        onKeyboardEvent(static_cast<const RetailKeyboardEvent&>(event));
        break;
    case RetailControlEventId::virtualButton: {
        const auto& button = static_cast<const RetailVirtualButtonEvent&>(event);
        if (button.buttonType == RetailButtonType::attack) {
            switch (button.action) {
            case RetailVirtualButtonEvent::pressed: handleAttackPressed(); break;
            case RetailVirtualButtonEvent::held: handleAttackHeld(); break;
            case RetailVirtualButtonEvent::released: handleAttackReleased(); break;
            }
        } else if (button.buttonType == RetailButtonType::exitSight && button.action == RetailVirtualButtonEvent::released) {
            handleExitSightReleased();
        }
        break;
    }
    }
    // Events 7 and 8 reach handleStickMove / handleStickReleased, which are empty.
}

void RetailSniperControlHandler::onKeyboardEvent(const RetailKeyboardEvent& keyboard)
{
    auto& host = manager.snipingHost();
    const int32_t key = keyboard.key;
    if (keyboard.pressed) {
        switch (key) {
        case 'Q': case 133:
            if (fov > 6) host.fpsZoom(fov--);
            break;
        case 'F':
            if (attackState == 1)
                handleAttackHeld();
            else
                handleAttackPressed();
            break;
        case 'E': case 134:
            if (fov < 50) host.fpsZoom(fov++);
            break;
        case '4': case '3':  // showMesh/Character::show, hideMesh/Character::hide
            host.debugKey(RetailControlHandlerKind::sniper, key, true);
            break;
        case '2': host.cameraEnterMode(0, RetailControlCameraTarget::player, 0.3f, 0); break;
        case '1': host.cameraEnterMode(4, RetailControlCameraTarget::player, 0.3f, 0); break;
        case 40: case 'S': host.fpsIncVerticalAngle(-1.0f); break;
        case 38: case 'W': host.fpsIncVerticalAngle(1.0f); break;
        case 37: case 'A': host.rotatePlayer(-0.0174532925199433f); break;
        case 39: case 'D': host.rotatePlayer(0.0174532925199433f); break;
        }
    } else if (key == 'F') {
        handleAttackReleased();
    }
}

// ================================================================ CControlManager
bool RetailControlManager::sniperTutorialShown = false;
bool RetailControlManager::cameraTutorialShown = false;

RetailControlManager::RetailControlManager(RetailControlHost& h, RetailEventManager& e)
    : host(h), events(e), onFootHandler(std::make_unique<RetailOnFootControlHandler>(*this)),
      drivingHandler(std::make_unique<RetailDrivingControlHandler>(*this)),
      sniperHandler(std::make_unique<RetailSniperControlHandler>(*this))
{
    init();
}

RetailControlManager::~RetailControlManager()
{
    onFootHandler.reset();
    drivingHandler.reset();
    sniperHandler.reset();
}

RetailControlHandlerKind RetailControlManager::active() const
{
    if (activeHandler == drivingHandler.get()) return RetailControlHandlerKind::driving;
    if (activeHandler == sniperHandler.get()) return RetailControlHandlerKind::sniper;
    return RetailControlHandlerKind::onFoot;
}

void RetailControlManager::init()
{
    onFootHandler->init();
    drivingHandler->init();
    sniperHandler->init();
    drivingHandler->deactivate();
    sniperHandler->deactivate();
    activeHandler = onFootHandler.get();
    activeHandler->activate();
}

void RetailControlManager::lock()
{
    if (activeHandler == onFootHandler.get()) onFootHandler->releaseKeyboardKeys();
    if (activeHandler == drivingHandler.get()) drivingHandler->releaseKeyboardKeys();
    locked = true;
}

void RetailControlManager::unlock()
{
    if (activeHandler == onFootHandler.get()) onFootHandler->stickEnabled = true;
    locked = false;
}

void RetailControlManager::exitCombat() { host.setPlayerCombatMode(false); }

void RetailControlManager::enterCombat()
{
    const uint32_t now = host.realTime();
    if (now >= combatTimestamp + 5000u) combatTimestamp = now;
    host.setPlayerCombatMode(true);
}

// OG-504: CControlManager::exitSniping 0x32d45d (RetailSnipingControls, the one implementation).
void RetailSnipingControls::exitSniping(bool restoreCamera)
{
    if (!snipingActive()) return;
    auto& host = snipingHost();
    lock();
    host.hudWalking();
    host.goFromCombatToIdle();
    if (restoreCamera) host.cameraEnterMode(0, RetailControlCameraTarget::player, 0.3f, 0);
    switchToOnFoot();
    unlock();
}

void RetailControlManager::switchToSniper()
{
    activeHandler->deactivate();
    activeHandler = sniperHandler.get();
    activeHandler->activate();
}

void RetailControlManager::switchToOnFoot()
{
    activeHandler->deactivate();
    activeHandler = onFootHandler.get();
    activeHandler->activate();
}

void RetailControlManager::exitCar(bool restoreCamera)
{
    host.hudWalking();
    activeHandler->deactivate();
    host.minimapFollow(RetailControlCameraTarget::player);
    if (restoreCamera) host.cameraEnterMode(0, RetailControlCameraTarget::player, 0.3f, 0);
    activeHandler = onFootHandler.get();
    activeHandler->activate();
}

void RetailControlManager::enterCar(bool changeCamera)
{
    activeHandler->deactivate();
    host.startDriving();
    const RetailControlObject vehicle = host.playerVehicle();
    if (!vehicle) throw RetailControlError("CControlManager::enterCar: NULL vehicle");
    host.setRadioToggle(host.vehicleRadioOn(vehicle));
    host.hudDriving();
    host.playerVehicle();  // getVehicle for MiniMap::setFollowedObject
    host.minimapFollow(RetailControlCameraTarget::vehicle);
    if (changeCamera) {
        host.playerVehicle();
        host.cameraEnterMode(2, RetailControlCameraTarget::vehicle, 0.1f, 0);
    }
    activeHandler = drivingHandler.get();
    activeHandler->activate();
}

// OG-504: CControlManager::enterSniping 0x32d299 (RetailSnipingControls, the one implementation). The tutorial flags are
// CControlManager's statics (RetailControlManager::sniperTutorialShown / cameraTutorialShown) whoever owns the call.
void RetailSnipingControls::enterSniping(bool changeCamera)
{
    auto& host = snipingHost();
    host.hudSniping();
    host.goToCombatIdle();
    if (changeCamera) host.cameraEnterMode(4, RetailControlCameraTarget::player, 0.3f, 0);
    switchToSniper();
    if (!host.tutorialsEnabled()) return;
    bool* shown;
    int32_t tutorialId;
    const int32_t weapon = host.currentWeaponType();
    if (weapon == 8) {
        shown = &RetailControlManager::sniperTutorialShown;
        tutorialId = 12422;
    } else if (weapon == 9) {
        shown = &RetailControlManager::cameraTutorialShown;
        tutorialId = 12424;
    } else {
        return;
    }
    if (!*shown) {
        *shown = true;
        host.setTutorialIds(tutorialId, 12423);
        if (host.menuDepth() > 0) host.popAllMenus(false);
        host.pushMenu("Tutorial", true);
    }
}

// OG-504: CControlManager::update 0x32d72d's sniper exit (RetailSnipingControls, the one implementation).
void RetailSnipingControls::updateSniping()
{
    if (!snipingActive()) return;
    auto& host = snipingHost();
    const uint32_t flags = host.playerFlags240();
    if ((flags & 0x4000u) || (flags & 0x2000u) || host.playerHealth() <= 0 || host.playerIsDown())
        exitSniping(!host.inCinematic());
}

void RetailControlManager::update()
{
    if (host.inCinematic()) return;
    updateSniping();
    const uint32_t now = host.realTime();
    if (activeHandler != onFootHandler.get()) return;
    if (!host.playerTargetLocked() && host.playerCombatMode() && now >= combatTimestamp + 5000u) {
        exitCombat();
        host.goFromCombatToIdle();
    }
    const int32_t weapon = host.playerWeaponType();
    if (weapon == 0) {
        meleeRecent = now <= meleeReleaseTime + 500u;
        if (host.playerFlags240() & 0x10000000u) return;
        if (!meleeCombo) {
            onFootHandler->stickEnabled = true;
            return;
        }
        if (meleePressRaised) {
            events.raise(RetailVirtualButtonEvent(RetailVirtualButtonEvent::released, 0));
            return;
        }
        meleePressRaised = true;
        events.raise(RetailVirtualButtonEvent(RetailVirtualButtonEvent::pressed, 0));
    } else if (attackReleaseTime) {
        if (now >= attackReleaseTime + 250u || attackHeldLong) {
            onFootHandler->stickEnabled = true;
            attackReleaseTime = 0;
        }
    }
}

// ================================================================ CHudManager::update bindings
int32_t RetailControlHudScreen::touchInitiatedIn(const std::array<float, 4>& region) { return initiatedIn(screen, region); }
int32_t RetailControlHudScreen::touchIn(const std::array<float, 4>& region) { return touchedIn(screen, region); }

std::vector<int32_t> RetailControlHudScreen::touchIds()
{
    const TouchIDList list = screen.getTouchIDList();
    std::vector<int32_t> ids;
    for (unsigned i = 0; i < list.count; ++i) ids.push_back(int32_t(list.ids[i]));
    return ids;
}

void RetailControlCameraReceiver::processTouch(int32_t id)
{
    RetailCameraTouchInput input;
    input.id = id;
    input.menuConsumedCursors = inputs.menuConsumedCursors;
    input.inCinematic = inputs.inCinematic;
    input.realTime = inputs.realTime;
    if (id >= 0 && id < 8) {
        const Point2D<short> displacement = screen.getTouchDisplacement(id);
        input.displacementX = displacement.x;
        input.displacementY = displacement.y;
        if (const Point2D<short>* point = screen.getTouchPoint(id)) input.touchPoint = RetailCameraTouchPoint{point->x, point->y};
    }
    camera.processTouch(input);
}

void RetailControlCameraReceiver::processTouchRelease()
{
    lastRelease = camera.processTouchRelease({inputs.menuConsumedCursors, inputs.inCinematic, inputs.realTime});
    releasePoint = {int16_t(camera.touchPoint[0]), int16_t(camera.touchPoint[1])};
}

// ================================================================ Win32 platform adaptation
bool operator==(const RetailControlTouchOp& a, const RetailControlTouchOp& b)
{
    return a.kind == b.kind && a.externalId == b.externalId && a.x == b.x && a.y == b.y;
}

namespace {
std::array<float, 2> regionCenter(const std::array<float, 4>& region)
{
    return {(region[0] + region[2]) * 0.5f, (region[1] + region[3]) * 0.5f};
}
}

RetailControlTarget retailControlTarget(const RetailHudVirtualButton& button)
{
    RetailControlTarget target;
    target.kind = RetailControlTarget::button;
    target.buttonType = button.buttonType;
    target.visible = button.isVisible();
    target.region = button.touchRegion;
    target.origin = regionCenter(button.touchRegion);
    return target;
}

RetailControlTarget retailControlTarget(const RetailAnalogStick& stick)
{
    RetailControlTarget target;
    target.kind = RetailControlTarget::stick;
    target.visible = stick.isVisible();
    target.region = stick.touchRegion;
    target.origin = regionCenter(stick.touchRegion);
    target.reach = {float(stick.stickRadius), float(stick.stickRadius)};
    return target;
}

RetailControlTarget retailControlTarget(const RetailWheel& wheel)
{
    RetailControlTarget target;
    target.kind = RetailControlTarget::wheel;
    target.visible = wheel.isVisible();
    target.region = wheel.touchRegion;
    target.origin = regionCenter(wheel.touchRegion);
    target.reach = {float(wheel.maximumDisplacement), 0};
    return target;
}

RetailControlTarget retailControlTarget(const RetailSlideControl& slide)
{
    RetailControlTarget target;
    target.visible = slide.isVisible();
    target.region = slide.touchRegion;
    if (slide.mode == RetailSlideControl::horizontal) {
        target.kind = RetailControlTarget::slideHorizontal;
        target.origin = regionCenter(slide.touchRegion);
        target.reach = {float(std::max(slide.minimumX, slide.maximumX)), 0};
    } else {
        // Vertical slides measure from the knob centre: up to minimumY accelerates fully,
        // down to maximumY brakes fully.
        target.kind = RetailControlTarget::slideVertical;
        target.origin = {slide.knobCenterX, slide.knobCenterY};
        target.reach = {float(slide.minimumY), float(slide.maximumY)};
    }
    return target;
}

RetailControlTarget retailControlTarget(const RetailHudRadio& radio)
{
    RetailControlTarget target;
    target.kind = RetailControlTarget::swipe;
    // Radio::processTouch 0x32a88d takes no swipe while the radio is off (+0x54 bit 0).
    target.visible = radio.isVisible() && !(radio.radioFlags & 1u);
    target.region = radio.touchRegion;
    target.origin = regionCenter(radio.touchRegion);
    target.reach = {20, 0}; // getSwipeDirection needs 12 pixels
    return target;
}

int16_t retailControlTouchCoordinate(int32_t client, int16_t bound, int32_t extent)
{
    if (client < 0) return -1;
    if (extent <= 0) return -1;
    return int16_t(std::clamp<int64_t>(int64_t(client) * bound / extent, -32768, 32767));
}

namespace {
// Win32 virtual-key codes (equal to Irrlicht EKEY_CODE).
constexpr uint32_t keyTab = 0x09, keyEnter = 0x0d, keyEscape = 0x1b, keySpace = 0x20, keyLeft = 0x25, keyUp = 0x26,
                   keyRight = 0x27, keyDown = 0x28, keyBracketLeft = 0xdb, keyBracketRight = 0xdd;
// XINPUT_GAMEPAD_* bits as keys (RetailControlInput::padBase + the bit's number).
constexpr uint32_t padKey(uint16_t bit)
{
    uint32_t number = 0;
    while (!(bit >> number & 1)) ++number;
    return 256 + number;
}
constexpr uint32_t padUp = padKey(0x0001), padLeft = padKey(0x0004), padRight = padKey(0x0008),
                   padRightThumb = padKey(0x0080), padLeftShoulder = padKey(0x0100), padRightShoulder = padKey(0x0200),
                   padA = padKey(0x1000), padB = padKey(0x2000), padX = padKey(0x4000), padY = padKey(0x8000);

// COnFootControlHandler's movementKeys order: W, A, S, D, each with its arrow key.
constexpr std::array<std::array<uint32_t, 2>, 4> movementKeys{{{'W', keyUp}, {'A', keyLeft}, {'S', keyDown}, {'D', keyRight}}};
// The keys SniperControlHandler::onKeyboardEvent 0x32f201 takes besides F (CONTROLS.md; F22 / F23 double Q and E).
constexpr std::array<uint32_t, 10> sightKeys{'Q', 'E', 'W', 'A', 'S', 'D', keyLeft, keyUp, keyRight, keyDown};
} // namespace

void RetailControlInput::key(uint32_t virtualKey, bool down)
{
    if (virtualKey >= keys.size()) return;
    auto& state = keys[virtualKey];
    if (down && state.repeats < 8) ++state.repeats;
    if (state.down == down) return;
    state.down = down;
    // A frame takes one change of a key. Of a burst of taps in one frame the first two are kept.
    if (++state.changes > 4) state.changes -= 2;
}

void RetailControlInput::gamepad(const Gamepad& state)
{
    pad = state;
    for (uint32_t bit = 0; bit < 16; ++bit)
        if (const bool down = (state.buttons >> bit & 1) != 0; keys[padBase + bit].down != down) key(padBase + bit, down);
}

void RetailControlInput::releaseAll()
{
    keys = {};
    pad = {};
    armed = {};
    doubleTap = 0;
    stations = 0;
    for (const auto role : {roleCar, roleAttack, roleWeapon, roleBack, roleRadio, roleConfirm})
        if (fingers[size_t(role)].down) fingers[size_t(role)].leaving = Finger::slideOff;
}

bool RetailControlInput::held(std::initializer_list<uint32_t> list) const
{
    return std::any_of(list.begin(), list.end(), [&](uint32_t key) { return keys[key].seen; });
}

bool RetailControlInput::pressed(std::initializer_list<uint32_t> list) const
{
    return std::any_of(list.begin(), list.end(), [&](uint32_t key) { return keys[key].pressed; });
}

bool RetailControlInput::confirming() const
{
    if (armed[roleConfirm] || fingers[roleConfirm].down) return true;
    const auto live = [&](uint32_t key) { return keys[key].seen || keys[key].changes; };
    return live(keyEnter) || live(keySpace) || live(padA);
}

template <class Predicate> const RetailControlTarget* RetailControlInput::find(const Frame& frame, Predicate predicate)
{
    for (const auto& target : frame.targets)
        if (target.visible && predicate(target)) return &target;
    return nullptr;
}

const RetailControlTarget* RetailControlInput::button(const Frame& frame, int32_t type)
{
    return find(frame, [&](const RetailControlTarget& target) {
        return target.kind == RetailControlTarget::button && target.buttonType == type;
    });
}

void RetailControlInput::lift(Finger& finger, Step& step)
{
    if (finger.down) step.touches.push_back({RetailControlTouchOp::ended, finger.id, finger.at[0], finger.at[1]});
    finger.down = false;
    finger.leaving = Finger::onButton;
}

// The game took the finger off the screen itself: TouchScreenBase::clear (ScriptManager::checkScreenPress and others).
bool RetailControlInput::lost(const Finger& finger, const Frame& frame) const
{
    return finger.down && frame.fingerDown && !frame.fingerDown(finger.id);
}

// The keys that go out as original EvKeyboard events, each only while the control it stands for is on the screen.
void RetailControlInput::keyboardEvents(const Frame& frame, Step& step, bool standStill)
{
    const bool onFoot = frame.handler == RetailControlHandlerKind::onFoot;
    const bool sight = frame.handler == RetailControlHandlerKind::sniper;
    const auto raise = [&](uint32_t key, bool down) { step.keyboard.emplace_back(0, int32_t(key), down); };

    if (onFoot && frame.play) {
        const bool stick = find(frame, [](const RetailControlTarget& t) { return t.kind == RetailControlTarget::stick; });
        for (size_t i = 0; i < movementKeys.size(); ++i) {
            const uint32_t key = movementKeys[i][0];
            // onKeyboardEvent 0x32e835 stores stickEnabled, false during an attack: the press is raised again in every
            // frame, as Win32's key repeat did, so walking goes on after a punch or a lock.
            if (stick && !standStill && held({key, movementKeys[i][1]})) {
                raise(key, true);
                moveSent[i] = true;
            } else if (std::exchange(moveSent[i], false)) {
                raise(key, false);
            }
        }
        // The handler never got the end of a walk that a lock or a sight cut off (an EvStickReleased or a key's release), so
        // the walk cycle still runs. With the direction let go since, a key's release ends it (PlayerTest::stopMoving).
        if (std::exchange(walkCut, false) && pad.leftX == 0 && pad.leftY == 0 &&
            std::none_of(moveSent.begin(), moveSent.end(), [](bool sent) { return sent; }))
            raise('W', false);
        movementCleared = false;
    } else if (std::any_of(moveSent.begin(), moveSent.end(), [](bool sent) { return sent; })) {
        // The handler drops the release now: clear its movementKeys, or the player would walk on by himself. On foot
        // the release follows when the handler takes events again (it stops the walk cycle).
        if (!std::exchange(movementCleared, true)) step.clearMovement = true;
        if (!onFoot) {
            moveSent = {};
            movementCleared = false;
            walkCut = true;
        }
    }

    if (sight && frame.play) {
        // One event for each WM_KEYDOWN, Windows' key repeat included: every press turns or zooms by one step.
        for (const auto key : sightKeys)
            for (int32_t n = keys[key].repeats; n > 0; --n) raise(key, true);
    }

    // The attack key: on foot and in the sights EvKeyboard 'F'. With a sight weapon in hand the original opens the
    // sight only from the button (onEvent 0x32ed5d), so frame() puts a finger on it.
    const bool attackKey = (onFoot && !frame.sightWeapon) || sight;
    if (!frame.play || attackSent != frame.handler) attackHeld = false;
    if (!frame.play) return;
    const bool down = held({'F', padY});
    if (attackSent == frame.handler) {
        if (attackHeld && down && attackKey) {
            raise('F', true);
            return;
        }
        raise('F', false);
        attackSent.reset();
        attackHeld = false;
        if (!pressed({'F', padY})) return;
    }
    if (attackKey && pressed({'F', padY}) && button(frame, RetailButtonType::attack)) {
        raise('F', true);
        attackSent = frame.handler;
        attackHeld = true;
    }
}

// A press control's finger: it lands once for each key press and stays while the key is held.
void RetailControlInput::press(Role role, bool isPressed, bool isHeld, bool allowed, const RetailControlTarget* target,
                               int32_t minimumFrames, const Frame& frame, Step& step)
{
    auto& finger = fingers[size_t(role)];
    if (lost(finger, frame)) finger.down = false;
    if (isPressed) armed[size_t(role)] = true;
    if (!allowed) armed[size_t(role)] = false;
    if (finger.down) {
        ++finger.frames;
        if (finger.leaving == Finger::slideOff) {
            step.touches.push_back({RetailControlTouchOp::moved, finger.id, -1, -1});
            finger.at = {-1, -1};
            finger.leaving = Finger::slidOff;
            return;
        }
        const bool same = target && target->slot == finger.target.slot && target->buttonType == finger.target.buttonType;
        if (finger.leaving == Finger::onButton && same && allowed && (isHeld || finger.frames < minimumFrames)) return;
        // Pressed again in this frame: `armed` keeps the press, and the finger lands in the next one. The button needs
        // a frame without a finger to raise Released.
        lift(finger, step);
        return;
    }
    if (!armed[size_t(role)]) return;
    if (!target) {
        if (!isHeld) armed[size_t(role)] = false;
        return;
    }
    armed[size_t(role)] = false;
    finger.target = *target;
    finger.at = {int16_t(std::lround(target->origin[0])), int16_t(std::lround(target->origin[1]))};
    finger.down = true;
    finger.leaving = Finger::onButton;
    finger.frames = 0;
    step.touches.push_back({RetailControlTouchOp::began, finger.id, finger.at[0], finger.at[1]});
}

// A held control's finger: lands at the target's origin, moves to origin + reach the next frame (the original AnalogStick
// and Wheel ignore a touch with no displacement), and lifts with the key or when the target is hidden.
void RetailControlInput::follow(Role role, const Want& want, const Frame&, Step& step)
{
    auto& finger = fingers[size_t(role)];
    const bool usable = want.active && want.target;
    if (finger.down && (!usable || want.target->slot != finger.target.slot || want.target->kind != finger.target.kind ||
                        want.target->buttonType != finger.target.buttonType))
        lift(finger, step);
    if (!usable) return;
    const auto& target = *want.target;
    std::array<float, 2> reach = target.reach;
    if (target.kind == RetailControlTarget::slideVertical) reach = {0, want.deflection[1] < 0 ? target.reach[0] : target.reach[1]};
    const std::array<int16_t, 2> goal{int16_t(std::lround(target.origin[0] + reach[0] * want.deflection[0])),
                                      int16_t(std::lround(target.origin[1] + reach[1] * want.deflection[1]))};
    if (!finger.down) {
        finger.at = {int16_t(std::lround(target.origin[0])), int16_t(std::lround(target.origin[1]))};
        finger.down = true;
        finger.nudged = false;
        finger.target = target;
        step.touches.push_back({RetailControlTouchOp::began, finger.id, finger.at[0], finger.at[1]});
        return;
    }
    if (goal == finger.at) return;
    std::array<int16_t, 2> next = goal;
    if (!finger.nudged && (target.kind == RetailControlTarget::stick || target.kind == RetailControlTarget::wheel)) {
        // AnalogStick/Wheel ignore a first displacement that exceeds one pixel on both axes:
        // step one pixel along the dominant axis first.
        const int32_t dx = goal[0] - finger.at[0], dy = goal[1] - finger.at[1];
        if (std::abs(dx) > 1 && std::abs(dy) > 1) {
            next = finger.at;
            if (std::abs(dx) >= std::abs(dy))
                next[0] = int16_t(next[0] + (dx > 0 ? 1 : -1));
            else
                next[1] = int16_t(next[1] + (dy > 0 ? 1 : -1));
        }
    }
    finger.nudged = true;
    finger.at = next;
    step.touches.push_back({RetailControlTouchOp::moved, finger.id, next[0], next[1]});
}

// The right stick drags a finger that lands on the screen centre (the default receiver's camera touch when no HUD element
// is there); at the edge it lifts and lands again. The double tap is the camera's own gesture: it lets a target go on
// foot and puts the camera behind a standing car.
void RetailControlInput::camera(const Frame& frame, Step& step)
{
    auto& finger = fingers[roleCamera];
    if (lost(finger, frame)) finger.down = false;
    const std::array<int16_t, 2> centre{int16_t(frame.screen[0] / 2), int16_t(frame.screen[1] / 2)};
    if (!frame.play) {
        doubleTap = 0;
        cameraRest = {};
        lift(finger, step);
        return;
    }
    const auto land = [&] {
        finger.at = centre;
        finger.down = true;
        step.touches.push_back({RetailControlTouchOp::began, finger.id, centre[0], centre[1]});
    };
    if (pressed({padRightThumb}) && frame.handler != RetailControlHandlerKind::sniper) {
        lift(finger, step);
        doubleTap = 4;
        if (!step.touches.empty() && step.touches.back().externalId == finger.id) return; // one frame without the finger
    }
    if (doubleTap > 0) {
        if (doubleTap-- % 2 == 0) land();
        else lift(finger, step);
        return;
    }
    if (pad.rightX == 0 && pad.rightY == 0) {
        cameraRest = {};
        lift(finger, step);
        return;
    }
    if (!finger.down) {
        land();
        return;
    }
    // 8 pixels in a frame of 1/30 s at full deflection, whatever the frame rate is.
    const float scale = float(8.0 * frame.elapsedMs * 30.0 / 1000.0);
    cameraRest[0] += pad.rightX * scale;
    cameraRest[1] -= pad.rightY * scale;
    std::array<int16_t, 2> next{};
    for (size_t axis = 0; axis < 2; ++axis) {
        const float whole = std::trunc(cameraRest[axis]);
        cameraRest[axis] -= whole;
        next[axis] = int16_t(std::clamp(int32_t(finger.at[axis]) + int32_t(whole), 0, int32_t(frame.screen[axis]) - 1));
    }
    if (next == finger.at) {
        const bool atEdge = next[0] == 0 || next[1] == 0 || next[0] == frame.screen[0] - 1 || next[1] == frame.screen[1] - 1;
        if (atEdge) lift(finger, step);
        // A still finger must be moved in place, or its last displacement would turn the camera again.
        else step.touches.push_back({RetailControlTouchOp::moved, finger.id, next[0], next[1]});
        return;
    }
    finger.at = next;
    step.touches.push_back({RetailControlTouchOp::moved, finger.id, next[0], next[1]});
}

// One radio station step is a swipe across the Radio (SwipeButton): land, move 20 pixels, lift.
void RetailControlInput::station(const Frame& frame, Step& step)
{
    auto& finger = fingers[roleStation];
    const auto* radio = find(frame, [](const RetailControlTarget& t) { return t.kind == RetailControlTarget::swipe; });
    if (!frame.play || !radio) {
        stations = stationFrame = 0;
        lift(finger, step);
        return;
    }
    if (pressed({keyBracketRight, padRight})) stations = std::min(stations + 1, 4);
    if (pressed({keyBracketLeft, padLeft})) stations = std::max(stations - 1, -4);
    if (stationFrame == 0) {
        if (stations == 0) return;
        finger.at = {int16_t(std::lround(radio->origin[0])), int16_t(std::lround(radio->origin[1]))};
        finger.down = true;
        step.touches.push_back({RetailControlTouchOp::began, finger.id, finger.at[0], finger.at[1]});
        stationFrame = 1;
    } else if (stationFrame == 1) {
        const int32_t direction = stations > 0 ? 1 : stations < 0 ? -1 : 0;
        finger.at[0] = int16_t(finger.at[0] + direction * int32_t(radio->reach[0]));
        step.touches.push_back({RetailControlTouchOp::moved, finger.id, finger.at[0], finger.at[1]});
        stations -= direction;
        stationFrame = 2;
    } else {
        lift(finger, step);
        stationFrame = 0;
    }
}

RetailControlInput::Step RetailControlInput::frame(const Frame& frame)
{
    static_assert(cameraFingerId == keyFingerBase + roleCamera);
    for (auto& key : keys) {
        key.pressed = false;
        if (!key.changes) continue;
        --key.changes;
        key.seen = !key.seen;
        key.pressed = key.seen;
    }

    Step step;
    const bool driving = frame.handler == RetailControlHandlerKind::driving;
    const bool onFoot = frame.handler == RetailControlHandlerKind::onFoot;

    // The attack button opens the sight of a rifle or a camera, and the sniper handler takes no end of a walk: the player
    // would run on the spot behind the sight. So a walk ends first: the button is pressed one frame after the keys' release,
    // and two after the stick finger's, because the stick raises its release a frame late.
    const bool opensSight = onFoot && frame.play && frame.sightWeapon && !fingers[roleAttack].down &&
                            (pressed({'F', padY}) || armed[roleAttack]) && button(frame, RetailButtonType::attack);
    const bool stickEnds = std::exchange(stickWalked, onFoot && fingers[roleSteer].down);
    const bool walkEnds = opensSight && (fingers[roleSteer].down || stickEnds ||
                                         std::any_of(moveSent.begin(), moveSent.end(), [](bool sent) { return sent; }));
    keyboardEvents(frame, step, opensSight);

    // PlayerTest::toggleLock through the on-foot handler's lock button (type 1), which no retail HUD element raises.
    if (onFoot && frame.play && pressed({'Q', padX}))
        step.buttons.emplace_back(RetailVirtualButtonEvent::pressed, RetailButtonType::lock);

    // Steering (driving) or walking (gamepad left stick on foot), and the pedals.
    std::array<Want, 3> want{};
    if (driving && frame.play) {
        const float keyboard = float(held({'D', keyRight})) - float(held({'A', keyLeft}));
        const float x = std::clamp(keyboard + pad.leftX, -1.0f, 1.0f);
        if (frame.tiltSteering) {
            // CDrivingControlHandler::onEvent smooths the reading for the camera's roll: read on until it is level.
            if (x != 0) tiltFrames = 60;
            if (tiltFrames > 0) {
                --tiltFrames;
                step.tilt = x;
            }
        } else if (x != 0) {
            want[roleSteer] = {true, find(frame, [](const RetailControlTarget& t) {
                                   return t.kind == RetailControlTarget::stick || t.kind == RetailControlTarget::wheel ||
                                          t.kind == RetailControlTarget::slideHorizontal;
                               }), {x, 0}};
        }
        const bool accelerate = held({'W', keyUp}) || pad.rightTrigger > 0;
        const bool brake = held({'S', keyDown}) || pad.leftTrigger > 0;
        const auto* slide = find(frame, [](const RetailControlTarget& t) { return t.kind == RetailControlTarget::slideVertical; });
        const auto* acceleratePedal = button(frame, RetailButtonType::accelerate);
        const auto* brakePedal = button(frame, RetailButtonType::brake);
        // The triggers are analog on the slide; a pedal button and the keys are all or nothing.
        const auto depth = [](bool key, float trigger) { return key ? 1.0f : std::clamp(trigger, 0.0f, 1.0f); };
        if (accelerate)
            want[roleAccelerate] = {true, acceleratePedal ? acceleratePedal : slide, {0, -depth(held({'W', keyUp}), pad.rightTrigger)}};
        if (brake && !(accelerate && !brakePedal)) // one slide takes one finger
            want[roleBrake] = {true, brakePedal ? brakePedal : slide, {0, depth(held({'S', keyDown}), pad.leftTrigger)}};
    } else {
        // Steering that was on when the game stopped taking input is set back to straight when it takes input again.
        tiltFrames = driving && tiltFrames > 0 ? 60 : 0;
        if (onFoot && frame.play && !opensSight && (pad.leftX != 0 || pad.leftY != 0))
            want[roleSteer] = {true, find(frame, [](const RetailControlTarget& t) { return t.kind == RetailControlTarget::stick; }),
                               {pad.leftX, -pad.leftY}};
    }
    // A walk into a car counts too: the seat keeps the movement mode, and the player would run on the spot beside the car.
    if (!driving && !(onFoot && frame.play) && fingers[roleSteer].down) walkCut = true;
    for (const auto role : {roleSteer, roleAccelerate, roleBrake}) {
        auto& finger = fingers[size_t(role)];
        if (lost(finger, frame)) finger.down = false; // it lands again below
        follow(role, want[size_t(role)], frame, step);
    }

    const bool sight = frame.handler == RetailControlHandlerKind::sniper;
    const auto* car = button(frame, RetailButtonType::car);
    if (!car) car = button(frame, RetailButtonType::shop); // walking shows the car or the shop button
    const auto keysPress = [&](Role role, std::initializer_list<uint32_t> list, bool allowed, const RetailControlTarget* target,
                               int32_t minimumFrames = 0) {
        press(role, pressed(list), held(list), allowed, target, minimumFrames, frame, step);
    };
    keysPress(roleCar, {'E', padA}, frame.play && !sight && !((frame.confirm || frame.captionMoves) && pressed({padA})), car);
    if (walkEnds) armed[roleAttack] = true;
    else keysPress(roleAttack, {'F', padY}, frame.play && (driving || (onFoot && frame.sightWeapon)),
                   button(frame, RetailButtonType::attack));
    keysPress(roleWeapon, {keyTab, padRightShoulder}, frame.play && !sight, button(frame, RetailButtonType::weapon));
    keysPress(roleRadio, {'R', padUp}, frame.play && driving && !(frame.captionScrolls && pressed({padUp})), button(frame, RetailButtonType::radioToggle));
    // Back: the skip button of a cinematic, or the way out of a sight (there X and LB too, as CityRender's). In every
    // other place Esc and gamepad B are the Android Back key (RetailApplicationKeys).
    const auto* back = button(frame, RetailButtonType::skip);
    if (!back && frame.play) back = button(frame, RetailButtonType::exitSight);
    if (sight) keysPress(roleBack, {keyEscape, padB, 'X', padLeftShoulder}, frame.backButtons, back);
    else keysPress(roleBack, {keyEscape, padB}, frame.backButtons, back);
    std::optional<RetailControlTarget> confirm;
    if (frame.confirm) {
        confirm.emplace();
        confirm->origin = {float((*frame.confirm)[0]), float((*frame.confirm)[1])};
    }
    // Three frames down, as a menu needs to see the press before the release. The finger does not wait for the key: the
    // in-game menu opened over a caption whose button is down never closes its own page (GSInGameMenu::ctor 0x2e28de
    // counts the caption's, which goes away under it).
    press(roleConfirm, pressed({keyEnter, keySpace, padA}), false, frame.confirm.has_value(), confirm ? &*confirm : nullptr, 3,
          frame, step);
    station(frame, step);
    camera(frame, step);

    for (auto& key : keys) key.repeats = 0;
    return step;
}
