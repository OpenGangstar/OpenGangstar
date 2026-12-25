// OG-204 (K06): RetailWorldPlayerVehicle, the vehicle side of the Player host (world_host_player_vehicle.h).
// world_host_player_vehicle_oracle.inc is the original ARM code run under unicorn
// (port/build/reviews/OG-204/og204_oracle.py): Vehicle::getNearestDoorDummy 0x30b22d + isLeftDoor 0x307e41,
// PlayerTest::stopDriving 0x304776..0x3047ba (the scene rotation) and 0x3047d0..0x3047e4 (SetPhysicInfo),
// PlayerTest::updateCarInteraction 0x3043ba..0x30441a (SetXForm and the facing stores). The test drives the
// part over a native Player (RetailPlayerObject) and native Vehicles / LevelObjects with synthetic scenes
// and requires the original rows, the native owners' state and the explicit-throw boundaries.
#include "world_host_player_vehicle.h"

#include "bres_animation.h"
#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_actor_graph.h"
#include "retail_actor_physics.h"
#include "retail_actor_scene.h"
#include "retail_character.h"
#include "retail_collada_animator.h"
#include "retail_height.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_trail.h"
#include "retail_vehicle.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "retail_player_fixture.h"
#include "world_host_npc_strict_hosts.h"
#include "world_host_vehicle_attributes.h"
#include "world_host_vehicle_physics.h"
#include "world_session_strict_hosts.h"

#include "Box2D.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_player_vehicle_oracle.inc"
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
std::string hex(std::uint32_t v) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "%08x", v);
    return buffer;
}
std::string hexList(std::initializer_list<float> values) {
    std::string out;
    for (float v : values)
        out += (out.empty() ? "" : ",") + hex(bits(v));
    return out;
}
std::vector<float> parseFloats(const std::string &list) {
    std::vector<float> out;
    std::stringstream in(list);
    std::string word;
    while (std::getline(in, word, ','))
        out.push_back(fromBits(static_cast<std::uint32_t>(std::stoul(word, nullptr, 16))));
    return out;
}
// The value after `key=` up to the next space (or the end).
std::string field(const std::string &text, const std::string &key) {
    const auto at = text.find(key + "=");
    if (at == std::string::npos)
        throw std::runtime_error("oracle field " + key + " missing in " + text);
    const auto begin = at + key.size() + 1;
    return text.substr(begin, text.find(' ', begin) - begin);
}
std::map<std::string, std::vector<std::string>> sections(const std::string &prefix) {
    std::map<std::string, std::vector<std::string>> out;
    for (const auto &l : oracle)
        if (std::string(l.section).rfind(prefix, 0) == 0)
            out[l.section].emplace_back(l.line);
    require(!out.empty(), "no oracle rows for " + prefix);
    return out;
}

// ---- the LevelObject world (genuine owners), as tests/world_host_camera.cpp.
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K06 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K06 fixtures");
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
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K06 fixtures"); }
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
        throw std::logic_error("the K06 fixtures construct no node");
    }
};
b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}

// The Vehicle callees Vehicle::startDriving / stopDriving (cleanupSounds) / closeDoor reach, recorded.
struct VehicleHost final : StrictVehicleHost {
    Rig *rig = nullptr;
    std::vector<std::string> log;
    RetailTrailManager trails;
    const RetailLevelObject *player() override;
    void saveAndStopRadio(RetailVehicle &) override { log.push_back("saveAndStopRadio"); }
    void stopSound(std::int32_t id) override { log.push_back("stopSound " + std::to_string(id)); }
    void stopCarSounds(RetailVehicle &) override { log.push_back("stopCarSounds"); }
    void updateCarSounds(RetailVehicle &, float, std::uint32_t) override { log.push_back("updateCarSounds"); }
    void startCarSounds(RetailVehicle &) override { log.push_back("startCarSounds"); }
    RetailTrailManager &trailManager() override { return trails; }
    void closeDoor(RetailVehicle &, bool left) override { log.push_back(left ? "closeDoor left" : "closeDoor right"); }
    // OG-252: the callees of Vehicle::immobilize / mobilize / openDoor / openDoorFromInside.
    bool blockingCommandsSkipped() override {
        log.push_back("blockingCommandsSkipped");
        return false;
    }
    void toggleInterior(RetailVehicle &, bool v) override { log.push_back(std::string("toggleInterior ") + (v ? "1" : "0")); }
    void enableSkinning(RetailVehicle &, bool v) override { log.push_back(std::string("enableSkinning ") + (v ? "1" : "0")); }
    void enableBackfaceCulling(RetailVehicle &, bool v) override {
        log.push_back(std::string("enableBackfaceCulling ") + (v ? "1" : "0"));
    }
    std::int32_t playSound(std::int32_t id, bool loop, bool flag) override {
        log.push_back("playSound " + std::to_string(id) + (loop ? " 1" : " 0") + (flag ? " 1" : " 0"));
        return 0;
    }
};

