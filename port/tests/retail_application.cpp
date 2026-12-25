// OG-319: RetailApplication (retail_application.h), the production application owner: Application::InitWin32
// 0x2d5821 -> Application::Init 0x2d5591's StateMachine (+0x40) and StringManager (+0x44: loadPack(+0x54),
// switchPack(+0x54), loadStyles("./TextStyles.gmap")), then SetOrientation(GetOrientation()) 0x2d588c /
// 0x2d5890; and RetailApplicationGSMenus, the production RetailGSMenusHost bound into its
// RetailApplicationStates: the routed callees reach the application's owners, every other callee throws
// naming the original call.
#include "retail_application.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "menu_runtime_fx.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_hud.h"
#include "retail_menu.h"
#include "retail_minimap.h"
#include "retail_save.h"
#include "retail_state_machine.h"
#include "win32_touch.h"
#include "world_host_boundary.h"
#include "world_host_hud.h"
#include "world_host_mission_flow.h"
#include "world_host_save.h"
#include "world_host_script_manager.h"
#include "session_test_support.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <process.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int checks = 0;

void require(bool condition, const std::string &what) {
    if (!condition)
        throw std::runtime_error(what);
    ++checks;
}

// The std::logic_error text of `call`, or "" when it does not throw one.
std::string logicError(const std::function<void()> &call) {
    try {
        call();
    } catch (const std::logic_error &error) {
        return error.what();
    }
    return "";
}

void requireThrows(const std::function<void()> &call, const std::vector<std::string> &parts, const std::string &what) {
    const auto text = logicError(call);
    require(!text.empty(), what + ": throws std::logic_error");
    for (const auto &part : parts)
        require(text.find(part) != std::string::npos, what + ": names \"" + part + "\" (got: " + text + ")");
}

// ScriptManager::getInstance's pause / resume, recorded.
struct RecordingScriptManager final : RetailWorldScriptManagerInstance {
    std::vector<std::string> calls;
    void pause() override { calls.push_back("pause"); }
    void resume() override { calls.push_back("resume"); }
    std::int32_t failureCause() override { throw std::logic_error("unexpected failureCause"); }
    void respawnFromBustedOrDie(bool) override { throw std::logic_error("unexpected respawnFromBustedOrDie"); }
    const RetailSprite &cinematicsHudSprite() override { throw std::logic_error("unexpected cinematicsHudSprite"); }
};

// A MenuManager +0xbc host whose MenuFX stack depth is a fixed value; every other endpoint is unexpected.
struct DepthMenuHost : RetailMenuHost {
    [[noreturn]] static void unexpected(const char *what) { throw std::runtime_error(std::string("unexpected ") + what); }
    int32_t depth() override { return 7; }
    double timeStamp() override { unexpected("timeStamp"); }
    std::vector<int32_t> touches() override { unexpected("touches"); }
    RetailMenuTouch touch(int32_t) override { unexpected("touch"); }
    bool touchInZone(const RetailMenuZone &) override { unexpected("touchInZone"); }
    void clearTouches() override { unexpected("clearTouches"); }
    void updateCursor(const RetailFxCursor &, int32_t) override { unexpected("updateCursor"); }
    void updateMenuFX(int32_t) override { unexpected("updateMenuFX"); }
    int32_t widgetCount() override { unexpected("widgetCount"); }
    bool widgetPresent(int32_t) override { unexpected("widgetPresent"); }
    bool widgetVisible(int32_t) override { unexpected("widgetVisible"); }
    bool widgetCharacterVisible(int32_t) override { unexpected("widgetCharacterVisible"); }
    int32_t widgetCharacterPlayState(int32_t) override { unexpected("widgetCharacterPlayState"); }
    void hideWidgetCharacter(int32_t) override { unexpected("hideWidgetCharacter"); }
    bool tutorialCursorPressed(int32_t) override { unexpected("tutorialCursorPressed"); }
    int32_t optionSettingsDepth() override { unexpected("optionSettingsDepth"); }
    void refreshOptionSettings() override { unexpected("refreshOptionSettings"); }
    void playSound(int32_t) override { unexpected("playSound"); }
    void pushState(const char *) override { unexpected("pushState"); }
    void switchState(const char *) override { unexpected("switchState"); }
    void popState() override { unexpected("popState"); }
    std::string currentStateName() override { unexpected("currentStateName"); }
    void refreshCurrentState() override { unexpected("refreshCurrentState"); }
    RetailFxRef findText(const char *) override { unexpected("findText"); }
    bool textVisible(RetailFxRef) override { unexpected("textVisible"); }
    void setTextVisible(RetailFxRef, bool) override { unexpected("setTextVisible"); }
    void setMenuText(RetailFxRef, const char *, bool) override { unexpected("setMenuText"); }
    std::optional<int32_t> textHeight(RetailFxRef) override { unexpected("textHeight"); }
    std::optional<int32_t> textY(RetailFxRef) override { unexpected("textY"); }
    void setTextY(RetailFxRef, double) override { unexpected("setTextY"); }
    int32_t screenHeight() override { unexpected("screenHeight"); }
    const char *string(int32_t) override { unexpected("string"); }
};

// A state below the menus (records pause / resume / dtor).
struct Below final : StateBase {
    std::vector<std::string> &calls;
    explicit Below(std::vector<std::string> &c) : calls(c) {}
    void pause(const StateMachine *) override { calls.push_back("pause"); }
    void resume(const StateMachine *) override { calls.push_back("resume"); }
    void dtor(const StateMachine *) override { calls.push_back("dtor"); }
};

// OG-341: removed on every exit path the process can act on (tests/session_test_support.h).
std::filesystem::path freshDirectory(const char *name) { return session_test::freshTestDirectory(name); }

// Application::InitWin32's state after construction, common to both data sets.
void checkInitWin32(RetailApplication &app, Win32TouchInput &touch, const char *label) {
    const std::string l = label;
    // StateMachine::getInstance (+0x40): empty until vulkan.cpp's startup frames.
    require(!app.stateMachine().isDrawable(), l + ": the application StateMachine starts empty (not drawable)");
    require(&app.touchScreen() == &touch, l + ": +0x2c is the lent TouchScreenBase");
    // SetOrientation(GetOrientation()) 0x2d588c / 0x2d5890: SetCurrentOrientation(0), b_isAutoOri = 0; the
    // driver's vt+0x19c / vt+0x1a4 words are 0.
    require(app.orientation().orientation() == 0 && !app.orientation().autoOrientation(),
            l + ": InitWin32 leaves s_orientation 0 / b_isAutoOri 0");
    require(app.driver().orientation.ortho == 0 && app.driver().orientation.orientation3D == 0,
            l + ": InitWin32's SetCurrentOrientation(0) reached the driver's ortho / 3D orientation");
    require(app.orientation().optionOrientation() == 1, l + ": GetOrientation after InitWin32 is 1");
    // Application() 0x2d522a: +0x68 = 0.
    require(!app.drawAll(), l + ": Application +0x68 drawAll starts 0");
    require(app.menuStatics().additionMenuDepth == 0 && !app.menuStatics().skipFadeIn,
            l + ": iAdditionMenuDepth / s_skipFadeIn start 0");
    // OG-284b: Application::Init 0x2d55f6 leaves ASprite::s_global_transform the (-0.375, -0.375, 0) translation
    // (definitelyIdentityMatrix 0) and s_global_color NULL; GSLoading::m_background 0x4b6ee8 is NULL until
    // GSLoading::ctor.
    auto expected = RetailSpriteGlobals::identity;
    expected[12] = expected[13] = -0.375f;
    require(app.spriteGlobals().transform == expected && !app.spriteGlobals().definitelyIdentity &&
                !app.spriteGlobals().color,
            l + ": Application::Init's ASprite::s_global_transform / s_global_color");
    require(app.loadingScreen().background() == nullptr && app.loadingScreen().completedDraws() == 0,
            l + ": the application's GSLoading::m_background starts NULL");
}

