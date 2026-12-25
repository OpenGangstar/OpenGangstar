// OG-223 (K36): RetailWorldScriptPlayer, the Script VM's Player / controls / camera / weapon / faction callees
// (world_host_script_player.h). world_host_script_player_original.inc is the original ARM code run under unicorn
// (port/build/reviews/OG-223/og223_oracle.py): WaitEscape's LevelObject +0x14 ISceneNode::isVisible 0x272881,
// PlayerTest::getAmbientSound 0x300e0d, PlayerTest::addPhotoTarget 0x300f49, Factions::setFactionAsEnemy 0x2fbfcd,
// WeaponManager::getWeaponLimitedTo 0x3311d1 and CControlManager::lock 0x32d1bd / unlock 0x32d445. The test drives
// the part over a native Player (RetailPlayerObject), a native RetailWeaponManager with the ten WeaponManager::init
// weapons, a native RetailControlManager, the application RetailCameraManager with the OG-173 RetailPlayerCameraHost
// and the native Factions table, and requires the original rows. It also checks the PlayerTest words, the reach of
// stopDriving / switchContext into the native Player, the K25 forwarding of attack, PlayerTest::initDriving 0x301911 /
// finishedStopDriving 0x301df9 over the Player's CarHost, the camera identities and the explicit-throw boundaries
// (NULL Player, NULL WeaponManager, NULL object).
#include "world_host_script_player.h"

#include "bres_scene.h"
#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_character_target.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_factions.h"
#include "retail_height.h"
#include "retail_player_camera.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "world_session_strict_hosts.h"

#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_script_player_original.inc"
};

std::size_t checks = 0;
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
    ++checks;
}
template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}
bool contains(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }
std::vector<std::string> section(const std::string &name) {
    std::vector<std::string> out;
    for (const auto &l : oracle)
        if (name == l.section)
            out.emplace_back(l.line);
    require(!out.empty(), "no oracle rows for " + name);
    return out;
}
std::string join(const std::vector<std::string> &lines) {
    std::string out;
    for (const auto &l : lines)
        out += "    " + l + "\n";
    return out;
}
void compare(const std::string &name, const std::vector<std::string> &expected, const std::vector<std::string> &port) {
    if (expected != port)
        throw std::runtime_error("K36 mismatch: " + name + "\n  original:\n" + join(expected) + "  port:\n" + join(port));
    checks += port.size();
}
std::string fmt(const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}

// ---- LevelObject world (genuine owners, test-owned lock / highlight), as tests/world_host_camera.cpp.
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K36 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K36 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *who = nullptr;
    RetailCharacter *player() override { return who; }
};
struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K36 fixtures"); }
};
// A LevelObject with a highlight node at +0x14 (the record half of showHighlight(icon >= 0)).
struct Marked final : RetailLevelObject {
    using RetailLevelObject::RetailLevelObject;
    void highlightWith(RetailActorScene &node) { attachHighlight(RetailLevelObjectTables::noPool, node); }
};
std::shared_ptr<const RetailActorSceneSource> sceneFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "highlight.bdae";
    CityMaterial value;
    m.materialCatalog = {{"material", value}};
    CityMesh mesh;
    mesh.name = "body";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"symbol", {0, 1, 2}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -1, -1}, {1, 1, 1}}};
    m.meshes.push_back(mesh);
    CityNode node{};
    node.name = "body-node";
    node.parent = -1;
    node.rotation = {0, 0, 0, 1};
    node.scale = {1, 1, 1};
    node.geometry.push_back({"", "body", {{"", "", 0}}});
    node.instances.push_back({3, 0, "", "body", false});
    m.nodes.push_back(node);
    m.visualScenes.push_back({"visual", "visual", 0, 1});
    return result;
}

