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
#include "filesystem.h"
#include "IFileStream.h"
#include "retail_player.h"

#include <algorithm>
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
void spliceNative(const RetailHud& hud, const Cmd& c, std::vector<Cmd>& want)
{
    RetailHudDrawList native;
    if (c.component == hudRadioToggle) hud.radioToggle.draw2d(native);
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
            // OG-277: ToggleButton +0x68 and Background +0x74 are ported (spliceNative).
            std::vector<Cmd> want;
            for (const auto& c : step.draws)
                if (c.op == int(RetailHudCommand::Op::external) &&
                    (c.component == hudRadioToggle || c.component == hudBackground))
                    spliceNative(hud, c, want);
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
        RetailPlayerVehicleFields vehicleFields(const std::string&) override { throw std::logic_error("unused"); }
        bool isInCinematic() override { throw std::logic_error("unused"); }
        bool areBlockingCommandsSkipped() override { throw std::logic_error("unused"); }
        void playerDrives(const std::optional<std::string>&) override { throw std::logic_error("unused"); }
        void lockControls() override { throw std::logic_error("unused"); }
        void unlockControls() override { throw std::logic_error("unused"); }
        void enterCar(bool) override { throw std::logic_error("unused"); }
        void exitCar(bool) override { throw std::logic_error("unused"); }
        void switchHudWeapon() override { throw std::logic_error("unused"); }
        void cameraFollowPlayer() override { throw std::logic_error("unused"); }
        void cameraGoBehind(const std::optional<std::string>&) override { throw std::logic_error("unused"); }
        void cameraGoToSide(bool) override { throw std::logic_error("unused"); }
        void setTouchScreenInputs(bool) override { throw std::logic_error("unused"); }
        void raisePlayerEvent(int32_t) override { throw std::logic_error("unused"); }
        void playSound(int32_t, bool) override { throw std::logic_error("unused"); }
        void stopSound(int32_t) override { throw std::logic_error("unused"); }
        void setDoorVehicle(const std::string&) override { throw std::logic_error("unused"); }
        bool switchCombatAnimation() override { throw std::logic_error("unused"); }
        bool isCurrentAnimation(int32_t) override { throw std::logic_error("unused"); }
        int32_t specificAnimation(int32_t) override { throw std::logic_error("unused"); }
        void setAnimation(const std::optional<std::string>&, int32_t, float, bool, bool, bool) override
        {
            throw std::logic_error("unused");
        }
        void setAnim(int32_t, bool, bool, bool, float) override { throw std::logic_error("unused"); }
        void removeCollisions() override { throw std::logic_error("unused"); }
        void resetCollisions() override { throw std::logic_error("unused"); }
        void positionInVehicle(bool) override { throw std::logic_error("unused"); }
        void moveToDoor(const std::string&, RetailPlayerDoor) override { throw std::logic_error("unused"); }
        void syncBodyToPosition() override { throw std::logic_error("unused"); }
        void faceAwayFromVehicleRight(const std::string&) override { throw std::logic_error("unused"); }
        void alignRotationToSceneUp() override { throw std::logic_error("unused"); }
        void rotateSceneToVehicle(const std::string&) override { throw std::logic_error("unused"); }
        void copyVehiclePhysicInfo(const std::string&) override { throw std::logic_error("unused"); }
        void setTarget(bool) override { throw std::logic_error("unused"); }
        int32_t ambientSound() override { throw std::logic_error("unused"); }
        void showWeapon(bool) override { throw std::logic_error("unused"); }
        bool weaponUsableFromVehicle() override { throw std::logic_error("unused"); }
        void hideMesh() override { throw std::logic_error("unused"); }
        void showMesh() override { throw std::logic_error("unused"); }
        void justStoleCar(const std::optional<std::string>&) override { throw std::logic_error("unused"); }
        void setVehicle(const std::optional<std::string>&) override { throw std::logic_error("unused"); }
        uint32_t lrand48() override { throw std::logic_error("unused"); }
        int32_t metatype(const std::string&) override { return 39; }
        void immobilize(const std::string&) override { throw std::logic_error("unused"); }
        void mobilize(const std::string&) override { throw std::logic_error("unused"); }
        void openDoor(const std::string&, bool) override { throw std::logic_error("unused"); }
        void openDoorFromInside(const std::string&, bool) override { throw std::logic_error("unused"); }
        void closeDoor(const std::string&, bool) override { throw std::logic_error("unused"); }
        RetailPlayerDoor nearestDoor(const std::string&) override { throw std::logic_error("unused"); }
        void setDriverToPlayer(const std::string&) override { throw std::logic_error("unused"); }
        void vehicleStartDriving(const std::string&) override { throw std::logic_error("unused"); }
        void vehicleStopDriving(const std::string&) override { throw std::logic_error("unused"); }
        float vehicleSpeed(const std::string&) override { throw std::logic_error("unused"); }
        void vehicleStop(const std::string&) override { throw std::logic_error("unused"); }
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
                     {"og277photo", testOg277Photo}}) {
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
