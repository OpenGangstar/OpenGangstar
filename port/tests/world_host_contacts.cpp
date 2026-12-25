// OG-200 (HOST_INVENTORY.md cluster K23): RetailWorldContactHost (world_host_contacts.h) and
// RetailWorldVisibilityHost (world_host_visibility.h), the production ContactListener and
// GS3DStuff::updateVisibility hosts of the world session, against original execution
// (tests/world_host_contacts_original.inc, port/build/reviews/OG-200/og200_oracle.py).
//
// The oracle runs, under unicorn over the original libsanangeles.so:
//   ContactListener::Add 0x320351 / Persist 0x31d7a1 / Remove 0x31a5ed over 64 scenarios of two shapes
//       whose bodies' Box2DUserInfo name the scenario's objects (two Vehicles, an NPC, the Player, a
//       Rocket, another LevelObject, or no user data), every callee the listener reaches recorded;
//   Vehicle::playHorn 0x312fb9 for five lrand48 seeds and four +972 (driver behaviour) values;
//   GS3DStuff::AddRenderables 0x2dc20d over a scene graph of the step-4 city's node classes with two
//       compiled (detached) mesh nodes, from six roots and four type filters.
//
// Here:
//   1. every "contact" scenario is replayed through the native RetailContactListener over Box2D
//      bodies carrying RetailPhysicsBodyData (dispatch by user data), with a role host answering
//      the scenario's objects (the oracle's stubs): the listener's calls and the final records must
//      be the original's;
//   2. every "playHorn" row is replayed through retailVehiclePlayHorn over a native RetailVehicle, a
//      seeded RetailRandom48 and the session's K12 RetailWorldSound over a recording RetailAudio
//      (playEx reaches GLMediaPlayer.playSoundBig: OG-199);
//   3. the "graph" / "renderables" rows are replayed through RetailWorldVisibilityHost over a
//      RetailVisibilityWorld / RetailBatchCityStream built from the oracle's graph, with the native
//      retailVisibilityAddRenderables;
//   4. the production bindings: RetailWorldContactHost over native Vehicles, an NPC and the
//      PlayerTest linked in GameObjectManager lists (owner resolution, the live role records,
//      every read and operation, the strict K20 part and the unanswered owners).
#include "world_host_contacts.h"
#include "world_host_visibility.h"

#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_actor_graph.h"
#include "retail_audio.h"
#include "retail_batch_grid.h"
#include "retail_character.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_jump.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_vehicle.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "world_host_npc_vehicle.h"
#include "world_host_sound.h"
#include "world_session_strict_hosts.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <list>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleRow {
    const char *section, *line;
};
const OracleRow oracle[] = {
#include "world_host_contacts_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> bool rejected(F f) {
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}
// The message of the exception `f` throws ("" when it returns).
template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}
bool contains(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }
std::string fmt(const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}
std::string g(float value) { return fmt("%.9g", static_cast<double>(value)); }
std::string g3(const RetailContactVector &v) { return g(v.x) + "," + g(v.y) + "," + g(v.z); }
std::vector<std::string> split(const std::string &text, char separator) {
    std::vector<std::string> out;
    std::string item;
    std::istringstream in(text);
    while (std::getline(in, item, separator))
        out.push_back(item);
    return out;
}
std::vector<std::string> words(const std::string &text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string w; in >> w;)
        out.push_back(w);
    return out;
}
// Oracle sections in file order.
std::vector<std::string> sections(const char *prefix) {
    std::vector<std::string> out;
    for (const auto &row : oracle)
        if (std::strncmp(row.section, prefix, std::strlen(prefix)) == 0 && (out.empty() || out.back() != row.section))
            out.emplace_back(row.section);
    return out;
}
std::vector<std::string> rows(const std::string &section) {
    std::vector<std::string> out;
    for (const auto &row : oracle)
        if (section == row.section)
            out.emplace_back(row.line);
    require(!out.empty(), "no oracle rows for " + section);
    return out;
}
std::size_t compared = 0;
std::size_t unreached = 0; // oracle rows of calls the production pass never makes
void compare(const std::string &section, const std::vector<std::string> &expected, const std::vector<std::string> &got) {
    if (expected != got) {
        std::cerr << section << "\n  original:\n";
        for (const auto &r : expected)
            std::cerr << "    " << r << '\n';
        std::cerr << "  port:\n";
        for (const auto &r : got)
            std::cerr << "    " << r << '\n';
        throw std::runtime_error("K23 mismatch: " + section);
    }
    compared += got.size();
}

b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}

// =============================================================== 1. ContactListener dispatch
// One scenario object: its Box2D owner identity (the body user data's owner) and the fields the
// oracle wrote into its original object (the scenario row's "key=value" list).
struct Role {
    std::string name;
    RetailPhysicsOwnerState owner{0, 0, 0, 0};
    RetailPhysicsBodyData data{&owner, std::nullopt, {0, 0, 0, 0}, false};
    std::map<std::string, std::string> fields;
    RetailContactVehicleState vehicle{0, false, 0, nullptr, 0};
    RetailContactNpcState npc{0, false, 0, {0, 0, 0}};
    RetailContactCharacterState character{nullptr, 0};
    RetailContactRocketState rocket{nullptr, false};
    RetailContactVector dest{0, 0, 0};
    bool has(const char *key) const { return fields.count(key) != 0; }
    const std::string &field(const char *key) const {
        const auto it = fields.find(key);
        if (it == fields.end())
            throw std::logic_error("the original " + name + " has no " + key + " (its vtable slot is unset)");
        return it->second;
    }
    int integer(const char *key) const { return std::stoi(field(key)); }
    float real(const char *key) const { return std::stof(field(key)); }
    RetailContactVector vector(const char *key) const {
        const auto v = split(field(key), ',');
        require(v.size() == 3, "vector field " + std::string(key));
        return {std::stof(v[0]), std::stof(v[1]), std::stof(v[2])};
    }
};

