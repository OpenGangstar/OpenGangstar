#include "retail_hud.h"
#include "retail_minimap.h"
#include "retail_libgcc.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
uint32_t bits(float value)
{
    uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}

RetailHudCommand paint(int32_t frame, int32_t x, int32_t y, int32_t flags = 0)
{
    RetailHudCommand command;
    command.frame = frame;
    command.x = x;
    command.y = y;
    command.flags = flags;
    return command;
}

const RetailSpriteFrame& spriteFrame(const RetailSprite& sprite, int32_t frame)
{
    if (frame < 0 || size_t(frame) >= sprite.frames.size()) throw std::out_of_range("Retail HUD sprite frame is out of range.");
    return sprite.frames[size_t(frame)];
}

const RetailSpriteFrame& spriteAnimation(const RetailSprite& sprite, int32_t animation)
{
    // ASprite reads the animation table without a bound; negative or past-the-end ids read other
    // sprite data (message176's -2/-3), which this port does not reproduce.
    if (animation < 0 || size_t(animation) >= sprite.animations.size())
        throw std::out_of_range("Retail HUD sprite animation is out of range.");
    return sprite.animations[size_t(animation)];
}

uint32_t stepDuration(const RetailSpriteAnimationFrame& step)
{
    return uint32_t(step.parameters[0]) | (uint32_t(step.parameters[1]) << 8);
}

// HudDrawColor.h setHudColor: b = g = 255.
std::array<uint32_t, 4> hudColor(uint32_t alpha, uint32_t red)
{
    const uint32_t argb = alpha << 24 | red << 16 | 0xffffu;
    return {argb, argb, argb, argb};
}
}

bool operator==(const RetailHudCommand& a, const RetailHudCommand& b)
{
    if (a.op != b.op || a.frame != b.frame || a.x != b.x || a.y != b.y || a.flags != b.flags ||
        a.tinted != b.tinted || a.clip != b.clip || a.transformed != b.transformed || a.component != b.component)
        return false;
    if (a.tinted && a.color != b.color) return false;
    if (a.op == RetailHudCommand::Op::drawRectangle && (a.color[0] != b.color[0] || a.rectangle != b.rectangle))
        return false;
    if (a.op == RetailHudCommand::Op::drawMapImage && a.texture != b.texture) return false;
    if (a.transformed)
        for (size_t i = 0; i < a.transform.size(); ++i)
            if (bits(a.transform[i]) != bits(b.transform[i])) return false;
    return true;
}

bool operator==(const RetailHudText& a, const RetailHudText& b)
{
    return a.slot == b.slot && a.byId == b.byId && (a.byId ? a.id == b.id : a.text == b.text);
}

int32_t retailSpriteFrameWidth(const RetailSprite& sprite, int32_t frame)
{
    const auto& bounds = spriteFrame(sprite, frame).bounds;
    return bounds.right - bounds.left;
}

int32_t retailSpriteAnimationDuration(const RetailSprite& sprite, int32_t animation)
{
    const auto& entry = spriteAnimation(sprite, animation);
    int32_t total = 0;
    for (size_t i = 0; i < entry.count; ++i) total += int32_t(stepDuration(sprite.animationFrames.at(entry.first + i)));
    return total;
}

int32_t retailSpriteAnimationFrameAt(const RetailSprite& sprite, int32_t animation, int32_t time)
{
    const auto& entry = spriteAnimation(sprite, animation);
    int32_t total = 0;
    for (size_t i = 0; i < entry.count; ++i) {
        total += int32_t(stepDuration(sprite.animationFrames.at(entry.first + i)));
        if (time < total) return int32_t(i);
    }
    return int32_t(entry.count) - 1;
}

const RetailSpriteModule& retailSpriteFirstModule(const RetailSprite& sprite, int32_t frame)
{
    const auto& entry = spriteFrame(sprite, frame);
    return sprite.modules.at(sprite.parts.at(entry.first).index);
}

std::array<float, 16> retailHudRotationAbout(float angle, float cx, float cy)
{
    // irr::core::CMatrix4<float>::setRotationRadians((0, 0, angle)) 0x22f259 in double, stored as float.
    const double cr = std::cos(0.0), sr = std::sin(0.0), cp = std::cos(0.0), sp = std::sin(0.0);
    const double cyaw = std::cos(double(angle)), syaw = std::sin(double(angle));
    std::array<float, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    m[0] = float(cp * cyaw);
    m[1] = float(cp * syaw);
    m[2] = float(-sp);
    const double srsp = sr * sp, crsp = cr * sp;
    m[4] = float(srsp * cyaw - cr * syaw);
    m[5] = float(srsp * syaw + cr * cyaw);
    m[6] = float(sr * cp);
    m[8] = float(crsp * cyaw + sr * syaw);
    m[9] = float(crsp * syaw - sr * cyaw);
    m[10] = float(cr * cp);
    // Rotate (-cx, -cy, 0) by the matrix and add (cx, cy, 0).
    const float vx = -cx, vy = -cy, vz = 0.0f;
    const float tx = vx * m[0] + vy * m[4] + vz * m[8];
    const float ty = vx * m[1] + vy * m[5] + vz * m[9];
    const float tz = vx * m[2] + vy * m[6] + vz * m[10];
    m[12] = cx + tx;
    m[13] = cy + ty;
    m[14] = tz + 0.0f;
    return m;
}

// ---------------------------------------------------------------- HudElement
RetailHudElement::RetailHudElement(int32_t frameIndex, bool hand) : flags(hand ? 4u : 8u), frame(frameIndex) {}

void RetailHudElement::blink(bool enabled, bool force)
{
    blinkTimer = 0;
    if ((isVisible() || force) && enabled) flags |= 16;
    else flags &= ~16u;
}

void RetailHudElement::draw2d(RetailHudDrawList& out) const
{
    if (!(flags & 1)) return;
    auto command = paint(frame, 0, 0);
    if ((flags & 16) && (blinkTimer & 256)) {
        command.tinted = true;
        command.color = hudColor(191, 51);
    } else if (!(flags & 2) && (flags & 4)) {
        command.tinted = true;
        command.color = hudColor(128, 255);
    }
    out.push_back(command);
}

RetailHudElement retailHudVirtualButton(const RetailSprite& sprite, int32_t frame, bool hand)
{
    RetailHudElement button(frame, hand);
    const auto& entry = spriteFrame(sprite, frame);
    const auto& part = sprite.parts.at(entry.first);
    const auto& module = sprite.modules.at(part.index);
    const float left = float(part.x), top = float(part.y);
    button.touchRegion = {left, top, left + float(int16_t(module.width)), top + float(int16_t(module.height))};
    return button;
}

// ---------------------------------------------------------------- OG-141 VirtualButton
namespace {
RetailHudInput& boundInput(RetailHudInput* input, const char* call)
{
    if (!input)
        throw std::logic_error(std::string(call) + ": the Application TouchScreenBase / EventManager / SoundManager "
                               "(RetailHudInput) is not bound to this RetailHud (RetailHud::bindInput).");
    return *input;
}
}

RetailHudVirtualButton::RetailHudVirtualButton(const RetailSprite& sprite, int32_t frameIndex, int32_t type, bool hand)
    : RetailHudElement(retailHudVirtualButton(sprite, frameIndex, hand)), buttonType(type)
{
}

void RetailHudVirtualButton::update()
{
    if (!(flags & 1u)) return;
    auto& screen = boundInput(input, "VirtualButton::update 0x32c475 (TouchScreenBase vt+0x38)");
    const int32_t id = screen.touchInitiatedIn(screenRegion());
    if (id != -1) processTouch(id);       // vt+0x28
    else if (isUsed()) processTouchRelease(); // vt+0x30, vt+0x2c
    wasInRegionLastFrame = screen.touchIn(screenRegion()) != -1; // vt+0x3c; `strb [+0x28]`
}

void RetailHudVirtualButton::processTouch(int32_t)
{
    if (!(flags & 1u)) return;
    auto& events = boundInput(input, "VirtualButton::processTouch 0x32c729 (EventManager::raise 0x35494d)");
    if (flags & 2u) {
        events.raiseVirtualButton(retailHudButtonHeld, buttonType);
    } else {
        events.raiseVirtualButton(retailHudButtonPressed, buttonType);
        flags |= 2u;
    }
}

void RetailHudVirtualButton::processTouchRelease()
{
    if (!(flags & 1u) || !(flags & 2u)) return;
    auto& events = boundInput(input, "VirtualButton::processTouchRelease 0x32c68d (EventManager::raise 0x35494d)");
    events.raiseVirtualButton(wasInRegionLastFrame ? retailHudButtonReleased : retailHudButtonCanceled, buttonType);
    flags &= ~2u;
}

// ---------------------------------------------------------------- OG-141b Cash
RetailHudCash::RetailHudCash(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e)
    : RetailHudElement(a, false), firstFrame(a), unknown68(b), unknown6c(c), unknown70(d), unknown74(e)
{
    // +0x3c = a + 9; +0x40 = a; +0x44..+0x60 = a + 1 .. a + 8.
    characterFrames[0] = a + 9;
    for (size_t i = 1; i < characterFrames.size(); ++i) characterFrames[i] = a + int32_t(i) - 1;
}

void RetailHudCash::alignLeft(int32_t screenWidth)
{
    leftAligned = true; // `strb 1, [+0x84]`
    x = int32_t(uint32_t(screenWidth) - uint32_t(x));
}

