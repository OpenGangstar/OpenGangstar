// OG-202 (K24): RetailWorldCamera, the camera callees' world part (world_host_camera.h), bound into the
// OG-173 RetailPlayerCameraHost. world_host_camera_original.inc is the original ARM code run under unicorn
// (port/build/reviews/OG-202/og202_oracle.py): MenuManager::consumedCursors 0x2e3f19,
// Vehicle::onCameraEnter 0x30a379, Vehicle::getVelDirec 0x311cdd (disabled), FPSCamera::enter 0x333f71 /
// exit 0x3340c1, FPSCamera::updateTouchInputs 0x334389 and CameraManager::update 0x332771's shake. The
// test drives the native RetailCameraManager / RetailFpsCamera / RetailVehicleRadio through the
// RetailPlayerCameraHost bound to the part over native owners (RetailMenuManager, a TouchScreenBase,
// RetailRandom48, RetailExplosionGlobals, RetailAudio + RetailWorldSound, RetailControlManager, a native
// Player and Vehicle) and requires the original rows.
//
// --assets: the Vehicle rows (VehicleCamera's +0x3a4..+0x3b4 settings) over every retail Car record and
// Vehicle::onCameraEnter's default station over the retail RadioStation catalogue.
#include "world_host_camera.h"

#include "metatype_loader.h"
#include "navigation_loader.h"
#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_menu.h"
#include "retail_player_object.h"
#include "retail_radio.h"
#include "retail_random48.h"
#include "retail_randomizer.h"
#include "retail_vehicle.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "win32_touch.h"
#include "world_host_sound.h"
#include "world_session_strict_hosts.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_camera_original.inc"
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
void compare(const std::string &name, const std::vector<std::string> &port) {
    const auto expected = section(name);
    if (expected != port)
        throw std::runtime_error("K24 mismatch: " + name + "\n  original:\n" + join(expected) + "  port:\n" + join(port));
    checks += port.size();
}
std::uint32_t bits(float f) {
    std::uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}
float fromBits(std::uint32_t b) {
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}
std::string fmt(const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}
std::string vec(const RetailCameraVector &v) { return fmt("%08x,%08x,%08x", bits(v[0]), bits(v[1]), bits(v[2])); }

// ---- LevelObject world (genuine owners, test-owned lock / highlight), as tests/world_host_vehicle_world.cpp.
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K24 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K24 fixtures");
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
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K24 fixtures"); }
};
struct Rig;
struct PlayerHost final : StrictPlayerObjectHost, RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
    Rig *rig = nullptr;
    std::vector<std::string> *log = nullptr;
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
    void setTarget(const std::shared_ptr<RetailTargetEntity> &target) override {
        if (log)
            log->push_back(target ? "Lock::setTarget object" : "Lock::setTarget NULL");
    }
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord) override { return nullptr; }
};
struct NoWeapons final : RetailWeaponObjects {
    RetailWeaponState *createWeapon(std::int32_t) override { throw std::logic_error("no weapons"); }
    RetailLevelObject *createRocket() override { throw std::logic_error("no rockets"); }
    void addGameObjectOfType(RetailLevelObject *) override { throw std::logic_error("no weapons"); }
    void destroyWeapon(RetailWeaponState &) override { throw std::logic_error("no weapons"); }
};
// The Vehicle::Load pooled path builds no scene (findOrCreatePool only records the model).
struct NoScenes final : RetailLevelObjectFactory {
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        throw std::logic_error("the K24 Vehicle fixtures construct no scene");
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        throw std::logic_error("the K24 Vehicle fixtures construct no node");
    }
};
b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}