// The oracle's stubs as a RetailContactHost over the scenario's roles.
struct RoleHost final : RetailContactHost {
    std::map<std::string, Role> roles;
    std::vector<std::string> log;
    Role &role(RetailPhysicsOwnerState &owner) {
        for (auto &[name, r] : roles)
            if (&r.owner == &owner)
                return r;
        throw std::logic_error("an owner that is not a scenario object");
    }
    Role *byName(const std::string &name) { return name == "-" ? nullptr : &roles.at(name); }
    RetailPhysicsOwnerState *ownerOf(const std::string &name) {
        auto *r = byName(name);
        return r ? &r->owner : nullptr;
    }
    std::string label(const RetailPhysicsOwnerState *owner) {
        for (auto &[name, r] : roles)
            if (&r.owner == owner)
                return name;
        require(owner == nullptr, "a record names an owner that is not a scenario object");
        return "-";
    }
    Role &character(RetailPhysicsOwnerState &owner, const char *what) {
        auto &r = role(owner);
        if (r.name != "N" && r.name != "P")
            throw std::logic_error(std::string(what) + " of " + r.name);
        return r;
    }
    RetailContactNpcState &npc(RetailPhysicsOwnerState &owner) override {
        auto &r = role(owner);
        require(r.name == "N", "npc record of " + r.name);
        return r.npc;
    }
    RetailContactVehicleState &vehicle(RetailPhysicsOwnerState &owner) override {
        auto &r = role(owner);
        require(r.name == "V1" || r.name == "V2", "vehicle record of " + r.name);
        return r.vehicle;
    }
    RetailContactRocketState &rocket(RetailPhysicsOwnerState &owner) override {
        auto &r = role(owner);
        require(r.name == "R", "rocket record of " + r.name);
        return r.rocket;
    }
    RetailContactCharacterState &character(RetailPhysicsOwnerState &owner) override {
        return character(owner, "character record").character;
    }
    RetailPhysicsOwnerState *playerOwner() override { return &roles.at("P").owner; }
    RetailPhysicsOwnerState *playerVehicle() override { return ownerOf(roles.at("P").field("veh")); }
    RetailContactVector position(RetailPhysicsOwnerState &owner) override { return role(owner).vector("pos"); }
    RetailContactVector front(RetailPhysicsOwnerState &owner) override { return role(owner).vector("front"); }
    RetailContactVector right(RetailPhysicsOwnerState &owner) override { return role(owner).vector("right"); }
    float speed(RetailPhysicsOwnerState &owner) override {
        auto &r = role(owner);
        return r.has("speed") ? r.real("speed") : 0.0f;
    }
    bool dead(RetailPhysicsOwnerState &owner) override {
        auto &r = role(owner);
        return r.has("dead") && r.integer("dead") != 0;
    }
    bool dying(RetailPhysicsOwnerState &owner) override { return character(owner, "isDying").integer("dying") != 0; }
    std::int32_t health(RetailPhysicsOwnerState &owner) override { return character(owner, "getHealth").integer("health"); }
    std::int32_t metatype(RetailPhysicsOwnerState &owner) override { return role(owner).integer("meta"); }
    RetailContactVector destination(RetailPhysicsOwnerState &owner) override {
        return character(owner, "destination").dest;
    }
    void setDestination(RetailPhysicsOwnerState &owner, RetailContactVector v, int limitCm) override {
        auto &r = character(owner, "setDestination");
        log.push_back("setDestination " + r.name + " " + g3(v) + " " + std::to_string(limitCm));
        r.dest = v;
    }
    void runToLocationBase(RetailPhysicsOwnerState &owner, RetailContactVector v) override {
        log.push_back("runToLocation " + character(owner, "runToLocation").name + " " + g3(v));
    }
    void setTarget(RetailPhysicsOwnerState &owner, RetailPhysicsOwnerState &v) override {
        log.push_back("setTarget " + character(owner, "setTarget").name + " " + label(&v));
    }
    void hitByCar(RetailPhysicsOwnerState &owner, int direction, float amount, RetailPhysicsOwnerState &v) override {
        log.push_back("hitByCar " + character(owner, "hitByCar").name + " " + std::to_string(direction) + " " + g(amount) +
                      " " + label(&v));
    }
    void lockPlayerControls() override { log.push_back("lock"); }
    void playerOnObjectKilled(RetailPhysicsOwnerState &owner) override { log.push_back("onObjectKilled " + label(&owner)); }
    void playHorn(RetailPhysicsOwnerState &owner) override { log.push_back("playHorn " + label(&owner)); }
    void explode(RetailPhysicsOwnerState &owner, bool drawEffect) override {
        log.push_back("explode " + label(&owner) + " " + (drawEffect ? "1" : "0"));
    }
    void collision(RetailPhysicsOwnerState &owner, RetailContactVector v, int other) override {
        log.push_back("collision " + label(&owner) + " " + g3(v) + " " + std::to_string(other));
    }
    void raisePlayerEvent4() override { log.push_back("raise 22 4"); }
};

const std::map<std::string, std::int32_t> categories{{"V1", 3}, {"V2", 3}, {"N", 5}, {"P", 8}, {"R", 12}, {"O", 7}};

void replayContact(const std::string &section) {
    const auto expected = rows(section);
    const auto parts = split(expected.front(), '|');
    const auto head = words(parts.at(0));
    require(head.size() == 10 && head[0] == "scenario", section + ": scenario row");
    RoleHost host;
    for (std::size_t i = 1; i < parts.size(); ++i) {
        const auto w = words(parts[i]);
        auto &r = host.roles[w.at(0)];
        r.name = w[0];
        r.owner.levelCategory = categories.at(r.name);
        for (std::size_t k = 1; k < w.size(); ++k) {
            const auto eq = w[k].find('=');
            r.fields[w[k].substr(0, eq)] = w[k].substr(eq + 1);
        }
    }
    // The records the oracle wrote into the original objects.
    for (auto &[name, r] : host.roles) {
        if (name == "V1" || name == "V2")
            r.vehicle = {r.integer("count"), r.integer("horn") != 0, static_cast<std::uint32_t>(r.integer("flags")),
                         host.ownerOf(r.field("driver")), r.integer("w924")};
        if (name == "N")
            r.npc = {r.integer("s428"), r.integer("path") != 0, static_cast<std::uint32_t>(r.integer("f356")),
                     r.vector("acc")};
        if (name == "N" || name == "P") {
            r.character = {host.ownerOf(r.field("hit")), static_cast<std::uint32_t>(r.has("w372") ? r.integer("w372") : 0)};
            r.dest = r.vector("dest");
        }
        if (name == "R")
            r.rocket = {host.ownerOf(r.field("launcher")), r.integer("exploded") != 0};
    }
    RetailContactListener listener(host);
    b2World world(worldBounds(), b2Vec2(0, 0), true);
    auto shape = [&](const std::string &name, bool sensor) {
        b2BodyDef body;
        if (auto *r = host.byName(name))
            body.userData = &r->data;
        b2CircleDef circle;
        circle.radius = 0.5f;
        circle.isSensor = sensor;
        return world.CreateBody(&body)->CreateShape(&circle);
    };
    b2ContactPoint point{};
    point.shape1 = shape(head[2], head[3] == "1");
    point.shape2 = shape(head[4], head[5] == "1");
    point.position.Set(1.5f, -2.5f);
    point.velocity.Set(std::stof(head[6]), std::stof(head[7]));
    point.normal.Set(std::stof(head[8]), std::stof(head[9]));
    if (head[1] == "add")
        listener.Add(&point);
    else if (head[1] == "persist")
        listener.Persist(&point);
    else if (head[1] == "remove")
        listener.Remove(&point);
    else
        throw std::runtime_error(section + ": contact kind " + head[1]);
    auto got = host.log;
    got.insert(got.begin(), expected.front());
    for (const char *v : {"V1", "V2"}) {
        const auto &r = host.roles.at(v);
        got.push_back(fmt("= %s count=%d horn=%d w924=%d", v, r.vehicle.sensorContactCount, r.vehicle.turnSoundPlaying ? 1 : 0,
                          r.vehicle.rocketContactWord924));
    }
    const auto &n = host.roles.at("N");
    got.push_back("= N acc=" + g3(n.npc.accumulatedNormal) + " dest=" + g3(n.dest) + " hit=" + host.label(n.character.lastHitVehicle));
    const auto &p = host.roles.at("P");
    got.push_back("= P dest=" + g3(p.dest) + " hit=" + host.label(p.character.lastHitVehicle));
    compare(section, expected, got);
}

