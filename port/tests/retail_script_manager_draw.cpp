// OG-354: ScriptManager::draw 0x33fe71 and ScriptManager::getAvailableMissionScripts 0x33fc01 against the original
// bodies executed under Unicorn (retail_script_manager_draw_original.inc, port/build/reviews/OG-354/og354_oracle.py),
// plus the paint rasteriser's refusals.
//
// OG-365: with `--assets <dir>`, the production RetailWorldScriptManagerDraw (vulkan.cpp ApplicationWorld::
// drawOverlays) over a RetailWorldSession (the rig of tests/world_session.cpp: GSLoading until GS3DStuff), each
// expectation taken from the original (llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so):
//   * ScriptManager::draw 0x33fe71: ldrb +0x4c != 0 returns before any read (0x33fe82); s_fadeIntensity != -999
//     (literal 0x33ffbc = 0xfffffc19) clamps > 0xff to 0xff (0x33ff96) and < 0 to 0 (0x33ffa6) in the static, then
//     drawFade 0x33d2f5; the fade precedes +0x34 / Mission::draw (+0x3c) / the skip button / Revive (+0x40).
//   * s_fadeIntensity 0x4b5978 is .data 0xfffffc19 (-999): before loadScript builds the Script VM draw skips the fade.
//   * drawFade 0x33d2f5: ldrb s_fadeIntensity (its low byte) as the SColor alpha (strb [sp+0x17]).
//   * isInCinematic 0x33d04d: +0x10 in {1, 2, 3, 4, 5, 6}.
//   * SetAnim(int, int) 0x349401: SetAnim(int) then +0x18 = the second argument (0x34940e); draw's is (3, 1).
//   * Revive::draw2d 0x338b8d: state (+0) == 3 only (cmp r3, #3; bne return); then +4 / +8 Draw and the +0x18 Cash
//     vt+0x3c (Cash::draw2d 0x327be9: GetPlayer() != NULL and +0xc & 1, else return).
//   * ASprite::ASprite 0x349ac1: the clip words +0x24 / +0x28 = 0, +0x2c / +0x30 = -1 (0x349b0a..0x349b10).
#include "retail_script_manager_draw.h"
#include "retail_script_vm.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "retail_gs3d_orientation.h"
#include "retail_gs_failure.h"
#include "retail_hud.h"
#include "retail_loading_screen.h"
#include "retail_mission_lifecycle.h"
#include "retail_save.h"
#include "retail_sprite.h"
#include "retail_sprite_globals.h"
#include "retail_text.h"
#include "retail_video_rect.h"
#include "win32_touch.h"
#include "world_host_ai.h"
#include "world_host_mission.h"
#include "world_host_mission_flow.h"
#include "world_host_player_parts.h"
#include "world_host_script_manager.h"
#include "world_host_wanted.h"
#include "world_session.h"
#include "world_session_strict_hosts.h"
#include "session_test_support.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct Row {
    const char *section;
    const char *line;
};
const Row original[] = {
#include "retail_script_manager_draw_original.inc"
};

