// OG-281: RetailWorldSideMissions (world_host_side_mission_session.h), the world session's SideMissionManager
// state and its production RetailSideMissionHost (K39 + K40) over the session's owners.
//
// The original evidence is tests/world_host_side_mission_session_original.inc (port/build/reviews/OG-281/
// og281_oracle.py over libsanangeles.so): no call site or data word holds SideMissionManager::init / clean /
// update / start / draw (so the session adds no caller), the statics are .bss zero, and the original isInSideMission
// / draw / stop(false) on that zero image (their callees recorded), plus the libc lrand48 stream.
//
// Always: the oracle facts the session's ownership relies on, and RetailSideMissionManager's zero state.
//
// With `--assets <dir>`: the production RetailWorldSession (the rig of tests/world_host_player.cpp: GSLoading to its
// step-5 stop, then the frontier's steps 5..9), and every check below on session.sideMissions():
//   * the manager is the zero image, isInSideMission / draw / stop(false) match the original rows on the session's
//     native owners (MenuManager text slot 15, CHudManager radio button), and no world-load step touches it;
//   * the unbound application rows throw naming their callee (StringManager::getString 0x34bb5d, ScriptManager::
//     pause 0x33d105 / resume 0x33cffd), then route to the bound owners;
//   * the K39 rows resolve the session per call (s_gom and GetPlayer NULL before their step, the step-2 GOM lists and
//     the step-9 Player after), SideMissionManager::init's checkpoint scans over the real level match a native scan;
//   * lrand48 is the application stream, the HUD / AchievementManager rows the session's K11 / K13 parts;
//   * the OG-285b rows: setConfirmMessage / confirmed reach the MenuFX stack, pushFade the session's
//     RetailApplicationStates (unbound here, so each throws naming its owner).
#include "retail_gs3d_orientation.h"
#include "world_host_side_mission_session.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_game_object_manager.h"
#include "retail_hud.h"
#include "retail_level_object_kinds.h"
#include "retail_mission.h"
#include "retail_player_object.h"
#include "retail_save.h"
#include "retail_sprite.h"
#include "retail_text.h"
#include "win32_touch.h"
#include "world_host_ai.h"
#include "world_host_mission.h"
#include "world_host_mission_flow.h"
#include "world_host_player_parts.h"
#include "world_host_wanted.h"
#include "world_session.h"
#include "world_session_strict_hosts.h"
#include "session_test_support.h"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <process.h>
#include <sstream>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_side_mission_session_original.inc"
};
using Log = std::vector<std::string>;

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}
bool mentions(const std::string &text, const char *needle) { return text.find(needle) != std::string::npos; }
Log section(const char *name) {
    Log rows;
    for (const auto &row : oracle)
        if (std::string(row.section) == name)
            rows.push_back(row.line);
    require(!rows.empty(), std::string("oracle section ") + name);
    return rows;
}
// The rows of one `case` of the zero section (up to the next case).
Log zeroCase(const char *name) {
    Log rows;
    bool in = false;
    for (const auto &line : section("zero")) {
        if (line.rfind("case ", 0) == 0) {
            in = line == std::string("case ") + name;
            continue;
        }
        if (in)
            rows.push_back(line);
    }
    require(!rows.empty(), std::string("oracle zero case ") + name);
    return rows;
}
const std::string zeroStatics = "statics s_ambulanceSideMission=0 s_deliverySideMission=0 s_taxiSideMission=0 "
                                "s_currentMission=0 s_step=0 s_nextMissionTimer=0";

// The SideMissionManager statics of a RetailSideMissionManager, in the oracle's vocabulary.
std::string statics(const RetailSideMissionManager &m) {
    const auto pointer = [](const void *p) { return p ? std::string("set") : std::string("0"); };
    return "statics s_ambulanceSideMission=" + pointer(m.ambulance()) + " s_deliverySideMission=" + pointer(m.delivery()) +
           " s_taxiSideMission=" + pointer(m.taxi()) + " s_currentMission=" + pointer(m.currentMission()) +
           " s_step=" + std::to_string(m.currentStep()) + " s_nextMissionTimer=" + std::to_string(m.nextMissionTimer());
}