// GLMediaPlayer: the radio rows only start / stop tracks.
struct Media final : RetailMediaBackend {
    void playBig(unsigned, float, bool) override {}
    void setVolumeBig(unsigned, float) override {}
    void stopBig(unsigned) override {}
    void stopAll() override {}
    void setPitch(unsigned, float) override { throw std::logic_error("no pitch"); }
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
RadioCatalog radio17() {
    RadioCatalog catalog;
    for (int station = 0; station < 5; ++station)
        catalog.stations.push_back(RadioStationTracks{{17}, {17}, 0});
    catalog.ads = {17};
    return catalog;
}

// TouchScreenBase with the original 480 x 320 bounds; the vt+0x54 / vt+0x44 / vt+0x40 calls are logged.
struct Screen final : TouchScreenBase {
    std::vector<std::string> *log = nullptr;
    short getLeftBound() const override { return 0; }
    short getTopBound() const override { return 0; }
    short getRightBound() const override { return 479; }
    short getBottomBound() const override { return 319; }
    TouchIDList getTouchIDList() const override {
        if (log)
            log->push_back("getTouchIDList");
        return TouchScreenBase::getTouchIDList();
    }
    Point2D<short> *getFirstTouchPoint(long id) override {
        if (log)
            log->push_back(fmt("getFirstTouchPoint %ld", id));
        return TouchScreenBase::getFirstTouchPoint(id);
    }
    Point2D<short> *getTouchPoint(long id) override {
        if (log)
            log->push_back(fmt("getTouchPoint %ld", id));
        return TouchScreenBase::getTouchPoint(id);
    }
};

struct RadioHost final : RetailVehicleRadioHost {
    std::vector<std::string> &log;
    bool cinematic;
    RadioHost(std::vector<std::string> &l, bool c) : log(l), cinematic(c) {}
    void hudHide() override { log.push_back("hide"); }
    void hudShow() override { log.push_back("show"); }
    bool inCinematic() override {
        log.push_back("isInCinematic");
        return cinematic;
    }
    void updateCarSounds() override { throw std::logic_error("not reached by Vehicle::onCameraEnter"); }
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
    StrictVehicleHost vehicleHost;
    NoScenes factory;
    // ---- the Player (GS3DStuff::playerTest)
    PlayerHost playerHost;
    RetailPlayerObject *playerObject = nullptr;
    // GS3DStuff::playerTest, leaked with its Player as in tests/world_host_vehicle_world.cpp (the Player
    // borrows owners declared after the slot).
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
    // ---- the K24 part's owners
    std::vector<std::string> log;
    StrictMenuHost menuHost;
    RetailMenuManager menu{menuHost};
    Screen screen;
    RetailRandom48 random;
    RetailExplosionGlobals explosion;
    RetailAudio audio{soundNames(), std::make_unique<Media>()};
    RetailIrrlichtRandomizer randomizer;
    RetailWorldSound sound{RetailWorldSoundOwners{
        audio, []() -> RetailWorldHud & { throw std::logic_error("no K11 HUD in the K24 fixtures"); },
        []() -> bool { throw std::logic_error("no ScriptManager in the K24 fixtures"); },
        []() -> RetailWorldVehicleScene & { throw std::logic_error("no K08 part in the K24 fixtures"); }}};
    StrictControlHost controlHost;
    RetailEventManager events;
    std::unique_ptr<RetailControlManager> controls;
    bool cinematic = false;
    bool snipingThrows = false;
    std::unique_ptr<RetailWorldCamera> part;
    // ---- the camera
    RetailCameraManager manager;
    std::unique_ptr<RetailPlayerCameraHost> host;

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
        audio.attachRadio(radio17(), randomizer);
        controls = std::make_unique<RetailControlManager>(controlHost, events);
        playerHost.log = &log;
        part = std::make_unique<RetailWorldCamera>(RetailWorldCameraOwners{
            [this]() { return playerObject; }, menu, screen, random, explosion, sound,
            [this]() -> RetailControlManager & { return *controls; },
            [this]() {
                log.push_back("CHudManager::sniping");
                if (snipingThrows)
                    throw std::logic_error("CHudManager::sniping 0x323abd (K11)");
            },
            [this](RetailVehicle &) -> std::unique_ptr<RetailVehicleRadioHost> {
                return std::make_unique<RadioHost>(log, cinematic);
            },
            [](RetailLevelObject &object) {
                // LevelObject::GetSpeed 0x2f1431 / Vehicle::GetSpeed 0x307ba5 (the K10 objectSpeed rows).
                auto *vehicle = dynamic_cast<RetailVehicle *>(&object);
                return vehicle ? vehicle->getSpeedKmh() : 0.0f;
            }});
        host = std::make_unique<RetailPlayerCameraHost>(manager, playerSlot);
        host->bindWorld(part.get());
    }
    // GS3DStuff::load step 9's PlayerTest (never destroyed, as the objects below).
    RetailPlayerObject &player() {
        if (!playerObject) {
            playerHost.rig = this;
            auto *weapons = new RetailWeaponManager(ammo, weaponObjects, weaponHost, weaponManagerHost);
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weapons, playerContext,
                                                 playerOwner, factions};
            playerSlot = std::make_shared<RetailPlayerObject>(*world9, *world);
            playerObject = playerSlot.get();
            characterHost.who = playerObject;
            log.clear(); // the PlayerTest ctor's own _SetTarget(0, false)
        }
        return *playerObject;
    }
    // Never destroyed (~Vehicle reaches the strict K08 host).
    std::shared_ptr<RetailVehicle> vehicle() {
        return *new std::shared_ptr<RetailVehicle>(std::make_shared<RetailVehicle>(level, *world, vehicleHost));
    }
};

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}

