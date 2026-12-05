// OG-189 (cluster K11) tests: the HUD manager callees of the world hosts. Every expectation in
// world_host_hud_original.inc is a trace of the original libsanangeles.so code executed under unicorn
// (port/build/reviews/OG-189/og189_oracle.py, HUD.md "OG-189"):
//   animated  AnimatedButton ctor / setWeaponAnim / setAnim / grayOut / draw2d
//   hit       HitWarning ctor / update / draw2d
//   retro     RetroEffect ctor (its HudElement part)
//   session   the real CHudManager driven through the K11 entry points, with per-frame draws
// OG-277 (world_host_hud_og277_original.inc, port/build/reviews/OG-277/og277_oracle.py):
//   og277ctor      CSniperHud / CCameraHud flags, +0x18 / +0x1c, ToggleButton +0x68, Background +0x74
//   og277session   CHudManager::sniping interleaved with show / hide / walking / driving / showCash
//   og277blink     CHudManager::blink -1..7 over hidden / visible components
//   og277modes     CHudManager::setSteeringMode / setThrottleMode (flag edits sprite-free; the whole call)
//   og277photo     Weapon::photo's store, Background::update / draw2d, ToggleButton::draw2d, enterCar's radio
// The sprite-free checks (bindings, the unbound blockers) always run; the traces need --assets.
#include "world_host_hud.h"
#include "TouchScreenBase.h"
#include "filesystem.h"
#include "IFileStream.h"
#include "retail_audio.h"
#include "retail_controls.h"
#include "retail_mission_lifecycle.h"
#include "retail_player.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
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
struct Anim {
    int32_t animation;
    uint32_t frameBits;
    int32_t limit;
};
struct AnimatedDraw {
    uint32_t flags, timer;
    std::vector<Cmd> paints;
};
struct AnimatedStep {
    int weapon; // 1 setWeaponAnim, 0 setAnim
    int32_t arg;
    Anim anim;
    std::vector<AnimatedDraw> draws;
};
struct OriginalAnimatedCase {
    int32_t animation, type;
    uint32_t flags;
    int32_t frame;
    std::array<uint32_t, 4> region;
    int32_t buttonType;
    Anim anim;
    uint32_t grayOn, grayOff;
    std::vector<AnimatedStep> steps;
};
struct OriginalHitCtor {
    uint32_t flags;
    int32_t frame;
    std::array<int32_t, 4> timers, frames;
};
struct OriginalHitStep {
    int op; // 0 draw, 1 hit(a), 2 update(ms), 3 timers[a] = b, 4 visible(a)
    int32_t a, b;
    uint64_t msBits;
    std::array<int32_t, 4> timers;
    std::vector<Cmd> paints;
};
struct OriginalRetro {
    uint32_t flags;
    int32_t frame;
    std::array<uint32_t, 4> region;
};
struct OriginalSessionStep {
    const char* op;
    int32_t arg;
    uint64_t msBits;
    const char* weapon;
    int32_t weaponType;
    int32_t ret;
    int active;
    uint32_t walkFlags, driveFlags;
    bool walkVisible, driveVisible;
    uint64_t visibleMask; // bit slot / 4 (radio +108 excluded: Radio::show is unported)
    std::array<uint32_t, 6> flags; // radioButton, retroEffect, ammo, hitWarning, weaponSelector, extra
    Anim selector, extra, radio;
    const char* ammoWeapon;
    std::array<int32_t, 4> timers;
    bool cutscene;
    std::vector<int32_t> controls; // 0 / 2 switchMode, -1 disableAccelerometer, -2 drivingHandler +16 = true
    bool hasDraws;
    std::vector<Cmd> draws;
};
#include "world_host_hud_original.inc"

// OG-277 (world_host_hud_og277_original.inc, port/build/reviews/OG-277/og277_oracle.py + og277_gen.py).
struct Og277Ctor {
    uint32_t sniperFlags;
    bool sniperVisible;
    uint32_t cameraFlags;
    bool cameraVisible;
    int32_t steering, throttle;
    uint32_t toggleFlags;
    int32_t toggleFrame;
    std::array<uint32_t, 4> toggleRegion;
    int32_t toggleType, toggleInactive;
    bool toggled;
    uint32_t backgroundFlags;
    int32_t backgroundFrame;
    bool photo;
    int32_t timer;
};
struct Og277Snap {
    int active; // walking, driving, sniper, camera
    std::array<uint32_t, 4> flags;
    std::array<bool, 4> visible;
    uint64_t visibleMask; // bit slot / 4 (Radio +108, Message +172 / +176, Reward +180 excluded)
    int32_t steering, throttle;
    bool accelerometer; // CDrivingControlHandler +16 stored during the call
    int disable;        // CDrivingControlHandler::disableAccelerometer calls during the call
};
struct Og277SessionStep {
    const char* op;
    int32_t arg;
    Og277Snap snap;
};
struct Og277Component {
    uint16_t slot;
    uint32_t flags;
    int32_t timer;
};
struct Og277BlinkRow {
    int32_t element;
    int visible;
    std::vector<Og277Component> components;
};
struct Og277ModeRow {
    int steer; // 1 setSteeringMode, 0 setThrottleMode
    uint32_t flags;
    int32_t mode;
    int visible;
    Og277Snap before, after;
};
struct Og277Photo {
    bool stored;
    uint32_t time;
};
struct Og277Draw {
    bool rect;
    uint32_t color;
    std::array<int32_t, 4> rectangle;
    int32_t frame, x, y, flags;
    bool tinted;
    std::array<uint32_t, 4> colors;
};
struct Og277BackgroundStep {
    const char* op;
    int32_t a;
    uint64_t msBits;
    int32_t b;
    bool photo;
    int32_t timer;
    std::vector<Og277Draw> draws;
};
struct Og277ToggleDraw {
    bool toggled;
    uint32_t flags;
    int32_t timer;
    std::vector<Og277Draw> paints;
};
#include "world_host_hud_og277_original.inc"

// OG-141 (world_host_hud_og141_original.inc, port/build/reviews/OG-141/og141_oracle.py + og141_gen.py).
struct Og141Event {
    const char* kind; // swipe(a) / clearTouchPoint(a) / last / next / initiated(region) / inRegion(region) /
                      // raise(a event id, b action, c button type)
    int32_t a, b, c;
    std::array<uint32_t, 4> region;
};
bool operator==(const Og141Event& x, const Og141Event& y)
{
    return std::string(x.kind) == y.kind && x.a == y.a && x.b == y.b && x.c == y.c && x.region == y.region;
}
struct Og141RadioCtor {
    uint32_t flags;
    std::array<uint32_t, 4> region;
    int32_t frame, swipe;
    Anim anim;
    bool was;
    std::array<int32_t, 5> words;
    uint32_t radioFlags;
};
struct Og141RadioStep {
    const char* op; // show(sound flags, station), draw(flags, radioFlags), touch(flags, radioFlags, swipe,
                    // sound flags, station, last station, next station), release
    std::array<int32_t, 7> args;
    uint32_t flags;
    int32_t swipe;
    Anim anim;
    uint32_t radioFlags;
    std::vector<Og141Event> events;
    std::vector<Og277Draw> paints;
};
struct Og141ToggleRow {
    bool release; // ToggleButton::processTouchRelease, else processTouch
    uint32_t flags;
    bool toggled, was;
    uint32_t after;
    bool toggledAfter;
    std::vector<Og141Event> raised;
};
struct Og141ButtonStep {
    int fn; // 0 VirtualButton::update, 1 processTouch, 2 processTouchRelease
    uint32_t flags;
    int32_t initiated, inRegion;
    bool was;
    uint32_t after;
    bool wasAfter;
    std::vector<Og141Event> events;
};
struct Og141ButtonCase {
    int32_t frame, type;
    uint32_t flags;
    std::array<uint32_t, 4> region;
    int32_t buttonType;
    std::vector<Og141ButtonStep> steps;
};
#include "world_host_hud_og141_original.inc"

// OG-141b (world_host_hud_og141b_original.inc, port/build/reviews/OG-141b/og141b_oracle.py + og141b_gen.py).
struct Og141bCmd {
    int kind; // 0 ASprite::PaintFrame, 1 setTransform(ETS_WORLD, identity), 2 StringManager::formatAmount
    Og277Draw paint;
    int32_t amount, html, currency;
};
struct Og141bCashStep {
    bool draw; // Cash::draw2d, else Cash::update
    bool player;
    int32_t playerCash, before, amount;
    const char* text; // the scripted formatAmount result
    uint32_t flags;
    std::vector<Og141bCmd> cmds;
};
struct Og141bCashCase {
    const char* label;
    std::array<int32_t, 5> args;
    int place; // 0 none, 1 AlignLeft + SetPosition(8, 152), 2 AlignRight + SetPosition(300, 20)
    uint32_t flags;
    int32_t frame, amount;
    std::array<int32_t, 15> words; // +0x3c..+0x74
    int32_t x;
    bool left;
    int32_t alignedX;
    bool alignedLeft, alignedScreen;
    int32_t placedX, placedY;
    std::vector<Og141bCashStep> steps;
};
struct Og141bCashSnap {
    uint32_t flags;
    int32_t amount, x, y;
    bool left;
};
struct Og141bRewardStep {
    const char* op; // message(a amount, b duration) / update(ms, b cinematic) / draw(a cinematic, b player)
    int32_t a;
    uint64_t msBits;
    int32_t b;
    uint32_t flags;
    int32_t frame, anim13, timer, current;
    bool counting, active;
    Anim anim;
    Og141bCashSnap cash;
    std::vector<Og141bCmd> cmds;
};
struct Og141bAnimatedStep {
    uint32_t inFlags;
    int32_t initiated, inRegion;
    bool inWas;
    int32_t setAnim; // -2: none
    std::vector<Og141Event> events;
    uint32_t flags;
    bool was;
    std::array<uint32_t, 4> region;
    int32_t type;
    Anim anim;
    std::vector<Og277Draw> draws;
};
#include "world_host_hud_og141b_original.inc"

size_t checks = 0;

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
double fromBits64(uint64_t value)
{
    double out;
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
// OG-141: the same for Radio +0x6c (its draw2d is checked against og141_oracle.py radio).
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
    if (c.op == RetailHudCommand::Op::external) s << " component " << c.component;
    return s.str() + "}";
}

void expectDraws(const std::string& where, const RetailHudDrawList& actual, const std::vector<Cmd>& expected)
{
    std::vector<RetailHudCommand> want;
    for (const auto& c : expected) want.push_back(toCommand(c));
    ++checks;
    if (actual == want) return;
    std::ostringstream s;
    s << where << ": draw list differs\n  expected:";
    for (const auto& c : want) s << "\n    " << describe(c);
    s << "\n  actual:";
    for (const auto& c : actual) s << "\n    " << describe(c);
    throw std::runtime_error(s.str());
}

template <class A, class B>
void expectEqual(const std::string& where, const A& actual, const B& expected)
{
    ++checks;
    if (!(actual == expected)) {
        std::ostringstream s;
        s << where << ": expected " << expected << ", got " << actual;
        throw std::runtime_error(s.str());
    }
}