// OG-252: a CSceneNodeAnimator door construction (constructAnimator's DefaultFactory) with the three
// door clips setDoorAnim 0x30a52d selects.
std::shared_ptr<RetailColladaAnimator> doorAnimator() {
    auto library = std::make_shared<CityAnimationLibrary>();
    library->path = "./door.bdae";
    library->commonCacheMetadata = 0;
    library->animationCount = 1;
    library->tracks.push_back({0, "source", "door-node", CityAnimationTransform::translation, 1, 0, 1,
                               {{0, {0, 0, 0, 0}}, {300, {1, 0, 0, 0}}}});
    library->clips.push_back({"car_open_door", 100, {}, CityAnimationSource{0, 0, 100}});
    library->clips.push_back({"car_close_door", 100, {}, CityAnimationSource{1, 100, 200}});
    library->clips.push_back({"car_exit_car", 100, {}, CityAnimationSource{2, 200, 300}});
    return RetailColladaAnimator::create(library);
}

CityMetatypeCatalog metatypeCatalog() {
    CityMetatypeCatalog catalog;
    for (const char *name : {"car", "driver"}) {
        CityMetatypeRecord record;
        record.type = 3;
        record.name = name;
        record.sourceNameLength = static_cast<std::uint32_t>(record.name.size());
        catalog.records.push_back(record);
    }
    return catalog;
}

struct Rig {
    // ---- LevelObject world
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes = metatypeCatalog();
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked objects
    VehicleHost vehicleHost;
    Scenes factory;
    // ---- the Player (GS3DStuff::playerTest)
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
    // ---- the K06 part's owners
    std::map<std::string, std::shared_ptr<RetailLevelObject>> objects; // the fixtures, by their load names
    std::unique_ptr<RetailWorldVehicleAttributes> attributes;
    std::unique_ptr<RetailWorldPlayerVehicle> part;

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
        attributes = std::make_unique<RetailWorldVehicleAttributes>(
            RetailWorldVehicleAttributesOwners{[this]() { return terrain.get(); }, *world});
        part = std::make_unique<RetailWorldPlayerVehicle>(RetailWorldPlayerVehicleOwners{
            [this]() { return playerObject; }, *attributes, vehicleHost});
    }
    // GS3DStuff::load step 9's PlayerTest (never destroyed, as in tests/world_host_camera.cpp).
    RetailPlayerObject &player() {
        if (!playerObject) {
            playerHost.rig = this;
            auto *weapons = new RetailWeaponManager(ammo, weaponObjects, weaponHost, weaponManagerHost);
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weapons, playerContext,
                                                 playerOwner, factions};
            playerSlot = std::make_shared<RetailPlayerObject>(*world9, *world);
            playerObject = playerSlot.get();
            characterHost.who = playerObject;
        }
        return *playerObject;
    }
    // OG-255: the Player's object word of a fixture object (the Vehicle* PlayerTest +312 holds).
    RetailPlayerObjectWord word(const std::string &name) { return player().objectWords().word(*objects.at(name)); }
    // LevelObject::Load 0x316fed with a constructed scene at `position`.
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
    // Never destroyed (~Vehicle reaches the K08 host).
    RetailVehicle &vehicle(const std::string &name, bool withScene) {
        auto &slot = *new std::shared_ptr<RetailVehicle>(std::make_shared<RetailVehicle>(level, *world, vehicleHost));
        if (withScene)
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
};

const RetailLevelObject *VehicleHost::player() { return rig->playerObject; }

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}

// The rig is leaked: its leaked objects keep scene and graph edges to it.
Rig &rig() { return *new Rig(); }

// ------------------------------------------------------------------ Vehicle::getNearestDoorDummy
void nearestRows() {
    for (const auto &[section, lines] : sections("nearestDoor ")) {
        require(lines.size() == 1, "one nearestDoor row");
        const auto pos = parseFloats(field(section, "pos"));
        const auto left = parseFloats(field(section, "left"));
        const auto right = parseFloats(field(section, "right"));
        const bool isLeft = retailVehicleNearestDoorIsLeft({left[0], left[1], left[2]}, {right[0], right[1], right[2]},
                                                           {pos[0], pos[1], pos[2]});
        require(lines[0] == std::string("= ") + (isLeft ? "left" : "right") + " z=00000000", "K06 mismatch: " + section);
    }
    // The part: the Player's GetPosition, then the door dummies (+316 / +320) vt+0xb8. A Vehicle without
    // grabbed dummies is the original NULL dereference.
    auto &r = rig();
    r.placedPlayer({10, 20, 30});
    r.vehicle("car_01", true);
    require(throwsType<RetailPlayerNullDereference>([&] { r.part->nearestDoor(r.word("car_01")); }),
            "getNearestDoorDummy without door dummies is a NULL dereference");
    require(throwsType<RetailPlayerNullDereference>([&] { r.part->moveToDoor(r.word("car_01"), RetailPlayerDoor::left); }),
            "moveToDoor without the door dummy is a NULL dereference");
    require(throwsType<RetailPlayerNullDereference>([&] { r.part->moveToDoor(r.word("car_01"), RetailPlayerDoor::none); }),
            "moveToDoor with +324 NULL is a NULL dereference");
}

