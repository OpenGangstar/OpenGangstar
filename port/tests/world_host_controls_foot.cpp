// OG-213 (K25): RetailWorldControlsFoot, the on-foot / combat / weapon callees of the control code
// (world_host_controls.h), and the RetailWorldControlHost facade. world_host_controls_foot_original.inc is
// the original ARM code run under unicorn (port/build/reviews/OG-213/og213_oracle.py):
// PlayerTest::resumeAttacking 0x3015b9, PlayerTest::toggleLock 0x301359 and PlayerTest::attack 0x305a1d.
// The test drives the part over a native Player (RetailPlayerObject), a native RetailWeaponManager with
// the ten WeaponManager::init weapons, and recording K03 / K14 hosts, and requires the original rows (OG-276:
// attack is routed to its K05 owner, RetailWorldPlayerAttack, whose original rows are
// world_host_player_attack_test's). It also checks the Character reads, the RetailControlObject identities, the explicit-throw
// boundaries (the NULL Player), initDriving over PlayerTest::initDriving 0x301911 (OG-253: its NULL +368
// CameraManager::goBehind), the no-door exit CDrivingControlHandler::onEvent 0x32e20c..0x32e2ee (OG-253:
// over RetailRandomPosition::randomDestination and the K09 PhysicAttributes callees) and the facade's
// forwarding to the K26 / K44 parts. OG-283b: the no-door exit's PhysicAttributes::Init 0x3200f9 /
// GetHeight 0x31ff49 run through the production K09 RetailWorldVehiclePhysics (the Character branch of
// its LevelObject +24 owner), and PhysicInfo[0] after the exit is compared word for word with the
// original Init run under unicorn on the same fixture (world_host_controls_foot_init_original.inc,
// port/build/reviews/OG-283b/og283b_oracle.py). OG-607: the exit's body is retailCarButtonExitToSidewalk
// (world_host_controls_foot.h), shared with CityRender; sharedExitRows drives it through a recording host
// and the base host's "unbound host" refusals.
#include "world_host_controls.h"
#include "world_host_controls_foot.h"

#include "bres_animation.h"
#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_actor_animation.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_character.h"
#include "retail_character_target.h"
#include "retail_height.h"
#include "retail_player_object.h"
#include "retail_player_test_words.h"
#include "retail_random48.h"
#include "retail_random_position.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "retail_events.h"
#include "world_host_npc_strict_hosts.h"
#include "world_host_spawn.h"
#include "world_host_vehicle_physics.h"
#include "world_host_targets.h"
#include "world_session_strict_hosts.h"

