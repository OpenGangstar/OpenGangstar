// OG-186 (cluster K01): RetailWorldSession, the production world session (world_session.h).
//
// Always: the native K01 owners that need no assets (CCommonGLDriver::setOption, the device clock,
// the CGameFactory / CCarFactory construction contract, the blockers).
//
// With `--assets <dir>`: RetailWorldSession is constructed over the retail data and GSLoading::update
// runs until the load stops. Every K01 method runs on its production owner. The methods of OTHER
// clusters are test hosts only (tests/world_session_strict_hosts.h, generated from
// host_inventory.json): each one records its reach and throws, except the ones the section "test rig
// answers" below answers with the value the existing world-load rig (tests/retail_world_load.cpp)
// gives. The run reports the steps that completed, the first other-cluster method reached and where
// the load stopped.
#include "world_session.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_actor_deformation.h"
#include "win32_touch.h"
#include "retail_hud.h"
#include "world_host_achievements.h"
#include "world_host_hud.h"
#include "world_host_player_parts.h"
#include "world_host_vehicle_physics.h"
#include "world_host_wanted.h"
#include "world_session_strict_hosts.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {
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

// ------------------------------------------------------------------ no assets
struct EmptyFiles final : FileSystemBase {
    const char *getRootPath() const override { return ""; }
    const char *getResourcesPath() const override { return ""; }
    const char *getSaveFilesPath() const override { return ""; }
    void closeFile(IFileStream *&file) override {
        delete file;
        file = nullptr;
    }
    IFileStream *openFile(const char *) override { return nullptr; }
    IFileStream *openResource(const char *) override { return nullptr; }
    IFileStream *openSavefile(const char *) override { return nullptr; }
};

void synthetic() {
    // CNullDriver ctor 0x2c19a5 stores 0x12 at +0x100; CCommonGLDriver::setOption 0x2c5a51 /
    // CNullDriver::setOption 0x2bf775.
    RetailVideoDriverOptions driver;
    require(driver.options() == 0x12, "CNullDriver options start at 0x12");
    driver.setOption(128, true); // step 1
    require(driver.options() == 0x92, "setOption(128, true) sets bit 0x80");
    driver.setOption(16, false); // step 7 before the sky box
    require(driver.options() == 0x82, "setOption(16, false) clears bit 0x10");
    driver.setOption(16, true);
    require(driver.options() == 0x92, "setOption(16, true) sets bit 0x10");
    driver.setOption(3, true); // a nonzero low nibble clears bits 0..3 first
    require(driver.options() == 0x93, "setOption(3, true): options & ~0xf | 3");
    driver.setOption(4, true);
    require(driver.options() == 0x94, "setOption(4, true) replaces the low nibble");
    driver.setOption(4, false);
    require(driver.options() == 0x90, "setOption(4, false) clears it");
    const auto gl = rejection([&] { driver.setOption(128, false); });
    require(gl.find("0x2c5a6c") != std::string::npos && driver.options() == 0x10,
            "setOption(0x80, false): the null-driver clear, then the unported GL branch throws");

    // The device clock: unsigned milliseconds of one steady epoch, never decreasing.
    RetailDeviceTimer timer;
    const auto first = timer.getRealTime();
    const auto second = timer.getRealTime();
    require(second >= first && first < 1000, "The device timer counts from its own epoch");

    // CGameFactory / CCarFactory.
    EmptyFiles files;
    RetailColladaAnimatorDatabase animators(files);
    RetailVehicleSceneBindings bindings(animators);
    RetailColladaSceneFactory game(files, RetailColladaSceneFactory::Kind::gameFactory);
    require(!rejection([&] { RetailColladaSceneFactory car(files, RetailColladaSceneFactory::Kind::carFactory); })
                 .empty(),
            "CCarFactory requires the vehicle scene bindings");
    require(!rejection([&] { game.constructScene(""); }).empty(), "constructScene of an empty name is refused");
    require(!rejection([&] { game.constructScene("./missing.bdae"); }).empty(),
            "constructScene of a missing resource throws (never a fabricated scene)");
    const auto node = rejection([&] { game.constructNode("./a.bdae", "b-node"); });
    require(node.find("0x2971c9") != std::string::npos, "constructNode is the reported blocker");
    std::cout << "K01 synthetic checks passed\n";
}

// ------------------------------------------------------------------ test rig answers
// Other-cluster methods answered as the existing rig answers them (tests/retail_world_load.cpp).
// Nothing here is production code.
#define RIG(cluster, name) retailWorldSessionRigAnswer(cluster, name)

struct RigMedia final : StrictMediaBackend {
    // NullMedia of the session rig.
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
};