// ------------------------------------------------------------------ PlayerTest::stopDriving scene rotation
void rotateRows() {
    for (const auto &[section, lines] : sections("rotateSceneToVehicle ")) {
        require(lines.size() == 1, "one rotate row");
        const auto q = parseFloats(field(section, "q"));
        const RetailSceneQuaternion vehicleRotation{q[0], q[1], q[2], q[3]};
        const auto pure = retailPlayerSceneRotationFromVehicle(vehicleRotation);
        require(lines[0] == "= " + hexList({pure[0], pure[1], pure[2], pure[3]}), "K06 mismatch: " + section + " got " +
                                                                                     hexList({pure[0], pure[1], pure[2], pure[3]}));
        // The part over the native Player and Vehicle scenes.
        auto &r = rig();
        auto &player = r.placedPlayer({0, 0, 0});
        auto &car = r.vehicle("car_01", true);
        car.sceneNode()->root().setRotation(vehicleRotation);
        r.part->rotateSceneToVehicle(r.word("car_01"));
        const auto &got = player.sceneNode()->root().rotation();
        require(lines[0] == "= " + hexList({got[0], got[1], got[2], got[3]}), "K06 part mismatch: " + section);
    }
    auto &r = rig();
    r.vehicle("car_01", true);
    r.player(); // no scene yet: the sceneNode (+0x14) is read first
    require(throwsType<RetailPlayerNullDereference>([&] { r.part->rotateSceneToVehicle(r.word("car_01")); }),
            "a Player without its sceneNode is a NULL dereference");
    r.placedPlayer({0, 0, 0});
    r.vehicle("car_02", false);
    require(throwsType<RetailPlayerNullDereference>([&] { r.part->rotateSceneToVehicle(r.word("car_02")); }),
            "LevelObject::GetRotation without the vehicle's scene node is a NULL dereference");
}

// ------------------------------------------------------------------ SetPhysicInfo
void copyRows() {
    const auto rows = sections("copyVehiclePhysicInfo ");
    require(rows.at("copyVehiclePhysicInfo physics=0") == std::vector<std::string>{"= calls 0"},
            "physicAttributes NULL skips SetPhysicInfo");
    require(rows.at("copyVehiclePhysicInfo physics=1") ==
                std::vector<std::string>{"SetPhysicInfo vehicle+0x18->+8 slot 0", "= calls 1"},
            "SetPhysicInfo(vehicle PhysicInfo[0], 0)");
    // The Player always owns its PhysicAttributes (PlayerTest ctor); a Vehicle before CreateBody has none:
    // the original's +0x18 -> +8 read is a NULL dereference.
    auto &r = rig();
    r.player();
    r.vehicle("car_01", false);
    require(r.player().characterPhysics() != nullptr, "the Player owns PhysicAttributes");
    require(throwsType<RetailPlayerNullDereference>([&] { r.part->copyVehiclePhysicInfo(r.word("car_01")); }),
            "SetPhysicInfo of a Vehicle without PhysicAttributes is a NULL dereference");
}