// =============================================================== shared native world (2 and 4)
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K23 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K23 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t now = 0;
    std::uint32_t getRealTime() override { return now; }
};
struct Seats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override { throw std::logic_error("no seat in the K23 fixtures"); }
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *who = nullptr;
    RetailCharacter *player() override { return who; }
};
struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K23 fixtures"); }
};
struct TestNpc final : RetailNpc {
    using RetailNpc::RetailNpc;
};
struct Rig;
struct PlayerHost final : StrictPlayerObjectHost,
                          RetailPlayerTargetHost,
                          RetailPlayerTargetCamera,
                          RetailPlayerTargetLock {
    Rig *rig = nullptr;
    std::vector<RetailLevelObject *> killed;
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
    void enterMode(std::int32_t, RetailTargetEntity &, float, bool) override {}
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord) override { return nullptr; }
    void onObjectKilled(RetailLevelObject *target) override { killed.push_back(target); }
};
struct NoWeapons final : RetailWeaponObjects {
    RetailWeaponState *createWeapon(std::int32_t) override { throw std::logic_error("no weapons"); }
    RetailLevelObject *createRocket() override { throw std::logic_error("no rockets"); }
    void addGameObjectOfType(RetailLevelObject *) override { throw std::logic_error("no weapons"); }
    void destroyWeapon(RetailWeaponState &) override { throw std::logic_error("no weapons"); }
};
// The GLMediaPlayer endpoint of SoundManager::playEx (OG-199): playSoundBig(id, volume, loop), with
// SoundManager +0x8c at the call. A bracketed playEx(id, NULL, loop, 1.0f, 0, true, 1.0f, NULL) is the
// only K12 path reaching it with +0x8c set; it is written in the oracle's playEx vocabulary.
struct Media final : RetailMediaBackend {
    std::vector<std::string> *rows = nullptr;
    const RetailAudio *audio = nullptr;
    void playBig(unsigned id, float, bool loop) override {
        require(audio && audio->unknown140(), "playSoundBig outside the SoundManager +0x8c bracket");
        if (rows)
            rows->push_back(fmt("playEx %u 0 %d 1 0 1 1 0", id, loop ? 1 : 0));
    }
    void setVolumeBig(unsigned, float) override {}
    void stopBig(unsigned) override { throw std::logic_error("Vehicle::playHorn stops no sound"); }
    void stopAll() override {}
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
// OG-274: Vehicle::notifyHitNPCofDespawn 0x30a311 reaches the K23 Character +196 owners through the
// K09 rows; this fixture's K08 facade forwards those two rows to the production RetailWorldContactCharacters.
struct VehicleHost final : StrictVehicleHost {
    RetailVehicleLastHitCharacters *lastHit = nullptr;
    std::vector<RetailCharacterLastHitVehicle *> characterLastHitVehicles() override {
        return words().npcLastHitVehicles();
    }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override { return words().playerLastHitVehicle(); }
    RetailVehicleLastHitCharacters &words() {
        if (!lastHit)
            throw std::logic_error("no K23 Character +196 owner in this fixture");
        return *lastHit;
    }
};
// OnFootControlHandler::releaseKeyboardKeys (CControlManager::lock) clears the four movement keys.
struct Controls final : StrictControlHost {
    std::vector<std::string> keys;
    void setMovementKey(int32_t index, bool value) override {
        keys.push_back(std::to_string(index) + "=" + (value ? "1" : "0"));
    }
};
struct Receiver final : RetailEventReceiver {
    std::vector<std::string> seen;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto *ai = dynamic_cast<const RetailAiEvent *>(&event);
        seen.push_back(std::to_string(event.eventId()) + " " + (ai ? std::to_string(ai->value()) : "-"));
    }
};

struct Rig {
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    Seats seats;
    PlayerHost playerHost;
    RetailPlayerObject *playerObject = nullptr;
    RetailPlayerGlobals playerGlobals;
    RetailFactions factions;
    RetailPhysicsOwnerState playerOwner{8, 0, 0, 0};
    NoWeapons weaponObjects;
    StrictWeaponHost weaponHost;
    StrictWeaponManagerHost weaponManagerHost;
    RetailEventManager events;
    RetailRandom48 random;
    RetailCharacterGlobals characterGlobals;
    CharacterHost characterHost;
    std::int32_t playerContext = 0;
    RetailWeaponAmmo ammo{playerContext};
    StrictWeaponReloadSound reloadSound;
    RetailNpcGlobals npcGlobals;
    StrictNpcHost npcHost;
    RetailCharacterWorld character{level, characterGlobals, characterHost, random, ammo, reloadSound};
    RetailNpcWorld npcWorld{character, npcGlobals, npcHost};
    CityMesh mesh;
    CityNavigation navigation;
    std::unique_ptr<RetailHeightTerrain> terrain;
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked objects
    RetailPhysicsOwnerState npcOwner{5, 0, 0, 0};
    VehicleHost vehicleHost;
    // K12: one SoundManager over a recording GLMediaPlayer.
    std::vector<std::string> media;
    Media *backend = nullptr;
    std::unique_ptr<RetailAudio> audio;
    std::unique_ptr<RetailWorldSound> sound;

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
        auto media0 = std::make_unique<Media>();
        backend = media0.get();
        audio = std::make_unique<RetailAudio>(soundNames(), std::move(media0));
        backend->audio = audio.get();
        backend->rows = &media;
        sound = std::make_unique<RetailWorldSound>(RetailWorldSoundOwners{
            *audio, []() -> RetailWorldHud & { throw std::logic_error("no HUD in the K23 fixtures"); },
            []() { return false; },
            []() -> RetailWorldVehicleScene & { throw std::logic_error("no K08 part in the K23 fixtures"); }});
    }
    // GS3DStuff::load step 9's PlayerTest (never destroyed, as the objects below: their D2 reaches
    // the strict K08 / K17 owners).
    RetailPlayerObject &player() {
        if (!playerObject) {
            playerHost.rig = this;
            auto *weapons = new RetailWeaponManager(ammo, weaponObjects, weaponHost, weaponManagerHost);
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weapons, playerContext,
                                                 playerOwner, factions};
            auto &owned = *new std::shared_ptr<RetailPlayerObject>(std::make_shared<RetailPlayerObject>(*world9, *world));
            playerObject = owned.get();
            characterHost.who = playerObject;
        }
        return *playerObject;
    }
    TestNpc &npc() {
        auto &owned = *new std::shared_ptr<TestNpc>(std::make_shared<TestNpc>(npcWorld));
        owned->adoptCharacterPhysics(std::make_unique<TestPhysics>(*terrain, *world, npcOwner));
        return *owned;
    }
    RetailVehicle &vehicle() {
        auto &owned = *new std::shared_ptr<RetailVehicle>(std::make_shared<RetailVehicle>(level, *world, vehicleHost));
        return *owned;
    }
    std::shared_ptr<RetailLevelObject> &plain() {
        return *new std::shared_ptr<RetailLevelObject>(std::make_shared<RetailLevelObject>(level));
    }
};
std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}

