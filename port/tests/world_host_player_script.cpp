// OG-205 (K07): RetailWorldPlayerScript, the script / control / camera / event / other-Character side of the Player
// host (world_host_player_script.h). world_host_player_script_original.inc is the original ARM code run under unicorn
// (port/build/reviews/OG-205/og205_oracle.py): CameraManager::setTouchScreenInputs 0x331de5, PlayerTest::
// finishedStopDriving 0x301ea0..0x301eb2 (enterMode(0, this + 4, 0.0f, 1)) and PlayerTest::stopDriving
// 0x304810..0x30482c (the EvPlayer {22, 10} raised on Application +0x38). The test drives the part over a native
// Player (RetailPlayerObject), native Vehicles / LevelObjects, a native RetailControlManager / RetailEventManager, the
// application RetailCameraManager with the OG-173 RetailPlayerCameraHost, a RetailRandom48 stream and the Player's
// PhysicAttributes height controller, and requires the original rows, the native owners' state (each compared with
// the same call made on the owner directly) and the explicit-throw boundaries.
#include "world_host_player_script.h"

#include "city_assets.h"
#include "retail_actor_graph.h"
#include "retail_actor_physics.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_player_camera.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_trail.h"
#include "retail_vehicle.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "world_session_strict_hosts.h"

#include "Box2D.h"

#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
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
#include "world_host_player_script_original.inc"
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
template <class E, class F> bool throwsType(F f) {
    try {
        f();
    } catch (const E &) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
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
        throw std::runtime_error("K07 mismatch: " + name + "\n  original:\n" + join(expected) + "  port:\n" + join(port));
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
std::uint32_t bits(float f) {
    std::uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

// ---- LevelObject world (genuine owners), as tests/world_host_player_vehicle.cpp.
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K07 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K07 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *who = nullptr;
    RetailCharacter *player() override { return who; }
    bool inCinematic() override { return false; }
};
struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K07 fixtures"); }
};
struct Rig;
struct PlayerHost final : StrictPlayerObjectHost, RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
    Rig *rig = nullptr;
    std::int32_t realTime() override { return 0; }
    bool isInCinematic() override { return false; }
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &owner) override;
    RetailPlayerTargetHost &targetWorld() override { return *this; }
    void notifyNpcTargeted(RetailTargetEntity &, bool, RetailTargetEntity &) override {
        throw std::logic_error("notifyNpcTargeted (not reached)");
    }
    RetailPlayerTargetCamera &camera() override { return *this; }
    void combatIdle(RetailTargetEntity &) override { throw std::logic_error("combatIdle (not reached)"); }
    RetailPlayerTargetLock &lock() override { return *this; }
    std::int32_t mode() override { return 0; }
    void enterMode(std::int32_t, RetailTargetEntity &, float, bool) override {
        throw std::logic_error("_SetTarget(NULL, false) enters no camera mode");
    }
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord) override { return nullptr; }
};
struct NoWeapons final : RetailWeaponObjects {
    RetailWeaponState *createWeapon(std::int32_t) override { throw std::logic_error("no weapons"); }
    RetailLevelObject *createRocket() override { throw std::logic_error("no rockets"); }
    void addGameObjectOfType(RetailLevelObject *) override { throw std::logic_error("no weapons"); }
    void destroyWeapon(RetailWeaponState &) override { throw std::logic_error("no weapons"); }
};
// CColladaDatabase::constructScene of a two-node visual scene (a container and its child).
struct Scenes final : RetailLevelObjectFactory {
    std::shared_ptr<RetailActorScene> constructScene(const std::string &path) override {
        auto source = std::make_shared<RetailActorSceneSource>();
        source->model.path = path;
        CityNode node{};
        node.name = "body";
        node.parent = -1;
        node.translation = {0, 0, 0};
        node.rotation = {0, 0, 0, 1};
        node.scale = {1, 1, 1};
        source->model.nodes.push_back(node);
        node.name = "child";
        node.parent = 0;
        source->model.nodes.push_back(node);
        source->model.visualScenes.push_back({"visual", "visual", 0, 2});
        return std::make_shared<RetailActorScene>(std::shared_ptr<const RetailActorSceneSource>(source));
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        throw std::logic_error("the K07 fixtures construct no node");
    }
};
b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}
struct VehicleHost final : StrictVehicleHost {
    Rig *rig = nullptr;
    RetailTrailManager trails;
    const RetailLevelObject *player() override;
    RetailTrailManager &trailManager() override { return trails; }
};
// The CControlManager world callees of enterCar 0x32d38d / exitCar 0x32d501, recorded.
struct ControlHost final : StrictControlHost {
    std::vector<std::string> log;
    void setMovementKey(std::int32_t index, bool value) override { log.push_back(fmt("setMovementKey %d %d", index, value ? 1 : 0)); }
    void setVehicleControl(RetailControlObject vehicle, std::int32_t index, float value) override {
        log.push_back(fmt("setVehicleControl %d %d %g", static_cast<int>(vehicle), index, value));
    }
    void startDriving() override { log.push_back("PlayerTest::startDriving"); }
    RetailControlObject playerVehicle() override { return 7; }
    bool vehicleRadioOn(RetailControlObject) override { return true; }
    void setRadioToggle(bool on) override { log.push_back(fmt("setRadioToggle %d", on ? 1 : 0)); }
    void hudDriving() override { log.push_back("CHudManager::driving"); }
    void hudWalking() override { log.push_back("CHudManager::walking"); }
    void minimapFollow(RetailControlCameraTarget target) override {
        log.push_back(fmt("minimapFollow %d", static_cast<int>(target)));
    }
    void cameraEnterMode(std::int32_t mode, RetailControlCameraTarget target, float transition, std::int32_t flags) override {
        log.push_back(fmt("CameraManager::enterMode %d %d %08x %d", mode, static_cast<int>(target), bits(transition), flags));
    }
    bool tutorialsEnabled() override { return false; }
};
// EventManager receiver of EvPlayer (22).
struct Receiver final : RetailEventReceiver {
    std::vector<std::string> log;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto *ai = dynamic_cast<const RetailAiEvent *>(&event);
        log.push_back(fmt("id=%d state=%d subject=%s", event.eventId(), ai ? ai->value() : -1,
                          ai && !ai->subject() ? "NULL" : "object"));
    }
};

