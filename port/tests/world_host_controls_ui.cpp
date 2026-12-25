// OG-215 (K44): RetailWorldControlsUi, the ScriptManager / CHudManager / CameraManager / SoundManager /
// MenuManager / tutorial and development-key callees of the control code (world_host_controls_ui.h).
// world_host_controls_ui_original.inc is the original ARM code run under unicorn
// (port/build/reviews/OG-215/og215_oracle.py): CControlManager::exitCombat 0x32d1ed, enterCombat 0x32d4cd,
// exitCar 0x32d501 and enterCar 0x32d38d (their K44 callees recorded, the handlers' activate / deactivate
// stubbed), FPSCamera::zoom(int) 0x333f59, FPSCamera::incVerticalAngle 0x333db9, CDrivingControlHandler::
// onEvent's getRace / Race::getState read, SoundManager::pauseAllSounds 0x353349 and the on-foot skip-cutscene
// branch of COnFootControlHandler::onEvent 0x32ed9a.
// The test drives the part over a native Player (RetailPlayerObject), the application RetailCameraManager with
// the OG-173 RetailPlayerCameraHost (a test K24 world gives the Vehicle its identity), a native RetailAudio over
// a recording media backend with the K12 RetailWorldSound, a native RetailMenuManager, RetailApplicationStates
// and a recording tutorial owner; the CControlManager rows run on the native RetailControlManager through a
// test RetailControlHost whose K44 rows are the part. The HUD rows (CHudManager::walking / driving over the K11
// RetailWorldHud) need huds.bsprite: they run with --assets.
#include "world_host_controls_ui.h"

#include "IFileStream.h"
#include "bres_animation.h"
#include "metatype_loader.h"
#include "navigation_loader.h"
#include "filesystem.h"
#include "retail_actor_animation.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_character_target.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_gs3d_orientation.h"
#include "retail_height.h"
#include "retail_hud.h"
#include "retail_menu.h"
#include "retail_player_camera.h"
#include "retail_player_object.h"
#include "retail_player_test_words.h"
#include "retail_random48.h"
#include "retail_session.h"
#include "retail_sprite.h"
#include "retail_state_machine.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "world_host_boundary.h"
#include "world_host_hud.h"
#include "world_host_sound.h"
#include "world_host_wanted.h"
#include "world_session_strict_hosts.h"