// ------------------------------------------------------------------ syncBodyToPosition / faceAwayFromVehicleRight
void syncFaceRows() {
    for (const auto &[section, lines] : sections("syncFace ")) {
        require(lines.size() == 5 && lines[0] == "GetPosition" && lines[1] == "GetPosition" && lines[3] == "GetRight",
                "the original GetPosition x2, SetXForm, GetRight order");
        const auto pos = parseFloats(field(section, "pos"));
        const auto right = parseFloats(field(section, "right"));
        // The facing words: the sign bit of each GetRight word flipped.
        require(lines[4] == "= facing " + hexList({-right[0], -right[1], -right[2]}), "K06 facing mismatch: " + section);
        auto &r = rig();
        auto &player = r.placedPlayer({pos[0], pos[1], pos[2]});
        r.part->syncBodyToPosition();
        const auto *body = player.characterPhysics()->actor().body();
        const auto at = body->GetPosition();
        require(lines[2] == "SetXForm " + hexList({at.x, at.y}) + " angle " + hex(bits(body->GetAngle())),
                "K06 SetXForm mismatch: " + section + " got " + hexList({at.x, at.y}));
        // GetRight of a native vehicle: the facing is its sign-flipped words.
        auto &car = r.vehicle("car_01", true);
        car.sceneNode()->root().setRotation(retailSceneEulerQuaternion(0.f, 0.f, pos[0] * 0.001f));
        car.sceneNode()->root().updateAbsolutePosition(true);
        const auto native = car.getRight();
        r.part->faceAwayFromVehicleRight(r.word("car_01"));
        require(hexList({player.facing[0], player.facing[1], player.facing[2]}) ==
                    hexList({-native[0], -native[1], -native[2]}),
                "facing = -GetRight of the vehicle");
    }
    auto &r = rig();
    r.player(); // no body yet (and no scene)
    require(!rejection([&] { r.part->syncBodyToPosition(); }).empty(), "GetPosition without a scene throws");
}

// ------------------------------------------------------------------ the Vehicle's own callees
void vehicleRows() {
    auto &r = rig();
    auto &player = r.placedPlayer({0, 0, 0});
    auto &car = r.vehicle("car_01", true);
    r.object("driver_07");
    // GS3DStuff::s_vehicle.
    require(!r.part->doorVehicle(), "s_vehicle starts NULL");
    r.part->setDoorVehicle(r.word("car_01"));
    require(r.part->doorVehicle() == r.word("car_01"), "s_vehicle = +312");
    r.part->clearDoorVehicle();
    require(!r.part->doorVehicle(), "s_vehicle = 0");
    // LevelObject::GetMetatype 0x316a51: the GetMetatypeFromName index.
    require(r.part->metatype(r.word("driver_07")) == 1 && r.part->metatype(r.word("car_01")) == 0, "GetMetatype");
    // Vehicle::setDriver 0x308e49(Player): +0x2b8 = the Player (no +968 / +972 stores for the Player).
    const auto driverMetatype = car.tuning().driverMetatype;
    r.part->setDriverToPlayer(r.word("car_01"));
    require(car.driverObject() == &player &&
                car.contactState().driver == &player.characterPhysics()->actor().ownerState() &&
                car.tuning().driverMetatype == driverMetatype,
            "setDriver(Player)");
    // Vehicle::startDriving 0x311149.
    r.vehicleHost.log.clear();
    r.part->vehicleStartDriving(r.word("car_01"));
    require((car.driveFlags() & 0x10u) && !(car.flags() & 4u) && r.vehicleHost.log == std::vector<std::string>{"startCarSounds"},
            "Vehicle::startDriving");
    // Vehicle::stopDriving 0x309189 with the Player driving: _cleanupSounds' Player branch, setDriver(0).
    r.vehicleHost.log.clear();
    r.part->vehicleStopDriving(r.word("car_01"));
    require(r.vehicleHost.log == std::vector<std::string>{"saveAndStopRadio", "stopSound 123", "stopSound 106",
                                                          "stopCarSounds", "updateCarSounds"} &&
                car.driverObject() == nullptr && !(car.driveFlags() & 0x10u) && (car.flags() & 4u),
            "Vehicle::stopDriving");
    // Vehicle vt+0x58 GetSpeed 0x307ba5.
    require(r.part->vehicleSpeed(r.word("car_01")) == car.getSpeedKmh(), "Vehicle::GetSpeed");
    // Vehicle::closeDoor 0x30a58d: the K08 RetailVehicleHost row.
    r.vehicleHost.log.clear();
    r.part->closeDoor(r.word("car_01"), true);
    r.part->closeDoor(r.word("car_01"), false);
    require(r.vehicleHost.log == std::vector<std::string>{"closeDoor left", "closeDoor right"}, "Vehicle::closeDoor");
    // OG-252: Vehicle::immobilize 0x30a231 / mobilize 0x30a3e5 are RetailVehicle's: after
    // areBlockingCommandsSkipped they dereference the three bodies, which this LevelObject-loaded car
    // has not created (the original NULL dereference). The body rows are retail_vehicle_test's.
    for (const auto &[name, call] : std::vector<std::pair<std::string, std::function<void()>>>{
             {"Vehicle::immobilize 0x30a231", [&] { r.part->immobilize(r.word("car_01")); }},
             {"Vehicle::mobilize 0x30a3e5", [&] { r.part->mobilize(r.word("car_01")); }}}) {
        r.vehicleHost.log.clear();
        const auto message = rejection(call);
        require(message.find(name) != std::string::npos &&
                    r.vehicleHost.log == std::vector<std::string>{"blockingCommandsSkipped"},
                name + " reaches RetailVehicle: " + message);
    }
    // openDoor 0x313a7d / openDoorFromInside 0x3139f9 over the vehicle's door animators (+760 / +764).
    r.vehicleHost.log.clear();
    require(rejection([&] { r.part->openDoor(r.word("car_01"), true); }).find("+760") != std::string::npos &&
                !car.isDoorClosed(true),
            "openDoor without a door animator: +1002 = 0, then setDoorAnim's NULL +760 call");
    auto left = doorAnimator(), right = doorAnimator();
    car.bindDoorAnimators(left.get(), right.get());
    r.vehicleHost.log.clear();
    r.part->openDoor(r.word("car_01"), true);
    r.part->openDoorFromInside(r.word("car_01"), false);
    const std::vector<std::string> opened{"toggleInterior 1", "enableSkinning 1", "enableBackfaceCulling 0",
                                          "playSound 122 0 1"};
    auto twice = opened;
    twice.insert(twice.end(), opened.begin(), opened.end());
    require(r.vehicleHost.log == twice && car.isDoorOpened(true) && car.isDoorOpened(false) &&
                left->timeline()->currentClipIndex() == 0 && right->timeline()->currentClipIndex() == 2,
            "Vehicle::openDoor (car_open_door) / openDoorFromInside (car_exit_car)");
    car.bindDoorAnimators(nullptr, nullptr);
    // Words: one this Player never issued, the empty word (NULL), and a non-Vehicle where the original word
    // is a Vehicle*.
    require(rejection([&] { r.part->vehicleSpeed(RetailPlayerObjectWord(9999)); }).find("names no live LevelObject") !=
                std::string::npos,
            "an unknown object word throws");
    require(throwsType<RetailPlayerNullDereference>([&] { r.part->vehicleSpeed({}); }),
            "the empty word is the original NULL dereference");
    require(throwsType<std::logic_error>([&] { r.part->vehicleStartDriving(r.word("driver_07")); }),
            "a non-Vehicle Vehicle* word throws");
    require(throwsType<std::logic_error>([&] { r.part->metatype(RetailPlayerObjectWord(9999)); }), "GetMetatype of an unknown object word throws");
    // No Player.
    auto &empty = rig();
    empty.vehicle("car_01", true);
    require(throwsType<std::logic_error>([&] { empty.part->setDriverToPlayer(RetailPlayerObjectWord(9999)); }), "no PlayerTest throws");
    require(throwsType<std::logic_error>([&] { empty.part->syncBodyToPosition(); }), "no PlayerTest throws");
}

