// OG-205 (K07): RetailWorldPlayerScript, the script / control / camera / event / other-Character side of the Player
// host (world_host_player_script.h). world_host_player_script_original.inc is the original ARM code run under unicorn
// (port/build/reviews/OG-205/og205_oracle.py): CameraManager::setTouchScreenInputs 0x331de5, PlayerTest::
// finishedStopDriving 0x301ea0..0x301eb2 (enterMode(0, this + 4, 0.0f, 1)) and PlayerTest::stopDriving
// 0x304810..0x30482c (the EvPlayer {22, 10} raised on Application +0x38). The test drives the part over a native
// Player (RetailPlayerObject), native Vehicles / LevelObjects, a native RetailControlManager / RetailEventManager, the
// application RetailCameraManager with the OG-173 RetailPlayerCameraHost, a RetailRandom48 stream and the Player's
// PhysicAttributes height controller, and requires the original rows, the native owners' state (each compared with
// the same call made on the owner directly) and the explicit-throw boundaries.
// OG-318: world_host_player_script_seat.inc is the original Character::positionInVehicle 0x2f4a79 on the Player
// (port/build/reviews/OG-318/og318_oracle.py, 240 cases); the vehicleFields / playerDrives / positionInVehicle rows
// run over Vehicles that Vehicle::Load (RetailVehicle::load with the OG-273 unpooled scene block) loaded.
// OG-326: world_host_player_script_stolen.inc is the original PlayerTest::justStoleCar 0x301759
// (port/build/reviews/OG-326/og326_oracle.py, 129 cases), run over loaded Vehicles and a RetailAchievementState.
#include "world_host_player_script.h"

#include "bres_animation.h"
#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_achievements.h"
#include "retail_actor_graph.h"
#include "retail_actor_physics.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_collada_animator.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_mission.h"
#include "retail_player_camera.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_trail.h"
#include "retail_vehicle.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "world_session_strict_hosts.h"

#include "Box2D.h"