void RetailHudCash::alignRight(int32_t screenWidth)
{
    leftAligned = false; // `strb 0, [+0x84]`
    x = int32_t(uint32_t(screenWidth) - uint32_t(x));
}

void RetailHudCash::update(std::optional<int32_t> playerCash)
{
    if (playerCash) amount = *playerCash; // `ldr [player, #0x1a4]; str [+0x38]`
}

void RetailHudCash::drawCash(const RetailSprite& sprite, RetailHudInput& in, int32_t value, int32_t& penX, int32_t penY,
                             RetailHudDrawList& out) const
{
    const std::string text = in.formatAmount(value, false, true); // formatAmount(amount, 0, 1)
    std::vector<int32_t> entries; // the sp+0x10 table: frames, -1 for a gap
    int32_t symbols = 0;
    for (const char ch : text) {
        // Every byte first stores -1 at table[count] (0x327ad6): a 34th store is past the 33 entries.
        if (entries.size() >= 33)
            throw std::length_error("Cash::drawCash 0x327a71: more than 33 entries overflow its 0x84-byte stack table.");
        const auto byte = uint8_t(ch);
        if (uint8_t(byte - '0') <= 9) {
            entries.push_back(characterFrames[byte - '0']); // this[byte * 4 - 0x84]
        } else if (byte == '$' || byte == ',' || byte == '.') {
            const int32_t symbol = byte == '$' ? unknown68 : byte == ',' ? unknown6c : unknown70;
            entries.push_back(symbol);
            symbols += retailSpriteFrameWidth(sprite, symbol); // ASprite::GetFrameWidth 0x2d4551 (GOT 0x4b2e84)
        } else if (byte == ' ') {
            entries.push_back(-1);
            symbols += 8;
        }
    }
    if (!leftAligned) penX -= symbols;
    for (const auto frameIndex : entries) {
        if (frameIndex == -1) {
            penX += 8;
            continue;
        }
        out.push_back(paint(frameIndex, penX, penY));
        penX += retailSpriteFrameWidth(sprite, frameIndex);
    }
}

void RetailHudCash::draw2d(const RetailSprite& sprite, bool playerPresent, RetailHudInput* in, RetailHudDrawList& out) const
{
    if (!playerPresent || !(flags & 1u)) return;
    RetailHudCommand reset; // Application +0x24 vt+0x18, then vt+0x3c setTransform(1, identity)
    reset.op = RetailHudCommand::Op::resetWorldTransform;
    out.push_back(reset);
    auto& strings = boundInput(in, "Cash::drawCash 0x327a71 (Application +0x44 StringManager::formatAmount 0x34b3c5)");
    int32_t penX = x;
    if (leftAligned) {
        if (unknown74 != -1) {
            out.push_back(paint(unknown74, penX, y));
            penX = penX + 1 + retailSpriteFrameWidth(sprite, unknown74);
            out.push_back(paint(unknown74, penX, y));
            penX = penX + 1 + retailSpriteFrameWidth(sprite, unknown74);
        }
        drawCash(sprite, strings, amount, penX, y, out);
    } else {
        drawCash(sprite, strings, amount, penX, y, out);
        if (unknown74 != -1) {
            penX = penX + 1 - retailSpriteFrameWidth(sprite, unknown74);
            out.push_back(paint(unknown74, penX, y));
            penX = penX + 1 - retailSpriteFrameWidth(sprite, unknown74);
            out.push_back(paint(unknown74, penX, y));
        }
    }
}

// ---------------------------------------------------------------- Gauge family
RetailHudBar::RetailHudBar(const RetailSprite& sprite, int32_t frameIndex, int32_t fill, int32_t overlay)
    : RetailHudElement(frameIndex, false), fillFrame(fill), overlayFrame(overlay)
{
    fillWidth = int16_t(retailSpriteFirstModule(sprite, frameIndex).width);
}

void RetailHudBar::drawGauge(RetailHudDrawList& out) const
{
    RetailHudElement::draw2d(out);
    if (!hideFill) {
        auto fill = paint(fillFrame, 0, 0);
        fill.clip = {fillLeft, 0, fillRight, -1};
        out.push_back(fill);
    }
    out.push_back(paint(overlayFrame, 0, 0));
}

void RetailHudBar::drawCarBar(bool playerPresent, bool inVehicle, RetailHudDrawList& out) const
{
    // The retail short-circuit only reaches the vehicle test with a null player.
    if ((flags & 1) && (playerPresent || inVehicle)) drawGauge(out);
}

void RetailHudBar::updateHealth(int32_t health, int32_t maxHealth, double elapsedMs)
{
    if (health > 149) {
        hideFill = false;
    } else {
        blinkElapsed += elapsedMs;
        if (blinkElapsed >= 1000.0) {
            hideFill = false;
            blinkElapsed = 0.0;
        } else if (blinkElapsed >= 500.0) {
            hideFill = true;
        }
    }
    if (!maxHealth) throw std::domain_error("HealthBar::update divides by a zero maximum health.");
    fillLeft = fillWidth - fillWidth * health / maxHealth;
}

void RetailHudBar::updateArmor(std::optional<int32_t> contextArmor, bool drivingHudActive)
{
    if (contextArmor) {
        fillLeft = fillWidth - fillWidth * *contextArmor / 200;
        if (*contextArmor > 0 && !drivingHudActive) {
            flags |= 1;
            return;
        }
    }
    flags &= ~1u;
}

void RetailHudBar::updateCar(int32_t vehicleHealth, int32_t vehicleMaxHealth)
{
    if (!vehicleMaxHealth) throw std::domain_error("CarBar::update divides by a zero vehicle maximum health.");
    fillLeft = fillWidth - fillWidth * vehicleHealth / vehicleMaxHealth;
}

void RetailHudBar::setPercentage(float percentage)
{
    // i2f(fillWidth), fmul, fsub, f2iz: each step rounds to single precision.
    const float width = static_cast<float>(fillWidth);
    const float filled = width * percentage;
    const float remaining = width - filled;
    fillRight = retailF2iz(remaining); // __aeabi_f2iz 0x327fac: NaN -> 0, out of range saturates
}

// ---------------------------------------------------------------- OG-242 SpyGauge
RetailHudSpyGauge::RetailHudSpyGauge(const RetailSprite& sprite, int32_t frameIndex, int32_t spy, int32_t overlay,
                                     int32_t driveWell, int32_t driveBad)
    : RetailHudBar(sprite, frameIndex, spy, overlay), driveWellFrame(driveWell), driveBadFrame(driveBad), spyFrame(spy)
{
}

void RetailHudSpyGauge::draw2d(bool playerPresent, RetailHudDrawList& out) const
{
    if (!playerPresent || !(flags & 1)) return;
    RetailHudElement::draw2d(out);
    out.push_back(paint(fillFrame, 0, 0));
    out.push_back(paint(overlayFrame, 0, 0));
    out.push_back(paint(cursorFrame, fillRight, 0));
}

// ---------------------------------------------------------------- Ammo
RetailHudAmmo::RetailHudAmmo(int32_t firstFrame) : RetailHudElement(firstFrame, false)
{
    for (int32_t digit = 1; digit <= 9; ++digit) {
        clipDigits[size_t(digit)] = firstFrame + digit - 1;
        reserveDigits[size_t(digit)] = firstFrame + 10 + digit;
    }
    clipDigits[0] = firstFrame + 9;
    separatorFrame = firstFrame + 10;
    reserveDigits[0] = firstFrame + 20;
}

namespace {
// Ammo::drawNumber 0x325edd: sprintf("%i") into a five-byte buffer, painted right to left.
void drawNumber(const RetailSprite& sprite, int32_t value, const std::array<int32_t, 10>& digits, int32_t& x,
                int32_t y, int32_t spacing, RetailHudDrawList& out)
{
    // A negative count indexes the table with '-' and six or more digits overflow the retail
    // buffer; neither is a reachable ammo count.
    if (value < 0 || value > 99999) throw std::out_of_range("Ammo::drawNumber count outside 0..99999.");
    const auto text = std::to_string(value);
    for (auto it = text.rbegin(); it != text.rend(); ++it) {
        const auto frame = digits[size_t(*it - '0')];
        x -= spacing + retailSpriteFrameWidth(sprite, frame);
        out.push_back(paint(frame, x, y));
    }
}
}

void RetailHudAmmo::draw2d(const RetailSprite& sprite, const std::optional<RetailHudWeaponAmmo>& weapon,
                           RetailHudDrawList& out) const
{
    if (!weapon || !(flags & 1)) return;
    RetailHudCommand reset;
    reset.op = RetailHudCommand::Op::resetWorldTransform;
    out.push_back(reset);
    if (weapon->ammoType <= -1 || weapon->ammoType == 6) return;
    int32_t x = 470;
    drawNumber(sprite, weapon->reserve, reserveDigits, x, 55, -7, out);
    x = x + 9 - retailSpriteFrameWidth(sprite, separatorFrame);
    out.push_back(paint(separatorFrame, x, 55));
    x -= 3;
    drawNumber(sprite, weapon->clip, clipDigits, x, 55, -4, out);
}