struct Rig {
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
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked objects
    VehicleHost vehicleHost;
    Scenes factory;
    // ---- the Player (GS3DStuff::playerTest), leaked as in tests/world_host_camera.cpp
    PlayerHost playerHost;
    RetailPlayerObject *playerObject = nullptr;
    std::shared_ptr<RetailPlayerObject> &playerSlot = *new std::shared_ptr<RetailPlayerObject>();
    RetailPlayerGlobals playerGlobals;
    RetailFactions factions;
    RetailPhysicsOwnerState playerOwner{8, 0, 0, 0};
    NoWeapons weaponObjects;
    StrictWeaponHost weaponHost;
    StrictWeaponManagerHost weaponManagerHost;
    RetailCharacterGlobals characterGlobals;
    CharacterHost characterHost;
    std::int32_t playerContext = 0;
    RetailWeaponAmmo ammo{playerContext};
    StrictWeaponReloadSound reloadSound;
    RetailRandom48 characterRandom;
    RetailCharacterWorld character{level, characterGlobals, characterHost, characterRandom, ammo, reloadSound};
    CityMesh mesh;
    CityNavigation navigation;
    std::unique_ptr<RetailHeightTerrain> terrain;
    // ---- the K07 part's owners
    std::map<std::string, std::shared_ptr<RetailLevelObject>> objects; // the GameObjectManager's names
    bool cinematic = false, skipped = false;
    ControlHost control;
    RetailEventManager events;
    RetailControlManager controlManager{control, events};
    RetailCameraManager cameraManager;
    RetailPlayerCameraHost playerCamera{cameraManager, playerSlot};
    RetailRandom48 random;
    std::unique_ptr<RetailWorldPlayerScript> part;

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
        vehicleHost.rig = this;
        part = std::make_unique<RetailWorldPlayerScript>(RetailWorldPlayerScriptOwners{
            [this]() { return playerObject; },
            [this]() { return cinematic; },
            [this]() { return skipped; },
            [this]() -> RetailControlManager & { return controlManager; },
            [this]() -> RetailEventManager & { return events; },
            cameraManager,
            [this]() -> RetailPlayerCameraHost & { return playerCamera; },
            random});
    }
    // GS3DStuff::load step 9's PlayerTest (never destroyed).
    RetailPlayerObject &player() {
        if (!playerObject) {
            playerHost.rig = this;
            auto *weapons = new RetailWeaponManager(ammo, weaponObjects, weaponHost, weaponManagerHost);
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weapons, playerContext,
                                                 playerOwner, factions};
            playerSlot = std::make_shared<RetailPlayerObject>(*world9, *world);
            playerObject = playerSlot.get();
            characterHost.who = playerObject;
            objects["player"] = playerSlot;
        }
        return *playerObject;
    }
    static CityGameObjectBasic basic(const std::string &name, const std::array<float, 3> &position) {
        CityGameObjectBasic data{};
        data.objectType = 3;
        data.name = name;
        data.model = "./" + name + ".bdae";
        data.objectFields = {3, 0, 0, -1};
        data.poolSize = 1;
        data.position = position;
        data.rotation = {0, 0, 0};
        data.scale = {1, 1, 1};
        return data;
    }
    void loadScene(RetailLevelObject &object, const std::string &name, const std::array<float, 3> &position) {
        object.load(basic(name, position), factory);
        object.sceneNode()->root().updateAbsolutePosition(true);
    }
    // The Player with a scene (LevelObject::Load) and a collision body.
    RetailPlayerObject &placedPlayer(const std::array<float, 3> &position) {
        auto &p = player();
        if (!p.sceneNode())
            loadScene(p, "player", position);
        auto &actor = p.characterPhysics()->actor();
        if (!actor.body())
            actor.initialize({0, 0, 0}, RetailPhysicsZBounds{0, 100}, &playerOwner);
        p.sceneNode()->root().setPosition(position);
        p.sceneNode()->root().updateAbsolutePosition(true);
        return p;
    }
    // Never destroyed (~Vehicle reaches the K08 host).
    RetailVehicle &vehicle(const std::string &name) {
        auto &slot = *new std::shared_ptr<RetailVehicle>(std::make_shared<RetailVehicle>(level, *world, vehicleHost));
        loadScene(*slot, name, {0, 0, 0});
        objects[name] = slot;
        return *slot;
    }
    RetailLevelObject &object(const std::string &name) {
        auto &slot = *new std::shared_ptr<RetailLevelObject>(std::make_shared<RetailLevelObject>(level));
        loadScene(*slot, name, {0, 0, 0});
        objects[name] = slot;
        return *slot;
    }
    // OG-255: the Player's object word of a fixture object (PlayerTest +312 / +368 hold the object).
    RetailPlayerObjectWord word(const std::string &name) { return player().objectWords().word(*objects.at(name)); }
};