// =============================================================== 2. Vehicle::playHorn
void replayHorn(const std::string &section) {
    unsigned seed = 0;
    int behavior = 0;
    require(std::sscanf(section.c_str(), "playHorn seed=%u behavior=%d", &seed, &behavior) == 2, section);
    Rig rig;
    auto &vehicle = rig.vehicle();
    vehicle.setDriverRecord(vehicle.tuning().driverMetatype, behavior); // +972
    RetailRandom48 random;
    random.srand48(seed);
    std::vector<std::string> got;
    for (int repeat = 0; repeat < 3; ++repeat) {
        vehicle.contactState().turnSoundPlaying = false; // +792 = 0 (the oracle's strb before each call)
        rig.media.clear();
        const auto id = retailVehiclePlayHorn(vehicle, random, *rig.sound);
        require(rig.media.size() == 1 && rig.media[0].rfind(fmt("playEx %d ", id), 0) == 0, section + ": the played id");
        got.insert(got.end(), rig.media.begin(), rig.media.end());
        got.push_back(fmt("= +972 %d +792 %d +0x8c %d", vehicle.tuning().driverBehavior,
                          vehicle.contactState().turnSoundPlaying ? 1 : 0, rig.audio->unknown140() ? 1 : 0));
    }
    compare(section, rows(section), got);
}

// =============================================================== 3. GS3DStuff::AddRenderables
struct Parts3 final : RetailWorldVisibilityParts {
    RetailActorSceneNode &explosionNode(void *) override { throw std::logic_error("no Explosion in the graph rows"); }
    RetailActorSceneNode &bloodSplashNode(void *) override { throw std::logic_error("no blood splash in the graph rows"); }
};
// ISceneNode::setVisible (vt+0x50) and the array push recorded in the oracle's order.
struct LoggingHost final : RetailVisibilityHost {
    RetailWorldVisibilityHost &host;
    std::vector<std::string> log;
    const std::vector<RetailVisibilityEntry> *list = nullptr;
    std::size_t pushed = 0;
    explicit LoggingHost(RetailWorldVisibilityHost &h) : host(h) {}
    std::string label(std::uint32_t node) const {
        return node == host.bulletManagerNode() ? "bullet" : std::to_string(node);
    }
    void flush() {
        for (; list && pushed < list->size(); ++pushed)
            log.push_back("push " + label(list->at(pushed).value()));
    }
    std::uint32_t type(std::uint32_t node) const override { return host.type(node); }
    bool visible(std::uint32_t node) const override { return host.visible(node); }
    void setVisible(std::uint32_t node, bool value) override {
        flush();
        log.push_back("setVisible " + label(node) + " " + (value ? "1" : "0"));
        host.setVisible(node, value);
    }
    std::vector<std::uint32_t> children(std::uint32_t node) const override { return host.children(node); }
    void updateSpawnPoint(std::int32_t, std::uint32_t) override { throw std::logic_error("AddRenderables"); }
    void destroyCollisionBodies(std::int32_t) override { throw std::logic_error("AddRenderables"); }
    void createCollisionBodies(std::int32_t) override { throw std::logic_error("AddRenderables"); }
    RetailVisibilityDynamic dynamicScene() override { throw std::logic_error("AddRenderables"); }
};

void replayRenderables() {
    const auto graphRows = rows("graph");
    require(graphRows.size() == 3, "graph rows");
    RetailVisibilityWorld world;
    RetailBatchCityStream stream;
    for (const auto &node : words(graphRows[0].substr(6))) {
        const auto colon = node.find(':');
        RetailVisibilityGraphNode n;
        n.type = static_cast<std::uint32_t>(std::stoul(node.substr(0, colon), nullptr, 16));
        if (node.substr(colon + 1) != "-")
            for (const auto &c : split(node.substr(colon + 1), ','))
                n.children.push_back(static_cast<std::uint32_t>(std::stoul(c)));
        world.graph.push_back(n);
    }
    for (const auto &d : words(graphRows[1].substr(9)))
        stream.registeredNodes.push_back(static_cast<std::uint32_t>(std::stoul(d)));
    // BuildRootNodes: the hidden roots; a billboard-property root is also moved (billboardNodes).
    for (const auto &h : words(graphRows[2].substr(7))) {
        const auto node = static_cast<std::uint32_t>(std::stoul(h));
        world.roots.hiddenNodes.push_back(node);
        if (world.graph.at(node).type == 0x6c6c6962) // the oracle graph's billboard root
            world.roots.billboardNodes.push_back(node);
    }
    compared += graphRows.size();
    RetailExplosionGlobals explosion;
    RetailCharacterCombatGlobals combat;
    Parts3 parts;
    bool built = false;
    RetailWorldVisibilityHost host(RetailWorldVisibilityOwners{
        [&]() -> const RetailVisibilityWorld * { return built ? &world : nullptr; },
        [&]() -> const RetailBatchCityStream * { return built ? &stream : nullptr; },
        []() -> RetailSpawnPointSystem * { return nullptr; }, []() -> RetailGameObjectManagerLists * { return nullptr; },
        []() -> RetailPlayerObject * { return nullptr; }, []() -> RetailWorldSessionBoundary * { return nullptr; },
        []() -> RetailLockInstance & { throw std::logic_error("no Lock in the graph rows"); }, explosion, combat, parts});
    require(rejected([&] { host.type(0); }), "the city graph before GS3DStuff::load step 4 is rejected");
    built = true;
    const auto n = static_cast<std::uint32_t>(world.graph.size());
    require(host.cityNodes() == n && host.bulletManagerNode() == n, "N city nodes, the bullet manager is N");
    // BuildRootNodes hid 4 (mesh) and 2 (billboard root); SetVisibility(city, true) showed the mesh
    // node again (it has materials), the moved billboard root stays hidden.
    for (std::uint32_t i = 0; i < n; ++i) {
        const bool hidden = i == 2;
        require(host.visible(i) == !hidden, "initial IsVisible of node " + std::to_string(i));
        require(host.type(i) == world.graph[i].type, "getType of node " + std::to_string(i));
    }
    require(host.type(n) == retailVisibilityUnknownType && host.children(n).empty(), "BulletTraceManager");
    require(rejected([&] { host.visible(n); }) && rejected([&] { host.setVisible(n, true); }),
            "the bullet manager's visibility is never read or written by the pass");
    require(rejected([&] { host.type(n + 1); }), "a dynamic identity outside a dynamicScene");
    require(rejected([&] { host.updateSpawnPoint(0, 16); }), "SpawnPoint::Update before the SpawnPoints exist");
    require(rejected([&] { host.destroyCollisionBodies(0); }) && rejected([&] { host.createCollisionBodies(0); }),
            "CreateStaticBodies 0x2ddf79 definitions are a strict dependency");
    for (const auto &section : sections("renderables ")) {
        char root[16] = {};
        unsigned type = 0;
        require(std::sscanf(section.c_str(), "renderables root=%15s type=%x", root, &type) == 2, section);
        const std::uint32_t node = std::strcmp(root, "bullet") == 0 ? n : static_cast<std::uint32_t>(std::stoul(root));
        // Each oracle case is a fresh graph: every node visible again.
        for (std::uint32_t i = 0; i < n; ++i)
            host.setVisible(i, true);
        if (node == n && type == retailVisibilityAnyType) {
            // updateVisibility reaches s_bulletManager only through AddRenderables(.., ESNT_UNKNOWN)
            // at 0x2ddbfc, never with ESNT_ANY (no node has it as a child): the host owns no visibility
            // flag of the BulletTraceManager and rejects this oracle-only call instead of inventing one.
            std::vector<RetailVisibilityEntry> list;
            require(rejected([&] { retailVisibilityAddRenderables(host, node, list, type); }), section);
            unreached += rows(section).size();
            continue;
        }
        LoggingHost logging(host);
        std::vector<RetailVisibilityEntry> list;
        logging.list = &list;
        retailVisibilityAddRenderables(logging, node, list, type);
        logging.flush();
        logging.log.push_back(fmt("= %zu", list.size()));
        compare(section, rows(section), logging.log);
    }
}