void unitChecks() {
    const auto root = freshDirectory("og319_retail_application");
    {
        // An empty TextStyles.gmap (DataStream count 0); no string sheets.
        std::ofstream(root / "TextStyles.gmap", std::ios::binary).write("\0\0\0\0", 4);
    }
    const auto saves = freshDirectory("og319_retail_application_saves_unit");
    ResourceFileSystem files(root, saves);
    Win32TouchInput touch(480, 320);
    RetailApplication app(RetailApplicationOwners{files, touch, RetailLanguage::german, {480, 320}});
    checkInitWin32(app, touch, "unit");
    // OG-479: the application's key binding: an empty StateMachine and no owners post nothing; GSMainMenu (kind 18)
    // is the mainMenu owner's answer, read with MenuManager::getDepth (the bound menu host) and iAdditionMenuDepth.
    {
        std::vector<std::string> posted;
        app.keys().pressed(4);
        app.keys().released(4);
        require(app.keys().lastPressedKey() == -1, "keys without owners or states post nothing");
        app.bindKeyOwners({[] { return true; }, [] { return false; },
                           [&](std::int16_t x, std::int16_t y, bool down) {
                               posted.push_back(std::to_string(x) + "," + std::to_string(y) + (down ? " down" : " up"));
                           }});
        requireThrows([&] { app.keys().pressed(4); }, {"MenuManager::getDepth 0x2e465d"},
                      "GSMainMenu's Back without a MenuManager");
        require(app.keys().lastPressedKey() == 4, "the press stored lastPressedKey before its depth read");
        requireThrows([&] { app.keys().released(4); }, {"MenuManager::getDepth 0x2e465d"},
                      "GSMainMenu's Back release without a MenuManager");
        require(app.keys().lastPressedKey() == -1 && posted.empty(),
                "the release cleared lastPressedKey before its depth read; nothing was posted");
    }
    // StringManager: loadPack(+0x54), switchPack(+0x54) of the German pack (LANGUAGES index 2) without sheet
    // files; loadStyles read zero records.
    require(app.languagePack() == 2, "+0x54 is the German pack (2)");
    // switchPack 0x34b315 refuses a pack whose sheet 0 is not loaded: no sheet file, no current pack.
    require(!app.strings().isPackLoaded(2) && app.strings().currentPack() == -1,
            "no German sheet 0: switchPack(+0x54) left no current pack");
    // OG-394: with no current pack the original reads a sheet word before the StringManager; the port stops.
    bool noPack = false;
    try {
        app.strings().getString(0x3000);
    } catch (const std::logic_error& error) {
        noPack = std::string(error.what()).find("no current pack (+0x4 = -1)") != std::string::npos;
    }
    require(noPack, "no current pack: getString stops");
    require(app.strings().styles().empty(), "loadStyles(\"./TextStyles.gmap\") read zero records");

    // A missing TextStyles.gmap is Application::Init's ResStream failure: construction throws.
    {
        const auto bare = freshDirectory("og319_retail_application_bare");
        ResourceFileSystem bareFiles(bare, saves);
        bool threw = false;
        try {
            RetailApplication missing(RetailApplicationOwners{bareFiles, touch, RetailLanguage::english, {480, 320}});
        } catch (const std::runtime_error &error) {
            threw = std::string(error.what()).find("TextStyles.gmap") != std::string::npos;
        }
        require(threw, "a missing ./TextStyles.gmap throws from the constructor");
        std::filesystem::remove_all(bare);
    }

    auto &host = app.gsMenus();
    RetailGSMenusHost &base = host;
    require(&base.statics() == &app.menuStatics(), "statics() are the application's iAdditionMenuDepth / s_skipFadeIn");
    // Application::SetDrawAll 0x2d3c95 (+0x68).
    host.setDrawAll(true);
    require(app.drawAll(), "SetDrawAll(true) wrote +0x68");
    host.setDrawAll(false);
    require(!app.drawAll(), "SetDrawAll(false) wrote +0x68");
    // Application::GetScreenDimensions 0x2d483d.
    require(host.screenDimensions() == std::array<std::int32_t, 2>{480, 320}, "GetScreenDimensions");
    // TouchScreenBase::clear 0x34c399 on +0x2c (no touches: the clear completes).
    host.clearTouchScreen();
    require(touch.getTouchIDList().count == 0, "TouchScreenBase::clear left no touch");

    // ScriptManager::pause / resume: unbound throws; bound reaches the instance.
    requireThrows([&] { host.pauseScripts(); }, {"ScriptManager::pause 0x33d105", "ScriptManager::getInstance 0x33d361"},
                  "unbound ScriptManager::pause");
    requireThrows([&] { host.resumeScripts(); }, {"ScriptManager::resume 0x33cffd"}, "unbound ScriptManager::resume");
    RecordingScriptManager scripts;
    app.bindScriptManager(&scripts);
    host.pauseScripts();
    host.resumeScripts();
    require(scripts.calls == std::vector<std::string>{"pause", "resume"}, "bound ScriptManager pause / resume");
    app.bindScriptManager(nullptr);

    // MenuManager rows: unbound throw; bound reach the MenuManager and its +0xbc host.
    requireThrows([&] { host.menuDepth(); }, {"MenuManager::getDepth 0x2e465d", "MenuManager::getInstance 0x2e4895"},
                  "unbound getDepth");
    requireThrows([&] { host.hideMenuTexts(); }, {"MenuManager::hideTexts 0x2e4185", "+0xbc"}, "unbound hideTexts");
    requireThrows([&] { host.pushMenu("Map", false); }, {"MenuManager::push 0x2e64bd"}, "unbound push");
    requireThrows([&] { host.repairCost(); }, {"MenuManager::getRepairCost 0x2e3eb9"}, "unbound getRepairCost");
    requireThrows([&] { host.menuState("CarRepair"); }, {"MenuManager::getState 0x2e4229"}, "unbound getState");
    DepthMenuHost menuHost;
    RetailMenuManager manager(menuHost);
    manager.repairCost = 77;
    {
        bool threw = false;
        try {
            app.bindMenu(&manager, nullptr);
        } catch (const std::invalid_argument &) {
            threw = true;
        }
        require(threw, "bindMenu binds MenuManager and its +0xbc host together");
    }
    app.bindMenu(&manager, &menuHost);
    require(host.menuDepth() == 7, "getDepth 0x2e465d: MenuFX +0xe4 of the bound host");
    require(host.repairCost() == 77, "getRepairCost 0x2e3eb9: MenuManager +0x50");
    // The +0xbc MenuFX of this host has no owner (RetailMenuHost::menuFXStack's own throw reaches the caller).
    {
        bool threw = false;
        try {
            host.showMenuTexts();
        } catch (const RetailMenuError &error) {
            threw = std::string(error.what()).find("menuFXStack") != std::string::npos;
        }
        require(threw, "showTexts reaches the bound host's menuFXStack (MenuManager +0xbc)");
    }
    app.bindMenu(nullptr, nullptr);

    // The callees whose owner the production application does not hold.
    const std::vector<std::pair<std::function<void()>, std::string>> unowned{
        {[&] { host.hideHud(); }, "CHudManager::hide 0x323d69"},
        {[&] { host.showHud(); }, "CHudManager::show 0x3235b1"},
        {[&] { host.lockHud(); }, "CHudManager::lock 0x3235e5"},
        {[&] { host.unlockHud(); }, "CHudManager::unlock 0x3235ed"},
        {[&] { host.pauseAllSounds(); }, "SoundManager::pauseAllSounds 0x353349"},
        {[&] { host.resumeAllSounds(); }, "SoundManager::resumeAllSounds 0x352dc9"},
        {[&] { host.playSound(214, false); }, "SoundManager::playEx 0x352b69"},
        {[&] { host.setCameraTouchScreenInputs(false); }, "CameraManager::setTouchScreenInputs 0x331de5"},
        {[&] { host.stopPlayer(); }, "PlayerTest::Stop 0x301a3d"},
        {[&] { host.playerVehicle(); }, "PlayerTest::getVehicle 0x301231"},
        {[&] { host.playerAmbientSound(); }, "PlayerTest::getAmbientSound 0x300e0d"},
        {[&] { host.subPlayerCash(1); }, "PlayerTest::subCash 0x30189d"},
        {[&] { host.recordRepair(1); }, "AchievementManager::recordRepair 0x345ac5"},
        {[&] { host.bindVideoDriver(); }, "getVideoDriver"},
        {[&] { host.drawRectangle(0xff000000u, 480, 320); }, "draw2DRectangle"},
    };
    for (const auto &[call, name] : unowned)
        requireThrows(call, {name, "production application"}, name);

    // OG-288: bound (the retail-session ApplicationWorld), every PlayerTest / Vehicle / AchievementManager row reaches
    // the binding with its arguments; unbound again, they throw. OG-353: the world rows do not carry the CHudManager /
    // SoundManager / CameraManager rows (bindWorldOwners below).
    {
        struct Rows final : RetailApplicationWorldRows {
            std::vector<std::string> calls;
            RetailVehicle *vehicle = reinterpret_cast<RetailVehicle *>(std::uintptr_t{0x1000});
            void note(const std::string &call) { calls.push_back(call); }
            void stopPlayer() override { note("stopPlayer"); }
            RetailVehicle *playerVehicle() override {
                note("playerVehicle");
                return vehicle;
            }
            std::int32_t playerAmbientSound() override {
                note("playerAmbientSound");
                return 42;
            }
            void subPlayerCash(std::int32_t amount) override { note("subPlayerCash " + std::to_string(amount)); }
            void stopVehicle(RetailVehicle &v) override { note(&v == vehicle ? "stopVehicle" : "?"); }
            void repairVehicle(RetailVehicle &v) override { note(&v == vehicle ? "repairVehicle" : "?"); }
            void updateCarSounds(RetailVehicle &v) override { note(&v == vehicle ? "updateCarSounds" : "?"); }
            void immobilizeVehicle(RetailVehicle &v) override { note(&v == vehicle ? "immobilizeVehicle" : "?"); }
            void mobilizeVehicle(RetailVehicle &v) override { note(&v == vehicle ? "mobilizeVehicle" : "?"); }
            void recordRepair(std::int32_t amount) override { note("recordRepair " + std::to_string(amount)); }
        } rows;
        host.bindWorldRows(&rows);
        requireThrows([&] { host.hideHud(); }, {"CHudManager::hide 0x323d69", "bindWorldOwners"},
                      "world rows alone: CHudManager::hide throws");
        requireThrows([&] { host.playSound(214, true); }, {"SoundManager::playEx 0x352b69", "bindWorldOwners"},
                      "world rows alone: SoundManager::playEx throws");
        requireThrows([&] { host.setCameraTouchScreenInputs(false); },
                      {"CameraManager::setTouchScreenInputs 0x331de5", "bindWorldOwners"},
                      "world rows alone: CameraManager::setTouchScreenInputs throws");
        host.stopPlayer();
        auto *vehicle = host.playerVehicle();
        require(vehicle == rows.vehicle, "PlayerTest::getVehicle returns the binding's Vehicle");
        require(host.playerAmbientSound() == 42, "PlayerTest::getAmbientSound returns the binding's id");
        host.subPlayerCash(300);
        host.stopVehicle(*vehicle);
        host.repairVehicle(*vehicle);
        host.updateCarSounds(*vehicle);
        host.immobilizeVehicle(*vehicle);
        host.mobilizeVehicle(*vehicle);
        host.recordRepair(300);
        require(rows.calls == std::vector<std::string>{"stopPlayer", "playerVehicle", "playerAmbientSound",
                                                       "subPlayerCash 300", "stopVehicle", "repairVehicle",
                                                       "updateCarSounds", "immobilizeVehicle", "mobilizeVehicle",
                                                       "recordRepair 300"},
                "bindWorldRows: every row reaches the binding in call order");
        host.bindWorldRows(nullptr);
        requireThrows([&] { host.stopPlayer(); }, {"PlayerTest::Stop 0x301a3d", "bindWorldRows"},
                      "unbound again, PlayerTest::Stop throws");
    }

    // OG-353: bindWorldOwners (the retail-session ApplicationWorld's CHudManager, RetailAudio and
    // RetailCameraManager): the CHudManager / SoundManager / CameraManager rows reach those objects.
    {
        // The GLMediaPlayer endpoints; u140 is SoundManager +0x8c at the call.
        struct Media final : RetailMediaBackend {
            std::vector<std::string> calls;
            const RetailAudio *audio = nullptr;
            void playBig(unsigned id, float volume, bool loop) override {
                calls.push_back("playBig " + std::to_string(id) + " " + std::to_string(volume) + (loop ? " loop" : "") +
                                (audio && audio->unknown140() ? " u140" : ""));
            }
            void setVolumeBig(unsigned id, float) override { calls.push_back("setVolumeBig " + std::to_string(id)); }
            void stopBig(unsigned) override { throw std::logic_error("unexpected stopBig"); }
            void stopAll() override { calls.push_back("nativeStopAllSounds"); }
            void setPitch(unsigned, float) override { throw std::logic_error("unexpected setPitch"); }
            bool mediaPlaying(int) const override { return false; }
            bool playing(unsigned) const override { return false; }
            float volume(unsigned) const override { return 0; }
            void pump() override {}
        };
        struct Player final : RetailWorldHudPlayer {
            std::optional<std::int32_t> vehicleMetatype() override {
                throw std::logic_error("CWalkingHud::show reads no Player");
            }
        } player;
        struct Controls final : RetailWorldHudControls {
            void analogStickMode(std::int32_t) override { throw std::logic_error("unexpected analogStickMode"); }
            void enableAccelerometer() override { throw std::logic_error("unexpected enableAccelerometer"); }
            void disableAccelerometer() override { throw std::logic_error("unexpected disableAccelerometer"); }
        } controls;
        std::vector<std::string> names;
        for (int id = 0; id < 274; ++id)
            names.push_back((id < 53 ? "m_track_" : "sfx_") + std::to_string(id) + "_wav");
        auto backend = std::make_unique<Media>();
        auto &media = *backend;
        RetailAudio audio(names, std::move(backend));
        media.audio = &audio;
        audio.setBusVolumes(1.0f, 1.0f); // playEx's gain is 1.0f * the effects bus
        media.calls.clear();             // setBusVolumes' nativeSetVolumeBig rows
        RetailCameraManager camera;
        // A synthetic sprite (one 64x64 module per frame) for CHudManager's components; no frame is drawn.
        RetailSprite sprite;
        sprite.modules.push_back({0, 0, 0, 64, 64});
        sprite.parts.push_back({0, 0, 0, 0, 0});
        for (int i = 0; i < 512; ++i)
            sprite.frames.push_back({0, 1, "", {}});
        for (std::uint16_t i = 0; i < 128; ++i) {
            sprite.animations.push_back({i, 1, {}, {}});
            sprite.animationFrames.push_back({0, {4, 0, 0, 0, 0, 0, 0}});
        }
        RetailHud retailHud(sprite);
        bool inCutscene = true; // bIsInCutscene 0x4b67b0
        RetailWorldHud worldHud(retailHud, inCutscene, player, controls);

        for (const auto &bind : std::vector<std::function<void()>>{
                 [&] { host.bindWorldOwners(&worldHud, &audio, nullptr); },
                 [&] { host.bindWorldOwners(&worldHud, nullptr, &camera); },
                 [&] { host.bindWorldOwners(nullptr, &audio, &camera); }}) {
            bool partial = false;
            try {
                bind();
            } catch (const std::invalid_argument &) {
                partial = true;
            }
            require(partial, "bindWorldOwners: CHudManager, SoundManager and CameraManager are bound together");
        }
        requireThrows([&] { host.lockHud(); }, {"CHudManager::lock 0x3235e5", "bindWorldOwners"},
                      "a refused partial binding leaves the rows unbound");

        // OG-395: RetailApplication::preferences (the one Preferences::SampleAndSave 0x3438e5 source / LoadAndApply
        // target) reads Application +0x4c and SoundManager through these owners: unbound, each row names its owner.
        auto &preferences = app.preferences();
        requireThrows([&] { preferences.steeringMode(); },
                      {"Preferences::SampleAndSave 0x34395a", "Application +0x4c CHudManager is not bound",
                       "RetailApplication::bindHud"},
                      "preferences: unbound CHudManager");
        requireThrows([&] { preferences.effectsVolume(); },
                      {"RetailApplication::preferences SoundManager::getInstance", "bindWorldOwners"},
                      "preferences: unbound SoundManager");
        requireThrows([&] { preferences.enableAsianFont(true); },
                      {"MenuManager::getInstance 0x2e4895", "is not bound"}, "preferences: unbound MenuManager");
        // OG-398: ScriptManager +0x4e is the application's word (ctor 0x33cfc6: 1), with or without a ScriptManager.
        require(preferences.scriptFlag4e() == 1 && app.scriptManagerTutorials().tutorialsEnabled(),
                "preferences: ScriptManager +0x4e is the application's word, 1 from the ctor");
        {
            RecordingScriptManager noTutorials;
            app.bindScriptManager(&noTutorials);
            require(preferences.scriptFlag4e() == 1, "preferences: +0x4e does not go through the ScriptManager instance");
            app.bindScriptManager(nullptr);
        }
        // OG-398: without a world (the main menu), Application +0x4c is the application's RetailHud (bindHud) and
        // SoundManager::getInstance the menu's (bindSoundManager).
        {
            auto menuBackend = std::make_unique<Media>();
            auto &menuMedia = *menuBackend;
            RetailAudio menuSound(names, std::move(menuBackend));
            menuMedia.audio = &menuSound;
            app.bindHud(&retailHud);
            app.bindSoundManager(&menuSound);
            menuSound.setSfxVolume(0.4f);
            require(preferences.steeringMode() == retailHudInitialSteeringMode &&
                        preferences.throttleMode() == retailHudInitialThrottleMode &&
                        std::abs(preferences.effectsVolume() - 0.4f) < 0.001f,
                    "preferences: without a world, the application CHudManager words and the menu SoundManager");
            // CHudManager::setSteeringMode 0x2ebd29 with the driving HUD hidden: the word store (and the throttle
            // call it makes) without the drivingHud reshow.
            // CDrivingHud +8 = 0x400008: the steering edit (0x2ebdec) leaves 0x400008, so setThrottleMode(0x30004)
            // runs and its flag edit gives (0x400009 | 0x30004) & 0xffa3fff7.
            const auto drivingFlags = retailHud.drivingFlags();
            retailHud.setDrivingFlags(0x400008u);
            preferences.setSteeringMode(retailHudInitialSteeringMode + 1);
            require(retailHud.steeringMode() == retailHudInitialSteeringMode + 1,
                    "preferences: setSteeringMode stores CHudManager +0x18 on the application RetailHud");
            require(retailHud.drivingFlags() == 0x30005u && retailHud.throttleMode() == 0x30004,
                    "preferences: setSteeringMode's throttle call (GOT 0x4b4344) on the application RetailHud");
            preferences.setSteeringMode(retailHudInitialSteeringMode);
            preferences.setThrottleMode(retailHudInitialThrottleMode);
            retailHud.setDrivingFlags(drivingFlags);
            require(retailHud.steeringMode() == retailHudInitialSteeringMode &&
                        retailHud.throttleMode() == retailHudInitialThrottleMode,
                    "preferences: the application RetailHud words restored");
            app.bindSoundManager(nullptr);
            app.bindHud(nullptr);
            media.calls.clear();
        }

        host.bindWorldOwners(&worldHud, &audio, &camera);

        // OG-395: bound, preferences reads the application's owners, and Preferences::SampleAndSave's file goes to the
        // save directory (ResourceFileSystem::replaceSaveFile; this test's fresh directory) and reads back.
        {
            struct Tutorials final : RetailScriptManagerTutorials {
                bool byte = true;
                bool tutorialsEnabled() override { return byte; }
                void setTutorialsEnabled(bool value) override { byte = value; }
            } tutorials;
            struct TutorialScripts final : RetailWorldScriptManagerInstance {
                RetailScriptManagerTutorials &k29;
                explicit TutorialScripts(RetailScriptManagerTutorials &k29) : k29(k29) {}
                void pause() override { throw std::logic_error("unexpected pause"); }
                void resume() override { throw std::logic_error("unexpected resume"); }
                std::int32_t failureCause() override { throw std::logic_error("unexpected failureCause"); }
                void respawnFromBustedOrDie(bool) override { throw std::logic_error("unexpected respawnFromBustedOrDie"); }
                const RetailSprite &cinematicsHudSprite() override { throw std::logic_error("unexpected sprite"); }
                RetailScriptManagerTutorials &tutorials() override { return k29; }
            } scripts(tutorials);
            app.bindScriptManager(&scripts);
            app.bindMenu(&manager, &menuHost);
            audio.setSfxVolume(0.3f);
            audio.setMusicVolume(0.55f);
            const auto steering = retailHud.steeringMode(), throttle = retailHud.throttleMode();
            require(steering == retailHudInitialSteeringMode && throttle == retailHudInitialThrottleMode,
                    "CHudManager +0x18 / +0x1c hold their constructor words");
            require(preferences.steeringMode() == steering && preferences.throttleMode() == throttle &&
                        preferences.scriptFlag4e() == 1 && std::abs(preferences.effectsVolume() - 0.3f) < 0.001f &&
                        std::abs(preferences.musicVolume() - 0.55f) < 0.001f &&
                        preferences.languagePack() == app.strings().currentPack() &&
                        preferences.orientation() == app.orientation().optionOrientation(),
                    "preferences reads the application's CHudManager, ScriptManager, SoundManager, StringManager and "
                    "GS3DStuff owners");
            manager.asianFont = false;
            preferences.enableAsianFont(true);
            require(manager.asianFont, "preferences: MenuManager::enableAsianFont 0x2e3f61 on the bound MenuManager");
            manager.asianFont = false;

            sampleAndSaveRetailPreferences(files, preferences);
            require(std::filesystem::exists(saves / "Gangstar2.preferences"),
                    "sampleAndSaveRetailPreferences writes Gangstar2.preferences in the save directory");
            std::unique_ptr<IFileStream> saved(files.openSavedFile("Gangstar2.preferences"));
            require(saved != nullptr, "open the written Gangstar2.preferences");
            SaveBytes bytes(static_cast<std::size_t>(saved->size()));
            saved->seek(0);
            require(saved->read(bytes.data(), bytes.size()) == bytes.size(), "read Gangstar2.preferences");
            saved.reset();
            require(bytes == retailPreferencesSampleAndSave(preferences), "the file holds SampleAndSave's blocks");

            // Preferences::LoadAndApply 0x343a39 back into the same owner for blocks 3-6. Blocks 0 / 1 (the
            // CHudManager setters' drivingHud reshow) are recorded and compared with +0x18 / +0x1c; block 2's
            // StringManager pack / glyph rows (preloadGlyphs throws at RenderFX::ClearFonts) are recorded only.
            audio.setSfxVolume(1.0f);
            audio.setMusicVolume(1.0f);
            tutorials.byte = false; // the bound instance's byte is not +0x4e's owner (OG-398)
            app.scriptManagerTutorials().setTutorialsEnabled(false);
            struct Forward final : RetailPreferencesTarget {
                RetailPreferencesTarget &to;
                std::vector<std::string> recorded;
                explicit Forward(RetailPreferencesTarget &to) : to(to) {}
                void setSteeringMode(std::int32_t mode) override { recorded.push_back("steering " + std::to_string(mode)); }
                void setThrottleMode(std::int32_t mode) override { recorded.push_back("throttle " + std::to_string(mode)); }
                void loadPack(std::uint32_t) override { recorded.push_back("loadPack"); }
                void switchPack(std::uint32_t) override { recorded.push_back("switchPack"); }
                void enableAsianFont(bool) override { recorded.push_back("enableAsianFont"); }
                void preloadGlyphs(bool) override { recorded.push_back("preloadGlyphs"); }
                void setScriptFlag4e(bool value) override { to.setScriptFlag4e(value); }
                void setSfxVolume(float volume) override { to.setSfxVolume(volume); }
                void setMusicVolume(float volume) override { to.setMusicVolume(volume); }
                void setOrientation(std::int32_t value) override { to.setOrientation(value); }
            } target(preferences);
            require(retailPreferencesLoadAndApply(bytes, target), "Preferences::LoadAndApply reads the written file");
            require(std::find(target.recorded.begin(), target.recorded.end(), "steering " + std::to_string(steering)) !=
                        target.recorded.end() &&
                        std::find(target.recorded.begin(), target.recorded.end(),
                                  "throttle " + std::to_string(throttle)) != target.recorded.end(),
                    "blocks 0 / 1 carry CHudManager +0x18 / +0x1c");
            require(!tutorials.byte && app.scriptManagerTutorials().tutorialsEnabled() &&
                        std::abs(audio.effectsVolume() - 0.3f) < 0.001f &&
                        std::abs(audio.musicVolume() - 0.55f) < 0.001f,
                    "the round trip restores ScriptManager +0x4e and the SoundManager volumes");
            // OG-647: a restart. RetailApplication::loadPreferences puts every block SampleAndSave wrote back into its
            // owner; a damaged file keeps the blocks before the damage and leaves the rest at the defaults.
            const auto defaultFlags = retailHud.drivingFlags();
            const auto defaults = [&] {
                retailHud.setDrivingFlags(defaultFlags);
                preferences.setSteeringMode(retailHudInitialSteeringMode);
                preferences.setThrottleMode(retailHudInitialThrottleMode);
                retailHud.setDrivingFlags(defaultFlags);
                app.scriptManagerTutorials().setTutorialsEnabled(true);
                audio.setSfxVolume(1.0f);
                audio.setMusicVolume(1.0f);
            };
            const auto inForce = [&](std::int32_t steer, std::int32_t gas, bool tutorial, float effects, float music) {
                return retailHud.steeringMode() == steer && retailHud.throttleMode() == gas &&
                       app.scriptManagerTutorials().tutorialsEnabled() == tutorial &&
                       std::abs(audio.effectsVolume() - effects) < 0.001f && std::abs(audio.musicVolume() - music) < 0.001f;
            };
            SaveBytes written;
            for (const auto &[steer, gas] : {std::pair{0x200000, 0x1c0000}, std::pair{2, 0x30004}, std::pair{0x200000, 0x30004},
                                             std::pair{0x800000, 0x1c0000}, std::pair{2, 0x1c0000}}) {
                defaults();
                preferences.setSteeringMode(steer);
                preferences.setThrottleMode(gas);
                const auto flags = retailHud.drivingFlags();
                app.scriptManagerTutorials().setTutorialsEnabled(false);
                audio.setSfxVolume(0.3f);
                audio.setMusicVolume(0.4f);
                sampleAndSaveRetailPreferences(files, preferences);
                written = retailPreferencesSampleAndSave(preferences);
                defaults();
                require(app.loadPreferences(files) && inForce(steer, gas, false, 0.3f, 0.4f),
                        "a restart restores the steering, throttle, tutorials and volumes that were saved");
                require(retailHud.drivingFlags() == flags, "a restart shows the driving layout that was saved");
            }
            const auto damaged = [&](const SaveBytes &file) {
                files.replaceSaveFile("Gangstar2.preferences", file);
                defaults();
                return app.loadPreferences(files);
            };
            const auto cutAt = [&](std::ptrdiff_t size) { return SaveBytes(written.begin(), written.begin() + size); };
            require(!damaged({}) && inForce(retailHudInitialSteeringMode, retailHudInitialThrottleMode, true, 1, 1),
                    "an empty Gangstar2.preferences leaves the defaults");
            require(!damaged(cutAt(5 * 12 + 9)) && inForce(2, 0x1c0000, false, 1, 1),
                    "a file cut inside block 4 keeps blocks 0, 1 and 3");
            require(damaged(cutAt(4 * 12 + 4)) && inForce(2, 0x1c0000, true, 1, 1),
                    "a file cut inside block 3's header keeps blocks 0 and 1");
            auto unknownBlock = written;
            unknownBlock[2 * 12] = 99;
            require(!damaged(unknownBlock) && inForce(2, retailHudInitialThrottleMode, true, 1, 1),
                    "an unknown block ID ends the load after block 0");
            std::filesystem::remove(saves / "Gangstar2.preferences");
            defaults();
            require(!app.loadPreferences(files) &&
                        inForce(retailHudInitialSteeringMode, retailHudInitialThrottleMode, true, 1, 1),
                    "no Gangstar2.preferences leaves the defaults");
            audio.setSfxVolume(1.0f);
            audio.setMusicVolume(1.0f);
            app.bindMenu(nullptr, nullptr);
            app.bindScriptManager(nullptr);
            media.calls.clear();
        }
        host.lockHud();
        require(retailHud.isLocked(), "CHudManager::lock 0x3235e5: +0xd0 = 1 on the bound HUD");
        host.unlockHud();
        require(!retailHud.isLocked(), "CHudManager::unlock 0x3235ed: +0xd0 = 0");
        host.showHud();
        require(!inCutscene && retailHud.isVisible(), "CHudManager::show 0x3235b1: bIsInCutscene = 0; activeHud show");
        host.hideHud();
        require(!retailHud.isVisible(), "CHudManager::hide 0x323d69: activeHud hide");

        host.pauseAllSounds();
        require((audio.managerFlags() & 128u) != 0, "SoundManager::pauseAllSounds 0x353349: flags |= 128");
        host.resumeAllSounds();
        require((audio.managerFlags() & 128u) == 0, "SoundManager::resumeAllSounds 0x352dc9: flags &= ~128");
        host.playSound(214, true);
        require(!audio.unknown140(), "SoundManager::playEx 0x352b69: +0x8c = 0 after the call");
        std::string mediaCalls;
        for (const auto &call : media.calls)
            mediaCalls += "[" + call + "]";
        require(media.calls == std::vector<std::string>{"nativeStopAllSounds",
                                                        "playBig 214 " + std::to_string(1.0f) + " loop u140"},
                "SoundManager rows: stopAll, then the +0x8c-bracketed playEx with the caller's loop (got " +
                    mediaCalls + ")");

        camera.setTouchScreenInputs(true);
        host.setCameraTouchScreenInputs(false);
        require(!camera.touchScreenInputsEnabled(), "CameraManager::setTouchScreenInputs 0x331de5: +0x98 = 0");
        host.setCameraTouchScreenInputs(true);
        require(camera.touchScreenInputsEnabled(), "CameraManager::setTouchScreenInputs 0x331de5: +0x98 = 1");

        host.bindWorldOwners(nullptr, nullptr, nullptr);
        const std::vector<std::pair<std::function<void()>, std::string>> unbound{
            {[&] { host.hideHud(); }, "CHudManager::hide 0x323d69"},
            {[&] { host.showHud(); }, "CHudManager::show 0x3235b1"},
            {[&] { host.lockHud(); }, "CHudManager::lock 0x3235e5"},
            {[&] { host.unlockHud(); }, "CHudManager::unlock 0x3235ed"},
            {[&] { host.pauseAllSounds(); }, "SoundManager::pauseAllSounds 0x353349"},
            {[&] { host.resumeAllSounds(); }, "SoundManager::resumeAllSounds 0x352dc9"},
            {[&] { host.playSound(214, false); }, "SoundManager::playEx 0x352b69"},
            {[&] { host.setCameraTouchScreenInputs(false); }, "CameraManager::setTouchScreenInputs 0x331de5"},
        };
        for (const auto &[call, name] : unbound)
            requireThrows(call, {name, "bindWorldOwners"}, "unbound again: " + name);
        require(media.calls.size() == 2, "unbound rows reach no SoundManager");
    }

    // StateMachine::getInstance()->popState 0x2d63f9 on Application +0x40.
    std::vector<std::string> below;
    app.stateMachine()._switchState(new Below(below));
    require(app.stateMachine().isDrawable(), "a state on the application machine");
    host.popApplicationState();
    require(!app.stateMachine().isDrawable() && below == std::vector<std::string>{"dtor"},
            "popApplicationState pops the application machine (the popped state's dtor ran)");

    // pushState<GSFade> 0x346cc1 on the application machine goes through the bound host (not the
    // unbound-RetailApplicationStates refusal): GSFade::ctor 0x2e1b99 runs TouchScreenBase::clear and
    // ScriptManager::pause, then CHudManager::hide, which the production application refuses. The pushed GSFade
    // stays on that machine (_pushState pushed it before its ctor) and its dtor's CHudManager::show would be
    // refused too, so this application is deliberately not destroyed.
    {
        auto pushed = std::make_unique<RetailApplication>(
            RetailApplicationOwners{files, touch, RetailLanguage::english, {480, 320}});
        RecordingScriptManager fadeScripts;
        pushed->bindScriptManager(&fadeScripts);
        std::vector<std::string> fadeBelow;
        pushed->stateMachine()._switchState(new Below(fadeBelow));
        requireThrows([&] { pushed->states().pushFade(); }, {"CHudManager::hide 0x323d69", "production application"},
                      "pushState<GSFade> reaches the bound host");
        require(fadeBelow == std::vector<std::string>{"pause"} && fadeScripts.calls == std::vector<std::string>{"pause"},
                "_pushState paused the state below, then GSFade::ctor ran ScriptManager::pause before CHudManager::hide");
        static_cast<void>(pushed.release());
    }

    std::filesystem::remove_all(root);
    std::filesystem::remove_all(saves);
}