RetailSprite minimapSprite() { // the rig's KindsHost minimap sprite
    RetailSprite sprite;
    sprite.modules.push_back({0, 0, 0, 64, 64});
    sprite.parts.push_back({0, 0, 0, 0, 0});
    for (int i = 0; i < 23; ++i)
        sprite.frames.push_back({0, 1, "", {}});
    return sprite;
}

// The loading screen's MenuFX: RenderFX::Find of the txtLoading field finds nothing, so
// MenuManager::setText returns at its `!textFields[slot]` test (retail_menu.cpp 0x2e51fd).
struct RigMenuHost final : StrictMenuHost {
    RetailFxRef findText(const char *) override {
        RIG("K42", "RetailMenuHost::findText");
        return nullptr;
    }
};

// The live construction owner of a scene the session's CGameFactory or CCarFactory built.
std::shared_ptr<RetailActorScene> builtScene(RetailWorldSession &s, RetailActorScene &scene) {
    auto owner = s.gameFactory().owner(scene);
    if (!owner)
        owner = s.carFactory().owner(scene);
    require(owner != nullptr, "Scene without its session factory construction");
    return owner;
}

// The rig's VehicleHost load answers (OG-157 setupSceneNode / loadExplosion / Init*Sounds). The three
// OG-169 rows go to the session's RetailVehicleSceneBindings; the scene operations are the
// existing RetailActorAnimationHost over the session's graph and animation globals, as the rig's
// SceneOps; textures are opaque tokens, as the rig's labels.
struct RigCarSounds final : CarSoundCallbacks {
    bool isSoundPlaying(int, int) override { retailWorldSessionReach("K12", "CarSoundCallbacks::isSoundPlaying"); }
    int play(int, bool, float, float) override { retailWorldSessionReach("K12", "CarSoundCallbacks::play"); }
    void stop(int, int) override { retailWorldSessionReach("K12", "CarSoundCallbacks::stop"); }
    void setPitch(int, int, float) override { retailWorldSessionReach("K12", "CarSoundCallbacks::setPitch"); }
    void setVolume(int, int, float) override { retailWorldSessionReach("K12", "CarSoundCallbacks::setVolume"); }
};
struct RigVehicleHost final : StrictVehicleHost {
    RetailWorldSession *session = nullptr;
    RigCarSounds sounds;
    std::deque<int> tokens;
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource) override {
        RIG("K08", "RetailVehicleHost::constructAnimator");
        return session->vehicleSceneBindings().constructAnimator(resource);
    }
    const void *animatorTimeline(RetailActorSceneAnimator &animator) override {
        RIG("K08", "RetailVehicleHost::animatorTimeline");
        return session->vehicleSceneBindings().animatorTimeline(animator);
    }
    const void *texture(const std::string &) override {
        RIG("K08", "RetailVehicleHost::texture");
        tokens.push_back(0);
        return &tokens.back();
    }
    void *rootRecord(RetailActorScene &scene) override {
        RIG("K08", "RetailVehicleHost::rootRecord");
        return session->vehicleSceneBindings().rootRecord(scene);
    }
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &, RetailActorScene &scene) override {
        RIG("K08", "RetailVehicleHost::sceneOperations");
        return std::make_unique<RetailActorAnimationHost>(builtScene(*session, scene), session->graph(),
                                                          session->animation());
    }
    RetailScenePoolFactory &gameFactory() override {
        RIG("K08", "RetailVehicleHost::gameFactory");
        return session->gameFactory();
    }
    CarSoundCallbacks &carSoundCallbacks() override {
        RIG("K08", "RetailVehicleHost::carSoundCallbacks");
        return sounds;
    }
};