// ------------------------------------------------------------------ MenuManager::consumedCursors
void consumedRows() {
    for (std::int32_t word : {0, 1, 2, -1, 0x100, 0x7fffffff}) {
        auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
        Rig &rig = *rigOwner;
        rig.menu.consumedCursorCount = word;
        const auto rows = section(fmt("consumedCursors word=%d", word));
        require(rows.size() == 1, "one consumedCursors row");
        // The caller (updateTouchInputs 0x3343a6) tests the returned word against 0.
        const bool original = std::stoll(rows[0].substr(2)) != 0;
        require(rig.host->menuConsumedCursors() == original, "consumedCursors word " + std::to_string(word));
    }
}

// ------------------------------------------------------------------ Vehicle::onCameraEnter
void cameraEnterRows() {
    for (std::uint32_t flags : {0u, 0x800000u, 0x1800000u, 0x1000000u, 0xff7fffffu, 0xffffffffu, 0x00800001u}) {
        for (int cinematic : {0, 1}) {
            auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
            Rig &rig = *rigOwner;
            rig.cinematic = cinematic != 0;
            auto vehicle = rig.vehicle();
            vehicle->aiFlags() = flags;
            vehicle->radio().savedStation = 4;   // +0xc4
            vehicle->radio().defaultStation = 2; // +0x128
            const auto id = rig.host->identity(*vehicle);
            require(id > retailPlayerCameraObject, "a Vehicle camera identity");
            require(!rig.audio.radioOn(), "radio off before the case");
            rig.host->vehicleCameraEnter(id);
            std::vector<std::string> port;
            if (rig.audio.radioOn())
                port.push_back(fmt("playRadio %d", rig.audio.radioStationIndex()));
            port.insert(port.end(), rig.log.begin(), rig.log.end());
            port.push_back(fmt("= flags344 0x%x", vehicle->driveFlags()));
            compare(fmt("onCameraEnter flags=0x%x cinematic=%d", flags, cinematic), port);
        }
    }
}