struct Rig;
// The Player's host and its K03 targeting world; the callees of stopDriving / switchContext are recorded.
struct PlayerHost final : StrictPlayerObjectHost, RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
    Rig *rig = nullptr;
    std::vector<std::string> log;
    std::int32_t realTime() override { return 0; }
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &owner) override;
    RetailPlayerTargetHost &targetWorld() override { return *this; }
    void notifyNpcTargeted(RetailTargetEntity &, bool, RetailTargetEntity &) override {
        throw std::logic_error("notifyNpcTargeted (not reached)");
    }
    RetailPlayerTargetCamera &camera() override { return *this; }
    void combatIdle(RetailTargetEntity &) override { log.push_back("combatIdle"); }
    RetailPlayerTargetLock &lock() override { return *this; }
    std::int32_t mode() override { return 0; }
    void enterMode(std::int32_t mode, RetailTargetEntity &, float, bool) override { log.push_back(fmt("enterMode %d", mode)); }
    void setTarget(const std::shared_ptr<RetailTargetEntity> &target) override {
        log.push_back(target ? "Lock::setTarget object" : "Lock::setTarget NULL");
    }
    // PlayerTest::stopDriving 0x304701's first callees.
    void playSound(std::int32_t sound, bool loop) override { log.push_back(fmt("playSound %d %d", sound, loop ? 1 : 0)); }
    bool areBlockingCommandsSkipped() override {
        log.push_back("areBlockingCommandsSkipped");
        return false;
    }
    void positionInVehicle(bool left) override { log.push_back(fmt("positionInVehicle %d", left ? 1 : 0)); }
    // PlayerTest::switchContext 0x301a75's first callees (the scene is the K04 part's: a stop here).
    void freezeRunningScripts(std::int32_t context) override { log.push_back(fmt("freezeRunningScripts %d", context)); }
    void unlockFrozenScripts() override { log.push_back("unlockFrozenScripts"); }
    void resetWantedLevel() override { log.push_back("resetWantedLevel"); }
    std::shared_ptr<RetailActorScene> constructContextScene(const char *filename) override {
        log.push_back(std::string("constructContextScene ") + (filename ? filename : "NULL"));
        throw std::logic_error("K36 fixture stop: constructContextScene");
    }
    // PlayerTest::finishedStopDriving 0x301df9 / initDriving 0x301911's ScriptManager / CameraManager /
    // CControlManager callees (OG-223 review).
    bool cinematic = false;
    bool isInCinematic() override {
        log.push_back("ScriptManager::isInCinematic");
        return cinematic;
    }
    void cameraFollowPlayer() override { log.push_back("CameraManager::enterMode 0 Player 0 1"); }
    void setTouchScreenInputs(bool on) override { log.push_back(fmt("CameraManager::setTouchScreenInputs %d", on ? 1 : 0)); }
    void exitCar(bool camera) override { log.push_back(fmt("CControlManager::exitCar %d", camera ? 1 : 0)); }
    void unlockControls() override { log.push_back("CControlManager::unlock"); }
};
// Weapon.cpp / WeaponManager.cpp callees of WeaponManager::init and unlockWeapon.
struct WeaponHost final : StrictWeaponHost {
    std::uint32_t realTime() override { return 0; }
    void recordWeapon(std::int32_t, bool) override {}
    void toggleWeaponSelector(bool) override {}
};
struct WeaponManagerHost final : StrictWeaponManagerHost {
    void toggleWeaponSelector(bool) override {}
};
struct WeaponSelf final : RetailWeaponSelf {
    RetailWeaponNode sceneNode() override { return nullptr; }
    std::uint32_t flags4() override { return 0; }
    RetailLevelObject *levelObject() override { return nullptr; }
};
// GameObjectManager::CreateGameObjectFromMetatype of the ten WeaponManager metatypes: the Weapon whose type is the
// list index, clip 12 (as tests/world_host_controls_foot.cpp / tests/world_host_script_game.cpp).
struct WeaponObjects final : RetailWeaponObjects {
    RetailWeaponHost &host;
    std::vector<std::unique_ptr<WeaponSelf>> selves;
    std::vector<std::unique_ptr<RetailWeaponState>> weapons;
    explicit WeaponObjects(RetailWeaponHost &h) : host(h) {}
    RetailWeaponState *createWeapon(std::int32_t metatype) override {
        static constexpr std::array<std::int32_t, 10> metatypes{50, 8, 41, 0, 128, 155, 42, 123, 130, 11};
        std::int32_t type = -1;
        for (std::size_t i = 0; i < metatypes.size(); ++i)
            if (metatypes[i] == metatype)
                type = static_cast<std::int32_t>(i);
        if (type < 0)
            throw std::logic_error("Not a WeaponManager metatype.");
        selves.push_back(std::make_unique<WeaponSelf>());
        weapons.push_back(std::make_unique<RetailWeaponState>(*selves.back(), host, *this));
        weapons.back()->loadScalars(CityWeaponMetatype{"w", type % 7, 12, 0, 1, 1, "", false, false, 100, 1, type});
        return weapons.back().get();
    }
    RetailLevelObject *createRocket() override { throw std::logic_error("createRocket"); }
    void addGameObjectOfType(RetailLevelObject *) override { throw std::logic_error("addGameObjectOfType"); }
    void destroyWeapon(RetailWeaponState &w) override { w.release(); }
};
// The CControlManager world callees (the handlers' releaseKeyboardKeys, enterCar / enterSniping) and the K25
// PlayerTest::attack / initDriving rows, recorded.
struct ControlHost final : StrictControlHost {
    std::vector<std::string> log;
    void setMovementKey(std::int32_t index, bool value) override { log.push_back(fmt("setMovementKey %d %d", index, value ? 1 : 0)); }
    void setVehicleControl(RetailControlObject vehicle, std::int32_t index, float value) override {
        log.push_back(fmt("setVehicleControl %d %d %g", static_cast<int>(vehicle), index, value));
    }
    void attack(bool first) override { log.push_back(fmt("PlayerTest::attack %d", first ? 1 : 0)); }
    void initDriving(bool value) override { log.push_back(fmt("PlayerTest::initDriving %d", value ? 1 : 0)); }
    // enterCar / enterSniping (to make the driving / sniper handler active).
    void startDriving() override {}
    RetailControlObject playerVehicle() override { return 7; }
    bool vehicleRadioOn(RetailControlObject) override { return false; }
    void setRadioToggle(bool) override {}
    void hudDriving() override {}
    void minimapFollow(RetailControlCameraTarget) override {}
    void hudSniping() override {}
    void goToCombatIdle() override {}
    bool tutorialsEnabled() override { return false; }
};
b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}

