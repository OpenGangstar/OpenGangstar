// OG-190 (cluster K04): the production Player host (world_host_player.h).
//
// Always: the sky block of PlayerTest::switchContext 0x301a75 (retailSwitchContextSky) on a
// CustomSkyBoxSceneNode.
//
// With `--assets <dir>`: the production RetailWorldSession over the retail data, GSLoading to its
// stop and the step-6..9 frontier calls in original order (as tests/world_session.cpp), then the
// REAL RetailPlayerObject::switchContext over the session's production RetailWorldPlayerHost:
// Context0 (load step 9), Context1 (jail) and Context0 again (the stored-scene branch). The
// other-cluster callees are test rig answers recorded in reach order (OG-239: the CHudManager calls
// go to the session's production K11 RetailWorldHud and are checked on the application RetailHud's
// state; AchievementManager is the session's K13 part); the check is the original
// switchContext call sequence (0x301a75, disassembled: freezeRunningScripts, unlockFrozenScripts,
// WantedLevelManager::resetWantedLevel, [constructScene, bindAnimation, SetMaterialFlag x3,
// SetMaterialFiltering(false, true), SetColor x4, SetCulling(2), CleanNode, addChild], the
// Box2DUserInfo rebind, setAnimation(165), Character::resetCollisions, CHudManager::switchWeapon(0),
// showCash(context == 0), the sky block, Map::setMap(context == 1), retroEffect(context == 1))
// and the state each K04 body leaves on its native owner.
#include "world_host_player.h"
#include "retail_gs3d_orientation.h"

#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_actor_physics.h"
#include "win32_touch.h"
#include "IFileStream.h"
#include "retail_save.h"
#include "retail_loading_screen.h"
#include "retail_sprite.h"
#include "world_host_achievements.h"
#include "world_host_ai.h"
#include "world_host_hud.h"
#include "world_host_mission.h"
#include "world_host_player_parts.h"
#include "world_host_wanted.h"
#include "world_session.h"
#include "world_session_strict_hosts.h"
#include "session_test_support.h"

#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <process.h>
#include <sstream>
#include <string>
#include <vector>