// ---------------------------------------------------------------- TargetMarker
void RetailTargetMarker::draw(const RetailSprite& sprite, RetailHudDrawList& out) const
{
    if (!enabled) return;
    // Rotation about the marker position.
    const auto m = retailHudRotationAbout(angle, float(x), float(y));
    // A rotation equal to the identity paints untransformed. The identity stored back after both paints
    // (0x32c16e..0x32c18e) is the application's (RetailHud::draw(frame, spriteGlobals)).
    const bool identity = m == RetailSpriteGlobals::identity;
    const auto place = [&](int32_t frame, int32_t offset) {
        const auto& module = retailSpriteFirstModule(sprite, frame);
        auto command = paint(frame, x + offset - (int16_t(module.width) >> 1), y + offset - (int16_t(module.height) >> 1));
        command.transformed = !identity;
        if (!identity) command.transform = m;
        out.push_back(command);
    };
    place(targetFrame, 2);
    place(markerFrame, 0);
}

// ---------------------------------------------------------------- AnimObject
void RetailAnimObject::setAnim(int32_t id)
{
    if (id != animation || id + 1 <= 0) {
        animation = id;
        frame = 0.0f;
        frameLimit = 0x00ffffff;
    }
}

void RetailAnimObject::update(const RetailSprite& sprite)
{
    if (animation < 0) return;
    const float duration = float(retailSpriteAnimationDuration(sprite, animation));
    const float next = frameStep * speed + frame;
    if (frameLimit) {
        // PlayPolicy_Loop(0, duration, next)
        const float span = duration - 0.0f;
        if (next >= 0.0f) {
            frame = std::fmod(next, span);
        } else {
            const float wrapped = std::fmod(next + span, span);
            frame = wrapped + (wrapped >= 0.0f ? 0.0f : span);
        }
    } else {
        frame = next; // PlayPolicy_Onetime
    }
    if (duration <= frame) frame = duration - 1.0f;
    else if (frame < 0.0f) frame = 0.0f;
}

bool RetailAnimObject::isAnimOver(const RetailSprite& sprite) const
{
    const int32_t duration = retailSpriteAnimationDuration(sprite, animation);
    if (duration > 1) {
        const float end = float(duration);
        const float next = speed * frameStep + frame;
        if (speed < 0.0f && next <= 0.0f) return true;
        if (speed > 0.0f) return next >= end;
    }
    return false;
}

void RetailAnimObject::draw(const RetailSprite& sprite, RetailHudDrawList& out) const
{
    if (animation < 0) return;
    const auto step = retailSpriteAnimationFrameAt(sprite, animation, int32_t(frame));
    const auto& entry = spriteAnimation(sprite, animation);
    const auto& record = sprite.animationFrames.at(entry.first + size_t(step));
    // ASprite::PaintAFrame 0x34a145: PaintFrame(record frame, x, y, flags ^ ((record[8] & 15) << 4)).
    out.push_back(paint(record.frame, int32_t(x), int32_t(y), (record.parameters.back() & 15) << 4));
}

// ---------------------------------------------------------------- WantedMeter
RetailHudWantedMeter::RetailHudWantedMeter(const RetailSprite& sprite, int32_t animation)
    : RetailHudElement(animation, true)
{
    for (int32_t i = 0; i < 5; ++i) stars[size_t(i)].setAnim(animation + i);
    // GetFrameFromAFrame(animation, 0) and (animation + 4, 0): the first part of each frame.
    const auto firstPartOf = [&](int32_t anim) -> const RetailSpritePart& {
        const auto& entry = spriteAnimation(sprite, anim);
        return sprite.parts.at(spriteFrame(sprite, sprite.animationFrames.at(entry.first).frame).first);
    };
    const auto& firstPart = firstPartOf(animation);
    const auto& lastPart = firstPartOf(animation + 4);
    const auto& module = sprite.modules.at(lastPart.index);
    const int16_t left = firstPart.x;
    const float x = left;
    const float y = firstPart.y;
    float right = float(lastPart.x + int16_t(module.width) - left);
    const int16_t height = int16_t(module.height);
    right = x + right;
    touchRegion = {x, y, right, y + float(height)};
}

void RetailHudWantedMeter::update(const RetailSprite& sprite, int32_t copCount)
{
    if (!(flags & 1)) return;
    int32_t first = frame;
    if (copCount <= 0) first += 5;
    for (int32_t i = 0; i < 5; ++i) {
        stars[size_t(i)].setAnim(first + i);
        stars[size_t(i)].update(sprite); // AnimObject::UpdateFrame 0x3495b1
    }
}

void RetailHudWantedMeter::draw2d(const RetailSprite& sprite, int32_t level, RetailHudDrawList& out) const
{
    if (!(flags & 1)) return;
    // The original indexes stars[0..level) without a bound; past 5 it reads the following fields.
    if (level > 5) throw std::out_of_range("WantedMeter::draw2d level above 5 reads past the star array.");
    for (int32_t i = 0; i < level; ++i) stars[size_t(i)].draw(sprite, out);
}

// ---------------------------------------------------------------- AnimatedButton (OG-189)
RetailHudAnimatedButton::RetailHudAnimatedButton(const RetailSprite& sprite, int32_t animationId, int32_t type)
    : RetailHudVirtualButton(sprite, animationId, type, true)
{
    animation.setAnim(animationId);
    // GetFrameFromAFrame(animation, 0) -> GetFrame -> GetFModule(firstModule) -> GetModule: the part's
    // x / y (ldrsh) and the module's width (ldrsh) / height (ldrh, sign-extended), i2f then fadd.
    const auto& entry = spriteAnimation(sprite, animationId);
    const auto& part = sprite.parts.at(spriteFrame(sprite, sprite.animationFrames.at(entry.first).frame).first);
    const auto& module = sprite.modules.at(part.index);
    const float x = float(part.x), y = float(part.y);
    touchRegion = {x, y, x + float(int16_t(module.width)), y + float(int16_t(module.height))};
}

void RetailHudAnimatedButton::update(const RetailSprite& sprite)
{
    RetailHudVirtualButton::update(); // VirtualButton::update 0x32c475
    animation.update(sprite);         // AnimObject::UpdateFrame 0x3495b1
}

void retailHudRewardDraw2d(const RetailSprite& sprite, bool inCinematic, bool active, const RetailAnimObject& animation,
                           const RetailHudCash& cash, bool playerPresent, RetailHudInput* input, RetailHudDrawList& out)
{
    if (inCinematic || !active) return; // ScriptManager::isInCinematic, then `ldrb [+0x50]`
    animation.draw(sprite, out);                             // AnimObject::Draw 0x34950d
    cash.draw2d(sprite, playerPresent, input, out);          // Cash vt+0x3c
}

void RetailHudAnimatedButton::setWeaponAnim(int32_t weaponType)
{
    static constexpr std::array<int32_t, 10> animations{15, 16, 23, 18, 21, 17, 22, 19, 20, 24};
    if (weaponType >= 0 && weaponType <= 9) animation.setAnim(animations[size_t(weaponType)]);
}

void RetailHudAnimatedButton::draw2d(const RetailSprite& sprite, RetailHudDrawList& out) const
{
    if (!isVisible()) return;
    const auto first = out.size();
    animation.draw(sprite, out);
    std::optional<std::array<uint32_t, 4>> tint;
    if (flags & 32) tint = hudColor(0xa0, 255);
    else if ((flags & 16) && (blinkTimer & 256)) tint = hudColor(0xff, 51);
    if (!tint) return;
    for (auto i = first; i < out.size(); ++i) {
        out[i].tinted = true;
        out[i].color = *tint;
    }
}

// ---------------------------------------------------------------- HitWarning (OG-189)
RetailHudHitWarning::RetailHudHitWarning(int32_t firstFrame)
    : RetailHudElement(firstFrame, true), frames{firstFrame, firstFrame + 1, firstFrame + 2, firstFrame + 3}
{
}

void RetailHudHitWarning::hit(int32_t index)
{
    if (index < 0 || index > 3) throw std::out_of_range("CHudManager component168 timers[index] past the four timers.");
    timers[size_t(index)] = 255;
}

void RetailHudHitWarning::update(double elapsedMs)
{
    // 0x3fe051eb80000000 is (double)0.51f; __aeabi_dmul 0x3284f4, __aeabi_d2iz 0x3284f8 (retailD2iz).
    const auto amount = retailD2iz(elapsedMs * double(0.51f));
    for (auto& timer : timers)
        if (timer > 0) timer -= amount;
}

void RetailHudHitWarning::draw2d(RetailHudDrawList& out) const
{
    for (size_t i = 0; i < timers.size(); ++i) {
        if (timers[i] <= 0) continue;
        auto command = paint(frames[i], 0, 0);
        command.tinted = true;
        command.color = hudColor(uint32_t(timers[i]) & 255u, 255); // strb: the alpha is the low byte
        out.push_back(command);
    }
}

// ---------------------------------------------------------------- Message
RetailHudMessage::RetailHudMessage(int32_t slot, int32_t message, int32_t fallback)
    : messageAnimation(message), defaultAnimation(fallback), textSlot(slot)
{
    animation.setAnim(animationId);
}

void RetailHudMessage::setTimer(int32_t durationMs)
{
    if (durationMs == -1) {
        untimed = true;
    } else {
        timer = durationMs;
        untimed = false;
    }
}

void RetailHudMessage::setAnim(int32_t id)
{
    animationId = id;
    animation.setAnim(id);
}