#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_controls_foot_original.inc"
};
#include "world_host_controls_foot_init_original.inc"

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
        throw std::runtime_error("K25 mismatch: " + name + "\n  original:\n" + join(expected) + "  port:\n" + join(port));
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
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K25 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K25 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *who = nullptr;
    RetailCharacter *player() override { return who; }
    bool inCinematic() override { return false; } // ScriptManager::isInCinematic (Character::setAnimation's guard)
};
struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K25 fixtures"); }
};
// A Vehicle object of the Player's vehicle name (PlayerTest::getVehicle's non-NULL answer).
struct CarObject final : RetailCharacterVehicle {
    RetailActorHeadingPoint position{};
    std::vector<std::string> *log = nullptr;
    void setDriver(RetailCharacter *) override { throw std::logic_error("CarObject::setDriver"); }
    bool isLowVehicle() override { throw std::logic_error("CarObject::isLowVehicle"); }
    std::int32_t seatedAnimation() override { throw std::logic_error("CarObject::seatedAnimation"); }
    RetailActorHeadingPoint getPosition() override { // Vehicle vt+0x30 GetPosition (recorded)
        if (log)
            log->push_back("Vehicle::GetPosition");
        return position;
    }
    RetailActorHeadingPoint getRight() override { throw std::logic_error("CarObject::getRight"); }
    RetailActorHeadingPoint getFront() override { throw std::logic_error("CarObject::getFront"); }
    RetailSceneMatrix absoluteTransformation() override { throw std::logic_error("CarObject::absoluteTransformation"); }
    RetailActorHeadingPoint leftDoorAbsolutePosition() override { throw std::logic_error("CarObject::leftDoor"); }
    RetailActorHeadingPoint rightDoorAbsolutePosition() override { throw std::logic_error("CarObject::rightDoor"); }
    RetailLevelObject *driver() override { throw std::logic_error("CarObject::driver"); }
};
// The no-door exit's Player scene (OG-253): switchContext(0, false)'s constructScene and Character::
// bindAnimation over a fixture actor, as tests/retail_player_object.cpp / tests/world_host_script_game.cpp.
std::shared_ptr<const RetailActorSceneSource> sourceFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "char_pthug.bdae";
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
std::vector<CityAnimationClip> clipFixture() {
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
struct AnimationScene final : RetailActorAnimationSceneHost {
    CityScene model;
    RetailActorSceneNode &shadowNode;
    int actor = 1, root = 2, mesh = 4;
    explicit AnimationScene(RetailActorSceneNode &shadow) : shadowNode(shadow) {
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

struct Rig;
// The Player's host and its K03 targeting world: CameraManager +0x10 (mode), enterMode, combatIdle and the
// Lock::setTarget of _SetTarget are recorded.
struct PlayerHost final : StrictPlayerObjectHost, RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
    Rig *rig = nullptr;
    std::vector<std::string> *log = nullptr;
    std::int32_t cameraMode = 0;
    bool vehicleExists = true;
    bool cinematic = false;
    void note(const std::string &line) {
        if (log)
            log->push_back(line);
    }
    std::int32_t realTime() override { return 0; }
    bool isInCinematic() override { return cinematic; }
    // PlayerTest::initDriving 0x301911's CameraManager / justStoleCar callees (recorded).
    void cameraGoBehind(RetailPlayerObjectWord vehicle) override {
        note("CameraManager::goBehind " + (vehicle ? testName(vehicle) : std::string("NULL")));
    }
    void setTouchScreenInputs(bool on) override { note(fmt("CameraManager::setTouchScreenInputs %d", on ? 1 : 0)); }
    void justStoleCar(RetailPlayerObjectWord vehicle) override {
        note("PlayerTest::justStoleCar " + (vehicle ? testName(vehicle) : std::string("NULL")));
    }
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &owner) override;
    RetailPlayerTargetHost &targetWorld() override { return *this; }
    void notifyNpcTargeted(RetailTargetEntity &, bool, RetailTargetEntity &) override {
        throw std::logic_error("notifyNpcTargeted (not reached)");
    }
    RetailPlayerTargetCamera &camera() override { return *this; }
    void combatIdle(RetailTargetEntity &) override { note("combatIdle"); }
    RetailPlayerTargetLock &lock() override { return *this; }
    std::int32_t mode() override {
        note("CameraManager mode");
        return cameraMode;
    }
    void enterMode(std::int32_t mode, RetailTargetEntity &, float, bool) override { note(fmt("enterMode %d", mode)); }
    void setTarget(const std::shared_ptr<RetailTargetEntity> &target) override {
        note(target ? "Lock::setTarget object" : "Lock::setTarget NULL");
    }
    std::shared_ptr<CarObject> car = std::make_shared<CarObject>();
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord) override {
        return vehicleExists ? car : nullptr;
    }
    // ---- switchContext 0x301a75 (the no-door exit's Player scene; recorded)
    std::shared_ptr<const RetailActorSceneSource> source = sourceFixture();
    RetailActorAnimationCatalog catalog{clipFixture()};
    std::vector<std::shared_ptr<RetailActorScene>> shadows;
    std::vector<std::unique_ptr<AnimationScene>> scenes;
    std::vector<std::unique_ptr<RetailActorAnimationBinding>> bindings;
    void freezeRunningScripts(std::int32_t) override { note("ScriptManager::freezeRunningScripts"); }
    void unlockFrozenScripts() override { note("ScriptManager::unlockFrozenScripts"); }
    void resetWantedLevel() override { note("WantedLevelManager::resetWantedLevel"); }
    std::shared_ptr<RetailActorScene> constructContextScene(const char *) override {
        return std::make_shared<RetailActorScene>(source);
    }
    RetailPlayerContextAnimation bindContextAnimation(RetailActorScene &, const char *) override;
    void setContextMaterialFiltering(RetailActorScene &, bool, bool) override {}
    void setContextCulling(RetailActorScene &, std::int32_t) override {}
    void bindBodyUserData(RetailActorScene &) override {}
    void hudSwitchWeapon(std::int32_t) override { note("CHudManager::switchWeapon"); }
    void hudShowCash(bool) override { note("CHudManager::showCash"); }
    void updateContextSky(bool) override { note("GS3DStuff sky"); }
    void setMap(std::int32_t) override { note("Map::setMap"); }
    void retroEffect(bool) override { note("CHudManager::retroEffect"); }
    // ---- PlayerTest::stopDriving 0x304701's callees (recorded)
    void playSound(std::int32_t sound, bool loop) override { note(fmt("SoundManager::playEx %d %d", sound, loop ? 1 : 0)); }
    bool areBlockingCommandsSkipped() override {
        note("ScriptManager::areBlockingCommandsSkipped");
        return false;
    }
    void positionInVehicle(bool left) override { note(fmt("Character::positionInVehicle %d", left ? 1 : 0)); }
    void rotateSceneToVehicle(RetailPlayerObjectWord v) override { note("rotateSceneToVehicle " + testName(v)); }
    void vehicleStopDriving(RetailPlayerObjectWord v) override { note("Vehicle::stopDriving " + testName(v)); }
    void lockControls() override { note("CControlManager::lock"); }
    void copyVehiclePhysicInfo(RetailPlayerObjectWord v) override { note("PhysicAttributes::SetPhysicInfo " + testName(v)); }
    float vehicleSpeed(RetailPlayerObjectWord v) override {
        note("Vehicle::GetSpeed " + testName(v));
        return 0.f;
    }
    void raisePlayerEvent(std::int32_t id) override { note(fmt("EventManager::raise EvPlayer %d", id)); }
    void playerDrives(RetailPlayerObjectWord v) override {
        note("ScriptManager::playerDrives " + (v ? testName(v) : std::string("NULL")));
    }
};
// GetRandomDestination's shared lrand48 (counted).
struct Rolls final : RetailRandomPositionSource {
    std::vector<std::int32_t> values;
    std::size_t consumed = 0;
    std::int32_t lrand48() override {
        if (consumed == values.size())
            throw std::logic_error("unexpected lrand48 consumption");
        return values[consumed++];
    }
};
// K09 PhysicAttributes::Init 0x3200f9 / GetHeight(p, 0, false) 0x31ff49 of a Character's +0x1c (OG-283b):
// the production RetailWorldVehiclePhysics::init / height, recorded. Its other owners (K21 AI, K20 seats,
// K45 Vehicle attributes, the TrailMgr) are strict: the Character branch never reaches them.
struct StrictSpawnAi final : RetailSpawnAiBindings {
    RetailAiManager &manager() override { throw std::logic_error("K21 AIManager reached"); }
    RetailAiNpc &npc(RetailLevelObject &) override { throw std::logic_error("K21 npc reached"); }
    RetailAiVehicle &vehicle(RetailLevelObject &) override { throw std::logic_error("K21 vehicle reached"); }
};
struct StrictSeats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override { throw std::logic_error("K20 seat reached"); }
};
struct StrictVehicleAttributes final : RetailVehicleAttributeControllers {
    RetailHeightController &heightController(RetailVehiclePhysicAttributes &) override {
        throw std::logic_error("K45 Vehicle attributes reached");
    }
};
struct StrictLastHit final : RetailVehicleLastHitCharacters {
    std::vector<RetailCharacterLastHitVehicle *> npcLastHitVehicles() override { throw std::logic_error("K23 NPC +196 reached"); }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override { throw std::logic_error("K23 Player +196 reached"); }
};
struct PhysicCallees final : RetailSpawnPhysicCallees {
    std::vector<std::string> *log = nullptr;
    RetailWorldVehiclePhysics *k09 = nullptr;
    void init(RetailLevelObject &object, std::uint16_t material, std::uint16_t triangle,
              const RetailSpawnVector &position) override {
        log->push_back(fmt("PhysicAttributes::Init %u %u %.3f %.3f %.3f", unsigned(material), unsigned(triangle),
                           double(position[0]), double(position[1]), double(position[2])));
        k09->init(object, material, triangle, position);
    }
    float height(RetailLevelObject &object, const RetailSpawnVector &position) override {
        log->push_back(fmt("PhysicAttributes::GetHeight %.3f %.3f %.3f", double(position[0]), double(position[1]),
                           double(position[2])));
        return k09->height(object, position);
    }
};
// Weapon.cpp's callees: the device clock (Weapon::isReady 0x330a49 reads it once; recorded) and the
// WeaponManager::init unlock rows.
struct WeaponHost final : StrictWeaponHost {
    std::vector<std::string> *log = nullptr;
    std::uint32_t now = 0;
    std::uint32_t realTime() override {
        if (log)
            log->push_back("isReady 0");
        return now;
    }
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
// GameObjectManager::CreateGameObjectFromMetatype of the ten WeaponManager metatypes: the Weapon whose
// type is the list index (WeaponManager::init 0x3312cd's order), clip 12, shoot frequency 1 (isReady:
// 1000 ms after the last shot), as tests/world_host_script_game.cpp.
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
// K14 PlayerTest::switchWeapon callees (recorded).
struct PlayerWeapons final : StrictPlayerWeaponHost {
    std::vector<std::string> trace;
    void hudSwitchWeapon() override { trace.push_back("CHudManager::switchWeapon"); }
    void hudSwitchWeapon(std::int32_t id) override { trace.push_back(fmt("CHudManager::switchWeapon %d", id)); }
    void characterSwitchWeapon() override { trace.push_back("Character::switchWeapon"); }
    RetailLevelObject *target() override {
        trace.push_back("target");
        return nullptr;
    }
};
// K05 has no production combat view yet: Character::ready is reported.
struct Combat final : RetailPlayerCombatSource {
    RetailCharacterCombatContext playerCombat(RetailTargetEntity &) override {
        throw std::logic_error("K05 Character::ready 0x2f26ad (the Player's combat view)");
    }
};
b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}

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
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked Player
    // ---- the Player (GS3DStuff::playerTest), leaked as in tests/world_host_camera.cpp
    std::vector<std::string> log;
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
    // ---- the K25 part's owners
    PlayerWeapons playerWeapons;
    Combat combat;
    Rolls rolls;
    std::unique_ptr<RetailRandomPosition> randomPosition;
    // The production K09 part (OG-197) behind the K25 physics callees (OG-283b).
    StrictSpawnAi spawnAi;
    StrictAiWorld aiWorld;
    StrictSeats seats;
    StrictVehicleAttributes vehicleAttributes;
    RetailEventManager events;
    RetailRandom48 k09Random;
    StrictLastHit lastHit;
    bool bound = true;
    RetailWorldVehiclePhysics k09{RetailWorldVehiclePhysicsOwners{
        spawnAi, aiWorld, seats, vehicleAttributes, [this]() -> RetailEventManager & { return events; },
        []() -> RetailTrailManager * { return nullptr; }, k09Random,
        [this]() { return bound ? &player() : nullptr; }, [this]() -> RetailScenePoolTimer & { return timer; }, lastHit}};
    PhysicCallees physics;
    RetailWorldControlsFoot foot{RetailWorldControlsFootOwners{
        [this]() { return bound ? &player() : nullptr; }, [this]() { return weapons; },
        [this]() -> RetailPlayerTargetHost * { return &playerHost; },
        [this]() -> RetailPlayerWeaponHost & { return playerWeapons; }, combat,
        [this](RetailPlayerObjectWord word) { return playerHost.vehicleObject(word); },
        [this]() -> RetailRandomPosition & { return *randomPosition; }, physics}};

    Rig() {
        tables.setup();
        // Eight material buffers (LoadArrays' order; MATERIAL_TYPE_* = their .data images 0..7), each with
        // two isolated triangles: one near the origin (Z 10) and one 1000 away on X (Z 30).
        mesh.positions = {{0, 0, 10}, {100, 0, 10}, {0, 100, 10}, {1000, 0, 30}, {1100, 0, 30}, {1000, 100, 30}};
        mesh.buffers.resize(8);
        navigation.buffers.resize(8);
        for (std::size_t b = 0; b < 8; ++b) {
            mesh.buffers[b].indices = {0, 1, 2, 3, 4, 5};
            for (std::size_t i = 0; i < 8; ++i)
                navigation.buffers[b].neighbors[i].assign(2, std::uint16_t(i < 6 ? UINT16_MAX : 0));
            navigation.buffers[b].roadFlags = {0, 0};
            navigation.buffers[b].overlaps.resize(2);
            navigation.materialBuffers[b] = static_cast<std::uint16_t>(b);
        }
        navigation.cliffVertexKeys.resize(mesh.positions.size() * 2);
        terrain = std::make_unique<RetailHeightTerrain>(mesh, navigation);
        randomPosition = std::make_unique<RetailRandomPosition>(*terrain, rolls);
        weapons->init();
        playerHost.log = &log;
        playerHost.car->log = &log;
        weaponHost.log = &log;
        physics.log = &log;
        physics.k09 = &k09;
    }
    // GS3DStuff::load step 9's PlayerTest (never destroyed).
    RetailPlayerObject &player() {
        if (!playerObject) {
            playerHost.rig = this;
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weapons, playerContext,
                                                 playerOwner, factions};
            playerSlot = std::make_shared<RetailPlayerObject>(*world9, *world);
            playerObject = playerSlot.get();
            characterHost.who = playerObject;
            log.clear(); // the PlayerTest ctor's own _SetTarget(0, false)
            // The ctor stores context -1; step 9's switchContext(0, false) stores 0 (+0x1ac, the word the
            // WeaponManager reads). Its scene work is the K04 part's, outside these fixtures.
            playerContext = 0;
        }
        return *playerObject;
    }
};

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}
RetailPlayerContextAnimation PlayerHost::bindContextAnimation(RetailActorScene &, const char *) {
    auto shadow = std::make_shared<RetailActorScene>(source);
    rig->graph.attachActor(shadow);
    shadows.push_back(shadow);
    scenes.push_back(std::make_unique<AnimationScene>(shadow->root()));
    auto &m = rig->playerObject->movementState();
    bindings.push_back(std::make_unique<RetailActorAnimationBinding>(catalog, *scenes.back(), m.animation, m.movementFlags));
    return {bindings.back().get(), &shadow->root()};
}