// ------------------------------------------------------------------ OG-661: ~Vehicle over its Player
// Vehicle D2 0x311499's Player block (0x3114d6..0x3114f2, 0x311674..0x3116ba) with the production Player, its object
// words, the K06 rows and the K09 rows. The strict seat and AI world owners prove that D2 compares the
// Player's words and resolves nothing through them.
namespace og661 {
namespace fixture = retail_player_fixture;
struct World;
struct Host final : fixture::PlayerFixtureHost {
    using fixture::PlayerFixtureHost::PlayerFixtureHost;
    RetailWorldPlayerVehicle *part = nullptr;
    bool hudIsNearShop() override { fixture::notReached("isNearShop"); }
    void hudNearShop() override { fixture::notReached("nearShop"); }
    void hudNotNearShop() override { fixture::notReached("notNearShop"); }
    void raiseNpcVehicleEvent(std::int32_t, RetailPlayerObjectWord) override { fixture::notReached("EvNPCVehicle"); }
    bool vehicleIsDead(RetailPlayerObjectWord) override { fixture::notReached("vehicle isDead"); }
    bool moveTo(RetailPlayerObjectWord) override { fixture::notReached("moveTo"); }
    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord) override { fixture::notReached("vehicleFields"); }
    void justStoleCar(RetailPlayerObjectWord) override { fixture::notReached("justStoleCar"); }
    void immobilize(RetailPlayerObjectWord) override { fixture::notReached("immobilize"); }
    void lockControls() override { log("CControlManager::lock"); }
    void retypeUsedVehicle(RetailPlayerObjectWord) override {}
    RetailPlayerObjectWord vehicleWord(const RetailCharacterVehicle *seat) override {
        require(!seat, "~Vehicle stores only setVehicle(0)");
        return {};
    }
    void positionInVehicle(bool left) override { log("Character::positionInVehicle(" + std::to_string(left) + ")"); }
    void rotateSceneToVehicle(RetailPlayerObjectWord v) override {
        log("rotateSceneToVehicle");
        part->rotateSceneToVehicle(v);
    }
    void vehicleStopDriving(RetailPlayerObjectWord v) override {
        log("Vehicle::stopDriving");
        part->vehicleStopDriving(v);
    }
    // The fixture cars have no body, so no PhysicAttributes: the row resolves its Vehicle and copies nothing.
    void copyVehiclePhysicInfo(RetailPlayerObjectWord v) override {
        log("SetPhysicInfo from metatype " + std::to_string(part->metatype(v)));
    }
    float vehicleSpeed(RetailPlayerObjectWord v) override {
        log("Vehicle::GetSpeed");
        return part->vehicleSpeed(v);
    }
    void releaseRentedVehicle(RetailPlayerObjectWord v) override {
        log("setLastUsedVehicle releases metatype " + std::to_string(part->metatype(v)));
    }
};
struct CarHost final : StrictVehicleHost {
    World *w = nullptr;
    RetailTrailManager trails;
    const RetailLevelObject *player() override;
    RetailVehicle *playerVehicle() override;
    const RetailVehicle *playerMoveTarget() override;
    bool playerVehicleIs(const RetailVehicle &) override;
    bool playerMoveTargetIs(const RetailVehicle &) override;
    void playerLeaveDestroyedVehicle() override;
    void playerStopMovingTo() override;
    void saveAndStopRadio(RetailVehicle &) override {}
    void stopSound(std::int32_t) override {}
    void stopCarSounds(RetailVehicle &) override {}
    void updateCarSounds(RetailVehicle &, float, std::uint32_t) override {}
    RetailTrailManager &trailManager() override { return trails; }
    void vehicleDestroyed(RetailVehicle &) override;
    void destroyCarSounds(RetailVehicle &) override {}
    void dropExplosionAnimator(RetailVehicle &) override {}
    bool hasNode(RetailVehicle &, RetailVehicleNode) override { return false; }
};
struct Bindings final : RetailSpawnAiBindings {
    RetailAiManager &manager() override { throw std::logic_error("AIManager (not reached)"); }
    RetailAiNpc &npc(RetailLevelObject &) override { throw std::logic_error("AI npc view (not reached)"); }
    RetailAiVehicle &vehicle(RetailLevelObject &) override { throw std::logic_error("AI vehicle view (not reached)"); }
};
struct Seats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override { throw std::logic_error("seat vehicle (not reached)"); }
};
struct LastHit final : RetailVehicleLastHitCharacters {
    std::vector<RetailCharacterLastHitVehicle *> npcLastHitVehicles() override {
        throw std::logic_error("last hit (not reached)");
    }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override { throw std::logic_error("last hit (not reached)"); }
};
struct World : fixture::FixtureWorld<Host> {
    CarHost carHost;
    RetailWorldVehicleAttributes attributes{
        RetailWorldVehicleAttributesOwners{[this]() { return &terrain; }, physicsWorld}};
    Bindings bindings;
    StrictAiWorld aiWorld;
    Seats seats;
    LastHit lastHit;
    RetailRandom48 random48;
    std::shared_ptr<fixture::TestPlayer> owned;
    std::function<void(RetailVehicle &)> inDestructor; // called from the EvVehicleDestroyed row
    RetailWorldPlayerVehicle part{RetailWorldPlayerVehicleOwners{[this]() { return player; }, attributes, carHost}};
    RetailWorldVehiclePhysics k09{RetailWorldVehiclePhysicsOwners{
        bindings, aiWorld, seats, attributes,
        []() -> RetailEventManager & { throw std::logic_error("EventManager (not reached)"); },
        [this]() { return &carHost.trails; }, random48, [this]() { return player; },
        [this]() -> RetailScenePoolTimer & { return timer; }, lastHit}};
    World() {
        carHost.w = this;
        host.part = &part;
        for (std::size_t i = 1; i < 4; ++i) {
            metatypes.records[i].name = "car_" + std::to_string(i);
            metatypes.records[i].type = 3;
            metatypes.records[i].sourceNameLength = 5;
        }
        weapons.init();
        owned = fixture::createPlayer(*this);
        owned->switchContext(0, false);
        lines.clear();
    }
    std::shared_ptr<RetailVehicle> car(int metatype) {
        auto result = std::make_shared<RetailVehicle>(level, physicsWorld, carHost);
        static_cast<RetailLevelObject &>(*result).load(
            Rig::basic("car_" + std::to_string(metatype), {100.f * metatype, 0, 0}), factory);
        result->sceneNode()->root().setRotation(retailSceneEulerQuaternion(0.f, 0.f, 0.25f * metatype));
        result->sceneNode()->root().updateAbsolutePosition(true);
        return result;
    }
    // updateCarInteraction case 5's stores: +188 / +316, +312, flags240 bit 0x400, the Vehicle's driver.
    RetailPlayerObjectWord seat(RetailVehicle &v) {
        const auto word = player->objectWords().word(v);
        player->setVehicleWord(word);
        player->scriptState().nearVehicle = word;
        player->movementState().movementFlags |= 0x400u;
        player->carState().vehicleVisibleInCinematic = true;
        part.setDriverToPlayer(word);
        lines.clear();
        return word;
    }
    RetailPlayerObjectWord moveTo(RetailVehicle &v) {
        const auto word = player->objectWords().word(v);
        player->scriptState().moveToTarget = word;
        player->movementState().movementFlags |= 0x1000u;
        lines.clear();
        return word;
    }
    bool dead(RetailPlayerObjectWord word) {
        return throwsType<std::logic_error>([&] { player->objectWords().object(word, "OG-661"); });
    }
};
const RetailLevelObject *CarHost::player() { return w->player; }
RetailVehicle *CarHost::playerVehicle() { return w->k09.playerVehicle(); }
const RetailVehicle *CarHost::playerMoveTarget() { return w->k09.playerMoveTarget(); }
bool CarHost::playerVehicleIs(const RetailVehicle &v) { return w->k09.playerVehicleIs(v); }
bool CarHost::playerMoveTargetIs(const RetailVehicle &v) { return w->k09.playerMoveTargetIs(v); }
void CarHost::playerLeaveDestroyedVehicle() { w->k09.playerLeaveDestroyedVehicle(); }
void CarHost::playerStopMovingTo() { w->k09.playerStopMovingTo(); }
void CarHost::vehicleDestroyed(RetailVehicle &v) {
    w->lines.push_back("EvVehicleDestroyed(" + std::to_string(v.metatype()) + ")");
    if (w->inDestructor)
        w->inDestructor(v);
}
// The world session's GameObjectManager::setDestroying, then the last owner's release.
void destroy(std::shared_ptr<RetailVehicle> &car) {
    car->beginDestruction();
    car.reset();
}

