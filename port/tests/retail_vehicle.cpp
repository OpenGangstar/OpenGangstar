// OG-108 Vehicle physics core, OG-109 Vehicle state machine and OG-142 AI
// driving (step, CheckDestination, _processAIFlags, AI controllers over the
// RetailAiVehicleBinding): replays original-execution evidence produced by
// port/build/reviews/OG-142/h (og108_vehicle.py, og109_vehicle.py; unicorn,
// retail ARM Vehicle/AI/EventManager functions plus the retail Box2D 2.0.1
// compiled into libsanangeles.so).
#include "retail_vehicle.h"
#include "world_host_vehicle_attributes.h"
#include "world_host_wanted.h" // OG-175: RetailWorldDriveWellVehicles

#include "retail_ai.h"
#include "retail_character.h"
#include "retail_character_target.h"
#include "retail_contacts.h"
#include "retail_npc_path.h"

#include "retail_actor_deformation.h"
#include "retail_deformation.h"

#include "bres_animation.h"
#include "metatype_loader.h"
#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_mesh_collision.h"
#include "retail_collada_animator.h"
#include "retail_timeline.h"
#include "retail_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

// OG-356: RetailVehicle is the RetailStageExplodeHost of its own Vehicle::explode 0x3130a1 (the driver
// retailExplodeStageVehicle it shares with the CityRender mission car) and the RetailVehicleExplosionStage
// Host of its own postExplosion 0x30a2ad (Vehicle::immobilize 0x30a230 / hideWheels 0x3090b0).
static_assert(std::is_base_of_v<RetailStageExplodeHost, RetailVehicle>);
static_assert(std::is_base_of_v<RetailVehicleExplosionStage::Host, RetailVehicle>);

namespace {
std::uint32_t bits(float value) {
    std::uint32_t r;
    std::memcpy(&r, &value, 4);
    return r;
}
float number(std::uint32_t value) {
    float r;
    std::memcpy(&r, &value, 4);
    return r;
}
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const char *message) {
    bool failed = false;
    try {
        action();
    } catch (const std::exception &) {
        failed = true;
    }
    require(failed, message);
}

struct Hash {
    std::uint64_t value = 1469598103934665603ull;
    std::uint64_t words = 0;
    void add(std::uint32_t word) {
        for (int i = 0; i < 4; ++i) {
            value ^= (word >> (8 * i)) & 0xffu;
            value *= 1099511628211ull;
        }
        ++words;
    }
    void add(float f) { add(bits(f)); }
};

#include "retail_vehicle_original.inc"

// ---- Deterministic terrain shared literally with the original harness.
struct Terrain {
    std::uint32_t kind = 0; // 0 flat, 1 plane
    float base = 0, sx = 0, sy = 0;
    std::array<std::uint16_t, 5> material{};
    std::array<RetailVehiclePoint, 5> normal{};
    std::array<bool, 5> heightmap{};
    float jumpX = 1e30f;
    std::int32_t jumpFlags = 0;
    float at(const RetailVehiclePoint &p) const {
        if (kind == 0)
            return base;
        return p[0] * sx + p[1] * sy + base;
    }
};

using Log = std::vector<std::uint32_t>;

// Host-only boundaries (13..16: loadScene, finishLoadScene, loadExplosion,
// initSounds) are native host calls without an original observable; every
// other entry is an original call the harness records at the same point.
Log observable(const Log &log) {
    static const std::map<std::uint32_t, std::size_t> sizes{{1, 7}, {2, 7}, {3, 5}, {4, 3}, {5, 1}, {6, 1}, {7, 2}, {8, 2},
                                                           {9, 2}, {10, 2}, {11, 2}, {12, 1}, {13, 1}, {14, 1}, {15, 1}, {16, 3}};
    Log out;
    for (std::size_t i = 0; i < log.size();) {
        const auto n = sizes.at(log[i]);
        if (log[i] <= 12)
            out.insert(out.end(), log.begin() + i, log.begin() + i + n);
        i += n;
    }
    return out;
}

struct Attributes final : RetailVehiclePhysicAttributes {
    const Terrain &terrain;
    Log &log;
    std::int32_t slotIndex;
    std::array<bool, 5> ground{};
    Attributes(const Terrain &t, Log &l, std::int32_t i) : terrain(t), log(l), slotIndex(i) {}
    ~Attributes() override { log.push_back(75); } // ~PhysicAttributes0x321325 (host-owned teardown)
    std::uint16_t materialType(std::size_t slot) override { return terrain.material.at(slot); }
    bool hasHeightmap(std::size_t slot) override { return terrain.heightmap.at(slot); }
    RetailVehiclePoint normal(std::size_t slot) override { return terrain.normal.at(slot); }
    float height(const RetailVehiclePoint &p, std::size_t slot, bool detailed) override {
        const float r = terrain.at(p);
        log.insert(log.end(), {1u, bits(p[0]), bits(p[1]), bits(p[2]), std::uint32_t(slot), std::uint32_t(detailed), bits(r)});
        return r;
    }
    float heightFrom(std::size_t source, const RetailVehiclePoint &p, std::size_t target) override {
        const float r = terrain.at(p) + 1.0f; // Distinct non-heightmap lookup.
        log.insert(log.end(), {2u, std::uint32_t(source), bits(p[0]), bits(p[1]), bits(p[2]), std::uint32_t(target), bits(r)});
        return r;
    }
    bool isPositionOnJump(const RetailVehiclePoint &p) override {
        const bool r = p[0] > terrain.jumpX;
        log.insert(log.end(), {3u, bits(p[0]), bits(p[1]), bits(p[2]), std::uint32_t(r)});
        return r;
    }
    std::int32_t jumpFlags() override { return terrain.jumpFlags; }
    void setIsOnGround(std::size_t slot, bool value) override {
        ground.at(slot) = value;
        log.insert(log.end(), {4u, std::uint32_t(slot), std::uint32_t(value)});
    }
    std::int32_t index() override { return slotIndex; }
    std::array<bool, 5> info84{}; // PhysicInfo +84 bytes
    bool infoFlag84(std::size_t slot) override { return info84.at(slot); }
    void setInfoFlag84(std::size_t slot, bool value) override { info84.at(slot) = value; }
};

using Node = RetailVehicleNode;
std::uint32_t nodeId(Node n) { return static_cast<std::uint32_t>(n); }

struct Host : RetailVehicleHost {
    const Terrain &terrain;
    Log &log;
    const RetailLevelObject *playerIdentity = nullptr;
    RetailVehicle *playerCar = nullptr;
    std::int32_t index = 6;
    bool loadBoundaries = true; // OG-108 host-only codes 13..16
    // OG-109 configuration (og109_vehicle.py scenario).
    std::uint32_t nodes = 0;    // bit per RetailVehicleNode present
    bool glassTimeline = true, lightTimeline = true, explosionTimeline = false;
    std::int32_t playing = -1, channel = 3;
    std::uint32_t rand = 1234567, time = 1000;
    std::int32_t carMode = 0;
    // OG-161: GS3DStuff::load's s_TrailMgr (the original TrailMgr::Init values);
    // the harness advances it once per frame after Vehicle::step.
    RetailTrailManager trailMgr;
    // OG-161 grab fixtures: the addPooledChild observer (unbound elsewhere).
    std::function<void(RetailActorSceneNode &, RetailActorScene &)> pooledChild;
    RetailPhysicsOwnerState *playerHit = nullptr;
    std::vector<RetailPhysicsOwnerState *> characters;
    // OG-302: each word above as the Character +196 notifyHitNPCofDespawn loads and clears.
    struct Word final : RetailCharacterLastHitVehicle {
        RetailPhysicsOwnerState **word = nullptr;
        RetailPhysicsOwnerState *lastHitVehicleIdentity() override { return *word; }
        void clearLastHitVehicle() override { *word = nullptr; }
    };
    std::vector<Word> characterWords;
    Word playerWord;
    // OG-308: PlayerTest +0x170 / +0x138 and an observer of the EvVehicleDeactivated raise.
    const RetailVehicle *moveTarget = nullptr;
    const RetailLevelObject *nearVehicle = nullptr;
    std::function<void(RetailVehicle &)> onDeactivated;
    // OG-142 configuration (og109_vehicle.py setup142 / Run endpoints).
    RetailAiEvents *aiEvents = nullptr;
    Attributes *attributes = nullptr; // the vehicle-owned PhysicAttributes (CreateBody)
    RetailVehiclePoint shadowPosition{};
    RetailSceneQuaternion shadowRotation{0, 0, 0, 1};
    bool sirenVisible = false;
    std::uint32_t visible = 0, irand = 777;
    float targetSpeed = 0;
    Host(const Terrain &t, Log &l) : terrain(t), log(l) { retailLoadGs3dTrailManager(trailMgr); }
    void put(std::initializer_list<std::uint32_t> words) { log.insert(log.end(), words); }
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &, int count, b2Body &) override {
        require(count == 5, "Vehicle PhysicAttributes has five slots");
        auto created = std::make_unique<Attributes>(terrain, log, index);
        attributes = created.get();
        return created;
    }
    const RetailLevelObject *player() override { return playerIdentity; }
    RetailVehicle *playerVehicle() override { return playerCar; }
    void driftFinished() override { log.push_back(5); }
    void jumpFinished() override { log.push_back(6); }
    void addDistanceDriven(float d) override { put({7u, bits(d)}); }
    void addCurrentDriftDistance(float d) override { put({8u, bits(d)}); }
    void addCurrentJumpDistance(float d) override { put({9u, bits(d)}); }
    void recordOnJump(std::int32_t f) override { put({10u, std::uint32_t(f)}); }
    // The recorded scenarios' cars have no light mounts; lightTail below gives them some, and one Frame starts with each
    // question for them.
    struct Lights {
        struct Frame {
            bool brake;
            std::int32_t direction;
            RetailVehiclePoint euler;
            std::array<float, 2> springs;                // the rear's (3) and the front's (2)
            std::vector<std::int32_t> calls;             // -1 setLightMounts, 3 / 1 selectLights, 0 lightsOff
            std::array<RetailVehiclePoint, 2> mounts;    // rear, front
        };
        float rearDamage = 0;
        std::array<RetailVehiclePoint, 2> offsets{};
        std::vector<Frame> frames;
    } *lights = nullptr;
    Lights &lit() const {
        if (!lights)
            throw std::logic_error("no light mounts");
        return *lights;
    }
    bool hasLightMounts(RetailVehicle &v) override {
        if (!lights)
            return false;
        lights->frames.push_back({(v.driveFlags() & 2u) != 0, v.state().direction, v.eulerDegrees(),
                                  {v.springs()[3].offset, v.springs()[2].offset}, {}, {}});
        return true;
    }
    float rearDamage(RetailVehicle &) override { return lit().rearDamage; }
    std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &) override { return lit().offsets; }
    void setLightMounts(RetailVehicle &, const RetailVehiclePoint &rear, const RetailVehiclePoint &front) override {
        lit().frames.back().mounts = {rear, front};
        lit().frames.back().calls.push_back(-1);
    }
    void selectLights(RetailVehicle &, std::int32_t direction) override {
        lit().frames.back().calls.push_back(direction);
    }
    void lightsOff(RetailVehicle &) override { lit().frames.back().calls.push_back(0); }
    // og109_vehicle.py's siren lights node (id 7, timeline 30..600) under the
    // original UpdatePhysic tail: switched on while invisible, off every frame.
    void siren(RetailVehicle &, bool on) override {
        if (!((nodes >> 7) & 1u))
            throw std::logic_error("original dereferences the absent siren node");
        if (on) {
            if (sirenVisible)
                return;
            put({23u, 7u, 0x200u, 0u});
            put({23u, 7u, 2u, 0u});
            put({22u, 7u, 13u});
            put({21u, 7u, 1u});
            sirenVisible = true;
            put({29u, 7u});
            put({89u, 7u, 1u});
            put({30u, 7u, 30u});
            put({31u, 7u, bits(1.0f)});
        } else {
            put({21u, 7u, 0u});
            sirenVisible = false;
            put({29u, 7u});
            put({89u, 7u, 0u});
            put({30u, 7u, 30u});
            put({31u, 7u, bits(0.0f)});
        }
    }
    void loadScene(RetailVehicle &v, RetailActorScene &scene, const CityVehicleDefinition &) override {
        if (loadBoundaries)
            log.push_back(13);
        // The loadUnpooledScene stand-in: Vehicle::Load's +324 / +676..+688 / +692 UID lookups.
        auto &root = scene.root();
        v.bindSceneNodes(root.findUid("car_body-mesh-morpher-skin"),
                         {root.findUid("wheel_front_left-node"), root.findUid("wheel_front_right-node"),
                          root.findUid("wheel_back_left-node"), root.findUid("wheel_back_right-node")},
                         root.findUid("car_body-node"));
    }
    void finishLoadScene(RetailVehicle &, RetailActorScene &) override {
        if (loadBoundaries)
            log.push_back(14);
    }
    // OG-157: Vehicle::loadExplosion is native; its constructAnimator stays a
    // host call (host-only code 15). The explosion timeline is the scenario's
    // configured presence (og109_vehicle.py explosionTimeline).
    struct Animator final : RetailActorSceneAnimator {
        void onBind(RetailActorSceneNode &) override {}
        void onUnbind(RetailActorSceneNode &) noexcept override {}
        void animateNode(RetailActorSceneNode &, std::uint32_t) override {}
    };
    int timelineToken = 0;
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource) override {
        require(resource == "./anim_car_explode.bdae", "Vehicle::Load constructs only the explosion animator");
        if (loadBoundaries)
            log.push_back(15);
        return std::make_shared<Animator>();
    }
    const void *animatorTimeline(RetailActorSceneAnimator &) override {
        return explosionTimeline ? &timelineToken : nullptr;
    }
    const void *texture(const std::string &) override {
        throw std::logic_error("Vehicle::setupSceneNode is not reached by the vehicle fixtures.");
    }
    void *rootRecord(RetailActorScene &) override {
        throw std::logic_error("Vehicle::setupSceneNode is not reached by the vehicle fixtures.");
    }
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &, RetailActorScene &) override {
        throw std::logic_error("Vehicle::setupSceneNode is not reached by the vehicle fixtures.");
    }
    RetailScenePoolFactory &gameFactory() override {
        throw std::logic_error("Vehicle::setupSceneNode is not reached by the vehicle fixtures.");
    }
    // CarSounds::Init calls no callback; Update is reached only through the
    // host's updateCarSounds (OG-109 log), never through these.
    struct SoundCallbacks final : CarSoundCallbacks {
        bool isSoundPlaying(int, int) override { throw std::logic_error("CarSounds callback not reached"); }
        int play(int, bool, float, float) override { throw std::logic_error("CarSounds callback not reached"); }
        void stop(int, int) override { throw std::logic_error("CarSounds callback not reached"); }
        void setPitch(int, int, float) override { throw std::logic_error("CarSounds callback not reached"); }
        void setVolume(int, int, float) override { throw std::logic_error("CarSounds callback not reached"); }
    } soundCallbacks;
    CarSoundCallbacks &carSoundCallbacks() override { return soundCallbacks; }
    // ---- OG-109 callees (codes shared with og109_vehicle.py).
    bool hasNode(RetailVehicle &, Node n) override { return (nodes >> nodeId(n)) & 1u; }
    void present(Node n) {
        if (!((nodes >> nodeId(n)) & 1u))
            throw std::logic_error("original dereferences an absent vehicle node");
    }
    void setVisible(RetailVehicle &, Node n, bool v) override {
        present(n);
        put({21u, nodeId(n), std::uint32_t(v)});
    }
    void setMaterialType(RetailVehicle &, Node n, std::int32_t t) override { put({22u, nodeId(n), std::uint32_t(t)}); }
    void setMaterialFlag(RetailVehicle &, Node n, std::int32_t f, bool v) override {
        put({23u, nodeId(n), std::uint32_t(f), std::uint32_t(v)});
    }
    void setAlpha(RetailVehicle &, Node n, std::uint8_t a, std::int32_t c) override {
        put({24u, nodeId(n), std::uint32_t(a), std::uint32_t(c)});
    }
    void setColor(RetailVehicle &, Node n, std::uint32_t argb, std::int32_t c) override {
        put({25u, nodeId(n), argb, std::uint32_t(c)});
    }
    void setMaterialFiltering(RetailVehicle &, Node n, bool a, bool b) override {
        put({26u, nodeId(n), std::uint32_t(a), std::uint32_t(b)});
    }
    void setBodyTexture(RetailVehicle &, bool damaged) override {
        present(Node::repairMaterial);
        put({27u, std::uint32_t(damaged)});
    }
    void resetTransform(RetailVehicle &, Node n) override { put({28u, nodeId(n)}); }
    std::optional<RetailVehicleTimeline> timeline(RetailVehicle &, Node n) override {
        present(n);
        put({29u, nodeId(n)});
        if (n == Node::repairGlass && glassTimeline)
            return RetailVehicleTimeline{100, 900};
        if (n == Node::repairLight && lightTimeline)
            return RetailVehicleTimeline{40, 400};
        return std::nullopt;
    }
    void jumpTimeline(RetailVehicle &, Node n, std::int32_t t) override { put({30u, nodeId(n), std::uint32_t(t)}); }
    void setTimelineScale(RetailVehicle &, Node n, float s) override { put({31u, nodeId(n), bits(s)}); }
    void enableSkinning(RetailVehicle &, bool v) override { put({32u, std::uint32_t(v)}); }
    void toggleInterior(RetailVehicle &, bool v) override { put({33u, std::uint32_t(v)}); }
    void enableBackfaceCulling(RetailVehicle &, bool v) override { put({34u, std::uint32_t(v)}); }
    void startExplosionAnimation(RetailVehicle &) override { log.push_back(35); }
    void removeExplosionAnimation(RetailVehicle &) override { log.push_back(36); }
    void resetLights(RetailVehicle &) override { log.push_back(37); }
    void setWheelsVisible(RetailVehicle &, bool v) override { put({38u, std::uint32_t(v)}); }
    void setDoorSoundSuppression(RetailVehicle &, std::int32_t) override {}
    bool isDoorOpened(RetailVehicle &, bool left) override {
        put({63u, std::uint32_t(left)});
        return false;
    }
    bool doorInTransition(RetailVehicle &, bool) override { return false; }
    void closeDoor(RetailVehicle &, bool left) override { put({64u, std::uint32_t(left)}); }
    bool isSoundPlaying(std::int32_t id) override {
        put({40u, std::uint32_t(id)});
        return id == playing;
    }
    std::int32_t playSound(std::int32_t id, bool loop, bool flag) override {
        put({41u, std::uint32_t(id), std::uint32_t(loop), std::uint32_t(flag)});
        return channel;
    }
    void stopSound(std::int32_t id) override { put({42u, std::uint32_t(id)}); }
    std::int32_t lrand48() override {
        rand = (rand * 1103515245u + 12345u) & 0x7fffffffu; // og109_vehicle.py's deterministic stand-in
        put({43u, rand});
        return static_cast<std::int32_t>(rand);
    }
    void saveAndStopRadio(RetailVehicle &) override { log.push_back(44); }
    std::int32_t carSoundMode(RetailVehicle &) override { return carMode; }
    void stopCarSounds(RetailVehicle &) override { carMode = 2; }
    void updateCarSounds(RetailVehicle &, float pitch, std::uint32_t gear) override {
        put({46u, bits(pitch), gear, std::uint32_t(carMode)});
        if (carMode == 2) // UpdateCarSounds0x30822d mode-2 tail (OG-129)
            carMode = 0;
    }
    std::uint32_t realTime() override {
        put({52u, time});
        return time;
    }
    void killPlayer() override { log.push_back(53); }
    // OG-356 review: +421 as EvVehicleDestroyed is raised. Both raisers (Vehicle::explode 0x31328e and
    // Vehicle::Update's wreck path) store +421 = 1 only after it (0x3132b2) and before
    // AchievementManager::recordDestroyedVehicle (0x3132c2).
    std::int32_t explodedAtDestroyed = -1;
    bool explodingAtDestroyed = false; // +900: the raise is Vehicle::explode's (0x3130c6 stored it first)
    void vehicleDestroyed(RetailVehicle &v) override {
        log.push_back(54);
        explodedAtDestroyed = v.state().explosionFlag;
        explodingAtDestroyed = v.state().exploding;
        if (aiEvents)
            aiEvents->raise(RetailAiEvent(20, 0, &v)); // EvVehicleDestroyed{vehicle +8}
    }
    std::vector<std::int32_t> raisedVehicleEvents;
    void raiseVehicleEvent(RetailVehicle &v, std::int32_t type) override {
        raisedVehicleEvents.push_back(type);
        put({55u, std::uint32_t(type)});
        if (aiEvents)
            aiEvents->raise(RetailAiEvent(19, type, &v)); // EvNPCVehicle{type +8, vehicle +12}
    }
    void displayOnMinimap(RetailVehicle &, bool a, bool b) override { put({56u, std::uint32_t(a), std::uint32_t(b)}); }
    void taggedKilled() override { log.push_back(57); }
    void recordVehicleSpeed(std::int32_t n) override { put({58u, std::uint32_t(n)}); }
    void recordDamage(std::int32_t n) override { put({59u, std::uint32_t(n)}); }
    void recordDestroyedVehicle(RetailVehicle &v) override {
        log.push_back(60);
        require(v.state().explosionFlag == 1, "+421 is set before AchievementManager::recordDestroyedVehicle (0x3132b2)");
        if (explodedAtDestroyed == 0 && explodingAtDestroyed)
            ++freshExplodeRecords;
    }
    static inline std::size_t freshExplodeRecords = 0; // explode's +421 was 0 at the raise and 1 at the record
    bool skipBlocking = false; // OG-252 immobilize / mobilize skipped-path rows
    bool blockingCommandsSkipped() override {
        log.push_back(61);
        return skipBlocking;
    }
    void drawExplosion(const RetailVehiclePoint &p, const RetailVehiclePoint &size) override {
        put({65u, bits(p[0]), bits(p[1]), bits(p[2]), bits(size[0]), bits(size[1]), bits(size[2])});
    }
    void applyExplosionDamage(RetailVehicle &, const RetailVehiclePoint &p, float radius, std::int32_t d) override {
        put({66u, bits(p[0]), bits(p[1]), bits(p[2]), bits(radius), std::uint32_t(d)});
    }
    std::vector<RetailCharacterLastHitVehicle *> characterLastHitVehicles() override {
        characterWords.assign(characters.size(), Word{});
        std::vector<RetailCharacterLastHitVehicle *> result;
        for (std::size_t k = 0; k < characters.size(); ++k) {
            characterWords[k].word = &characters[k];
            result.push_back(&characterWords[k]);
        }
        return result;
    }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override {
        playerWord.word = &playerHit;
        return playerWord;
    }
    const RetailVehicle *playerMoveTarget() override { return moveTarget; }
    void playerLeaveDestroyedVehicle() override { log.push_back(70); }
    void playerStopMovingTo() override { log.push_back(71); }
    void destroyCarSounds(RetailVehicle &) override { log.push_back(72); }
    void dropExplosionAnimator(RetailVehicle &) override { log.push_back(73); }
    void removeShadow(RetailVehicle &) override { log.push_back(74); }
    void vehicleDeactivated(RetailVehicle &v) override {
        log.push_back(79);
        if (onDeactivated)
            onDeactivated(v);
        if (aiEvents)
            aiEvents->raise(RetailAiEvent(21, 0, &v)); // EvVehicleDeactivated{vehicle +8}
    }
    void startCarSounds(RetailVehicle &) override { carMode = 1; }
    // ---- OG-142 callees.
    void setNodePosition(RetailVehicle &, Node n, const RetailVehiclePoint &p) override {
        require(n == Node::shadow, "step positions only the shadow host node");
        present(n);
        shadowPosition = p;
    }
    void setNodeRotation(RetailVehicle &, Node n, const RetailSceneQuaternion &q) override {
        require(n == Node::shadow, "step rotates only the shadow host node");
        present(n);
        shadowRotation = q;
    }
    void stopSoundChannel(std::int32_t id, std::int32_t channel, std::int32_t fade) override {
        put({81u, std::uint32_t(id), std::uint32_t(channel), std::uint32_t(fade)});
    }
    void setSoundSourcePosition(std::int32_t id, std::int32_t channel, const RetailVehiclePoint &p) override {
        put({87u, std::uint32_t(id), std::uint32_t(channel), bits(p[0]), bits(p[1]), bits(p[2])});
    }
    bool canSeeLevelObject(RetailVehicle &, RetailLevelObject &, RetailVehiclePoint &) override {
        put({86u, visible});
        return visible != 0;
    }
    float objectSpeed(RetailLevelObject &) override {
        put({91u, bits(targetSpeed)});
        return targetSpeed;
    }
    std::int32_t randomizerRand() override {
        irand = (irand * 69069u + 1u) & 0x7fffffffu; // og109_vehicle.py's deterministic stand-in
        put({88u, irand});
        return static_cast<std::int32_t>(irand);
    }
    const RetailLevelObject *playerUnknown312() override { return nearVehicle; }
    bool playerUnknown372() override { return false; }
    // ---- OG-161 callees.
    RetailTrailManager &trailManager() override { return trailMgr; }
    void setTimelineLoop(RetailVehicle &, Node n, bool loop) override {
        present(n);
        put({89u, nodeId(n), std::uint32_t(loop)});
    }
    void addPooledChild(RetailVehicle &, RetailActorSceneNode &mount, RetailActorScene &child) override {
        if (!pooledChild)
            throw std::logic_error("ISceneNode::addChild of a pooled light is not part of this fixture");
        pooledChild(mount, child);
    }
};