struct Rig : RetailScriptPlayerOwners {
    // ---- LevelObject world
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked Player
    // ---- the Player (GS3DStuff::playerTest), leaked as in tests/world_host_camera.cpp
    PlayerHost playerHost;
    RetailPlayerObject *playerObject = nullptr;
    std::shared_ptr<RetailPlayerObject> &playerSlot = *new std::shared_ptr<RetailPlayerObject>();
    RetailPlayerGlobals playerGlobals;
    RetailFactions factionTable;
    RetailPhysicsOwnerState playerOwner{8, 0, 0, 0};
    WeaponHost weaponHost;
    WeaponObjects weaponObjects{weaponHost};
    WeaponManagerHost weaponManagerHost;
    RetailCharacterGlobals characterGlobals;
    CharacterHost characterHost;
    std::int32_t playerContext = 0;
    RetailWeaponAmmo ammo{playerContext};
    StrictWeaponReloadSound reloadSound;
    RetailRandom48 characterRandom;
    RetailCharacterWorld character{level, characterGlobals, characterHost, characterRandom, ammo, reloadSound};
    RetailWeaponManager *weaponManager = new RetailWeaponManager(ammo, weaponObjects, weaponHost, weaponManagerHost);
    CityMesh mesh;
    CityNavigation navigation;
    std::unique_ptr<RetailHeightTerrain> terrain;
    // ---- the K36 owners
    ControlHost control;
    RetailEventManager events;
    RetailControlManager controlManager{control, events};
    RetailCameraManager cameraManager;
    RetailPlayerCameraHost playerCamera{cameraManager, playerSlot};
    bool bound = true, weaponsBound = true;
    RetailWorldScriptPlayer part{*this};