void assetChecks(const std::filesystem::path &assets) {
    const auto saves = freshDirectory("og319_retail_application_saves");
    ResourceFileSystem files(assets, saves);
    Win32TouchInput touch(480, 320);
    for (const auto language : retailLanguagePacks) {
        RetailApplication app(RetailApplicationOwners{files, touch, language, {480, 320}});
        const std::string label = std::string("assets ") + retailLanguageName(language);
        checkInitWin32(app, touch, label.c_str());
        // The same StringManager calls on a separate instance give the same pack, sheets and styles.
        RetailStringManager reference(files);
        reference.loadPack(retailLanguagePack(language));
        reference.switchPack(retailLanguagePack(language));
        reference.loadStyles(retailTextStylesPath);
        require(app.strings().currentPack() == reference.currentPack(), label + ": current pack");
        require(app.strings().isPackSheetLoaded(retailLanguagePack(language), 0) &&
                    !app.strings().isPackSheetLoaded(retailLanguagePack(language), 3),
                label + ": loadPack loaded sheet 0 only");
        require(app.strings().styles().size() == 14, label + ": 14 text styles");
        for (std::size_t i = 0; i < reference.styles().size(); ++i)
            require(app.strings().styles()[i].fontName == reference.styles()[i].fontName &&
                        app.strings().styles()[i].fontSize == reference.styles()[i].fontSize,
                    label + ": text style " + std::to_string(i));
        for (const int id : {0x0000, 0x1000, 0x3000, 0x5001}) {
            const char *a = app.strings().getString(id);
            const char *b = reference.getString(id);
            require((a == nullptr) == (b == nullptr) && (!a || std::string(a) == b),
                    label + ": getString " + std::to_string(id));
        }
    }
    std::filesystem::remove_all(saves);
}

} // namespace