std::unique_ptr<Rig> rig() { return std::make_unique<Rig>(); } // the rig is too large for the Debug stack

// ------------------------------------------------------------------ PlayerTest::resumeAttacking
void resumeRows() {
    for (std::int32_t attack : {0, 1, 7})
        for (std::uint32_t flags : {0u, 0x200u, 0xffffffffu, 0x10000200u, 0x1ffu}) {
            auto r = rig();
            auto &p = r->player();
            p.attackState = attack;
            p.movementState().movementFlags = flags;
            r->foot.resumeAttacking();
            const auto name = fmt("resumeAttacking attack=%d flags=0x%x", attack, flags);
            compare(name, section(name),
                    {fmt("= +328 %d flags 0x%x", p.attackState, p.movementState().movementFlags)});
        }
}

// ------------------------------------------------------------------ PlayerTest::toggleLock
// The locked rows reach PlayerTest::_SetTarget(NULL, true), the OG-170 native setPlayerTarget (its own
// stores of +353 / +354 are that port's; toggleLock itself leaves +355): its last statement is the Lock's
// setTarget(NULL).
void toggleRows() {
    for (int locked : {0, 1})
        for (int requested : {0, 1})
            for (int pending : {0, 1}) {
                auto r = rig();
                auto &p = r->player();
                p.targetLocked = locked != 0;
                p.lockRequested = requested != 0;
                p.lockUpdatePending = pending != 0;
                r->log.clear();
                r->foot.toggleLock();
                const auto name = fmt("toggleLock locked=%d requested=%d pending=%d", locked, requested, pending);
                auto expected = section(name);
                std::vector<std::string> port;
                if (!r->log.empty() && r->log.back() == "Lock::setTarget NULL")
                    port.push_back("_SetTarget NULL 1");
                if (locked) {
                    require(expected.size() == 2, name + ": two original rows");
                    expected.pop_back();
                    require(r->log == std::vector<std::string>{"CameraManager mode", "enterMode 0", "Lock::setTarget NULL"},
                            name + ": _SetTarget(NULL, true) of the native Player");
                    require(p.lockUpdatePending == (pending != 0), name + ": +355 kept");
                    require(!p.targetLocked && !p.lockRequested, name + ": _SetTarget(NULL) clears +353 / +354");
                } else {
                    port.push_back(fmt("= +353 %d +354 %d +355 %d", int(p.lockRequested), int(p.targetLocked),
                                       int(p.lockUpdatePending)));
                }
                compare(name, expected, port);
            }
}

