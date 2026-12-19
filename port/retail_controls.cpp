#include "retail_controls.h"

#include "TouchScreenBase.h"
#include "win32_touch.h"
#include "retail_libgcc.h"
#include "../core/Rect.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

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

int16_t retailControlTouchCoordinate(int32_t client, int16_t bound, int32_t extent)
{
    if (client < 0) return -1;
    if (extent <= 0) return -1;
    return int16_t(std::clamp<int64_t>(int64_t(client) * bound / extent, -32768, 32767));
}

namespace {
enum Role : int32_t { roleSteer, roleAccelerate, roleBrake, roleCar, roleAttack, roleWeapon, roleBack, roleRadio, roleCamera,
                      roleCount };

bool isMovementKey(uint32_t key)
{
    return key == 'W' || key == 'A' || key == 'S' || key == 'D' || (key >= 37 && key <= 40);
}

// The keys that go out as original EvKeyboard events, per handler (CONTROLS.md).
bool originalKey(uint32_t key, RetailControlHandlerKind handler)
{
    switch (handler) {
    case RetailControlHandlerKind::onFoot: return isMovementKey(key) || key == 'F';
    case RetailControlHandlerKind::sniper: return isMovementKey(key) || key == 'F' || key == 'Q' || key == 'E';
    case RetailControlHandlerKind::driving: return false;
    }
    return false;
}

// Win32 virtual-key codes (equal to Irrlicht EKEY_CODE).
constexpr uint32_t VK_TAB_CODE = 0x09, VK_ESCAPE_CODE = 0x1b, VK_LEFT_CODE = 0x25, VK_UP_CODE = 0x26, VK_RIGHT_CODE = 0x27,
                   VK_DOWN_CODE = 0x28;
constexpr uint16_t padA = 0x1000, padB = 0x2000, padX = 0x4000, padY = 0x8000, padStart = 0x0010;
} // namespace

std::optional<RetailKeyboardEvent> RetailControlInput::key(uint32_t virtualKey, bool down, RetailControlHandlerKind handler)
{
    if (virtualKey >= held.size()) return std::nullopt;
    const bool wasDown = held[virtualKey];
    held[virtualKey] = down;
    if (down) {
        if (wasDown || !originalKey(virtualKey, handler)) return std::nullopt;
        keyboardHandler[virtualKey] = int32_t(handler) + 1;
        return RetailKeyboardEvent(0, int32_t(virtualKey), true);
    }
    // A release reaches the handler that received the press only.
    const bool sent = keyboardHandler[virtualKey] == int32_t(handler) + 1;
    keyboardHandler[virtualKey] = 0;
    if (!wasDown || !sent) return std::nullopt;
    return RetailKeyboardEvent(0, int32_t(virtualKey), false);
}

std::vector<RetailKeyboardEvent> RetailControlInput::releaseAll()
{
    std::vector<RetailKeyboardEvent> releases;
    for (uint32_t key = 0; key < held.size(); ++key) {
        if (held[key] && keyboardHandler[key]) releases.emplace_back(0, int32_t(key), false);
        held[key] = false;
        keyboardHandler[key] = 0;
    }
    pad = {};
    return releases;
}

