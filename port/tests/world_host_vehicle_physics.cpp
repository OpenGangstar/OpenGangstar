// OG-197 (HOST_INVENTORY.md K09): RetailWorldVehiclePhysics, RetailVehicle::clean / setSpeed and
// RetailHeightController::init / setLaneOrdinalFromPosition against original execution
// (tests/world_host_vehicle_physics_original.inc, port/build/og197/og197_oracle.py: unicorn over the
// retail Vehicle::clean 0x310dcd, Vehicle::setSpeed 0x30bccd and PhysicAttributes::Init 0x3200f9),
// and the K09 RetailVehicleHost part over its native owners.
//
//   world_host_vehicle_physics_test            the checks
//   world_host_vehicle_physics_test --probe    the setSpeed fixtures' GetFront / GetPosition bits
//                                              (og197_oracle.py's second argument)
#include "world_host_vehicle_physics.h"

#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_character.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_random48.h"
#include "retail_scene.h"
#include "retail_scene_pool.h"
#include "retail_trail.h"
#include "retail_world.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
float number(std::uint32_t value) {
    float f;
    std::memcpy(&f, &value, sizeof f);
    return f;
}
std::uint32_t bits(float value) {
    std::uint32_t u;
    std::memcpy(&u, &value, sizeof u);
    return u;
}
#include "world_host_vehicle_physics_original.inc"
// OG-197 continuation (port/build/reviews/OG-197/cont/og197_cont_oracle.py): the light mount stretch
// of UpdatePhysic 0x30e964..0x30ea06, its 0x30e948 rear-damage test and Vehicle::enableSkinning 0x309171.
#include "world_host_vehicle_lights_original.inc"

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const std::string &message) {
    try {
        action();
    } catch (const std::logic_error &) {
        return;
    }
    throw std::runtime_error("expected a rejection: " + message);
}
[[noreturn]] void unused(const char *what) { throw std::logic_error(std::string("not part of OG-197: ") + what); }

using Log = std::vector<std::uint32_t>;
using Point = RetailHeightPoint;

// ---------------------------------------------------------------- terrain (PhysicAttributes arrays)
struct Terrain {
    CityMesh mesh;
    CityNavigation nav;
    std::unique_ptr<RetailHeightTerrain> context;
    Terrain(const std::vector<std::pair<std::vector<Point>, std::vector<std::uint16_t>>> &buffers, Point translation) {
        // One shared vertex array: buffer b's vertices are appended and its indices offset.
        nav.buffers.resize(buffers.size());
        for (std::size_t b = 0; b < buffers.size(); ++b) {
            const auto base = static_cast<std::uint16_t>(mesh.positions.size());
            mesh.positions.insert(mesh.positions.end(), buffers[b].first.begin(), buffers[b].first.end());
            std::vector<std::uint16_t> indices;
            for (auto i : buffers[b].second)
                indices.push_back(static_cast<std::uint16_t>(i + base));
            mesh.buffers.push_back({"", indices});
            const auto count = indices.size() / 3;
            nav.buffers[b].roadFlags.assign(count, 0);
            for (std::size_t i = 0; i < 8; ++i)
                nav.buffers[b].neighbors[i].assign(count, i < 6 ? UINT16_MAX : 0);
            nav.buffers[b].overlaps.resize(count);
        }
        nav.materialBuffers.fill(0);
        nav.cliffVertexKeys.resize(mesh.positions.size() * 2);
        context = std::make_unique<RetailHeightTerrain>(mesh, nav, translation);
    }
};
// The oracle's per-buffer vertex arrays (og197_oracle.py INIT_CASES / setspeed_cases), local
// indices per buffer.
using Buffers = std::vector<std::pair<std::vector<Point>, std::vector<std::uint16_t>>>;
const Buffers initBuffers[] = {
    {{{{0, 0, 0}, {100, 0, 0}, {0, 100, 0}}, {0, 1, 2}}},
    {{{{0, 0, 0}, {1, 1, 1}, {2, 2, 2}}, {0, 1, 2}},
     {{{-120.5f, 30.25f, 5.5f}, {410.0f, -77.0f, 18.75f}, {12.0f, 333.0f, -42.0f}, {7, 8, 9}, {1000, 2000, 300}},
      {3, 4, 0, 1, 2, 4, 0, 1, 2}}},
    {{{{10, 10, 10}, {20, 20, 20}, {30, 30, 30}}, {0, 1, 2}}},
    {{{{300, 300, 0}, {-300, 300, 40}, {300, -300, -40}, {-300, -300, 0}}, {0, 1, 2, 2, 1, 3}}},
};
const Point initTranslation[] = {{0, 0, 0}, {5000.0f, -2500.0f, 125.0f}, {0.5f, 0.25f, 0.125f}, {-1234.0f, 4321.0f, 17.0f}};
const std::uint16_t initMaterial[] = {0, 1, 0, 0}, initTriangle[] = {0, 3, 0, 3};
const Point initPosition[] = {{25, 25, 7}, {5100.5f, -2410.25f, 999999.0f}, {11, 12, 13}, {-1300.0f, 4300.0f, -5.0f}};
const Buffers speedBase = {{{{0, 0, 0}, {1000, 0, 0}, {0, 1000, 0}}, {0, 1, 2}}};
const Buffers speedTwo = {{{{1, 2, 3}, {4, 5, 6}, {7, 8, 10}}, {0, 1, 2}},
                          {{{-500, -500, 10}, {2500, -500, 30}, {-500, 2500, -20}, {2500, 2500, 0}}, {0, 1, 2, 2, 1, 3}}};

b2AABB bounds() {
    b2AABB b;
    b.lowerBound.Set(-2000.0f, -2000.0f);
    b.upperBound.Set(2000.0f, 2000.0f);
    return b;
}

// PhysicAttributes::Init 0x3200f9: every PhysicInfo[0] word the original writes, and the native
// state the original leaves (changed +0x3c, ground flags, the random-edge cursor).
std::size_t initCases() {
    std::size_t words = 0;
    for (std::size_t i = 0; i < std::size(originalInit); ++i) {
        const auto &o = originalInit[i];
        Terrain t(initBuffers[i], initTranslation[i]);
        b2World world(bounds(), b2Vec2(0, 0), true);
        for (bool previouslyChanged : {false, true}) {
            RetailHeightController height(*t.context, world, 1);
            if (previouslyChanged) // initializeSelected sets changed (+0x3c) and the cursor stays
                height.initializeSelected(0, {initMaterial[i], initTriangle[i]}, {1, 2, 3});
            auto before = height.state(0);
            height.init(initMaterial[i], initTriangle[i], initPosition[i]);
            const auto &s = height.state(0);
            const std::string label = std::string("PhysicAttributes::Init ") + o.label;
            require((o.words[0] & 0xffffu) == s.triangle.buffer && (o.words[2] & 0xffffu) == s.triangle.indexOffset,
                    label + ": buffer / index offset");
            require(s.selectedNode == &t.context->heightmapNode() && s.hasHeightmap, label + ": node = s_heightmap");
            for (std::size_t v = 0; v < 3; ++v)
                for (std::size_t k = 0; k < 3; ++k)
                    require(bits(s.vertices[v][k]) == o.words[3 + v * 3 + k], label + ": vertex word");
            for (std::size_t k = 0; k < 3; ++k) {
                require(bits(s.normal[k]) == o.words[12 + k], label + ": normal word");
                require(bits(s.cached[k]) == o.words[16 + k], label + ": cache word");
            }
            require(o.words[15] == 0xa5a5a5a5u && s.changed == before.changed, label + ": +0x3c changed not written");
            require(o.words[19] == 0xa5a5a5a5u && o.words[20] == 0xa5a5a5a5u && o.words[21] == 0xa5a5a5a5u &&
                        s.randomEdge.laneOrdinal == before.randomEdge.laneOrdinal &&
                        s.randomEdge.edge == before.randomEdge.edge && s.onGround == before.onGround &&
                        s.wasOnGround == before.wasOnGround,
                    label + ": +0x4c..+0x57 (cursor, lane ordinal, flags) not written");
            words += 22;
        }
    }
    return words;
}