// ------------------------------------------------------------------ PlayerTest::attack
// OG-276: PlayerTest::attack 0x305a1d is the K05 owner RetailWorldPlayerAttack::attack (world_host_player_attack.h,
// replayed against the original in world_host_player_attack_test); the part resolves the Player, then calls the
// owner with `first`. An unbound owner throws naming it.
void attackRows() {
    auto r = rig();
    r->player();
    const auto unbound = rejection([&] { r->foot.attack(true); });
    require(contains(unbound, "PlayerTest::attack 0x305a1d") && contains(unbound, "RetailWorldPlayerAttack"),
            "an unbound attack owner throws naming it: " + unbound);
    std::vector<int> seen;
    RetailWorldControlsFootOwners owners{
        [&]() { return r->bound ? &r->player() : nullptr; }, [&]() { return r->weapons; },
        [&]() -> RetailPlayerTargetHost * { return &r->playerHost; },
        [&]() -> RetailPlayerWeaponHost & { return r->playerWeapons; }, r->combat,
        [&](RetailPlayerObjectWord word) { return r->playerHost.vehicleObject(word); },
        [&]() -> RetailRandomPosition & { return *r->randomPosition; }, r->physics};
    owners.playerAttack = [&](bool first) {
        seen.push_back(first ? 1 : 0);
        return first;
    };
    RetailWorldControlsFoot bound{owners};
    bound.attack(true);
    bound.attack(false);
    require(seen == std::vector<int>{1, 0}, "attack(first) reaches the owner with `first`");
    r->bound = false;
    const auto noPlayer = rejection([&] { bound.attack(true); });
    require(contains(noPlayer, "0x305a1d") && seen.size() == 2, "attack before step 9 throws before the owner: " + noPlayer);
    std::cout << "PlayerTest::attack routes to its K05 owner\n";
}

// ------------------------------------------------------------------ the Character reads and calls
void playerRows() {
    auto r = rig();
    auto &foot = r->foot;
    auto &p = r->player();
    require(foot.playerExists(), "playerExists with the step-9 Player");
    p.movementState().movementFlags = 0x10004000u;
    require(foot.playerFlags240() == 0x10004000u, "playerFlags240 is Character +236");
    require(foot.playerHealth() == p.getHealth(), "playerHealth is Character::getHealth");
    require(foot.playerIsDown() == p.isDown(), "playerIsDown is Character::isDown");
    p.targetLocked = true;
    require(foot.playerTargetLocked(), "playerTargetLocked is +0x162");
    p.targetLocked = false;
    require(!foot.playerTargetLocked(), "playerTargetLocked is +0x162 (clear)");
    p.carState().combatMode = true;
    require(foot.playerCombatMode(), "playerCombatMode is +0x164");
    p.carState().combatMode = false;
    require(!foot.playerCombatMode(), "playerCombatMode is +0x164 (clear)");
    for (std::int32_t type = 0; type < 10; ++type) {
        r->weapons->setCurrent(0, type);
        require(foot.playerWeaponType() == type, fmt("playerWeaponType %d (PlayerTest::getWeapon)", type));
        require(foot.currentWeaponType() == type, fmt("currentWeaponType %d (WeaponManager::getCurrentWeapon)", type));
    }
    r->weapons->setCurrent(0, 0);
    // movement keys (+378..+381)
    for (std::int32_t key = 0; key < 4; ++key) {
        foot.setMovementKey(key, true);
        require(p.movementKeys[static_cast<std::size_t>(key)], fmt("movement key %d set", key));
        foot.setMovementKey(key, false);
        require(!p.movementKeys[static_cast<std::size_t>(key)], fmt("movement key %d cleared", key));
    }
    require(contains(rejection([&] { foot.setMovementKey(4, true); }), "PlayerTest +378 + 4"), "movement key 4 refused");
    // closest shop
    struct Shop final : RetailPlayerShop {
        std::vector<int> triggers;
        std::int32_t radius() override { return 0; }
        RetailActorHeadingPoint position() override { return {}; }
        void trigger(bool on) override { triggers.push_back(on ? 1 : 0); }
    } shop;
    require(!foot.hasClosestShop(), "no closest shop");
    require(contains(rejection([&] { foot.triggerClosestShop(); }), "NULL PlayerTest +320"), "NULL shop refused");
    p.closestShop = &shop;
    require(foot.hasClosestShop(), "closest shop");
    foot.triggerClosestShop();
    require(shop.triggers == std::vector<int>{1}, "Shop::trigger(true)");
    p.closestShop = nullptr;
    // stopMoving: the native PlayerTest::stopMoving 0x3019c9 (no walk / run flag: mode 1, no animation).
    p.movementState().movementFlags = 0;
    require(rejection([&] { foot.stopMoving(false); }).empty(), "stopMoving on foot");
    // goToCombatIdle: the K03 targets' Character::goToCombatIdle on the Player.
    r->log.clear();
    foot.goToCombatIdle();
    require(r->log == std::vector<std::string>{"combatIdle"}, "goToCombatIdle is the K03 combatIdle");
    // goFromCombatToIdle: Character::goFromCombatToIdle 0x2f27c9 on the Player (retailCharacterGoFromCombatToIdle,
    // replayed against the original by world_host_weapon): flags240 &= 0xf3ffffff, then the Player's
    // Character::setAnimation, which needs the animation timeline these fixtures do not build.
    p.movementState().movementFlags = 0x0c400001u;
    p.movementState().animation.animation = 0x32;
    require(contains(rejection([&] { foot.goFromCombatToIdle(); }), "Character::setAnimation"),
            "goFromCombatToIdle reaches the Player's Character::setAnimation");
    require(p.movementState().movementFlags == 0x00400001u, "goFromCombatToIdle clears flags240 bits 26 / 27");
    // switchWeapon: PlayerTest::switchWeapon 0x3016b5 (locked: nothing; unlocked: the K14 callees).
    p.weaponState().weaponSwitchLocked = true;
    foot.switchWeapon(false);
    require(r->playerWeapons.trace.empty(), "switchWeapon with +0x1f8 set does nothing");
    p.weaponState().weaponSwitchLocked = false;
    foot.switchWeapon(true);
    foot.switchWeapon(false);
    require(r->playerWeapons.trace == std::vector<std::string>{"CHudManager::switchWeapon 0", "Character::switchWeapon",
                                                               "target", "CHudManager::switchWeapon",
                                                               "Character::switchWeapon", "target"},
            "switchWeapon's K14 callees");
    // startDriving / stopDriving reach the native PlayerTest functions (their first host callees).
    require(contains(rejection([&] { foot.startDriving(); }), "stopSound"), "startDriving is PlayerTest::startDriving");
    p.carState().vehicleVisibleInCinematic = true;
    // (OG-253: the fixture host now answers stopDriving's sound / script callees; with no Character vehicle the
    // native body stops at its NULL vehicle.)
    require(contains(rejection([&] { foot.stopDriving(RetailPlayerCarState::exitDoor, true); }), "Character vehicle"),
            "stopDriving is PlayerTest::stopDriving");
    require(!p.carState().vehicleVisibleInCinematic, "PlayerTest::stopDriving's first store");
    // rotatePlayer: GetRotation without a scene node is the original NULL dereference.
    require(contains(rejection([&] { foot.rotatePlayer(0.0174532925199433f); }), "without a scene node"),
            "rotatePlayer without a scene node refused");
}