// OG-161: og161_trails.py words(): per manager trail its used byte, the 13
// state words and FNV-1a32 of every point and vertex word, then (with a
// vehicle) its wheelTrails[4] as manager indices (0xffffffff when NULL).
std::vector<std::uint32_t> trailWords(const RetailTrailManager &manager, const RetailVehicle *v) {
    std::vector<std::uint32_t> out;
    for (std::size_t i = 0; i < manager.size(); ++i) {
        const auto words = manager.trail(i).stateWords();
        out.push_back(manager.used(i) ? 1u : 0u);
        out.insert(out.end(), words.begin(), words.begin() + 13);
        std::uint32_t h = 0x811c9dc5u;
        for (std::size_t k = 13; k < words.size(); ++k) {
            h ^= words[k];
            h *= 0x01000193u;
        }
        out.push_back(h);
    }
    if (v)
        for (const auto *t : v->tireTrails())
            out.push_back(t ? manager.index(t) : 0xffffffffu);
    return out;
}

// ContactListener / ContactFilter as PhysicAttributes::InitWorld installs them
// (the original harness world has both). Only the vehicle's own record and the
// Player identities are bound; any other role is outside the fixtures.
struct Contacts final : RetailContactHost {
    RetailVehicle *vehicleOwner = nullptr;
    RetailPhysicsOwnerState playerOwnerState{5, 0, 0, 0}, otherPlayerVehicleState{3, 0, 0, 0};
    const Host *host = nullptr;
    bool otherPlayerVehicle = false;
    [[noreturn]] static void unbound(const char *what) { throw std::logic_error(what); }
    RetailContactNpcState &npc(RetailPhysicsOwnerState &) override { unbound("contact npc"); }
    RetailContactVehicleState &vehicle(RetailPhysicsOwnerState &o) override {
        if (!vehicleOwner || &o != &vehicleOwner->ownerIdentity())
            unbound("contact vehicle");
        return vehicleOwner->contactState();
    }
    RetailContactRocketState &rocket(RetailPhysicsOwnerState &) override { unbound("contact rocket"); }
    RetailContactCharacterState &character(RetailPhysicsOwnerState &) override { unbound("contact character"); }
    RetailPhysicsOwnerState *playerOwner() override { return &playerOwnerState; }
    RetailPhysicsOwnerState *playerVehicle() override {
        if (otherPlayerVehicle)
            return &otherPlayerVehicleState;
        return host && host->playerCar ? &host->playerCar->ownerIdentity() : nullptr;
    }
    RetailContactVector position(RetailPhysicsOwnerState &) override { unbound("contact position"); }
    RetailContactVector front(RetailPhysicsOwnerState &) override { unbound("contact front"); }
    RetailContactVector right(RetailPhysicsOwnerState &) override { unbound("contact right"); }
    float speed(RetailPhysicsOwnerState &) override { unbound("contact speed"); }
    bool dead(RetailPhysicsOwnerState &o) override {
        if (!vehicleOwner || &o != &vehicleOwner->ownerIdentity())
            unbound("contact dead");
        return vehicleOwner->isDead();
    }
    bool dying(RetailPhysicsOwnerState &) override { unbound("contact dying"); }
    std::int32_t health(RetailPhysicsOwnerState &) override { unbound("contact health"); }
    std::int32_t metatype(RetailPhysicsOwnerState &) override { unbound("contact metatype"); }
    RetailContactVector destination(RetailPhysicsOwnerState &) override { unbound("contact destination"); }
    void setDestination(RetailPhysicsOwnerState &, RetailContactVector, int) override { unbound("contact setDestination"); }
    void runToLocationBase(RetailPhysicsOwnerState &, RetailContactVector) override { unbound("contact run"); }
    void setTarget(RetailPhysicsOwnerState &, RetailPhysicsOwnerState &) override { unbound("contact setTarget"); }
    void hitByCar(RetailPhysicsOwnerState &, int, float, RetailPhysicsOwnerState &) override { unbound("contact hitByCar"); }
    void lockPlayerControls() override { unbound("contact lock"); }
    void playerOnObjectKilled(RetailPhysicsOwnerState &) override { unbound("contact killed"); }
    void playHorn(RetailPhysicsOwnerState &) override { unbound("contact horn (Vehicle::playHorn unported)"); }
    void explode(RetailPhysicsOwnerState &, bool) override { unbound("contact explode"); }
    std::uint32_t collisions = 0; // OG-756: contacts of the vehicle that reached Vehicle::collision
    void collision(RetailPhysicsOwnerState &o, RetailContactVector impact, int type) override {
        if (!vehicleOwner || &o != &vehicleOwner->ownerIdentity())
            unbound("contact collision");
        ++collisions;
        vehicleOwner->collision({impact.x, impact.y, impact.z}, type);
    }
    void raisePlayerEvent4() override { unbound("contact player event"); }
};

// ---- LevelObject world (genuine owners, test-owned player/lock/highlight).
struct NoLock final : RetailLevelObjectLock {
    Log *log = nullptr;
    const RetailTargetEntity *target = nullptr; // Lock+4
    void setTarget(const std::shared_ptr<RetailTargetEntity> &value) override {
        target = value.get();
        if (log)
            log->insert(log->end(), {68u, value ? 1u : 0u});
    }
    bool targets(const RetailTargetEntity &e) override { return target == &e; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget *playerTarget = nullptr; // OG-308: Player +264 (Character target)
    RetailCharacterTarget &player() override {
        if (!playerTarget)
            throw std::logic_error("No Player target in OG-108 fixtures.");
        return *playerTarget;
    }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("metatype factory not part of OG-108");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};

std::shared_ptr<const RetailActorSceneSource> carSource(const RetailSkinBoundingBox &box,
                                                        const RetailVehiclePoint &front,
                                                        const RetailVehiclePoint &rear) {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "og108_car.bdae";
    m.materialCatalog = {{"material", CityMaterial{}}};
    CityMesh mesh;
    mesh.name = "car_body-mesh-morpher-skin";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"symbol", {0, 1, 2}});
    mesh.rawBoundsCm = box;
    m.meshes.push_back(mesh);
    auto node = [](const std::string &name, const RetailVehiclePoint &t) {
        CityNode n{};
        n.name = name;
        n.parent = 0;
        n.translation = t;
        n.rotation = {0, 0, 0, 1};
        n.scale = {1, 1, 1};
        return n;
    };
    CityNode body = node("car_body-node", {0, 0, 0});
    body.parent = -1;
    m.nodes.push_back(body);
    CityNode skin = node("car_body-mesh-morpher-skin-holder", {0, 0, 0});
    skin.geometry.push_back({"", "car_body-mesh-morpher-skin", {{"", "", 0}}});
    skin.instances.push_back({3, 0, "", "car_body-mesh-morpher-skin", false});
    m.nodes.push_back(skin);
    m.nodes.push_back(node("wheel_front_left-node", front));
    m.nodes.push_back(node("wheel_front_right-node", {-front[0], front[1], front[2]}));
    m.nodes.push_back(node("wheel_back_left-node", rear));
    m.nodes.push_back(node("wheel_back_right-node", {-rear[0], rear[1], rear[2]}));
    m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    return result;
}

struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source;
    std::shared_ptr<RetailActorLoadedResource> loaded;
    std::vector<std::shared_ptr<RetailActorScene>> made;
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        auto scene = loaded ? std::make_shared<RetailActorScene>(loaded) : std::make_shared<RetailActorScene>(source);
        made.push_back(scene);
        return scene;
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        throw std::logic_error("constructNode not used by vehicle fixtures");
    }
};

// DestroyBody observation: Box2D says goodbye to every shape of a body being
// destroyed; the first shape of each body records its identity (code 76).
struct Goodbye final : b2DestructionListener {
    Log *log = nullptr;
    std::array<const b2Body *, 3> bodies{};
    const b2Body *last = nullptr;
    void SayGoodbye(b2Joint *) override {}
    void SayGoodbye(b2Shape *shape) override {
        const b2Body *body = shape->GetBody();
        if (!log || body == last)
            return;
        last = body;
        for (std::uint32_t i = 0; i < 3; ++i)
            if (bodies[i] == body)
                log->insert(log->end(), {76u, i});
    }
};

// Physics world exactly as PhysicAttributes::InitWorld builds it.
struct PhysicsWorld {
    Goodbye goodbye;
    Contacts contacts;
    RetailContactListener listener{contacts};
    RetailContactFilter filter{[this]() -> const RetailPhysicsOwnerState * { return &contacts.playerOwnerState; },
                               [](RetailPhysicsOwnerState &, b2Shape &) {
                                   throw std::logic_error("no jump surface in the vehicle fixtures");
                               }};
    b2AABB bounds() {
        b2AABB b;
        b.lowerBound.Set(-2000.0f, -2000.0f);
        b.upperBound.Set(2000.0f, 2000.0f);
        return b;
    }
    b2World world{bounds(), b2Vec2(0.0f, 0.0f), true};
    PhysicsWorld() {
        world.SetDestructionListener(&goodbye);
        world.SetContactListener(&listener);
        world.SetContactFilter(&filter);
        world.SetPositionCorrection(true);
        world.SetContinuousPhysics(false);
        b2BodyDef ground;
        world.CreateBody(&ground);
    }
};

struct Rig {
    Log log;
    Terrain terrain;
    Host host{terrain, log};
    PhysicsWorld physics;
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    Factory factory;
    std::shared_ptr<RetailVehicle> vehicle;
    Rig() {
        tables.setup();
        physics.contacts.host = &host;
    }
    ~Rig() { vehicle.reset(); }
};

// ---- Scenario controls: the same literal script as og108_vehicle.py.
RetailVehicleControls script(const OriginalScenario &s, int frame, float speed, const RetailVehicle::Tuning &t) {
    RetailVehicleControls c;
    c.speed = speed;
    c.direction = 1;
    c.aiSpeed = s.ai ? 12.0f : 0.0f;
    std::uint32_t extra = s.ai ? 0x800u : 0u;
    if (s.chase)
        extra |= 0x10000000u;
    if (frame < 60) {
        c.coasting = true;
    } else if (frame < 240) {
        c.driveForce = t.forwardForce;
        c.flags = 1;
    } else if (frame < 360) {
        c.driveForce = t.forwardForce;
        c.flags = 1 | 4;
        c.turnLeft = true;
        c.turnAmount = 0.6f;
    } else if (frame < 420) {
        c.driveForce = -t.brakeForce;
        c.flags = 2 | 4;
        c.turnLeft = true;
        c.turnAmount = 1.0f;
    } else if (frame < 480) {
        c.driveForce = t.forwardForce * 0.5f;
        c.flags = 1 | 4;
        c.turnLeft = false;
        c.turnAmount = 0.35f;
    } else if (frame < 540) {
        c.driveForce = -t.reverseForce;
        c.flags = 2;
        c.direction = 3;
    } else {
        c.coasting = true;
    }
    c.flags |= extra;
    c.stopDrag = s.stopDragFrame >= 0 && frame == s.stopDragFrame;
    return c;
}

void addBody(Hash &h, std::vector<std::uint32_t> *out, const b2Body &b) {
    const b2XForm &x = b.GetXForm();
    const float words[] = {x.position.x, x.position.y, x.R.col1.x, x.R.col1.y, x.R.col2.x, x.R.col2.y,
                           b.GetWorldCenter().x, b.GetWorldCenter().y, b.GetLocalCenter().x, b.GetLocalCenter().y,
                           b.GetAngle(), b.GetLinearVelocity().x, b.GetLinearVelocity().y, b.GetAngularVelocity(),
                           b.GetMass(), b.GetInertia()};
    for (float f : words) {
        h.add(f);
        if (out)
            out->push_back(bits(f));
    }
    const std::uint32_t sleeping = b.IsSleeping() ? 1u : 0u;
    h.add(sleeping);
    if (out)
        out->push_back(sleeping);
}

std::vector<std::uint32_t> vehicleWords(RetailVehicle &v, const Host &host) {
    std::vector<std::uint32_t> w;
    for (const auto &p : v.wheelPositions())
        for (float f : p)
            w.push_back(bits(f));
    for (const auto *a : {&v.suspension(), &v.previousSuspension(), &v.wheelVelocity(), &v.groundHeights()})
        for (float f : *a)
            w.push_back(bits(f));
    for (bool c : v.wheelContacts())
        w.push_back(c);
    for (const auto &k : v.springs())
        for (float f : {k.mass, k.offset, k.velocity})
            w.push_back(bits(f));
    for (float f : {v.skid(), v.objectGroundHeight(), v.settleTimer()})
        w.push_back(bits(f));
    w.push_back(v.onJump());
    w.push_back(v.airborne());
    w.push_back(v.stopFlags());
    w.push_back(v.vehicleFlags());
    for (float f : v.previousPosition())
        w.push_back(bits(f));
    for (float f : v.eulerDegrees())
        w.push_back(bits(f));
    auto &root = v.sceneNode()->root();
    for (float f : root.rotation())
        w.push_back(bits(f));
    for (float f : root.position())
        w.push_back(bits(f));
    for (float f : root.absolute())
        w.push_back(bits(f));
    // OG-142 step outputs: basisY/basisX (+68/+80), velocity history (+104/+116),
    // exterior car_body-node and shadow poses, wheel node positions.
    const auto &m = v.motionState();
    for (const auto *p : {&m.basisY, &m.basisX, &m.previousVelocity, &m.velocity})
        for (float f : *p)
            w.push_back(bits(f));
    auto *body = root.findUid("car_body-node");
    for (float f : body->position())
        w.push_back(bits(f));
    for (float f : body->rotation())
        w.push_back(bits(f));
    for (float f : host.shadowPosition)
        w.push_back(bits(f));
    for (float f : host.shadowRotation)
        w.push_back(bits(f));
    for (const char *uid : {"wheel_front_left-node", "wheel_front_right-node", "wheel_back_left-node",
                            "wheel_back_right-node"})
        for (float f : root.findUid(uid)->position())
            w.push_back(bits(f));
    return w;
}

struct Outcome {
    std::vector<std::uint64_t> frameHashes;
    std::uint64_t createHash = 0, loadHash = 0;
    std::uint64_t words = 0;
    std::vector<std::uint32_t> finalState;
};

// Vehicle definition from the recorded payload words; strings are not used by
// the physics core (host loadScene receives the definition).
CityVehicleDefinition definitionOf(const OriginalScenario &s) {
    CityVehicleDefinition d{};
    d.name = s.name;
    d.model = "og108_car.bdae";
    d.objectFields = {s.objectFlags, s.fields[0], s.fields[1], s.fields[2]};
    d.poolSize = 1;
    d.position = {s.position[0], s.position[1], s.position[2]};
    d.rotation = {s.rotation[0], s.rotation[1], s.rotation[2]};
    d.scale = {1, 1, 1};
    std::copy(std::begin(s.words), std::end(s.words), d.vehicleWords.begin());
    for (std::uint32_t offset : {84u, 108u, 116u, 132u, 172u})
        d.textFields[offset] = "";
    return d;
}

Hash tuneHash(const RetailVehicle::Tuning &t) {
    Hash h;
        for (std::uint32_t w : {std::uint32_t(t.vehicleIndex), std::uint32_t(t.value928), std::uint32_t(t.kind),
                            std::uint32_t(t.gearProfile), bits(t.forwardForce), bits(t.brakeForce),
                            bits(t.reverseForce), t.mass, bits(t.weight), bits(t.coastDrag), bits(t.steeringLimit),
                            bits(t.skidThreshold), bits(t.maxSpeed), std::uint32_t(t.defaultRadioStation),
                            t.sensorWidth, t.sensorLength, bits(t.springRate), bits(t.damping),
                            bits(t.upperTravel), bits(t.lowerTravel), t.tireWidth, t.tireLength,
                            std::uint32_t(t.repairPrice), bits(t.steerSpeedFactor), bits(t.steerScale),
                            bits(t.damageFactor), std::uint32_t(t.maxHealth), std::uint32_t(t.health)})
        h.add(w);
    for (auto c : t.camera)
        h.add(std::uint32_t(c));
    h.add(bits(t.entryAnimationScale));
    h.add(bits(t.doorAnimationScale));
    h.add(std::uint32_t(t.driverMetatype));
    h.add(std::uint32_t(t.driverBehavior));
    return h;
}

Outcome run(const OriginalScenario &s, bool trace) {
    Rig rig;
    rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
    auto &record = rig.metatypes.records[s.metatype];
    record.type = 3;
    record.name = s.name;
    record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
    rig.terrain.kind = s.terrainKind;
    rig.terrain.base = s.terrain[0];
    rig.terrain.sx = s.terrain[1];
    rig.terrain.sy = s.terrain[2];
    rig.terrain.jumpX = s.terrain[3];
    rig.terrain.jumpFlags = s.jumpFlags;
    for (int i = 0; i < 5; ++i) {
        rig.terrain.material[i] = s.material[i];
        rig.terrain.heightmap[i] = s.heightmap[i] != 0;
        rig.terrain.normal[i] = {s.normal[i][0], s.normal[i][1], s.normal[i][2]};
    }
    rig.factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                   {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
    rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host);
    RetailVehicle &v = *rig.vehicle;
    // A distinct LevelObject identity stands for the Player Character.
    auto playerObject = std::make_shared<RetailLevelObject>(rig.level);
    rig.host.playerIdentity = playerObject.get();
    rig.host.nodes = 1u << nodeId(Node::shadow); // step's shadow node
    rig.physics.contacts.vehicleOwner = &v;
    if (s.playerDriver)
        v.setDriver(playerObject.get(), &rig.physics.contacts.playerOwnerState);
    if (s.chase)
        rig.host.playerCar = &v;
    v.load(definitionOf(s), 3, rig.factory);
    Outcome out;
    {
        const Hash h = tuneHash(v.tuning());
        out.loadHash = h.value;
        out.words += h.words;
    }
    {
        Hash h;
        std::vector<std::uint32_t> dump;
        for (b2Body *b : {v.body(), v.frontWheelBody(), v.rearWheelBody()})
            addBody(h, trace ? &dump : nullptr, *b);
        for (auto w : vehicleWords(v, rig.host)) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : observable(rig.log))
            h.add(w);
        out.createHash = h.value;
        out.words += h.words;
        if (trace) {
            std::printf("create");
            for (auto w : dump)
                std::printf(" %08x", w);
            std::printf(" | log");
            for (auto w : observable(rig.log))
                std::printf(" %x", w);
            std::printf("\n");
        }
    }
    struct Vehicles final : RetailWorldVehicles {
        RetailVehicle &v;
        explicit Vehicles(RetailVehicle &x) : v(x) {}
        std::size_t size() const override { return 1; }
        void updateFrame(std::size_t, std::int32_t) override {}
        void updatePhysics(std::size_t, float seconds) override { v.updatePhysic(seconds); }
        void synchronizePhysics(std::size_t) override { v.stepPhysic(); }
    } vehicles{v};
    RetailWorldStepState state;
    RetailWorldUpdate update(rig.physics.world, state);
    for (int frame = 0; frame < s.frames; ++frame) {
        rig.log.clear();
        const b2Vec2 velocity = v.body()->GetLinearVelocity();
        const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
        v.applyControls(script(s, frame, speed, v.tuning()));
        // One fixed step per frame: 17 ms after a 0 ms start leaves the
        // accumulator below the next step, exactly once per frame here.
        state.accumulatorSeconds = 0;
        update.advance(17, vehicles);
        require(state.completedSteps == 1, "one fixed physics step per scripted frame");
        v.step(); // GS3DStuff::update calls step after the fixed physics loop
        rig.host.trailMgr.update(); // OG-161: GS3DStuff::update's s_TrailMgr->Update()
        Hash h;
        std::vector<std::uint32_t> dump;
        for (b2Body *b : {v.body(), v.frontWheelBody(), v.rearWheelBody()})
            addBody(h, trace ? &dump : nullptr, *b);
        for (auto w : vehicleWords(v, rig.host)) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : trailWords(rig.host.trailMgr, &v)) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : observable(rig.log))
            h.add(w);
        out.frameHashes.push_back(h.value);
        out.words += h.words;
        if (frame + 1 == s.frames)
            out.finalState = dump;
        if (trace) {
            std::printf("frame %d", frame);
            for (auto w : dump)
                std::printf(" %08x", w);
            std::printf(" | log");
            for (auto w : observable(rig.log))
                std::printf(" %x", w);
            std::printf("\n");
        }
    }
    return out;
}

// ---- OG-109: Update / collision / explode / repair / ~Vehicle replay.
// Same nested ordinary/morph/skin body shape as the retail vehicle resources
// (retail_car_factory.cpp): a CarFactory CCarMorphingMesh with two authored
// damage targets, bound as the vehicle's repairVisualState.
std::shared_ptr<RetailActorSceneSource> damageFixture() {
    auto source = std::make_shared<RetailActorSceneSource>();
    auto &model = source->model;
    model.path = "og109_damage.bdae";
    model.materialCatalog.push_back({"material", {}});
    for (const char *uid : {"base", "front", "back"}) {
        CityMesh mesh;
        mesh.name = uid;
        mesh.floatNormals = true;
        for (unsigned i = 0; i < 16; ++i) {
            mesh.positions.push_back({float(i + 1), float(i + 2), float(i + 3)});
            mesh.normals.push_back({0, 1, 0});
        }
        mesh.buffers.push_back({"", {2, 3, 4, 4, 5, 6}});
        mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -2, -3}, {4, 5, 6}}};
        model.meshes.push_back(std::move(mesh));
    }
    model.morphControllers.push_back({"morph", "base", 0, {{1, 0}, {2, 0}}});
    auto node = [](const char *uid, const char *scope) {
        CityNode result{};
        result.name = uid;
        result.jointName = scope;
        result.parent = -1;
        result.rotation = {0, 0, 0, 1};
        result.scale = {1, 1, 1};
        return result;
    };
    model.nodes = {node("body", ""), node("Bip01-node", "Bone")};
    model.nodes[0].geometry.push_back({{}, "base", {{{}, "material", 0}}});
    model.nodes[0].instances.push_back({2, 0, {}, "skin", false});
    model.visualScenes.push_back({"visual", "visual", 0, model.nodes.size()});
    CitySkin skin{};
    skin.meshName = "base";
    skin.controllerUid = "skin";
    skin.sourceUid = "morph";
    skin.bindShape = retailSceneIdentity;
    skin.joints.push_back({1, retailSceneIdentity, "Bone"});
    skin.vertices.resize(16, {{0, 1}});
    skin.jointBoundsCm = std::vector<RetailSkinBoundingBox>{};
    source->skins.push_back(std::move(skin));
    return source;
}

struct DamageMorph {
    std::shared_ptr<RetailActorScene> scene;
    std::shared_ptr<RetailActorDeformationPipeline> pipeline;
    RetailDeformationMesh *morph = nullptr;
    DamageMorph() {
        scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(damageFixture()));
        pipeline = RetailActorDeformationPipeline::create(scene, RetailColladaFactory::carFactory);
        for (const auto &resource : scene->meshes())
            if (resource->skin() && resource->baseMesh().morphRuntime())
                morph = &pipeline->process(resource->baseMesh());
        require(morph && morph->carMorph(), "CarFactory CCarMorphingMesh fixture");
    }
    float weight(std::size_t i) const { return morph->morphRuntime()->controller().targets.at(i).weight; }
};

std::vector<std::uint32_t> words109(RetailVehicle &v, const Host &host, const DamageMorph *morph) {
    const auto s = v.state();
    std::vector<std::uint32_t> w;
    for (float f : {s.driveForce, s.speed})
        w.push_back(bits(f));
    for (std::int32_t i : {s.direction, s.previousDirection})
        w.push_back(std::uint32_t(i));
    w.push_back(s.gear);
    for (float f : {s.gearProgress, s.enginePitchSpeed, s.enginePitchFalloff, s.accelerationAmount, s.brakeAmount,
                    s.brakeTimer})
        w.push_back(bits(f));
    w.push_back(std::uint32_t(s.stopTime));
    w.push_back(std::uint32_t(s.driveSfxState));
    w.push_back(bits(s.impactSpeed));
    for (float f : s.impactFront)
        w.push_back(bits(f));
    for (float f : s.heading)
        w.push_back(bits(f));
    for (float f : {s.energy, s.energyDelta, s.wheelSpin})
        w.push_back(bits(f));
    for (std::int32_t i : {s.waitElapsed, s.deathTimer, s.health, s.maxHealth})
        w.push_back(std::uint32_t(i));
    w.push_back(v.driveFlags());
    w.push_back(bits(v.steeringAmount()));
    for (std::uint32_t b : {std::uint32_t(s.coasting), std::uint32_t(s.airborneSound), std::uint32_t(v.stopFlags()),
                            std::uint32_t(s.exploding), std::uint32_t(s.explosionFinished), std::uint32_t(s.explosionFlag),
                            std::uint32_t(s.skidSoundPlaying), std::uint32_t(s.damageTexture),
                            std::uint32_t(s.immobilized), std::uint32_t(v.steeringLeft())})
        w.push_back(b);
    auto &root = v.sceneNode()->root();
    for (const char *uid : {"wheel_front_left-node", "wheel_front_right-node", "wheel_back_left-node",
                            "wheel_back_right-node"})
        for (float f : root.findUid(uid)->rotation())
            w.push_back(bits(f));
    if (morph) {
        w.push_back(bits(morph->weight(0)));
        w.push_back(bits(morph->weight(1)));
        w.push_back(morph->morph->carPreparationArmed() ? 1u : 0u);
    } else {
        w.insert(w.end(), {0u, 0u, 0u});
    }
    w.push_back(v.flags()); // the real LevelObject flags4 word
    return w;
}