const RetailLevelObject *VehicleHost::player() { return rig->playerObject; }

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}

// The rig is leaked: its leaked objects keep scene and graph edges to it.
Rig &rig() { return *new Rig(); }

// ------------------------------------------------------------------ CameraManager
void cameraRows() {
    // setTouchScreenInputs 0x331de5: the +0x98 byte.
    for (int before : {0, 1})
        for (int value : {0, 1}) {
            auto &r = rig();
            r.cameraManager.touchScreenInputs = before != 0;
            r.part->setTouchScreenInputs(value != 0);
            compare(fmt("setTouchScreenInputs before=%d value=%d", before, value),
                    section(fmt("setTouchScreenInputs before=%d value=%d", before, value)),
                    {fmt("= +0x98 %d", r.cameraManager.touchScreenInputs ? 1 : 0)});
        }
    // finishedStopDriving 0x301ea0: getInstance, then enterMode(0, this + 4, 0.0f, 1). The part's call is the
    // RetailCameraManager::enterMode of the same arguments on the Player identity; its state equals a direct call.
    {
        const auto rows = section("cameraFollowPlayer");
        require(rows.size() == 2 && rows[0] == "getInstance" &&
                    rows[1] == "enterMode this=cm mode=0 target=this+4 transition=00000000 flag=1",
                "the original enterMode(0, this + 4, 0.0f, 1)");
        checks += rows.size();
        auto &a = rig();
        auto &b = rig();
        a.placedPlayer({100, 200, 30});
        b.placedPlayer({100, 200, 30});
        a.playerCamera.enterPlayerMode(); // GS3DStuff::load step 11 (binds the FollowCamera attributes)
        b.playerCamera.enterPlayerMode();
        a.cameraManager.mode = b.cameraManager.mode = 2;
        a.part->cameraFollowPlayer();
        b.cameraManager.enterMode(b.playerCamera, 0, retailPlayerCameraObject, 0.0f, 1);
        require(a.cameraManager.mode == 0 && a.cameraManager.target == retailPlayerCameraObject &&
                    a.cameraManager.currentKind == RetailCameraKind::follow,
                "cameraFollowPlayer: CameraManager::enterMode(0, Player)");
        require(a.cameraManager.currentKind == b.cameraManager.currentKind &&
                    a.cameraManager.positionTransition.progress == b.cameraManager.positionTransition.progress &&
                    a.cameraManager.targetTransition.progress == b.cameraManager.targetTransition.progress &&
                    a.cameraManager.positionTransition.duration == 0.0f &&
                    a.cameraManager.positionTransition.duration == b.cameraManager.positionTransition.duration &&
                    a.cameraManager.targetTransition.duration == b.cameraManager.targetTransition.duration &&
                    a.cameraManager.positionTransition.interpolate == b.cameraManager.positionTransition.interpolate &&
                    a.cameraManager.position() == b.cameraManager.position() &&
                    a.cameraManager.lookAt() == b.cameraManager.lookAt(),
                "cameraFollowPlayer equals the direct enterMode(0, Player, 0, 1)");
        // goBehind 0x332201 of the Player LevelObject (identity retailPlayerCameraObject) equals the direct call.
        a.part->cameraGoBehind(a.word("player"));
        b.cameraManager.goBehind(b.playerCamera, retailPlayerCameraObject);
        require(a.cameraManager.position() == b.cameraManager.position() &&
                    a.cameraManager.lookAt() == b.cameraManager.lookAt() &&
                    a.cameraManager.positionTransition.progress == b.cameraManager.positionTransition.progress,
                "cameraGoBehind equals CameraManager::goBehind of the object's identity");
        // goToSide 0x332145 (VehicleCamera without a vehicle returns; the transitions begin) equals the direct call.
        a.part->cameraGoToSide(true);
        b.cameraManager.goToSide(b.playerCamera, true);
        require(a.cameraManager.position() == b.cameraManager.position() &&
                    a.cameraManager.lookAt() == b.cameraManager.lookAt() &&
                    a.cameraManager.positionTransition.progress == b.cameraManager.positionTransition.progress,
                "cameraGoToSide equals CameraManager::goToSide");
        // A NULL +368 word (OG-253): goBehind(retailCameraNull); FollowCamera::goBehind 0x3339bd returns, the
        // manager's transitions still begin. Equals the direct call and leaves the follow position unchanged.
        const auto followBefore = a.cameraManager.follow.position;
        a.part->cameraGoBehind({});
        b.cameraManager.goBehind(b.playerCamera, retailCameraNull);
        require(a.cameraManager.follow.position == followBefore &&
                    a.cameraManager.position() == b.cameraManager.position() &&
                    a.cameraManager.lookAt() == b.cameraManager.lookAt() &&
                    a.cameraManager.positionTransition.progress == b.cameraManager.positionTransition.progress,
                "cameraGoBehind(NULL) equals CameraManager::goBehind(retailCameraNull)");
        // Another LevelObject has the bound K24 world's identity: without a bound world the camera host throws.
        a.object("crate");
        require(contains(rejection([&] { a.part->cameraGoBehind(a.word("crate")); }), "without a bound world"),
                "goBehind of a non-Player object needs the K24 camera world");
        require(throwsType<std::logic_error>([&] { a.part->cameraGoBehind(RetailPlayerObjectWord(9999)); }), "an unknown object word throws");
    }
}