void RetailHudMessage::clearMessage(bool clearAnimation)
{
    setAnim(clearAnimation ? -1 : defaultAnimation);
    timedDisplay = false;
}

void RetailHudMessage::setMessage(int32_t id, int32_t durationMs, int32_t slot)
{
    if (timedDisplay && textId != id) {
        textId = id;
        setTimer(durationMs);
        textSlot = slot;
        clearMessage(false);
        pendingMessage = true;
    } else {
        textId = id;
        setTimer(durationMs);
        textSlot = slot;
        setAnim(textId != -1 ? messageAnimation : -1);
    }
}

void RetailHudMessage::setMessage(std::string_view text, int32_t durationMs)
{
    if (text.size() >= 32) throw std::length_error("Message::setMessage copies into a 32-byte buffer.");
    messageText = std::string(text);
    textId = -2;
    setTimer(durationMs);
    if (timedDisplay) {
        clearMessage(false);
        pendingMessage = true;
    } else if (textId != -1) {
        setAnim(messageAnimation);
    }
}

void RetailHudMessage::update(const RetailSprite& sprite, double elapsedMs, bool inCinematic,
                              std::vector<RetailHudText>& texts)
{
    const auto setId = [&](int32_t id) { texts.push_back({textSlot, true, id, std::nullopt}); };
    const auto setString = [&](std::optional<std::string> value) { texts.push_back({textSlot, false, -1, std::move(value)}); };
    if (inCinematic) clearMessage(true);
    if (timedDisplay) {
        if (!untimed) {
            // Message::update: __aeabi_i2d 0x328f3c, __aeabi_dsub 0x328f44, __aeabi_d2iz 0x328f48 (retailD2iz).
            timer = retailD2iz(double(timer) - elapsedMs);
            if (timer <= 0) {
                setAnim(defaultAnimation);
                timedDisplay = false;
            }
        }
    } else if (animationId == -1) {
        setId(-1);
    } else {
        // __aeabi_d2iz 0x328f60 converts elapsed for AnimObject::Update(int) 0x349639, which ignores it
        // (it only calls UpdateFrame 0x3495b1), so no conversion is made here.
        animation.update(sprite);
        if (animationId == messageAnimation) {
            if (animation.isAnimOver(sprite) || animationId == -2) {
                if (textId == -2) setString(messageText);
                else if (textId != -1) setId(textId);
                timedDisplay = true;
            }
        } else if (defaultAnimation != 0) {
            if (textId == -2) {
                setString(std::nullopt);
                textId = -1;
            } else if (textId != -1) {
                setId(-1);
            }
            if (animation.isAnimOver(sprite) || animationId == -3) setAnim(-1);
            if (pendingMessage) {
                pendingMessage = false;
                setAnim(textId != -1 ? messageAnimation : -1);
            }
        }
    }
}

void RetailHudMessage::draw2d(const RetailSprite& sprite, RetailHudDrawList& out) const
{
    if (animationId != -1 && textId != -1) animation.draw(sprite, out);
}

bool RetailHudMessage::isDisplayed() const
{
    return (timedDisplay && !untimed && timer > 0) || animationId != -1;
}

// ---------------------------------------------------------------- OG-277 ToggleButton / Background
RetailHudToggleButton::RetailHudToggleButton(const RetailSprite& sprite, int32_t frameIndex, int32_t inactive)
    : RetailHudVirtualButton(sprite, frameIndex, 8, false), inactiveFrame(inactive)
{
}

void RetailHudToggleButton::draw2d(RetailHudDrawList& out) const
{
    if (!(flags & 1)) return;
    if (toggled) RetailHudElement::draw2d(out);
    else out.push_back(paint(inactiveFrame, 0, 0));
}

void RetailHudToggleButton::processTouchRelease()
{
    if (!(flags & 1u)) return;
    toggled = !toggled; // `eors` 1 on the +0x40 byte
    RetailHudVirtualButton::processTouchRelease();
}

// ---------------------------------------------------------------- OG-141 Radio
RetailHudRadio::RetailHudRadio(const RetailSprite& sprite, const std::array<int32_t, 6>& args)
    : RetailHudElement(retailHudVirtualButton(sprite, args[0], false)), stationAnimation(args[1]),
      animation44(args[2]), animation48(args[3]), offFrame(args[4]), animation50(args[5])
{
}

void RetailHudRadio::show()
{
    flags |= 1u;
    auto& sound = boundInput(input, "Radio::show 0x32a661 (SoundManager::getInstance 0x2d40cd)");
    if (sound.soundFlags() & 0x20u) animation.setAnim(animation50); // `lsls #0x1a; bpl`
    else animation.setAnim(stationAnimation + sound.radioStation());
}

void RetailHudRadio::draw2d(const RetailSprite& sprite, RetailHudDrawList& out) const
{
    if (!(flags & 1u)) return;
    if (radioFlags & 1u) {
        out.push_back(paint(offFrame, 0, 0));
        return;
    }
    out.push_back(paint(frame, 0, 0)); // SwipeButton::draw2d 0x32bc69 (flags & 1 again)
    animation.draw(sprite, out);       // AnimObject::Draw 0x34950d
}

void RetailHudRadio::processTouch(int32_t id)
{
    if (!(flags & 1u) || (radioFlags & 1u)) return;
    auto& in = boundInput(input, "Radio::processTouch 0x32a88d (SwipeButton::processTouch 0x32bc9d)");
    // SwipeButton::processTouch: Application +0x2c vt+0x50 getSwipeDirection; non-zero clears the touch point.
    const int32_t direction = in.swipeDirection(id);
    swipeDirection = direction;
    if (direction != 0) in.clearTouchPoint(id);
    if (swipeDirection == 1) in.lastRadioStation();
    else if (swipeDirection == 2) in.nextRadioStation();
    if (!(in.soundFlags() & 0x20u)) animation.setAnim(stationAnimation + in.radioStation());
}

void RetailHudBackground::update(double elapsedMs)
{
    if (!photoTaken) return;
    // Background::update: __aeabi_i2d 0x327504, __aeabi_dadd 0x32750c, __aeabi_d2iz 0x327510 (retailD2iz).
    timer = retailD2iz(double(timer) + elapsedMs);
    if (timer > 250) {
        timer = 0;
        photoTaken = false;
    }
}

void RetailHudBackground::draw2d(const std::optional<std::array<int32_t, 2>>& screenDimensions,
                                 RetailHudDrawList& out) const
{
    if (photoTaken) {
        if (!screenDimensions)
            throw std::logic_error("Background::draw2d 0x327568: Application::GetScreenDimensions 0x2d483c was not "
                                   "supplied (RetailHud::Frame::screenDimensions) while photoTaken (+0x38) is set.");
        RetailHudCommand rectangle;
        rectangle.op = RetailHudCommand::Op::drawRectangle;
        rectangle.color = {0xff000000u, 0xff000000u, 0xff000000u, 0xff000000u};
        rectangle.rectangle = {0, 0, (*screenDimensions)[0], (*screenDimensions)[1]};
        out.push_back(rectangle);
    }
    RetailHudElement::draw2d(out);
}

// ---------------------------------------------------------------- CHudManager tables
const std::array<RetailHudComponent, 39> retailHudComponents{{
    {hudAnalogStick, "AnalogStick", {0, 1}, 2},
    {hudWheel, "Wheel", {115}, 1},
    {hudButton44, "VirtualButton", {105, 2, 1}, 3},
    {hudButton48, "VirtualButton", {104, 0, 1}, 3},
    {hudButton52, "VirtualButton", {106, 4, 1}, 3},
    {hudButton56, "VirtualButton", {107, 5, 1}, 3},
    {hudButton60, "VirtualButton", {175, 4, 1}, 3},
    {hudButton64, "VirtualButton", {176, 5, 1}, 3},
    {hudSlide80, "SlideControl", {100, 101, 1}, 3},
    {hudSlide84, "SlideControl", {102, 103, 0}, 3},
    {hudButton88, "VirtualButton", {98, 2, 1}, 3},
    {hudButton92, "VirtualButton", {99, 0, 1}, 3},
    {hudButton96, "VirtualButton", {174, 2, 1}, 3},
    {hudButton100, "VirtualButton", {173, 0, 1}, 3},
    {hudEnterShop, "VirtualButton", {111, 3, 1}, 3},
    {hudEnterCar, "VirtualButton", {2, 2, 1}, 3},
    {hudAttack, "VirtualButton", {3, 0, 1}, 3},
    {hudWeaponSelectorExtra, "AnimatedButton", {0, 6}, 2},
    {hudRadioButton, "AnimatedButton", {42, 11}, 2},
    {hudRetroEffect, "RetroEffect", {}, 0},
    {hudMinimap, "MiniMap", {5, 6, 7, 22}, 4},
    {hudHealth, "HealthBar", {23, 24, 25}, 3},
    {hudArmor, "ArmorBar", {26, 27, 28}, 3},
    {hudCarBar, "CarBar", {112, 113, 114}, 3},
    {hudSpyGauge, "SpyGauge", {140, 141, 143, 109, 177}, 5},
    {hudAmmo, "Ammo", {38}, 1},
    {hudCash, "Cash", {87, 86, 97, 172, -1}, 5},
    {hudWanted, "WantedMeter", {1}, 1},
    {hudRadioToggle, "ToggleButton", {145, 147}, 2},
    {hudRadio, "Radio", {144, 26, 32, 37, 146, 31}, 6},
    {hudWeaponSelector, "AnimatedButton", {15, -1}, 2},
    {hudHitWarning, "HitWarning", {116}, 1},
    {hudSniperSight, "HudElement", {130, 0}, 2},
    {hudButton120, "VirtualButton", {133, 10, 1}, 3},
    {hudButton124, "VirtualButton", {132, 0, 1}, 3},
    {hudBackground, "Background", {131}, 1},
    {hudMessage, "Message", {9, 12, 14}, 3},
    {hudMessage176, "Message", {10, -2, -3}, 3},
    {hudReward, "Reward", {13}, 1},
}};