// ---- OG-142: AI owners around the vehicle (og109_vehicle.py setup142).
struct NoPathLoad final : RetailNpcPathLoadHost {
    void loadLevelObject(const RetailNpcPathSource &) override {}
};
struct AiWorld final : RetailAiWorld {
    Host &host;
    RetailLevelObject *playerObject = nullptr;
    RetailAiVehicle *binding = nullptr;
    RetailVehicle *controlled = nullptr;
    std::int32_t wanted = 0; // WantedLevelManager::getInstance()+8
    explicit AiWorld(Host &h) : host(h) {}
    [[noreturn]] static void unbound(const char *what) { throw std::logic_error(what); }
    RetailAiObject player() override { return playerObject; }
    std::uint32_t playerFlags240() override { return 0; }
    RetailAiObject playerVehicle() override { return host.playerCar; }
    RetailAiPoint objectPosition(RetailAiObject o) override { return o->getPosition(); }
    RetailAiObject playerUnknown312() override { return nullptr; }
    RetailAiObject playerUnknown368() override { return nullptr; }
    bool playerUnknown372() override { return false; }
    std::int32_t &wantedLevel() override { return wanted; }
    void processWantedLevel() override { unbound("processWantedLevel"); }
    std::int32_t lrand48() override { return host.lrand48(); } // the harness hooks the one libc lrand48
    RetailAiNpc *spawnNpcInVehicle(RetailAiVehicle &, std::int32_t, std::int32_t) override { unbound("spawnNPCInVehicle"); }
    void gomRemove(RetailAiNpc &) override { unbound("gomRemove"); }
    void gomAdd(RetailAiNpc &, std::int32_t) override { unbound("gomAdd"); }
    void invalidAiType(std::int32_t) override { unbound("addAI diagnostic"); }
    RetailAiNpc *npc(RetailAiObject) override { return nullptr; }
    RetailAiVehicle *vehicle(RetailAiObject o) override { return o == controlled ? binding : nullptr; }
};
struct VehicleAiHost final : RetailAiVehicleBindingHost {
    Host &host;
    std::deque<RetailAiPoint> randoms; // GetNextRandomPos results (scripted)
    explicit VehicleAiHost(Host &h) : host(h) {}
    RetailAiNpc *driverNpc(RetailVehicle &) override { throw std::logic_error("vehicle driver NPC is not in the fixtures"); }
    void setDriver(RetailVehicle &, RetailAiNpc *) override { throw std::logic_error("Vehicle::setDriver is not in the fixtures"); }
    RetailAiPoint nextRandomPos(RetailVehicle &, std::int32_t a, std::int32_t b, const RetailAiPoint &from) override {
        require(!randoms.empty(), "scripted GetNextRandomPos results exhausted");
        const RetailAiPoint r = randoms.front();
        randoms.pop_front();
        host.put({92u, std::uint32_t(a), std::uint32_t(b), bits(from[0]), bits(from[1]), bits(from[2]), bits(r[0]),
                  bits(r[1]), bits(r[2])});
        return r;
    }
};

std::vector<std::uint32_t> words142(RetailVehicle &v, const std::vector<std::unique_ptr<RetailNpcPath>> &paths,
                                    const RetailLevelObject *player, const RetailAiManager &manager,
                                    const std::array<bool, 5> &info84) {
    const auto a = v.aiState();
    std::vector<std::uint32_t> w;
    for (const auto *p : {&a.destination, &a.adjustedDestination})
        for (float f : *p)
            w.push_back(bits(f));
    const auto pathIndex = [&](const RetailNpcPath *path) -> std::uint32_t {
        if (!path)
            return 0;
        for (std::size_t i = 0; i < paths.size(); ++i)
            if (paths[i].get() == path)
                return std::uint32_t(i + 1);
        throw std::logic_error("unknown path identity");
    };
    const auto identity = [&](const RetailLevelObject *o) -> std::uint32_t {
        if (!o)
            return 0;
        if (o == player)
            return 1;
        throw std::logic_error("unknown AI target identity");
    };
    w.insert(w.end(), {std::uint32_t(a.destinationReachable), std::uint32_t(a.driveToLocationFlag),
                       std::uint32_t(a.waitDuration), std::uint32_t(a.sirenChannel), std::uint32_t(a.currentWaypoint),
                       pathIndex(a.pathToFollow), identity(a.aiTarget), bits(v.aiSpeed())});
    w.push_back(bits(a.unknown780));
    w.push_back(std::uint32_t(a.sensorContactCount));
    w.push_back(info84[0]);
    for (const auto &c : manager.vehicleControllers()) {
        const auto *cop = dynamic_cast<const RetailCopVehicleController *>(c.get());
        w.insert(w.end(), {cop ? 2u : 1u, c->stateValue(), pathIndex(c->pathValue()), std::uint32_t(c->waypointValue()),
                           cop ? std::uint32_t(cop->pursuitLevel()) : 0u});
    }
    return w;
}

struct Outcome109 {
    std::vector<std::uint64_t> frameHashes;
    std::vector<std::uint32_t> teardown;
    std::uint64_t words = 0;
    std::uint32_t morphStores = 0;
};

// OG-175: `observe` sees the Vehicle after each scripted event (before the frame's physics).
using EventObserver = std::function<void(const OriginalEvent &, RetailVehicle &)>;
// `before` is called in every frame between the scripted events and Update.
using FrameHook = std::function<void(int, RetailVehicle &, Host &)>;
Outcome109 run109(const OriginalScenario109 &t, bool trace, const EventObserver &observe = {},
                  const FrameHook &before = {}) {
    const int baseCount = int(std::size(originalScenarios));
    const OriginalScenario &s = t.base < baseCount ? originalScenarios[t.base] : originalBases142[t.base - baseCount];
    Outcome109 out;
    auto rig = std::make_unique<Rig>();
    rig->host.loadBoundaries = false;
    rig->metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
    auto &record = rig->metatypes.records[s.metatype];
    record.type = 3;
    record.name = s.name;
    record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
    rig->terrain.kind = s.terrainKind;
    rig->terrain.base = s.terrain[0];
    rig->terrain.sx = s.terrain[1];
    rig->terrain.sy = s.terrain[2];
    rig->terrain.jumpX = s.terrain[3];
    rig->terrain.jumpFlags = s.jumpFlags;
    for (int i = 0; i < 5; ++i) {
        rig->terrain.material[i] = s.material[i];
        rig->terrain.heightmap[i] = s.heightmap[i] != 0;
        rig->terrain.normal[i] = {s.normal[i][0], s.normal[i][1], s.normal[i][2]};
    }
    rig->factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                    {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
    Host &host = rig->host;
    host.nodes = t.nodes | (1u << nodeId(Node::scene)) | (1u << nodeId(Node::interior)) | (1u << nodeId(Node::skin));
    host.glassTimeline = t.glassTimeline;
    host.lightTimeline = t.lightTimeline;
    host.explosionTimeline = t.explosionTimeline;
    host.playing = t.playing;
    rig->targets.lockOwner.log = &rig->log;
    rig->vehicle = std::make_shared<RetailVehicle>(rig->level, rig->physics.world, host);
    RetailVehicle &v = *rig->vehicle;
    // The Player as LevelObject: the AI target (GetPosition over its scene,
    // GetSpeed scripted), loaded with a scene as the harness gives it a node.
    auto playerObject = std::make_shared<RetailLevelObject>(rig->level);
    {
        auto &records = rig->metatypes.records;
        records.resize(std::max<std::size_t>(records.size(), 251));
        records[250].type = 5;
        records[250].name = "OG142Player";
        records[250].sourceNameLength = 11;
        CityGameObjectBasic basic{};
        basic.objectType = 5;
        basic.name = "OG142Player";
        basic.model = "og108_car.bdae";
        basic.objectFields = {3, 0, 0, -1};
        basic.poolSize = 1;
        basic.position = {0, 0, 0};
        basic.rotation = {0, 0, 0};
        basic.scale = {1, 1, 1};
        playerObject->load(std::move(basic), rig->factory);
    }
    host.playerIdentity = playerObject.get();
    rig->physics.contacts.vehicleOwner = &v;
    rig->physics.contacts.otherPlayerVehicle = t.otherPlayerVehicle;
    if (t.playerDriver)
        v.setDriver(playerObject.get(), &rig->physics.contacts.playerOwnerState);
    if (t.chase)
        host.playerCar = &v;
    v.load(definitionOf(s), 3, rig->factory);
    std::unique_ptr<DamageMorph> morph;
    if (t.morph) {
        morph = std::make_unique<DamageMorph>();
        v.bindDamageMorph(morph->morph);
    }
    rig->log.clear(); // Load already ran CreateBody (unpooled path), as the harness CreateBody.
    rig->physics.goodbye.bodies = {v.body(), v.frontWheelBody(), v.rearWheelBody()};
    // OG-142: the original EventManager, AIManager and controllers.
    RetailEventManager eventManager;
    RetailAiEventManagerBinding aiEvents(eventManager);
    AiWorld aiWorld(host);
    VehicleAiHost vehicleAi(host);
    RetailAiVehicleBinding binding(v, vehicleAi);
    aiWorld.playerObject = playerObject.get();
    aiWorld.binding = &binding;
    aiWorld.controlled = &v;
    RetailAiManager manager(aiEvents, aiWorld);
    host.aiEvents = &aiEvents;
    for (int i = 0; i < t.randomCount; ++i)
        vehicleAi.randoms.push_back({t.randoms[3 * i], t.randoms[3 * i + 1], t.randoms[3 * i + 2]});
    std::vector<std::unique_ptr<RetailNpcPath>> paths;
    if (t.pathPoints) {
        RetailNpcPathSource source;
        for (int i = 0; i < 3 * t.pathPoints; ++i)
            source.scalarCoordinates.push_back(static_cast<std::int32_t>(t.path[i]));
        NoPathLoad noLoad;
        paths.push_back(std::make_unique<RetailNpcPath>(std::move(source), noLoad));
    }
    b2Body *obstacle = nullptr;
    RetailPhysicsBodyData obstacleData{};
    RetailVehiclePoint beyondObstacle{};
    // OG-196: the production K45 GS3DStuff::update vehicle vector (Update(int), UpdatePhysic,
    // stepPhysic of the one eligible Vehicle each frame, as the original's GameObjectManager pass
    // rebuilds it).
    RetailWorldEligibleVehicles vehicles;
    RetailWorldStepState state;
    RetailWorldUpdate update(rig->physics.world, state);
    std::size_t next = 0;
    for (int frame = 0; frame < t.frames; ++frame) {
        rig->log.clear();
        host.time += 17;
        // The morph consumer (CCarMorphingMesh::onPrepare 0x309339) closes the
        // gate each frame, so the gate word shows this frame's stores.
        if (morph) {
            morph->morph->prepare(0, 0);
            require(!morph->morph->carPreparationArmed(), "morph prepare consumes the gate");
        }
        for (; next < std::size_t(t.eventCount) && t.events[next].frame == frame; ++next) {
            const OriginalEvent &e = t.events[next];
            switch (e.kind) {
            case 1: v.accelerate(number(e.a)); break;
            case 2: v.brake(number(e.a)); break;
            case 3: v.turn(e.a != 0, number(e.b)); break;
            case 4: v.setScriptedControls(number(e.a), number(e.b), number(e.c)); break;
            case 5: v.startDriving(); break;
            case 6: v.collision({number(e.a), number(e.b), number(e.c)}, static_cast<std::int32_t>(e.d)); break;
            case 7: v.applyDamage(static_cast<std::int32_t>(e.a)); break;
            case 8: v.postExplosion(); break;
            case 9: v.repair(); break;
            case 10: {
                // OG-356: the replayed explode is retailExplodeStageVehicle over the vehicle, which owns
                // every callee (no unbound-host stop) and leaves +900 set (its gate) until postExplosion.
                RetailStageExplodeHost &stageHost = v;
                for (const auto callee : retailStageExplodeCallees)
                    require(stageHost.owns(callee), std::string("RetailVehicle owns ") +
                                                        retailStageExplodeCalleeName(callee));
                v.explode();
                require(stageHost.exploding(), "Vehicle::explode leaves +900 set");
                break;
            }
            case 12: rig->targets.lockOwner.target = e.a ? &v : nullptr; break;
            case 13: rig->terrain.material.at(e.a) = static_cast<std::uint16_t>(e.b); break;
            case 11: v.aiFlags() = (v.aiFlags() & ~e.a) | e.b; break;
            case 14: v.setPathToFollow(paths.at(e.a - 1).get()); break;
            case 15: v.loopPathToFollow(e.a != 0); break;
            case 16: manager.addAI(binding, e.a); break;
            case 17: // scripted EvNPCVehicle(type, vehicle), observed at raise entry
                host.put({55u, e.a});
                aiEvents.raise(RetailAiEvent(19, static_cast<std::int32_t>(e.a), &v));
                break;
            case 18:
                aiWorld.wanted = static_cast<std::int32_t>(e.a);
                host.log.push_back(90);
                aiEvents.raise(RetailAiEvent(23, 0, nullptr)); // EvWantedLevelChanged
                break;
            case 19: host.visible = e.a; break;
            case 20:
                playerObject->setPosition({number(e.a), number(e.b), number(e.c)});
                host.targetSpeed = number(e.d);
                break;
            case 21: host.attributes->info84[0] = e.a != 0; break;
            case 22: {
                b2BodyDef bd;
                obstacleData = RetailPhysicsBodyData{};
                obstacleData.heightsCm = {-100000.0f, 100000.0f, 0.0f, 0.0f};
                obstacleData.jumpSurface = false;
                bd.userData = &obstacleData;
                bd.position.Set(number(e.a) / 100.0f, number(e.b) / 100.0f);
                obstacle = rig->physics.world.CreateBody(&bd);
                b2PolygonDef pd;
                pd.SetAsBox(number(e.c) / 100.0f, number(e.d) / 100.0f);
                obstacle->CreateShape(&pd);
                // OG-214: LevelObject::canGoToPoint(point) 0x318be5 on this Vehicle (RetailVehicle::canGoToPoint,
                // the K26 vehicleCanExit query): a point mirrored past the obstacle centre is blocked by it.
                const auto from = v.getPosition();
                beyondObstacle = {2.0f * number(e.a) - from[0], 2.0f * number(e.b) - from[1], from[2]};
                require(!v.canGoToPoint(beyondObstacle), "Vehicle::canGoToPoint passes through the obstacle");
                break;
            }
            case 23:
                rig->physics.world.DestroyBody(obstacle);
                obstacle = nullptr;
                require(v.canGoToPoint(beyondObstacle), "Vehicle::canGoToPoint blocked after the obstacle is gone");
                break;
            case 24: v.setAiSpeed(number(e.a)); break;
            default: throw std::logic_error("unknown OG-109 event");
            }
            if (observe)
                observe(e, v);
        }
        if (before)
            before(frame, v, host);
        state.accumulatorSeconds = 0;
        vehicles.clear(); // 0x2e085c, then the s_type == 3 push_back of the GameObjectManager pass
        vehicles.append(v);
        update.advance(17, vehicles);
        require(state.completedSteps == 1, "one fixed physics step per scripted frame");
        v.step(); // OG-142: GS3DStuff::update calls step after the fixed physics loop
        host.trailMgr.update(); // OG-161: s_TrailMgr->Update() after the vehicles
        Hash h;
        std::vector<std::uint32_t> dump;
        for (b2Body *b : {v.body(), v.frontWheelBody(), v.rearWheelBody()})
            addBody(h, &dump, *b);
        for (auto w : vehicleWords(v, host)) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : words109(v, host, morph.get())) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : words142(v, paths, playerObject.get(), manager, host.attributes->info84)) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : trailWords(host.trailMgr, &v)) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : rig->log)
            h.add(w);
        out.frameHashes.push_back(h.value);
        out.words += h.words;
        if (trace) {
            std::printf("frame %d", frame);
            for (auto w : dump)
                std::printf(" %08x", w);
            std::printf(" | log");
            for (auto w : rig->log)
                std::printf(" %x", w);
            std::printf("\n");
        }
    }
    // Teardown: notifyHitNPCofDespawn over the GOM Characters (A hit by this
    // vehicle, C hit by another, D hit by this) and the Player, then ~Vehicle.
    RetailPhysicsOwnerState other{};
    host.characters = {&v.ownerIdentity(), &other, &v.ownerIdentity()};
    host.playerHit = t.playerHit ? &v.ownerIdentity() : nullptr;
    rig->log.clear();
    v.notifyHitNPCofDespawn();
    const RetailPhysicsOwnerState *self = &v.ownerIdentity();
    // Object B is a category-3 vehicle: its word is never examined, so it
    // still names this vehicle.
    rig->log.insert(rig->log.end(), {std::uint32_t(host.characters[0] == self), 1u, std::uint32_t(host.characters[1] == self),
                                     std::uint32_t(host.characters[2] == self), std::uint32_t(host.playerHit == self)});
    rig->physics.goodbye.log = &rig->log;
    rig->vehicle.reset();
    rig->physics.goodbye.log = nullptr;
    host.aiEvents = nullptr;
    // OG-161: the TrailMgr after ~Vehicle's FreeTrail loop.
    const auto trailsAfter = trailWords(host.trailMgr, nullptr);
    rig->log.insert(rig->log.end(), trailsAfter.begin(), trailsAfter.end());
    out.teardown = rig->log;
    if (trace) {
        std::printf("teardown");
        for (auto w : out.teardown)
            std::printf(" %x", w);
        std::printf("\n");
    }
    return out;
}

// ---- toEulerDegree / Load decode evidence over retail payloads (assets mode).
void dumpAssets(const std::string &directory) {
    ResourceFileSystem files(directory);
    const auto catalogue = loadCityMetatypeCatalog(files);
    for (std::size_t id = 0; id < catalogue.records.size(); ++id) {
        const auto &record = catalogue.records[id];
        if (record.type != 3)
            continue;
        const auto car = readCityVehicleDefinition(record);
        std::printf("car %zu %s %s", id, record.name.c_str(), car.model.c_str());
        std::printf(" payload ");
        for (unsigned char byte : record.encoded)
            std::printf("%02x", byte);
        std::printf(" fields %d %d %d %d", car.objectFields[0], car.objectFields[1], car.objectFields[2],
                    car.objectFields[3]);
        std::printf(" words");
        for (auto w : car.vehicleWords)
            std::printf(" %d", w);
        try {
            auto loaded = RetailActorLoadedResource::load(files, car.model);
            RetailActorScene scene(loaded);
            auto *skin = scene.root().findUid("car_body-mesh-morpher-skin");
            auto *front = scene.root().findUid("wheel_front_left-node");
            auto *rear = scene.root().findUid("wheel_back_left-node");
            if (skin && front && rear) {
                const auto box = skin->boundingBox();
                std::printf(" box %08x %08x %08x %08x %08x %08x", bits(box[0][0]), bits(box[0][1]), bits(box[0][2]),
                            bits(box[1][0]), bits(box[1][1]), bits(box[1][2]));
                std::printf(" front %08x %08x %08x rear %08x %08x %08x", bits(front->position()[0]),
                            bits(front->position()[1]), bits(front->position()[2]), bits(rear->position()[0]),
                            bits(rear->position()[1]), bits(rear->position()[2]));
            } else
                std::printf(" missing-nodes");
        } catch (const std::exception &e) {
            std::printf(" scene-error %s", e.what());
        }
        std::printf("\n");
    }
}

// Vehicle::Load over every actual retail tag-3 record (original pooled path).
std::size_t assetLoads(const std::string &directory) {
    ResourceFileSystem files(directory);
    const auto catalogue = loadCityMetatypeCatalog(files);
    std::size_t checked = 0;
    for (const auto &expected : originalLoads) {
        Rig rig;
        rig.metatypes = catalogue;
        rig.factory.source = carSource({{{-1, -1, -1}, {1, 1, 1}}}, {1, 1, 0}, {1, -1, 0});
        RetailVehicle v(rig.level, rig.physics.world, rig.host);
        const auto &record = catalogue.records.at(static_cast<std::size_t>(expected.metatype));
        require(record.type == 3, "retail Car metatype");
        v.load(record, rig.factory);
        require(v.cachedMetatype() == expected.metatype, "Load resolves the metatype by name");
        require(!v.body(), "pooled Load creates no body");
        require(tuneHash(v.tuning()).value == expected.hash, "Vehicle::Load fields differ from original: " + record.name);
        ++checked;
    }
    return checked;
}

std::size_t mathRows() {
    std::size_t words = 0;
    for (const auto &r : originalMath) {
        RetailSceneQuaternion q, q2;
        RetailVehiclePoint v;
        for (int i = 0; i < 4; ++i) {
            q[i] = number(r.q[i]);
            q2[i] = number(r.q2[i]);
        }
        for (int i = 0; i < 3; ++i)
            v[i] = number(r.v[i]);
        const auto euler = retailVehicleToEulerDegree(q);
        const auto prod = retailVehicleMultiply(q, q2);
        const auto rot = retailVehicleRotate(q, v);
        for (int i = 0; i < 3; ++i) {
            require(bits(euler[i]) == r.euler[i], "toEulerDegree differs from original");
            require(bits(rot[i]) == r.rot[i], "quaternion*vector differs from original");
        }
        for (int i = 0; i < 4; ++i)
            require(bits(prod[i]) == r.prod[i], "quaternion*quaternion differs from original");
        words += 10;
    }
    return words;
}

// ---- OG-161: Vehicle::grabSceneNode / dropSceneNode over the real scene pool,
// replayed against port/build/reviews/OG-161/h/og161_grab.py (original
// Vehicle/LevelObject grab/drop and the whole original SceneNodeManager).
#include "retail_vehicle_grab_original.inc"

namespace grab {
const char *const poolNames[] = {"./car_grab.bdae",   "./p_smoke_00.bdae", "./p_fire_00.bdae",
                                 "car_light_00.bdae", "car_light_01.bdae", "cop_lights.bdae"};
const char *const uids[] = {"dummy_door_front_left-node", "dummy_door_front_right-node", "car_body-mesh-morpher-skin",
                            "interior-node", "shadow-node", "wheel_front_left-node", "wheel_front_right-node",
                            "wheel_back_left-node", "wheel_back_right-node", "car_body-node", "dummy_p_smoke_00-node",
                            "dummy_light_01-node", "dummy_light_02-node", "cop_lights-node"};
// Car scene variants by construction index % 4 (og161_grab.py MISSING).
const char *missing(std::uint32_t variant) {
    switch (variant) {
    case 1: return "cop_lights-node";
    case 2: return "dummy_p_smoke_00-node";
    case 3: return "dummy_light_02-node";
    default: return "";
    }
}

std::shared_ptr<const RetailActorSceneSource> source(std::size_t pool, std::uint32_t variant) {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = poolNames[pool];
    if (pool == 0) {
        m.materialCatalog = {{"material", CityMaterial{}}};
        CityMesh mesh;
        mesh.name = "shadow-geometry";
        mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        mesh.buffers.push_back({"symbol", {0, 1, 2}});
        mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -2, -3}, {1, 2, 3}}};
        m.meshes.push_back(mesh);
        CityMesh skin = mesh;
        skin.name = "car_body-mesh-morpher-skin";
        skin.rawBoundsCm = RetailSkinBoundingBox{{{-90, -220, 0}, {90, 220, 140}}};
        m.meshes.push_back(skin);
    }
    auto node = [](const std::string &name, std::int32_t parent, const RetailVehiclePoint &t) {
        CityNode n{};
        n.name = name;
        n.parent = parent;
        n.translation = t;
        n.rotation = {0, 0, 0, 1};
        n.scale = {1, 1, 1};
        return n;
    };
    if (pool != 0) {
        m.nodes.push_back(node(std::string(poolNames[pool]) + "-root", -1, {0, 0, 0}));
    } else {
        m.nodes.push_back(node("car_body-node", -1, {0, 0, 0}));
        for (const char *uid : uids) {
            const std::string name = uid;
            if (name == "car_body-node" || name == missing(variant))
                continue;
            RetailVehiclePoint t{0, 0, 0};
            if (name == "dummy_light_01-node")
                t = {12.5f, -210.0f, 61.25f};
            if (name == "dummy_light_02-node")
                t = {-12.5f, 190.0f, 58.0f};
            CityNode n = node(name, 0, t);
            if (name == "car_body-mesh-morpher-skin") {
                // OG-339: Vehicle::OnSpawn's init CreateBody reads the skin's box (+324); a real skin mesh
                // instance (as carSource) keeps the Box2D polygon non-degenerate (Debug b2PolygonShape assert).
                n.name += "-holder";
                n.geometry.push_back({"", "car_body-mesh-morpher-skin", {{"", "", 0}}});
                n.instances.push_back({3, 0, "", "car_body-mesh-morpher-skin", false});
            }
            if (name == "shadow-node") {
                // An ordinary geometry instance: registerShadow needs its genuine first mesh child.
                n.geometry.push_back({"", "shadow-geometry", {{"", "material", 0}}});
                n.instances.push_back({3, 0, "", "shadow-geometry", false});
            }
            m.nodes.push_back(n);
        }
    }
    m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    return result;
}