void require(bool condition, const std::string &message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::vector<std::string> expected(const std::string &section)
{
    std::vector<std::string> rows;
    for (const auto &row : original)
        if (section == row.section)
            rows.emplace_back(row.line);
    require(!rows.empty(), "no original rows for " + section);
    return rows;
}

void compare(const std::string &section, const std::vector<std::string> &actual)
{
    const auto want = expected(section);
    if (want == actual)
        return;
    std::string message = section + ": native trace differs from the original\n";
    for (std::size_t i = 0; i < std::max(want.size(), actual.size()); ++i)
        message += "  original: " + (i < want.size() ? want[i] : std::string("-")) +
                   "\n  native:   " + (i < actual.size() ? actual[i] : std::string("-")) + "\n";
    throw std::runtime_error(message);
}

struct DrawCase {
    const char *section;
    bool paused = false, cinematic = false;
    std::int32_t intro = -1, character = -1, fade = -999, name = -1;
    bool mission = false, skip = false, revive = false;
};

class RecordingHost final : public RetailScriptManagerDrawHost {
  public:
    explicit RecordingHost(const DrawCase &c) : c(c), fade(c.fade) {}
    std::vector<std::string> log;
    std::int32_t fade;

    bool paused() override { return c.paused; }
    std::array<std::int32_t, 2> screenDimensions() override {
        log.emplace_back("Application::GetScreenDimensions");
        return {1024, 768};
    }
    bool inCinematic() override {
        log.emplace_back("ScriptManager::isInCinematic");
        return c.cinematic;
    }
    void drawCinematicBars() override { log.emplace_back("AnimObject::Draw bars"); }
    std::int32_t introAnimation() override { return c.intro; }
    void drawIntroAnimation() override { log.emplace_back("AnimObject::Draw intro"); }
    std::int32_t characterAnimation() override { return c.character; }
    void setUnknown48Animation(std::int32_t id, std::int32_t flags) override {
        log.emplace_back("AnimObject::SetAnim unknown48 " + std::to_string(id) + " " + std::to_string(flags));
    }
    void drawUnknown48Animation() override { log.emplace_back("AnimObject::Draw unknown48"); }
    void drawCharacterAnimation() override { log.emplace_back("AnimObject::Draw character"); }
    std::int32_t fadeIntensity() override { return fade; }
    void setFadeIntensity(std::int32_t value) override { fade = value; }
    void drawFade() override { log.emplace_back("ScriptManager::drawFade " + std::to_string(fade)); }
    std::int32_t vehicleNameAnimation() override { return c.name; }
    void drawVehicleNameAnimation() override { log.emplace_back("AnimObject::Draw vehicleName"); }
    bool hasMission() override { return c.mission; }
    void drawMission() override { log.emplace_back("Mission::draw"); }
    bool skipButtonVisible() override {
        log.emplace_back("skipButton vt+0x14 isVisible");
        return c.skip;
    }
    void drawSkipButton() override { log.emplace_back("skipButton vt+0x3c draw2d"); }
    bool hasRevive() override { return c.revive; }
    void drawRevive() override { log.emplace_back("Revive::draw2d"); }

  private:
    const DrawCase &c;
};

void testDraw()
{
    std::vector<DrawCase> cases;
    auto add = [&](const char *section) -> DrawCase & {
        cases.push_back({});
        cases.back().section = section;
        return cases.back();
    };
    {
        auto &c = add("draw paused");
        c.paused = c.cinematic = c.mission = c.skip = c.revive = true;
        c.intro = 2, c.character = 1, c.fade = 300, c.name = 4;
    }
    add("draw idle");
    add("draw cinematic").cinematic = true;
    {
        auto &c = add("draw all");
        c.cinematic = c.mission = c.skip = c.revive = true;
        c.intro = 2, c.character = 1, c.fade = 128, c.name = 4;
    }
    add("draw fade high").fade = 300;
    add("draw fade low").fade = -5;
    add("draw fade 255").fade = 255;
    add("draw fade 0").fade = 0;
    add("draw fade -1000").fade = -1000;
    add("draw intro only").intro = 0;
    add("draw character only").character = 0;
    add("draw name only").name = 0;
    {
        auto &c = add("draw mission skip");
        c.mission = c.skip = true;
    }
    add("draw revive").revive = true;
    {
        auto &c = add("draw anim -2");
        c.intro = c.character = c.name = -2;
    }
    for (const auto &c : cases) {
        RecordingHost host(c);
        retailScriptManagerDraw(host);
        host.log.push_back("= s_fadeIntensity " + std::to_string(host.fade));
        compare(c.section, host.log);
    }
}

struct FakeScript {
    std::int32_t state, mission;
    std::optional<std::int32_t> opcode;
};

class FakeScripts {
  public:
    FakeScripts(std::vector<FakeScript> scripts, std::int32_t current) : scripts(std::move(scripts)), current(current) {
        for (const auto &s : this->scripts) {
            commands.emplace_back();
            if (s.opcode)
                commands.back().opcode = *s.opcode;
        }
    }
    std::vector<std::string> log;
    std::int32_t count() const { return static_cast<std::int32_t>(scripts.size()); }
    bool running(std::int32_t i) {
        log.push_back("Script::getState " + std::to_string(i));
        return scripts[std::size_t(i)].state == 2;
    }
    const RetailScriptCommand *peekCommand(std::int32_t i) {
        log.push_back("Script::peekCommand " + std::to_string(i) + " 0");
        return scripts[std::size_t(i)].opcode ? &commands[std::size_t(i)] : nullptr;
    }
    std::int32_t missionId(std::int32_t i) {
        log.push_back("Script::getMissionId " + std::to_string(i));
        return scripts[std::size_t(i)].mission;
    }
    std::int32_t currentMissionId() const { return current; }

  private:
    std::vector<FakeScript> scripts;
    std::vector<RetailScriptCommand> commands;
    std::int32_t current;
};

void runAvailable(const char *section, std::vector<FakeScript> table, std::int32_t current, std::size_t preset)
{
    FakeScripts scripts(std::move(table), current);
    std::vector<std::uint32_t> output(preset, 0xdead0000u);
    const auto result = retailAvailableMissionScriptLoop(scripts, output);
    std::string vector;
    for (const auto v : output)
        vector += (vector.empty() ? "" : " ") + (v >= 0xdead0000u ? std::string("pre") : std::to_string(v));
    scripts.log.push_back("= result " + std::to_string(result) + " vector " + (vector.empty() ? "-" : vector));
    compare(section, scripts.log);
}

void testAvailable()
{
    runAvailable("available empty", {}, 3, 0);
    runAvailable("available mixed",
                 {{2, 5, 64}, {2, 3, 64}, {0, 7, 64}, {2, -1, 64}, {2, 8, 4}, {2, 9, std::nullopt}, {3, 6, 64},
                  {2, 10, 64}},
                 3, 0);
    runAvailable("available preset", {{2, 5, 64}, {2, 6, 64}}, -1, 2);

    // The Script VM overload: no running script never reaches the Mission; a NULL Mission on the read path throws.
    std::vector<std::vector<RetailScriptCommand>> program(1);
    RetailScriptCommand start;
    start.opcode = 65;
    start.integers[1] = 4;
    program[0].push_back(start);
    RetailScriptVm vm(std::move(program));
    std::vector<std::uint32_t> out;
    require(retailGetAvailableMissionScripts(vm, nullptr, out) == 0 && out.empty(),
            "a locked script is not available");
}

void testPaintRefusals()
{
    // OG-361: every HUD / ScriptManager command goes through RetailVideoDriver2D::execute (retail_video_rect.h);
    // tinted paints (s_global_color), setTransform(ETS_WORLD, identity) and draw2DRectangle are drawn there
    // (tests/retail_video_rect.cpp). Its remaining refusals name the caller.
    RetailSprite sprite;
    Image atlas, frame;
    frame.width = 4;
    frame.height = 4;
    frame.bgra.assign(16, 0u);
    const std::int32_t ortho = 0;
    RetailVideoDriver2D driver(ortho);
    RetailHudCommand command;
    const auto refusal = [&](const RetailHudCommand &c) {
        try {
            driver.execute(sprite, atlas, c, "test caller");
        } catch (const std::logic_error &e) {
            return std::string(e.what());
        }
        return std::string();
    };
    // Outside Application::_Draw's beginScene2D / endScene2D every draw refuses, naming the caller.
    command.op = RetailHudCommand::Op::resetWorldTransform;
    require(refusal(command).find("test caller") != std::string::npos &&
                refusal(command).find("beginScene2D") != std::string::npos,
            "a draw outside beginScene2D is refused naming the caller");
    driver.beginScene2D(frame);
    require(refusal(command).empty(), "setTransform(ETS_WORLD, identity) is executed inside beginScene2D");
    // External drawables are not rasterised; OG-407: Map::draw 0x328c49's image without its texture (Map +0) is
    // refused, and its setTransform(ETS_TEXTURE_0) is executed.
    for (const auto op : {RetailHudCommand::Op::external, RetailHudCommand::Op::drawMapImage}) {
        command.op = op;
        require(refusal(command).find("test caller") != std::string::npos,
                "an external op / a Map::draw image without its texture is refused");
    }
    command.op = RetailHudCommand::Op::setTextureTransform;
    require(refusal(command).empty(), "setTransform(ETS_TEXTURE_0, identity) is executed inside beginScene2D");
    // OG-365: ASprite::ASprite 0x349ac1 stores the clip words +0x24 / +0x28 = 0 and +0x2c / +0x30 = -1. OG-666: a paint
    // under any other clip is drawn (tests/retail_video_rect.cpp), so with a sprite without frames each reaches
    // PaintFrame 0x34a0f1's own refusal, tinted or not.
    command.op = RetailHudCommand::Op::paintFrame;
    for (const bool tinted : {false, true}) {
        command.tinted = tinted;
        for (std::size_t word = 0; word < 4; ++word) {
            command.clip = {0, 0, -1, -1};
            command.clip[word] = word < 2 ? 1 : 0;
            const auto what = refusal(command);
            require(what.find("0x34a0f1") != std::string::npos && what.find("clip rectangle") == std::string::npos,
                    "a paint under a clip other than ASprite::ASprite's {0, 0, -1, -1} is not refused for its clip (word " +
                        std::to_string(word) + (tinted ? ", tinted)" : ")"));
        }
    }
    driver.endScene2D();
    require(frame.bgra == std::vector<std::uint32_t>(16, 0u), "the refused commands drew nothing");
}

// ------------------------------------------------------------------ OG-365: the production draw (--assets)
// The session rig of tests/world_session.cpp (other-cluster methods answered as that rig answers them; nothing
// here is production code).
#define RIG(cluster, name) retailWorldSessionRigAnswer(cluster, name)

struct RigMedia final : StrictMediaBackend {
    bool mediaPlaying(int) const override {
        RIG("native", "RetailMediaBackend::mediaPlaying");
        return false;
    }
    bool playing(unsigned) const override {
        RIG("native", "RetailMediaBackend::playing");
        return false;
    }
    float volume(unsigned) const override {
        RIG("native", "RetailMediaBackend::volume");
        return 0;
    }
    void pump() override { RIG("native", "RetailMediaBackend::pump"); }
    void stopAll() override { RIG("native", "RetailMediaBackend::stopAll"); }
    void playBig(unsigned, float, bool) override { RIG("native", "RetailMediaBackend::playBig"); }
};
struct RigMenuHost final : StrictMenuHost {
    RetailFxRef findText(const char *) override {
        RIG("K42", "RetailMenuHost::findText");
        return nullptr;
    }
    const char *string(std::int32_t) override {
        RIG("K42", "RetailMenuHost::string");
        return "";
    }
    std::int32_t depth() override {
        RIG("K42", "RetailMenuHost::depth");
        return 0;
    }
    void playSound(std::int32_t) override { RIG("K42", "RetailMenuHost::playSound"); }
};
RetailWorldSession &bound(RetailWorldSession *session, const char *facade) {
    if (!session)
        throw std::logic_error(std::string(facade) + " used before the session is bound");
    return *session;
}
struct SessionVehicleSceneFiltering final : RetailVehicleSceneTextureFiltering {
    RetailWorldSession *session = nullptr;
    void setMaterialFiltering(RetailActorSceneNode &node, bool bilinear, bool trilinear) override {
        auto *k04 = session ? session->playerContextHost() : nullptr;
        if (!k04)
            retailWorldSessionReach("K04", "GS3DStuff::SetMaterialFiltering texture filters (K08)");
        k04->setMaterialFiltering(node, bilinear, trilinear);
    }
};
struct RigExplosionHost final : RetailExplosionHost {
    RetailWorldSession *session = nullptr;
    RetailWorldExplosion &k15() { return bound(session, "RetailExplosionHost").explosionHost(); }
    std::vector<RetailEffectObject> queryOwners(float lx, float ly, float ux, float uy) override { return k15().queryOwners(lx, ly, ux, uy); }
    RetailEffectPoint objectPosition(RetailEffectObject o) override { return k15().objectPosition(o); }
    void objectApplyDamage(RetailEffectObject o, std::int32_t a, RetailEffectObject s, bool f) override { k15().objectApplyDamage(o, a, s, f); }
    std::int32_t objectCategory(RetailEffectObject o) override { return k15().objectCategory(o); }
    std::uint32_t objectFlags240(RetailEffectObject o) override { return k15().objectFlags240(o); }
    std::int32_t objectHealth(RetailEffectObject o) override { return k15().objectHealth(o); }
    std::uint32_t objectFlags4(RetailEffectObject o) override { return k15().objectFlags4(o); }
    void storeObjectFlags4(RetailEffectObject o, std::uint32_t v) override { k15().storeObjectFlags4(o, v); }
    void *objectSceneNode(RetailEffectObject o) override { return k15().objectSceneNode(o); }
    void *objectShadowNode(RetailEffectObject o) override { return k15().objectShadowNode(o); }
    bool objectIsPlayer(RetailEffectObject o) override { return k15().objectIsPlayer(o); }
    RetailEffectObject lockTarget() override { return k15().lockTarget(); }
    void lockClearTarget() override { k15().lockClearTarget(); }
    void setNodeVisible(void *n, bool v) override { k15().setNodeVisible(n, v); }
    void loadExplosion(RetailExplosionGlobals &g) override { k15().loadExplosion(g); }
    void setNodePosition(void *n, const RetailEffectPoint &p) override { k15().setNodePosition(n, p); }
    void updateNodeAbsolutePosition(void *n, bool r) override { k15().updateNodeAbsolutePosition(n, r); }
    void setMaterialFlag(void *n, std::uint32_t f, bool v) override { k15().setMaterialFlag(n, f, v); }
    bool restartExplosionTimeline(void *n) override { return k15().restartExplosionTimeline(n); }
};
struct StrictPlayerRespawn final : RetailPlayerRespawn {
    void respawn() override { retailWorldSessionReach("K04", "PlayerTest::Respawn 0x3049e5 (K28 LoadAndApply)"); }
};
struct StrictHudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { retailWorldSessionReach("K25", "AnalogStick::switchMode 0x326341 (K11)"); }
    void enableAccelerometer() override { retailWorldSessionReach("K25", "CDrivingHud::show drivingHandler +16 (K11)"); }
    void disableAccelerometer() override {
        retailWorldSessionReach("K25", "CDrivingControlHandler::disableAccelerometer 0x32d945 (K11)");
    }
};
struct Hosts {
    StrictWeaponReloadSound reloadSound;
    RigExplosionHost explosion;
    SessionVehicleSceneFiltering vehicleSceneFiltering;
    StrictHudControls hudControls;
    StrictPlayerCombatSource combat;
    StrictPlayerRespawn respawn;
    RigMenuHost menuHost;
    void bind(RetailWorldSession &session) {
        explosion.session = &session;
        vehicleSceneFiltering.session = &session;
    }
};
RetailSprite hudSprite(ResourceFileSystem &files) {
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    require(file != nullptr, "huds.bsprite");
    return readRetailSprite(*file);
}
// A fresh %TEMP% save directory, removed on every exit path (tests/session_test_support.h).
std::filesystem::path freshSaves() { return session_test::freshTestDirectory("og365_retail_script_manager_draw"); }