// ---------------------------------------------------------------- a Vehicle with its bodies
struct Attributes final : RetailVehiclePhysicAttributes { // the K45 stand-in: PhysicAttributes(5, body)
    RetailHeightController controller;
    Log *const &log; // the fixture host's current log
    Attributes(RetailHeightTerrain &t, b2World &w, b2Body &body, Log *const &l) : controller(t, w, 5, &body), log(l) {}
    ~Attributes() override {
        if (log) // ~PhysicAttributes0x321325, then operator delete: one native unique_ptr reset
            log->insert(log->end(), {6u, 4u, 3u});
    }
    std::uint16_t materialType(std::size_t) override { unused("materialType"); }
    bool hasHeightmap(std::size_t) override { unused("hasHeightmap"); }
    RetailVehiclePoint normal(std::size_t) override { unused("normal"); }
    float height(const RetailVehiclePoint &p, std::size_t slot, bool detailed) override {
        return controller.height(p, slot, detailed);
    }
    float heightFrom(std::size_t, const RetailVehiclePoint &, std::size_t) override { unused("heightFrom"); }
    bool isPositionOnJump(const RetailVehiclePoint &) override { unused("isPositionOnJump"); }
    std::int32_t jumpFlags() override { unused("jumpFlags"); }
    void setIsOnGround(std::size_t slot, bool value) override { controller.setGroundState(slot, value); }
    std::int32_t index() override { return controller.groupIndex() - 1; }
    bool infoFlag84(std::size_t) override { unused("infoFlag84"); }
    void setInfoFlag84(std::size_t, bool) override { unused("setInfoFlag84"); }
};
struct Controllers final : RetailVehicleAttributeControllers {
    RetailHeightController &heightController(RetailVehiclePhysicAttributes &a) override {
        return static_cast<Attributes &>(a).controller;
    }
};