    Rig() {
        tables.setup();
        mesh.positions = {{0, 0, 10}, {100, 0, 10}, {0, 100, 10}};
        mesh.buffers.push_back({"", {0, 1, 2}});
        navigation.buffers.resize(1);
        for (std::size_t i = 0; i < 8; ++i)
            navigation.buffers[0].neighbors[i] = {std::uint16_t(i < 6 ? UINT16_MAX : 0)};
        navigation.buffers[0].roadFlags = {0};
        navigation.buffers[0].overlaps.resize(1);
        navigation.cliffVertexKeys.resize(6);
        navigation.materialBuffers.fill(0);
        terrain = std::make_unique<RetailHeightTerrain>(mesh, navigation);
        weaponManager->init();
        factionTable.init();
    }
    // GS3DStuff::load step 9's PlayerTest (never destroyed).
    RetailPlayerObject &playerTest() {
        if (!playerObject) {
            playerHost.rig = this;
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weaponManager, playerContext,
                                                 playerOwner, factionTable};
            playerSlot = std::make_shared<RetailPlayerObject>(*world9, *world);
            playerObject = playerSlot.get();
            characterHost.who = playerObject;
            playerHost.log.clear(); // the PlayerTest ctor's own _SetTarget(0, false)
            playerContext = 0;      // step 9's switchContext(0, false) (its scene work is the K04 part's)
        }
        return *playerObject;
    }
    // ---- RetailScriptPlayerOwners
    RetailPlayerObject *player() override { return bound ? &playerTest() : nullptr; }
    RetailControlManager &controls() override { return controlManager; }
    RetailControlHost &controlHost() override { return control; }
    RetailCameraManager &camera() override { return cameraManager; }
    RetailPlayerCameraHost &cameraHost() override { return playerCamera; }
    RetailWeaponManager *weapons() override { return weaponsBound ? weaponManager : nullptr; }
    RetailFactions &factions() override { return factionTable; }
    std::array<std::int32_t, 2> screenDimensions() override { return {480, 320}; }
};

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}

std::unique_ptr<Rig> rig() { return std::make_unique<Rig>(); } // the rig is too large for the Debug stack
RetailScriptObject handle(RetailLevelObject &object) { return reinterpret_cast<RetailScriptObject>(&object); }

// ------------------------------------------------------------------ WaitEscape: +0x14 isVisible
void visibleRows() {
    auto r = rig();
    auto source = sceneFixture();
    for (std::uint32_t word : {0u, 1u, 0x100u, 0xffffffffu}) {
        auto node = std::make_shared<RetailActorScene>(source);
        auto object = std::make_shared<Marked>(r->level);
        object->highlightWith(*node);
        node->root().setVisible(word != 0); // ISceneNode +0x12c
        compare(fmt("isVisible +300=0x%x", word), section(fmt("isVisible +300=0x%x", word)),
                {fmt("= %d", r->part.sceneNodeVisible(handle(*object)) ? 1 : 0)});
        object.reset();
    }
    // The +0x14 NULL branch (0x33a0d0) and the hierarchical +0x12c (a hidden parent hides the node).
    auto plain = std::make_shared<Marked>(r->level);
    require(!r->part.sceneNodeVisible(handle(*plain)), "WaitEscape: a NULL +0x14 is not visible");
    auto node = std::make_shared<RetailActorScene>(source);
    auto object = std::make_shared<Marked>(r->level);
    object->highlightWith(*node);
    require(r->part.sceneNodeVisible(handle(*object)), "a fresh highlight node is visible");
    object->showHighlight(-1); // LevelObject::showHighlight 0x316d09 (icon < 0): +0x14 setVisible(false)
    require(!r->part.sceneNodeVisible(handle(*object)), "showHighlight(-1) hides the +0x14 node");
    require(contains(rejection([&] { r->part.sceneNodeVisible(0); }), "NULL LevelObject"),
            "WaitEscape: NULL object throws");
}

// ------------------------------------------------------------------ PlayerTest
void ambientRows() {
    for (std::int32_t context : {-1, 0, 1, 2}) {
        auto r = rig();
        r->playerTest();
        r->playerContext = context; // +0x1ac
        compare(fmt("getAmbientSound context=%d", context), section(fmt("getAmbientSound context=%d", context)),
                {fmt("= %d", r->part.playerAmbientSound())});
    }
}