const std::array<uint16_t, 28> retailHudResetElements{
    hudMinimap, hudRetroEffect, hudSniperSight, hudBackground, hudAnalogStick, hudWheel, hudButton44, hudButton48,
    hudButton52, hudButton56, hudButton60, hudButton64, hudSlide80, hudSlide84, hudButton88, hudButton92,
    hudButton96, hudButton100, hudEnterCar, hudEnterShop, hudAttack, hudWeaponSelectorExtra, hudRadioToggle,
    hudRadio, hudWeaponSelector, hudButton120, hudButton124, hudRadioButton};

const std::array<uint16_t, 39> retailHudDrawables = [] {
    std::array<uint16_t, 39> order{};
    std::copy(retailHudResetElements.begin(), retailHudResetElements.end(), order.begin());
    const std::array<uint16_t, 11> tail{hudHealth, hudArmor, hudCarBar, hudAmmo, hudCash, hudWanted, hudSpyGauge,
                                        hudHitWarning, hudMessage, hudMessage176, hudReward};
    std::copy(tail.begin(), tail.end(), order.begin() + retailHudResetElements.size());
    return order;
}();

const std::array<uint16_t, 16> retailHudUpdatables{
    hudMinimap, hudHealth, hudArmor, hudCarBar, hudAmmo, hudCash, hudWanted, hudSpyGauge, hudHitWarning,
    hudButton120, hudButton124, hudBackground, hudRadioButton, hudMessage, hudMessage176, hudReward};

const char* retailHudSpritePath(int32_t windowWidth)
{
    return windowWidth > 800 ? "./huds.bsprite" : "./huds_2.bsprite";
}

const RetailHudComponent& retailHudComponent(uint16_t slot)
{
    for (const auto& component : retailHudComponents)
        if (component.slot == slot) return component;
    throw std::out_of_range("Not a CHudManager component slot.");
}

// ---------------------------------------------------------------- OG-503 screen mapping
RetailHudAnchor retailHudAnchor(uint16_t slot)
{
    // From huds_2.bsprite's re-placement of each component's frames (HUD.md "Screen mapping"): the right-side
    // frames move 21..37 px left, the frames centred on the 568 canvas (HitWarning 217..355, the sniper sight
    // 44..526) move about half of that, the left-side frames 0..16 px. Ammo paints its frame-local digits from
    // x = 470 (Ammo::draw2d) under the weapon button; Cash, Message, Reward and Background are left.
    switch (retailHudComponent(slot).slot) { // retailHudComponent: an unknown slot throws
    case hudButton44:            // CAR_01_BUTTON_CAR      414..478
    case hudButton48:            // CAR_01_BUTTON_ATTACK   480..549
    case hudButton52:            // CAR_01_PEDAL_GAS       489..554
    case hudButton56:            // CAR_01_PEDAL_BRAKE     412..476
    case hudButton60:            // CAR_03_PEDAL_GAS       499..564
    case hudEnterCar:            // BUTTON_CAR             475..539
    case hudEnterShop:           // BUTTON_INTERACT        451..515
    case hudAttack:              // BUTTON_ATTACK          473..542
    case hudSlide80:             // CAR_02_THROTTLE_BG     502..548
    case hudButton88:            // CAR_02_BUTTON_CAR      416..480
    case hudButton92:            // CAR_02_BUTTON_ATTACK   414..483
    case hudButton96:            // CAR_03_BUTTON_CAR      430..565
    case hudButton100:           // CAR_03_BUTTON_ATTACK   496..565
    case hudButton124:           // SIGHT_ATTACK           487..556
    case hudHealth:              // BAR_LIFE*              382..561
    case hudArmor:               // BAR_ARMOR*             382..560
    case hudCarBar:              // BAR_CAR*               371..558
    case hudAmmo:                // digits from x = 470
    case hudWanted:              // STAR_0n / STAR_APPEAR  320..474
    case hudWeaponSelector:      // FIST .. CAMERA         445..542
    case hudWeaponSelectorExtra: // WEAPON_BG              459..558
        return RetailHudAnchor::right;
    case hudSniperSight: // SIGHT_SNIPER 44..526
    case hudHitWarning:  // HIT_UP / DOWN / LEFT / RIGHT 217..355
        return RetailHudAnchor::centre;
    default:
        return RetailHudAnchor::left;
    }
}

int32_t retailHudScreenShift(RetailHudAnchor anchor, int32_t screenWidth)
{
    const int32_t difference = screenWidth - retailHudCanvasWidth;
    switch (anchor) {
    case RetailHudAnchor::left: return 0;
    case RetailHudAnchor::centre: return difference / 2;
    case RetailHudAnchor::right: return difference;
    }
    throw std::logic_error("retailHudScreenShift: not a RetailHudAnchor.");
}

int32_t retailHudScreenShift(uint16_t slot, int32_t screenWidth)
{
    return retailHudScreenShift(retailHudAnchor(slot), screenWidth);
}

RetailHudCommand retailHudScreenCommand(const RetailHudCommand& command, int32_t shift)
{
    RetailHudCommand moved = command;
    if (!shift) return moved; // a left-anchored component (or the 568 canvas): the command bit for bit
    switch (command.op) {
    case RetailHudCommand::Op::paintFrame:
        // PaintModule 0x349e15 draws under setTransform(1, s_global_transform): a screen translation is the matrix's
        // translation column (irr::core::matrix4 M[12]); an untransformed paint moves by its x.
        if (command.transformed) moved.transform[12] += float(shift);
        else moved.x += shift;
        break;
    case RetailHudCommand::Op::drawMapImage:
        moved.x += shift;
        break;
    case RetailHudCommand::Op::drawRectangle:
        moved.rectangle[0] += shift;
        moved.rectangle[2] += shift;
        break;
    case RetailHudCommand::Op::resetWorldTransform:
    case RetailHudCommand::Op::external:
    case RetailHudCommand::Op::setTextureTransform:
        break;
    }
    return moved;
}

void retailHudBlink(int32_t element, const std::function<RetailHudElement*(uint16_t slot)>& component)
{
    if (static_cast<uint32_t>(element) > 6)
        return; // `cmp r1, #6; bhi`
    struct Target {
        uint16_t slot;
        bool force;
    };
    static const std::vector<Target> targets[7] = {
        {{hudAnalogStick, false}},
        {{hudSlide84, false}, {hudWheel, false}},
        {{hudSlide80, false}, {hudButton52, false}, {hudButton60, false}, {hudButton56, false}, {hudButton64, false}},
        {{hudAttack, false}},
        {{hudEnterCar, true}},
        {{hudEnterShop, true}},
        {{hudWeaponSelector, false}, {hudWeaponSelectorExtra, false}},
    };
    // Resolve every component first: a control object the binding lacks throws before any blink.
    std::vector<std::pair<RetailHudElement*, bool>> elements;
    for (const auto& target : targets[element]) {
        RetailHudElement* resolved = component(target.slot);
        if (!resolved)
            throw std::logic_error("CHudManager::blink(" + std::to_string(element) +
                                   ") 0x323705: HudElement::blink 0x328819 of CHudManager +" +
                                   std::to_string(target.slot) + " (" + retailHudComponent(target.slot).className +
                                   "): the HUD control binding holds no such object.");
        elements.emplace_back(resolved, target.force);
    }
    for (const auto& [resolved, force] : elements)
        resolved->blink(true, force);
}

// ---------------------------------------------------------------- CWalkingHud / CDrivingHud
std::vector<uint16_t> retailWalkingHudShow(uint32_t flags)
{
    std::vector<uint16_t> shown;
    const auto when = [&](unsigned bit, std::initializer_list<uint16_t> slots) {
        if (flags & (1u << bit)) shown.insert(shown.end(), slots);
    };
    when(0, {hudAnalogStick});
    when(5, {hudEnterCar});
    when(26, {hudEnterShop});
    when(6, {hudAttack});
    when(7, {hudMinimap});
    when(12, {hudHealth});
    when(29, {hudArmor});
    when(27, {hudCarBar});
    when(13, {hudAmmo});
    when(15, {hudCash});
    when(14, {hudWanted});
    when(8, {hudWeaponSelector, hudWeaponSelectorExtra});
    when(25, {hudSpyGauge});
    when(28, {hudHitWarning});
    return shown;
}

std::vector<uint16_t> retailWalkingHudHide()
{
    return {hudAnalogStick, hudEnterCar, hudEnterShop, hudAttack, hudMinimap, hudHealth, hudArmor, hudCarBar,
            hudAmmo, hudCash, hudWanted, hudWeaponSelector, hudWeaponSelectorExtra, hudSpyGauge, hudHitWarning};
}