// ------------------------------------------------------------------ the Vehicle rows
void vehicleRows() {
    for (const auto &[vx, vy, front] : {std::tuple{0.0f, 0.0f, RetailCameraVector{0, -1, 0}},
                                        std::tuple{0.0f, -5.0f, RetailCameraVector{0, -1, 0}},
                                        std::tuple{3.0f, 0.0f, RetailCameraVector{1, 0, 0}}}) {
        auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
        Rig &rig = *rigOwner;
        auto vehicle = rig.vehicle();
        require(!vehicle->enabled(), "a constructed Vehicle is disabled");
        const auto id = rig.host->identity(*vehicle);
        compare(fmt("getVelDirec enabled=0 v=%08x,%08x front=%s", bits(vx), bits(vy), vec(front).c_str()),
                {fmt("= %d", rig.host->velocityDirection(id))});
    }
    auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
    Rig &rig = *rigOwner;
    auto vehicle = rig.vehicle();
    const auto id = rig.host->identity(*vehicle);
    require(rig.host->identity(*vehicle) == id, "an object keeps its camera identity");
    require(rig.part->object(id).get() == vehicle.get(), "the identity resolves to its object");
    require(rig.host->speed(id) == vehicle->getSpeedKmh(), "vt+0x58 GetSpeed of the Vehicle");
    require(rig.host->basisX(id) == vehicle->motionState().basisX && rig.host->basisY(id) == vehicle->motionState().basisY,
            "Vehicle +0x50 / +0x44");
    const auto settings = rig.host->vehicleSettings(id);
    const auto &camera = vehicle->tuning().camera;
    require(settings.minDistance == camera[0] && settings.sideDistance == camera[1] &&
                settings.positionHeight == camera[2] && settings.lookHeight == camera[3] &&
                settings.lookAhead == camera[4],
            "Vehicle +0x3a4..+0x3b4");
    // A plain LevelObject: GetSpeed is LevelObject::GetSpeed 0x2f1431 (0.0f); the Vehicle fields throw.
    auto plain = std::make_shared<RetailLevelObject>(rig.level);
    const auto plainId = rig.host->identity(*plain);
    require(plainId != id, "distinct objects have distinct identities");
    require(rig.host->speed(plainId) == 0.0f, "LevelObject::GetSpeed 0x2f1431");
    require(!rejection([&] { rig.host->basisX(plainId); }).empty(), "Vehicle +0x50 of a LevelObject throws");
    require(!rejection([&] { rig.host->vehicleCameraEnter(plainId); }).empty(), "onCameraEnter of a LevelObject throws");
    require(!rig.host->hasSceneNode(plainId) && !rig.host->hasSceneNode(id), "no scene node: +0x10 NULL");
    require(!rejection([&] { rig.host->position(plainId); }).empty(), "GetPosition without a scene throws");
    // Unowned objects are rejected; a dead object's identity throws and is never reused.
    RetailLevelObject unowned(rig.level);
    require(!rejection([&] { rig.host->identity(unowned); }).empty(), "an object no shared owner holds");
    const auto count = rig.part->identities();
    plain.reset();
    require(rejection([&] { rig.host->speed(plainId); }).find("destroyed") != std::string::npos,
            "a destroyed camera object throws");
    auto other = std::make_shared<RetailLevelObject>(rig.level);
    require(rig.host->identity(*other) != plainId && rig.part->identities() == count + 1, "identities are not reused");
    require(!rejection([&] { rig.host->speed(retailCameraNull); }).empty(), "NULL object throws");
    require(!rejection([&] { rig.host->speed(99); }).empty(), "unknown identity throws");
}

