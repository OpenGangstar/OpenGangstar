// OG-189 (cluster K11) tests: the HUD manager callees of the world hosts. Every expectation in
// world_host_hud_original.inc is a trace of the original libsanangeles.so code executed under unicorn
// (port/build/reviews/OG-189/og189_oracle.py, HUD.md "OG-189"):
//   animated  AnimatedButton ctor / setWeaponAnim / setAnim / grayOut / draw2d
//   hit       HitWarning ctor / update / draw2d
//   retro     RetroEffect ctor (its HudElement part)
//   session   the real CHudManager driven through the K11 entry points, with per-frame draws
// The sprite-free checks (bindings, the unbound blockers) always run; the traces need --assets.
#include "world_host_hud.h"
#include "filesystem.h"
#include "IFileStream.h"
#include "retail_player.h"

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
    std::optional<int32_t> vehicleMetatype() override
    {
        ++reads;
        return metatype;
    }
};

struct RecordedControls final : RetailWorldHudControls {
    std::vector<int32_t> calls;
    void analogStickMode(int32_t mode) override { calls.push_back(mode); }
    void enableAccelerometer() override { calls.push_back(-2); }
    void disableAccelerometer() override { calls.push_back(-1); }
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
            std::vector<Cmd> want;
            for (const auto& c : step.draws)
                if (!(c.op == int(RetailHudCommand::Op::external) && (c.component == hudMinimap || c.component == hudWanted ||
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
}

int wmain(int argc, wchar_t** argv)
{
    try {
        blockers();
        hit();
        std::cout << "World HUD binding checks passed (" << checks << ").\n";
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (!assets.empty()) {
            const auto sprite = loadSprite(assets);
            for (const auto& [name, test] : std::vector<std::pair<const char*, void (*)(const RetailSprite&)>>{
                     {"animated", animated}, {"retro", retro},
                     {"session", session}, {"unbound", unbound}}) {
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