// og161_grab.py code(): scene (name index + 1) << 8 | construction index; its
// node sceneCode << 8 | (UID index + 1); setup tokens sceneCode << 8 | (0x20 + word).
struct Labels {
    std::map<const void *, std::uint32_t> codes;
    std::uint32_t operator()(const void *p) const {
        if (!p)
            return 0;
        const auto found = codes.find(p);
        require(found != codes.end(), "unlabelled grab identity");
        return found->second;
    }
};

struct Factory final : RetailLevelObjectFactory {
    Labels &labels;
    std::map<std::string, std::uint32_t> constructed;
    std::vector<std::pair<std::uint32_t, RetailActorScene *>> scenes; // code, scene (pools 1..5)
    std::vector<std::unique_ptr<DamageMorph>> morphs;
    explicit Factory(Labels &l) : labels(l) {}
    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override {
        const auto pool = std::size_t(std::find_if(std::begin(poolNames), std::end(poolNames),
                                                   [&](const char *n) { return name == n; }) -
                                      std::begin(poolNames));
        require(pool < std::size(poolNames), "unexpected pool scene " + name);
        const std::uint32_t k = constructed[name]++;
        auto scene = std::make_shared<RetailActorScene>(source(pool, k % 4));
        const std::uint32_t code = std::uint32_t(pool + 1) << 8 | k;
        labels.codes[scene.get()] = code;
        if (pool == 0) {
            for (const auto &n : scene->nodes())
                for (std::size_t u = 0; u < std::size(uids); ++u)
                    if (n->uid() == uids[u])
                        labels.codes[n.get()] = code << 8 | std::uint32_t(u + 1);
        } else {
            scenes.emplace_back(code, scene.get());
        }
        return scene;
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        throw std::logic_error("constructNode not used by the grab fixture");
    }
};

// RetailActorAnimationHost-shaped operations over the pooled car scene (the
// OG-157 setup's UID lookups are the scene's actual nodes).
struct Ops final : RetailActorAnimationSceneHost {
    RetailActorScene &scene;
    CityScene model;
    explicit Ops(RetailActorScene &s) : scene(s) {}
    const CityScene &sourceModel() const override { return model; }
    const void *actorInstance() const override { return &scene.root(); }
    void constructAnimator(std::string_view) override { throw std::logic_error("not a Character binding"); }
    bool hasSharedTimeline() const override { return true; }
    void retainAnimatorTimeline(const std::array<std::int32_t, 7> &) override {}
    void clearAnimatorTimeline() override {}
    void bindAnimatorToActor() override {}
    void releaseAnimatorReference() override {}
    const void *findNodeByUID(std::string_view uid) override { return scene.root().findUid(std::string(uid)); }
    void setFirstChildRenderingLayer(const void *, std::int32_t) override {}
    void setColor(const void *, std::uint32_t, std::uint32_t) override {}
    void setMaterialFlag(const void *, std::uint32_t, bool) override {}
    void registerShadow(const void *) override {}
    const void *findMesh() override { return nullptr; }
};

struct GrabHost final : Host {
    Labels &labels;
    Factory &factory;
    RetailActorScene *current = nullptr;
    int doorAnimators = 0;
    int textureTokens[2]{};
    std::map<const RetailActorScene *, std::uint32_t> parents; // pooled scene -> mount code
    GrabHost(const Terrain &t, Log &l, Labels &labs, Factory &f) : Host(t, l), labels(labs), factory(f) {
        loadBoundaries = false;
        nodes = (1u << nodeId(Node::shadow)) | (1u << nodeId(Node::repairGlass)) | (1u << nodeId(Node::repairLight)) |
                (1u << nodeId(Node::siren));
        labels.codes[&textureTokens[0]] = 0x10000001u;
        labels.codes[&textureTokens[1]] = 0x10000002u;
        pooledChild = [this](RetailActorSceneNode &mount, RetailActorScene &child) {
            put({93u, labels(&mount), labels(&child)});
            parents[&child] = labels(&mount);
        };
    }
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource) override {
        if (resource == "./anim_car_explode.bdae")
            return Host::constructAnimator(resource);
        require(current && doorAnimators < 2, "door animators belong to a car setup");
        auto animator = std::make_shared<Animator>();
        labels.codes[animator.get()] = labels(current) << 8 | std::uint32_t(0x21 + doorAnimators++);
        return animator;
    }
    const void *texture(const std::string &name) override {
        if (name == "./car_texture.tga")
            return &textureTokens[0];
        require(name == "./car_texture_damage.tga", "car texture");
        return &textureTokens[1];
    }
    void *rootRecord(RetailActorScene &scene) override {
        factory.morphs.push_back(std::make_unique<DamageMorph>());
        auto *morph = factory.morphs.back()->morph;
        labels.codes[morph] = labels(&scene) << 8 | 0x20u;
        return morph;
    }
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &, RetailActorScene &scene) override {
        current = &scene;
        doorAnimators = 0;
        return std::make_unique<Ops>(scene);
    }
    RetailScenePoolFactory &gameFactory() override { return factory; }
};

struct GrabRig {
    Log log;
    Terrain terrain;
    Labels labels;
    Factory factory{labels};
    GrabHost host{terrain, log, labels, factory};
    PhysicsWorld physics;
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    std::vector<std::shared_ptr<RetailVehicle>> vehicles;
    GrabRig() {
        tables.setup();
        physics.contacts.host = &host;
    }
    ~GrabRig() { vehicles.clear(); }
};

// og161_grab.py poolState(): pools in creation order; minimum, used, size and
// per node {free, scene code, parameters present}.
std::vector<std::uint32_t> poolState(const GrabRig &rig) {
    std::vector<std::uint32_t> w{std::uint32_t(rig.pools.poolCount())};
    for (std::size_t i = 0; i < rig.pools.poolCount(); ++i) {
        const auto &p = rig.pools.pool(i);
        const auto name = std::find_if(std::begin(poolNames), std::end(poolNames),
                                       [&](const char *n) { return p.name() == n; });
        w.insert(w.end(), {std::uint32_t(name - std::begin(poolNames)), std::uint32_t(p.minimum()),
                           std::uint32_t(p.used()), std::uint32_t(p.size())});
        for (std::size_t k = 0; k < p.size(); ++k)
            w.insert(w.end(), {p.node(k).free() ? 1u : 0u, rig.labels(&p.node(k).scene()),
                               p.node(k).parameters() ? 1u : 0u});
    }
    return w;
}

std::vector<std::uint32_t> vehicleState(const GrabRig &rig, const RetailVehicle &v) {
    const auto &p = v.pooledScene();
    const auto &c = rig.labels;
    std::vector<std::uint32_t> w{c(v.sceneNode())};
    for (const void *id : {static_cast<const void *>(p.repairVisualState), static_cast<const void *>(p.leftDoorAnimator),
                           static_cast<const void *>(p.rightDoorAnimator), static_cast<const void *>(p.leftDoor),
                           static_cast<const void *>(p.rightDoor), static_cast<const void *>(p.skin),
                           static_cast<const void *>(p.interior), p.repairTexture, p.damageTexture,
                           static_cast<const void *>(p.repairMaterial), static_cast<const void *>(p.shadow),
                           static_cast<const void *>(p.wheels[0]), static_cast<const void *>(p.wheels[1]),
                           static_cast<const void *>(p.wheels[2]), static_cast<const void *>(p.wheels[3]),
                           static_cast<const void *>(p.exterior), static_cast<const void *>(p.smokeDummy),
                           static_cast<const void *>(p.lightMountRear), static_cast<const void *>(p.lightMountFront),
                           static_cast<const void *>(p.sirenMount)})
        w.push_back(c(id));
    for (const auto &point : {p.lightOffsetRear, p.lightOffsetFront})
        for (float f : point)
            w.push_back(bits(f));
    for (int id : {p.smokePool, p.firePool, p.lightPool0, p.lightPool1, p.sirenPool})
        w.push_back(std::uint32_t(id));
    for (const RetailActorScene *s : {p.repairGlass, p.repairLight, p.lights[0], p.lights[1], p.lights[2], p.lights[3],
                                      p.siren})
        w.push_back(c(s));
    w.push_back(v.body() ? 1u : 0u);
    w.push_back(v.sceneNode() && v.sceneNode()->root().locallyVisible() ? 1u : 0u);
    return w;
}

std::vector<std::uint32_t> parents(const GrabRig &rig) {
    auto scenes = rig.factory.scenes;
    std::sort(scenes.begin(), scenes.end());
    std::vector<std::uint32_t> w;
    for (const auto &[code, scene] : scenes) {
        const auto found = rig.host.parents.find(scene);
        w.insert(w.end(), {code, found == rig.host.parents.end() ? 0u : found->second});
    }
    return w;
}

struct Replay {
    std::size_t steps = 0, logWords = 0, stateWords = 0;
};

Replay vehicles() {
    GrabRig rig;
    const OriginalScenario &s = originalScenarios[0];
    constexpr std::int32_t car = 7;
    rig.metatypes.records.resize(car + 1);
    rig.metatypes.records[car].type = 3;
    rig.metatypes.records[car].name = "CarGrab";
    rig.metatypes.records[car].sourceNameLength = 7;
    auto definition = definitionOf(s);
    definition.name = "CarGrab";
    definition.model = poolNames[0];
    definition.objectFields[0] = 0x202; // pooled, not enabled (no CreateBody)
    definition.poolSize = 2;
    definition.textFields[132] = "./door_left.bdae";
    definition.textFields[172] = "./door_right.bdae";
    for (int i = 0; i < 3; ++i) {
        rig.vehicles.push_back(std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host));
        auto &v = *rig.vehicles.back();
        v.load(definition, 3, rig.factory); // findOrCreatePool(model, 2, CCarFactory)
        v.warmUp();                          // manage(pool, this, 19)
    }
    const auto state = [&] {
        auto w = poolState(rig);
        for (const auto &v : rig.vehicles) {
            const auto words = vehicleState(rig, *v);
            w.insert(w.end(), words.begin(), words.end());
        }
        const auto p = parents(rig);
        w.insert(w.end(), p.begin(), p.end());
        return w;
    };
    Replay out;
    const std::uint32_t *f = originalVehicleGrab;
    const std::uint32_t count = *f++;
    for (std::uint32_t step = 0; step < count; ++step) {
        const std::uint32_t op = *f++, index = *f++;
        rig.log.clear();
        if (op == 1)
            rig.vehicles.at(index)->grabSceneNode(0, nullptr);
        else if (op == 2)
            rig.vehicles.at(index)->dropSceneNode();
        const std::uint32_t logCount = *f++;
        require(rig.log.size() == logCount && std::equal(rig.log.begin(), rig.log.end(), f),
                "Vehicle grab/drop calls differ from original: step " + std::to_string(step));
        f += logCount;
        const auto words = state();
        const std::uint32_t stateCount = *f++;
        require(words.size() == stateCount && std::equal(words.begin(), words.end(), f),
                "Vehicle grab/drop state differs from original: step " + std::to_string(step));
        f += stateCount;
        ++out.steps;
        out.logWords += logCount;
        out.stateWords += stateCount;
    }
    require(f == std::end(originalVehicleGrab), "whole vehicle grab fixture consumed");
    // Checked native domain: a second grab with the scene present gets no pool
    // words from the base (the original dereferences NULL) and rejects.
    rig.vehicles[0]->grabSceneNode(0, nullptr);
    rejects([&] { rig.vehicles[0]->grabSceneNode(0, nullptr); }, "grab with a scene present rejects");
    return out;
}
} // namespace grab

void contracts() {
    // Required owners reject absent producers rather than inventing physics.
    const OriginalScenario &s = originalScenarios[0];
    Rig rig;
    rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
    rig.metatypes.records[s.metatype].type = 3;
    rig.metatypes.records[s.metatype].name = s.name;
    rig.metatypes.records[s.metatype].sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
    rig.factory.source = carSource({{{-1, -2, -1}, {1, 2, 1}}}, {80, 120, 0}, {80, -120, 0});
    RetailVehicle detached(rig.level, rig.physics.world, rig.host);
    rejects([&] { detached.createBody(); }, "CreateBody without a skin node rejects");
    rejects([&] { detached.stepPhysic(); }, "stepPhysic without a scene rejects");
    CityMetatypeRecord wrong;
    wrong.type = 5;
    wrong.encoded = {0, 0, 0, 5};
    rejects([&] { (void)readCityVehicleDefinition(wrong); }, "non-Car record rejects");
    // Clamp of the original keeps NaN at the high bound through suspension.
    RetailVehicleControls c;
    c.flags = 0xffffffffu;
    detached.applyControls(c);
    require(detached.vehicleFlags() == ((8388608u & ~RetailVehicleControls::flagMask) | RetailVehicleControls::flagMask),
            "controls replace only controller-owned flag bits");
}

// ---- OG-252: disassembly-cited rows (llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so; see
// port/build/reviews/OG-252/notes.md): Load's door-animation words, isLowVehicle / getSeatedAnimation,
// immobilize / mobilize, the wheel ground height store, and the door words over a genuine
// RetailColladaAnimator door timeline (setDoorAnim / doorTransitionCallback / onDoorClosed).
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

// ---- OG-308: Vehicle::disable 0x310fa9 against the original execution (og308_oracle.py, every callee an
// endpoint). The RetailVehicleDisableHost rows are recorded in the oracle's words; the Vehicle's own callees
// (stopSiren, _cleanupSounds, cleanupTargetDetection, repair, Stop, clean, cleanTargets, LevelObject::disable)
// run natively and are checked by their effects and by the order of the EvVehicleDeactivated raise.
namespace og308 {
struct OracleRow {
    const char *section;
    const char *line;
};
const OracleRow disableOracle[] = {
#include "world_host_vehicle_disable_original.inc"
};
std::vector<std::string> rows(const std::string &section) {
    std::vector<std::string> out;
    for (const auto &row : disableOracle)
        if (section == row.section)
            out.emplace_back(row.line);
    if (out.empty())
        throw std::runtime_error("no OG-308 oracle section " + section);
    return out;
}
// Python repr of a float widened to double (the oracle's %r).
std::string repr(float value) {
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "%.17g", static_cast<double>(value));
    std::string text = buffer;
    if (text.find_first_of(".e") == std::string::npos)
        text += ".0";
    while (text.size() > 3 && text.find('.') != std::string::npos && text.back() == '0' &&
           text[text.size() - 2] != '.')
        text.pop_back();
    return text;
}

struct Recorder final : RetailVehicleDisableHost {
    std::vector<std::string> log;
    Targets *targets = nullptr;
    bool minimap = true, followed = false;
    std::uint32_t flags240 = 0;
    bool seat = true;
    bool moveTargetCleared = false, nearVehicleCleared = false;
    RetailVehicle *self = nullptr;
    void minimapFollowPlayer() override {
        if (minimap)
            followed = true;
    }
    std::uint32_t playerFlags240() override { return flags240; }
    bool playerHasVehicle() override {
        log.push_back("PlayerTest+4 vt+0xbc getVehicle");
        return seat;
    }
    void playerStopDriving(std::int32_t state, bool left) override {
        log.push_back("PlayerTest::stopDriving " + std::to_string(state) + " " + std::to_string(int(left)));
    }
    void playerSetAnimation(std::int32_t id, float speed, bool a, bool b, bool c) override {
        log.push_back("PlayerTest+4 vt+0xa0 setAnimation " + std::to_string(id) + " " + repr(speed) + " " +
                      std::to_string(int(a)) + " " + std::to_string(int(b)) + " " + std::to_string(int(c)));
    }
    void hudWalking() override { log.push_back("CHudManager::walking hud"); }
    void exitCar(bool restore) override {
        log.push_back("CControlManager::exitCar " + std::to_string(int(restore)) + " controls");
    }
    void cameraEnterMode(std::int32_t mode, float transition, std::int32_t flag) override {
        log.push_back("CameraManager::getInstance");
        log.push_back("CameraManager::enterMode " + std::to_string(mode) + " player+4 " + repr(transition) + " " +
                      std::to_string(flag));
    }
    void playerClearVehicle() override { log.push_back("PlayerTest vt+0x10 setVehicle NULL"); }
    void playerSetTarget(bool changeCamera) override {
        // The raw Character::SetTarget(0) (vt+0xdc) the Vehicle stored on the Player's target just before.
        require(targets && targets->playerTarget && targets->playerTarget->knownNull(),
                "OG-308: Character::SetTarget(0) precedes PlayerTest::_SetTarget");
        log.push_back("PlayerTest+4 vt+0xdc SetTarget NULL");
        log.push_back("PlayerTest::_SetTarget NULL " + std::to_string(int(changeCamera)));
    }
    void playerClearMoveTarget() override { moveTargetCleared = true; }
    void playerClearNearVehicle() override { nearVehicleCleared = true; }
    void removeAI(RetailVehicle &vehicle) override {
        require(&vehicle == self, "OG-308: AIManager::removeAI(this)");
        log.push_back("Vehicle vt+0x80 clean");
    }
    RetailVehicle *characterVehicle(RetailCharacter &) override {
        throw std::logic_error("OG-308: no category-5 Character in the vehicle rig");
    }
};

struct Case {
    const char *section;
    bool enabled, tagged, drives, riding, seat, minimap, words;
};
const Case cases[] = {
    {"disable disabled", false, true, true, true, true, true, true},
    {"disable enabled", true, false, false, false, true, true, false},
    {"disable tagged", true, true, false, false, true, true, false},
    {"disable driving riding seat", true, false, true, true, true, true, false},
    {"disable driving riding noseat nominimap", true, false, true, true, false, false, false},
    {"disable driving onfoot", true, false, true, false, true, true, false},
    {"disable words", true, false, false, false, true, true, true},
    {"disable all", true, true, true, true, true, true, true},
};

// The oracle rows the native RetailVehicleDisableHost records (the rest are this Vehicle's own callees, its
// RetailVehicleHost Player reads and the EvVehicleDeactivated raise).
bool hostRow(const std::string &line) {
    for (const char *prefix : {"PlayerTest+4 ", "PlayerTest::stopDriving", "PlayerTest::_SetTarget", "CHudManager::",
                               "CControlManager::", "CameraManager::", "PlayerTest vt+0x10", "Vehicle vt+0x80"})
        if (line.rfind(prefix, 0) == 0)
            return true;
    return false;
}

std::size_t run() {
    std::size_t compared = 0;
    const OriginalScenario &s = originalScenarios[0];
    for (const auto &c : cases) {
        Rig rig;
        rig.host.loadBoundaries = false;
        rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
        auto &record = rig.metatypes.records[s.metatype];
        record.type = 3;
        record.name = s.name;
        record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
        rig.factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                       {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
        rig.host.nodes = ~0u; // every host node present (repair / clean reach the repair, shadow and scene nodes)
        rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host);
        RetailVehicle &v = *rig.vehicle;
        auto playerObject = std::make_shared<RetailLevelObject>(rig.level); // the Player's Character identity
        auto other = std::make_shared<RetailLevelObject>(rig.level);
        rig.host.playerIdentity = playerObject.get();
        RetailCharacterTarget playerTarget(*playerObject);
        rig.targets.playerTarget = &playerTarget;
        v.load(definitionOf(s), 3, rig.factory);
        DamageMorph morph;
        v.bindDamageMorph(morph.morph);
        require(v.enabled() && v.body(), "OG-308: the loaded Vehicle is enabled with its bodies");
        if (!c.enabled)
            v.storeFlags4(v.flags() & ~1u);
        v.aiFlags() = (c.tagged ? 0x02000000u : 0u) | 0x00010010u;
        v.setAiTarget(other.get());
        auto otherCarOwner = std::make_unique<RetailVehicle>(rig.level, rig.physics.world, rig.host);
        RetailVehicle &otherCar = *otherCarOwner;
        rig.host.playerCar = c.drives ? &v : &otherCar;
        RetailPhysicsOwnerState otherHit{3, 0, 0, 0};
        rig.host.playerHit = c.words ? &v.ownerIdentity() : &otherHit;
        playerTarget.setRaw(c.words ? std::shared_ptr<RetailTargetEntity>(rig.vehicle)
                                    : std::shared_ptr<RetailTargetEntity>(other));
        rig.host.moveTarget = c.words ? &v : &otherCar;
        rig.host.nearVehicle = c.words ? static_cast<const RetailLevelObject *>(&v) : &otherCar;
        Recorder d;
        d.targets = &rig.targets;
        d.self = &v;
        d.minimap = c.minimap;
        d.flags240 = c.riding ? 0x400u : 0x200u;
        d.seat = c.seat;
        bool raised = false;
        rig.host.onDeactivated = [&](RetailVehicle &vehicle) {
            // EventManager::raise(EvVehicleDeactivated(this)) 0x311054: after clean / cleanTargets and the +0x8c
            // store, before the +344 store and LevelObject::disable (Vehicle::clean raises it first, with a body).
            require(&vehicle == &v && v.enabled() && v.aiFlags() != 0x800000u,
                    "OG-308: EvVehicleDeactivated precedes +344 = 0x800000 and LevelObject::disable");
            raised = !v.body() && !v.aiTarget();
        };
        const auto before344 = v.aiFlags();
        rig.log.clear();
        // OG-336: the vt+0x78 slot (RetailVehicle::disable over the host bound at creation).
        v.bindDisableHost(d);
        static_cast<RetailLevelObject &>(v).disable();
        // The host rows, in order.
        std::vector<std::string> expected;
        std::string result;
        bool tagCall = false;
        for (const auto &line : rows(c.section)) {
            if (line.rfind("= ", 0) == 0)
                result = line.substr(2);
            else if (line == "Vehicle::tagForKill 0")
                tagCall = true;
            else if (hostRow(line))
                expected.push_back(line);
        }
        require(d.log == expected, std::string("OG-308 host rows: ") + c.section);
        compared += expected.size();
        // Vehicle::tagForKill(false): its ScriptManager::displayOnMinimap(this, false, true) (host code 56).
        const std::uint32_t displayCall[] = {56u, 0u, 1u};
        const bool displayed =
            std::search(rig.log.begin(), rig.log.end(), std::begin(displayCall), std::end(displayCall)) != rig.log.end();
        require(displayed == tagCall, std::string("OG-308 tagForKill(false): ") + c.section);
        // The "= ..." row: +0x8c, +344, MiniMap +0x44 and the four PlayerTest words.
        auto word = [&](bool cleared, bool named) { return cleared ? "NULL" : named ? "this" : "other"; };
        const bool ran = c.enabled;
        const std::string target = !playerTarget.knownNull() ? (playerTarget.refersTo(v) ? "this" : "other") : "NULL";
        char native[256];
        std::snprintf(native, sizeof native,
                      "+0x8c %s +344 %#x minimap+0x44 %s player +0xc8 %s +0x108 %s +0x170 %s +0x138 %s",
                      v.aiTarget() ? "0xabc0" : "0x0", v.aiFlags(),
                      !c.minimap ? "none" : d.followed ? "player+4" : "0xdead",
                      word(rig.host.playerHit == nullptr, rig.host.playerHit == &v.ownerIdentity()), target.c_str(),
                      word(d.moveTargetCleared, c.words), word(d.nearVehicleCleared, c.words));
        require(native == result, std::string("OG-308 result: ") + c.section + ": " + native + " / " + result);
        require(ran == raised && !v.enabled() && (ran || v.aiFlags() == before344),
                std::string("OG-308 clean / EvVehicleDeactivated / LevelObject::disable: ") + c.section);
        compared += 8;
        // LevelObject::disable moved the Vehicle to list 2: unlink it before it dies (the rig's lists outlive it).
        if (v.linked())
            rig.gom.remove(v);
        rig.vehicle.reset();
        otherCarOwner.reset();
        rig.targets.playerTarget = nullptr;
    }
    return compared;
}
} // namespace og308