// ------------------------------------------------------------------ FPSCamera::enter / exit
void fpsRows() {
    // entered = 1: no callee; +0x3c / +0x20 unchanged.
    {
        auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
        Rig &rig = *rigOwner;
        rig.player();
        rig.manager.fps.owner = retailPlayerCameraObject;
        rig.manager.fps.entered = true;
        rig.manager.fps.verticalAngle = 12.5f;
        rig.manager.fps.enter(*rig.host);
        compare("FPSCamera::enter entered=1",
                {fmt("= +0x3c %d +0x20 %08x", rig.manager.fps.entered ? 1 : 0, bits(rig.manager.fps.verticalAngle))});
    }
    // entered = 0: the original callee sequence. Its names, in the part's order (world_host_camera.cpp):
    const auto enter = section("FPSCamera::enter entered=0");
    require(enter == std::vector<std::string>{"CHudManager::sniping hud", "PlayerTest::_SetTarget player NULL 0",
                                              "PlayerTest::hideMesh player", "node setVisible 0",
                                              "CControlManager::unlock controls", "= +0x3c 1 +0x20 00000000"},
            "FPSCamera::enter callee sequence");
    {
        // The production composition: CHudManager::sniping is the K11 strict dependency and the first callee,
        // so nothing of the Player or CControlManager is touched.
        auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
        Rig &rig = *rigOwner;
        auto &player = rig.player();
        rig.snipingThrows = true;
        rig.controls->locked = true;
        rig.manager.fps.owner = retailPlayerCameraObject;
        const auto what = rejection([&] { rig.manager.fps.enter(*rig.host); });
        require(what.find("0x323abd") != std::string::npos, "fpsEnter stops at CHudManager::sniping 0x323abd");
        require(rig.log == std::vector<std::string>{"CHudManager::sniping"} && !rig.manager.fps.entered &&
                    (player.movementState().movementFlags & 0x800u) == 0 && rig.controls->isLocked(),
                "nothing after the sniping dependency ran");
    }
    {
        // With CHudManager::sniping answered: _SetTarget(NULL, false) (Lock::setTarget NULL), hideMesh (+0xf0
        // |= 0x800, then +0xb4 setVisible: the fixture Player has no shadow node, the original NULL dereference).
        auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
        Rig &rig = *rigOwner;
        auto &player = rig.player();
        rig.manager.fps.owner = retailPlayerCameraObject;
        const auto what = rejection([&] { rig.manager.fps.enter(*rig.host); });
        require(!what.empty(), "hideMesh without the +0xb4 node throws");
        require(rig.log == std::vector<std::string>{"CHudManager::sniping", "Lock::setTarget NULL"},
                "sniping, then _SetTarget(NULL, false)'s Lock::setTarget(NULL)");
        require(!player.target().entity(), "_SetTarget(NULL): no target");
        require((player.movementState().movementFlags & 0x800u) != 0, "hideMesh +0xf0 |= 0x800 before its node");
    }
    // exit: CControlManager::exitSniping(false), showMesh, setVisible(true), setFOV(50); +0x3c = 0.
    for (int entered : {0, 1}) {
        const auto rows = section(fmt("FPSCamera::exit entered=%d", entered));
        require(rows == std::vector<std::string>{"CControlManager::exitSniping controls 0", "PlayerTest::showMesh player",
                                                 "node setVisible 1", "CameraManager::setFOV 50",
                                                 "= +0x3c 0 +0x20 41480000"},
                "FPSCamera::exit callee sequence");
        auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
        Rig &rig = *rigOwner;
        auto &player = rig.player();
        player.movementState().movementFlags |= 0x800u;
        rig.manager.fps.owner = retailPlayerCameraObject;
        rig.manager.fps.entered = entered != 0;
        rig.manager.node.fov = 0.1f;
        // exitSniping(false) on an on-foot CControlManager: its handler test (+0 == +0xc) fails, nothing runs.
        rig.controls->locked = true;
        const auto what = rejection([&] { rig.manager.fps.exit(*rig.host, rig.manager.node); });
        require(!what.empty(), "showMesh without the +0xb4 node throws");
        require(rig.controls->isLocked() && rig.controls->active() == RetailControlHandlerKind::onFoot,
                "exitSniping(false) leaves an on-foot CControlManager");
        require((player.movementState().movementFlags & 0x800u) == 0, "showMesh +0xf0 &= ~0x800 before its node");
    }
    // No Player: the cameras cast their owner to PlayerTest.
    auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
    Rig &rig = *rigOwner;
    rig.manager.fps.owner = retailPlayerCameraObject;
    require(!rejection([&] { rig.manager.fps.enter(*rig.host); }).empty(), "FPSCamera::enter without a Player throws");
    require(!rejection([&] { rig.host->rotatePlayer(0.5f); }).empty(), "FPSCamera::scroll without a Player throws");
}