#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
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
#include "world_host_controls_ui_original.inc"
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
        throw std::runtime_error("K44 mismatch: " + name + "\n  original:\n" + join(expected) + "  port:\n" + join(port));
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
std::uint32_t bits(float value) {
    std::uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
float fromBits(std::uint32_t value) {
    float out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}

// ---- LevelObject world (genuine owners, test-owned lock / highlight), as tests/world_host_controls_foot.cpp.
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K44 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K44 fixtures");
    }
};
struct PoolTimer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
// Application +0x24 device vt+0x38 getTimer (recorded by the Rig), vt+0x8 getRealTime.
struct DeviceTimer final : RetailScenePoolTimer {
    std::vector<std::string> *trace = nullptr;
    std::uint32_t now = 0;
    std::uint32_t getRealTime() override {
        trace->push_back("getRealTime");
        return now;
    }
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *who = nullptr;
    RetailCharacter *player() override { return who; }
    bool inCinematic() override { return false; }
};
struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K44 fixtures"); }
};
// The Vehicle object of the Player's vehicle name (PlayerTest::getVehicle's non-NULL answer).
struct CarObject final : RetailCharacterVehicle {
    void setDriver(RetailCharacter *) override { throw std::logic_error("CarObject::setDriver"); }
    bool isLowVehicle() override { throw std::logic_error("CarObject::isLowVehicle"); }
    std::int32_t seatedAnimation() override { throw std::logic_error("CarObject::seatedAnimation"); }
    RetailActorHeadingPoint getPosition() override { throw std::logic_error("CarObject::getPosition"); }
    RetailActorHeadingPoint getRight() override { throw std::logic_error("CarObject::getRight"); }
    RetailActorHeadingPoint getFront() override { throw std::logic_error("CarObject::getFront"); }
    RetailSceneMatrix absoluteTransformation() override { throw std::logic_error("CarObject::absoluteTransformation"); }
    RetailActorHeadingPoint leftDoorAbsolutePosition() override { throw std::logic_error("CarObject::leftDoor"); }
    RetailActorHeadingPoint rightDoorAbsolutePosition() override { throw std::logic_error("CarObject::rightDoor"); }
    RetailLevelObject *driver() override { throw std::logic_error("CarObject::driver"); }
};
// The K20 Vehicle LevelObject behind the seat.
struct VehicleObject final : RetailLevelObject {
    using RetailLevelObject::RetailLevelObject;
};
struct Rig;
struct PlayerHost final : StrictPlayerObjectHost, RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
    Rig *rig = nullptr;
    bool vehicleExists = true;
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
    std::int32_t mode() override { return 0; } // CameraManager +0x10 (the PlayerTest ctor's _SetTarget reads it)
    void enterMode(std::int32_t, RetailTargetEntity &, float, bool) override {
        throw std::logic_error("PlayerTest enterMode (not reached)");
    }
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord) override {
        return vehicleExists ? std::make_shared<CarObject>() : nullptr;
    }
};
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
// The GLMediaPlayer endpoints; u140 is SoundManager +0x8c at the call (as tests/world_host_sound.cpp).
struct Media final : RetailMediaBackend {
    std::vector<std::string> *rows = nullptr;
    const RetailAudio *audio = nullptr;
    void log(const std::string &row) {
        if (rows)
            rows->push_back(row);
    }
    void playBig(unsigned id, float volume, bool loop) override {
        log(fmt("playBig %u %08x %d u140=%d", id, bits(volume), loop ? 1 : 0, audio && audio->unknown140() ? 1 : 0));
    }
    void setVolumeBig(unsigned id, float volume) override { log(fmt("setVolumeBig %u %08x", id, bits(volume))); }
    void stopBig(unsigned id) override { log(fmt("stopBig %u", id)); }
    void stopAll() override { log("nativeStopAllSounds"); }
    void setPitch(unsigned, float) override { throw std::logic_error("the Android SoundManager has no pitch"); }
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};
std::vector<std::string> soundNames() {
    std::vector<std::string> names;
    for (int id = 0; id < 274; ++id)
        names.push_back(fmt(id < 53 ? "m_track_%03d_wav" : "sfx_%03d_wav", id));
    return names;
}
// One SoundManager (RetailAudio) and the session's K12 view over it.
struct Sound {
    std::vector<std::string> rows;
    Media *media;
    RetailAudio audio;
    RetailWorldSound sound{RetailWorldSoundOwners{
        audio, []() -> RetailWorldHud & { throw std::logic_error("no HUD in the K44 sound fixtures"); },
        []() { return false; },
        []() -> RetailWorldVehicleScene & { throw std::logic_error("no K08 part in the K44 fixtures"); }}};
    Sound() : Sound(std::make_unique<Media>()) {}
    explicit Sound(std::unique_ptr<Media> backend) : media(backend.get()), audio(soundNames(), std::move(backend)) {
        media->audio = &audio;
        media->rows = &rows;
    }
};
// MenuManager's state machine and its sounds (as tests/world_host_kinds.cpp).
struct TestMenuHost final : StrictMenuHost {
    std::vector<std::string> stack;
    std::vector<std::int32_t> sounds;
    std::int32_t depth() override { return static_cast<std::int32_t>(stack.size()); }
    void pushState(const char *name) override { stack.emplace_back(name); }
    void popState() override { stack.pop_back(); }
    std::string currentStateName() override { return stack.empty() ? std::string() : stack.back(); }
    void refreshCurrentState() override {}
    void playSound(std::int32_t id) override { sounds.push_back(id); }
};
struct RecordingTutorial final : RetailWorldWantedTutorial {
    std::vector<std::array<std::int32_t, 2>> ids;
    void setTutorialIds(std::int32_t a, std::int32_t b) override { ids.push_back({a, b}); }
    void pushBlockingTutorial() override { throw std::logic_error("GSBlockingTutorial is not a K44 callee"); }
};
// The K24 world half of the camera host: the Vehicle LevelObject's camera identity (5). Its other rows are
// the vehicle camera's update callees, outside these fixtures.
constexpr RetailCameraObject vehicleCameraObject = 5;
struct CameraWorld final : RetailPlayerCameraWorld {
    const RetailLevelObject *vehicle = nullptr;
    [[noreturn]] static void k24(const char *what) { throw std::logic_error(std::string("K24 ") + what + " (not reached)"); }
    RetailCameraObject identity(RetailLevelObject &object) override {
        if (&object != vehicle)
            k24("identity of another LevelObject");
        return vehicleCameraObject;
    }
    std::shared_ptr<RetailLevelObject> vehicleObject;
    std::shared_ptr<RetailLevelObject> object(RetailCameraObject id) override {
        if (id != vehicleCameraObject)
            k24("object of another identity");
        return vehicleObject;
    }
    std::int32_t velocityDirection(RetailCameraObject) override { k24("velocityDirection"); }
    float speed(RetailCameraObject) override { k24("speed"); }
    RetailCameraVector basisX(RetailCameraObject) override { k24("basisX"); }
    RetailCameraVector basisY(RetailCameraObject) override { k24("basisY"); }
    RetailCameraVehicleSettings vehicleSettings(RetailCameraObject) override { k24("vehicleSettings"); }
    void vehicleCameraEnter(RetailCameraObject) override { k24("vehicleCameraEnter"); }
    void fpsEnter(RetailPlayerObject &) override { k24("fpsEnter"); }
    void fpsExit(RetailPlayerObject &) override { k24("fpsExit"); }
    bool menuConsumedCursors() override { k24("menuConsumedCursors"); }
    std::vector<RetailCameraTouchPoint> touchPoints() override { k24("touchPoints"); }
    void rotatePlayer(float) override { k24("rotatePlayer"); }
    void setListener(const RetailCameraVector &, const RetailCameraVector &, const RetailCameraVector &) override {
        k24("setListener");
    }
    std::int32_t lrand48() override { k24("lrand48"); }
    float cameraShakeTimer() override { k24("cameraShakeTimer"); }
    void setCameraShakeTimer(float) override { k24("setCameraShakeTimer"); }
};
b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}