template <class F>
void expectThrows(const std::string& where, F&& f)
{
    ++checks;
    try {
        f();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(where + ": expected a throw");
}

void expectAnim(const std::string& where, const RetailAnimObject& actual, const Anim& want)
{
    expectEqual(where + " animation", actual.animation, want.animation);
    expectEqual(where + " frame", bits(actual.frame), want.frameBits);
    expectEqual(where + " limit", actual.frameLimit, want.limit);
}

// ---------------------------------------------------------------- fakes
struct ScriptedPlayer final : RetailWorldHudPlayer {
    std::optional<int32_t> metatype;
    int reads = 0;
    int32_t weapon = 0; // OG-277: getWeapon()->getWeaponType()
    std::optional<int32_t> vehicleMetatype() override
    {
        ++reads;
        return metatype;
    }
    int32_t weaponType() override { return weapon; }
};

struct RecordedControls final : RetailWorldHudControls {
    std::vector<int32_t> calls;
    void analogStickMode(int32_t mode) override { calls.push_back(mode); }
    void enableAccelerometer() override { calls.push_back(-2); }
    void disableAccelerometer() override { calls.push_back(-1); }
    // OG-277: the HudElement part of AnalogStick +0x24, Wheel +0x28 and SlideControl +0x50 / +0x54.
    std::map<uint16_t, RetailHudElement> elements{{uint16_t(hudAnalogStick), RetailHudElement(0, false)},
                                                  {uint16_t(hudWheel), RetailHudElement(0, false)},
                                                  {uint16_t(hudSlide80), RetailHudElement(0, false)},
                                                  {uint16_t(hudSlide84), RetailHudElement(0, false)}};
    RetailHudElement* controlElement(uint16_t slot) override
    {
        const auto it = elements.find(slot);
        return it == elements.end() ? nullptr : &it->second;
    }
};

// OG-141: the oracle's scripted TouchScreenBase / EventManager / SoundManager (og141_oracle.py Fixture), recording the calls
// in its event format.
struct Og141Input final : RetailHudInput {
    std::vector<Og141Event> events;
    int32_t initiated = -1, inRegion = -1, swipe = 0;
    uint32_t sound = 0;
    int32_t station = 0, last = 0, next = 0;
    static std::array<uint32_t, 4> regionBits(const std::array<float, 4>& r)
    {
        return {bits(r[0]), bits(r[1]), bits(r[2]), bits(r[3])};
    }
    int32_t touchInitiatedIn(const std::array<float, 4>& r) override
    {
        events.push_back({"initiated", 0, 0, 0, regionBits(r)});
        return initiated;
    }
    int32_t touchIn(const std::array<float, 4>& r) override
    {
        events.push_back({"inRegion", 0, 0, 0, regionBits(r)});
        return inRegion;
    }
    int32_t swipeDirection(int32_t id) override
    {
        events.push_back({"swipe", id, 0, 0, {}});
        return swipe;
    }
    void clearTouchPoint(int32_t id) override { events.push_back({"clearTouchPoint", id, 0, 0, {}}); }
    void raiseVirtualButton(int32_t action, int32_t type) override { events.push_back({"raise", 13, action, type, {}}); }
    uint32_t soundFlags() override { return sound; }
    int32_t radioStation() override { return station; }
    void lastRadioStation() override
    {
        events.push_back({"last", 0, 0, 0, {}});
        station = last;
    }
    void nextRadioStation() override
    {
        events.push_back({"next", 0, 0, 0, {}});
        station = next;
    }
    // OG-141b: StringManager::formatAmount, scripted by amount (og141b_oracle.py Fixture state['strings']), and the
    // TouchScreenBase vt+0x54 id list.
    std::map<int32_t, std::string> strings;
    std::vector<int32_t> ids;
    std::string formatAmount(int32_t amount, bool html, bool currency) override
    {
        events.push_back({"format", amount, html ? 1 : 0, currency ? 1 : 0, {}});
        const auto it = strings.find(amount);
        if (it == strings.end()) throw std::logic_error("formatAmount(" + std::to_string(amount) + ") is not scripted");
        return it->second;
    }
    std::vector<int32_t> touchIds() override { return ids; }
};

RetailSprite loadSprite(const std::filesystem::path& root)
{
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file) throw std::runtime_error("Missing huds.bsprite");
    return readRetailSprite(*file);
}

// ---------------------------------------------------------------- AnimatedButton
void animated(const RetailSprite& sprite)
{
    for (const auto& c : originalAnimatedCases) {
        const std::string where = "AnimatedButton(" + std::to_string(c.animation) + ")";
        RetailHudAnimatedButton button(sprite, c.animation, c.type);
        expectEqual(where + " flags", button.flags, c.flags);
        expectEqual(where + " frame", button.frame, c.frame);
        for (size_t i = 0; i < 4; ++i) expectEqual(where + " region", bits(button.touchRegion[i]), c.region[i]);
        expectEqual(where + " type", button.buttonType, c.buttonType);
        expectAnim(where + " ctor", button.animation, c.anim);
        for (const auto& step : c.steps) {
            const std::string at = where + (step.weapon ? " setWeaponAnim(" : " setAnim(") + std::to_string(step.arg) + ")";
            if (step.weapon) button.setWeaponAnim(step.arg);
            else button.setAnim(step.arg);
            expectAnim(at, button.animation, step.anim);
            for (const auto& d : step.draws) {
                button.flags = d.flags;
                button.blinkTimer = int32_t(d.timer);
                RetailHudDrawList out;
                button.draw2d(sprite, out);
                expectDraws(at + " draw2d flags " + std::to_string(d.flags) + " timer " + std::to_string(d.timer), out, d.paints);
            }
        }
        button.flags = 5;
        button.grayOut(true);
        expectEqual(where + " grayOut(true)", button.flags, c.grayOn);
        button.grayOut(false);
        expectEqual(where + " grayOut(false)", button.flags, c.grayOff);
    }
}

// ---------------------------------------------------------------- HitWarning
void hit()
{
    RetailHudHitWarning warning(116);
    expectEqual("HitWarning flags", warning.flags, originalHitCtor.flags);
    expectEqual("HitWarning frame", warning.frame, originalHitCtor.frame);
    expectEqual("HitWarning timers", warning.timers == originalHitCtor.timers, true);
    expectEqual("HitWarning frames", warning.frames == originalHitCtor.frames, true);
    size_t index = 0;
    for (const auto& step : originalHitSteps) {
        const std::string where = "HitWarning step " + std::to_string(index++);
        RetailHudDrawList out;
        switch (step.op) {
        case 0: warning.draw2d(out); break;
        case 1: warning.hit(step.a); break;
        case 2: warning.update(fromBits64(step.msBits)); break;
        case 3: warning.timers[size_t(step.a)] = step.b; break;
        case 4: step.a ? warning.show() : warning.hide(); break;
        }
        for (size_t i = 0; i < 4; ++i) expectEqual(where + " timer", warning.timers[i], step.timers[i]);
        expectDraws(where, out, step.paints);
    }
    expectThrows("HitWarning index 4", [&] { warning.hit(4); });
    expectThrows("HitWarning index -1", [&] { warning.hit(-1); });
}

// ---------------------------------------------------------------- the CHudManager session
void session(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    bool cutscene = false;
    ScriptedPlayer player;
    RecordedControls controls;
    RetailWorldHud world(hud, cutscene, player, controls);
    // OG-141: Radio::show (the driving show's bit 24) reads the SoundManager: flags 0, station 0.
    Og141Input input;
    hud.bindInput(&input);
    // OG-141b: Cash::draw2d 0x327be9 formats PlayerTest +0x1a4 (0 in the session) through
    // StringManager::formatAmount, which the regenerated og189 session rig scripts as "$%d".
    input.strings[0] = "$0";
    // The session's Weapon objects, by label (identity only: setAmmoWeapon stores the pointer).
    std::map<std::string, std::unique_ptr<int>> labels;
    std::map<const RetailWeaponState*, std::string> names;
    const auto weaponOf = [&](const char* label) {
        auto& slot = labels[label];
        if (!slot) slot = std::make_unique<int>(0);
        auto* weapon = reinterpret_cast<RetailWeaponState*>(slot.get());
        names[weapon] = label;
        return weapon;
    };
    // The oracle's Weapon fixture: every session weapon reports ammo type 1 and clip 12, and
    // WeaponManager::getAmmo reports 48 (og189_oracle.py Manager.weapon / state['total']).
    const auto frameOf = [&](double elapsed) {
        RetailHud::Frame frame;
        frame.contextArmor = 0;
        frame.elapsedMs = elapsed;
        if (hud.ammo.weapon) frame.weapon = RetailHudWeaponAmmo{1, 48, 12};
        return frame;
    };
    size_t index = 0;
    for (const auto& step : originalSessionSteps) {
        const std::string op = step.op;
        const std::string where = "session step " + std::to_string(index++) + " " + op + "(" + std::to_string(step.arg) + ")";
        controls.calls.clear();
        int32_t ret = -1;
        RetailHudDrawList draws;
        if (op == "frame") {
            const auto frame = frameOf(fromBits64(step.msBits));
            std::vector<RetailHudText> texts;
            hud.update(frame, texts);
            draws = hud.draw(frame);
        } else if (op == "hit") world.hitWarning(step.arg);
        else if (op == "cutscene") cutscene = step.arg != 0;
        else if (op == "vehicle") player.metatype = step.arg ? std::optional<int32_t>(step.arg) : std::nullopt;
        else if (op == "switchWeapon" || op == "switchWeaponId") {
            // CHudManager::switchWeapon: setWeaponAnim(getWeaponType), swapWeapon, Ammo::setWeapon
            // (retailHudSwitchWeapon's two RetailWeaponHud calls; the WeaponManager part is OG-153's).
            world.setWeaponAnim(step.weaponType);
            world.setAmmoWeapon(weaponOf(step.weapon));
        } else if (op == "show") world.show();
        else if (op == "hide") world.hide();
        else if (op == "walking") world.walking();
        else if (op == "driving") world.driving();
        else if (op == "nearShop") world.nearShop();
        else if (op == "notNearShop") world.notNearShop();
        else if (op == "isNearShop") ret = world.isNearShop();
        else if (op == "nearCar") world.nearCar();
        else if (op == "notNearCar") world.notNearCar();
        else if (op == "toggleWeaponSelector") world.toggleWeaponSelector(step.arg != 0);
        else if (op == "isWeaponVisible") ret = world.isWeaponVisible();
        else if (op == "showCash") world.showCash(step.arg != 0);
        else if (op == "retroEffect") world.retroEffect(step.arg != 0);
        else if (op == "toggleRadio") world.toggleRadio(step.arg != 0);
        else if (op == "isVisible") ret = world.isVisible();
        else throw std::runtime_error(where + ": unknown op");
        expectEqual(where + " return", ret, step.ret);
        expectEqual(where + " active", int(hud.drivingActive()), step.active);
        expectEqual(where + " walking flags", hud.walkingFlags(), step.walkFlags);
        expectEqual(where + " driving flags", hud.drivingFlags(), step.driveFlags);
        expectEqual(where + " walking visible", hud.drivingActive() ? false : hud.isVisible(), step.walkVisible);
        expectEqual(where + " driving visible", hud.drivingActive() ? hud.isVisible() : false, step.driveVisible);
        for (uint16_t slot = hudAnalogStick; slot <= hudWeaponSelectorExtra; slot += 4) {
            if (slot == hudRadio || slot == hudMessage || slot == hudMessage176) continue;
            expectEqual(where + " visible " + std::to_string(slot), hud.componentVisible(slot),
                        ((step.visibleMask >> (slot / 4)) & 1) != 0);
        }
        const std::array<uint32_t, 6> flags{hud.radioButton.flags, hud.retroEffectElement.flags, hud.ammo.flags,
                                            hud.hitWarning.flags, hud.weaponSelector.flags, hud.weaponSelectorExtra.flags};
        for (size_t i = 0; i < flags.size(); ++i) expectEqual(where + " flags " + std::to_string(i), flags[i], step.flags[i]);
        expectAnim(where + " selector", hud.weaponSelector.animation, step.selector);
        expectAnim(where + " extra", hud.weaponSelectorExtra.animation, step.extra);
        expectAnim(where + " radio", hud.radioButton.animation, step.radio);
        expectEqual(where + " ammo weapon", hud.ammo.weapon ? names.at(hud.ammo.weapon) : std::string("none"),
                    std::string(step.ammoWeapon ? step.ammoWeapon : "none"));
        for (size_t i = 0; i < 4; ++i) expectEqual(where + " hit timer", hud.hitWarning.timers[i], step.timers[i]);
        expectEqual(where + " bIsInCutscene", cutscene, step.cutscene);
        expectEqual(where + " control calls", controls.calls == step.controls, true);
        if (step.hasDraws) {
            // MiniMap +136 and WantedMeter +164 are endpoint objects in this session (OG-124 / OG-121
            // test them): with no followed object / level 0 their ported draw2d paints nothing.
            // OG-242: SpyGauge +152 stays hidden (no showSpyGauge, no bit 25): its draw2d paints nothing.
            // OG-277: ToggleButton +0x68 and Background +0x74 are ported (spliceNative); OG-141: Radio +0x6c too.
            std::vector<Cmd> want;
            for (const auto& c : step.draws)
                if (c.op == int(RetailHudCommand::Op::external) &&
                    (c.component == hudRadioToggle || c.component == hudBackground || c.component == hudRadio))
                    spliceNative(hud, sprite, c, want);
                else if (!(c.op == int(RetailHudCommand::Op::external) && (c.component == hudMinimap || c.component == hudWanted ||
                                                                              c.component == hudSpyGauge)))
                    want.push_back(c);
            expectDraws(where, draws, want);
        }
    }
    expectEqual("session draw order", std::vector<uint16_t>(retailHudDrawables.begin(), retailHudDrawables.end()) ==
                                          originalSessionDrawOrder,
                true);
    // The driving show read the Player only for flag bit 4 with the HUD becoming visible.
    expectEqual("session Player reads", player.reads > 0, true);
}