RetailDrivingHudVisibility retailDrivingHudShow(uint32_t flags, std::optional<int32_t> vehicleMetatype)
{
    RetailDrivingHudVisibility result;
    auto& shown = result.components;
    const auto when = [&](unsigned bit, std::initializer_list<uint16_t> slots) {
        if (flags & (1u << bit)) shown.insert(shown.end(), slots);
    };
    when(0, {hudAnalogStick});
    when(1, {hudWheel});
    when(2, {hudButton52, hudButton56});
    when(3, {hudButton60, hudButton64});
    when(16, {hudButton44});
    when(17, {hudButton48});
    when(22, {hudButton96, hudButton100});
    when(20, {hudSlide80});
    when(21, {hudSlide84});
    when(18, {hudButton88});
    when(19, {hudButton92});
    when(7, {hudMinimap});
    when(8, {hudWeaponSelector, hudWeaponSelectorExtra});
    when(14, {hudWanted});
    when(12, {hudHealth});
    when(29, {hudArmor});
    when(27, {hudCarBar});
    when(13, {hudAmmo});
    when(15, {hudCash});
    when(24, {hudRadioToggle, hudRadio});
    when(25, {hudSpyGauge});
    when(28, {hudHitWarning});
    if (flags & (1u << 4)) {
        result.queriesVehicle = vehicleMetatype.has_value();
        if (vehicleMetatype && (*vehicleMetatype == 39 || *vehicleMetatype == 153 || *vehicleMetatype == 5))
            shown.push_back(hudRadioButton);
    }
    result.accelerometer = flags & (1u << 23);
    return result;
}

RetailDrivingHudVisibility retailDrivingHudHide(uint32_t flags)
{
    RetailDrivingHudVisibility result;
    result.components = {hudAnalogStick, hudButton44, hudButton48, hudWheel, hudButton52, hudButton60, hudButton64,
                         hudButton56, hudSlide80, hudSlide84, hudButton88, hudButton92, hudButton96, hudButton100,
                         hudMinimap, hudWeaponSelector, hudWeaponSelectorExtra, hudWanted, hudHealth, hudArmor,
                         hudCarBar, hudAmmo, hudCash, hudRadioToggle, hudRadio, hudSpyGauge, hudHitWarning,
                         hudRadioButton};
    result.accelerometer = flags & (1u << 23);
    return result;
}

// CSniperHud::show 0x325b24 and CCameraHud::show 0x322c5c run CWalkingHud::show 0x3256dd's bit chain first.
std::vector<uint16_t> retailSniperHudShow(uint32_t flags)
{
    auto shown = retailWalkingHudShow(flags);
    if (flags & (1u << 30)) shown.insert(shown.end(), {hudSniperSight, hudButton120, hudButton124});
    return shown;
}

std::vector<uint16_t> retailSniperHudHide()
{
    auto hidden = retailWalkingHudHide();
    hidden.insert(hidden.end(), {hudSniperSight, hudButton120, hudButton124});
    return hidden;
}

std::vector<uint16_t> retailCameraHudShow(uint32_t flags)
{
    auto shown = retailWalkingHudShow(flags);
    if (flags & (1u << 31)) shown.insert(shown.end(), {hudBackground, hudButton120, hudButton124});
    return shown;
}

std::vector<uint16_t> retailCameraHudHide()
{
    auto hidden = retailWalkingHudHide();
    hidden.insert(hidden.end(), {hudBackground, hudButton120, hudButton124});
    return hidden;
}

// ---------------------------------------------------------------- OG-277 setThrottleMode / setSteeringMode
uint32_t retailHudThrottleFlags(uint32_t flags, int32_t mode)
{
    if (mode == 0x1c0000) return (flags | 0x1c0000u) & 0xffbcfff3u;
    if (mode == 0x400008 || mode == 0x30004) {
        if (flags & (1u << 23)) return (flags | 0x400008u) & 0xffe0fffbu;
        return (flags | 0x30004u) & 0xffa3fff7u;
    }
    return flags;
}

RetailSteeringFlags retailHudSteeringFlags(uint32_t flags, int32_t mode)
{
    if (mode == 0x200000) flags = (flags | uint32_t(mode)) & 0xff7ffffcu;
    else if (mode == 0x800000) flags = (flags | uint32_t(mode)) & 0xffdffffcu;
    else if (mode == 2) flags = (flags | 2u) & 0xff5ffffeu;
    else flags = (flags | 1u) & 0xff5ffffdu;
    RetailSteeringFlags out{flags, std::nullopt};
    if (mode == 0x800000) {
        if ((flags & 0x30004u) == 0x30004u) out.throttle = 0x400008; // 0x2ebdb6: r1 = [0x2ebe04] 0x400008
    } else if ((flags & 0x400008u) == 0x400008u) {
        out.throttle = 0x30004; // 0x2ebdec: r1 = [0x2ebe0c] 0x30004
    }
    return out;
}

// ---------------------------------------------------------------- CHudManager::update
uint32_t retailHudRadioFlags(bool radioToggled, uint32_t radioFlags)
{
    return radioToggled ? radioFlags & ~1u : radioFlags | 1u;
}

RetailDrivingMenuFlags retailDrivingHudMenuFlags(uint32_t flags, int32_t menuDepth, bool blockingTutorialCurrent)
{
    const uint32_t old = flags;
    if (menuDepth == 0) flags |= 0x1000000u | 16u;
    else if (!blockingTutorialCurrent) flags &= ~(0x1000000u | 16u);
    return {flags, ((old >> 24) & 1u) != ((flags >> 24) & 1u)};
}

void retailHudRouteTouches(const std::vector<RetailHudElement*>& elements, RetailHudTouchScreen& screen,
                           RetailHudTouchReceiver* defaultReceiver, double elapsedMs)
{
    std::vector<int32_t> used;
    for (auto* element : elements) {
        const auto touch = screen.touchInitiatedIn(element->screenRegion());
        if (touch != -1) {
            if (element->isVisible()) {
                element->blink(false, false);
                element->processTouch(touch);
                used.push_back(touch);
            }
        } else if (element->isUsed()) {
            element->blink(false, false);
            element->processTouchRelease();
        }
        // CHudManager::update: __aeabi_d2iz 0x3244a4 (retailD2iz) into HudElement::updateBlinkTimer 0x32884d.
        if (element->isVisible() && element->isBlinking()) element->updateBlinkTimer(retailD2iz(elapsedMs));
        element->wasInRegionLastFrame = screen.touchIn(element->screenRegion()) != -1;
    }
    std::sort(used.begin(), used.end());
    const auto ids = screen.touchIds();
    if (!defaultReceiver) return;
    if (used.size() < ids.size()) {
        // The first touch, in list order, that differs from the sorted used list position by position.
        for (size_t i = 0; i < ids.size(); ++i) {
            if (i >= used.size() || ids[i] != used[i]) {
                defaultReceiver->processTouch(ids[i]);
                break;
            }
        }
    } else if (defaultReceiver->isUsed()) {
        defaultReceiver->processTouchRelease();
    }
}

// ---------------------------------------------------------------- composite HUD
RetailHud::RetailHud(const RetailSprite& spriteTables)
    : health(spriteTables, 23, 24, 25), armor(spriteTables, 26, 27, 28), carBar(spriteTables, 112, 113, 114),
      spyGauge(spriteTables, retailHudComponent(hudSpyGauge).args[0], retailHudComponent(hudSpyGauge).args[1],
               retailHudComponent(hudSpyGauge).args[2], retailHudComponent(hudSpyGauge).args[3],
               retailHudComponent(hudSpyGauge).args[4]),
      ammo(38), message172(9, 12, 14), message176(10, -2, -3),
      wanted(spriteTables, retailHudComponent(hudWanted).args[0]),
      weaponSelector(spriteTables, retailHudComponent(hudWeaponSelector).args[0],
                     retailHudComponent(hudWeaponSelector).args[1]),
      weaponSelectorExtra(spriteTables, retailHudComponent(hudWeaponSelectorExtra).args[0],
                          retailHudComponent(hudWeaponSelectorExtra).args[1]),
      radioButton(spriteTables, retailHudComponent(hudRadioButton).args[0], retailHudComponent(hudRadioButton).args[1]),
      cash(retailHudComponent(hudCash).args[0], retailHudComponent(hudCash).args[1], retailHudComponent(hudCash).args[2],
           retailHudComponent(hudCash).args[3], retailHudComponent(hudCash).args[4]),
      hitWarning(retailHudComponent(hudHitWarning).args[0]),
      radioToggle(spriteTables, retailHudComponent(hudRadioToggle).args[0], retailHudComponent(hudRadioToggle).args[1]),
      radio(spriteTables, retailHudComponent(hudRadio).args), background(retailHudComponent(hudBackground).args[0]),
      sniperSight(retailHudComponent(hudSniperSight).args[0], retailHudComponent(hudSniperSight).args[1] != 0),
      retroEffectElement(0, true),
      targetMarkerState(std::make_unique<RetailTargetMarker>()), mapState(std::make_unique<RetailMapState>()),
      sprite(&spriteTables)
{
    // MiniMap(sprite, 5, 6, 7, 22) runs TargetMarker::init(sprite, 6, 7). The Map texture size stays
    // unset until the caller loads the map bitmap and calls setMap.
    const auto& args = retailHudComponent(hudMinimap).args;
    minimapComponent = std::make_unique<RetailMiniMap>(spriteTables, *targetMarkerState, args[0], args[1], args[2],
                                                       args[3]);
    for (const auto& component : retailHudComponents)
        if (std::string_view(component.className) == "VirtualButton")
            buttons[component.slot / 4].emplace(spriteTables, component.args[0], component.args[1], component.args[2] != 0);
}