struct Rig final : RetailControlsUiOwners {
    // ---- LevelObject world
    RetailActorGraph graph;
    PoolTimer poolTimer;
    RetailScenePoolManager pools{graph, poolTimer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked Player
    // ---- the Player (GS3DStuff::playerTest), leaked as in tests/world_host_controls_foot.cpp
    PlayerHost playerHost;
    RetailPlayerObject *playerObject = nullptr;
    std::shared_ptr<RetailPlayerObject> &playerSlot = *new std::shared_ptr<RetailPlayerObject>();
    RetailPlayerGlobals playerGlobals;
    RetailFactions factions;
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
    RetailWeaponManager *weapons = new RetailWeaponManager(ammo, weaponObjects, weaponHost, weaponManagerHost);
    CityMesh mesh;
    CityNavigation navigation;
    std::unique_ptr<RetailHeightTerrain> terrain;
    // ---- the K44 owners
    std::vector<std::string> trace;
    bool bound = true, cinematic = false, tutorialsArmed = true;
    std::optional<RetailRace> raceSlot;
    DeviceTimer deviceTimer;
    Sound soundOwner;
    RetailWorldHud *hudPart = nullptr;
    const RetailLevelObject *followed = nullptr;
    bool followedSet = false;
    std::shared_ptr<VehicleObject> vehicle;
    CameraWorld cameraWorld;
    RetailCameraManager cameraManager;
    RetailPlayerCameraHost playerCamera{cameraManager, playerSlot};
    StateMachine machine;
    RetailApplicationStates applicationStates{machine};
    TestMenuHost menuHost;
    RetailMenuManager menuManager{menuHost};
    RecordingTutorial tutorialOwner;
    RetailWorldControlsUi part{*this};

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
        weapons->init();
        deviceTimer.trace = &trace;
        vehicle = std::make_shared<VehicleObject>(level);
        cameraWorld.vehicle = vehicle.get();
        cameraWorld.vehicleObject = vehicle;
        playerCamera.bindWorld(&cameraWorld);
    }
    // GS3DStuff::load step 9's PlayerTest (never destroyed).
    RetailPlayerObject &playerTest() {
        if (!playerObject) {
            playerHost.rig = this;
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weapons, playerContext,
                                                 playerOwner, factions};
            playerSlot = std::make_shared<RetailPlayerObject>(*world9, *world);
            playerObject = playerSlot.get();
            characterHost.who = playerObject;
            playerContext = 0;
        }
        return *playerObject;
    }
    std::string objectName(const RetailLevelObject *object) {
        if (!object)
            return "NULL";
        if (object == playerObject)
            return "Player";
        if (object == vehicle.get())
            return "vehicle";
        return "?";
    }
    // ---- RetailControlsUiOwners
    RetailPlayerObject *player() override { return bound ? &playerTest() : nullptr; }
    bool inCinematic() override { return cinematic; }
    bool scriptTutorialsArmed() override { return tutorialsArmed; }
    const RetailRace *race() override { return raceSlot ? &*raceSlot : nullptr; }
    RetailScenePoolTimer &timer() override {
        trace.push_back("getTimer");
        return deviceTimer;
    }
    RetailWorldSound &sound() override { return soundOwner.sound; }
    RetailWorldHud &hud() override {
        if (!hudPart)
            throw std::logic_error("K11 RetailWorldHud needs huds.bsprite (--assets)");
        return *hudPart;
    }
    // K29 is a loaded session's (tests/world_host_script_manager.cpp runs the skip there): here the read is the record.
    RetailWorldScriptManagerHost &scriptManager() override { throw std::logic_error("ScriptManager::getInstance"); }
    void setMinimapFollowed(const RetailLevelObject *object) override {
        followed = object;
        followedSet = true;
    }
    RetailLevelObject &seatVehicle(RetailCharacterVehicle &seat) override {
        require(dynamic_cast<CarObject *>(&seat) != nullptr, "the seat is the Player's Character vehicle");
        return *vehicle;
    }
    RetailCameraManager &camera() override { return cameraManager; }
    RetailPlayerCameraHost &cameraHost() override { return playerCamera; }
    RetailApplicationStates &states() override { return applicationStates; }
    RetailMenuManager &menu() override { return menuManager; }
    RetailWorldWantedTutorial &tutorial() override { return tutorialOwner; }
    RetailGS3DOrientation &orientation() override { return gs3dOrientation; }
    // ---- the application's GS3DStuff orientation statics over its video driver (OG-283a)
    RetailVideoDriverOrientation driverOrientation;
    RetailGS3DOrientation gs3dOrientation{driverOrientation};
};

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}

std::unique_ptr<Rig> rig() { return std::make_unique<Rig>(); } // the rig is too large for the Debug stack