struct Application {
    session_test::SteppedClock clock;
    // OG-367: the device's irr::os::Timer virtual timer (CIrrDeviceStub's initTimer 0x1e095c) over the device clock,
    // borrowed by the session (RetailWorldSessionOwners::virtualTimer) for Application::_Draw's scene update.
    RetailVirtualTimer virtualTimer{clock};
    ResourceFileSystem files;
    Hosts hosts;
    StateMachine stateMachine;
    RetailSpriteGlobals spriteGlobals;
    RetailApplicationLoadingScreen loadingScreen{files, spriteGlobals};
    RetailAudio audio;
    RetailCameraManager camera;
    RetailMainMenuState mainMenu;
    RetailMaterialRendererRegistry materialRenderers;
    std::shared_ptr<RetailMaterialRenderer> gameSwfRenderer;
    std::shared_ptr<RetailMaterialRenderer> applicationMaterialRenderer = retailCreateApplicationMaterialRenderer();
    RetailMenuManager menu{hosts.menuHost};
    Win32TouchInput touch{480, 320};
    RetailSprite hudSprites = hudSprite(files);
    RetailHud hud{hudSprites};
    bool inCutscene = false;
    RetailIrrlichtRandomizer randomizer;
    RetailRandom48 random;
    RetailFailureCutsceneStatics failure;
    RetailWorldSession *session = nullptr;
    RetailWorldSession &requireSession() {
        if (!session)
            throw std::logic_error("RetailWorldAi reached before the session exists");
        return *session;
    }
    RetailWorldSessionAiParts aiParts{[this]() { return session; }};
    RetailWorldAi ai{RetailWorldAiOwners{
        [this]() -> RetailEventManager & { return requireSession().host().events(); },
        [this]() { return requireSession().player().get(); },
        [this]() -> RetailWantedLevelManager & { return requireSession().host().wantedInstance(); },
        [this]() { requireSession().host().processWantedLevel(); },
        [this]() { return requireSession().host().inCinematic(); },
        [this]() { return requireSession().loader().manager(); },
        [this]() -> RetailLevelObjectTables & { return requireSession().tables(); },
        [this]() { return requireSession().terrain(); },
        [this]() -> RetailScenePoolTimer & { return requireSession().timer(); }, random,
        aiParts.dependencies()}};
    RetailVideoDriverOptions driverOptions;
    RetailVideoDriverState driver{files};
    RetailGS3DOrientation orientation{driver.orientation};
    std::int32_t targetFrameRate = -1;
    bool drawAll = false; // Application +0x68 (OG-358: the session host's SetDrawAll target)
    explicit Application(const std::filesystem::path &directory)
        : files(directory, freshSaves()), audio(readRetailSoundIndex(files), std::make_unique<RigMedia>()) {
        retailCreateMaterialRenderers(materialRenderers);
        require(retailRenderHandlerMaterialRenderer(materialRenderers, gameSwfRenderer) == 27,
                "The GameSWF renderer is not id 27");
    }
    RetailWorldSessionOwners owners() {
        return RetailWorldSessionOwners{files,
                                        480,
                                        driverOptions,
                                        targetFrameRate,
                                        audio,
                                        camera,
                                        mainMenu,
                                        materialRenderers,
                                        applicationMaterialRenderer,
                                        menu,
                                        touch,
                                        hud,
                                        inCutscene,
                                        hosts.hudControls,
                                        randomizer,
                                        random,
                                        failure,
                                        hosts.reloadSound,
                                        hosts.explosion,
                                        ai,
                                        hosts.vehicleSceneFiltering,
                                        hosts.combat,
                                        hosts.respawn,
                                        driver,
                                        orientation,
                                        RetailWorldSessionMissionOwners{hudSprites,
                                                                       [] { return std::array<std::int32_t, 2>{480, 320}; },
                                                                       [](bool) { retailWorldSessionReach("K42", "MenuRuntime::setDialogArrow"); }},
                                        stateMachine,
                                        loadingScreen,
                                        &clock,
                                        &drawAll,
                                        &virtualTimer};
    }
};