// The rig's NpcHost load answers: the scene operations, and NPC::init's WeaponManager::createWeapon(0)
// configured as og145_world.py (a Fists weapon of metatype 50, its first-load s_type[50] = 4 and
// AddGameObjectOfType).
struct RigNpcHost final : StrictNpcHost {
    RetailWorldSession *session = nullptr;
    std::vector<std::unique_ptr<RetailWeapon>> weapons;
    std::unique_ptr<RetailActorAnimationSceneHost> animationScene(RetailNpc &, RetailActorScene &scene) override {
        RIG("K17", "RetailNpcHost::animationScene");
        return std::make_unique<RetailActorAnimationHost>(builtScene(*session, scene), session->graph(),
                                                          session->animation());
    }
    RetailWeapon *createWeapon(std::int32_t) override {
        RIG("K17", "RetailNpcHost::createWeapon");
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
    std::int32_t weaponCategory(RetailWeapon &) override {
        RIG("K17", "RetailNpcHost::weaponCategory");
        return session->tables().category[50];
    }
};

struct RigCharacterHost final : StrictCharacterHost {
    RetailWorldSession *session = nullptr;
    bool inCinematic() override { // ScriptManager::isInCinematic: the session's ScriptManager
        RIG("K17", "RetailCharacterHost::inCinematic");
        return session->host().inCinematic();
    }
};

// The rig's KindsHost load answers: the MiniMap (the application's), WantedLevelManager::getInstance
// (the session's) and the Item pool setup (recorded only, as the rig).
struct RigKindsHost final : StrictLevelObjectKindsHost {
    RetailWorldSession *session = nullptr;
    RetailMiniMap *map = nullptr;
    RetailMiniMap *minimap() override {
        RIG("K27", "RetailLevelObjectKindsHost::minimap");
        return map;
    }
    std::int32_t wantedLevel() override {
        RIG("K27", "RetailLevelObjectKindsHost::wantedLevel");
        return session->host().wantedInstance().level;
    }
    void setupItemSceneNode(RetailItem &, int, RetailActorScene &, int, void **) override {
        RIG("K27", "RetailLevelObjectKindsHost::setupItemSceneNode");
    }
};

// OG-201: the K22 host is the session's (world_host_spawn.h); its other-cluster callees are strict.
// OG-197: its K09 callees are the production RetailWorldVehiclePhysics (Application below); the K45
// controller behind a Vehicle's PhysicAttributes is strict.
struct StrictVehicleAttributes final : RetailVehicleAttributeControllers {
    RetailHeightController &heightController(RetailVehiclePhysicAttributes &) override {
        retailWorldSessionReach("K45", "Vehicle PhysicAttributes height owner (K09 spawn)");
    }
};
struct StrictSpawnAi final : RetailSpawnAiBindings {
    RetailAiManager &manager() override { retailWorldSessionReach("K21", "AIManager::getInstance 0x2dbae9 (K22 spawn)"); }
    RetailAiNpc &npc(RetailLevelObject &) override { retailWorldSessionReach("K21", "RetailAiNpc view (K22 spawn)"); }
    RetailAiVehicle &vehicle(RetailLevelObject &) override {
        retailWorldSessionReach("K21", "RetailAiVehicle view (K22 spawn)");
    }
};
struct StrictSpawnSeats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override {
        retailWorldSessionReach("K20", "Vehicle of the Player's seat (K22 spawn)");
    }
};

// OG-219: the K32 wanted host is production (RetailWorldWantedHost, world_host_wanted.h) over the
// application RetailHud's K11 RetailWorldHud; the HUD's Player read / control objects and the tutorial
// owners (K38 / K42) are strict.
struct StrictHudPlayer final : RetailWorldHudPlayer {
    std::optional<std::int32_t> vehicleMetatype() override {
        retailWorldSessionReach("K11", "RetailWorldHudPlayer::vehicleMetatype");
    }
};
struct StrictHudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { retailWorldSessionReach("K11", "RetailWorldHudControls::analogStickMode"); }
    void enableAccelerometer() override { retailWorldSessionReach("K11", "RetailWorldHudControls::enableAccelerometer"); }
    void disableAccelerometer() override { retailWorldSessionReach("K11", "RetailWorldHudControls::disableAccelerometer"); }
};
struct StrictWantedTutorial final : RetailWorldWantedTutorial {
    void setTutorialIds(std::int32_t, std::int32_t) override {
        retailWorldSessionReach("K38", "RetailWorldWantedTutorial::setTutorialIds");
    }
    void pushBlockingTutorial() override { retailWorldSessionReach("K38", "RetailWorldWantedTutorial::pushBlockingTutorial"); }
};
RetailSprite hudsSprite(ResourceFileSystem &files) { // CHudManager's huds.bsprite
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file)
        throw std::runtime_error("Missing huds.bsprite");
    return readRetailSprite(*file);
}

struct Hosts {
    StrictLevelObjectTargetHost targets;
    StrictLevelObjectHighlightHost highlights;
    RigVehicleHost vehicle;
    RigCharacterHost character;
    RigNpcHost npc;
    StrictWeaponReloadSound reloadSound;
    RigKindsHost kinds;
    StrictWeaponHost weapon;
    StrictWeaponManagerHost weaponManager;
    StrictExplosionHost explosion;
    StrictRocketObjectHost rocket;
    StrictVehicleAttributes vehicleAttributes; // K45
    StrictSpawnAi spawnAi;
    StrictSpawnSeats spawnSeats;
    StrictContactHost contact;
    // The K04 Player host is the session's production RetailWorldPlayerHost (OG-190); its other-cluster
    // parts are strict.
    StrictPlayerFramePart frame;
    StrictPlayerVehiclePart vehiclePart;
    StrictPlayerScriptPart script;
    StrictPlayerHudPart hud;
    StrictPlayerSoundPart sound;
    StrictPlayerCombatSource combat;
    StrictControlHost control;
    // K02 (OG-191): the session's boundary is production; its other-cluster callees are strict.
    StrictScriptGameWorld scriptGameWorld; // K28
    StrictMissionHost missionHost;         // K30
    RigMenuHost menuHost;
};

