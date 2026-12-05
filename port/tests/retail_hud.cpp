// OG-123 HUD manager tests. Every expectation in retail_hud_original.inc is a trace of the original
// libsanangeles.so HUD code executed under unicorn (port/build/reviews/OG-123/og123_oracle.py, HUD.md).
#include "retail_hud.h"
#include "retail_hud_test_input.h"
#include "filesystem.h"
#include "IFileStream.h"

#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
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

RetailSprite loadSprite(const std::filesystem::path& root)
{
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file) throw std::runtime_error("Missing huds.bsprite");
    return readRetailSprite(*file);
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        for (const auto& [name, test] : std::vector<std::pair<const char*, void (*)()>>{
                 {"tables", managerTables}, {"show", hudShow}, {"element", hudElement}, {"update", hudUpdate}}) {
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
                     {"composite", composite}}) {
                try {
                    test(sprite);
                } catch (const std::exception& error) {
                    throw std::runtime_error(std::string(name) + ": " + error.what());
                }
            }
            std::cout << "Original HUD sprite-driven checks passed (" << checks << " total).\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