// ------------------------------------------------------------------ RetailControlObject identities
void vehicleRows() {
    auto r = rig();
    auto &foot = r->foot;
    auto &p = r->player();
    require(foot.playerVehicle() == 0, "no vehicle: NULL");
    p.carState().vehicle = testWord("carA");
    const auto a = foot.playerVehicle();
    require(a == 1 && foot.playerVehicle() == a, "carA identity 1, stable");
    p.carState().vehicle = testWord("carB");
    const auto b = foot.playerVehicle();
    require(b == 2, "carB identity 2");
    p.carState().vehicle = testWord("carA");
    require(foot.playerVehicle() == a, "carA keeps its identity");
    require(foot.vehicleWord(a) == testWord("carA") && foot.vehicleWord(b) == testWord("carB"),
            "identities resolve to the Player's object words");
    require(foot.identities() == 2, "two identities");
    require(contains(rejection([&] { foot.vehicleWord(0); }), "NULL Vehicle"), "identity 0 refused");
    require(contains(rejection([&] { foot.vehicleWord(3); }), "not a PlayerTest::getVehicle identity"),
            "unknown identity refused");
    r->playerHost.vehicleExists = false;
    require(foot.playerVehicle() == 0, "a name without a Vehicle object: getVehicle NULL");
    // The no-door exit of a Vehicle name without a Vehicle object (the handler's NULL +8) throws before
    // its first statement (stopDriving's +376 store).
    p.carState().vehicleVisibleInCinematic = true;
    const auto exit = rejection([&] { foot.exitVehicleToSidewalk(a); });
    require(contains(exit, "has no Vehicle object") && contains(exit, "GetPosition"),
            "exitVehicleToSidewalk of a NULL Vehicle refused");
    require(p.carState().vehicleVisibleInCinematic, "exitVehicleToSidewalk leaves no partial exit");
}

// ------------------------------------------------------------------ the no-door exit (OG-253)
// CDrivingControlHandler::onEvent 0x32e20c..0x32e2ee: stopDriving(MovingOut, true); GetRandomDestination(
// MATERIAL_TYPE_SIDEWALK, triangle, (handler +8) GetPosition, 0, 0); SetPosition; SetRotation(rotationFromTo(
// (0, 0, 1), node Z) * GetRotation); Init(material, triangle, GetPosition); dest.Z = GetHeight(dest, 0,
// false); SetPosition(dest); _SetTarget(0, true); goToIdle.
void exitRows() {
    auto r = rig();
    auto &foot = r->foot;
    auto &p = r->player();
    r->playerContext = -1; // the ctor's word (the rig pre-stores step 9's 0)
    p.switchContext(0, false); // world-load step 9: the Player's scene, shadow and animation binding
    p.carState().vehicle = testWord("car");
    p.carState().flags240 |= RetailPlayer::inVehicleFlag;
    const auto id = foot.playerVehicle();
    require(id != 0, "the Player's vehicle identity");
    r->playerHost.car->position = {1050.f, 40.f, 0.f};
    r->rolls.values = {7};
    // What the native PlayerTest::_SetTarget(NULL, true) 0x301261 records on these hosts.
    r->log.clear();
    p.setPlayerTarget(nullptr, true);
    const auto setTarget = r->log;
    r->log.clear();
    const auto rotationBefore = p.sceneNode()->root().rotation();
    foot.exitVehicleToSidewalk(id);
    // The sidewalk buffer (1): the centre nearest the vehicle (minimum = maximum = 0: the mean 0, i.e. the
    // nearest) is triangle 1 (index offset 3), (3100 / 3, 100 / 3, 30).
    const float third = 1.f / 3.f;
    const RetailHeightPoint centre{(1000.f + (1000.f + 1100.f)) * third, (100.f + (0.f + 0.f)) * third,
                                   (30.f + (30.f + 30.f)) * third};
    std::vector<std::string> expected{"SoundManager::playEx 101 1",
                                      "ScriptManager::areBlockingCommandsSkipped",
                                      "Character::positionInVehicle 1",
                                      "rotateSceneToVehicle car",
                                      "Vehicle::stopDriving car",
                                      "CControlManager::lock",
                                      "PhysicAttributes::SetPhysicInfo car",
                                      "Vehicle::GetSpeed car",
                                      "EventManager::raise EvPlayer 10",
                                      "ScriptManager::playerDrives NULL",
                                      "Vehicle::GetPosition",
                                      fmt("PhysicAttributes::Init 1 3 %.3f %.3f %.3f", double(centre[0]),
                                          double(centre[1]), double(centre[2])),
                                      fmt("PhysicAttributes::GetHeight %.3f %.3f %.3f", double(centre[0]),
                                          double(centre[1]), double(centre[2]))};
    expected.insert(expected.end(), setTarget.begin(), setTarget.end());
    compare("exitVehicleToSidewalk", expected, r->log);
    require(r->rolls.consumed == 1, "GetRandomDestination consumes one shared lrand48");
    require(p.carState().carState == RetailPlayerCarState::movingOut, "stopDriving(MovingOut)");
    require(!(p.carState().flags240 & RetailPlayer::inVehicleFlag), "stopDriving clears the in-vehicle bit");
    require(p.carState().vehicle == testWord("car"),
            "the Character vehicle stays for finishedStopDriving");
    // PhysicInfo[0] of the Player's PhysicAttributes (the production K09 owner) against the original Init
    // 0x3200f9 run on this fixture: +0x00 buffer, +0x08 index offset, +0x0c..+0x2c the translated vertices,
    // +0x30..+0x38 the normal, +0x40..+0x48 the cache; +0x3c and +0x4c..+0x57 are not written (poison).
    auto &controller = r->k09.physicInfo(p);
    const auto &info = controller.state(0);
    const auto word = [](float value) {
        std::uint32_t out;
        std::memcpy(&out, &value, sizeof out);
        return out;
    };
    require((originalExitInit[0] & 0xffffu) == info.triangle.buffer &&
                (originalExitInit[2] & 0xffffu) == info.triangle.indexOffset,
            "PhysicInfo[0] = the sidewalk triangle (original +0x00 / +0x08)");
    require(info.selectedNode == &r->terrain->heightmapNode() && info.hasHeightmap, "PhysicInfo[0] +0x04 = s_heightmap");
    for (std::size_t v = 0; v < 3; ++v)
        for (std::size_t k = 0; k < 3; ++k)
            require(word(info.vertices[v][k]) == originalExitInit[3 + v * 3 + k],
                    fmt("PhysicAttributes::Init vertex %zu.%zu word", v, k));
    for (std::size_t k = 0; k < 3; ++k) {
        require(word(info.normal[k]) == originalExitInit[12 + k], fmt("PhysicAttributes::Init normal %zu word", k));
        require(word(info.cached[k]) == originalExitInit[16 + k], fmt("PhysicAttributes::Init cache %zu word", k));
    }
    require(originalExitInit[15] == 0xa5a5a5a5u && originalExitInit[19] == 0xa5a5a5a5u &&
                originalExitInit[20] == 0xa5a5a5a5u && originalExitInit[21] == 0xa5a5a5a5u,
            "the original Init leaves +0x3c and +0x4c..+0x57");
    require(&controller == &r->k09.physicInfo(p), "one PhysicAttributes (+0x1c) per Player");
    const auto at = p.sceneNode()->root().position();
    require(at[0] == centre[0] && at[1] == centre[1] && at[2] == 30.f,
            fmt("SetPosition(dest, Z = GetHeight): %.4f %.4f %.4f", double(at[0]), double(at[1]), double(at[2])));
    // The fixture scene's absolute Z axis is (0, 0, 1): rotationFromTo is the identity quaternion.
    require(p.sceneNode()->root().rotation() == rotationBefore, "SetRotation(identity * GetRotation)");
    require(p.isCurrentAnimation(p.getSpecificAnimation(165)), "goToIdle selects the idle animation");
    // The no-door exit before world-load step 9 is the original NULL dereference.
    r->bound = false;
    require(contains(rejection([&] { foot.exitVehicleToSidewalk(id); }), "PlayerTest::GetPlayer() is NULL"),
            "exitVehicleToSidewalk without a Player");
}