std::vector<RetailControlTouchOp> RetailControlInput::frame(const Frame& context)
{
    const auto keyDown = [&](std::initializer_list<uint32_t> keys) {
        for (const auto key : keys)
            if (held[key]) return true;
        return false;
    };
    const auto find = [&](auto predicate) {
        for (size_t i = 0; i < context.targets.size(); ++i)
            if (context.targets[i].visible && predicate(context.targets[i])) return int32_t(i);
        return int32_t(-1);
    };
    const auto button = [&](int32_t type) {
        return find([&](const RetailControlTarget& t) { return t.kind == RetailControlTarget::button && t.buttonType == type; });
    };
    const bool driving = context.handler == RetailControlHandlerKind::driving;
    const bool onFoot = context.handler == RetailControlHandlerKind::onFoot;

    struct Want {
        bool active = false;
        int32_t target = -1;
        std::array<float, 2> deflection{};  // -1..1 of the target's reach (x right, y down)
    };
    std::array<Want, roleCount> want{};
    // Steering (driving) or walking (gamepad left stick on foot).
    if (driving) {
        const float keys = float(keyDown({'D', VK_RIGHT_CODE})) - float(keyDown({'A', VK_LEFT_CODE}));
        const float x = std::clamp(keys + pad.leftX, -1.0f, 1.0f);
        if (x != 0) {
            want[roleSteer] = {true, find([](const RetailControlTarget& t) {
                                   return t.kind == RetailControlTarget::stick || t.kind == RetailControlTarget::wheel ||
                                          t.kind == RetailControlTarget::slideHorizontal;
                               }),
                               {x, 0}};
        }
        const bool accelerate = keyDown({'W', VK_UP_CODE}) || pad.rightTrigger > 0;
        const bool brake = keyDown({'S', VK_DOWN_CODE}) || pad.leftTrigger > 0;
        const int32_t slide = find([](const RetailControlTarget& t) { return t.kind == RetailControlTarget::slideVertical; });
        if (accelerate) {
            const int32_t b = button(RetailButtonType::accelerate);
            want[roleAccelerate] = {true, b != -1 ? b : slide, {0, -1}};
        }
        if (brake && !(accelerate && button(RetailButtonType::brake) == -1)) {
            const int32_t b = button(RetailButtonType::brake);
            want[roleBrake] = {true, b != -1 ? b : slide, {0, 1}};
        }
    } else if (onFoot && (pad.leftX != 0 || pad.leftY != 0)) {
        want[roleSteer] = {true, find([](const RetailControlTarget& t) { return t.kind == RetailControlTarget::stick; }),
                           {pad.leftX, -pad.leftY}};
    }
    if (keyDown({'E'}) && context.handler != RetailControlHandlerKind::sniper) want[roleCar] = {true, button(RetailButtonType::car)};
    if (pad.buttons & padA) want[roleCar] = {true, button(RetailButtonType::car)};
    if ((driving && keyDown({'F'})) || (pad.buttons & padX)) want[roleAttack] = {true, button(RetailButtonType::attack)};
    if (keyDown({VK_TAB_CODE}) || (pad.buttons & padY)) want[roleWeapon] = {true, button(RetailButtonType::weapon)};
    if (keyDown({VK_ESCAPE_CODE}) || (pad.buttons & (padB | padStart))) {
        int32_t target = button(RetailButtonType::skip);
        if (target == -1) target = button(RetailButtonType::exitSight);
        if (target == -1) target = button(RetailButtonType::pause);
        want[roleBack] = {true, target};
    }
    if (keyDown({'R'})) want[roleRadio] = {true, button(RetailButtonType::radioToggle)};
    // The right stick drags a finger that lands on the screen centre (the default receiver's
    // camera touch when no HUD element is there).
    const std::array<int16_t, 2> cameraStep{int16_t(std::lround(pad.rightX * 8.0f)), int16_t(std::lround(-pad.rightY * 8.0f))};
    if (cameraStep[0] || cameraStep[1]) want[roleCamera] = {true, -2};

    if (fingers.empty())
        for (int32_t role = 0; role < roleCount; ++role) fingers.push_back({keyFingerBase + role});

    std::vector<RetailControlTouchOp> ops;
    for (int32_t role = 0; role < roleCount; ++role) {
        auto& finger = fingers[size_t(role)];
        const auto& w = want[size_t(role)];
        const bool usable = w.active && w.target != -1;
        if (finger.down && (!usable || w.target != finger.target)) {
            ops.push_back({RetailControlTouchOp::ended, finger.id, finger.at[0], finger.at[1]});
            finger.down = false;
        }
        if (!usable) continue;
        if (role == roleCamera) {
            if (!finger.down) {
                finger.at = {240, 160};
                ops.push_back({RetailControlTouchOp::began, finger.id, finger.at[0], finger.at[1]});
                finger.down = true;
                finger.target = w.target;
                continue;
            }
            const int16_t x = int16_t(std::clamp(finger.at[0] + cameraStep[0], 0, 479));
            const int16_t y = int16_t(std::clamp(finger.at[1] + cameraStep[1], 0, 319));
            if (x == finger.at[0] && y == finger.at[1]) {
                // At the screen edge: lift; the next frame lands at the centre again.
                ops.push_back({RetailControlTouchOp::ended, finger.id, finger.at[0], finger.at[1]});
                finger.down = false;
                continue;
            }
            finger.at = {x, y};
            ops.push_back({RetailControlTouchOp::moved, finger.id, x, y});
            continue;
        }
        const auto& target = context.targets[size_t(w.target)];
        std::array<float, 2> reach = target.reach;
        if (target.kind == RetailControlTarget::slideVertical) reach = {0, w.deflection[1] < 0 ? target.reach[0] : target.reach[1]};
        const std::array<int16_t, 2> goal{
            int16_t(std::lround(target.origin[0] + reach[0] * w.deflection[0])),
            int16_t(std::lround(target.origin[1] + reach[1] * w.deflection[1]))};
        const std::array<int16_t, 2> origin{int16_t(std::lround(target.origin[0])), int16_t(std::lround(target.origin[1]))};
        if (!finger.down) {
            finger.at = origin;
            finger.down = true;
            finger.nudged = false;
            finger.target = w.target;
            ops.push_back({RetailControlTouchOp::began, finger.id, origin[0], origin[1]});
            continue;
        }
        if (goal == finger.at) continue;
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
        ops.push_back({RetailControlTouchOp::moved, finger.id, next[0], next[1]});
    }
    return ops;
}