// ------------------------------------------------------------------ no assets
void oracleFacts() {
    // The original owner: SideMissionManager::init / clean / update / start / draw have no call site and no data
    // word (GOT, vtable, table) in libsanangeles.so; stop / confirm are called only by GSSideMissionMenu::update
    // (0x2e36b4 / 0x2e36f6); pushState<GSSideMissionMenu> is reached only through the GOT slot start loads.
    const auto xref = section("xref");
    for (const char *unreached : {"init 0x347b01 ", "clean 0x347ab1 ", "update 0x347bad ", "start 0x347b69 ",
                                  "draw 0x34783d "}) {
        bool found = false;
        for (const auto &row : xref)
            if (row.rfind(unreached, 0) == 0)
                found = row == std::string(unreached) + "bl 0 [] words 0 []";
        require(found, std::string("oracle: SideMissionManager::") + unreached + "has no caller");
    }
    require(std::find(xref.begin(), xref.end(), "stop 0x3479c5 bl 1 [0x2e36b4] words 0 []") != xref.end() &&
                std::find(xref.begin(), xref.end(), "confirm 0x3477a1 bl 1 [0x2e36f6] words 0 []") != xref.end(),
            "oracle: stop / confirm are GSSideMissionMenu::update's");
    require(std::find(xref.begin(), xref.end(), "pushState<GSSideMissionMenu> 0x347a31 bl 0 [] words 1 [.got:0x4b498c]") !=
                xref.end(),
            "oracle: pushState<GSSideMissionMenu> only through SideMissionManager::start's GOT load");
    // The statics: six .bss words, zero at load.
    const auto image = section("statics");
    require(image.size() == 6, "oracle: six SideMissionManager statics");
    for (const auto &row : image)
        require(mentions(row, " .bss size 4 initial 00000000"), "oracle: " + row);
    // RetailSideMissionManager's construction is that image.
    RetailSideMissionManager manager;
    require(statics(manager) == zeroStatics && zeroCase("isInSideMission").back() == zeroStatics,
            "RetailSideMissionManager() is the .bss zero image: " + statics(manager));
    require(!manager.isInSideMission() && zeroCase("isInSideMission").front() == "returns 0",
            "isInSideMission 0x347815 on the zero image");
    std::cout << "OG-281 oracle facts: " << xref.size() << " xref rows, " << image.size() << " statics\n";
}