// One ScriptManager::draw into a cleared 480x320 frame: the exception text ("" when none) and the frame.
struct DrawResult {
    std::string thrown;
    Image frame;
    bool painted(std::uint32_t fill = 0u) const {
        return std::any_of(frame.bgra.begin(), frame.bgra.end(), [fill](std::uint32_t p) { return p != fill; });
    }
    bool uniform(std::uint32_t pixel) const {
        return std::all_of(frame.bgra.begin(), frame.bgra.end(), [pixel](std::uint32_t p) { return p == pixel; });
    }
};
DrawResult drawOnce(RetailWorldScriptManagerDraw &draw, RetailVideoDriver2D &driver2D, std::uint32_t fill = 0u) {
    DrawResult r;
    r.frame.width = 480;
    r.frame.height = 320;
    r.frame.bgra.assign(480u * 320u, fill);
    // OG-361: ScriptManager::draw runs inside Application::_Draw's beginScene2D (vt+0x28) / endScene2D (vt+0x2c).
    driver2D.beginScene2D(r.frame);
    try {
        draw.draw();
    } catch (const std::exception &e) {
        r.thrown = e.what();
        if (r.thrown.empty())
            r.thrown = "(empty exception text)";
    }
    driver2D.endScene2D();
    return r;
}
// The pixel CCommonGLDriver::draw2DRectangle 0x2c47c9 leaves for SColor(alpha, 0, 0, 0) over `pixel`: material 0x1a
// (SRC_ALPHA / ONE_MINUS_SRC_ALPHA on all four channels) unless alpha is 0xff (SOLID: the black replaces the pixel).
std::uint32_t blackOver(std::uint32_t pixel, std::uint32_t alpha) {
    if (alpha == 0xffu)
        return 0xff000000u;
    const double a = double(alpha) / 255.0;
    std::uint32_t out = 0;
    for (unsigned channel = 0; channel < 4; ++channel) {
        const double destination = double((pixel >> (8 * channel)) & 255u) / 255.0;
        const double fragment = channel == 3 ? a : 0.0;
        const auto byte = static_cast<std::uint32_t>(
            std::clamp(std::lround((fragment * a + destination * (1.0 - a)) * 255.0), 0L, 255L));
        out |= byte << (8 * channel);
    }
    return out;
}
bool mentions(const std::string &text, const std::string &needle) { return text.find(needle) != std::string::npos; }