void retro(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    // OG-141: Radio::show (the driving show's bit 24) reads the SoundManager.
    Og141Input soundInput;
    hud.bindInput(&soundInput);
    expectEqual("RetroEffect flags", hud.retroEffectElement.flags, originalRetro.flags);
    expectEqual("RetroEffect frame", hud.retroEffectElement.frame, originalRetro.frame);
    for (size_t i = 0; i < 4; ++i) expectEqual("RetroEffect region", bits(hud.retroEffectElement.touchRegion[i]), originalRetro.region[i]);
}

// ---------------------------------------------------------------- sprite-free bindings
struct ThrowingPlayer final : RetailWorldHudPlayer {
    std::optional<int32_t> vehicleMetatype() override
    {
        throw RetailPlayerNullDereference("PlayerTest::GetPlayer() is NULL");
    }
};

void blockers()
{
    // RetailWorldHudSessionPlayer over an empty GS3DStuff::playerTest slot: the NULL Player the
    // driving show reaches for flag bit 4.
    std::shared_ptr<RetailPlayerObject> none;
    struct MetatypeOnly final : RetailPlayerHost {
        RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        bool isInCinematic() override { throw std::logic_error("unused"); }
        bool areBlockingCommandsSkipped() override { throw std::logic_error("unused"); }
        void playerDrives(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void lockControls() override { throw std::logic_error("unused"); }
        void unlockControls() override { throw std::logic_error("unused"); }
        void enterCar(bool) override { throw std::logic_error("unused"); }
        void exitCar(bool) override { throw std::logic_error("unused"); }
        void switchHudWeapon() override { throw std::logic_error("unused"); }
        void cameraFollowPlayer() override { throw std::logic_error("unused"); }
        void cameraGoBehind(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void cameraGoToSide(bool) override { throw std::logic_error("unused"); }
        void setTouchScreenInputs(bool) override { throw std::logic_error("unused"); }
        void raisePlayerEvent(int32_t) override { throw std::logic_error("unused"); }
        void playSound(int32_t, bool) override { throw std::logic_error("unused"); }
        void stopSound(int32_t) override { throw std::logic_error("unused"); }
        void setDoorVehicle(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        bool switchCombatAnimation() override { throw std::logic_error("unused"); }
        bool isCurrentAnimation(int32_t) override { throw std::logic_error("unused"); }
        int32_t specificAnimation(int32_t) override { throw std::logic_error("unused"); }
        void setAnimation(RetailPlayerObjectWord, int32_t, float, bool, bool, bool) override
        {
            throw std::logic_error("unused");
        }
        void setAnim(int32_t, bool, bool, bool, float) override { throw std::logic_error("unused"); }
        void removeCollisions() override { throw std::logic_error("unused"); }
        void resetCollisions() override { throw std::logic_error("unused"); }
        void positionInVehicle(bool) override { throw std::logic_error("unused"); }
        void moveToDoor(RetailPlayerObjectWord, RetailPlayerDoor) override { throw std::logic_error("unused"); }
        void syncBodyToPosition() override { throw std::logic_error("unused"); }
        void faceAwayFromVehicleRight(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void alignRotationToSceneUp() override { throw std::logic_error("unused"); }
        void rotateSceneToVehicle(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void copyVehiclePhysicInfo(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void setTarget(bool) override { throw std::logic_error("unused"); }
        int32_t ambientSound() override { throw std::logic_error("unused"); }
        void showWeapon(bool) override { throw std::logic_error("unused"); }
        bool weaponUsableFromVehicle() override { throw std::logic_error("unused"); }
        void hideMesh() override { throw std::logic_error("unused"); }
        void showMesh() override { throw std::logic_error("unused"); }
        void justStoleCar(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void setVehicle(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        uint32_t lrand48() override { throw std::logic_error("unused"); }
        int32_t metatype(RetailPlayerObjectWord) override { return 39; }
        void immobilize(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void mobilize(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void openDoor(RetailPlayerObjectWord, bool) override { throw std::logic_error("unused"); }
        void openDoorFromInside(RetailPlayerObjectWord, bool) override { throw std::logic_error("unused"); }
        void closeDoor(RetailPlayerObjectWord, bool) override { throw std::logic_error("unused"); }
        RetailPlayerDoor nearestDoor(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void setDriverToPlayer(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void vehicleStartDriving(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void vehicleStopDriving(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        float vehicleSpeed(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void vehicleStop(RetailPlayerObjectWord) override { throw std::logic_error("unused"); }
        void clearDoorVehicle() override { throw std::logic_error("unused"); }
        void storeFacingFromFront() override { throw std::logic_error("unused"); }
        void setCameraOffset(const std::array<float, 3>&) override { throw std::logic_error("unused"); }
        void hudWalking() override { throw std::logic_error("unused"); }
        void setSceneRotation(const std::array<float, 4>&) override { throw std::logic_error("unused"); }
        void setPosition(const std::array<float, 3>&) override { throw std::logic_error("unused"); }
        std::array<float, 3> position() override { throw std::logic_error("unused"); }
        void initPhysicAttributes(uint16_t, uint16_t, const std::array<float, 3>&) override
        {
            throw std::logic_error("unused");
        }
    } host;
    RetailWorldHudSessionPlayer sessionPlayer(none, host);
    expectThrows("session Player: empty GS3DStuff::playerTest", [&] { sessionPlayer.vehicleMetatype(); });
    // OG-277 CHudManager::sniping's GetPlayer()->getWeapon(): the NULL Player.
    expectThrows("sniping weapon type: empty GS3DStuff::playerTest", [&] { sessionPlayer.weaponType(); });
}

void unbound(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    // OG-141: Radio::show (the driving show's bit 24) reads the SoundManager.
    Og141Input soundInput;
    hud.bindInput(&soundInput);
    bool cutscene = true;
    ThrowingPlayer player;
    RecordedControls controls;
    RetailWorldHud world(hud, cutscene, player, controls);
    expectThrows("switchWeapon() without a WeaponManager", [&] { world.switchWeapon(); });
    expectThrows("switchWeapon(3) without a WeaponManager", [&] { world.switchWeapon(3); });
    expectEqual("ammo weapon unset", world.ammoWeapon().has_value(), false);
    // The walking show never reads the Player; the driving show with bit 4 does (NULL: throws).
    world.show();
    expectEqual("show clears bIsInCutscene", cutscene, false);
    expectThrows("driving show with no Player", [&] { world.driving(); });
}

// ---------------------------------------------------------------- OG-277
const char* const og277Huds[4] = {"walking", "driving", "sniper", "camera"};

bool og277Tracked(uint16_t slot)
{
    return slot != hudRadio && slot != hudMessage && slot != hudMessage176 && slot != hudReward;
}

void expectSnap(const std::string& where, const RetailHud& hud, const RecordedControls& controls, const Og277Snap& s)
{
    expectEqual(where + " active IHud", int(hud.activeHud()), s.active);
    const std::array<uint32_t, 4> flags{hud.walkingFlags(), hud.drivingFlags(), hud.sniperFlags(), hud.cameraFlags()};
    for (size_t i = 0; i < 4; ++i) {
        expectEqual(where + " " + og277Huds[i] + " flags", flags[i], s.flags[i]);
        // Only the active IHud and the driving one (RetailHud::drivingHudVisible) can be visible.
        const bool visible = int(i) == int(hud.activeHud()) ? hud.isVisible()
                             : i == 1                       ? hud.drivingHudVisible()
                                                            : false;
        expectEqual(where + " " + og277Huds[i] + " visible", visible, s.visible[i]);
    }
    for (uint16_t slot = hudAnalogStick; slot <= hudWeaponSelectorExtra; slot += 4) {
        if (!og277Tracked(slot)) continue;
        expectEqual(where + " visible " + std::to_string(slot), hud.componentVisible(slot),
                    ((s.visibleMask >> (slot / 4)) & 1) != 0);
    }
    expectEqual(where + " +0x18 steering", hud.steeringMode(), s.steering);
    expectEqual(where + " +0x1c throttle", hud.throttleMode(), s.throttle);
    expectEqual(where + " handler +16", std::count(controls.calls.begin(), controls.calls.end(), -2) > 0, s.accelerometer);
    expectEqual(where + " disableAccelerometer calls", int(std::count(controls.calls.begin(), controls.calls.end(), -1)),
                s.disable);
}

RetailHudCommand og277Command(const Og277Draw& d)
{
    RetailHudCommand out;
    if (d.rect) {
        out.op = RetailHudCommand::Op::drawRectangle;
        out.color = {d.color, d.color, d.color, d.color};
        out.rectangle = d.rectangle;
        return out;
    }
    out.frame = d.frame;
    out.x = d.x;
    out.y = d.y;
    out.flags = d.flags;
    out.tinted = d.tinted;
    if (d.tinted) out.color = d.colors;
    return out;
}

void expectOg277Draws(const std::string& where, const RetailHudDrawList& actual, const std::vector<Og277Draw>& expected)
{
    RetailHudDrawList want;
    for (const auto& d : expected) want.push_back(og277Command(d));
    ++checks;
    if (actual == want) return;
    std::ostringstream s;
    s << where << ": draw list differs\n  expected:";
    for (const auto& c : want) s << "\n    " << describe(c);
    s << "\n  actual:";
    for (const auto& c : actual) s << "\n    " << describe(c);
    throw std::runtime_error(s.str());
}

// The CHudManager ctor 0x324c85: CSniperHud / CCameraHud flags, the +0x18 / +0x1c words, ToggleButton
// +0x68 and Background +0x74.
void testOg277Ctor(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    // OG-141: Radio::show (the driving show's bit 24) reads the SoundManager.
    Og141Input soundInput;
    hud.bindInput(&soundInput);
    expectEqual("CSniperHud flags", hud.sniperFlags(), og277Ctor.sniperFlags);
    expectEqual("CCameraHud flags", hud.cameraFlags(), og277Ctor.cameraFlags);
    expectEqual("ctor active IHud hidden", hud.isVisible(), false);
    expectEqual("ctor +0x18", hud.steeringMode(), og277Ctor.steering);
    expectEqual("ctor +0x1c", hud.throttleMode(), og277Ctor.throttle);
    const auto& t = hud.radioToggle;
    expectEqual("ToggleButton flags", t.flags, og277Ctor.toggleFlags);
    expectEqual("ToggleButton frame", t.frame, og277Ctor.toggleFrame);
    for (size_t i = 0; i < 4; ++i) expectEqual("ToggleButton region", bits(t.touchRegion[i]), og277Ctor.toggleRegion[i]);
    expectEqual("ToggleButton type", t.buttonType, og277Ctor.toggleType);
    expectEqual("ToggleButton inactive frame", t.inactiveFrame, og277Ctor.toggleInactive);
    expectEqual("ToggleButton toggled", t.toggled, og277Ctor.toggled);
    expectEqual("Background flags", hud.background.flags, og277Ctor.backgroundFlags);
    expectEqual("Background frame", hud.background.frame, og277Ctor.backgroundFrame);
    expectEqual("Background photo", hud.background.photoTaken, og277Ctor.photo);
    expectEqual("Background timer", hud.background.timer, og277Ctor.timer);
    for (uint16_t slot = hudAnalogStick; slot <= hudWeaponSelectorExtra; slot += 4)
        if (og277Tracked(slot))
            expectEqual("ctor visible " + std::to_string(slot), hud.componentVisible(slot),
                        ((og277CtorVisibleMask >> (slot / 4)) & 1) != 0);
}

// CHudManager::sniping 0x323abd interleaved with show / hide / walking / driving / showCash.
void testOg277Session(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    // OG-141: Radio::show (the driving show's bit 24) reads the SoundManager.
    Og141Input soundInput;
    hud.bindInput(&soundInput);
    bool cutscene = false;
    ScriptedPlayer player;
    RecordedControls controls;
    RetailWorldHud world(hud, cutscene, player, controls);
    size_t index = 0;
    for (const auto& step : og277Session) {
        const std::string op = step.op;
        const std::string where = "OG-277 session step " + std::to_string(index++) + " " + op + "(" + std::to_string(step.arg) + ")";
        controls.calls.clear();
        if (op == "show") world.show();
        else if (op == "hide") world.hide();
        else if (op == "walking") world.walking();
        else if (op == "driving") {
            player.metatype = step.arg ? std::optional<int32_t>(step.arg) : std::nullopt;
            world.driving();
        } else if (op == "sniping") {
            player.weapon = step.arg;
            world.sniping();
        } else if (op == "showCash") world.showCash(step.arg != 0);
        else throw std::runtime_error(where + ": unknown op");
        expectSnap(where, hud, controls, step.snap);
    }
}

// CHudManager::blink 0x323705: every component's visible / blinking bits and blink timer.
void testOg277Blink(const RetailSprite& sprite)
{
    for (const auto& row : og277Blink) {
        const std::string where = "OG-277 blink(" + std::to_string(row.element) + ") visible " + std::to_string(row.visible);
        RetailHud hud(sprite);
        // OG-141: Radio::show (the driving show's bit 24) reads the SoundManager.
        Og141Input soundInput;
        hud.bindInput(&soundInput);
        bool cutscene = false;
        ScriptedPlayer player;
        RecordedControls controls;
        RetailWorldHud world(hud, cutscene, player, controls);
        const auto componentAt = [&](uint16_t slot) -> RetailHudElement* {
            if (auto* c = hud.component(slot)) return c;
            return controls.controlElement(slot);
        };
        for (const auto& c : row.components)
            if (auto* e = componentAt(c.slot)) {
                e->flags = (e->flags & ~1u) | uint32_t(row.visible);
                e->blinkTimer = 0x77;
            }
        world.blink(row.element);
        size_t compared = 0;
        for (const auto& c : row.components)
            if (const auto* e = componentAt(c.slot)) {
                expectEqual(where + " +" + std::to_string(c.slot) + " visible / blinking", e->flags & 0x11u, c.flags & 0x11u);
                expectEqual(where + " +" + std::to_string(c.slot) + " timer", e->blinkTimer, c.timer);
                ++compared;
            }
        expectEqual(where + " components compared", compared >= 30, true);
    }
}

// CHudManager::setSteeringMode 0x2ebd29 / setThrottleMode 0x2ebc9d.
void og277ModesPure()
{
    // The flag edits over every traced word (RetailHud keeps the CDrivingHud word private; the hidden rows
    // are the bare word edits, and the driving-HUD reshow of the visible rows does not touch the word).
    for (const auto& row : og277Modes) {
        const std::string where = std::string(row.steer ? "setSteeringMode(" : "setThrottleMode(") + std::to_string(row.mode) +
                                  ") flags " + std::to_string(row.flags) + " visible " + std::to_string(row.visible);
        const uint32_t before = row.before.flags[1];
        if (!row.visible) expectEqual(where + " word before", before, row.flags);
        if (row.steer) {
            const auto steer = retailHudSteeringFlags(before, row.mode);
            const uint32_t after = steer.throttle ? retailHudThrottleFlags(steer.flags, *steer.throttle) : steer.flags;
            expectEqual(where + " CDrivingHud flags", after, row.after.flags[1]);
            expectEqual(where + " +0x1c", steer.throttle ? *steer.throttle : row.before.throttle, row.after.throttle);
            expectEqual(where + " +0x18", row.mode, row.after.steering);
        } else {
            expectEqual(where + " CDrivingHud flags", retailHudThrottleFlags(before, row.mode), row.after.flags[1]);
            expectEqual(where + " +0x1c", row.mode, row.after.throttle);
            expectEqual(where + " +0x18", row.before.steering, row.after.steering);
        }
    }
}

void testOg277Modes(const RetailSprite& sprite)
{
    // The whole call through RetailWorldHud over the rows whose CDrivingHud word is the ctor's.
    size_t full = 0;
    for (const auto& row : og277Modes) {
        RetailHud hud(sprite);
        // OG-141: Radio::show (the driving show's bit 24) reads the SoundManager.
        Og141Input soundInput;
        hud.bindInput(&soundInput);
        if (hud.drivingFlags() != row.flags) continue;
        const std::string where = std::string(row.steer ? "world setSteeringMode(" : "world setThrottleMode(") +
                                  std::to_string(row.mode) + ") visible " + std::to_string(row.visible);
        bool cutscene = false;
        ScriptedPlayer player;
        player.metatype = 39;
        RecordedControls controls;
        RetailWorldHud world(hud, cutscene, player, controls);
        if (row.visible) {
            world.show();
            world.driving();
        }
        expectSnap(where + " before", hud, controls, row.before);
        controls.calls.clear();
        if (row.steer) world.setSteeringMode(row.mode);
        else world.setThrottleMode(row.mode);
        expectSnap(where + " after", hud, controls, row.after);
        ++full;
    }
    // og277_oracle.py FLAGS: the ctor word 0x19c0e198 and 0x19c0e198 & ~0x30004 (the same word).
    expectEqual("OG-277 modes rows over the ctor word", full, size_t(72));
}

// Weapon::photo's +0x74 +0x38 store, Background::update / draw2d, ToggleButton::draw2d.
void testOg277Photo(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    // OG-141: Radio::show (the driving show's bit 24) reads the SoundManager.
    Og141Input soundInput;
    hud.bindInput(&soundInput);
    bool cutscene = false;
    ScriptedPlayer player;
    RecordedControls controls;
    RetailWorldHud world(hud, cutscene, player, controls);
    world.setPhotoTaken();
    expectEqual("Weapon::photo Background +0x38", hud.background.photoTaken, og277Photo.stored);
    auto& bg = hud.background;
    // The traced Background steps continue from Weapon::photo's store (+0x38 = 1, +0x3c untouched).
    size_t index = 0;
    for (const auto& step : og277Background) {
        const std::string op = step.op;
        const std::string where = "Background step " + std::to_string(index++) + " " + op;
        RetailHudDrawList out;
        if (op == "photo") world.setPhotoTaken();
        else if (op == "raw") {
            bg.photoTaken = step.a != 0;
            bg.timer = step.b;
        } else if (op == "update") bg.update(fromBits64(step.msBits));
        else if (op == "draw") {
            bg.flags = (bg.flags & ~1u) | uint32_t(step.a);
            bg.draw2d(std::array<int32_t, 2>{1024, 768}, out);
        } else throw std::runtime_error(where + ": unknown op");
        expectEqual(where + " +0x38", bg.photoTaken, step.photo);
        expectEqual(where + " +0x3c", bg.timer, step.timer);
        expectOg277Draws(where, out, step.draws);
    }
    // Without Application::GetScreenDimensions the photo frame's rectangle has no size: the draw throws.
    bg.photoTaken = true;
    RetailHudDrawList none;
    expectThrows("Background::draw2d without screen dimensions", [&] { bg.draw2d(std::nullopt, none); });
    // The Frame carries the dimensions into RetailHud::draw (the +0x74 slot).
    RetailHud::Frame frame;
    frame.screenDimensions = std::array<int32_t, 2>{1024, 768};
    bg.flags |= 1;
    const auto all = hud.draw(frame);
    expectEqual("RetailHud::draw paints the photo rectangle",
                std::count_if(all.begin(), all.end(), [](const RetailHudCommand& c) { return c.op == RetailHudCommand::Op::drawRectangle; }),
                std::ptrdiff_t(1));
    auto& toggle = hud.radioToggle;
    for (const auto& row : og277Toggle) {
        toggle.toggled = row.toggled;
        toggle.flags = row.flags;
        toggle.blinkTimer = row.timer;
        RetailHudDrawList out;
        toggle.draw2d(out);
        expectOg277Draws("ToggleButton::draw2d toggled " + std::to_string(row.toggled) + " flags " + std::to_string(row.flags) +
                             " timer " + std::to_string(row.timer),
                         out, row.paints);
    }
    // CControlManager::enterCar: +0x68 +0x40 = toggled; Radio +0x54 bit 0 the inverse (retailHudRadioFlags).
    for (const bool toggled : {false, true}) {
        hud.radio.radioFlags = 0xfffffffeu;
        world.setRadioToggle(toggled);
        expectEqual("setRadioToggle +0x40", world.radioToggleToggled(), toggled);
        expectEqual("setRadioToggle Radio +0x54", hud.radio.radioFlags, retailHudRadioFlags(toggled, 0xfffffffeu));
    }
}

// ---------------------------------------------------------------- OG-141
std::string describe(const Og141Event& e)
{
    std::ostringstream s;
    s << e.kind << "(" << e.a << "," << e.b << "," << e.c << " region " << std::hex << e.region[0] << "," << e.region[1]
      << "," << e.region[2] << "," << e.region[3] << std::dec << ")";
    return s.str();
}

void expectEvents(const std::string& where, const std::vector<Og141Event>& actual, const std::vector<Og141Event>& want)
{
    ++checks;
    if (actual == want) return;
    std::ostringstream s;
    s << where << ": calls differ\n  expected:";
    for (const auto& e : want) s << "\n    " << describe(e);
    s << "\n  actual:";
    for (const auto& e : actual) s << "\n    " << describe(e);
    throw std::runtime_error(s.str());
}

template <class F>
void expectThrowNaming(const std::string& where, const std::string& needle, F&& f)
{
    ++checks;
    try {
        f();
    } catch (const std::logic_error& error) {
        if (std::string(error.what()).find(needle) == std::string::npos)
            throw std::runtime_error(where + ": the throw does not name " + needle + ": " + error.what());
        return;
    }
    throw std::runtime_error(where + ": expected a throw naming " + needle);
}

// Radio +0x6c: Radio::Radio 0x32a815, show 0x32a661, draw2d 0x32a7e1, processTouch 0x32a88d (SwipeButton
// 0x32bc9d) and SwipeButton::processTouchRelease 0x32bbdd against og141_oracle.py radio.
void testOg141Radio(const RetailSprite& sprite)
{
    RetailHudRadio radio(sprite, retailHudComponent(hudRadio).args);
    const auto& c = og141RadioCtor;
    expectEqual("Radio flags", radio.flags, c.flags);
    expectEqual("Radio region", Og141Input::regionBits(radio.touchRegion) == c.region, true);
    expectEqual("Radio frame", radio.frame, c.frame);
    expectEqual("Radio +0x38", radio.swipeDirection, c.swipe);
    expectAnim("Radio AnimObject", radio.animation, c.anim);
    expectEqual("Radio wasInRegionLastFrame", radio.wasInRegionLastFrame, c.was);
    const std::array<int32_t, 5> words{radio.stationAnimation, radio.animation44, radio.animation48, radio.offFrame,
                                       radio.animation50};
    expectEqual("Radio +0x40..+0x50", words == c.words, true);
    expectEqual("Radio +0x54", radio.radioFlags, c.radioFlags);
    // Unbound: the paths that read nothing outside the object run; the first read throws naming its call.
    expectThrowNaming("Radio::show unbound", "Radio::show 0x32a661", [&] { radio.show(); });
    radio.flags = c.flags;
    radio.processTouch(7); // hidden: returns before SwipeButton::processTouch
    radio.flags = 9;
    radio.radioFlags = 1;
    radio.processTouch(7); // +0x54 bit 0: returns
    radio.radioFlags = 0;
    expectThrowNaming("Radio::processTouch unbound", "Radio::processTouch 0x32a88d", [&] { radio.processTouch(7); });
    radio.flags = c.flags;
    Og141Input in;
    radio.input = &in;
    size_t index = 0;
    for (const auto& step : og141Radio) {
        const std::string op = step.op;
        const std::string where = "Radio step " + std::to_string(index++) + " " + op;
        const auto& a = step.args;
        in.events.clear();
        RetailHudDrawList out;
        if (op == "show") {
            in.sound = uint32_t(a[0]);
            in.station = a[1];
            radio.show();
        } else if (op == "draw") {
            radio.flags = uint32_t(a[0]);
            radio.radioFlags = uint32_t(a[1]);
            radio.draw2d(sprite, out);
        } else if (op == "touch") {
            radio.flags = uint32_t(a[0]);
            radio.radioFlags = uint32_t(a[1]);
            in.swipe = a[2];
            in.sound = uint32_t(a[3]);
            in.station = a[4];
            in.last = a[5];
            in.next = a[6];
            radio.processTouch(7);
        } else if (op == "release") {
            radio.processTouchRelease();
        } else {
            throw std::runtime_error(where + ": unknown op");
        }
        expectEqual(where + " flags", radio.flags, step.flags);
        expectEqual(where + " +0x38", radio.swipeDirection, step.swipe);
        expectAnim(where, radio.animation, step.anim);
        expectEqual(where + " +0x54", radio.radioFlags, step.radioFlags);
        expectEvents(where, in.events, step.events);
        expectOg277Draws(where, out, step.paints);
    }
}

// ToggleButton +0x68: processTouch 0x32c249 / processTouchRelease 0x32c369 against og141_oracle.py toggle.
void testOg141Toggle(const RetailSprite& sprite)
{
    RetailHudToggleButton toggle(sprite, 145, 147);
    toggle.flags = 0xb;
    expectThrowNaming("ToggleButton::processTouchRelease unbound", "VirtualButton::processTouchRelease 0x32c68d",
                      [&] { toggle.processTouchRelease(); });
    Og141Input in;
    toggle.input = &in;
    for (const auto& row : og141Toggle) {
        const std::string where = std::string(row.release ? "ToggleButton::processTouchRelease" : "ToggleButton::processTouch") +
                                  " flags " + std::to_string(row.flags) + " toggled " + std::to_string(row.toggled) +
                                  " was " + std::to_string(row.was);
        toggle.flags = row.flags;
        toggle.toggled = row.toggled;
        toggle.wasInRegionLastFrame = row.was;
        in.events.clear();
        if (row.release) toggle.processTouchRelease();
        else toggle.processTouch(4);
        expectEqual(where + " flags", toggle.flags, row.after);
        expectEqual(where + " toggled", toggle.toggled, row.toggledAfter);
        expectEvents(where, in.events, row.raised);
    }
}

// VirtualButton: the CHudManager +0x78 / +0x7c ctor 0x32c4d1, update 0x32c475, processTouch 0x32c729 and
// processTouchRelease 0x32c68d against og141_oracle.py button.
void testOg141Buttons(const RetailSprite& sprite)
{
    for (const auto& c : og141Buttons) {
        const std::string name = "VirtualButton(" + std::to_string(c.frame) + ", " + std::to_string(c.type) + ")";
        RetailHudVirtualButton button(sprite, c.frame, c.type, true);
        expectEqual(name + " flags", button.flags, c.flags);
        expectEqual(name + " region", Og141Input::regionBits(button.touchRegion) == c.region, true);
        expectEqual(name + " type", button.buttonType, c.buttonType);
        // Unbound: hidden, update reads nothing; visible, the first TouchScreenBase / EventManager call throws.
        button.update();
        button.flags = 5;
        expectThrowNaming(name + " update unbound", "VirtualButton::update 0x32c475", [&] { button.update(); });
        expectThrowNaming(name + " processTouch unbound", "VirtualButton::processTouch 0x32c729",
                          [&] { button.processTouch(1); });
        button.flags = 7;
        expectThrowNaming(name + " processTouchRelease unbound", "VirtualButton::processTouchRelease 0x32c68d",
                          [&] { button.processTouchRelease(); });
        Og141Input in;
        button.input = &in;
        size_t index = 0;
        for (const auto& step : c.steps) {
            const std::string where = name + " step " + std::to_string(index++) + " fn " + std::to_string(step.fn) +
                                      " flags " + std::to_string(step.flags);
            button.flags = step.flags;
            button.wasInRegionLastFrame = step.was;
            in.initiated = step.initiated;
            in.inRegion = step.inRegion;
            in.events.clear();
            if (step.fn == 0) button.update();
            else if (step.fn == 1) button.processTouch(5);
            else button.processTouchRelease();
            expectEqual(where + " flags", button.flags, step.after);
            expectEqual(where + " wasInRegionLastFrame", button.wasInRegionLastFrame, step.wasAfter);
            expectEvents(where, in.events, step.events);
        }
    }
}

// RetailHud with the OG-141 components: the bound input reaches every VirtualButton, ToggleButton +0x68 and Radio
// +0x6c; the driving show runs Radio::show; RetailHud::update runs button120 / button124 VirtualButton::update in
// regUpdatableComponents order; RetailHud::draw paints Radio::draw2d natively.
void testOg141Hud(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    bool cutscene = false;
    ScriptedPlayer player;
    RecordedControls controls;
    RetailWorldHud world(hud, cutscene, player, controls);
    world.show();
    // CDrivingHud::show bit 24 shows ToggleButton +0x68 and Radio +0x6c: Radio::show reads the SoundManager.
    expectThrowNaming("driving show, unbound Radio::show", "Radio::show 0x32a661", [&] { world.driving(); });
    Og141Input in;
    in.station = 4;
    in.strings[0] = "$0"; // OG-141b: the driving HUD's Cash +0xa0 draw (PlayerTest +0x1a4 = 0)
    hud.bindInput(&in);
    world.walking();
    world.driving();
    expectEqual("driving show: Radio visible", hud.componentVisible(hudRadio), true);
    expectEqual("Radio::show SetAnim(+0x40 + station)", hud.radio.animation.animation, 26 + 4);
    const auto frame = [] {
        RetailHud::Frame f;
        f.contextArmor = 0;
        return f;
    }();
    // The radio's draw2d in the draw list, at its regDrawableComponents place (after ToggleButton +0x68).
    RetailHudDrawList radioDraw;
    hud.radio.draw2d(sprite, radioDraw);
    expectEqual("Radio::draw2d paints", radioDraw.size(), size_t(2));
    const auto draws = hud.draw(frame);
    expectEqual("RetailHud::draw has no external Radio slot",
                std::none_of(draws.begin(), draws.end(),
                             [](const RetailHudCommand& c) {
                                 return c.op == RetailHudCommand::Op::external && c.component == hudRadio;
                             }),
                true);
    expectEqual("RetailHud::draw paints Radio::draw2d",
                std::search(draws.begin(), draws.end(), radioDraw.begin(), radioDraw.end()) != draws.end(), true);
    // ToggleButton +0x68 touch: press, then release in the region raises Released (button type 8) and toggles.
    in.events.clear();
    hud.radioToggle.processTouch(2);
    hud.radioToggle.wasInRegionLastFrame = true;
    hud.radioToggle.processTouchRelease();
    expectEvents("ToggleButton +0x68 release", in.events, {{"raise", 13, 2, 8, {}}});
    expectEqual("ToggleButton +0x68 toggled", hud.radioToggleToggled(), false);
    // button120 / button124: hidden in the driving HUD, so RetailHud::update reads no touch.
    in.events.clear();
    std::vector<RetailHudText> texts;
    hud.update(frame, texts);
    expectEvents("update with button120 / 124 hidden", in.events, {});
    // The sniper HUD shows them (CSniperHud bit 30): each VirtualButton::update runs, +0x78 then +0x7c.
    player.weapon = 5;
    world.sniping();
    in.initiated = 3;
    in.inRegion = 3;
    hud.update(frame, texts);
    const auto region = [&](uint16_t slot) { return Og141Input::regionBits(hud.component(slot)->touchRegion); };
    expectEvents("update: VirtualButton::update of +0x78 then +0x7c", in.events,
                 {{"initiated", 0, 0, 0, region(hudButton120)}, {"raise", 13, 0, 10, {}},
                  {"inRegion", 0, 0, 0, region(hudButton120)}, {"initiated", 0, 0, 0, region(hudButton124)},
                  {"raise", 13, 0, 0, {}}, {"inRegion", 0, 0, 0, region(hudButton124)}});
    in.events.clear();
    in.initiated = -1;
    hud.update(frame, texts);
    expectEvents("update: the touch ended (Released)", in.events,
                 {{"initiated", 0, 0, 0, region(hudButton120)}, {"raise", 13, 2, 10, {}},
                  {"inRegion", 0, 0, 0, region(hudButton120)}, {"initiated", 0, 0, 0, region(hudButton124)},
                  {"raise", 13, 2, 0, {}}, {"inRegion", 0, 0, 0, region(hudButton124)}});
    // The touch routing pass reaches the bound buttons through RetailHud::component.
    in.events.clear();
    hud.component(hudButton120)->processTouch(1);
    expectEvents("component(+0x78) processTouch", in.events, {{"raise", 13, 0, 10, {}}});
    hud.bindInput(nullptr);
    expectThrowNaming("update unbound with button120 visible", "VirtualButton::update 0x32c475",
                      [&] { hud.update(frame, texts); });
}

// ---------------------------------------------------------------- OG-141b
// og141b_oracle.py's draw events: paints and the setTransform into the draw list, formatAmount calls into
// the input's events.
RetailHudDrawList og141bDraws(const std::vector<Og141bCmd>& cmds, std::vector<Og141Event>& formats)
{
    RetailHudDrawList out;
    for (const auto& c : cmds) {
        if (c.kind == 0) out.push_back(og277Command(c.paint));
        else if (c.kind == 1) {
            RetailHudCommand reset;
            reset.op = RetailHudCommand::Op::resetWorldTransform;
            out.push_back(reset);
        } else formats.push_back({"format", c.amount, c.html, c.currency, {}});
    }
    return out;
}

void expectCommands(const std::string& where, const RetailHudDrawList& actual, const RetailHudDrawList& want)
{
    ++checks;
    if (actual == want) return;
    std::ostringstream s;
    s << where << ": draw list differs\n  expected:";
    for (const auto& c : want) s << "\n    " << describe(c);
    s << "\n  actual:";
    for (const auto& c : actual) s << "\n    " << describe(c);
    throw std::runtime_error(s.str());
}

// Cash +0xa0 (and the Reward's): Cash::Cash 0x327db0, AlignLeft 0x327a4d / AlignRight 0x327a29, SetPosition
// 0x3279e9, update 0x327bbc, draw2d 0x327be8 and drawCash 0x327a70 against og141b_oracle.py cash.
void testOg141bCash(const RetailSprite& sprite)
{
    for (const auto& k : og141bCash) {
        const std::string label = std::string("Cash ") + k.label;
        RetailHudCash cash(k.args[0], k.args[1], k.args[2], k.args[3], k.args[4]);
        expectEqual(label + " ctor flags", cash.flags, k.flags);
        expectEqual(label + " ctor frame", cash.frame, k.frame);
        expectEqual(label + " ctor +0x38", cash.amount, k.amount);
        std::array<int32_t, 15> words{};
        for (size_t i = 0; i < 10; ++i) words[i] = cash.characterFrames[i];
        words[10] = cash.firstFrame;
        words[11] = cash.unknown68;
        words[12] = cash.unknown6c;
        words[13] = cash.unknown70;
        words[14] = cash.unknown74;
        expectEqual(label + " ctor +0x3c..+0x74", words == k.words, true);
        expectEqual(label + " ctor +0x7c", cash.x, k.x);
        expectEqual(label + " ctor +0x84", cash.leftAligned, k.left);
        // Application::GetScreenDimensions: the oracle's 480 x 320.
        if (k.place == 1) cash.alignLeft(480);
        if (k.place == 2) cash.alignRight(480);
        expectEqual(label + " aligned +0x7c", cash.x, k.alignedX);
        expectEqual(label + " aligned +0x84", cash.leftAligned, k.alignedLeft);
        expectEqual(label + " align reads the screen", k.place != 0, k.alignedScreen);
        if (k.place == 1) cash.setPosition(8, 152);
        if (k.place == 2) cash.setPosition(300, 20);
        expectEqual(label + " placed +0x7c", cash.x, k.placedX);
        expectEqual(label + " placed +0x80", cash.y, k.placedY);
        Og141Input in;
        size_t index = 0;
        for (const auto& step : k.steps) {
            const std::string where = label + " step " + std::to_string(index++);
            if (!step.draw) {
                expectEqual(where + " +0x38 before", cash.amount, step.before);
                cash.update(step.player ? std::optional<int32_t>(step.playerCash) : std::nullopt);
                expectEqual(where + " +0x38", cash.amount, step.amount);
                continue;
            }
            cash.amount = step.amount;
            cash.flags = step.flags;
            in.strings = {{step.amount, step.text}};
            in.events.clear();
            RetailHudDrawList out;
            cash.draw2d(sprite, step.player, &in, out);
            std::vector<Og141Event> formats;
            const auto want = og141bDraws(step.cmds, formats);
            expectCommands(where + " \"" + step.text + "\"", out, want);
            expectEvents(where + " formatAmount", in.events, formats);
        }
    }
    // Unbound: without a Player or hidden nothing is reached; a visible draw throws naming the StringManager call.
    RetailHudCash cash(87, 86, 97, 172, -1);
    RetailHudDrawList none;
    cash.flags = 9;
    cash.draw2d(sprite, false, nullptr, none);
    cash.flags = 8;
    cash.draw2d(sprite, true, nullptr, none);
    expectEqual("Cash::draw2d hidden / no Player", none.empty(), true);
    cash.flags = 9;
    expectThrowNaming("Cash::draw2d unbound", "Cash::drawCash 0x327a71", [&] { cash.draw2d(sprite, true, nullptr, none); });
    // The 33-entry stack table: 33 entries paint; a 34th byte (any byte stores at table[count]) overflows it.
    Og141Input in;
    cash.amount = 1;
    in.strings = {{1, std::string(33, '1')}};
    RetailHudDrawList out;
    cash.draw2d(sprite, true, &in, out);
    expectEqual("Cash::drawCash 33 entries", out.size(), size_t(34));
    in.strings = {{1, std::string(33, '1') + "x"}};
    out.clear();
    expectThrows("Cash::drawCash past its 33 entries", [&] { cash.draw2d(sprite, true, &in, out); });
    // CHudManager +0xa0: RetailHud's own Cash, updated from the Frame's PlayerTest +0x1a4 and drawn at its slot.
    RetailHud hud(sprite);
    Og141Input hudIn;
    hudIn.strings = {{1234, "$1,234"}};
    hud.bindInput(&hudIn);
    hud.show();
    RetailHud::Frame frame;
    frame.contextArmor = 0;
    frame.playerCash = 1234;
    std::vector<RetailHudText> texts;
    hud.update(frame, texts);
    expectEqual("RetailHud::update Cash::update", hud.cash.amount, 1234);
    RetailHudDrawList cashOnly;
    hud.cash.draw2d(sprite, true, &hudIn, cashOnly);
    expectEqual("Cash visible in the walking HUD", hud.componentVisible(hudCash) && cashOnly.size() > 1, true);
    const auto all = hud.draw(frame);
    expectEqual("RetailHud::draw has no external Cash slot",
                std::none_of(all.begin(), all.end(),
                             [](const RetailHudCommand& c) {
                                 return c.op == RetailHudCommand::Op::external && c.component == hudCash;
                             }),
                true);
    expectEqual("RetailHud::draw paints Cash::draw2d",
                std::search(all.begin(), all.end(), cashOnly.begin(), cashOnly.end()) != all.end(), true);
    frame.playerPresent = false;
    frame.playerCash = 99;
    hud.update(frame, texts);
    expectEqual("RetailHud::update without a Player keeps +0x38", hud.cash.amount, 1234);
}

// The Reward's RetailRewardHost calls over its own AnimObject +0x38 and Cash +0x4c, as
// world_host_mission_flow.cpp RetailWorldRewardHost does (Reward::Reward 0x32ae69: SetAnim(-1), Cash(sprite,
// 75, 74, 85, 85, 72), AlignLeft, SetPosition(8, 152)); world_host_mission_flow tests that host itself.
struct Og141bRewardHost final : RetailRewardHost, RetailHudRewardSource {
    const RetailSprite& sprite;
    bool cinematic = false;
    RetailReward reward{13};
    RetailAnimObject animation;
    RetailHudCash cash{75, 74, 85, 85, 72};
    explicit Og141bRewardHost(const RetailSprite& value) : sprite(value)
    {
        animation.setAnim(-1);
        cash.alignLeft(480);
        cash.setPosition(8, 152);
    }
    bool inCinematic() override { return cinematic; }
    void setAnimation(int32_t id) override { animation.setAnim(id); }
    void updateAnimation(int32_t) override { animation.update(sprite); }
    bool animationOver() override { return animation.isAnimOver(sprite); }
    void setCash(int32_t amount) override { cash.setCash(amount); }
    void showCash() override { cash.show(); }
    void hideCash() override { cash.hide(); }
    bool rewardActive() const override { return reward.active; }
    const RetailAnimObject& rewardAnimation() const override { return animation; }
    const RetailHudCash& rewardCash() const override { return cash; }
    void updateReward(double elapsedMs) override { reward.update(*this, elapsedMs); }
};

void expectReward(const std::string& where, const Og141bRewardHost& host, const Og141bRewardStep& s)
{
    expectEqual(where + " +0x3c", host.reward.rewardAnimation, s.anim13);
    expectEqual(where + " +0x40", host.reward.timer, s.timer);
    expectEqual(where + " +0x44", host.reward.currentAnimation, s.current);
    expectEqual(where + " +0x48", host.reward.countingDown, s.counting);
    expectEqual(where + " +0x50", host.reward.active, s.active);
    expectAnim(where + " +0x38", host.animation, s.anim);
    expectEqual(where + " cash flags", host.cash.flags, s.cash.flags);
    expectEqual(where + " cash +0x38", host.cash.amount, s.cash.amount);
    expectEqual(where + " cash +0x7c", host.cash.x, s.cash.x);
    expectEqual(where + " cash +0x80", host.cash.y, s.cash.y);
    expectEqual(where + " cash +0x84", host.cash.leftAligned, s.cash.left);
}

// Reward (CHudManager +0xb4): setMessage 0x32ad75, update 0x32addd and draw2d 0x32adb1 against og141b_oracle.py
// reward; then RetailHud::bindReward runs it at its regUpdatableComponents / regDrawableComponents slots.
void testOg141bReward(const RetailSprite& sprite)
{
    Og141bRewardHost host(sprite);
    expectReward("Reward ctor", host, og141bRewardCtor);
    Og141Input in;
    in.strings = {{500, "$500"}, {75, "$75"}, {2000, "$2,000"}};
    size_t index = 0;
    for (const auto& s : og141bReward) {
        const std::string op = s.op;
        const std::string where = "Reward step " + std::to_string(index++) + " " + op;
        in.events.clear();
        RetailHudDrawList out;
        if (op == "message") host.reward.setMessage(host, s.a, s.b);
        else if (op == "update") {
            host.cinematic = s.b != 0;
            host.reward.update(host, fromBits64(s.msBits));
        } else if (op == "draw") {
            retailHudRewardDraw2d(sprite, s.a != 0, host.reward.active, host.animation, host.cash, s.b != 0, &in, out);
        } else throw std::runtime_error(where + ": unknown op");
        expectReward(where, host, s);
        std::vector<Og141Event> formats;
        expectCommands(where, out, og141bDraws(s.cmds, formats));
        expectEvents(where + " formatAmount", in.events, formats);
    }
    // RetailHud: unbound, the +0xb4 slot stays an external command; bound, RetailHud::update runs Reward::update
    // and RetailHud::draw paints Reward::draw2d there.
    RetailHud hud(sprite);
    hud.bindInput(&in);
    hud.show();
    RetailHud::Frame frame;
    frame.contextArmor = 0;
    in.strings[0] = "$0";
    const auto external = hud.draw(frame);
    expectEqual("unbound Reward is external",
                std::any_of(external.begin(), external.end(),
                            [](const RetailHudCommand& c) {
                                return c.op == RetailHudCommand::Op::external && c.component == hudReward;
                            }),
                true);
    Og141bRewardHost bound(sprite);
    hud.bindReward(&bound);
    bound.reward.setMessage(bound, 500, 1000);
    std::vector<RetailHudText> texts;
    frame.elapsedMs = 33.0;
    hud.update(frame, texts);
    Og141bRewardHost twin(sprite);
    twin.reward.setMessage(twin, 500, 1000);
    twin.reward.update(twin, 33.0);
    expectAnim("RetailHud::update Reward::update", bound.animation,
               Anim{twin.animation.animation, bits(twin.animation.frame), twin.animation.frameLimit});
    expectEqual("RetailHud::update Reward timer", bound.reward.timer, twin.reward.timer);
    RetailHudDrawList rewardOnly;
    retailHudRewardDraw2d(sprite, false, true, bound.animation, bound.cash, true, &in, rewardOnly);
    expectEqual("Reward::draw2d paints", rewardOnly.empty(), false);
    const auto all = hud.draw(frame);
    expectEqual("bound Reward is not external",
                std::none_of(all.begin(), all.end(),
                             [](const RetailHudCommand& c) {
                                 return c.op == RetailHudCommand::Op::external && c.component == hudReward;
                             }),
                true);
    expectEqual("RetailHud::draw paints Reward::draw2d",
                std::search(all.begin(), all.end(), rewardOnly.begin(), rewardOnly.end()) != all.end(), true);
    frame.inCinematic = true;
    const auto cinematic = hud.draw(frame);
    expectEqual("Reward::draw2d in a cinematic paints nothing",
                std::search(cinematic.begin(), cinematic.end(), rewardOnly.begin(), rewardOnly.end()) == cinematic.end(),
                true);
    hud.bindReward(nullptr);
}

// AnimatedButton (radioButton +0x80's class): update 0x327034 and draw2d 0x327058 against og141b_oracle.py
// animated (42, 11).
void testOg141bAnimated(const RetailSprite& sprite)
{
    RetailHudAnimatedButton button(sprite, 42, 11);
    const auto check = [&](const std::string& where, const Og141bAnimatedStep& s) {
        expectEqual(where + " flags", button.flags, s.flags);
        expectEqual(where + " +0x28", button.wasInRegionLastFrame, s.was);
        expectEqual(where + " region", Og141Input::regionBits(button.touchRegion) == s.region, true);
        expectEqual(where + " +0x38", button.buttonType, s.type);
        expectAnim(where, button.animation, s.anim);
    };
    check("AnimatedButton ctor", og141bAnimatedCtor);
    // Unbound: a hidden button reads no touch; a visible one throws naming VirtualButton::update.
    RetailHudAnimatedButton unbound(sprite, 42, 11);
    unbound.flags = 4;
    unbound.update(sprite);
    unbound.flags = 5;
    expectThrowNaming("AnimatedButton::update unbound", "VirtualButton::update 0x32c475", [&] { unbound.update(sprite); });
    Og141Input in;
    button.input = &in;
    size_t index = 0;
    for (const auto& s : og141bAnimated) {
        const std::string where = "AnimatedButton step " + std::to_string(index++);
        if (s.setAnim != -2) button.setAnim(s.setAnim);
        button.flags = s.inFlags;
        button.wasInRegionLastFrame = s.inWas;
        in.initiated = s.initiated;
        in.inRegion = s.inRegion;
        in.events.clear();
        button.update(sprite);
        expectEvents(where + " calls", in.events, s.events);
        check(where, s);
        RetailHudDrawList out;
        button.draw2d(sprite, out);
        expectOg277Draws(where, out, s.draws);
    }
}

// CHudManager::update 0x324399's RetailHud part: the radio flags, then, unless locked (+0xd0), the
// resetElements routing pass with the default receiver (+0xcc).
void testOg141bManager(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    RecordedControls controls;
    const auto control = [&](uint16_t slot) { return controls.controlElement(slot); };
    expectEqual("ctor unlocked", hud.isLocked(), false);
    expectThrowNaming("updateManager unbound", "CHudManager::update 0x324399", [&] { hud.updateManager(33.0, control); });
    Og141Input in;
    hud.bindInput(&in);
    expectThrowNaming("updateManager without the control objects", "CHudManager::update 0x324399",
                      [&] { hud.updateManager(33.0, {}); });
    in.events.clear();
    hud.updateManager(33.0, control);
    size_t initiated = 0, inRegion = 0;
    for (const auto& e : in.events) {
        initiated += std::string(e.kind) == "initiated";
        inRegion += std::string(e.kind) == "inRegion";
    }
    expectEqual("routing reads every resetElements region", initiated, retailHudResetElements.size());
    expectEqual("routing reads every wasInRegionLastFrame region", inRegion, retailHudResetElements.size());
    // The radio flags run whatever the lock: ToggleButton +0x68's toggle sets Radio +0x54 bit 0.
    hud.lock();
    expectEqual("lock", hud.isLocked(), true);
    in.events.clear();
    hud.radioToggle.toggled = !hud.radioToggle.toggled;
    const uint32_t radioBefore = hud.radio.radioFlags;
    hud.updateManager(33.0, control);
    expectEqual("locked: no routing read", in.events.empty(), true);
    expectEqual("locked: the radio flags still update", hud.radio.radioFlags != radioBefore, true);
    hud.unlock();
    expectEqual("unlock", hud.isLocked(), false);
    // The default receiver (+0xcc, the CameraManager's): a touch no element took goes to it, else a used one releases.
    struct Og141bReceiver final : RetailHudTouchReceiver {
        bool used = false;
        int32_t touched = -1;
        bool released = false;
        void processTouch(int32_t id) override { touched = id; }
        void processTouchRelease() override { released = true; }
        bool isUsed() const override { return used; }
    } receiver;
    hud.setDefaultReceiver(&receiver);
    expectEqual("getDefaultReceiver", hud.getDefaultReceiver() == &receiver, true);
    in.ids = {5};
    hud.updateManager(33.0, control);
    expectEqual("default receiver processTouch", receiver.touched, 5);
    in.ids = {};
    receiver.used = true;
    hud.updateManager(33.0, control);
    expectEqual("default receiver processTouchRelease", receiver.released, true);
    // CHudManager::init 0x3235a4 (GS3DStuff::unload): +0xcc = 0, +4 = +8 (the walking HUD).
    hud.driving(39);
    hud.init();
    expectEqual("init clears +0xcc", hud.getDefaultReceiver() == nullptr, true);
    expectEqual("init activates the walking HUD", hud.drivingActive(), false);
}

// CHudManager::update 0x324399's menu rule over the driving IHud (RetailWorldHud::update).
struct Og141bMenu final : RetailWorldHudMenu {
    std::vector<int32_t> depths;
    size_t next = 0;
    bool blocking = false;
    std::vector<std::string> calls;
    int32_t depth() override
    {
        calls.push_back("getDepth");
        return depths.at(std::min(next++, depths.size() - 1));
    }
    bool isCurrentState(const char* name) override
    {
        calls.push_back(std::string("isCurrentState ") + name);
        return blocking;
    }
};

void testOg141bWorldUpdate(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    bool cutscene = false;
    ScriptedPlayer player;
    RecordedControls controls;
    RetailWorldHud world(hud, cutscene, player, controls);
    Og141Input in;
    hud.bindInput(&in);
    // The walking HUD: no menu read (an unbound menu is not reached).
    world.show();
    world.update(33.0);
    world.driving();
    expectThrowNaming("driving update without bindMenu", "CHudManager::update 0x324592", [&] { world.update(33.0); });
    Og141bMenu menu;
    world.bindMenu(&menu);
    const uint32_t shown = hud.drivingFlags();
    // getDepth() == 0: bits 0x1000000 | 0x10 set; a bit 24 change hides and reshows the driving HUD.
    hud.setDrivingFlags(shown & ~0x1000010u);
    menu.depths = {0};
    world.update(33.0);
    expectEqual("depth 0 sets 0x1000010", hud.drivingFlags() & 0x1000010u, 0x1000010u);
    expectEqual("depth 0 reads", menu.calls == std::vector<std::string>{"getDepth"}, true);
    expectEqual("reshow keeps the driving HUD visible", hud.drivingActive() && hud.isVisible(), true);
    // A menu open over a BlockingTutorial keeps them.
    menu.calls.clear();
    menu.depths = {1};
    menu.next = 0;
    menu.blocking = true;
    world.update(33.0);
    expectEqual("BlockingTutorial keeps 0x1000010", hud.drivingFlags() & 0x1000010u, 0x1000010u);
    expectEqual("BlockingTutorial reads",
                menu.calls == std::vector<std::string>{"getDepth", "getDepth", "isCurrentState BlockingTutorial"}, true);
    // Any other menu clears them.
    menu.calls.clear();
    menu.next = 0;
    menu.blocking = false;
    world.update(33.0);
    expectEqual("a menu clears 0x1000010", hud.drivingFlags() & 0x1000010u, 0u);
    // A second getDepth() of 0 (the menu closed between the reads) leaves the flags.
    hud.setDrivingFlags(shown | 0x1000010u);
    menu.calls.clear();
    menu.depths = {1, 0};
    menu.next = 0;
    world.update(33.0);
    expectEqual("a second depth 0 leaves the flags", hud.drivingFlags() & 0x1000010u, 0x1000010u);
    expectEqual("a second depth 0 reads", menu.calls == std::vector<std::string>{"getDepth", "getDepth"}, true);
    // lock / unlock / isLocked forward to RetailHud.
    world.lock();
    expectEqual("RetailWorldHud::lock", hud.isLocked() && world.isLocked(), true);
    world.unlock();
    expectEqual("RetailWorldHud::unlock", hud.isLocked() || world.isLocked(), false);
}

// The production RetailWorldHudInput over the original (Win32-patched) TouchScreenBase, an EventManager and the
// SoundManager.
struct Og141Screen final : TouchScreenBase {
    short getLeftBound() const override { return 0; }
    short getTopBound() const override { return 0; }
    short getRightBound() const override { return 479; }
    short getBottomBound() const override { return 319; }
    long id(long externalId) { return getID(externalId); }
};
struct Og141Media final : RetailMediaBackend {
    void playBig(unsigned, float, bool) override {}
    void setVolumeBig(unsigned, float) override {}
    void stopBig(unsigned) override {}
    void stopAll() override {}
    void setPitch(unsigned, float) override {}
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};
struct Og141Receiver final : RetailEventReceiver {
    std::vector<std::array<int32_t, 3>> raised;
    void onEvent(const RetailEvent& event, RetailEventManager&) override
    {
        const auto& button = static_cast<const RetailVirtualButtonEvent&>(event);
        raised.push_back({event.eventId(), button.action, button.buttonType});
    }
};

void og141ProductionInput()
{
    Og141Screen screen;
    RetailAudio audio(std::vector<std::string>{}, std::make_unique<Og141Media>());
    RetailEventManager events;
    Og141Receiver receiver;
    events.attachNow(RetailControlEventId::virtualButton, &receiver);
    RetailWorldHudInput input(screen, [&]() -> RetailEventManager& { return events; }, audio);
    const std::array<float, 4> region{102.0f, 2.0f, 252.0f, 50.0f}; // Radio +0x6c's touch region
    expectEqual("no touch", input.touchInitiatedIn(region), int32_t(-1));
    const long slot = screen.id(1);
    screen.touchBegan(Point2D<short>(120, 20), slot);
    expectEqual("getTouchIDInitiatedInRegion", input.touchInitiatedIn(region), int32_t(slot));
    expectEqual("getTouchIDInRegion", input.touchIn(region), int32_t(slot));
    expectEqual("getSwipeDirection before a move", input.swipeDirection(slot), 0);
    screen.touchMoved(Point2D<short>(140, 20), slot);
    expectEqual("getSwipeDirection rightward", input.swipeDirection(slot), screen.getSwipeDirection(slot));
    expectEqual("getSwipeDirection is 2", input.swipeDirection(slot), 2);
    input.clearTouchPoint(slot);
    expectEqual("clearTouchPoint", input.touchIn(region), int32_t(-1));
    input.raiseVirtualButton(retailHudButtonReleased, 8);
    expectEqual("EventManager::raise EvVirtualButton", receiver.raised.size() == 1 &&
                                                           receiver.raised[0] == std::array<int32_t, 3>{13, 2, 8},
                true);
    expectEqual("SoundManager +0x38", input.soundFlags(), audio.managerFlags());
    expectEqual("SoundManager +0x34", input.radioStation(), audio.radioStationIndex());
    // OG-141b: TouchScreenBase vt+0x54 getTouchIDList and StringManager::formatAmount 0x34b3c5.
    expectEqual("getTouchIDList empty", input.touchIds().empty(), true);
    const long second = screen.id(2);
    screen.touchBegan(Point2D<short>(30, 30), second);
    expectEqual("getTouchIDList", input.touchIds() == std::vector<int32_t>{int32_t(second)}, true);
    expectThrowNaming("formatAmount without bindStrings", "StringManager::formatAmount 0x34b3c5",
                      [&] { input.formatAmount(1234, false, true); });
    ResourceFileSystem files(std::filesystem::current_path());
    RetailStringManager strings(files); // currentPack -1 (ctor 0x34b745)
    input.bindStrings(&strings);
    expectEqual("formatAmount through the StringManager", input.formatAmount(1234567, false, true),
                retailFormatAmount(-1, 1234567, false, true));
    RetailWorldHudInput unbound(screen, {}, audio);
    expectThrowNaming("an empty EventManager resolver", "EventManager::raise 0x35494d",
                      [&] { unbound.raiseVirtualButton(0, 8); });
}

// OG-374: HitWarning::update (__aeabi_d2iz 0x3284f8), Background::update (0x327510) and Message::update (0x328f48)
// convert through retailD2iz (libgcc __fixdfsi): NaN gives 0 and |v| >= 2^31 saturates by sign. A native x64
// cvttsd2si gives 0x80000000 for every one of these, which the rows below tell apart.
void og374D2iz()
{
    const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
    RetailHudHitWarning warning(116);
    warning.timers = {255, 255, 255, 255};
    warning.update(nan); // amount 0
    expectEqual("HitWarning NaN elapsed", warning.timers[0], 255);
    warning.update(inf); // amount INT32_MAX: 255 - INT32_MAX
    expectEqual("HitWarning +inf elapsed", warning.timers[0], 255 - INT32_MAX);
    warning.timers = {255, 255, 255, 255};
    warning.update(1.0e10); // 1e10 * 0.51 saturates to INT32_MAX
    expectEqual("HitWarning 1e10 elapsed", warning.timers[1], 255 - INT32_MAX);
    warning.timers = {255, 255, 255, 255};
    warning.update(-1.9); // -0.969 truncates to 0
    expectEqual("HitWarning -1.9 elapsed", warning.timers[2], 255);
    RetailHudBackground background(0);
    background.photoTaken = true;
    background.timer = 10;
    background.update(nan); // d2iz(10 + NaN) = 0: not over 250, the photo stays
    expectEqual("Background NaN timer", background.timer, 0);
    expectEqual("Background NaN photo", background.photoTaken, true);
    background.update(inf); // INT32_MAX > 250: both reset
    expectEqual("Background +inf timer", background.timer, 0);
    expectEqual("Background +inf photo", background.photoTaken, false);
    background.photoTaken = true;
    background.timer = 10;
    background.update(-inf); // INT32_MIN: not over 250
    expectEqual("Background -inf timer", background.timer, INT32_MIN);
    expectEqual("Background -inf photo", background.photoTaken, true);
    // Message::update's timed branch (str +0x48 at 0x328f4c, `cmp r0, #0; ble` at 0x328f4e) uses no sprite data.
    RetailSprite noSprite;
    std::vector<RetailHudText> texts;
    RetailHudMessage message(9, 1, 2);
    message.timedDisplay = true;
    message.timer = 10;
    message.update(noSprite, -inf, false, texts); // d2iz(10 + inf) = INT32_MAX: still displayed
    expectEqual("Message -inf elapsed timer", message.timer, INT32_MAX);
    expectEqual("Message -inf elapsed display", message.timedDisplay, true);
    message.timer = 10;
    message.update(noSprite, nan, false, texts); // d2iz(NaN) = 0: <= 0 ends the display
    expectEqual("Message NaN elapsed timer", message.timer, 0);
    expectEqual("Message NaN elapsed display", message.timedDisplay, false);
    expectEqual("Message NaN elapsed animation", message.animationId, 2);
    // CHudManager::update's touch pass: __aeabi_d2iz 0x3244a4 into HudElement::updateBlinkTimer 0x32884d.
    struct NoTouch final : RetailHudTouchScreen {
        int32_t touchInitiatedIn(const std::array<float, 4>&) override { return -1; }
        int32_t touchIn(const std::array<float, 4>&) override { return -1; }
        std::vector<int32_t> touchIds() override { return {}; }
    } noTouch;
    RetailHudElement blinking(0, false);
    blinking.flags = 1u | 0x10u; // visible, blinking
    blinking.blinkTimer = 5;
    retailHudRouteTouches({&blinking}, noTouch, nullptr, nan); // + d2iz(NaN) = 0
    expectEqual("blink NaN elapsed", blinking.blinkTimer, 5);
    blinking.blinkTimer = -5;
    retailHudRouteTouches({&blinking}, noTouch, nullptr, 1.0e10); // + INT32_MAX (saturated)
    expectEqual("blink 1e10 elapsed", blinking.blinkTimer, INT32_MAX - 5);
}

// The sprite-free OG-277 boundaries.
void og277Boundaries()
{
    struct NoWeapon final : RetailWorldHudPlayer {
        std::optional<int32_t> vehicleMetatype() override { return std::nullopt; }
    } player;
    ++checks;
    try {
        player.weaponType();
        throw std::runtime_error("RetailWorldHudPlayer::weaponType default: expected a throw");
    } catch (const std::logic_error& error) {
        if (std::string(error.what()).find("0x323ad4") == std::string::npos)
            throw std::runtime_error(std::string("weaponType default throw: ") + error.what());
    }
    struct NoControls final : RetailWorldHudControls {
        void analogStickMode(int32_t) override {}
        void enableAccelerometer() override {}
        void disableAccelerometer() override {}
    } controls;
    expectEqual("RetailWorldHudControls::controlElement default", controls.controlElement(hudAnalogStick) == nullptr, true);
    og277ModesPure();
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        blockers();
        hit();
        og277Boundaries();
        og141ProductionInput();
        og374D2iz();
        std::cout << "World HUD binding checks passed (" << checks << ").\n";
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (!assets.empty()) {
            const auto sprite = loadSprite(assets);
            for (const auto& [name, test] : std::vector<std::pair<const char*, void (*)(const RetailSprite&)>>{
                     {"animated", animated}, {"retro", retro},
                     {"session", session}, {"unbound", unbound}, {"og277ctor", testOg277Ctor},
                     {"og277session", testOg277Session}, {"og277blink", testOg277Blink}, {"og277modes", testOg277Modes},
                     {"og277photo", testOg277Photo}, {"og141radio", testOg141Radio}, {"og141toggle", testOg141Toggle},
                     {"og141buttons", testOg141Buttons}, {"og141hud", testOg141Hud}, {"og141bCash", testOg141bCash},
                     {"og141bReward", testOg141bReward}, {"og141bAnimated", testOg141bAnimated},
                     {"og141bManager", testOg141bManager}, {"og141bWorldUpdate", testOg141bWorldUpdate}}) {
                try {
                    test(sprite);
                } catch (const std::exception& error) {
                    throw std::runtime_error(std::string(name) + ": " + error.what());
                }
            }
            std::cout << "Original HUD manager K11 checks passed (" << checks << " total).\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