// ------------------------------------------------------------------ the session rig (tests/world_host_player.cpp)
// OG-380: the big-sound stops of the session's teardown (as tests/world_host_player.cpp: the Vehicle the step-5
// stop left owned in no list and not in s_spawnPool dies with the loader's manager after `delete playerTest`, and
// its D2's cleanupSounds stops sounds 123 / 106). RetailMediaBackend::stopBig stays strict before the teardown.
bool teardownMedia = false;
std::vector<unsigned> teardownStopBig;
struct RigMedia final : StrictMediaBackend {
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
    void stopAll() override {}
    void stopBig(unsigned id) override {
        if (!teardownMedia)
            StrictMediaBackend::stopBig(id);
        teardownStopBig.push_back(id);
    }
};
// MenuManager's K42 host: only the MissionTimerText field (eText 15) exists, a recorded RenderFX text character;
// every other path finds no field (the world load's texts are not shown).
struct RigMenuHost final : StrictMenuHost {
    char timerField = 0;
    bool timerVisible = false;
    std::string timerText;
    RetailFxRef timer() { return reinterpret_cast<RetailFxRef>(&timerField); }
    RetailFxRef findText(const char *path) override {
        return std::string(path) == retailMenuTextFields[RetailSideMissionManager::missionTimerText] ? timer() : nullptr;
    }
    bool textVisible(RetailFxRef field) override {
        require(field == timer(), "RetailMenuHost::textVisible of an unknown field");
        return timerVisible;
    }
    void setTextVisible(RetailFxRef field, bool visible) override {
        require(field == timer(), "RetailMenuHost::setTextVisible of an unknown field");
        timerVisible = visible;
    }
    void setMenuText(RetailFxRef field, const char *text, bool) override {
        require(field == timer(), "RetailMenuHost::setMenuText of an unknown field");
        timerText = text;
    }
    const char *string(std::int32_t) override { return ""; }
};
std::shared_ptr<RetailActorScene> builtScene(RetailWorldSession &s, RetailActorScene &scene) {
    auto owner = s.gameFactory().owner(scene);
    if (!owner)
        owner = s.carFactory().owner(scene);
    require(owner != nullptr, "Scene without its session factory construction");
    return owner;
}
struct StrictVehicleSceneFiltering final : RetailVehicleSceneTextureFiltering {
    void setMaterialFiltering(RetailActorSceneNode &, bool, bool) override {
        retailWorldSessionReach("K04", "GS3DStuff::SetMaterialFiltering texture filters (K08)");
    }
};
struct RigVehicleHost final : StrictVehicleHost {
    RetailWorldSession *session = nullptr;
    RetailWorldVehicleScene &k08() {
        if (!session)
            throw std::logic_error("RetailVehicleHost used before the session is bound");
        return session->vehicleScene();
    }
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &v, int count, b2Body &body) override {
        if (!session)
            throw std::logic_error("RetailVehicleHost used before the session is bound");
        return session->vehicleAttributes().createPhysicAttributes(v, count, body);
    }
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource) override {
        return k08().constructAnimator(resource);
    }
    const void *animatorTimeline(RetailActorSceneAnimator &animator) override { return k08().animatorTimeline(animator); }
    const void *texture(const std::string &name) override { return k08().texture(name); }
    void *rootRecord(RetailActorScene &scene) override { return k08().rootRecord(scene); }
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &v, RetailActorScene &scene) override {
        return k08().sceneOperations(v, scene);
    }
    RetailScenePoolFactory &gameFactory() override { return k08().gameFactory(); }
    CarSoundCallbacks &carSoundCallbacks() override { return k08().carSoundCallbacks(); }
};
struct RigNpcHost final : StrictNpcHost {
    RetailWorldSession *session = nullptr;
    std::vector<std::unique_ptr<RetailWeapon>> weapons;
    std::unique_ptr<RetailActorAnimationSceneHost> animationScene(RetailNpc &, RetailActorScene &scene) override {
        return std::make_unique<RetailActorAnimationHost>(builtScene(*session, scene), session->graph(),
                                                          session->animation());
    }
    RetailWeapon *createWeapon(std::int32_t) override {
        auto &category = session->tables().category[50];
        if (category == -1)
            category = 4;
        session->loader().manager()->lists().addGameObjectOfType(category);
        CityWeaponMetatype values{};
        values.name = "Fists";
        values.weaponType = 0;
        values.twoHanded = false;
        weapons.push_back(std::make_unique<RetailWeapon>(values));
        return weapons.back().get();
    }
    std::int32_t weaponCategory(RetailWeapon &) override { return session->tables().category[50]; }
};
struct RigCharacterHost final : StrictCharacterHost {
    RetailWorldSession *session = nullptr;
    bool inCinematic() override { return session->host().inCinematic(); }
};
struct RigLoadingScreen final : RetailLoadingScreen {
    FileSystemBase &files;
    std::unique_ptr<RetailLoadingBackground> value;
    explicit RigLoadingScreen(FileSystemBase &f) : files(f) {}
    RetailLoadingBackground *background() override { return value.get(); }
    RetailLoadingBackground &createBackground() override {
        value = retailLoadLoadingBackground(files);
        return *value;
    }
    void beginDraw() override { throw std::logic_error("GSLoading::draw is not run by this test"); }
    void paintFrame(const RetailLoadingBackground &, std::int32_t, std::int32_t, std::int32_t, std::int32_t) override {
        throw std::logic_error("GSLoading::draw is not run by this test");
    }
    void endDraw() override { throw std::logic_error("GSLoading::draw is not run by this test"); }
};
[[noreturn]] void strictAi(const char *what) { retailWorldSessionReach("K21", what); }
struct StrictAiCharacters final : RetailWorldAiCharacterCallees {
    RetailNpcCombatContext combat(RetailNpc &) override { strictAi("NPC combat context (K21 AI binding)"); }
    void show(RetailNpc &) override { strictAi("Character::show 0x2f4659 (K21 AI binding)"); }
    void getOutOfVehicle(RetailNpc &, bool, bool) override { strictAi("Character::getOutOfVehicle 0x2f4ead (K21 AI binding)"); }
};
struct StrictAiSeats final : RetailWorldAiSeats {
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override { strictAi("Vehicle +188 seat (K21 AI binding)"); }
};
struct StrictAiVehicleAttributes final : RetailWorldAiVehicleAttributes {
    RetailHeightController &heightController(RetailVehiclePhysicAttributes &) override {
        strictAi("Vehicle PhysicAttributes height owner (K21 GetNextRandomPos)");
    }
};
struct StrictAiSight final : RetailWorldAiSight {
    bool canSeeLevelObject(RetailLevelObject &, RetailLevelObject &, RetailAiPoint &) override {
        strictAi("LevelObject::canSeeLevelObject 0x317381 (K21 AI binding)");
    }
};
struct SessionAiSound final : RetailWorldAiSound {
    RetailWorldSession *session = nullptr;
    void playCombatSfx(std::int32_t id) override {
        if (!session)
            strictAi("SoundManager::playEx 0x352b69 (NPC::triggerCombatSFX) before the session");
        session->sound().playCombatSfx(id);
    }
};
struct StrictSpawnSeats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override {
        retailWorldSessionReach("K20", "Vehicle of the Player's seat (K22 spawn)");
    }
};
struct StrictHudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { retailWorldSessionReach("K25", "AnimatedButton::switchMode (K11)"); }
    void enableAccelerometer() override { retailWorldSessionReach("K25", "CDrivingHud::show drivingHandler +16 (K11)"); }
    void disableAccelerometer() override { retailWorldSessionReach("K25", "CDrivingControlHandler::disableAccelerometer (K11)"); }
};
struct StrictPlayerRespawn final : RetailPlayerRespawn {
    void respawn() override { retailWorldSessionReach("K04", "PlayerTest::Respawn 0x3049e5 (K28 LoadAndApply)"); }
};