// A RetailVehicleHost for the fixtures: the K09 methods forward to RetailWorldVehiclePhysics the way
// the K08 facade does; the Load / ~Vehicle boundaries the fixtures reach answer as the OG-108
// vehicle fixtures do; every other method is unused.
struct Host final : RetailVehicleHost {
    RetailHeightTerrain *terrain = nullptr;
    b2World *world = nullptr;
    RetailWorldVehiclePhysics *k09 = nullptr;
    Log *log = nullptr;
    // OG-273: the non-pooled Load block / tail and ~Vehicle's shadow forward to K09 (the K08 facade's
    // forwarding); off, they answer as the OG-108 fixtures (nothing).
    bool forwardLoad = false;
    std::vector<std::string> loadCalls;                         // rootRecord / constructAnimator / texture / skinning
    std::vector<std::shared_ptr<RetailActorSceneAnimator>> constructed;
    int repairTexture = 0, damageTexture = 0;                   // the driver ITexture identities
    struct Animator final : RetailActorSceneAnimator {
        void onBind(RetailActorSceneNode &) override {}
        void onUnbind(RetailActorSceneNode &) noexcept override {}
        void animateNode(RetailActorSceneNode &, std::uint32_t) override {}
    };
    struct SoundCallbacks final : CarSoundCallbacks {
        bool isSoundPlaying(int, int) override { unused("CarSounds"); }
        int play(int, bool, float, float) override { unused("CarSounds"); }
        void stop(int, int) override { unused("CarSounds"); }
        void setPitch(int, int, float) override { unused("CarSounds"); }
        void setVolume(int, int, float) override { unused("CarSounds"); }
    } soundCallbacks;
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &, int count, b2Body &body) override {
        require(count == 5, "Vehicle PhysicAttributes has five slots");
        return std::make_unique<Attributes>(*terrain, *world, body, log);
    }
    const RetailLevelObject *player() override { return nullptr; }
    RetailVehicle *playerVehicle() override { return nullptr; }
    void driftFinished() override { unused("driftFinished"); }
    void jumpFinished() override { unused("jumpFinished"); }
    void addDistanceDriven(float) override { unused("addDistanceDriven"); }
    void addCurrentDriftDistance(float) override { unused("addCurrentDriftDistance"); }
    void addCurrentJumpDistance(float) override { unused("addCurrentJumpDistance"); }
    void recordOnJump(std::int32_t) override { unused("recordOnJump"); }
    bool hasLightMounts(RetailVehicle &v) override { return k09->hasLightMounts(v); }
    float rearDamage(RetailVehicle &) override { unused("rearDamage"); }
    std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &v) override { return k09->lightMountOffsets(v); }
    void setLightMounts(RetailVehicle &, const RetailVehiclePoint &, const RetailVehiclePoint &) override {
        unused("setLightMounts");
    }
    void selectLights(RetailVehicle &, std::int32_t) override { unused("selectLights"); }
    void lightsOff(RetailVehicle &) override { unused("lightsOff"); }
    void siren(RetailVehicle &, bool) override { unused("siren"); }
    void loadScene(RetailVehicle &v, RetailActorScene &s, const CityVehicleDefinition &d) override {
        if (forwardLoad) {
            k09->loadScene(v, s, d);
            return;
        }
        // The loadUnpooledScene stand-in: Vehicle::Load's +324 / +676..+688 / +692 UID lookups.
        auto &root = s.root();
        v.bindSceneNodes(root.findUid("car_body-mesh-morpher-skin"),
                         {root.findUid("wheel_front_left-node"), root.findUid("wheel_front_right-node"),
                          root.findUid("wheel_back_left-node"), root.findUid("wheel_back_right-node")},
                         root.findUid("car_body-node"));
    }
    void finishLoadScene(RetailVehicle &v, RetailActorScene &s) override {
        if (forwardLoad)
            k09->finishLoadScene(v, s);
    }
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &name) override {
        loadCalls.push_back("constructAnimator " + name);
        constructed.push_back(std::make_shared<Animator>());
        return constructed.back();
    }
    const void *animatorTimeline(RetailActorSceneAnimator &) override { return nullptr; }
    const void *texture(const std::string &name) override {
        if (!forwardLoad)
            unused("texture");
        loadCalls.push_back("texture " + name);
        return name == "./car_texture.tga" ? &repairTexture : name == "./car_texture_damage.tga" ? &damageTexture
                                                                                                 : nullptr;
    }
    void *rootRecord(RetailActorScene &) override {
        if (!forwardLoad)
            unused("rootRecord");
        loadCalls.push_back("rootRecord");
        return nullptr; // a scene without a CarFactory morph record (grabSceneNode stores NULL too)
    }
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &, RetailActorScene &) override {
        unused("sceneOperations");
    }
    RetailScenePoolFactory &gameFactory() override { unused("gameFactory"); }
    CarSoundCallbacks &carSoundCallbacks() override { return soundCallbacks; }
    bool hasNode(RetailVehicle &, RetailVehicleNode n) override { return n == RetailVehicleNode::shadow; }
    void setVisible(RetailVehicle &, RetailVehicleNode n, bool v) override {
        require(n == RetailVehicleNode::shadow, "only the shadow node is shown / hidden");
        if (log)
            log->insert(log->end(), {5u, std::uint32_t(v)});
    }
    void setMaterialType(RetailVehicle &, RetailVehicleNode, std::int32_t) override { unused("setMaterialType"); }
    void setMaterialFlag(RetailVehicle &, RetailVehicleNode, std::int32_t, bool) override { unused("setMaterialFlag"); }
    void setAlpha(RetailVehicle &, RetailVehicleNode, std::uint8_t, std::int32_t) override { unused("setAlpha"); }
    void setColor(RetailVehicle &, RetailVehicleNode, std::uint32_t, std::int32_t) override { unused("setColor"); }
    void setMaterialFiltering(RetailVehicle &, RetailVehicleNode, bool, bool) override { unused("setMaterialFiltering"); }
    void setBodyTexture(RetailVehicle &, bool) override { unused("setBodyTexture"); }
    void resetTransform(RetailVehicle &, RetailVehicleNode) override { unused("resetTransform"); }
    std::optional<RetailVehicleTimeline> timeline(RetailVehicle &, RetailVehicleNode) override { unused("timeline"); }
    void jumpTimeline(RetailVehicle &, RetailVehicleNode, std::int32_t) override { unused("jumpTimeline"); }
    void setTimelineScale(RetailVehicle &, RetailVehicleNode, float) override { unused("setTimelineScale"); }
    void enableSkinning(RetailVehicle &, bool b) override {
        if (!forwardLoad) // the fixture's +324 is a plain mesh node, not a CSkinnedMeshSceneNode
            unused("enableSkinning");
        loadCalls.push_back(std::string("enableSkinning ") + (b ? "1" : "0"));
    }
    void toggleInterior(RetailVehicle &v, bool b) override { k09->toggleInterior(v, b); }
    void enableBackfaceCulling(RetailVehicle &v, bool b) override { k09->enableBackfaceCulling(v, b); }
    void startExplosionAnimation(RetailVehicle &) override { unused("startExplosionAnimation"); }
    void removeExplosionAnimation(RetailVehicle &) override { unused("removeExplosionAnimation"); }
    void resetLights(RetailVehicle &) override { unused("resetLights"); }
    void setWheelsVisible(RetailVehicle &v, bool b) override { k09->setWheelsVisible(v, b); }
    void setDoorSoundSuppression(RetailVehicle &, std::int32_t) override { unused("setDoorSoundSuppression"); }
    bool isDoorOpened(RetailVehicle &, bool) override { unused("isDoorOpened"); }
    bool doorInTransition(RetailVehicle &, bool) override { unused("doorInTransition"); }
    void closeDoor(RetailVehicle &, bool) override { unused("closeDoor"); }
    bool isSoundPlaying(std::int32_t) override { unused("isSoundPlaying"); }
    std::int32_t playSound(std::int32_t, bool, bool) override { unused("playSound"); }
    void stopSound(std::int32_t) override {} // ~Vehicle _cleanupSounds (no Player)
    std::int32_t lrand48() override { return k09->lrand48(); }
    void saveAndStopRadio(RetailVehicle &) override {}
    std::int32_t carSoundMode(RetailVehicle &v) override { return k09->carSoundMode(v); }
    void stopCarSounds(RetailVehicle &) override {}
    void updateCarSounds(RetailVehicle &, float, std::uint32_t) override {}
    std::uint32_t realTime() override { return k09->realTime(); }
    void killPlayer() override { unused("killPlayer"); }
    void vehicleDestroyed(RetailVehicle &) override {}
    void raiseVehicleEvent(RetailVehicle &, std::int32_t) override { unused("raiseVehicleEvent"); }
    void displayOnMinimap(RetailVehicle &, bool, bool) override { unused("displayOnMinimap"); }
    void taggedKilled() override { unused("taggedKilled"); }
    void recordVehicleSpeed(std::int32_t) override { unused("recordVehicleSpeed"); }
    void recordDamage(std::int32_t) override { unused("recordDamage"); }
    void recordDestroyedVehicle(RetailVehicle &) override { unused("recordDestroyedVehicle"); }
    bool blockingCommandsSkipped() override { unused("blockingCommandsSkipped"); }
    void drawExplosion(const RetailVehiclePoint &, const RetailVehiclePoint &) override { unused("drawExplosion"); }
    void applyExplosionDamage(RetailVehicle &, const RetailVehiclePoint &, float, std::int32_t) override {
        unused("applyExplosionDamage");
    }
    std::vector<RetailCharacterLastHitVehicle *> characterLastHitVehicles() override {
        return k09->characterLastHitVehicles();
    }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override { return k09->playerLastHitVehicle(); }
    const RetailVehicle *playerMoveTarget() override { unused("playerMoveTarget"); }
    void playerLeaveDestroyedVehicle() override { unused("playerLeaveDestroyedVehicle"); }
    void playerStopMovingTo() override { unused("playerStopMovingTo"); }
    void destroyCarSounds(RetailVehicle &) override {}
    void dropExplosionAnimator(RetailVehicle &) override {}
    void removeShadow(RetailVehicle &v) override {
        if (forwardLoad)
            k09->removeShadow(v);
    }
    void vehicleDeactivated(RetailVehicle &v) override { k09->vehicleDeactivated(v); }
    void startCarSounds(RetailVehicle &v) override { k09->startCarSounds(v); }
    void setNodePosition(RetailVehicle &, RetailVehicleNode, const RetailVehiclePoint &) override {
        unused("setNodePosition");
    }
    void setNodeRotation(RetailVehicle &v, RetailVehicleNode n, const RetailSceneQuaternion &q) override {
        k09->setNodeRotation(v, n, q);
    }
    void stopSoundChannel(std::int32_t, std::int32_t, std::int32_t) override { unused("stopSoundChannel"); }
    void setSoundSourcePosition(std::int32_t, std::int32_t, const RetailVehiclePoint &) override {
        unused("setSoundSourcePosition");
    }
    bool canSeeLevelObject(RetailVehicle &, RetailLevelObject &, RetailVehiclePoint &) override {
        unused("canSeeLevelObject");
    }
    float objectSpeed(RetailLevelObject &) override { unused("objectSpeed"); }
    std::int32_t randomizerRand() override { unused("randomizerRand"); }
    const RetailLevelObject *playerUnknown312() override { unused("playerUnknown312"); }
    bool playerUnknown372() override { unused("playerUnknown372"); }
    RetailTrailManager &trailManager() override { return k09->trailManager(); }
    void setTimelineLoop(RetailVehicle &, RetailVehicleNode, bool) override { unused("setTimelineLoop"); }
    void addPooledChild(RetailVehicle &, RetailActorSceneNode &, RetailActorScene &) override {
        unused("addPooledChild");
    }
};