// PlayerTest::stopDriving 0x304701 (7, true), setVehicle(0), setLastUsedVehicle(0), in the original order.
const std::vector<std::string> leaves(int metatype) {
    const auto car = std::to_string(metatype);
    return {"SoundManager::playEx(101,1,1)", "ScriptManager::areBlockingCommandsSkipped",
            "Character::positionInVehicle(1)", "rotateSceneToVehicle", "Vehicle::stopDriving", "CControlManager::lock",
            "SetPhysicInfo from metatype " + car, "Vehicle::GetSpeed", "EventManager::raise(type=22,id=10)",
            "ScriptManager::playerDrives(null)", "setLastUsedVehicle releases metatype " + car};
}
void requireLeft(World &w, const std::string &label) {
    auto &p = *w.player;
    require(!p.carState().vehicle && !p.scriptState().nearVehicle && !p.lastUsedVehicle,
            label + ": setVehicle(0), +312 = 0, setLastUsedVehicle(0)");
    require(p.carState().carState == 7 && !p.carState().vehicleVisibleInCinematic &&
                !(p.movementState().movementFlags & 0x400u) && p.exitPendingFlag(),
            label + ": stopDriving(7, true): +372 = 7, +376 = 0, flags240 bit 0x400 clear, +260 = 1");
}
void requireStopped(World &w, const std::string &label) {
    auto &p = *w.player;
    require(!p.scriptState().moveToTarget && !(p.movementState().movementFlags & 0x1000u) &&
                (p.movementState().movementFlags & 0xffu) == 1u,
            label + ": initMoveTo(0), stopMoving(false), flags240 bit 0x1000 clear");
}
// The calls without the two gate reads of each getVehicle.
std::vector<std::string> calls(const World &w) {
    std::vector<std::string> out;
    for (const auto &line : w.lines)
        if (line != "ScriptManager::isInCinematic")
            out.push_back(line);
    return out;
}
std::string joined(const std::vector<std::string> &lines) {
    std::string out;
    for (const auto &line : lines)
        out += "\n  " + line;
    return out;
}
void requireCalls(const World &w, std::vector<std::string> expected, int destroyed, const std::string &label) {
    expected.push_back("EvVehicleDestroyed(" + std::to_string(destroyed) + ")");
    require(calls(w) == expected, label + ": calls" + joined(calls(w)));
}