#include <algorithm>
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
const OracleLine seatOracle[] = {
#include "world_host_player_script_seat.inc"
};
const OracleLine stolenOracle[] = {
#include "world_host_player_script_stolen.inc"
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
        if (path == carModel) { // OG-318: the nodes the OG-273 unpooled Load block finds
            const auto add = [&](const std::string &name, int parent, const std::array<float, 3> &t) {
                CityNode n{};
                n.name = name;
                n.parent = parent;
                n.translation = t;
                n.rotation = {0, 0, 0, 1};
                n.scale = {1, 1, 1};
                source->model.nodes.push_back(n);
            };
            add("car_body-node", -1, {0, 0, 0});
            add("dummy_door_front_left-node", 0, {95.5f, 12.25f, 41.0f});
            add("dummy_door_front_right-node", 0, {-97.25f, 11.5f, 39.5f});
            add("shadow-node", -1, {0, 0, 0});
            add("shadow-child", 3, {0, 0, 0});
            source->model.visualScenes.push_back({"visual", "visual", 0, source->model.nodes.size()});
            return std::make_shared<RetailActorScene>(std::shared_ptr<const RetailActorSceneSource>(source));
        }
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
    static constexpr const char *carModel = "./og318_car.bdae";
};
// The door clips of setDoorAnim 0x30a52d (the Load door animators), as tests/retail_vehicle.cpp.
std::shared_ptr<CityAnimationLibrary> doorLibrary() {
    auto library = std::make_shared<CityAnimationLibrary>();
    library->path = "./door.bdae";
    library->commonCacheMetadata = 0;
    library->animationCount = 1;
    CityAnimationLibraryTrack track{0, "source", "door-node", CityAnimationTransform::translation, 1, 0, 1,
                                    {{0, {0, 0, 0, 0}}, {300, {1, 0, 0, 0}}}};
    library->tracks.push_back(track);
    library->clips.push_back({"car_open_door", 100, {}, CityAnimationSource{0, 0, 100}});
    library->clips.push_back({"car_close_door", 100, {}, CityAnimationSource{1, 100, 200}});
    library->clips.push_back({"car_exit_car", 100, {}, CityAnimationSource{2, 200, 300}});
    return library;
}
struct NoCarSounds final : CarSoundCallbacks {
    bool isSoundPlaying(int, int) override { throw std::logic_error("no car sounds in the K07 fixtures"); }
    int play(int, bool, float, float) override { throw std::logic_error("no car sounds in the K07 fixtures"); }
    void stop(int, int) override { throw std::logic_error("no car sounds in the K07 fixtures"); }
    void setPitch(int, int, float) override { throw std::logic_error("no car sounds in the K07 fixtures"); }
    void setVolume(int, int, float) override { throw std::logic_error("no car sounds in the K07 fixtures"); }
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
    NoCarSounds sounds;
    const RetailLevelObject *player() override;
    RetailTrailManager &trailManager() override { return trails; }
    // OG-318: Vehicle::Load over the test scene: the OG-273 unpooled block (RetailVehicle::loadUnpooledScene) with
    // real door animators; no explosion animator (loadExplosion keeps NULL), no textures / root record, and no
    // finishLoadScene work (the K09 skinning / interior callees are not part of the K07 reads).
    void loadScene(RetailVehicle &v, RetailActorScene &scene, const CityVehicleDefinition &) override {
        v.loadUnpooledScene(scene);
    }
    void finishLoadScene(RetailVehicle &, RetailActorScene &) override {}
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource) override {
        if (resource == "./anim_car_explode.bdae")
            return nullptr;
        return RetailColladaAnimator::create(doorLibrary());
    }
    const void *texture(const std::string &) override { return nullptr; }
    void *rootRecord(RetailActorScene &) override { return nullptr; }
    CarSoundCallbacks &carSoundCallbacks() override { return sounds; }
};
// OG-318: the K29 callees of ScriptManager::playerDrives 0x33d141 (+0x34 AnimObject::SetAnim, MenuManager::setText),
// recorded; every other K29 row is not reached.
struct ScriptHost final : RetailScriptManagerHost {
    std::vector<std::string> log;
    [[noreturn]] static void no(const char *what) { throw std::logic_error(std::string("K29 row not reached: ") + what); }
    std::int32_t vehicleNameAnimation() override { no("vehicleNameAnimation"); }
    bool vehicleNameAnimationOver() override { no("vehicleNameAnimationOver"); }
    void updateVehicleNameAnimation(std::int32_t) override { no("updateVehicleNameAnimation"); }
    void setVehicleNameAnimation(std::int32_t animation) override { log.push_back(fmt("SetAnim %d", animation)); }
    void setText(std::int32_t slot, std::int32_t text) override { log.push_back(fmt("setText %d %d", slot, text)); }
    std::int32_t textId(std::int32_t) override { no("textId"); }
    std::optional<std::int32_t> playerVehicleNameText() override { no("playerVehicleNameText"); }
    std::int32_t cinematicState() override { no("cinematicState"); }
    void setInCutscene() override { no("setInCutscene"); }
    void updateSkipButton() override { no("updateSkipButton"); }
    bool skipButtonTouched() override { no("skipButtonTouched"); }
    void checkScreenPress() override { no("checkScreenPress"); }
    void setBarsAnimation(std::int32_t) override { no("setBarsAnimation"); }
    std::int32_t barsAnimation() override { no("barsAnimation"); }
    bool barsAnimationOver() override { no("barsAnimationOver"); }
    void updateBars(std::int32_t) override { no("updateBars"); }
    void setManagerState(std::int32_t) override { no("setManagerState"); }
    std::uint32_t playerFlags() override { no("playerFlags"); }
    bool playerUnknown424() override { no("playerUnknown424"); }
    std::int32_t missionState() override { no("missionState"); }
    void enterFailure() override { no("enterFailure"); }
    void missionUpdate(std::int32_t) override { no("missionUpdate"); }
    bool hasNewCompletedAchievements() override { no("hasNewCompletedAchievements"); }
    void showNextAchievement() override { no("showNextAchievement"); }
    void hideAchievement() override { no("hideAchievement"); }
    bool tutorialsEnabled() override { no("tutorialsEnabled"); }
    std::int32_t menuDepth() override { no("menuDepth"); }
    bool hudMessageDisplayed() override { no("hudMessageDisplayed"); }
    bool playerFlag383() override { no("playerFlag383"); }
    bool hudWeaponVisible() override { no("hudWeaponVisible"); }
    void showWeaponTutorial() override { no("showWeaponTutorial"); }
    std::int32_t introAnimation() override { no("introAnimation"); }
    bool introAnimationOver() override { no("introAnimationOver"); }
    void updateIntroAnimation(std::int32_t) override { no("updateIntroAnimation"); }
    bool updateRevive(std::int32_t) override { no("updateRevive"); }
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
    // OG-318: the application ScriptManager and its K29 host (bound on request).
    bool scriptManagerBound = false;
    RetailScriptManager scriptManager;
    ScriptHost scriptHost;
    // OG-326: the session's AchievementManager state (bound on request).
    RetailAchievementState *achievements = nullptr;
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
            random,
            [this]() { return scriptManagerBound ? &scriptManager : nullptr; },
            [this]() -> RetailScriptManagerHost * { return scriptManagerBound ? &scriptHost : nullptr; },
            [this]() { return achievements; }});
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
    // OG-318: a Vehicle that Vehicle::Load loaded (RetailVehicle::load, not enabled: no CreateBody).
    RetailVehicle &loadedVehicle(const std::string &name, const std::array<float, 3> &position,
                                 const std::array<float, 3> &rotation, bool low, std::int32_t vehicleIndex) {
        auto &slot = *new std::shared_ptr<RetailVehicle>(std::make_shared<RetailVehicle>(level, *world, vehicleHost));
        CityVehicleDefinition d{};
        d.name = name;
        d.model = Scenes::carModel;
        d.objectFields = {2, 0, 0, -1};
        d.poolSize = 1;
        d.position = position;
        d.rotation = rotation;
        d.scale = {1, 1, 1};
        d.vehicleWords.fill(0);
        d.vehicleWords[(80 - 72) / 4] = vehicleIndex; // +0x1a8
        d.vehicleWords[(112 - 72) / 4] = 0x14000;     // entryAnimationScale 1.25 (+308)
        d.vehicleWords[(120 - 72) / 4] = 0x18000;     // doorAnimationScale 1.5 (+312)
        d.vehicleWords[(176 - 72) / 4] = 99;          // no Init*Sounds
        d.textFields[84] = low ? "car_close_door_low" : "car_close_door_hi";
        d.textFields[108] = low ? "car_enter_car_low" : "car_enter_car_hi";
        d.textFields[116] = low ? "car_exit_car_low" : "car_exit_car_hi";
        d.textFields[132] = "./door_left.bdae";
        d.textFields[172] = "./door_right.bdae";
        slot->load(d, 3, factory);
        slot->sceneNode()->root().updateAbsolutePosition(true);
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
    // ScriptManager::playerDrives 0x33d141 (OG-318): unbound owners throw naming the callee.
    r.vehicle("car_01");
    require(contains(rejection([&] { r.part->playerDrives({}); }), "unbound host: ScriptManager::playerDrives 0x33d141"),
            "playerDrives without the application ScriptManager throws");
    r.scriptManagerBound = true;
    const auto drives = [&](RetailPlayerObjectWord word, bool cinematic) {
        r.scriptHost.log.clear();
        r.cinematic = cinematic;
        r.part->playerDrives(word);
        return r.scriptHost.log;
    };
    using Log = std::vector<std::string>;
    // 0x33d154..0x33d170: SetAnim(-1) on +0x34, +0x50 = 0, MenuManager::setText(0, -1, 0).
    r.scriptManager.playerDrives(r.scriptHost, 4, false); // a running name timer
    require(drives({}, true) == Log{"SetAnim -1", "setText 0 -1"} && r.scriptManager.vehicleNameTimer() == 0,
            "playerDrives(NULL): reset (isInCinematic not asked)");
    r.loadedVehicle("named", {0, 0, 0}, {0, 0, 0}, false, 7);
    r.loadedVehicle("plain", {0, 0, 0}, {0, 0, 0}, true, -1);
    // 0x33d176..0x33d18a: +0x1a8 != -1: SetAnim(25), +0x50 = 3000.
    require(drives(r.word("named"), false) == Log{"SetAnim 25"} && r.scriptManager.vehicleNameTimer() == 3000,
            "playerDrives(vehicle 7): SetAnim(0x19), timer 0xbb8");
    // +0x1a8 == -1 (`adds r3, #1; beq`): nothing.
    require(drives(r.word("plain"), false).empty() && r.scriptManager.vehicleNameTimer() == 3000,
            "playerDrives(vehicle -1): no call, no store");
    // In a cinematic: the reset path, the +0x1a8 word unread.
    require(drives(r.word("named"), true) == Log{"SetAnim -1", "setText 0 -1"} && r.scriptManager.vehicleNameTimer() == 0,
            "playerDrives(vehicle) in a cinematic: reset");
    r.cinematic = false;
    r.scriptHost.log.clear();
    require(throwsType<std::logic_error>([&] { r.part->playerDrives(RetailPlayerObjectWord(9999)); }) &&
                r.scriptHost.log.empty(),
            "an unknown object word throws before any K29 call");
    r.object("crate");
    require(contains(rejection([&] { r.part->playerDrives(r.word("crate")); }), "is not a Vehicle") &&
                r.scriptHost.log.empty(),
            "playerDrives of a non-Vehicle throws before any K29 call");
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

// ------------------------------------------------------------------ Character::positionInVehicle 0x2f4a79 (OG-318)
std::vector<float> floats(const std::string &text, std::size_t count) {
    std::vector<float> out;
    std::size_t at = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto value = static_cast<std::uint32_t>(std::stoul(text.substr(at, 8), nullptr, 16));
        float f;
        std::memcpy(&f, &value, 4);
        out.push_back(f);
        at += 9;
    }
    return out;
}
std::string hexes(const float *values, std::size_t count) {
    std::string out;
    for (std::size_t i = 0; i < count; ++i)
        out += (i ? " " : "") + fmt("%08x", bits(values[i]));
    return out;
}
void seatOracleRows() {
    std::map<std::string, std::vector<std::string>> cases;
    std::vector<std::string> order;
    for (const auto &l : seatOracle) {
        if (!cases.count(l.section))
            order.emplace_back(l.section);
        cases[l.section].emplace_back(l.line);
    }
    require(order.size() == 240, "240 original positionInVehicle cases");
    std::size_t lefts = 0, lows = 0;
    for (const auto &name : order) {
        const auto &rows = cases[name];
        int left = -1, low = -1;
        require(std::sscanf(rows.at(0).c_str(), "in left=%d low=%d", &left, &low) == 2, name + ": inputs");
        const auto take = [&](std::size_t row, const std::string &prefix, std::size_t count) {
            require(rows.at(row).rfind(prefix, 0) == 0, name + ": " + prefix);
            return floats(rows[row].substr(prefix.size()), count);
        };
        const auto m = take(1, "in matrix ", 16);
        const auto right = take(2, "in right ", 3);
        const auto front = take(3, "in front ", 3);
        const auto leftDoor = take(4, "in leftDoor ", 3);
        const auto rightDoor = take(5, "in rightDoor ", 3);
        std::array<float, 16> matrix{};
        std::copy(m.begin(), m.end(), matrix.begin());
        const auto vec3 = [](const std::vector<float> &v) { return std::array<float, 3>{v[0], v[1], v[2]}; };
        // The K07 positionInVehicle sequence with the helpers' values.
        std::vector<std::string> port{"Vehicle sceneNode getAbsoluteTransformation"};
        if (!left) {
            const auto q = retailCharacterSeatRotation(matrix);
            port.push_back("Player sceneNode setRotation " + hexes(q.data(), 4));
        }
        port.emplace_back("Vehicle::isLowVehicle");
        port.emplace_back(left ? "door left getAbsolutePosition" : "door right getAbsolutePosition");
        port.emplace_back("Vehicle GetRight");
        port.emplace_back("Vehicle GetFront");
        port.emplace_back("Character::isPlayer");
        const auto p = retailCharacterSeatPosition(left != 0, low != 0, vec3(left ? leftDoor : rightDoor), vec3(right),
                                                   vec3(front));
        port.push_back("Player SetPosition " + hexes(p.data(), 3));
        compare(name, std::vector<std::string>(rows.begin() + 6, rows.end()), port);
        lefts += left != 0;
        lows += low != 0;
    }
    require(lefts == 120 && lows == 120, "both sides and both heights covered");
}