// ---- the level-object world (as the OG-108 vehicle fixtures build it)
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { unused("player target"); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override { unused("createFromMetatype"); }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t now = 4242;
    std::uint32_t getRealTime() override { return now; }
};
std::shared_ptr<const RetailActorSceneSource> carSource(bool wheels, bool doors = false) {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "og197_car.bdae";
    m.materialCatalog = {{"material", CityMaterial{}}};
    CityMesh mesh;
    mesh.name = "car_body-mesh-morpher-skin";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"symbol", {0, 1, 2}});
    mesh.rawBoundsCm = {{{-90, -230, 0}, {90, 230, 140}}};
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
    if (wheels) {
        m.nodes.push_back(node("wheel_front_left-node", {80, 140, 30}));
        m.nodes.push_back(node("wheel_front_right-node", {-80, 140, 30}));
        m.nodes.push_back(node("wheel_back_left-node", {80, -130, 30}));
        m.nodes.push_back(node("wheel_back_right-node", {-80, -130, 30}));
    }
    if (doors) { // OG-273: the non-pooled Load block's door dummies, interior and shadow
        CityMaterial shadowMaterial; // decoded with 0x400 / 0x200 on, so the block's clears are observable
        shadowMaterial.state.setFlag(0x400, true);
        shadowMaterial.state.setFlag(0x200, true);
        m.materialCatalog.push_back({"shadow-material", shadowMaterial});
        CityMesh shadowMesh = mesh;
        shadowMesh.name = "shadow-mesh";
        m.meshes.push_back(shadowMesh);
        m.nodes.push_back(node("dummy_door_front_left-node", {150, 0, 50}));
        m.nodes.push_back(node("dummy_door_front_right-node", {-150, 0, 50}));
        m.nodes.push_back(node("interior-node", {0, 0, 40}));
        CityNode shadow = node("shadow-node", {0, 0, 0});
        shadow.parent = -1; // a scene root sibling: car_body-node's backface-culling recursion never reaches it
        shadow.geometry.push_back({"", "shadow-mesh", {{"", "", 1}}});
        shadow.instances.push_back({3, 0, "", "shadow-mesh", false});
        m.nodes.push_back(shadow);
    }
    m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    return result;
}
struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source;
    std::vector<std::shared_ptr<RetailActorScene>> made;
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        made.push_back(std::make_shared<RetailActorScene>(source));
        return made.back();
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        unused("constructNode");
    }
};
// DestroyBody observation: Box2D says goodbye to every shape of a destroyed body; the first shape of
// each body records it (code 3 with 0 main, 1 +636, 2 +640), preceded for the main body by code 4 0
// when its Box2DUserInfo is already deleted (NULL user data).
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
            if (bodies[i] == body) {
                if (i == 0 && !shape->GetBody()->GetUserData())
                    log->insert(log->end(), {4u, 0u});
                log->insert(log->end(), {3u, i});
            }
    }
};

// The K21 AIManager and the Vehicle's AI view: removeAI(Vehicle*) 0x340671 reads the view's object.
struct AiWorld final : RetailAiWorld {
    RetailAiObject player() override { unused("player"); }
    std::uint32_t playerFlags240() override { unused("playerFlags240"); }
    RetailAiObject playerVehicle() override { unused("playerVehicle"); }
    RetailAiPoint objectPosition(RetailAiObject) override { unused("objectPosition"); }
    RetailAiObject playerUnknown312() override { unused("playerUnknown312"); }
    RetailAiObject playerUnknown368() override { unused("playerUnknown368"); }
    bool playerUnknown372() override { unused("playerUnknown372"); }
    std::int32_t &wantedLevel() override { unused("wantedLevel"); }
    void processWantedLevel() override { unused("processWantedLevel"); }
    std::int32_t lrand48() override { unused("lrand48"); }
    RetailAiNpc *spawnNpcInVehicle(RetailAiVehicle &, std::int32_t, std::int32_t) override { unused("spawn"); }
    void gomRemove(RetailAiNpc &) override { unused("gomRemove"); }
    void gomAdd(RetailAiNpc &, std::int32_t) override { unused("gomAdd"); }
    void invalidAiType(std::int32_t) override { unused("invalidAiType"); }
    RetailAiNpc *npc(RetailAiObject) override { unused("npc"); }
    RetailAiVehicle *vehicle(RetailAiObject) override { unused("vehicle"); }
};
struct AiVehicle final : RetailAiVehicle {
    Log *log = nullptr;
    RetailLevelObject *viewed = nullptr;
    RetailAiObject object() override {
        log->insert(log->end(), {2u, 1u}); // removeAI(this): the view is this vehicle's
        return viewed;
    }
    std::int32_t kind240() override { unused("kind240"); }
    std::uint32_t &flags344() override { unused("flags344"); }
    RetailAiObject aiTarget() override { unused("aiTarget"); }
    void setAiTarget(RetailAiObject) override { unused("setAiTarget"); }
    float unknown188() override { unused("unknown188"); }
    float unknown780Value() override { unused("unknown780"); }
    void setAiSpeed(float) override { unused("setAiSpeed"); }
    RetailAiNpc *driver() override { unused("driver"); }
    void setDriver(RetailAiNpc *) override { unused("setDriver"); }
    RetailAiPoint position() override { unused("position"); }
    RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint &) override { unused("next"); }
    const RetailNpcPath *pathToFollow() override { unused("pathToFollow"); }
    void setCurrentWaypoint(std::int32_t) override { unused("setCurrentWaypoint"); }
    bool isLoopingOnPathToFollow() override { unused("isLooping"); }
    void wait(std::int32_t) override { unused("wait"); }
    void freeze() override { unused("freeze"); }
    void driveToLocation(const RetailAiPoint &, bool) override { unused("driveToLocation"); }
    void flee(const RetailAiPoint &) override { unused("flee"); }
    void clearOnAlert() override { unused("clearOnAlert"); }
    void stopSiren() override { unused("stopSiren"); }
};
struct Ai final : RetailSpawnAiBindings {
    RetailAiManager &aiManager;
    AiVehicle view;
    Log *log = nullptr;
    explicit Ai(RetailAiManager &m) : aiManager(m) {}
    RetailAiManager &manager() override {
        log->push_back(1u); // AIManager::getInstance
        return aiManager;
    }
    RetailAiNpc &npc(RetailLevelObject &) override { unused("npc view"); }
    RetailAiVehicle &vehicle(RetailLevelObject &o) override {
        view.viewed = &o;
        view.log = log;
        return view;
    }
};
// OG-274: the K23 owner of the Character +196 words (recorded; the production one is
// RetailWorldContactCharacters, tests/world_host_contacts.cpp).
struct LastHit final : RetailVehicleLastHitCharacters {
    // A recorded Character +196 word (OG-302: loaded and cleared directly by the walk).
    struct Word final : RetailCharacterLastHitVehicle {
        RetailPhysicsOwnerState **word = nullptr;
        RetailPhysicsOwnerState *lastHitVehicleIdentity() override { return *word; }
        void clearLastHitVehicle() override { *word = nullptr; }
    };
    std::vector<RetailPhysicsOwnerState *> npcs;
    RetailPhysicsOwnerState *player = nullptr;
    std::vector<std::string> calls;
    std::vector<Word> npcWords;
    Word playerWord;
    std::vector<RetailCharacterLastHitVehicle *> npcLastHitVehicles() override {
        calls.push_back("npcs");
        npcWords.assign(npcs.size(), Word{});
        std::vector<RetailCharacterLastHitVehicle *> words;
        for (std::size_t k = 0; k < npcs.size(); ++k) {
            npcWords[k].word = &npcs[k];
            words.push_back(&npcWords[k]);
        }
        return words;
    }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override {
        calls.push_back("player");
        playerWord.word = &player;
        return playerWord;
    }
};
struct Seats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override { unused("seat vehicle"); }
};
// EvVehicleDeactivated observer (code 7: RetailAiEvent?, id, subject == vehicle?).
struct Deactivated final : RetailEventReceiver {
    Log *log = nullptr;
    const RetailLevelObject *vehicle = nullptr;
    std::size_t count = 0;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        ++count;
        const auto *ai = dynamic_cast<const RetailAiEvent *>(&event);
        if (log)
            log->insert(log->end(), {7u, ai ? 1u : 0u, std::uint32_t(event.eventId()), ai && ai->subject() == vehicle});
    }
};