// ------------------------------------------------------------------ EventManager
void eventRows() {
    auto &r = rig();
    Receiver receiver;
    r.events.attach(22, &receiver);
    r.part->raisePlayerEvent(10); // stopDriving's EvPlayer(10)
    const auto original = section("raisePlayerEvent stopDriving");
    require(original == std::vector<std::string>{"raise manager=app+0x38 vtable=EvPlayer id=22 state=10"},
            "the original EvPlayer {22, 10}");
    compare("raisePlayerEvent stopDriving", {"id=22 state=10 subject=NULL"}, receiver.log);
    receiver.log.clear();
    r.part->raisePlayerEvent(9); // startDriving's
    r.part->raisePlayerEvent(8); // updateCarInteraction's (metatype 48 driver)
    require(receiver.log == std::vector<std::string>{"id=22 state=9 subject=NULL", "id=22 state=8 subject=NULL"},
            "EvPlayer state words");
}

// ------------------------------------------------------------------ CControlManager
void controlRows() {
    auto &r = rig();
    r.part->lockControls();
    require(r.controlManager.isLocked(), "CControlManager::lock 0x32d1bd");
    r.part->unlockControls();
    require(!r.controlManager.isLocked(), "CControlManager::unlock 0x32d445");
    // The same calls on a CControlManager driven directly: the part's world callees and handler states equal.
    ControlHost referenceHost;
    RetailEventManager referenceEvents;
    RetailControlManager reference{referenceHost, referenceEvents};
    const auto step = [&](const char *name, const std::function<void()> &viaPart,
                          const std::function<void()> &direct, RetailControlHandlerKind active) {
        r.control.log.clear();
        referenceHost.log.clear();
        viaPart();
        direct();
        require(r.control.log == referenceHost.log && r.controlManager.active() == active &&
                    reference.active() == active,
                std::string(name) + ": the part's call is the CControlManager's\n" + join(r.control.log));
        return r.control.log;
    };
    const auto enter = step("CControlManager::enterCar 0x32d38d(true)", [&] { r.part->enterCar(true); },
                            [&] { reference.enterCar(true); }, RetailControlHandlerKind::driving);
    require(enter.size() >= 5 && enter[enter.size() - 5] == "PlayerTest::startDriving" &&
                enter.back() == "CameraManager::enterMode 2 2 3dcccccd 0",
            "enterCar(true): startDriving ... enterMode(2, vehicle, 0.1f, 0)");
    const auto exit = step("CControlManager::exitCar 0x32d501(true)", [&] { r.part->exitCar(true); },
                           [&] { reference.exitCar(true); }, RetailControlHandlerKind::onFoot);
    require(exit.size() >= 3 && exit[exit.size() - 3] == "CHudManager::walking" &&
                exit.back() == "CameraManager::enterMode 0 1 3e99999a 0",
            "exitCar(true): walking ... enterMode(0, player, 0.3f, 0)");
    const auto noCamera = [](const std::vector<std::string> &log) {
        for (const auto &l : log)
            if (contains(l, "CameraManager"))
                return false;
        return true;
    };
    require(noCamera(step("enterCar(false)", [&] { r.part->enterCar(false); }, [&] { reference.enterCar(false); },
                          RetailControlHandlerKind::driving)) &&
                noCamera(step("exitCar(false)", [&] { r.part->exitCar(false); }, [&] { reference.exitCar(false); },
                              RetailControlHandlerKind::onFoot)),
            "enterCar(false) / exitCar(false) change no camera");
}