// ---- OG-329: Vehicle::enable 0x30bb65 (with the real Vehicle::init 0x30fedd) against the original execution
// (og329_oracle.py: LevelObject::enable, CreateBody, repair and the shadow vt+0x50 are endpoints there). Natively
// every callee runs: the call rows are checked by their effects (LevelObject::enable's +4 bits, CreateBody's
// PhysicAttributes / body, the host setVisible(shadow, true) row before repair's first row setAlpha(shadow)),
// the "= ..." rows word for word.
namespace og329 {
struct OracleRow {
    const char *section;
    const char *line;
};
const OracleRow enableOracle[] = {
#include "world_host_vehicle_enable_original.inc"
};
std::vector<std::string> rows(const std::string &section) {
    std::vector<std::string> out;
    for (const auto &row : enableOracle)
        if (section == row.section)
            out.emplace_back(row.line);
    if (out.empty())
        throw std::runtime_error("no OG-329 oracle section " + section);
    return out;
}

struct Case {
    const char *section;
    bool enabled, body, chase;
    std::uint32_t flags4;
    bool dirty;
    bool allwords = false; // the oracle's dirty=2 (OG-336: RetailVehicle::presetInitWordsForTest)
};
// The oracle's run_enable scenarios (dirty 0 / 1 / 2).
const Case cases[] = {
    {"enable enabled", true, true, true, 0x1000u, true},
    {"enable disabled body", false, true, false, 0x1000u, true},
    {"enable disabled chase", false, true, true, 0x1000u, true},
    {"enable disabled nobody", false, false, true, 0x1000u, true},
    {"enable disabled flags", false, true, false, 0x404u, true},
    {"enable enabled flags", true, true, false, 0x400u, false},
    {"enable enabled allwords", true, true, false, 0x1000u, true, true},
    {"enable disabled allwords", false, true, false, 0x1000u, true, true},
};

std::string repr(float value) { return og308::repr(value); }

std::size_t run() {
    std::size_t compared = 0;
    const OriginalScenario &s = originalScenarios[0];
    constexpr std::uint32_t shadow = 1; // nodeId(RetailVehicleNode::shadow)
    for (const auto &c : cases) {
        Rig rig;
        rig.host.loadBoundaries = false;
        rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
        auto &record = rig.metatypes.records[s.metatype];
        record.type = 3;
        record.name = s.name;
        record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
        rig.factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                       {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
        rig.host.nodes = ~0u; // every host node present (repair reaches the shadow, scene and repair nodes)
        rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host);
        RetailVehicle &v = *rig.vehicle;
        auto definition = definitionOf(s);
        if (!c.body) // Vehicle::Load's CreateBody runs only for a +4 bit 0 record
            definition.objectFields[0] &= ~1u;
        v.load(definition, 3, rig.factory);
        DamageMorph morph;
        v.bindDamageMorph(morph.morph);
        require((v.body() != nullptr) == c.body, "OG-329: the loaded Vehicle's body");
        v.storeFlags4(c.flags4 | (c.enabled ? 1u : 0u));
        if (c.dirty) {
            // The oracle's dirty=1 words: +504, +511 (stopDrag bit 0), +976, +776, +784, +792, +924.
            v.setHasBeenStolen();
            RetailVehicleControls controls;
            controls.speed = 12.5f;
            controls.aiSpeed = 30.0f;
            controls.stopDrag = true;
            v.applyControls(controls);
            v.contactState().sensorContactCount = 3;
            v.contactState().turnSoundPlaying = true;
            v.contactState().rocketContactWord924 = 77;
        }
        if (c.allwords) // dirty=2: +505, +506..+509, +510, +793 = 1 and +780 = 7.0f
            v.presetInitWordsForTest(true, {true, true, true, true}, 1, true, 7.0f);
        v.aiFlags() = (c.chase ? 0x10000000u : 0u) | 0x00810010u;
        rig.log.clear();
        static_cast<RetailLevelObject &>(v).enable(); // OG-336: the vt+0x74 slot
        std::string result[2];
        std::vector<std::string> calls;
        for (const auto &line : rows(c.section)) {
            if (line.rfind("= +4 ", 0) == 0)
                result[0] = line.substr(2);
            else if (line.rfind("= ", 0) == 0)
                result[1] = line.substr(2);
            else
                calls.push_back(line);
        }
        // Call rows: LevelObject::enable (+4 on entry), [CreateBody], [shadow setVisible 1], repair (+4 / +344).
        char entry[64];
        std::snprintf(entry, sizeof entry, "LevelObject::enable +4=%#x", c.flags4 | (c.enabled ? 1u : 0u));
        std::vector<std::string> expected{entry};
        if (!c.enabled && !c.body)
            expected.push_back("Vehicle::CreateBody");
        if (!c.enabled)
            expected.push_back("shadow vt+0x50 setVisible 1");
        char repairRow[64];
        std::snprintf(repairRow, sizeof repairRow, "Vehicle::repair +4=%#x +344=%#x", v.flags(), v.aiFlags());
        expected.push_back(repairRow); // repair writes neither +4 nor +344: the words on entry are the final ones
        require(calls == expected, std::string("OG-329 call rows: ") + c.section);
        // setVisible(shadow, true) only when the Vehicle was disabled, before repair's first host row
        // (Vehicle::repair 0x30b9a5: +672 present, setAlpha(shadow, 255, 0)).
        const std::uint32_t visible[] = {21u, shadow, 1u}, alpha[] = {24u, shadow, 255u, 0u};
        const auto shown = std::search(rig.log.begin(), rig.log.end(), std::begin(visible), std::end(visible));
        const auto repaired = std::search(rig.log.begin(), rig.log.end(), std::begin(alpha), std::end(alpha));
        require(repaired != rig.log.end() && (c.enabled ? shown == rig.log.end() : shown < repaired),
                std::string("OG-329 setVisible(shadow) / repair order: ") + c.section);
        const auto contacts = v.wheelContacts();
        const auto st = v.state();
        char native0[200], native1[200];
        std::snprintf(native0, sizeof native0,
                      "+4 %#x +344 %#x +504 %d +505 %d +506 %d %d %d %d +510 %d +511 %d +632 %s", v.flags(),
                      v.aiFlags(), int(v.hasBeenStolen()), int(v.airborne()), int(contacts[0]), int(contacts[1]),
                      int(contacts[2]), int(contacts[3]), int(st.airborneSound), int(v.stopFlags()),
                      !v.body() ? "none" : c.body ? "body" : "created");
        std::snprintf(native1, sizeof native1, "+784 %d +792 %d +793 %d +924 %d +976 %s +776 %s +780 %s",
                      v.contactState().sensorContactCount, int(v.contactState().turnSoundPlaying),
                      int(st.skidSoundPlaying), v.contactState().rocketContactWord924, repr(st.speed).c_str(),
                      repr(v.aiSpeed()).c_str(), repr(v.unknown780()).c_str());
        require(native0 == result[0], std::string("OG-329 result: ") + c.section + ": " + native0 + " / " + result[0]);
        require(native1 == result[1], std::string("OG-329 result: ") + c.section + ": " + native1 + " / " + result[1]);
        require(c.body || rig.host.attributes == v.physicAttributesObject(),
                "OG-329: Vehicle::init's CreateBody made the PhysicAttributes");
        compared += calls.size() + 2;
        // LevelObject::enable linked the Vehicle into list 0: unlink it before it dies (the rig's lists outlive it).
        if (v.linked())
            rig.gom.remove(v);
        rig.vehicle.reset();
    }
    // The "allwords" scenarios (compared natively above): Vehicle::init clears +506..+509 and +793 and leaves
    // +505 / +510 / +780; an enabled Vehicle keeps all of them.
    require(rows("enable disabled allwords")[3] ==
                "= +4 0x1007 +344 0x810010 +504 0 +505 1 +506 0 0 0 0 +510 1 +511 0 +632 body" &&
                rows("enable disabled allwords")[4] ==
                    "= +784 0 +792 0 +793 0 +924 0 +976 0.0 +776 0.0 +780 7.0" &&
                rows("enable enabled allwords")[2] ==
                    "= +4 0x1001 +344 0x810010 +504 0 +505 1 +506 1 1 1 1 +510 1 +511 1 +632 body",
            "OG-329: Vehicle::init's clear set (oracle allwords rows)");
    return compared;
}
} // namespace og329

// OG-336: the vt+0x78 slot of a Vehicle created without a RetailVehicleDisableHost (no
// RetailCanonicalCreatorOwners::vehicleDisable) throws, enabled or not: no RetailLevelObject::disable fallback.
void og336UnboundDisable() {
    for (const std::uint32_t flags4 : {0u, 1u}) {
        Rig rig;
        rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host);
        rig.vehicle->storeFlags4(flags4);
        rig.vehicle->aiFlags() = 0x02010010u;
        rejects([&] { static_cast<RetailLevelObject &>(*rig.vehicle).disable(); },
                "OG-336: Vehicle vt+0x78 without a bound RetailVehicleDisableHost");
        require(rig.vehicle->flags() == flags4 && rig.vehicle->aiFlags() == 0x02010010u && !rig.vehicle->linked(),
                "OG-336: the unbound vt+0x78 stops before any Vehicle::disable / LevelObject::disable store");
        rig.vehicle.reset();
    }
}

// ---- OG-613: Vehicle::cleanTargets 0x30a491's shared per-object bodies (retailVehicleCleanCharacterTargets /
// retailVehicleCleanVehicleTarget) over a Character that is no native RetailCharacter (a renderer's NPC words): the
// row order (+0x104, +0xc4, vt+0xbc), each store only for the despawned Vehicle, every test made.
std::size_t og613() {
    struct Words final : RetailVehicleCleanTargetsCharacter, RetailCharacterLastHitVehicle {
        const RetailVehicle *target = nullptr;
        RetailPhysicsOwnerState *lastHit = nullptr;
        RetailVehicle *seat = nullptr;
        std::vector<std::string> log;
        bool targets(const RetailVehicle &v) override {
            log.push_back("+0x104");
            return target == &v;
        }
        void setTargetNull() override {
            log.push_back("SetTarget(NULL)");
            target = nullptr;
        }
        RetailCharacterLastHitVehicle &lastHitVehicle() override { return *this; }
        RetailPhysicsOwnerState *lastHitVehicleIdentity() override {
            log.push_back("+0xc4");
            return lastHit;
        }
        void clearLastHitVehicle() override {
            log.push_back("+0xc4 = NULL");
            lastHit = nullptr;
        }
        RetailVehicle *vehicle() override {
            log.push_back("getVehicle");
            return seat;
        }
        void setVehicleNull() override {
            log.push_back("setVehicle(NULL)");
            seat = nullptr;
        }
    };
    Rig rig;
    RetailVehicle gone(rig.level, rig.physics.world, rig.host), other(rig.level, rig.physics.world, rig.host);
    std::size_t checks = 0;
    {
        Words npc;
        npc.target = &gone;
        npc.lastHit = &gone.ownerIdentity();
        npc.seat = &gone;
        retailVehicleCleanCharacterTargets(gone, npc);
        require(npc.log == std::vector<std::string>{"+0x104", "SetTarget(NULL)", "+0xc4", "+0xc4 = NULL", "getVehicle",
                                                    "setVehicle(NULL)"},
                "OG-613 cleanTargets category 5: +0x104 / +0xc4 / vt+0xbc rows in the original order");
        require(!npc.target && !npc.lastHit && !npc.seat, "OG-613 cleanTargets category 5: every word naming it cleared");
        ++checks;
    }
    {
        Words npc; // a fight NPC whose target, last hit and seat are another car: only read
        npc.target = &other;
        npc.lastHit = &other.ownerIdentity();
        npc.seat = &other;
        retailVehicleCleanCharacterTargets(gone, npc);
        require(npc.log == std::vector<std::string>{"+0x104", "+0xc4", "getVehicle"},
                "OG-613 cleanTargets category 5: another car's words are read, never stored");
        require(npc.target == &other && npc.lastHit == &other.ownerIdentity() && npc.seat == &other,
                "OG-613 cleanTargets category 5: another car's words stay");
        ++checks;
    }
    other.setAiTarget(&gone);
    retailVehicleCleanVehicleTarget(other, other);
    require(other.aiTarget() == &gone, "OG-613 cleanTargets category 3: +0x8c of another Vehicle stays");
    retailVehicleCleanVehicleTarget(gone, other);
    require(!other.aiTarget(), "OG-613 cleanTargets category 3: +0x8c == this cleared");
    checks += 2;
    return checks;
}

// ---- OG-726: _processAIFlags 0x312081 of a police car that sees its target for the first time, while event 18 calls the
// pursuit off (Vehicle::clearOnAlert, as CopVehicleController::onEvent 0x341a72 does on EvWantedEscaped). The original reads the
// NULL target (port/build/reviews/OG-720/review/arm/og726_oracle.py); the port ends the sighting there. Without that the car
// starts the siren, takes the target's place and raises 24 when it stands near a slow target.
std::size_t og726() {
    struct PursuitHost final : Host {
        using Host::Host;
        bool callOff = false;
        std::vector<std::int32_t> events;
        void raiseVehicleEvent(RetailVehicle &v, std::int32_t type) override {
            events.push_back(type);
            if (type == 18 && callOff)
                v.clearOnAlert();
        }
    };
    const OriginalScenario &s = originalScenarios[0];
    std::size_t checks = 0;
    for (const std::uint32_t side : {0u, 0x100000u, 0x200000u})
        for (const bool callOff : {false, true}) {
            Rig rig;
            PursuitHost host{rig.terrain, rig.log};
            host.loadBoundaries = false;
            host.nodes = ~0u;
            host.visible = 1;
            host.targetSpeed = 0.0f;
            host.callOff = callOff;
            rig.physics.contacts.host = &host;
            rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
            auto &record = rig.metatypes.records[s.metatype];
            record.type = 3;
            record.name = s.name;
            record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
            rig.factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                           {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
            rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, host);
            RetailVehicle &v = *rig.vehicle;
            auto definition = definitionOf(s);
            definition.vehicleWords[0] = 3; // +240: a police car
            v.load(definition, 3, rig.factory);
            const std::string name = std::string("OG-726: ") + (callOff ? "called off" : "goes on") + ", side " + std::to_string(side);
            require(v.kind240() == 3, name + ": a police car");
            v.driveToLocation({5000.0f, 0.0f, 0.0f}, false);
            v.setAiTarget(&v); // a target with a scene at distance 0
            v.aiFlags() = 0x800u | 0x400u | 0x1000u | 0x2000u | side;
            const auto before = v.aiState().destination;
            v.processAIFlags();
            const bool siren = (v.aiFlags() & 0x08000000u) != 0;
            const auto after = v.aiState().destination;
            if (callOff) {
                require(host.events == std::vector<std::int32_t>{18, 19}, name + ": only the sighting and its end are raised");
                require(!v.aiTarget() && !siren && (v.aiFlags() & 0x47000u) == 0 && after == before,
                        name + ": no target, no siren, and the car keeps its destination");
            } else {
                require(host.events.size() >= 2 && host.events[0] == 18 && host.events[1] == 24, name + ": 18, then 24");
                require(v.aiTarget() == &v && siren && (v.aiFlags() & 0x44000u) == 0x44000u && after != before,
                        name + ": the pursuit starts");
            }
            checks += 2;
            rig.vehicle.reset();
        }
    return checks;
}

// ---- OG-339: Vehicle::OnSpawn 0x30bbbd / Vehicle::OnDespawn 0x310e75 against the original execution
// (og339_oracle.py: LevelObject::OnSpawn / OnDespawn and Character::SetTarget run, every other callee is an
// endpoint there). Natively every callee runs: the RetailVehicleDisableHost rows are compared in the oracle's
// words, the host setVisible / resetLights order and the scene by their effects, the "= ..." rows word for word.
namespace og339 {
struct OracleRow {
    const char *section;
    const char *line;
};
const OracleRow spawnOracle[] = {
#include "world_host_vehicle_spawn_original.inc"
};
std::vector<std::string> rows(const std::string &section) {
    std::vector<std::string> out;
    for (const auto &row : spawnOracle)
        if (section == row.section)
            out.emplace_back(row.line);
    if (out.empty())
        throw std::runtime_error("no OG-339 oracle section " + section);
    return out;
}
std::string result(const std::string &section) {
    for (const auto &line : rows(section))
        if (line.rfind("= ", 0) == 0)
            return line.substr(2);
    throw std::runtime_error("no OG-339 result row in " + section);
}
constexpr std::uint32_t shadow = 1; // nodeId(RetailVehicleNode::shadow)

// The OnSpawn "= ..." row of a native Vehicle; `grabbed` names the scene OnSpawn grabbed.
std::string spawnResult(RetailVehicle &v, bool grabbed) {
    char text[128];
    std::snprintf(text, sizeof text, "+4 %#x +344 %#x +504 %d +0x10 %s", v.flags(), v.aiFlags(),
                  int(v.hasBeenStolen()), !v.sceneNode() ? "none" : grabbed ? "grabbed" : "scene");
    return text;
}
// setVisible(shadow, true) precedes _resetLights (host code 37), both once.
void spawnOrder(const Log &log, const char *section) {
    const std::uint32_t visible[] = {21u, shadow, 1u};
    const auto shown = std::search(log.begin(), log.end(), std::begin(visible), std::end(visible));
    const auto lights = std::find(shown == log.end() ? log.end() : shown + 3, log.end(), 37u);
    require(shown != log.end() && lights != log.end(), std::string("OG-339 shadow setVisible / _resetLights: ") + section);
}

// The OnDespawn rows the RetailVehicleDisableHost records (og308::hostRow, without Vehicle::GetPlayer / stopSiren).
std::vector<std::string> hostRows(const std::string &section) {
    std::vector<std::string> out;
    for (const auto &line : rows(section))
        if (line.rfind("= ", 0) != 0 && og308::hostRow(line) && line != "PlayerTest vt+0x1c getVehicle")
            out.push_back(line);
    return out;
}

std::size_t unpooled() {
    std::size_t compared = 0;
    const OriginalScenario &s = originalScenarios[0];
    struct Case {
        const char *section;
        bool spawn, drives, words;
    };
    const Case cases[] = {
        {"onspawn unpooled scene", true, false, false},
        {"ondespawn unpooled", false, false, false},
        {"ondespawn unpooled all", false, true, true},
    };
    for (const auto &c : cases) {
        Rig rig;
        rig.host.loadBoundaries = false;
        rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
        auto &record = rig.metatypes.records[s.metatype];
        record.type = 3;
        record.name = s.name;
        record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
        rig.factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                       {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
        rig.host.nodes = ~0u;
        rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host);
        RetailVehicle &v = *rig.vehicle;
        auto playerObject = std::make_shared<RetailLevelObject>(rig.level);
        auto other = std::make_shared<RetailLevelObject>(rig.level);
        rig.host.playerIdentity = playerObject.get();
        RetailCharacterTarget playerTarget(*playerObject);
        rig.targets.playerTarget = &playerTarget;
        v.load(definitionOf(s), 3, rig.factory);
        DamageMorph morph;
        v.bindDamageMorph(morph.morph);
        require(v.enabled() && v.body() && v.sceneNode() && rig.tables.poolId[v.cachedMetatype()] == RetailLevelObjectTables::noPool,
                "OG-339: the loaded unpooled Vehicle is enabled with its scene and bodies");
        rig.log.clear();
        if (c.spawn) {
            v.storeFlags4(0x1001u);
            v.aiFlags() = 0x00000002u;
            v.setHasBeenStolen();
            v.sceneNode()->root().setVisible(false);
            v.onSpawn();
            require(spawnResult(v, false) == result(c.section),
                    std::string("OG-339 result: ") + c.section + ": " + spawnResult(v, false));
            spawnOrder(rig.log, c.section);
            require(v.sceneNode()->root().locallyVisible(), "OG-339: OnSpawn's sceneNode vt+0x50 setVisible(true)");
            compared += rows(c.section).size();
        } else {
            v.storeFlags4(c.drives ? 0x0882u : 0x1883u);
            v.aiFlags() = c.drives ? 0u : 0x02010012u;
            v.setAiTarget(other.get());
            auto otherCarOwner = std::make_unique<RetailVehicle>(rig.level, rig.physics.world, rig.host);
            rig.host.playerCar = c.drives ? &v : otherCarOwner.get();
            RetailPhysicsOwnerState otherHit{3, 0, 0, 0};
            rig.host.playerHit = c.words ? &v.ownerIdentity() : &otherHit;
            playerTarget.setRaw(c.words ? std::shared_ptr<RetailTargetEntity>(rig.vehicle)
                                        : std::shared_ptr<RetailTargetEntity>(other));
            rig.host.moveTarget = c.words ? &v : otherCarOwner.get();
            rig.host.nearVehicle = c.words ? static_cast<const RetailLevelObject *>(&v) : otherCarOwner.get();
            og308::Recorder d;
            d.targets = &rig.targets;
            d.self = &v;
            bool raised = false;
            rig.host.onDeactivated = [&](RetailVehicle &vehicle) {
                // 0x310f18: after clean / cleanTargets / +0x8c and the PlayerTest rows, before +344 = 0x800000 and
                // the scene hide (Vehicle::clean raises it first, with a body).
                if (!v.body())
                    raised = &vehicle == &v && !v.aiTarget() && v.aiFlags() != 0x800000u &&
                             v.sceneNode()->root().locallyVisible();
            };
            v.sceneNode()->root().setVisible(true);
            v.despawnVehicle(d);
            require(d.log == hostRows(c.section), std::string("OG-339 host rows: ") + c.section);
            const auto st = v.state();
            auto word = [&](bool cleared, bool named) { return cleared ? "NULL" : named ? "this" : "other"; };
            const std::string target =
                !playerTarget.knownNull() ? (playerTarget.refersTo(v) ? "this" : "other") : "NULL";
            char native[256];
            std::snprintf(native, sizeof native,
                          "+4 %#x +344 %#x +960 %d +0x8c %s player +0xc8 %s +0x108 %s +0x170 %s +0x138 %s", v.flags(),
                          v.aiFlags(), st.fadeTimer, v.aiTarget() ? "?" : "0x0",
                          word(rig.host.playerHit == nullptr, rig.host.playerHit == &v.ownerIdentity()), target.c_str(),
                          word(d.moveTargetCleared, c.words), word(d.nearVehicleCleared, c.words));
            require(native == result(c.section), std::string("OG-339 result: ") + c.section + ": " + native);
            require(raised && !v.body() && !v.sceneNode()->root().locallyVisible(),
                    std::string("OG-339 clean / EvVehicleDeactivated / setVisible(false): ") + c.section);
            compared += rows(c.section).size();
            otherCarOwner.reset();
        }
        if (v.linked())
            rig.gom.remove(v);
        rig.vehicle.reset();
        rig.targets.playerTarget = nullptr;
    }
    // The hostless vt+0x1c slot throws (no LevelObject::OnDespawn fallback).
    {
        Rig rig;
        RetailVehicle detached(rig.level, rig.physics.world, rig.host);
        rejects([&] { detached.onDespawn(); }, "OG-339: Vehicle::OnDespawn without a RetailVehicleDisableHost");
    }
    return compared;
}

// The pooled Vehicle of the OG-161 grab rig: OnSpawn grabs the pool scene (vt+0x00), runs Vehicle::init's
// CreateBody on it; OnDespawn returns it (vt+0x04 dropSceneNode).
std::size_t pooled() {
    grab::GrabRig rig;
    const OriginalScenario &s = originalScenarios[0];
    constexpr std::int32_t car = 7;
    rig.metatypes.records.resize(car + 1);
    rig.metatypes.records[car].type = 3;
    rig.metatypes.records[car].name = "CarGrab";
    rig.metatypes.records[car].sourceNameLength = 7;
    auto definition = definitionOf(s);
    definition.name = "CarGrab";
    definition.model = grab::poolNames[0];
    definition.objectFields[0] = 0x202; // pooled, not enabled (no CreateBody)
    definition.poolSize = 2;
    definition.textFields[132] = "./door_left.bdae";
    definition.textFields[172] = "./door_right.bdae";
    rig.vehicles.push_back(std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host));
    auto &v = *rig.vehicles.back();
    v.load(definition, 3, rig.factory);
    v.warmUp();
    require(rig.tables.poolId[v.cachedMetatype()] != RetailLevelObjectTables::noPool && !v.sceneNode() && !v.body(),
            "OG-339: the pooled Vehicle starts without a scene or body");
    auto playerObject = std::make_shared<RetailLevelObject>(rig.level);
    rig.host.playerIdentity = playerObject.get();
    RetailCharacterTarget playerTarget(*playerObject);
    rig.targets.playerTarget = &playerTarget;
    std::size_t compared = 0;
    rig.host.nodes = ~0u; // every host node present (repair / clean reach the repair, shadow and scene nodes)
    // OnSpawn, "onspawn pooled noscene".
    v.storeFlags4(0x1000u);
    v.aiFlags() = 0x00010012u;
    v.setHasBeenStolen();
    rig.log.clear();
    v.onSpawn();
    require(spawnResult(v, true) == result("onspawn pooled noscene"),
            "OG-339 result: onspawn pooled noscene: " + spawnResult(v, true));
    require(v.body() && v.sceneNode()->root().locallyVisible(),
            "OG-339: OnSpawn's grab, Vehicle::init CreateBody and sceneNode setVisible(true)");
    {
        // OG-606: a pooled vehicle's +316 / +320 are grabSceneNode's pool words 3 / 4 (setupSceneNode's lookups of the
        // same UIDs); Vehicle::Load's non-pooled door statements never run on it.
        auto &root = v.sceneNode()->root();
        const auto *left = v.pooledScene().leftDoor, *right = v.pooledScene().rightDoor;
        require(left && right && left == root.findUid(retailVehicleDoorNodeUid(true)) &&
                    right == root.findUid(retailVehicleDoorNodeUid(false)),
                "OG-606: the grabbed +316 / +320 are the pool scene's door dummies");
        bool rejected = false;
        try {
            v.loadDoorNodes(*v.sceneNode());
        } catch (const std::logic_error &error) {
            rejected = std::string(error.what()).find("non-pooled block") != std::string::npos;
        }
        require(rejected && v.pooledScene().leftDoor == left && v.pooledScene().rightDoor == right,
                "OG-606: loadDoorNodes rejects a pooled vehicle and keeps its grabbed words");
    }
    spawnOrder(rig.log, "onspawn pooled noscene");
    compared += rows("onspawn pooled noscene").size();
    // OnSpawn again with the scene present ("onspawn pooled scene"): no second grab.
    const auto *scene = v.sceneNode();
    v.storeFlags4(0x1000u);
    v.aiFlags() = 0x00010012u;
    rig.log.clear();
    v.onSpawn();
    require(v.sceneNode() == scene && spawnResult(v, false) == result("onspawn pooled scene"),
            "OG-339 result: onspawn pooled scene: " + spawnResult(v, false));
    compared += rows("onspawn pooled scene").size();
    // OnDespawn, "ondespawn pooled": the pool takes the scene back.
    auto other = std::make_shared<RetailLevelObject>(rig.level);
    auto otherCarOwner = std::make_unique<RetailVehicle>(rig.level, rig.physics.world, rig.host);
    rig.host.playerCar = otherCarOwner.get();
    RetailPhysicsOwnerState otherHit{3, 0, 0, 0};
    rig.host.playerHit = &otherHit;
    playerTarget.setRaw(other);
    rig.host.moveTarget = otherCarOwner.get();
    rig.host.nearVehicle = otherCarOwner.get();
    v.storeFlags4(0x1883u);
    v.aiFlags() = 0x02010012u;
    v.setAiTarget(other.get());
    og308::Recorder d;
    d.targets = &rig.targets;
    d.self = &v;
    // The vt+0x1c slot over the host bound at creation (OG-336's bindDisableHost; GameObjectManager::despawn's
    // object.onDespawn() reaches it).
    v.bindDisableHost(d);
    static_cast<RetailLevelObject &>(v).onDespawn();
    require(d.log == hostRows("ondespawn pooled"), "OG-339 host rows: ondespawn pooled");
    char native[256];
    std::snprintf(native, sizeof native,
                  "+4 %#x +344 %#x +960 %d +0x8c %s player +0xc8 other +0x108 other +0x170 other +0x138 other",
                  v.flags(), v.aiFlags(), v.state().fadeTimer, v.aiTarget() ? "?" : "0x0");
    require(native == result("ondespawn pooled") && !v.sceneNode() && !v.body() && !d.moveTargetCleared &&
                !d.nearVehicleCleared && rig.host.playerHit == &otherHit && playerTarget.refersTo(*other),
            std::string("OG-339 result: ondespawn pooled: ") + native);
    compared += rows("ondespawn pooled").size();
    if (v.linked())
        rig.gom.remove(v);
    rig.targets.playerTarget = nullptr;
    return compared;
}