// The control code's RetailControlHost in the oracle's vocabulary: its K44 rows are the part; the K25 rows the
// CControlManager sequences reach (PlayerTest::startDriving, getVehicle) are recorded (K25's, tested by
// world_host_controls_foot); the K26 radio rows are recorded apart (the oracle stubs them).
std::string cameraName(RetailCameraObject id) {
    if (id == retailCameraNull)
        return "NULL";
    if (id == retailPlayerCameraObject)
        return "Player";
    if (id == vehicleCameraObject)
        return "vehicle";
    return "?";
}
struct Facade final : StrictControlHost {
    Rig &r;
    std::vector<std::string> radio;
    explicit Facade(Rig &rig) : r(rig) {}
    bool inCinematic() override { return r.part.inCinematic(); }
    bool raceStarting() override { return r.part.raceStarting(); }
    bool tutorialsEnabled() override { return r.part.tutorialsEnabled(); }
    void skipCutscene() override { r.part.skipCutscene(); }
    std::uint32_t realTime() override { return r.part.realTime(); }
    void setPlayerCombatMode(bool v) override { r.part.setPlayerCombatMode(v); }
    void hudWalking() override {
        r.trace.push_back("CHudManager::walking");
        if (r.hudPart)
            r.part.hudWalking();
    }
    void hudDriving() override {
        r.trace.push_back("CHudManager::driving");
        if (r.hudPart)
            r.part.hudDriving();
    }
    void hudSniping() override { r.part.hudSniping(); }
    void minimapFollow(RetailControlCameraTarget t) override { r.part.minimapFollow(t); }
    void cameraEnterMode(std::int32_t m, RetailControlCameraTarget t, float tr, std::int32_t f) override {
        const auto error = rejection([&] { r.part.cameraEnterMode(m, t, tr, f); });
        if (!error.empty()) {
            // The fixtures' Player has no context scene (PlayerTest::switchContext's scene work is K04's), so
            // FollowCamera::init's Player position read throws after CameraManager::enterMode stored the mode
            // and target: the same native call on a reference manager stops the same way.
            RetailCameraManager reference;
            RetailPlayerCameraHost referenceHost{reference, r.playerSlot};
            referenceHost.bindWorld(&r.cameraWorld);
            const auto direct =
                rejection([&] { reference.enterMode(referenceHost, m, r.cameraManager.target, tr, f); });
            require(error == direct && reference.mode == r.cameraManager.mode, "enterMode as the native call: " + error);
        }
        r.trace.push_back(fmt("CameraManager::enterMode %d %s %08x %d", r.cameraManager.mode,
                              cameraName(r.cameraManager.target).c_str(), bits(tr), f));
    }
    void startDriving() override { r.trace.push_back("PlayerTest::startDriving"); }
    RetailControlObject playerVehicle() override {
        r.trace.push_back("getVehicle");
        return r.playerTest().getVehicle() ? 1 : 0;
    }
    void setRadioToggle(bool t) override { radio.push_back(fmt("setRadioToggle %d", t)); }
    bool vehicleRadioOn(RetailControlObject v) override {
        radio.push_back(fmt("vehicleRadioOn %u", unsigned(v)));
        return false;
    }
};

// The oracle rows of a CControlManager sequence without the handlers' activate / deactivate (stubbed
// there; the native handlers' own rows are retail_controls').
std::vector<std::string> withoutHandlers(const std::vector<std::string> &rows) {
    std::vector<std::string> out;
    for (const auto &row : rows)
        if (!contains(row, " activate") && !contains(row, " deactivate"))
            out.push_back(row);
    return out;
}

// ------------------------------------------------------------------ CControlManager::exitCombat / enterCombat
void combatRows() {
    for (int before : {0, 1}) {
        auto r = rig();
        Facade host(*r);
        RetailEventManager events;
        RetailControlManager manager(host, events);
        r->playerTest().carState().combatMode = before != 0;
        manager.exitCombat();
        r->trace.push_back(fmt("= +0x164 %d", r->playerTest().carState().combatMode ? 1 : 0));
        compare(fmt("exitCombat before=%d", before), section(fmt("exitCombat before=%d", before)), r->trace);
    }
    const std::array<std::pair<std::uint32_t, std::uint32_t>, 7> cases{
        {{0u, 0u}, {4999u, 0u}, {5000u, 0u}, {5001u, 0u}, {12000u, 7000u}, {12000u, 7001u}, {100u, 4294967040u}}};
    for (const auto &[now, stamp] : cases)
        for (int before : {0, 1}) {
            auto r = rig();
            Facade host(*r);
            RetailEventManager events;
            RetailControlManager manager(host, events);
            r->playerTest().carState().combatMode = before != 0;
            r->deviceTimer.now = now;
            manager.combatTimestamp = stamp;
            manager.enterCombat();
            r->trace.push_back(fmt("= +0x18 %u +0x164 %d", manager.combatTimestamp,
                                   r->playerTest().carState().combatMode ? 1 : 0));
            const auto name = fmt("enterCombat now=%u stamp=%u before=%d", now, stamp, before);
            compare(name, section(name), r->trace);
        }
}

// ------------------------------------------------------------------ CControlManager::exitCar / enterCar
void carRows(RetailWorldHud *hud) {
    for (int player : {1, 0})
        for (int restore : {0, 1}) {
            auto r = rig();
            r->hudPart = hud;
            Facade host(*r);
            RetailEventManager events;
            RetailControlManager manager(host, events);
            r->playerTest().carState().vehicle = testWord("car");
            manager.enterCar(false); // the driving handler is the active one
            r->bound = player != 0;
            r->trace.clear();
            r->followedSet = false;
            manager.exitCar(restore != 0);
            require(manager.active() == RetailControlHandlerKind::onFoot, "exitCar activates the on-foot handler");
            require(r->followedSet, "exitCar stores the MiniMap followed object");
            r->trace.push_back("= MiniMap +0x44 " + r->objectName(r->followed));
            const auto name = fmt("exitCar player=%d restore=%d", player, restore);
            compare(name, withoutHandlers(section(name)), r->trace);
        }
    for (int change : {0, 1}) {
        auto r = rig();
        r->hudPart = hud;
        Facade host(*r);
        RetailEventManager events;
        RetailControlManager manager(host, events);
        r->playerTest().carState().vehicle = testWord("car");
        manager.enterCar(change != 0);
        require(manager.active() == RetailControlHandlerKind::driving, "enterCar activates the driving handler");
        // RetailDrivingControlHandler::activate 0x32d98d's own getVehicle (the oracle stubs the handler).
        require(!r->trace.empty() && r->trace.back() == "getVehicle", "the driving handler reads the vehicle");
        r->trace.pop_back();
        require(host.radio == std::vector<std::string>{"vehicleRadioOn 1", "setRadioToggle 0"}, "the K26 radio rows");
        r->trace.push_back("= MiniMap +0x44 " + r->objectName(r->followed));
        const auto name = fmt("enterCar change=%d vehicle=1", change);
        compare(name, withoutHandlers(section(name)), r->trace);
    }
}