// ------------------------------------------------------------------ ScriptManager / lrand48
void scriptRows() {
    auto &r = rig();
    for (bool c : {false, true})
        for (bool s : {false, true}) {
            r.cinematic = c;
            r.skipped = s;
            require(r.part->isInCinematic() == c && r.part->areBlockingCommandsSkipped() == s,
                    "the ScriptManager words are the session's");
        }
    RetailRandom48 reference;
    for (int i = 0; i < 4; ++i)
        require(r.part->lrand48() == static_cast<std::uint32_t>(reference.lrand48()), "lrand48 is the application stream");
    // ScriptManager::playerDrives 0x33d141: no session RetailScriptManager.
    r.vehicle("car_01");
    require(contains(rejection([&] { r.part->playerDrives({}); }), "ScriptManager::playerDrives 0x33d141"),
            "playerDrives(NULL) is a strict stop");
    require(contains(rejection([&] { r.part->playerDrives(r.word("car_01")); }), "ScriptManager::playerDrives 0x33d141"),
            "playerDrives(vehicle) is a strict stop");
    require(throwsType<std::logic_error>([&] { r.part->playerDrives(RetailPlayerObjectWord(9999)); }) &&
                !contains(rejection([&] { r.part->playerDrives(RetailPlayerObjectWord(9999)); }), "AnimObject"),
            "an unknown object word throws first");
}