namespace {
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

// ------------------------------------------------------------------ no assets
void synthetic() {
    // CustomSkyBoxSceneNode ctor 0x2f96e9 over texture 0x100: switchContext's sky block.
    RetailSkyTextureState state;
    RetailSkyBox sky(0x100, state, 0x200, {0.f, 0.f, 0.f});
    const auto built = sky.colors();
    require(sky.material().textures[0] == 0x100, "The sky ctor's material texture is its texture");
    // Context0 with the loaded texture already set: the compare fails, nothing changes.
    require(!retailSwitchContextSky(sky, 0x100, false) && sky.colors() == built && sky.material().textures[0] == 0x100,
            "Context0 with the texture already set leaves the sky as built");
    // Context1: texture NULL, setSkyColor(true).
    require(retailSwitchContextSky(sky, 0x100, true) && sky.material().textures[0] == 0,
            "Context1 sets the sky texture NULL");
    RetailSkyTextureState reference;
    RetailSkyBox jail(0x100, reference, 0x200, {0.f, 0.f, 0.f});
    jail.setSkyColor(true);
    require(sky.colors() == jail.colors() && sky.colors()[0] == 0xff37525fu, "Context1 runs setSkyColor(true)");
    require(!retailSwitchContextSky(sky, 0x100, true), "Context1 twice: the texture is already NULL");
    // Back to Context0: the loaded texture and setSkyColor(false).
    require(retailSwitchContextSky(sky, 0x100, false) && sky.material().textures[0] == 0x100 &&
                sky.colors()[0] == 0x96ffeb32u,
            "Context0 restores the loaded texture and runs setSkyColor(false)");
    std::cout << "K04 synthetic checks passed\n";
}

// ------------------------------------------------------------------ test rig answers
#define RIG(cluster, name) retailWorldSessionRigAnswer(cluster, name)

// OG-380: the big-sound stops of the session's teardown (RetailMediaBackend::stopBig stays strict before it).
// The step-5 stop interrupts SpawnPoint::CreateAllSpawnInstances inside a pooled Vehicle's setup, so that Vehicle
// is owned by the GameObjectManager but in no list and not in s_spawnPool: GameObjectManager::Clear (0x2df432) and
// ClearAllSpawnInstances (0x2df4d4) leave it, and it dies with the loader's manager after `delete playerTest`. Its
// D2's cleanupSounds matches its NULL driver with the NULL GetPlayer() and stops sounds 123 / 106
// (SoundManager::stopSound). The original never interrupts the spawn, so a teardown there never reaches it.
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

struct RigMenuHost final : StrictMenuHost {
    RetailFxRef findText(const char *) override { return nullptr; }
    // OG-249: GSLoading::ctor's MenuManager::setText(7, 0x5000) reads StringManager::getString first; the
    // text is not shown (findText finds no field).
    const char *string(std::int32_t) override { return ""; }
};

std::shared_ptr<RetailActorScene> builtScene(RetailWorldSession &s, RetailActorScene &scene) {
    auto owner = s.gameFactory().owner(scene);
    if (!owner)
        owner = s.carFactory().owner(scene);
    require(owner != nullptr, "Scene without its session factory construction");
    return owner;
}

// OG-193: the session's K08 RetailWorldVehicleScene answers the K08 rows; its K12 callees (the CarSounds
// callbacks object stored at load, SoundManager::stop, the radio pair) are the session's RetailWorldSound
// over the application's RetailAudio (OG-199).
struct StrictVehicleSceneFiltering final : RetailVehicleSceneTextureFiltering {
    void setMaterialFiltering(RetailActorSceneNode &, bool, bool) override {
        retailWorldSessionReach("K04", "GS3DStuff::SetMaterialFiltering texture filters (K08)");
    }
};
// OG-280: the K08 RetailVehicleHost facade and the K17 RetailNpcHost / RetailCharacterHost are the
// session's own (VehicleHost, RetailWorldNpcHost).

// OG-210: the K14 hosts (Weapon.cpp / WeaponManager.cpp's callees) are the session's production
// RetailWorldWeaponHost / RetailWorldWeaponManagerHost / RetailWorldPlayerWeaponHost; their K12 SoundManager
// is the session's RetailWorldSound (OG-199).

// OG-219 / OG-239: the K32 wanted world (the K02 boundary's RetailWantedHost) is the session's
// production RetailWorldWantedHost over its K11 RetailWorldHud (the application RetailHud's +164
// WantedMeter, checked below); OG-280b: its tutorial owner (K38 / K42) and the K30 Mission's K33 targets are
// the session's (RetailWorldSessionTutorial, RetailWorldSessionMissionTargets).

// OG-201 / OG-239: the K22 host and its K09 callees are the session's; their other-cluster callees are strict.
// OG-196: the K45 controller behind a Vehicle's PhysicAttributes is the session's RetailWorldVehicleAttributes.
// K21 (OG-209): the session's RetailWorldAi with every owner strict: its first getInstance (the
// EventManager read) is the K21 reach this test stops at, as before OG-209's composition.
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
// OG-199: the K21 owner's K12 callee is the session's RetailWorldSound (resolved per call).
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

// CHudManager as switchContext reaches it (K11) is the session's production RetailWorldHud over the
// application RetailHud (OG-239); its HUD-transition control objects (K25) are strict.
struct StrictHudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { retailWorldSessionReach("K25", "AnimatedButton::switchMode (K11)"); }
    void enableAccelerometer() override { retailWorldSessionReach("K25", "CDrivingHud::show drivingHandler +16 (K11)"); }
    void disableAccelerometer() override { retailWorldSessionReach("K25", "CDrivingControlHandler::disableAccelerometer (K11)"); }
};
// K28's PlayerTest::Respawn (K04, unported).
struct StrictPlayerRespawn final : RetailPlayerRespawn {
    void respawn() override { retailWorldSessionReach("K04", "PlayerTest::Respawn 0x3049e5 (K28 LoadAndApply)"); }
};