// The BMW words of the OG-108 fixtures (Structs::Car +72.. +224); [0] is the kind (+240), [22]
// the +160 maximum speed word.
const std::int32_t bmwWords[39] = {0, 20000, 12343, 0, 5000, 4000, 4, 290, 6000, 0, 98304, 0, 98304,
                                   0, 500, 0, 460, 0, 250, 1400, 820, 500, 150, 600, 4000, 0,
                                   2, 524288, 327680, 1310720, 2621440, 32768, 81920, 65536, 26214, 45,
                                   32, 24, 203};

struct Rig {
    Log log;
    std::unique_ptr<Terrain> terrain;
    Goodbye goodbye;
    b2World world{bounds(), b2Vec2(0.0f, 0.0f), true};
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
    RetailEventManager events;
    RetailAiEventManagerBinding aiEvents{events};
    AiWorld aiWorld;
    RetailAiManager aiManager{aiEvents, aiWorld};
    Ai ai{aiManager};
    Controllers controllers;
    LastHit lastHit;
    RetailRandom48 random;
    std::unique_ptr<RetailTrailManager> trails;
    Deactivated deactivated;
    Seats seats;
    RetailPlayerObject *playerObject = nullptr;
    RetailWorldVehiclePhysics k09{RetailWorldVehiclePhysicsOwners{
        ai, aiWorld, seats, controllers, [this]() -> RetailEventManager & { return events; },
        [this]() { return trails.get(); }, random, [this]() { return playerObject; },
        [this]() -> RetailScenePoolTimer & { return timer; }, lastHit}};
    Host host;
    std::shared_ptr<RetailVehicle> vehicle;
    std::string leftDoorText, rightDoorText; // Structs::Car +132 / +172 (init768 / init772)
    Rig(const Buffers &buffers, Point translation, bool wheels) {
        terrain = std::make_unique<Terrain>(buffers, translation);
        tables.setup();
        metatypes.records.resize(8);
        auto &record = metatypes.records[7];
        record.type = 3;
        record.name = "BMW";
        record.sourceNameLength = 3;
        factory.source = carSource(wheels);
        world.SetDestructionListener(&goodbye);
        host.terrain = terrain->context.get();
        host.world = &world;
        host.k09 = &k09;
        ai.log = &log;
        events.attach(21, &deactivated);
    }
    ~Rig() {
        host.log = nullptr;
        goodbye.log = nullptr;
        vehicle.reset();
    }
    RetailVehicle &load(std::int32_t kind, std::int32_t speedWord, const RetailVehiclePoint &position,
                        const RetailVehiclePoint &rotation) {
        vehicle = std::make_shared<RetailVehicle>(level, world, host);
        CityVehicleDefinition d{};
        d.name = "BMW";
        d.model = "og197_car.bdae";
        d.objectFields = {3, 0, 400, 46};
        d.poolSize = 1;
        d.position = position;
        d.rotation = rotation;
        d.scale = {1, 1, 1};
        std::copy(std::begin(bmwWords), std::end(bmwWords), d.vehicleWords.begin());
        d.vehicleWords[0] = kind;
        d.vehicleWords[22] = speedWord;
        for (std::uint32_t offset : {84u, 108u, 116u})
            d.textFields[offset] = "";
        d.textFields[132] = leftDoorText;
        d.textFields[172] = rightDoorText;
        vehicle->load(d, 3, factory);
        deactivated.vehicle = vehicle.get();
        return *vehicle;
    }
};

const RetailVehiclePoint speedPositions[] = {
    {1000.0f, -500.0f, 50.0f}, {250.0f, -75.0f, 10.0f}, {1500.0f, 1400.0f, 50.0f}, {-1200.0f, 300.0f, -20.0f}};
const RetailVehiclePoint speedRotations[] = {
    {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 30.0f}, {0.0f, 0.0f, -135.0f}, {0.0f, 0.0f, 90.0f}};

void probe() {
    for (std::size_t i = 0; i < std::size(speedPositions); ++i) {
        Rig rig(speedBase, {0, 0, 0}, true);
        auto &v = rig.load(1, 90, speedPositions[i], speedRotations[i]);
        const auto f = v.getFront(), p = v.getPosition();
        std::printf("front %08x %08x %08x %08x %08x %08x\n", bits(f[0]), bits(f[1]), bits(f[2]), bits(p[0]), bits(p[1]),
                    bits(p[2]));
    }
}

// Vehicle::setSpeed 0x30bccd through RetailWorldVehiclePhysics::setSpeed (the K45 controller).
std::size_t setSpeedCases() {
    std::size_t words = 0;
    for (const auto &o : originalSetSpeed) {
        const auto fixture = std::string(o.label).back() - '0';
        Rig rig(o.twoBuffers ? speedTwo : speedBase, {o.translation[0], o.translation[1], o.translation[2]}, true);
        auto &v = rig.load(o.kind, o.speedWord, speedPositions[fixture], speedRotations[fixture]);
        const auto front = v.getFront(), position = v.getPosition();
        for (std::size_t k = 0; k < 3; ++k)
            require(bits(front[k]) == bits(o.front[k]) && bits(position[k]) == bits(o.position[k]),
                    std::string("setSpeed fixture GetFront / GetPosition: ") + o.label);
        rig.terrain->nav.buffers[o.buffer].roadFlags.at(o.offset / 3) = o.wrongWay;
        auto &info = rig.controllers.heightController(*v.physicAttributesObject());
        info.init(o.buffer, o.offset, position);
        v.setAiSpeed(o.aiSpeed);
        const float before124 = v.motionState().velocity[2];
        rig.k09.setSpeed(v);
        const std::string label = std::string("Vehicle::setSpeed ") + o.label;
        const auto state = v.state();
        std::vector<std::uint32_t> got{bits(v.aiSpeed()), bits(state.speed), bits(v.unknown780())};
        for (b2Body *b : {v.body(), v.frontWheelBody(), v.rearWheelBody()}) {
            got.push_back(bits(b->GetLinearVelocity().x));
            got.push_back(bits(b->GetLinearVelocity().y));
        }
        got.push_back(bits(v.motionState().velocity[0]));
        got.push_back(bits(v.motionState().velocity[1]));
        require(o.words[11] == 0xa5a5a5a5u && bits(v.motionState().velocity[2]) == bits(before124),
                label + ": +124 not written");
        got.push_back(o.words[11]);
        got.push_back(info.state(0).randomEdge.laneOrdinal);
        for (std::size_t k = 0; k < 13; ++k)
            if (got[k] != o.words[k]) {
                char m[200];
                std::snprintf(m, sizeof m, "%s: word %zu native %08x original %08x", label.c_str(), k, got[k], o.words[k]);
                throw std::runtime_error(m);
            }
        words += 13;
    }
    return words;
}