std::size_t run() { return unpooled() + pooled(); }
} // namespace og339

// ---- OG-360 / OG-370: the Vehicle body's Box2DUserInfo node read. Vehicle::CreateBody 0x30fdf8..0x30fe12
// stores +0 this and +4 the +324 skin node as it reads it then, so the live node read (the ContactFilter's
// getTransformedBoundingBox and LevelObject::CastRay 0x3179d5's detailed mesh test) is that node, not a later
// +324. OG-370: +324 / +676..+688 / +692 are the one pooledScene() words that bindSceneNodes writes.
namespace og360 {
RetailHeightPoint transform(const RetailSceneMatrix &m, const RetailHeightPoint &p) {
    return {p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12], p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13],
            p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14]};
}

std::size_t run() {
    const OriginalScenario &s = originalScenarios[0];
    Rig rig;
    rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
    auto &record = rig.metatypes.records[s.metatype];
    record.type = 3;
    record.name = s.name;
    record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
    rig.factory.source = carSource({{{-100, -200, -50}, {100, 200, 50}}}, {80, 120, 0}, {80, -120, 0});
    rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host);
    RetailVehicle &v = *rig.vehicle;
    rig.host.nodes = 1u << nodeId(Node::shadow);
    rig.physics.contacts.vehicleOwner = &v;
    v.load(definitionOf(s), 3, rig.factory);
    std::size_t rows = 0;
    // OG-370: the Load scene block's UID lookups land in the one +324 / +676..+688 / +692 words.
    auto &root = v.sceneNode()->root();
    const auto &p = v.pooledScene();
    require(p.skin == root.findUid("car_body-mesh-morpher-skin") && p.exterior == root.findUid("car_body-node") &&
                p.wheels[0] == root.findUid("wheel_front_left-node") &&
                p.wheels[3] == root.findUid("wheel_back_right-node"),
            "OG-370: Load binds +324 / +676..+688 / +692 as pooledScene() skin / wheels / exterior");
    ++rows;
    require(v.body() != nullptr, "OG-360: Load ran CreateBody");
    auto *data = static_cast<RetailPhysicsBodyData *>(v.body()->GetUserData());
    require(data && data->liveNode, "OG-360: the body carries its Box2DUserInfo node read");
    auto *skin = p.skin;
    root.updateAbsolutePosition(true);
    // carSource's 'daem' skin mesh is the triangle (0,0,0) (1,0,0) (0,1,0): a vertical ray through
    // (0.25, 0.25) hits it, one through (0.75, 0.75) misses; both in the node's space.
    const auto &m = skin->absolute();
    const auto ray = [&](float x, float y) {
        return std::array<RetailHeightPoint, 2>{transform(m, {x, y, 10}), transform(m, {x, y, -10})};
    };
    const auto hit = ray(0.25f, 0.25f), miss = ray(0.75f, 0.75f);
    require(data->liveNode->castRayDetailedMesh(hit[0], hit[1]) && retailActorNodeCastRayMesh(*skin, hit[0], hit[1]),
            "OG-360: CastRay detailed through the Vehicle body hits its skin mesh");
    require(!data->liveNode->castRayDetailedMesh(miss[0], miss[1]) &&
                !retailActorNodeCastRayMesh(*skin, miss[0], miss[1]),
            "OG-360: CastRay detailed through the Vehicle body misses beside its skin mesh");
    rows += 2;
    // The node read is the CreateBody-time +324 (Box2DUserInfo +4): a later +324 write does not move it.
    const auto box = data->liveNode->transformedBoundingBoxCm();
    const auto wheels = p.wheels;
    auto *exterior = p.exterior;
    v.bindSceneNodes(nullptr, wheels, exterior);
    require(v.pooledScene().skin == nullptr, "OG-370: bindSceneNodes writes the one +324 word");
    require(data->liveNode->castRayDetailedMesh(hit[0], hit[1]), "OG-360: the captured +4 node after +324 = NULL");
    const auto after = data->liveNode->transformedBoundingBoxCm();
    require(after.lowerCm == box.lowerCm && after.upperCm == box.upperCm,
            "OG-360: the ContactFilter node read stays the captured +4 node");
    v.bindSceneNodes(skin, wheels, exterior);
    rows += 2;
    return rows;
}
} // namespace og360

// ---- OG-606: Vehicle::Load 0x3101d6..0x3101f8, the +316 / +320 door words (RetailVehicle::loadDoorNodes, which
// loadUnpooledScene runs in place). getSceneNodeFromUID(this +16, 0x41f5c0 "dummy_door_front_left-node") is stored at
// +316 (0x3101e8), then (0x41f5dc "dummy_door_front_right-node") at +320 (0x3101f8); a missing dummy stores NULL. The
// strings are the ones Vehicle::setupSceneNode 0x309b28 / 0x309b36 reads (the same GOT-relative words), whose pool
// words 3 / 4 grabSceneNode copies into the same +316 / +320 (the grab oracle's vehicleState).
namespace og606 {
template <class F> void rejectsWith(F action, const char *text, const std::string &message) {
    try {
        action();
    } catch (const std::logic_error &error) {
        require(std::string(error.what()).find(text) != std::string::npos, message + ": " + error.what());
        return;
    }
    throw std::runtime_error("OG-606: did not reject: " + message);
}

// carSource with the door dummies the retail car models carry (left at -95 cm, right at +95 cm on x).
std::shared_ptr<const RetailActorSceneSource> doorSource(const OriginalScenario &s, bool left, bool right) {
    auto result = std::make_shared<RetailActorSceneSource>(
        *carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}}, {s.front[0], s.front[1], s.front[2]},
                   {s.rear[0], s.rear[1], s.rear[2]}));
    auto &m = result->model;
    const auto door = [&](bool side) {
        CityNode n{};
        n.name = retailVehicleDoorNodeUid(side);
        n.parent = 0;
        n.translation = {side ? -95.f : 95.f, 40.f, 60.f};
        n.rotation = {0, 0, 0, 1};
        n.scale = {1, 1, 1};
        m.nodes.push_back(n);
    };
    if (left)
        door(true);
    if (right)
        door(false);
    m.visualScenes = {{"visual", "visual", 0, m.nodes.size()}};
    return result;
}

std::size_t run() {
    const OriginalScenario &s = originalScenarios[0];
    std::size_t rows = 0;
    require(std::string(retailVehicleDoorNodeUid(true)) == "dummy_door_front_left-node" &&
                std::string(retailVehicleDoorNodeUid(false)) == "dummy_door_front_right-node",
            "OG-606: the +316 / +320 UIDs are 0x41f5c0 / 0x41f5dc");
    ++rows;
    for (const auto doors : {std::pair{true, true}, std::pair{true, false}, std::pair{false, true}}) {
        Rig rig;
        rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
        auto &record = rig.metatypes.records[s.metatype];
        record.type = 3;
        record.name = s.name;
        record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
        rig.factory.source = doorSource(s, doors.first, doors.second);
        rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host);
        RetailVehicle &v = *rig.vehicle;
        rig.host.nodes = 1u << nodeId(Node::shadow);
        rig.physics.contacts.vehicleOwner = &v;
        v.load(definitionOf(s), 3, rig.factory);
        // The test host's loadScene stands in for loadUnpooledScene with bindSceneNodes only: no door word yet.
        require(!v.pooledScene().leftDoor && !v.pooledScene().rightDoor,
                "OG-606: the bindSceneNodes stand-in stores no +316 / +320");
        auto &scene = *v.sceneNode();
        auto &root = scene.root();
        v.loadDoorNodes(scene);
        const auto *left = v.pooledScene().leftDoor, *right = v.pooledScene().rightDoor;
        require(left == root.findUid("dummy_door_front_left-node") && right == root.findUid("dummy_door_front_right-node"),
                "OG-606: +316 / +320 are the left / right door dummies of the vehicle's scene");
        require((left != nullptr) == doors.first && (right != nullptr) == doors.second,
                "OG-606: a missing door dummy stores NULL (getSceneNodeFromUID's result)");
        if (left)
            require(left->position()[0] == -95.f, "OG-606: +316 is the left (-95 cm) dummy");
        if (right)
            require(right->position()[0] == 95.f, "OG-606: +320 is the right (+95 cm) dummy");
        // isDoorClear reads the same words (0x30a768 +316 / 0x30a896 +320).
        for (const bool side : {true, false})
            if (!(side ? left : right))
                rejectsWith([&] { (void)v.isDoorClear(side, nullptr); }, side ? "+316" : "+320",
                            "OG-606: isDoorClear on a NULL door word");
        rows += 4;
        // r0 = [this, #0x10]: only the vehicle's own scene.
        RetailActorScene foreign(doorSource(s, true, true));
        rejectsWith([&] { v.loadDoorNodes(foreign); }, "own scene (+16)", "OG-606: loadDoorNodes on a foreign scene");
        require(v.pooledScene().leftDoor == left && v.pooledScene().rightDoor == right,
                "OG-606: a rejected foreign scene stores nothing");
        rows += 2;
    }
    return rows;
}
} // namespace og606

void og252() {
    const OriginalScenario &s = originalScenarios[0];
    // The door animators outlive the Vehicle (its scene root / pool retains them), also on a failing row.
    auto leftAnimator = RetailColladaAnimator::create(doorLibrary());
    auto rightAnimator = RetailColladaAnimator::create(doorLibrary());
    Rig rig;
    rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
    rig.metatypes.records[s.metatype].type = 3;
    rig.metatypes.records[s.metatype].name = s.name;
    rig.metatypes.records[s.metatype].sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
    rig.factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                   {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
    rig.host.nodes = 1u << nodeId(Node::shadow);
    rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host);
    RetailVehicle &v = *rig.vehicle;

    // Vehicle(int) 0x30a955 leaves +284 unwritten (no store of 0x8e << 1); isLowVehicle's strcmp
    // 0x308f04 reads it. The door words: 0x30adca / 0x30adce +1002 / +1003 = 1, 0x30add4..0x30addc
    // +1004..+1006 = 0, 0x30ad42 +904 = 0, 0x30ad9a +964 = 999999.
    require(!v.enterAnim() && !v.exitAnim() && !v.closeDoorAnim(), "Vehicle(int) leaves +284 / +288 / +292 unwritten");
    rejects([&] { (void)v.isLowVehicle(); }, "isLowVehicle before Load rejects");
    rejects([&] { (void)v.getSeatedAnimation(); }, "getSeatedAnimation before Load rejects");
    require(v.isDoorClosed(true) && v.isDoorClosed(false) && !v.isDoorOpened(true) && !v.isDoorOpened(false) &&
                !v.doorInTransition(true) && !v.doorInTransition(false) && v.doorSoundSuppression() == 0 &&
                v.animationClipIndex() == 999999 && !v.state().immobilized,
            "Vehicle(int) door words");
    rejects([&] { v.openDoor(true); }, "openDoor with a NULL +760 rejects");

    // Load 0x310072..0x310088: +284 = car +0x6c (108), +288 = car +0x74 (116), +292 = car +0x54 (84).
    CityVehicleDefinition d = definitionOf(s);
    d.objectFields[0] |= 1; // enabled: Load runs CreateBody
    d.textFields[108] = "car_enter_car_low";
    d.textFields[116] = "car_exit_car_low";
    d.textFields[84] = "car_close_door_low";
    d.vehicleWords[(120 - 72) / 4] = 0x18000; // doorAnimationScale (+312 = car +0x78) 1.5
    v.load(d, 3, rig.factory);
    require(v.enterAnim() == std::optional<std::string>("car_enter_car_low") &&
                v.exitAnim() == std::optional<std::string>("car_exit_car_low") &&
                v.closeDoorAnim() == std::optional<std::string>("car_close_door_low"),
            "Load stores enterAnim / exitAnim / closeDoorAnim");
    // isLowVehicle 0x308ef1: strcmp("car_enter_car_low" (GOT 0x4b0048 + 0xfff6deb0), +284) == 0.
    require(v.isLowVehicle() && v.getSeatedAnimation() == 25, "low: getSeatedAnimation 0x308f28 movs #0x19");
    {
        auto orphanDoor = RetailColladaAnimator::create(doorLibrary()); // outlives the Vehicle (a pool scene)
        Rig other;
        other.metatypes.records = rig.metatypes.records;
        other.factory.source = rig.factory.source;
        other.host.nodes = rig.host.nodes;
        other.vehicle = std::make_shared<RetailVehicle>(other.level, other.physics.world, other.host);
        auto hi = d;
        hi.textFields[108] = "car_enter_car_hi";
        other.vehicle->load(hi, 3, other.factory);
        require(!other.vehicle->isLowVehicle() && other.vehicle->getSeatedAnimation() == 24,
                "hi: getSeatedAnimation 0x308f2e movs #0x18");
        // Review: a Vehicle destroyed mid door clip unhooks its door timeline callbacks, so the
        // surviving (pooled) timeline completing later does not reach the freed Vehicle.
        other.vehicle->bindDoorAnimators(orphanDoor.get(), orphanDoor.get());
        other.vehicle->closeDoor(true);
        other.vehicle.reset();
        auto &orphan = *orphanDoor->timeline();
        orphan.update(0);
        orphan.update(1000);
        require(orphan.currentClipIndex() == 1, "the orphaned door timeline completes without a Vehicle callback");
    }
    require(v.body() && v.frontWheelBody() && v.rearWheelBody(), "the enabled Load creates the three bodies");

    // immobilize 0x30a231: SetMassFromShapes then SetMass({0}) on +632, +636 / +640 the same,
    // 0x30a292 strb +1006 = 1, vt+0x70 Stop.
    const float bodyMass = v.body()->GetMass(), bodyInertia = v.body()->GetInertia();
    const float wheelMass = v.frontWheelBody()->GetMass(), wheelInertia = v.frontWheelBody()->GetInertia();
    require(bodyMass == static_cast<float>(v.tuning().mass) / 3.0f && wheelMass == bodyMass,
            "CreateBody / CreateWheels mass +168 / 3");
    rig.log.clear();
    v.immobilize();
    require(v.state().immobilized && v.body()->GetMass() == 0.0f && v.frontWheelBody()->GetMass() == 0.0f &&
                v.rearWheelBody()->GetMass() == 0.0f && rig.log.size() >= 1 && rig.log[0] == 61,
            "immobilize: areBlockingCommandsSkipped, zero masses, +1006 = 1");
    // mobilize 0x30a3e5: {float(+168) / 3.0f (literal 0x40400000), GetLocalCenter (+0x1c / +0x20),
    // GetInertia (+0x7c)} for +632; the +636 record for +636 and +640; 0x30a474 +1006 = 0; Stop.
    rig.log.clear();
    v.mobilize();
    require(!v.state().immobilized && v.body()->GetMass() == bodyMass && v.body()->GetInertia() == bodyInertia &&
                v.frontWheelBody()->GetMass() == wheelMass && v.frontWheelBody()->GetInertia() == wheelInertia &&
                v.rearWheelBody()->GetMass() == wheelMass && rig.log.size() >= 1 && rig.log[0] == 61,
            "mobilize restores the CreateBody masses, +1006 = 0");
    // The skipped path (0x30a244 / 0x30a3fc bne): no mass or +1006 change, Stop still runs.
    rig.host.skipBlocking = true;
    v.immobilize();
    require(!v.state().immobilized && v.body()->GetMass() == bodyMass, "skipped immobilize changes nothing");
    rig.host.skipBlocking = false;

    // NPC::UpdateCarPosIfUnderWheel 0x2fe824: +656 + 4 * wheel.
    v.setWheelGroundHeight(2, -3.25f);
    require(v.groundHeights()[2] == -3.25f, "the +656 + 4 * wheel store");
    bool outOfRange = false;
    try {
        v.setWheelGroundHeight(4, 0.0f);
    } catch (const std::out_of_range &) {
        outOfRange = true;
    }
    require(outOfRange, "wheel 4 is beyond the four wheels");

    // ---- Doors over genuine CSceneNodeAnimator constructions (constructAnimator's DefaultFactory).
    auto &leftTimeline = *leftAnimator->timeline();
    auto &rightTimeline = *rightAnimator->timeline();
    v.bindDoorAnimators(leftAnimator.get(), rightAnimator.get());
    std::int32_t clock = 0;
    const auto finish = [&](RetailTimeline &timeline) { // run the selected clip past its end
        timeline.update(clock);
        clock += 1000;
        timeline.update(clock);
    };
    // openDoor 0x313a7d (left): 0x313a90 +1002 = 0; toggleInterior(1), enableSkinning(1),
    // enableBackfaceCulling(0); setDoorAnim("car_open_door" GOT + 0xfff6dea0); playEx(0x7a = 122, ...).
    rig.log.clear();
    v.openDoor(true);
    require(v.isDoorOpened(true) && !v.isDoorClosed(true) && v.isDoorClosed(false), "openDoor: +1002 = 0");
    require(rig.log == Log{33u, 1u, 32u, 1u, 34u, 0u, 41u, 122u, 0u, 1u}, "openDoor call order");
    require(v.animationClipIndex() == 0 && leftTimeline.currentClipIndex() == 0 &&
                leftTimeline.getScale() == 1.5f && rightTimeline.currentClipIndex() == 0,
            "setDoorAnim 0x30a52d: +964 = getClipIndex, setClip, setScale(+312)");
    // The open clip ends: doorTransitionCallback 0x313955 runs, neither close nor exit clip: no change.
    rig.log.clear();
    finish(leftTimeline);
    require(v.isDoorOpened(true) && rig.log.empty(), "the open clip's callback changes nothing");
    // closeDoor 0x30a58d: 0x30a5a0 +1004 = 1, setDoorAnim("car_close_door" GOT + 0xfff6f6bc).
    v.closeDoor(true);
    require(v.doorInTransition(true) && !v.doorInTransition(false) && v.animationClipIndex() == 1 &&
                leftTimeline.currentClipIndex() == 1 && v.isDoorOpened(true),
            "closeDoor: +1004 = 1, clip car_close_door");
    // Its end: left (0x313988 leftTimeline == timeline), isDoorAnim(close): 0x3139b6 +1002 = 1,
    // +1004 = 0; onDoorClosed: both closed: toggleInterior(0), enableSkinning(0),
    // enableBackfaceCulling(1); +904 == 0: playEx(0x71 = 113, ...).
    rig.log.clear();
    finish(leftTimeline);
    require(v.isDoorClosed(true) && !v.doorInTransition(true), "callback: +1002 = 1, +1004 = 0");
    require(rig.log == Log{33u, 0u, 32u, 0u, 34u, 1u, 41u, 113u, 0u, 1u}, "onDoorClosed both doors closed + sound");
    // openDoorFromInside 0x3139f9 (right): 0x313a60 +1003 = 0, clip "car_exit_car" (GOT + 0xfff6f754);
    // repair's +904 = 2 suppresses the closing sound: 0x3138f2 +904 -= 1.
    v.setDoorSoundSuppression(2);
    rig.log.clear();
    v.openDoorFromInside(false);
    require(v.isDoorOpened(false) && v.isDoorClosed(true) && rightTimeline.currentClipIndex() == 2 &&
                v.animationClipIndex() == 2,
            "openDoorFromInside: +1003 = 0, clip car_exit_car");
    require(rig.log == Log{33u, 1u, 32u, 1u, 34u, 0u, 41u, 122u, 0u, 1u}, "openDoorFromInside call order");
    rig.log.clear();
    finish(rightTimeline);
    // Right (timeline != left): isDoorAnim(close) false, isDoorAnim(exit) true: 0x3139a0 +1003 = 1,
    // 0x3139a8 +1005 = 0; onDoorClosed: both closed, +904 2 -> 1, no sound.
    require(v.isDoorClosed(false) && v.doorSoundSuppression() == 1, "exit clip closes the right door");
    require(rig.log == Log{33u, 0u, 32u, 0u, 34u, 1u}, "suppressed onDoorClosed");
    // A left door closing while the right one is open: onDoorClosed's isDoorClosed(false) is 0
    // (0x3138e6), the scene toggles are skipped; +904 1 -> 0.
    v.openDoor(false);
    v.closeDoor(true);
    rig.log.clear();
    finish(leftTimeline);
    require(v.isDoorClosed(true) && v.isDoorOpened(false) && v.doorSoundSuppression() == 0 && rig.log.empty(),
            "one door still open: no scene toggles, suppression consumed");
    // Without both door animators the callback returns at 0x31396a / 0x313974.
    v.closeDoor(false);
    v.bindDoorAnimators(leftAnimator.get(), nullptr);
    rig.log.clear();
    finish(rightTimeline);
    require(v.isDoorOpened(false) && v.doorInTransition(false) && rig.log.empty(),
            "callback without +764 returns");
    v.bindDoorAnimators(nullptr, nullptr);
    rejects([&] { v.openDoorFromInside(true); }, "openDoorFromInside with a NULL +760 rejects");
    struct Foreign final : RetailActorSceneAnimator {
        void onBind(RetailActorSceneNode &) override {}
        void onUnbind(RetailActorSceneNode &) noexcept override {}
        void animateNode(RetailActorSceneNode &, std::uint32_t) override {}
    } foreign;
    v.bindDoorAnimators(&foreign, &foreign);
    rejects([&] { v.closeDoor(true); }, "a non-CSceneNodeAnimator door animator rejects");
    v.bindDoorAnimators(nullptr, nullptr);
}
} // namespace

// ---- OG-175: Vehicle +511 bit 2 (mask 2) and the RetailDriveWellVehicle adapter over the genuine RetailVehicle.
// Vehicle::collision 0x313385 stores +511 = 0 first (0x3133b0); its sound path (0x31385c, the car above 10 km/h after an
// impact above 10 km/h) ORs 2 into +511 for a type-5 / type-8 contact (an NPC / the player: ldrb, orrs #2, strb at
// 0x31381c..0x313820). MissionConditionDriveWell::evaluate (ldrb 0x336e42, bics / strb 0x3370b4..0x3370b6) and Script
// opcode 86 DriveBad (ldrb 0x33c31c, bics / strb 0x33c322..0x33c324) read the bit and store +511 without it.
// The oracle rows (og109_vehicle.py, frame hashes with +511) already pin collision; this replays every scripted
// collision of them and checks the bit and the adapter both production Script VM paths read it through
// (RetailWorldDriveWellVehicles<RetailVehicle>, world_host_wanted.h).
namespace og175 {
struct Counts {
    std::size_t collisions = 0, set = 0, cleared = 0;
};
Counts run() {
    Counts counts;
    for (const auto &t : originalScenarios109) {
        auto adapters = std::make_unique<RetailWorldDriveWellVehicles<RetailVehicle>>();
        // A failed check is recorded and thrown after run109: an exception through its frame unwinds the rig with
        // live Box2D bodies (a fail-fast exit instead of the message).
        std::string failure;
        const auto check = [&](bool value, const std::string &message) {
            if (!value && failure.empty())
                failure = message;
        };
        const auto observe = [&](const OriginalEvent &e, RetailVehicle &v) {
            if (e.kind != 6 || !failure.empty())
                return;
            ++counts.collisions;
            const auto type = static_cast<std::int32_t>(e.d);
            const float a = number(e.a), b = number(e.b), c = number(e.c);
            const float impactKmh = std::sqrt(a * a + b * b + c * c) / 1000.0f * 3600.0f;
            const bool expected = (type == 5 || type == 8) && impactKmh > 10.0f && v.getSpeedKmh() > 10.0f;
            const std::uint8_t flags = v.stopFlags();
            check(((flags & 2) != 0) == expected,
                  std::string("Vehicle::collision +511 bit 2 (0x313820) differs: ") + t.label);
            // The adapter is one object per Vehicle and reads the RetailVehicle fields.
            auto &adapter = adapters->of(v);
            check(&adapters->of(v) == &adapter, "one RetailDriveWellVehicleOf per RetailVehicle");
            check(adapter.flags511() == flags && adapter.health() == v.tuning().health &&
                      adapter.speedKmh() == v.getSpeedKmh() && adapter.wheelContacts() == v.wheelContacts() &&
                      adapter.skid() == v.skid(),
                  std::string("RetailDriveWellVehicleOf reads differ from the RetailVehicle: ") + t.label);
            if (!(flags & 2))
                return;
            ++counts.set;
            // evaluate's / DriveBad's store: +511 without bit 2, the other bits kept (bit 0: the stop-drag).
            adapter.setFlags511(static_cast<std::uint8_t>(flags & ~2));
            check(v.stopFlags() == (flags & ~2) && adapter.flags511() == (flags & ~2),
                  std::string("the +511 store through the adapter differs: ") + t.label);
            ++counts.cleared;
            v.setStopFlags(flags); // the oracle row continues with the original's +511
        };
        run109(t, false, observe);
        require(failure.empty(), failure);
    }
    require(counts.set > 0, "no scripted type-5 / type-8 collision set +511 bit 2");
    return counts;
}
} // namespace og175