// The Player's own observable callee notes (RetailPlayerObserver) in the same reach log.
struct PlayerNotes final {
    void operator()(std::string_view callee) const { RIG("native", std::string(callee).c_str()); }
};

struct Hosts {
    StrictWeaponReloadSound reloadSound;
    StrictExplosionHost explosion;
    StrictAiCharacters aiCharacters;           // K17
    StrictAiSeats aiSeats;                     // K20
    StrictAiVehicleAttributes aiAttributes;    // K45
    StrictAiSight aiSight;                     // K10
    SessionAiSound aiSound;                    // K12: the session's RetailWorldSound (OG-199)
    StrictVehicleSceneFiltering vehicleSceneFiltering; // K04 (K08)
    StrictSpawnSeats spawnSeats;
    StrictHudControls hudControls;
    StrictPlayerCombatSource combat;
    // K28 (the session's since OG-239): its other-cluster callee (its K14 callees are the session's, OG-210).
    StrictPlayerRespawn respawn;          // K04
    // K02 (OG-191): the session's boundary is production; its other-cluster callees.
    // K30 (OG-217): the session's RetailWorldMissionHost is production (its K41 save source and K31 Reward are the
    // session's since OG-254, its K33 targets since OG-280b).
    RigMenuHost menuHost;
};

// CHudManager's sprite (huds.bsprite, as the application loads it).
RetailSprite hudSprite(ResourceFileSystem &files) {
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    require(file != nullptr, "huds.bsprite");
    return readRetailSprite(*file);
}

// A fresh save directory (SaveGame::GetDefaultFilename of the K28 world reads nothing of the user's).
// OG-341: removed on every exit path the process can act on (tests/session_test_support.h).
std::filesystem::path freshSaves() { return session_test::freshTestDirectory("og239_world_host_player"); }

struct Application {
    // OG-341: the session's device clock (RetailWorldSessionOwners::deviceClock, OG-335), stepped 33 ms per
    // StateMachine::update as tests/world_session.cpp's; before every owner that reads the device timer.
    session_test::SteppedClock clock;
    // OG-400: the device's irr::os::Timer virtual timer (as tests/world_session.cpp), which Application::_Draw's
    // CCustomSceneManager::update(-123456.0f) reads on each drawn load frame.
    RetailVirtualTimer virtualTimer{clock};
    ResourceFileSystem files;
    Hosts hosts;
    // OG-249: the application StateMachine (Application +0x40). OG-311: GSLoading's screen is the
    // application's production RetailApplicationLoadingScreen (m_background over ./splash.bsprite / ./splash.bmp).
    StateMachine stateMachine;
    // OG-284b: ASprite::s_global_color / s_global_transform as the static initialiser leaves them (this
    // fixture runs no Application::Init; RetailApplication::spriteGlobals is the production owner).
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
    // CHudManager (Application::Init) over huds.bsprite: its MiniMap and Map; bIsInCutscene.
    RetailSprite hudSprites = hudSprite(files);
    RetailHud hud{hudSprites};
    bool inCutscene = false;
    RetailFailureCutsceneStatics failure;
    RetailIrrlichtRandomizer randomizer;
    RetailRandom48 random;
    // K21 (OG-209): the AIManager owner over strict accessors (the first getInstance stops at K21).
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
    RetailVideoDriverState driver{files}; // the video driver's textures, fog, orientation (K02)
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
                                        &clock, nullptr, &virtualTimer};
    }
};

// The other-cluster methods reached since `from`, in order.
std::vector<std::string> reachedSince(std::size_t from) {
    std::vector<std::string> out;
    const auto &entries = RetailWorldSessionReachLog::get().entries;
    for (std::size_t i = from; i < entries.size(); ++i)
        out.push_back(entries[i].cluster + " " + entries[i].method + (entries[i].answered ? "" : " (strict)"));
    return out;
}

std::string joined(const std::vector<std::string> &lines) {
    std::string out;
    for (const auto &line : lines)
        out += "    " + line + "\n";
    return out;
}

