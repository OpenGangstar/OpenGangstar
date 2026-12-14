// OG-123 HUD manager tests. Every expectation in retail_hud_original.inc is a trace of the original
// libsanangeles.so HUD code executed under unicorn (port/build/reviews/OG-123/og123_oracle.py, HUD.md).
#include "retail_hud.h"
#include "retail_hud_test_input.h"
#include "filesystem.h"
#include "IFileStream.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Cmd {
    int op;
    int32_t frame, x, y, flags;
    uint32_t color;
    std::array<int32_t, 4> clip;
    bool transformed;
    std::array<uint32_t, 16> transform;
    uint16_t component;
};
struct Text {
    int32_t slot;
    bool byId;
    int32_t id;
    const char* text;
};
struct OriginalElementCase {
    int32_t frame;
    bool hand;
    uint32_t ctorFlags, flags;
    int32_t timer;
    std::vector<Cmd> draws;
};
struct OriginalAmmoCase {
    bool weapon;
    int32_t ammoType, total, clip;
    bool visible;
    std::array<int32_t, 10> reserveDigits, clipDigits;
    int32_t separator;
    std::vector<Cmd> draws;
};
struct OriginalMarkerCase {
    bool enabled;
    uint32_t angle;
    int32_t x, y;
    std::vector<Cmd> draws;
};
struct MessageState {
    int32_t timer, anim, text, timed, untimed, pending, aoAnim;
    uint32_t aoFrame;
    int32_t displayed;
};
struct MessageStep {
    int kind;
    int32_t a, b;
    const char* string;
    MessageState state;
    std::vector<Text> texts;
    std::vector<Cmd> draws;
};
struct OriginalMessageScript {
    const char* name;
    std::vector<MessageStep> steps;
};
struct OriginalShowCase {
    bool walking;
    uint32_t ctorFlags, flags;
    int32_t metatype;
    std::vector<uint16_t> shown;
    bool queried, accelerometer;
    std::vector<uint16_t> hidden;
    bool disableAccelerometer;
};
struct OriginalComponent {
    uint16_t slot;
    const char* className;
    std::vector<int32_t> args;
};
struct OriginalManagerFields {
    int32_t steering, throttle;
    const char* sprite;
    const char* sprite800;
    int32_t spriteByte33, locked;
    bool activeIsWalking;
};
struct ElementIn {
    uint32_t flags;
    int32_t timer;
};
struct ElementOut {
    uint32_t flags;
    int32_t timer;
    bool inRegion;
};
struct OriginalUpdateCase {
    bool locked, toggled, driving, visible;
    int32_t depth;
    bool tutorial;
    uint32_t oldFlags;
    std::vector<ElementIn> elements;
    std::map<int, int32_t> touches;
    std::vector<int32_t> ids;
    int receiver;
    bool inRegion, reshow;
    uint32_t newFlags, radioFlags;
    std::vector<ElementOut> after;
    int32_t receiverTouch;
    bool receiverRelease;
};
struct GaugeStep {
    int32_t a, b, elapsed;
    uint32_t flags;
    int32_t fillLeft, hideFill;
    uint64_t blink;
    std::vector<Cmd> draws;
};
struct OriginalGauge {
    std::array<int32_t, 7> ctor;
    std::vector<GaugeStep> steps;
};
struct OriginalCompositeFrame {
    const char* label;
    int32_t health, maxHealth, armor, ammoType, total, clip, vehicleHealth, vehicleMax;
    std::vector<Text> texts;
    std::vector<Cmd> draws;
};
#include "retail_hud_original.inc"