void RetailHud::bindInput(RetailHudInput* value)
{
    for (auto& button : buttons)
        if (button) button->input = value;
    radioToggle.input = value;
    radio.input = value;
    minimapComponent->element.input = value; // OG-478: MiniMap is VirtualButton type 7 (the pause button)
    // OG-141b: the AnimatedButtons are VirtualButtons; Cash::draw2d's StringManager and the routing pass.
    weaponSelector.input = weaponSelectorExtra.input = radioButton.input = value;
    input = value;
}

void RetailHud::updateManager(double elapsedMs, const std::function<RetailHudElement*(uint16_t)>& control)
{
    updateRadioFlags(); // 0x3243aa..0x3243ee
    if (locked) return; // `ldrb [+0xd0]`
    std::vector<RetailHudElement*> elements;
    for (const auto slot : retailHudResetElements) {
        RetailHudElement* owned = element(slot);
        if (!owned && control) owned = control(slot);
        if (!owned)
            throw std::logic_error("CHudManager::update 0x324399: the resetElements routing pass reaches CHudManager +" +
                                   std::to_string(slot) + " (" + retailHudComponent(slot).className +
                                   "), which no control binding supplies.");
        elements.push_back(owned);
    }
    // Application +0x2c TouchScreenBase vt+0x38 / vt+0x3c / vt+0x54 through the bound input.
    struct Screen final : RetailHudTouchScreen {
        RetailHudInput& in;
        explicit Screen(RetailHudInput& value) : in(value) {}
        int32_t touchInitiatedIn(const std::array<float, 4>& region) override { return in.touchInitiatedIn(region); }
        int32_t touchIn(const std::array<float, 4>& region) override { return in.touchIn(region); }
        std::vector<int32_t> touchIds() override { return in.touchIds(); }
    } screen(boundInput(input, "CHudManager::update 0x324399 (Application +0x2c TouchScreenBase)"));
    retailHudRouteTouches(elements, screen, defaultReceiver, elapsedMs); // +0xcc
}

RetailHud::~RetailHud() = default;
RetailHud::RetailHud(RetailHud&&) noexcept = default;
RetailHud& RetailHud::operator=(RetailHud&&) noexcept = default;

RetailHudElement* RetailHud::element(uint16_t slot)
{
    return const_cast<RetailHudElement*>(std::as_const(*this).element(slot));
}

const RetailHudElement* RetailHud::element(uint16_t slot) const
{
    if (slot == hudHealth) return &health;
    if (slot == hudArmor) return &armor;
    if (slot == hudCarBar) return &carBar;
    if (slot == hudSpyGauge) return &spyGauge;
    if (slot == hudAmmo) return &ammo;
    if (slot == hudMinimap) return &minimapComponent->element;
    if (slot == hudWanted) return &wanted;
    if (slot == hudWeaponSelector) return &weaponSelector;
    if (slot == hudWeaponSelectorExtra) return &weaponSelectorExtra;
    if (slot == hudRadioButton) return &radioButton;
    if (slot == hudHitWarning) return &hitWarning;
    if (slot == hudRetroEffect) return &retroEffectElement;
    if (slot == hudRadioToggle) return &radioToggle;
    if (slot == hudBackground) return &background;
    if (slot == hudRadio) return &radio;
    if (slot == hudSniperSight) return &sniperSight;
    if (slot == hudCash) return &cash;
    if (slot / 4 < buttons.size() && buttons[slot / 4]) return &*buttons[slot / 4];
    if (controls) return controls->controlElement(slot); // OG-328
    return nullptr;
}

void RetailHud::bindControls(RetailHudControls* value)
{
    if (walkingHud.visible || drivingHud.visible || sniperHud.visible || cameraHud.visible)
        throw std::logic_error("RetailHud::bindControls: CHudManager::CHudManager 0x324c85 builds AnalogStick, Wheel "
                               "and SlideControl before any IHud show; this HUD is already visible.");
    controls = value;
    applyScreenShifts(); // OG-503: the bound control elements' regions follow the screen too
}

void RetailHud::setScreenWidth(int32_t width)
{
    if (width <= 0)
        throw std::invalid_argument("RetailHud::setScreenWidth: the HUD screen width must be positive (" +
                                    std::to_string(width) + ").");
    presentedWidth = width;
    applyScreenShifts();
}

void RetailHud::applyScreenShifts()
{
    for (const auto& component : retailHudComponents) {
        // element(): the owned HudElements and the bound control elements; Message / Reward have none here.
        if (RetailHudElement* owned = element(component.slot))
            owned->screenShiftX = retailHudScreenShift(component.slot, presentedWidth);
    }
}

void RetailHud::setVisible(const std::vector<uint16_t>& slots, bool visible)
{
    for (const auto slot : slots) {
        RetailHudElement* element = this->element(slot);
        if (visible) {
            // ArmorBar::show 0x327231 is empty; Radio::show 0x32a661 reads the SoundManager (OG-141).
            if (slot == hudArmor) continue;
            if (slot == hudRadio) radio.show();
            else if (element) element->show();
            else externalVisible[slot / 4] = true;
        } else {
            if (element) element->hide();
            else externalVisible[slot / 4] = false;
        }
    }
}

void RetailHud::showHud(HudState& hud, std::optional<int32_t> vehicleMetatype)
{
    hud.visible = true;
    if (&hud == &walkingHud) setVisible(retailWalkingHudShow(hud.flags), true);
    else if (&hud == &drivingHud) setVisible(retailDrivingHudShow(hud.flags, vehicleMetatype).components, true);
    else if (&hud == &sniperHud) setVisible(retailSniperHudShow(hud.flags), true);
    else setVisible(retailCameraHudShow(hud.flags), true);
}

void RetailHud::hideHud(HudState& hud)
{
    hud.visible = false;
    if (&hud == &walkingHud) setVisible(retailWalkingHudHide(), false);
    else if (&hud == &drivingHud) setVisible(retailDrivingHudHide(hud.flags).components, false);
    else if (&hud == &sniperHud) setVisible(retailSniperHudHide(), false);
    else setVisible(retailCameraHudHide(), false);
}

RetailHud::ActiveHud RetailHud::activeHud() const
{
    if (active == &walkingHud) return ActiveHud::walking;
    if (active == &drivingHud) return ActiveHud::driving;
    return active == &sniperHud ? ActiveHud::sniper : ActiveHud::camera;
}

void RetailHud::sniping(const std::function<int32_t()>& weaponType)
{
    const bool wasVisible = active->visible; // vt+8 isVisible
    hideActive();                            // vt+4 hide
    const int32_t type = weaponType();       // GetPlayer()->getWeapon()->getWeaponType()
    active = type == 9 ? &cameraHud : &sniperHud;
    if (wasVisible) showActive(std::nullopt); // vt+0 show (the sniper / camera show reads no vehicle)
}

void RetailHud::storeThrottleMode(int32_t mode)
{
    throttle = mode; // `str r1, [r0, #0x1c]`
    drivingHud.flags = retailHudThrottleFlags(drivingHud.flags, mode);
}

std::optional<int32_t> RetailHud::storeSteeringMode(int32_t mode)
{
    steering = mode; // `str r1, [r4, #0x18]`
    const auto edit = retailHudSteeringFlags(drivingHud.flags, mode);
    drivingHud.flags = edit.flags;
    return edit.throttle;
}

void RetailHud::setRadioToggle(bool toggled)
{
    radioToggle.toggled = toggled;                     // `strb toggled, [+0x68, #0x40]`
    if (toggled) radio.radioFlags &= ~1u;              // `bics` on +0x6c +0x54
    else radio.radioFlags |= 1u;                       // `orrs`
}

void RetailHud::show(std::optional<int32_t> vehicleMetatype) { showActive(vehicleMetatype); }

void RetailHud::hide()
{
    // CHudManager::hide 0x323d68: the vt+0x20 reset (HudElement::reset 0x325e29) on every resetElement this port
    // owns; bound (bindControls), AnalogStick::reset 0x326431 / SlideControl::reset 0x32b1dd override it.
    for (const auto slot : retailHudResetElements)
        if (auto* owned = element(slot)) owned->reset();
    hideActive();
}

void RetailHud::walking(std::optional<int32_t> vehicleMetatype)
{
    const bool wasVisible = active->visible;
    hideActive();
    active = &walkingHud;
    if (wasVisible) showActive(vehicleMetatype);
}

void RetailHud::driving(std::optional<int32_t> vehicleMetatype)
{
    const bool wasVisible = active->visible;
    hideActive();
    active = &drivingHud;
    if (wasVisible) showActive(vehicleMetatype);
}

bool RetailHud::componentVisible(uint16_t slot) const
{
    if (slot == hudMessage) return message172.isDisplayed();
    if (slot == hudMessage176) return message176.isDisplayed();
    if (const auto* owned = element(slot)) return owned->isVisible();
    return slot / 4 < externalVisible.size() && externalVisible[slot / 4];
}

// ---------------------------------------------------------------- OG-189 CHudManager entry points
bool RetailHud::isNearShop() const
{
    return active == &walkingHud && buttons[hudEnterShop / 4]->isVisible();
}