// The ScriptManager state every case starts from: not paused, +0x10 = 0 (not cinematic), every K29 AnimObject at
// animation -1, the skip button hidden, s_fadeIntensity -999 (when the Script VM exists), Mission state 0 (when it
// exists) and no Revive.
struct Baseline {
    RetailWorldSession &session;
    void apply() {
        auto &host = session.host();
        auto &manager = host.scriptManagerInstance();
        if (manager.isPaused())
            manager.resume();
        host.setCinematicState(0);
        auto &k29 = session.scriptManagerHost();
        for (auto *anim : {&k29.introAnimationObject(), &k29.cinematicBars(), &k29.unknown48Animation(),
                           &k29.vehicleNameAnimationObject(), &k29.characterAnimation()})
            anim->animation = -1;
        if (k29.skipButton().isVisible())
            k29.skipButton().hide();
        if (auto *scripts = host.scripts())
            scripts->vm().setFadeIntensity(-999);
        if (auto *mission = host.mission()) {
            auto fields = mission->fields();
            fields.state = 0;
            mission->setFields(fields);
        }
        require(session.missionManagerHost().revive() == nullptr, "the baseline has no ScriptManager +0x40 Revive");
    }
};

std::int32_t vmFade(RetailWorldSession &session) { return session.host().scripts()->vm().manager().fadeIntensity; }