void seatRows() {
    // The Player in a loaded Vehicle: K07 positionInVehicle reads the Vehicle owners and sets the Player.
    for (bool low : {true, false})
        for (bool left : {true, false}) {
            auto &r = rig();
            auto &player = r.placedPlayer({10, 20, 30});
            auto &v = r.loadedVehicle("car", {1250.5f, -340.25f, 17.75f}, {0.0f, 0.0f, low ? 37.0f : 212.5f}, low, 3);
            player.carState().vehicle = r.word("car"); // Character +188
            const auto rotationBefore = player.sceneNode()->root().rotation();
            r.part->positionInVehicle(left);
            const auto &pooled = v.pooledScene();
            require(pooled.leftDoor && pooled.rightDoor, "Load found the door dummies");
            const auto &dm = (left ? pooled.leftDoor : pooled.rightDoor)->absolute();
            const auto expected =
                retailCharacterSeatPosition(left, low, {dm[12], dm[13], dm[14]}, v.getRight(), v.getFront());
            require(player.getPosition() == expected,
                    fmt("positionInVehicle(%d) low=%d: SetPosition of the seat (%g %g %g)", left, low, expected[0],
                        expected[1], expected[2]));
            const auto rotation = player.sceneNode()->root().rotation();
            if (left)
                require(rotation == rotationBefore, "the left side sets no rotation");
            else
                require(rotation == retailCharacterSeatRotation(v.sceneNode()->root().absolute()),
                        "the right side: setRotation(set(0, 0, pi / 2) * the Vehicle transform)");
        }
    // On foot (+188 NULL): the original NULL dereference.
    {
        auto &r = rig();
        r.placedPlayer({0, 0, 0});
        require(throwsType<RetailPlayerNullDereference>([&] { r.part->positionInVehicle(true); }),
                "positionInVehicle without a Vehicle is a NULL dereference");
    }
    // A Vehicle before Load: the right side's setRotation runs, then isLowVehicle's strcmp of the unwritten +284.
    {
        auto &r = rig();
        auto &player = r.placedPlayer({0, 0, 0});
        auto &v = r.vehicle("bare");
        player.carState().vehicle = r.word("bare");
        const auto message = rejection([&] { r.part->positionInVehicle(false); });
        require(!message.empty() && player.sceneNode()->root().rotation() ==
                                        retailCharacterSeatRotation(v.sceneNode()->root().absolute()),
                "setRotation precedes isLowVehicle: " + message);
        require(rejection([&] { r.part->positionInVehicle(false); }) == rejection([&] { (void)v.isLowVehicle(); }),
                "the pre-Load stop is RetailVehicle::isLowVehicle's");
        // A word that holds a non-Vehicle.
        r.object("crate");
        player.carState().vehicle = r.word("crate");
        require(contains(rejection([&] { r.part->positionInVehicle(true); }), "is not a Vehicle"), "+188 is a Vehicle*");
    }
}