// ------------------------------------------------------------------ the shared no-door exit body (OG-607)
// retailCarButtonExitToSidewalk (world_host_controls_foot.h) over a recording host: the statements of
// CDrivingControlHandler::onEvent 0x32e20c..0x32e2ee in the disassembly's order, with each value flowing
// where the original passes it (GetRandomDestination's triangle into Init, GetHeight into destination.Z).
struct RecordingSidewalkExitHost final : RetailCarButtonSidewalkExitHost {
    std::vector<std::string> log;
    static std::string point(const RetailSidewalkExitPoint &p) {
        return fmt("%.3f %.3f %.3f", double(p[0]), double(p[1]), double(p[2]));
    }
    void stopDriving(std::int32_t state, bool left) override { log.push_back(fmt("stopDriving %d %d", state, left)); }
    std::uint16_t sidewalkMaterial() override {
        log.push_back("sidewalkMaterial");
        return 6;
    }
    RetailSidewalkExitPoint vehiclePosition() override {
        log.push_back("vehiclePosition");
        return {10.f, 20.f, 30.f};
    }
    RetailSidewalkExitPoint randomDestination(std::uint16_t material, std::uint16_t &triangle,
                                              const RetailSidewalkExitPoint &position, float minimum,
                                              float maximum) override {
        log.push_back(fmt("randomDestination %u %s %.3f %.3f", unsigned(material), point(position).c_str(),
                          double(minimum), double(maximum)));
        triangle = 45;
        return {100.f, 200.f, 300.f};
    }
    void setPosition(const RetailSidewalkExitPoint &position) override { log.push_back("setPosition " + point(position)); }
    void alignRotationToSceneUp() override { log.push_back("alignRotationToSceneUp"); }
    RetailSidewalkExitPoint playerPosition() override {
        log.push_back("playerPosition");
        return {101.f, 201.f, 301.f};
    }
    void initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                              const RetailSidewalkExitPoint &position) override {
        log.push_back(fmt("initPhysicAttributes %u %u %s", unsigned(material), unsigned(triangle), point(position).c_str()));
    }
    float physicHeight(const RetailSidewalkExitPoint &position) override {
        log.push_back("physicHeight " + point(position));
        return 12.5f;
    }
    void clearTarget() override { log.push_back("clearTarget"); }
    void goToIdle() override { log.push_back("goToIdle"); }
};

void sharedExitRows() {
    RecordingSidewalkExitHost host;
    retailCarButtonExitToSidewalk(host);
    const std::vector<std::string> expected{
        "stopDriving 7 1",                                                   // 0x32e216 bl stopDriving(r1 7, r2 1)
        "sidewalkMaterial",                                                  // 0x32e226 ldrh GOT 0x970
        "vehiclePosition",                                                   // 0x32e22e [handler +8] vt+0x30
        "randomDestination 6 10.000 20.000 30.000 0.000 0.000",              // 0x32e248 (r10, sp+0xae, pos, 0, 0)
        "setPosition 100.000 200.000 300.000",                               // 0x32e256 (p +4) vt+0x40
        "alignRotationToSceneUp",                                            // 0x32e258..0x32e2aa
        "playerPosition",                                                    // 0x32e2bc (p +4) vt+0x30
        "initPhysicAttributes 6 45 101.000 201.000 301.000",                 // 0x32e2c6 Init(r10, [sp+0xae], pos)
        "physicHeight 100.000 200.000 300.000",                              // 0x32e2d2 GetHeight(dest, 0, false)
        "setPosition 100.000 200.000 12.500",                                // 0x32e2d6 str Z, 0x32e2e0 vt+0x40
        "clearTarget",                                                       // 0x32e2e8 _SetTarget(0, 1)
        "goToIdle"};                                                         // 0x32e2ee Character::goToIdle
    compare("retailCarButtonExitToSidewalk", expected, host.log);

    // The base host answers nothing: each statement is refused naming its callee, and the body stops at its
    // first statement.
    RetailCarButtonSidewalkExitHost bare;
    const auto first = rejection([&] { retailCarButtonExitToSidewalk(bare); });
    require(contains(first, "unbound host") && contains(first, "PlayerTest::stopDriving"),
            "an unbound host refuses the first statement: " + first);
    RetailSidewalkExitPoint at{};
    std::uint16_t triangle = 0;
    const std::vector<std::pair<const char *, std::function<void()>>> methods{
        {"PlayerTest::stopDriving", [&] { bare.stopDriving(7, true); }},
        {"MATERIAL_TYPE_SIDEWALK", [&] { bare.sidewalkMaterial(); }},
        {"CDrivingControlHandler +8", [&] { bare.vehiclePosition(); }},
        {"GetRandomDestination", [&] { bare.randomDestination(0, triangle, at, 0.f, 0.f); }},
        {"SetPosition", [&] { bare.setPosition(at); }},
        {"SetRotation", [&] { bare.alignRotationToSceneUp(); }},
        {"vt+0x30 GetPosition (0x32e2bc)", [&] { bare.playerPosition(); }},
        {"PhysicAttributes::Init", [&] { bare.initPhysicAttributes(0, 0, at); }},
        {"PhysicAttributes::GetHeight", [&] { bare.physicHeight(at); }},
        {"_SetTarget", [&] { bare.clearTarget(); }},
        {"Character::goToIdle", [&] { bare.goToIdle(); }}};
    for (const auto &[callee, call] : methods) {
        const auto refused = rejection(call);
        require(contains(refused, "unbound host") && contains(refused, callee),
                std::string("the base host refuses ") + callee + ": " + refused);
    }
}