// A car at a place, for the code that reads only GetPosition (vt+0x30) of the Player's car or of a target.
class PlacedCar final : public RetailVehicle {
  public:
    using RetailVehicle::RetailVehicle;
    RetailVehiclePoint at{};
    RetailVehiclePoint getPosition() override { return at; }
};

// The top speed of a race opponent (+344 0x10000000, Race::addOpponent), 0x30f72c..0x30f82c: while the Player has a car,
// +776 * (1 - 0.7 * the steering amount) (doubles, 0xbfe6666666666666), then plus itself * 0.67 (0x3f2b851f) * the
// distance to the Player's car along the opponent's front / 4500 (0x458ca000), held in -1..1. So he waits for a Player
// behind him and hurries after one ahead. The force of the engine is applied only below that speed. Each row runs the
// frame with the flag, and again without it and with the expected top speed in +776: the wheels' bodies must agree, for a
// top speed a little above the car's speed as for one a little below.
void raceSpeed() {
    constexpr int frames = 122, tested = 120;
    std::vector<OriginalEvent> events{{0, 5, 0, 0, 0, 0}};
    for (int frame = 0; frame <= tested; ++frame)
        events.push_back({frame, 1, bits(1.0f), 0, 0, 0});
    auto t = originalScenarios109[0];
    t.frames = frames;
    t.events = events.data();
    t.eventCount = static_cast<int>(events.size());
    Rig other;
    PlacedCar player(other.level, other.physics.world, other.host);
    const auto velocity = [&](float steer, float ahead, float aside, float factor, float share, bool race) {
        std::array<float, 4> result{};
        run109(t, false, {}, [&](int frame, RetailVehicle &v, Host &host) {
            if (frame == tested) {
                const auto front = v.getFront(), at = v.getPosition();
                player.at = {at[0] + front[0] * ahead - front[1] * aside, at[1] + front[1] * ahead + front[0] * aside,
                             at[2] + front[2] * ahead};
                host.playerCar = &player;
                // 100 m away, `steer` right angles from the front: _processAIFlags steers by the angle / (pi / 2).
                const float angle = steer * 1.5707963705062866f, c = std::cos(angle) * 10000, n = std::sin(angle) * 10000;
                v.driveToLocation({at[0] + front[0] * c - front[1] * n, at[1] + front[1] * c + front[0] * n, at[2]}, false);
                if (race)
                    v.aiFlags() |= 0x10000000u;
                v.setAiSpeed(v.state().speed * share / (race ? factor : 1.0f));
            } else if (frame == tested + 1) {
                const auto front = v.frontWheelBody()->GetLinearVelocity(), rear = v.rearWheelBody()->GetLinearVelocity();
                result = {front.x, front.y, rear.x, rear.y};
            }
        });
        return result;
    };
    for (const float steer : {0.0f, 0.5f, 1.0f})
        for (const auto &[ahead, share] : {std::pair{0.0f, 0.0f}, {2250.0f, 0.5f}, {4500.0f, 1.0f}, {20000.0f, 1.0f},
                                           {-2250.0f, -0.5f}, {-20000.0f, -1.0f}}) {
            const float factor = (1.0f - 0.7f * steer) * (1.0f + 0.67f * share);
            const std::string at = "race speed: steering " + std::to_string(steer) + ", the Player's car " +
                                   std::to_string(ahead) + " cm ahead";
            std::array<std::array<float, 4>, 2> driven{};
            for (const int above : {0, 1}) {
                driven[above] = velocity(steer, ahead, 700.0f, factor, above ? 1.03f : 0.97f, false);
                require(velocity(steer, ahead, 700.0f, factor, above ? 1.03f : 0.97f, true) == driven[above],
                        at + (above ? ", below" : ", above") + " the top speed");
            }
            require(driven[0] != driven[1], at + ": the engine's force");
        }
}

// _processAIFlags' pursuit (+344 0x800 | 0x2000 with a target +140): it sees the target nearer than 30 m (distance^2 <
// 9000000, 0x31246e with the literal at 0x312798) and stores 0x4000; and nearer than 15 m (2250000, 0x4a095440) at a
// target slower than 10 it stores 0x40000. Both comparisons are strict.
void pursuitRanges() {
    Rig other;
    PlacedCar target(other.level, other.physics.world, other.host);
    struct Row {
        float distance, speed;
        bool visible;
        std::uint32_t stored;
    };
    for (const Row row : {Row{1000, 0, true, 0x44000u}, {1000, 0, false, 0}, {1499, 9.99f, true, 0x44000u},
                          {1499, 10, true, 0x4000u}, {1501, 0, true, 0x4000u}, {2999, 0, true, 0x4000u},
                          {3001, 0, true, 0}}) {
        OriginalEvent start{0, 5, 0, 0, 0, 0};
        auto t = originalScenarios109[0];
        t.frames = 2;
        t.events = &start;
        t.eventCount = 1;
        std::uint32_t flags = 0;
        run109(t, false, {}, [&](int frame, RetailVehicle &v, Host &host) {
            if (frame == 0) {
                const auto at = v.getPosition();
                target.at = {at[0], at[1] + row.distance, at[2]};
                v.setAiTarget(&target);
                v.aiFlags() |= 0x2800u;
                host.visible = row.visible;
                host.targetSpeed = row.speed;
            } else {
                flags = v.aiFlags() & 0x44000u;
            }
        });
        require(flags == row.stored, "pursuit: a target " + std::to_string(row.distance) + " cm away, speed " +
                                         std::to_string(row.speed) + (row.visible ? "" : ", hidden") + ": +344 " +
                                         std::to_string(flags));
    }
}

// OG-746: a pursuer (+344 0x1000 and 0x4000) that is nearer than 15 m to its destination (distance^2 < 2250000, 0x3125cc with
// the literal at 0x3127b4) raises EvNPCVehicle 24 (0x31260a) when its target is slower than 30 (0x3125e2, literal 0x3127b8).
// Event 18 comes first: the target is seen.
void pursuerIsNear() {
    struct Row {
        float distance, speed;
        bool raised;
    };
    for (const Row row : {Row{1499, 29.99f, true}, {1499, 30, false}, {1499, 20, true}, {1501, 20, false}}) {
        OriginalEvent start{0, 5, 0, 0, 0, 0};
        auto t = originalScenarios109[0];
        t.frames = 2;
        t.events = &start;
        t.eventCount = 1;
        std::vector<std::int32_t> raised;
        run109(t, false, {}, [&](int frame, RetailVehicle &v, Host &host) {
            if (frame == 0) {
                const auto at = v.getPosition();
                auto &target = *const_cast<RetailLevelObject *>(host.playerIdentity); // it has a scene, which 0x5000 needs
                target.setPosition({at[0], at[1] + row.distance, at[2]});
                v.setAiTarget(&target);
                v.aiFlags() |= 0x3800u;
                host.visible = true;
                host.targetSpeed = row.speed;
                host.raisedVehicleEvents.clear();
            } else {
                raised = host.raisedVehicleEvents;
            }
        });
        require(raised == (row.raised ? std::vector<std::int32_t>{18, 24} : std::vector<std::int32_t>{18}),
                "OG-746: a pursuer " + std::to_string(row.distance) + " cm from its target of speed " + std::to_string(row.speed) +
                    " raised " + std::to_string(raised.size()) + " events, the last " + std::to_string(raised.empty() ? 0 : raised.back()));
    }
}

// UpdatePhysic's tail 0x30e924..0x30ea3a on a car with both light mounts (+848 / +852). While +344 has bit 2 (the brake)
// and the body's rear damage is below 0.35 (__aeabi_dcmplt with 0x3fd6666666666666, 0x30e95a), the mounts follow the
// springs (+0x28 of the array +748 for the rear, 0x30e990; +0x1c for the front, 0x30e9d0) and +132 chooses the lights:
// 3 the second pair (0x30ea0a), 1 the first (0x30ea12), any other none. With the bit and a damaged rear nothing is
// called (0x30e962). Without the bit the lights go off (0x30e92c, 0x30ea20), whatever the damage.
int lightTail() {
    const auto fromDoubleBits = [](std::uint64_t word) {
        double value;
        std::memcpy(&value, &word, sizeof value);
        return value;
    };
    int checked = 0;
    for (const float damage : {0.0f, 0.35f, 0.35000002f, 0.9f}) { // the float 0.35f lies below the double
        // 2 s on the throttle, 4 s on the brake (which stops the car and then drives it backwards), then nothing.
        constexpr int frames = 420;
        std::vector<OriginalEvent> events;
        events.push_back({0, 5, 0, 0, 0, 0});
        for (int frame = 0; frame < 360; ++frame)
            events.push_back({frame, frame < 120 ? 1 : 2, bits(1.0f), 0, 0, 0});
        auto t = originalScenarios109[0];
        t.frames = frames;
        t.events = events.data();
        t.eventCount = static_cast<int>(events.size());
        Host::Lights lights;
        lights.rearDamage = damage;
        lights.offsets = {{{10, 200, 50}, {-10, -210, 60}}};
        run109(t, false, {}, [&](int, RetailVehicle &, Host &host) { host.lights = &lights; });
        require(lights.frames.size() == std::size_t(frames), "light tail: once in every UpdatePhysic");
        int forward = 0, backward = 0, other = 0, off = 0;
        for (const auto &f : lights.frames) {
            std::vector<std::int32_t> calls;
            if (!f.brake) {
                calls = {0};
                ++off;
            } else if (double(damage) < fromDoubleBits(0x3fd6666666666666ull)) {
                calls = {-1};
                if (f.direction == 3 || f.direction == 1)
                    calls.push_back(f.direction);
                const auto rotation = retailSceneEulerQuaternion(-f.euler[0], -f.euler[1], 0);
                for (std::size_t i = 0; i < 2; ++i) {
                    auto at = lights.offsets[i];
                    at[2] += f.springs[i];
                    require(f.mounts[i] == retailVehicleRotate(rotation, at), "light tail: a mount's position");
                }
            }
            if (f.brake)
                ++(f.direction == 1 ? forward : f.direction == 3 ? backward : other);
            require(f.calls == calls, "light tail: rear damage " + std::to_string(damage) + ", brake " +
                                          std::to_string(f.brake) + ", +132 " + std::to_string(f.direction));
            ++checked;
        }
        require(forward && backward && off, "light tail: braking forward " + std::to_string(forward) + ", backward " +
                                                std::to_string(backward) + ", other " + std::to_string(other) +
                                                ", no brake " + std::to_string(off) + " frames");
    }
    return checked;
}