void photoRows() {
    for (int count : {1, 2, 5}) {
        auto r = rig();
        auto &p = r->playerTest();
        std::vector<std::shared_ptr<Marked>> objects;
        std::vector<RetailScriptObject> handles{0};
        for (int i = 1; i < count; ++i) {
            objects.push_back(std::make_shared<Marked>(r->level));
            handles.push_back(handle(*objects.back()));
        }
        for (auto h : handles)
            r->part.playerAddPhotoTarget(h);
        std::vector<std::string> port{fmt("= used %d", static_cast<int>(p.photoTargets.size()))};
        for (std::size_t i = 0; i < p.photoTargets.size(); ++i) {
            const auto *t = p.photoTargets[i];
            std::string name = "?";
            if (!t)
                name = "NULL";
            for (std::size_t j = 1; j < handles.size(); ++j)
                if (t && handles[j] == reinterpret_cast<RetailScriptObject>(t))
                    name = fmt("target%d", static_cast<int>(j));
            port.push_back(fmt("[%d] %s", static_cast<int>(i), name.c_str()));
        }
        compare(fmt("addPhotoTarget count=%d", count), section(fmt("addPhotoTarget count=%d", count)), port);
    }
}

void playerWordRows() {
    auto r = rig();
    auto &p = r->playerTest();
    p.movementState().movementFlags = 0x1400u;
    require(r->part.playerFlags() == 0x1400u, "flags240 read");
    r->part.setPlayerFlags(r->part.playerFlags() & ~0x1000u); // MoveTo's +0xf0 &= ~0x1000
    require(p.movementState().movementFlags == 0x400u, "flags240 store");
    p.carState().carState = RetailPlayerCarState::entered;
    require(r->part.playerCarState() == 5, "+372 read");
    r->part.setPlayerCarState(RetailPlayerCarState::none);
    require(p.carState().carState == 0, "+372 store");
}

// PlayerTest::stopDriving 0x304701 (RetailPlayer::stopDriving over the Player's CarHost): its first callees in order,
// then the Character vehicle (+188) NULL dereference of a Player without one. OG-712: at rest on foot (+372 = 0) he has
// nothing to get out of, and nothing is called or stored; in any other car state the interaction ends (OG-708).
void stopDrivingRows() {
    auto r = rig();
    auto &p = r->playerTest();
    r->playerHost.log.clear();
    for (const std::int32_t state : {RetailPlayerCarState::exitDoor, RetailPlayerCarState::movingOut}) {
        r->part.playerStopDriving(state, true); // ActorGetOut 39, and its branch in a skipped scene
        require(r->playerHost.log.empty() && p.carState().carState == RetailPlayerCarState::none &&
                    p.carState().vehicleVisibleInCinematic && !p.carState().unknown260,
                "OG-712: stopDriving of a Player at rest on foot does nothing");
    }
    r->part.setPlayerCarState(RetailPlayerCarState::enter);
    // The rig has no Character animation owner, so the call stops at the clip that OG-708 sets (tests/retail_player_update.cpp
    // runs it to its end); the interaction is over by then.
    const auto ended = rejection([&] { r->part.playerStopDriving(RetailPlayerCarState::movingOut, true); });
    require(contains(ended, "RetailCharacterHost::inCinematic") && p.carState().carState == RetailPlayerCarState::none,
            "OG-708: stopDriving during a car interaction without a vehicle ends it: " + ended);
    r->playerHost.log.clear();
    const auto error = rejection([&] { p.stopDriving(RetailPlayerCarState::movingOut, true); }); // the Player's own body
    compare("stopDriving reach", {"playSound 101 1", "areBlockingCommandsSkipped", "positionInVehicle 1"},
            r->playerHost.log);
    require(contains(error, "PlayerTest::stopDriving"), "stopDriving: the NULL Character vehicle throws: " + error);
    require(!p.carState().vehicleVisibleInCinematic && p.carState().unknown260, "stopDriving +376 / +260 stores");
}