// =============================================================== 4. production bindings
void productionBindings() {
    Rig rig;
    Controls controlHost;
    RetailControlManager controls(controlHost, rig.events);
    RetailSpawnPointSystem *spawn = nullptr;
    bool built = false;
    RetailWorldNpcVehicles npcVehicles; // K20
    RetailWorldContactCharacters parts(RetailWorldContactCharacterOwners{
        [&]() -> RetailGameObjectManagerLists * { return built ? &rig.gom : nullptr; },
        [&]() { return rig.playerObject; }, npcVehicles});
    RetailWorldContactHost host(RetailWorldContactOwners{
        [&]() -> RetailGameObjectManagerLists * { return built ? &rig.gom : nullptr; }, [&]() { return spawn; },
        [&]() { return rig.playerObject; }, rig.playerOwner,
        [&]() -> RetailPlayerObjectHost * { return &rig.playerHost; },
        [&]() -> RetailControlManager & { return controls; }, [&]() -> RetailEventManager & { return rig.events; },
        [&]() -> RetailWorldSound & { return *rig.sound; }, rig.random, rig.seats, parts});

    auto &v1 = rig.vehicle();
    auto &v2 = rig.vehicle();
    auto &npc = rig.npc();
    auto &other = *rig.plain();
    RetailPhysicsOwnerState stranger{7, 0, 0, 0};
    // Before GS3DStuff::load step 9 there is no Player; before step 2 no lists.
    require(host.playerOwner() == nullptr, "playerOwner: GetPlayer() NULL");
    require(rejected([&] { host.playerVehicle(); }), "getVehicle of a NULL GetPlayer() is rejected");
    require(rejected([&] { host.vehicle(v1.ownerIdentity()); }), "an owner before the GameObjectManager exists");
    built = true;
    rig.gom.add(v1, 0);
    rig.gom.add(npc, 0);
    rig.gom.add(other, 1);
    rig.gom.add(v2, 2);
    auto &player = rig.player();
    require(host.playerOwner() == &rig.playerOwner, "playerOwner: GetPlayer()+4's Box2D identity");
    require(host.playerVehicle() == nullptr, "playerVehicle: PlayerTest::getVehicle without a seat is NULL");

    // Owner resolution (Box2DUserInfo +0 -> the LevelObject).
    require(&host.object(v1.ownerIdentity()) == &v1 && &host.object(v2.ownerIdentity()) == &v2, "Vehicle owners");
    require(&host.object(npc.physicsIdentity()) == &npc, "NPC owner (its PhysicAttributes identity)");
    require(&host.object(rig.playerOwner) == &player, "the Player's owner");
    require(rejected([&] { host.object(stranger); }), "an owner no object answers");
    require(host.cachedOwners() == 3, "three resolved owners cached");

    // Role records are the objects' own fields (no copy).
    require(&host.vehicle(v1.ownerIdentity()) == &v1.contactState(), "Vehicle record is RetailVehicle::contactState");
    require(rejected([&] { host.npc(npc.physicsIdentity()); }), "NPC +428 before NPC::Load wrote it is rejected");
    npc.setCategory428(3); // NPC::Load
    require(&host.npc(npc.physicsIdentity()) == &npc.contactState() && npc.contactState().state428 == 3,
            "NPC record is RetailNpc::contactState, +428 re-read");
    require(!host.npc(npc.physicsIdentity()).hasPathToFollow, "NPC +440 (pathToFollow) re-read: none");
    require(rejected([&] { host.npc(v1.ownerIdentity()); }) && rejected([&] { host.vehicle(npc.physicsIdentity()); }) &&
                rejected([&] { host.rocket(v1.ownerIdentity()); }) && rejected([&] { host.vehicle(rig.playerOwner); }),
            "a role record of an object of another class is rejected");
    // Character +196 / PlayerTest +372 (OG-274): RetailWorldContactCharacters over the owners, re-read per call.
    auto &npcRecord = host.character(npc.physicsIdentity());
    require(npcRecord.lastHitVehicle == nullptr && npcRecord.playerWord372 == 0, "NPC record: +196 NULL");
    require(&host.character(npc.physicsIdentity()) == &npcRecord, "one record per Character");
    player.carState().carState = 4;
    auto &playerRecord = host.character(rig.playerOwner);
    require(playerRecord.lastHitVehicle == nullptr && playerRecord.playerWord372 == 4 && &playerRecord != &npcRecord,
            "Player record: +196 the Character word, +372 RetailPlayer::carState");
    player.carState().carState = 0;
    require(host.character(rig.playerOwner).playerWord372 == 0, "PlayerTest +372 is re-read at each call");
    require(rejected([&] { host.character(v1.ownerIdentity()); }), "a Vehicle has no Character record");

    // LevelObject / Character reads are the objects' own.
    rig.metatypes.records.resize(51);
    rig.metatypes.records[40].type = 3;
    rig.metatypes.records[40].name = "car_40";
    rig.metatypes.records[40].sourceNameLength = 7;
    rig.metatypes.records[50].type = 5;
    rig.metatypes.records[50].name = "npc_50";
    rig.metatypes.records[50].sourceNameLength = 7;
    v1.setName("car_40");
    npc.setName("npc_50");
    npc.setHealth(37);
    require(host.health(npc.physicsIdentity()) == 37 && host.health(rig.playerOwner) == player.getHealth(),
            "health is Character vt+0x50");
    require(rejected([&] { host.health(v1.ownerIdentity()); }), "a Vehicle has no getHealth");
    require(host.metatype(v1.ownerIdentity()) == v1.metatype() && host.metatype(npc.physicsIdentity()) == npc.metatype(),
            "metatype is GetMetatype");
    require(host.dead(v1.ownerIdentity()) == v1.isDead() && host.dead(npc.physicsIdentity()) == npc.isDead(),
            "dead is vt+0x54 isDead");
    require(host.dying(npc.physicsIdentity()) == npc.isDying() && !host.dying(npc.physicsIdentity()),
            "dying is Character::isDying");
    require(host.speed(v1.ownerIdentity()) == retailLevelObjectGetSpeed(v1), "speed is vt+0x58 GetSpeed");
    // GetPosition / GetFront / GetRight are the object's own virtuals: a sceneless NPC rejects them
    // exactly as the object does (the retail-asset section of world_session_assets reads live ones).
    require(rejected([&] { npc.getPosition(); }) == rejected([&] { host.position(npc.physicsIdentity()); }) &&
                rejected([&] { npc.getFront(); }) == rejected([&] { host.front(npc.physicsIdentity()); }) &&
                rejected([&] { npc.getRight(); }) == rejected([&] { host.right(npc.physicsIdentity()); }),
            "position / front / right are vt+0x30 / +0x3c / +0x38 of the object");

    // Character::setDestination 0x2f2105 writes +0x5c, which destination() reads.
    host.setDestination(npc.physicsIdentity(), {600.0f, 200.0f, 0.0f}, 100);
    const auto d = host.destination(npc.physicsIdentity());
    require(d.x == 600.0f && d.y == 200.0f && d.z == 0.0f, "setDestination / destination (+0x5c)");
    require(rejected([&] { host.setDestination(v1.ownerIdentity(), {0, 0, 0}, 100); }), "a Vehicle has no destination");

    // The Player-side operations.
    require(!controls.isLocked(), "controls unlocked");
    host.lockPlayerControls();
    require(controls.isLocked() && controlHost.keys.size() == 4, "lockPlayerControls is CControlManager::lock 0x32d1bd");
    Receiver receiver;
    rig.events.attach(22, &receiver);
    host.raisePlayerEvent4();
    require(receiver.seen == std::vector<std::string>{"22 4"}, "raisePlayerEvent4 raises EvPlayer(22, 4)");
    host.playerOnObjectKilled(npc.physicsIdentity());
    require(rig.playerHost.killed == std::vector<RetailLevelObject *>{&npc}, "PlayerTest::onObjectKilled(the NPC)");

    // Vehicle::playHorn 0x312fb9 through the host: the session's lrand48 and SoundManager.
    v1.setDriverRecord(v1.tuning().driverMetatype, 0);
    rig.random.srand48(12345);
    RetailRandom48 reference;
    reference.srand48(12345);
    static constexpr std::int32_t plain[7] = {0xe2, 0xef, 0xe6, 0xe8, 0xe5, 0xf4, 0xf3};
    const auto expectedId = plain[reference.lrand48() % 7];
    rig.media.clear();
    host.playHorn(v1.ownerIdentity());
    require(rig.media == std::vector<std::string>{fmt("playEx %d 0 0 1 0 1 1 0", expectedId)} &&
                v1.contactState().turnSoundPlaying,
            "playHorn plays the horn of column lrand48() % 7 and sets +792");
    require(rejected([&] { host.playHorn(npc.physicsIdentity()); }), "playHorn of an NPC is rejected");
    require(rejected([&] { host.explode(v1.ownerIdentity(), true); }), "explode of a Vehicle is rejected");
    require(rejected([&] { host.collision(npc.physicsIdentity(), {1, 0, 0}, 3); }), "collision of an NPC is rejected");
    require(rejected([&] { host.setTarget(npc.physicsIdentity(), npc.physicsIdentity()); }) &&
                rejected([&] { host.hitByCar(v1.ownerIdentity(), 1, 20.0f, v2.ownerIdentity()); }),
            "setTarget / hitByCar need a Character and a Vehicle");

    // An object that leaves the lists (mid-destruction, the body still names it) keeps answering
    // through its cached identity; an unknown owner never does.
    rig.gom.remove(v2);
    require(&host.object(v2.ownerIdentity()) == &v2 && &host.vehicle(v2.ownerIdentity()) == &v2.contactState(),
            "an unlinked object being destroyed still answers its own owner");
    RetailPhysicsOwnerState unknown{3, 0, 0, 0};
    require(rejected([&] { host.vehicle(unknown); }), "an owner never answered is rejected");
}