// ------------------------------------------------------------------ Vehicle field reads (OG-318)
void vehicleFieldRows() {
    auto &r = rig();
    auto &player = r.placedPlayer({0, 0, 0});
    auto &low = r.loadedVehicle("low", {0, 0, 0}, {0, 0, 0}, true, 5);
    auto fields = r.part->vehicleFields(r.word("low"));
    require(fields.enterAnim == "car_enter_car_low" && fields.exitAnim == "car_exit_car_low" &&
                fields.closeDoorAnim == "car_close_door_low" && retailVehicleIsLow(fields) == low.isLowVehicle(),
            "getEnterAnim / getExitAnim / getCloseDoorAnim are the Load words");
    require(fields.leftDoorClosed && fields.rightDoorClosed && !fields.driver && fields.entryAnimationScale == 1.25f &&
                fields.doorAnimationScale == 1.5f && !fields.immobilized,
            "Vehicle(int) door words, NULL driver, Load scales, +1006 clear");
    // closeDoor 0x30a58d: the transition byte only, the closed words unchanged.
    low.closeDoor(true);
    fields = r.part->vehicleFields(r.word("low"));
    require(fields.leftDoorClosed == low.isDoorClosed(true) && fields.rightDoorClosed == low.isDoorClosed(false),
            "isDoorClosed(left) +1002 / (right) +1003");
    // +0x2b8: Vehicle::setDriver's identity, issued as the Player's word.
    low.setDriver(&player, nullptr);
    require(r.part->vehicleFields(r.word("low")).driver == r.word("player"), "the driver word is the Player's identity");
    auto &hi = r.loadedVehicle("hi", {0, 0, 0}, {0, 0, 0}, false, 6);
    require(r.part->vehicleFields(r.word("hi")).enterAnim == "car_enter_car_hi" && !hi.isLowVehicle(), "a hi Vehicle");
    // Before Load the text words are unwritten.
    r.vehicle("bare");
    const auto message = rejection([&] { r.part->vehicleFields(r.word("bare")); });
    require(contains(message, "Vehicle::getEnterAnim 0x307e15") && contains(message, "unwritten"),
            "vehicleFields before Load: " + message);
    r.object("crate");
    require(contains(rejection([&] { r.part->vehicleFields(r.word("crate")); }), "is not a Vehicle"),
            "vehicleFields of a non-Vehicle");
    require(throwsType<RetailPlayerNullDereference>([&] { r.part->vehicleFields({}); }), "vehicleFields(NULL)");
}