// Every node of the scene's root subtree (getChildren recursion), root first.
void subtree(const RetailActorSceneNode &node, std::vector<const RetailActorSceneNode *> &out) {
    out.push_back(&node);
    for (const auto *child : node.children())
        subtree(*child, out);
}

// The K04 state after a switchContext(context) to a context scene.
void checkContextScene(RetailWorldSession &session, RetailPlayerObject &player, const RetailActorScene &scene,
                       const char *label) {
    auto &k04 = *session.playerContextHost();
    require(player.sceneNode() == &scene, std::string(label) + ": the Player's sceneNode (+0x14) is the context scene");
    // SetCulling(sceneNode, 2) on every node of the root subtree.
    std::vector<const RetailActorSceneNode *> nodes;
    subtree(scene.root(), nodes);
    for (const auto *node : nodes)
        require(node->automaticCulling() == 2, std::string(label) + ": SetCulling(2) reached node '" + node->uid() + "'");
    // SetMaterialFiltering(sceneNode, false, true): every layer-0 texture of the subtree.
    std::size_t textures = 0;
    for (const auto *node : nodes)
        for (std::size_t i = 0; i < node->materialCount(); ++i) {
            const auto &name = node->materialOwner(i)->current().texture;
            if (name.empty())
                continue;
            const auto f = k04.textureFilter(name);
            require(f.filter24 == 1 && f.filter25 == 1 && f.lodBias == -3.0f && f.dirty == 0xffu,
                    std::string(label) + ": trilinear filtering of texture " + name);
            ++textures;
        }
    require(textures > 0, std::string(label) + ": the context scene has textured materials");
    // Box2DUserInfo(this, FindAMesh(sceneNode)): the body's live node is the scene's FindAMesh node.
    auto &actor = player.characterPhysics()->actor();
    const auto *data = actor.metadata();
    require(data && actor.body()->GetUserData() == data && data->owner == &actor.ownerState() && data->liveNode &&
                data->liveOwner && !data->nodeBounds && !data->jumpSurface && data->heightsCm == std::array<float, 4>{},
            std::string(label) + ": the body user data is the rebound Box2DUserInfo");
    const auto *binding = dynamic_cast<const RetailActorCollisionBinding *>(data->liveNode.get());
    require(binding != nullptr, std::string(label) + ": the live node read is the actor collision binding");
    std::cout << "  " << label << ": " << nodes.size() << " nodes culled (2), " << textures
              << " textured materials (LOD bias -3), FindAMesh '" << scene.root().findMesh()->uid() << "'\n";
}