struct Hosts {
    RigVehicleHost vehicle;
    RigCharacterHost character;
    RigNpcHost npc;
    StrictWeaponReloadSound reloadSound;
    StrictExplosionHost explosion;
    StrictAiCharacters aiCharacters;
    StrictAiSeats aiSeats;
    StrictAiVehicleAttributes aiAttributes;
    StrictAiSight aiSight;
    SessionAiSound aiSound;
    StrictVehicleSceneFiltering vehicleSceneFiltering;
    StrictSpawnSeats spawnSeats;
    StrictHudControls hudControls;
    StrictPlayerCombatSource combat;
    StrictControlHost control;
    StrictPlayerRespawn respawn;
    RigMenuHost menuHost;
};

RetailSprite hudSprite(ResourceFileSystem &files) {
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    require(file != nullptr, "huds.bsprite");
    return readRetailSprite(*file);
}
// A fresh save directory: nothing of the user's is read.
// OG-341: removed on every exit path the process can act on (tests/session_test_support.h).
std::filesystem::path freshSaves() { return session_test::freshTestDirectory("og281_world_host_side_mission_session"); }

struct Application {
    // OG-341: the session's device clock (RetailWorldSessionOwners::deviceClock, OG-335), stepped 33 ms per
    // StateMachine::update as tests/world_session.cpp's; before every owner that reads the device timer.
    session_test::SteppedClock clock;
    // OG-400: the device's irr::os::Timer virtual timer (as tests/world_session.cpp), which Application::_Draw's
    // CCustomSceneManager::update(-123456.0f) reads on each drawn load frame.
    RetailVirtualTimer virtualTimer{clock};
    ResourceFileSystem files;
    Hosts hosts;
    StateMachine stateMachine;
    RigLoadingScreen loadingScreen{files};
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
    RetailFailureCutsceneStatics failure;
    RetailIrrlichtRandomizer randomizer;
    RetailRandom48 random;
    // Application +0x44 StringManager (MenuRuntime's in the application).
    RetailStringManager strings{files};
    // OG-380: the EventManager (Application +0x38) and GetPlayer 0x300dc9 (GS3DStuff::playerTest) stay strict for the
    // run (its step-5 stop); the teardown binds them to the session's, as the application does, for
    // GS3DStuff::tearDown's AIManager::getInstance / clean (0x2df424 / 0x2df426).
    bool aiTeardownBound = false;
    RetailWorldAi ai{RetailWorldAiOwners{
        [this]() -> RetailEventManager & {
            if (!aiTeardownBound || !hosts.aiSound.session)
                strictAi("AIManager::getInstance 0x2dbae9 (K22 spawn)");
            return hosts.aiSound.session->host().events();
        },
        [this]() -> RetailPlayerObject * {
            if (!aiTeardownBound || !hosts.aiSound.session)
                strictAi("PlayerTest::GetPlayer (K21)");
            return hosts.aiSound.session->player().get();
        },
        []() -> RetailWantedLevelManager & { strictAi("WantedLevelManager::getInstance (K21)"); },
        []() { strictAi("WantedLevelManager::_processWantedLevel (K21)"); },
        []() -> bool { strictAi("ScriptManager::isInCinematic (K21)"); },
        []() -> RetailGameObjectManager * { strictAi("GameObjectManager::s_gom (K21)"); },
        []() -> RetailLevelObjectTables & { strictAi("LevelObject::s_type (K21)"); },
        []() -> RetailHeightTerrain * { strictAi("PhysicAttributes::s_heightmap (K21)"); },
        []() -> RetailScenePoolTimer & { strictAi("device timer (K21)"); }, random,
        {hosts.aiCharacters, hosts.aiSeats, hosts.spawnSeats,
         []() -> RetailPlayerObjectHost & { strictAi("the Player host (K21)"); }, hosts.aiAttributes, hosts.aiSight,
         hosts.aiSound}}};
    RetailVideoDriverOptions driverOptions;
    RetailVideoDriverState driver{files};
    RetailGS3DOrientation orientation{driver.orientation}; // GS3DStuff's orientation statics (OG-283a)
    std::int32_t targetFrameRate = -1;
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
                                        &clock, nullptr, &virtualTimer, nullptr, &strings};
    }
};