// ------------------------------------------------------------------ PlayerTest::initDriving 0x301911
// The disassembly: strb value, +377; ScriptManager::isInCinematic && value return; _SetTarget(NULL, true);
// +368 NULL: +368 = +312, then (not in a cinematic) CameraManager::goBehind(+368), setTouchScreenInputs(false);
// +368 set: (not in a cinematic) setTouchScreenInputs(true), setAnim(getSpecificAnimation(0xa5), true, false,
// false, 1.0f), justStoleCar(+312), +368 = +312 = 0, flags240 &= 0xffffefff.
void initDrivingRows() {
    auto r = rig();
    auto &foot = r->foot;
    auto &p = r->player();
    auto &script = p.scriptState();
    // What the native PlayerTest::_SetTarget(NULL, true) 0x301261 records on these hosts.
    r->log.clear();
    p.setPlayerTarget(nullptr, true);
    const auto setTarget = r->log;
    require(!setTarget.empty() && setTarget.back() == "Lock::setTarget NULL", "_SetTarget(NULL, true) recorded");
    const auto then = [&](std::vector<std::string> rest) {
        auto rows = setTarget;
        rows.insert(rows.end(), rest.begin(), rest.end());
        return rows;
    };
    // In a cinematic with value true: only the +377 store.
    r->playerHost.cinematic = true;
    r->log.clear();
    foot.initDriving(true);
    require(p.carState().unknown377 && r->log.empty(), "initDriving(true) in a cinematic stores +377 and returns");
    // In a cinematic with value false: _SetTarget(NULL, true), +368 = +312, no camera.
    script.nearVehicle = testWord("car");
    script.moveToTarget.reset();
    foot.initDriving(false);
    require(!p.carState().unknown377, "initDriving(false) stores +377");
    require(r->log == setTarget, "initDriving in a cinematic: _SetTarget(NULL, true) only");
    require(script.moveToTarget == testWord("car"), "initDriving: +368 = +312");
    // Not in a cinematic, +368 NULL: goBehind(+368), setTouchScreenInputs(false).
    r->playerHost.cinematic = false;
    script.moveToTarget.reset();
    r->log.clear();
    foot.initDriving(true);
    require(r->log == then({"CameraManager::goBehind car", "CameraManager::setTouchScreenInputs 0"}),
            "initDriving with +368 NULL: _SetTarget, goBehind, setTouchScreenInputs(false)");
    require(script.moveToTarget == testWord("car") &&
                script.nearVehicle == testWord("car"),
            "initDriving with +368 NULL keeps +312");
    // +368 set: setTouchScreenInputs(true), then the Player's setAnim (Character::setAnimation needs the
    // animation timeline these fixtures do not build).
    r->log.clear();
    require(contains(rejection([&] { foot.initDriving(true); }), "Character::setAnimation"),
            "initDriving with +368 set reaches PlayerTest::setAnim");
    require(r->log == then({"CameraManager::setTouchScreenInputs 1"}),
            "initDriving with +368 set: _SetTarget, setTouchScreenInputs(true) before setAnim");
    // OG-253: +368 NULL and +312 NULL (0x301992..0x3019ac): +368 = NULL and CameraManager::goBehind(NULL)
    // (FollowCamera::goBehind returns on it), then setTouchScreenInputs(false). No throw.
    script.nearVehicle.reset();
    script.moveToTarget.reset();
    r->log.clear();
    foot.initDriving(false);
    require(r->log == then({"CameraManager::goBehind NULL", "CameraManager::setTouchScreenInputs 0"}),
            "initDriving with +312 NULL: goBehind(NULL), setTouchScreenInputs(false)");
    require(!script.moveToTarget && !script.nearVehicle, "initDriving with +312 NULL leaves +368 NULL");
}

// ------------------------------------------------------------------ explicit-throw boundaries
void boundaryRows() {
    auto r = rig();
    // The WeaponManager before WeaponManager::init: its refusal (no weapon list).
    auto empty = rig();
    empty->player();
    RetailWeaponManager bare(empty->ammo, empty->weaponObjects, empty->weaponHost, empty->weaponManagerHost);
    RetailWorldControlsFoot noWeapon{RetailWorldControlsFootOwners{
        [&]() { return &empty->player(); }, [&]() { return &bare; },
        [&]() -> RetailPlayerTargetHost * { return &empty->playerHost; },
        [&]() -> RetailPlayerWeaponHost & { return empty->playerWeapons; }, empty->combat,
        [&](RetailPlayerObjectWord word) { return empty->playerHost.vehicleObject(word); },
        [&]() -> RetailRandomPosition & { return *empty->randomPosition; }, empty->physics}};
    require(!rejection([&] { noWeapon.currentWeaponType(); }).empty(), "currentWeaponType before WeaponManager::init");
    // Before world-load step 9 every Player callee is the original NULL dereference.
    r->bound = false;
    auto &foot = r->foot;
    require(!foot.playerExists(), "playerExists before step 9");
    const std::vector<std::pair<const char *, std::function<void()>>> calls{
        {"playerFlags240", [&] { foot.playerFlags240(); }},
        {"playerHealth", [&] { foot.playerHealth(); }},
        {"playerIsDown", [&] { foot.playerIsDown(); }},
        {"playerTargetLocked", [&] { foot.playerTargetLocked(); }},
        {"playerCombatMode", [&] { foot.playerCombatMode(); }},
        {"playerWeaponType", [&] { foot.playerWeaponType(); }},
        {"playerVehicle", [&] { foot.playerVehicle(); }},
        {"goFromCombatToIdle", [&] { foot.goFromCombatToIdle(); }},
        {"goToCombatIdle", [&] { foot.goToCombatIdle(); }},
        {"startDriving", [&] { foot.startDriving(); }},
        {"setMovementKey", [&] { foot.setMovementKey(0, true); }},
        {"stopMoving", [&] { foot.stopMoving(false); }},
        {"resumeAttacking", [&] { foot.resumeAttacking(); }},
        {"move", [&] { foot.move(0.f, 1.f); }},
        {"attack", [&] { foot.attack(true); }},
        {"toggleLock", [&] { foot.toggleLock(); }},
        {"initDriving", [&] { foot.initDriving(true); }},
        {"switchWeapon", [&] { foot.switchWeapon(false); }},
        {"hasClosestShop", [&] { foot.hasClosestShop(); }},
        {"triggerClosestShop", [&] { foot.triggerClosestShop(); }},
        {"stopDriving", [&] { foot.stopDriving(6, true); }},
        {"exitVehicleToSidewalk", [&] { foot.exitVehicleToSidewalk(1); }},
        {"rotatePlayer", [&] { foot.rotatePlayer(0.f); }}};
    for (const auto &[name, call] : calls)
        require(contains(rejection(call), "PlayerTest::GetPlayer() is NULL"), std::string(name) + " before step 9");
    // currentWeaponType reads only the WeaponManager.
    require(rejection([&] { foot.currentWeaponType(); }).empty(), "currentWeaponType needs no Player");
}