// PlayerTest::switchContext 0x301a75: the same context returns at once; another reaches the K04 callees in order.
void switchContextRows() {
    auto r = rig();
    r->playerTest();
    r->playerHost.log.clear();
    r->part.playerSwitchContext(0, true);
    require(r->playerHost.log.empty(), "switchContext to the current context is a no-op");
    const auto error = rejection([&] { r->part.playerSwitchContext(1, true); });
    compare("switchContext reach", {"freezeRunningScripts 0", "unlockFrozenScripts", "resetWantedLevel",
                                    "constructContextScene ./char_pthug_jail.bdae"},
            r->playerHost.log);
    require(contains(error, "K36 fixture stop"), "switchContext reached the scene construction: " + error);
    require(r->playerContext == 1, "switchContext stored +0x1ac before the scene");
}

// The K25 RetailControlHost attack row and PlayerTest::initDriving 0x301911 over the Player's own CarHost.
void controlForwardRows() {
    auto r = rig();
    auto &p = r->playerTest();
    r->part.playerAttack(false);
    r->part.playerAttack(true);
    compare("K25 forwarding", {"PlayerTest::attack 0", "PlayerTest::attack 1"}, r->control.log);
    // initDriving(true) in a cinematic: +377 = 1, then `isInCinematic && value` returns (0x301911).
    r->playerHost.cinematic = true;
    r->playerHost.log.clear();
    r->part.playerInitDriving(true);
    require(p.carState().unknown377, "initDriving stores +377");
    compare("initDriving in a cinematic", {"ScriptManager::isInCinematic"}, r->playerHost.log);
    require(r->control.log.size() == 2, "initDriving does not go through the control host");
}

// PlayerTest::finishedStopDriving 0x301df9 (OG-223 review), the callee order of the original ARM:
// +324 = 0; isInCinematic 0x301e10; (not cinematic) +372 == 16 ? CameraManager::enterMode(0, this+4, 0, 1)
// 0x301eae; setTouchScreenInputs(true) 0x301e28; flags240 & 0x400 ? exitCar(false) 0x301e38 : exitCar(
// !isInCinematic 0x301e8c); isInCinematic 0x301e40 ? - : CControlManager::unlock 0x301e9a; getWeapon()->show
// 0x301e50; (+0xc0 vehicle immobilized ? mobilize); vt+0x10 setVehicle(NULL); +376 = 1; +372 = 0.
void finishedStopDrivingRows() {
    struct Case {
        const char *name;
        bool cinematic;
        std::uint32_t flags;
        std::int32_t carState;
        std::vector<std::string> callees;
    };
    const Case cases[] = {
        {"thrownDone on foot", false, 0u, RetailPlayerCarState::thrownDone,
         {"ScriptManager::isInCinematic", "CameraManager::enterMode 0 Player 0 1",
          "CameraManager::setTouchScreenInputs 1", "ScriptManager::isInCinematic", "CControlManager::exitCar 1",
          "ScriptManager::isInCinematic", "CControlManager::unlock"}},
        {"movingOut in vehicle", false, 0x400u, RetailPlayerCarState::movingOut,
         {"ScriptManager::isInCinematic", "CameraManager::setTouchScreenInputs 1", "CControlManager::exitCar 0",
          "ScriptManager::isInCinematic", "CControlManager::unlock"}},
        {"cinematic on foot", true, 0u, RetailPlayerCarState::thrownDone,
         {"ScriptManager::isInCinematic", "ScriptManager::isInCinematic", "CControlManager::exitCar 0",
          "ScriptManager::isInCinematic"}},
    };
    for (const auto &c : cases) {
        auto r = rig();
        auto &p = r->playerTest();
        auto &car = p.carState();
        car.door = RetailPlayerDoor::left;
        car.vehicleVisibleInCinematic = false;
        car.carState = c.carState;
        p.movementState().movementFlags = c.flags;
        r->playerHost.cinematic = c.cinematic;
        r->playerHost.log.clear();
        r->part.playerFinishedStopDriving();
        compare(std::string("finishedStopDriving ") + c.name, c.callees, r->playerHost.log);
        require(car.door == RetailPlayerDoor::none && car.vehicleVisibleInCinematic && car.carState == 0 &&
                    !car.vehicle,
                std::string("finishedStopDriving stores: ") + c.name);
    }
}