// ------------------------------------------------------------------ retail run
struct Application {
    ResourceFileSystem files;
    Hosts hosts;
    RetailAudio audio;
    RetailCameraManager camera;
    RetailMainMenuState mainMenu;
    RetailMaterialRendererRegistry materialRenderers;
    std::shared_ptr<RetailMaterialRenderer> gameSwfRenderer;
    std::shared_ptr<RetailMaterialRenderer> applicationMaterialRenderer = retailCreateApplicationMaterialRenderer();
    RetailMenuManager menu{hosts.menuHost};
    Win32TouchInput touch{480, 320};
    RetailSprite sprite = minimapSprite();
    RetailTargetMarker marker;
    RetailMiniMap minimap{sprite, marker};
    RetailIrrlichtRandomizer randomizer;
    RetailRandom48 random;
    // OG-197 (K09): the session's spawn callees; the session owners it reads are resolved per call.
    RetailWorldSession *session = nullptr;
    RetailWorldSession &requireSession() {
        if (!session)
            throw std::logic_error("RetailWorldVehiclePhysics reached before the session exists");
        return *session;
    }
    RetailWorldVehiclePhysics vehiclePhysics{RetailWorldVehiclePhysicsOwners{
        hosts.spawnAi, hosts.spawnSeats, hosts.vehicleAttributes,
        [this]() -> RetailEventManager & { return requireSession().host().events(); },
        [this]() { return requireSession().host().trailManager(); }, random,
        [this]() { return requireSession().player().get(); },
        [this]() -> RetailScenePoolTimer & { return requireSession().timer(); }}};
    RetailVideoDriverOptions driverOptions; // the video driver's option word (CNullDriver ctor 0x12)
    RetailVideoDriverState driver{files};   // the video driver's textures, fog, orientation (K02)
    std::int32_t targetFrameRate = -1;      // Application +0x58 (unset until step 1)
    // AchievementManager (K13 RetailWorldAchievements over the retail catalogue) and the Map singleton.
    RetailAchievementState achievementState{readRetailAchievements(files)};
    RetailWorldAchievements achievements{achievementState};
    RetailMapState map;
    // K11 (the application CHudManager) and K32 (OG-219): the session's wanted world.
    RetailSprite hudSprite = hudsSprite(files);
    RetailHud hud{hudSprite};
    bool hudCutscene = false;
    StrictHudPlayer hudPlayer;
    StrictHudControls hudControls;
    RetailWorldHud worldHud{hud, hudCutscene, hudPlayer, hudControls};
    RetailWorldWantedSessionBinding wantedSession{[this]() -> RetailWorldSession & { return requireSession(); }};
    StrictWantedTutorial wantedTutorial;
    RetailWorldWantedHost wantedWorld{RetailWorldWantedOwners{wantedSession, worldHud, achievements, wantedTutorial, {}}};
    explicit Application(const std::filesystem::path &directory)
        : files(directory), audio(readRetailSoundIndex(files), std::make_unique<RigMedia>()) {
        // Application::Init: createMaterialRenderers and the GameSWF render handler (OG-168).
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
                                        &minimap,
                                        randomizer,
                                        random,
                                        hosts.targets,
                                        hosts.highlights,
                                        hosts.vehicle,
                                        hosts.character,
                                        hosts.npc,
                                        hosts.reloadSound,
                                        hosts.kinds,
                                        hosts.weapon,
                                        hosts.weaponManager,
                                        hosts.explosion,
                                        hosts.rocket,
                                        {vehiclePhysics, vehiclePhysics, hosts.spawnAi, hosts.spawnSeats},
                                        hosts.contact,
                                        [](RetailPhysicsOwnerState &, b2Shape &) {
                                            retailWorldSessionReach("none",
                                                                    "PhysicAttributes::SetCurrentJumpShape (no actor "
                                                                    "jump controller)");
                                        },
                                        RetailWorldPlayerParts{hosts.frame, hosts.vehiclePart, hosts.script, hosts.hud,
                                                               hosts.sound},
                                        hosts.combat,
                                        achievements,
                                        map,
                                        hosts.control,
                                        driver,
                                        hosts.scriptGameWorld,
                                        hosts.missionHost,
                                        wantedWorld};
    }
};