// ------------------------------------------------------------------ FPSCamera::zoom / incVerticalAngle
void fpsRows() {
    const float radiansPerDegree = fromBits(0x3c8efa35u);
    for (std::int32_t fov : {-1, 0, 5, 6, 7, 30, 49, 50, 51, 2147483647}) {
        auto r = rig();
        const float sentinel = -7.0f;
        r->cameraManager.node.fov = sentinel;
        r->part.fpsZoom(fov);
        std::vector<std::string> rows;
        if (bits(r->cameraManager.node.fov) != bits(sentinel)) {
            require(bits(r->cameraManager.node.fov) == bits(static_cast<float>(fov) * radiansPerDegree),
                    fmt("CameraManager::setFOV(%d) stores the radians", fov));
            rows.push_back(fmt("setFOV %d", fov));
        }
        rows.push_back("= return");
        const auto name = fmt("zoom fov=%d", fov);
        compare(name, section(name), rows);
    }
    for (std::uint32_t angle : {0xc2700000u, 0xc25c0000u, 0xc25a0000u, 0u, 0x41ec0000u, 0x41f00000u, 0x41f80000u})
        for (std::uint32_t delta : {0x3f800000u, 0xbf800000u, 0u, 0x40200000u}) {
            auto r = rig();
            r->cameraManager.fps.verticalAngle = fromBits(angle);
            r->part.fpsIncVerticalAngle(fromBits(delta));
            const auto name = fmt("incVerticalAngle angle=%08x delta=%08x", angle, delta);
            compare(name, section(name), {fmt("= +0x20 %08x", bits(r->cameraManager.fps.verticalAngle))});
        }
}

// ------------------------------------------------------------------ getRace / Race::getState
void raceRows() {
    for (std::int32_t state : {0, 1, 2, -1}) {
        auto r = rig();
        r->raceSlot.emplace();
        r->raceSlot->unknown24 = state;
        const auto name = fmt("race state=%d", state);
        compare(name, section(name), {fmt("= getRace race getState %d", r->raceSlot->unknown24)});
        require(r->part.raceStarting() == (state == 1), name + ": raceStarting is getState() == 1");
    }
    auto r = rig();
    compare("race none", section("race none"), {"= getRace NULL"});
    require(!r->part.raceStarting(), "no Race: raceStarting is false");
}

// ------------------------------------------------------------------ SoundManager::pauseAllSounds
void soundRows() {
    {
        auto r = rig();
        auto &s = r->soundOwner;
        require(s.audio.managerFlags() == 2u, "SoundManager::init sets flag 2");
        s.rows.clear();
        r->part.pauseAllSounds();
        s.rows.push_back(fmt("= flags 0x%x", s.audio.managerFlags()));
        compare("pauseAllSounds flags=0x2", section("pauseAllSounds flags=0x2"), s.rows);
        s.rows.clear();
        r->part.pauseAllSounds();
        s.rows.push_back(fmt("= flags 0x%x", s.audio.managerFlags()));
        compare("pauseAllSounds flags=0x82", section("pauseAllSounds flags=0x82"), s.rows);
    }
    {
        // The skip-cutscene branch: the SoundManager bracket (playEx(214, NULL, false, 1.0f, 0, true, 1.0f, NULL)
        // with +0x8c set) runs as the K12 playBracketed, then the K29 ScriptManager is asked (OG-355).
        const auto rows = section("skip locked=1 button=0x12 action=2");
        require(rows.size() == 3 && rows[0] == "playEx 214 0 0 3f800000 0 1 3f800000 0 u140=1" &&
                    rows[1] == "ScriptManager::skipCutscene" && contains(rows[2], "+0x8c 0"),
                "the original skip sequence");
        auto r = rig();
        auto &s = r->soundOwner;
        Sound reference;
        reference.sound.playBracketed(214, false);
        const auto error = rejection([&] { r->part.skipCutscene(); });
        require(!reference.rows.empty() && s.rows == reference.rows && contains(s.rows.front(), "u140=1"),
                "skipCutscene's SoundManager bracket as playBracketed(214, false)");
        require(!s.audio.unknown140(), "SoundManager +0x8c is cleared after playEx");
        require(error == "ScriptManager::getInstance", "skipCutscene asks the ScriptManager after the sound: " + error);
    }
}