// =============================================================== 5. Character +196 (OG-274)
// Vehicle::notifyHitNPCofDespawn 0x30a311 against original execution
// (tests/world_host_contact_characters_original.inc, port/build/reviews/OG-274/og274_oracle.py): the native
// RetailVehicle body over the K09 rows and the production RetailWorldContactCharacters.
const char *const characterOracle[] = {
#include "world_host_contact_characters_original.inc"
};
std::size_t replayNotifyHitNpcOfDespawn() {
    std::size_t matched = 0;
    for (std::size_t i = 0; i + 1 < sizeof characterOracle / sizeof characterOracle[0]; i += 2) {
        const std::string head = characterOracle[i];
        if (head.rfind("notify ", 0) != 0)
            continue; // the clear rows are tests/world_host_npc_combat.cpp's
        char kinds[32] = {}, hits[128] = {}, playerHit[8] = {};
        int despawn = 0;
        require(std::sscanf(head.c_str(), "notify %31s d=%d hits=%127s player=%7s", kinds, &despawn, hits, playerHit) == 4,
                head);
        Rig rig;
        bool built = true;
        RetailWorldNpcVehicles npcVehicles;
        RetailWorldContactCharacters parts(RetailWorldContactCharacterOwners{
            [&]() -> RetailGameObjectManagerLists * { return built ? &rig.gom : nullptr; },
            [&]() { return rig.playerObject; }, npcVehicles});
        rig.vehicleHost.lastHit = &parts;
        rig.metatypes.records.resize(61);
        const std::pair<int, const char *> records[] = {{3, "car_40"}, {5, "npc_50"}, {7, "obj_60"}};
        for (std::size_t r = 0; r < 3; ++r) {
            auto &record = rig.metatypes.records[40 + 10 * r];
            record.type = records[r].first;
            record.name = records[r].second;
            record.sourceNameLength = 7;
            rig.tables.category[40 + 10 * r] = records[r].first; // LevelObject::s_type (the oracle's words)
        }
        std::vector<RetailLevelObject *> objects;
        std::vector<RetailVehicle *> vehicles;
        for (const char *k = kinds; *k; ++k) {
            RetailLevelObject *object = nullptr;
            if (*k == 'v') {
                auto &v = rig.vehicle();
                v.setName("car_40");
                vehicles.push_back(&v);
                object = &v;
            } else if (*k == 'n') {
                auto &n = rig.npc();
                n.setName("npc_50");
                object = &n;
            } else {
                object = rig.plain().get();
                object->setName("obj_60");
            }
            object->metatype(); // the +36 objectType byte (GetMetatype)
            rig.gom.add(*object, 0);
            objects.push_back(object);
        }
        auto &player = rig.player();
        const auto hitWords = split(hits, ',');
        require(hitWords.size() == objects.size(), head);
        auto vehicleOf = [&](const std::string &word) -> RetailVehicle * {
            return word == "-" ? nullptr : vehicles.at(std::stoul(word.substr(1)));
        };
        for (std::size_t k = 0; k < objects.size(); ++k)
            if (auto *npc = dynamic_cast<RetailNpc *>(objects[k]))
                parts.storeLastHitVehicle(*npc, vehicleOf(hitWords[k]));
        if (auto *v = vehicleOf(playerHit))
            player.lastHitVehicleWord() = &v->ownerIdentity();
        vehicles.at(static_cast<std::size_t>(despawn))->notifyHitNPCofDespawn();
        auto word = [&](RetailPhysicsOwnerState *identity) -> std::string {
            for (std::size_t v = 0; v < vehicles.size(); ++v)
                if (&vehicles[v]->ownerIdentity() == identity)
                    return "v" + std::to_string(v);
            require(!identity, head + ": a +196 word naming no fixture Vehicle");
            return "-";
        };
        std::string got = "= hits=";
        for (std::size_t k = 0; k < objects.size(); ++k) {
            auto *npc = dynamic_cast<RetailNpc *>(objects[k]);
            got += (k ? "," : "") + (npc ? word(npc->lastHitVehicleIdentity()) : std::string("-"));
        }
        got += " player=" + word(player.lastHitVehicleWord());
        require(got == characterOracle[i + 1], head + "\n   port:     " + got + "\n   original: " + characterOracle[i + 1]);
        matched += 2;
    }
    return matched;
}