uint32_t bits(float value)
{
    uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
float fromBits(uint32_t value)
{
    float out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}

RetailHudCommand toCommand(const Cmd& c)
{
    RetailHudCommand out;
    out.op = RetailHudCommand::Op(c.op);
    out.frame = c.frame;
    out.x = c.x;
    out.y = c.y;
    out.flags = c.flags;
    out.tinted = c.color != 0;
    if (out.tinted) out.color = {c.color, c.color, c.color, c.color};
    out.clip = c.clip;
    out.transformed = c.transformed;
    for (size_t i = 0; i < 16; ++i) out.transform[i] = fromBits(c.transform[i]);
    out.component = c.component;
    return out;
}

// OG-277: a native command as a trace row (the ToggleButton +0x68 / Background +0x74 splice below).
Cmd fromCommand(const RetailHudCommand& c)
{
    Cmd out{};
    out.op = int(c.op);
    out.frame = c.frame;
    out.x = c.x;
    out.y = c.y;
    out.flags = c.flags;
    out.color = c.tinted ? c.color[0] : 0;
    out.clip = c.clip;
    out.transformed = c.transformed;
    for (size_t i = 0; i < 16; ++i) out.transform[i] = bits(c.transform[i]);
    out.component = c.component;
    return out;
}

// OG-277: the OG-189 / composite traces ran ToggleButton +0x68 and Background +0x74 as endpoints (an external
// slot command each). Both are ported now; their draw2d is checked against original execution in
// world_host_hud (og277_oracle.py photo), so the external slot command is replaced by the native draw2d output.
// OG-141: the same for Radio +0x6c (world_host_hud checks its draw2d against og141_oracle.py radio).
void spliceNative(const RetailHud& hud, const RetailSprite& sprite, const Cmd& c, std::vector<Cmd>& want)
{
    RetailHudDrawList native;
    if (c.component == hudRadioToggle) hud.radioToggle.draw2d(native);
    else if (c.component == hudRadio) hud.radio.draw2d(sprite, native);
    else hud.background.draw2d(std::nullopt, native);
    for (const auto& n : native) want.push_back(fromCommand(n));
}

std::string describe(const RetailHudCommand& c)
{
    std::ostringstream s;
    s << "{op " << int(c.op) << " frame " << c.frame << " @" << c.x << "," << c.y << " flags " << c.flags;
    if (c.tinted) s << " color " << std::hex << c.color[0] << std::dec;
    s << " clip " << c.clip[0] << "," << c.clip[1] << "," << c.clip[2] << "," << c.clip[3];
    if (c.transformed) {
        s << " transform";
        for (const auto v : c.transform) s << " " << std::hex << bits(v) << std::dec;
    }
    if (c.op == RetailHudCommand::Op::external) s << " component " << c.component;
    return s.str() + "}";
}

void expectDraws(const std::string& where, const RetailHudDrawList& actual, const std::vector<Cmd>& expected)
{
    std::vector<RetailHudCommand> want;
    for (const auto& c : expected) want.push_back(toCommand(c));
    if (actual == want) return;
    std::ostringstream s;
    s << where << ": draw list differs\n  expected:";
    for (const auto& c : want) s << "\n    " << describe(c);
    s << "\n  actual:";
    for (const auto& c : actual) s << "\n    " << describe(c);
    throw std::runtime_error(s.str());
}

void expectTexts(const std::string& where, const std::vector<RetailHudText>& actual, const std::vector<Text>& expected)
{
    std::vector<RetailHudText> want;
    for (const auto& t : expected)
        want.push_back({t.slot, t.byId, t.id, t.byId || !t.text ? std::nullopt : std::optional<std::string>(t.text)});
    if (actual == want) return;
    std::ostringstream s;
    s << where << ": setText calls differ (expected " << want.size() << ", actual " << actual.size() << ")";
    throw std::runtime_error(s.str());
}

template <class A, class B>
void expectEqual(const std::string& where, const A& actual, const B& expected)
{
    if (!(actual == expected)) {
        std::ostringstream s;
        s << where << ": expected " << expected << ", got " << actual;
        throw std::runtime_error(s.str());
    }
}

size_t checks = 0;

// ---------------------------------------------------------------- tables (no assets)
void managerTables()
{
    expectEqual("component count", retailHudComponents.size(), originalComponents.size());
    for (size_t i = 0; i < originalComponents.size(); ++i) {
        const auto& want = originalComponents[i];
        const auto& have = retailHudComponents[i];
        const auto where = "component " + std::to_string(i);
        expectEqual(where + " slot", have.slot, want.slot);
        expectEqual(where + " class", std::string(have.className), std::string(want.className));
        expectEqual(where + " arity", size_t(have.argCount), want.args.size());
        for (size_t k = 0; k < want.args.size(); ++k) expectEqual(where + " arg", have.args[k], want.args[k]);
        ++checks;
    }
    expectEqual("reset order", std::vector<uint16_t>(retailHudResetElements.begin(), retailHudResetElements.end()) ==
                                   originalResetOrder, true);
    expectEqual("draw order", std::vector<uint16_t>(retailHudDrawables.begin(), retailHudDrawables.end()) ==
                                  originalDrawOrder, true);
    expectEqual("composite draw order", originalCompositeDrawOrder == originalDrawOrder, true);
    expectEqual("update order", std::vector<uint16_t>(retailHudUpdatables.begin(), retailHudUpdatables.end()) ==
                                    originalUpdateOrder, true);
    expectEqual("steering", retailHudInitialSteeringMode, originalManagerFields.steering);
    expectEqual("throttle", retailHudInitialThrottleMode, originalManagerFields.throttle);
    expectEqual("sprite 1024", std::string(retailHudSpritePath(1024)), std::string(originalManagerFields.sprite));
    expectEqual("sprite 800", std::string(retailHudSpritePath(800)), std::string(originalManagerFields.sprite800));
    expectEqual("initial active hud", originalManagerFields.activeIsWalking, true);
    checks += 9;
}

void hudShow()
{
    for (size_t i = 0; i < originalShowCases.size(); ++i) {
        const auto& c = originalShowCases[i];
        const auto where = std::string("show case ") + std::to_string(i);
        expectEqual(where + " ctor flags", c.walking ? retailWalkingHudInitialFlags : retailDrivingHudInitialFlags,
                    c.ctorFlags);
        if (c.walking) {
            expectEqual(where + " shown", retailWalkingHudShow(c.flags) == c.shown, true);
            expectEqual(where + " hidden", retailWalkingHudHide() == c.hidden, true);
        } else {
            const auto metatype = c.metatype < 0 ? std::nullopt : std::optional<int32_t>(c.metatype);
            const auto shown = retailDrivingHudShow(c.flags, metatype);
            expectEqual(where + " shown", shown.components == c.shown, true);
            expectEqual(where + " queried", shown.queriesVehicle, c.queried);
            expectEqual(where + " accelerometer", shown.accelerometer, c.accelerometer);
            const auto hidden = retailDrivingHudHide(c.flags);
            expectEqual(where + " hidden", hidden.components == c.hidden, true);
            expectEqual(where + " disable accelerometer", hidden.accelerometer, c.disableAccelerometer);
        }
        ++checks;
    }
}

void hudElement()
{
    for (size_t i = 0; i < originalElementCases.size(); ++i) {
        const auto& c = originalElementCases[i];
        RetailHudElement element(c.frame, c.hand);
        expectEqual("element ctor flags", element.flags, c.ctorFlags);
        element.flags = c.flags;
        element.blinkTimer = c.timer;
        RetailHudDrawList out;
        element.draw2d(out);
        expectDraws("element case " + std::to_string(i), out, c.draws);
        ++checks;
    }
}

struct Screen final : RetailHudTouchScreen {
    const OriginalUpdateCase& c;
    explicit Screen(const OriginalUpdateCase& testCase) : c(testCase) {}
    int32_t lookup(const std::array<float, 4>& region, bool use) const
    {
        const auto k = int(region[0] / 10.0f + 0.5f);
        const auto it = c.touches.find(k);
        return use && it != c.touches.end() ? it->second : -1;
    }
    int32_t touchInitiatedIn(const std::array<float, 4>& region) override { return lookup(region, true); }
    int32_t touchIn(const std::array<float, 4>& region) override { return lookup(region, c.inRegion); }
    std::vector<int32_t> touchIds() override { return c.ids; }
};
struct Receiver final : RetailHudTouchReceiver {
    bool used = false;
    int32_t touched = -1;
    bool released = false;
    void processTouch(int32_t id) override { touched = id; }
    void processTouchRelease() override { released = true; }
    bool isUsed() const override { return used; }
};

void hudUpdate()
{
    for (size_t i = 0; i < originalUpdateCases.size(); ++i) {
        const auto& c = originalUpdateCases[i];
        const auto where = "update case " + std::to_string(i);
        expectEqual(where + " radio", retailHudRadioFlags(c.toggled, 0x10), c.radioFlags);
        uint32_t flags = c.oldFlags;
        bool reshow = false;
        if (c.driving && c.visible) {
            const auto rule = retailDrivingHudMenuFlags(c.oldFlags, c.depth, c.tutorial);
            flags = rule.flags;
            reshow = rule.reshow;
        }
        expectEqual(where + " driving flags", flags, c.newFlags);
        expectEqual(where + " reshow", reshow, c.reshow);
        if (!c.locked) {
            std::vector<RetailHudElement> elements;
            for (size_t k = 0; k < c.elements.size(); ++k) {
                elements.emplace_back(int32_t(100 + k), false);
                elements.back().flags = c.elements[k].flags;
                elements.back().blinkTimer = c.elements[k].timer;
                elements.back().touchRegion = {10.0f * k, 0.0f, 10.0f * k + 5, 5.0f};
            }
            std::vector<RetailHudElement*> pointers;
            for (auto& element : elements) pointers.push_back(&element);
            Screen screen(c);
            Receiver receiver;
            receiver.used = c.receiver == 2;
            retailHudRouteTouches(pointers, screen, c.receiver ? &receiver : nullptr, 33.0);
            for (size_t k = 0; k < elements.size(); ++k) {
                expectEqual(where + " element flags", elements[k].flags, c.after[k].flags);
                expectEqual(where + " element timer", elements[k].blinkTimer, c.after[k].timer);
                expectEqual(where + " element region", elements[k].wasInRegionLastFrame, c.after[k].inRegion);
            }
            expectEqual(where + " receiver touch", receiver.touched, c.receiverTouch);
            expectEqual(where + " receiver release", receiver.released, c.receiverRelease);
        }
        ++checks;
    }
}

// ---------------------------------------------------------------- retail sprite cases
void ammo(const RetailSprite& sprite)
{
    for (size_t i = 0; i < originalAmmoCases.size(); ++i) {
        const auto& c = originalAmmoCases[i];
        RetailHudAmmo ammo(38);
        expectEqual("ammo reserve digits", ammo.reserveDigits == c.reserveDigits, true);
        expectEqual("ammo clip digits", ammo.clipDigits == c.clipDigits, true);
        expectEqual("ammo separator", ammo.separatorFrame, c.separator);
        if (c.visible) ammo.show();
        std::optional<RetailHudWeaponAmmo> weapon;
        if (c.weapon) weapon = RetailHudWeaponAmmo{c.ammoType, c.total, c.clip};
        RetailHudDrawList out;
        ammo.draw2d(sprite, weapon, out);
        expectDraws("ammo case " + std::to_string(i), out, c.draws);
        ++checks;
    }
}

void marker(const RetailSprite& sprite)
{
    for (size_t i = 0; i < originalMarkerCases.size(); ++i) {
        const auto& c = originalMarkerCases[i];
        RetailTargetMarker marker;
        marker.enabled = c.enabled;
        marker.angle = fromBits(c.angle);
        marker.x = c.x;
        marker.y = c.y;
        RetailHudDrawList out;
        marker.draw(sprite, out);
        expectDraws("marker case " + std::to_string(i), out, c.draws);
        ++checks;
    }
}

void message(const RetailSprite& sprite)
{
    for (const auto& script : originalMessageScripts) {
        RetailHudMessage message(9, 12, 14);
        bool cinematic = false;
        for (size_t i = 0; i < script.steps.size(); ++i) {
            const auto& step = script.steps[i];
            const auto where = std::string("message ") + script.name + " step " + std::to_string(i);
            std::vector<RetailHudText> texts;
            RetailHudDrawList out;
            if (step.kind == 0) message.setMessage(step.a, step.b, 9);
            else if (step.kind == 1) message.setMessage(step.string, step.b);
            else if (step.kind == 3) cinematic = step.a != 0;
            else {
                message.update(sprite, double(step.a), cinematic, texts);
                message.draw2d(sprite, out);
            }
            expectEqual(where + " timer", message.timer, step.state.timer);
            expectEqual(where + " animation", message.animationId, step.state.anim);
            expectEqual(where + " text", message.textId, step.state.text);
            expectEqual(where + " timed", int(message.timedDisplay), step.state.timed);
            expectEqual(where + " untimed", int(message.untimed), step.state.untimed);
            expectEqual(where + " pending", int(message.pendingMessage), step.state.pending);
            expectEqual(where + " anim object", message.animation.animation, step.state.aoAnim);
            expectEqual(where + " anim frame", bits(message.animation.frame), step.state.aoFrame);
            expectEqual(where + " displayed", int(message.isDisplayed()), step.state.displayed);
            expectTexts(where, texts, step.texts);
            expectDraws(where, out, step.draws);
            ++checks;
        }
    }
}

void gauges(const RetailSprite& sprite)
{
    for (const bool healthBar : {true, false}) {
        const auto& g = healthBar ? originalGauge_health : originalGauge_armor;
        RetailHudBar gauge = healthBar ? RetailHudBar(sprite, 23, 24, 25) : RetailHudBar(sprite, 26, 27, 28);
        const std::array<int32_t, 7> ctor{int32_t(gauge.flags), gauge.fillWidth, gauge.fillLeft, gauge.fillRight,
                                          int32_t(gauge.hideFill), gauge.fillFrame, gauge.overlayFrame};
        expectEqual("gauge ctor", ctor == g.ctor, true);
        gauge.show();
        for (size_t i = 0; i < g.steps.size(); ++i) {
            const auto& s = g.steps[i];
            const auto where = std::string(healthBar ? "health" : "armor") + " step " + std::to_string(i);
            if (healthBar) gauge.updateHealth(s.a, s.b, double(s.elapsed));
            else gauge.updateArmor(s.a, s.b != 0);
            RetailHudDrawList out;
            gauge.drawBar(out);
            uint64_t blink;
            std::memcpy(&blink, &gauge.blinkElapsed, sizeof blink);
            expectEqual(where + " flags", gauge.flags, s.flags);
            expectEqual(where + " fill left", gauge.fillLeft, s.fillLeft);
            expectEqual(where + " hide fill", int(gauge.hideFill), s.hideFill);
            expectEqual(where + " blink", blink, s.blink);
            expectDraws(where, out, s.draws);
            ++checks;
        }
    }
}

// OG-141: the SoundManager reads of Radio::show 0x32a661 (the driving show's bit 24): flags 0, station 0.
// OG-141b: AnimatedButton::update 0x327034 (radioButton +0x80) now runs VirtualButton::update, whose
// TouchScreenBase region reads return -1 as in the oracle (og189_oracle.py TouchScreen vobj), and
// Cash::drawCash 0x327a71 formats through StringManager::formatAmount, which the oracle scripts as "$%d".
using SoundOnlyInput = RetailHudOracleInput; // OG-141b: tests/retail_hud_test_input.h

// The whole HUD over a scripted walking -> driving -> walking session.
void composite(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    SoundOnlyInput input;
    hud.bindInput(&input);
    auto frameOf = [](const OriginalCompositeFrame& f) {
        RetailHud::Frame frame;
        frame.health = f.health;
        frame.maxHealth = f.maxHealth;
        frame.contextArmor = f.armor;
        frame.inVehicle = f.vehicleMax != 0;
        frame.vehicleHealth = f.vehicleHealth;
        frame.vehicleMaxHealth = f.vehicleMax ? f.vehicleMax : 1;
        frame.weapon = RetailHudWeaponAmmo{f.ammoType, f.total, f.clip};
        frame.elapsedMs = 33.0;
        return frame;
    };
    hud.show();
    for (size_t i = 0; i < originalCompositeFrames.size(); ++i) {
        const auto& f = originalCompositeFrames[i];
        const std::string label = f.label;
        if (label == "walking message 0") hud.message().setMessage(0x3021, 3000, 9);
        if (label == "driving 0") hud.driving(39);
        if (label == "walking low health") hud.walking();
        const auto frame = frameOf(f);
        std::vector<RetailHudText> texts;
        hud.update(frame, texts);
        std::vector<RetailHudText> slot9;
        for (const auto& t : texts)
            if (t.slot == 9) slot9.push_back(t);
        expectTexts("composite " + label, slot9, f.texts);
        // OG-124: the MiniMap is ported. The composite session never sets its followed object
        // (+68 stays null), and the original MiniMap::draw2d then returns without a call
        // (og124_oracle.py draw2d, followed=False), so its external slot command is dropped.
        // OG-121: the WantedMeter is ported. The session's wanted level stays 0, and the original
        // WantedMeter::draw2d then draws no star (og121_oracle.py meter, level 0), so its external
        // slot command is dropped too.
        // OG-242: the SpyGauge +152 is ported. Bit 25 of neither IHud is ever set in the session, so
        // the gauge stays hidden and SpyGauge::draw2d 0x32b961 draws nothing (og242_oracle.py gauge).
        // OG-277: ToggleButton +0x68 and Background +0x74 are ported (spliceNative); OG-141: Radio +0x6c too.
        std::vector<Cmd> want;
        for (const auto& c : f.draws)
            if (c.op == int(RetailHudCommand::Op::external) &&
                (c.component == hudRadioToggle || c.component == hudBackground || c.component == hudRadio))
                spliceNative(hud, sprite, c, want);
            else if (!(c.op == int(RetailHudCommand::Op::external) && (c.component == hudMinimap || c.component == hudWanted ||
                                                                          c.component == hudSpyGauge)))
                want.push_back(c);
        const auto plain = hud.draw(frame);
        expectDraws("composite " + label, plain, want);
        ++checks;
        // OG-337: the same pass against the application's ASprite statics. Under the static initialiser's identity
        // the commands are draw(frame)'s. Under Application::Init's (-0.375, -0.375, 0) translation every paintFrame
        // carries it (no enabled TargetMarker: the session's MiniMap draws nothing), and the statics keep it. The
        // +0x28 Wheel stays unbound in this session; were its slot visible, its s_global_transform store would be
        // unknown and the pass would throw naming Wheel::draw2d (the session's driving HUD leaves it hidden).
        RetailSpriteGlobals identity;
        if (hud.draw(frame, identity) != plain || !identity.isIdentity() || !identity.definitelyIdentity)
            throw std::runtime_error("composite " + label + ": draw(frame, identity statics) differs from draw(frame)");
        RetailSpriteGlobals init;
        init.applicationInit();
        const auto initTransform = init.transform;
        try {
            const auto moved = hud.draw(frame, init);
            if (moved.size() != plain.size())
                throw std::runtime_error("composite " + label + ": draw(frame, Init statics) command count");
            for (size_t c = 0; c < moved.size(); ++c) {
                auto expected = plain[c];
                if (expected.op == RetailHudCommand::Op::paintFrame) {
                    expected.transformed = true;
                    expected.transform = initTransform;
                }
                if (!(moved[c] == expected))
                    throw std::runtime_error("composite " + label + ": command " + std::to_string(c) +
                                             " does not carry Init's s_global_transform");
            }
            if (hud.componentVisible(hudWheel))
                throw std::runtime_error("composite " + label + ": a visible unbound Wheel was not refused");
            if (init.transform != initTransform || init.definitelyIdentity)
                throw std::runtime_error("composite " + label + ": Init's s_global_transform was not kept");
            ++checks;
        } catch (const std::logic_error& error) {
            if (!hud.componentVisible(hudWheel) || std::string(error.what()).find("0x32ccf5") == std::string::npos)
                throw;
        }
    }
}

// ---------------------------------------------------------------- OG-503 screen mapping
// The anchor of every CHudManager component (retailHudAnchor): the right-side and centred slots below, every other
// slot left-anchored.
const std::vector<uint16_t> og503Right{hudButton44, hudButton48, hudButton52, hudButton56, hudButton60, hudEnterCar,
                                       hudEnterShop, hudAttack, hudSlide80, hudButton88, hudButton92, hudButton96,
                                       hudButton100, hudButton124, hudHealth, hudArmor, hudCarBar, hudAmmo, hudWanted,
                                       hudWeaponSelector, hudWeaponSelectorExtra};
const std::vector<uint16_t> og503Centre{hudSniperSight, hudHitWarning};

RetailHudAnchor og503Expected(uint16_t slot)
{
    if (std::find(og503Right.begin(), og503Right.end(), slot) != og503Right.end()) return RetailHudAnchor::right;
    if (std::find(og503Centre.begin(), og503Centre.end(), slot) != og503Centre.end()) return RetailHudAnchor::centre;
    return RetailHudAnchor::left;
}

struct RecordingScreen final : RetailHudTouchScreen {
    std::vector<std::array<float, 4>> initiated, inRegion;
    int32_t touchInitiatedIn(const std::array<float, 4>& region) override
    {
        initiated.push_back(region);
        return -1;
    }
    int32_t touchIn(const std::array<float, 4>& region) override
    {
        inRegion.push_back(region);
        return -1;
    }
    std::vector<int32_t> touchIds() override { return {}; }
};

void screenRule()
{
    size_t right = 0, centre = 0;
    for (const auto& component : retailHudComponents) {
        const auto anchor = retailHudAnchor(component.slot);
        expectEqual(std::string("anchor of ") + component.className + " +" + std::to_string(component.slot),
                    int(anchor), int(og503Expected(component.slot)));
        right += anchor == RetailHudAnchor::right;
        centre += anchor == RetailHudAnchor::centre;
        expectEqual("shift on the canvas", retailHudScreenShift(component.slot, retailHudCanvasWidth), 0);
        const int32_t expected480 = anchor == RetailHudAnchor::right ? -88 : anchor == RetailHudAnchor::centre ? -44 : 0;
        expectEqual("shift at 480", retailHudScreenShift(component.slot, 480), expected480);
        ++checks;
    }
    expectEqual("right-anchored count", right, og503Right.size());
    expectEqual("centred count", centre, og503Centre.size());
    expectEqual("canvas width", retailHudCanvasWidth, 568);
    // The anchor rule: difference, half the difference toward zero, nothing.
    expectEqual("right 533", retailHudScreenShift(RetailHudAnchor::right, 533), -35);
    expectEqual("centre 533", retailHudScreenShift(RetailHudAnchor::centre, 533), -17);
    expectEqual("left 533", retailHudScreenShift(RetailHudAnchor::left, 533), 0);
    expectEqual("right 640", retailHudScreenShift(RetailHudAnchor::right, 640), 72);
    expectEqual("centre 641", retailHudScreenShift(RetailHudAnchor::centre, 641), 36);
    bool refused = false;
    try {
        retailHudAnchor(37); // not a component slot
    } catch (const std::out_of_range&) {
        refused = true;
    }
    expectEqual("unknown slot refused", refused, true);

    // retailHudScreenCommand: the moved coordinate per op; everything else bit for bit.
    RetailHudCommand paint;
    paint.frame = 4;
    paint.x = 7;
    paint.y = 9;
    const auto movedPaint = retailHudScreenCommand(paint, -88);
    auto expectedPaint = paint;
    expectedPaint.x = -81;
    expectEqual("untransformed paint", movedPaint == expectedPaint, true);
    RetailHudCommand transformed = paint;
    transformed.transformed = true;
    transformed.transform = retailHudRotationAbout(0.5f, 40.f, 50.f);
    const auto movedTransformed = retailHudScreenCommand(transformed, -44);
    auto expectedTransformed = transformed;
    expectedTransformed.transform[12] -= 44.f;
    expectEqual("transformed paint keeps x", movedTransformed.x, 7);
    expectEqual("transformed paint moves its translation", movedTransformed == expectedTransformed, true);
    RetailHudCommand map;
    map.op = RetailHudCommand::Op::drawMapImage;
    map.x = 12;
    map.texture = 5;
    expectEqual("map image", retailHudScreenCommand(map, -88).x, -76);
    RetailHudCommand rectangle;
    rectangle.op = RetailHudCommand::Op::drawRectangle;
    rectangle.rectangle = {0, 0, 480, 320};
    expectEqual("rectangle", retailHudScreenCommand(rectangle, 10).rectangle == std::array<int32_t, 4>{10, 0, 490, 320},
                true);
    for (const auto op : {RetailHudCommand::Op::resetWorldTransform, RetailHudCommand::Op::setTextureTransform,
                          RetailHudCommand::Op::external}) {
        RetailHudCommand other;
        other.op = op;
        other.x = 3;
        other.component = hudRetroEffect;
        expectEqual("unmoved op", retailHudScreenCommand(other, -88) == other, true);
    }
    // A zero shift returns the command bit for bit (a -0.0f translation stays -0.0f).
    RetailHudCommand negativeZero = transformed;
    negativeZero.transform[12] = -0.0f;
    const auto same = retailHudScreenCommand(negativeZero, 0);
    expectEqual("zero shift sign bit", std::signbit(same.transform[12]), true);
    ++checks;

    // The touch-region tests read screenRegion: the routing pass hands the shifted regions to the touch screen.
    auto elements = std::make_unique<std::vector<RetailHudElement>>(); // heap fixture
    elements->emplace_back(3, false);
    elements->emplace_back(4, false);
    (*elements)[0].touchRegion = {41, 212, 110, 282};
    (*elements)[1].touchRegion = {459, 0, 558, 99};
    (*elements)[1].screenShiftX = -88;
    expectEqual("left region", (*elements)[0].screenRegion() == (*elements)[0].touchRegion, true);
    expectEqual("right region", (*elements)[1].screenRegion() == std::array<float, 4>{371, 0, 470, 99}, true);
    std::vector<RetailHudElement*> pointers{&(*elements)[0], &(*elements)[1]};
    auto screen = std::make_unique<RecordingScreen>();
    retailHudRouteTouches(pointers, *screen, nullptr, 33.0);
    expectEqual("routing initiated regions", screen->initiated.size(), size_t(2));
    expectEqual("routing region 0", screen->initiated[0] == (*elements)[0].touchRegion, true);
    expectEqual("routing region 1", screen->initiated[1] == std::array<float, 4>{371, 0, 470, 99}, true);
    expectEqual("routing in-region 1", screen->inRegion[1] == std::array<float, 4>{371, 0, 470, 99}, true);
    ++checks;
}

// A control binding with one element per control slot (AnalogStick / Wheel / SlideControl).
struct Og503Controls final : RetailHudControls {
    mutable RetailHudElement stick{0, true}, wheel{115, true}, slide80{100, true}, slide84{102, true};
    RetailHudElement* controlElement(uint16_t slot) const override
    {
        switch (slot) {
        case hudAnalogStick: return &stick;
        case hudWheel: return &wheel;
        case hudSlide80: return &slide80;
        case hudSlide84: return &slide84;
        default: return nullptr;
        }
    }
    void draw2d(uint16_t, const RetailSprite&, RetailHudDrawList&) const override {}
};

struct Og503Input final : RetailHudInput {
    std::vector<std::array<float, 4>> initiated;
    int32_t touchInitiatedIn(const std::array<float, 4>& region) override
    {
        initiated.push_back(region);
        return -1;
    }
    int32_t touchIn(const std::array<float, 4>&) override { return -1; }
    int32_t swipeDirection(int32_t) override { return -1; }
    void clearTouchPoint(int32_t) override {}
    void raiseVirtualButton(int32_t, int32_t) override {}
    uint32_t soundFlags() override { return 0; }
    int32_t radioStation() override { return 0; }
    void lastRadioStation() override {}
    void nextRadioStation() override {}
    std::string formatAmount(int32_t amount, bool, bool) override { return "$" + std::to_string(amount); }
    std::vector<int32_t> touchIds() override { return {}; }
};

void screenHud(const RetailSprite& sprite)
{
    auto hud = std::make_unique<RetailHud>(sprite); // heap fixture
    auto controls = std::make_unique<Og503Controls>();
    expectEqual("default screen width", hud->screenWidth(), retailHudCanvasWidth);
    hud->setScreenWidth(480);
    hud->bindControls(controls.get()); // bound after the width: the binding applies it
    for (const auto& component : retailHudComponents) {
        const auto* element = hud->component(component.slot);
        if (!element) continue; // Message / Reward: no HudElement here
        expectEqual(std::string("element shift of ") + component.className + " +" + std::to_string(component.slot),
                    element->screenShiftX, retailHudScreenShift(component.slot, 480));
        ++checks;
    }
    expectEqual("throttle slide shift", controls->slide80.screenShiftX, -88);
    expectEqual("steering slide shift", controls->slide84.screenShiftX, 0);
    // OG-497 review's on-screen weapon button region, now the rule's.
    expectEqual("weapon button region",
                hud->weaponSelectorExtra.screenRegion() == std::array<float, 4>{371, 0, 470, 99}, true);
    expectEqual("weapon button canvas region",
                hud->weaponSelectorExtra.touchRegion == std::array<float, 4>{459, 0, 558, 99}, true);

    // The routing pass (CHudManager::update) tests each resetElements region where the component is drawn.
    auto input = std::make_unique<Og503Input>();
    hud->bindInput(input.get());
    hud->updateManager(33.0, nullptr);
    expectEqual("routed regions", input->initiated.size(), retailHudResetElements.size());
    for (size_t i = 0; i < retailHudResetElements.size(); ++i) {
        const auto* element = hud->component(retailHudResetElements[i]);
        expectEqual("routed region " + std::to_string(retailHudResetElements[i]),
                    input->initiated[i] == element->screenRegion(), true);
    }
    ++checks;

    // The draw list stays in canvas units; the issuers name each command's component in regDrawableComponents order.
    hud->show();
    RetailHud::Frame frame;
    frame.weapon = RetailHudWeaponAmmo{1, 24, 12};
    frame.wantedLevel = 2;
    RetailSpriteGlobals plainGlobals, issuedGlobals;
    plainGlobals.applicationInit();
    issuedGlobals.applicationInit();
    const auto plain = hud->draw(frame, plainGlobals);
    std::vector<uint16_t> issuers{hudReward}; // cleared by the call
    const auto issued = hud->draw(frame, issuedGlobals, issuers);
    expectEqual("issued list", issued == plain, true);
    expectEqual("issuer count", issuers.size(), issued.size());
    size_t order = 0;
    std::set<uint16_t> seen;
    for (const auto slot : issuers) {
        while (order < retailHudDrawables.size() && retailHudDrawables[order] != slot) ++order;
        expectEqual("issuer in draw order", order < retailHudDrawables.size(), true);
        seen.insert(slot);
    }
    for (const auto slot : {hudHealth, hudAmmo, hudWanted, hudWeaponSelectorExtra})
        expectEqual("issued " + std::to_string(slot), seen.count(slot), size_t(1));
    // Each issuer's own commands: drawn alone, the HealthBar issues exactly the commands tagged hudHealth.
    RetailHudDrawList health;
    hud->health.drawBar(health);
    RetailHudDrawList tagged;
    for (size_t i = 0; i < issued.size(); ++i)
        if (issuers[i] == hudHealth) tagged.push_back(issued[i]);
    expectEqual("health commands", tagged.size(), health.size());
    for (size_t i = 0; i < health.size(); ++i) expectEqual("health command frame", tagged[i].frame, health[i].frame);
    ++checks;

    // Back to the canvas: every shift is 0 again; a non-positive width is refused and changes nothing.
    hud->setScreenWidth(retailHudCanvasWidth);
    expectEqual("canvas weapon region", hud->weaponSelectorExtra.screenRegion() == hud->weaponSelectorExtra.touchRegion,
                true);
    expectEqual("canvas slide shift", controls->slide80.screenShiftX, 0);
    bool refused = false;
    try {
        hud->setScreenWidth(0);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    expectEqual("width 0 refused", refused, true);
    expectEqual("width kept", hud->screenWidth(), retailHudCanvasWidth);
    hud->hide();
    hud->releaseControls();
    hud->bindInput(nullptr);
    ++checks;
}

// The anchors against huds_2.bsprite, the original's layout for narrower screens (sWindowWidth <= 800): each
// right-anchored component's frames move at least 24 px left there, each left-anchored one's at most 16 px, and each
// centred one's frames are centred on the 568 canvas within 4 px.
void screenLayouts(const RetailSprite& huds, const RetailSprite& huds2)
{
    const auto extent = [](const RetailSprite& sprite, int32_t frame) {
        int32_t left = INT32_MAX, right = INT32_MIN;
        for (const auto& draw : composeRetailSpriteFrame(sprite, size_t(frame))) {
            const auto rect = retailSpriteModuleRect(sprite.modules.at(draw.module));
            left = std::min(left, draw.x);
            right = std::max(right, draw.x + rect.width);
        }
        return std::pair<int32_t, int32_t>{left, right};
    };
    // Each component's own frames (the constructor's frame arguments; the weapon icons are animations 15..24's).
    const std::vector<std::pair<uint16_t, std::vector<int32_t>>> frames{
        {hudAnalogStick, {0, 1}}, {hudWheel, {115}}, {hudButton44, {105}}, {hudButton48, {104}}, {hudButton52, {106}},
        {hudButton56, {107}}, {hudButton60, {175}}, {hudButton64, {176}}, {hudSlide80, {100, 101}},
        {hudSlide84, {102, 103}}, {hudButton88, {98}}, {hudButton92, {99}}, {hudButton96, {174}}, {hudButton100, {173}},
        {hudEnterShop, {111}}, {hudEnterCar, {2}}, {hudAttack, {3}}, {hudWeaponSelectorExtra, {4}},
        {hudRadioButton, {148, 149, 150}}, {hudMinimap, {5}}, {hudHealth, {23, 24, 25}}, {hudArmor, {26, 27, 28}},
        {hudCarBar, {112, 113, 114}}, {hudSpyGauge, {140, 141, 142}}, {hudWanted, {29, 30, 31, 32, 33}},
        {hudRadioToggle, {145, 147}}, {hudRadio, {144, 146}},
        {hudWeaponSelector, {120, 121, 122, 123, 124, 125, 126, 127, 128, 129}}, {hudHitWarning, {116, 117, 118, 119}},
        {hudSniperSight, {130}}, {hudButton120, {133}}, {hudButton124, {132}}, {hudMessage, {64}}, {hudReward, {71}}};
    for (const auto& [slot, list] : frames) {
        int32_t groupLeft = INT32_MAX, groupRight = INT32_MIN;
        for (const auto frame : list) {
            const auto a = extent(huds, frame), b = extent(huds2, frame);
            const auto moved = b.first - a.first;
            const auto where = "huds_2 frame " + std::to_string(frame) + " of +" + std::to_string(slot);
            switch (retailHudAnchor(slot)) {
            case RetailHudAnchor::right: expectEqual(where + " moves >= 24 left", moved <= -24, true); break;
            case RetailHudAnchor::left: expectEqual(where + " moves <= 16", moved >= -16 && moved <= 0, true); break;
            case RetailHudAnchor::centre: break;
            }
            groupLeft = std::min(groupLeft, a.first);
            groupRight = std::max(groupRight, a.second);
        }
        if (retailHudAnchor(slot) == RetailHudAnchor::centre)
            expectEqual("centre of +" + std::to_string(slot), std::abs(groupLeft + groupRight - retailHudCanvasWidth) <= 8,
                        true);
        ++checks;
    }
}

RetailSprite loadSprite(const std::filesystem::path& root, const char* name = "huds.bsprite")
{
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource(name));
    if (!file) throw std::runtime_error(std::string("Missing ") + name);
    return readRetailSprite(*file);
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        for (const auto& [name, test] : std::vector<std::pair<const char*, void (*)()>>{
                 {"tables", managerTables}, {"show", hudShow}, {"element", hudElement}, {"update", hudUpdate},
                 {"screen", screenRule}}) {
            try {
                test();
            } catch (const std::exception& error) {
                throw std::runtime_error(std::string(name) + ": " + error.what());
            }
        }
        std::cout << "Original HUD table, visibility, element and update checks passed (" << checks << ").\n";
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (!assets.empty()) {
            const auto sprite = loadSprite(assets);
            for (const auto& [name, test] : std::vector<std::pair<const char*, void (*)(const RetailSprite&)>>{
                     {"ammo", ammo}, {"marker", marker}, {"message", message}, {"gauges", gauges},
                     {"composite", composite}, {"screen hud", screenHud}}) {
                try {
                    test(sprite);
                } catch (const std::exception& error) {
                    throw std::runtime_error(std::string(name) + ": " + error.what());
                }
            }
            screenLayouts(sprite, loadSprite(assets, "huds_2.bsprite")); // OG-503
            std::cout << "Original HUD sprite-driven checks passed (" << checks << " total).\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