void retail(const std::filesystem::path &directory) {
    auto &log = RetailWorldSessionReachLog::get();
    log.entries.clear();
    // Leaked on purpose: destroying a partially loaded world reaches the K08 / K17 teardown host
    // methods (HOST_INVENTORY.md "Minimum world-load set": 15 teardown methods), which are other
    // clusters' and are not answered here.
    auto *app = new Application(directory);
    auto *session = new RetailWorldSession(app->owners());
    app->session = session;
    auto &h = app->hosts;
    h.vehicle.session = h.npc.session = h.character.session = h.kinds.session = session;
    h.kinds.map = &app->minimap;
    std::int32_t updates = 0, lastCompleted = -1;
    bool switched = false;
    std::string stop;
    try {
        while (!switched && updates < 40) {
            const auto before = session->loading().step();
            log.step = before;
            switched = session->update();
            ++updates;
            if (before <= 13)
                lastCompleted = before;
        }
    } catch (const std::exception &e) {
        stop = e.what();
    }
    const auto &loading = session->loading();
    std::ostringstream report;
    report << "updates=" << updates << " step=" << loading.step() << " percent=" << loading.percent()
           << " completed=" << (lastCompleted < 0 ? std::string("none") : "0.." + std::to_string(lastCompleted));
    std::cout << "world session: " << report.str() << '\n';
    if (!log.entries.empty()) {
        const auto &first = log.entries.front();
        std::cout << "first other-cluster method: " << first.cluster << ' ' << first.method << " (step " << first.step
                  << (first.answered ? ", rig answer" : ", strict") << ")\n";
    } else {
        std::cout << "first other-cluster method: none\n";
    }
    std::cout << "other-cluster reaches: " << log.entries.size() << '\n';
    // Every distinct other-cluster method, in first-reach order, with its first step and count.
    std::vector<std::string> order;
    std::map<std::string, std::pair<std::int32_t, std::size_t>> seen;
    for (const auto &entry : log.entries) {
        const auto key = entry.cluster + ' ' + entry.method + (entry.answered ? "" : " (strict)");
        auto [it, inserted] = seen.try_emplace(key, entry.step, 0);
        if (inserted)
            order.push_back(key);
        ++it->second.second;
    }
    for (const auto &key : order)
        std::cout << "  reach step " << seen[key].first << " x" << seen[key].second << " " << key << '\n';
    std::cout << "stop: " << (stop.empty() ? std::string("none") : stop) << '\n';

    // K01 state of every step that completed.
    // The retail load stops inside step 5's CreateAllSpawnInstances at the first non-Character pool
    // object's vt+0x80 clean: the session's K22 host (OG-201) released its name and calls the K09
    // Vehicle::clean 0x310dcd (OG-197, RetailWorldVehiclePhysics), whose first statement is
    // AIManager::getInstance()->removeAI(this) 0x340671 over the strict K21 AIManager; update these
    // expectations when it falls.
    require(lastCompleted == 4 && loading.step() == 5 && stop == "K21 AIManager::getInstance 0x2dbae9 (K22 spawn)",
            "The world session stops at step 5's K21 AIManager::getInstance (K09 Vehicle::clean, K22 spawn pool) "
            "after steps 0..4: " + stop);
    require(!log.entries.empty() && log.entries.front().method == "RetailMenuHost::findText" &&
                log.entries.front().step == 0,
            "The first other-cluster method is GSLoading's MenuManager::setText (RenderFX::Find, K42)");
    require(session->loadingText() == "78%", "The last loading text is sprintf(\"%i%%\", 78)");
    // Step 1.
    require(session->driverOptions().options() == 0x92, "Step 1: IVideoDriver::setOption(128, true)");
    require(session->targetFrameRate() == 100 && app->targetFrameRate == 100, "Step 1: Application +0x58 = 100");
    // Step 2: the manager and its owners.
    require(session->loader().manager() && session->spawnPoints() && session->weaponObjects() &&
                session->creators().spawnPoints() == session->spawnPoints(),
            "Step 2: GameObjectManager::Setup and the manager owners bound before step 3");
    // Steps 3 / 4.
    const auto *city = session->city();
    require(city && session->visualParts() == city->districts.size() && session->visibilityWorld() &&
                session->batchGrid() && session->octTree() && session->octTree()->nodeCount() > 0,
            "Steps 3 / 4: every city part's loadCityVisual, then the city build");
    std::cout << "steps 3/4: " << session->visualParts() << " city parts, "
              << session->visibilityWorld()->roots.roots.size() << " OctTreeAABB roots, " << session->octTree()->nodeCount()
              << " tree nodes, " << session->batchGrid()->batches().size() << " compiled batches, "
              << session->pools().poolCount() << " scene pools\n";
    std::cout << "loading text '" << session->loadingText() << "'\n";

    // The K01 methods of the steps GSLoading did not reach, called directly on the frontier in
    // original order over the partially loaded world: each one either completes on its native
    // owner, stops at an other-cluster host method, or stops at a reported blocker.
    auto &f = session->frontier();
    const auto direct = [&](const char *name, auto body) {
        const auto before = log.entries.size();
        std::string result = "ok";
        try {
            body();
        } catch (const RetailOtherClusterReached &e) {
            result = std::string("stops at other-cluster ") + e.what();
        } catch (const std::exception &e) {
            result = std::string("stops: ") + e.what();
        }
        std::cout << "direct " << name << ": " << result;
        if (log.entries.size() > before)
            std::cout << " (first other-cluster reach " << log.entries[before].cluster << ' '
                      << log.entries[before].method << ')';
        std::cout << '\n';
        return result == "ok";
    };
    log.step = -2; // direct calls
    auto &manager = *session->loader().manager();
    direct("createAllSpawnInstances", [&] { f.createAllSpawnInstances(manager); });
    require(direct("setCameraFarValue", [&] { f.setCameraFarValue(9000.0f); }) && app->camera.node.farValue == 9000.0f,
            "Step 5: CameraManager camera setFarValue(9000)");
    require(direct("createNeighborTris", [&] { f.createNeighborTris("./santa_monica_heightmap.bdae"); }) &&
                session->heightmapScene() && session->heightmapScene()->meshes.size() == 1,
            "Step 6: CreateNeighborTris retains the one heightmap mesh");
    require(direct("loadArrays", [&] { f.loadArrays("./nav_mesh_arrays.bin"); }) && session->terrain() &&
                session->navigation().buffers.size() == session->heightmapScene()->meshes.front().buffers.size(),
            "Step 6: LoadArrays builds the navigation and the terrain context");
    // LoadArrays 0x319ed5: the eight MATERIAL_TYPE_* words from the retail file, read by every consumer.
    const auto &types = session->materialTypes();
    std::cout << "  MATERIAL_TYPE road..deathWater =";
    for (const auto value : types.value)
        std::cout << ' ' << value;
    std::cout << '\n';
    require(types.value == std::array<std::int32_t, 8>{1, 0, 5, 2, 4, 3, 6, 7} &&
                session->characterGlobals().materialTypes == &types && session->npcGlobals().materialTypes == &types &&
                session->playerGlobals().materialTypes == &types,
            "Step 6: MATERIAL_TYPE_* = the retail navigation words, borrowed by Character, NPC and Player");
    require(&f.contactListener() == static_cast<b2ContactListener *>(&session->contactListener()) &&
                &f.contactFilter() == static_cast<b2ContactFilter *>(&session->contactFilter()),
            "Step 6: InitWorld's ContactListener / ContactFilter are the session's");
    require(direct("allocateVisibilityArrays", [&] { f.allocateVisibilityArrays(); }) && session->visibilityPass(),
            "Step 6: the visibility arrays over the step-4 tree");
    // Step 7 (RetailSessionHost::createSkyBox with the rig Boundary): setOption(16, false), the sky
    // box, setOption(16, true) at 0x2e001e, both on the driver option word.
    require(direct("createSkyBox (step 7)", [&] { session->host().createSkyBox("./backgroundTex.tga"); }) &&
                session->host().skyBox() && session->driverOptions().options() == 0x92,
            "Step 7: the driver option word is 0x92 after the sky box");
    // K02 (OG-191): step 7 on the production boundary: the sky texture from the driver's texture
    // manager, the step-4 sun node from the decoded city parts, the root child.
    auto &boundary = session->boundary();
    const auto &textures = app->driver.textures;
    {
        const auto *sky = boundary.skyBoxNode() ? boundary.skyBoxNode()->sky : nullptr;
        const auto *skyTexture = textures.texture(session->host().skyBoxTexture());
        const auto *sunTexture = sky ? textures.texture(sky->sun().material().textures[0]) : nullptr;
        const auto *sun = boundary.sunNode();
        std::cout << "K02 step 7: sky texture " << (skyTexture ? skyTexture->name : std::string("NULL")) << ' '
                  << (skyTexture ? skyTexture->image.width : 0) << 'x' << (skyTexture ? skyTexture->image.height : 0)
                  << ", sky-box sun texture " << (sunTexture ? sunTexture->name : std::string("NULL")) << ", sun node "
                  << (sun ? sun->name : std::string("none")) << " at (" << (sun ? sun->translation[0] : 0.f) << ", "
                  << (sun ? sun->translation[1] : 0.f) << ", " << (sun ? sun->translation[2] : 0.f) << ")\n";
        require(sky == &*session->host().skyBox() && skyTexture && skyTexture->name == "backgroundTex.tga" &&
                    sunTexture && sunTexture->name == "add-sun.tga" && sun && sun->translation[0] == -70649.f &&
                    std::abs(sun->translation[1] + 88895.8f) < 0.05f && std::abs(sun->translation[2] - 7196.5f) < 0.05f,
                "K02 step 7: the sky box over getTexture(./backgroundTex.tga) and the city's sun_dummy-node");
        require(boundary.skyBoxNode()->relative == retailSkyBoxRelative() && boundary.rootChildren().size() == 1 &&
                    boundary.rootChildren()[0].first == RetailSessionRootChild::skyBox,
                "K02 step 7: root addChild, setRotation(quaternion::set(-pi/2, 0, 0))");
    }
    // Step 8.
    require(direct("createSunGlow (step 8)", [&] { session->host().createSunGlow("./add-glow.tga"); }) &&
                boundary.sunGlowNode().created && boundary.sunGlowNode().cameraChild &&
                boundary.sunGlowNode().glow == &*session->host().sunGlow() &&
                textures.texture(session->host().sunGlow()->billboard.material().textures[0]) &&
                textures.texture(session->host().sunGlow()->billboard.material().textures[0])->name == "add-glow.tga" &&
                boundary.rootChildren().size() == 1,
            "K02 step 8: the sun glow billboard over add-glow.tga, the active camera's child");
    require(f.hasMinimap(), "Step 9: CHudManager +0x88 is the application MiniMap");
    // Step 9: the real PlayerTest(b2World*) (OG-158) with the rig's StepNineHost answers.
    std::uint8_t playerType = 0;
    require(direct("createPlayer", [&] { playerType = f.createPlayer(session->physics().world()); }) &&
                session->player() && playerType == 254 && session->tables().category[254] == 8,
            "Step 9: PlayerTest objectType 254, s_type[254] = 8");
    // K02 (OG-191) over the Player: PlayerTest::GetPlayer() +428, then step 12 on the production boundary.
    std::cout << "K02: PlayerTest::GetPlayer() +428 = " << boundary.playerContext() << '\n';
    require(boundary.playerContext() == session->playerContext(),
            "K02: PlayerTest::GetPlayer() +428 is the session's context word");
    const bool bullets = direct("createBulletManager (step 12)", [&] { session->host().createBulletManager(); });
    std::cout << "K02 step 12: " << boundary.bulletImpacts().size() << " beretta_flash impact scenes, "
              << app->driver.textures.size() << " driver textures\n";
    require(direct("createTrailManager (step 12)", [&] { session->host().createTrailManager(); }) &&
                boundary.trailMeshes().size() == 4 && boundary.trailMeshes()[0].name == "TrailMesh" &&
                boundary.trailMeshes()[0].material.type == 25 &&
                boundary.trailMeshes()[0].trail == &session->host().trailManager()->trail(0),
            "K02 step 12: Trail::CreateMeshSceneNode for each of TrailMgr::Init(4, ...)'s trails");
    require(direct("setFog (step 12)", [&] { session->host().setFog(); }) && app->driver.fog.set &&
                app->driver.fog.linear && app->driver.fog.glMode == RetailVideoDriverFog::glLinear &&
                app->driver.fog.color == 0xffffdaa0u && app->driver.fog.start == session->host().fog()->start,
            "K02 step 12: CCommonGLDriver::setFog over retailSessionFog");
    std::cout << "K02 step 12: fog linear " << app->driver.fog.glStart << ".." << app->driver.fog.glEnd << " GL color ("
              << app->driver.fog.glColor[0] << ", " << app->driver.fog.glColor[1] << ", " << app->driver.fog.glColor[2]
              << ", " << app->driver.fog.glColor[3] << ")\n";
    require(direct("setOrientation (step 12)", [&] { session->host().setOrientation(); }) &&
                app->driver.orientation.orientation3D == 0 && app->driver.orientation.ortho == 0,
            "K02 step 12: setOrientation3D(0), setOrthoOrientation(0)");
    // Step 11's boundary callees: loadScript's opcode-4 setState reads playerContext; its
    // loadGame(!continuing) reaches the K28 script game world (the boundary's dependency).
    direct("loadMissions (step 11)", [&] { session->host().loadMissions("Missions.gmap"); });
    {
        const auto before = log.entries.size();
        require(!direct("loadScript (step 11)", [&] { session->host().loadScript("allscripts.gmap", false); }) &&
                    log.entries.size() > before && log.entries.back().cluster == "K28",
                "K02 step 11: loadScript runs on the boundary's playerContext and stops at its K28 dependency");
    }
    // Step 13: SoundManager::allocBuffers decodes no retail sound (no 0x100000 entry).
    require(direct("allocSoundBuffers (step 13)", [&] { session->host().allocSoundBuffers(); }),
            "K02 step 13: allocBuffers reaches no decodePreloadSound on the retail data");
    if (bullets) {
        // A frame of the BulletTraceManager over the boundary's host: PlayBulletTrace's lrand48, the
        // OnAnimate impact statements, render's recorded draw.
        auto &manager = const_cast<RetailBulletTraceManager &>(*boundary.bulletManager());
        require(&manager == session->host().bulletManager() && boundary.bulletImpacts().size() == 8 &&
                    !boundary.bulletImpacts()[0]->root().visible(),
                "K02 step 12: BulletTraceManager's eight hidden impact scenes, the root child");
        manager.playBulletTrace({0, 0, 0}, {0, 1000, 0}, false, {0, 0, 1});
        manager.render();
        const auto draws = boundary.takeBulletTraceDraws();
        require(draws.size() == 1 && draws[0].vertexCount == 3 && draws[0].primitiveCount == 1 &&
                    draws[0].material.type == 13,
                "K02 frame: BulletTraceManager::render's recorded draw");
        for (int frame = 0; frame < 8 && manager.active(); ++frame)
            require(direct("BulletTraceManager::onAnimate", [&] { manager.onAnimate(); }),
                    "K02 frame: BulletTraceManager::OnAnimate over the impact scenes");
        require(manager.active() == 0 && boundary.bulletImpacts()[0]->root().visible(),
                "K02 frame: OnAnimate shows impact 0 at the trace's end");
        std::cout << "K02 frame: impact 0 at (" << boundary.bulletImpacts()[0]->root().position()[0] << ", "
                  << boundary.bulletImpacts()[0]->root().position()[1] << ", "
                  << boundary.bulletImpacts()[0]->root().position()[2] << ")\n";
    }
    const auto stopsAt = [&](const char *name, const char *cluster, const char *method, auto body) {
        const auto before = log.entries.size();
        require(!direct(name, body) && log.entries.size() > before && log.entries.back().cluster == cluster &&
                    log.entries.back().method == method && !log.entries.back().answered,
                std::string("Step 9 ") + name + " stops at " + cluster + " " + method);
    };
    // WeaponManager::init 0x3312cd creates the context weapons: Weapon::Load's AchievementManager word.
    stopsAt("initWeaponManager", "K13", "RetailWeaponHost::recordWeapon", [&] { f.initWeaponManager(); });
    require(direct("setWeaponManagerPlayer", [&] { f.setWeaponManagerPlayer(); }), "Step 9: WeaponManager::setPlayer");
    require(direct("followPlayerOnMinimap", [&] { f.followPlayerOnMinimap(); }) &&
                session->minimapFollowed() == session->player().get(),
            "Step 9: MiniMap +0x44 = the Player");
    // OG-190: the production K04 Player host runs switchContext's freezeRunningScripts /
    // unlockFrozenScripts (no Script table before loadScript) and WantedLevelManager::resetWantedLevel,
    // whose WantedMeter calls go through the K02 boundary (production, OG-191) to its K32 wanted world
    // (production, OG-219: the application RetailHud's WantedMeter +80 = 0 and +76 = 0).
    app->hud.wanted.timer = 1;
    app->hud.wanted.wantedLevel = 2;
    stopsAt("switchPlayerContext0", "K11", "RetailPlayerHudPart::weaponHud", [&] { f.switchPlayerContext0(); });
    require(app->hud.wanted.timer == 0 && app->hud.wanted.wantedLevel == 0 &&
                session->host().wanted().level() == 0,
            "K32: resetWantedLevel's WantedMeter::resetTimer / setWantedLevel(0) on the application WantedMeter");
    // Step 10 over the objects loaded so far (category 15 Items; no retail level object is a Weapon).
    std::size_t items = 0, tracked = 0, weaponsSeen = 0;
    const auto trackedBefore = app->minimap.tracked.size();
    for (std::int32_t list = 0; list < 3; ++list)
        for (auto *entry = manager.lists().first(list); entry; entry = entry->next()) {
            auto &object = dynamic_cast<RetailLevelObject &>(*entry);
            const auto category = session->tables().category[object.cachedMetatype()];
            if (category == 15) {
                ++items;
                if (f.itemValue88(object) == 3 && f.hasMinimap()) {
                    f.registerForMapTracking(object, false);
                    ++tracked;
                }
            } else if (category == 4) {
                ++weaponsSeen;
            }
        }
    std::cout << "direct step 10 over the loaded objects: " << items << " Items, " << tracked
              << " itemType-3 registrations (MiniMap " << trackedBefore << " -> " << app->minimap.tracked.size()
              << "), " << weaponsSeen << " Weapons\n";
    require(items == 92 && tracked == 52 && app->minimap.tracked.size() == trackedBefore + 52,
            "Step 10: Item +88 and MiniMap::registerForMapTracking over the loaded Items");
    require(!direct("enterGame", [&] { session->loadingHost().enterGame(); }), "GSLoading: enterGame is the blocker");
    (void)app;
}
} // namespace

int main(int argc, char **argv) {
    std::set_terminate([] {
        try {
            if (auto e = std::current_exception())
                std::rethrow_exception(e);
            std::cerr << "terminate without exception\n";
        } catch (const std::exception &error) {
            std::cerr << "terminate: " << error.what() << '\n';
        }
        std::_Exit(3);
    });
    try {
        synthetic();
        if (argc >= 3 && std::string(argv[1]) == "--assets")
            retail(argv[2]);
        std::cout << "World session checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