void contactCharacters() {
    Rig rig;
    Controls controlHost;
    RetailControlManager controls(controlHost, rig.events);
    RetailSpawnPointSystem *spawn = nullptr;
    bool built = false;
    RetailWorldNpcVehicles npcVehicles; // K20
    RetailWorldContactCharacters parts(RetailWorldContactCharacterOwners{
        [&]() -> RetailGameObjectManagerLists * { return built ? &rig.gom : nullptr; },
        [&]() { return rig.playerObject; }, npcVehicles});
    rig.vehicleHost.lastHit = &parts;
    RetailWorldContactHost host(RetailWorldContactOwners{
        [&]() -> RetailGameObjectManagerLists * { return built ? &rig.gom : nullptr; }, [&]() { return spawn; },
        [&]() { return rig.playerObject; }, rig.playerOwner,
        [&]() -> RetailPlayerObjectHost * { return &rig.playerHost; },
        [&]() -> RetailControlManager & { return controls; }, [&]() -> RetailEventManager & { return rig.events; },
        [&]() -> RetailWorldSound & { return *rig.sound; }, rig.random, rig.seats, parts});
    rig.metatypes.records.resize(51);
    rig.metatypes.records[40].type = 3;
    rig.metatypes.records[40].name = "car_40";
    rig.metatypes.records[40].sourceNameLength = 7;
    rig.metatypes.records[50].type = 5;
    rig.metatypes.records[50].name = "npc_50";
    rig.metatypes.records[50].sourceNameLength = 7;
    rig.tables.category[40] = 3; // LevelObject::s_type of the fixture metatypes
    rig.tables.category[50] = 5;
    auto &v1 = rig.vehicle();
    auto &v2 = rig.vehicle();
    auto &a = rig.npc();
    auto &b = rig.npc();
    for (auto *v : {&v1, &v2})
        v->setName("car_40"), v->metatype(); // the +36 objectType byte (GetMetatype)
    for (auto *n : {&a, &b})
        n->setName("npc_50"), n->metatype();

    // Vehicle::notifyHitNPCofDespawn 0x30a311 boundaries: GameObjectManager::s_gom (0x30a320) and
    // GetPlayer() (0x30a35a) are dereferenced.
    require(contains(rejection([&] { parts.npcLastHitVehicles(); }), "s_gom"), "the walk before step 2");
    require(contains(rejection([&] { parts.playerLastHitVehicle(); }), "0x30a35a"), "the Player read before step 9");
    built = true;
    rig.gom.add(v1, 0);
    rig.gom.add(a, 0);
    rig.gom.add(v2, 0);
    rig.gom.add(b, 0);
    auto &player = rig.player();
    require(a.levelCategory() == 5 && b.levelCategory() == 5, "s_type of the NPCs: 5");

    // The listener's +196 store (Add 0x320baa) reaches the owner before Character::hitByCar 0x2f6299.
    require(contains(rejection([&] { host.hitByCar(a.physicsIdentity(), 1, 20.0f, v1.ownerIdentity()); }), "0x320baa"),
            "hitByCar without the listener's Character record is rejected");
    host.character(a.physicsIdentity()).lastHitVehicle = &v1.ownerIdentity();
    rejection([&] { host.hitByCar(a.physicsIdentity(), 1, 20.0f, v1.ownerIdentity()); }); // the fixture's hitByCar
    require(a.lastHitVehicle() && &a.lastHitVehicle()->levelObject() == &v1 &&
                a.lastHitVehicle() == npcVehicles.npcVehicle(v1),
            "NPC +196 is RetailNpc::lastHitVehicle, the K20 view of the Vehicle");
    require(host.character(a.physicsIdentity()).lastHitVehicle == &v1.ownerIdentity(), "the record re-reads NPC +196");
    host.character(rig.playerOwner).lastHitVehicle = &v1.ownerIdentity();
    rejection([&] { host.hitByCar(rig.playerOwner, 0, 30.0f, v1.ownerIdentity()); });
    require(player.lastHitVehicleWord() == &v1.ownerIdentity(), "the Player's +196 is the RetailCharacter word");
    parts.storeLastHitVehicle(b, &v2);
    require(b.lastHitVehicle() && &b.lastHitVehicle()->levelObject() == &v2, "storeLastHitVehicle on another NPC");

    // notifyHitNPCofDespawn (the native RetailVehicle body over the K09 rows): v1's words are cleared.
    v1.notifyHitNPCofDespawn();
    require(!a.lastHitVehicle() && b.lastHitVehicle() && &b.lastHitVehicle()->levelObject() == &v2 &&
                player.lastHitVehicleWord() == nullptr,
            "notifyHitNPCofDespawn clears NPC and Player +196 naming the Vehicle only");
    require(host.character(a.physicsIdentity()).lastHitVehicle == nullptr, "the cleared NPC +196 is re-read");
    v2.notifyHitNPCofDespawn();
    require(!b.lastHitVehicle(), "the second Vehicle's NPC word");
    // OG-302: the walk answers each s_type 5 Character's one +196 owner (the NPC's K20 view) in GetFirst(0)
    // order; RetailVehicle loads and clears it directly (0x30a344 / 0x30a34c), with no deferred commit.
    parts.storeLastHitVehicle(a, &v2);
    const auto words = parts.npcLastHitVehicles();
    require(words.size() == 2 && words[0] == &a && words[1] == &b, "the s_type 5 objects of GetFirst(0) in list order");
    require(words[0]->lastHitVehicleIdentity() == &v2.ownerIdentity() && words[1]->lastHitVehicleIdentity() == nullptr,
            "+0xc4 loads the NPC's K20 view as the Vehicle's owner identity");
    words[0]->clearLastHitVehicle();
    require(!a.lastHitVehicle(), "the +0xc4 store of 0 clears the NPC's K20 view at once");
    require(parts.npcLastHitVehicles().size() == 2, "a second walk before the GetPlayer() read is the original's");
    require(&parts.playerLastHitVehicle() == static_cast<RetailCharacterLastHitVehicle *>(&player),
            "GetPlayer() +0xc8 is the Player's Character +196");
    require(contains(rejection([&] { a.lastHitVehicleWord(); }), "K20 view"),
            "an NPC's +196 has the one owner: the RetailCharacter word throws");

    // ContactFilter's SetCurrentJumpShape 0x31ccf1 for owners the K45 attributes do not answer.
    b2BodyDef bodyDef;
    b2Body *body = rig.world->CreateBody(&bodyDef);
    b2PolygonDef box;
    box.SetAsBox(1.0f, 1.0f);
    b2Shape *surface = body->CreateShape(&box);
    RetailPhysicsBodyData ramp{nullptr, std::nullopt, {10, 50, 130, 90}, true, 7};
    body->SetUserData(&ramp);
    // OG-644: a Character's surface lands in its own PhysicAttributes' RetailJumpController only.
    for (RetailCharacter *character : {static_cast<RetailCharacter *>(&a), static_cast<RetailCharacter *>(&player)}) {
        auto &owner = character == &a ? a.physicsIdentity() : rig.playerOwner;
        auto *physics = character->characterPhysics();
        if (!physics) {
            require(contains(rejection([&] { host.setCurrentJumpShape(owner, *surface); }), "NULL PhysicAttributes"),
                    "a Character without PhysicAttributes: the original NULL dereference");
            continue;
        }
        const auto &jump = physics->actor().jumpController()->state();
        require(!jump.enabled, "a Character's PhysicAttributes start without a jump shape");
        host.setCurrentJumpShape(owner, *surface);
        require(jump.enabled && jump.opaqueJumpFlag == 7 && jump.quadCm[2] == std::array<float, 3>{100, 100, 130},
                "SetCurrentJumpShape on a Character's PhysicAttributes");
    }
    require(!b.characterPhysics() || !b.characterPhysics()->actor().jumpController()->state().enabled,
            "another NPC keeps its own jump state");
    require(contains(rejection([&] { host.setCurrentJumpShape(v1.ownerIdentity(), *surface); }), "K45"),
            "a Vehicle the K45 host did not build");
}