void RetailHud::nearShop()
{
    if (active != &walkingHud) return;
    if (walkingHud.visible) buttons[hudEnterShop / 4]->show();
    walkingHud.flags |= 1u << 26;
}

void RetailHud::notNearShop()
{
    if (active != &walkingHud) return;
    buttons[hudEnterShop / 4]->hide();
    walkingHud.flags &= ~(1u << 26);
}

void RetailHud::nearCar()
{
    if (active != &walkingHud) return;
    if (walkingHud.visible) buttons[hudEnterCar / 4]->show();
    walkingHud.flags |= 1u << 5;
}

void RetailHud::notNearCar()
{
    if (active != &walkingHud) return;
    buttons[hudEnterCar / 4]->hide();
    walkingHud.flags &= ~(1u << 5);
}

void RetailHud::toggleWeaponSelector(bool show)
{
    for (auto* hud : {&walkingHud, &drivingHud}) {
        if (show) {
            hud->flags |= 1u << 8;
            weaponSelector.show();
            weaponSelectorExtra.show();
            hud->flags |= 1u << 13;
            ammo.show();
        } else {
            hud->flags &= ~(1u << 8);
            weaponSelector.hide();
            weaponSelectorExtra.hide();
            hud->flags &= ~(1u << 13);
            ammo.hide();
        }
    }
}

void RetailHud::showCash(bool show)
{
    if (show) active->flags |= 1u << 15;
    else active->flags &= ~(1u << 15);
}

void RetailHud::retroEffect(bool enabled)
{
    if (enabled) retroEffectElement.show();
    else retroEffectElement.hide();
}

void RetailHud::showSpyGauge(bool show)
{
    // CWalkingHud::showSpyGauge 0x325951, then CDrivingHud::showSpyGauge 0x322fa1: the same body on each
    // IHud (vt+0x10 show / vt+0xc hide of CHudManager +152, then +8 |= 0x02000000 or &= 0xfdffffff).
    for (auto* hud : {&walkingHud, &drivingHud}) {
        if (show) {
            spyGauge.show();
            hud->flags |= 1u << 25;
        } else {
            spyGauge.hide();
            hud->flags &= ~(1u << 25);
        }
    }
}

void RetailHud::update(const Frame& frame, std::vector<RetailHudText>& texts)
{
    minimapComponent->update(frame.minimap ? frame.minimap->followed : nullptr);
    if (frame.playerPresent) health.updateHealth(frame.health, frame.maxHealth, frame.elapsedMs);
    armor.updateArmor(frame.playerPresent ? frame.contextArmor : std::nullopt, drivingActive());
    if (frame.playerPresent && frame.inVehicle) carBar.updateCar(frame.vehicleHealth, frame.vehicleMaxHealth);
    // Ammo::update 0x325ed9 is `bx lr`. OG-141b Cash::update 0x327bbd.
    cash.update(frame.playerPresent ? std::optional<int32_t>(frame.playerCash) : std::nullopt);
    wanted.update(*sprite, frame.wantedCopCount);
    spyGauge.update(frame.elapsedMs);   // SpyGauge::update 0x32b901 (empty)
    hitWarning.update(frame.elapsedMs); // HitWarning::update 0x3284e8
    buttons[hudButton120 / 4]->update(); // OG-141 VirtualButton::update 0x32c475
    buttons[hudButton124 / 4]->update();
    background.update(frame.elapsedMs); // Background::update 0x3274f0 (OG-277)
    radioButton.update(*sprite);        // OG-141b AnimatedButton::update 0x327035
    message172.update(*sprite, frame.elapsedMs, frame.inCinematic, texts);
    message176.update(*sprite, frame.elapsedMs, frame.inCinematic, texts);
    if (rewardSource) rewardSource->updateReward(frame.elapsedMs); // OG-141b Reward::update 0x32addd
}

RetailHudDrawList RetailHud::draw(const Frame& frame) const
{
    RetailHudDrawList out;
    for (const auto slot : retailHudDrawables) drawSlot(slot, frame, out);
    return out;
}

RetailHudDrawList RetailHud::draw(const Frame& frame, RetailSpriteGlobals& spriteGlobals) const
{
    std::vector<uint16_t> issuers;
    return draw(frame, spriteGlobals, issuers);
}

RetailHudDrawList RetailHud::draw(const Frame& frame, RetailSpriteGlobals& spriteGlobals,
                                  std::vector<uint16_t>& issuers) const
{
    RetailHudDrawList out;
    issuers.clear();
    // A paint under the application's s_global_transform (PaintModule 0x349e15 reads it per module, literal
    // 0x34a008). s_global_color is NULL outside the five widgets' own draw2d (retail_sprite_globals.h), which set
    // their own tint on their commands.
    const auto inherit = [&](RetailHudCommand& command) {
        if (command.op != RetailHudCommand::Op::paintFrame) return;
        if (spriteGlobals.color)
            throw std::logic_error("ASprite::s_global_color set outside HudElement / HitWarning / AnalogStick / "
                                   "AnimatedButton / SlideControl::draw2d is not modelled.");
        if (command.transformed)
            throw std::logic_error("RetailHud::draw: a paint other than TargetMarker::draw / Wheel::draw2d set its "
                                   "own s_global_transform.");
        if (!spriteGlobals.isIdentity()) {
            command.transformed = true;
            command.transform = spriteGlobals.transform;
        }
    };
    for (const auto slot : retailHudDrawables) {
        const auto first = out.size();
        drawSlot(slot, frame, out);
        // The paints that store their own s_global_transform and then the identity: MiniMap::draw2d 0x32a0f9 ends
        // with TargetMarker::draw 0x32be75 (two paints when enabled; MiniMap paints nothing when it returns early),
        // and a used Wheel::draw2d 0x32ccf5 (flags 1 and 2) is one paint. Everything before them inherits.
        std::size_t owned = 0;
        if (slot == hudMinimap && out.size() > first && targetMarkerState->enabled) owned = 2;
        if (slot == hudWheel) {
            const RetailHudElement* wheel = controls ? controls->controlElement(slot) : nullptr;
            if (!wheel && componentVisible(slot))
                throw std::logic_error("Wheel::draw2d 0x32ccf5 is not bound (RetailHud::bindControls): its "
                                       "s_global_transform store (0x32ceb6) is unknown.");
            if (wheel && (wheel->flags & 3u) == 3u) owned = 1;
        }
        if (out.size() - first < owned)
            throw std::logic_error("RetailHud::draw: fewer TargetMarker::draw / Wheel::draw2d paints than expected.");
        for (auto i = first; i < out.size() - owned; ++i) inherit(out[i]);
        if (owned) spriteGlobals.restoreIdentity(); // 0x32c18e / 0x32ceb6
        issuers.resize(out.size(), slot); // OG-503: the slot of this component's commands
    }
    return out;
}

void RetailHud::drawSlot(uint16_t slot, const Frame& frame, RetailHudDrawList& out) const
{
    {
        if (slot == hudHealth) health.drawBar(out);
        else if (slot == hudArmor) armor.drawBar(out);
        else if (slot == hudCarBar) carBar.drawCarBar(frame.playerPresent, frame.inVehicle, out);
        else if (slot == hudAmmo) ammo.draw2d(*sprite, frame.weapon, out);
        else if (slot == hudWanted) wanted.draw2d(*sprite, frame.wantedLevel, out);
        else if (slot == hudSpyGauge) spyGauge.draw2d(frame.playerPresent, out);
        else if (slot == hudMinimap) {
            if (frame.minimap) minimapComponent->draw2d(*mapState, *targetMarkerState, *frame.minimap, out);
        }
        else if (slot == hudWeaponSelector) weaponSelector.draw2d(*sprite, out);
        else if (slot == hudWeaponSelectorExtra) weaponSelectorExtra.draw2d(*sprite, out);
        else if (slot == hudRadioButton) radioButton.draw2d(*sprite, out); // OG-141b AnimatedButton::draw2d 0x327059
        else if (slot == hudCash) cash.draw2d(*sprite, frame.playerPresent, input, out); // OG-141b 0x327be9
        else if (slot == hudReward && rewardSource) // OG-141b Reward::draw2d 0x32adb1
            retailHudRewardDraw2d(*sprite, frame.inCinematic, rewardSource->rewardActive(),
                                  rewardSource->rewardAnimation(), rewardSource->rewardCash(), frame.playerPresent, input,
                                  out);
        else if (slot == hudHitWarning) hitWarning.draw2d(out);
        else if (slot == hudRadioToggle) radioToggle.draw2d(out);
        else if (slot == hudBackground) background.draw2d(frame.screenDimensions, out);
        else if (slot == hudRadio) radio.draw2d(*sprite, out); // OG-141 Radio::draw2d 0x32a7e1
        else if (slot == hudSniperSight) sniperSight.draw2d(out);
        else if (slot == hudMessage) message172.draw2d(*sprite, out);
        else if (slot == hudMessage176) message176.draw2d(*sprite, out);
        else if (buttons[slot / 4]) buttons[slot / 4]->draw2d(out);
        else if (controls && controls->controlElement(slot)) controls->draw2d(slot, *sprite, out); // OG-328
        else {
            RetailHudCommand external;
            external.op = RetailHudCommand::Op::external;
            external.component = slot;
            out.push_back(external);
        }
    }
}