void checks() {
    { // The Player's own car.
        World w;
        auto car = w.car(1);
        const auto word = w.seat(*car);
        const auto rotation = retailPlayerSceneRotationFromVehicle(car->sceneNode()->root().rotation());
        destroy(car);
        requireCalls(w, leaves(1), 1, "seated");
        requireLeft(w, "seated");
        require(w.player->sceneNode()->root().rotation() == rotation, "seated: the rotation came from the destroyed car");
        require(w.dead(word) && !w.player->objectWords().holds(word, nullptr), "the word of the destroyed car throws again");
    }
    { // The +368 move target only.
        World w;
        auto car = w.car(1);
        const auto word = w.moveTo(*car);
        destroy(car);
        requireCalls(w, {}, 1, "move target");
        requireStopped(w, "move target");
        require(w.player->carState().carState == 0 && w.dead(word), "move target: no stopDriving; the word is dead");
    }
    { // Both.
        World w;
        auto car = w.car(1);
        w.seat(*car);
        w.moveTo(*car);
        destroy(car);
        requireCalls(w, leaves(1), 1, "both");
        requireLeft(w, "both");
        requireStopped(w, "both");
    }
    { // Seated in one car, walking to another; an unrelated third one dies first.
        World w;
        auto car = w.car(1), other = w.car(2), third = w.car(3);
        const auto seat = w.seat(*car), target = w.moveTo(*other);
        destroy(third);
        requireCalls(w, {}, 3, "unrelated car");
        require(w.player->carState().vehicle == seat && w.player->scriptState().moveToTarget == target &&
                    w.player->carState().carState == 0,
                "an unrelated car leaves the Player's words");
        w.lines.clear();
        destroy(other);
        requireCalls(w, {}, 2, "other car as target");
        requireStopped(w, "other car as target");
        require(w.player->carState().vehicle == seat && w.player->objectWords().holds(seat, car.get()) &&
                    (w.player->movementState().movementFlags & 0x400u) && car->driverObject() == w.player,
                "other car as target: the Player stays seated");
        w.lines.clear();
        destroy(car);
        requireCalls(w, leaves(1), 1, "then the seat");
        requireLeft(w, "then the seat");
    }
    { // A cinematic with +376 clear hides the car (getVehicle 0x301231 is NULL): the original leaves +188 dangling.
      // Only compares follow, so the next car's destructor runs; every resolving reader still reports the dead word.
        World w;
        auto car = w.car(1), other = w.car(2);
        const auto word = w.seat(*car);
        w.player->scriptState().moveToTarget = word;
        w.player->carState().vehicleVisibleInCinematic = false;
        w.host.frameCinematic = 1;
        require(!w.player->getVehicleWord() && !w.player->getVehicleIs(*car) && w.player->moveTargetIs(*car),
                "getVehicle's cinematic NULL");
        destroy(car);
        require(w.player->carState().vehicle == word && (w.player->movementState().movementFlags & 0x400u),
                "hidden seat: ~Vehicle leaves +188");
        requireStopped(w, "hidden seat's move target");
        w.host.frameCinematic = 0;
        w.player->scriptState().moveToTarget = word;
        w.lines.clear();
        destroy(other);
        requireCalls(w, {}, 2, "a car after the dangling one");
        require(w.player->carState().vehicle == word && w.player->scriptState().moveToTarget == word && w.dead(word) &&
                    throwsType<std::logic_error>([&] { w.part.vehicleSpeed(word); }),
                "the dead words stay, and resolving one still throws");
        w.player->carState().vehicle.reset();
        w.player->lastUsedVehicle.reset();
        w.player->scriptState().moveToTarget.reset();
    }
    { // Inside the destructor the words still identify the car; every resolving lookup reports it.
        World w;
        auto car = w.car(1);
        const auto word = w.player->objectWords().word(*car);
        const auto other = w.car(2);
        car->beginDestruction();
        require(throwsType<std::logic_error>([&] { car->beginDestruction(); }), "beginDestruction runs once");
        w.player->scriptState().moveToTarget = word;
        w.inDestructor = [&](RetailVehicle &v) {
            const auto &words = w.player->objectWords();
            w.lines.push_back(std::string("in ~Vehicle: ") + (words.names(word, v) ? "names " : "") +
                              (words.names(word, *other) ? "other " : "") + (words.holds(word, &v) ? "holds " : "") +
                              (w.player->moveTargetIs(v) ? "target " : "") + (w.dead(word) ? "dead" : ""));
        };
        w.lines.clear();
        car.reset();
        w.inDestructor = nullptr;
        require(calls(w) == std::vector<std::string>{"EvVehicleDestroyed(1)", "in ~Vehicle: names target dead"},
                "the words inside ~Vehicle" + joined(calls(w)));
        w.player->scriptState().moveToTarget.reset();
    }
}
} // namespace og661
} // namespace

int main() {
    try {
        nearestRows();
        rotateRows();
        copyRows();
        syncFaceRows();
        vehicleRows();
        og661::checks();
    } catch (const std::exception &e) {
        std::cerr << "world_host_player_vehicle_test: " << e.what() << '\n';
        return 1;
    }
    std::cout << "K06 player vehicle checks passed (" << checks << ")\n";
    return 0;
}