// ------------------------------------------------------------------ Character / Vehicle / PlayerTest
void characterRows() {
    // Character vt+0xa0 setAnimation on another Character (here the native Player named as the driver word)
    // equals the direct call.
    auto &a = rig();
    auto &b = rig();
    auto &pa = a.placedPlayer({0, 0, 0});
    auto &pb = b.placedPlayer({0, 0, 0});
    // Without a bound timeline the native Character::setAnimation 0x2f1d91 stops at its s_timelineController read;
    // the part reaches exactly that call (same rejection), and leaves the Character as the direct call does.
    const auto viaPart = rejection([&] { a.part->setAnimation(a.word("player"), 30, 1.0f, false, true, false); });
    const auto direct = rejection([&] { pb.setAnimation(30, 1.0f, false, true, false); });
    require(!viaPart.empty() && viaPart == direct && contains(viaPart, "s_timelineController") &&
                pa.isCurrentAnimation(30) == pb.isCurrentAnimation(30),
            "setAnimation(driver) is Character::setAnimation on that Character: " + viaPart);
    require(contains(rejection([&] { a.part->setAnimation({}, 30, 1.0f, false, true, false); }),
                     "RetailPlayerObject::CarHost"),
            "the Player's own setAnimation never reaches the host");
    a.vehicle("car_01");
    a.object("crate");
    require(contains(rejection([&] { a.part->setAnimation(a.word("crate"), 30, 1.0f, false, true, false); }),
                     "is not a Character"),
            "a non-Character driver word throws");
    // The strict stops: each names its original symbol and address.
    for (const auto &[name, call] : std::vector<std::pair<std::string, std::function<void()>>>{
             {"Vehicle::getEnterAnim 0x307e15", [&] { a.part->vehicleFields(a.word("car_01")); }},
             {"Character::positionInVehicle 0x2f4a79", [&] { a.part->positionInVehicle(true); }},
             {"PlayerTest::justStoleCar 0x301759", [&] { a.part->justStoleCar(a.word("car_01")); }}}) {
        const auto message = rejection(call);
        require(contains(message, name) && contains(message, "OG-205 strict stop"), name + " throws naming itself: " + message);
    }
    // justStoleCar(NULL) returns at 0x301764.
    require(rejection([&] { a.part->justStoleCar({}); }).empty(), "justStoleCar(NULL) returns");
    require(contains(rejection([&] { a.part->vehicleFields(a.word("crate")); }), "is not a Vehicle"), "vehicleFields of a non-Vehicle");
    require(contains(rejection([&] { a.part->justStoleCar(a.word("crate")); }), "is not a Vehicle"),
            "justStoleCar of a non-Vehicle");
    // No Player.
    auto &empty = rig();
    require(contains(rejection([&] { empty.part->positionInVehicle(false); }), "no PlayerTest"), "no PlayerTest throws");
    require(contains(rejection([&] { empty.part->initPhysicAttributes(0, 0, {1, 2, 3}); }), "no PlayerTest"),
            "no PlayerTest throws");
}

// ------------------------------------------------------------------ PhysicAttributes::Init 0x3200f9
void physicsRows() {
    auto &a = rig();
    auto &b = rig();
    auto &pa = a.placedPlayer({0, 0, 0});
    auto &pb = b.placedPlayer({0, 0, 0});
    const std::array<float, 3> position{25.5f, 30.25f, 10.0f};
    a.part->initPhysicAttributes(0, 0, position);
    pb.characterPhysics()->actor().heightController().init(0, 0, position);
    const auto &sa = pa.characterPhysics()->actor().heightController().state(0);
    const auto &sb = pb.characterPhysics()->actor().heightController().state(0);
    require(sa.triangle.buffer == 0 && sa.triangle.indexOffset == 0 && sa.cached == position && sa.hasHeightmap,
            "Init selects (material, triangle) at the position");
    require(sa.triangle.buffer == sb.triangle.buffer && sa.triangle.indexOffset == sb.triangle.indexOffset &&
                sa.vertices == sb.vertices && sa.normal == sb.normal && sa.cached == sb.cached &&
                sa.changed == sb.changed,
            "initPhysicAttributes is RetailHeightController::init on PhysicInfo[0]");
    // An s_heightmap triangle that does not exist: the native owner's validation.
    require(!rejection([&] { a.part->initPhysicAttributes(4, 0, position); }).empty(), "an unknown buffer throws");
}
} // namespace

int main() {
    try {
        require(!rejection([] {
                     RetailCameraManager camera;
                     RetailRandom48 random;
                     RetailWorldPlayerScript bad(RetailWorldPlayerScriptOwners{
                         {}, {}, {}, {}, {}, camera, {}, random});
                 }).empty(),
                "the part needs every owner");
        cameraRows();
        eventRows();
        controlRows();
        scriptRows();
        characterRows();
        physicsRows();
    } catch (const std::exception &e) {
        std::cerr << "world_host_player_script_test: " << e.what() << '\n';
        return 1;
    }
    std::cout << "K07 player script checks passed (" << checks << ")\n";
    return 0;
}