// The level's Checkpoint objects of `metatype` in GameObjectManager list 2, scanned natively (not through the host).
std::vector<RetailSideMissionObject> levelCheckpoints(RetailWorldSession &session, std::int32_t metatype) {
    std::vector<RetailSideMissionObject> out;
    for (auto *entry = session.loader().manager()->lists().first(2); entry; entry = entry->next())
        if (auto *checkpoint = dynamic_cast<RetailCheckpointObject *>(entry))
            if (checkpoint->metatype() == metatype)
                out.push_back(RetailWorldSideMissionWorld::handle(checkpoint));
    return out;
}

// ------------------------------------------------------------------ the session
void retail(const std::filesystem::path &directory) {
    auto &log = RetailWorldSessionReachLog::get();
    log.entries.clear();
    // OG-380: destroyed at the end (the session, then the application).
    auto *app = new Application(directory);
    auto *session = new RetailWorldSession(app->owners());
    auto &h = app->hosts;
    h.vehicle.session = h.npc.session = h.character.session = h.aiSound.session = session;
    auto &missions = session->sideMissions();
    auto &manager = missions.manager();
    auto &host = missions.host();

    // ---- the zero image (SideMissionManager's .bss statics), owned by the session
    require(statics(manager) == zeroStatics && !manager.isInSideMission() && !missions.menuLive(),
            "the session's SideMissionManager is the zero image: " + statics(manager));
    // draw 0x34783d on the zero image: no callee (s_currentMission NULL returns first).
    require(zeroCase("draw") == Log({zeroStatics}), "oracle draw rows");
    manager.draw(host);
    require(statics(manager) == zeroStatics, "SideMissionManager::draw on the zero image changes nothing");

    // ---- lrand48: the application stream (no draw before this one).
    const auto lrand = section("lrand48").front();
    std::ostringstream drawn;
    drawn << host.lrand48();
    drawn << ' ' << app->random.lrand48();
    drawn << ' ' << host.lrand48();
    drawn << ' ' << app->random.lrand48();
    require(drawn.str() == lrand, "lrand48 is the application stream: " + drawn.str() + " vs " + lrand);

    // ---- stop(false) 0x3479c5 on the zero image: MenuManager::setText(15, NULL, NULL), CHudManager::
    // toggleRadioCB(false), s_step = 0, on the session's owners (the application MenuManager, the K11 HUD).
    require(zeroCase("stop false") ==
                Log({"MenuManager::getInstance", "MenuManager::setText menu 15 0x0 0x0", "Application::GetInstance",
                     "CHudManager::toggleRadioCB hud 0", zeroStatics}),
            "oracle stop(false) rows");
    host.setMenuText(RetailSideMissionManager::missionTimerText, std::string("01:02:3"));
    host.toggleRadio(true);
    require(host.menuText(RetailSideMissionManager::missionTimerText) && app->hud.radioButton.animation.animation == 43,
            "the timer text and the radio are set before stop: " + std::to_string(host.menuText(15)) + " " +
                std::to_string(app->hud.radioButton.animation.animation));
    manager.stop(host, false);
    require(app->menu.getText(RetailSideMissionManager::missionTimerText) == nullptr && !h.menuHost.timerVisible &&
                h.menuHost.timerText == "01:02:3" && app->hud.radioButton.animation.animation == 42 &&
                statics(manager) == zeroStatics,
            "stop(false): MenuManager text 15 NULL, radio button anim 42, the zero image");

    // ---- the application rows: unbound, they throw naming the callee; bound, they reach the owner.
    // OG-407 review: the session binds RetailWorldSessionOwners::strings (Application +0x44) itself.
    app->strings.loadPack(0);
    require(app->strings.switchPack(0), "StringManager::switchPack(0)");
    const char *taxiStart = app->strings.getString(0x30e8);
    require(taxiStart && host.getString(0x30e8) == taxiStart,
            "the session binds RetailWorldSessionOwners::strings: getString is Application +0x44 StringManager's");
    missions.bindStrings(nullptr);
    require(mentions(rejection([&] { host.getString(0x30e8); }), "StringManager::getString 0x34bb5d"),
            "getString unbound");
    missions.bindStrings(&app->strings);
    require(host.getString(0x30e8) == taxiStart, "getString is Application +0x44 StringManager's");
    require(mentions(rejection([&] { host.pauseScripts(); }), "unbound host: ScriptManager::pause 0x33d105") &&
                mentions(rejection([&] { host.resumeScripts(); }), "unbound host: ScriptManager::resume 0x33cffd"),
            "ScriptManager::pause / resume before bindScriptManager");
    RetailScriptManager scriptManager;
    RetailWorldScriptManagerInstanceBinding instance(scriptManager, session->scriptManagerHost(),
                                                     session->missionManagerHost());
    session->bindScriptManager(&instance);
    host.pauseScripts();
    require(scriptManager.isPaused(), "pauseScripts is the bound ScriptManager::pause (+0x4c = 1)");
    host.resumeScripts();
    require(!scriptManager.isPaused(), "resumeScripts is the bound ScriptManager::resume (+0x4c = 0)");
    session->bindScriptManager(nullptr);

    // ---- the K11 / K13 parts
    host.hideHud();
    require(!app->hud.isVisible(), "hideHud is the session's CHudManager::hide");
    host.showHud();
    require(app->hud.isVisible(), "showHud is the session's CHudManager::show");
    auto &achievements = session->achievementState();
    const auto taxi = achievements.stat(46), cash8 = achievements.stat(8);
    host.recordTaxiSideMission();
    host.recordMissionCash(250);
    require(achievements.stat(46) == taxi + 1 && achievements.stat(8) == cash8 + 250,
            "AchievementManager rows are the session's K13 state");
    // ---- ScriptManager / Mission and the K39 owners before the load
    require(mentions(rejection([&] { host.missionState(); }), "Mission::getState 0x335c99 on a NULL"),
            "missionState before ScriptManager::loadMissions");
    require(mentions(rejection([&] { host.gameObjects(2); }), "GameObjectManager::GetFirst 0x314ff5"),
            "gameObjects before GS3DStuff::load step 2");
    require(mentions(rejection([&] { host.playerVehicle(); }), "PlayerTest::getVehicle"),
            "playerVehicle before step 9: " + rejection([&] { host.playerVehicle(); }));
    require(mentions(rejection([&] { host.freezeRunningScripts(); }), "ScriptManager::freezeRunningScripts"),
            "freezeRunningScripts before step 9");
    // ---- the OG-285b rows: the Confirm state over the MenuManager's MenuFX stack (this rig's MenuManager host
    // has none) and pushState<GSFade>, the session's RetailApplicationStates (no RetailGSMenusHost bound)
    require(mentions(rejection([&] { host.setConfirmMessage(0x30e8); }), "RetailMenuHost::menuFXStack") &&
                mentions(rejection([&] { host.confirmed(); }), "RetailMenuHost::menuFXStack") &&
                mentions(rejection([&] { host.pushFade(); }), "StateMachine::pushState<GSFade> 0x346cc1") &&
                mentions(rejection([&] { host.pushFade(); }), "RetailApplicationStates::bindMenus"),
            "setConfirmMessage / confirmed reach the MenuFX stack, pushFade the session's application states");

    // ---- the world load: GSLoading to its stop, then the frontier's steps 5..9 (tests/world_host_player.cpp).
    std::string stop;
    try {
        session->enterLoading();
        // OG-341: one 33 ms frame of the stepped device clock per StateMachine::update.
        // OG-400 review: appRun's os::Timer::tick 0x1e0a00 precedes each Application::Update (OG-358, as
        // ApplicationWorld::update and tests/world_session.cpp), so each drawn frame's scene update reads its time.
        const auto frame = [&] {
            session->virtualTimer().tick();
            return session->update(33.0);
        };
        for (std::int32_t updates = 0; updates < 40 && !frame(); ++updates, app->clock.now += 33) {
            log.step = session->loading().step();
            // OG-400: Application::_Draw's CCustomSceneManager::update(-123456.0f, false) (0x2d5048) on each drawn
            // frame: its root walks store the step-3 city lights' +0x24, which load step 4's compile drawAll reads.
            session->boundary().updateScene(-123456.0f, false, session->virtualTimer());
        }
    } catch (const std::exception &e) {
        stop = e.what();
    }
    require(session->loading().step() == 5 && stop == "K21 AIManager::getInstance 0x2dbae9 (K22 spawn)",
            "GSLoading stops at step 5's K21 AIManager (K22 spawn pool): " + stop);
    // OG-400 review: the drawn load frames' CCustomSceneManager::update stored the ticked virtual time (+0x380).
    require(session->boundary().sceneManager().time() > 0.0f,
            "OG-400 review: the load frames' scene updates read the ticked device timer (+0x380 > 0)");
    auto &f = session->frontier();
    try {
        f.createAllSpawnInstances(*session->loader().manager());
    } catch (const std::exception &) {
        // SpawnPoint::CreateAllSpawnInstances reaches other clusters' spawn hosts (tests/world_session.cpp).
    }
    f.setCameraFarValue(9000.0f);
    f.createNeighborTris("./santa_monica_heightmap.bdae");
    f.loadArrays("./nav_mesh_arrays.bin");
    require(f.createPlayer(session->physics().world()) == 254 && session->player(), "step 9: PlayerTest");
    // No world-load step reached SideMissionManager (retail has no caller).
    require(statics(manager) == zeroStatics, "the world load leaves SideMissionManager untouched");
    // LoadArrays filled the session's MATERIAL_TYPE_* table the manager is bound to (the retail file's sidewalk 0,
    // the .data image's 1).
    require(session->materialTypes().sidewalk() == 0 && retailPhysicMaterialTypeDefaults().sidewalk() == 1,
            "LoadArrays: MATERIAL_TYPE_SIDEWALK of nav_mesh_arrays.bin");

    // ---- the K39 rows over the loaded world
    const auto hospitals = levelCheckpoints(*session, 24), shops = levelCheckpoints(*session, 22);
    require(!hospitals.empty() && !shops.empty(), "the retail level has hospital (24) and shop (22) checkpoints");
    require(host.playerVehicle() == 0, "GetPlayer()->getVehicle(): the step-9 Player is on foot");
    // ScriptManager::freezeRunningScripts / unlockFrozenScripts read GetPlayer() +0x1ac, then loop over the loaded
    // Script table (none before step 11's loadScript).
    host.freezeRunningScripts();
    host.unlockFrozenScripts();
    // SideMissionManager::init 0x347b01 (never called by retail; here to run the K39 scans over the real level):
    // AmbulanceSideMission() / DeliverySideMission() collect list 2's checkpoints of metatype 24 / 22.
    manager.init(host);
    require(manager.ambulance() && manager.delivery() && manager.taxi() && !manager.currentMission() &&
                manager.currentStep() == 0,
            "SideMissionManager::init: three missions, s_currentMission NULL, s_step 0");
    require(manager.ambulance()->hospitals() == hospitals && manager.delivery()->shops() == shops,
            "the K39 scans (GetFirst(2), s_type, GetMetatype) match the native list-2 scan");
    std::cout << "OG-281 session: " << hospitals.size() << " hospital and " << shops.size()
              << " shop checkpoints; load stop at step 5 (" << stop << "), frontier to step 9\n";
    // initMission 0x347961 with the Player on foot: no current mission (SideMissionManager::update step 0).
    manager.update(host, 16);
    require(!manager.currentMission() && manager.currentStep() == 0, "update step 0 with the Player on foot");
    manager.clean();
    require(statics(manager) == zeroStatics, "SideMissionManager::clean back to the zero image");
    require(!missions.menuLive(), "no GSSideMissionMenu was pushed");
    // OG-380: Application::Quit 0x2d4cd1 over the partially loaded world (~RetailWorldSession: the popState loop,
    // then GS3DStuff::tearDown 0x2df419's steps), then the application.
    app->aiTeardownBound = true;
    teardownMedia = true;
    delete session;
    h.vehicle.session = h.npc.session = h.character.session = h.aiSound.session = nullptr;
    delete app;
    require(teardownStopBig == std::vector<unsigned>{123, 106},
            "OG-380: only the interrupted spawn's Vehicle D2 (cleanupSounds, NULL driver == NULL GetPlayer) stops "
            "123 / 106");
    std::cout << "OG-380: the partially loaded session and its application destroyed\n";
}
} // namespace

int main(int argc, char **argv) {
    // OG-341: the uncaught-exception report and the save-directory removal on every exit path.
    session_test::installTestCleanup();
    try {
        oracleFacts();
        if (argc >= 3 && std::string(argv[1]) == "--assets")
            retail(argv[2]);
        std::cout << "world_host_side_mission_session: ok\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "world_host_side_mission_session: " << error.what() << '\n';
        return 1;
    }
}