// ------------------------------------------------------------------ Factions / WeaponManager
void factionRows() {
    for (std::int32_t faction = 0; faction < 6; ++faction) {
        auto r = rig();
        r->part.setFactionAsEnemy(faction);
        const auto &t = r->factionTable.relations();
        compare(fmt("setFactionAsEnemy %d", faction), section(fmt("setFactionAsEnemy %d", faction)),
                {fmt("= %d %d %d %d %d %d", t[0], t[1], t[2], t[3], t[4], t[5])});
    }
    auto r = rig();
    require(!rejection([&] { r->part.setFactionAsEnemy(6); }).empty(), "setFactionAsEnemy outside 0..5 throws");
}

void weaponRows() {
    for (std::int32_t context : {0, 1})
        for (std::int32_t argument : {-1, 0, 1}) {
            auto r = rig();
            r->playerTest();
            r->weaponManager->limitToWeapon(3, 0);
            r->weaponManager->limitToWeapon(-1, 1);
            r->playerContext = context;
            const auto name = fmt("getWeaponLimitedTo context=%d argument=%d", context, argument);
            compare(name, section(name), {fmt("= %d", r->part.weaponLimitedTo(argument))});
        }
    // WeaponManager::unlockWeapon 0x331665: the same native call on a second, identical manager.
    for (std::int32_t id : {0, 1, 2, 5, 8}) {
        auto a = rig();
        auto b = rig();
        a->playerTest();
        b->playerTest();
        const auto viaPart = a->part.unlockWeapon(id);
        const auto direct = b->weaponManager->unlockWeapon(id);
        require(viaPart == direct, fmt("unlockWeapon %d result", id));
        for (std::int32_t ammo = 0; ammo < 7; ++ammo)
            require(a->weaponManager->getAmmo(ammo) == b->weaponManager->getAmmo(ammo),
                    fmt("unlockWeapon %d ammo %d", id, ammo));
    }
}

// ------------------------------------------------------------------ CControlManager::lock / unlock
void controlRows() {
    const char *names[] = {"onFoot", "driving", "sniper"};
    for (int unlock = 0; unlock < 2; ++unlock)
        for (int active = 0; active < 3; ++active)
            for (int locked = 0; locked < 2; ++locked) {
                auto r = rig();
                auto &m = r->controlManager;
                if (active == 1)
                    m.enterCar(false);
                if (active == 2)
                    m.enterSniping(false);
                require(static_cast<int>(m.active()) == active, "the fixture's active handler");
                m.locked = locked != 0;
                m.onFoot().stickEnabled = false;
                r->control.log.clear();
                unlock ? r->part.controlUnlock() : r->part.controlLock();
                std::vector<std::string> port;
                for (const auto &l : r->control.log) {
                    if (l == "setMovementKey 0 0")
                        port.push_back("onFoot vt+0x14 releaseKeyboardKeys");
                    else if (l == "setVehicleControl 7 0 0")
                        port.push_back("driving vt+0x14 releaseKeyboardKeys");
                    else if (l != "setMovementKey 1 0" && l != "setMovementKey 2 0" && l != "setMovementKey 3 0" &&
                             l != "setVehicleControl 7 1 0")
                        port.push_back("unexpected " + l);
                }
                port.push_back(fmt("= locked %d onFoot+12 %d", m.isLocked() ? 1 : 0, m.onFoot().stickEnabled ? 1 : 0));
                const auto name = fmt("CControlManager::%s active=%s locked=%d", unlock ? "unlock" : "lock",
                                      names[active], locked);
                compare(name, section(name), port);
            }
}