// ------------------------------------------------------------------ the forwarding rows
void ownerRows() {
    auto r = rig();
    auto &p = r->playerTest();
    // ScriptManager.
    r->cinematic = true;
    require(r->part.inCinematic(), "ScriptManager::isInCinematic true");
    r->cinematic = false;
    require(!r->part.inCinematic(), "ScriptManager::isInCinematic false");
    r->tutorialsArmed = true;
    require(r->part.tutorialsEnabled(), "ScriptManager +0x4e set");
    r->tutorialsArmed = false;
    require(!r->part.tutorialsEnabled(), "ScriptManager +0x4e clear");
    // The device timer.
    r->trace.clear();
    r->deviceTimer.now = 123456u;
    require(r->part.realTime() == 123456u, "getRealTime");
    compare("realTime", {"getTimer", "getRealTime"}, r->trace);
    // PlayerTest +0x164.
    r->part.setPlayerCombatMode(true);
    require(p.carState().combatMode, "+0x164 = 1");
    r->part.setPlayerCombatMode(false);
    require(!p.carState().combatMode, "+0x164 = 0");
    // MiniMap::setFollowedObject.
    r->part.minimapFollow(RetailControlCameraTarget::player);
    require(r->followed == &p, "MiniMap follows the Player LevelObject");
    p.carState().vehicle.reset();
    r->part.minimapFollow(RetailControlCameraTarget::vehicle);
    require(r->followedSet && r->followed == nullptr, "a NULL vehicle is passed on");
    p.carState().vehicle = testWord("car");
    r->part.minimapFollow(RetailControlCameraTarget::vehicle);
    require(r->followed == r->vehicle.get(), "MiniMap follows the K20 Vehicle");
    r->part.minimapFollow(RetailControlCameraTarget::none);
    require(r->followed == nullptr, "no target");
    // CameraManager::enterMode: the same native call on a reference manager.
    {
        RetailCameraManager reference;
        r->part.cameraEnterMode(0, RetailControlCameraTarget::none, 0.3f, 0);
        reference.enterMode(r->playerCamera, 0, retailCameraNull, 0.3f, 0);
        require(r->cameraManager.mode == 0 && r->cameraManager.target == retailCameraNull &&
                    r->cameraManager.currentKind == reference.currentKind &&
                    r->cameraManager.positionTransition.progress == reference.positionTransition.progress,
                "enterMode(0, NULL) as the native call");
        r->part.cameraEnterMode(2, RetailControlCameraTarget::vehicle, 0.1f, 0);
        require(r->cameraManager.mode == 2 && r->cameraManager.target == vehicleCameraObject &&
                    r->cameraManager.currentKind == RetailCameraKind::vehicle,
                "enterMode(2, vehicle): the K24 identity of the K20 Vehicle");
        const auto viaPart = rejection([&] { r->part.cameraEnterMode(3, RetailControlCameraTarget::none, 0.f, 0); });
        const auto direct = rejection([&] { reference.enterMode(r->playerCamera, 3, retailCameraNull, 0.f, 0); });
        require(!viaPart.empty() && viaPart == direct, "enterMode(3) without a scene camera: " + viaPart);
    }
    // CameraManager::updateUpVector.
    {
        RetailCameraManager reference;
        reference.node = r->cameraManager.node;
        r->part.cameraUpdateUpVector(0.5f);
        reference.updateUpVector(0.5f);
        require(bits(r->cameraManager.node.up[0]) == bits(reference.node.up[0]) &&
                    bits(r->cameraManager.node.up[1]) == bits(reference.node.up[1]) &&
                    bits(r->cameraManager.node.up[2]) == bits(reference.node.up[2]),
                "updateUpVector as the native call");
    }
    // MenuManager and the tutorial owner (CControlManager::enterSniping's sequence).
    {
        TestMenuHost referenceHost;
        RetailMenuManager reference(referenceHost);
        r->part.setTutorialIds(12422, 0x3087);
        require(r->tutorialOwner.ids == std::vector<std::array<std::int32_t, 2>>{{12422, 0x3087}},
                "MenuManager::setTutorialIds");
        require(r->part.menuDepth() == reference.getDepth() && r->part.menuDepth() == 0, "MenuManager::getDepth");
        r->part.popAllMenus(false);
        reference.popAll(false);
        r->part.pushMenu("Tutorial", true);
        reference.push("Tutorial", true);
        require(r->menuHost.stack == referenceHost.stack && r->menuHost.sounds == referenceHost.sounds &&
                    r->part.menuDepth() == reference.getDepth() && r->part.menuDepth() == 1,
                "MenuManager::popAll / push as the native calls");
    }
}

// Review: the Player's shadow node (Character +0xb4) bound through the real RetailActorAnimationBinding, so
// PlayerTest::hideMesh / showMesh reach their setVisible and sniper '3' reaches Character::hide.
struct ShadowAnimationScene final : RetailActorAnimationSceneHost {
    CityScene model;
    RetailActorSceneNode &shadowNode;
    int actor = 1, root = 2, mesh = 4;
    explicit ShadowAnimationScene(RetailActorSceneNode &shadow) : shadowNode(shadow) {
        CityNode n{};
        n.name = "Bip01-node";
        n.parent = -1;
        model.nodes.push_back(n);
        n.name = "shadow-node";
        model.nodes.push_back(n);
    }
    const CityScene &sourceModel() const override { return model; }
    const void *actorInstance() const override { return &actor; }
    void constructAnimator(std::string_view) override {}
    bool hasSharedTimeline() const override { return true; }
    void retainAnimatorTimeline(const std::array<std::int32_t, 7> &) override {}
    void clearAnimatorTimeline() override {}
    void bindAnimatorToActor() override {}
    void releaseAnimatorReference() override {}
    const void *findNodeByUID(std::string_view uid) override {
        if (uid == "Bip01-node")
            return &root;
        if (uid == "shadow-node")
            return &shadowNode;
        return nullptr;
    }
    void setFirstChildRenderingLayer(const void *, std::int32_t) override {}
    void setColor(const void *, std::uint32_t, std::uint32_t) override {}
    void setMaterialFlag(const void *, std::uint32_t, bool) override {}
    void registerShadow(const void *) override {}
    const void *findMesh() override { return &mesh; }
};
std::vector<CityAnimationClip> shadowClips() {
    std::vector<CityAnimationClip> result;
    for (std::uint32_t i = 0; i < 213; ++i) {
        CityAnimationClip clip{"clip" + std::to_string(i), 101, {}};
        clip.source = CityAnimationSource{i, std::int32_t(i * 1000), std::int32_t(i * 1000 + 101)};
        clip.channels.push_back(
            {{}, CityAnimationTransform::translation, {{0, {0, 0, 0, 0}}, {101, {1, 0, 0, 0}}}, "Bip01-node"});
        result.push_back(std::move(clip));
    }
    return result;
}
struct PlayerShadow {
    std::shared_ptr<RetailActorScene> scene;
    std::unique_ptr<ShadowAnimationScene> host;
    std::unique_ptr<RetailActorAnimationCatalog> catalog;
    std::unique_ptr<RetailActorAnimationBinding> binding;
    explicit PlayerShadow(RetailPlayerObject &player) {
        auto source = std::make_shared<RetailActorSceneSource>();
        source->model.path = "shadow.bdae";
        CityNode node{};
        node.name = "shadow-root";
        node.parent = -1;
        node.rotation = {0, 0, 0, 1};
        node.scale = {1, 1, 1};
        source->model.nodes.push_back(node);
        source->model.visualScenes.push_back({"visual", "visual", 0, 1});
        scene = std::make_shared<RetailActorScene>(source);
        host = std::make_unique<ShadowAnimationScene>(scene->root());
        catalog = std::make_unique<RetailActorAnimationCatalog>(shadowClips());
        binding = std::make_unique<RetailActorAnimationBinding>(*catalog, *host, player.movementState().animation,
                                                                player.movementState().movementFlags);
        player.attachAnimation(*binding, scene->root());
    }
};