// ---- OG-756: what a contact costs a car. ContactListener::Add 0x320351 and Vehicle::collision 0x313385 run in one piece
// (port/build/reviews/OG-756/arm/og756_chain.py, unicorn, the retail ARM code of both; GetFront / GetRight are the words
// below, read from this rig, and SoundManager::playEx, recordDamage and lrand48 are recorded end points) against
// RetailContactListener::Add over RetailVehicle::collision: walls (no owner), props, other cars, NPCs and the player.
namespace og756 {
#include "retail_vehicle_og756_original.inc"

struct Chain final : RetailContactHost {
    RetailVehicle &car;
    RetailPhysicsOwnerState player{8, 0, 0, 0};
    RetailContactCharacterState hit{&player, 0}; // a Character that a car has hit already: hitByCar is not reached
    RetailContactVehicleState otherCar{0, false, 0, nullptr, 0};
    explicit Chain(RetailVehicle &v) : car(v) {}
    [[noreturn]] static void unbound() { throw std::logic_error("OG-756: an unexpected contact host call"); }
    bool mine(RetailPhysicsOwnerState &o) { return &o == &car.ownerIdentity(); }
    RetailContactNpcState &npc(RetailPhysicsOwnerState &) override { unbound(); }
    RetailContactVehicleState &vehicle(RetailPhysicsOwnerState &o) override { return mine(o) ? car.contactState() : otherCar; }
    RetailContactRocketState &rocket(RetailPhysicsOwnerState &) override { unbound(); }
    RetailContactCharacterState &character(RetailPhysicsOwnerState &) override { return hit; }
    RetailPhysicsOwnerState *playerOwner() override { return &player; }
    RetailPhysicsOwnerState *playerVehicle() override { return nullptr; }
    RetailContactVector position(RetailPhysicsOwnerState &) override { unbound(); }
    RetailContactVector front(RetailPhysicsOwnerState &) override { unbound(); }
    RetailContactVector right(RetailPhysicsOwnerState &) override { unbound(); }
    float speed(RetailPhysicsOwnerState &) override { return car.getSpeedKmh(); }
    bool dead(RetailPhysicsOwnerState &) override { return false; }
    bool dying(RetailPhysicsOwnerState &) override { return false; }
    std::int32_t health(RetailPhysicsOwnerState &) override { unbound(); }
    std::int32_t metatype(RetailPhysicsOwnerState &) override { return 0; }
    RetailContactVector destination(RetailPhysicsOwnerState &) override { unbound(); }
    void setDestination(RetailPhysicsOwnerState &, RetailContactVector, int) override { unbound(); }
    void runToLocationBase(RetailPhysicsOwnerState &, RetailContactVector) override { unbound(); }
    void setTarget(RetailPhysicsOwnerState &, RetailPhysicsOwnerState &) override { unbound(); }
    void hitByCar(RetailPhysicsOwnerState &, int, float, RetailPhysicsOwnerState &) override { unbound(); }
    void lockPlayerControls() override { unbound(); }
    void playerOnObjectKilled(RetailPhysicsOwnerState &) override { unbound(); }
    void playHorn(RetailPhysicsOwnerState &) override { unbound(); }
    void explode(RetailPhysicsOwnerState &, bool) override { unbound(); }
    void collision(RetailPhysicsOwnerState &o, RetailContactVector v, int type) override {
        if (mine(o))
            car.collision({v.x, v.y, v.z}, type);
    }
    void raisePlayerEvent4() override { unbound(); }
};

// The Hummer of the OG-108 scenarios (turned by 30 degrees) with the damage factor and the kind of the row's car.
std::unique_ptr<Rig> carRig(std::int32_t factor, std::int32_t kind, std::int32_t maxHealth = 0) {
    const OriginalScenario &s = originalScenarios[1];
    auto rig = std::make_unique<Rig>();
    rig->metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
    auto &record = rig->metatypes.records[s.metatype];
    record.type = 3;
    record.name = s.name;
    record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
    rig->terrain.kind = 0;
    for (int i = 0; i < 5; ++i) {
        rig->terrain.heightmap[i] = true;
        rig->terrain.normal[i] = {0, 0, 1};
    }
    rig->factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                    {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
    rig->host.loadBoundaries = false;
    rig->host.nodes = 1u << nodeId(Node::shadow);
    rig->vehicle = std::make_shared<RetailVehicle>(rig->level, rig->physics.world, rig->host);
    rig->physics.contacts.vehicleOwner = rig->vehicle.get();
    auto definition = definitionOf(s);
    definition.vehicleWords[(208 - 72) / 4] = factor;
    definition.vehicleWords[(72 - 72) / 4] = kind;
    if (maxHealth)
        definition.vehicleWords[(156 - 72) / 4] = maxHealth;
    rig->vehicle->load(definition, 3, rig->factory);
    return rig;
}

std::size_t rows(bool printAxes) {
    std::size_t compared = 0;
    for (const auto &c : cars) {
        auto rig = carRig(c.factor, c.kind);
        RetailVehicle &v = *rig->vehicle;
        DamageMorph morph;
        v.bindDamageMorph(morph.morph);
        const auto front = v.getFront(), right = v.getRight();
        if (printAxes) {
            for (const auto &axis : {front, right})
                std::printf("0x%08x,0x%08x,0x%08x\n", bits(axis[0]), bits(axis[1]), bits(axis[2]));
            return 0;
        }
        for (int i = 0; i < 3; ++i)
            require(bits(front[i]) == axes[0][i] && bits(right[i]) == axes[1][i],
                    "OG-756: the axes of the rig's car are not those the original ran with");
        Chain chain(v);
        RetailContactListener listener(chain);
        for (std::size_t n = 0; n < std::size(contacts); ++n) {
            const Contact &r = contacts[n];
            if (r.car != &c - cars)
                continue;
            const auto label = [&](const char *what) {
                return std::string("OG-756 contact ") + std::to_string(n) + ": " + what + " differs from the original";
            };
            RetailVehicleControls controls;
            controls.speed = number(r.speed);
            v.applyControls(controls);
            v.aiFlags() = r.flags;
            v.setHealth(r.health);
            v.presetInitWordsForTest(false, {bool(r.wheels & 1), bool(r.wheels & 2), bool(r.wheels & 4), bool(r.wheels & 8)}, 0,
                                     false, 0.0f);
            for (std::size_t i = 0; i < 2; ++i)
                morph.morph->storeCarDamageWeight(i, number(r.weights[i]));
            morph.morph->prepare(0, 0);
            rig->host.playerCar = r.player ? &v : nullptr;
            rig->host.rand = r.random;
            rig->log.clear();
            RetailPhysicsOwnerState other{r.category, 0, 0, 0};
            RetailPhysicsBodyData mineData{&v.ownerIdentity(), std::nullopt, {0, 200, 0, 0}, false};
            RetailPhysicsBodyData otherData{r.category < 0 ? nullptr : &other, std::nullopt, {0, 200, 0, 0}, false};
            b2World world(rig->physics.bounds(), b2Vec2(0.0f, 0.0f), true);
            const auto shape = [&](RetailPhysicsBodyData *data) {
                b2BodyDef body;
                body.userData = data;
                b2CircleDef circle;
                circle.radius = 0.5f;
                return world.CreateBody(&body)->CreateShape(&circle);
            };
            b2Shape *const mine = shape(&mineData), *const its = shape(&otherData);
            b2ContactPoint point{};
            point.shape1 = r.second ? its : mine;
            point.shape2 = r.second ? mine : its;
            point.velocity.Set(number(r.velocity[0]), number(r.velocity[1]));
            point.normal.Set(number(r.normal[0]), number(r.normal[1]));
            listener.Add(&point);
            require(v.getHealth() == r.healthAfter, label("health"));
            require(bits(v.state().impactSpeed) == r.impact, label("the impact speed (+0x80)"));
            require(v.stopFlags() == r.flags511, label("+0x1ff"));
            require(v.aiFlags() == r.flagsAfter, label("+0x158"));
            std::uint32_t wheels = 0;
            for (std::size_t i = 0; i < 4; ++i) {
                wheels |= std::uint32_t(v.wheelContacts()[i]) << i;
                require(bits(v.wheelVelocity()[i]) == r.wheelVelocity[i], label("a wheel's kick"));
            }
            require(wheels == r.wheelsAfter, label("the wheel contacts"));
            for (std::size_t i = 0; i < 2; ++i)
                require(bits(morph.weight(i)) == r.weightsAfter[i], label("a damage weight"));
            require(morph.morph->carPreparationArmed() == bool(r.dirty), label("the deformation's gate"));
            std::int32_t recorded = -1, sound = -1;
            const auto &log = rig->log;
            for (std::size_t i = 0; i < log.size();) {
                if (log[i] == 59) recorded = std::int32_t(log[i + 1]), i += 2;
                else if (log[i] == 41) sound = std::int32_t(log[i + 1]), i += 4;
                else if (log[i] == 43) i += 2;
                else throw std::runtime_error(label("a host call"));
            }
            require(recorded == r.recorded, label("recordDamage"));
            require(sound == r.sound, label("the sound"));
            ++compared;
        }
    }
    return compared;
}

// The same through the physics: a car at full throttle against a standing wall loses health by the speed it hits with, and
// nothing more while it stands there and pushes.
struct Drive {
    std::int32_t lost = 0;
    float fastest = 0;
};
Drive intoAWall() {
    auto rig = carRig(13107, 0); // 0.2
    RetailVehicle &v = *rig->vehicle;
    auto playerObject = std::make_shared<RetailLevelObject>(rig->level);
    rig->host.playerIdentity = playerObject.get();
    v.setDriver(playerObject.get(), &rig->physics.contacts.playerOwnerState);
    rig->host.playerCar = &v;
    struct Vehicles final : RetailWorldVehicles {
        RetailVehicle &v;
        explicit Vehicles(RetailVehicle &x) : v(x) {}
        std::size_t size() const override { return 1; }
        void updateFrame(std::size_t, std::int32_t) override {}
        void updatePhysics(std::size_t, float seconds) override { v.updatePhysic(seconds); }
        void synchronizePhysics(std::size_t) override { v.stepPhysic(); }
    } vehicles{v};
    const auto front = v.getFront();
    const auto from = v.getPosition();
    RetailPhysicsBodyData wallData{};
    wallData.heightsCm = {-100000.0f, 100000.0f, 0.0f, 0.0f};
    b2BodyDef body;
    body.userData = &wallData;
    body.position.Set((from[0] + front[0] * 3000.0f) / 100.0f, (from[1] + front[1] * 3000.0f) / 100.0f);
    body.angle = std::atan2(front[1], front[0]);
    b2Body *const wall = rig->physics.world.CreateBody(&body);
    b2PolygonDef box;
    box.SetAsBox(1.0f, 20.0f);
    wall->CreateShape(&box);
    RetailWorldStepState state;
    RetailWorldUpdate update(rig->physics.world, state);
    const std::int32_t health = v.getHealth();
    Drive result;
    std::int32_t expected = 0;
    std::uint32_t hits = 0;
    for (int frame = 0; frame < 900; ++frame) {
        const b2Vec2 velocity = v.body()->GetLinearVelocity();
        RetailVehicleControls c;
        c.speed = velocity.Length();
        c.direction = 1;
        c.driveForce = v.tuning().forwardForce;
        c.flags = 1;
        v.applyControls(c);
        const std::int32_t before = v.getHealth();
        const std::uint32_t seen = rig->physics.contacts.collisions;
        state.accumulatorSeconds = 0;
        update.advance(17, vehicles);
        v.step();
        if (rig->physics.contacts.collisions == seen)
            require(v.getHealth() == before, "OG-756: a car loses health without a contact");
        else if (rig->physics.contacts.collisions == seen + 1) {
            const float speed = v.state().impactSpeed;
            result.fastest = std::max(result.fastest, speed);
            const std::int32_t damage = speed > 10.0f ? std::int32_t(v.tuning().damageFactor * (speed / 100.0f) * 90.0f) : 0;
            expected += damage;
            require(before - v.getHealth() == damage, "OG-756: a contact does not cost damageFactor * km/h / 100 * 90");
            ++hits;
        }
        result.lost = health - v.getHealth();
    }
    require(hits > 0 && result.fastest > 10.0f && expected > 0, "OG-756: the car did not reach the wall at speed");
    rig->physics.world.DestroyBody(wall);
    return result;
}
} // namespace og756

// Review of OG-756: contacts with both cars, with Characters who are hit for the first time and with sensors, the way from
// smoke to the explosion, and Vehicle::applyDamage, each against the retail code (retail_vehicle_og756_review_original.inc).
namespace og756review {
#include "retail_vehicle_og756_review_original.inc"

constexpr std::size_t inputs = 28, perCar = 13, calls = 10;

struct Pair final : RetailContactHost {
    std::array<Rig *, 2> rigs;
    std::array<std::uint32_t, 2> ids;
    RetailPhysicsOwnerState other{0, 0, 0, 0}, player{8, 0, 0, 0}, earlier{3, 0, 0, 0};
    RetailContactCharacterState character_{nullptr, 0};
    RetailContactNpcState npc_{0, false, 0, {0, 0, 0}};
    RetailPhysicsOwnerState *seat = nullptr;
    std::int32_t characterHealth = 0;
    std::uint32_t random = 0;
    Log events;
    Pair(Rig &a, Rig &b, std::uint32_t ia, std::uint32_t ib) : rigs{&a, &b}, ids{ia, ib} {}
    [[noreturn]] static void unbound() { throw std::logic_error("OG-756 review: an unexpected contact host call"); }
    int indexOf(RetailPhysicsOwnerState &o) {
        for (int i = 0; i < 2; ++i)
            if (&rigs[i]->vehicle->ownerIdentity() == &o)
                return i;
        return -1;
    }
    RetailVehicle &car(RetailPhysicsOwnerState &o) {
        const int i = indexOf(o);
        if (i < 0)
            unbound();
        return *rigs[i]->vehicle;
    }
    RetailContactNpcState &npc(RetailPhysicsOwnerState &) override { return npc_; }
    RetailContactVehicleState &vehicle(RetailPhysicsOwnerState &o) override { return car(o).contactState(); }
    RetailContactRocketState &rocket(RetailPhysicsOwnerState &) override { unbound(); }
    RetailContactCharacterState &character(RetailPhysicsOwnerState &) override { return character_; }
    RetailPhysicsOwnerState *playerOwner() override { return &player; }
    RetailPhysicsOwnerState *playerVehicle() override { return seat; }
    RetailContactVector axis(RetailPhysicsOwnerState &, int i) { // the Characters of the original run stand as the cars do
        return {number(og756::axes[i][0]), number(og756::axes[i][1]), number(og756::axes[i][2])};
    }
    RetailContactVector position(RetailPhysicsOwnerState &) override { unbound(); }
    RetailContactVector front(RetailPhysicsOwnerState &o) override {
        return axis(o, 0);
    }
    RetailContactVector right(RetailPhysicsOwnerState &o) override {
        return axis(o, 1);
    }
    float speed(RetailPhysicsOwnerState &o) override { return car(o).getSpeedKmh(); }
    bool dead(RetailPhysicsOwnerState &o) override { return indexOf(o) >= 0 && car(o).isDead(); }
    bool dying(RetailPhysicsOwnerState &) override { return false; }
    std::int32_t health(RetailPhysicsOwnerState &) override { return characterHealth; }
    std::int32_t metatype(RetailPhysicsOwnerState &) override { return 0; }
    RetailContactVector destination(RetailPhysicsOwnerState &) override { unbound(); }
    void setDestination(RetailPhysicsOwnerState &, RetailContactVector, int) override { unbound(); }
    void runToLocationBase(RetailPhysicsOwnerState &, RetailContactVector) override { unbound(); }
    void setTarget(RetailPhysicsOwnerState &, RetailPhysicsOwnerState &) override { events.push_back(0x60000000u); }
    void hitByCar(RetailPhysicsOwnerState &, int direction, float amount, RetailPhysicsOwnerState &) override {
        events.push_back(0x40000000u | std::uint32_t(direction));
        events.push_back(bits(amount));
    }
    void lockPlayerControls() override { events.push_back(0x50000000u); }
    void playerOnObjectKilled(RetailPhysicsOwnerState &) override { events.push_back(0x70000000u); }
    void playHorn(RetailPhysicsOwnerState &o) override { events.push_back(0x80000000u | ids[std::size_t(indexOf(o))]); }
    void explode(RetailPhysicsOwnerState &, bool) override { unbound(); }
    void raisePlayerEvent4() override { unbound(); }
    void collision(RetailPhysicsOwnerState &o, RetailContactVector v, int type) override {
        const auto i = std::size_t(indexOf(o));
        events.push_back(0x10000000u | (ids[i] << 8) | (std::uint32_t(type) & 0xffu));
        Rig &rig = *rigs[i];
        rig.log.clear();
        rig.host.rand = random;
        rig.vehicle->collision({v.x, v.y, v.z}, type);
        random = rig.host.rand;
        for (std::size_t k = 0; k < rig.log.size();) {
            if (rig.log[k] == 59) events.push_back(0x20000000u | rig.log[k + 1]), k += 2;
            else if (rig.log[k] == 41) events.push_back(0x30000000u | rig.log[k + 1]), k += 4;
            else if (rig.log[k] == 43) k += 2;
            else throw std::runtime_error("OG-756 review: a host call of Vehicle::collision that the original does not make");
        }
    }
};

struct Counts {
    std::size_t contacts = 0, bothDamaged = 0, damages = 0, frames = 0;
};

std::size_t contactRows(Counts &counts) {
    struct Car {
        std::unique_ptr<Rig> rig;
        std::unique_ptr<DamageMorph> morph;
    };
    std::vector<Car> cars;
    for (const auto &c : reviewCars) {
        cars.push_back({og756::carRig(c[0], c[1]), std::make_unique<DamageMorph>()});
        cars.back().rig->vehicle->bindDamageMorph(cars.back().morph->morph);
    }
    static_assert(std::size(reviewContacts[0]) == inputs + 2 * perCar + 1 + calls);
    for (const auto &r : reviewContacts) {
        const auto fail = [&](const std::string &what) {
            throw std::runtime_error("OG-756 review contact " + std::to_string(counts.contacts) + ": " + what +
                                     " differs from the original");
        };
        const std::int32_t kind = std::int32_t(r[0]);
        const std::array<std::size_t, 2> index{r[1], r[2]};
        Pair host(*cars[index[0]].rig, *cars[index[1]].rig, r[1], r[2]);
        const std::array<RetailVehicle *, 2> v{host.rigs[0]->vehicle.get(), host.rigs[1]->vehicle.get()};
        host.seat = r[10] ? &v[r[10] - 1]->ownerIdentity() : nullptr;
        host.random = r[11];
        host.character_ = {r[12] ? &host.earlier : nullptr, r[14]};
        host.characterHealth = std::int32_t(r[13]);
        auto playerObject = std::make_shared<RetailLevelObject>(host.rigs[0]->level);
        for (std::size_t i = 0; i < 2; ++i) {
            const std::uint32_t *q = r + 16 + 6 * i;
            RetailVehicleControls controls;
            controls.speed = number(q[0]);
            v[i]->applyControls(controls);
            v[i]->aiFlags() = q[1];
            v[i]->setHealth(std::int32_t(q[3]));
            v[i]->presetInitWordsForTest(false, {bool(q[2] & 1), bool(q[2] & 2), bool(q[2] & 4), bool(q[2] & 8)}, 0, false, 0.0f);
            auto &morph = *cars[index[i]].morph->morph;
            morph.storeCarDamageWeight(0, number(q[4]));
            morph.storeCarDamageWeight(1, number(q[5]));
            morph.prepare(0, 0);
            host.rigs[i]->host.playerCar = r[10] == i + 1 ? v[i] : nullptr;
            v[i]->contactState().turnSoundPlaying = false;
            v[i]->contactState().driver = r[15] && i == 0 ? &host.player : nullptr;
        }
        host.other.levelCategory = kind;
        RetailPhysicsOwnerState *const theirs = kind == -1  ? nullptr
                                                : kind == 3 ? &v[1]->ownerIdentity()
                                                : kind == 8 ? &host.player
                                                            : &host.other;
        RetailPhysicsBodyData mineData{&v[0]->ownerIdentity(), std::nullopt, {0, 200, 0, 0}, false};
        RetailPhysicsBodyData otherData{theirs, std::nullopt, {0, 200, 0, 0}, false};
        b2World world(host.rigs[0]->physics.bounds(), b2Vec2(0.0f, 0.0f), true);
        const auto shape = [&](RetailPhysicsBodyData *data, bool sensor) {
            b2BodyDef body;
            body.userData = data;
            b2CircleDef circle;
            circle.radius = 0.5f;
            circle.isSensor = sensor;
            return world.CreateBody(&body)->CreateShape(&circle);
        };
        b2Shape *const mine = shape(&mineData, r[4] != 0), *const its = shape(&otherData, r[5] != 0);
        b2ContactPoint point{};
        point.shape1 = r[3] ? its : mine;
        point.shape2 = r[3] ? mine : its;
        point.velocity.Set(number(r[6]), number(r[7]));
        point.normal.Set(number(r[8]), number(r[9]));
        RetailContactListener listener(host);
        listener.Add(&point);
        const std::uint32_t *after = r + inputs;
        std::array<bool, 2> damaged{};
        for (std::size_t i = 0; i < 2; ++i, after += perCar) {
            const std::string who = i ? "car B: " : "car A: ";
            damaged[i] = after[0] != r[16 + 6 * i + 3];
            if (std::uint32_t(v[i]->getHealth()) != after[0]) fail(who + "health");
            // +0x80 is written by a contact only; without one it holds the previous row's value in both programs.
            if (bits(v[i]->state().impactSpeed) != after[1]) fail(who + "the impact speed (+0x80)");
            if (v[i]->stopFlags() != after[2]) fail(who + "+0x1ff");
            if (v[i]->aiFlags() != after[3]) fail(who + "+0x158");
            std::uint32_t wheels = 0;
            for (std::size_t k = 0; k < 4; ++k) {
                wheels |= std::uint32_t(v[i]->wheelContacts()[k]) << k;
                if (bits(v[i]->wheelVelocity()[k]) != after[5 + k]) fail(who + "a wheel's kick");
            }
            if (wheels != after[4]) fail(who + "the wheel contacts");
            const auto &morph = *cars[index[i]].morph;
            if (bits(morph.weight(0)) != after[9] || bits(morph.weight(1)) != after[10]) fail(who + "a damage weight");
            if (morph.morph->carPreparationArmed() != bool(after[11])) fail(who + "the deformation's gate");
            if (std::uint32_t(v[i]->contactState().sensorContactCount) != after[12]) fail(who + "the sensor count (+0x310)");
        }
        counts.bothDamaged += damaged[0] && damaged[1];
        if (host.events.size() != *after || !std::equal(host.events.begin(), host.events.end(), after + 1))
            fail("the calls or their order");
        for (std::size_t i = 0; i < 2; ++i)
            v[i]->contactState().driver = nullptr;
        ++counts.contacts;
    }
    return counts.contacts;
}

void damageRows(Counts &counts) {
    auto rig = og756::carRig(13107, 0);
    RetailVehicle &v = *rig->vehicle;
    auto player = std::make_shared<RetailLevelObject>(rig->level), other = std::make_shared<RetailLevelObject>(rig->level);
    for (const auto &r : reviewDamage) {
        rig->host.playerIdentity = r[2] ? player.get() : nullptr;
        if (std::uint32_t(r[0]) & 4u) // the only bit of +4 that is read; stopDriving sets it, startDriving clears it
            v.stopDriving();
        else
            v.startDriving();
        v.setDriver(r[1] == 1 ? player.get() : r[1] == 2 ? other.get() : nullptr, nullptr);
        v.setHealth(std::int32_t(r[3]));
        v.applyDamage(std::int32_t(r[4]));
        require(v.getHealth() == r[5], "OG-756 review: applyDamage differs from the original");
        ++counts.damages;
    }
    v.setDriver(nullptr, nullptr);
}

void stageRows(Counts &counts) {
    for (const auto &scenario : reviewStages) {
        auto rig = og756::carRig(13107, 0, scenario.maxHealth);
        RetailVehicle &v = *rig->vehicle;
        if (!scenario.named) // as a car that a SpawnPoint puts on the street
            v.releaseName();
        require(v.getMaxHealth() == scenario.maxHealth, "OG-756 review: the car's greatest health");
        v.setHealth(scenario.maxHealth);
        rig->host.nodes = scenario.nodes;
        auto playerObject = std::make_shared<RetailLevelObject>(rig->level);
        rig->host.playerIdentity = playerObject.get();
        // The rows start +960 at 0, the port at -5000 (VEHICLE.md "The wreck of a car that was never repaired"). The 5 seconds
        // pass here at once when the car is a wreck; until then the port's +960 is 5000 less.
        std::int32_t early = 5000;
        for (const auto &frame : scenario.frames) {
            const auto fail = [&](const char *what) {
                throw std::runtime_error("OG-756 review stage frame " + std::to_string(counts.frames) + ": " + what +
                                         " differs from the original");
            };
            if (frame.in[0] != -1000000)
                v.setHealth(frame.in[0]);
            rig->host.channel = frame.in[2];
            if (frame.in[3]) {
                v.postExplosion();
                if (!scenario.named && early) {
                    v.update(early);
                    early = 0;
                }
            }
            rig->log.clear();
            v.update(frame.in[1]);
            const auto s = v.state();
            const std::array<std::uint32_t, 7> after{std::uint32_t(v.getHealth()), std::uint32_t(v.contactState().rocketContactWord924),
                                                     s.skidSoundPlaying, s.damageTexture, s.exploding, std::uint32_t(s.fadeTimer + early),
                                                     v.flags() & 0x800u};
            constexpr const char *names[]{"health", "+924", "+793", "+420", "+900", "+960", "+4 bit 0x800"};
            for (std::size_t i = 0; i < after.size(); ++i)
                if (after[i] != frame.after[i])
                    fail(names[i]);
            auto expected = frame.calls.begin();
            auto from = rig->log.begin();
            if (expected != frame.calls.end() && *expected == 900u) { // Vehicle::explode, whose own calls OG-109 compares
                ++expected;
                from = std::find(rig->log.begin(), rig->log.end(), 65u);
                if (from == rig->log.end() || std::find(from, rig->log.end(), 66u) == rig->log.end())
                    fail("the explosion");
                from = std::search(from, rig->log.end(), expected, frame.calls.end());
            }
            if (std::size_t(rig->log.end() - from) < std::size_t(frame.calls.end() - expected) ||
                !std::equal(expected, frame.calls.end(), from))
                fail("the calls or their order");
            ++counts.frames;
        }
    }
}

// Collisions alone, through the physics: a car driven against a wall again and again smokes below 0.3 of its health, burns at 0
// and explodes when it has burnt for 5 seconds. Nothing but contacts takes health from it.
struct Wreck {
    int hits = 0, smokeHealth = 0, burnt = 0;
};
Wreck wreck() {
    auto rig = og756::carRig(13107, 0);
    RetailVehicle &v = *rig->vehicle;
    rig->host.nodes = 63;
    auto playerObject = std::make_shared<RetailLevelObject>(rig->level);
    rig->host.playerIdentity = playerObject.get();
    v.setDriver(playerObject.get(), &rig->physics.contacts.playerOwnerState);
    rig->host.playerCar = &v;
    v.startDriving();
    struct Vehicles final : RetailWorldVehicles {
        RetailVehicle &v;
        explicit Vehicles(RetailVehicle &x) : v(x) {}
        std::size_t size() const override { return 1; }
        void updateFrame(std::size_t, std::int32_t elapsed) override { v.update(elapsed); }
        void updatePhysics(std::size_t, float seconds) override { v.updatePhysic(seconds); }
        void synchronizePhysics(std::size_t) override { v.stepPhysic(); }
    } vehicles{v};
    const auto front = v.getFront(), from = v.getPosition();
    RetailPhysicsBodyData wallData{};
    wallData.heightsCm = {-100000.0f, 100000.0f, 0.0f, 0.0f};
    b2BodyDef body;
    body.userData = &wallData;
    body.position.Set((from[0] + front[0] * 3000.0f) / 100.0f, (from[1] + front[1] * 3000.0f) / 100.0f);
    body.angle = std::atan2(front[1], front[0]);
    b2Body *const wall = rig->physics.world.CreateBody(&body);
    b2PolygonDef box;
    box.SetAsBox(1.0f, 20.0f);
    wall->CreateShape(&box);
    RetailWorldStepState state;
    RetailWorldUpdate update(rig->physics.world, state);
    const auto has = [&](std::uint32_t code) { return std::find(rig->log.begin(), rig->log.end(), code) != rig->log.end(); };
    const Log smoke{21u, nodeId(Node::repairGlass), 1u}, fire{21u, nodeId(Node::repairLight), 1u};
    const auto shows = [&](const Log &row) { return std::search(rig->log.begin(), rig->log.end(), row.begin(), row.end()) != rig->log.end(); };
    const b2Vec2 start = v.body()->GetPosition();
    const float angle = v.body()->GetAngle();
    const float dx = front[0], dy = front[1];
    Wreck result;
    int elapsedDead = 0;
    for (int frame = 0; frame < 20000; ++frame) {
        if (frame % 120 == 0 && v.getHealth() > 0) { // back to the start, at 25 m/s towards the wall
            v.body()->SetXForm(start, angle);
            v.body()->SetLinearVelocity(b2Vec2(dx * 25.0f, dy * 25.0f));
            v.body()->SetAngularVelocity(0.0f);
        }
        if (v.getHealth() > 0)
            v.accelerate(1.0f);
        rig->log.clear();
        const std::int32_t before = v.getHealth();
        const auto seen = rig->physics.contacts.collisions;
        state.accumulatorSeconds = 0;
        update.advance(17, vehicles);
        if (rig->physics.contacts.collisions == seen)
            require(v.getHealth() == before || v.state().exploding, "OG-756 review: health lost without a contact");
        else if (v.getHealth() < before)
            ++result.hits;
        // Update runs before the physics of a frame, so it saw `before`.
        const bool dead = before <= 0, low = float(before) / float(v.getMaxHealth()) < 0.3f;
        require(shows(fire) == dead, "OG-756 review: the fire does not follow the health");
        require(shows(smoke) == low, "OG-756 review: the smoke does not follow the health");
        if (low && !result.smokeHealth)
            result.smokeHealth = before;
        if (dead)
            elapsedDead += 17;
        if (has(65u)) {
            result.burnt = elapsedDead;
            require(has(66u) && v.state().exploding && v.getHealth() == 0, "OG-756 review: the explosion");
            break;
        }
        require(!v.state().exploding, "OG-756 review: exploding without the explosion's calls");
    }
    require(result.hits > 3 && result.smokeHealth > 0 && result.burnt > 4999 && result.burnt <= 4999 + 17,
            "OG-756 review: collisions alone did not take the car through smoke and fire to the explosion: " + std::to_string(result.hits) +
                " hits, health " + std::to_string(v.getHealth()) + ", smoke at " + std::to_string(result.smokeHealth) + ", fire " +
                std::to_string(elapsedDead) + " ms");
    rig->physics.world.DestroyBody(wall);
    return result;
}

Counts run() {
    Counts counts;
    contactRows(counts);
    require(counts.bothDamaged > 40, "OG-756 review: the contacts that cost both cars health");
    damageRows(counts);
    stageRows(counts);
    return counts;
}
} // namespace og756review

int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--dump-assets") {
            dumpAssets(argv[2]);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--trace") {
            const int index = std::stoi(argv[2]);
            run(originalScenarios[index], true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--trace109") {
            run109(originalScenarios109[std::stoi(argv[2])], true);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--og756-axes") {
            og756::rows(true);
            return 0;
        }
        contracts();
        og252();
        const std::size_t contactRows = og756::rows(false);
        const og756::Drive wall = og756::intoAWall();
        std::cout << "OG-756 ContactListener::Add into Vehicle::collision matched original execution: " << contactRows
                  << " contacts; a car driven into a wall: hit at " << wall.fastest << " km/h, " << wall.lost << " health lost.\n";
        const auto review = og756review::run();
        const auto wrecked = og756review::wreck();
        std::cout << "OG-756 review: " << review.contacts << " more contacts (" << review.bothDamaged << " cost both cars health), "
                  << review.damages << " applyDamage rows and " << review.frames << " Vehicle::Update stage frames matched; "
                  << wrecked.hits << " collisions alone wrecked a car: smoke at " << wrecked.smokeHealth << ", exploded after "
                  << wrecked.burnt << " ms of fire.\n";
        const auto og175Counts = og175::run();
        const std::size_t disableRows = og308::run();
        og336UnboundDisable();
        const std::size_t cleanTargetChecks = og613();
        og726();
        const std::size_t enableRows = og329::run();
        const std::size_t spawnRows = og339::run();
        const std::size_t bodyNodeRows = og360::run();
        const std::size_t doorWordRows = og606::run();
        const std::size_t math = mathRows();
        std::size_t loads = 0;
        if (argc == 3 && std::string(argv[1]) == "--assets")
            loads = assetLoads(argv[2]);
        std::uint64_t words = 0, frames = 0;
        for (std::size_t i = 0; i < std::size(originalScenarios); ++i) {
            const auto &s = originalScenarios[i];
            const auto out = run(s, false);
            require(out.loadHash == s.loadHash, std::string("Load field mismatch: ") + s.name);
            require(out.createHash == s.createHash, std::string("CreateBody/CreateWheels mismatch: ") + s.name);
            for (int f = 0; f < s.frames; ++f)
                if (out.frameHashes[f] != originalFrameHashes[i][f]) {
                    char m[160];
                    std::snprintf(m, sizeof m, "UpdatePhysic/Step/stepPhysic mismatch: scenario %zu frame %d", i, f);
                    throw std::runtime_error(m);
                }
            words += out.words;
            frames += s.frames;
        }
        std::uint64_t words109 = 0, frames109 = 0, teardown109 = 0, scenarios142 = 0, frames142 = 0, words142 = 0;
        for (std::size_t i = 0; i < std::size(originalScenarios109); ++i) {
            const auto &t = originalScenarios109[i];
            const auto out = run109(t, false);
            for (int f = 0; f < t.frames; ++f)
                if (out.frameHashes[f] != t.frameHashes[f]) {
                    char m[200];
                    std::snprintf(m, sizeof m, "Vehicle::Update/step/AI mismatch: %s frame %d", t.label, f);
                    throw std::runtime_error(m);
                }
            require(out.teardown.size() == std::size_t(t.teardownCount) &&
                        std::equal(out.teardown.begin(), out.teardown.end(), t.teardown),
                    std::string("notifyHitNPCofDespawn/~Vehicle order mismatch: ") + t.label);
            words109 += out.words;
            frames109 += t.frames;
            teardown109 += out.teardown.size();
            if (t.randomCount || t.pathPoints) { // OG-142 AI-driven rows
                ++scenarios142;
                frames142 += t.frames;
                words142 += out.words;
            }
        }
        int deathWaterScenarios = 0;
        // The death water under any wheel or the body: the original compares the five PhysicInfo words alike
        // (0x313bfc, 0x313c06, 0x313c12, 0x313c1e, 0x313c2a), so its "death-water" rows, recorded with the material
        // under slot 0 and matched above, hold for the other four.
        for (std::size_t i = 0; i < std::size(originalScenarios109); ++i) {
            auto t = originalScenarios109[i];
            if (std::string(t.label) != "death-water")
                continue;
            for (std::uint32_t slot = 1; slot < 5; ++slot) {
                // The two runs differ only in which of the two slots has the death water; the other has the road.
                const auto under = [&](std::uint32_t wet, std::uint32_t dry) {
                    std::vector<OriginalEvent> events(t.events, t.events + t.eventCount);
                    require(events.back().kind == 13 && events.back().a == 0 && events.back().b == 7,
                            "death-water: its last event is the material");
                    events.back().a = wet;
                    auto road = events.back();
                    road.a = dry;
                    road.b = 0;
                    events.push_back(road);
                    auto other = t;
                    other.events = events.data();
                    other.eventCount = static_cast<int>(events.size());
                    return run109(other, false).frameHashes;
                };
                require(under(slot, 0) == under(0, slot),
                        "Vehicle::Update: death water under PhysicInfo " + std::to_string(slot));
            }
            ++deathWaterScenarios;
        }
        require(deathWaterScenarios == 1, "the death-water scenario");
        std::cout << "Vehicle::UpdatePhysic light tail: " << lightTail() << " frames.\n";
        raceSpeed();
        pursuitRanges();
        pursuerIsNear();
        // OG-356 review: a replayed explode raises EvVehicleDestroyed before its +421 store (0x31328e < 0x3132b2).
        require(Host::freshExplodeRecords > 0, "a replayed Vehicle::explode raised EvVehicleDestroyed with +421 still 0");
        std::cout << "Vehicle physics matched original execution: " << std::size(originalScenarios) << " scenarios, "
                  << frames << " frames, " << words << " compared words; " << loads
                  << " retail Load records; " << std::size(originalMath) << " quaternion/Euler rows (" << math
                  << " words).\n";
        std::cout << "Vehicle state machine matched original execution: " << std::size(originalScenarios109)
                  << " scenarios, " << frames109 << " frames, " << words109 << " compared words, " << teardown109
                  << " teardown words.\n";
        const auto grabbed = grab::vehicles();
        std::cout << "Vehicle grabSceneNode/dropSceneNode matched original execution: " << grabbed.steps
                  << " grab/drop steps, " << grabbed.logWords << " call words, " << grabbed.stateWords
                  << " state words.\n";
        std::cout << "AI driving (step, CheckDestination, _processAIFlags, AIManager controllers) matched original "
                     "execution: "
                  << scenarios142 << " of those scenarios, " << frames142 << " frames, " << words142
                  << " compared words.\n";
        std::cout << "Vehicle::disable matched original execution: " << std::size(og308::cases) << " scenarios, "
                  << disableRows << " compared rows.\n";
        std::cout << "Vehicle::enable matched original execution: " << std::size(og329::cases) << " scenarios, "
                  << enableRows << " compared rows.\n";
        std::cout << "Vehicle::OnSpawn / OnDespawn matched original execution: 7 scenarios, " << spawnRows
                  << " compared rows.\n";
        std::cout << "OG-175 Vehicle +511 bit 2 (collision 0x313820) and RetailDriveWellVehicleOf: "
                  << og175Counts.collisions << " scripted collisions, " << og175Counts.set << " set bit 2, "
                  << og175Counts.cleared << " cleared through the adapter.\n";
        std::cout << "OG-360 / OG-370 Vehicle body node read (Box2DUserInfo +4, CastRay detailed): " << bodyNodeRows
                  << " checks.\n";
        std::cout << "OG-606 Vehicle::Load +316 / +320 door words (0x3101d6..0x3101f8): " << doorWordRows
                  << " checks.\n";
        std::cout << "OG-613 Vehicle::cleanTargets 0x30a491 shared per-object bodies: " << cleanTargetChecks
                  << " checks.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