// ------------------------------------------------------------------ CameraManager::enterMode / screen
void cameraRows() {
    {
        // NULL target: enterMode(mode, NULL, seconds, flag); the same call on a reference manager.
        auto r = rig();
        RetailCameraManager reference;
        r->part.cameraEnterMode(0, 0, 0.25f, 0);
        reference.enterMode(r->playerCamera, 0, retailCameraNull, 0.25f, 0);
        require(r->cameraManager.mode == 0 && r->cameraManager.target == retailCameraNull, "enterMode(0, NULL)");
        require(r->cameraManager.currentKind == reference.currentKind &&
                    r->cameraManager.positionTransition.progress == reference.positionTransition.progress &&
                    r->cameraManager.targetTransition.progress == reference.targetTransition.progress,
                "enterMode(0, NULL) as the native call");
        // Mode 3 without a scene camera: the original NULL dereference, from the native manager.
        const auto viaPart = rejection([&] { r->part.cameraEnterMode(3, 0, 0.f, 0); });
        const auto direct = rejection([&] { reference.enterMode(r->playerCamera, 3, retailCameraNull, 0.f, 0); });
        require(!viaPart.empty() && viaPart == direct, "enterMode(3) without a scene camera: " + viaPart);
    }
    {
        // The Player target is retailPlayerCameraObject (VehicleCamera::init stores its target; the K24 world
        // rows are read by its update), as the same native call on a reference manager.
        auto r = rig();
        auto &p = r->playerTest();
        RetailCameraManager reference;
        const auto viaPart = rejection([&] { r->part.cameraEnterMode(2, handle(p), 0.1f, 0); });
        const auto direct =
            rejection([&] { reference.enterMode(r->playerCamera, 2, retailPlayerCameraObject, 0.1f, 0); });
        require(viaPart == direct, "enterMode(2, Player) as the native call: " + viaPart + " / " + direct);
        require(r->cameraManager.mode == 2 && r->cameraManager.target == retailPlayerCameraObject &&
                    r->cameraManager.currentKind == RetailCameraKind::vehicle,
                "enterMode stored the Player identity");
        // Another LevelObject: its identity is the bound K24 world's (none here: the host throws).
        auto other = std::make_shared<Marked>(r->level);
        require(contains(rejection([&] { r->part.cameraEnterMode(1, handle(*other), 0.f, 0); }), "without a bound world"),
                "a non-Player LevelObject target needs the K24 world");
    }
    auto r = rig();
    std::int32_t width = 0, height = 0;
    r->part.screenDimensions(width, height);
    require(width == 480 && height == 320, "Application::GetScreenDimensions");
}

// ------------------------------------------------------------------ boundaries
void boundaryRows() {
    auto r = rig();
    r->bound = false;
    auto nullPlayer = [&](auto f, const char *what) {
        require(contains(rejection(f), "GetPlayer() is NULL"), std::string("NULL Player: ") + what);
    };
    nullPlayer([&] { r->part.playerFlags(); }, "playerFlags");
    nullPlayer([&] { r->part.setPlayerFlags(0); }, "setPlayerFlags");
    nullPlayer([&] { r->part.playerAddPhotoTarget(0); }, "playerAddPhotoTarget");
    nullPlayer([&] { r->part.playerCarState(); }, "playerCarState");
    nullPlayer([&] { r->part.setPlayerCarState(0); }, "setPlayerCarState");
    nullPlayer([&] { r->part.playerInitDriving(true); }, "playerInitDriving");
    nullPlayer([&] { r->part.playerStopDriving(7, true); }, "playerStopDriving");
    nullPlayer([&] { r->part.playerFinishedStopDriving(); }, "playerFinishedStopDriving");
    nullPlayer([&] { r->part.playerSwitchContext(1, true); }, "playerSwitchContext");
    nullPlayer([&] { r->part.playerAmbientSound(); }, "playerAmbientSound");
    nullPlayer([&] { r->part.unlockWeapon(1); }, "unlockWeapon");
    nullPlayer([&] { r->part.weaponLimitedTo(-1); }, "weaponLimitedTo");
    r->bound = true;
    r->weaponsBound = false;
    require(contains(rejection([&] { r->part.unlockWeapon(1); }), "WeaponManager is NULL"), "NULL WeaponManager");
    require(contains(rejection([&] { r->part.weaponLimitedTo(0); }), "WeaponManager is NULL"), "NULL WeaponManager");
}
} // namespace

int main() {
    try {
        visibleRows();
        ambientRows();
        photoRows();
        playerWordRows();
        stopDrivingRows();
        switchContextRows();
        controlForwardRows();
        finishedStopDrivingRows();
        factionRows();
        weaponRows();
        controlRows();
        cameraRows();
        boundaryRows();
        std::cout << "world_host_script_player: " << checks << " checks, " << std::size(oracle) << " original rows\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "world_host_script_player: " << e.what() << '\n';
        return 1;
    }
}