// ------------------------------------------------------------------ FPSCamera::updateTouchInputs
struct Touch {
    long id;
    short x, y;
};
struct TouchCase {
    std::int32_t consumed, count, pinch;
    std::vector<Touch> touches;
};
void touchRows() {
    const std::vector<TouchCase> cases = {
        {0, 0, 0, {}},
        {1, 0, 0, {{0, 10, 20}}},
        {0, 0, 0, {{0, 10, 20}}},
        {0, 1, 0, {}},
        {0, 0, 0, {{0, 10, 20}, {1, 40, 60}}},
        {0, 2, 50, {{0, 10, 20}, {1, 40, 60}}},
        {0, 2, 20, {{0, 10, 20}, {1, 40, 60}}},
        {0, 2, 50, {{0, 100, 20}, {2, -60, 300}}},
        {0, 1, 0, {{0, 10, 20}, {1, 40, 60}, {3, 5, 5}}},
        {0, 3, 7, {{1, -4, 9}, {2, 8, 1}, {5, 0, 0}}},
    };
    for (const auto &c : cases) {
        auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
        Rig &rig = *rigOwner;
        rig.menu.consumedCursorCount = c.consumed;
        for (const auto &t : c.touches)
            rig.screen.touchBegan(Point2D<short>(t.x, t.y), t.id);
        rig.screen.log = &rig.log;
        auto &fps = rig.manager.fps;
        fps.touchCount = c.count;
        fps.pinchDistance = c.pinch;
        fps.previousX = 3;
        fps.previousY = 4;
        fps.zoomFov = 50.0f;
        fps.zoomRate = 0.1f;
        const float fovBefore = rig.manager.node.fov;
        fps.updateTouchInputs(*rig.host, rig.manager.node);
        std::vector<std::string> port = rig.log;
        if (rig.manager.node.fov != fovBefore) {
            // CameraManager::setFOV(degrees) 0x331d8d stores degrees * 0.017453292f.
            const auto degrees = static_cast<int>(fps.zoomFov);
            require(rig.manager.node.fov == static_cast<float>(degrees) * fromBits(0x3c8efa35), "setFOV radians");
            port.push_back(fmt("CameraManager::setFOV %d", degrees));
        }
        port.push_back(fmt("= count %d pinch %d previous %d,%d zoomFov %08x", fps.touchCount, fps.pinchDistance,
                           fps.previousX, fps.previousY, bits(fps.zoomFov)));
        std::string touches;
        for (const auto &t : c.touches)
            touches += (touches.empty() ? "" : ";") + fmt("%ld:%d,%d", t.id, t.x, t.y);
        compare(fmt("updateTouchInputs consumed=%d count=%d pinch=%d touches=%s", c.consumed, c.count, c.pinch,
                    touches.c_str()),
                port);
    }
}

// ------------------------------------------------------------------ CameraManager::update shake
void shakeRows() {
    const std::vector<std::pair<float, float>> cases = {{0.0f, 16.0f},  {1000.0f, 16.0f}, {1000.0f, 33.0f},
                                                        {500.0f, 2000.0f}, {7.5f, 16.0f}, {-3.0f, 16.0f},
                                                        {1000.0f, 0.0f}, {0.25f, 0.125f}};
    for (const auto &[timer, dt] : cases) {
        auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
        Rig &rig = *rigOwner;
        auto &m = rig.manager;
        // The oracle's CameraManager: mode 1, a SceneCamera current camera (empty update), transitions
        // complete, not dragging.
        m.mode = 1;
        m.currentKind = RetailCameraKind::scene;
        m.activeScene.position = {100.0f, -250.5f, 37.25f};
        m.activeScene.lookAt = {90.0f, 400.0f, 12.0f};
        m.positionTransition.progress = 1.0f;
        m.targetTransition.progress = 1.0f;
        rig.explosion.cameraShakeTimer = timer;
        m.update(*rig.host, dt);
        std::vector<std::string> port;
        // SoundManager::setListenerPos 0x352841 is `bx lr` on Android (the K12 row): its arguments are the
        // current camera's position / lookAt and (0, 0, 1).
        port.push_back("setListenerPos " + vec(m.activeScene.position) + " " + vec(m.activeScene.lookAt) + " " +
                       vec({0.0f, 0.0f, 1.0f}));
        // lrand48: the application's stream; its draws are the libc stream's from the same state.
        RetailRandom48 reference;
        while (reference.state() != rig.random.state())
            port.push_back(fmt("lrand48 %d", reference.lrand48()));
        port.push_back("node vt+0xb4 " + vec(m.node.position));
        port.push_back("node vt+0x118 " + vec(m.node.target));
        port.push_back("node vt+0xd0"); // updateAbsolutePosition: the native node has no parent
        port.push_back(fmt("= timer %08x", bits(rig.explosion.cameraShakeTimer)));
        compare(fmt("update shake timer=%08x dt=%08x", bits(timer), bits(dt)), port);
    }
}

// ------------------------------------------------------------------ without a bound world / unbinding
void bindingRows() {
    auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
    Rig &rig = *rigOwner;
    rig.host->bindWorld(nullptr);
    auto vehicle = rig.vehicle();
    require(!rejection([&] { rig.host->identity(*vehicle); }).empty(), "no world: a Vehicle has no identity");
    require(rejection([&] { rig.host->cameraShakeTimer(); }).find("no world is bound") != std::string::npos,
            "no world: the K24 rows throw");
    rig.host->bindWorld(rig.part.get());
    rig.explosion.cameraShakeTimer = 1000.0f;
    require(rig.host->cameraShakeTimer() == 1000.0f, "the shake timer is the session's Explosion statics");
    rig.host->setCameraShakeTimer(5.0f);
    require(rig.explosion.cameraShakeTimer == 5.0f, "setCameraShakeTimer writes Explosion::s_cameraShakeTimer");
    RetailRandom48 reference;
    require(rig.host->lrand48() == reference.lrand48(), "lrand48 is the application stream");
}