// OG-479: Application::appKeyPressed 0x2d4709 / appKeyReleased 0x2d45ad / ProcessKeyEvent 0x2d40fd.
void keyChecks() {
    struct Host final : RetailApplicationKeyHost {
        std::int32_t kind = 1, depth = 0, addition = 0;
        bool cutscene = false;
        std::vector<std::string> log;
        bool topIsKindOf(std::int32_t k) override { return k == kind; }
        std::int32_t menuDepth() override { return depth; }
        std::int32_t additionMenuDepth() override { return addition; }
        bool inCutscene() override { return cutscene; }
        void postTouch(std::int16_t x, std::int16_t y, bool pressed) override {
            log.push_back(std::string(pressed ? "down " : "up ") + std::to_string(x) + "," + std::to_string(y));
        }
        void mainMenuSetPause() override { log.push_back("SetPause"); }
        void notifyPause() override { log.push_back("nativeNotifyPause"); }
    };
    auto host = std::make_unique<Host>();
    auto keys = std::make_unique<RetailApplicationKeys>(*host);
    const auto press = [&](std::int32_t key) {
        host->log.clear();
        keys->pressed(key);
        keys->released(key);
        return host->log;
    };
    using Log = std::vector<std::string>;
    require(keys->lastPressedKey() == -1, "lastPressedKey starts -1 (Application() 0x2d522a)");
    // GS3DStuff (kind 1): both keys post type 2 (33, 33).
    require(press(82) == Log{"down 33,33", "up 33,33"} && press(4) == Log{"down 33,33", "up 33,33"},
            "GS3DStuff: Menu and Back post the (33, 33) pause touch");
    // GSInGameMenu (kind 16) at its root (getDepth - iAdditionMenuDepth <= 1): Menu type 1, Back type 3.
    host->kind = 16;
    host->depth = 4;
    host->addition = 3;
    require(press(82) == Log{"down 20,313", "up 20,313"} && press(4) == Log{"down 66,240", "up 66,240"},
            "GSInGameMenu root: Menu posts btnBack (20, 313), Back posts (66, 240)");
    // Above its root: Menu nothing, Back type 1.
    host->depth = 5;
    require(press(82).empty() && press(4) == Log{"down 20,313", "up 20,313"},
            "GSInGameMenu submenu: Menu posts nothing, Back posts btnBack");
    // GSMainMenu (kind 18): root -> type 4 (SetPause on the release only), above -> type 1.
    host->kind = 18;
    host->depth = 1;
    host->addition = 0;
    require(press(4) == Log{"SetPause"} && press(82).empty(), "GSMainMenu root: Back pauses on its release");
    host->depth = 2;
    require(press(4) == Log{"down 20,313", "up 20,313"}, "GSMainMenu above its root: Back posts btnBack");
    // GSWeaponShopMenu (23) / GSUpsell (22): type 1; GSSplash (21): nativeNotifyPause on the release only.
    host->kind = 23;
    require(press(4) == Log{"down 20,313", "up 20,313"} && press(82).empty(), "GSWeaponShopMenu: Back posts btnBack");
    host->kind = 22;
    require(press(4) == Log{"down 20,313", "up 20,313"}, "GSUpsell: Back posts btnBack");
    host->kind = 21;
    require(press(4) == Log{"nativeNotifyPause"} && press(82).empty(), "GSSplash: Back's release is nativeNotifyPause");
    // A repeated press is dropped until a release clears lastPressedKey; kind 19 drops the release and keeps it.
    host->kind = 1;
    host->log.clear();
    keys->pressed(4);
    keys->pressed(4);
    require(host->log == Log{"down 33,33"} && keys->lastPressedKey() == 4, "a repeated press is dropped");
    host->kind = 19;
    keys->released(4);
    require(host->log.size() == 1 && keys->lastPressedKey() == 4, "kind 19 drops the release");
    host->kind = 1;
    keys->released(4);
    require(host->log.back() == "up 33,33" && keys->lastPressedKey() == -1, "the release clears lastPressedKey");
    // bIsInCutscene drops both.
    host->cutscene = true;
    require(press(4).empty() && keys->lastPressedKey() == -1, "bIsInCutscene drops the press and the release");
    host->cutscene = false;
    // Other keys post nothing, but a release still clears lastPressedKey.
    require(press(66).empty(), "other keys post nothing");
    // retailStateMachineTop: StateMachine +states.back().
    auto machine = std::make_unique<StateMachine>();
    require(retailStateMachineTop(*machine) == nullptr, "an empty StateMachine has no top");
    struct Kind final : StateBase {
        bool isKindOf(int k) override { return k == 16; }
    };
    auto *pushed = new Kind;
    machine->_pushState(pushed);
    require(retailStateMachineTop(*machine) == pushed && retailStateMachineTop(*machine)->isKindOf(16),
            "retailStateMachineTop answers StateMachine::states.back()");
    machine->popState();
    require(retailStateMachineTop(*machine) == nullptr, "popState empties it again");
}