// ------------------------------------------------------------------ the facade
struct Drive final : RetailControlDrivePart {
    std::vector<std::string> &calls;
    explicit Drive(std::vector<std::string> &c) : calls(c) {}
    void setRadioToggle(bool t) override { calls.push_back(fmt("setRadioToggle %d", t)); }
    bool radioToggleToggled() override { calls.push_back("radioToggleToggled"); return true; }
    bool vehicleRadioOn(RetailControlObject v) override { calls.push_back(fmt("vehicleRadioOn %u", unsigned(v))); return true; }
    void setVehicleRadioOn(RetailControlObject v, bool on) override { calls.push_back(fmt("setVehicleRadioOn %u %d", unsigned(v), on)); }
    void vehicleAccelerate(RetailControlObject v, float f) override { calls.push_back(fmt("vehicleAccelerate %u %g", unsigned(v), f)); }
    void vehicleBrake(RetailControlObject v, float f) override { calls.push_back(fmt("vehicleBrake %u %g", unsigned(v), f)); }
    void vehicleTurn(RetailControlObject v, bool p, float a) override { calls.push_back(fmt("vehicleTurn %u %d %g", unsigned(v), p, a)); }
    void vehicleShoot(RetailControlObject v) override { calls.push_back(fmt("vehicleShoot %u", unsigned(v))); }
    void setVehicleControl(RetailControlObject v, std::int32_t i, float f) override {
        calls.push_back(fmt("setVehicleControl %u %d %g", unsigned(v), i, f));
    }
    bool vehicleExitBlocked(RetailControlObject v) override { calls.push_back(fmt("vehicleExitBlocked %u", unsigned(v))); return true; }
    bool vehicleCanExit(RetailControlObject v, bool l) override { calls.push_back(fmt("vehicleCanExit %u %d", unsigned(v), l)); return true; }
    void playRadio(std::int32_t s) override { calls.push_back(fmt("playRadio %d", s)); }
    void stopRadio() override { calls.push_back("stopRadio"); }
    void nextRadioStation() override { calls.push_back("nextRadioStation"); }
};
struct Ui final : RetailControlUiPart {
    std::vector<std::string> &calls;
    explicit Ui(std::vector<std::string> &c) : calls(c) {}
    bool inCinematic() override { calls.push_back("inCinematic"); return true; }
    bool raceStarting() override { calls.push_back("raceStarting"); return true; }
    bool tutorialsEnabled() override { calls.push_back("tutorialsEnabled"); return true; }
    void skipCutscene() override { calls.push_back("skipCutscene"); }
    std::uint32_t realTime() override { calls.push_back("realTime"); return 77; }
    void setPlayerCombatMode(bool v) override { calls.push_back(fmt("setPlayerCombatMode %d", v)); }
    void hudWalking() override { calls.push_back("hudWalking"); }
    void hudDriving() override { calls.push_back("hudDriving"); }
    void hudSniping() override { calls.push_back("hudSniping"); }
    void minimapFollow(RetailControlCameraTarget t) override { calls.push_back(fmt("minimapFollow %d", int(t))); }
    void cameraEnterMode(std::int32_t m, RetailControlCameraTarget t, float tr, std::int32_t f) override {
        calls.push_back(fmt("cameraEnterMode %d %d %g %d", m, int(t), tr, f));
    }
    void cameraUpdateUpVector(float a) override { calls.push_back(fmt("cameraUpdateUpVector %g", a)); }
    void fpsZoom(std::int32_t f) override { calls.push_back(fmt("fpsZoom %d", f)); }
    void fpsIncVerticalAngle(float a) override { calls.push_back(fmt("fpsIncVerticalAngle %g", a)); }
    std::int32_t orientation() override { calls.push_back("orientation"); return 3; }
    void pauseAllSounds() override { calls.push_back("pauseAllSounds"); }
    void pushInGameMenu() override { calls.push_back("pushInGameMenu"); }
    void setTutorialIds(std::int32_t a, std::int32_t b) override { calls.push_back(fmt("setTutorialIds %d %d", a, b)); }
    std::int32_t menuDepth() override { calls.push_back("menuDepth"); return 2; }
    void popAllMenus(bool v) override { calls.push_back(fmt("popAllMenus %d", v)); }
    void pushMenu(const char *n, bool v) override { calls.push_back(fmt("pushMenu %s %d", n, v)); }
    void debugKey(RetailControlHandlerKind h, std::int32_t k, bool p) override {
        calls.push_back(fmt("debugKey %d %d %d", int(h), k, p));
    }
};

void facadeRows() {
    auto r = rig();
    std::vector<std::string> calls;
    Drive drive(calls);
    Ui ui(calls);
    RetailWorldControlHost host(r->foot, drive, ui);
    RetailControlHost &h = host;
    require(h.inCinematic() && h.raceStarting() && h.tutorialsEnabled(), "K44 reads");
    h.skipCutscene();
    require(h.realTime() == 77u && h.orientation() == 3 && h.menuDepth() == 2, "K44 values");
    h.setPlayerCombatMode(true);
    h.hudWalking();
    h.hudDriving();
    h.hudSniping();
    h.minimapFollow(RetailControlCameraTarget::vehicle);
    h.cameraEnterMode(4, RetailControlCameraTarget::player, 0.3f, 0);
    h.cameraUpdateUpVector(0.5f);
    h.fpsZoom(50);
    h.fpsIncVerticalAngle(-1.f);
    h.pauseAllSounds();
    h.pushInGameMenu();
    h.setTutorialIds(12422, 12423);
    h.popAllMenus(false);
    h.pushMenu("Tutorial", true);
    h.debugKey(RetailControlHandlerKind::driving, 'E', true);
    h.setRadioToggle(true);
    require(h.radioToggleToggled() && h.vehicleRadioOn(5) && h.vehicleExitBlocked(5) && h.vehicleCanExit(5, false),
            "K26 reads");
    h.setVehicleRadioOn(5, false);
    h.vehicleAccelerate(5, 1.f);
    h.vehicleBrake(5, 0.5f);
    h.vehicleTurn(5, true, 0.25f);
    h.vehicleShoot(5);
    h.setVehicleControl(5, 2, 0.75f);
    h.playRadio(3);
    h.stopRadio();
    h.nextRadioStation();
    compare("facade forwarding", {
        "inCinematic", "raceStarting", "tutorialsEnabled", "skipCutscene", "realTime", "orientation", "menuDepth",
        "setPlayerCombatMode 1", "hudWalking", "hudDriving", "hudSniping", "minimapFollow 2", "cameraEnterMode 4 1 0.3 0",
        "cameraUpdateUpVector 0.5", "fpsZoom 50", "fpsIncVerticalAngle -1", "pauseAllSounds", "pushInGameMenu",
        "setTutorialIds 12422 12423", "popAllMenus 0", "pushMenu Tutorial 1", "debugKey 1 69 1", "setRadioToggle 1",
        "radioToggleToggled", "vehicleRadioOn 5", "vehicleExitBlocked 5", "vehicleCanExit 5 0", "setVehicleRadioOn 5 0",
        "vehicleAccelerate 5 1", "vehicleBrake 5 0.5", "vehicleTurn 5 1 0.25", "vehicleShoot 5",
        "setVehicleControl 5 2 0.75", "playRadio 3", "stopRadio", "nextRadioStation"}, calls);
    // The K25 rows reach the part.
    auto &p = r->player();
    p.movementState().movementFlags = 0x2000u;
    require(h.playerExists() && h.playerFlags240() == 0x2000u, "K25 rows reach the part");
    h.setMovementKey(2, true);
    require(p.movementKeys[2], "setMovementKey through the facade");
    p.attackState = 0;
    h.resumeAttacking();
    require(p.attackState == 1, "resumeAttacking through the facade");
    require(calls.size() == 36, "no K25 row reaches the K26 / K44 parts");
}
} // namespace

int main() {
    try {
        resumeRows();
        toggleRows();
        attackRows();
        playerRows();
        vehicleRows();
        exitRows();
        sharedExitRows();
        initDrivingRows();
        boundaryRows();
        facadeRows();
        std::cout << "world_host_controls_foot: " << checks << " checks, " << std::size(oracle) << " original rows\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "world_host_controls_foot: " << e.what() << '\n';
        return 1;
    }
}