// Vehicle::clean 0x310dcd through RetailWorldVehiclePhysics::clean.
std::size_t cleanCases() {
    std::size_t words = 0;
    for (const auto &o : originalClean) {
        const std::string label = std::string("Vehicle::clean ") + o.label;
        const bool body = std::string(o.label) != "no body", wheels = std::string(o.label) == "full";
        Rig rig(speedBase, {0, 0, 0}, wheels);
        if (body) {
            rig.load(1, 90, speedPositions[0], speedRotations[0]);
        } else {
            // A spawn-pool Vehicle before WarmUp / grabSceneNode: no body was created.
            rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.world, rig.host);
            rig.deactivated.vehicle = rig.vehicle.get();
        }
        auto &target = *rig.vehicle;
        require(body == (target.body() != nullptr) && wheels == (target.frontWheelBody() != nullptr),
                label + ": fixture bodies");
        rig.goodbye.bodies = {target.body(), target.frontWheelBody(), target.rearWheelBody()};
        rig.goodbye.log = &rig.log;
        rig.host.log = &rig.log;
        rig.deactivated.log = &rig.log;
        rig.k09.clean(target);
        rig.goodbye.log = nullptr;
        rig.host.log = nullptr;
        rig.deactivated.log = nullptr;
        const Log expected(o.log, o.log + o.count);
        require(rig.log == expected, label + ": call order");
        require(!target.body() && !target.frontWheelBody() && !target.rearWheelBody() &&
                    !target.physicAttributesObject(),
                label + ": bodies and PhysicAttributes released");
        // A second clean has no body: only removeAI.
        rig.log.clear();
        rig.host.log = &rig.log;
        rig.k09.clean(target);
        rig.host.log = nullptr;
        require(rig.log == Log({1u, 2u, 1u}), label + ": clean without a body is removeAI only");
        words += o.count;
    }
    return words;
}

// UpdatePhysic 0x30e964..0x30ea06: quaternion::set 0x2185c9(-rot(+148), -rot(+152), 0) times
// (+856 + (0, 0, spring[3].offset)) and (+868 + (0, 0, spring[2].offset)), then +848 / +852 vt+0xb4
// setPosition, as RetailVehicle::updatePhysic computes them for setLightMounts. And its 0x30e948 test:
// the rear morph weight (+908 +0x3c +0x14) as a double, < 0.35.
std::size_t lightMountCases() {
    std::size_t words = 0;
    for (const auto &o : originalLightMounts) {
        const auto rotation = retailSceneEulerQuaternion(-o.rotation[0], -o.rotation[1], 0);
        const auto rear = retailVehicleRotate(rotation, {o.rear[0], o.rear[1], o.rear[2] + o.springs[1]});
        const auto front = retailVehicleRotate(rotation, {o.front[0], o.front[1], o.front[2] + o.springs[0]});
        const std::uint32_t native[12] = {8, 4, 5, bits(rear[0]), bits(rear[1]), bits(rear[2]),
                                          8, 4, 6, bits(front[0]), bits(front[1]), bits(front[2])};
        require(o.count == 12 && std::equal(std::begin(native), std::end(native), o.events),
                "UpdatePhysic light mounts: rear then front, the rotated offsets bit for bit");
        words += o.count;
    }
    for (const auto &o : originalRearDamage) {
        require((static_cast<double>(number(o.rear)) < 0.35) == o.lightsUpdated,
                "UpdatePhysic 0x30e948: double(rear damage) < 0.35");
        ++words;
    }
    return words;
}

// The K09 RetailVehicleHost part over its native owners.
void hostPart() {
    Rig rig(speedBase, {0, 0, 0}, true);
    auto &v = rig.load(1, 90, speedPositions[0], speedRotations[0]);
    // EvVehicleDeactivated through the session's EventManager.
    const auto before = rig.deactivated.count;
    rig.host.vehicleDeactivated(v);
    require(rig.deactivated.count == before + 1, "vehicleDeactivated raises EvVehicleDeactivated (21) once");
    // startDriving's tail: carSoundMode = 1, carSoundTrigger = true.
    require(rig.host.carSoundMode(v) == v.soundFeed().mode, "carSoundMode reads +448");
    rig.host.startCarSounds(v);
    require(v.soundFeed().mode == 1 && v.soundFeed().trigger && rig.host.carSoundMode(v) == 1,
            "startCarSounds: +448 = 1, +452 = 1");
    // libc lrand48: the application's stream.
    RetailRandom48 reference;
    for (int i = 0; i < 4; ++i)
        require(rig.host.lrand48() == reference.lrand48(), "lrand48 draws the application's stream");
    rig.timer.now = 0x12345678u;
    require(rig.host.realTime() == 0x12345678u, "realTime is the device timer");
    rejects([&] { rig.host.trailManager(); }, "GetTrailMgr before s_TrailMgr exists");
    rejects([&] { rig.k09.playerVehicle(); }, "GetPlayer()->getVehicle() without a Player");
    rig.trails = std::make_unique<RetailTrailManager>();
    require(&rig.host.trailManager() == rig.trails.get(), "GetTrailMgr is the session's s_TrailMgr");
    // A non-pooled vehicle: no grabSceneNode light mounts or nodes.
    // OG-370: the fixture stand-in for Load's scene block bound +324 / +676..+688 / +692; these rows are the
    // NULL-word cases, so clear them (the one pooled words) first.
    v.bindSceneNodes(nullptr, {}, nullptr);
    require(!rig.host.hasLightMounts(v), "+848 / +852 are grabSceneNode's (NULL here)");
    rejects([&] { rig.host.toggleInterior(v, true); }, "toggleInterior with a NULL +328");
    rejects([&] { rig.host.enableBackfaceCulling(v, true); }, "enableBackfaceCulling with a NULL +692");
    rejects([&] { rig.host.setWheelsVisible(v, false); }, "showWheels with NULL +676..+688");
    rejects([&] { rig.host.setNodeRotation(v, RetailVehicleNode::shadow, {0, 0, 0, 1}); },
            "setNodeRotation of a NULL +672");
    // OG-197 continuation over a vehicle without grabbed light pools: _resetLights tests each pair
    // (0x308066..0x3080d2) and returns; enableSkinning 0x309171 returns on a NULL +324 (the oracle's
    // "NULL +324" case calls nothing); the UpdatePhysic light / siren tail dereferences its nodes.
    rig.k09.resetLights(v);
    require(!originalSkinning[0].skin && originalSkinning[0].count == 0, "the oracle's NULL +324 case");
    rig.k09.enableSkinning(v, true);
    rejects([&] { rig.k09.selectLights(v, 3); }, "selectLights with NULL +832..+844");
    rejects([&] { rig.k09.selectLights(v, 1); }, "selectLights with NULL +832..+844");
    rejects([&] { rig.k09.selectLights(v, 2); }, "selectLights for +132 other than 3 / 1");
    rejects([&] { rig.k09.lightsOff(v); }, "lightsOff with NULL +832..+844");
    rejects([&] { rig.k09.siren(v, true); }, "siren with a NULL +884");
    rejects([&] { rig.k09.siren(v, false); }, "siren with a NULL +884");
    rejects([&] { rig.k09.setLightMounts(v, {0, 0, 0}, {0, 0, 0}); }, "setLightMounts with NULL +848 / +852");
    if (v.hasDamageMorph())
        require(rig.k09.rearDamage(v) == v.damageWeight(1), "rearDamage is the +908 morph's rear weight");
    else
        rejects([&] { rig.k09.rearDamage(v); }, "rearDamage with a NULL +908");
    rejects([&] { rig.k09.playerLeaveDestroyedVehicle(); }, "~Vehicle Player rows without a Player");
    rejects([&] { rig.k09.playerStopMovingTo(); }, "~Vehicle Player rows without a Player");
    // OG-252: the door rows are RetailVehicle's own words (Vehicle(int) 0x30adca: +1002 / +1003 = 1,
    // 0x30add4..0x30addc: +1004 / +1005 = 0) and bodies.
    require(v.doorSoundSuppression() == 0, "Vehicle(int) 0x30ad42: +904 = 0");
    rig.k09.setDoorSoundSuppression(v, 2); // repair 0x30b9a5's store
    require(v.doorSoundSuppression() == 2, "setDoorSoundSuppression is the +904 word");
    v.setDoorSoundSuppression(0);
    require(!rig.k09.isDoorOpened(v, true) && !rig.k09.isDoorOpened(v, false) && v.isDoorClosed(true) &&
                v.isDoorClosed(false),
            "isDoorOpened 0x307e59: !+1002 / !+1003");
    require(!rig.k09.doorInTransition(v, true) && !rig.k09.doorInTransition(v, false), "+1004 / +1005");
    // closeDoor 0x30a58d stores +1004 = 1, then setDoorAnim calls vt+0x38 on the door animator: this
    // fixture's +760 is not a CSceneNodeAnimator construction (or NULL), which rejects.
    rejects([&] { rig.k09.closeDoor(v, true); }, "closeDoor over a fixture door animator");
    require(rig.k09.doorInTransition(v, true) && !rig.k09.doorInTransition(v, false),
            "closeDoor's +1004 = 1 precedes setDoorAnim");
    // OG-273 rows on a vehicle whose fixture loadScene answered nothing: +416 / +316 / +320 are NULL.
    rejects([&] { rig.k09.setBodyTexture(v, true); }, "setBodyTexture with a NULL +416");
    rejects([&] { v.isDoorClear(true, nullptr); }, "isDoorClear with a NULL +316");
    rejects([&] { v.isDoorClear(false, nullptr); }, "isDoorClear with a NULL +320");
    rig.k09.removeShadow(v); // root->removeChild(NULL): no child matches
    require(!v.pooledScene().shadow, "removeShadow: +672 = 0");
    // Vehicle::notifyHitNPCofDespawn 0x30a311 over the K23 words (OG-274): the s_type 5 words first, then
    // GetPlayer() +0xc8; only the words naming this Vehicle are cleared.
    RetailPhysicsOwnerState otherCar{3, 0, 0, 0};
    rig.lastHit.npcs = {&v.ownerIdentity(), &otherCar, nullptr, &v.ownerIdentity()};
    rig.lastHit.player = &v.ownerIdentity();
    v.notifyHitNPCofDespawn();
    require(rig.lastHit.calls == std::vector<std::string>{"npcs", "player"}, "the K23 words in the original order");
    require(rig.lastHit.npcs == std::vector<RetailPhysicsOwnerState *>{nullptr, &otherCar, nullptr, nullptr} &&
                rig.lastHit.player == nullptr,
            "notifyHitNPCofDespawn clears the words that name the Vehicle");
    rig.lastHit.player = &otherCar;
    v.notifyHitNPCofDespawn();
    require(rig.lastHit.player == &otherCar && rig.lastHit.npcs[1] == &otherCar, "another Vehicle's words stay");
    // The LevelObject scene root is the scene node.
    rig.host.setNodeRotation(v, RetailVehicleNode::scene, {0, 0, 0, 1});
    // GS3DStuff::SetVisibility: material nodes only, the whole subtree.
    auto &root = v.sceneNode()->root();
    retailGs3dSetVisibility(root, false);
    std::size_t hidden = 0;
    std::function<void(RetailActorSceneNode &)> walk = [&](RetailActorSceneNode &n) {
        hidden += n.materialCount() ? 1 : 0;
        if (n.materialCount())
            require(!n.locallyVisible(), "SetVisibility hides every material node");
        else
            require(n.locallyVisible(), "SetVisibility leaves nodes without materials");
        for (auto *c : n.children())
            walk(*c);
    };
    walk(root);
    require(hidden > 0, "the fixture has a material node");
    // PhysicAttributes dispatch: a plain LevelObject has none; NULL +24 rejects.
    RetailLevelObject plain(rig.level);
    rejects([&] { rig.k09.physicInfo(plain); }, "PhysicAttributes of a plain LevelObject");
    RetailVehicle bodiless(rig.level, rig.world, rig.host);
    rejects([&] { rig.k09.physicInfo(bodiless); }, "Vehicle PhysicAttributes before CreateBody");
    rejects([&] { rig.k09.setSpeed(bodiless); }, "setSpeed before CreateBody");
    // GetHeight(p, 0, false) through the K45 controller.
    auto &info = rig.k09.physicInfo(v);
    rig.k09.init(v, 0, 0, {100, 100, 5});
    const float h = rig.k09.height(v, {120, 130, 5});
    require(h == info.state(0).cached[2], "GetHeight returns the wrapper's cached height");
}
// ---------------------------------------------------------------- OG-273
// A static box obstacle (Box2D 2.0.1 b2PolygonDef::SetAsBox) in the rig's world.
b2Body *obstacle(b2World &world, float x, float y, float half, const b2FilterData &filter, bool sensor) {
    b2BodyDef def;
    def.position.Set(x, y);
    b2Body *body = world.CreateBody(&def);
    b2PolygonDef box;
    box.SetAsBox(half, half);
    box.filter = filter;
    box.isSensor = sensor;
    body->CreateShape(&box);
    return body;
}