// ------------------------------------------------------------------ strict stops and development keys
void strictRows() {
    auto r = rig();
    auto &p = r->playerTest();
    // CDrivingControlHandler::onEvent 0x32dbbc reads GS3DStuff::s_orientation (.data 3; 1 selects the
    // accelerometer branch): the application's RetailGS3DOrientation (OG-283a).
    require(r->part.orientation() == 3, "orientation: s_orientation .data 3");
    r->gs3dOrientation.setCurrentOrientation(1);
    require(r->part.orientation() == 1 && r->driverOrientation.ortho == 1, "orientation after SetCurrentOrientation(1)");
    r->gs3dOrientation.setOptionOrientation(2);
    require(r->part.orientation() == 0 && !r->gs3dOrientation.autoOrientation(),
            "orientation after OptionGameSettings::SetOrientation");
    {
        StateMachine machine;
        RetailApplicationStates states(machine);
        const auto viaPart = rejection([&] { r->part.pushInGameMenu(); });
        const auto direct = rejection([&] { states.pushInGameMenu(); });
        require(!viaPart.empty() && viaPart == direct && contains(viaPart, "GSInGameMenu"), "pushInGameMenu: " + viaPart);
    }
    // On-foot F22 / F23: the Character health store.
    p.setMaxHealth(100);
    // Review: the -1 (start 4) and max + 1 (start 96) clamp boundaries.
    const std::array<std::array<std::int32_t, 3>, 8> health{
        {{133, 3, 0}, {133, 4, 0}, {133, 50, 45}, {133, 5, 0}, {134, 50, 55}, {134, 96, 100}, {134, 98, 100}, {134, 100, 100}}};
    for (const auto &[key, start, after] : health) {
        p.setHealth(start);
        r->part.debugKey(RetailControlHandlerKind::onFoot, key, true);
        require(p.getHealth() == after, fmt("on-foot key %d at health %d", key, start));
    }
    // Sniper '3': PlayerTest::hideMesh, Character::hide; '4': PlayerTest::showMesh, then Character::show.
    {
        auto reference = rig();
        auto &q = reference->playerTest();
        PlayerShadow pShadow(p), qShadow(q);
        // Review: LevelObject +4 bit 2 (visible) set on both, so Character::hide's clear is observable.
        p.storeFlags4(p.flags() | 2u);
        q.storeFlags4(q.flags() | 2u);
        const auto viaPart = rejection([&] { r->part.debugKey(RetailControlHandlerKind::sniper, '3', true); });
        const auto direct = rejection([&] {
            q.hideMesh();
            q.hide();
        });
        require(viaPart == direct && p.movementState().movementFlags == q.movementState().movementFlags &&
                    p.flags() == q.flags(),
                "sniper '3' as hideMesh / hide: " + viaPart);
        require((p.flags() & 2u) == 0 && (p.movementState().movementFlags & 0x800u) != 0,
                fmt("sniper '3': Character::hide clears +4 bit 2, hideMesh sets 0x800 (flags %x movement %x) ", p.flags(), p.movementState().movementFlags) + viaPart);
        const auto showPart = rejection([&] { r->part.debugKey(RetailControlHandlerKind::sniper, '4', true); });
        const auto showDirect = rejection([&] {
            q.showMesh();
            q.show();
        });
        // OG-349: Character::show 0x2f4659 is RetailCharacter::show; on the Player it sets +4 bit 2 and returns.
        require(showPart.empty() && showPart == showDirect && p.flags() == q.flags() && (p.flags() & 2u) != 0,
                "sniper '4' as showMesh / show: " + showPart);
        require(p.movementState().movementFlags == q.movementState().movementFlags, "sniper '4' showMesh");
    }
    // The unported development branches name their address; other keys are not development keys.
    const struct {
        RetailControlHandlerKind handler;
        std::int32_t key;
        bool pressed;
        const char *part;
    } keys[] = {
        {RetailControlHandlerKind::onFoot, 'L', true, "0x32e86e"},
        {RetailControlHandlerKind::onFoot, '1', true, "setAnimationSpeedMultiplier(10)"},
        {RetailControlHandlerKind::onFoot, 'Y', true, "0x32ec6c"},
        {RetailControlHandlerKind::onFoot, 'G', false, "0x32e904"},
        {RetailControlHandlerKind::onFoot, 'H', false, "0x32e914"},
        {RetailControlHandlerKind::driving, '1', false, "Vehicle::repair 0x30b9a5"},
        {RetailControlHandlerKind::driving, 134, false, "0x32ddde"},
        {RetailControlHandlerKind::onFoot, 'A', true, "not a development key"},
        {RetailControlHandlerKind::onFoot, 133, false, "not a development key"},
        {RetailControlHandlerKind::driving, '1', true, "not a development key"},
        {RetailControlHandlerKind::sniper, '3', false, "not a development key"},
    };
    for (const auto &k : keys) {
        const auto error = rejection([&] { r->part.debugKey(k.handler, k.key, k.pressed); });
        require(contains(error, k.part), fmt("debug key %d %d: ", int(k.handler), k.key) + error);
    }
}