// RetailWorldPlayerHud (the production K11 RetailPlayerHudPart) against RetailWorldHud driven directly:
// the same CHudManager calls leave the same flag words.
struct HudPlayer final : RetailWorldHudPlayer {
    std::optional<std::int32_t> vehicleMetatype() override { return std::nullopt; }
};
struct HudControls final : RetailWorldHudControls {
    std::vector<std::int32_t> calls;
    void analogStickMode(std::int32_t mode) override { calls.push_back(mode); }
    void enableAccelerometer() override { calls.push_back(-2); }
    void disableAccelerometer() override { calls.push_back(-1); }
};
void hudAdapter(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory);
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    require(file != nullptr, "huds.bsprite");
    const auto sprite = readRetailSprite(*file);
    RetailHud directHud(sprite), adaptedHud(sprite);
    bool directCutscene = false, adaptedCutscene = false;
    HudPlayer directPlayer, adaptedPlayer;
    HudControls directControls, adaptedControls;
    RetailWorldHud direct(directHud, directCutscene, directPlayer, directControls);
    RetailWorldHud adapted(adaptedHud, adaptedCutscene, adaptedPlayer, adaptedControls);
    RetailWorldPlayerHud part(adapted);
    require(&part.weaponHud() == static_cast<RetailWeaponHud *>(&adapted), "weaponHud() is the CHudManager itself");
    const auto same = [&](const char *step) {
        require(directHud.activeFlags() == adaptedHud.activeFlags() &&
                    directHud.walkingFlags() == adaptedHud.walkingFlags() &&
                    directHud.drivingFlags() == adaptedHud.drivingFlags() &&
                    directHud.retroEffectElement.isVisible() == adaptedHud.retroEffectElement.isVisible() &&
                    direct.isNearShop() == part.isNearShop() && directControls.calls == adaptedControls.calls,
                std::string("RetailWorldPlayerHud ") + step);
    };
    direct.walking();
    part.walking();
    same("walking");
    direct.nearShop();
    part.nearShop();
    same("nearShop");
    direct.showCash(true);
    part.showCash(true);
    same("showCash(1)");
    direct.retroEffect(true);
    part.retroEffect(true);
    same("retroEffect(1)");
    direct.notNearShop();
    part.notNearShop();
    same("notNearShop");
    direct.showCash(false);
    part.showCash(false);
    direct.retroEffect(false);
    part.retroEffect(false);
    same("showCash(0) / retroEffect(0)");
    // switchWeapon() reads the WeaponManager the application binds (bindWeaponManager): unbound, both throw.
    std::string directError, adaptedError;
    try {
        direct.switchWeapon();
    } catch (const std::exception &e) {
        directError = e.what();
    }
    try {
        part.switchWeapon();
    } catch (const std::exception &e) {
        adaptedError = e.what();
    }
    require(!directError.empty() && directError == adaptedError, "switchWeapon() before bindWeaponManager");
    std::cout << "K11 RetailWorldPlayerHud adapter matches RetailWorldHud\n";
}