// ------------------------------------------------------------------ --assets
std::int32_t word(const CityVehicleDefinition &car, std::uint32_t offset) {
    return car.vehicleWords.at((offset - 72) / 4);
}
void assets(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory, std::filesystem::temp_directory_path());
    const auto catalogue = loadCityMetatypeCatalog(files);
    const auto radio = loadRetailRadio(files);
    // Vehicle::Load over a retail record reaches the K08 animator / scene hosts; its stores of the words
    // VehicleCamera reads (+0x3a4..+0x3b4 from record +164 / +152 / +100 / +144 / +140) and of +0x128
    // (record +96) are tests/retail_vehicle.cpp's original Load hashes. Here every retail Car record's
    // radio words run through Vehicle::onCameraEnter over the retail RadioStation catalogue.
    std::size_t cars = 0;
    for (const auto &record : catalogue.records) {
        if (record.type != 3)
            continue;
        const auto definition = readCityVehicleDefinition(record);
        const std::int32_t station = word(definition, 96); // Load: +0x128 = record +96
        auto rigOwner = std::make_unique<Rig>(); // the rig is too large for the Debug stack
        Rig &rig = *rigOwner;
        rig.audio.attachRadio(radio, rig.randomizer);
        require(rig.audio.getNumRadioStations() > 0, "retail RadioStation catalogue");
        auto vehicle = rig.vehicle();
        vehicle->radio().defaultStation = station;
        vehicle->radio().savedStation = 0; // Vehicle(int) 0x30a9dc
        const auto id = rig.host->identity(*vehicle);
        // Radio disabled (flags344 bit 23 clear): nothing.
        vehicle->aiFlags() &= ~0x1800000u;
        const std::uint32_t before = vehicle->driveFlags();
        rig.log.clear();
        rig.host->vehicleCameraEnter(id);
        require(!rig.audio.radioOn() && rig.log.empty() && vehicle->driveFlags() == before,
                "radio disabled: " + record.name);
        // Enabled, not started: the default station, bit 24 set, the HUD rows.
        vehicle->aiFlags() |= 0x800000u;
        rig.host->vehicleCameraEnter(id);
        require(rig.audio.radioOn() && rig.audio.radioStationIndex() == station &&
                    (vehicle->driveFlags() & 0x1000000u) != 0,
                "retail default station through onCameraEnter: " + record.name);
        require(rig.audio.radioTrackId() >= 0, "the retail station plays a track: " + record.name);
        require(rig.log == std::vector<std::string>{"hide", "isInCinematic", "show"}, "radio HUD rows: " + record.name);
        // Started: the saved station (+0xc4, _cleanupSounds' SoundManager +0x34).
        rig.audio.stopRadio();
        vehicle->radio().savedStation = (station + 1) % rig.audio.getNumRadioStations();
        rig.host->vehicleCameraEnter(id);
        require(rig.audio.radioOn() && rig.audio.radioStationIndex() == vehicle->radio().savedStation,
                "retail saved station through onCameraEnter: " + record.name);
        ++cars;
    }
    require(cars > 0, "retail Car records");
    std::cout << "retail assets: " << cars << " Car records through onCameraEnter, " << radio.stations.size()
              << " radio stations\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        consumedRows();
        cameraEnterRows();
        vehicleRows();
        fpsRows();
        touchRows();
        shakeRows();
        bindingRows();
        if (argc == 3 && std::string(argv[1]) == "--assets")
            assets(argv[2]);
        else if (argc != 1)
            throw std::runtime_error("usage: world_host_camera_test [--assets <retail data>]");
        std::cout << "world_host_camera: " << checks << " checks, " << std::size(oracle) << " original rows\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "world_host_camera: " << e.what() << '\n';
        return 1;
    }
}