// ------------------------------------------------------------------ the NULL Player (before world-load step 9)
void boundaryRows() {
    auto r = rig();
    r->bound = false;
    auto nullPlayer = [&](auto f, const char *what) {
        require(contains(rejection(f), "PlayerTest::GetPlayer() is NULL"), std::string("NULL Player: ") + what);
    };
    nullPlayer([&] { r->part.setPlayerCombatMode(true); }, "setPlayerCombatMode");
    nullPlayer([&] { r->part.minimapFollow(RetailControlCameraTarget::vehicle); }, "minimapFollow(vehicle)");
    nullPlayer([&] { r->part.cameraEnterMode(2, RetailControlCameraTarget::vehicle, 0.1f, 0); }, "cameraEnterMode");
    nullPlayer([&] { r->part.debugKey(RetailControlHandlerKind::onFoot, 133, true); }, "on-foot F22");
    nullPlayer([&] { r->part.debugKey(RetailControlHandlerKind::sniper, '3', true); }, "sniper '3'");
    // The Player target is the NULL-tested GetPlayer() (`beq` to NULL).
    r->part.minimapFollow(RetailControlCameraTarget::player);
    require(r->followedSet && r->followed == nullptr, "minimapFollow(player) with no Player");
    r->part.cameraEnterMode(0, RetailControlCameraTarget::player, 0.3f, 0);
    require(r->cameraManager.target == retailCameraNull, "cameraEnterMode(player) with no Player");
}

// ------------------------------------------------------------------ CHudManager (--assets)
struct ScriptedPlayer final : RetailWorldHudPlayer {
    std::optional<std::int32_t> vehicleMetatype() override { return std::nullopt; }
    std::int32_t weaponType() override { return 9; }
};
struct RecordedControls final : RetailWorldHudControls {
    std::vector<std::int32_t> calls;
    void analogStickMode(std::int32_t mode) override { calls.push_back(mode); }
    void enableAccelerometer() override { calls.push_back(-2); }
    void disableAccelerometer() override { calls.push_back(-1); }
};
RetailSprite loadSprite(const std::filesystem::path &root) {
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file)
        throw std::runtime_error("Missing huds.bsprite");
    return readRetailSprite(*file);
}
void hudRows(const RetailSprite &sprite) {
    RetailHud hud(sprite), referenceHud(sprite);
    bool cutscene = true, referenceCutscene = true;
    ScriptedPlayer player;
    RecordedControls controls, referenceControls;
    RetailWorldHud world(hud, cutscene, player, controls);
    RetailWorldHud reference(referenceHud, referenceCutscene, player, referenceControls);
    auto r = rig();
    r->hudPart = &world;
    r->part.hudDriving();
    reference.driving();
    require(controls.calls == referenceControls.calls && cutscene == referenceCutscene &&
                world.isVisible() == reference.isVisible(),
            "CHudManager::driving as the K11 call");
    r->part.hudWalking();
    reference.walking();
    require(controls.calls == referenceControls.calls && cutscene == referenceCutscene &&
                world.isVisible() == reference.isVisible() && !controls.calls.empty(),
            "CHudManager::walking as the K11 call");
    r->part.hudSniping(); // OG-355
    reference.sniping();
    require(hud.activeHud() == RetailHud::ActiveHud::camera && hud.activeHud() == referenceHud.activeHud() &&
                world.isVisible() == reference.isVisible(),
            "CHudManager::sniping as the K11 call");
    // The CControlManager car rows with the HUD rows reaching the K11 owner.
    carRows(&world);
    require(contains(rejection([&] { rig()->part.hudWalking(); }), "huds.bsprite"), "no HUD without the sprite");
}
} // namespace

int main(int argc, char **argv) {
    try {
        combatRows();
        carRows(nullptr);
        fpsRows();
        raceRows();
        soundRows();
        ownerRows();
        strictRows();
        boundaryRows();
        std::cout << "world_host_controls_ui: " << checks << " checks, " << std::size(oracle) << " original rows\n";
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::string(argv[i]) == "--assets")
                assets = argv[i + 1];
        if (!assets.empty()) {
            hudRows(loadSprite(assets));
            std::cout << "world_host_controls_ui: CHudManager rows passed (" << checks << " total)\n";
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "world_host_controls_ui: " << e.what() << '\n';
        return 1;
    }
}