void retail(const std::filesystem::path &directory) {
    auto &log = RetailWorldSessionReachLog::get();
    log.entries.clear();
    // OG-380: destroyed at the end (the session, then the application).
    auto *app = new Application(directory);
    auto *session = new RetailWorldSession(app->owners());
    auto &h = app->hosts;
    h.aiSound.session = session;
    std::string stop;
    try {
        session->enterLoading(); // OG-249: switchState<GSLoading> on the application StateMachine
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
            "GSLoading stops at step 5's K09 Vehicle::clean K21 AIManager (K22 spawn pool, as tests/world_session.cpp): " +
                stop);
    // OG-400 review: the drawn load frames' CCustomSceneManager::update stored the ticked virtual time (+0x380).
    require(session->boundary().sceneManager().time() > 0.0f,
            "OG-400 review: the load frames' scene updates read the ticked device timer (+0x380 > 0)");
    // Steps 5..9 on the frontier, in original order.
    log.step = -2;
    auto &f = session->frontier();
    auto &manager = *session->loader().manager();
    try {
        f.createAllSpawnInstances(manager);
    } catch (const std::exception &) {
        // SpawnPoint::CreateAllSpawnInstances reaches other clusters' spawn hosts; the Player does
        // not depend on it (tests/world_session.cpp reports it).
    }
    f.setCameraFarValue(9000.0f);
    f.createNeighborTris("./santa_monica_heightmap.bdae");
    f.loadArrays("./nav_mesh_arrays.bin");
    f.allocateVisibilityArrays();
    session->host().createSkyBox("./backgroundTex.tga");
    const auto loadedSky = session->host().skyBoxTexture();
    const auto builtColors = session->host().skyBox()->colors();

    // ---- step 9: PlayerTest(b2World*) over the production Player host
    auto before = log.entries.size();
    require(f.createPlayer(session->physics().world()) == 254 && session->player() && session->playerHost(),
            "Step 9: PlayerTest(b2World*) with the production RetailWorldPlayerHost");
    auto &player = *session->player();
    std::cout << "createPlayer other-cluster reaches:\n" << joined(reachedSince(before));
    auto *physics = dynamic_cast<RetailWorldPlayerPhysics *>(player.characterPhysics());
    require(physics != nullptr && &physics->actor().physicsWorld() == &session->physics().world() &&
                physics->actor().heightController().state(0).triangle.buffer == UINT16_MAX,
            "PlayerTest ctor: new PhysicAttributes(1, 0) is the production RetailWorldPlayerPhysics");
    require(player.context() == -1 && session->playerContext() == -1, "PlayerTest ctor: context word -1");
    require(session->lock().current() != nullptr, "PlayerTest ctor: _SetTarget(0) reached Lock::getInstance");
    // WeaponManager::init 0x3312cd (the session's K14 hosts, OG-210) adds the Beretta's muzzle flash under
    // flash_dummy_gun-node (the OG-244 nested edge), loads every weapon of both contexts (OG-246: the
    // CGameFactory roots carry their animator; OG-247: the RPG's constructNode 0x2971c9 subtree); the
    // context-0 Fists are the weapon switchWeapon(0) reads.
    try {
        f.initWeaponManager();
    } catch (const std::exception &e) {
        std::cout << "initWeaponManager stops: " << e.what() << '\n';
    }
    try {
        f.setWeaponManagerPlayer();
    } catch (const std::exception &e) {
        std::cout << "setWeaponManagerPlayer stops: " << e.what() << '\n';
    }
    f.followPlayerOnMinimap();
    PlayerNotes notes;
    player.setObserver(notes);
    // The CHudManager state switchContext(0) writes (OG-239: the session's RetailWorldHud over the
    // application RetailHud): AnimatedButton::setWeaponAnim, Ammo::setWeapon, showCash(1), retroEffect(0).
    auto &hud = app->hud;
    const auto cashBit = [&] { return (hud.activeFlags() >> 15) & 1u; };
    const auto prepareHud = [&](bool cash, bool retro) {
        hud.wanted.wantedLevel = 3; // resetWantedLevel's WantedMeter::setWantedLevel(0) / resetTimer
        hud.wanted.timer = 77;
        hud.weaponSelector.animation.animation = -1;
        hud.ammo.setWeapon(nullptr);
        hud.showCash(cash);
        hud.retroEffect(retro);
    };
    prepareHud(false, true);

    // ---- switchContext(Context0, false): load step 9's switchPlayerContext0
    before = log.entries.size();
    f.switchPlayerContext0();
    const auto context0 = reachedSince(before);
    std::cout << "switchPlayerContext0 completes; other-cluster / native callee order:\n" << joined(context0);
    // The original order (0x301a75): resetWantedLevel (the K32 wanted world's WantedMeter resetTimer, setWantedLevel(0);
    // _processWantedLevel returns at level == previous), the Player's Character::resetCollisions, then
    // the production CHudManager: switchWeapon(0) (setWeaponAnim, WeaponManager::swapWeapon,
    // Ammo::setWeapon), showCash(1), retroEffect(0). No sampleAndSave (save false).
    // OG-239: the WantedMeter calls are the session's production K32 host (checked on the HUD state).
    const std::vector<std::string> expected0{"native Character::resetCollisions"};
    const auto meterReset = [&] { return hud.wanted.wantedLevel == 0 && hud.wanted.timer == 0; };
    require(context0 == expected0 && meterReset(), "switchContext(0) callee order:\n" + joined(context0));
    const auto *swapped = session->weaponManager()->getCurrentWeapon();
    require(hud.weaponSelector.animation.animation == 15 && swapped && hud.ammo.weapon == swapped && cashBit() == 1 &&
                !hud.retroEffectElement.isVisible(),
            "switchContext(0): setWeaponAnim(Fists: 15), Ammo +0x38 = the current weapon, showCash(1), retroEffect(0)");
    auto &k04 = *session->playerContextHost();
    require(player.context() == 0 && session->playerContext() == 0, "switchContext stores Context0 (+428)");
    require(k04.scenes().size() == 1 && player.contextNodes[0] == k04.scenes()[0] && !player.contextNodes[1],
            "Context0 constructs ./char_pthug.bdae once into inactiveContextNodes[0]");
    require(player.contextAnimations[0].binding && player.contextAnimations[0].shadow == player.shadowNode(),
            "Character::bindAnimation's binding and shadow are the Player's AnimationInfo");
    checkContextScene(*session, player, *k04.scenes()[0], "Context0");
    require(session->host().skyBox()->material().textures[0] == loadedSky &&
                session->host().skyBox()->colors() == builtColors,
            "Context0 with the loaded sky texture: the sky block changes nothing");
    const auto *cityMap = app->driver.textures.texture(k04.mapTexture());
    const auto cityMapIdentity = k04.mapTexture();
    require(cityMap && cityMap->name == "minimap_map.bmp" && app->hud.map().minX == -80000.f && app->hud.map().maxX == 80000.f &&
                app->hud.map().textureWidth == cityMap->image.width &&
                app->hud.map().pixelsPerUnit == static_cast<float>(cityMap->image.width) / 160000.f,
            "Map::setMap(0): ./minimap_map.bmp and the city bounds");
    require(session->host().wantedInstance().level == 0, "resetWantedLevel: level 0");
    // PhysicAttributes::ResetPhysicInfo on the production attributes: slot 0 reset, ground true.
    physics->resetPhysicInfo();
    const auto &slot = physics->actor().heightController().state(0);
    require(slot.triangle.buffer == UINT16_MAX && slot.onGround && slot.wasOnGround && !slot.changed &&
                physics->actor().heightController().bodies(0).empty(),
            "ResetPhysicInfo: PhysicInfo::Reset of slot 0, onGround = wasOnGround = 1");

    // ---- switchContext(Context1, false): the jail scene. Since OG-247 WeaponManager::init builds the
    // Context1 weapon list too, so CHudManager::switchWeapon(0) and the K04 bodies after it complete.
    hud.wanted.wantedLevel = 3; // resetWantedLevel's WantedMeter calls again
    hud.wanted.timer = 77;
    before = log.entries.size();
    std::string jailStop;
    try {
        player.switchContext(1, false);
    } catch (const std::exception &e) {
        jailStop = e.what();
    }
    const auto context1 = reachedSince(before);
    std::cout << "switchContext(1) completes" << (jailStop.empty() ? std::string() : " (stops: " + jailStop + ")")
              << "; callee order:\n" << joined(context1);
    const std::vector<std::string> expected1{"native Character::resetCollisions"};
    require(context1 == expected1 && meterReset() && jailStop.empty(),
            "switchContext(1) callee order:\n" + joined(context1) + jailStop);
    require(hud.weaponSelector.animation.animation == 15 && hud.ammo.weapon == session->weaponManager()->getCurrentWeapon(),
            "switchContext(1): CHudManager::switchWeapon(0) over the Context1 weapon list (the Fists)");
    require(k04.scenes().size() == 2 && player.contextNodes[1] == k04.scenes()[1] && player.context() == 1,
            "Context1 constructs ./char_pthug_jail.bdae into inactiveContextNodes[1]");
    require(k04.scenes()[1]->loadedResource() != k04.scenes()[0]->loadedResource(),
            "The jail scene is a different CResFileManager resource");
    checkContextScene(*session, player, *k04.scenes()[1], "Context1");
    // The Context1 bodies after switchWeapon(0) ran inside switchContext (showCash(0), the sky, setMap(1),
    // retroEffect(1)) with no other-cluster reach.
    require(cashBit() == 0 && hud.retroEffectElement.isVisible(),
            "Context1 HUD calls: showCash(0), retroEffect(1) on the production CHudManager");
    RetailSkyTextureState referenceState;
    RetailSkyBox reference(loadedSky, referenceState, 0, {0.f, 0.f, 0.f});
    reference.setSkyColor(true);
    require(session->host().skyBox()->material().textures[0] == 0 &&
                session->host().skyBox()->colors() == reference.colors(),
            "Context1: sky texture NULL and setSkyColor(true)");
    const auto *prisonMap = app->driver.textures.texture(k04.mapTexture());
    // driver->removeTexture(old): the city map left the video driver's texture manager.
    require(prisonMap && prisonMap->name == "prison_map.bmp" && !app->driver.textures.texture(cityMapIdentity) &&
                app->hud.map().minX == 184700.f && app->hud.map().maxY == 12000.f && app->hud.map().textureWidth == prisonMap->image.width,
            "Map::setMap(1): ./prison_map.bmp and the prison bounds");
    // Map::setMap of another type: only the scale words, from the current texture and bounds.
    const auto ppu = app->hud.map().pixelsPerUnit;
    app->hud.map().pixelsPerUnit = 0;
    k04.setMap(2);
    require(app->hud.map().pixelsPerUnit == ppu && app->driver.textures.texture(k04.mapTexture()) == prisonMap,
            "Map::setMap(2) recomputes the scale only");
    // ---- switchContext(Context0, false) again: the stored scene and animation
    before = log.entries.size();
    prepareHud(false, true);
    player.switchContext(0, false);
    const auto again = reachedSince(before);
    require(again == expected0 && meterReset() && hud.weaponSelector.animation.animation == 15 && hud.ammo.weapon &&
                cashBit() == 1 && !hud.retroEffectElement.isVisible(),
            "switchContext(0) from Context1 callee order:\n" + joined(again));
    require(k04.scenes().size() == 2 && player.sceneNode() == k04.scenes()[0].get() &&
                player.shadowNode() == player.contextAnimations[0].shadow,
            "Context0 again reuses inactiveContextNodes[0] and its AnimationInfo (no constructScene)");
    checkContextScene(*session, player, *k04.scenes()[0], "Context0 again");
    require(session->host().skyBox()->material().textures[0] == loadedSky &&
                session->host().skyBox()->colors()[0] == 0x96ffeb32u,
            "Context0 again: the loaded sky texture and setSkyColor(false)");
    const auto *cityAgain = app->driver.textures.texture(k04.mapTexture());
    require(cityAgain && cityAgain->name == "minimap_map.bmp" && k04.mapTexture() != cityMapIdentity &&
                !app->driver.textures.texture(app->driver.textures.size() - 1) && app->hud.map().minX == -80000.f,
            "Map::setMap(0) again");
    // OG-275: the K08 vehicle scene's texture-filter owner (RetailVehicleSceneTextureFiltering) is this
    // K04 part: the node-level SetMaterialFiltering 0x2dc4a9(node, false, false) on the jail scene's
    // root stores 0 into both filter bytes of every layer-0 texture of the subtree (their dirty bits
    // already set) and keeps the LOD bias; (true, false) stores 1 back.
    {
        RetailVehicleSceneTextureFiltering &filtering = k04;
        auto &jail = *k04.scenes()[1];
        std::vector<const RetailActorSceneNode *> nodes;
        subtree(jail.root(), nodes);
        const auto filtered = [&](std::uint8_t value) {
            std::size_t count = 0;
            for (const auto *node : nodes)
                for (std::size_t i = 0; i < node->materialCount(); ++i) {
                    const auto &name = node->materialOwner(i)->current().texture;
                    if (name.empty())
                        continue;
                    const auto f = k04.textureFilter(name);
                    require(f.filter24 == value && f.filter25 == value && f.lodBias == -3.0f && f.dirty == 0xffu,
                            "SetMaterialFiltering(node) through the vehicle-scene interface: texture " + name);
                    ++count;
                }
            return count;
        };
        filtering.setMaterialFiltering(jail.root(), false, false);
        const auto cleared = filtered(0);
        filtering.setMaterialFiltering(jail.root(), true, false);
        require(cleared > 0 && filtered(1) == cleared, "the vehicle-scene SetMaterialFiltering reached the textures");
    }
    player.setObserver({});
    std::cout << "switchContext 0 -> 1 -> 0 over the production Player host: original order and state\n";
    // OG-380: Application::Quit 0x2d4cd1 over the partially loaded world (~RetailWorldSession: the popState loop,
    // then GS3DStuff::tearDown 0x2df419's steps), then the application.
    app->aiTeardownBound = true;
    teardownMedia = true;
    delete session;
    h.aiSound.session = nullptr;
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
        synthetic();
        if (argc >= 3 && std::string(argv[1]) == "--assets")
            hudAdapter(argv[2]), retail(argv[2]);
        std::cout << "World host player checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