// OG-724: Application::Pause 0x2d4269 and Application::Resume 0x2d4e89. The push of GSInGameMenu needs the world's owners:
// --focus-pause-smoke-test covers it.
void pauseChecks() {
    const auto root = freshDirectory("og724_retail_application");
    std::ofstream(root / "TextStyles.gmap", std::ios::binary).write("\0\0\0\0", 4);
    const auto saves = freshDirectory("og724_retail_application_saves");
    ResourceFileSystem files(root, saves);
    Win32TouchInput touch(480, 320);
    RetailApplication app(RetailApplicationOwners{files, touch, RetailLanguage::english, {480, 320}});
    requireThrows([&] { app.pause(); }, {"Application::Pause 0x2d4269", "bindPauseOwners"}, "a pause without owners");
    require(!app.paused(), "the refused pause is none");

    using Log = std::vector<std::string>;
    Log log;
    bool loaded = false, music = false;
    std::int32_t missionState = 1;
    std::optional<std::uint32_t> player;
    requireThrows([&] { app.saveOnQuit(); }, {"Application::Quit 0x2d4cd0", "bindPauseOwners"}, "a quit without owners");
    app.bindPauseOwners({[&] { log.push_back("stopAllSounds"); },
                         [&] { log.push_back("isGameLoaded"); return loaded; },
                         [&] { log.push_back("SampleAndSave"); },
                         [&] { log.push_back("getState"); return missionState; },
                         [&] { return player; },
                         [&] { log.push_back("Stop"); },
                         [&] { log.push_back("clock"); },
                         [&] { return music; },
                         [&] { log.push_back("music 29"); }});
    RetailSprite sprite;
    sprite.modules.push_back({0, 0, 0, 64, 64});
    sprite.parts.push_back({0, 0, 0, 0, 0});
    for (int i = 0; i < 512; ++i)
        sprite.frames.push_back({0, 1, "", {}});
    for (std::uint16_t i = 0; i < 128; ++i) {
        sprite.animations.push_back({i, 1, {}, {}});
        sprite.animationFrames.push_back({0, {4, 0, 0, 0, 0, 0, 0}});
    }
    RetailHud chud(sprite);
    app.bindHud(&chud);
    chud.minimap().element.hide();

    struct Sleeper final : StateBase {
        Log &log;
        explicit Sleeper(Log &l) : log(l) {}
        void sleep(const StateMachine *) override { log.push_back("sleep"); }
        void wakeup(const StateMachine *) override { log.push_back("wakeup"); }
    };
    auto *state = new Sleeper(log);
    app.stateMachine()._pushState(state);
    const auto cycle = [&] {
        log.clear();
        app.pause();
        require(app.paused(), "paused");
        const auto once = log;
        app.pause();
        require(log == once, "a second pause does nothing");
        log.push_back("|");
        app.resume();
        require(!app.paused(), "resumed");
        const auto all = log;
        app.resume();
        require(log == all, "a second resume does nothing");
        require(retailStateMachineTop(app.stateMachine()) == state, "the state stays");
        return all;
    };
    log.clear();
    app.resume();
    require(log.empty(), "a resume without a pause does nothing");
    require(cycle() == Log{"stopAllSounds", "sleep", "isGameLoaded", "|", "clock", "wakeup"}, "no game, no menu");
    music = true;
    require(cycle() == Log{"stopAllSounds", "sleep", "isGameLoaded", "|", "clock", "wakeup", "music 29"},
            "GSSplash and GSMainMenu have their music again");
    music = false;
    loaded = true;
    player = 0u;
    require(cycle() == Log{"stopAllSounds", "sleep", "isGameLoaded", "SampleAndSave", "|", "Stop", "clock", "wakeup"},
            "a loaded game is saved, and its player stopped");
    player = 1u;
    require(cycle() == Log{"stopAllSounds", "sleep", "isGameLoaded", "SampleAndSave", "|", "clock", "wakeup"},
            "PlayerTest +0xf0 bit 0: no Stop");
    player = 0u;
    chud.lock();
    chud.minimap().element.show();
    require(cycle() == Log{"stopAllSounds", "sleep", "isGameLoaded", "SampleAndSave", "|", "clock", "wakeup"},
            "a locked HUD: no Stop and no pause menu");
    chud.unlock();
    chud.minimap().element.hide();
    // OG-739: Application::Quit's save: a loaded game, but not in Mission state 4, where a pause saves.
    const auto quit = [&] {
        log.clear();
        app.saveOnQuit();
        return log;
    };
    require(quit() == Log{"isGameLoaded", "getState", "SampleAndSave"}, "closing the window saves a loaded game");
    missionState = 4;
    require(quit() == Log{"isGameLoaded", "getState"}, "Mission state 4: no save");
    require(cycle() == Log{"stopAllSounds", "sleep", "isGameLoaded", "SampleAndSave", "|", "Stop", "clock", "wakeup"},
            "Mission state 4: a pause saves");
    loaded = false;
    require(quit() == Log{"isGameLoaded"}, "no game: no save, and no Mission is read");
    loaded = true;
    missionState = 1;
    // A finger from before the return is gone (TouchScreenBase::clear).
    const HWND window = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 480, 320, nullptr, nullptr,
                                        GetModuleHandleW(nullptr), nullptr); // never shown
    require(window != nullptr, "a window for the finger");
    touch.message(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(400, 200));
    DestroyWindow(window);
    require(touch.getTouchIDList().count == 1, "a finger is down");
    (void)cycle();
    require(touch.getTouchIDList().count == 0, "the finger is gone");
    // MenuManager::isInGameMenu: back to the Map.
    struct Stack final : DepthMenuHost {
        std::vector<std::string> states;
        int32_t depth() override { return int32_t(states.size()); }
        std::string currentStateName() override { return states.back(); }
        void popState() override { states.pop_back(); }
        void refreshCurrentState() override {}
    } menuHost;
    RetailMenuManager manager(menuHost);
    app.bindMenu(&manager, &menuHost);
    menuHost.states = {"Tutorial"};
    (void)cycle();
    require(menuHost.states == Log{"Tutorial"}, "a caption without the pause menu stays");
    menuHost.states = {"Map", "OptionVolumes", "Confirm"};
    manager.mapView = 1;
    (void)cycle();
    require(menuHost.states == Log{"Map"}, "the pages over the Map are gone");
    app.bindMenu(nullptr, nullptr);
    app.stateMachine().popState();
    app.bindHud(nullptr);
}

int wmain(int argc, wchar_t **argv) {
    try {
        unitChecks();
        keyChecks();
        pauseChecks();
        if (argc == 3 && std::wstring(argv[1]) == L"--assets")
            assetChecks(argv[2]);
        else if (argc != 1)
            throw std::runtime_error("usage: retail_application_test [--assets <retail data>]");
        std::cout << "retail_application: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_application: " << error.what() << '\n';
        return 1;
    }
}
