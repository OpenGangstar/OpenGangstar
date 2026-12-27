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
// the load stopped. OG-239: the production parts the session composes (K03 / K09 / K11 / K13 / K22 /
// K28 / K32, and K14 since OG-210) are never rig hosts; the facades forward their rows to the session (section "production rows
// of the facades"), and the application's CHudManager is a real RetailHud over huds.bsprite.
// OG-280: the K08 RetailVehicleHost facade, K17 RetailNpcHost / RetailCharacterHost, K18 / K19 / K20, K21
// sight, K06 Player vehicle part and K25 / K26 / K44 RetailControlHost are the session's own; the
// application's K21 AI owner takes the session's RetailWorldSessionAiParts. No rig host answers them.
#include "world_session.h"

#include "IFileStream.h"
#include "application_input.h"
#include "world_static_batches.h"
#include "filesystem.h"
#include "retail_batch_grid.h"
#include "retail_fog.h"
#include "retail_performance_profile.h"
#include "retail_sky.h"
#include "retail_visibility.h"
#include "retail_achievements.h"
#include "retail_actor_deformation.h"
#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_scene_draw.h"
#include "IFileStream.h"
#include "retail_save.h"
#include "retail_loading_screen.h"
#include "retail_sprite.h"
#include "win32_touch.h"
#include "menu_runtime.h"
#include "menu_runtime_fx.h"
#include "menu_swf.h"
#include "world_host_ai.h"
#include "world_host_mission.h"
#include "retail_radio.h"
#include "world_host_player_parts.h"
#include "world_host_player_vehicle.h"
#include "retail_gs3d_orientation.h"
#include "retail_height.h"
#include "retail_jump.h"
#include "retail_jump_surface.h"
#include "world_host_save.h"
#include "retail_text.h"
#include "world_host_wanted.h"
#include "world_host_script_flow.h"
#include "world_session_strict_hosts.h"
#include "scene_camera_records.h"
#include "session_test_support.h"

#include <algorithm>
#include <functional>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <process.h>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {
// OG-209: the original spawnNPCInVehicle rows (port/build/og209/og209_oracle.py).
struct AiOracleLine {
    const char *section, *line;
};
const AiOracleLine aiOracle[] = {
#include "world_host_ai_original.inc"
};
// OG-217: the original Mission / K30 callee rows (port/build/og217/og217_oracle.py).
const AiOracleLine missionOracle[] = {
#include "world_host_mission_original.inc"
};
// OG-195: the original K27 callee rows (port/build/reviews/OG-195/og195_oracle.py).
const AiOracleLine kindsOracle[] = {
#include "world_host_kinds_original.inc"
};
// OG-197 continuation: the original light / siren / skinning tail
// (port/build/reviews/OG-197/cont/og197_cont_oracle.py).
#include "world_host_vehicle_lights_original.inc"
// OG-746: the billboard mesh nodes that the opening camera draws, in registration order, for its first two frames.
struct OriginalBillboard {
    std::uint32_t tick, node;
    std::array<std::uint32_t, 16> absolute;
};
constexpr std::array<OriginalBillboard, 12> originalBillboards{{
#include "world_session_billboards_original.inc"
}};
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
// OG-391 review / OG-402: the first post-switch registration walk of these sessions. The rig's camera stores +0x24 at
// (0, 450, 150) (the smoke's is at the player, (-50752.6, -32711.9, 1002.01)), so entries 0..2 (collectible_glow-mesh,
// armor_vest-mesh, the sun glow), 3 (sky box) and 4 register and entry 5, the player's pthug skin node, is not culled.
// Before OG-402 its CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2ad6 stopped the walk: no scene but a CCarFactory
// one had a RetailActorDeformationPipeline. OG-402: PlayerTest::switchContext's DefaultFactory scene (and every
// CGameFactory scene: CGameFactory overrides only createNode) owns its DefaultFactory composition, so the skin
// registers and its CSkinnedMeshSceneNode::render 0x2b26c9 records an actor skin draw (setTransform(WORLD,
// IdentityMatrix), the skin's proxy buffer): the drawAll completes. The smoke's camera culls those three actor nodes.
constexpr std::size_t pthugSkinEntry = 5;
const std::string pthugSkinUid = "pthug-mesh-skin";
// OG-402: a drawAll's actor skin draws: each an identity-world draw of a present proxy buffer with the node's CMaterial;
// returns how many there were and whether the pthug skin is one of them.
std::pair<std::size_t, bool> actorSkinDraws(const std::vector<RetailVideoDriverMeshDraw> &draws, bool &valid) {
    std::size_t count = 0;
    bool pthug = false;
    for (const auto &d : draws) {
        if (d.source != RetailVideoDriverMeshDraw::Source::actorSkin)
            continue;
        ++count;
        valid = valid && d.actor && d.skinBuffer && d.skinBuffer->positionsPresent() && d.world == retailSceneIdentity &&
                d.mesh == &d.skinBuffer->geometry() && d.buffer < d.actor->materialCount() &&
                d.actorMaterial == d.actor->materialOwner(d.buffer).get();
        pthug = pthug || (d.actor && d.actor->uid() == pthugSkinUid);
    }
    return {count, pthug};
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
    {
        // OG-335: a source clock (the retail run's stepped clock) replaces the steady_clock.
        struct Fixed final : RetailScenePoolTimer {
            std::uint32_t getRealTime() override { return 0xfffffff0u; }
        } fixed;
        RetailDeviceTimer stepped(&fixed);
        require(stepped.getRealTime() == 0xfffffff0u, "OG-335: RetailDeviceTimer reads its source clock");
    }

    // CGameFactory / CCarFactory.
    EmptyFiles files;
    RetailColladaAnimatorDatabase animators(files);
    RetailVehicleSceneBindings bindings(animators);
    RetailColladaSceneFactory game(files, animators, RetailColladaSceneFactory::Kind::gameFactory);
    require(!rejection([&] { RetailColladaSceneFactory car(files, animators, RetailColladaSceneFactory::Kind::carFactory); })
                 .empty(),
            "CCarFactory requires the vehicle scene bindings");
    require(!rejection([&] { game.constructScene(""); }).empty(), "constructScene of an empty name is refused");
    require(!rejection([&] { game.constructScene("./missing.bdae"); }).empty(),
            "constructScene of a missing resource throws (never a fabricated scene)");
    // OG-247: constructNode 0x2971c9 is ported (RetailActorScene::constructNode): like constructScene, a
    // missing resource throws natively; the CCarFactory subtree composition is an explicit blocker.
    require(!rejection([&] { game.constructNode("", "b-node"); }).empty(), "constructNode of an empty name is refused");
    const auto missing = rejection([&] { game.constructNode("./a.bdae", "b-node"); });
    require(!missing.empty() && missing.find("0x2971c9") == std::string::npos,
            "constructNode of a missing resource throws, and is no longer the blocker: " + missing);
    RetailColladaSceneFactory car(files, animators, RetailColladaSceneFactory::Kind::carFactory, &bindings);
    require(rejection([&] { car.constructNode("./a.bdae", "b-node"); }).find("CCarFactory) 0x2971c9") != std::string::npos,
            "CCarFactory constructNode is the reported blocker");

    // OG-280b (K38 / K42): the session's tutorial owner over the application MenuManager. MenuManager() 0x2e477d
    // stores -1 at +0x48 / +0x4c (0x2e47b2 / 0x2e47b4); setTutorialIds 0x2e3e8d stores its two arguments there
    // (getTutorialIds 0x2e3e95 reads them back). OG-351: pushState<GSBlockingTutorial> 0x3391f1 pushes the native
    // GSBlockingTutorial (retail_gs_blocking_tutorial.h, compared with the original in
    // tests/retail_gs_blocking_tutorial.cpp) on the given StateMachine over the given host; it is popped once the
    // MenuManager depth is back at the ctor's (the wanted tutorial's K32 route, RetailWorldWantedTutorial).
    {
        StrictMenuHost menuHost; // the stores reach no MenuFX
        RetailMenuManager menu(menuHost);
        std::int32_t first = 0, second = 0;
        menu.getTutorialIds(first, second);
        require(first == -1 && second == -1, "MenuManager() stores -1 at +0x48 / +0x4c");
        struct Host final : RetailGSBlockingTutorialHost {
            std::vector<std::string> calls;
            std::int32_t depth = 0;
            StateMachine *machine = nullptr;
            void clearTouchScreen() override { calls.push_back("clear"); }
            void pauseScripts() override { calls.push_back("pause"); }
            void resumeScripts() override { calls.push_back("resume"); }
            void lockHud() override { calls.push_back("lock"); }
            void unlockHud() override { calls.push_back("unlock"); }
            void popAllMenus(bool silent) override { calls.push_back(silent ? "popAll 1" : "popAll 0"); }
            std::int32_t menuDepth() override { return depth; }
            void hideMenuTexts() override { calls.push_back("hideTexts"); }
            void showMenuTexts() override { calls.push_back("showTexts"); }
            void pushMenu(const char *name, bool) override { calls.push_back(std::string("push ") + name); }
            void popApplicationState() override { machine->popState(); }
        } host;
        StateMachine machine;
        host.machine = &machine;
        RetailWorldSessionTutorial tutorial(menu, machine, host);
        RetailWorldWantedTutorial &wanted = tutorial; // the K32 wanted host's tutorial owner
        wanted.setTutorialIds(0x3080, 0x3081); // WantedLevelManager::_processWantedLevel 0x342e05's pair
        menu.getTutorialIds(first, second);
        require(first == 0x3080 && second == 0x3081 && menu.tutorialIds[0] == 0x3080 && menu.tutorialIds[1] == 0x3081,
                "RetailWorldSessionTutorial::setTutorialIds is MenuManager::setTutorialIds 0x2e3e8d (+0x48 / +0x4c)");
        host.depth = 1;
        wanted.pushBlockingTutorial();
        auto *state = tutorial.blockingTutorialState();
        require(state && state->entered() && state->depth() == 1 && tutorial.blockingTutorialCount() == 1 &&
                    host.calls == std::vector<std::string>{"clear", "pause", "lock", "popAll 0", "hideTexts",
                                                           "push BlockingTutorial"},
                "pushBlockingTutorial pushes GSBlockingTutorial (GSBlockingTutorial::ctor 0x2e0cf5)");
        host.calls.clear();
        host.depth = 2; // the BlockingTutorial menu is above the ctor's depth
        machine.update(16.0);
        require(tutorial.blockingTutorialState() == state && host.calls.empty(),
                "GSBlockingTutorial::update 0x2e0c89 waits while a menu is above it");
        host.depth = 1; // dismissed
        machine.update(16.0);
        require(!tutorial.blockingTutorialState() && tutorial.blockingTutorialCount() == 0 &&
                    host.calls == std::vector<std::string>{"showTexts", "unlock", "resume"},
                "GSBlockingTutorial::update pops it (dtor 0x2e0cd1) and the owner's record clears");
        // The original pushes another state for each call; the record keeps every live one.
        host.depth = 0;
        wanted.pushBlockingTutorial();
        wanted.pushBlockingTutorial();
        require(tutorial.blockingTutorialCount() == 2, "two pushes, two live GSBlockingTutorial states");
        machine.popState();
        machine.popState();
        require(!tutorial.blockingTutorialState(), "popState clears the records");
    }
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
    // OG-249: GS3DStuff::ctor 0x2dbef9's looping ambient sound (the Player's getAmbientSound, a big sound).
    void playBig(unsigned, float, bool) override { RIG("native", "RetailMediaBackend::playBig"); }
};

// OG-385: the application MenuManager is the production one, MenuRuntime's (menu_runtime.h) over the retail
// newmenu.swf, as vulkan.cpp's ApplicationWorld lends it to its session (RetailWorldSessionOwners::menu). The
// original's MenuManager +0xbc is the MyMenuFX MenuManager::setup 0x2e574d builds at Application::Init, so no
// original MenuManager call runs without it; its RenderFX, StringManager and Texts fields answer every MenuManager
// row of this run (the K42 RigMenuHost rig answers are gone).
std::map<std::uint16_t, std::string> menuExports(ResourceFileSystem &files) {
    const std::unique_ptr<IFileStream> stream(files.openResource("newmenu.swf"));
    require(stream != nullptr, "MenuManager::setup 0x2e574d: newmenu.swf");
    return readSwfSplash(*stream).exports;
}

// The live construction owner of a scene the session's CGameFactory or CCarFactory built.
std::shared_ptr<RetailActorScene> builtScene(RetailWorldSession &s, RetailActorScene &scene) {
    auto owner = s.gameFactory().owner(scene);
    if (!owner)
        owner = s.carFactory().owner(scene);
    require(owner != nullptr, "Scene without its session factory construction");
    return owner;
}

// ------------------------------------------------------------------ production rows of the facades
// OG-239: the K08 / K15 / K17 / K27 facades are other clusters' (unported), but some of their
// methods now have a production body in the session (K03 lockExplosionTargets, K09 vehiclePhysics,
// K11 hud, K13 achievements). The facades below forward exactly those rows, as the application's
// facades do; no rig host answers a method that has a production implementation.
RetailWorldSession &bound(RetailWorldSession *session, const char *facade) {
    if (!session)
        throw std::logic_error(std::string(facade) + " used before the session is bound");
    return *session;
}

// OG-280: the K08 RetailVehicleHost facade, the K17 RetailNpcHost / RetailCharacterHost, the K20 seats, the
// K25 RetailControlHost and the K06 Player vehicle part are the session's own (no rig host answers them).
// OG-193: the K08 part's texture-filter owner (K04). Its K12 callees (the CarSounds callbacks object
// stored at load, SoundManager::stop, the radio pair) are the session's RetailWorldSound (OG-199).
// OG-344: bound as the application binds it, to the session's K04 RetailWorldPlayerContext
// (playerContextHost(), the texture-filter owner of GS3DStuff::SetMaterialFiltering 0x2dc4a9). The part
// exists from step 9; a call before the session is bound or before step 9 is the strict K04 stop.
struct SessionVehicleSceneFiltering final : RetailVehicleSceneTextureFiltering {
    RetailWorldSession *session = nullptr;
    void setMaterialFiltering(RetailActorSceneNode &node, bool bilinear, bool trilinear) override {
        auto *k04 = session ? session->playerContextHost() : nullptr;
        if (!k04)
            retailWorldSessionReach("K04", "GS3DStuff::SetMaterialFiltering texture filters (K08)");
        k04->setMaterialFiltering(node, bilinear, trilinear);
    }
};

// OG-201: the K22 host is the session's (world_host_spawn.h). OG-197 / OG-239: its K09 callees are the
// session's production RetailWorldVehiclePhysics. OG-196: the K45 controller behind a Vehicle's
// PhysicAttributes is the session's production RetailWorldVehicleAttributes. OG-209: the K21 AIManager
// owner and AI views are the production RetailWorldAi (Application below). OG-280: its K17 / K20 / K04 /
// K45 / K21-sight / K12 dependencies are the session's RetailWorldSessionAiParts.

// OG-239 / OG-211: the K15 facade forwards every row to the session's production RetailWorldExplosion. OG-210: the K14 hosts are the session's
// production RetailWorldWeaponHost / RetailWorldWeaponManagerHost / RetailWorldPlayerWeaponHost; their K12
// SoundManager::playEx is the session's RetailWorldSound (OG-199).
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
    RetailEffectObject lockTarget() override { return k15().lockTarget(); }   // K03 (lockExplosionTargets)
    void lockClearTarget() override { k15().lockClearTarget(); }              // K03 (lockExplosionTargets)
    void setNodeVisible(void *n, bool v) override { k15().setNodeVisible(n, v); }
    void loadExplosion(RetailExplosionGlobals &g) override { k15().loadExplosion(g); }
    void setNodePosition(void *n, const RetailEffectPoint &p) override { k15().setNodePosition(n, p); }
    void updateNodeAbsolutePosition(void *n, bool r) override { k15().updateNodeAbsolutePosition(n, r); }
    void setMaterialFlag(void *n, std::uint32_t f, bool v) override { k15().setMaterialFlag(n, f, v); }
    bool restartExplosionTimeline(void *n) override { return k15().restartExplosionTimeline(n); }
};
// K28's PlayerTest::Respawn 0x3049e5 (K04, unported).
struct StrictPlayerRespawn final : RetailPlayerRespawn {
    void respawn() override { retailWorldSessionReach("K04", "PlayerTest::Respawn 0x3049e5 (K28 LoadAndApply)"); }
};
// The CHudManager +36 AnalogStick / CControlManager +8 objects of the HUD transitions (K25 controls).
struct StrictHudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { retailWorldSessionReach("K25", "AnalogStick::switchMode 0x326341 (K11)"); }
    void enableAccelerometer() override { retailWorldSessionReach("K25", "CDrivingHud::show drivingHandler +16 (K11)"); }
    void disableAccelerometer() override {
        retailWorldSessionReach("K25", "CDrivingControlHandler::disableAccelerometer 0x32d945 (K11)");
    }
};
// OG-219 / OG-239: the K32 wanted host is the session's production RetailWorldWantedHost over its
// K11 RetailWorldHud and K13 RetailWorldAchievements; OG-280b: its tutorial owner (K38 / K42) is the session's
// RetailWorldSessionTutorial and the K30 Mission's K33 targets are the session's RetailWorldSessionMissionTargets.
// OG-209: the K20 seat of the spawnNPCInVehicle case (Character::initInVehicle's vehicle view):
// a test RetailNpcVehicle at a fixed pose that records every call, with the GOM state at the call.
struct TraceSeat final : RetailNpcVehicle {
    RetailLevelObject &vehicleObject;
    std::function<std::string()> state; // the observed spawn state at a seat call
    std::vector<std::string> calls;
    explicit TraceSeat(RetailLevelObject &v) : vehicleObject(v) {}
    void note(const char *name) { calls.push_back(std::string(name) + (state ? " " + state() : std::string())); }
    // Character::initInVehicle's vehicleField()->setDriver(this): OnSpawn (0x81) already ran.
    void setDriver(RetailCharacter *c) override {
        note("setDriver");
        calls.back() += (c && (c->flags() & 0x81u) == 0x81u) ? " onSpawn" : " no-onSpawn";
        driverObject = c;
    }
    // OG-349: Vehicle +696 as Character::show 0x2f4659 reads it (a field read, not noted).
    RetailLevelObject *driverObject = nullptr;
    RetailLevelObject *driver() override { return driverObject; }
    Point rightDoorAbsolutePosition() override { return note("rightDoorAbsolutePosition"), Point{110.0f, 200.0f, 10.0f}; }
    bool isLowVehicle() override { return note("isLowVehicle"), false; }
    std::int32_t seatedAnimation() override { return note("seatedAnimation"), 0; }
    Point getPosition() override { return note("getPosition"), Point{100.0f, 200.0f, 10.0f}; }
    Point getRight() override { return note("getRight"), Point{1.0f, 0.0f, 0.0f}; }
    Point getFront() override { return note("getFront"), Point{0.0f, 1.0f, 0.0f}; }
    RetailSceneMatrix absoluteTransformation() override {
        note("absoluteTransformation");
        return RetailSceneMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 100, 200, 10, 1};
    }
    Point leftDoorAbsolutePosition() override { return note("leftDoorAbsolutePosition"), Point{90.0f, 200.0f, 10.0f}; }
    bool isEnabled() override { return note("isEnabled"), true; }
    bool explosionFlag() override { return note("explosionFlag"), false; }
    bool explosionFinished() override { return note("explosionFinished"), false; }
    float getSpeed() override { return note("getSpeed"), 0.0f; }
    const void *leftDoor() override { return note("leftDoor"), nullptr; }
    const void *rightDoor() override { return note("rightDoor"), nullptr; }
    Point doorAbsolutePosition(const void *) override { return note("doorAbsolutePosition"), Point{}; }
    const void *nearestDoorDummy(const Point &) override { return note("nearestDoorDummy"), nullptr; }
    std::array<Point, 4> collisionRect(float) override { return note("collisionRect"), std::array<Point, 4>{}; }
    Point wheelPosition(std::size_t) override { return note("wheelPosition"), Point{}; }
    void setWheelGroundHeight(std::size_t, float) override { note("setWheelGroundHeight"); }
    RetailLevelObject &levelObject() override { return vehicleObject; }
};
struct TraceSeats final : RetailWorldAiSeats {
    std::shared_ptr<TraceSeat> seat;
    std::vector<std::string> looked;
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override {
        looked.push_back("npcVehicle");
        return seat;
    }
};

// OG-649: hosts.combat / hosts.hudControls stay strict until a scenario binds the production owner.
struct PlayerCombatSlot final : RetailPlayerCombatSource {
    StrictPlayerCombatSource strict;
    RetailPlayerCombatSource *production = nullptr;
    RetailCharacterCombatContext playerCombat(RetailTargetEntity &player) override {
        return (production ? *production : static_cast<RetailPlayerCombatSource &>(strict)).playerCombat(player);
    }
};
struct HudControlsSlot final : RetailWorldHudControls {
    StrictHudControls strict;
    RetailWorldHudControls *production = nullptr;
    RetailWorldHudControls &to() { return production ? *production : static_cast<RetailWorldHudControls &>(strict); }
    void analogStickMode(std::int32_t mode) override { to().analogStickMode(mode); }
    void enableAccelerometer() override { to().enableAccelerometer(); }
    void disableAccelerometer() override { to().disableAccelerometer(); }
    RetailHudElement *controlElement(std::uint16_t slot) override { return to().controlElement(slot); }
};

struct Hosts {
    StrictWeaponReloadSound reloadSound;
    RigExplosionHost explosion;
    SessionVehicleSceneFiltering vehicleSceneFiltering; // K04 (K08 part): the session's playerContextHost()
    HudControlsSlot hudControls;
    // The K04 Player host is the session's production RetailWorldPlayerHost (OG-190); its other-cluster
    // parts are strict (its K11 HUD part is the session's RetailWorldPlayerHud, OG-239).
    PlayerCombatSlot combat;
    // K28 (OG-192, composed by the session since OG-239): its other-cluster callees.
    StrictPlayerRespawn respawn;    // K04
    // K02 (OG-191): the session's boundary is production; its other-cluster callees are strict.
    // K30 (OG-217): the session's RetailWorldMissionHost is production (its K41 save source and K31 Reward are the
    // session's since OG-254, its K33 targets since OG-280b).
    void bind(RetailWorldSession &session) {
        explosion.session = &session;
        vehicleSceneFiltering.session = &session;
    }
};

// CHudManager's sprite (huds.bsprite, as the application loads it).
RetailSprite hudSprite(ResourceFileSystem &files) {
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    require(file != nullptr, "huds.bsprite");
    return readRetailSprite(*file);
}

// A fresh save directory: SaveGame::GetDefaultFilename (K28 LoadAndApply) reads nothing of the user's.
// OG-341: removed on every exit path the process can act on (tests/session_test_support.h).
std::filesystem::path freshSaves() { return session_test::freshTestDirectory("og239_world_session"); }

// ------------------------------------------------------------------ retail run
// OG-335: the session's device clock in the retail run. GS3DStuff::update hands `getRealTime() - lastTime`
// (lastTime: GS3DStuff::load step 1) to every list-1 object, so with the steady_clock the first update's
// elapsed time was the wall-clock duration of the load: under a parallel ctest the SpawnPoint timers (int16,
// SpawnPoint::update) could expire inside it and spawn, and the run stopped elsewhere. This clock advances only
// by what the test steps (33 ms per StateMachine::update, the timestamp it passes). OG-341: shared with the
// world_host_* session tests (tests/session_test_support.h).
using session_test::SteppedClock;

struct Application {
    SteppedClock clock; // OG-335: before every owner that reads the session's device timer
    // OG-367: the device's irr::os::Timer virtual timer (CIrrDeviceStub's initTimer 0x1e095c), started once over the
    // device clock before any session and borrowed by each (RetailWorldSessionOwners::virtualTimer).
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
    // OG-398: Application +0x44 StringManager (Application::Init: loadPack / switchPack of the English pack), which
    // the menu runtime borrows.
    struct EnglishStrings : RetailStringManager {
        explicit EnglishStrings(FileSystemBase &assets) : RetailStringManager(assets) {
            loadPack(0);
            switchPack(0);
        }
    } strings{files};
    // OG-385: MenuManager::getInstance 0x2e4895, set up by Application::Init's MenuManager::setup 0x2e574d: the
    // production MenuRuntime over newmenu.swf (vulkan.cpp builds it after the splash fade and lends menuManager()
    // to the session as RetailWorldSessionOwners::menu).
    MenuRuntime menuRuntime{files, menuExports(files), strings};
    RetailMenuManager &menu = menuRuntime.menuManager();
    Win32TouchInput touch{480, 320};
    // CHudManager (Application::Init): its MiniMap and Map; bIsInCutscene.
    RetailSprite hudSprites = hudSprite(files);
    RetailHud hud{hudSprites};
    bool inCutscene = false;
    RetailIrrlichtRandomizer randomizer;
    RetailRandom48 random;
    RetailFailureCutsceneStatics failure; // GSFailure::s_bCutscene*
    // OG-209: the session the K21 owner's accessors resolve per call.
    RetailWorldSession *session = nullptr;
    RetailWorldSession &requireSession() {
        if (!session)
            throw std::logic_error("RetailWorldAi reached before the session exists");
        return *session;
    }
    // OG-209 (K21): the AIManager owner, built before the session (it outlives the session's
    // EventManager); its session owners are resolved per call.
    // OG-280: the AI's other-cluster dependencies are the session's parts (K17 / K20 / K04 / K45 / K21 sight /
    // K12), forwarded per call.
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
    RetailVideoDriverOptions driverOptions; // the video driver's option word (CNullDriver ctor 0x12)
    RetailVideoDriverState driver{files};   // the video driver's textures, fog, orientation (K02)
    RetailGS3DOrientation orientation{driver.orientation}; // GS3DStuff's orientation statics (OG-283a)
    std::int32_t targetFrameRate = -1;      // Application +0x58 (unset until step 1)
    bool drawAll = false;                   // Application +0x68 (OG-358: the session host's SetDrawAll target)
    explicit Application(const std::filesystem::path &directory,
                         std::unique_ptr<RetailMediaBackend> media = std::make_unique<RigMedia>())
        : files(directory, freshSaves()), audio(readRetailSoundIndex(files), std::move(media)) {
        // Application::Init: createMaterialRenderers and the GameSWF render handler (OG-168).
        retailCreateMaterialRenderers(materialRenderers);
        require(retailRenderHandlerMaterialRenderer(materialRenderers, gameSwfRenderer) == 27,
                "The GameSWF renderer is not id 27");
        // OG-385: as ApplicationWorld binds them: MenuManager::update 0x2e4e7d's TouchScreenBase and
        // StateMachine::getTimeStamp 0x2d6195, MenuManager's SoundManager::playEx on the application SoundManager,
        // then MenuRuntime::enterGame (vulkan.cpp's load start: GSMainMenu::dtor's popAll(true), the MenuFX stack in
        // game).
        menuRuntime.bindManagerOwners(touch, stateMachine);
        menuRuntime.bindSoundManager(&audio);
        menuRuntime.enterGame();
    }
    ~Application() { menuRuntime.bindSoundManager(nullptr); }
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
                                                                       [this](bool visible) { menuRuntime.setDialogArrow(visible); }},
                                        stateMachine,
                                        loadingScreen,
                                        &clock,
                                        &drawAll,
                                        &virtualTimer};
    }
};

// OG-197 continuation (K09): the light, siren and skinning callees of RetailWorldVehiclePhysics over
// the retail pooled scenes (car_light_00 / car_light_01 / cop_lights.bdae grabbed by grabSceneNode).
// Vehicle A gets the K09 methods; vehicle B, grabbed from the same pools, gets the original call
// stream of the matching world_host_vehicle_lights_original.inc case applied with the native
// primitives (GS3DStuff::SetMaterialFlag / SetMaterialType, ISceneNode::setVisible, the timeline's
// jumpTo / setScale / setLoop). Both scene sets must then hold the same state, word for word.
std::uint32_t lightFloatBits(float value) {
    std::uint32_t u;
    std::memcpy(&u, &value, sizeof u);
    return u;
}

std::array<RetailActorScene *, 5> lightScenes(RetailVehicle &vehicle) {
    const auto &p = vehicle.pooledScene();
    return {p.lights[0], p.lights[1], p.lights[2], p.lights[3], p.siren};
}

std::vector<std::uint32_t> lightState(RetailVehicle &vehicle) {
    std::vector<std::uint32_t> words;
    std::function<void(RetailActorSceneNode &)> walk = [&](RetailActorSceneNode &node) {
        words.push_back(node.locallyVisible());
        words.push_back(node.visible());
        for (std::size_t i = 0; i < node.materialCount(); ++i) {
            const auto &material = *node.materialOwner(i);
            words.push_back(material.type());
            words.push_back(material.state().vertexColorControl);
            words.push_back(material.state().flags);
            words.push_back(material.state().dirtyFlags);
        }
        for (auto *child : node.children())
            walk(*child);
    };
    for (auto *scene : lightScenes(vehicle)) {
        require(scene != nullptr, "OG-197: the light / siren pools were grabbed");
        walk(scene->root());
        if (auto *t = retailFirstAnimatorTimeline(scene->root())) {
            words.push_back(1);
            words.push_back(static_cast<std::uint32_t>(t->timeMs()));
            words.push_back(lightFloatBits(t->getScale()));
            words.push_back(t->getLoop());
        } else {
            words.push_back(0);
        }
    }
    return words;
}

// The case of `function(argument)` whose relevant timelines (all present or not) and siren visibility
// are the retail scenes' (every case used here has all four light nodes present).
const OriginalLightCase &originalLightCase(RetailVehicle &vehicle, const std::string &function,
                                           std::int32_t argument) {
    const auto scenes = lightScenes(vehicle);
    std::vector<std::size_t> relevant;
    if (function == "selectLights")
        relevant = argument == 3 ? std::vector<std::size_t>{2, 3} : std::vector<std::size_t>{0, 1};
    else if (function == "lightsOff")
        relevant = {0, 1, 2, 3};
    else if (function == "siren")
        relevant = {4};
    bool present = true;
    for (auto k : relevant)
        present = present && retailFirstAnimatorTimeline(scenes[k]->root()) != nullptr;
    const bool sirenVisible = scenes[4]->root().visible();
    for (const auto &c : originalLights) {
        if (function != c.function || argument != c.argument ||
            !(c.lights[0] && c.lights[1] && c.lights[2] && c.lights[3]))
            continue;
        bool all = true;
        for (auto k : relevant)
            all = all && c.timelines[k] != 0;
        if (all != present || (function == "siren" && argument == 1 && (c.sirenVisible != 0) != sirenVisible))
            continue;
        return c;
    }
    throw std::runtime_error("OG-197: no original case for " + function + "(" + std::to_string(argument) + ")");
}

void applyOriginalLights(RetailVehicle &vehicle, const OriginalLightCase &c) {
    const auto scenes = lightScenes(vehicle);
    const auto node = [&](std::uint32_t id) -> RetailActorSceneNode & { return scenes.at(id)->root(); };
    const auto timeline = [&](std::uint32_t id) -> RetailTimeline & {
        auto *t = retailFirstAnimatorTimeline(node(id));
        require(t != nullptr, std::string("OG-197: the original case ") + c.label + " uses a NULL timeline");
        return *t;
    };
    for (std::uint32_t i = 0; i < c.count;) {
        const std::uint32_t code = c.events[i], n = c.events[i + 1];
        const std::uint32_t *a = c.events + i + 2;
        switch (code) {
        case 1: setRetailActorMaterialFlag(node(a[0]), a[1], a[2] != 0); break;
        case 2: setRetailActorMaterialType(node(a[0]), a[1]); break;
        case 3: node(a[0]).setVisible(a[1] != 0); break;
        case 4: // the oracle's start (+0x10) of timeline id is 100 * (id + 1) + 7
            require((a[1] - 7) % 100 == 0, "OG-197: an oracle jumpTo argument is a timeline start");
            timeline(a[0]).jumpTo(timeline((a[1] - 7) / 100 - 1).startTime());
            break;
        case 5: {
            float value;
            std::memcpy(&value, &a[1], sizeof value);
            timeline(a[0]).setScale(value);
            break;
        }
        case 6: timeline(a[0]).setLoop(a[1] != 0); break;
        case 9: break; // getVisibility: a read
        default: throw std::runtime_error("OG-197: unexpected original light event");
        }
        i += 2 + n;
    }
}

void retailVehicleLights(RetailWorldSession &session, const std::vector<std::shared_ptr<RetailVehicle>> &vehicles,
                         const std::string &stop) {
    auto &a = *vehicles.front();
    RetailVehicle *b = nullptr;
    for (std::size_t i = 1; i < vehicles.size() && !b; ++i) {
        std::string other = "ok";
        try {
            vehicles[i]->enable();
        } catch (const std::exception &e) {
            other = e.what();
        }
        require(other == stop, "OG-197: a second Vehicle's enable ends the same way: " + other);
        if (vehicles[i]->pooledScene().lights[0])
            b = vehicles[i].get();
    }
    require(b != nullptr && a.pooledScene().lights[0] != nullptr, "OG-197: two Vehicles with grabbed light pools");
    require(lightState(a) == lightState(*b), "OG-197: two fresh grabs after _resetLights hold the same state");
    auto &k09 = session.vehiclePhysics();
    struct Step {
        const char *function;
        std::int32_t argument;
        std::function<void(RetailVehicle &)> call;
    };
    const Step steps[] = {
        {"selectLights", 3, [&](RetailVehicle &v) { k09.selectLights(v, 3); }},
        {"selectLights", 1, [&](RetailVehicle &v) { k09.selectLights(v, 1); }},
        {"lightsOff", 0, [&](RetailVehicle &v) { k09.lightsOff(v); }},
        {"siren", 1, [&](RetailVehicle &v) { k09.siren(v, true); }},
        {"siren", 1, [&](RetailVehicle &v) { k09.siren(v, true); }},
        {"selectLights", 3, [&](RetailVehicle &v) { k09.selectLights(v, 3); }},
        {"siren", 0, [&](RetailVehicle &v) { k09.siren(v, false); }},
        {"resetLights", 0, [&](RetailVehicle &v) { k09.resetLights(v); }},
    };
    std::size_t events = 0;
    // OG-746: the two flags that the light's material loses are on before, so that the calls have to clear them.
    for (auto *vehicle : {&a, b})
        for (auto *scene : lightScenes(*vehicle))
            for (const std::uint32_t flag : {0x200u, 2u})
                setRetailActorMaterialFlag(scene->root(), flag, true);
    std::cout << "OG-197 K09 light cases over the retail pools:";
    for (const auto &step : steps) {
        const auto &c = originalLightCase(*b, step.function, step.argument);
        step.call(a);
        applyOriginalLights(*b, c);
        require(lightState(a) == lightState(*b), std::string("OG-197: ") + step.function + "(" +
                                                     std::to_string(step.argument) +
                                                     ") matches the original case " + c.label);
        events += c.count;
        std::cout << ' ' << step.function << '(' << step.argument << ")=" << c.label;
    }
    std::cout << " (" << events << " original event words)\n";
    // Vehicle::enableSkinning 0x309171 over the retail skin (+324).
    if (auto *skin = a.pooledScene().skin) {
        auto *mesh = skin->mesh();
        require(mesh != nullptr && mesh->skin() != nullptr, "OG-197: the retail +324 is a skinned mesh node");
        for (const auto &o : originalSkinning) {
            if (!o.skin)
                continue;
            k09.enableSkinning(a, o.value);
            require(o.count == 3 && o.events[0] == 7 && (o.events[2] != 0) == o.value &&
                        mesh->skinningEnabled() == o.value,
                    std::string("OG-197: enableSkinning ") + o.label + " reaches the skin's setIsSkinningEnabled");
        }
        std::cout << "OG-197 K09 enableSkinning over the retail +324 skin: enable / disable\n";
    } else {
        std::cout << "OG-197 K09 enableSkinning: the retail Vehicle has no +324 skin (0x30917a returns)\n";
        k09.enableSkinning(a, true);
    }
    // UpdatePhysic's mount positions (0x30e9be / 0x30ea02 vt+0xb4) over the retail dummy_light nodes.
    const auto &p = a.pooledScene();
    if (p.lightMountRear && p.lightMountFront) {
        const RetailVehiclePoint rear{p.lightOffsetRear[0], p.lightOffsetRear[1], p.lightOffsetRear[2] + 2.5f};
        const RetailVehiclePoint front{p.lightOffsetFront[0], p.lightOffsetFront[1], p.lightOffsetFront[2] - 1.25f};
        k09.setLightMounts(a, rear, front);
        require(p.lightMountRear->position() == rear && p.lightMountFront->position() == front,
                "OG-197: setLightMounts positions +848 then +852");
        k09.setLightMounts(a, p.lightOffsetRear, p.lightOffsetFront);
        std::cout << "OG-197 K09 setLightMounts over the retail dummy_light_01 / 02 nodes\n";
    }
}

// OG-196 (K45): the session's Vehicle PhysicAttributes over the retail world. Every loaded Vehicle
// (its retail Structs::Car tuning, metatype and pool) first goes through LevelObject::enable's
// grabSceneNode (Vehicle 0x310499), which reaches CreateBody only after its GS3DStuff::SetMaterialType
// calls (native since OG-234) and the K09 Vehicle::_resetLights 0x30805d; then each gets Vehicle::CreateBody 0x30fac9's `new PhysicAttributes(5, body)` from the
// session's K45 host over the step-6 retail terrain and s_world. Each is placed by the K22 spawn
// callee PhysicAttributes::Init 0x3200f9 (over the K45 height owner the session's K09 part uses) on a
// retail MATERIAL_TYPE_ROAD triangle at its GetTriCenter, and its UpdatePhysic height reads
// (GetHeight(position, 0, false), the wheel slots' GetHeightFrom(0, wheel, slot)) are compared bit for
// bit with an independent controller of the same terrain context.
template <class Direct>
void retailVehicleAttributes(RetailWorldSession &session, RetailGameObjectManager &manager, const Direct &direct) {
    std::vector<std::shared_ptr<RetailVehicle>> vehicles;
    for (std::int32_t list = 0; list < 3; ++list)
        for (auto *entry = manager.lists().first(list); entry; entry = entry->next())
            if (auto *vehicle = dynamic_cast<RetailVehicle *>(entry))
                vehicles.push_back(std::static_pointer_cast<RetailVehicle>(vehicle->shared_from_this()));
    require(!vehicles.empty(), "OG-196: the retail world loaded Vehicles");
    auto &k45 = session.vehicleAttributes();
    auto *terrain = session.terrain();
    require(terrain != nullptr, "OG-196: the step-6 terrain context exists");
    // The production body path passes grabSceneNode's SetMaterialType(repairGlass, 25) / (repairLight,
    // 13) (OG-234), the K09 _resetLights 0x30805d (OG-197 continuation), the siren / repair material,
    // visibility and timeline calls and the dummy_light / cop_lights findUid, the K08 mount->addChild
    // (pooled scene) edges (OG-248), Vehicle::CreateBody 0x30fac9 (flags & 1: the K45 PhysicAttributes),
    // the K09 enableSkinning(false) over the retail skin, enableBackfaceCulling and toggleInterior: the
    // retail LevelObject::enable completes. OG-336: vt+0x74 is Vehicle::enable 0x30bb65, which then runs
    // Vehicle::init (the body exists), the shadow setVisible(true) and Vehicle::repair 0x30b9a5, whose
    // OG-344: SetMaterialFiltering(repairMaterial, false, true) is the session's K04 RetailWorldPlayerContext
    // (bound as the application binds it), and repair's vt+0xf8 resetTransform(true) on +16 reaches the
    // grabSceneNode-mounted pooled scenes' CRootSceneNodes ('daer'; CSceneNode::resetTransform 0x2aed95 over
    // a NULL +0x16c, then their own containers' SNodes): with resetTransform(+324) and ResetBodyPosition
    // the retail Vehicle::enable completes.
    const std::string enableEnd = "ok";
    std::string enableStop = "ok";
    try {
        vehicles.front()->enable();
    } catch (const std::exception &e) {
        enableStop = e.what();
    }
    std::cout << "OG-196 Vehicle enable / grabSceneNode: " << enableStop << '\n';
    require(enableStop == enableEnd, "OG-197 / OG-336 / OG-344: the retail Vehicle enable passes LevelObject::enable "
                                   "(CreateBody and the K09 tail), init and repair, and completes: " + enableStop);
    require(vehicles.front()->enabled(), "OG-344: Vehicle::enable leaves the Vehicle enabled");
    // repair 0x30bb1e: every collada::CSceneNode below +16 with an SNode (containers, CustomBillboardSceneNodes)
    // carries its own SNode's TRS, read from the source of the scene that built it (a pooled scene's root
    // carries its addChild edge).
    {
        auto &scene = *vehicles.front()->sceneNode();
        std::size_t reset = 0, billboards = 0, pooledRoots = 0;
        std::function<void(const RetailActorSceneNode &, const RetailActorSceneSource &)> walk =
            [&](const RetailActorSceneNode &node, const RetailActorSceneSource &inherited) {
                const auto edge = RetailActorGraph::edgeReference(node);
                const auto &source = edge.actorScene() ? edge.actorScene()->source()
                                     : edge.detachedSubtree() ? edge.detachedSubtree()->source()
                                                              : inherited;
                // A pooled scene's CRootSceneNode (CSceneNode(db, NULL): no SNode) mounted under +16.
                pooledRoots += node.type() == retailActorRootType && node.rootScene() && &node != &scene.root();
                if ((node.type() == retailActorContainerType || node.type() == retailActorRootType) &&
                    node.sourceIndex()) {
                    const auto &authored = source.model.nodes.at(*node.sourceIndex());
                    require(node.position() == authored.translation && node.rotation() == authored.rotation &&
                                node.scale() == authored.scale,
                            "OG-344: repair's resetTransform restores the SNode TRS of " + node.uid());
                    ++reset;
                    billboards += node.customBillboard() != nullptr;
                }
                for (const auto *child : node.children())
                    walk(*child, source);
            };
        walk(scene.root(), scene.source());
        require(pooledRoots > 0 && reset > 0, "OG-344: repair's resetTransform(+16) reaches the mounted pooled scenes");
        std::cout << "OG-344 Vehicle::repair resetTransform(+16): " << reset << " SNode nodes, " << pooledRoots
                  << " pooled CRootSceneNodes, " << billboards << " CustomBillboardSceneNodes\n";
    }
    // OG-336: the session's canonical creators bound its RetailVehicleDisableHost into every loaded Vehicle, so
    // the vt+0x78 slot of one that is not enabled is Vehicle::disable 0x310fa9's not-enabled return (no callee,
    // no store) instead of the unbound throw.
    bool disabledChecked = false;
    for (auto &v : vehicles)
        if (!v->enabled()) {
            const auto flags = v->flags();
            const auto ai = v->aiFlags();
            static_cast<RetailLevelObject &>(*v).disable();
            require(v->flags() == flags && v->aiFlags() == ai,
                    "OG-336: a loaded, not enabled Vehicle's vt+0x78 returns over the session's bound disable host");
            disabledChecked = true;
            break;
        }
    require(disabledChecked, "OG-336: the retail world loaded a Vehicle that is not enabled");
    require(vehicles.front()->physicAttributesObject() && k45.liveAttributes() == 1,
            "OG-196: grabSceneNode's CreateBody made the K45 PhysicAttributes");
    retailVehicleLights(session, vehicles, enableStop);
    // Vehicle::clean 0x310dcd on the enabled Vehicles (DestroyWheels, DestroyBody, delete
    // PhysicAttributes +24, EvVehicleDeactivated) returns the K45 registry to empty for the checks below.
    std::size_t enabled = 0;
    for (auto &v : vehicles)
        if (v->physicAttributesObject()) {
            v->clean();
            require(!v->physicAttributesObject(), "OG-196: Vehicle::clean deletes the CreateBody PhysicAttributes");
            ++enabled;
        }
    require(enabled >= 2 && k45.liveAttributes() == 0, "OG-196: Vehicle::clean leaves the K45 registry");
    std::cout << "OG-196 Vehicle enable completed (CreateBody) and Vehicle::clean on " << enabled << " retail Vehicles\n";
    auto &world = session.physics().world();
    const auto &types = session.materialTypes();
    const auto &node = terrain->heightmapNode();
    require(node.mesh != nullptr, "OG-196: s_heightmap is a mesh node");
    const auto road = static_cast<std::size_t>(types.road());
    require(road < node.mesh->buffers.size() && node.mesh->buffers[road].indices.size() >= 3,
            "OG-196: the retail heightmap has a MATERIAL_TYPE_ROAD buffer");
    const auto &roadIndices = node.mesh->buffers[road].indices;
    const std::size_t roadTriangles = roadIndices.size() / 3;
    std::size_t placed = 0, heights = 0, wheels = 0, index = 0;
    std::map<std::int32_t, std::size_t> materials;
    std::set<std::int32_t> metatypes;
    for (auto &v : vehicles) {
        metatypes.insert(v->cachedMetatype());
        b2BodyDef definition; // CreateBody's VehicleBodyDefView: both dampings zero
        definition.linearDamping = 0.0f;
        definition.angularDamping = 0.0f;
        b2Body *body = world.CreateBody(&definition);
        require(body != nullptr, "OG-196: s_world takes the Vehicle body");
        auto created = k45.createPhysicAttributes(*v, 5, *body);
        auto &a = dynamic_cast<RetailWorldVehiclePhysicAttributes &>(*created);
        RetailHeightController twin(*terrain, world, 5);
        require(a.index() >= 0 && a.index() < twin.groupIndex() - 1 && k45.liveAttributes() == 1 &&
                    &k45.heightController(a) == &a.heightController() && &a.owner() == &v->ownerIdentity(),
                "OG-196: a Vehicle's PhysicAttributes take the first free s_PoolID entry of the retail terrain");
        for (std::size_t slot = 0; slot < 5; ++slot)
            require(a.heightController().state(slot).onGround && a.heightController().state(slot).wasOnGround &&
                        !a.hasHeightmap(slot) && a.materialType(slot) == UINT16_MAX && !a.infoFlag84(slot),
                    "OG-196: PhysicInfo::Reset state of every slot");
        // GetTriCenter 0x31a4cd of a spread road triangle: (a + b + c) * (1 / 3) + s_heightmap translation.
        const auto triangle = static_cast<std::uint16_t>((index++ * 7919u % roadTriangles) * 3u);
        RetailHeightPoint position{};
        for (std::size_t k = 0; k < 3; ++k) {
            const auto &a0 = node.mesh->positions.at(roadIndices[triangle]);
            const auto &b0 = node.mesh->positions.at(roadIndices[triangle + 1u]);
            const auto &c0 = node.mesh->positions.at(roadIndices[triangle + 2u]);
            position[k] = (a0[k] + b0[k] + c0[k]) * (1.0f / 3.0f) + node.absoluteTranslationCm[k];
        }
        require(!a.isPositionOnJump(position) && a.jumpFlags() == 0 && v->ownerIdentity().currentJumpState == 0,
                "OG-196: no jump surface on a fresh PhysicAttributes");
        k45.heightController(a).init(static_cast<std::uint16_t>(road), triangle, position); // the K09 Init callee's owner
        twin.init(static_cast<std::uint16_t>(road), triangle, position);
        ++placed;
        require(a.materialType(0) == road && a.hasHeightmap(0) && a.normal(0) == twin.state(0).normal,
                "OG-196: PhysicAttributes::Init on the road triangle (+0x00 material, +0x04 s_heightmap, +0x30 normal)");
        const float h = a.height(position, 0, false), t = twin.height(position, 0, false);
        require(std::memcmp(&h, &t, sizeof h) == 0,
                "OG-196: GetHeight(position, 0, false) over the retail terrain");
        if (h != RetailHeightController::noHeight)
            ++heights;
        ++materials[a.materialType(0)];
        // The four wheels, +-90cm / +-130cm around the centre (UpdatePhysic's no-contact GetHeightFrom).
        const float offsets[4][2] = {{90, 130}, {-90, 130}, {90, -130}, {-90, -130}};
        for (std::size_t slot = 1; slot < 5; ++slot) {
            const RetailHeightPoint wheel{position[0] + offsets[slot - 1][0], position[1] + offsets[slot - 1][1],
                                          position[2]};
            const float w = a.heightFrom(0, wheel, slot), u = twin.heightFrom(0, wheel, slot);
            require(std::memcmp(&w, &u, sizeof w) == 0 && a.materialType(slot) == twin.state(slot).triangle.buffer &&
                        a.normal(slot) == twin.state(slot).normal && a.hasHeightmap(slot),
                    "OG-196: the wheel slots' GetHeightFrom(0, wheel, slot) over the retail terrain");
            wheels += w != RetailHeightController::noHeight;
        }
        created.reset();
        world.DestroyBody(body);
        require(k45.liveAttributes() == 0, "OG-196: ~PhysicAttributes leaves the K45 registry");
    }
    std::cout << "OG-196 K45: " << vehicles.size() << " retail Vehicles (" << metatypes.size()
              << " metatypes): PhysicAttributes(5, body) on each; " << placed << " placed by PhysicAttributes::Init on retail road triangles, "
              << heights << " GetHeight hits, " << wheels << " wheel GetHeightFrom hits; slot-0 material types";
    for (const auto &[type, count] : materials)
        std::cout << ' ' << type << (type == types.road() ? "(road)" : type == types.water() ? "(water)" : "") << 'x'
                  << count;
    std::cout << '\n';
    require(placed == vehicles.size() && heights == placed, "OG-196: every retail Vehicle stands on a retail road");
    // GS3DStuff::update's vector over the retail Vehicles (order kept), then the first entry's UpdatePhysic
    // 0x30d6c9 through it (reported).
    auto &eligible = session.eligibleVehicles();
    eligible.clear();
    for (auto &v : vehicles)
        eligible.append(*v);
    require(eligible.size() == vehicles.size() && &eligible.at(0) == vehicles.front().get(),
            "OG-196: the eligible vehicle vector keeps the GameObjectManager order");
    (void)direct("OG-196 eligible vehicle 0 UpdatePhysic", [&] { eligible.updatePhysics(0, 1.f / 60.f); });
    eligible.clear();
}

// OG-641: a car hits Characters in the session's own PhysicAttributes::s_world. Nothing here calls the listener:
// RetailWorldUpdate (GS3DStuff::update's fixed loop, the session's stepWorld) steps the bodies the objects made for
// themselves (Vehicle::CreateBody 0x30fac9, Character::initPhysic 0x2f4465 from NPC::init, PlayerTest(b2World*)
// 0x303701), and b2World's session ContactFilter / ContactListener reach ContactListener::Add 0x320351 and Persist
// 0x31d7a1 over RetailWorldContactHost. These are the original calls that CityCharacterBody::CharacterBodyHost, the
// CityRender playback's Character adapter, stands for; the session answers them from the objects themselves.
void retailCarHitsCharacters(RetailWorldSession &session, RetailGameObjectManager &manager) {
    auto &world = session.physics().world();
    auto *player = session.player().get();
    require(player != nullptr, "OG-641: the session's Player");
    const auto ownerOf = [](b2Body *body) -> const RetailPhysicsOwnerState * {
        auto *data = body ? static_cast<const RetailPhysicsBodyData *>(body->GetUserData()) : nullptr;
        return data ? data->owner : nullptr;
    };
    RetailVehicle *car = nullptr;
    for (std::int32_t list = 0; list < 3 && !car; ++list)
        for (auto *entry = manager.lists().first(list); entry && !car; entry = entry->next())
            car = dynamic_cast<RetailVehicle *>(entry);
    require(car != nullptr, "OG-641: a loaded retail Vehicle");
    if (!car->body())
        car->createBody(); // +632 is NULL after retailVehicleAttributes' Vehicle::clean
    require(car->body() && ownerOf(car->body()) == &car->ownerIdentity(),
            "OG-641: Vehicle::CreateBody's Box2DUserInfo names the Vehicle");
    auto &attributes = session.vehicleAttributes().heightController(*car->physicAttributesObject());
    // The centre of a retail road triangle.
    const auto &node = session.terrain()->heightmapNode();
    const auto road = static_cast<std::size_t>(session.materialTypes().road());
    const auto &indices = node.mesh->buffers.at(road).indices;
    const auto triangle = static_cast<std::uint16_t>(indices.size() / 6 * 3);
    std::array<float, 3> spot{};
    for (std::size_t k = 0; k < 3; ++k)
        spot[k] = (node.mesh->positions.at(indices[triangle])[k] + node.mesh->positions.at(indices[triangle + 1u])[k] +
                   node.mesh->positions.at(indices[triangle + 2u])[k]) * (1.0f / 3.0f) + node.absoluteTranslationCm[k];
    auto &eligible = session.eligibleVehicles();
    eligible.clear();
    eligible.append(*car);
    // The frame's scene pass (ISceneNode::OnAnimate's updateAbsolutePosition of every node): the ContactFilter's Z interval
    // of a Vehicle is its +324 skin node's transformed box, which moves only with it.
    const auto pose = [&] { car->sceneNode()->root().updateAbsolutePosition(true); };
    // Places the car at the spot with `speed` (m/s) along its GetFront.
    const auto launch = [&](float speed) {
        car->setPosition(spot);
        attributes.init(static_cast<std::uint16_t>(road), triangle, spot);
        RetailVehicleControls controls{};
        controls.speed = speed; // +976, what Vehicle::GetSpeed 0x307ba5 reads
        controls.flags = car->vehicleFlags();
        car->applyControls(controls);
        const auto front = car->getFront();
        for (auto *body : {car->body(), car->frontWheelBody(), car->rearWheelBody()}) {
            body->WakeUp();
            body->SetLinearVelocity(b2Vec2(speed * front[0], speed * front[1]));
        }
        car->step(); // Vehicle::step 0x30c035: the velocity history (+116) Vehicle::Update reads
        pose();
    };
    const auto ahead = [&](float cm) {
        const auto front = car->getFront();
        return std::array<float, 3>{spot[0] + cm * front[0], spot[1] + cm * front[1], spot[2]};
    };
    // Steps the session's world until `hit` answers; the number of 1/60 s steps, 0: never.
    const auto drive = [&](const std::function<bool()> &hit) {
        for (std::size_t step = 1; step <= 60; ++step) {
            RetailWorldUpdate(world, session.worldStep()).advance(17, eligible);
            // GS3DStuff::update after the fixed loop: the Player's body velocity = 0 (0x2e09c4), then each Vehicle's step.
            player->characterPhysics()->actor().body()->SetLinearVelocity(b2Vec2(0.0f, 0.0f));
            car->step();
            pose();
            if (hit())
                return step;
        }
        return std::size_t{0};
    };
    const auto pedestrian = [&]() -> RetailNpc & {
        auto &npc = dynamic_cast<RetailNpc &>(manager.spawnGameObject(54));
        npc.onSpawn(); // Character::OnSpawn -> NPC::init -> Character::initPhysic
        if (!npc.linked())
            manager.lists().add(npc, 0);
        auto *physics = npc.characterPhysics();
        require(physics && physics->actor().body() && ownerOf(physics->actor().body()) == &npc.physicsIdentity() &&
                    npc.physicsIdentity().levelCategory == 5,
                "OG-641: Character::initPhysic's Box2DUserInfo names the NPC (s_type 5)");
        return npc;
    };
    struct PlayerEvents final : RetailEventReceiver {
        std::vector<std::int32_t> states;
        void onEvent(const RetailEvent &event, RetailEventManager &) override {
            if (const auto *e = dynamic_cast<const RetailAiEvent *>(&event))
                states.push_back(e->value());
        }
    } killed;
    auto &events = session.host().events();
    events.attach(22, &killed);
    auto &achievements = session.achievementState();
    const auto ranOver = achievements.stat(20);

    // A slow hit (18..50 km/h): int(getMaxHealth() * 0.29999998f), the NPC lives.
    auto &hurt = pedestrian();
    hurt.setPosition(ahead(500.0f));
    const auto health = hurt.getHealth();
    launch(10.0f);
    const auto slow = drive([&] { return hurt.lastHitVehicleIdentity() != nullptr; });
    require(slow != 0, "OG-641: the car's body reaches the NPC's body and Add stores Character +196");
    require(hurt.lastHitVehicleIdentity() == &car->ownerIdentity() && hurt.target().refersTo(*car),
            "OG-641: Add 0x320b98..0x320baa: NPC::SetTarget(the car), +196 = the car");
    require(hurt.getHealth() == health - static_cast<std::int32_t>(static_cast<float>(hurt.getMaxHealth()) * 0.29999998f) &&
                hurt.getHealth() > 0 && (hurt.flags356Value() & 0x400u) && achievements.stat(20) == ranOver + 1,
            "OG-641: Character::hitByCar 0x2f6299 below 50 km/h: 30% of getMaxHealth, NPC::setHitByCar");
    const auto clip = hurt.movementState().animation.animation;
    require(clip >= 17 && clip <= 19, "OG-641: hitByCar's direction clip (17 / 18 / 19): " + std::to_string(clip));
    require(killed.states.empty(), "OG-641: no PlayerTest::onObjectKilled for a living NPC");
    const auto afterHit = hurt.getHealth();
    launch(10.0f);
    hurt.setPosition(ahead(500.0f));
    auto *hurtBody = hurt.characterPhysics()->actor().body();
    hurtBody->SetLinearVelocity(b2Vec2(0.0f, 0.0f)); // NPC::Update's reset, or the first push keeps the car off it
    const auto lying = hurtBody->GetPosition();
    require(drive([&] { return (hurtBody->GetPosition() - lying).Length() > 0.5f; }) != 0 &&
                hurt.getHealth() == afterHit && achievements.stat(20) == ranOver + 1,
            "OG-641: Add 0x320472..0x32047a: the car pushes a Character whose +196 is set without a second hit");
    hurt.setPosition({spot[0] + 5000.0f, spot[1] + 5000.0f, spot[2]});

    // A fast hit by the car the player drives: dead, and PlayerTest::onObjectKilled raises EvPlayer(22).
    auto &victim = pedestrian();
    victim.setPosition(ahead(500.0f));
    car->setDriver(player, &session.playerOwner());
    launch(20.0f);
    const auto fast = drive([&] { return victim.lastHitVehicleIdentity() != nullptr; });
    car->setDriver(nullptr, nullptr);
    require(fast != 0 && victim.getHealth() <= 0 && achievements.stat(20) == ranOver + 2,
            "OG-641: hitByCar from 50 km/h takes getMaxHealth");
    require(killed.states == std::vector<std::int32_t>{0},
            "OG-641: Add 0x320be0: PlayerTest::onObjectKilled of the NPC the player's car killed (EvPlayer 22, 0)");
    victim.setPosition({spot[0] - 5000.0f, spot[1] + 5000.0f, spot[2]});

    // The Player: +372 set refuses the hit (read 0x32076e, tested 0x320a08); clear, CControlManager::lock instead of SetTarget.
    const auto home = player->getPosition();
    const auto playerHealth = player->getHealth();
    auto &controls = session.host().controlManager();
    const bool locked = controls.isLocked();
    if (locked)
        controls.unlock();
    player->setPosition(ahead(500.0f));
    player->carState().carState = 1;
    launch(10.0f);
    const auto stood = player->characterPhysics()->actor().body()->GetPosition();
    require(drive([&] { return (player->characterPhysics()->actor().body()->GetPosition() - stood).Length() > 0.5f; }) != 0 &&
                !player->lastHitVehicleWord() && player->getHealth() == playerHealth && !controls.isLocked(),
            "OG-641: PlayerTest +372 refuses the hit");
    player->carState().carState = 0;
    player->setPosition(ahead(500.0f));
    launch(10.0f);
    const auto onPlayer = drive([&] { return player->lastHitVehicleWord() != nullptr; });
    require(onPlayer != 0 && player->lastHitVehicleWord() == &car->ownerIdentity() && controls.isLocked() &&
                player->hitByCar384 && player->getHealth() < playerHealth,
            "OG-641: the car hits the Player: +196, CControlManager::lock, Character::hitByCar");

    // An NPC against a body without an owner (a Plane): Add's retarget 0x320500..0x3205da and the reissued run.
    auto &walker = pedestrian();
    launch(0.0f);
    const std::array<float, 3> beside{spot[0] + 2000.0f, spot[1], spot[2]};
    walker.setPosition(beside);
    b2BodyDef wallBody;
    wallBody.position.Set(beside[0] / 100.0f + 1.6f, beside[1] / 100.0f);
    b2PolygonDef wallShape;
    wallShape.SetAsBox(1.0f, 4.0f);
    RetailPhysicsBodyData plane{nullptr, std::nullopt, {-100000.0f, 100000.0f, 0, 0}, false};
    wallBody.userData = &plane;
    auto *wall = world.CreateBody(&wallBody);
    wall->CreateShape(&wallShape);
    walker.flags356Word() |= 4u;
    walker.movementState().destinationCm = {0, 0, 0};
    walker.movementState().destinationLimitSquared = 0;
    auto *walking = walker.characterPhysics()->actor().body();
    std::array<float, 3> at{};
    eligible.clear();
    std::size_t turned = 0;
    for (std::size_t step = 1; step <= 60 && !turned; ++step) {
        walking->WakeUp();
        walking->SetLinearVelocity(b2Vec2(5.0f, 0.0f));
        at = walker.getPosition();
        RetailWorldUpdate(world, session.worldStep()).advance(17, eligible);
        if (walker.movementState().destinationCm != RetailActorHeadingPoint{0, 0, 0})
            turned = step;
    }
    const auto to = walker.movementState().destinationCm;
    require(turned != 0 && std::abs(to[0] - at[0]) < 1.0f && std::abs(std::abs(to[1] - at[1]) - 500.0f) < 1.0f,
            "OG-641: retargetNpc's Character::setDestination, 500 cm along the wall");
    require(walker.movementState().destinationLimitSquared == 100 * 100,
            "OG-641: Add 0x3205b4 / Persist 0x31d89a pass the limit 100; setDestination 0x2f2105 stores its square");
    require((walker.flags240() & 0xffu) == 4u, "OG-641: +356 & 4 reissues Character::runToLocation 0x2f3fa5");
    world.DestroyBody(wall);

    events.detach(22, &killed);
    events.refresh();
    player->lastHitVehicleWord() = nullptr;
    player->hitByCar384 = false;
    player->setHealth(playerHealth);
    player->setPosition(home);
    if (!locked)
        controls.unlock();
    car->clean();
    std::cout << "OG-641 car contacts in the session's world: NPC hurt (step " << slow << ", clip " << clip
              << "), NPC killed by the player's car (step " << fast << "), Player hit (step " << onPlayer
              << "), NPC retargeted at a Plane (step " << turned << ")\n";
}

// OG-644: a Character or a Rocket on the retail city's Jump ramps, in the session's own PhysicAttributes::s_world. Nothing
// here calls the filter: RetailWorldUpdate steps the bodies the objects made for themselves, and b2World's session
// ContactFilter (ShouldCollide 0x31dc7d) calls SetCurrentJumpShape 0x31ccf1 on the PhysicAttributes of the one that
// enters. Heights are read as each owner reads them: PlayerTest::Update's floor (0x3053bc), NPC::Update (0x2fff8c) and
// Rocket::Update 0x32fde9.
void retailCharactersOnRamps(RetailWorldSession &session, RetailGameObjectManager &manager) {
    auto &world = session.physics().world();
    auto &statics = *session.collisionBodies();
    auto &terrain = *session.terrain();
    const auto &node = terrain.heightmapNode();
    auto *player = session.player().get();
    using Point = std::array<float, 3>;
    struct Ramp {
        std::int32_t collision;
        const RetailJumpSurfaceDefinition *definition;
        std::array<Point, 4> quad;     // cm, the shape's vertices through the body transform, the authored heights
        Point centre{};
        std::array<float, 2> along{};  // the body's col2: the direction ShouldCollide accepts
        float half = 0;                // half the extent along it, cm
    };
    std::vector<Ramp> ramps;
    for (std::size_t c = 0; c < statics.size(); ++c) {
        const auto collision = static_cast<std::int32_t>(c);
        for (std::size_t i = 0; i < statics.definitions(collision); ++i) {
            if (!statics.fresh(collision, i) || !statics.definition(collision, i).metadata.jumpSurface)
                continue;
            Ramp ramp{collision, &statics.definition(collision, i), {}, {}, {}, 0};
            const auto &d = *ramp.definition;
            const b2XForm pose(d.body.position, b2Mat22(d.body.angle));
            for (std::size_t k = 0; k < 4; ++k) {
                const auto p = b2Mul(pose, d.polygon.vertices[k]);
                ramp.quad[k] = {p.x * 100.0f, p.y * 100.0f, d.metadata.heightsCm[k]};
                for (std::size_t a = 0; a < 3; ++a)
                    ramp.centre[a] += ramp.quad[k][a] * 0.25f;
            }
            ramp.along = {pose.R.col2.x, pose.R.col2.y};
            for (const auto &p : ramp.quad)
                ramp.half = std::max(ramp.half, (p[0] - ramp.centre[0]) * ramp.along[0] + (p[1] - ramp.centre[1]) * ramp.along[1]);
            ramps.push_back(ramp);
        }
    }
    require(ramps.size() == 11, "OG-644: the retail city's Jump markers: " + std::to_string(ramps.size()));
    // The ramp's own height under a point: the plane of corners 0..2; empty outside the quad.
    const auto plane = [](const Ramp &ramp, float x, float y) -> std::optional<float> {
        const auto &q = ramp.quad;
        for (std::size_t k = 0; k < 4; ++k) {
            const auto &a = q[k], &b = q[(k + 1) & 3];
            if ((b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]) < 0.0f)
                return std::nullopt;
        }
        const double ux = q[1][0] - q[0][0], uy = q[1][1] - q[0][1], uz = q[1][2] - q[0][2];
        const double vx = q[2][0] - q[0][0], vy = q[2][1] - q[0][1], vz = q[2][2] - q[0][2];
        const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        return static_cast<float>(q[0][2] - (nx * (x - q[0][0]) + ny * (y - q[0][1])) / nz);
    };
    struct Ground {
        std::uint16_t buffer, triangle;
        Point point;
    };
    // The heightmap triangle under a point, the nearest to `z`.
    const auto ground = [&](float x, float y, float z) {
        std::optional<Ground> best;
        for (std::size_t b = 0; b < node.mesh->buffers.size(); ++b) {
            const auto &indices = node.mesh->buffers[b].indices;
            for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
                std::array<Point, 3> v;
                for (std::size_t k = 0; k < 3; ++k)
                    for (std::size_t a = 0; a < 3; ++a)
                        v[k][a] = node.mesh->positions.at(indices[t + k])[a] + node.absoluteTranslationCm[a];
                const float area = (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - (v[1][1] - v[0][1]) * (v[2][0] - v[0][0]);
                const float w1 = ((x - v[0][0]) * (v[2][1] - v[0][1]) - (y - v[0][1]) * (v[2][0] - v[0][0])) / area;
                const float w2 = ((v[1][0] - v[0][0]) * (y - v[0][1]) - (v[1][1] - v[0][1]) * (x - v[0][0])) / area;
                if (!(w1 >= 0 && w2 >= 0 && w1 + w2 <= 1))
                    continue;
                const float h = v[0][2] + w1 * (v[1][2] - v[0][2]) + w2 * (v[2][2] - v[0][2]);
                if (!best || std::abs(h - z) < std::abs(best->point[2] - z))
                    best = Ground{static_cast<std::uint16_t>(b), static_cast<std::uint16_t>(t), {x, y, h}};
            }
        }
        require(best.has_value(), "OG-644: no retail heightmap triangle beside a ramp");
        return *best;
    };
    const auto before = [](const Ramp &ramp, float cm) { // `cm` short of the ramp's low edge along its direction
        return std::array<float, 2>{ramp.centre[0] - ramp.along[0] * (ramp.half + cm),
                                    ramp.centre[1] - ramp.along[1] * (ramp.half + cm)};
    };
    // How far before the low edge a body of radius 50 cm is clear of the ramp's broad-phase box: a pair made while the body
    // rests (a placement inside the box of a diagonal ramp) has no velocity along the ramp, and the ramp's edge blocks it.
    const auto approach = [&](const Ramp &ramp) {
        for (float cm = 120.0f;; cm += 10.0f) {
            const auto p = before(ramp, cm);
            for (std::size_t a = 0; a < 2; ++a) {
                float low = ramp.quad[0][a], high = low;
                for (const auto &q : ramp.quad)
                    low = std::min(low, q[a]), high = std::max(high, q[a]);
                if (p[a] < low - 70.0f || p[a] > high + 70.0f)
                    return cm;
            }
        }
    };
    const auto start = [&](const Ramp &ramp, float cm) {
        const auto p = before(ramp, cm);
        float low = ramp.quad[0][2];
        for (const auto &q : ramp.quad)
            low = std::min(low, q[2]);
        return ground(p[0], p[1], low);
    };
    auto &eligible = session.eligibleVehicles();
    eligible.clear();
    const auto step = [&] { RetailWorldUpdate(world, session.worldStep()).advance(17, eligible); };

    struct Walk {
        std::size_t over = 0, raised = 0;
        float top = 0;
    };
    // One Character over one ramp: `update` is its height query's owner after a world step; it returns the height.
    const auto cross = [&](const Ramp &ramp, const std::string &who, RetailCharacter &character,
                           RetailPhysicsOwnerState &identity, const std::function<float()> &update) {
        auto &actor = character.characterPhysics()->actor();
        auto &height = actor.heightController();
        const auto &jump = actor.jumpController()->state();
        const float run = approach(ramp);
        const auto from = start(ramp, run);
        height.init(from.buffer, from.triangle, from.point);
        character.setPosition(from.point);
        // The same PhysicAttributes without a jump state: the ordinary ground.
        RetailHeightController flat(terrain, world, 1);
        flat.init(from.buffer, from.triangle, from.point);
        require(!jump.enabled, "OG-644: " + who + " before a ramp has no jump shape");
        Walk walk;
        bool entered = false;
        const auto steps = static_cast<std::size_t>((ramp.half * 2.0f + run + 280.0f) / 5.0f);
        for (std::size_t s = 0; s < steps; ++s) {
            actor.body()->WakeUp();
            actor.body()->SetLinearVelocity(b2Vec2(3.0f * ramp.along[0], 3.0f * ramp.along[1]));
            step();
            const float h = update();
            const auto p = character.getPosition();
            const float ordinary = flat.height({p[0], p[1], p[2]}, 0, false);
            const auto on = plane(ramp, p[0], p[1]);
            if (jump.enabled && !entered) {
                entered = true;
                require(jump.opaqueJumpFlag == ramp.definition->metadata.opaqueJumpFlag, "OG-644: +0x71 = the marker's ID");
                for (std::size_t k = 0; k < 4; ++k)
                    for (std::size_t a = 0; a < 3; ++a)
                        require(std::abs(jump.quadCm[k][a] - ramp.quad[k][a]) < 0.1f,
                                "OG-644: SetCurrentJumpShape copies the ramp's corners to " + who + "'s PhysicAttributes");
            }
            if (on && entered) {
                ++walk.over;
                walk.raised += *on > ordinary + 5.0f;
                walk.top = std::max(walk.top, h - ordinary);
                require(std::abs(h - std::max(*on, ordinary)) < 0.5f && identity.currentJumpState == 1,
                        "OG-644: " + who + " stands on the higher of the ramp and the ground: " + std::to_string(h) +
                            ", ramp " + std::to_string(*on) + ", ground " + std::to_string(ordinary));
            } else if (!on) {
                require(std::abs(h - ordinary) < 0.5f && identity.currentJumpState == 0,
                        "OG-644: " + who + " beside the ramp stands on the ground");
            }
        }
        require(entered && jump.enabled,
                "OG-644: " + who + " entered the ramp, and 1500 cm keep the shape: entered " + std::to_string(entered) +
                    ", at (" + std::to_string(character.getPosition()[0]) + ", " + std::to_string(character.getPosition()[1]) +
                    "), ramp centre (" + std::to_string(ramp.centre[0]) + ", " + std::to_string(ramp.centre[1]) + "), half " +
                    std::to_string(ramp.half) + ", collision " + std::to_string(ramp.collision) + ", steps over " +
                    std::to_string(walk.over));
        require(walk.over > 0 && walk.raised > 0 && !plane(ramp, character.getPosition()[0], character.getPosition()[1]),
                "OG-644: " + who + " walked over the ramp and off it");
        // GetJumpHeight 0x31a926: a height query from 1500 cm or more clears +0x70 and +0x74.
        const auto away = start(ramp, 1600.0f);
        height.init(away.buffer, away.triangle, away.point);
        character.setPosition(away.point);
        const auto &kept = jump;
        require(kept.enabled, "OG-644: Init 0x3200f9 and SetPosition keep the shape");
        actor.body()->SetLinearVelocity(b2Vec2(0.0f, 0.0f));
        require(std::abs(update() - away.point[2]) < 0.5f && !jump.enabled && identity.currentJumpState == 0,
                "OG-644: " + who + " 1500 cm away: the ramp is dropped");
        return walk;
    };

    const auto home = player->getPosition();
    const auto playerHealth = player->getHealth();
    RetailActorFloorState floor;
    const auto playerUpdate = [&] {
        player->updateSceneNode(); // GS3DStuff::update 0x2e0ad2, then PlayerTest::Update 0x3053a8..0x3053ee
        updateRetailActorFloor(floor, player->sceneNode()->root(), player->characterPhysics()->actor().heightController(),
                               player->movementState().animation);
        return floor.heightCm;
    };
    auto &npc = dynamic_cast<RetailNpc &>(manager.spawnGameObject(54));
    npc.onSpawn(); // Character::OnSpawn -> NPC::init -> Character::initPhysic
    if (!npc.linked())
        manager.lists().add(npc, 0);
    const auto npcUpdate = [&] {
        npc.updateSceneNode();
        npc.update(17);
        return npc.characterPhysics()->actor().heightController().state(0).cached[2]; // GetHeight's result
    };
    std::size_t crossed = 0, exploded = 0;
    float top = 0;
    std::vector<RetailRocketObject *> rockets;
    for (const auto &ramp : ramps) {
        const bool made = statics.bodies(ramp.collision).empty();
        if (made)
            statics.create(ramp.collision); // GS3DStuff::updateVisibility's CreateBody / CreateShape
        const auto distant = start(ramp, 1600.0f).point;
        npc.setPosition(distant);
        const auto a = cross(ramp, "the Player", *player, session.playerOwner(), playerUpdate);
        player->setPosition({distant[0] + 300.0f, distant[1], distant[2]});
        const auto b = cross(ramp, "an NPC", npc, npc.physicsIdentity(), npcUpdate);
        npc.setPosition(distant);
        require(a.top > 5.0f && std::abs(a.top - b.top) < 5.0f, "OG-644: the Player and the NPC climb alike");
        top = std::max(top, a.top);
        crossed += 2;

        // Against the ramp's direction ShouldCollide takes no shape (0x31ddcc / 0x31de1e: the velocity along col2 is not above 0).
        auto &body = *player->characterPhysics()->actor().body();
        const Point beyond{ramp.centre[0] + ramp.along[0] * (ramp.half + 120.0f),
                           ramp.centre[1] + ramp.along[1] * (ramp.half + 120.0f), ramp.centre[2]};
        player->setPosition(ground(beyond[0], beyond[1], beyond[2]).point);
        for (std::size_t s = 0; s < 40; ++s) {
            body.WakeUp();
            body.SetLinearVelocity(b2Vec2(-3.0f * ramp.along[0], -3.0f * ramp.along[1]));
            step();
        }
        require(!player->characterPhysics()->actor().jumpController()->state().enabled,
                "OG-644: the ramp's distant end gives no jump shape");
        body.SetLinearVelocity(b2Vec2(0.0f, 0.0f));

        // A Rocket launched level at the ramp: Rocket::Update explodes it where the ramp reaches its height.
        const auto pad = start(ramp, approach(ramp) + 30.0f);
        player->setPosition({distant[0], distant[1] + 300.0f, distant[2]});
        player->characterPhysics()->actor().heightController().init(pad.buffer, pad.triangle, pad.point); // SetPhysicInfo's source
        auto &rocket = dynamic_cast<RetailRocketObject &>(manager.createGameObjectFromMetatype(126));
        rockets.push_back(&rocket);
        const float level = pad.point[2] + a.top * 0.5f;
        rocket.setPosition({pad.point[0], pad.point[1], level});
        rocket.launch({ramp.along[0], ramp.along[1], 0.0f});
        auto &attributes = session.rocketHost().physics(rocket, "OG-644");
        const auto &jump = attributes.jumpController().state();
        require(!jump.enabled, "OG-644: a launched Rocket before the ramp has no jump shape");
        RetailHeightController flat(terrain, world, 1);
        flat.init(pad.buffer, pad.triangle, pad.point);
        bool entered = false, hit = false;
        for (std::size_t s = 0; s < 240 && !hit; ++s) {
            step();
            rocket.update(17);
            hit = (rocket.flags() & 16u) != 0;
            entered = entered || jump.enabled;
            const auto p = rocket.getPosition();
            const auto on = plane(ramp, p[0], p[1]);
            if (hit)
                require(entered && on && *on >= p[2] - 0.5f && flat.height(p, 0, false) < p[2] - 5.0f &&
                            attributes.ownerIdentity().currentJumpState == 1,
                        "OG-644: the Rocket explodes on the ramp, above the ground");
            else
                require(!on || !entered || *on < p[2] + 0.5f, "OG-644: the Rocket flies through the ramp");
        }
        require(hit, "OG-644: the ramp stops the Rocket");
        ++exploded;
        rocket.rocket().body()->SetLinearVelocity(b2Vec2(0.0f, 0.0f));
        rocket.setPosition(distant);
        rocket.rocket().body()->SetXForm(b2Vec2(distant[0] / 100.0f, distant[1] / 100.0f), 0.0f);
        if (made)
            statics.destroy(ramp.collision);
    }
    require(crossed == 22 && exploded == 11, "OG-644: every retail ramp");
    player->setHealth(playerHealth);
    player->setPosition(home);
    npc.setPosition(home);
    std::cout << "OG-644 ramps in the session's world: " << ramps.size() << " retail Jump markers, " << crossed
              << " Character crossings (up to " << top << " cm above the ground), " << exploded << " Rockets\n";
}

// OG-200 (K23): the session's ContactListener host and GS3DStuff::updateVisibility host over the retail
// world. Every loaded Vehicle and NPC answers its own Box2D owner identity with its own records and
// reads; the session's ContactListener counts a Vehicle sensor contact through the production host
// (Add / Remove over Box2D bodies carrying the objects' identities) and accumulates an NPC's Persist
// normal; the visibility host's city graph is the step-4 graph (BuildRootNodes' hidden nodes, the
// compile's detached mesh nodes), AddRenderables walks it, and dynamicScene reads the session's scene.
void retailContactsVisibility(RetailWorldSession &session, RetailGameObjectManager &manager) {
    auto &contacts = session.contactHost();
    const auto same = [](RetailContactVector a, const std::array<float, 3> &b) {
        return a.x == b[0] && a.y == b[1] && a.z == b[2];
    };
    std::vector<RetailVehicle *> vehicles;
    std::vector<RetailNpc *> npcs;
    for (std::int32_t list = 0; list < 3; ++list)
        for (auto *entry = manager.lists().first(list); entry; entry = entry->next()) {
            if (auto *vehicle = dynamic_cast<RetailVehicle *>(entry))
                vehicles.push_back(vehicle);
            if (auto *npc = dynamic_cast<RetailNpc *>(entry))
                npcs.push_back(npc);
        }
    require(!vehicles.empty(), "OG-200: the retail world loaded Vehicles");
    std::size_t placed = 0;
    for (auto *vehicle : vehicles) {
        auto &owner = vehicle->ownerIdentity();
        require(&contacts.object(owner) == vehicle && &contacts.vehicle(owner) == &vehicle->contactState() &&
                    contacts.metatype(owner) == vehicle->metatype() && contacts.dead(owner) == vehicle->isDead() &&
                    contacts.speed(owner) == retailLevelObjectGetSpeed(*vehicle),
                "OG-200 K23: a retail Vehicle answers its owner identity with its own record and reads");
        bool positioned = true;
        try {
            const auto p = vehicle->getPosition();
            require(same(contacts.position(owner), p) && same(contacts.front(owner), vehicle->getFront()) &&
                        same(contacts.right(owner), vehicle->getRight()),
                    "OG-200 K23: GetPosition / GetFront / GetRight of a retail Vehicle");
        } catch (const std::runtime_error &) {
            positioned = false;
        }
        placed += positioned;
        require(rejection([&] { contacts.npc(owner); }) != "" && rejection([&] { contacts.health(owner); }) != "",
                "OG-200 K23: a Vehicle has no NPC record and no Character health");
    }
    std::size_t loadedNpcs = 0;
    for (auto *npc : npcs) {
        auto &owner = npc->physicsIdentity();
        require(&contacts.object(owner) == npc && contacts.health(owner) == npc->getHealth() &&
                    contacts.dying(owner) == npc->isDying() && contacts.metatype(owner) == npc->metatype() &&
                    same(contacts.destination(owner), npc->movementState().destinationCm),
                "OG-200 K23: a retail NPC answers its owner identity with its Character reads");
        if (rejection([&] { contacts.npc(owner); }) == "") {
            require(&contacts.npc(owner) == &npc->contactState(), "OG-200 K23: the NPC record is RetailNpc::contactState");
            ++loadedNpcs;
        }
    }
    require(contacts.playerOwner() == &session.playerOwner() &&
                &contacts.object(session.playerOwner()) == session.player().get(),
            "OG-200 K23: GetPlayer()+4 is the session's Player owner identity");
    // The session's ContactListener over Box2D bodies whose user data names a retail object (the
    // listener dispatches on the owner identity's category, which the object's own CreateBody /
    // PhysicAttributes wrote: an object without its body is not dispatched, as in the original).
    b2AABB bounds;
    bounds.lowerBound.Set(-2000.0f, -2000.0f);
    bounds.upperBound.Set(2000.0f, 2000.0f);
    b2World world(bounds, b2Vec2(0, 0), true);
    const auto shape = [&](RetailPhysicsBodyData *user, bool sensor) {
        b2BodyDef body;
        body.userData = user;
        b2CircleDef circle;
        circle.radius = 0.5f;
        circle.isSensor = sensor;
        return world.CreateBody(&body)->CreateShape(&circle);
    };
    std::string listened;
    RetailVehicle *bodied = nullptr; // Vehicle::CreateBody 0x30fac9 wrote its identity (s_type 3)
    for (auto *candidate : vehicles)
        if (candidate->ownerIdentity().levelCategory == 3) {
            bodied = candidate;
            break;
        }
    if (bodied) {
        auto &record = bodied->contactState();
        const auto saved = record;
        record.turnSoundPlaying = true; // a horn already sounding: Add only counts (no Player test)
        RetailPhysicsBodyData data{&bodied->ownerIdentity(), std::nullopt, {0, 0, 0, 0}, false};
        b2ContactPoint point{};
        point.shape1 = shape(&data, true);
        point.shape2 = shape(nullptr, false);
        point.normal.Set(1, 0);
        session.contactListener().Add(&point);
        const auto added = record.sensorContactCount;
        session.contactListener().Remove(&point);
        const auto removed = record.sensorContactCount;
        record = saved;
        require(added == saved.sensorContactCount + 1 && removed == saved.sensorContactCount,
                "OG-200 K23: ContactListener Add / Remove count a retail Vehicle's sensor contacts (+784)");
        listened += " Vehicle sensor Add / Remove;";
    } else {
        listened += " no Vehicle has its CreateBody identity (OG-196: CreateBody stops at the K08 SetMaterialType "
                    "blocker);";
    }
    RetailNpc *bodiedNpc = nullptr; // NPC PhysicAttributes (s_type 5) with NPC::Load's +428
    for (auto *candidate : npcs)
        if (candidate->physicsIdentity().levelCategory == 5 &&
            rejection([&] { contacts.npc(candidate->physicsIdentity()); }).empty()) {
            bodiedNpc = candidate;
            break;
        }
    if (bodiedNpc) {
        auto &state = bodiedNpc->contactState();
        const auto before = state.accumulatedNormal;
        const bool eligible = (state.state428 >= 0 && state.state428 <= 2) && !state.hasPathToFollow;
        state.accumulatedNormal = {0, 0, 0};
        RetailPhysicsBodyData npcData{&bodiedNpc->physicsIdentity(), std::nullopt, {0, 0, 0, 0}, false};
        b2ContactPoint persist{};
        persist.shape1 = shape(&npcData, false);
        persist.shape2 = shape(nullptr, false);
        persist.normal.Set(0.6f, 0.8f);
        session.contactListener().Persist(&persist);
        const auto accumulated = state.accumulatedNormal;
        state.accumulatedNormal = before;
        require(eligible ? (accumulated.x == 0.6f && accumulated.y == 0.8f && accumulated.z == 0.0f)
                         : (accumulated.x == 0.0f && accumulated.y == 0.0f),
                "OG-200 K23: Persist accumulates an eligible retail NPC's contact normal (+296)");
        listened += std::string(" NPC Persist (") + (eligible ? "eligible" : "not eligible") + ");";
    } else {
        listened += " no NPC with a PhysicAttributes identity and +428;";
    }
    // The Player's identity (PlayerTest's PhysicAttributes, s_type[254] = 8) against a body without
    // user data: Add reaches no game binding.
    {
        RetailPhysicsBodyData playerData{&session.playerOwner(), std::nullopt, {0, 0, 0, 0}, false};
        b2ContactPoint point{};
        point.shape1 = shape(&playerData, false);
        point.shape2 = shape(nullptr, false);
        point.normal.Set(1, 0);
        session.contactListener().Add(&point);
        session.contactListener().Remove(&point);
        listened += " Player Add / Remove.";
    }
    std::cout << "OG-200 K23 contacts: " << vehicles.size() << " Vehicles (" << placed << " with a scene), "
              << npcs.size() << " NPCs (" << loadedNpcs << " with NPC::Load's +428), "
              << contacts.cachedOwners() << " cached owners; session listener:" << listened << '\n';

    // GS3DStuff::updateVisibility's scene host over the step-4 city.
    auto &visibility = session.visibilityHost();
    const auto &city = *session.visibilityWorld();
    const auto &stream = *session.batchStream();
    const auto n = visibility.cityNodes();
    require(n == city.graph.size() && visibility.bulletManagerNode() == n, "OG-200 K23: N city nodes");
    // Step 4: BuildRootNodes' hidden roots; SetVisibility(city, true) shows the mesh / skinned ones again
    // (materials), the moved billboard roots and the LOD roots stay hidden.
    std::set<std::uint32_t> hidden(city.roots.billboardNodes.begin(), city.roots.billboardNodes.end());
    std::size_t lodRoots = 0;
    for (const auto node : city.roots.hiddenNodes)
        if (city.graph[node].type == retailVisibilityLodType && hidden.insert(node).second)
            ++lodRoots;
    std::set<std::uint32_t> detached(stream.registeredNodes.begin(), stream.registeredNodes.end());
    // OG-327: the world update now passes ScriptManager::update and runs row 16, GS3DStuff::updateVisibility
    // 0x2dd7e1 (OG-279b: it completes): that pass shows its SceneNodes and, through
    // GS3DStuff::AddRenderables(any type) 0x2dc20d, their subtrees (the pass's renderables).
    std::set<std::uint32_t> shown;
    if (const auto *pass = session.visibilityPass())
        for (const auto &node : pass->frame().renderables)
            if (node)
                shown.insert(*node);
    std::size_t edges = 0;
    for (std::uint32_t i = 0; i < n; ++i) {
        require(visibility.type(i) == city.graph[i].type &&
                    visibility.visible(i) == (hidden.count(i) == 0 || shown.count(i) != 0),
                "OG-200 K23: getType / IsVisible of the step-4 graph (and the row-16 pass's SceneNodes)");
        const auto kids = visibility.children(i);
        for (const auto child : kids)
            require(detached.count(child) == 0, "OG-200 K23: the compile drawAll detached its mesh nodes");
        require(kids.size() + static_cast<std::size_t>(std::count_if(
                                  city.graph[i].children.begin(), city.graph[i].children.end(),
                                  [&](std::uint32_t c) { return detached.count(c) != 0; })) ==
                    city.graph[i].children.size(),
                "OG-200 K23: the remaining children in graph order");
        edges += kids.size();
    }
    // AddRenderables(root, mesh) over every billboard root: the mesh nodes of the attached subtrees.
    std::size_t meshes = 0;
    for (const auto root : city.roots.billboardNodes) {
        std::vector<RetailVisibilityEntry> list;
        retailVisibilityAddRenderables(visibility, root, list, retailVisibilityMeshType);
        for (const auto &entry : list)
            require(entry && visibility.type(*entry) == retailVisibilityMeshType && detached.count(*entry) == 0,
                    "OG-200 K23: AddRenderables(mesh) pushes attached mesh nodes");
        meshes += list.size();
    }
    std::cout << "OG-200 K23 visibility: " << n << " city nodes (" << hidden.size() << " hidden: "
              << city.roots.billboardNodes.size() << " billboard roots, " << lodRoots << " LOD roots; " << detached.size()
              << " detached, " << edges << " attached edges), AddRenderables(mesh) over "
              << city.roots.billboardNodes.size() << " billboard roots: " << meshes << " meshes\n";
}

// OG-200 K23's dynamicScene diagnostic. OG-390 review: it runs after retailUpdateRows. dynamicScene restarts the host's
// dynamic identities (N + 1 ..., numbered as the pass meets them), and only GS3DStuff::updateVisibility calls it in
// the session, rebuilding +0x3ac in the same pass. Called between a pass and the next drawAll, as it was before row 16,
// it leaves the lent renderable list naming identities this host no longer binds, a state the original (node
// pointers) cannot reach. Row 16's drawAll walks the load loop's last list, so this check follows it.
void retailVisibilityDynamicScene(RetailWorldSession &session, RetailGameObjectManager &manager) {
    auto &visibility = session.visibilityHost();
    const auto &city = *session.visibilityWorld();
    const auto n = visibility.cityNodes();
    std::string scene = "ok";
    try {
        const auto dynamic = visibility.dynamicScene();
        std::size_t list0 = 0;
        for (auto *entry = manager.lists().first(0); entry; entry = entry->next())
            ++list0;
        require(dynamic.objects.size() == list0 && dynamic.lights == city.lights &&
                    dynamic.skyBox.has_value() == session.boundary().skyBoxNode().has_value() &&
                    (dynamic.bulletManager == std::optional<std::uint32_t>(n)) ==
                        (session.boundary().bulletManager() != nullptr),
                "OG-200 K23: dynamicScene reads GetFirst(0), the boundary's nodes and GS3DStuff::lightsNodes");
        if (dynamic.skyBox)
            require(visibility.type(*dynamic.skyBox) == retailVisibilitySkyBoxType && visibility.children(*dynamic.skyBox).empty(),
                    "OG-200 K23: the sky box node");
        scene = "ok: " + std::to_string(dynamic.objects.size()) + " list-0 objects, " + std::to_string(dynamic.lights.size()) +
                " lights";
    } catch (const std::exception &e) {
        scene = std::string("stops: ") + e.what();
    }
    std::cout << "OG-200 K23 dynamicScene (after row 16): " << scene << '\n';
}

// OG-266: GSFailure / GSBustedMenu (OG-256) on the application StateMachine over the session's hosts, pushed
// through the K31 hook (RetailWorldSession::missionFlowStates) by the ScriptManager s_failure block (K29
// enterFailure, forwarded to its K31 owner), with the application ScriptManager bound: RetailScriptManager,
// the K31 RetailWorldMissionManagerHost and the K29 RetailWorldScriptManagerHost over the session and the
// retail setup sprites. OG-385: the application MenuManager is MenuRuntime's, so its +0xbc MenuFX is the
// production one (newmenu.swf) and every MenuManager call of the block and the state ctors completes.
//
// OG-385: ScriptManager::getInstance 0x33d361 is the application's singleton for the whole run (the original never
// unbinds it): FailureScriptManager is that binding, as vulkan.cpp's ApplicationWorld holds it (the session host's
// ScriptManager instance role is played here by the K29 / K31 hosts over a RetailScriptManager). It is created by
// retailFailureStates and outlives the session: Application::Quit 0x2d4cd0's popState loop (~RetailWorldSession)
// reaches ScriptManager::resume 0x33cffd from GSFailure::dtor, GSBlockingTutorial::dtor 0x2e0cd1 and
// GSBustedMenu::dtor 0x2e0f91.
struct FailureScriptManager {
    FailureScriptManager(Application &app, RetailWorldSession &session)
        : resolve([&session]() -> RetailWorldSession & { return session; }), flowSession(resolve),
          // MenuManager::hideDialogArrow 0x2e41a9: the production MenuRuntime's RenderFX "dialogArrow" (vulkan.cpp).
          flowMenu(app.menu, [&app](bool visible) { app.menuRuntime.setDialogArrow(visible); }),
          setupObjects([this]() -> RetailWorldScriptManagerHost & { return *k29; }),
          flowOwners{flowSession, flowMenu, setupObjects, session.missionFlowStates(), app.hudSprites,
                     [] { return std::array<std::int32_t, 2>{480, 320}; }},
          reviveHost(flowOwners), k31(flowOwners, reviveHost), k29Session(resolve, session.npcVehicles()),
          k29(std::make_unique<RetailWorldScriptManagerHost>(
              RetailWorldScriptManagerOwners{k29Session, app.menu, app.touch, session.host().events(), app.inCutscene,
                                             session.hud(), app.hudSprites, session.missionHost(), k31},
              loadRetailScriptManagerSprites(app.files, 480))),
          instance(scriptManager, *k29, k31) {}
    std::function<RetailWorldSession &()> resolve;
    RetailWorldMissionFlowSessionBinding flowSession;
    RetailWorldMissionFlowMenuBinding flowMenu;
    RetailWorldScriptManagerSetupObjects setupObjects;
    const RetailWorldMissionFlowOwners flowOwners;
    RetailWorldReviveHost reviveHost;
    RetailWorldMissionManagerHost k31;
    RetailWorldScriptManagerSessionBinding k29Session;
    std::unique_ptr<RetailWorldScriptManagerHost> k29;
    RetailScriptManager scriptManager;
    RetailWorldScriptManagerInstanceBinding instance;
};

std::unique_ptr<FailureScriptManager> retailFailureStates(Application &app, RetailWorldSession &session) {
    require(session.gameState() && !session.failureState() && !session.bustedMenuState() &&
                &session.missionFlowStates().machine() == &app.stateMachine,
            "OG-266: no GSFailure / GSBustedMenu before the push; the hook is on the application StateMachine");
    auto &menuHost = app.menuRuntime.menuHost();
    const RetailFxRef texts = menuHost.findText("Texts");
    require(texts != nullptr && menuHost.textVisible(texts) && app.menu.getDepth() == 0,
            "OG-385: the production MenuFX: newmenu.swf's \"Texts\" is visible, no menu state pushed in game");
    auto rig = std::make_unique<FailureScriptManager>(app, session);
    auto &scriptManager = rig->scriptManager;
    session.bindScriptManager(&rig->instance);

    // ScriptManager::update's s_failure block (K29 enterFailure forwards it to K31): setState(State0),
    // MenuManager::popAll(false) (depth 0: nothing), Mission::idle, the camera-shake store, MenuManager::setText(2, -1)
    // (OG-385: newmenu.swf's txtCutsceneDialog, hidden), hideDialogArrow, the character AnimObject SetAnim(-1), then
    // its last statement, pushState<GSFailure> through the K31 hook.
    app.menuRuntime.setDialogArrow(true);
    const auto block = rejection([&] { rig->k29->enterFailure(); });
    auto *failure = session.failureState();
    const auto *animation = session.failureAnimation();
    require(block.empty() && !app.menuRuntime.dialogArrowVisible() && failure,
            "OG-266: the s_failure block runs to its pushState<GSFailure> on the production MenuFX: " + block);
    require(failure->entered() && failure->timer() == 1000 && failure->hasAnimation(),
            "OG-266: pushState<GSFailure> pushed and recorded GSFailure");
    require(scriptManager.isPaused() && !session.hud().isVisible() && !app.camera.touchScreenInputs && animation &&
                animation->frameLimit == 0 && (animation->animation == 4 || animation->animation == 5 ||
                                               animation->animation == 6),
            "OG-266: GSFailure::ctor (ScriptManager::pause, CHudManager::hide, setTouchScreenInputs(false), the "
            "AnimObject SetAnim(4 / 5 / 6, 0))");
    // GSFailure::update through the session's StateMachine step: the timer, the AnimObject over cinematics_hud.
    session.update(400.0);
    require(session.failureState() == failure && failure->timer() == 600, "OG-266: GSFailure::update's timer");
    failure->draw2d(&app.stateMachine);
    const auto draws = session.takeFailureDraws();
    require(!draws.empty() && draws.back().op == RetailGSFailureDraw::Op::animation,
            "OG-266: GSFailure::draw2d draws its AnimObject over the K29 cinematics_hud sprite");
    // popState: GSFailure::dtor (texts, the AnimObject, CHudManager::show, ScriptManager::resume, unlock, Stop).
    app.stateMachine.popState();
    require(!session.failureState() && !session.failureAnimation() && !scriptManager.isPaused() &&
                session.hud().isVisible() && session.gameState(),
            "OG-266: popState runs GSFailure::dtor and clears the record; GS3DStuff is the top again");

    // pushState<GSBustedMenu>: GSBustedMenu::ctor 0x2e0fb5 on the production MenuFX (OG-385): TouchScreenBase::clear,
    // ScriptManager::pause, CHudManager::hide, getDepth (0), the keep-weapons cost, MenuManager::hideTexts 0x2e4185
    // (RenderFX::SetVisible("Texts", false)), the "CopBribe" Dialog::SetMessage(0x305f) / ConfirmPayment::SetPrice(cost),
    // then its last statement MenuManager::push("CopBribe", false). OG-388: the push completes: MenuFX::PushMenu
    // (MenuState::Show, Menus::Confirm::GotFocus 0x2e8899: MenuState::GotFocus shows widget 0x1c, Widgets::Dialog::Show
    // +0x18 = -1; Menus::ConfirmPayment::GetWidget's SetListener(CopBribe); MenuManager::clearFocus; +0x6c = 0), then
    // MenuManager::push's UpdateLocalization (Widgets::ConfirmPayment::UpdateLocalization 0x2edfbd: the Confirm texts and
    // the priced "widgetConfirm.txtMessage").
    auto &menuFX = menuHost.menuFXStack();
    auto *bribe = menuFX.getState("CopBribe");
    auto *payment = menuFX.widget(0x1c);
    require(bribe && payment && menuFX.depth() == 0 && !payment->isVisible() && payment->listener == nullptr,
            "OG-388: the newmenu.swf CopBribe state and its widget 0x1c, idle");
    const auto busted = rejection([&] { session.missionFlowStates().pushBustedMenu(); });
    auto *bustedMenu = session.bustedMenuState();
    // The cost is WeaponManager::getKeepWeaponsWhenBustedCost 0x331a09 of the retail run's new-game WeaponManager,
    // where no MenuManager::s_WeaponShopData entry it sums is unlocked: 0.
    require(busted.empty() && bustedMenu && bustedMenu->entered() && bustedMenu->depth() == 0 &&
                bustedMenu->cost() == 0 &&
                scriptManager.isPaused() && !session.hud().isVisible() && !menuHost.textVisible(texts),
            "OG-266 / OG-388: GSBustedMenu::ctor runs to the end (hideTexts, the CopBribe push): " + busted);
    require(menuFX.depth() == 1 && app.menu.getDepth() == 1 && menuFX.getCurrentState() == bribe &&
                bribe->getDepth() == 1 && bribe->animState == 1 && bribe->byte(0x6c) == 0 &&
                !retailMenuConfirmConfirmed(bribe) && menuFX.host.visible(bribe->character),
            "OG-388: CopBribe is the one pushed state (depth 1, shown, focused, not confirmed)");
    require(payment->isVisible() && payment->isEnabled() && payment->listener == bribe && payment->word(0x14) == 0x305f &&
                payment->word(0x1c) == bustedMenu->cost() && payment->word(0x18) == -1 &&
                menuFX.host.visible(payment->character) && menuFX.renderFX.controllers[0].focus == nullptr &&
                !app.menu.isClearingFocus(),
            "OG-388: widget 0x1c (widgetConfirm) shown and enabled, listened to by CopBribe, message 0x305f, price = "
            "the keep-weapons cost, no pressed button; MenuManager::clearFocus left controller 0 unfocused");
    // OG-392: GSBustedMenu::update 0x2e11a5's two branches through the real event path. A newmenu.swf button release
    // goes RenderFX::SendEvent 0x3ef139 -> the RenderFX +0xc8 EventListener (MenuFX::OnEvent 0x3f02a9) ->
    // MenuState::OnEvent 0x2e8551 -> Widgets::Dialog::OnEvent 0x2ee061 (the "widgetConfirm.btn*" path: +0x18 = the
    // button, Notify(1)) -> Menus::Confirm::Notify 0x2e7591 (+0x6c = (+0x18 == 0xb), MenuManager::pop(true)); the next
    // StateMachine step runs GSBustedMenu::update (getDepth 0 <= its depth 0): confirmed, sound 0xd6 and
    // PlayerTest::subCash(cost); refused, sound 0xdb, WeaponManager::lockAllWeapons and the context armor cleared; then
    // StateMachine::popState (GSBustedMenu::dtor: showTexts, CHudManager::show, ScriptManager::resume).
    const auto release = [&](const char *path) {
        RetailFxEvent event;
        event.character = menuFX.host.find(path);
        require(event.character != nullptr, std::string("OG-392: newmenu.swf has ") + path);
        event.name = menuFX.fx.name(event.character);
        event.type = 6;
        menuFX.renderFX.sendEvent(event);
        return event;
    };
    auto &player = *session.player();
    const std::int32_t cash = player.weaponState().cash;
    const std::int32_t cost = bustedMenu->cost(); // read before popState deletes the state
    // The keep-weapons cost is 0 here, so the cash alone does not tell the branches apart: the context armor does
    // (only the refused branch clears it).
    const auto armor = static_cast<std::size_t>(player.context());
    const auto armorBefore = player.contextArmor[armor];
    player.contextArmor[armor] = 25;
    const auto yes = release("widgetConfirm.btnYes");
    require(yes.handled && payment->word(0x18) == 0xb && retailMenuConfirmConfirmed(bribe) && menuFX.depth() == 0 &&
                payment->listener == nullptr && session.bustedMenuState() == bustedMenu,
            "OG-392: a widgetConfirm.btnYes release confirms CopBribe (+0x18 = 0xb, +0x6c = 1) and pops it; GSBustedMenu "
            "waits for its update");
    session.update(16.0);
    require(!session.bustedMenuState() && session.gameState() && !scriptManager.isPaused() && session.hud().isVisible() &&
                menuHost.textVisible(texts) && player.weaponState().cash == cash - cost &&
                player.contextArmor[armor] == 25,
            "OG-392: GSBustedMenu::update's confirmed branch (subCash(cost), context armor kept) and popState");
    player.contextArmor[armor] = armorBefore; // the keep-weapons cost of the next push depends on it
    // Pushed again: refuse with btnNo.
    const auto refusedPush = rejection([&] { session.missionFlowStates().pushBustedMenu(); });
    bustedMenu = session.bustedMenuState();
    require(refusedPush.empty() && bustedMenu && menuFX.depth() == 1 && payment->listener == bribe &&
                payment->word(0x18) == -1 && bribe->byte(0x6c) == 0 && bustedMenu->cost() == cost,
            "OG-392: GSBustedMenu pushed again (CopBribe, no pressed button): " + refusedPush);
    player.contextArmor[static_cast<std::size_t>(player.context())] = 25;
    const auto no = release("widgetConfirm.btnNo");
    require(no.handled && payment->word(0x18) == 0xd && !retailMenuConfirmConfirmed(bribe) && menuFX.depth() == 0,
            "OG-392: a widgetConfirm.btnNo release refuses (+0x18 = 0xd, +0x6c = 0) and pops CopBribe");
    session.update(16.0);
    require(!session.bustedMenuState() && !scriptManager.isPaused() && menuHost.textVisible(texts) &&
                player.contextArmor[static_cast<std::size_t>(player.context())] == 0 &&
                player.weaponState().cash == cash - cost,
            "OG-392: GSBustedMenu::update's refused branch (lockAllWeapons, context armor 0, no cash change) and popState");
    // Pushed a third time for the rows below (GSBustedMenu stays under GSBlockingTutorial until Application::Quit).
    const auto finalPush = rejection([&] { session.missionFlowStates().pushBustedMenu(); });
    bustedMenu = session.bustedMenuState();
    require(finalPush.empty() && bustedMenu && menuFX.depth() == 1 && menuFX.getCurrentState() == bribe &&
                scriptManager.isPaused() && !menuHost.textVisible(texts),
            "OG-392: GSBustedMenu pushed a third time: " + finalPush);
    // OG-351: the K38 pushBlockingTutorial row (Script::execute's blocking ShowTutorial) pushes the session
    // tutorial owner's GSBlockingTutorial on the application StateMachine. GSBlockingTutorial::ctor 0x2e0cf5:
    // TouchScreenBase::clear, ScriptManager::pause, CHudManager::lock, MenuManager::popAll(false) (pops CopBribe:
    // Menus::Dialog::LostFocus 0x2e92b1 SetListener(NULL), whose Menus::Confirm::Notify(widget, 0) returns 0; MenuState::Hide
    // at depth 1 hides widget 0x1c), getDepth (0), hideTexts, then MenuManager::push("BlockingTutorial", false)
    // (OG-388: Menus::Tutorial::Show, Menus::BlockingTutorial::GotFocus 0x2e9229 shows widget 0x18 and listens to it,
    // Widgets::BlockingTutorial::UpdateLocalization 0x2ef8c5). It stays pushed above GSBustedMenu, owned and recorded.
    require(!session.blockingTutorialState() && !session.hud().isLocked(), "OG-351: no GSBlockingTutorial yet");
    auto *tutorial = menuFX.getState("BlockingTutorial");
    auto *tutoBlock = menuFX.widget(0x18);
    // Every original GSBlockingTutorial push sets the MenuManager tutorial ids first (Script::execute's blocking
    // ShowTutorial 0x339dbc: setTutorialIds, then pushState; _processWantedLevel 0x342e05: (0x3080, 0x3081)): the
    // push's Widgets::Tutorial::UpdateLocalization 0x2ef6f5 reads getString of both (the ctor's -1 pair would index
    // past the StringManager sheets).
    session.scriptHost().setTutorialIds(0x3080, 0x3081);
    const auto blocking = rejection([&] { session.scriptHost().pushBlockingTutorial(); });
    require(blocking.empty() && session.blockingTutorialState() && session.blockingTutorialState()->entered() &&
                session.blockingTutorialState()->depth() == 0 && scriptManager.isPaused() && session.hud().isLocked() &&
                !menuHost.textVisible(texts),
            "OG-351 / OG-388: GSBlockingTutorial::ctor runs to the end (lock, popAll, getDepth, hideTexts, push): " +
                blocking);
    require(menuFX.depth() == 1 && menuFX.getCurrentState() == tutorial && tutorial->getDepth() == 1 &&
                tutorial->animState == 1 && bribe->getDepth() == 0 && bribe->animState == 2 &&
                payment->listener == nullptr && !payment->isVisible(),
            "OG-388: popAll popped CopBribe (hidden, widget 0x1c released and hidden); BlockingTutorial is pushed");
    require(tutoBlock->isVisible() && tutoBlock->isEnabled() && tutoBlock->listener == tutorial &&
                menuFX.host.visible(tutoBlock->character) && menuFX.host.visible(tutorial->character),
            "OG-388: widget 0x18 (widgetTutoBlock) shown, enabled and listened to by BlockingTutorial");
    // OG-392: GSBlockingTutorial's dismissal through the same path: a "btnOk" release reaches
    // Widgets::BlockingTutorial::OnEvent 0x2eebc5 (Widgets::Tutorial::OnEvent leaves it unhandled; Notify(1)) ->
    // Menus::BlockingTutorial::Notify 0x2ea3b9 (MenuManager::pop(true), sound 0xd2); the next StateMachine step runs
    // GSBlockingTutorial::update 0x2e0c89 (getDepth 0 <= its depth 0): StateMachine::popState (its dtor: showTexts,
    // CHudManager::unlock, ScriptManager::resume). GSBustedMenu is the top again.
    auto *blockingState = session.blockingTutorialState();
    const auto ok = release("widgetTutoBlock.group.btnOk");
    require(ok.handled && menuFX.depth() == 0 && tutorial->getDepth() == 0 && tutoBlock->listener == nullptr &&
                session.blockingTutorialState() == blockingState,
            "OG-392: a widgetTutoBlock btnOk release pops BlockingTutorial; GSBlockingTutorial waits for its update");
    session.update(16.0);
    require(!session.blockingTutorialState() && session.bustedMenuState() == bustedMenu && !session.hud().isLocked() &&
                menuHost.textVisible(texts) && !scriptManager.isPaused(),
            "OG-392: GSBlockingTutorial::update pops it (unlock, showTexts, resume); GSBustedMenu is the top");
    // Pushed again for Application::Quit's popState loop below (same ctor as above).
    const auto blockingAgain = rejection([&] { session.scriptHost().pushBlockingTutorial(); });
    require(blockingAgain.empty() && session.blockingTutorialState() && menuFX.depth() == 1 &&
                menuFX.getCurrentState() == tutorial && tutoBlock->listener == tutorial && session.hud().isLocked() &&
                scriptManager.isPaused() && !menuHost.textVisible(texts),
            "OG-392: GSBlockingTutorial pushed again: " + blockingAgain);
    // Unbound application ScriptManager (a native condition: the original's getInstance never returns NULL):
    // pushState<GSFailure>'s ctor stops at ScriptManager::pause, naming the callee. The state is pushed, owned by
    // the machine and recorded (entered()); the binding is restored, as the application owns it.
    session.bindScriptManager(nullptr);
    const auto unbound = rejection([&] { session.missionFlowStates().pushFailure(); });
    require(unbound.find("unbound host: ScriptManager::pause 0x33d105") != std::string::npos && session.failureState(),
            "OG-266: GSFailure without the application ScriptManager: " + unbound);
    session.bindScriptManager(&rig->instance);
    std::cout << "OG-266 / OG-388: the s_failure block pushes GSFailure (updated, drawn and popped); on the production "
                 "MenuFX GSBustedMenu pushes CopBribe (price "
              << payment->word(0x1c) << "; OG-392: its btnYes / btnNo releases confirm and refuse through "
                 "RenderFX::SendEvent and GSBustedMenu::update pops it), GSBlockingTutorial pops it and pushes "
                 "BlockingTutorial (OG-392: its btnOk release dismisses GSBlockingTutorial, pushed again; MenuFX depth "
              << menuFX.depth() << ")\n";
    return rig;
}

// OG-385: Application::Quit 0x2d4cd0 over the retail run's loaded session: GSLoading::isGameLoaded (save),
// stopSoundThread, UnRegisterForUpdate and AchievementManager::clear are application steps this rig does not compose;
// then the popState loop (0x2d4d0a..0x2d4d1a) and GS3DStuff::tearDown (0x2d4d1c), which ~RetailWorldSession runs.
// The loop pops, top first: GSFailure (its dtor: setText(4 / 5 / 6, -1), CHudManager::show, ScriptManager::resume,
// unlock, Stop), GSBlockingTutorial (dtor 0x2e0cd1: MenuManager::showTexts 0x2e4161, CHudManager::unlock, resume),
// GSBustedMenu (dtor 0x2e0f91: showTexts, CHudManager::show 0x3235b1, resume) and GS3DStuff, every vt+0xc dtor before
// its vt+4 D0 (StateMachine::popState 0x2d63f9). showTexts is RenderFX::SetVisible("Texts", true) on the production
// MenuFX; resume is the strb 0 at ScriptManager +0x4c (RetailScriptManager::isPaused).
void retailRunTeardown(Application &app, RetailWorldSession *session, std::unique_ptr<FailureScriptManager> rig) {
    auto &menuHost = app.menuRuntime.menuHost();
    const RetailFxRef texts = menuHost.findText("Texts");
    auto &scriptManager = rig->scriptManager;
    require(session->failureState() && session->blockingTutorialState() && session->bustedMenuState() &&
                scriptManager.isPaused() && !menuHost.textVisible(texts) && session->hud().isLocked() &&
                !session->hud().isVisible(),
            "OG-385: before Quit: GSFailure, GSBlockingTutorial and GSBustedMenu are on the machine, scripts paused, "
            "the Texts hidden, the HUD locked and hidden");
    app.menuRuntime.unbindGameLoaded();
    delete session;
    app.session = nullptr;
    require(!scriptManager.isPaused() && menuHost.textVisible(texts) && !app.hud.isLocked() && app.hud.isVisible(),
            "OG-385: the popped dtors ran: ScriptManager::resume (+0x4c = 0), MenuManager::showTexts, "
            "CHudManager::unlock and show");
    rig.reset();
    std::cout << "OG-385: the retail-run session destroyed: popState loop over GSFailure, GSBlockingTutorial, "
                 "GSBustedMenu and GS3DStuff (showTexts, show / unlock, resume), then GS3DStuff::tearDown\n";
}

// OG-254: GS3DStuff::update rows 12 (ScriptManager::update 0x33f511), 14 (WantedLevelManager::update 0x342fc9)
// and 16 (GS3DStuff::updateVisibility 0x2dd7e1) over the loaded retail world. The StateMachine::update of the
// retail run stops before them (K07 isInCinematic in SpawnPoint::UpdateSpawnCenters), so each row's session
// entry (the one GameStateHost calls) runs directly here, after the composition and the +0x4e owner checks.
void retailUpdateRows(RetailWorldSession &session, Application &app) {
    // The OG-259 composition: the K29 Revive slot is the K31 RetailWorldMissionManagerHost (empty: no
    // respawnFromBustedOrDie yet, ScriptManager::update's `if (+0x40)` is false), the K31 setup objects are
    // the K29 host's (skip VirtualButton frame 1, type 0x12, hidden by setup).
    auto &k29 = session.scriptManagerHost();
    require(!session.missionManagerHost().revive() && !k29.updateRevive(16) && !session.missionManagerHost().revive(),
            "OG-254: the K29 Revive slot is the K31 mission manager host's (empty)");
    // OG-327: the world update's ScriptManager::setState(State4) ran showSkipButton 0x33d1b9 (vt+0x10 show).
    require(session.reviveHost().skipButtonVisible() == k29.skipButton().isVisible() && k29.skipButton().isVisible() &&
                k29.skipButton().buttonType == 0x12,
            "OG-254: the K31 Revive host reads the K29 skip VirtualButton (type 0x12; shown by setState(State4))");
    // OG-326: K07 ScriptManager::playerDrives 0x33d141 runs on the session's ScriptManager (the instance
    // updateScripts runs) and this K29 host: NULL is the reset path (SetAnim(-1), +0x50 = 0, setText(0, -1)).
    const auto drives = rejection([&] { session.playerHost()->playerDrives({}); });
    require(drives.empty() && session.host().scriptManagerState().vehicleNameTimer() == 0,
            "OG-326: K07 playerDrives is bound to the session's ScriptManager and K29 host: " + drives);
    // ScriptManager +0x4e: one byte, the K29 host's, read by K32 (directly and through the boundary's
    // wanted world), K27 and K41; Preferences::LoadAndApply block 3 writes it.
    RetailStringManager strings(app.files);
    auto &orientation = app.orientation; // GS3DStuff's orientation statics (OG-283a), the application's
    RetailWorldPreferences preferences{RetailWorldPreferencesOwners{
        strings, [&]() -> RetailAudio & { return app.audio; }, [&]() -> RetailMenuManager & { return app.menu; },
        [&]() -> RetailScriptManagerTutorials & { return session.scriptManagerHost(); }, {}, orientation}};
    const auto readers = [&](bool value) {
        return k29.tutorialsEnabled() == value && session.wantedHost().scriptTutorialsArmed() == value &&
               session.boundary().wantedWorld().scriptTutorialsArmed() == value &&
               session.kindsHost().tutorialsEnabled() == value && preferences.scriptFlag4e() == (value ? 1 : 0);
    };
    require(readers(true), "OG-254: ScriptManager +0x4e is the ctor's 1 for every reader");
    SaveBytes block3;
    writeRetailBlock(block3, -1, std::int32_t{0x30500});
    writeRetailBlock(block3, 3, std::int32_t{0});
    require(retailPreferencesLoadAndApply(block3, preferences) && readers(false),
            "OG-254: Preferences::LoadAndApply block 3 stores 0 (0x343c5c) in the K29 byte every reader sees");
    k29.setTutorialsEnabled(true);
    require(readers(true), "OG-254: the K29 setter is the writers' entry");
    // K41 (OG-228): the K30 host's SaveGame source is the session's RetailWorldSave over the loaded Script table.
    require(session.host().scripts() && session.saveSource().scriptCount() ==
                                            static_cast<std::int32_t>(session.host().scripts()->vm().scriptCount()),
            "OG-254: the K41 save source reads the session's ScriptManager +8");

    // OG-280b: phase B composition. The tutorial owner of K27 / K32 / K44 / K33 / K38 is the session's one
    // RetailWorldSessionTutorial over the application MenuManager (+0x48 / +0x4c).
    {
        const auto savedIds = app.menu.tutorialIds;
        session.kindsHost().setTutorialIds(0x3074, 0x3075); // K27 (Checkpoint::enable)
        require(app.menu.tutorialIds[0] == 0x3074 && app.menu.tutorialIds[1] == 0x3075,
                "OG-280b: the K27 kinds host's MenuManager::setTutorialIds is the application MenuManager's");
        session.scriptHost().setTutorialIds(0x307e, 0x307f); // the K33 facade's world row
        require(app.menu.tutorialIds[0] == 0x307e && app.menu.tutorialIds[1] == 0x307f,
                "OG-280b: the K33 facade's setTutorialIds reaches the same MenuManager +0x48 / +0x4c");
        // OG-351: the K38 pushBlockingTutorial row pushes the session tutorial owner's GSBlockingTutorial; it runs
        // in retailFailureStates (last), with the application ScriptManager bound.
        app.menu.tutorialIds = savedIds;
    }
    // The K33 facade: its K37 rows run on the bound K37 part (no "before bindFlow" stop), its world rows on the
    // session's owners (ScriptManager::s_playerTest is the session host's scriptPlayer).
    require(session.scriptHost().cinematicState() == k29.cinematicState() &&
                session.scriptHost().tutorialsEnabled() == k29.tutorialsEnabled(),
            "OG-280b: the facade's K37 rows reach the K29 host through the bound K37 part");
    require(session.scriptHost().player() == RetailWorldScriptGame::handle(session.host().scriptPlayer()) &&
                session.scriptHost().player() != 0,
            "OG-280b: the facade's player row is ScriptManager::findObject \"Player\" (the session host's scriptPlayer)");
    // K33 Mission targets: GetGameObjectByName over s_gom; nullopt for a name no object has, else the condition
    // reads of that object (position, isDead, Vehicle +0x1a5, isPhotographed).
    require(!session.missionTargets().target("OG-280b no such object"),
            "OG-280b: a target name no GameObjectManager object has is nullopt");
    {
        std::size_t named = 0;
        for (const auto object : session.scriptHost().gameObjects()) {
            const auto name = session.scriptHost().objectName(object);
            if (!name)
                continue;
            const auto first = session.scriptHost().gameObjectByName(*name, false); // the lookup's object
            const auto state = session.missionTargets().target(*name);
            const auto position = session.scriptHost().position(first);
            require(state && state->position == std::array<float, 3>{position.x, position.y, position.z} &&
                        state->dead == session.scriptHost().isDead(first) &&
                        state->photographed == session.scriptHost().isPhotographed(first) &&
                        state->exploded == (dynamic_cast<RetailVehicle *>(&RetailWorldScriptGame::levelObject(
                                                first, "target")) != nullptr &&
                                            session.scriptHost().vehicleExploding(first)),
                    "OG-280b: the Mission target of '" + *name + "' is its GameObjectManager object's state");
            ++named;
        }
        require(named > 0, "OG-280b: the loaded GameObjectManager has named objects to target");
        std::cout << "OG-280b: " << named << " named GameObjectManager objects answer as Mission targets\n";
    }

    // Row 14: WantedLevelManager::update(double) 0x342fc9 on the session host's manager over the K32 host. A
    // pending escape starts the no-contact timer; an elapsed one sets the CHudManager WantedMeter timer (+80) to 1.
    auto &wanted = session.host().wantedInstance();
    const auto saved = wanted;
    wanted.copCount = 0;
    wanted.startEscape = true;
    session.host().updateWantedLevel(33.0);
    require(wanted.escaping && !wanted.startEscape && wanted.escapeElapsedMs == 0.0,
            "OG-254 row 14: update 0x342fc9 starts the escape timer");
    session.host().updateWantedLevel(33.0);
    require(wanted.escapeElapsedMs == 33.0, "OG-254 row 14: the escape timer adds the elapsed double");
    wanted.escapeElapsedMs = wanted.escapeDelayMs;
    app.hud.wanted.timer = 0;
    session.host().updateWantedLevel(33.0);
    require(!wanted.escaping && wanted.blinking && app.hud.wanted.timer == 1,
            "OG-254 row 14: the elapsed escape sets the K32 host's WantedMeter timer to 1 (meterSetTimer)");
    wanted = saved;
    app.hud.wanted.timer = 0;
    std::cout << "OG-254 row 14: WantedLevelManager::update over the K32 host\n";

    // Row 16: the view-frustum box of the application CameraManager node at the 480x320 screen aspect. OG-369 /
    // OG-377: GS3DStuff::updateVisibility reads the ViewArea CCameraSceneNode::OnRegisterSceneNode 0x256fbd stored
    // (getViewFrustum 0x256369; before the first ISceneManager::drawAll 0x2d87a9 a strict stop, checked in the load
    // loop). One more Application::_Draw drawAll: its active camera registers first (0x2d8832). OG-381: then the
    // +0x3d8 batch grid's CBatchGridSceneNode::OnRegisterSceneNode 0x2da2e1 registers its visible batches (pass 3)
    // and (OG-387) the walk of the last updateVisibility's renderable list; OG-390: its actor entries register through
    // their own vt+0x10. OG-402: the walk registers every entry (the pthug skin through its scene's DefaultFactory
    // composition) and the drawAll renders and clears its lists.
    const auto gridTick = session.virtualTimer().tickCount();
    (void)session.boundary().takeMeshDraws();
    const auto firstDraw =
        rejection([&] { session.boundary().sceneManager().drawAll(session.boundary().sceneDrawAllHost()); });
    const auto firstDraws = session.boundary().takeMeshDraws();
    // OG-390 review: the walk is over the load loop's last pass's list (the K23 dynamicScene check runs after these
    // rows). OG-391: the visible sun glow entry registers (CBillboardSceneNode::OnRegisterSceneNode 0x2521f1: pass 3,
    // data 1, its type-13 SMaterial); OG-402: renderable entry 5, the pthug skin node, registers and renders an actor
    // skin draw, and the drawAll completes.
    {
        const auto *pass = session.visibilityPass();
        const auto *scene = session.cityScene();
        require(pass && scene && !pass->frame().renderables.empty(), "OG-387: the load loop's passes filled +0x3ac");
        const auto &list = pass->frame().renderables;
        const auto &host = session.visibilityHost();
        std::size_t glows = 0;
        for (std::size_t i = 0; i < list.size(); ++i)
            glows += list[i] && host.nodeClass(*list[i]) == RetailWorldVisibilityHost::NodeClass::sunGlow;
        std::size_t glowRegistrations = 0;
        for (const auto &r : session.boundary().registrations())
            if (r.node == RetailWorldSessionBoundary::RenderNode::sunGlow)
                glowRegistrations += r.pass == 3 && r.data == 1 && r.material && r.material->type == 13;
        bool skinValid = true;
        const auto [skins, pthug] = actorSkinDraws(firstDraws, skinValid);
        std::cout << "OG-402 row 16 drawAll: " << (firstDraw.empty() ? std::string("completes") : "stop: " + firstDraw)
                  << " over " << list.size() << " entries (" << glowRegistrations << " sun glow registration(s), "
                  << firstDraws.size() << " mesh draws, " << skins << " actor skin draws)\n";
        require(list.size() == 18 && scene->lightCount() == 2 && list[pthugSkinEntry] &&
                    host.nodeClass(*list[pthugSkinEntry]) == RetailWorldVisibilityHost::NodeClass::actor &&
                    session.boundary().sunGlowNode().glow->visible && glows == 1 && glowRegistrations == 1 &&
                    firstDraw.empty() && pthug && skinValid,
                "OG-381 / OG-387 / OG-390 / OG-391 / OG-402: the session's drawAll registers the batch grid, the "
                "renderable list's actor entries and the visible sun glow once, renders the pthug skin node "
                "(renderable entry 5 of 18) and completes: " + firstDraw);
    }
    {
        // OG-381: the grid registered against this draw's ViewArea: the opaque group as one solid (NULL, NULL) entry
        // when any opaque segment is visible, each visible transparent batch (buffer material, b + 1) by its
        // material renderer; culling re-enabled; the selection is RetailBatchGrid::frame's at the same tick. OG-402:
        // the completed drawAll cleared its lists, so the grid's accepted registration records stand for its entries.
        auto &scene = session.boundary().sceneManager();
        const auto &selected = session.batchGrid()->lastFrame();
        std::size_t solid = 0, transparent = 0;
        for (const auto &r : session.boundary().registrations())
            if (r.node == RetailWorldSessionBoundary::RenderNode::batchGrid && r.accepted)
                (!r.data && !r.material ? solid : transparent) += 1;
        RetailBatchGrid reference(session.batchStream()->draws);
        const auto &expected = reference.frame(*session.boundary().cameraViewFrustum(), gridTick);
        std::cout << "OG-381 batch grid registration: " << selected.passedCells.size() << " cells, " << solid
                  << " solid entry, " << transparent << " transparent entries (tick " << gridTick << ")\n";
        require(scene.isCullingEnabled() && !selected.nodeCulled && selected.passedCells == expected.passedCells &&
                    solid + transparent == selected.registrations.size() && solid <= 1,
                "OG-381: CBatchGridSceneNode::OnRegisterSceneNode 0x2da2e1 on the session's scene manager selects and "
                "registers RetailBatchGrid::frame's batches");
    }
    RetailVisibilityCamera camera;
    camera.position = app.camera.node.position;
    camera.target = app.camera.node.target;
    camera.up = app.camera.node.up;
    camera.fovRadians = app.camera.node.fov;
    camera.nearValue = app.camera.node.nearValue;
    camera.farValue = app.camera.node.farValue;
    camera.aspect = 480.f / 320.f;
    require(session.visibilityBox() == retailVisibilityFrustum(camera).boundingBox,
            "OG-254 row 16: the updateVisibility box is the CameraManager node's view frustum box");
    // OG-363: getViewFrustum (vt+0x150) as LevelObject::isVisibleOnScreen 0x31696d reads it: the same frustum.
    {
        const auto whole = session.viewFrustum("LevelObject::isVisibleOnScreen 0x31696d");
        const auto expected = retailVisibilityFrustum(camera);
        require(whole.planes == expected.planes && whole.boundingBox == expected.boundingBox &&
                    whole.viewProjection == expected.viewProjection,
                "OG-363: the session's view frustum is the CameraManager node's SViewFrustum");
    }
    const auto stopOf = [](const char *name, auto body) {
        std::string stop;
        try {
            body();
        } catch (const std::exception &e) {
            stop = e.what();
        }
        std::cout << "direct " << name << ": " << (stop.empty() ? std::string("ok") : "stops: " + stop) << '\n';
        return stop;
    };
    // The pass reaches newly visible collisions: OG-279's RetailGs3dCollisionBodies::create of the
    // CreateStaticBodies 0x2ddf79 CollisionBodyDefs. OG-279b models the transform history (FindAMesh's
    // updates included), so every retail definition is determined and the pass completes.
    require(session.collisionBodies() && session.collisionBodies()->size() == 444,
            "OG-279: step 4 built the 444 CollisionBodyDefs");
    // OG-375: the spawned (LevelObject::OnSpawn's +4 |= 0x81) objects of GameObjectManager lists 0, 1 and 2, before
    // and after the pass, so the row-16 check counts only what the pass itself spawned. All three lists: a
    // spawnNPCInVehicle driver stays hidden in list 2 (Character::initInVehicle), as the OG-209 fixture did.
    const auto spawnedObjects = [&session] {
        std::set<RetailLevelObject *> spawned;
        for (std::int32_t list = 0; list < 3; ++list)
            for (auto *entity = session.loader().manager()->lists().first(list); entity; entity = entity->next()) {
                auto *object = dynamic_cast<RetailLevelObject *>(entity);
                if (object && (object->flags() & 0x80u) && (object->flags() & 1u))
                    spawned.insert(object);
            }
        return spawned;
    };
    const auto spawnedBefore = spawnedObjects();
    const auto visibility = stopOf("GS3DStuff::updateVisibility (row 16)", [&] { session.updateVisibility(33); });
    std::size_t liveBodies = 0;
    for (std::int32_t c = 0; c < static_cast<std::int32_t>(session.collisionBodies()->size()); ++c)
        liveBodies += session.collisionBodies()->bodies(c).size();
    std::cout << "OG-279b row 16: " << liveBodies << " CreateStaticBodies bodies live after the pass\n";
    // OG-327: setState(State4)'s GS3DStuff::forceDespawn(3) / (5) put NPCs and Vehicles in the SpawnPoint pool
    // (releaseSpawnObject 0x306569). On the OG-335 stepped device clock (the world update's first GS3DStuff::update
    // elapsed 33 ms per loading frame) a SpawnPoint timer has expired by this pass: SpawnPoint::Update 0x307781 ->
    // spawn 0x3067d5 reuses a pooled object (getSpawnObject 0x306735). OG-339: a Vehicle's vt+0x1c / vt+0x18 are
    // Vehicle::OnDespawn 0x310e75 (its pooled scene back to the pool) and Vehicle::OnSpawn 0x30bbbd (the pooled
    // scene grabbed again, Vehicle::init's CreateBody, ResetBodyPosition), so the spawned object's vt+0x30 GetPosition
    // and AIManager::addAI's GetNextRandomPos (the one LevelObject +24 PhysicAttributes) have their owners and the
    // pass completes.
    require(visibility.empty(), "OG-339 row 16: updateVisibility completes over the pooled spawns: " + visibility);
    // OG-375: before the pass, the lists' one spawned object is the OG-209 test's GameObjectManager::spawnNPCInVehicle
    // 0x316330 driver (metatype 48, an NPC), which the OG-349 test step's Character::show 0x2f4659 moved from list 2
    // to list 0. It is a fixture of this test, not a row-16 spawn; the pass leaves it spawned in list 0.
    auto &objectLists = session.loader().manager()->lists();
    const auto spawnedAfter = spawnedObjects();
    require(spawnedBefore.size() == 1 && dynamic_cast<RetailNpc *>(*spawnedBefore.begin()) &&
                (*spawnedBefore.begin())->cachedMetatype() == 48 &&
                (*spawnedBefore.begin())->objectList() == &objectLists.getObjectList(0) &&
                spawnedAfter.count(*spawnedBefore.begin()),
            "OG-375 row 16: before the pass, the lists' only spawned object is the OG-209 / OG-349 metatype-48 driver; "
            "after the pass it is still spawned, in list 0: " +
                std::to_string(spawnedBefore.size()));
    {
        // OG-373: the next Application::_Draw scene update walks the billboard roots this pass showed (it read the
        // ViewArea of the moved camera, OG-369 / OG-377): a shown CustomBillboardSceneNode runs
        // CRootSceneNode::OnAnimate.
        const auto *scene = session.cityScene();
        session.boundary().updateScene(-123456.0f, false, session.virtualTimer());
        std::size_t animated = 0;
        for (std::size_t i = 0; i < scene->billboardRootCount(); ++i)
            animated += scene->exportedNode(scene->billboardRootNode(i)).rootTime.has_value();
        std::cout << "OG-373 root walk after the row-16 pass: billboard roots animated " << animated << "/"
                  << scene->billboardRootCount() << '\n';
        require(animated > 0, "OG-373: the billboard roots updateVisibility shows run CustomBillboardSceneNode::OnAnimate");
    }
    std::size_t spawnedVehicles = 0, spawnedCharacters = 0;
    for (auto *object : spawnedAfter) {
        if (spawnedBefore.count(object))
            continue;
        if (auto *vehicle = dynamic_cast<RetailVehicle *>(object)) {
            require(vehicle->sceneNode() && vehicle->body() && vehicle->physicAttributesObject() &&
                        (vehicle->aiFlags() & 0x800000u),
                    "OG-339: a spawned Vehicle owns its pooled scene, body and PhysicAttributes (OnSpawn)");
            ++spawnedVehicles;
        } else if (dynamic_cast<RetailCharacter *>(object)) {
            require(object->sceneNode() != nullptr, "OG-339: a spawned Character owns its pooled scene (OnSpawn)");
            ++spawnedCharacters;
        }
    }
    // The stepped clock makes this deterministic: one SpawnPoint (a type-3 car group) expires and SpawnPoint::spawn
    // 0x3067d5 reuses one pooled Vehicle (metatype 113). The original spawn spawns no Character for it: its direct
    // callees are Randomizer::rand, getSpawnObject, AddGameObjectOfType, vt+0x20 / vt+0x18 (Vehicle::OnSpawn; its
    // vt+0x7c Vehicle::init calls only CreateBody), vt+0x48 / vt+0x40, PhysicAttributes::Init / GetHeight,
    // LevelObject::GetMetatype, AIManager::addAI(NPC*) 0x340455 (the NPC branch), Vehicle::setSpeed and
    // AIManager::addAI(Vehicle) 0x340305 (a VehicleController, or a CopVehicleController sent EvWantedLevelChanged
    // 23, not the EvNPCVehicle 19 / type 23 of its spawnNPCInVehicle branch); no GameObjectManager::spawnNPCInVehicle.
    // OG-375: the 1 / 1 count recorded at the OG-339 review counted the OG-209 / OG-349 driver above, not a pass
    // spawn.
    require(spawnedVehicles == 1 && spawnedCharacters == 0,
            "OG-339 row 16: the pass spawns exactly one pooled Vehicle and no Character: " +
                std::to_string(spawnedVehicles) + " / " + std::to_string(spawnedCharacters));
    std::cout << "OG-339 row 16: the pass spawned " << spawnedVehicles << " Vehicles, " << spawnedCharacters
              << " Characters with their scenes\n";
    // Row 12: ScriptManager::update over K29 / K31 / K30 runs its world statements, then the script loop runs on
    // the session's K33 facade (OG-280b). OG-327: the world update's cinematic-start command already ran the K29
    // ScriptManager::setState 0x33f1ed (State4); this update's opcode 17 blocks until state 5, so the update
    // completes; its RetailScriptManager::update State4 row (unconditional) runs setState(5),
    // the store only (0x33f214). The facade is bound only for the update (the previous binding, none, is restored).
    const auto scripts = stopOf("ScriptManager::update (row 12)", [&] { session.updateScripts(33); });
    require(scripts.empty() && session.host().cinematicState() == 5 &&
                session.host().scriptManagerState().failure() == 0 && session.host().scripts() &&
                session.host().scripts()->vm().boundHost() == nullptr,
            "OG-327 row 12: ScriptManager::update runs the Script VM loop on the K33 facade and completes in the "
            "startup cinematic (ScriptManager +0x10 = 4): state " + std::to_string(session.host().cinematicState()) +
                ", failure " + std::to_string(session.host().scriptManagerState().failure()) + " " + scripts);
    std::cout << "OG-254 rows 12 / 16: ScriptManager::update completes in State4 (OG-327), "
                 "updateVisibility completes over the pooled spawns (OG-339)\n";
}

// The GS3DStuff::updateVisibility 0x2dd7e1 host of a static city scene after load step 4: BuildRootNodes hid every root,
// SetVisibility(city, true) showed the city again and the billboard roots stay hidden. There are no dynamic objects, spawn
// points or collision bodies behind it.
class StaticCityVisibility final : public RetailVisibilityHost {
  public:
    StaticCityVisibility(const RetailVisibilityWorld &world, const std::vector<std::uint32_t> &registered)
        : graph(world.graph), detached(world.graph.size()), shown(world.graph.size() + 1, true), lights(world.lights) {
        for (const auto node : registered)
            detached.at(node) = true;
        for (const auto node : world.roots.billboardNodes)
            shown.at(node) = false;
    }
    std::uint32_t type(std::uint32_t node) const override {
        return node == bulletManager() ? retailVisibilityUnknownType : graph.at(node).type;
    }
    bool visible(std::uint32_t node) const override { return shown.at(node); }
    void setVisible(std::uint32_t node, bool value) override { shown.at(node) = value; }
    std::vector<std::uint32_t> children(std::uint32_t node) const override {
        std::vector<std::uint32_t> result;
        if (node != bulletManager())
            for (const auto child : graph.at(node).children)
                if (!detached[child])
                    result.push_back(child);
        return result;
    }
    void updateSpawnPoint(std::int32_t, std::uint32_t) override {}
    void destroyCollisionBodies(std::int32_t) override {}
    void createCollisionBodies(std::int32_t) override {}
    RetailVisibilityDynamic dynamicScene() override {
        RetailVisibilityDynamic scene;
        scene.bulletManager = bulletManager();
        scene.lights = lights;
        return scene;
    }

  private:
    std::uint32_t bulletManager() const { return static_cast<std::uint32_t>(graph.size()); } // GS3DStuff::s_bulletManager
    const std::vector<RetailVisibilityGraphNode> &graph;
    std::vector<bool> detached, shown; // compiled by compileBatch and detached (CleanParents); ISceneNode::IsVisible
    std::vector<std::uint32_t> lights;
};

// One frame of the static city: what the session's grid registers and draws for the camera, and the billboard mesh nodes of
// the visibility pass that CColladaMeshSceneNode::OnRegisterSceneNode registers after it (isCulled with EAC_FRUSTUM_BOX:
// SViewFrustum::intersects with the transformed mesh box), posed at the stored AbsoluteTransformation of `scene`.
struct StaticCityFrame {
    const RetailBatchFrame *batches = nullptr;
    std::uint64_t drawListDigest = 0, renderableDigest = 0;
    // Per registered billboard mesh node: the node, its 16 matrix words, the posed positions, normals and reflection
    // normals, then the index and transparency of each of its surfaces.
    std::uint64_t billboardDigest = 0xcbf29ce484222325ull;
    std::size_t billboardDraws = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> posedVertices; // [first, first + count)
};
StaticCityFrame staticCityFrame(const CityStaticBatches &fed, RetailBatchGrid &grid, const RetailVisibilityFrame &visibility,
                                const RetailCityScene &scene, const RetailVisibilityCamera &camera, std::uint32_t tick,
                                WorldDrawData &draw) {
    const auto hash = [](std::uint64_t &h, const void *data, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i)
            h = (h ^ static_cast<const unsigned char *>(data)[i]) * 0x100000001b3ull;
    };
    StaticCityFrame frame;
    const auto frustum = retailVisibilityFrustum(camera);
    frame.batches = &grid.frame(frustum, tick);
    frame.drawListDigest = retailBatchFrameDigest(*frame.batches);
    frame.renderableDigest = 0xcbf29ce484222325ull;
    for (const auto &entry : visibility.renderables) {
        const std::uint32_t node = entry ? *entry : 0xffffffffu;
        hash(frame.renderableDigest, &node, sizeof node);
        const auto range = entry ? fed.billboardMesh(*entry) : std::nullopt;
        if (!range)
            continue;
        const auto absolute = scene.exportedNode(node).absolute;
        require(absolute.has_value() && range->mesh->rawBoundsCm.has_value(),
                "OG-378: billboard mesh node " + std::to_string(node) + " has no stored matrix or no mesh box");
        const auto box = retailSceneTransformBoxEx(*absolute, *range->mesh->rawBoundsCm);
        if (!retailBatchFrustumIntersects(frustum, {box[0], box[1]}))
            continue;
        const auto count = static_cast<std::uint32_t>(range->mesh->positions.size());
        poseCityBillboardMesh(*range->mesh, *absolute, draw.vertices.data() + range->firstVertex);
        frame.posedVertices.push_back({range->firstVertex, count});
        hash(frame.billboardDigest, &node, sizeof node);
        hash(frame.billboardDigest, absolute->data(), sizeof(float) * absolute->size());
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto &vertex = draw.vertices[range->firstVertex + i];
            hash(frame.billboardDigest, vertex.position.data(), sizeof vertex.position);
            hash(frame.billboardDigest, vertex.normal.data(), sizeof vertex.normal);
            hash(frame.billboardDigest, vertex.reflectionNormal.data(), sizeof vertex.reflectionNormal);
        }
        for (std::size_t k = 0; k < range->surfaceCount; ++k) {
            const std::uint64_t surface = range->firstSurface + k;
            const std::uint8_t transparent = cityMaterialTransparent(draw.surfaces.at(range->firstSurface + k).materialMode);
            hash(frame.billboardDigest, &surface, sizeof surface);
            hash(frame.billboardDigest, &transparent, sizeof transparent);
            ++frame.billboardDraws;
        }
    }
    return frame;
}

// OG-286: the renderer's static city fed from the session (CityStaticBatches over the session's step-4 visibility world,
// batch stream, compiled grid and OctTreeAABB). Its summary, vertices, indices, surfaces and batch records are pinned: the
// numbers are those of CityRender's own build of the same city, which this test compared with the session's byte by byte
// until OG-746. The frames of the opening smoke's camera are checked against the digests of the original's execution. The
// K02 fog / sky box / sun glow are compared with the renderer's own constructions (vulkan.cpp prepareCitySky, render->fog).
void retailStaticCityFeed(RetailWorldSession &session, Application &app) {
    const auto &city = *session.city();
    WorldDrawData sessionDraw;
    CityStaticBatches fed(city, *session.visibilityWorld(), *session.batchStream(), *session.batchGrid(),
                          *session.octTree(), sessionDraw);
    const auto &b = fed.summary();
    const std::vector<std::size_t> numbers{b.streamDraws, b.registeredNodes, b.filteredNodes, b.filteredDraws, b.textures,
                                           b.batches, b.opaqueBatches, b.segments, b.vertices, b.droppedDraws,
                                           b.billboardRoots, b.customBillboards, b.octreeNodes, b.reflectionBatches,
                                           b.missingSecondCoordinates, b.billboardMeshNodes, b.billboardSurfaces,
                                           b.billboardVertices};
    const std::vector<std::size_t> expectedNumbers{1354, 969, 414, 414, 33, 715, 701, 1354, 258240, 0, 801, 801, 2193, 0, 0, 801, 1108, 9268};
    const auto list = [](const std::vector<std::size_t> &values) {
        std::string text;
        for (const auto value : values)
            text += (text.empty() ? "" : ", ") + std::to_string(value);
        return text;
    };
    require(numbers == expectedNumbers, "OG-286: the session-fed static city summary changed: " + list(numbers));
    require(b.batches == session.batchGrid()->batches().size() &&
                b.octreeNodes == static_cast<std::size_t>(session.octTree()->nodeCount()),
            "OG-286: the session-fed summary counts the session's grid and tree");
    std::cout << "OG-286 static city: " << b.streamDraws << " compile draws, " << b.batches << " batches (" << b.opaqueBatches
              << " opaque), " << b.segments << " segments, " << b.vertices << " vertices, " << b.octreeNodes
              << " octree nodes, " << b.billboardMeshNodes << " billboard mesh nodes\n";
    // FNV-1a over the words that the renderer reads, field by field (no padding).
    const auto hashBytes = [](std::uint64_t &h, const void *data, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i)
            h = (h ^ static_cast<const unsigned char *>(data)[i]) * 0x100000001b3ull;
    };
    const auto hash = [&](std::uint64_t &h, const auto &value) {
        static_assert(std::has_unique_object_representations_v<std::decay_t<decltype(value)>> ||
                      std::is_floating_point_v<std::decay_t<decltype(value)>>);
        hashBytes(h, &value, sizeof value);
    };
    const auto text = [&](std::uint64_t &h, const std::string &value) {
        hash(h, value.size());
        hashBytes(h, value.data(), value.size());
    };
    constexpr std::uint64_t basis = 0xcbf29ce484222325ull;
    static_assert(sizeof(CityVertex) % sizeof(float) == 0);
    std::uint64_t vertexDigest = basis, surfaceDigest = basis, batchDigest = basis;
    hashBytes(vertexDigest, sessionDraw.vertices.data(), sessionDraw.vertices.size() * sizeof(CityVertex));
    hash(vertexDigest, sessionDraw.vertices.size());
    for (const auto index : sessionDraw.indices)
        hash(vertexDigest, index);
    for (std::size_t i = 0; i < sessionDraw.surfaces.size(); ++i) {
        const auto &surface = sessionDraw.surfaces[i];
        require(surface.node != nullptr, "OG-286: static city surface " + std::to_string(i) + " has no node");
        hash(surfaceDigest, surface.firstIndex);
        hash(surfaceDigest, surface.indexCount);
        text(surfaceDigest, surface.texture);
        for (const float value : surface.tintAndCutoff)
            hash(surfaceDigest, value);
        hash(surfaceDigest, static_cast<std::uint32_t>(surface.materialMode));
        for (const auto &name : surface.additionalTextures)
            text(surfaceDigest, name);
        hash(surfaceDigest, static_cast<std::uint8_t>(surface.primaryStreamPresent));
        hash(surfaceDigest, static_cast<std::uint8_t>(surface.material.has_value()));
        if (surface.material)
            hashBytes(surfaceDigest, &*surface.material, sizeof(RetailMaterialState));
        for (const float value : surface.node->origin)
            hash(surfaceDigest, value);
    }
    for (const auto &batch : fed.batches()) {
        for (const std::uint64_t value : {std::uint64_t(batch.surface), std::uint64_t(batch.firstVertex),
                                          std::uint64_t(batch.indexRegion), std::uint64_t(batch.indexCapacity),
                                          std::uint64_t(batch.opaque)})
            hash(batchDigest, value);
    }
    const auto hex = [](std::uint64_t value) {
        std::ostringstream out;
        out << "0x" << std::hex << value;
        return out.str();
    };
    const std::vector<std::size_t> ranges{sessionDraw.vertices.size(), sessionDraw.indices.size(), sessionDraw.surfaces.size(),
                                          fed.firstSurface(), fed.endSurface(), fed.indexCapacity(), fed.batches().size()};
    const std::vector<std::size_t> expectedRanges{267508, 9684, 1823, 0, 1823, 354105, 715};
    require(ranges == expectedRanges, "OG-286: the session-fed vertex, index and surface ranges changed: " + list(ranges));
    require(vertexDigest == 0x854a36a75aa51301ull && surfaceDigest == 0x5cccc373e77f962ull && batchDigest == 0x925851abfef58a97ull,
            "OG-286: the session-fed vertices, surfaces or batch records changed: " + hex(vertexDigest) + ", " +
                hex(surfaceDigest) + ", " + hex(batchDigest));
    // The opening smoke camera (vulkan.cpp openingCameraBits, retail_batch_grid fixture `opening148`: the
    // original CBatchGridSceneNode::OnRegisterSceneNode / render execution gave 0x51cf5fe1673f877f).
    const auto word = [](std::uint32_t bits) {
        float value;
        std::memcpy(&value, &bits, 4);
        return value;
    };
    RetailVisibilityCamera camera;
    camera.position = {word(0xc745e356), word(0xc6ff72d3), word(0x447add9a)};
    camera.target = {word(0xc74c5463), word(0xc70b9d70), word(0x4460d266)};
    camera.aspect = word(0x3fc00000);
    require(camera.fovRadians == word(0x3f5f66f3) && camera.nearValue == word(0x42480000) &&
                camera.farValue == word(0x460ca000),
            "OG-286: the opening camera's CameraManager projection words");
    // OG-378: the parent of the city's root children is the session's scene manager root as its walks leave it after load
    // step 4.
    const auto &sceneRoot = session.graph().root();
    require(sceneRoot.absolute() == retailSceneIdentity && !(sceneRoot.transformFlags() & 0x40u) &&
                !sceneRoot.absoluteIdentityHint(),
            "OG-378: the scene manager root after load step 4 is the identity, 0x40 clear, identity byte clear");
    RetailCityScene::RootParent rootParent;
    rootParent.absolute = sceneRoot.absolute();
    rootParent.changed = false;
    rootParent.identity = sceneRoot.absoluteIdentityHint();
    // A second city scene for the opening camera: the session's own scene and visibility pass follow the session's camera
    // and are left alone. It is built as RetailWorldSession builds its own (loadCityPart per part, buildWorld, the compile's
    // CleanParents), and the walk below is the scene manager's (animateBillboardRoot per billboard root).
    RetailCityScene openingScene(city);
    for (std::size_t part = 0; part < city.districts.size(); ++part)
        openingScene.loadPart(part);
    const auto openingWorld = openingScene.buildWorld(rootParent);
    const auto openingStream = retailBatchCityStream(city, openingWorld, 480);
    openingScene.detachCompiled(openingStream.registeredNodes);
    require(openingStream.registeredNodes == session.batchStream()->registeredNodes,
            "OG-286: the second city scene compiles the session's nodes");
    RetailVisibilityOctTree openingTree(openingWorld.roots.roots, 20);
    StaticCityVisibility openingHost(openingWorld, openingStream.registeredNodes);
    RetailVisibilityPass openingPass(openingTree);
    // OG-378: before the first root walk the camera's +0x24 is addCameraSceneNode's (0,0,0).
    auto cameraStored = RetailCameraNode{}.position;
    require(cameraStored == RetailCameraVector{0, 0, 0}, "OG-378: addCameraSceneNode's camera stands at (0,0,0)");
    constexpr std::array<std::uint64_t, 2> billboardDigests{0xcab2da3304c2d6eeull, 0xb49111fe1d69cbbbull};
    std::vector<CityVertex> firstPose;
    // The session's grid has drawn no frame (the session composes no scene draw: GS3DStuff::draw is only Lock::render).
    for (std::uint32_t tick = 1; tick <= 2; ++tick) {
        const auto &visibility = openingPass.update(openingHost, retailVisibilityFrustum(camera).boundingBox, 0);
        const auto view = [&] { return RetailCityScene::BillboardCamera{cameraStored, camera.target}; };
        for (std::size_t i = 0; i < openingScene.billboardRootCount(); ++i)
            openingScene.animateBillboardRoot(i, tick, rootParent, openingHost, view);
        cameraStored = camera.position; // the camera's own OnAnimate, a later root child
        // OG-378: each shown CustomBillboardSceneNode ran CRootSceneNode::OnAnimate with this tick.
        std::size_t shown = 0, walked = 0;
        for (std::size_t i = 0; i < openingScene.billboardRootCount(); ++i) {
            const auto *billboard = openingScene.customBillboard(i);
            if (!billboard || !billboard->visible())
                continue;
            ++shown;
            const auto node = openingScene.exportedNode(openingScene.billboardRootNode(i));
            walked += node.rootTime == tick && node.absolute.has_value();
        }
        // The drawAll half (the session grid's OnRegisterSceneNode / render, the billboard mesh nodes at the scene's
        // stored matrices).
        const auto fedFrame =
            staticCityFrame(fed, *session.batchGrid(), visibility, openingScene, camera, tick, sessionDraw);
        require(shown > 0 && walked == shown,
                "OG-378: the billboard OnAnimate state is the RetailCityScene's (" + std::to_string(walked) + "/" +
                    std::to_string(shown) + " shown roots walked at tick " + std::to_string(tick) + ")");
        std::size_t draws = 0, indices = 0;
        for (const auto &registration : fedFrame.batches->registrations)
            for (const auto &d : registration.draws) {
                ++draws;
                indices += d.indices.size();
            }
        std::cout << "OG-286 opening camera tick " << tick << ": session grid " << fedFrame.batches->registrations.size()
                  << " registrations, " << draws << " batch draws, " << indices << " indices, digest "
                  << hex(fedFrame.drawListDigest) << ", renderables digest " << hex(fedFrame.renderableDigest) << " ("
                  << visibility.renderables.size() << "), " << fedFrame.billboardDraws
                  << " billboard draws, digest " << hex(fedFrame.billboardDigest) << ", " << shown
                  << " billboards animated\n";
        require(fedFrame.drawListDigest == 0x51cf5fe1673f877full,
                "OG-286: the session grid's opening frame is the original-oracle draw list 0x51cf5fe1673f877f");
        // The opening smoke test's visibility renderables (52 entries, City pass) for the same camera.
        require(fedFrame.renderableDigest == 0xd60522cc22989876ull && visibility.renderables.size() == 52,
                "OG-286: the pass's renderables are the opening smoke test's");
        // The billboard mesh nodes in registration order: node, stored matrix, posed vertices, surface and transparency.
        const std::vector<std::size_t> billboards{shown, fedFrame.billboardDraws,
                                                  fedFrame.posedVertices.size()};
        require(billboards == std::vector<std::size_t>{24, 11, 6} &&
                    fedFrame.billboardDigest == billboardDigests[tick - 1],
                "OG-286: the session-fed draw registers or poses other billboards: " + list(billboards) + ", " +
                    hex(fedFrame.billboardDigest));
        // OG-746: the stored matrices are the original's: world_session_billboards_original.inc was made by the original
        // CustomBillboardSceneNode::OnAnimate 0x2f800d, ISceneNode::getRelativeTransformation 0x2738b1 and CMatrix4::mult34
        // 0x272c0d, run on the camera and the SNodes printed here (og746_billboards.py in port/build/reviews/OG-746/step5/review/oracle).
        // The driver transforms the mesh by that matrix; the posed vertices are compared with the product in doubles.
        std::size_t posed = 0;
        for (const auto &entry : visibility.renderables) {
            const auto range = entry ? fed.billboardMesh(*entry) : std::nullopt;
            if (!range || std::find(fedFrame.posedVertices.begin(), fedFrame.posedVertices.end(),
                                    std::pair{range->firstVertex, std::uint32_t(range->mesh->positions.size())}) ==
                              fedFrame.posedVertices.end())
                continue;
            const auto words = [](const auto &values) {
                std::ostringstream out;
                out << std::hex;
                for (const float value : values) {
                    std::uint32_t bits;
                    std::memcpy(&bits, &value, 4);
                    out << "0x" << bits << ' ';
                }
                return out.str();
            };
            // The SNodes from the billboard root down to the mesh.
            std::string chain;
            const std::function<bool(std::uint32_t)> walk = [&](std::uint32_t node) {
                const auto &origin = openingWorld.origins[node];
                const auto here = words(origin.translation) + words(origin.rotation) + words(origin.scale);
                if (node == *entry) {
                    chain = here;
                    return true;
                }
                for (const auto child : openingWorld.graph[node].children)
                    if (walk(child)) {
                        chain = here + "/ " + chain;
                        return true;
                    }
                return false;
            };
            require(std::any_of(openingWorld.roots.billboardNodes.begin(), openingWorld.roots.billboardNodes.end(), walk),
                    "OG-746: a posed billboard mesh hangs under a billboard root");
            const auto absolute = *openingScene.exportedNode(*entry).absolute;
            std::cout << "OG-746 billboard tick " << tick << " node " << *entry << " camera "
                      << words(tick == 1 ? RetailCameraVector{0, 0, 0} : camera.position) << words(camera.target) << "chain "
                      << chain << "absolute " << words(absolute) << '\n';
            require(posed < originalBillboards.size() / 2, "OG-746: more posed billboard meshes than the original's");
            const auto &original = originalBillboards[(tick - 1) * originalBillboards.size() / 2 + posed++];
            require(original.tick == tick && original.node == *entry &&
                        std::memcmp(original.absolute.data(), absolute.data(), sizeof(float) * 16) == 0,
                    "OG-746: billboard mesh node " + std::to_string(*entry) + " does not stand as the original's");
            for (std::size_t i = 0; i < range->mesh->positions.size(); ++i)
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    double at = absolute[12 + axis];
                    for (std::size_t k = 0; k < 3; ++k)
                        at += double(range->mesh->positions[i][k]) * absolute[4 * k + axis];
                    require(std::abs(at - sessionDraw.vertices[range->firstVertex + i].position[axis]) < 0.02,
                            "OG-746: a vertex of billboard mesh node " + std::to_string(*entry) + " is not where its matrix puts it");
                }
        }
        require(posed == originalBillboards.size() / 2 && posed == fedFrame.posedVertices.size(),
                "OG-746: every posed billboard mesh is compared with the original's");
        // OG-378: the first walk's shown billboards faced the camera's stored (0,0,0); the second faces the camera.
        require(!fedFrame.posedVertices.empty(), "OG-378: the opening camera's frame poses billboard mesh nodes");
        if (tick == 1) {
            firstPose = sessionDraw.vertices;
        } else {
            const auto &[first, count] = fedFrame.posedVertices.front();
            require(std::memcmp(&firstPose[first], &sessionDraw.vertices[first], count * sizeof(CityVertex)) != 0,
                    "OG-378: the second walk reads the camera +0x24 the first walk's camera OnAnimate stored");
        }
    }
    {
        auto stream = *session.batchStream();
        stream.draws.pop_back();
        WorldDrawData scratch;
        require(rejection([&] {
                    CityStaticBatches wrong(city, *session.visibilityWorld(), stream, *session.batchGrid(),
                                            *session.octTree(), scratch);
                }).find("not compiled from its batch stream") != std::string::npos,
                "OG-286: a grid compiled from another stream is refused");
    }

    // Fog: vulkan.cpp's render->fog is retailWorldLoadGlFog over the step-0 profile; the session's is the K02
    // boundary's CCommonGLDriver::setFog (step 12) on the application video driver.
    RetailPerformanceProfileState profile;
    retailLoadPerformanceProfile(app.files, "./PhonePerformanceProfiles.gmap", profile);
    const auto rendererFog = retailWorldLoadGlFog(profile);
    const auto &fog = app.driver.fog;
    require(fog.set && rendererFog.set && fog.color == rendererFog.color && fog.linear == rendererFog.linear &&
                fog.start == rendererFog.start && fog.end == rendererFog.end && fog.density == rendererFog.density &&
                fog.pixelFog == rendererFog.pixelFog && fog.rangeFog == rendererFog.rangeFog &&
                fog.glMode == rendererFog.glMode && fog.glStart == rendererFog.glStart && fog.glEnd == rendererFog.glEnd &&
                fog.glDensity == rendererFog.glDensity && fog.glHint == rendererFog.glHint &&
                fog.glColor == rendererFog.glColor,
            "OG-286: the K02 boundary's driver fog equals the renderer's retailWorldLoadGlFog");
    // Sky box and sun glow: vulkan.cpp prepareCitySky builds RetailSkyBox(1, state, 2, anchor) and
    // retailCreateSunGlow(3, anchor) over santa_monica.bdae's sun_dummy-node; the session's are step 7 / 8's over
    // the driver's textures and the step-4 city's sun node. Texture identities are each owner's own.
    const auto scene = loadCityScene(app.files, "santa_monica.bdae");
    const auto sunNode = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                                      [](const CityNode &node) { return node.name == retailSunNodeUid; });
    require(sunNode != scene.nodes.end() && session.boundary().sunNode() &&
                session.boundary().sunNode()->translation == sunNode->translation,
            "OG-286: the K02 sun node is the renderer's santa_monica.bdae sun_dummy-node");
    RetailSkyTextureState rendererSkyState;
    const RetailSkyBox rendererSky(1, rendererSkyState, 2, sunNode->translation);
    const auto &sky = *session.host().skyBox();
    const auto sameSkyVertex = [](const RetailSkyVertex &x, const RetailSkyVertex &y) {
        return x.position == y.position && x.normal == y.normal && x.color == y.color && x.texture == y.texture;
    };
    bool skyVertices = sky.vertices().size() == rendererSky.vertices().size();
    for (std::size_t i = 0; skyVertices && i < sky.vertices().size(); ++i)
        skyVertices = skyVertices && sameSkyVertex(sky.vertices()[i], rendererSky.vertices()[i]);
    require(skyVertices && sky.indices() == rendererSky.indices() && sky.colors() == rendererSky.colors() &&
                sky.boundingBox() == rendererSky.boundingBox() && sky.material().type == rendererSky.material().type &&
                std::memcmp(&sky.material().state, &rendererSky.material().state, sizeof(RetailMaterialState)) == 0 &&
                session.host().skyTextureState().parameter38 == rendererSkyState.parameter38 &&
                session.host().skyTextureState().parameter39 == rendererSkyState.parameter39 &&
                session.host().skyTextureState().dirty == rendererSkyState.dirty,
            "OG-286: the K02 sky box equals the renderer's (vertices, indices, band colors, box, material state)");
    const auto rendererGlow = retailCreateSunGlow(3, sunNode->translation);
    const auto &glow = *session.host().sunGlow();
    // OG-402: the row-16 drawAll completes, so its transparent pass ran the glow's CBillboardSceneNode::render 0x252759,
    // which rewrote the quad's positions and normals toward the camera (RetailIrrBillboard::render); the other vertex words are the
    // ctor's.
    bool glowVertices = glow.billboard.vertices().size() == rendererGlow.billboard.vertices().size();
    for (std::size_t i = 0; glowVertices && i < glow.billboard.vertices().size(); ++i) {
        auto drawn = glow.billboard.vertices()[i];
        drawn.position = rendererGlow.billboard.vertices()[i].position;
        drawn.normal = rendererGlow.billboard.vertices()[i].normal;
        glowVertices = glowVertices && sameSkyVertex(drawn, rendererGlow.billboard.vertices()[i]);
    }
    require(glowVertices && glow.billboard.indices() == rendererGlow.billboard.indices() &&
                glow.billboard.material().type == rendererGlow.billboard.material().type &&
                std::memcmp(&glow.billboard.material().state, &rendererGlow.billboard.material().state,
                            sizeof(RetailMaterialState)) == 0 &&
                glow.position == rendererGlow.position && glow.renderingLayer == rendererGlow.renderingLayer &&
                glow.visible == rendererGlow.visible,
            "OG-286: the K02 sun glow equals the renderer's");
    std::cout << "OG-286: K02 fog, sky box and sun glow equal the renderer's own constructions\n";
}

// OG-325: the session's step-6 terrain is the s_heightmap node CreateNeighborTris 0x31cc69 retained
// (0x31ccdc), with its loaded absolute translation, which the height queries add to every vertex
// (getAbsolutePosition vt+0xb8 at 0x31b502). Its GetHeight is the height of the heightmap mesh's own triangles at that
// translation.
void retailSessionTerrainHeights(RetailWorldSession &session) {
    const auto *binding = session.heightmapBinding();
    auto *terrain = session.terrain();
    require(binding && terrain && &terrain->heightmapNode() == &binding->globalHeightmap(),
            "OG-325: the session terrain is built over the CreateNeighborTris s_heightmap node");
    const auto &node = terrain->heightmapNode();
    const auto &absolute = binding->absoluteTransform(binding->globalHeightmap());
    const RetailHeightPoint expected{-34649.3984375f, -40383.80078125f, 745.8629760742188f};
    require(node.absoluteTranslationCm == expected &&
                std::equal(node.absoluteTranslationCm.begin(), node.absoluteTranslationCm.end(), absolute.begin() + 12),
            "OG-325: s_heightmap (ground_height01-mesh) carries its loaded absolute translation, not a zero placement");
    // OG-389: the session's one anim_ingame.bdae owner serves the Character globals.
    require(session.animation().library() == session.animatorDatabase().require(retailActorAnimationResource),
            "OG-389: the Character globals hold the session database's one decoded anim_ingame.bdae");
    RetailHeightController controller(*terrain, session.physics().world(), 1);
    std::size_t compared = 0, triangle = 0;
    float worst = 0;
    for (std::size_t buffer = 0; buffer < node.mesh->buffers.size(); ++buffer) {
        const auto &indices = node.mesh->buffers[buffer].indices;
        for (std::size_t offset = 0; offset + 2 < indices.size(); offset += 3, ++triangle) {
            if (triangle % 61)
                continue;
            const auto &a = node.mesh->positions[indices[offset]];
            const auto &b = node.mesh->positions[indices[offset + 1]];
            const auto &c = node.mesh->positions[indices[offset + 2]];
            const float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
            if (!(area > 0))
                continue; // The interior-height query domain of the retail height tests.
            RetailHeightPoint p{};
            for (std::size_t k = 0; k < 3; ++k)
                p[k] = (a[k] + b[k] + c[k]) * (1.0f / 3.0f) + expected[k];
            // The triangle's plane at the point itself: the float centroid can stand beside the real one, and on a steep
            // triangle that changes the height.
            std::array<std::array<double, 3>, 3> v{};
            for (std::size_t k = 0; k < 3; ++k) {
                v[0][k] = a[k] + expected[k];
                v[1][k] = b[k] + expected[k];
                v[2][k] = c[k] + expected[k];
            }
            const auto cross = [&](std::size_t from, std::size_t to) {
                return (v[to][0] - v[from][0]) * (p[1] - v[from][1]) - (v[to][1] - v[from][1]) * (p[0] - v[from][0]);
            };
            const double weights[3] = {cross(1, 2), cross(2, 0), cross(0, 1)};
            const float plane = float((weights[0] * v[0][2] + weights[1] * v[1][2] + weights[2] * v[2][2]) /
                                      (weights[0] + weights[1] + weights[2]));
            controller.initializeSelected(
                0, {static_cast<std::uint16_t>(buffer), static_cast<std::uint16_t>(offset)}, p);
            const float h = controller.height(p, 0, false);
            const float difference = std::abs(h - plane);
            worst = std::max(worst, difference);
            require(h != RetailHeightController::noHeight && difference <= 0.05f,
                    "OG-325: session GetHeight " + std::to_string(h) + " is not the heightmap's " + std::to_string(plane) +
                        " at (" + std::to_string(p[0]) + ", " + std::to_string(p[1]) + ") (buffer " +
                        std::to_string(buffer) + ", offset " + std::to_string(offset) + ")");
            ++compared;
        }
    }
    require(compared >= 100, "OG-325: enough sampled retail heightmap triangles");
    std::cout << "OG-325: session terrain heights equal the heightmap mesh's at " << compared
              << " retail points (max |difference| " << worst << " cm)\n";
}

// OG-680: SceneCamera::Load 0x334fe9: every SceneCamera of the loaded level has the position and the look-at words of its
// level record, and every record gave a SceneCamera (the first of its name).
void retailSceneCameras(RetailWorldSession &session, RetailGameObjectManager &manager) {
    const auto records = sceneCameraRecords(*session.city());
    std::set<std::string> loaded;
    for (std::int32_t list = 0; list < 3; ++list)
        for (auto *entry = manager.lists().first(list); entry; entry = entry->next()) {
            const auto *object = dynamic_cast<RetailSceneCameraObject *>(entry);
            if (!object)
                continue;
            require(object->name() != nullptr, "OG-680: a SceneCamera without a name");
            const std::string name = object->name();
            const auto found = records.find(name);
            require(found != records.end(), "OG-680: no level record of SceneCamera " + name);
            const auto &camera = object->sceneCamera();
            for (std::size_t axis = 0; axis < 3; ++axis)
                require(camera.position[axis] == float(found->second.eye[axis]) &&
                            camera.lookAt[axis] == float(found->second.target[axis]),
                        "OG-680: " + name + ": position or look-at differs from its level record");
            loaded.insert(name);
        }
    require(!records.empty() && loaded.size() == records.size(),
            "OG-680: " + std::to_string(loaded.size()) + " SceneCameras of " + std::to_string(records.size()) + " records");
    std::cout << "OG-680: " << loaded.size() << " SceneCameras equal their level records\n";
}

// OG-372: Application::Quit 0x2d4cd1 tears the world down whatever GS3DStuff::load reached: popState while the
// StateMachine size is positive, then GS3DStuff::tearDown 0x2df419, whose first calls are AIManager::getInstance
// (0x2df424; the first call builds the manager, AIManager() 0x340129 attaching 17 / 18 / 20 / 21) and
// AIManager::clean 0x3406a9 (0x2df426; its four detaches read Application +0x38 at 0x34070c / 0x340710), then
// GameObjectManager::Clear 0x314fa0 on s_gom (loaded at 0x2df430, call 0x2df432), which skips the lists
// (0x314fae..0x314fb2) and the delete (0x314fce) of a NULL s_gom. A session never loaded therefore tears down
// without a load step: the AI owner is built by the teardown when nothing built it before, and an AI owner built
// in an earlier session reaches this session's EventManager.
void retailNeverLoadedTeardown(Application &app, std::unique_ptr<RetailWorldSession> session, bool firstTeardown) {
    require(app.session == session.get() && !session->gameState() && !session->loader().manager(),
            "OG-372: the never-loaded session is the application's, with no GS3DStuff and no GameObjectManager");
    require(app.ai.managerBuilt() == !firstTeardown,
            "OG-372: AIManager::getInstance has not run before the first teardown, and stays built after it");
    // Application::Init 0x2d5591 stores the EventManager counts 0; CControlManager() 0x32d235's init 0x32d201
    // queues the driving (vt+0x10 deactivate 0x32d9e5: 6) and sniper (deactivate 0x32f121: 4) handler detaches and
    // the on-foot handler's (vt+0xc activate 0x32e665) 4 attaches; EventManager::attach / detach 0x354861 / 0x35488d
    // only queue. Nothing raises before the world loads, so they are still pending: clean's 4 detaches (and, on the
    // first teardown, AIManager()'s 4 attaches) stay within the 200-entry pending queues.
    const auto &events = session->host().events();
    require(events.pendingDetachCount() == 10 && events.pendingAttachCount() == 4 && events.groupCount() == 0,
            "OG-372: a never-loaded session's EventManager holds only the CControlManager init registrations");
    // OG-380: tearDown's CameraManager::getInstance 0x2df4b6 / clean 0x2df4ba run whatever the load reached: the
    // application CameraManager returns to its ctor state (+0x98 touch-screen inputs false) even with no world.
    app.camera.setTouchScreenInputs(true);
    session.reset();
    app.session = nullptr;
    require(app.ai.managerBuilt(), "OG-372: GS3DStuff::tearDown 0x2df424 AIManager::getInstance built the manager");
    require(!app.camera.touchScreenInputsEnabled() && !app.camera.follow.physics,
            "OG-380: GS3DStuff::tearDown 0x2df4ba CameraManager::clean ran for the never-loaded session");
    std::cout << "OG-372: never-loaded session destroyed (" << (firstTeardown ? "first" : "later")
              << " AIManager teardown)\n";
}

// OG-372: a loaded session's teardown (Application::Quit 0x2d4cd1). A second application loads a world through
// switchState<GSLoading> until GS3DStuff has run one update (the loop of retail() below), then destroys it: every
// state of this session leaves the application StateMachine (GS3DStuff's dtor 0x2e05a1, detach(4) on Application
// +0x38), then GS3DStuff::tearDown's AIManager::clean (0x2df426) deletes every controller and detaches the
// manager, GameObjectManager::Clear (0x2df432) empties list0, list2 and list1, and CameraManager::clean 0x332011
// (0x2df4ba, the session host's unloadCamera) releases the FollowCamera's +0x24 attributes in this world.
// SpawnPoint::ClearAllSpawnInstances (0x2df4d4) deletes the pooled objects before `delete playerTest`, so no pooled
// Vehicle's cleanupSounds matches its NULL driver with a released GetPlayer(): the rig's RetailMediaBackend::stopBig
// stays strict (SoundManager::stopSound 123 / 106 is not reached). The application goes after the session, as
// Application::Quit deletes its EventManager after tearDown.
// OG-486: GSLoading to GS3DStuff over `session`, as retailLoadedTeardown's first loop runs it (the update, then while
// loading the scene update and Application::_Draw's drawAll), until one update after the switch. Returns the updates.
std::int32_t og486LoadSession(Application &app, RetailWorldSession &session) {
    std::int32_t updates = 0, switchedAt = -1;
    while (updates < 40 && !(switchedAt >= 0 && updates > switchedAt)) {
        session.virtualTimer().tick();
        const bool switched = session.update(33.0);
        if (!switched) {
            session.boundary().updateScene(-123456.0f, false, session.virtualTimer());
            if (app.drawAll) {
                const auto drawStop = rejection(
                    [&] { session.boundary().sceneManager().drawAll(session.boundary().sceneDrawAllHost()); });
                require(drawStop.empty(), "OG-486: the second session's drawAlls complete: " + drawStop);
                (void)session.boundary().takeBatchDraws();
                (void)session.boundary().takeMeshDraws();
            }
        }
        app.clock.now += 33;
        ++updates;
        if (switched)
            switchedAt = updates;
    }
    require(switchedAt >= 0, "OG-486: the second session switched to GS3DStuff");
    return updates;
}

void retailLoadedTeardown(const std::filesystem::path &directory) {
    auto app = std::make_unique<Application>(directory);
    auto session = std::make_unique<RetailWorldSession>(app->owners());
    app->session = session.get();
    app->hosts.bind(*session);
    session->enterLoading();
    std::int32_t updates = 0, switchedAt = -1;
    bool skinDrawn = false, skinValid = true; // OG-402
    std::weak_ptr<RetailActorDeformationPipeline> pthugComposition; // OG-402 review
    while (updates < 40 && !(switchedAt >= 0 && updates > switchedAt)) {
        session->virtualTimer().tick();
        const bool switched = session->update(33.0);
        // OG-377 (review): Application::_Draw after the update, as retail() below composes it: the scene update, then
        // with +0x68 set drawAll 0x2d87a9, whose camera registration stores the ViewArea the first GS3DStuff::update's
        // updateVisibility reads (OG-369; without it that read is the SViewFrustum ctor 0x25662c strict stop). The
        // drawAll registers the +0x3d8 batch grid; OG-387: +0x3ac is empty during the load, so it completes. After the
        // switch GS3DStuff::update refills +0x3ac and (OG-402) the drawAll walks and renders its actor entries.
        if (!switched) {
            session->boundary().updateScene(-123456.0f, false, session->virtualTimer());
            if (app->drawAll) {
                const auto drawStop =
                    rejection([&] { session->boundary().sceneManager().drawAll(session->boundary().sceneDrawAllHost()); });
                // OG-390: the actor entries register through their own vt+0x10; OG-391: so does the visible sun
                // glow; OG-402: the pthug skin node (renderable entry 5) registers and renders: the drawAll completes.
                require(drawStop.empty(),
                        "OG-372 / OG-387 / OG-390 / OG-391 / OG-402: the loaded-teardown session's drawAlls complete "
                        "(after the switch, over the pthug skin node): " + drawStop);
                (void)session->boundary().takeBatchDraws();
                if (switchedAt >= 0) {
                    const auto draws = session->boundary().takeMeshDraws();
                    skinDrawn = skinDrawn || actorSkinDraws(draws, skinValid).second;
                    // OG-402 review: the pthug skin's scene and its DefaultFactory composition, watched past teardown.
                    for (const auto &d : draws)
                        if (d.source == RetailVideoDriverMeshDraw::Source::actorSkin && d.actor &&
                            d.actor->uid() == pthugSkinUid) {
                            pthugComposition = retailActorNodeDeformation(*d.actor);
                        }
                } else
                    (void)session->boundary().takeMeshDraws();
            }
        }
        app->clock.now += 33;
        ++updates;
        if (switched)
            switchedAt = updates;
    }
    auto *manager = session->loader().manager();
    require(switchedAt >= 0 && session->gameState() && manager && manager->lists().first(0) &&
                app->camera.follow.physics,
            "OG-372: the second application loaded its world (GS3DStuff live, GameObjectManager objects, the "
            "FollowCamera's attributes bound)");
    require(skinDrawn && skinValid, "OG-402: the loaded-teardown session's post-switch drawAll renders the pthug skin");
    // OG-486: the session's GameObjectManager refuses, before any unlink, to destroy a Vehicle that a live
    // MissionConditionDriveWell reads (RetailWorldSession::levelObjectDestroyGuard, bound in bindManagerOwners): the
    // original frees a Vehicle only in GameObjectManager::Clear / SpawnPoint::ClearAllSpawnInstances, after
    // ScriptManager::unload deleted the Mission (GS3DStuff::unload) or with no update after it (GS3DStuff::tearDown).
    // Once MissionClearConditions has deleted the condition the car may go, and its adapter's next read throws again
    // (OG-472: OG-475's release on every destroy is gone). Two disabled level cars (list 2) stand in.
    std::vector<RetailVehicle *> parked;
    for (auto *e = manager->lists().first(2); e; e = e->next())
        if (auto *vehicle = dynamic_cast<RetailVehicle *>(e))
            parked.push_back(vehicle);
    require(parked.size() >= 2, "OG-486: the loaded session has two disabled level Vehicles in list 2");
    require(session->host().mission() && session->missionHost().conditions().size() == 0,
            "OG-486: the loaded session has its Mission (loadMissions) and no condition yet");
    {
        auto *car = parked[0];
        const auto name = std::string(car->name() ? car->name() : "(unnamed)");
        const auto handle = RetailWorldScriptGame::handle(car);
        auto &adapter = session->scriptFlowFacade().driveWellVehicle(handle);
        session->scriptFlow().missionRegisterCondition({RetailScriptCondition::Kind::driveWell, handle});
        require(session->driveWellHeld(*car) && session->missionHost().conditions().size() == 1,
                "OG-486: a DriveWell condition over " + name + " is registered");
        const auto category = manager->lists().typeCount(car->levelCategory());
        const auto refused = rejection([&] { manager->lists().removeAndDestroy(car); });
        require(refused.find("OG-486") != std::string::npos && manager->owns(*car) && car->objectList() &&
                    manager->lists().typeCount(car->levelCategory()) == category,
                "OG-486: a mid-session RemoveAndDestroy of " + name +
                    ", which the condition holds, throws before any change: " + refused);
        require(adapter.health() == car->tuning().health, "OG-486: the adapter still reads the live " + name);
        // A deleted condition (its D0 has run, as inside Mission::clearConditions before the list empties) holds no car.
        session->missionHost().conditions().destroy(0);
        require(!session->driveWellHeld(*car), "OG-486: a deleted DriveWell condition no longer holds " + name);
        session->scriptFlow().missionClearConditions();
        require(!session->driveWellHeld(*car) && session->missionHost().conditions().size() == 0,
                "OG-486: MissionClearConditions deleted the condition over " + name);
        manager->lists().removeAndDestroy(car);
        const auto read = rejection([&] { (void)adapter.health(); });
        require(read.find("OG-472") != std::string::npos,
                "OG-486: the adapter of the destroyed " + name + " throws at its next read (OG-472): " + read);
        std::cout << "OG-486: RemoveAndDestroy of the held " << name
                  << " refused; after MissionClearConditions it is destroyed and its adapter's read throws\n";
    }
    // OG-397 review: mesh draw records borrow the session's nodes, so untaken ones leave with it (the application
    // driver outlives the session). The loop took its draws, so one untaken record stands in.
    app->driver.meshDraws.emplace_back();
    const auto untakenMeshDraws = app->driver.meshDraws.size();
    // OG-486: the quit to the main menu's GS3DStuff::unload (beginUnload): ScriptManager::unload 0x33fcb0 deletes the
    // Race, the Mission with its conditions (a DriveWell over the second parked car) and the scripts between
    // AIManager::clean and GameObjectManager::Clear, so no object D2 of the teardown meets any of them.
    auto *kept = parked[1];
    session->scriptFlow().missionRegisterCondition(
        {RetailScriptCondition::Kind::driveWell, RetailWorldScriptGame::handle(kept)});
    require(session->driveWellHeld(*kept), "OG-486: the unload's DriveWell condition holds its car");
    struct UnloadOrder {
        std::size_t heard = 0, vehicles = 0, keptHeard = 0;
        bool mission = false, scripts = false, race = false, raceView = false, held = false;
    };
    const auto order = std::make_shared<UnloadOrder>();
    {
        auto *raw = session.get();
        const auto previous = manager->destroyingObserver();
        require(static_cast<bool>(previous), "OG-486: the session bound its GameObjectManager D2 observer");
        manager->setDestroying([order, previous, raw, kept](RetailLevelObject &object) {
            ++order->heard;
            order->mission = order->mission || raw->host().mission();
            order->scripts = order->scripts || raw->host().scripts();
            order->race = order->race || raw->host().race().has_value();
            order->raceView = order->raceView || rejection([&] { (void)raw->scriptFlow().raceState(); }).empty();
            if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object)) {
                ++order->vehicles;
                order->keptHeard += vehicle == kept;
                order->held = order->held || raw->driveWellHeld(*vehicle);
            }
            previous(object);
        });
    }
    session->beginUnload();
    session.reset();
    app->session = nullptr;
    require(order->heard > 0 && order->vehicles > 0 && order->keptHeard == 1 && !order->mission && !order->scripts &&
                !order->race && !order->raceView && !order->held,
            "OG-486: GS3DStuff::unload's ScriptManager::unload deleted the Race, the Mission, its conditions and the "
            "scripts before the first object D2 (" + std::to_string(order->heard) + " D2s, " +
                std::to_string(order->vehicles) + " Vehicles; mission " + std::to_string(order->mission) +
                ", scripts " + std::to_string(order->scripts) + ", race " + std::to_string(order->race) + "/" +
                std::to_string(order->raceView) +
                ", held " + std::to_string(order->held) + ")");
    std::cout << "OG-486: GS3DStuff::unload: " << order->heard << " object D2s (" << order->vehicles
              << " Vehicles) after ScriptManager::unload, none under a Mission or a live condition\n";
    require(untakenMeshDraws > 0 && app->driver.meshDraws.empty(),

            "OG-397 review: the session's untaken mesh draws leave with it (" + std::to_string(untakenMeshDraws) + ")");
    // OG-402 review: the pthug scene's DefaultFactory composition shares the scene's ownership (the scene holds it only
    // weakly, so there is no cycle) and no session driver keeps it past its render: it goes with the session.
    require(skinDrawn && pthugComposition.expired(),
            "OG-402 review: the pthug skin's scene and DefaultFactory composition leave with the session");
    auto &ai = app->ai.manager();
    require(ai.npcControllers().empty() && ai.vehicleControllers().empty() && !app->camera.follow.physics,
            "OG-372: the loaded teardown cleaned the AIManager lists and released the FollowCamera attributes");
    // OG-486: the second session after the quit to the main menu (OG-476 / OG-478): a fresh load over the same
    // application owners builds its own Mission (no condition), Race and scripts. It ends by GS3DStuff::tearDown
    // (Application::Quit's path, no ScriptManager::unload): its Clear frees a car that a live DriveWell condition still
    // holds, as the original's does, and nothing reads that condition again.
    // The quit is reached from the in-game menu, whose GSInGameMenu::update set Application +0x68 clear
    // (SetDrawAll(false), 0x2e2858) before Menus::Map: the next load draws no scene until its step 13 sets it.
    app->drawAll = false;
    {
        auto second = std::make_unique<RetailWorldSession>(app->owners());
        app->session = second.get();
        app->hosts.bind(*second);
        second->enterLoading();
        const auto loadUpdates = og486LoadSession(*app, *second);
        auto *gom = second->loader().manager();
        require(gom && second->host().mission() && second->host().scripts() && second->host().race() &&
                    second->missionHost().conditions().size() == 0 &&
                    second->teardownPath() == RetailWorldSession::Teardown::tearDown,
                "OG-486: the second session loaded its own Mission (no condition), Race and scripts");
        RetailVehicle *car = nullptr;
        for (auto *e = gom->lists().first(2); e && !car; e = e->next())
            car = dynamic_cast<RetailVehicle *>(e);
        require(car != nullptr, "OG-486: the second session has a disabled level Vehicle in list 2");
        second->scriptFlow().missionRegisterCondition(
            {RetailScriptCondition::Kind::driveWell, RetailWorldScriptGame::handle(car)});
        require(second->driveWellHeld(*car), "OG-486: the second session's DriveWell condition holds its car");
        const auto held = std::make_shared<int>(-1);
        {
            auto *raw = second.get();
            const auto previous = gom->destroyingObserver();
            gom->setDestroying([held, previous, raw, car](RetailLevelObject &object) {
                if (&object == car)
                    *held = raw->host().mission() && raw->driveWellHeld(*car);
                previous(object);
            });
        }
        second.reset();
        app->session = nullptr;
        require(*held == 1, "OG-486: GS3DStuff::tearDown's Clear freed the car its live DriveWell condition held (" +
                                std::to_string(*held) + ")");
        std::cout << "OG-486: a second session loaded after " << loadUpdates
                  << " updates; its GS3DStuff::tearDown freed a car under a live DriveWell condition\n";
    }
    app.reset();
    std::cout << "OG-372: loaded session destroyed after " << updates << " updates (GS3DStuff at " << switchedAt
              << ")\n";
}

// OG-400: the session's scene manager right after GS3DStuff::load step 4. compileBatch's drawAll (CCustomSceneManager::
// drawAll 0x2d87a9 with +0x3ea set) wrote +0x230 = (0, 0, 0) (0x2d881c..0x2d8820: no active camera, +0x22c, before
// load step 5's CameraManager::getInstance 0x2dfee6) and walked the collectAllNodes snapshot, so each step-4 light's
// CLightSceneNode::OnRegisterSceneNode 0x259335 left one pass-1 SDistanceNodeEntry 0x2173d1 (node, data NULL, distance
// against (0, 0, 0)) on +0x174, light order, and one Stats[0] call. No drawAll ran before (Application +0x68 is set at
// step 13). Returns "" when the manager holds exactly that, else what differs.
std::string og400CompileLights(RetailWorldSession &session) {
    const auto &manager = session.boundary().sceneManager();
    const auto *scene = session.cityScene();
    if (!scene || scene->lightCount() != 2)
        return "the city scene has no 2 step-4 lights";
    if (manager.activeCamera())
        return "an active camera at load step 4";
    if (manager.cameraWorldPosition() != RetailBatchVector{0.f, 0.f, 0.f})
        return "+0x230 is not (0, 0, 0)";
    if (manager.lightList().size() != scene->lightCount() || manager.registrationCalls() != scene->lightCount() ||
        manager.rejectedRegistrations() != 0)
        return "+0x174 holds " + std::to_string(manager.lightList().size()) + " entries after " +
               std::to_string(manager.registrationCalls()) + " registration calls";
    for (std::size_t i = 0; i < scene->lightCount(); ++i) {
        const auto &entry = manager.lightList()[i];
        const auto &abs = *scene->lightNode(i).absolute;
        const double expected = retailDistanceNodeEntryDistance({abs[12], abs[13], abs[14]}, {0.f, 0.f, 0.f},
                                                                scene->lightState(i).box);
        if (entry.node != &session.boundary().cityLightRenderNode(i) || entry.data != nullptr ||
            std::memcmp(&entry.distance, &expected, sizeof expected) != 0)
            return "+0x174 entry " + std::to_string(i) + " is not light " + std::to_string(i) + "'s against (0, 0, 0)";
    }
    return "";
}

// OG-746 (from the city's fog test): SMaterial flag 16, which setBasicRenderStates 0x2c6808 turns into GL_FOG, on
// everything a frame of the session draws. The expectations are the original's calls with flag 16, all of them
// (llvm-objdump --mcpu=arm1136jf-s; FOG.md "Producers"): on by loadCityPart 0x2df27c, Character::bindAnimation 0x2f24f8
// (the shadow), showBloodPuddle 0x2f2d10, showBloodSplash 0x2f3178, PlayerTest::switchContext 0x301d10,
// LevelObject::grabSceneNode 0x316ca2 / showHighlight 0x316d68 / Load 0x3170ea, Explosion::loadExplosion 0x32f698,
// loadWeaponFlash 0x3305fa and Weapon::Load 0x3307aa; off by Trail::CreateMeshSceneNode 0x348e6e and the sky box
// (0x2f9840). Whatever none of them reaches keeps the constructor's 0x387, without fog: the sun glow, an Item's glow, the Lock's sign and
// a pooled Vehicle's shadow, which setupSceneNode 0x309c06 has moved out of the scene that grabSceneNode flags. So do the
// smoke, fire and lights that Vehicle::grabSceneNode 0x310499 hangs into the car after the flags, until the car's scene
// is grabbed again with them still in it.
class DrawnFog {
  public:
    std::map<std::string, std::size_t> seen;

    void frame(RetailWorldSession &session, const std::vector<RetailVideoDriverBatchDraw> &batches,
               const std::vector<RetailVideoDriverVertexDraw> &vertices, const std::vector<RetailVideoDriverMeshDraw> &meshes) {
        for (const auto &draw : batches)
            expect((draw.material.flags & retailMaterialFogFlag) != 0, true, "city batch");
        for (const auto &draw : vertices)
            expect(retailMaterialFogEnabled(draw.material.state), false,
                   draw.source == RetailVideoDriverVertexDraw::Source::sunGlow  ? "sun glow"
                   : draw.source == RetailVideoDriverVertexDraw::Source::skyBox ? "sky box"
                                                                                : "trail");
        objects(session);
        for (const auto &draw : meshes) {
            if (!draw.actor) {
                expect((draw.material->flags & retailMaterialFogFlag) != 0, true, "city billboard");
                continue;
            }
            const RetailActorSceneNode *root = draw.actor;
            std::string path;
            while (root && !roots.count(root)) {
                path = root->name() + "/" + path;
                root = root->parent();
            }
            const bool fog = retailMaterialFogEnabled(draw.actorMaterial->state());
            if (root) {
                const auto &owner = roots.at(root);
                if (owner.fog)
                    expect(fog, *owner.fog, owner.kind);
                else
                    ++seen[owner.kind + ", taken out of a scene in the frame of its next grab"];
            } else if (path.find("p_explosion_max/") != std::string::npos)
                expect(fog, true, "explosion");
            else if (path.find("collectible_glow_max/") != std::string::npos)
                expect(fog, false, "Item glow");
            else if (path.find("sfx_lock_max/") != std::string::npos)
                expect(fog, false, "lock sign");
            else
                throw std::runtime_error("OG-746: a drawn node without an owner: " + path);
        }
    }

    // A car gives its scene back to the pool and gets the same one again. This time LevelObject::grabSceneNode's flags
    // reach the smoke, fire and lights that the first grab hung into the scene. The shadow is no longer in the scene and
    // stays without fog.
    void grabbedAgain(RetailWorldSession &session) {
        auto &lists = session.loader().manager()->lists();
        RetailVehicle *car = nullptr;
        for (auto *entry = lists.first(0); entry && !car; entry = entry->next())
            if (auto *vehicle = dynamic_cast<RetailVehicle *>(entry); vehicle && vehicle->sceneNode() && vehicle->pooledScene().siren)
                car = vehicle;
        require(car != nullptr, "OG-746: a car with a pooled scene");
        car->disable(); // an enabled car would make its body a second time
        if (!car->sceneNode())
            car->grabSceneNode(0, nullptr);
        auto *const scene = car->sceneNode();
        const auto nodes = car->pooledScene();
        const std::map<std::string, const RetailActorScene *> hungFirst{{"smoke", nodes.repairGlass}, {"fire", nodes.repairLight},
                                                                       {"light", nodes.lights[0]}, {"siren", nodes.siren}};
        car->dropSceneNode();
        // Every other free scene of the car's pool is taken, so that the pool has only this one left.
        auto &pools = session.pools();
        int id = -1;
        for (std::size_t p = 0; p < pools.poolCount(); ++p)
            for (std::size_t n = 0; n < pools.pool(p).size(); ++n)
                if (&pools.pool(p).node(n).scene() == scene)
                    id = static_cast<int>(p);
        require(id >= 0, "OG-746: the car's scene is of a pool");
        for (int left = static_cast<int>(pools.pool(id).size()) - pools.pool(id).used(); left > 0; --left)
            pools.grab(id, nullptr, 0, nullptr);
        require(pools.drop(id, scene), "OG-746: the car's scene was free");
        car->grabSceneNode(0, nullptr);
        require(car->sceneNode() == scene, "OG-746: the car has the same scene again");
        for (const auto &[kind, effect] : hungFirst) // only a police car has the node that the siren hangs from
            materials(effect->root(), kind != "siren" || nodes.sirenMount, "Vehicle's " + kind + " of a scene grabbed again");
        // The second grab hangs in what the effects' own pools give, the same ones or others, and flags none of them itself.
        // An effect has the flag only if it was in a scene when that was grabbed.
        std::set<const RetailActorSceneNode *> added;
        const auto again = car->pooledScene();
        for (const auto *effect : {again.repairGlass, again.repairLight, again.lights[0], again.lights[1], again.lights[2],
                                   again.lights[3], again.siren})
            if (effect && effect != nodes.repairGlass && effect != nodes.repairLight && effect != nodes.siren &&
                std::find(nodes.lights.begin(), nodes.lights.end(), effect) == nodes.lights.end())
                added.insert(&effect->root());
        for (const auto *effect : added)
            if (!either.count(effect))
                materials(*effect, flagged.count(effect) != 0, "effect of the second grab");
        materials(scene->root(), true, "Vehicle grabbed again", added);
        materials(*car->pooledScene().shadow, false, "shadow of a Vehicle grabbed again");
    }

  private:
    struct Owner {
        std::string kind;
        std::optional<bool> fog;
    };
    std::map<const RetailActorSceneNode *, Owner> roots;
    std::map<const RetailActorScene *, const RetailVehicle *> holders;                     // the car of each scene
    std::map<const RetailActorSceneNode *, const RetailActorSceneNode *> hung;             // the car scene that each effect hung in, a frame ago
    std::set<const RetailActorSceneNode *> cars;                                           // the root of each car's scene
    std::set<const RetailActorSceneNode *> flagged, either;                                // effects a second grab reached

    void expect(bool fog, bool expected, const std::string &kind) {
        ++seen[kind];
        require(fog == expected, "OG-746: material flag 16 of a " + kind + " is " + std::to_string(fog));
    }
    void materials(const RetailActorSceneNode &node, bool expected, const std::string &kind,
                   const std::set<const RetailActorSceneNode *> &except = {}) {
        for (std::size_t i = 0; i < node.materialCount(); ++i)
            expect(retailMaterialFogEnabled(node.materialOwner(i)->state()), expected, kind);
        for (const auto *child : node.children())
            if (!except.count(child))
                materials(*child, expected, kind, except);
    }
    void objects(RetailWorldSession &session) {
        roots.clear();
        const auto add = [&](RetailLevelObject &object) {
            auto *scene = object.sceneNode();
            if (!scene)
                return;
            if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object)) {
                const auto &nodes = vehicle->pooledScene();
                const bool pooled = (object.flags() & 0x200u) != 0; // LevelObject::Load step 3: a pooled model
                roots[&scene->root()] = {"Vehicle", true};
                roots[nodes.shadow] = {pooled ? "pooled Vehicle's shadow" : "loaded Vehicle's shadow", !pooled};
                effects(*vehicle, *scene);
            } else if (auto *character = dynamic_cast<RetailCharacter *>(&object)) {
                const bool player = &object == static_cast<RetailLevelObject *>(session.player().get());
                roots[&scene->root()] = {player ? "Player" : "Character", true};
                roots[character->shadowNode()] = {player ? "Player's shadow" : "Character's shadow", true};
            } else
                roots[&scene->root()] = {"LevelObject", true};
        };
        auto &lists = session.loader().manager()->lists();
        for (int list = 0; list < 3; ++list)
            for (auto *entry = lists.first(list); entry; entry = entry->next())
                if (auto *object = dynamic_cast<RetailLevelObject *>(entry))
                    add(*object);
        if (session.player())
            add(*session.player());
        for (auto &[effect, car] : hung)
            car = carOf(effect);
        for (auto holder = holders.begin(); holder != holders.end();) // a scene that no car has now is in its pool
            holder = roots.count(&holder->first->root()) ? std::next(holder) : holders.erase(holder);
    }
    const RetailActorSceneNode *carOf(const RetailActorSceneNode *node) const {
        while (node && !cars.count(node))
            node = node->parent();
        return node;
    }
    void effects(const RetailVehicle &vehicle, const RetailActorScene &scene) {
        const auto &nodes = vehicle.pooledScene();
        cars.insert(&scene.root());
        const auto within = [&](const RetailActorSceneNode *node) { return carOf(node) == &scene.root(); };
        if (auto &holder = holders[&scene]; holder != &vehicle) { // Vehicle::grabSceneNode ran on this scene
            holder = &vehicle;
            // One that is no longer in it can have been taken out by another car before or after that.
            for (const auto &[effect, top] : hung)
                if (top == &scene.root())
                    (within(effect) ? flagged : either).insert(effect);
        }
        const auto effect = [&](const RetailActorScene *child, const std::string &kind) {
            if (!child)
                return;
            const auto *root = &child->root();
            hung.emplace(root, nullptr);
            if (flagged.count(root))
                roots[root] = {kind + " of a scene grabbed again", true};
            else if (either.count(root))
                roots[root] = {kind, std::nullopt};
            else
                roots[root] = {kind, false};
            // Most of them are hidden (no fire, no lights by day), so every one in a car is checked, not only the drawn.
            if (const auto &owner = roots.at(root); owner.fog)
                materials(*root, *owner.fog, "hidden or drawn " + owner.kind);
        };
        effect(nodes.repairGlass, "Vehicle's smoke");
        effect(nodes.repairLight, "Vehicle's fire");
        for (const auto *light : nodes.lights)
            effect(light, "Vehicle's light");
        effect(nodes.siren, "Vehicle's siren");
    }
};

void retail(const std::filesystem::path &directory) {
    auto &log = RetailWorldSessionReachLog::get();
    log.entries.clear();
    // OG-280: the K08 / K17 teardown host methods (HOST_INVENTORY.md "Minimum world-load set") are the session's
    // own production facades. OG-372: the never-loaded sessions below are destroyed (retailNeverLoadedTeardown) and
    // a second application destroys a loaded one (retailLoadedTeardown). OG-385: the loaded session of this
    // application is destroyed too (retailRunTeardown), then the application. retailFailureStates (last) leaves
    // GSFailure, GSBlockingTutorial and GSBustedMenu on the application StateMachine; StateMachine::popState 0x2d63f9
    // runs each state's vt+0xc GameState::dtor before its vt+4 D0 (OG-380: the D2s 0x2e12a9 / 0x2e0f09 only store the
    // vtables): GSBustedMenu::dtor 0x2e0f91 (MenuManager::showTexts 0x2e4161, CHudManager::show 0x3235b1,
    // ScriptManager::resume 0x33cffd) and GSBlockingTutorial::dtor 0x2e0cd1 (showTexts, CHudManager::unlock 0x3235ed,
    // resume). showTexts is RenderFX::SetVisible("Texts", true) on MenuManager +0xbc (0x2e4162..0x2e4172), the MyMenuFX
    // MenuManager::setup 0x2e574d builds at Application::Init, so the application's MenuManager is the production
    // MenuRuntime's (newmenu.swf); resume is a strb 0 at ScriptManager +0x4c, so the application ScriptManager
    // (FailureScriptManager) stays bound until the session is gone. WORLD_LOAD.md "OG-385".
    auto *app = new Application(directory);
    // OG-367: os::Timer's virtual timer is the device's, so two sessions of one process see one continuous virtual
    // time. A first session borrows it for a few appRun ticks; the session below continues from it (the original's
    // initTimer runs only at device creation, so no session restarts the time at 0). OG-372: each session is the
    // application's (Application +0x38, the AI owner's EventManager) from its construction, as the production
    // ApplicationWorld binds `current`, and the two below are destroyed without being loaded.
    std::uint32_t firstSessionTicks = 0, firstSessionTime = 0;
    {
        auto first = std::make_unique<RetailWorldSession>(app->owners());
        app->session = first.get();
        require(&first->virtualTimer() == &app->virtualTimer, "OG-367: the session borrows the device's virtual timer");
        for (int i = 0; i < 3; ++i) {
            app->clock.now += 33;
            first->virtualTimer().tick();
        }
        firstSessionTicks = first->virtualTimer().tickCount();
        firstSessionTime = first->virtualTimer().getTime();
        require(firstSessionTicks == 3 && firstSessionTime == 99,
                "OG-367: the device virtual timer runs from its device-creation epoch (3 ticks, 99 ms)");
        retailNeverLoadedTeardown(*app, std::move(first), true);
    }
    {
        // A session whose owners pass no device virtual timer has none of its own.
        auto owners = app->owners();
        owners.virtualTimer = nullptr;
        // OG-479: the application's AchievementManager (the menu's state) is the session's K13 manager, copied and
        // attached to the session loader's GSLoading::s_bGameLoaded word.
        auto menuAchievements = std::make_unique<RetailAchievementState>(readRetailAchievements(app->files));
        menuAchievements->complete(3);
        menuAchievements->setGameLoaded(false);
        owners.achievements = menuAchievements.get();
        auto orphan = std::make_unique<RetailWorldSession>(owners);
        // Checked after the teardown below (a failed require here would skip it).
        const bool adopted = &orphan->achievementState() != menuAchievements.get() &&
                             orphan->achievementState().completed(3) &&
                             orphan->achievementState().completedCount() == 1 &&
                             orphan->achievementState().gameLoaded() == orphan->loader().gameLoaded() &&
                             &orphan->achievements().state() == &orphan->achievementState();
        app->session = orphan.get();
        std::string message;
        try {
            orphan->virtualTimer();
        } catch (const std::logic_error &e) {
            message = e.what();
        }
        require(message.find("initTimer 0x1e095c") != std::string::npos,
                "OG-367: a session without the device virtual timer throws: " + message);
        // OG-372 (failure mode a): the AIManager the first teardown built reaches this session's EventManager.
        retailNeverLoadedTeardown(*app, std::move(orphan), false);
        require(adopted, "OG-479: the session's AchievementManager is the application's, attached to the loader's word");
    }
    app->clock.now += 33;
    auto *session = new RetailWorldSession(app->owners());
    // OG-385: GSLoading::s_bGameLoaded 0x4b6eec for the menu's Options refresh is the session loader's word, bound as
    // ApplicationWorld binds it (unbound again before the session is destroyed, retailRunTeardown).
    app->menuRuntime.bindGameLoaded(session->loader().gameLoadedWord());
    require(&session->virtualTimer() == &app->virtualTimer && session->virtualTimer().tickCount() == firstSessionTicks &&
                session->virtualTimer().getTime() == firstSessionTime,
            "OG-367: a second session continues the device's virtual timer (no restart at 0)");
    session->virtualTimer().tick();
    require(session->virtualTimer().getTime() == firstSessionTime + 33 &&
                session->virtualTimer().tickCount() == firstSessionTicks + 1,
            "OG-367: the second session's first tick advances the first session's virtual time");
    auto &h = app->hosts;
    h.bind(*session);
    // OG-199 (K12): one SoundManager. The session's RetailWorldSound is a view of the application's
    // RetailAudio, and every part that reaches K12 reaches that one object: the K08 part's CarSounds
    // callbacks (stored by Vehicle::Load) are RetailAudio's, the K14 / K04 / K30 sound dependencies are
    // the session's K12 part.
    require(&session->sound().audio() == &app->audio, "K12: RetailWorldSound views the application's RetailAudio");
    require(&session->vehicleScene().carSoundCallbacks() == &app->audio.carSoundCallbacks(),
            "K12: the K08 part's CarSounds callbacks are the one SoundManager's");
    // OG-202 (K24): the session's camera part is the world half of the session host's one
    // RetailPlayerCameraHost.
    require(session->host().playerCameraHost().boundWorld() == &session->camera(),
            "K24: RetailWorldCamera is bound into the session host's RetailPlayerCameraHost");
    // OG-254 (review): row 12 before GS3DStuff::load step 11 (no Script table) throws naming loadScript.
    {
        std::string message;
        try {
            session->updateScripts(33);
        } catch (const std::logic_error &e) {
            message = e.what();
        }
        require(message.find("ScriptManager::loadScript 0x33ef8d") != std::string::npos,
                "OG-254: ScriptManager::update before loadScript does not throw naming 0x33ef8d: " + message);
    }
    app->session = session;
    std::int32_t updates = 0, lastCompleted = -1;
    bool switched = false;
    std::string stop;
    // OG-249: switchState<GSLoading> 0x2e7479 on the application StateMachine, then one
    // StateMachine::update per Application::_Update (GSLoading::update, then GS3DStuff::update after the
    // switch) until the first refusal. OG-327: since ScriptManager::setState is owned the first GS3DStuff::update
    // can complete, so the loop ends after that one update (the expectations below are its state).
    std::int32_t switchedAt = -1, step1Frame = -1;
    // OG-335: the first GS3DStuff::update's elapsed time (`getRealTime() - lastTime`), read just before that update
    // (the one after the switch), and the frames since GS3DStuff::load step 1; -1 while not reached.
    std::int64_t firstElapsed = -1, firstElapsedFrames = -1;
    std::string step4Lights = "load step 4 not reached";
    std::string sceneStop;
    std::int32_t sceneUpdates = 0, sceneStopStep = -1;
    float sceneStopTime = -1.0f;
    std::string drawStop, preDrawRead;
    std::int32_t drawStopUpdate = -1, drawAlls = 0;
    std::size_t firstGridSolids = 0, firstGridRegistrations = 0, firstBatchDraws = 0;
    std::int32_t firstDrawn = -1;
    bool firstGridMatches = false, firstOnlyGrid = false, loadDrawsComplete = true;
    try {
        session->enterLoading();
        require(app->stateMachine.isDrawable() && session->loadingStateObject() && !session->gameState(),
                "OG-249: GSLoading is the application StateMachine's top state");
        while (updates < 40 && !(switched && updates > switchedAt)) {
            const auto before = session->loading().step();
            log.step = before;
            if (before == 1)
                step1Frame = updates; // GS3DStuff::load step 1 stores lastTime = the clock before this frame's step
            if (switched && firstElapsed < 0) {
                firstElapsed = app->clock.now - session->loader().lastTime();
                firstElapsedFrames = updates - step1Frame;
            }
            // OG-400 review: a stale +0x230 before load step 4 (as a previous drawAll would leave it): the compile
            // drawAll's prologue stores the literal 0 (0x2d8b14) over it before any light registers.
            if (before == 4)
                session->boundary().sceneManager().setCameraWorldPosition({1.f, 2.f, 3.f});
            session->virtualTimer().tick(); // OG-358: appRun's os::Timer::tick before Application::Update
            const bool now = session->update(33.0);
            if (before == 4 && session->loading().step() == 5)
                step4Lights = og400CompileLights(*session);
            // OG-358: Application::_Draw's CCustomSceneManager::update(-123456.0f, false) on the session's scene
            // manager until its root walk stops (OG-373: it no longer stops during the load).
            if (sceneStop.empty() && !now) {
                try {
                    session->boundary().updateScene(-123456.0f, false, session->virtualTimer());
                    ++sceneUpdates;
                } catch (const std::logic_error &e) {
                    sceneStop = e.what();
                    sceneStopStep = session->loading().step();
                    // Time (+0x380) was stored before the root walk stopped.
                    sceneStopTime = static_cast<float>(session->virtualTimer().getTime());
                }
                // OG-377: then, with Application +0x68 set (load step 13), the scene manager's drawAll 0x2d87a9. Its
                // active camera registers first (the ViewArea the next GS3DStuff::updateVisibility reads, OG-369);
                // the manager's OnRegisterSceneNode then registers the +0x3d8 batch grid and (OG-387) walks +0x3ac,
                // which load step 4 emptied after the compile (no updateVisibility has run yet): the passes run and
                // clear every list.
                if (app->drawAll) {
                    // Before the first drawAll the ViewArea is the SViewFrustum ctor's (cameraPosition.Y never
                    // written): reading it is a strict stop.
                    if (drawStopUpdate < 0)
                        preDrawRead = rejection([&] { (void)session->visibilityBox(); });
                    const auto stopped = rejection(
                        [&] { session->boundary().sceneManager().drawAll(session->boundary().sceneDrawAllHost()); });
                    const auto &manager = session->boundary().sceneManager();
                    // After the switch the first GS3DStuff::update filled +0x3ac (checked after the loop).
                    if (!switched)
                        loadDrawsComplete = loadDrawsComplete && stopped.empty() && manager.cameraList().empty() &&
                                        manager.solidList().empty() && manager.skyBoxList().empty() &&
                                        manager.shadowList().empty() && manager.transparentList().empty() &&
                                        manager.currentRenderPass() == RetailSceneRenderPass::none;
                    const auto batchDraws = session->boundary().takeBatchDraws();
                    if (drawStopUpdate < 0) {
                        drawStop = stopped;
                        drawStopUpdate = updates;
                        firstBatchDraws = batchDraws.size();
                        firstDrawn = manager.drawnAttribute();
                        // OG-381 / OG-387: the first drawAll's grid registration (a fresh TickCount), recorded by the
                        // boundary: the opaque group's one (grid, NULL, NULL, pass 3) solid registration, against
                        // RetailBatchGrid::frame over a fresh grid at that tick; nothing else registers (+0x3ac empty).
                        const auto &registered = session->boundary().registrations();
                        firstOnlyGrid = !registered.empty();
                        for (const auto &r : registered) {
                            firstOnlyGrid = firstOnlyGrid &&
                                            r.node == RetailWorldSessionBoundary::RenderNode::batchGrid && r.pass == 3;
                            firstGridSolids += r.node == RetailWorldSessionBoundary::RenderNode::batchGrid &&
                                               r.accepted && !r.data && !r.material;
                        }
                        RetailBatchGrid reference(session->batchStream()->draws);
                        const auto &expected =
                            reference.frame(*session->boundary().cameraViewFrustum(), session->virtualTimer().tickCount());
                        const auto &selected = session->batchGrid()->lastFrame();
                        firstGridMatches = selected.passedCells == expected.passedCells &&
                                           selected.visibleSegments == expected.visibleSegments &&
                                           selected.registrations.size() == expected.registrations.size() &&
                                           !expected.registrations.empty() && expected.registrations.front().opaqueGroup;
                        firstGridRegistrations = selected.registrations.size();
                    }
                    ++drawAlls;
                }
            }
            app->clock.now += 33; // OG-335: one 33 ms frame per StateMachine::update
            ++updates;
            if (now) {
                switched = true;
                switchedAt = updates;
            }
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
    // OG-335: the first GS3DStuff::update's elapsed time is the stepped clock's, from GS3DStuff::load step 1
    // (lastTime) to that update: one 33 ms frame per update in between, whatever the load's wall-clock time.
    std::cout << "first GS3DStuff::update elapsed: " << firstElapsed << " ms\n";
    // OG-358: the scene update composes on the session (virtual time from the stepped device clock, the root walk over
    // RetailActorGraph). OG-373: the root walk passes every root child the load adds (the city node's subtree, the
    // step-4 lights and billboard roots, the camera and its glow, the sky box, the trail meshes, the impacts and the
    // bullet manager), so no update stops during the load.
    std::cout << "scene manager updates: " << sceneUpdates << ", stop at step " << sceneStopStep << ": " << sceneStop
              << '\n';
    require(step4Lights.empty(), "OG-400: load step 4's compile drawAll leaves both lights' pass-1 entries on +0x174, "
                                 "against +0x230 = (0, 0, 0) (no active camera before load step 5): " + step4Lights);
    require(sceneStop.empty() && sceneStopStep == -1 && sceneStopTime < 0.0f && sceneUpdates == updates - 1 &&
                session->boundary().sceneManager().time() ==
                    static_cast<float>(session->virtualTimer().getTime()) &&
                session->virtualTimer().tickCount() == firstSessionTicks + 1 + static_cast<std::uint32_t>(updates),
            "OG-373: CCustomSceneManager::update's root walk completes on every load update: " + sceneStop);
    // OG-377: the first drawAll is the one after load step 13's SetDrawAll(true) (update 31, loop index 30). OG-387:
    // load step 4 emptied +0x3ac after the compile (0x2dfe18) and no GS3DStuff::updateVisibility has refilled it, so
    // every load drawAll registers the camera and the batch grid only, then runs its passes (the camera's render, the
    // grid's IBatchSceneNode::render 0x2b7975 into driver records) and clears every list.
    std::cout << "drawAll calls: " << drawAlls << ", first at update " << drawStopUpdate
              << ", stop: " << (drawStop.empty() ? std::string("none") : drawStop) << '\n';
    require(preDrawRead.find("SViewFrustum ctor 0x25662c") != std::string::npos,
            "OG-369: the view frustum before the first drawAll is the SViewFrustum ctor's (a strict stop): " +
                preDrawRead);
    require(drawAlls > 0 && drawStopUpdate == 30 && drawStop.empty() && loadDrawsComplete &&
                session->boundary().renderableListCleared() && session->boundary().cullBatchToggled() &&
                session->boundary().cameraViewFrustum().has_value(),
            "OG-387: every drawAll before the GS3DStuff switch stores the camera ViewArea, registers the batch grid, walks "
            "the empty +0x3ac and "
            "completes its passes with every list cleared: " + drawStop);
    std::cout << "OG-381 first drawAll batch grid: " << firstGridRegistrations << " registrations, " << firstGridSolids
              << " solid grid entry, drawn " << firstDrawn << ", " << firstBatchDraws << " batch draws\n";
    require(firstGridMatches && firstOnlyGrid && firstGridSolids == 1 && firstDrawn == 1 && firstBatchDraws > 0 &&
                session->boundary().sceneManager().isCullingEnabled(),
            "OG-381 / OG-387: the first drawAll's CBatchGridSceneNode::OnRegisterSceneNode 0x2da2e1 selects "
            "RetailBatchGrid::frame's segments and registers the opaque group as the one solid entry; its render records "
            "the grid's batch draws");
    {
        // OG-373: one more Application::_Draw scene update after the first GS3DStuff::update. OG-369 / OG-377: that
        // update's row 16 read the ViewArea of the drawAll before it, the camera still at its (0, 0, 0) ctor position
        // (CameraManager moves it in that update), so its pass shows no billboard root yet; the drawAll after it
        // stored the moved camera's ViewArea, which retailUpdateRows' row-16 pass reads (and whose shown
        // CustomBillboardSceneNodes the following scene update walks, checked there).
        const auto *scene = session->cityScene();
        require(scene && scene->billboardRootCount() == 801 && scene->lightCount() == 2,
                "OG-373: load step 4 moved both city lights and the 801 billboard roots to the root");
        session->boundary().updateScene(-123456.0f, false, session->virtualTimer());
        std::size_t animated = 0;
        for (std::size_t i = 0; i < scene->billboardRootCount(); ++i) {
            const auto node = scene->exportedNode(scene->billboardRootNode(i));
            animated += node.rootTime.has_value(); // only a shown CustomBillboardSceneNode runs CRootSceneNode::OnAnimate
        }
        const auto &camera = session->boundary().cameraAbsolute();
        std::cout << "OG-373 root walk after GS3DStuff::update: city node "
                  << (scene->cityNode().attached ? "attached" : "removed by compileBatch") << ", billboard roots animated "
                  << animated << "/" << scene->billboardRootCount() << '\n';
        require(camera && (*camera)[12] == app->camera.node.position[0] && (*camera)[13] == app->camera.node.position[1] &&
                    (*camera)[14] == app->camera.node.position[2] && session->boundary().sunGlowNode().absolute &&
                    session->boundary().skyBoxNode()->absolute && animated == 0,
                "OG-373: the camera's +0x24 follows its position; the glow and sky box store theirs; no billboard "
                "root is shown by the first row-16 pass (OG-369: the ViewArea of the camera before CameraManager "
                "moved it)");
        // OG-387: the drawAll after the first GS3DStuff::update walks that pass's renderable list (+0x3ac) after the
        // grid: each entry's own vt+0x10 in push order. The CRootSceneNode / collada::CSceneNode entries (0x29c495 with
        // +0x1d8 == 1, 0x272871) register nothing; the first entry whose OnRegisterSceneNode has no native owner stops.
        const auto *pass = session->visibilityPass();
        require(pass && !pass->frame().renderables.empty(), "OG-387: the first GS3DStuff::update filled +0x3ac");
        const auto &list = pass->frame().renderables;
        const auto &host = session->visibilityHost();
        std::map<std::string, std::size_t> classes;
        std::size_t firstUnported = list.size();
        for (std::size_t i = 0; i < list.size(); ++i) {
            std::string name = "NULL";
            if (i + scene->lightCount() >= list.size())
                name = "light";
            else if (list[i])
                switch (host.nodeClass(*list[i])) {
                case RetailWorldVisibilityHost::NodeClass::city: name = "city"; break;
                case RetailWorldVisibilityHost::NodeClass::bulletManager: name = "bulletManager"; break;
                case RetailWorldVisibilityHost::NodeClass::skyBox: name = "skyBox"; break;
                case RetailWorldVisibilityHost::NodeClass::sunGlow: name = "sunGlow"; break;
                case RetailWorldVisibilityHost::NodeClass::trail: name = "trail"; break;
                case RetailWorldVisibilityHost::NodeClass::actor: name = "actor"; break;
                }
            ++classes[name];
            if (firstUnported == list.size() && name != "city" && name != "bulletManager" && name != "skyBox" &&
                name != "trail")
                firstUnported = i;
        }
        std::cout << "OG-387 renderable list after the first GS3DStuff::update: " << list.size() << " entries";
        for (const auto &[name, count] : classes)
            std::cout << ", " << name << ' ' << count;
        std::cout << '\n';
        // OG-387 review: the classification (nodeClass, the trailing lights) over the retail list: updateVisibility's
        // single pushes (sunGlow, skyBox, bulletManager) once each, the step-4 lights last, an actor first.
        require(classes["sunGlow"] == 1 && classes["skyBox"] == 1 && classes["bulletManager"] == 1 &&
                    classes["light"] == scene->lightCount() && classes["actor"] > 0 && classes.count("NULL") == 0 &&
                    host.nodeClass(*list.front()) == RetailWorldVisibilityHost::NodeClass::actor,
                "OG-387: the renderable list's entries classify as updateVisibility pushes them");
        (void)session->boundary().takeMeshDraws();
        (void)session->boundary().takeDriverCalls(); // OG-286c: this drawAll's call order alone (below)
        // OG-402 review: the pthug skin's scene composition holders before the drawAll that renders it (renderable entry
        // 5's actor node); the session's actor driver keeps no reference past the render.
        const auto *pthugEntryNode = list.size() > pthugSkinEntry && list[pthugSkinEntry]
                                         ? host.actorNode(*list[pthugSkinEntry])
                                         : nullptr;
        const auto pthugEntryComposition = pthugEntryNode ? retailActorNodeDeformation(*pthugEntryNode) : nullptr;
        const auto pthugHoldersBefore = pthugEntryComposition.use_count();
        const auto walkStop =
            rejection([&] { session->boundary().sceneManager().drawAll(session->boundary().sceneDrawAllHost()); });
        const auto drawn = session->boundary().takeMeshDraws();
        const auto drawnCalls = session->boundary().takeDriverCalls();
        {
            DrawnFog fog;
            fog.frame(*session, {}, {}, drawn);
            require(fog.seen["Item glow"] == 1 && fog.seen["LevelObject"] && fog.seen["Player"] && fog.seen["Player's shadow"],
                    "OG-746: the first frame draws an Item with its glow, and the Player with his shadow");
        }
        const auto &registered = session->boundary().registrations();
        std::cout << "OG-387 drawAll over it: " << registered.size() << " registrations, stop: "
                  << (walkStop.empty() ? std::string("none") : walkStop) << '\n';
        // OG-402: the walk registers every entry (before OG-402 it stopped at renderable entry 5, the pthug skin node):
        // the grid's registrations, then each actor entry's own (CColladaMeshSceneNode 0x2a2a09: data i + 1 in pass
        // +0x174[i] ? 6 : 4 with the node's material i; CParticleSystemSceneNode 0x2a6261: data 0, pass 6, material 0)
        // and the visible sun glow's (CBillboardSceneNode 0x2521f1: pass 3, data 1), in list order. The drawAll then
        // renders the solid list and the transparent list (unsorted: the rig's window is 480 wide) and clears them:
        // each accepted actor registration is one actor mesh / skin draw in that order.
        std::size_t expectedGlows = 0, glowRegistrations = 0;
        for (std::size_t i = 0; i < list.size(); ++i)
            expectedGlows += list[i] && host.nodeClass(*list[i]) == RetailWorldVisibilityHost::NodeClass::sunGlow;
        std::map<std::uint32_t, std::size_t> position;
        for (std::size_t i = 0; i + scene->lightCount() < list.size(); ++i)
            position.emplace(*list[i], i);
        bool gridFirst = true, actorsOrdered = true, actorsMatch = true, seenActor = false;
        std::size_t actorRegistrations = 0, lastPosition = 0;
        const auto &manager = session->boundary().sceneManager();
        std::vector<const RetailWorldSessionBoundary::Registration *> solidActors, transparentActors;
        for (const auto &r : registered) {
            if (r.node == RetailWorldSessionBoundary::RenderNode::batchGrid) {
                gridFirst = gridFirst && !seenActor;
                continue;
            }
            if (r.node == RetailWorldSessionBoundary::RenderNode::sunGlow) {
                glowRegistrations += r.pass == 3 && r.data == 1 && r.material && r.material->type == 13;
                continue;
            }
            if (r.node != RetailWorldSessionBoundary::RenderNode::actor)
                continue;
            seenActor = true;
            ++actorRegistrations;
            const auto found = position.find(r.identity);
            actorsOrdered = actorsOrdered && found != position.end() && found->second >= lastPosition &&
                            host.nodeClass(r.identity) == RetailWorldVisibilityHost::NodeClass::actor;
            if (found != position.end())
                lastPosition = found->second;
            const auto *actor = r.actor;
            const bool particle = actor->type() == retailActorParticleType;
            const std::size_t material = particle ? 0 : r.data - 1;
            const auto expectedPass = particle ? 6 : (actor->materialPasses().transparent.at(material) ? 6 : 4);
            const auto *renderNode = session->boundary().actorRenderNode(*actor);
            actorsMatch = actorsMatch && (particle ? r.data == 0 : r.data >= 1) && r.pass == expectedPass &&
                          r.actorMaterial == actor->materialOwner(material).get() && renderNode;
            if (r.accepted)
                (r.pass == 6 ? transparentActors : solidActors).push_back(&r);
        }
        // The drawAll's actor draws, in its list order (solid, then transparent).
        std::vector<const RetailVideoDriverMeshDraw *> actorDraws;
        for (const auto &d : drawn)
            if (d.source != RetailVideoDriverMeshDraw::Source::cityMesh)
                actorDraws.push_back(&d);
        auto expectedDraws = solidActors;
        expectedDraws.insert(expectedDraws.end(), transparentActors.begin(), transparentActors.end());
        bool drawsMatch = actorDraws.size() == expectedDraws.size();
        std::size_t skinDraws = 0;
        for (std::size_t i = 0; drawsMatch && i < actorDraws.size(); ++i) {
            const auto &d = *actorDraws[i];
            const auto &r = *expectedDraws[i];
            const bool skin = r.actor->type() == retailSceneSkinnedMeshType;
            skinDraws += skin;
            drawsMatch = d.actor == r.actor && d.buffer == r.data - 1 && d.actorMaterial == r.actorMaterial &&
                         d.source == (skin ? RetailVideoDriverMeshDraw::Source::actorSkin
                                           : RetailVideoDriverMeshDraw::Source::actorMesh) &&
                         d.world == (skin ? retailSceneIdentity : r.actor->absolute()) &&
                         (skin ? d.skinBuffer && d.skinBuffer->positionsPresent() && d.mesh == &d.skinBuffer->geometry()
                               : !d.skinBuffer && d.mesh == &r.actor->mesh()->geometry());
        }
        bool skinValid = true;
        const auto pthugSkin = actorSkinDraws(drawn, skinValid).second;
        // OG-286c: the switch-on 3D frame's actor consumer over these records (vulkan.cpp SessionFrameRenderer): the
        // driver's call order names every mesh record of the drawAll once, in record order (the skin rows included),
        // and each actor record converts through the switch-off list's one conversion (retailActorDrawListMesh /
        // retailActorDrawListSkin) into the CityVertex block, u32 indices and CitySurface the frame draws. The digest
        // covers the converted streams and surfaces in call order.
        {
            std::uint32_t nextMesh = 0;
            bool callsMatch = true;
            for (const auto &call : drawnCalls)
                if (call.kind == RetailVideoDriverCall::Kind::meshDraw)
                    callsMatch = callsMatch && call.index == nextMesh++;
            callsMatch = callsMatch && nextMesh == drawn.size();
            const auto *renderers = session->boundary().sceneManager().materialRenderers();
            require(renderers, "OG-286c: the session's scene manager answers the driver's material renderers");
            RetailActorDrawList converted;
            std::uint64_t digest = 0xcbf29ce484222325ull;
            const auto hash = [&](const void *data, std::size_t size) {
                const auto *bytes = static_cast<const unsigned char *>(data);
                for (std::size_t i = 0; i < size; ++i)
                    digest = (digest ^ bytes[i]) * 0x100000001b3ull;
            };
            std::size_t actorConverted = 0, skinConverted = 0;
            bool convertedValid = true;
            for (const auto &call : drawnCalls) {
                if (call.kind != RetailVideoDriverCall::Kind::meshDraw)
                    continue;
                const auto &d = drawn.at(call.index);
                if (d.source == RetailVideoDriverMeshDraw::Source::cityMesh)
                    continue;
                const bool skin = d.source == RetailVideoDriverMeshDraw::Source::actorSkin;
                const auto firstVertex = converted.vertices.size();
                const auto stop = rejection([&] {
                    if (skin)
                        retailActorDrawListSkin(converted, *renderers, *d.actor, d.buffer, *d.skinBuffer, d.world,
                                                *d.actorMaterial);
                    else
                        retailActorDrawListMesh(converted, *renderers, *d.actor, d.buffer, d.world, *d.actorMaterial);
                });
                if (!stop.empty() || converted.surfaces.size() != actorConverted + 1) {
                    std::cout << "OG-286c: actor record " << call.index << " stops: " << stop << '\n';
                    convertedValid = false;
                    break;
                }
                ++actorConverted;
                skinConverted += skin;
                const auto &surface = converted.surfaces.back();
                // Ordinary: every resource vertex under +0x24; skin: the proxy's [first, end) process range.
                const auto expectedVertices = skin ? d.skinBuffer->endVertex() - d.skinBuffer->firstVertex()
                                                   : d.actor->mesh()->geometry().positions.size();
                convertedValid = convertedValid && converted.vertices.size() - firstVertex == expectedVertices &&
                                 static_cast<std::uint32_t>(surface.materialMode) == d.actorMaterial->type() &&
                                 surface.firstIndex + surface.indexCount == converted.indices.size();
                for (std::uint32_t i = surface.firstIndex; i < converted.indices.size(); ++i)
                    convertedValid = convertedValid && converted.indices[i] >= firstVertex &&
                                     converted.indices[i] < converted.vertices.size();
                // An ordinary node's first vertex is its resource's first position under setTransform(+0x24).
                if (!skin && expectedVertices) {
                    const auto &p = d.actor->mesh()->loadedSourceStreams()
                                        ? d.actor->mesh()->loadedSourceStreams()->positions.front()
                                        : d.actor->mesh()->geometry().positions.front();
                    const auto &m = d.world;
                    const std::array<float, 3> expected{m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
                                                        m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
                                                        m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
                    convertedValid = convertedValid && converted.vertices[firstVertex].position == expected;
                }
                // A software-skinned buffer (WORLD = identity) is the proxy's current stream as is.
                if (skin && expectedVertices && d.world == retailSceneIdentity)
                    convertedValid = convertedValid &&
                                     converted.vertices[firstVertex].position ==
                                         d.skinBuffer->streams().currentPositions[d.skinBuffer->firstVertex()];
                const std::uint8_t kind = skin ? 5 : 4;
                hash(&kind, 1);
                hash(surface.texture.data(), surface.texture.size());
                const auto mode = static_cast<std::uint32_t>(surface.materialMode);
                hash(&mode, sizeof mode);
                hash(&surface.firstIndex, sizeof surface.firstIndex);
                hash(&surface.indexCount, sizeof surface.indexCount);
                hash(surface.tintAndCutoff.data(), sizeof surface.tintAndCutoff);
                for (auto i = firstVertex; i < converted.vertices.size(); ++i) {
                    const auto &v = converted.vertices[i];
                    hash(v.position.data(), sizeof v.position);
                    hash(v.normal.data(), sizeof v.normal);
                    hash(v.uv.data(), sizeof v.uv);
                    hash(v.color.data(), sizeof v.color);
                }
                hash(converted.indices.data() + surface.firstIndex, std::size_t(surface.indexCount) * 4);
            }
            constexpr std::uint64_t expectedConsumerDigest = 0xd3c38c3f07a61770ull; // OG-754: the Item's glow faces the camera
            std::cout << "OG-286c: the switch-on consumer converts " << actorConverted << " actor records (" << skinConverted
                      << " skin) into " << converted.vertices.size() << " vertices, " << converted.indices.size()
                      << " indices, call order " << (callsMatch ? "matches" : "differs") << ", digest 0x" << std::hex
                      << digest << std::dec << '\n';
            require(callsMatch && convertedValid && actorConverted > 0 && skinConverted > 0 &&
                        actorConverted == static_cast<std::size_t>(std::count_if(
                                              drawn.begin(), drawn.end(), [](const RetailVideoDriverMeshDraw &d) {
                                                  return d.source != RetailVideoDriverMeshDraw::Source::cityMesh;
                                              })) &&
                        digest == expectedConsumerDigest,
                    "OG-286c: the switch-on 3D frame's actor consumer places every mesh record (the skin rows included) "
                    "in call order and converts each actor record through the shared actor conversion");
        }
        std::cout << "OG-390: " << actorRegistrations << " actor registrations, " << glowRegistrations
                  << " sun glow registration(s); OG-402: " << actorDraws.size() << " actor draws (" << skinDraws
                  << " skin), drawAll order " << (drawsMatch ? "matches" : "differs") << '\n';
        // OG-397: an ordinary actor mesh entry's render (retailActorSceneNodeRender through the boundary's actor mesh
        // driver: the one CColladaMeshSceneNode::render 0x2a2f5d) records setTransform(ETS_WORLD, +0x24) and one actor
        // mesh draw with CMaterial::get(+0x160[data - 1]) and getMeshBuffer(data - 1).
        {
            std::size_t actorDraws = 0, actorOtherBuffers = 0;
            bool actorDrawsMatch = true;
            session->boundary().takeMeshDraws();
            for (const auto &r : registered) {
                if (r.node != RetailWorldSessionBoundary::RenderNode::actor || r.actor->type() != retailSceneMeshType)
                    continue;
                auto *renderNode = session->boundary().actorRenderNode(*r.actor);
                const auto stop = renderNode ? rejection([&] { renderNode->render(reinterpret_cast<void *>(r.data)); })
                                             : std::string("no render node");
                const auto draws = session->boundary().takeMeshDraws();
                const auto &world = session->boundary().driver().transforms.matrices[RetailVideoDriverTransforms::world];
                actorDrawsMatch = actorDrawsMatch && stop.empty() && draws.size() == 1 &&
                                  draws[0].source == RetailVideoDriverMeshDraw::Source::actorMesh &&
                                  draws[0].actor == r.actor && draws[0].buffer == r.data - 1 &&
                                  draws[0].actorMaterial == r.actorMaterial && draws[0].world == r.actor->absolute() &&
                                  world && *world == r.actor->absolute() &&
                                  draws[0].mesh == &r.actor->mesh()->geometry();
                // OG-397 review: every other buffer of the node (data b + 1) draws buffer b with its CMaterial b.
                const auto buffers = r.actor->mesh()->geometry().buffers.size();
                for (std::size_t b = 0; renderNode && b < buffers && b < r.actor->materialCount(); ++b) {
                    if (b + 1 == r.data)
                        continue;
                    const auto other = rejection([&] { renderNode->render(reinterpret_cast<void *>(b + 1)); });
                    const auto drawn = session->boundary().takeMeshDraws();
                    actorDrawsMatch = actorDrawsMatch && other.empty() && drawn.size() == 1 && drawn[0].buffer == b &&
                                      drawn[0].actorMaterial == r.actor->materialOwner(b).get();
                    ++actorOtherBuffers;
                }
                ++actorDraws;
            }
            std::cout << "OG-397: " << actorDraws << " actor mesh entries rendered into actor mesh draws (" << actorOtherBuffers
                      << " other buffers)\n";
            require(actorDraws > 0 && actorDrawsMatch,
                    "OG-397: an actor mesh entry's render 0x2a2f5d records its world matrix, CMaterial and mesh buffer");
        }
        require(list.size() == 18 && host.nodeClass(*list[pthugSkinEntry]) == RetailWorldVisibilityHost::NodeClass::actor &&
                    actorRegistrations > 0 && gridFirst && actorsOrdered && actorsMatch &&
                    session->boundary().sunGlowNode().glow->visible && expectedGlows == 1 && glowRegistrations == 1 &&
                    walkStop.empty() && drawsMatch && skinDraws > 0 && pthugSkin && skinValid,
                "OG-390 / OG-391 / OG-402: CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 registers the grid, then "
                "each actor entry and the visible sun glow through their own vt+0x10 in list order and pass, and the "
                "drawAll renders each accepted actor entry once (the pthug skin node through 0x2b26c9): " + walkStop);
        // OG-402 review: the pthug skin's render node driven again through the session's actor driver with skinning
        // disabled (render 0x2b27ca: no process buffers, so WORLD is +0x24, or +0x24 * the SSkin bind shape when byte
        // +0x26 is clear) records that WORLD and the source stream the proxy borrows; the driver holds the scene's
        // composition for the render only.
        {
            const RetailActorSceneNode *pthugNode = nullptr;
            for (const auto &d : drawn)
                if (d.source == RetailVideoDriverMeshDraw::Source::actorSkin && d.actor && d.actor->uid() == pthugSkinUid)
                    pthugNode = d.actor;
            require(pthugNode && pthugNode->mesh() && pthugNode->mesh()->skin(), "OG-402 review: the pthug skin node");
            const auto composition = retailActorNodeDeformation(*pthugNode);
            require(pthugNode == pthugEntryNode && composition == pthugEntryComposition &&
                        composition.use_count() == pthugHoldersBefore + 1,
                    "OG-402 review: renderable entry 5 is the pthug skin, and its drawAll render kept no reference to "
                    "the scene's composition");
            auto &process = composition->process(*pthugNode->mesh());
            auto *renderNode = session->boundary().actorRenderNode(*pthugNode);
            // PlayerTest::switchContext 0x301cc0 passes CColladaDatabase::DefaultFactory (GOT -> 0x4b6460).
            require(renderNode && process.skinningEnabled() && !process.processBuffersPresent() &&
                        composition->factory() == RetailColladaFactory::defaultFactory,
                    "OG-402 review: the pthug skin's render node and DefaultFactory deferred process");
            const auto holders = composition.use_count();
            process.setSkinningEnabled(false);
            (void)session->boundary().takeMeshDraws();
            const auto disabledStop = rejection([&] { renderNode->render(reinterpret_cast<void *>(std::uintptr_t(1))); });
            const auto disabledDraws = session->boundary().takeMeshDraws();
            process.setSkinningEnabled(true);
            const auto &mesh = *pthugNode->mesh();
            const auto expectedWorld = mesh.bindShapeIdentity() ? pthugNode->absolute()
                                                                : retailSceneMultiply(pthugNode->absolute(), mesh.skin()->bindShape);
            require(disabledStop.empty() && disabledDraws.size() == 1 &&
                        disabledDraws[0].source == RetailVideoDriverMeshDraw::Source::actorSkin &&
                        disabledDraws[0].actor == pthugNode && disabledDraws[0].buffer == 0 &&
                        disabledDraws[0].world == expectedWorld && !(expectedWorld == retailSceneIdentity) &&
                        disabledDraws[0].skinBuffer && disabledDraws[0].skinBuffer->positionsPresent() &&
                        disabledDraws[0].mesh == &disabledDraws[0].skinBuffer->geometry() &&
                        disabledDraws[0].actorMaterial == pthugNode->materialOwner(0).get() &&
                        composition.use_count() == holders,
                    "OG-402 review: a disabled pthug skin records its +0x24 (* bind shape) WORLD and its source stream, "
                    "and the session's driver keeps no composition reference: " + disabledStop);
        }
        // OG-390 (OG-387 review coverage): lent lists. A city root (CRootSceneNode 0x29c495, +0x1d8 == 1) returns
        // without a registration; the trailing lightCount() entries are the step-4 lights whatever their identity.
        // OG-396: each light runs CLightSceneNode::OnRegisterSceneNode 0x259335 over its collada::CLightSceneNode ctor
        // 0x2a00f1 LightData (santa_monica.bdae: Direct01-light Type 2, ambient-environment-light Type 3) and registers
        // pass 1: one SDistanceNodeEntry per light on +0x174, which the port's drawAll empties first (OG-743).
        {
            std::optional<std::uint32_t> cityRoot;
            for (std::uint32_t id = 0; id < host.cityNodes() && !cityRoot; ++id)
                if (host.nodeClass(id) == RetailWorldVisibilityHost::NodeClass::city &&
                    host.type(id) == retailVisibilityRootType)
                    cityRoot = id;
            require(cityRoot.has_value() && scene->lightCount() >= 1, "OG-390: the retail city has a root and lights");
            const auto callsBefore = manager.registrationCalls();
            const auto lightsBefore = manager.lightList().size();
            require(lightsBefore == scene->lightCount(), "OG-743: the frames before left one frame's lights on +0x174");
            std::vector<RetailVisibilityEntry> lent(3 + scene->lightCount(), *cityRoot);
            const auto lentStop = rejection([&] { session->boundary().registerRenderables(lent); });
            bool lightEntries = manager.lightList().size() == lightsBefore + scene->lightCount();
            for (std::size_t i = 0; lightEntries && i < scene->lightCount(); ++i) {
                const auto &entry = manager.lightList()[lightsBefore + i];
                lightEntries = entry.node == &session->boundary().cityLightRenderNode(i) && entry.data == nullptr;
                // OG-396 review: SDistanceNodeEntry 0x2173d1 over the light's +0x24 translation (vt+0x38) and its BBox
                // (vt+0x30, getBoundingBox 0x258c55) against +0x230.
                const auto &abs = *scene->lightNode(i).absolute;
                const double expected = retailDistanceNodeEntryDistance(
                    {abs[12], abs[13], abs[14]}, manager.cameraWorldPosition(), scene->lightState(i).box);
                lightEntries = lightEntries && std::memcmp(&entry.distance, &expected, sizeof expected) == 0;
            }
            const auto &ambient = scene->lightState(0).lightData; // getSceneNodesFromType preorder
            const auto &direct = scene->lightState(1).lightData;
            require(lentStop.empty() && manager.registrationCalls() == callsBefore + scene->lightCount() &&
                        lightEntries && scene->lightCount() == 2 && direct.type == 2 &&
                        scene->lightState(1).automaticCulling == 0 && ambient.type == 3 &&
                        scene->lightState(0).automaticCulling == 1 &&
                        scene->lightNode(1).absolute && direct.transform == *scene->lightNode(1).absolute,
                    "OG-390 / OG-396: the city root entries ahead of the lights return; each light runs doLightRecalc "
                    "over its ctor LightData and registers pass 1 (+0x174): " + lentStop);
            // OG-391: the sun glow entry. CBillboardSceneNode::OnRegisterSceneNode 0x2521f1 tests +0x130 (IsVisible)
            // first: hidden, it returns (0x2521fe) without a registration; visible, it registers once (pass 3). The
            // original never hides the session's glow (load step 8's setVisible(true) is the only call), so the test
            // hides it through its owner's documented test seam (RetailSessionHost::setSunGlowVisibleTestSeam).
            std::optional<RetailVisibilityEntry> glowEntry;
            for (const auto &entry : list)
                if (!glowEntry && entry && host.nodeClass(*entry) == RetailWorldVisibilityHost::NodeClass::sunGlow)
                    glowEntry = entry;
            require(glowEntry && session->boundary().sunGlowNode().glow &&
                        session->boundary().sunGlowNode().glow == &*session->host().sunGlow(),
                    "OG-391: the walked list names the sun glow, the session host's");
            std::vector<RetailVisibilityEntry> glowLent(1 + scene->lightCount(), *cityRoot);
            glowLent[0] = *glowEntry;
            session->host().setSunGlowVisibleTestSeam(false);
            const auto hiddenCalls = manager.registrationCalls();
            const auto hiddenTransparent = manager.transparentList().size();
            const auto hiddenStop = rejection([&] { session->boundary().registerRenderables(glowLent); });
            session->host().setSunGlowVisibleTestSeam(true);
            const auto visibleCalls = manager.registrationCalls();
            const auto visibleTransparent = manager.transparentList().size();
            const auto visibleStop = rejection([&] { session->boundary().registerRenderables(glowLent); });
            // OG-396: the trailing lights register after the glow (pass 1 each).
            require(hiddenStop.empty() && hiddenCalls + scene->lightCount() == visibleCalls &&
                        hiddenTransparent == visibleTransparent && visibleStop.empty() &&
                        manager.registrationCalls() == visibleCalls + 1 + scene->lightCount(),
                    "OG-391: a hidden sun glow registers nothing; a visible one registers once: " + hiddenStop +
                        visibleStop);
            // OG-399: city billboard mesh nodes run CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 through
            // retailColladaMeshOnRegisterSceneNode: culled (isCulled over the node's +0x120 2, loadCityPart's SetCulling EAC_FRUSTUM_BOX) they register nothing
            // and clear byte9 from buffer 1; otherwise each buffer registers data b + 1 in pass +0x174[b] ? 6 : 4, the
            // pass byte being the material type's renderer transparency (onMaterialChanged), with the node's own
            // SMaterial image (retailCityMeshMaterialWords over resolveCityMaterial), listed in the scene manager.
            {
                auto &k23 = session->visibilityHost();
                const auto &world = k23.cityWorld();
                // Every billboard root's subtree is shown through the K23 host (as updateVisibility's
                // AddRenderables shows a returned root's subtree) and one scene update walks them (CustomBillboardSceneNode
                // / CRootSceneNode OnAnimate, updateAbsolutePosition), so their mesh nodes' +0x24 is definitely known, as
                // in the session where the walk precedes the drawAll. Their flags are restored after the check.
                std::vector<std::uint32_t> subtree, ids;
                std::function<void(std::uint32_t)> collectSubtree = [&](std::uint32_t id) {
                    subtree.push_back(id);
                    for (const auto child : k23.children(id))
                        collectSubtree(child);
                };
                for (std::size_t r = 0; r < scene->billboardRootCount(); ++r)
                    collectSubtree(scene->billboardRootNode(r));
                std::vector<bool> shown;
                for (const auto id : subtree) {
                    shown.push_back(k23.visible(id));
                    k23.setVisible(id, true);
                }
                session->boundary().updateScene(-123456.0f, false, session->virtualTimer());
                for (const auto id : subtree)
                    if (world.meshBindings.at(id).mesh && scene->exportedNode(id).absolute)
                        ids.push_back(id);
                // Byte 9 before the lend (earlier draws may have registered some of these meshes already).
                std::map<const CityMesh *, std::vector<std::optional<std::uint8_t>>> byte9Expected;
                for (const auto id : ids) {
                    const auto *mesh = world.meshBindings.at(id).mesh;
                    auto before = session->boundary().cityMeshBufferByte9(*mesh);
                    before.resize(mesh->buffers.size());
                    byte9Expected.emplace(mesh, std::move(before));
                }
                std::vector<RetailVisibilityEntry> meshLent(ids.begin(), ids.end());
                meshLent.resize(ids.size() + scene->lightCount(), *cityRoot);
                const auto meshStop = rejection([&] { session->boundary().registerRenderables(meshLent); });
                for (std::size_t k = 0; k < subtree.size(); ++k)
                    k23.setVisible(subtree[k], shown[k]);
                // registerRenderables outside a drawAll keeps no Registration records (registerSceneNodes does): the
                // node's entries are read from the scene manager's solid (pass 4) and transparent (pass 6) lists.
                std::size_t registeredNodes = 0, culledNodes = 0, filtered = 0, multiBuffer = 0, transparentBytes = 0;
                std::size_t meshDraws = 0; // OG-397
                bool matches = meshStop.empty() && !ids.empty();
                // Byte 9 belongs to the mesh buffers, which every node over the same mesh shares (the last
                // registration's write stays): it is checked only for a mesh one listed node uses.
                std::map<const void *, std::size_t> users;
                for (const auto id : ids)
                    ++users[world.meshBindings.at(id).mesh];
                for (const auto id : ids) {
                    const auto *node = session->boundary().cityMeshNode(id);
                    auto *render = session->boundary().cityMeshRenderNode(id);
                    const auto &binding = world.meshBindings.at(id);
                    if (!node || !render || node->mesh != binding.mesh || node->passes.changed ||
                        node->automaticCulling != 2 || node->materials.size() != binding.mesh->buffers.size()) {
                        matches = false;
                        continue;
                    }
                    filtered += k23.type(id) == retailVisibilityEmptyType;
                    std::vector<std::pair<const void *, bool>> mine; // (data, transparent list)
                    for (const auto &entry : manager.solidList())
                        if (entry.node == render)
                            mine.emplace_back(entry.data, false);
                    for (const auto &entry : manager.transparentList())
                        if (entry.node == render)
                            mine.emplace_back(entry.data, true);
                    const auto byte9 = session->boundary().cityMeshBufferByte9(*binding.mesh);
                    const bool ownBytes = users[binding.mesh] == 1;
                    // OG-399 review: every lent node (culled ones too) ran onMaterialChanged before isCulled, so its
                    // CMaterial images and +0x174 pass bytes are checked whether or not it registered.
                    matches = matches && node->passes.transparent.size() == binding.mesh->buffers.size();
                    multiBuffer += binding.mesh->buffers.size() > 1;
                    for (std::size_t b = 0; matches && b < node->materials.size(); ++b) {
                        const auto material = resolveCityMaterial(*session->city(), *binding.scene, *binding.scene,
                                                                  *binding.geometry, *binding.mesh, b);
                        auto expected = retailCityMeshMaterialWords(
                            material, [](const std::string &name) { return name.empty() ? 0u : 1u; });
                        auto image = node->materials[b];
                        bool textures = true;
                        for (std::size_t t = 0; t < 4; ++t) {
                            textures = textures && (image.texture[t] != 0) == (expected.texture[t] != 0);
                            image.texture[t] = expected.texture[t] = 0;
                        }
                        const bool transparentByte = node->passes.transparent.at(b) != 0;
                        transparentBytes += transparentByte;
                        matches = matches && textures && std::memcmp(&image.word0, &expected.word0, 8) == 0 &&
                                  image.flags == expected.flags && image.diffuse == expected.diffuse &&
                                  image.dirty == expected.dirty &&
                                  transparentByte == retailBatchRendererTransparent(node->materials[b].type);
                    }
                    // CColladaMeshSceneNode::render 0x2a2f5d (OG-397: retailColladaMeshRender), called directly on every
                    // lent node (culled ones too: render reads no registration state) for each mesh buffer's data:
                    // the database-path filter returns; any other node records setTransform(ETS_WORLD, +0x24) and one
                    // mesh draw (CMaterial::get(+0x160[data - 1])'s SMaterial image, getMeshBuffer(data - 1)).
                    session->boundary().takeMeshDraws();
                    for (std::size_t b = 0; matches && b < node->materials.size(); ++b) {
                        const auto renderStop =
                            rejection([&] { render->render(reinterpret_cast<void *>(std::size_t{b + 1})); });
                        const auto draws = session->boundary().takeMeshDraws();
                        if (k23.type(id) == retailVisibilityEmptyType) {
                            matches = matches && renderStop.empty() && draws.empty();
                            continue;
                        }
                        const auto absolute = scene->exportedNode(id).absolute;
                        const auto &world =
                            session->boundary().driver().transforms.matrices[RetailVideoDriverTransforms::world];
                        matches = matches && renderStop.empty() && draws.size() == 1 && absolute &&
                                  draws[0].source == RetailVideoDriverMeshDraw::Source::cityMesh &&
                                  draws[0].node == id && draws[0].mesh == binding.mesh && draws[0].buffer == b &&
                                  draws[0].world == *absolute && world && *world == *absolute &&
                                  draws[0].material == &node->materials[b];
                        ++meshDraws;
                    }
                    // OG-397 review: data past the mesh's buffer array stops at getMeshBuffer's bound (0x2a0e81) itself,
                    // with no draw recorded.
                    if (matches && k23.type(id) != retailVisibilityEmptyType) {
                        const auto pastStop = rejection([&] {
                            render->render(reinterpret_cast<void *>(binding.mesh->buffers.size() + 1));
                        });
                        matches = pastStop.find("CColladaMesh::getMeshBuffer 0x2a0e81") != std::string::npos &&
                                  session->boundary().takeMeshDraws().empty();
                    }
                    // Byte 9 as 0x2a2a09 leaves it in registration order: culled, 0 from buffer 1; registered, 1.
                    auto &expectedByte9 = byte9Expected[binding.mesh];
                    expectedByte9.resize(binding.mesh->buffers.size());
                    if (session->boundary().sceneManager().isCulled(*render)) {
                        ++culledNodes;
                        matches = matches && mine.empty();
                        for (std::size_t b = 1; ownBytes && b < byte9.size(); ++b)
                            matches = matches && byte9[b] == std::uint8_t{0};
                        for (std::size_t b = 1; b < expectedByte9.size(); ++b)
                            expectedByte9[b] = std::uint8_t{0};
                        continue;
                    }
                    for (auto &value : expectedByte9)
                        value = std::uint8_t{1};
                    ++registeredNodes;
                    matches = matches && mine.size() == node->materials.size();
                    for (std::size_t b = 0; matches && b < node->materials.size(); ++b) {
                        const bool transparent = node->passes.transparent.at(b) != 0;
                        // Pass 6 lists on the transparent list, pass 4 on the solid list (registerNodeForRendering).
                        const auto inList = [&](const auto &list) {
                            for (const auto &entry : list)
                                if (entry.node == render && entry.material == &node->materials[b] &&
                                    entry.data == reinterpret_cast<void *>(b + 1))
                                    return true;
                            return false;
                        };
                        const bool listed = transparent ? inList(manager.transparentList()) : inList(manager.solidList());
                        matches = matches && listed && (!ownBytes || byte9.at(b) == std::uint8_t{1});
                    }
                }
                for (const auto &[mesh, expected] : byte9Expected) {
                    auto written = session->boundary().cityMeshBufferByte9(*mesh); // empty: no write reached the mesh
                    written.resize(mesh->buffers.size());
                    matches = matches && written == expected;
                }
                std::cout << "OG-399: " << ids.size() << " city billboard mesh nodes: " << registeredNodes
                          << " registered, " << culledNodes << " culled, " << filtered << " 'emty'; "
                          << multiBuffer << " over a multi-buffer mesh, " << transparentBytes
                          << " transparent pass bytes, " << byte9Expected.size() << " meshes' byte 9 checked, " << meshDraws
                          << " mesh draws recorded (OG-397)\n";
                require(matches && registeredNodes + culledNodes == ids.size() &&
                            meshDraws >= registeredNodes + culledNodes,
                        "OG-399: city mesh nodes register through 0x2a2a09 with their CMaterial images and pass "
                        "bytes: " + meshStop);
                // An 'emty' city mesh node (getType 0x2a27b1's database-path answer; no billboard subtree holds one)
                // keeps its class's vt+0x10, 0x2a2a09: lent hidden, it returns at IsVisible (no isCulled, no entry),
                // and its render 0x2a2f5d returns at the same filter.
                std::optional<std::uint32_t> emptyMesh;
                for (std::uint32_t id = 0; id < k23.cityNodes() && !emptyMesh; ++id)
                    if (k23.nodeClass(id) == RetailWorldVisibilityHost::NodeClass::city &&
                        k23.type(id) == retailVisibilityEmptyType && world.meshBindings.at(id).mesh)
                        emptyMesh = id;
                require(emptyMesh.has_value(), "OG-399: the retail city has an 'emty' (database-path) mesh node");
                const bool emptyShown = k23.visible(*emptyMesh);
                k23.setVisible(*emptyMesh, false);
                std::vector<RetailVisibilityEntry> emptyLent(1 + scene->lightCount(), *cityRoot);
                emptyLent[0] = *emptyMesh;
                const auto emptyStop = rejection([&] { session->boundary().registerRenderables(emptyLent); });
                k23.setVisible(*emptyMesh, emptyShown);
                auto *emptyRender = session->boundary().cityMeshRenderNode(*emptyMesh);
                bool emptyListed = false;
                for (const auto &entry : manager.solidList())
                    emptyListed = emptyListed || entry.node == emptyRender;
                for (const auto &entry : manager.transparentList())
                    emptyListed = emptyListed || entry.node == emptyRender;
                session->boundary().takeMeshDraws();
                const auto emptyRenderStop = emptyRender ? rejection([&] {
                    emptyRender->render(reinterpret_cast<void *>(std::size_t{1}));
                }) : std::string("no render node");
                const bool emptyDrew = !session->boundary().takeMeshDraws().empty(); // OG-397: the filter records none
                // Hidden, 0x2a2a1a returns before the +0x155 test: onMaterialChanged has not run (OG-399 review).
                const auto *emptyNode = session->boundary().cityMeshNode(*emptyMesh);
                require(emptyStop.empty() && emptyNode && emptyNode->passes.changed &&
                            emptyNode->passes.transparent.empty() && !emptyListed && emptyRenderStop.empty() &&
                            !emptyDrew,
                        "OG-399: an 'emty' city mesh node runs 0x2a2a09 and its render returns at the database-path "
                        "filter: " + emptyStop + emptyRenderStop);
                std::cout << "OG-399: 'emty' city mesh node " << *emptyMesh << " registers through 0x2a2a09; its "
                          << "render returns\n";
            }
        }
        // OG-402: the drawAll completed, so its passes rendered and cleared this draw's registrations: no list names
        // one of its actor entries (only the lent rows above registered since).
        std::size_t stale = 0;
        for (const auto &r : registered) {
            if (r.node != RetailWorldSessionBoundary::RenderNode::actor || !r.accepted)
                continue;
            const auto *renderNode = session->boundary().actorRenderNode(*r.actor);
            for (const auto &entry : manager.solidList())
                stale += entry.node == renderNode;
            for (const auto &entry : manager.transparentList())
                stale += entry.node == renderNode;
        }
        require(stale == 0 && manager.currentRenderPass() == RetailSceneRenderPass::none,
                "OG-387 / OG-402: the completed drawAll rendered and cleared its actor registrations");
        (void)session->boundary().takeBatchDraws();
    }
    require(step1Frame >= 0 && firstElapsedFrames > 0 && firstElapsed == 33 * firstElapsedFrames,
            "OG-335: the first GS3DStuff::update's elapsed time comes from the stepped device clock");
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
    // Step 5's CreateAllSpawnInstances completes: the K09 Vehicle::clean 0x310dcd (OG-197) and the
    // K17 rig's NPC::clean run AIManager::getInstance()->removeAI 0x340671 / 0x3407e5 over the
    // production K21 RetailWorldAi (OG-209). Steps 6..8 complete; step 9 builds the PlayerTest and
    // stops in WeaponManager::init 0x3312cd: Weapon::Load's AchievementManager word is the session's
    // K13 part (OG-239), then the session's K14 hosts (OG-210) build the Beretta's flash and add it
    // under flash_dummy_gun-node (loadWeaponFlash's addChild: the OG-244 nested scene edge). Since OG-246
    // the CGameFactory construction (K01) carries the constructScene(bool) 0x297d8d root animator, so the
    // gun scenes' getAnimators pass. Since OG-247 the RPG's LevelObject::Load constructs its one SNode
    // subtree (CColladaDatabase::constructNode 0x2971c9, RetailActorScene::constructNode), so init makes
    // every context weapon and steps 9..13 complete (their other-cluster reaches are rig answers). GSLoading
    // then counts 14..16 and, at 17, GSLoading::update 0x2e2c09's enterGame runs
    // StateMachine::switchState<GS3DStuff> 0x2e2be9 on the application StateMachine (OG-249): GS3DStuff()
    // 0x2dc6d9, GSLoading::dtor 0x2e2c99 (setText 7 / 8, s_bGameLoaded = 1, TouchScreenBase clear / enable),
    // ~GSLoading, GS3DStuff::ctor 0x2dbef9 (the Player's looping ambient sound through the session's K12
    // part, CHudManager::show, TouchScreenBase::clear). The next StateMachine::update runs GS3DStuff::update
    // 0x2e078d (OG-250, RetailGS3DStuff::update over the session's GameStateHost): GS3DStuff::s_vehicle is
    // NULL, SceneNodeManager::update(33), the device clock, CameraManager::getCamera, then
    // SpawnPoint::UpdateSpawnCenters 0x307101, whose K22 playerVehicle reads PlayerTest::getVehicle 0x301231:
    // its ScriptManager::isInCinematic 0x33d04d is the session's K07 RetailWorldPlayerScript (OG-205: the
    // session host's +0x10), so UpdateSpawnCenters completes. Since OG-272 the GameObjectManager list-0 pass
    // runs GS3DStuff::checkForDespawn 0x2dd0c1 natively (the session's gs3dPart): its one object, an Item
    // whose +4 (0x20b) has none of 0x490, is kept; its scene node is visible, so it runs its vt+0x6c Update
    // and (+4 bit 8) becomes the one pickable (no Vehicle). OG-280: PlayerTest::Update 0x304ec9 (GS3DStuff::update
    // 0x2e08a4) runs over the session's K25 / K26 / K44 RetailWorldControlHost, then the physics leaf, the vehicle
    // and proximity rows; then row 12, ScriptManager::update 0x33f511 (0x2e0a46): since OG-280b its Script::execute
    // runs on the session's K33 facade, and the first script's cinematic-start command (MenuManager::popTo over the
    // application MenuManager, then ScriptManager::setState) runs the K29 host's ScriptManager::setState 0x33f1ed
    // (OG-327: State4, the startup cinematic, with no last-used Vehicle); ScriptManager::update completes, and
    // row 16's GS3DStuff::updateVisibility 0x2dd7e1 completes (OG-279b), so the first GS3DStuff::update completes
    // (OG-335: its elapsed time is the stepped device clock's, so no SpawnPoint timer has expired).
    // Update these expectations when it falls.
    std::cout << "GS3DStuff::update physics leaf: completedSteps " << session->worldStep().completedSteps
              << ", accumulator " << session->worldStep().accumulatorSeconds << '\n';
    require(lastCompleted == 13 && loading.step() == 17 && switched &&
                stop.empty() && updates == switchedAt + 1,
            "The world session completes steps 0..13, switches to GS3DStuff at step 17 and the next "
            "StateMachine::update's GS3DStuff::update 0x2e078d completes (PlayerTest::Update, the physics leaf, "
            "ScriptManager::update with the K29 ScriptManager::setState 0x33f1ed, GS3DStuff::updateVisibility): " +
                stop);
    // OG-327: opcode 17 (startup cinematic start 0x33b460) set ScriptManager +0x10 to State4 through the K29
    // setState: bIsInCutscene, the +0x2c bars at -1, the +0x48 skip button shown, CControlManager locked and the
    // WantedLevelManager locked at 0.
    require(session->host().cinematicState() == 4 && app->inCutscene &&
                session->scriptManagerHost().cinematicBars().animation == -1 &&
                session->scriptManagerHost().skipButton().isVisible() && session->host().controlManager().isLocked() &&
                session->host().wanted().manager().locked,
            "OG-327: ScriptManager::setState(State4) 0x33f234 ran on the session's owners");
    require(!session->doorVehicle() && session->eligibleVehicles().size() == 0 && session->pickables().size() == 1 &&
                session->worldStep().completedSteps > 0,
            "OG-250 / OG-272: GS3DStuff::update ran the list-0 pass (one "
            "pickable, no Vehicle) and the physics leaf (s_world stepped)");
    require(session->gameState() && session->gameState()->entered() && !session->loadingStateObject() &&
                !app->stateMachine.isDrawable(),
            "OG-249: GS3DStuff (+0x15 drawable 0) replaced GSLoading on the application StateMachine");
    require(session->loader().gameLoaded(), "OG-249: GSLoading::dtor stores GSLoading::s_bGameLoaded = 1");
    // OG-347: Application::_Draw's StateMachine::draw on GS3DStuff: GS3DStuff::draw 0x2db999 is
    // Lock::getInstance()->render() 0x2fd291, native over the session's Lock::s_lock and device timer. Step 9's
    // PlayerTest::_SetTarget(0, false) built the Lock with a NULL target, so render returns at its +4 test.
    {
        auto *lock = session->lock().current();
        require(lock && lock->knownNull() && !lock->billboard().visible(),
                "OG-347: step 9 built Lock::s_lock with a NULL target and a hidden billboard");
        const auto start = lock->time();
        app->stateMachine.draw();
        require(session->lock().current() == lock && lock->knownNull() && lock->time() == start &&
                    !lock->billboard().visible() && !lock->billboardScene().root().visible(),
                "OG-347: GS3DStuff::draw's Lock::render returns at a NULL target (no timer read, no billboard call)");
        // The list-0 pickable (an Item: LevelObject::getHealth 0x2f74f1 returns 0) as the target: render takes the
        // dead-target path, setTarget(NULL) and setVisible(false).
        auto pickable = session->pickables().front().lock();
        require(pickable && retailLevelObjectHealth(*pickable) == 0, "OG-347: the pickable Item's getHealth is 0");
        lock->setTarget(pickable.get());
        require(lock->target() == pickable.get() && lock->billboard().visible() && lock->billboardScene().root().visible(),
                "OG-347: setTarget(Item) shows the billboard under the Item's scene");
        // OG-754: OnAnimate 0x2f800d moves it there and turns it to the session's camera.
        lock->billboardScene().root().onAnimate(0);
        require(lock->billboardScene().root().position() == pickable->sceneNode()->root().position(),
                "OG-754: the billboard stands at the Item");
        app->stateMachine.draw();
        require(lock->knownNull() && lock->parentNode() == nullptr && !lock->billboard().visible() &&
                    !lock->billboardScene().root().visible() && lock->time() == start,
                "OG-347: Lock::render clears a target whose getHealth is <= 0 and hides the billboard");
        std::cout << "GS3DStuff::draw: Lock::render native (NULL target; Item target cleared)\n";
    }
    {
        std::size_t ambient = 0;
        for (const auto &entry : log.entries)
            if (entry.method == "RetailMediaBackend::playBig") {
                require(entry.step == 16, "OG-249: GS3DStuff::ctor's ambient sound plays during the step-17 update");
                ++ambient;
            }
        require(ambient == 1, "OG-249: GS3DStuff::ctor plays the Player's ambient sound once (looping playEx)");
    }
    require(app->loadingScreen.background() &&
                static_cast<std::int32_t>(app->loadingScreen.background()->sprite.frames.size()) >
                    RetailGSLoading::progressFrame(loading.percent()) &&
                !app->loadingScreen.background()->unknown33,
            "OG-249: GSLoading::ctor created m_background (./splash.bsprite, +0x21 cleared) with the last progress "
            "frame GSLoading::draw would paint");
    require(app->ai.managerBuilt() && app->ai.manager().npcControllers().empty() &&
                app->ai.manager().vehicleControllers().empty(),
            "K21: the spawn pool's cleans built the AIManager (getInstance) and found no controller to remove");
    // OG-385: GSLoading::ctor's MenuManager::setText(7, 0x5000), setLoadingText's setText(8) and Mission::idle's
    // setText(10 / 9, -1) run on the production MenuRuntime (StringManager::getString, RenderFX::Find over newmenu.swf),
    // so no K42 rig answer is left: the only other-cluster reach of the load is GS3DStuff::ctor's looping ambient sound.
    require(log.entries.size() == 1 && log.entries.front().method == "RetailMediaBackend::playBig" &&
                log.entries.front().step == 16,
            "OG-385: the load's only other-cluster reach is GS3DStuff::ctor's playBig (no K42 rig answer)");
    require(session->loadingText() == "100%",
            "The last loading text is sprintf(\"%i%%\", 100) (step 13's): '" + session->loadingText() + "'");
    // Step 1.
    require(session->driverOptions().options() == 0x92, "Step 1: IVideoDriver::setOption(128, true)");
    require(session->targetFrameRate() == 100 && app->targetFrameRate == 100, "Step 1: Application +0x58 = 100");
    // OG-358: step 13's Application::SetDrawAll(true) writes the application's one +0x68 byte.
    require(app->drawAll && session->host().drawAllNodes(), "Step 13: Application +0x68 = 1 (the application's byte)");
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
    // A step GSLoading completed is not run again (its state is checked below).
    const auto once = [&](std::int32_t step, const char *name, auto body) {
        if (lastCompleted >= step) {
            std::cout << "step " << step << ' ' << name << ": completed by GSLoading\n";
            return true;
        }
        return direct(name, body);
    };
    once(5, "createAllSpawnInstances", [&] { f.createAllSpawnInstances(manager); });
    require(once(5, "setCameraFarValue", [&] { f.setCameraFarValue(9000.0f); }) && app->camera.node.farValue == 9000.0f,
            "Step 5: CameraManager camera setFarValue(9000)");
    require(once(6, "createNeighborTris", [&] { f.createNeighborTris("./santa_monica_heightmap.bdae"); }) &&
                session->heightmapScene() && session->heightmapScene()->meshes.size() == 1,
            "Step 6: CreateNeighborTris retains the one heightmap mesh");
    require(once(6, "loadArrays", [&] { f.loadArrays("./nav_mesh_arrays.bin"); }) && session->terrain() &&
                session->navigation().buffers.size() == session->heightmapScene()->meshes.front().buffers.size(),
            "Step 6: LoadArrays builds the navigation and the terrain context");
    retailSessionTerrainHeights(*session);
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
    require(once(6, "allocateVisibilityArrays", [&] { f.allocateVisibilityArrays(); }) && session->visibilityPass(),
            "Step 6: the visibility arrays over the step-4 tree");
    // Step 7 (RetailSessionHost::createSkyBox with the rig Boundary): setOption(16, false), the sky
    // box, setOption(16, true) at 0x2e001e, both on the driver option word.
    require(once(7, "createSkyBox (step 7)", [&] { session->host().createSkyBox("./backgroundTex.tga"); }) &&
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
        // OG-366: the boundary's root children in the root's one Children list: step 3's city node, step 4's lights
        // (getSceneNodesFromType order), OG-373: step 4's billboard roots (BuildRootNodes 0x2dbda8, its preorder),
        // OG-381: step 4's compileBatch grid node (root addChild 0x2d957e), step 5's camera, then step 7's sky box.
        const auto children = boundary.rootChildren();
        const auto lights = session->visibilityWorld()->lights.size();
        const auto billboards = session->cityScene()->billboardRootCount();
        const auto city = lights + billboards + 1; // the step-4 root children after the city node
        // (GSLoading may have run later steps already: the step-12 children follow.)
        bool ordered = billboards == session->visibilityWorld()->roots.billboardNodes.size() &&
                       children.size() >= city + 3 && children.front().first == RetailSessionRootChild::cityNode &&
                       children[city + 1].first == RetailSessionRootChild::camera &&
                       children[city + 2].first == RetailSessionRootChild::skyBox &&
                       std::count_if(children.begin(), children.end(), [](const auto &c) {
                           return c.first == RetailSessionRootChild::skyBox;
                       }) == 1;
        for (std::size_t i = 0; ordered && i < lights; ++i)
            ordered = children[i + 1].first == RetailSessionRootChild::cityLight && children[i + 1].second == i;
        for (std::size_t i = 0; ordered && i < billboards; ++i)
            ordered = children[lights + 1 + i].first == RetailSessionRootChild::cityBillboard &&
                      children[lights + 1 + i].second == i;
        ordered = ordered && children[city].first == RetailSessionRootChild::batchGrid &&
                  boundary.batchGridNode() && boundary.batchGridNode()->visible &&
                  boundary.batchGridNode()->automaticCulling == 2;
        std::cout << "OG-366 boundary root children:";
        for (const auto &c : children)
            std::cout << ' ' << static_cast<int>(c.first) << ':' << c.second;
        std::cout << " (" << lights << " city lights, " << billboards << " billboard roots); root Children list "
                  << session->graph().root().children().size() << ", collectAllNodes (step 4) " << session->graph().collectedNodes().size() << " listed\n";
        // OG-366 review: the actor scenes are not a segment of their own. Step 5's SpawnPoint::CreateAllSpawnInstances
        // 0x2dfee2 runs before CameraManager::getInstance 0x2dfee6, so its actor scenes sit between the last step-4
        // root child (OG-373: the last billboard root) and the camera in the one list (A = actor scenes, R = a
        // boundary root child).
        // Every non-actor root child here is the boundary's, so the k-th one is children[k].
        std::size_t rootChild = 0, run = 0, actorsBetweenLightsAndCamera = 0;
        std::cout << "OG-366 root Children shape:";
        for (const auto *entry : session->graph().root().children()) {
            if (!entry->rootChild()) {
                ++run;
                continue;
            }
            if (run)
                std::cout << " A" << run;
            if (rootChild == city + 1 && rootChild < children.size() &&
                children[rootChild].first == RetailSessionRootChild::camera)
                actorsBetweenLightsAndCamera = run; // the run right after the last light, before the camera
            run = 0;
            ++rootChild;
            std::cout << " R";
        }
        if (run)
            std::cout << " A" << run;
        std::cout << '\n';
        ordered = ordered && rootChild == children.size() && actorsBetweenLightsAndCamera > 0;
        // OG-366 review: load step 4's collectAllNodes 0x2dfdf4 snapshot (never recollected): the city node's entry,
        // then the lights, then (OG-373) the billboard roots; OG-381: not the grid node (compileBatch runs after it).
        const auto &snapshot = session->graph().collectedNodes();
        ordered = ordered && snapshot.size() == city &&
                  snapshot[0] == session->graph().root().children().front() && snapshot[0]->rootChild();
        require(boundary.skyBoxNode()->relative == retailSkyBoxRelative() && ordered,
                "K02 step 7: root addChild, setRotation(quaternion::set(-pi/2, 0, 0)); OG-366: after the city node, "
                "the lights, the billboard roots and the camera in the root's Children list");
    }
    // Step 8.
    require(once(8, "createSunGlow (step 8)", [&] { session->host().createSunGlow("./add-glow.tga"); }) &&
                boundary.sunGlowNode().created && boundary.sunGlowNode().cameraChild &&
                boundary.sunGlowNode().glow == &*session->host().sunGlow() &&
                textures.texture(session->host().sunGlow()->billboard.material().textures[0]) &&
                textures.texture(session->host().sunGlow()->billboard.material().textures[0])->name == "add-glow.tga" &&
                [&] { // OG-366: rootChildren() is a view built per call
                    const auto children = boundary.rootChildren();
                    return std::count_if(children.begin(), children.end(), [](const auto &c) {
                               return c.first == RetailSessionRootChild::sunGlowBillboard;
                           }) == 0;
                }(),
            "K02 step 8: the sun glow billboard over add-glow.tga, the active camera's child");
    require(f.hasMinimap(), "Step 9: CHudManager +0x88 is the application MiniMap");
    // Step 9: the real PlayerTest(b2World*) (OG-158) with the rig's StepNineHost answers.
    std::uint8_t playerType = 0;
    if (session->player()) { // step 9's PlayerTest(b2World*) ran inside GSLoading before its stop
        playerType = session->player()->cachedMetatype();
        std::cout << "step 9 createPlayer: completed by GSLoading\n";
    } else {
        direct("createPlayer", [&] { playerType = f.createPlayer(session->physics().world()); });
    }
    require(session->player() && playerType == 254 && session->tables().category[254] == 8,
            "Step 9: PlayerTest objectType 254, s_type[254] = 8");
    // OG-239: one instance of each production part, shared by every part that takes it.
    require(&session->playerHud().weaponHud() == static_cast<RetailWeaponHud *>(&session->hud()) &&
                &session->hud().hud() == &app->hud && &session->achievements().state() == &session->achievementState() &&
                session->achievementState().gameLoaded() == (lastCompleted >= 11) && session->loader().gameLoaded() == (lastCompleted >= 11) &&
                &session->scriptGame() == &session->boundary().scriptGameWorld(),
            "OG-239: the K04 HUD part is the session's CHudManager, K13 reads s_bGameLoaded, K28 is the boundary's");
    // OG-264: Mission +0xc4's condition objects reach the application CHudManager's +152 SpyGauge.
    require(session->missionHost().conditions().spyGaugeHud() == static_cast<RetailSpyGaugeHud *>(&app->hud),
            "OG-264: the session's mission condition list is bound to the application RetailHud");
        // K09 playerVehicle: PlayerTest::getVehicle 0x301231 on the step-9 Player reads the K07 cinematic word first
    // (OG-205: the session's RetailWorldPlayerScript); the Player has no vehicle.
    require(rejection([&] { session->vehiclePhysics().playerVehicle(); }).empty() &&
                !session->vehiclePhysics().playerVehicle() && !session->lockExplosionTargets().lockTarget(),
            "OG-239: K09 GetPlayer()->getVehicle() is NULL through the Player's K07 part; K03 Lock target NULL after "
            "_SetTarget(0)");
    // OG-205: the K04 facade's K07 ScriptManager words are the session host's (+0x10 / +0x14). OG-327: the
    // world update's ScriptManager::setState(State4) left +0x10 = 4, so isInCinematic 0x33d04d answers true.
    require(session->playerHost() && session->host().inCinematic() && !session->host().areBlockingCommandsSkipped() &&
                session->playerHost()->isInCinematic() == session->host().inCinematic() &&
                session->playerHost()->areBlockingCommandsSkipped() == session->host().areBlockingCommandsSkipped(),
            "OG-205: K07 isInCinematic / areBlockingCommandsSkipped are the session host's ScriptManager words");
    // K02 (OG-191) over the Player: PlayerTest::GetPlayer() +428, then step 12 on the production boundary.
    std::cout << "K02: PlayerTest::GetPlayer() +428 = " << boundary.playerContext() << '\n';
    require(boundary.playerContext() == session->playerContext(),
            "K02: PlayerTest::GetPlayer() +428 is the session's context word");
    const bool bullets = once(12, "createBulletManager (step 12)", [&] { session->host().createBulletManager(); });
    std::cout << "K02 step 12: " << boundary.bulletImpacts().size() << " beretta_flash impact scenes, "
              << app->driver.textures.size() << " driver textures\n";
    require(once(12, "createTrailManager (step 12)", [&] { session->host().createTrailManager(); }) &&
                boundary.trailMeshes().size() == 4 && boundary.trailMeshes()[0].name == "TrailMesh" &&
                boundary.trailMeshes()[0].material.type == 25 &&
                boundary.trailMeshes()[0].trail == &session->host().trailManager()->trail(0),
            "K02 step 12: Trail::CreateMeshSceneNode for each of TrailMgr::Init(4, ...)'s trails");
    require(once(12, "setFog (step 12)", [&] { session->host().setFog(); }) && app->driver.fog.set &&
                app->driver.fog.linear && app->driver.fog.glMode == RetailVideoDriverFog::glLinear &&
                app->driver.fog.color == 0xffffdaa0u && app->driver.fog.start == session->host().fog()->start,
            "K02 step 12: CCommonGLDriver::setFog over retailSessionFog");
    std::cout << "K02 step 12: fog linear " << app->driver.fog.glStart << ".." << app->driver.fog.glEnd << " GL color ("
              << app->driver.fog.glColor[0] << ", " << app->driver.fog.glColor[1] << ", " << app->driver.fog.glColor[2]
              << ", " << app->driver.fog.glColor[3] << ")\n";
    require(once(12, "setOrientation (step 12)", [&] { session->host().setOrientation(); }) &&
                app->driver.orientation.orientation3D == 0 && app->driver.orientation.ortho == 0,
            "K02 step 12: setOrientation3D(0), setOrthoOrientation(0)");
    // Step 13: SoundManager::allocBuffers decodes no retail sound (no 0x100000 entry).
    require(once(13, "allocSoundBuffers (step 13)", [&] { session->host().allocSoundBuffers(); }),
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
    // WeaponManager::init 0x3312cd creates the context weapons on the session's K14 hosts (OG-210): the Fists
    // (Weapon::unlock's AchievementManager::recordWeapon is the session's K13 part), then the Beretta's
    // Weapon::Load: constructFlash builds ./beretta_flash.bdae (DefaultFactory, its animator) and
    // loadWeaponFlash adds it under the gun scene's flash_dummy_gun-node (the OG-244 nested scene edge);
    // the gun scenes' getAnimators read the CGameFactory root animator (OG-246); the RPG's LevelObject::Load
    // constructs its gun_rpg-node subtree (CColladaDatabase::constructNode 0x2971c9, OG-247), whose root
    // carries no animator, and every later weapon follows.
    require(once(9, "initWeaponManager", [&] { f.initWeaponManager(); }), "Step 9: WeaponManager::init completes");
    {
        auto *manager = session->weaponManager();
        const auto *fists = manager->hasWeaponList(0) ? manager->weapons(0)[0] : nullptr;
        std::size_t made = 0;
        while (made < 10 && manager->weapons(0)[made])
            ++made;
        std::cout << "initWeaponManager: context 0 weapons made " << made;
        for (std::size_t i = 0; i < made; ++i)
            std::cout << (i ? ", " : " (types ") << manager->weapons(0)[i]->weaponType();
        std::cout << (made ? ")\n" : "\n");
        require(fists && !fists->isLocked() && fists->weaponType() == 0 && made == 10,
                "OG-210 / OG-246 / OG-247: init made context 0's Fists (unlocked) and every gun, the RPG (weapon 7, "
                "metatype 123, ./gun_rpg.bdae gun_rpg-node) included");
        auto *rpg = manager->weapons(0)[7];
        const auto *rpgScene = rpg ? rpg->self().levelObject()->sceneNode() : nullptr;
        require(rpgScene && !rpgScene->postLoaded() && rpgScene->root().animatorCount() == 0 &&
                    rpgScene->root().children().size() == 1 && rpgScene->root().children()[0]->uid() == "gun_rpg-node",
                "OG-247: the RPG's scene is a constructNode root: gun_rpg-node its only child, no animator, no onPostLoad");
    }
    require(once(9, "setWeaponManagerPlayer", [&] { f.setWeaponManagerPlayer(); }), "Step 9: WeaponManager::setPlayer");
    require(once(9, "followPlayerOnMinimap", [&] { f.followPlayerOnMinimap(); }) &&
                session->minimapFollowed() == session->player().get(),
            "Step 9: MiniMap +0x44 = the Player");
    // OG-190: the production K04 Player host runs switchContext's freezeRunningScripts /
    // unlockFrozenScripts (no Script table before loadScript) and WantedLevelManager::resetWantedLevel,
    // whose WantedMeter calls go through the K02 boundary (production, OG-191) to its K32 wanted world
    // (production, OG-219, the session's since OG-239: the application RetailHud's WantedMeter +80 = 0
    // and +76 = 0). CHudManager::switchWeapon(0) is the session's K11 RetailWorldHud; its
    // WeaponManager::swapWeapon runs on the session's K14 hosts (OG-210).
    if (lastCompleted < 9) {
        app->hud.wanted.timer = 1;
        app->hud.wanted.wantedLevel = 2;
    }
    // OG-210: that swapWeapon runs on the session's K14 hosts over the Player's context scene: the Fists have
    // no scene, so setWeapon's getSceneNodeFromUID(r_h_weapon-node / l_h_weapon-node) and removeAll of the
    // (childless) hand nodes are the whole of it, and switchContext completes.
    {
        const auto before = log.entries.size();
        require(once(9, "switchPlayerContext0", [&] { f.switchPlayerContext0(); }),
                "Step 9 switchPlayerContext0 completes over the production K04 / K11 / K14 hosts");
        for (auto i = before; i < log.entries.size(); ++i) {
            std::cout << "  switchPlayerContext0 reach " << log.entries[i].cluster << ' ' << log.entries[i].method
                      << (log.entries[i].answered ? "" : " (strict)") << '\n';
            require(log.entries[i].answered && log.entries[i].cluster != "K14",
                    "switchPlayerContext0 reaches only rig answers (" + log.entries[i].method + ")");
        }
        auto *manager = session->weaponManager();
        require(app->hud.weaponSelector.animation.animation == 15 && app->hud.ammo.weapon == manager->getCurrentWeapon() &&
                    manager->getCurrentWeapon() == manager->weapons(0)[0] && !manager->getRHWeaponNode() &&
                    !manager->getLHWeaponNode(),
                "K14 swapWeapon(0): the Fists (setWeaponAnim 15, Ammo +0x38), no right / left hand weapon node");
    }
    require(app->hud.wanted.timer == 0 && app->hud.wanted.wantedLevel == 0 &&
                session->host().wanted().level() == 0,
            "K32: resetWantedLevel's WantedMeter::resetTimer / setWantedLevel(0) on the application WantedMeter");
    // OG-240: the session host's WantedLevelManager is bound to the boundary's wanted world, which resolves the
    // session's K32 RetailWorldWantedHost: a raise through the session's host reaches what K32 delivers to, and
    // a K32 meter store is what the session's host reads.
    {
        RetailWantedHost &viaSession = session->host().wantedHost();
        require(&viaSession == &session->boundary().wantedWorld(),
                "OG-240: the session host's WantedLevelManager is not bound to the boundary's wanted world");
        struct Listener final : RetailEventReceiver {
            std::vector<std::int32_t> ids;
            void onEvent(const RetailEvent &event, RetailEventManager &) override { ids.push_back(event.eventId()); }
        } listener;
        auto &events = session->host().events();
        events.attach(23, &listener);
        events.attach(24, &listener);
        viaSession.raise(23);
        session->wantedHost().raise(24);
        events.detach(23, &listener);
        events.detach(24, &listener);
        events.refresh();
        require(listener.ids == std::vector<std::int32_t>{23, 24},
                "OG-240: a raise through the session host or K32 is not one EventManager");
        session->wantedHost().meterSetWantedLevel(3);
        require(app->hud.wanted.wantedLevel == 3, "OG-240: K32's WantedMeter is not the session's");
        viaSession.meterSetWantedLevel(0);
        require(app->hud.wanted.wantedLevel == 0, "OG-240: the session host's WantedMeter is not K32's");
        require(viaSession.scriptTutorialsArmed() && session->wantedHost().scriptTutorialsArmed() &&
                    viaSession.inCinematic() == session->host().inCinematic(),
                "OG-240: ScriptManager +0x4e / isInCinematic differ between the session host and K32");
    }
    // Step 10 over the loaded objects (category 15 Items; no retail level object is a Weapon). GSLoading
    // ran it (OG-247): its itemType-3 registrations are on the MiniMap.
    std::size_t items = 0, tracked = 0, weaponsSeen = 0;
    const auto trackedBefore = app->hud.minimap().tracked.size();
    for (std::int32_t list = 0; list < 3; ++list)
        for (auto *entry = manager.lists().first(list); entry; entry = entry->next()) {
            auto &object = dynamic_cast<RetailLevelObject &>(*entry);
            const auto category = session->tables().category[object.cachedMetatype()];
            if (category == 15) {
                ++items;
                if (f.itemValue88(object) == 3 && f.hasMinimap()) {
                    if (lastCompleted < 10)
                        f.registerForMapTracking(object, false);
                    ++tracked;
                }
            } else if (category == 4) {
                ++weaponsSeen;
            }
        }
    std::cout << (lastCompleted < 10 ? "direct" : "GSLoading") << " step 10 over the loaded objects: " << items
              << " Items, " << tracked << " itemType-3 registrations (MiniMap " << app->hud.minimap().tracked.size()
              << "), " << weaponsSeen << " Weapons\n";
    require(items == 92 && tracked == 52 &&
                app->hud.minimap().tracked.size() == (lastCompleted < 10 ? trackedBefore + 52 : trackedBefore) &&
                app->hud.minimap().tracked.size() >= 52,
            "Step 10: Item +88 and MiniMap::registerForMapTracking over the loaded Items");
    retailSceneCameras(*session, manager); // OG-680
    // The K28 world statements of resetGame after missionIdle (retailScriptManagerResetGame), called
    // directly in order on the session's script game (the two WantedLevelManager statements are the
    // session's ScriptManager's, OG-171): each runs on its native owner or stops at a dependency.
    {
        auto &k28 = session->scriptGame();
        auto &player = *session->player();
        app->failure.die = app->failure.busted = app->failure.missionFailed = true;
        session->kindGlobals().tutoCallContact = true;
        player.setHealth(1);
        std::size_t walked = 0, hidden = 0, shops = 0;
        const auto before = log.entries.size();
        std::string last = "none";
        const bool ok = direct("K28 resetGame world statements", [&] {
            last = "GOM walk";
            for (auto object = k28.firstGameObject(); object; object = k28.nextGameObject(object)) {
                ++walked;
                const auto category = k28.objectCategory(object);
                if (category == 6) {
                    k28.displayOnMinimap(object, false, true);
                    k28.setSceneNodeVisible(object, false);
                    ++hidden;
                } else if (category == 13) {
                    k28.shopLock(object);
                    ++shops;
                }
            }
            last = "setPlayerHealth";
            k28.setPlayerHealth(k28.playerMaxHealth());
            last = "setPlayerCash";
            k28.setPlayerCash(0);
            last = "playerSwitchWeapon";
            k28.playerSwitchWeapon(true);
            last = "done";
        });
        std::cout << "  K28 GOM list 0: " << walked << " objects, " << hidden << " category-6 hidden, " << shops
                  << " Shops locked; Player health " << player.healthField() << "; last statement " << last << '\n';
        for (auto i = before; i < log.entries.size(); ++i)
            std::cout << "  K28 reach " << log.entries[i].cluster << ' ' << log.entries[i].method
                      << (log.entries[i].answered ? "" : " (strict)") << '\n';
        // OG-210: PlayerTest::switchWeapon(true) (retailPlayerSwitchWeapon) runs on the session's K14 hosts:
        // CHudManager::switchWeapon(0) (the Fists' swapWeapon over the Player scene's hand nodes),
        // Character::switchWeapon 0x2f28ed on the Player (not in a combat animation: goToIdle), no
        // target, then the Fists' Weapon::show. No other cluster is reached.
        require(ok && last == "done" && log.entries.size() == before && player.healthField() == player.maxHealthField() &&
                    app->hud.ammo.weapon == session->weaponManager()->weapons(0)[0],
                "K28 resetGame: setPlayerHealth(getMaxHealth()), setCash(0), then switchWeapon(true) completes on K14");
        // The statements after switchWeapon, on their owners: PlayerTest's context armor, the seven
        // statics, WeaponManager::lockAllWeapons and AchievementManager::resetNumMissionStat (K13).
        require(direct("K28 resetGame statements after switchWeapon",
                       [&] {
                           k28.setPlayerActiveContextArmor(0);
                           k28.setFlag(RetailSaveFlag::wantedTutorial, false);
                           k28.lockAllWeapons();
                           k28.setFlag(RetailSaveFlag::deathCutscene, false);
                           k28.setFlag(RetailSaveFlag::bustedCutscene, false);
                           k28.setFlag(RetailSaveFlag::failedMissionCutscene, false);
                           k28.resetNumMissionStat();
                           k28.setFlag(RetailSaveFlag::callContactTutorial, false);
                       }) &&
                    log.entries.size() == before && !app->failure.die && !app->failure.busted &&
                    !app->failure.missionFailed && !session->kindGlobals().tutoCallContact &&
                    !k28.flag(RetailSaveFlag::wantedTutorial) && player.contextArmor.at(0) == 0,
                "K28 resetGame: the statics cleared on their owners, lockAllWeapons, resetNumMissionStat");
    }
    // Step 11's boundary callees, in GS3DStuff::load order (after step 9's switchContext(0) and step 10):
    // loadScript's opcode-4 setState reads playerContext; its
    // loadGame(!continuing) runs on the session's production K28 script game (OG-239): the Player's
    // setAnimation("move_idle"), then LoadAndApply of the fresh save directory (no Gangstar2.sav), so
    // resetGame(false, -1), whose first statement ScriptManager::missionIdle (Mission::idle) runs on the
    // session's production K30 RetailWorldMissionHost (OG-217): MenuManager::setText(10 / 9, -1) on the
    // application MenuManager (OG-385: the production MenuRuntime, whose newmenu.swf Texts fields of
    // slots 10 / 9 are hidden; before, K42 rig answers). The statements after it run on the K28
    // script game; PlayerTest::switchWeapon(true) runs on the session's K14 hosts (OG-210, as the direct K28
    // statements above), so loadScript completes with no other-cluster reach (OG-280: loadGame's
    // setAnimation("move_idle") guard, ScriptManager::isInCinematic, is the session's K17 RetailWorldNpcHost).
    // Since OG-247 GSLoading runs step 11 itself; its reaches are the log entries of step 11.
    once(11, "loadMissions (step 11)", [&] { session->host().loadMissions("Missions.gmap"); });
    {
        const auto reachesAt11 = [&] {
            return std::count_if(log.entries.begin(), log.entries.end(), [](const auto &e) { return e.step == 11; });
        };
        const auto before = log.entries.size();
        require(once(11, "loadScript (step 11)", [&] { session->host().loadScript("allscripts.gmap", false); }) &&
                    log.entries.size() == before && reachesAt11() == 0,
                "K02 step 11: loadScript runs the production K28 loadGame, K30 missionIdle and K14 switchWeapon "
                "to completion with no other-cluster reach");
        require(!app->menuRuntime.textVisible(10) && !app->menuRuntime.textVisible(9),
                "K30 Mission::idle: MenuManager::setText(10, -1) and (9, -1) leave both fields hidden");
        std::cout << "K02 step 11: loadScript completes with no other-cluster reach (Mission::idle's setText(10 / 9, "
                     "-1) on the production MenuRuntime)\n";
    }
    // OG-217 (K30): the boundary's mission host is the session's RetailWorldMissionHost; its session rows
    // against the original callee bodies (tests/world_host_mission_original.inc).
    {
        auto &k30 = session->missionHost();
        require(&boundary.missionHost() == &k30, "K30: the boundary's missionHost is the session's");
        const auto originalRow = [](const char *section, const std::string &key) {
            for (const auto &row : missionOracle)
                if (std::string(row.section) == section && std::string(row.line).rfind(key, 0) == 0)
                    return std::string(row.line).substr(key.size());
            throw std::runtime_error(std::string("no ") + section + " row " + key);
        };
        const auto cinematic = session->host().cinematicState();
        require(std::to_string(k30.inCinematic() ? 1 : 0) ==
                    originalRow("isInCinematic", "state=" + std::to_string(cinematic) + " -> "),
                "K30 inCinematic: ScriptManager::isInCinematic 0x33d04d over the session's +0x10");
        require(session->host().scripts() && std::to_string(k30.blockingCommandsSkipped() ? 1 : 0) ==
                                                  originalRow("areBlockingCommandsSkipped", "cursor=0 -> "),
                "K30 blockingCommandsSkipped: ScriptManager +0x14 of the loaded Script table");
        const auto context = session->player()->context();
        require(std::to_string(k30.ambientSound()) ==
                    originalRow("getAmbientSound", "context=" + std::to_string(context) + " -> "),
                "K30 ambientSound: PlayerTest::getAmbientSound 0x300e0d of the session's Player");
        // PlayerTest::getAmbientSound 0x300e0d over every oracle context of the session's Player (+428 is
        // the session's playerContext(), restored after).
        for (const std::int32_t c : {0, 1, 2, -1}) {
            const auto saved = session->playerContext();
            session->playerContext() = c;
            const auto sound = k30.ambientSound();
            session->playerContext() = saved;
            require(std::to_string(sound) == originalRow("getAmbientSound", "context=" + std::to_string(c) + " -> "),
                    "K30 ambientSound: PlayerTest::getAmbientSound 0x300e0d for context " + std::to_string(c));
        }
        app->inCutscene = true;
        k30.clearInCutscene();
        require(!app->inCutscene && k30.hudVisible() == app->hud.isVisible(),
                "K30: bIsInCutscene and CHudManager::isVisible are the application's");
        std::cout << "K30: inCinematic " << k30.inCinematic() << " (state " << cinematic << "), blockingCommandsSkipped "
                  << k30.blockingCommandsSkipped() << ", ambientSound " << k30.ambientSound() << " (context " << context
                  << ")\n";
    }
    // OG-195 (K27): the canonical creators' RetailLevelObjectKindsHost is the session's RetailWorldKindsHost; its
    // rows over the loaded retail world against the original callee bodies (tests/world_host_kinds_original.inc).
    {
        auto &k27 = session->kindsHost();
        const auto kindsRow = [](const char *section, const std::string &key) {
            for (const auto &row : kindsOracle)
                if (std::string(row.section) == section && std::string(row.line).rfind(key, 0) == 0)
                    return std::string(row.line).substr(key.size());
            throw std::runtime_error(std::string("no ") + section + " row " + key);
        };
        require(k27.minimap() == &app->hud.minimap() &&
                    k27.wantedLevel() == static_cast<std::int32_t>(session->host().wantedInstance().level) &&
                    k27.cameraPosition() == app->camera.node.position,
                "K27: CHudManager +0x88, WantedLevelManager +8 and the CameraManager camera are the session's owners");
        // Item::setupSceneNode (step 5): the glow pools of the host's Item::s_billboardFactory.
        std::size_t glowPools = 0, glowNodes = 0;
        for (std::size_t i = 0; i < session->pools().poolCount(); ++i) {
            const auto &pool = session->pools().pool(i);
            if (pool.name() != "./collectible_glow.bdae" && pool.name() != "./badge_glow.bdae")
                continue;
            require(pool.factory() == &k27.billboardFactory(), "K27: an Item glow pool of the host's CGameBillboardFactory");
            ++glowPools;
            glowNodes += pool.size();
        }
        require(glowPools > 0, "K27: Item::setupSceneNode created the retail glow pools");
        // ScriptManager / Mission rows over the loaded Missions.gmap.
        require(session->host().mission() && k27.missionFailureCount() == session->host().mission()->failureCount() &&
                    k27.inCinematic() == session->host().inCinematic() && k27.tutorialsEnabled(),
                "K27: ScriptManager::getMission / Mission::failureCount, isInCinematic and +0x4e");
        // The Player rows over step 9's PlayerTest.
        auto &player = *session->player();
        for (const bool rich : {false, true}) {
            const auto saved = player.weaponState().richAsCroesus;
            player.weaponState().richAsCroesus = rich;
            const auto value = k27.richAsCroesus();
            player.weaponState().richAsCroesus = saved;
            require(std::to_string(value ? 1 : 0) == kindsRow("isRichAsCroesus", "rich=" + std::to_string(rich ? 1 : 0) + " -> "),
                    "K27 richAsCroesus: PlayerTest::isRichAsCroesus 0x300de5");
        }
        require(k27.playerCash() == player.weaponState().cash && k27.playerFlags() == player.flags240() &&
                    k27.playerPosition() == player.getPosition(),
                "K27: PlayerTest +0x1a4, +0xf0 and GetPosition of the session's Player");
        // playerDriving / playerHasVehicle and the vehicle rows are PlayerTest::getVehicle 0x301231 on the session's
        // Player (RetailPlayerObject::getVehicle): its first statement, ScriptManager::isInCinematic, is the K04 Player
        // host's K07 script part (OG-205: the session's RetailWorldPlayerScript). Not in a cinematic and with no vehicle
        // word, getVehicle is NULL: the two tests answer false and the vehicle reads are the original NULL dereference.
        require(kindsRow("getVehicle", "cinematic=0 visible=0 skipped=0 vehicle=0 -> ") == "null" && !player.hasVehicleWord(),
                "K27: the session's Player has no vehicle");
        require(!k27.playerDriving() && !k27.playerHasVehicle(), "K27 PlayerTest::getVehicle rows: NULL vehicle");
        std::size_t nullVehicle = 0;
        for (const auto &read : {std::function<void()>([&] { k27.vehiclePosition(); }),
                                 std::function<void()>([&] { k27.vehicleHealth(); }),
                                 std::function<void()>([&] { k27.vehicleMaxHealth(); }),
                                 std::function<void()>([&] { k27.vehicleRepairPrice(); })})
            nullVehicle += rejection(read).find("PlayerTest::getVehicle 0x301231 is NULL") != std::string::npos;
        require(nullVehicle == 4, "K27 vehicle reads: PlayerTest::getVehicle 0x301231 NULL dereference");
        // The retail Shops: PlayerTest::setClosestShop 0x301091 / +0x140 (rows "setClosestShop ...").
        std::vector<RetailShopObject *> shops;
        std::map<std::int32_t, std::size_t> shopKinds;
        for (std::int32_t list = 0; list < 3; ++list)
            for (auto *entry = manager.lists().first(list); entry; entry = entry->next())
                if (auto *shop = dynamic_cast<RetailShopObject *>(entry)) {
                    shops.push_back(shop);
                    ++shopKinds[shop->metatype()];
                }
        require(shops.size() >= 2 && player.closestShop == nullptr, "K27: the retail Shops, no closest Shop at load");
        auto &a = *shops[0], &b = *shops[1];
        k27.setClosestShop(a);
        require(kindsRow("setClosestShop current=- shop=A", "= closest ") == "A" && player.closestShop == k27.playerShop(a) &&
                    k27.playerClosestShopIs(a) && !k27.playerClosestShopIs(b),
                "K27 setClosestShop: PlayerTest +0x140 holds the Shop");
        k27.setClosestShop(a);
        require(kindsRow("setClosestShop current=A shop=A", "= closest ") == "A" && k27.playerClosestShopIs(a),
                "K27 setClosestShop of the same Shop");
        // current=A shop=B: A's Shop::trigger(false) (its +0x68 cleared), then B.
        k27.setClosestShop(b);
        require(kindsRow("setClosestShop current=A shop=B", "trigger ") == "A 0" && !a.triggered() &&
                    k27.playerClosestShopIs(b) && !k27.playerClosestShopIs(a) && player.closestShop->radius() == b.radius() &&
                    player.closestShop->position() == b.getPosition(),
                "K27 setClosestShop: the previous Shop's trigger(false), the Player's view of the new Shop");
        player.closestShop = nullptr;
        // Checkpoint::show of a retail Shop grabs its CGameFactory pool scene, whose root carries the
        // constructScene(true) animator (OG-246): Checkpoint::grabSceneNode's tail setClip(0) / setLoop(true).
        auto &shown = *shops.back();
        shown.show();
        const auto *shownTimeline = shown.sceneNode() ? retailFirstAnimatorTimeline(shown.sceneNode()->root()) : nullptr;
        require(shownTimeline && shownTimeline->getLoop() && shownTimeline->currentClipIndex() == 0,
                "K27 loopCheckpointAnimation: a retail Shop's CGameFactory scene loops its first animator's clip 0");
        std::cout << "K27: Checkpoint::show of a retail Shop (metatype " << shown.metatype()
                  << ") completes: clip 0 looping\n";
        std::cout << "K27: " << glowPools << " Item glow pools (" << glowNodes << " billboards), " << shops.size()
                  << " Shops (";
        for (const auto &[metatype, count] : shopKinds)
            std::cout << "metatype " << metatype << " x" << count << ' ';
        std::cout << "), failureCount " << k27.missionFailureCount() << ", wanted " << k27.wantedLevel() << '\n';
    }
    // OG-209: GameObjectManager::spawnNPCInVehicle 0x316331 end to end over the retail metatype
    // catalogue: spawnNPC(48, -1, -1) = SpawnGameObject(48) through the session's creators, vt+0x18
    // OnSpawn, Character::initInVehicle 0x2f48b1 over a test K20 seat, AddGameObjectOfType(s_type[+36]).
    {
        RetailVehicle *vehicle = nullptr;
        for (std::int32_t list = 0; list < 3 && !vehicle; ++list)
            for (auto *entry = manager.lists().first(list); entry && !vehicle; entry = entry->next())
                vehicle = dynamic_cast<RetailVehicle *>(entry);
        require(vehicle != nullptr, "OG-209: a loaded Vehicle for the spawnNPCInVehicle case");
        TraceSeats seats;
        seats.seat = std::make_shared<TraceSeat>(*vehicle);
        const auto npcCategory = session->tables().category[48];
        const auto countBefore = manager.lists().typeCount(npcCategory);
        const auto ownedBefore = manager.ownedCount();
        RetailNpc *spawned = nullptr;
        seats.seat->state = [&] {
            // At the K20 seat calls (inside initInVehicle): the spawned object exists, OnSpawn ran
            // (flags 0x81), AddGameObjectOfType has not run yet. OG-280: the NPC is the session's K17 host's,
            // whose NPC::SetWeapon 0x2fda11 (before the seat calls) is WeaponManager::createWeapon
            // 0x33172d: one more owned (unlinked) GOM Weapon object (tests/world_host_npc.cpp, OG-243).
            return "owned+" + std::to_string(manager.ownedCount() - ownedBefore) + " count+" +
                   std::to_string(manager.lists().typeCount(npcCategory) - countBefore);
        };
        std::string result = "ok";
        try {
            spawned = &retailGameObjectManagerSpawnNpcInVehicle(manager, app->random, *vehicle, seats, 48, -1);
        } catch (const std::exception &e) {
            result = std::string("stops: ") + e.what();
        }
        std::cout << "OG-209 spawnNPCInVehicle(48, -1): " << result << "; K20 seat calls";
        for (const auto &c : seats.seat->calls)
            std::cout << " | " << c;
        std::cout << '\n';
        require(result == "ok" && spawned && spawned->cachedMetatype() == 48 && (spawned->flags() & 0x81u) == 0x81u &&
                    (spawned->flags240() & 0x400u) && seats.looked == std::vector<std::string>{"npcVehicle"} &&
                    !seats.seat->calls.empty() && seats.seat->calls.front() == "setDriver owned+2 count+0 onSpawn" &&
                    manager.lists().typeCount(npcCategory) == countBefore + 1 &&
                    manager.ownedCount() == ownedBefore + 2,
                "OG-209: spawnNPCInVehicle = SpawnGameObject(48), OnSpawn, initInVehicle (seat setDriver with the "
                "spawned NPC, before AddGameObjectOfType), then AddGameObjectOfType(s_type[48]): " + result);
        // The original's order (world_host_ai_original.inc, og209_oracle.py).
        const std::vector<std::string> order{"spawnNPC 48 -1 -1", "OnSpawn npc", "initInVehicle npc vehicle",
                                             "AddGameObjectOfType 5", "return npc"};
        std::vector<std::string> original;
        for (const auto &row : aiOracle)
            if (std::string(row.section) == "spawnInVehicle")
                original.emplace_back(row.line);
        require(original == order && npcCategory == 5,
                "OG-209: the original spawnNPCInVehicle order, s_type[48] = 5 as the oracle's NPC");
        // OG-349: the spawned driver shown through the production K21 route (RetailWorldSessionAiParts::show,
        // the AiParts row Vehicle::initializeDriver 0x30a8e4 / AI / side missions reach): Character::show 0x2f4659
        // on an NPC in its seat. initInVehicle hid it (+4 bit 2 clear, list 2); show sets bit 2, shows the scene,
        // SetPosition(seat GetPosition), the seat rotation, isLowVehicle (118 / 21), the driver's left door, then
        // GetRight / GetFront, SetXForm((118 * 1 + 90 + 21 * 0) / 100, (118 * 0 + 200 + 21 * 1) / 100), list 0.
        require(!(spawned->flags() & 2u) && spawned->linked() &&
                    spawned->objectList() == &manager.lists().getObjectList(2),
                "OG-349: initInVehicle hid the spawned NPC (+4 bit 2 clear, list 2) before show");
        seats.seat->state = nullptr;
        seats.seat->calls.clear();
        app->aiParts.show(*spawned);
        const std::vector<std::string> showCalls{"getPosition", "absoluteTransformation", "isLowVehicle",
                                                 "leftDoorAbsolutePosition", "getRight", "getFront"};
        auto *physics = spawned->characterPhysics();
        auto *body = physics ? physics->actor().body() : nullptr;
        require(body != nullptr, "OG-349: the spawned NPC's collision body (+180)");
        const auto p = body->GetPosition();
        const auto *scene = spawned->sceneNode();
        require((spawned->flags() & 2u) && spawned->linked() &&
                    spawned->objectList() == &manager.lists().getObjectList(0) && seats.seat->calls == showCalls &&
                    p.x == 208.0f / 100.0f && p.y == 221.0f / 100.0f && body->GetAngle() == 0.0f &&
                    (!scene || scene->root().locallyVisible()),
                "OG-349: Character::show of the spawned driver (+4 |= 2, scene shown, seat calls, left-door "
                "SetXForm, GOM list 0)");
        std::cout << "OG-349: spawned driver shown: list 0, body " << p.x << ',' << p.y << ", seat calls "
                  << seats.seat->calls.size() << '\n';
    }
    retailVehicleAttributes(*session, manager, direct);
    retailContactsVisibility(*session, manager); // OG-200 (K23), over the Vehicles' K45 bodies
    retailUpdateRows(*session, *app);             // OG-254: GS3DStuff::update rows 12 / 14 / 16
    retailVisibilityDynamicScene(*session, manager); // OG-200 (K23); OG-390 review: after row 16's drawAll
    retailStaticCityFeed(*session, *app);         // OG-286: the renderer's static city, fog and sky from the session
    retailCarHitsCharacters(*session, manager);   // OG-641: car / Character contacts in the session's s_world
    retailCharactersOnRamps(*session, manager);   // OG-644: Characters and Rockets on the retail Jump ramps
    // OG-249: switchState<GS3DStuff> runs once per GSLoading: with GS3DStuff live, no GSLoading is on the
    // application StateMachine, so the direct enterGame refuses.
    require(!direct("enterGame", [&] { session->loadingHost().enterGame(); }) && session->gameState(),
            "GSLoading: enterGame refuses without this session's GSLoading on the application StateMachine");
    // OG-266: last (it leaves GSFailure, GSBlockingTutorial and GSBustedMenu on the application StateMachine).
    auto failureScriptManager = retailFailureStates(*app, *session);
    retailRunTeardown(*app, session, std::move(failureScriptManager)); // OG-385
    delete app;
    std::cout << "OG-385: the retail-run application destroyed after its session" << std::endl;
    // OG-385 review: the second application (retailLoadedTeardown) builds its MenuRuntime after this one's was
    // destroyed, so its GameSWF player is the first after the last one died (cmake/GameSWF.cmake: the builtin method
    // maps and the tag loaders are rebuilt; before, this construction faulted with SIGSEGV).
    retailLoadedTeardown(directory);
}

// OG-649: a media backend that records the ids SoundManager starts (no device).
struct RecordingMedia final : RetailMediaBackend {
    std::vector<unsigned> &played;
    explicit RecordingMedia(std::vector<unsigned> &out) : played(out) {}
    void playBig(unsigned id, float, bool) override { played.push_back(id); }
    void setVolumeBig(unsigned, float) override {}
    void stopBig(unsigned) override {}
    void stopAll() override {}
    void setPitch(unsigned, float) override {}
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};

// OG-661: ~Vehicle 0x311499 over the Player's own words (+188 seat, +368 move target) on the loaded session: a car
// destroyed while the world runs, GS3DStuff::unload (the quit to the main menu) and GS3DStuff::tearDown
// (Application::Quit).
struct Og661ExitListener final : RetailEventReceiver { // reads the Player as VehicleController::onEvent's EvPlayer(10) arm does
    RetailAiWorld &world;
    std::vector<RetailAiObject> seats; // getVehicle() at each EvPlayer(10)
    Og661ExitListener(RetailEventManager &events, RetailAiWorld &w) : world(w) { events.attachNow(22, this); }
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto *player = dynamic_cast<const RetailAiEvent *>(&event);
        if (player && player->value() == 10)
            seats.push_back(world.playerVehicle());
    }
};
// Disabled level cars (list 2) enabled as a script's LevelObject::enable does: a scene, the bodies and PhysicAttributes.
std::vector<RetailVehicle *> og661Cars(RetailWorldSession &session, std::size_t count) {
    std::vector<RetailVehicle *> cars;
    for (auto *e = session.loader().manager()->lists().first(2); e && cars.size() < count; e = e->next())
        if (auto *v = dynamic_cast<RetailVehicle *>(e))
            cars.push_back(v);
    require(cars.size() == count, "OG-661: the loaded session has enough disabled level cars");
    for (auto *car : cars) {
        car->enable();
        require(car->sceneNode() && car->body() && car->physicAttributesObject() && car->pooledScene().leftDoor,
                "OG-661: an enabled level car has its scene, bodies, PhysicAttributes and door dummies");
        // PhysicInfo[0] selected under the car, as a car that has driven has it (stopDriving copies it to the Player).
        session.vehicleAttributes().heightController(*car->physicAttributesObject()).initializeFromScene(0, car->getPosition());
    }
    return cars;
}
// updateCarInteraction case 5's stores (0x304406..): +188 / +316, +312, flags240 bit 0x400, the Vehicle's driver; +376 as it is outside a cinematic.
void og661Seat(RetailWorldSession &session, RetailVehicle &car) {
    auto &player = *session.player();
    const auto word = player.objectWords().word(car);
    player.scriptState().nearVehicle = word;
    player.setVehicleWord(word);
    player.movementState().movementFlags |= 0x400u;
    player.carState().vehicleVisibleInCinematic = true;
    session.playerVehicle().setDriverToPlayer(word);
}
void og661MoveTo(RetailWorldSession &session, RetailVehicle &car) {
    auto &player = *session.player();
    player.scriptState().moveToTarget = player.objectWords().word(car);
    player.movementState().movementFlags |= 0x1000u;
}
// Every word as stopDriving(7, true) 0x304701, setVehicle(0), +312 = 0, setLastUsedVehicle(0), initMoveTo(0),
// stopMoving(false) and flags240 & 0xffffefff leave it; "" or what differs.
std::string og661Left(RetailWorldSession &session) {
    auto &p = *session.player();
    std::string wrong;
    const auto check = [&](bool ok, const char *what) { if (!ok) wrong += std::string(" ") + what; };
    check(!p.carState().vehicle, "+188");
    check(!p.scriptState().nearVehicle, "+312");
    check(!p.lastUsedVehicle, "+316");
    check(!p.scriptState().moveToTarget, "+368");
    check(p.carState().carState == 7, "+372");
    check(!p.carState().vehicleVisibleInCinematic, "+376");
    check(!(p.movementState().movementFlags & 0x1400u), "flags240");
    check(session.host().controlManager().isLocked(), "CControlManager::lock");
    return wrong;
}
void retailSeatedTeardown(const std::filesystem::path &directory) {
    std::vector<unsigned> played;
    auto app = std::make_unique<Application>(directory, std::make_unique<RecordingMedia>(played));
    app->audio.attachRadio(loadRetailRadio(app->files), app->randomizer);
    for (const bool unload : {true, false}) {
        const std::string label = unload ? "OG-661 GS3DStuff::unload: " : "OG-661 GS3DStuff::tearDown: ";
        auto session = std::make_unique<RetailWorldSession>(app->owners());
        app->session = session.get();
        app->hosts.bind(*session);
        app->drawAll = false;
        session->enterLoading();
        og486LoadSession(*app, *session);
        // Stands in for the end of the opening cinematic: in one, getVehicle 0x301231 answers NULL once stopDriving has
        // cleared +376, before it raises EvPlayer(10).
        session->host().setCinematicState(0);
        auto &manager = *session->loader().manager();
        Og661ExitListener listener(session->host().events(), app->ai.world());
        auto cars = og661Cars(*session, 4);
        if (unload) {
            // The running session: GameObjectManager::RemoveAndDestroy 0x315f05 of the car the Player sits in and walks to.
            og661Seat(*session, *cars[0]);
            og661MoveTo(*session, *cars[0]);
            const auto word = session->player()->carState().vehicle;
            const RetailAiObject dying = cars[0];
            manager.lists().removeAndDestroy(cars[0]);
            const auto wrong = og661Left(*session);
            require(wrong.empty(), "OG-661: the running session's destroyed car leaves the original's words:" + wrong);
            require(listener.seats == std::vector<RetailAiObject>{dying},
                    "OG-661: EvPlayer(10) is raised once, while getVehicle() still answers the dying car");
            require(!session->player()->getVehicle() && !app->ai.world().playerVehicle() &&
                        !rejection([&] { session->player()->objectWords().object(word, "OG-661"); }).empty(),
                    "OG-661: afterwards getVehicle() is NULL and the dead car's word throws");
            // The +368 target alone: no stopDriving.
            listener.seats.clear();
            session->player()->carState().carState = 0;
            og661Seat(*session, *cars[1]);
            og661MoveTo(*session, *cars[2]);
            manager.lists().removeAndDestroy(cars[2]);
            auto &p = *session->player();
            require(!p.scriptState().moveToTarget && (p.movementState().movementFlags & 0x1400u) == 0x400u &&
                        p.carState().carState == 0 && listener.seats.empty() &&
                        p.objectWords().holds(p.carState().vehicle, cars[1]) &&
                        cars[1]->driverObject() == static_cast<RetailLevelObject *>(&p),
                    "OG-661: a destroyed +368 car leaves the Player in the other car");
            og661MoveTo(*session, *cars[3]);
        } else {
            { // OG-701: a car disabled in a cinematic while the Player is getting out of it
                auto &p = *session->player();
                og661Seat(*session, *cars[2]);
                p.movementState().movementFlags &= ~0xc00u;
                p.carState().carState = RetailPlayerCarState::exiting;
                p.carState().vehicleVisibleInCinematic = false;
                session->setMinimapFollowed(cars[2]);
                session->releaseGoneVehicle();
                require(p.objectWords().holds(p.carState().vehicle, cars[2]) && session->minimapFollowed() == cars[2],
                        "OG-701: a car with its scene stays");
                session->host().setCinematicState(2);
                cars[2]->disable();
                session->host().setCinematicState(0);
                require(p.carState().vehicle && !cars[2]->sceneNode(), "OG-701: Vehicle::disable leaves +192 in a cinematic");
                session->releaseGoneVehicle();
                require(!p.carState().vehicle && session->minimapFollowed() == &p, "OG-701: the gone car is let go");
                p.carState().carState = RetailPlayerCarState::none;
                p.carState().vehicleVisibleInCinematic = true;
            }
            og661Seat(*session, *cars[0]);
            og661MoveTo(*session, *cars[0]);
        }
        // The Player outlives GameObjectManager::Clear; the ~Vehicle after the last of its cars sees its words cleared.
        const auto *seat = unload ? cars[1] : cars[0];
        const auto *target = unload ? cars[3] : cars[0];
        struct Watch { std::set<const RetailLevelObject *> pending; bool read = false; std::string wrong; };
        const auto watch = std::make_shared<Watch>();
        watch->pending = {seat, target};
        const auto previous = manager.destroyingObserver();
        manager.setDestroying([watch, previous, raw = session.get()](RetailLevelObject &object) {
            if (watch->pending.empty() && !watch->read) {
                watch->read = true;
                watch->wrong = og661Left(*raw);
            }
            watch->pending.erase(&object);
            previous(object);
        });
        listener.seats.clear();
        const RetailAiObject dying = const_cast<RetailVehicle *>(seat);
        if (unload)
            session->beginUnload();
        session.reset();
        app->session = nullptr;
        require(watch->pending.empty() && watch->read && watch->wrong.empty(),
                label + "Clear destroyed the Player's cars and left the original's words:" + watch->wrong);
        require(listener.seats == std::vector<RetailAiObject>{dying}, label + "stopDriving ran once, over the dying car");
        std::cout << label << "the Player's seat and move target died with the world\n";
    }
}

// OG-649: a Player steals an occupied car, from the enter press to the seat and out again, over the running retail world
// (GSLoading to the switch, then GS3DStuff::update frames): PlayerTest::initDriving 0x301911, the walk to the door,
// updateCarInteraction 0x30406d, GS3DStuff::update's Vehicle::initializeDriver 0x30a8bd, the driver's thrown
// clip, Character::hijacked 0x2f64b9 and the driver getting up. Once from each door.
// OG-670: what the last GS3DStuff::updateVisibility listed of the shown list-0 objects, by kind. A Vehicle is category 3
// and a Character 5 whatever their spawn type (vt+0x24) is, so every skinned mesh (the body) and the shadow of each is
// among the renderables.
struct Og670Seen {
    std::size_t traffic = 0, parked = 0, characters = 0, others = 0;
};
void og670WholeObjects(RetailWorldSession &session, Og670Seen &seen) {
    auto &host = session.visibilityHost();
    std::set<const RetailActorSceneNode *> listed;
    for (const auto &id : session.visibilityPass()->frame().renderables)
        if (id)
            if (const auto *node = host.actorNode(*id))
                listed.insert(node);
    const std::function<void(const RetailActorSceneNode &, std::uint32_t, std::size_t &, std::size_t &)> count =
        [&](const RetailActorSceneNode &node, std::uint32_t type, std::size_t &all, std::size_t &drawn) {
            if (node.type() == type)
                ++all, drawn += listed.count(&node);
            for (const auto *child : node.children())
                count(*child, type, all, drawn);
        };
    for (auto *e = session.loader().manager()->lists().first(0); e; e = e->next()) {
        auto *object = dynamic_cast<RetailLevelObject *>(e);
        if (!object || !object->sceneNode() || !object->sceneNode()->root().locallyVisible())
            continue;
        const auto category = host.objectNodes(*object).category;
        const RetailActorSceneNode *shadow = nullptr;
        std::string kind;
        if (auto *vehicle = dynamic_cast<RetailVehicle *>(object)) {
            kind = "a Vehicle of spawn type " + std::to_string(vehicle->getSpawnType());
            require(category == 3, "OG-670: updateVisibility reads category 3, not " + std::to_string(category) + ", for " + kind);
            shadow = vehicle->pooledScene().shadow;
            ++(vehicle->getSpawnType() == 11 ? seen.parked : seen.traffic);
        } else if (auto *character = dynamic_cast<RetailCharacter *>(object)) {
            kind = "a Character of spawn type " + std::to_string(character->getSpawnType());
            require(category == 5, "OG-670: updateVisibility reads category 5, not " + std::to_string(category) + ", for " + kind);
            shadow = character->shadowNode();
            ++seen.characters;
        } else {
            require(category != 3 && category != 5, "OG-670: an object that is no Vehicle or Character has another category");
            ++seen.others;
            continue;
        }
        std::size_t bodies = 0, drawnBodies = 0, shadows = 0, drawnShadows = 0;
        count(object->sceneNode()->root(), retailVisibilitySkinType, bodies, drawnBodies);
        require(bodies && drawnBodies == bodies, "OG-670: the body of " + kind + " is among the renderables (" +
                                                     std::to_string(drawnBodies) + " of " + std::to_string(bodies) + ")");
        require(shadow != nullptr, "OG-670: " + kind + " has a shadow node");
        count(*shadow, retailVisibilityMeshType, shadows, drawnShadows);
        require(shadows && drawnShadows == shadows, "OG-670: the shadow of " + kind + " is among the renderables (" +
                                                        std::to_string(drawnShadows) + " of " + std::to_string(shadows) + ")");
    }
}

// OG-670: the three reads of s_type that a car of spawn type 11 (parked, or driven by the Player) reaches through
// levelCategory(), on the loaded session's own objects.
void og670UsedCarCategory(RetailWorldSession &session, RetailGameObjectManager &manager) {
    auto &lists = manager.lists();
    auto *player = session.player().get();
    RetailVehicle *car = nullptr;
    RetailNpc *npc = nullptr;
    for (auto *e = lists.first(0); e; e = e->next()) {
        if (auto *v = dynamic_cast<RetailVehicle *>(e); v && !car && !v->name() && v->sceneNode() && v->body() &&
                                                        !v->isDead() && !v->driverObject())
            car = v;
        if (auto *n = dynamic_cast<RetailNpc *>(e); n && !npc && !n->isDead() && !n->isDown() && n->sceneNode() &&
                                                    n->characterPhysics() && !n->getVehicle())
            npc = n;
    }
    require(car && npc, "OG-670: a car without a driver and an NPC on foot are in list 0");
    if (car->getSpawnType() != 11)
        session.playerFrame()->retypeUsedVehicle(player->objectWords().word(*car)); // PlayerTest::setVehicle 0x301f22
    require(car->getSpawnType() == 11 && car->levelCategory() == 3, "OG-670: a used car is spawn type 11, category 3");
    // NPC::Update 0x2ffe6e..0x2ffe7e, 0x3004cc: +356 & 0x2000 with a category 3 target whose +696 is NULL is cleared.
    // With its +188 set, as here, the re-walk of 0x3001c0 keeps the bit unless that read is category 3.
    npc->goToVehicle(session.npcVehicles().npcVehicle(*car), true, true, false, true);
    npc->setTarget(std::static_pointer_cast<RetailTargetEntity>(car->shared_from_this()));
    require(npc->flags356Value() & 0x2000u, "OG-670: NPC::goToVehicle set +356 & 0x2000");
    npc->update(33);
    require(!(npc->flags356Value() & 0x2000u), "OG-670: NPC::Update clears +356 & 0x2000 for a used car without a driver");
    npc->setTarget(nullptr);
    npc->setVehicle(nullptr);
    // GameObjectList::GetGameObjectByName 0x314de8 and GameObjectManager::RemoveAndDestroy 0x315f14. No script asks for
    // the respawn: all 68 calls of ScriptManager::findObject 0x33ed19, its one source, pass false.
    const std::string name = "og670_used_car";
    const auto metatype = car->metatype();
    const std::weak_ptr<RetailLevelObject> held = car->weak_from_this();
    car->setName(name);
    require(lists.getGameObjectByName(name, true) == car, "OG-670: a used car that is not destroyed is returned as it is");
    car->applyDamage(100000);
    require(car->isDead() && lists.getGameObjectByName(name, false) == car, "OG-670: without the respawn it stays destroyed");
    const auto threes = lists.typeCount(3), elevens = lists.typeCount(11);
    auto *again = dynamic_cast<RetailVehicle *>(lists.getGameObjectByName(name, true));
    require(held.expired() && again && again->name() && name == again->name() && again->metatype() == metatype &&
                !again->isDead() && again->objectList() == &lists.getObjectList(0),
            "OG-670: a destroyed used car is destroyed and created again under its name");
    require(lists.typeCount(3) == threes - 1 && lists.typeCount(11) == elevens,
            "OG-670: its removal decrements category 3, not its spawn type 11");
    std::cout << "OG-670: a used car of metatype " << metatype << " was created again, counts of 3 and 11: " << threes << " and "
              << elevens << ", then " << lists.typeCount(3) << " and " << lists.typeCount(11) << '\n';
}

// OG-746 (from the city's tap lock test): a touch beside the HUD, through the production ApplicationPlayInput, CHudManager
// and CameraManager. CameraManager::processTouchRelease 0x333095: a release within 499 ms is a tap; tappedTarget 0x332f95
// gives getClickedTarget 0x332cf5 the ray of the touched point, and that takes list 0's objects that are shown, on the
// screen, alive and have +4 bit 2. The hit becomes the Player's target (0x333194); the same one again (0x333188) or
// nothing (0x3331f8) lets the target go, and a second tap within the time of a double tap too.
void tapToLock(Application &app, RetailWorldSession &session, const std::function<void()> &frame) {
    ApplicationPlayInput input({session, app.touch, app.hud, app.camera, app.menuRuntime, app.stateMachine,
                                [] { return std::array<std::int32_t, 2>{480, 320}; }});
    const auto &player = session.player();
    bool locked = false; // by a tap; PlayerTest::Update lets a target that is hidden or dead go in the same frame
    const auto step = [&] {
        input.beforeHud(33.0);
        session.hud().update(33.0);
        input.afterHud();
        locked = locked || player->targetLocked;
        frame();
    };
    // The Player steps in front of a man on the street, as a player walks up to somebody.
    RetailNpc *man = nullptr;
    const auto standBefore = [&] {
        const auto at = man->getPosition(), front = man->getFront();
        player->setPosition({at[0] + 200 * front[0], at[1] + 200 * front[1], at[2]});
        player->turnToward(RetailActorHeadingPoint{at[0], at[1], at[2]});
        player->sceneNode()->root().updateAbsolutePosition(true);
        for (int i = 0; i < 10; ++i)
            step();
    };
    // The screen point whose ray passes nearest to `at`, by the ray of the original (tests/retail_visibility.cpp).
    const auto pointOf = [&](const std::array<float, 3> &at) {
        std::array<short, 2> best{-1, -1};
        float least = 0.f;
        for (short y = 40; y < 280; y += 4)
            for (short x = 40; x < 440; x += 4) {
                const auto ray = retailVisibilityRayFromScreen(*session.boundary().cameraViewFrustum(), x, y, 480, 320);
                float length = 0, dot = 0, off = 0;
                for (int i = 0; i < 3; ++i) {
                    length += (ray[1][i] - ray[0][i]) * (ray[1][i] - ray[0][i]);
                    dot += (ray[1][i] - ray[0][i]) * (at[i] - ray[0][i]);
                }
                for (int i = 0; i < 3; ++i)
                    off += std::pow(at[i] - ray[0][i] - (ray[1][i] - ray[0][i]) * dot / length, 2.f);
                if (dot > 0 && (best[0] < 0 || off < least))
                    best = {x, y}, least = off;
            }
        return best[0] >= 0 && least < 50.f * 50.f ? std::optional(best) : std::nullopt;
    };
    const auto touch = [&](const std::array<short, 2> &at, int frames) {
        require(app.touch.fingerBegan(77, Point2D<short>(at[0], at[1])), "OG-746: the finger landed");
        for (int i = 0; i < frames; ++i)
            step();
        app.touch.fingerEnded(77);
        step();
        step();
    };
    const auto onMan = [&](int frames) {
        const auto at = pointOf(man->getPosition());
        require(at.has_value(), "OG-746: the man left the screen");
        touch(*at, frames);
    };
    const auto pause = [&] {
        for (int i = 0; i < 16; ++i) // no double tap
            step();
    };
    // The cinematic ended without its script's CamDefault.
    app.camera.enterMode(session.host().playerCameraHost(), 0, retailPlayerCameraObject, 0.f, 0);
    std::vector<std::weak_ptr<RetailLevelObject>> men;
    for (auto *entry = session.loader().manager()->lists().first(0); entry; entry = entry->next())
        if (auto *npc = dynamic_cast<RetailNpc *>(entry); npc && !(npc->flags() & 4u))
            men.push_back(npc->weak_from_this());
    for (const auto &each : men) {
        man = dynamic_cast<RetailNpc *>(each.lock().get());
        if (!man || !man->enabled() || !man->sceneNode() || man->isDead() || man->getVehicle())
            continue;
        standBefore();
        if (!each.expired() && man->sceneNode() && pointOf(man->getPosition()))
            break;
        man = nullptr;
    }
    require(man != nullptr, "OG-746: a man on the street");
    require(app.camera.mode == 0 && app.camera.target == retailPlayerCameraObject && !player->targetLocked,
            "OG-746: the follow camera, and nobody locked");
    onMan(2);
    require(!player->targetLocked, "OG-746: a tap locked a man without +4 bit 2");
    man->tagForKill(true);
    require((man->flags() & 4u) != 0, "OG-746: NPC::tagForKill 0x2fd661 sets +4 bit 2");
    standBefore();
    pause();
    onMan(20); // 660 ms
    require(!player->targetLocked, "OG-746: a drag locked the man under it");
    pause();
    onMan(2);
    require(player->targetLocked && app.camera.mode == 1, "OG-746: a tap did not lock the man, or the lock camera did not start");
    pause();
    onMan(2);
    require(!player->targetLocked && app.camera.mode == 0, "OG-746: a tap on the locked man did not let him go");
    pause();
    onMan(2);
    require(player->targetLocked, "OG-746: a tap did not lock the man again");
    pause();
    touch({240, 45}, 2); // the sky
    require(!player->targetLocked, "OG-746: a tap on nothing did not let the man go");
    pause();
    // Two taps within 499 ms. In mode 0 or 1 the second one lets the target go (0x333142); in the car's mode 2 a tap gives
    // Lock the man (0x3331ea) and a double tap takes him away (0x33319c), and the Player's own target is not touched.
    onMan(2);
    onMan(2);
    require(!player->targetLocked && app.camera.mode == 0, "OG-746: a double tap did not let the man go");
    pause();
    const auto locksMan = [&] { return session.lock().targets(*man); };
    app.camera.mode = 2;
    onMan(2);
    require(locksMan() && !player->targetLocked, "OG-746: a tap in the car's camera mode is Lock::setTarget only");
    onMan(2);
    require(!locksMan() && !player->targetLocked, "OG-746: a double tap in the car's camera mode clears Lock's target");
    app.camera.mode = 0;
    pause();
    // getClickedTarget 0x332d56..0x332d78: neither a man whose scene is hidden nor a dead one is hit.
    const auto at = pointOf(man->getPosition());
    require(at.has_value(), "OG-746: the man is on the screen");
    man->sceneNode()->root().setVisible(false);
    locked = false;
    touch(*at, 1);
    require(!locked && !player->targetLocked && !man->sceneNode()->root().locallyVisible(), "OG-746: a tap locked a hidden man");
    man->sceneNode()->root().setVisible(true);
    pause();
    touch(*at, 1);
    require(player->targetLocked && player->target().refersTo(*man), "OG-746: the same tap did not lock him when he is shown");
    pause();
    player->setPlayerTarget(nullptr, true);
    pause();
    man->movementState().movementFlags |= 0x4000u; // Character::isDead 0x2f1f1d reads the two bits 0x6000
    locked = false;
    onMan(1);
    require(!locked && !player->targetLocked, "OG-746: a tap locked a dead man");
    man->movementState().movementFlags &= ~0x4000u;
    pause();
    onMan(1);
    require(player->targetLocked && player->target().refersTo(*man), "OG-746: the same tap did not lock him alive");
    pause();
    player->setPlayerTarget(nullptr, true);
    man->tagForKill(false);
    man->storeFlags4(man->flags() & ~4u);
    // tappedTarget 0x33303c, 0x33307a: people first, then everything else, so a car is hit where no man is.
    const auto home = player->getPosition();
    RetailVehicle *car = nullptr;
    for (auto *entry = session.loader().manager()->lists().first(0); entry && !player->targetLocked; entry = entry->next()) {
        car = dynamic_cast<RetailVehicle *>(entry);
        if (!car || !car->enabled() || !car->sceneNode() || car->isDead() || !(car->flags() & 4u))
            continue;
        const auto to = car->getPosition();
        player->setPosition({to[0] - 500, to[1], to[2]});
        player->turnToward(RetailActorHeadingPoint{to[0], to[1], to[2]});
        player->sceneNode()->root().updateAbsolutePosition(true);
        app.camera.enterMode(session.host().playerCameraHost(), 0, retailPlayerCameraObject, 0.f, 0); // behind him at once
        for (int i = 0; i < 20; ++i)
            step();
        const auto point = pointOf(car->getPosition());
        if (point)
            touch(*point, 2);
    }
    require(player->targetLocked && player->target().refersTo(*car), "OG-746: a tap did not lock a car");
    player->setPlayerTarget(nullptr, true);
    player->setPosition(home);
    player->sceneNode()->root().updateAbsolutePosition(true);
    app.camera.enterMode(session.host().playerCameraHost(), 0, retailPlayerCameraObject, 0.f, 0);
    pause();
    std::cout << "OG-746: a tap locks, the next one or a tap on nothing releases, a drag or a man without bit 2 does nothing\n";
}

// OG-746: with the steering of the accelerometer, a push of the left stick is a reading that CDrivingControlHandler::onEvent
// 0x32da91 turns into full steering to the same side, in both landscape orientations (0x32dbc0 negates it in the second).
void tiltSteersTheCar(Application &app, RetailWorldSession &session, RetailVehicle &car) {
    ApplicationPlayInput input({session, app.touch, app.hud, app.camera, app.menuRuntime, app.stateMachine,
                                [] { return std::array<std::int32_t, 2>{480, 320}; }});
    auto &controls = session.host().controlManager();
    require(controls.active() == RetailControlHandlerKind::driving, "OG-746: the seated Player has the driving handler");
    const bool accelerometer = std::exchange(controls.driving().accelerometer, true);
    const auto orientation = controls.host.orientation();
    const auto before = car.state().scriptedControls;
    for (const std::int32_t landscape : {0, 1}) {
        app.orientation.setCurrentOrientation(landscape);
        require(controls.host.orientation() == landscape, "OG-746: the orientation is set");
        for (const float side : {1.f, -1.f}) {
            XINPUT_GAMEPAD pad{};
            pad.sThumbLX = SHORT(side * 32767.f);
            app.touch.updateGamepad(pad);
            car.setScriptedControls(0.f, 0.f, 0.f);
            input.beforeHud(33.0);
            session.host().events().update(33.0);
            require(std::fabs(car.state().scriptedControls[2] - side) < 1e-5f,
                    "OG-746: the stick steers to its own side: " + std::to_string(car.state().scriptedControls[2]));
        }
    }
    app.touch.updateGamepad({});
    app.orientation.setCurrentOrientation(orientation);
    app.camera.updateUpVector(0.f);
    controls.driving().accelerometer = accelerometer;
    car.setScriptedControls(before[0], before[1], before[2]);
}

void retailStealOccupiedCar(const std::filesystem::path &directory) {
    std::vector<unsigned> played;
    auto app = std::make_unique<Application>(directory, std::make_unique<RecordingMedia>(played));
    app->audio.attachRadio(loadRetailRadio(app->files), app->randomizer);
    auto owners = app->owners();
    owners.diagnosticDrawAllWindowWidth = 854; // OG-651: drawAll sorts its lists, as at the retail width
    auto session = std::make_unique<RetailWorldSession>(owners);
    app->session = session.get();
    app->hosts.bind(*session);
    session->enterLoading();
    og486LoadSession(*app, *session);
    auto &manager = *session->loader().manager();
    auto *player = session->player().get();
    // The application's owners this rig keeps strict elsewhere (ApplicationWorld::PlayerCombat / HudControls and its
    // ScriptManager binding).
    RetailWorldPlayerCombat combat(RetailWorldPlayerCombatOwners{session->characterCombat(), session->characterGlobals(),
                                                                 session->combatGlobals(), *session->playerFrame(),
                                                                 session->npcHost(), *session->playerScript()});
    app->hosts.combat.production = &combat;
    auto &events = session->host().events();
    RetailAnalogStick stick(app->hudSprites, 0, 1, app->touch, events);
    RetailWheel wheel(app->hudSprites, 115, app->touch, events);
    RetailSlideControl slide80(app->hudSprites, 100, 101, RetailSlideControl::vertical, app->touch, events);
    RetailSlideControl slide84(app->hudSprites, 102, 103, RetailSlideControl::horizontal, app->touch, events);
    RetailWorldHudControlBinding controls(stick, wheel, slide80, slide84, session->host().controlManager().driving());
    app->hosts.hudControls.production = &controls;
    RetailWorldScriptManagerInstanceBinding scriptManager(session->host().scriptManagerInstance(),
                                                          session->scriptManagerHost(), session->missionManagerHost());
    session->bindScriptManager(&scriptManager);

    // OG-663: collada::CParticleSystemSceneNode::render 0x2ab179's records (setTransform(WORLD, identity),
    // setMaterial, drawVertexPrimitiveList of 4N vertices and 6N indices).
    std::size_t particleDraws = 0;
    // Those of them that hang in the burning car, and those of the explosion's own scene.
    const RetailActorSceneNode *burningScene = nullptr;
    std::size_t fireDraws = 0, explosionDraws = 0;
    // OG-651: the last drawAll's trail draws by trail manager index, checked against the trails and the call order.
    std::map<std::size_t, RetailVideoDriverVertexDraw> trailDraws;
    std::vector<RetailVideoDriverMeshDraw> lastMeshDraws;
    std::vector<RetailVideoDriverVertexDraw> lastVertexDraws;
    std::vector<RetailVideoDriverBatchDraw> lastBatchDraws;
    DrawnFog fog;
    std::set<const RetailActorSceneNode *> beforeTrails, afterTrails; // the transparent actor nodes of that drawAll
    const auto checkTrails = [&] {
        auto &boundary = session->boundary();
        const auto &trails = *session->host().trailManager();
        lastVertexDraws = boundary.takeVertexDraws();
        const auto &vertexDraws = lastVertexDraws;
        const auto calls = boundary.takeDriverCalls();
        trailDraws.clear();
        beforeTrails.clear();
        afterTrails.clear();
        std::size_t listed = 0, registered = 0;
        for (const auto &entry : session->visibilityPass()->frame().renderables)
            if (entry && session->visibilityHost().nodeClass(*entry) == RetailWorldVisibilityHost::NodeClass::trail)
                listed += session->visibilityHost().trailNode(*entry)->trail->visible();
        std::set<const RetailActorSceneNode *> transparentOnly;
        for (const auto &r : boundary.registrations())
            if (r.actor && r.pass == 6)
                transparentOnly.insert(r.actor);
        for (const auto &r : boundary.registrations())
            if (r.actor && r.pass != 6)
                transparentOnly.erase(r.actor);
        for (const auto &r : boundary.registrations())
            if (r.node == RetailWorldSessionBoundary::RenderNode::trail) {
                ++registered;
                require(r.pass == 6 && !r.data && !r.material && r.accepted == 1, "OG-651: a trail's registration");
            }
        std::size_t lastSolid = 0, firstTrail = calls.size();
        for (std::size_t c = 0; c < calls.size(); ++c) {
            const auto &call = calls[c];
            // A transparent batch of the city is sorted among the trails by its distance.
            if (call.kind == RetailVideoDriverCall::Kind::batchDraw &&
                !retailBatchRendererTransparent(lastBatchDraws.at(call.index).material.type))
                lastSolid = c;
            if (call.kind == RetailVideoDriverCall::Kind::meshDraw) {
                const auto *actor = lastMeshDraws.at(call.index).actor;
                if (transparentOnly.count(actor))
                    (firstTrail == calls.size() ? beforeTrails : afterTrails).insert(actor);
            }
            if (call.kind != RetailVideoDriverCall::Kind::vertexDraw)
                continue;
            const auto &draw = vertexDraws.at(call.index);
            if (draw.source != RetailVideoDriverVertexDraw::Source::trail)
                continue;
            firstTrail = std::min(firstTrail, c);
            std::size_t found = trails.size();
            for (std::size_t t = 0; t < trails.size(); ++t) {
                const auto &trail = trails.trail(t);
                bool same = trail.visible() && !trailDraws.count(t) && draw.indices.size() == trail.indexCount() &&
                            draw.primitiveCount * 3 == trail.indexCount() &&
                            draw.vertices.size() == trail.vertices().size() &&
                            std::equal(draw.indices.begin(), draw.indices.end(), trail.indices().begin());
                for (std::size_t i = 0; same && i < draw.vertices.size(); ++i)
                    same = draw.vertices[i].position == trail.vertices()[i].position &&
                           draw.vertices[i].color == trail.vertices()[i].color &&
                           draw.vertices[i].texture == trail.vertices()[i].uv;
                if (same)
                    found = t;
            }
            const auto *texture = boundary.driver().textures.texture(draw.material.textures[0]);
            require(found < trails.size() && draw.world == retailSceneIdentity && draw.material.type == 25 &&
                        draw.material.state.flags == 0x285u && texture && texture->name == "trail.tga",
                    "OG-651: a trail draw is one visible trail's mesh with trail.tga's SMaterial");
            trailDraws.emplace(found, draw);
        }
        require(registered == listed && trailDraws.size() == listed && lastSolid < firstTrail,
                "OG-651: each listed visible trail registers and draws once, after the city's solid batches: " +
                    std::to_string(listed) + " listed, " + std::to_string(registered) + " registered, " +
                    std::to_string(trailDraws.size()) + " drawn");
    };
    const auto frame = [&] {
        // The first wanted star's tutorial (GSBlockingTutorial) waits for a press; this stands in for it.
        if (session->blockingTutorialState())
            app->stateMachine.popState();
        session->virtualTimer().tick();
        events.update(33.0);
        session->update(33.0);
        app->menu.update();
        session->boundary().updateScene(-123456.0f, false, session->virtualTimer());
        if (app->drawAll) {
            // The records and the call order below are this drawAll's alone.
            (void)session->boundary().takeDriverCalls();
            (void)session->boundary().takeBatchDraws();
            (void)session->boundary().takeVertexDraws();
            (void)session->boundary().takeMeshDraws();
            session->boundary().sceneManager().drawAll(session->boundary().sceneDrawAllHost());
            lastBatchDraws = session->boundary().takeBatchDraws();
            lastMeshDraws = session->boundary().takeMeshDraws();
            checkTrails();
            fog.frame(*session, lastBatchDraws, lastVertexDraws, lastMeshDraws);
            for (const auto &draw : lastMeshDraws) {
                if (draw.source != RetailVideoDriverMeshDraw::Source::actorParticles)
                    continue;
                ++particleDraws;
                bool inCar = false, inExplosion = false;
                for (const auto *node = draw.actor; node; node = node->parent()) {
                    inCar = inCar || node == burningScene;
                    inExplosion = inExplosion || node->name() == "p_explosion_max";
                }
                fireDraws += inCar;
                explosionDraws += inExplosion;
                require(draw.actor && draw.actor->particleSystem() && draw.actorMaterial && !draw.mesh &&
                            draw.world == retailSceneIdentity && !draw.particleVertices.empty() &&
                            draw.particleVertices.size() ==
                                draw.actor->particleSystem()->system().particles().size() * 4 &&
                            draw.particleIndices.size() * 4 == draw.particleVertices.size() * 6,
                        "OG-663: a particle node's draw record");
            }
        }
        app->clock.now += 33;
    };
    // The opening scripts run inside their cinematic, which moves the Player to the street and spawns the traffic; then
    // ScriptManager::setState 0x33f1ed (6, then 0) ends it, so the Player can act.
    Og670Seen seen;
    for (int i = 0; i < 1500; ++i) {
        frame();
        og670WholeObjects(*session, seen);
    }
    require(session->host().inCinematic(), "OG-649: the opening cinematic runs");
    require(seen.traffic && seen.parked && seen.characters,
            "OG-670: the opening showed traffic cars, parked cars and Characters");
    std::cout << "OG-670: object-frames with body and shadow listed: " << seen.traffic << " traffic cars, " << seen.parked
              << " parked cars, " << seen.characters << " Characters (" << seen.others << " other objects)\n";
    session->scriptManagerHost().setManagerState(6);
    session->scriptManagerHost().setManagerState(0);
    const auto occupied = [&](RetailVehicle &v) {
        return !v.name() && (v.vehicleFlags() & 0x800u) && v.sceneNode() && v.body() && !v.driverObject() &&
               !v.hasBeenStolen();
    };
    // Puts the Player beside the `left` door of the nearest traffic car whose driver is not spawned yet, as a walking
    // player reaches it, and runs until GS3DStuff::checkVehicleProximity stores a car at +312 and the enter press
    // (COnFootControlHandler::handleEnterCarPressed) brings the Player to its door. A moving car can leave first.
    const auto reachDoor = [&](bool left) -> RetailVehicle * {
        for (int attempt = 0; attempt < 40; ++attempt) {
            for (int i = 0; attempt && i < 100; ++i)
                frame();
            RetailVehicle *car = nullptr;
            float best = 0.f;
            const auto p = player->getPosition();
            for (auto *e = manager.lists().first(0); e; e = e->next())
                if (auto *v = dynamic_cast<RetailVehicle *>(e); v && occupied(*v)) {
                    const auto q = v->getPosition();
                    const float distance = std::hypot(q[0] - p[0], q[1] - p[1]);
                    if (!car || distance < best)
                        car = v, best = distance;
                }
            if (!car)
                continue;
            const auto door = (left ? car->pooledScene().leftDoor : car->pooledScene().rightDoor)->absolute();
            const auto right = car->getRight();
            const float side = left ? 75.f : -75.f;
            player->setPosition({door[12] + side * right[0], door[13] + side * right[1], door[14] + side * right[2]});
            frame();
            if (!player->objectWords().holds(player->scriptState().nearVehicle, car))
                continue;
            player->initDriving(true);
            for (int i = 0; i < 900 && player->scriptState().moveToTarget; ++i)
                frame();
            if (player->carState().carState && player->objectWords().holds(player->carState().nearVehicle(), car) &&
                (player->carState().door == RetailPlayerDoor::left) == left)
                return car;
        }
        return nullptr;
    };
    for (const bool left : {true, false}) {
        const std::string label = std::string("OG-649 ") + (left ? "left" : "right") + " door: ";
        auto *car = reachDoor(left);
        require(car != nullptr, label + "the Player reached the door of a traffic car");
        std::vector<int> states{player->carState().carState};
        RetailNpc *driver = nullptr;
        std::set<int> driverClips;
        played.clear();
        bool seatChecked = false;
        for (int i = 0; i < 1800 && !(player->flags240() & 0x400u); ++i) {
            frame();
            const int state = player->carState().carState;
            require(!session->host().inCinematic(), label + "no cinematic interrupts the theft");
            if (state && (states.empty() || states.back() != state))
                states.push_back(state);
            if (!driver && car->driverObject()) {
                driver = dynamic_cast<RetailNpc *>(const_cast<RetailLevelObject *>(car->driverObject()));
                require(driver != nullptr, label + "initializeDriver stored an NPC at +696");
                const auto &body = *driver->characterPhysics()->actor().body();
                const auto seat = retailCharacterSeatPosition(
                    true, car->isLowVehicle(),
                    {car->pooledScene().leftDoor->absolute()[12], car->pooledScene().leftDoor->absolute()[13],
                     car->pooledScene().leftDoor->absolute()[14]},
                    car->getRight(), car->getFront());
                seatChecked = std::abs(body.GetPosition().x - seat[0] / 100.f) < 0.05f &&
                              std::abs(body.GetPosition().y - seat[1] / 100.f) < 0.05f && (driver->flags() & 2u) &&
                              driver->objectList() == &manager.lists().getObjectList(0);
            }
            if (driver)
                driverClips.insert(driver->currentAnimationId());
        }
        require(seatChecked, label + "the spawned driver sits at the left door's seat, shown and in list 0");
        // openingDoor 2, pullDriver 12, then left: throwingDriver 13, enter 3, entering 4, entered 5; right: enter 3,
        // entering 4, throwingDriver 13 (the eject after the enter clip), entered 5.
        std::string ran;
        for (const int state : states)
            ran += " " + std::to_string(state);
        require(states == (left ? std::vector<int>{2, 12, 13, 3, 4, 5} : std::vector<int>{2, 12, 3, 4, 13, 5}),
                label + "metatype " + std::to_string(car->cachedMetatype()) + " driver clip " +
                    std::to_string(driver ? driver->currentAnimationId() : -1) + " player clip " +
                    std::to_string(player->currentAnimationId()) + " flags " + std::to_string(player->flags240()) +
                    ": updateCarInteraction ran the states of a car with a driver:" + ran);
        require((player->flags240() & 0x400u) && car->driverObject() == static_cast<RetailLevelObject *>(player) &&
                    car->hasBeenStolen(),
                label + "the Player is seated, is +696, and the car is stolen");
        // PlayerTest::setVehicle 0x301f4c gave the car spawn type 11; it is drawn whole all the same.
        require(car->getSpawnType() == 11, label + "OG-670: the car the Player drives has spawn type 11");
        const auto parkedBefore = seen.parked;
        og670WholeObjects(*session, seen);
        require(seen.parked > parkedBefore, label + "OG-670: the car the Player drives is drawn with its body and shadow");
        // The driver's complaint (PlayerTest::playDriverSound: 89, 81 or 70).
        require(std::count_if(played.begin(), played.end(), [](unsigned id) { return id == 89 || id == 81 || id == 70; }) == 1,
                label + "one of the three driver sounds played");
        for (int i = 0; i < 200; ++i) {
            frame();
            driverClips.insert(driver->currentAnimationId());
        }
        require(driverClips.count(164) && !driver->getVehicle() && !driver->isDead(),
                label + "Character::hijacked played clip 164 and cleared the driver's +188");
        require(driver->currentAnimationId() != 164, label + "the driver got up");
        if (left) {
            // OG-663: killed, the driver (spawnNPCInVehicle 0x316331: never cleaned) lies for 5 s, fades for 3 s and
            // despawns (NPC::Update 0x3007f4), like the street's NPCs.
            require(!driver->name() && driver->cleanTimerValue() == -5000, label + "the driver's +420 is -5000");
            const std::weak_ptr<RetailLevelObject> held = driver->weak_from_this();
            const auto gone = [&] { return held.expired() || !driver->sceneNode(); };
            driver->applyDamage(100000, player, true);
            int down = 0, lying = 0;
            for (int i = 0; i < 600 && !gone(); ++i) {
                frame();
                if (!gone() && driver->isDead() && driver->isDown()) {
                    ++down;
                    lying += driver->cleanTimerValue() < 0;
                }
            }
            // 33 ms frames: +420 reaches 0 in the 152nd and the alpha 0 in the 243rd (-5000 + 243 * 33 = 3019).
            require(gone() && lying == 151 && down >= 240 && down <= 243,
                    label + "the dead driver lay for 5 s and faded for 3 s before its despawn: " + std::to_string(lying) +
                        " and " + std::to_string(down) + " frames");
        }
        if (left)
            tiltSteersTheCar(*app, *session, *car);
        // Out again: CDrivingControlHandler's exit press. (retailSeatedTeardown, OG-661, ends the session
        // with the Player in a car.)
        // OG-680: PlayerTest::stopDriving 0x304701 puts the Player in the seat before updateCarInteraction's enterMode(0,
        // player, 0.3): FollowCamera::init reads the seat, not the place where the Player got in. The camera stays at the
        // car, follows without a jump and ends at the Player.
        const auto flat = [](const auto &a, const auto &b) { return std::hypot(a[0] - b[0], a[1] - b[1]); };
        const auto exitCamera = [&]() -> const RetailCameraManager & { return app->camera; };
        const auto carAt = car->getPosition();
        const bool exitLeft = !left; // both doors are tried: in on one side, out on the other
        const auto *exitDoor = exitLeft ? car->pooledScene().leftDoor : car->pooledScene().rightDoor;
        require(exitDoor && exitCamera().mode == 2, label + "OG-680: the seated Player has the vehicle camera");
        // Vehicle::getNearestDoorDummy 0x30b22d: whoever stands at a door is given that door.
        for (const auto *each : {car->pooledScene().leftDoor, car->pooledScene().rightDoor}) {
            const auto &place = each->absolute();
            require(session->npcVehicles().npcVehicle(*car)->nearestDoorDummy({place[12], place[13], place[14]}) == each,
                    label + "OG-746: the nearest door is the one on the other side");
        }
        const auto &door = exitDoor->absolute();
        const auto seat = retailCharacterSeatPosition(exitLeft, car->isLowVehicle(), {door[12], door[13], door[14]},
                                                      car->getRight(), car->getFront());
        player->stopDriving(RetailPlayerCarState::exitDoor, exitLeft);
        std::optional<RetailCameraVector> followTarget;
        auto lookAt = exitCamera().node.target;
        float exitJump = 0, exitReach = 0;
        const auto watchExit = [&] {
            const auto &camera = exitCamera();
            if (camera.mode == 0 && !followTarget) followTarget = camera.targetTransition.end;
            exitJump = std::max(exitJump, flat(camera.node.target, lookAt));
            exitReach = std::max(exitReach, flat(camera.node.position, carAt));
            lookAt = camera.node.target;
        };
        watchExit();
        for (int i = 0; i < 600 && (player->carState().carState || (player->flags240() & 0x400u)); ++i) {
            frame();
            watchExit();
        }
        std::cout << label << "OG-680: exit camera's first follow target "
                  << (followTarget ? flat(*followTarget, seat) : -1.f) << " cm from the seat, at most " << exitJump
                  << " cm per frame, at most " << exitReach << " cm from the car\n";
        require(followTarget && flat(*followTarget, seat) < 1, label + "OG-680: the exit's follow camera looks at the seat");
        require(exitJump < 60 && exitReach < 1500, label + "OG-680: the exit camera jumps or leaves the car");
        // The clip's root motion carried the Player out of the seat, and the camera with it.
        const auto stood = player->getPosition();
        std::cout << label << "OG-680: out of the seat by " << flat(stood, seat) << " cm, the camera looks "
                  << flat(exitCamera().node.target, stood) << " cm beside the Player\n";
        require(flat(stood, seat) > 50 && flat(exitCamera().node.target, stood) < 1,
                label + "OG-680: the exit camera does not follow the Player out of the seat");
        require(!player->carState().carState && !player->carState().vehicle && !car->driverObject(),
                label + "the Player left the car");
        std::cout << label << "metatype " << static_cast<int>(car->cachedMetatype()) << " stolen, driver " << driver->metatype()
                  << " thrown out and up again\n";
    }
    // OG-651: two level cars brake hard from speed in front of the camera: Vehicle::UpdateCarTireTrails 0x309601 marks the
    // road under both rear wheels of each, which is every trail the manager has.
    const auto &trailManager = *session->host().trailManager();
    const auto trailOf = [&](const RetailTrail *trail) { return std::size_t(trailManager.index(trail)); };
    const auto marked = og661Cars(*session, 2);
    const auto &cameraNode = app->camera.node;
    const float ahead = std::atan2(cameraNode.target[1] - cameraNode.position[1], cameraNode.target[0] - cameraNode.position[0]);
    const auto stand = player->getPosition();
    for (std::size_t k = 0; k < 2; ++k) {
        const float side = k ? 200.f : -200.f;
        marked[k]->setPosition({stand[0] + 300.f * std::cos(ahead) - side * std::sin(ahead),
                                stand[1] + 300.f * std::sin(ahead) + side * std::cos(ahead), stand[2]});
    }
    const auto brakeHard = [&](const std::vector<RetailVehicle *> &cars) {
        for (int i = 0; i < 20; ++i) {
            for (auto *car : cars) {
                const auto front = car->getFront();
                const float speed = 6.f - 0.2f * float(i);
                for (auto *body : {car->body(), car->frontWheelBody(), car->rearWheelBody()}) {
                    body->WakeUp();
                    body->SetLinearVelocity({front[0] * speed, front[1] * speed});
                }
                car->brake(1.f);
            }
            frame();
        }
    };
    brakeHard(marked);
    for (auto *car : marked) {
        const auto &own = car->tireTrails();
        require(!own[0] && !own[1] && own[2] && own[3] && trailDraws.count(trailOf(own[2])) &&
                    trailDraws.count(trailOf(own[3])),
                "OG-651: a braking car's two rear trails are drawn, and its front wheels have none");
    }
    require(trailDraws.size() == 4, "OG-651: all four trails of the manager are drawn at once");
    // STransparentNodeEntry::operator< 0x29f005: the higher layer first (Vehicle::Load gives the car's shadow mesh layer 1),
    // then the farther entry. A trail is layer 0 at the root's origin, far beyond every car here.
    const auto layered = [](const RetailActorSceneNode *node) { return node->renderingLayer() > 0; };
    for (auto *car : marked)
        require(std::any_of(beforeTrails.begin(), beforeTrails.end(), [&](const RetailActorSceneNode *node) {
                    while (node && node != car->pooledScene().shadow)
                        node = node->parent();
                    return node != nullptr;
                }), "OG-651: the car's shadow is drawn before the trails");
    require(std::all_of(beforeTrails.begin(), beforeTrails.end(), layered) &&
                std::none_of(afterTrails.begin(), afterTrails.end(), layered),
            "OG-651: only layer-1 transparent actor nodes are drawn before the trails, and none after them");
    // ~Vehicle's FreeTrail 0x349051 of a car destroyed while its trails fade: the slots are free, the trails go on fading
    // in the manager, and GS3DStuff::updateVisibility, which lists trails through their car, lists them no more.
    const std::array<std::size_t, 2> freed{trailOf(marked[0]->tireTrails()[2]), trailOf(marked[0]->tireTrails()[3])};
    const std::array<std::size_t, 2> kept{trailOf(marked[1]->tireTrails()[2]), trailOf(marked[1]->tireTrails()[3])};
    const auto life = trailManager.trail(freed[0]).headLife();
    const std::weak_ptr<RetailLevelObject> second = marked[1]->weak_from_this();
    manager.lists().removeAndDestroy(marked[0]);
    for (int i = 0; i < 10; ++i)
        frame();
    for (const auto t : freed)
        require(!trailManager.used(t) && trailManager.trail(t).visible() && !trailDraws.count(t),
                "OG-651: a destroyed car's trail is free, still fading and no longer drawn");
    require(trailManager.trail(freed[0]).headLife() == life - 10, "OG-651: the freed trail lost ten frames of life");
    for (const auto t : kept)
        require(trailManager.used(t) && trailManager.trail(t).visible() && trailDraws.count(t),
                "OG-651: the other car's trails are still drawn");
    std::cout << "OG-651: trails drawn under two braking cars; one car destroyed while its trails fade\n";
    tapToLock(*app, *session, frame);
    // OG-663: a traffic car beside the Player burns for 5 s and explodes: its emitters in the camera's view are drawn.
    // The nearest one can leave the street at once (its spawner takes it back), so it has to be there still after five frames.
    RetailVehicle *victim = nullptr;
    std::set<const void *> gone;
    const auto listed = [&](const RetailVehicle *car) {
        for (auto *e = manager.lists().first(0); e; e = e->next())
            if (auto *v = dynamic_cast<RetailVehicle *>(e); v && v == car)
                return v->enabled() && !v->isDead() && !v->name() && v->sceneNode() && v->body();
        return false;
    };
    while (!victim) {
        float nearest = 0.f;
        const auto at = player->getPosition();
        for (auto *e = manager.lists().first(0); e; e = e->next())
            if (auto *v = dynamic_cast<RetailVehicle *>(e); v && !gone.count(v) && listed(v)) {
                const auto q = v->getPosition();
                const float distance = std::hypot(q[0] - at[0], q[1] - at[1]);
                if (!victim || distance < nearest)
                    victim = v, nearest = distance;
            }
        require(victim != nullptr, "OG-663: a traffic car near the Player");
        for (int i = 0; victim && i < 5; ++i) {
            // The Player and his camera look at it from 600 cm.
            const auto burning = victim->getPosition();
            player->setPosition({burning[0] - 600, burning[1], burning[2]});
            player->turnToward(RetailActorHeadingPoint{burning[0], burning[1], burning[2]});
            player->sceneNode()->root().updateAbsolutePosition(true);
            app->camera.enterMode(session->host().playerCameraHost(), 0, retailPlayerCameraObject, 0.f, 0);
            frame();
            if (!listed(victim))
                gone.insert(std::exchange(victim, nullptr));
        }
    }
    particleDraws = fireDraws = explosionDraws = 0;
    burningScene = &victim->sceneNode()->root();
    victim->applyDamage(100000);
    for (int i = 0; i < 200; ++i)
        frame();
    burningScene = nullptr;
    std::cout << "OG-663: " << fireDraws << " draws in the burning car, " << explosionDraws << " of the explosion\n";
    require(fireDraws > 0, "OG-663: the burning car's particle nodes were drawn");
    require(explosionDraws > 0, "OG-663: the explosion's particle nodes were drawn");
    std::cout << "OG-663: " << particleDraws << " particle draws in the 200 frames of a car's 5 s fire and its explosion\n";
    og670UsedCarCategory(*session, manager);
    for (const auto &[kind, count] : fog.seen)
        std::cout << "OG-746 fog: " << count << ' ' << kind << '\n';
    for (const char *kind : {"city batch", "city billboard", "sky box", "sun glow", "trail", "Player", "Player's shadow", "Character",
                             "Character's shadow", "Vehicle", "pooled Vehicle's shadow", "hidden or drawn Vehicle's smoke", "hidden or drawn Vehicle's fire",
                             "explosion", "lock sign", "hidden or drawn Vehicle's light", "hidden or drawn Vehicle's siren"})
        require(fog.seen[kind] != 0, std::string("OG-746: no frame of the drive drew: ") + kind);
    require(fog.seen["Vehicle's fire"] + fog.seen["Vehicle's fire of a scene grabbed again"] != 0, "OG-746: the car's fire was drawn");
    // The session ends with trails still fading: ~GS3DStuff's vehicles free them and the manager goes with the session.
    // The second car lays them anew, however long the checks above took.
    require(!second.expired() && marked[1]->sceneNode() && marked[1]->body(), "OG-651: the second car is still there");
    brakeHard({marked[1]});
    const auto fading = [&] {
        std::size_t count = 0;
        for (std::size_t t = 0; t < trailManager.size(); ++t)
            count += trailManager.trail(t).visible() && trailManager.trail(t).headLife() > 500;
        return count;
    };
    require(fading() >= 2, "OG-651: the braking car's two trails are fresh");
    fog.grabbedAgain(*session);
    require(fading() >= 2, "OG-651: two trails are live at the session's teardown");
    session.reset();
    app->session = nullptr;
}
} // namespace

// OG-701: the OPENGANGSTAR_CONTROL_WATCH counters.
static void controlWatchChecks() {
    using Watch = RetailWorldSession::ControlWatch;
    const auto run = [](Watch &watch, const Watch::Frame &now, int frames) {
        std::vector<std::string> said;
        for (int i = 0; i < frames; ++i)
            if (auto line = watch.frame(now); !line.empty())
                said.push_back(line);
        return said;
    };
    const auto check = [](bool value, const char *what) {
        if (!value)
            throw std::runtime_error(std::string("OG-701 control watch: ") + what);
    };
    Watch::Frame locked, dead, car, busy, free;
    locked.locked = true;
    dead.dead = dead.locked = true;
    car.carState = 2;
    busy.busy = busy.locked = true;
    Watch watch{100};
    check(run(watch, locked, 99).empty() && run(watch, locked, 500).size() == 1, "one line per lock, at the limit");
    Watch quiet{100};
    check(run(quiet, busy, 500).empty(), "no line while a cinematic, menu or failure is up");
    check(run(watch, busy, 500).empty() && run(watch, locked, 99).empty(), "a cinematic, menu or failure starts the count again");
    check(run(watch, free, 1).empty() && run(watch, locked, 99).empty(), "a free frame starts the count again");
    auto said = run(watch, dead, 200);
    check(said.size() == 1 && said[0].find("health 0") != std::string::npos, "health 0 without a failure");
    said = run(watch, car, 200);
    check(said.size() == 1 && said[0].find("car interaction") != std::string::npos, "a car interaction that does not end");
}

int main(int argc, char **argv) {
    // OG-341: the uncaught-exception report and the save-directory removal on every exit path.
    session_test::installTestCleanup();
    try {
        synthetic();
        controlWatchChecks();
        if (argc >= 3 && std::string(argv[1]) == "--assets") {
            retail(argv[2]);
            retailStealOccupiedCar(argv[2]);
            retailSeatedTeardown(argv[2]);
        }
        std::cout << "World session checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