// ------------------------------------------------------------------ PlayerTest::justStoleCar 0x301759 (OG-326)
RetailAchievements stolenCatalog() {
    RetailAchievements catalog;
    catalog.stats.resize(30); // stats 21 (cars stolen) and 29 (the stolen-type mask)
    return catalog;
}
void stolenOracleRows() {
    std::map<std::string, std::vector<std::string>> cases;
    std::vector<std::string> order;
    for (const auto &l : stolenOracle) {
        if (!cases.count(l.section))
            order.emplace_back(l.section);
        cases[l.section].emplace_back(l.line);
    }
    require(order.size() == 129, "129 original justStoleCar cases");
    auto &r = rig();
    r.placedPlayer({0, 0, 0});
    RetailAchievementState state(stolenCatalog());
    r.achievements = &state;
    std::size_t recorded = 0;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto &name = order[i];
        const auto &rows = cases[name];
        int vehicle = 0, stolen = 0, named = 0, index = 0;
        unsigned flags = 0;
        require(std::sscanf(rows.at(0).c_str(), "in vehicle=%d stolen=%d named=%d flags=%x index=%d", &vehicle, &stolen,
                            &named, &flags, &index) == 5,
                name + ": inputs");
        const std::vector<std::string> expected(rows.begin() + 1, rows.end());
        std::vector<std::string> port;
        const auto before = std::make_pair(state.stat(21), state.stat(29));
        if (!vehicle) {
            r.part->justStoleCar({}); // 0x301764 returns
        } else {
            const auto label = fmt("stolen_%zu", i);
            auto &v = r.loadedVehicle(label, {0, 0, 0}, {0, 0, 0}, false, index);
            if (!named)
                v.releaseName();
            v.aiFlags() = flags;
            if (stolen)
                v.setHasBeenStolen();
            // The Vehicle is not enabled (no CreateBody): resetPreviousPos stops at its +632 body read, after the
            // +0x1f8 store, which marks the call.
            const auto message = rejection([&] { r.part->justStoleCar(r.word(label)); });
            if (state.stat(21) != before.first) {
                // recordCarStolen(id): the same effect as the native owner's own call with the original argument.
                RetailAchievementState reference(stolenCatalog());
                reference.setStat(21, before.first);
                reference.setStat(29, before.second);
                const auto found = std::find_if(expected.begin(), expected.end(), [](const std::string &row) {
                    return row.rfind("AchievementManager::recordCarStolen ", 0) == 0;
                });
                require(found != expected.end(), name + ": the port recorded a stolen car the original does not");
                const int id = std::stoi(found->substr(std::strlen("AchievementManager::recordCarStolen ")));
                reference.recordCarStolen(id);
                require(state.stat(21) == reference.stat(21) && state.stat(29) == reference.stat(29),
                        name + ": recordCarStolen effect");
                require(v.getUniqueId() == id, name + ": Vehicle::getUniqueId 0x307fb5");
                port.push_back(fmt("AchievementManager::recordCarStolen %d", id));
                ++recorded;
            }
            require(state.stat(29) == before.second || state.stat(21) != before.first, name + ": stat 29 alone changed");
            if (contains(message, "Vehicle::resetPreviousPos 0x309d2d"))
                port.emplace_back("Vehicle::resetPreviousPos this");
            else
                require(false, name + ": unexpected justStoleCar result: " + message);
            port.push_back(fmt("= +0x1f8 %d", v.hasBeenStolen() ? 1 : 0));
        }
        compare(name, expected, port);
    }
    require(recorded == 16, "16 recorded cases (not stolen, unnamed, flags344 bit 0x10000 clear)");

    // The achievements owner unbound: recordCarStolen throws before any store.
    auto &u = rig();
    u.placedPlayer({0, 0, 0});
    auto &v = u.loadedVehicle("plain", {0, 0, 0}, {0, 0, 0}, false, 12340);
    v.releaseName();
    const auto message = rejection([&] { u.part->justStoleCar(u.word("plain")); });
    require(contains(message, "unbound host: AchievementManager::recordCarStolen 0x345a79") && !v.hasBeenStolen(),
            "justStoleCar without the session's achievements throws before setHasBeenStolen: " + message);
    // A named Vehicle never reaches the owner (no achievements needed).
    auto &named = u.loadedVehicle("named", {0, 0, 0}, {0, 0, 0}, false, 12340);
    require(contains(rejection([&] { u.part->justStoleCar(u.word("named")); }), "Vehicle::resetPreviousPos 0x309d2d") &&
                named.hasBeenStolen(),
            "a named Vehicle: setHasBeenStolen, resetPreviousPos");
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
        seatOracleRows();
        seatRows();
        vehicleFieldRows();
        stolenOracleRows();
    } catch (const std::exception &e) {
        std::cerr << "world_host_player_script_test: " << e.what() << '\n';
        return 1;
    }
    std::cout << "K07 player script checks passed (" << checks << ")\n";
    return 0;
}