// Vehicle::Load 0x30ff41's non-pooled block (0x31016a..0x310394) and tail (0x310396..0x3103c6) through the
// K09 loadScene / finishLoadScene, ~Vehicle 0x311608's removeChild(+672) through removeShadow, the body
// texture rows (SMaterial::setTexture 0x21d7e5 on +416's material 0) and Vehicle::isDoorClear 0x30a731.
void og273() {
    Rig rig(speedBase, {0, 0, 0}, true);
    rig.factory.source = carSource(true, true);
    rig.host.forwardLoad = true;
    rig.leftDoorText = "anim_door_left.bdae";
    rig.rightDoorText = "anim_door_right.bdae";
    auto &v = rig.load(1, 90, speedPositions[0], speedRotations[0]);
    // The block's host calls in original order: +908, +760 / +764, +408 / +412; the tail's enableSkinning;
    // then loadExplosion.
    const std::vector<std::string> calls{"rootRecord",
                                         "constructAnimator anim_door_left.bdae",
                                         "constructAnimator anim_door_right.bdae",
                                         "texture ./car_texture.tga",
                                         "texture ./car_texture_damage.tga",
                                         "enableSkinning 0",
                                         "constructAnimator ./anim_car_explode.bdae"};
    require(rig.host.loadCalls == calls, "Load block / tail host calls in original order");
    const auto &p = v.pooledScene();
    auto &root = v.sceneNode()->root();
    require(!p.repairVisualState && !v.hasDamageMorph(), "+908 is the root record (NULL here) and the damage morph");
    require(p.leftDoorAnimator == rig.host.constructed[0].get() && p.rightDoorAnimator == rig.host.constructed[1].get(),
            "+760 / +764 are the constructAnimator results");
    require(rig.host.constructed[0].use_count() == 2 && rig.host.constructed[1].use_count() == 2,
            "the door animators are retained by the scene root after the construction drop");
    require(p.leftDoor == root.findUid("dummy_door_front_left-node") && p.leftDoor &&
                p.rightDoor == root.findUid("dummy_door_front_right-node") && p.rightDoor,
            "+316 / +320 door dummies");
    auto *skin = root.findUid("car_body-mesh-morpher-skin");
    require(skin && p.skin == skin && p.repairMaterial == skin && p.interior == root.findUid("interior-node") &&
                p.interior,
            "+324 / +416 car_body-mesh-morpher-skin, +328 interior-node");
    require(p.repairTexture == &rig.host.repairTexture && p.damageTexture == &rig.host.damageTexture,
            "+408 / +412 driver getTexture results");
    require(p.wheels[0] == root.findUid("wheel_front_left-node") && p.wheels[3] == root.findUid("wheel_back_right-node") &&
                p.wheels[0] && p.wheels[1] && p.wheels[2] && p.wheels[3] && p.exterior == root.findUid("car_body-node") &&
                p.exterior,
            "+676..+688 wheels, +692 car_body-node");
    // The shadow: set up in the block, then the tail's addChild under the global root.
    auto *shadow = p.shadow;
    require(shadow && shadow->parent() == &rig.graph.root() && !root.findUid("shadow-node") &&
                rig.graph.root().findUid("shadow-node") == shadow,
            "+672 moved under the device root (0x3103c6 addChild)");
    auto &shadowMesh = *shadow->children().front();
    require(shadowMesh.renderingLayer() == 1, "first shadow child vt+0xec setRenderingLayer(1)");
    RetailMaterialState expected = CityMaterial{}.state;
    expected.setColor(0xff666666u, 3); // Load 0x31010e / 0x310126: SetColor(+16, ...) over the whole scene first
    expected.setColor(0xffe5e5e5u, 2);
    expected.setColor(0xff000000u, 3);
    expected.setColor(0xffffffffu, 0);
    expected.setColor(0xffffffffu, 1);
    expected.setColor(0xffffffffu, 2);
    expected.setFlag(0x400, false);
    expected.setFlag(0x200, false);
    expected.setFlag(4, true);
    const auto &shadowState = shadowMesh.materialOwner(0)->state();
    // flags: LevelObject::Load's own material flags precede the block; the block clears 0x400 / 0x200, sets 4.
    require((shadowState.flags & 0x604u) == (expected.flags & 0x604u) && shadowState.diffuse == expected.diffuse &&
                shadowState.ambient == expected.ambient && shadowState.specular == expected.specular &&
                shadowState.emissive == expected.emissive &&
                shadowState.vertexColorControl == expected.vertexColorControl,
            "shadow SetColor (3, 0, 1, 2) and SetMaterialFlag (0x400, 0x200, 4)");
    // OG-263's non-pooled order (FOG.md "LevelObject material flags", cityLevelObjectSurfaceFlags):
    // LevelObject::Load 0x30ff66's 2 / 4 / 16 reach the shadow before the block's 0x400 / 0x200 off, 4 on,
    // so the non-pooled shadow keeps 2 and 16 (fogged).
    require((shadowState.flags & 0x616u) == 0x16u, "non-pooled shadow: 2 / 4 / 16 on, 0x400 / 0x200 off");
    require(skin->materialOwner(0) != shadowMesh.materialOwner(0), "the fixture's shadow has its own material");
    // The tail's toggleInterior(false) reached its K09 body.
    require(!p.interior->locallyVisible(), "toggleInterior(false): +328 hidden");

    // repair / Update: +416 getMaterial(0).setTexture(0, +412 / +408).
    auto &bodyMaterial = *skin->materialOwner(0);
    bodyMaterial.state().dirtyFlags = 0;
    rig.k09.setBodyTexture(v, true);
    require(bodyMaterial.texture(0) == std::optional<const void *>(&rig.host.damageTexture) &&
                bodyMaterial.state().dirtyFlags == 2,
            "damaged: layer 0 = +412, dirty |= 2");
    rig.k09.setBodyTexture(v, false);
    require(bodyMaterial.texture(0) == std::optional<const void *>(&rig.host.repairTexture), "repaired: layer 0 = +408");
    bodyMaterial.state().dirtyFlags = 0;
    rig.k09.setBodyTexture(v, false);
    require(bodyMaterial.state().dirtyFlags == 0, "the same texture again changes nothing");

    // Vehicle::isDoorClear 0x30a731 around the left door dummy's absolute position (metres).
    const float cx = p.leftDoor->absolute()[12] / 100.0f, cy = p.leftDoor->absolute()[13] / 100.0f;
    require(v.isDoorClear(true, nullptr) && v.isDoorClear(false, nullptr),
            "nothing but the vehicle's own main body (+632, skipped) near the doors");
    struct Case {
        const char *label;
        float dx, dy;
        b2FilterData filter;
        bool sensor, ignored, clear;
    };
    b2FilterData solid; // b2ShapeDef's defaults: categoryBits 1, maskBits 0xffff, groupIndex 0
    solid.categoryBits = 0x0001;
    solid.maskBits = 0xffff;
    solid.groupIndex = 0;
    const auto index = v.physicAttributesObject()->index();
    b2FilterData group = solid;
    group.categoryBits = 0;
    group.groupIndex = static_cast<int16>(index + 1);
    b2FilterData groupNoMask = group;
    groupNoMask.maskBits = 0;
    b2FilterData otherGroup = group;
    otherGroup.groupIndex = static_cast<int16>(index + 2);
    const Case cases[] = {
        {"a box on both diagonals", 0, 0, solid, false, false, false},
        {"the same box as the ignored body", 0, 0, solid, false, true, true},
        {"a sensor", 0, 0, solid, true, false, true},
        {"inside the AABB, off both diagonals", 0.4f, 0, solid, false, false, true},
        {"only on the rising diagonal (upper right)", 0.4f, 0.4f, solid, false, false, false},
        {"only on the falling diagonal (upper left)", -0.4f, 0.4f, solid, false, false, false},
        {"categoryBits 0, the vehicle's group + 1, a mask", 0, 0, group, false, false, false},
        {"categoryBits 0, the vehicle's group + 1, maskBits 0", 0, 0, groupNoMask, false, false, true},
        {"categoryBits 0, another group", 0, 0, otherGroup, false, false, true},
        {"outside the AABB", 0.8f, 0.8f, solid, false, false, true},
    };
    for (const auto &c : cases) {
        b2Body *body = obstacle(rig.world, cx + c.dx, cy + c.dy, 0.05f, c.filter, c.sensor);
        const bool left = v.isDoorClear(true, c.ignored ? body : nullptr);
        const bool right = v.isDoorClear(false, c.ignored ? body : nullptr);
        rig.world.DestroyBody(body);
        require(left == c.clear, std::string("isDoorClear(left): ") + c.label);
        require(right, std::string("isDoorClear(right) is unaffected: ") + c.label);
    }

    // ~Vehicle 0x311608: root->removeChild(+672), +672 = 0 (a second removal finds no child).
    rig.k09.removeShadow(v);
    require(!v.pooledScene().shadow && !rig.graph.root().findUid("shadow-node"), "removeShadow: removeChild, +672 = 0");
    rig.k09.removeShadow(v);

    // The block runs on the vehicle's own scene (+16) only.
    auto scene = std::make_shared<RetailActorScene>(carSource(true, true));
    RetailVehicle stranger(rig.level, rig.world, rig.host);
    rejects([&] { rig.k09.loadScene(stranger, *scene, CityVehicleDefinition{}); }, "the block on a foreign scene");
    rejects([&] { rig.k09.finishLoadScene(stranger, *scene); }, "the tail on a foreign scene");
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--probe") {
            probe();
            return 0;
        }
        const auto init = initCases();
        const auto speed = setSpeedCases();
        const auto clean = cleanCases();
        const auto mounts = lightMountCases();
        hostPart();
        og273();
        std::cout << "OG-197 K09 matched original execution: PhysicAttributes::Init " << std::size(originalInit)
                  << " cases (" << init << " words), Vehicle::setSpeed " << std::size(originalSetSpeed) << " cases ("
                  << speed << " words), Vehicle::clean " << std::size(originalClean) << " cases (" << clean
                  << " call words), UpdatePhysic light mounts / rear damage " << std::size(originalLightMounts) << " + "
                  << std::size(originalRearDamage) << " cases (" << mounts
                  << " words); K09 RetailVehicleHost part checked.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