void retail(const std::filesystem::path &directory) {
    auto &log = RetailWorldSessionReachLog::get();
    log.entries.clear();
    // OG-380: destroyed at the end (the session, then the application).
    auto *app = new Application(directory);
    auto *session = new RetailWorldSession(app->owners());
    app->hosts.bind(*session);
    app->session = session;
    const Image hudAtlas = loadRetailSpriteAtlas(app->files, "./huds.bsprite", app->hudSprites, true);
    // OG-361: the IVideoDriver 2D state of Application::_Draw's overlays (vulkan.cpp ApplicationWorld's) over the
    // driver's +0x4bc, and CHudManager (Cash::draw2d's bound RetailHudInput).
    RetailVideoDriver2D driver2D{app->driver.orientation.ortho};
    RetailWorldScriptManagerDraw draw(RetailWorldScriptManagerDraw::Owners{
        *session, app->files, 480, app->hudSprites, hudAtlas, [] { return std::array<std::int32_t, 2>{480, 320}; },
        driver2D, app->hud});
    Baseline baseline{*session};
    // The driver's +0x4bc ortho orientation: Application::InitWin32 0x2d588c / 0x2d5890 SetOrientation(GetOrientation())
    // (SetCurrentOrientation(0): setOrthoOrientation 0x2c460d stores 0), which the application runs at start-up and
    // this fixture runs through the same owner; GS3DStuff::load step 12 stores 0 again.
    app->orientation.initWin32();
    require(app->driver.orientation.ortho == 0, "Application::InitWin32 leaves the driver's ortho orientation 0");

    // ---- before GS3DStuff::load step 11: no Script VM (s_fadeIntensity is its .data -999), no Mission, no Revive
    require(!session->host().scripts() && !session->host().mission(), "a fresh session has no Script VM / Mission");
    baseline.apply();
    {
        const auto r = drawOnce(draw, driver2D);
        require(r.thrown.empty() && !r.painted(),
                "ScriptManager::draw before loadScript: s_fadeIntensity is the .data -999 (0x4b5978), so no fade "
                "(no drawFade refusal), no Mission, no Revive; nothing drawn: " + r.thrown);
    }
    // isInCinematic 0x33d04d: +0x10 in {1..6} runs drawCinematicBars (+0x2c AnimObject::Draw); +0x2c's animation is
    // set so the bars paint.
    {
        auto &bars = session->scriptManagerHost().cinematicBars();
        for (std::int32_t state = -1; state <= 8; ++state) {
            baseline.apply();
            bars.setAnim(0);
            session->host().setCinematicState(state);
            const auto r = drawOnce(draw, driver2D);
            const bool cinematic = state >= 1 && state <= 6;
            require(r.thrown.empty() && r.painted() == cinematic,
                    "ScriptManager::draw: +0x10 = " + std::to_string(state) +
                        (cinematic ? " is cinematic (drawCinematicBars paints)" : " is not cinematic (no bars)") +
                        (r.thrown.empty() ? std::string() : ": " + r.thrown));
        }
    }

    // ---- the world load: GSLoading until GS3DStuff (tests/world_session.cpp), one GS3DStuff::update after the switch
    std::int32_t updates = 0, switchedAt = -1;
    std::string stop;
    try {
        session->enterLoading();
        while (updates < 40 && !(switchedAt >= 0 && updates > switchedAt)) {
            log.step = session->loading().step();
            session->virtualTimer().tick(); // appRun's os::Timer::tick before Application::Update (OG-358)
            const bool now = session->update(33.0);
            // Application::_Draw after the update (tests/world_session.cpp): CCustomSceneManager::update's root walk
            // (the camera's +0x24), then with +0x68 set (load step 13) drawAll 0x2d87a9, whose active camera stores
            // the ViewArea GS3DStuff::updateVisibility reads (OG-369 / OG-377). The drawAll registers the batch grid
            // (OG-381); OG-387: load step 4 emptied +0x3ac and no updateVisibility has run, so it completes.
            if (!now) {
                session->boundary().updateScene(-123456.0f, false, session->virtualTimer());
                if (app->drawAll) {
                    std::string drawStop;
                    try {
                        session->boundary().sceneManager().drawAll(session->boundary().sceneDrawAllHost());
                    } catch (const std::logic_error &e) {
                        drawStop = e.what();
                    }
                    // After the switch, the first GS3DStuff::update's updateVisibility filled +0x3ac: OG-390: the
                    // walk registers its actor entries, OG-391: and the visible sun glow; OG-402: renderable entry 5
                    // of 18, the player's pthug skin node, which this rig's camera (+0x24 at (0, 450, 150)) does not
                    // cull, registers through its scene's DefaultFactory RetailActorDeformationPipeline and renders
                    // one actor skin draw (CSkinnedMeshSceneNode::render 0x2b26c9): the drawAll completes.
                    std::size_t glowRegistrations = 0;
                    for (const auto &r : session->boundary().registrations())
                        glowRegistrations += r.node == RetailWorldSessionBoundary::RenderNode::sunGlow && r.pass == 3 &&
                                             r.data == 1;
                    bool pthugDrawn = false;
                    for (const auto &d : session->boundary().takeMeshDraws())
                        pthugDrawn = pthugDrawn || (d.source == RetailVideoDriverMeshDraw::Source::actorSkin && d.actor &&
                                                    d.actor->uid() == "pthug-mesh-skin" && d.skinBuffer &&
                                                    d.world == retailSceneIdentity);
                    require(drawStop.empty() && (switchedAt < 0 ? glowRegistrations == 0
                                                                : glowRegistrations == 1 && pthugDrawn),
                            "OG-387 / OG-390 / OG-391 / OG-402: the session's load drawAll completes; after the switch it "
                            "registers the sun glow, renders the pthug skin node and completes: " + drawStop);
                    (void)session->boundary().takeBatchDraws();
                }
            }
            app->clock.now += 33;
            ++updates;
            if (now)
                switchedAt = updates;
        }
    } catch (const std::exception &e) {
        stop = e.what();
    }
    require(stop.empty() && switchedAt >= 0 && session->gameState() && session->host().scripts() &&
                session->host().mission() && session->player(),
            "the world load reaches GS3DStuff with the Script VM, the Mission and the Player: " + stop);
    std::cout << "OG-365: world loaded in " << updates << " updates\n";

    baseline.apply();
    {
        const auto r = drawOnce(draw, driver2D);
        require(r.thrown.empty() && !r.painted() && vmFade(*session) == -999,
                "ScriptManager::draw on the loaded baseline draws nothing: " + r.thrown);
    }

    // ---- ldrb +0x4c (0x33fe7a): a paused ScriptManager returns before any read; no clamp store, no fade, no bars,
    // no Mission::draw.
    {
        baseline.apply();
        session->host().scriptManagerInstance().pause(session->scriptManagerHost());
        require(session->host().scriptManagerInstance().isPaused(), "ScriptManager::pause sets +0x4c");
        session->host().setCinematicState(1);
        session->scriptManagerHost().cinematicBars().setAnim(0);
        session->host().scripts()->vm().setFadeIntensity(300);
        auto fields = session->host().mission()->fields();
        fields.state = 1;
        session->host().mission()->setFields(fields);
        const auto r = drawOnce(draw, driver2D);
        require(r.thrown.empty() && !r.painted() && vmFade(*session) == 300,
                "ScriptManager::draw while paused (+0x4c != 0) returns at once (0x33fe82): " + r.thrown);
        baseline.apply();
        session->host().setCinematicState(1);
        session->scriptManagerHost().cinematicBars().setAnim(0);
        const auto resumed = drawOnce(draw, driver2D);
        require(resumed.thrown.empty() && resumed.painted(), "after resume the same state draws the bars");
    }

    // ---- s_fadeIntensity (0x33ff1c): != -999 clamps into the static (0x33ff96 / 0x33ffa6), then drawFade 0x33d2f5
    // with SColor(low byte, 0, 0, 0) over rect(0, 0, w, h), clip NULL (OG-361: CCommonGLDriver::draw2DRectangle 0x2c47c9
    // on the driver's 2D state). Drawn over a non-black screen so the blend shows in every channel.
    const std::uint32_t screen = 0xff204060u;
    struct FadeCase {
        std::int32_t value, stored;
    };
    for (const auto &c : {FadeCase{300, 255}, FadeCase{256, 255}, FadeCase{255, 255}, FadeCase{128, 128},
                          FadeCase{1, 1}, FadeCase{0, 0}, FadeCase{-1, 0}, FadeCase{-5, 0}, FadeCase{-998, 0},
                          FadeCase{-1000, 0}, FadeCase{0x7fffffff, 255}}) {
        baseline.apply();
        session->host().scripts()->vm().setFadeIntensity(c.value);
        const auto r = drawOnce(draw, driver2D, screen);
        const std::string name = "s_fadeIntensity " + std::to_string(c.value);
        const auto expected = blackOver(screen, static_cast<std::uint32_t>(c.stored));
        require(r.thrown.empty() && r.uniform(expected),
                name + ": drawFade blends SColor(" + std::to_string(c.stored) + ", 0, 0, 0) over every pixel of rect(0, "
                       "0, 480, 320) (first pixel " + std::to_string(r.frame.bgra[0]) + ", expected " +
                       std::to_string(expected) + ")" + (r.thrown.empty() ? std::string() : ": " + r.thrown));
        require(vmFade(*session) == c.stored, name + ": the clamp stores " + std::to_string(c.stored) +
                                                  " into s_fadeIntensity, found " + std::to_string(vmFade(*session)));
    }
    {
        baseline.apply();
        const auto r = drawOnce(draw, driver2D, screen);
        require(r.thrown.empty() && !r.painted(screen) && vmFade(*session) == -999,
                "s_fadeIntensity -999: no store, no drawFade");
    }
    // ---- OG-741: GSFailure::draw2d 0x2e1e15's recorded draws. The rectangle's SColor byte 0 is the red on the screen
    // (setupArrays 0x2c75f4): a death (cause 5) tints red, an arrest (cause 2) blue. The animation is END 4 / FAILED 5 /
    // BUSTED 6 of the cinematics HUD sprite.
    {
        baseline.apply();
        const auto drawFailure = [&](const std::vector<RetailGSFailureDraw> &draws) {
            Image frame{480, 320, std::vector<std::uint32_t>(480u * 320u, 0xff000000u)};
            driver2D.beginScene2D(frame);
            draw.drawFailure(draws);
            driver2D.endScene2D();
            return frame;
        };
        const auto rectangle = [](std::int32_t cause) {
            RetailGSFailureDraw out;
            out.color = *RetailGSFailure::overlayRectangle(cause, 0);
            out.width = 480;
            out.height = 320;
            return out;
        };
        const auto uniform = [](const Image &frame, std::uint32_t rgb) {
            return std::all_of(frame.bgra.begin(), frame.bgra.end(),
                               [rgb](std::uint32_t p) { return (p & 0xffffffu) == rgb; });
        };
        require(uniform(drawFailure({}), 0u), "OG-741: no GSFailure draws, nothing drawn");
        require(uniform(drawFailure({rectangle(5)}), 0x800000u), "OG-741: a death's rectangle is red at alpha 128");
        require(uniform(drawFailure({rectangle(2)}), 0x000080u), "OG-741: an arrest's rectangle is blue at alpha 128");
        std::vector<Image> pictures;
        for (const std::int32_t id : {4, 5, 6}) {
            RetailAnimObject animation;
            animation.setAnim(id);
            // The three share their first AFrames; the last one names the outcome.
            const auto &sprite = session->scriptManagerHost().sprites().cinematicsHud;
            for (int i = 0; i < 100 && !animation.isAnimOver(sprite); ++i)
                animation.update(sprite);
            RetailGSFailureDraw paint;
            paint.op = RetailGSFailureDraw::Op::animation;
            animation.draw(sprite, paint.commands);
            pictures.push_back(drawFailure({paint}));
            require(!uniform(pictures.back(), 0u), "OG-741: GSFailure's animation paints");
            const auto over = drawFailure({rectangle(5), paint});
            std::size_t kept = 0;
            for (std::size_t p = 0; p < over.bgra.size(); ++p)
                kept += (pictures.back().bgra[p] & 0xffffffu) == 0 && (over.bgra[p] & 0xffffffu) == 0x800000u;
            require(kept > 0, "OG-741: the animation is drawn over the rectangle, which shows round it");
        }
        require(pictures[0].bgra != pictures[1].bgra && pictures[1].bgra != pictures[2].bgra &&
                    pictures[0].bgra != pictures[2].bgra,
                "OG-741: END, FAILED and BUSTED are three pictures");
    }
    // ---- +0x3c (0x33ff42): Mission::draw 0x33620d over the session's Mission. State 1 draws a fade rectangle:
    // draw2DRectangle(SColor(alpha, 0, 0, 0), rect(0, 0, 480, 320), NULL) (the K30 host's recorded rectangle, OG-361 on
    // the driver's 2D state); state 0 draws only the conditions (nothing).
    const auto missionRectangle = [&] {
        auto fields = session->host().mission()->fields();
        fields.state = 1;
        session->host().mission()->setFields(fields);
    };
    std::uint32_t missionAlpha = 0;
    {
        baseline.apply();
        missionRectangle();
        const auto r = drawOnce(draw, driver2D, screen);
        bool matched = false;
        for (std::uint32_t alpha = 0; alpha < 256 && !matched; ++alpha)
            if (r.uniform(blackOver(screen, alpha))) {
                matched = true;
                missionAlpha = alpha;
            }
        require(r.thrown.empty() && matched,
                "ScriptManager +0x3c Mission state 1: Mission::draw's rectangle is one SColor(alpha, 0, 0, 0) over "
                "every pixel of rect(0, 0, 480, 320)" + (r.thrown.empty() ? std::string() : ": " + r.thrown));
        baseline.apply();
        const auto idle = drawOnce(draw, driver2D, screen);
        require(idle.thrown.empty() && !idle.painted(screen), "Mission state 0 draws nothing: " + idle.thrown);
    }
    // The fade precedes Mission::draw (0x33ff32 before 0x33ff48): with both, the Mission rectangle blends over the fade.
    {
        baseline.apply();
        session->host().scripts()->vm().setFadeIntensity(64);
        missionRectangle();
        const auto r = drawOnce(draw, driver2D, screen);
        require(r.thrown.empty() && r.uniform(blackOver(blackOver(screen, 64), missionAlpha)),
                "drawFade (SColor(64, 0, 0, 0)) runs before Mission::draw's rectangle (SColor(" +
                    std::to_string(missionAlpha) + ", 0, 0, 0))" + (r.thrown.empty() ? std::string() : ": " + r.thrown));
    }

    // ---- +0x38 (0x33fefe): != -1 runs +0x30 SetAnim(3, 1) (SetAnim(int) then +0x18 = 1), +0x30 Draw, +0x38 Draw.
    {
        baseline.apply();
        auto &k29 = session->scriptManagerHost();
        k29.characterAnimation().setAnim(0);
        const auto r = drawOnce(draw, driver2D);
        require(r.thrown.empty() && k29.unknown48Animation().animation == 3 && k29.unknown48Animation().frameLimit == 1,
                "+0x38 animation != -1: +0x30 SetAnim(3, 1) (animation 3, +0x18 frameLimit 1): " + r.thrown);
        baseline.apply();
        k29.unknown48Animation().frameLimit = 7;
        const auto idle = drawOnce(draw, driver2D);
        require(idle.thrown.empty() && k29.unknown48Animation().animation == -1 &&
                    k29.unknown48Animation().frameLimit == 7,
                "+0x38 animation -1: no SetAnim");
    }

    // ---- +0x48 (0x33ff4c): vt+0x14 isVisible, then vt+0x3c HudElement::draw2d 0x3288a1 over +0x20 cinematics_hud.
    {
        baseline.apply();
        session->scriptManagerHost().skipButton().show();
        const auto r = drawOnce(draw, driver2D);
        require(r.thrown.empty() && r.painted(), "a visible +0x48 skip button is drawn: " + r.thrown);
    }

    // ---- +0x40 (0x33ff58): Revive::draw2d 0x338b8d draws only in state 3; its +0x18 Cash::draw2d 0x327be9 draws only
    // with a Player and the Cash visible (+0xc & 1), which the native draw refuses naming Revive::draw2d.
    {
        baseline.apply();
        auto &k31 = session->missionManagerHost();
        k31.respawnFromBustedOrDie(false);
        require(k31.revive() && k31.revive()->state == 2, "Revive::Revive(false) leaves state 2");
        session->reviveHost().showCash();
        require(session->reviveHost().cashObject().isVisible() && session->player(),
                "the Revive Cash is visible and the Player exists");
        // The +0x40 Revive is the K31 host's own (std::optional storage); the test sets its state word.
        auto &revive = const_cast<RetailRevive &>(*k31.revive());
        for (std::int32_t state = -1; state <= 6; ++state) {
            revive.state = state;
            const auto r = drawOnce(draw, driver2D);
            if (state == 3)
                // OG-361: Cash::draw2d runs (setTransform(ETS_WORLD, identity)) up to its
                // digits: StringManager::formatAmount, whose Application +0x44 StringManager this rig does not bind.
                require(mentions(r.thrown, "StringManager::formatAmount 0x34b3c5") &&
                            mentions(r.thrown, "Cash::drawCash 0x327a71"),
                        "Revive state 3 reaches Cash::draw2d's formatAmount (Player set, Cash "
                        "visible): " + r.thrown);
            else
                require(r.thrown.empty() && !r.painted(),
                        "Revive state " + std::to_string(state) + " draws nothing (state != 3): " + r.thrown);
        }
        // State 3 with the Cash hidden: Cash::draw2d returns at its +0xc & 1 test; the +4 / +8 AnimObjects are drawn.
        // A fresh Revive (its new Cash's +0xc is 0: hidden) and Revive::update 0x338c41's own 2 -> 3 step
        // (SetAnim(12) / SetAnim(13) on +4 / +8).
        k31.respawnFromBustedOrDie(false);
        require(!session->reviveHost().cashObject().isVisible(), "Revive::Revive's Cash starts hidden");
        k31.updateRevive(0);
        require(k31.revive() && k31.revive()->state == 3, "Revive::update moves state 2 to 3");
        const auto r = drawOnce(draw, driver2D);
        require(r.thrown.empty() && r.painted(),
                "Revive state 3 with the Cash hidden: +4 Draw paints, Cash::draw2d draws nothing: " + r.thrown);
        const_cast<RetailRevive &>(*k31.revive()).state = 2;
        const auto gated = drawOnce(draw, driver2D);
        require(gated.thrown.empty() && !gated.painted(), "Revive state 2: +4 Draw is not reached");
    }
    std::cout << "OG-365: production RetailWorldScriptManagerDraw gates match the original\n";
    // OG-380: Application::Quit 0x2d4cd1 over the loaded world (~RetailWorldSession: the popState loop, then
    // GS3DStuff::tearDown 0x2df419's steps), then the application.
    delete session;
    app->session = nullptr;
    delete app;
    std::cout << "OG-380: the loaded session and its application destroyed\n";
}

} // namespace

int main(int argc, char **argv)
{
    // OG-341: the uncaught-exception report and the save-directory removal on every exit path.
    session_test::installTestCleanup();
    try {
        testDraw();
        testAvailable();
        testPaintRefusals();
        if (argc >= 3 && std::string(argv[1]) == "--assets")
            retail(argv[2]);
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    std::cout << "retail_script_manager_draw: " << (sizeof(original) / sizeof(original[0])) << " original rows match\n";
    return 0;
}