// =============================================================== 6. updateVisibility's category (OG-670)
// The list-0 loop of GS3DStuff::updateVisibility reads s_type[byte +0x24] (0x2ddb68..0x2ddb72). The vt+0x24
// getSpawnType of a Vehicle or Character is another word, which SpawnPoint::spawn, PlayerTest::setVehicle and
// LevelObject::Load write: 11 for a parked or used car, 16 for a prisoner.
void visibilityCategories() {
    Rig rig;
    rig.metatypes.records.resize(61);
    const std::pair<int, const char *> records[] = {{3, "car_40"}, {5, "npc_50"}, {7, "obj_60"}};
    for (std::size_t r = 0; r < 3; ++r) {
        auto &record = rig.metatypes.records[40 + 10 * r];
        record.type = records[r].first;
        record.name = records[r].second;
        record.sourceNameLength = 7;
        rig.tables.category[40 + 10 * r] = records[r].first;
    }
    RetailVisibilityWorld world;
    RetailBatchCityStream stream;
    RetailExplosionGlobals explosion;
    RetailCharacterCombatGlobals combat;
    Parts3 parts;
    RetailWorldVisibilityHost host(RetailWorldVisibilityOwners{
        [&]() -> const RetailVisibilityWorld * { return &world; },
        [&]() -> const RetailBatchCityStream * { return &stream; },
        []() -> RetailSpawnPointSystem * { return nullptr; }, [&]() -> RetailGameObjectManagerLists * { return &rig.gom; },
        []() -> RetailPlayerObject * { return nullptr; }, []() -> RetailWorldSessionBoundary * { return nullptr; },
        []() -> RetailLockInstance & { throw std::logic_error("no Lock in the category rows"); }, explosion, combat, parts});
    auto &car = rig.vehicle();
    car.setName("car_40");
    car.metatype(); // the +36 objectType byte
    for (const std::int32_t spawnType : {3, 11}) {
        car.setSpawnType(spawnType);
        require(car.getSpawnType() == spawnType && host.objectNodes(car).category == 3,
                "OG-670: updateVisibility reads 3 for a Vehicle of spawn type " + std::to_string(spawnType));
        require(car.levelCategory() == 3, "OG-670: levelCategory is s_type for a Vehicle of spawn type " +
                                              std::to_string(spawnType));
    }
    // GameObjectManager::RemoveAndDestroy 0x315f05 takes a used car off the s_type count (0x315f14..0x315f1c).
    rig.gom.addGameObjectOfType(3);
    rig.gom.addGameObjectOfType(11);
    rig.gom.add(car, 0);
    rig.gom.removeAndDestroy(&car);
    require(rig.gom.typeCount(3) == 0 && rig.gom.typeCount(11) == 1,
            "OG-670: RemoveAndDestroy of a Vehicle of spawn type 11 decrements category 3");
    auto &npc = rig.npc();
    npc.setName("npc_50");
    npc.metatype();
    require(host.objectNodes(npc).category == 5, "OG-670: updateVisibility reads 5 for an NPC with no spawn type yet");
    for (const std::int32_t spawnType : {5, 16}) {
        npc.setSpawnType(spawnType);
        require(npc.getSpawnType() == spawnType && host.objectNodes(npc).category == 5,
                "OG-670: updateVisibility reads 5 for an NPC of spawn type " + std::to_string(spawnType));
    }
    auto &other = *rig.plain();
    other.setName("obj_60");
    other.metatype();
    require(host.objectNodes(other).category == 7, "OG-670: updateVisibility reads any other object's s_type");
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 1)
            throw std::runtime_error("usage: world_host_contacts_test");
        const auto contacts = sections("contact ");
        for (const auto &section : contacts)
            replayContact(section);
        const auto horns = sections("playHorn ");
        for (const auto &section : horns)
            replayHorn(section);
        replayRenderables();
        productionBindings();
        visibilityCategories();
        contactCharacters();
        const auto despawnRows = replayNotifyHitNpcOfDespawn();
        require(compared + unreached == sizeof oracle / sizeof oracle[0], "every oracle row compared");
        std::cout << "world_host_contacts: " << contacts.size() << " contact scenarios, " << horns.size()
                  << " playHorn cases, " << compared << " original rows matched (" << unreached
                  << " rejected: AddRenderables(s_bulletManager, ESNT_ANY) is never made); production bindings "
                     "checked; "
                  << despawnRows << " notifyHitNPCofDespawn rows matched (OG-274)\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "world_host_contacts FAILED: " << e.what() << '\n';
        return 1;
    }
}
