// OG-193 (HOST_INVENTORY.md K08): RetailWorldVehicleScene, the K08 RetailVehicleHost part, against
// original execution (tests/world_host_vehicle_scene_original.inc, port/build/og193/og193_oracle.py:
// unicorn over the retail Vehicle::_cleanupSounds 0x3090e9 and collada::CSceneNode::resetTransform
// 0x2aed95), and the part over its native owners (RetailVehicleSceneBindings, RetailVideoDriverTextures,
// RetailEventManager, the vehicle's sound feed / CarSounds / explosion animator and timeline). The
// production composition over the retail data is tests/world_session.cpp (step 5's setupSceneNode).
#include "world_host_vehicle_scene.h"

#include "IFileStream.h"
#include "bres_animation.h"
#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_collada_animator.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_scene_pool.h"
#include "retail_timeline.h"
#include "retail_world.h"
#include "world_host_boundary.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
#include "world_host_vehicle_scene_original.inc"
#include "world_host_vehicle_scene_billboard_original.inc"

std::uint32_t bits(float value) {
    std::uint32_t u;
    std::memcpy(&u, &value, sizeof u);
    return u;
}
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> std::string rejection(F action) {
    try {
        action();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}
[[noreturn]] void unused(const char *what) { throw std::logic_error(std::string("not part of OG-193: ") + what); }

using Log = std::vector<std::uint32_t>;

// ---------------------------------------------------------------- in-memory resources
class MemoryStream final : public IFileStream {
  public:
    explicit MemoryStream(std::vector<unsigned char> b) : data(std::move(b)) {}
    unsigned long long size() const override { return data.size(); }
    bool canRead() const override { return true; }
    bool canWrite() const override { return false; }
    unsigned long long read(unsigned char *out, unsigned long long n) override {
        const auto count = std::min<unsigned long long>(n, data.size() - at);
        std::memcpy(out, data.data() + at, static_cast<std::size_t>(count));
        at += static_cast<std::size_t>(count);
        return count;
    }
    unsigned long long write(const unsigned char *, unsigned long long) override { return 0; }
    void seek(unsigned long long p) override { at = static_cast<std::size_t>(std::min<unsigned long long>(p, data.size())); }
    unsigned long long tell() const override { return at; }

  private:
    std::vector<unsigned char> data;
    std::size_t at = 0;
};
struct MemoryFiles final : FileSystemBase {
    std::map<std::string, std::vector<unsigned char>> memory;
    const char *getRootPath() const override { return ""; }
    const char *getResourcesPath() const override { return ""; }
    const char *getSaveFilesPath() const override { return ""; }
    void closeFile(IFileStream *&file) override {
        delete file;
        file = nullptr;
    }
    IFileStream *openFile(const char *) override { throw std::logic_error("FileSystemBase::openFile"); }
    IFileStream *openSavefile(const char *) override { throw std::logic_error("FileSystemBase::openSavefile"); }
    IFileStream *openResource(const char *name) override {
        const auto found = memory.find(name);
        return found == memory.end() ? nullptr : new MemoryStream(found->second);
    }
};
std::vector<unsigned char> tga() { // 2x1 uncompressed 32-bit, top-left origin
    std::vector<unsigned char> b(18, 0);
    b[2] = 2;
    b[12] = 2;
    b[14] = 1;
    b[16] = 32;
    b[17] = 0x28;
    const unsigned char pixels[] = {1, 2, 3, 255, 4, 5, 6, 255};
    b.insert(b.end(), std::begin(pixels), std::end(pixels));
    return b;
}

// ---------------------------------------------------------------- terrain and PhysicAttributes
struct Terrain {
    CityMesh mesh;
    CityNavigation nav;
    std::unique_ptr<RetailHeightTerrain> context;
    Terrain() {
        mesh.positions = {{0, 0, 0}, {1000, 0, 0}, {0, 1000, 0}};
        mesh.buffers.push_back({"", {0, 1, 2}});
        nav.buffers.resize(1);
        nav.buffers[0].roadFlags.assign(1, 0);
        for (std::size_t i = 0; i < 8; ++i)
            nav.buffers[0].neighbors[i].assign(1, i < 6 ? UINT16_MAX : 0);
        nav.buffers[0].overlaps.resize(1);
        nav.materialBuffers.fill(0);
        nav.cliffVertexKeys.resize(mesh.positions.size() * 2);
        context = std::make_unique<RetailHeightTerrain>(mesh, nav, RetailHeightPoint{0, 0, 0});
    }
};
struct Attributes final : RetailVehiclePhysicAttributes {
    RetailHeightController controller;
    Attributes(RetailHeightTerrain &t, b2World &w, b2Body &body) : controller(t, w, 5, &body) {}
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

// ---------------------------------------------------------------- the other-cluster dependencies
struct CarCallbacks final : CarSoundCallbacks {
    Log *log = nullptr;
    bool isSoundPlaying(int, int) override { return false; }
    int play(int, bool, float, float) override { return -1; }
    void stop(int id, int channel) override {
        if (log)
            log->insert(log->end(), {10u, std::uint32_t(id), std::uint32_t(channel)});
    }
    void setPitch(int, int, float) override {}
    void setVolume(int, int, float) override {}
};
struct Sound final : RetailVehicleSceneSound { // K12
    CarCallbacks callbacks;
    Log *log = nullptr;
    std::int32_t station = 0;
    CarSoundCallbacks &carSoundCallbacks() override { return callbacks; }
    void stop(std::int32_t id, std::int32_t channel, std::int32_t fade) override {
        if (log)
            log->insert(log->end(), {1u, std::uint32_t(id), std::uint32_t(channel), std::uint32_t(fade)});
    }
    std::int32_t radioStationIndex() override { return station; }
    void stopRadio() override {
        if (log)
            log->push_back(2u);
    }
};
struct Filtering final : RetailVehicleSceneTextureFiltering { // the texture-filter owner
    std::vector<std::pair<const RetailActorSceneNode *, int>> calls;
    void setMaterialFiltering(RetailActorSceneNode &node, bool bilinear, bool trilinear) override {
        calls.emplace_back(&node, (bilinear ? 1 : 0) | (trilinear ? 2 : 0));
    }
};

// A synthetic ./anim_car_explode.bdae library (the RetailColladaAnimator construction of
// loadExplosion's CColladaDatabase::constructAnimator).
std::shared_ptr<CityAnimationLibrary> explodeLibrary() {
    auto source = std::make_shared<CityAnimationLibrary>();
    source->path = "./anim_car_explode.bdae";
    source->animationCount = 1;
    source->tracks = {{0, "source", "car_body-node", CityAnimationTransform::translation, 1, 0, 1,
                       {{0, {0, 0, 0, 0}}, {500, {0, 0, 100, 0}}}}};
    source->clips.push_back({"explode", 500, {}, CityAnimationSource{0, 0, 500}});
    return source;
}

// A RetailVehicleHost whose K08 methods (and the two K09 explosion rows) forward to the part, as the
// K08 facade does; the Load / CreateBody / ~Vehicle boundaries the fixtures reach answer as the OG-197
// fixtures do; every other method is unused.
struct Host final : RetailVehicleHost {
    RetailWorldVehicleScene *k08 = nullptr;
    RetailHeightTerrain *terrain = nullptr;
    b2World *world = nullptr;
    Log *log = nullptr;
    bool explosion = true; // loadExplosion's constructAnimator finds anim_car_explode.bdae
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &, int, b2Body &body) override {
        return std::make_unique<Attributes>(*terrain, *world, body);
    }
    const RetailLevelObject *player() override { return k08->player(); }
    RetailVehicle *playerVehicle() override { unused("playerVehicle"); }
    void driftFinished() override { unused("driftFinished"); }
    void jumpFinished() override { unused("jumpFinished"); }
    void addDistanceDriven(float) override { unused("addDistanceDriven"); }
    void addCurrentDriftDistance(float) override { unused("addCurrentDriftDistance"); }
    void addCurrentJumpDistance(float) override { unused("addCurrentJumpDistance"); }
    void recordOnJump(std::int32_t) override { unused("recordOnJump"); }
    bool hasLightMounts(RetailVehicle &) override { unused("hasLightMounts"); }
    float rearDamage(RetailVehicle &) override { unused("rearDamage"); }
    std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &) override { unused("lightMountOffsets"); }
    void setLightMounts(RetailVehicle &, const RetailVehiclePoint &, const RetailVehiclePoint &) override {
        unused("setLightMounts");
    }
    void selectLights(RetailVehicle &, std::int32_t) override { unused("selectLights"); }
    void lightsOff(RetailVehicle &) override { unused("lightsOff"); }
    void siren(RetailVehicle &, bool) override { unused("siren"); }
    void loadScene(RetailVehicle &v, RetailActorScene &scene, const CityVehicleDefinition &) override {
        // The loadUnpooledScene stand-in: Vehicle::Load's +324 / +676..+688 / +692 UID lookups.
        auto &root = scene.root();
        v.bindSceneNodes(root.findUid("car_body-mesh-morpher-skin"),
                         {root.findUid("wheel_front_left-node"), root.findUid("wheel_front_right-node"),
                          root.findUid("wheel_back_left-node"), root.findUid("wheel_back_right-node")},
                         root.findUid("car_body-node"));
    }
    void finishLoadScene(RetailVehicle &, RetailActorScene &) override {}
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource) override {
        if (resource == "./anim_car_explode.bdae" && explosion)
            return RetailColladaAnimator::create(explodeLibrary());
        return k08->constructAnimator(resource);
    }
    const void *animatorTimeline(RetailActorSceneAnimator &a) override { return k08->animatorTimeline(a); }
    const void *texture(const std::string &name) override { return k08->texture(name); }
    void *rootRecord(RetailActorScene &s) override { return k08->rootRecord(s); }
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &v, RetailActorScene &s) override {
        return k08->sceneOperations(v, s);
    }
    RetailScenePoolFactory &gameFactory() override { return k08->gameFactory(); }
    CarSoundCallbacks &carSoundCallbacks() override { return k08->carSoundCallbacks(); }
    bool hasNode(RetailVehicle &v, RetailVehicleNode n) override { return k08->hasNode(v, n); }
    void setVisible(RetailVehicle &v, RetailVehicleNode n, bool b) override { k08->setVisible(v, n, b); }
    void setMaterialType(RetailVehicle &v, RetailVehicleNode n, std::int32_t t) override { k08->setMaterialType(v, n, t); }
    void setMaterialFlag(RetailVehicle &v, RetailVehicleNode n, std::int32_t f, bool b) override {
        k08->setMaterialFlag(v, n, f, b);
    }
    void setAlpha(RetailVehicle &v, RetailVehicleNode n, std::uint8_t a, std::int32_t c) override { k08->setAlpha(v, n, a, c); }
    void setColor(RetailVehicle &v, RetailVehicleNode n, std::uint32_t a, std::int32_t c) override { k08->setColor(v, n, a, c); }
    void setMaterialFiltering(RetailVehicle &v, RetailVehicleNode n, bool a, bool b) override {
        k08->setMaterialFiltering(v, n, a, b);
    }
    void setBodyTexture(RetailVehicle &, bool) override { unused("setBodyTexture"); }
    void resetTransform(RetailVehicle &v, RetailVehicleNode n) override { k08->resetTransform(v, n); }
    std::optional<RetailVehicleTimeline> timeline(RetailVehicle &v, RetailVehicleNode n) override { return k08->timeline(v, n); }
    void jumpTimeline(RetailVehicle &v, RetailVehicleNode n, std::int32_t t) override { k08->jumpTimeline(v, n, t); }
    void setTimelineScale(RetailVehicle &v, RetailVehicleNode n, float s) override { k08->setTimelineScale(v, n, s); }
    void enableSkinning(RetailVehicle &, bool) override { unused("enableSkinning"); }
    void toggleInterior(RetailVehicle &, bool) override { unused("toggleInterior"); }
    void enableBackfaceCulling(RetailVehicle &, bool) override { unused("enableBackfaceCulling"); }
    void startExplosionAnimation(RetailVehicle &v) override { k08->startExplosionAnimation(v); }
    void removeExplosionAnimation(RetailVehicle &v) override { k08->removeExplosionAnimation(v); }
    void resetLights(RetailVehicle &) override { unused("resetLights"); }
    void setWheelsVisible(RetailVehicle &, bool visible) override { // postExplosion's hideWheels (K09)
        if (log)
            log->insert(log->end(), {20u, std::uint32_t(visible)});
    }
    void setDoorSoundSuppression(RetailVehicle &, std::int32_t) override { unused("setDoorSoundSuppression"); }
    bool isDoorOpened(RetailVehicle &, bool) override { unused("isDoorOpened"); }
    bool doorInTransition(RetailVehicle &, bool) override { unused("doorInTransition"); }
    void closeDoor(RetailVehicle &, bool) override { unused("closeDoor"); }
    bool isSoundPlaying(std::int32_t) override { unused("isSoundPlaying"); }
    std::int32_t playSound(std::int32_t, bool, bool) override { unused("playSound"); }
    void stopSound(std::int32_t id) override { k08->stopSound(id); }
    std::int32_t lrand48() override { unused("lrand48"); }
    void saveAndStopRadio(RetailVehicle &v) override { k08->saveAndStopRadio(v); }
    std::int32_t carSoundMode(RetailVehicle &) override { unused("carSoundMode"); }
    void stopCarSounds(RetailVehicle &v) override { k08->stopCarSounds(v); }
    // The oracle's UpdateCarSounds endpoint: code 3 with the +196 / +448 words at the call.
    void updateCarSounds(RetailVehicle &v, float pitch, std::uint32_t gear) override {
        if (log)
            log->insert(log->end(), {3u, std::uint32_t(v.radio().savedStation), std::uint32_t(v.soundFeed().mode)});
        // hostPart deletes the CarSounds itself before ~Vehicle's _cleanupSounds reaches this.
        if (v.carSoundsObject())
            k08->updateCarSounds(v, pitch, gear);
    }
    std::uint32_t realTime() override { unused("realTime"); }
    void killPlayer() override { unused("killPlayer"); }
    void vehicleDestroyed(RetailVehicle &v) override { k08->vehicleDestroyed(v); }
    void raiseVehicleEvent(RetailVehicle &, std::int32_t) override { unused("raiseVehicleEvent"); }
    void displayOnMinimap(RetailVehicle &v, bool a, bool b) override { k08->displayOnMinimap(v, a, b); }
    void taggedKilled() override { unused("taggedKilled"); }
    void recordVehicleSpeed(std::int32_t) override { unused("recordVehicleSpeed"); }
    void recordDamage(std::int32_t) override { unused("recordDamage"); }
    void recordDestroyedVehicle(RetailVehicle &) override { unused("recordDestroyedVehicle"); }
    bool blockingCommandsSkipped() override { return true; } // postExplosion's immobilize keeps the masses
    void drawExplosion(const RetailVehiclePoint &, const RetailVehiclePoint &) override { unused("drawExplosion"); }
    void applyExplosionDamage(RetailVehicle &, const RetailVehiclePoint &, float, std::int32_t) override {
        unused("applyExplosionDamage");
    }
    std::vector<RetailCharacterLastHitVehicle *> characterLastHitVehicles() override { unused("characterLastHitVehicles"); }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override { unused("playerLastHitVehicle"); }
    const RetailVehicle *playerMoveTarget() override { unused("playerMoveTarget"); }
    void playerLeaveDestroyedVehicle() override { unused("playerLeaveDestroyedVehicle"); }
    void playerStopMovingTo() override { unused("playerStopMovingTo"); }
    void destroyCarSounds(RetailVehicle &v) override { k08->destroyCarSounds(v); }
    // hostPart drops the construction reference itself before ~Vehicle (a second drop is the original
    // NULL dereference, which would throw from the destructor).
    void dropExplosionAnimator(RetailVehicle &v) override {
        if (v.explosionAnimatorObject())
            k08->dropExplosionAnimator(v);
    }
    void removeShadow(RetailVehicle &) override { unused("removeShadow"); }
    void vehicleDeactivated(RetailVehicle &) override { unused("vehicleDeactivated"); }
    void startCarSounds(RetailVehicle &) override { unused("startCarSounds"); }
    void setNodePosition(RetailVehicle &v, RetailVehicleNode n, const RetailVehiclePoint &p) override {
        k08->setNodePosition(v, n, p);
    }
    void setNodeRotation(RetailVehicle &, RetailVehicleNode, const RetailSceneQuaternion &) override {
        unused("setNodeRotation");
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
    RetailTrailManager &trailManager() override { unused("trailManager"); }
    void setTimelineLoop(RetailVehicle &v, RetailVehicleNode n, bool b) override { k08->setTimelineLoop(v, n, b); }
    void addPooledChild(RetailVehicle &v, RetailActorSceneNode &m, RetailActorScene &c) override {
        k08->addPooledChild(v, m, c);
    }
};

// ---------------------------------------------------------------- the level-object world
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
    std::uint32_t getRealTime() override { return 0; }
};

// The oracle's resetTransform tree: under the scene root a (b, and a mesh child), c. Node TRS are
// og193_oracle.py's TREE values.
CityNode authoredNode(const std::string &name, int parent, const std::array<float, 3> &t, const std::array<float, 4> &r,
                      const std::array<float, 3> &s) {
    CityNode n{};
    n.name = name;
    n.parent = parent;
    n.translation = t;
    n.rotation = r;
    n.scale = s;
    return n;
}
std::shared_ptr<const RetailActorSceneSource> carSource() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "og193_car.bdae";
    m.materialCatalog = {{"material", CityMaterial{}}};
    CityMesh mesh;
    mesh.name = "car_body-mesh-morpher-skin";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"symbol", {0, 1, 2}});
    mesh.rawBoundsCm = {{{-90, -230, 0}, {90, 230, 140}}};
    m.meshes.push_back(mesh);
    m.nodes.push_back(authoredNode("a", -1, {10.5f, -2.25f, 3.0f}, {0.0f, 0.0f, 0.70710677f, 0.70710677f}, {1, 2, 0.5f}));
    m.nodes.push_back(authoredNode("b", 0, {-7.0f, 8.0f, 9.5f}, {0.5f, 0.5f, 0.5f, 0.5f}, {3, 3, 3}));
    m.nodes.push_back(authoredNode("c", -1, {0.0f, 100.0f, -50.0f}, {0, 1, 0, 0}, {0.25f, 0.25f, 0.25f}));
    // CreateWheels' four wheel nodes (Stop 0x309ead dereferences the two wheel bodies).
    m.nodes.push_back(authoredNode("wheel_front_left-node", 0, {80, 140, 30}, {0, 0, 0, 1}, {1, 1, 1}));
    m.nodes.push_back(authoredNode("wheel_front_right-node", 0, {-80, 140, 30}, {0, 0, 0, 1}, {1, 1, 1}));
    m.nodes.push_back(authoredNode("wheel_back_left-node", 0, {80, -130, 30}, {0, 0, 0, 1}, {1, 1, 1}));
    m.nodes.push_back(authoredNode("wheel_back_right-node", 0, {-80, -130, 30}, {0, 0, 0, 1}, {1, 1, 1}));
    m.nodes[0].geometry.push_back({"", "car_body-mesh-morpher-skin", {{"", "material", 0}}});
    m.nodes[0].instances.push_back({3, 0, "", "car_body-mesh-morpher-skin", false});
    m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    return result;
}
struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source = carSource();
    std::vector<std::shared_ptr<RetailActorScene>> made;
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        made.push_back(std::make_shared<RetailActorScene>(source));
        return made.back();
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        unused("constructNode");
    }
};
struct Destroyed final : RetailEventReceiver {
    std::vector<std::pair<std::int32_t, const RetailLevelObject *>> events;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto *ai = dynamic_cast<const RetailAiEvent *>(&event);
        events.emplace_back(event.eventId(), ai ? ai->subject() : nullptr);
    }
};

const std::int32_t bmwWords[39] = {0, 20000, 12343, 0, 5000, 4000, 4, 290, 6000, 0, 98304, 0, 98304,
                                   0, 500, 0, 460, 0, 250, 1400, 820, 500, 150, 600, 4000, 0,
                                   2, 524288, 327680, 1310720, 2621440, 32768, 81920, 65536, 26214, 45,
                                   32, 24, 203};
b2AABB bounds() {
    b2AABB b;
    b.lowerBound.Set(-2000.0f, -2000.0f);
    b.upperBound.Set(2000.0f, 2000.0f);
    return b;
}

struct Rig {
    Log log;
    Terrain terrain;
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
    Factory gameScenes;
    MemoryFiles files;
    RetailColladaAnimatorDatabase animators{files};
    RetailVehicleSceneBindings bindings{animators};
    RetailVideoDriverTextures textures{files};
    RetailEventManager events;
    Destroyed destroyed;
    Sound sound;
    Filtering filtering;
    RetailPlayerObject *playerObject = nullptr;
    RetailWorldVehicleScene k08{RetailWorldVehicleSceneOwners{
        [this]() -> RetailVehicleSceneBindings & { return bindings; },
        [this](RetailActorScene &scene) -> std::shared_ptr<RetailActorScene> {
            for (auto &made : factory.made)
                if (made.get() == &scene)
                    return made;
            return nullptr;
        },
        [this]() -> RetailScenePoolFactory & { return gameScenes; }, [this]() -> RetailActorGraph & { return graph; },
        []() -> RetailActorAnimationGlobals & { unused("anim_ingame globals"); },
        [this]() -> RetailEventManager & { return events; }, [this]() { return playerObject; }, textures, nullptr,
        sound, filtering}};
    Host host;
    std::shared_ptr<RetailVehicle> vehicle;
    Rig() {
        tables.setup();
        metatypes.records.resize(8);
        metatypes.records[7].type = 3;
        metatypes.records[7].name = "BMW";
        metatypes.records[7].sourceNameLength = 3;
        host.k08 = &k08;
        host.terrain = terrain.context.get();
        host.world = &world;
        events.attach(20, &destroyed);
        files.memory["car_texture.tga"] = tga();
    }
    ~Rig() {
        host.log = nullptr;
        sound.log = nullptr;
        vehicle.reset();
    }
    RetailVehicle &load() {
        vehicle = std::make_shared<RetailVehicle>(level, world, host);
        CityVehicleDefinition d{};
        d.name = "BMW";
        d.model = "og193_car.bdae";
        d.objectFields = {3, 0, 400, 46};
        d.poolSize = 1;
        d.position = {100, 100, 0};
        d.rotation = {0, 0, 0};
        d.scale = {1, 1, 1};
        std::copy(std::begin(bmwWords), std::end(bmwWords), d.vehicleWords.begin());
        for (std::uint32_t offset : {84u, 108u, 116u, 132u, 172u})
            d.textFields[offset] = "";
        vehicle->load(d, 3, factory);
        return *vehicle;
    }
};

// ---------------------------------------------------------------- Vehicle::_cleanupSounds 0x3090e9
// stopDriving 0x309189 runs _cleanupSounds; the two natively reachable cases (no skid: the +793 byte
// has no native writer here) are checked word for word against the original's call order.
std::size_t cleanupCases() {
    std::size_t words = 0;
    for (const auto &o : originalCleanupSounds) {
        if (o.skid || (o.driverIsPlayer && o.playerExists))
            continue; // needs the +793 skid byte or a Player (RetailPlayerObject): original evidence only
        Rig rig;
        auto &v = rig.load();
        RetailLevelObject other(rig.level);
        if (!o.driverIsPlayer)
            v.setDriver(&other, nullptr);
        rig.sound.station = static_cast<std::int32_t>(originalCleanupRadio);
        v.radio().savedStation = 0x11111111;
        rig.host.log = rig.sound.log = &rig.log;
        v.stopDriving();
        rig.host.log = rig.sound.log = nullptr;
        // The CarSounds::Update callbacks (code 10) are UpdateCarSounds' own (the oracle's endpoint).
        Log got;
        for (std::size_t i = 0; i < rig.log.size();) {
            const auto code = rig.log[i];
            const std::size_t n = code == 1 ? 4 : code == 2 ? 1 : code == 3 ? 3 : 3;
            if (code != 10)
                got.insert(got.end(), rig.log.begin() + std::ptrdiff_t(i), rig.log.begin() + std::ptrdiff_t(i + n));
            i += n;
        }
        const Log expected(o.log, o.log + o.count);
        require(got == expected, std::string("Vehicle::_cleanupSounds ") + o.label + ": call order");
        require(std::uint32_t(v.radio().savedStation) == o.radioAfter,
                std::string("Vehicle::_cleanupSounds ") + o.label + ": +196");
        v.setDriver(nullptr, nullptr);
        words += o.count;
    }
    return words;
}

// ---------------------------------------------------------------- CSceneNode::resetTransform 0x2aed95
std::size_t resetCases() {
    Rig rig;
    auto &v = rig.load();
    auto &scene = *v.sceneNode();
    auto &root = scene.root();
    auto *a = root.findUid("a");
    auto *b = root.findUid("b");
    auto *c = root.findUid("c");
    require(a && b && c, "fixture containers");
    RetailActorSceneNode *mesh = nullptr;
    for (auto *child : a->children())
        if (child->type() != 0x6e656164)
            mesh = child;
    require(mesh != nullptr, "fixture mesh node");
    const auto perturb = [&]() {
        for (auto *n : {a, b, c, mesh}) {
            n->setPosition({1234, 5678, 9});
            n->setRotation({0.1f, 0.2f, 0.3f, 0.9f});
            n->setScale({7, 7, 7});
        }
    };
    const auto trs = [](RetailActorSceneNode &n) {
        std::vector<std::uint32_t> w;
        for (float f : n.position())
            w.push_back(bits(f));
        for (float f : n.rotation())
            w.push_back(bits(f));
        for (float f : n.scale())
            w.push_back(bits(f));
        return w;
    };
    // The original's rows per node index (root a b m d c): position, rotation, scale bits.
    const auto expected = [](const std::vector<std::vector<std::int64_t>> &rows, std::size_t node, std::size_t part) {
        std::map<std::size_t, std::vector<std::uint32_t>> out;
        std::size_t segment = 0;
        for (const auto &row : rows) {
            if (row[0] == -1) {
                ++segment;
                continue;
            }
            if (segment != part || std::size_t(row[0]) != node)
                continue;
            for (std::size_t k = 2; k < row.size(); ++k)
                out[std::size_t(row[1])].push_back(std::uint32_t(row[k]));
        }
        std::vector<std::uint32_t> flat;
        for (auto &[code, w] : out)
            flat.insert(flat.end(), w.begin(), w.end());
        return flat;
    };
    std::size_t words = 0;
    perturb();
    const auto perturbed = trs(*a);
    // Recursive on the root (repair's +16): a, b, c reset; the mesh (ISceneNode, `bx lr`) keeps its TRS.
    retailVehicleSceneResetTransform(scene, root, true);
    for (auto [node, index] : {std::pair{a, 1u}, std::pair{b, 2u}, std::pair{c, 5u}}) {
        const auto e = expected(originalResetTransformRecursive, index, 0);
        require(e.size() == 10 && trs(*node) == e, "resetTransform(root, true): SNode TRS of node " + std::to_string(index));
        words += e.size();
    }
    require(trs(*mesh) == perturbed, "resetTransform: a mesh node's ISceneNode::resetTransform is empty");
    // Recursive on a: a and b.
    perturb();
    retailVehicleSceneResetTransform(scene, *a, true);
    require(trs(*a) == expected(originalResetTransformRecursive, 1, 1) &&
                trs(*b) == expected(originalResetTransformRecursive, 2, 1) && trs(*c) == perturbed,
            "resetTransform(a, true)");
    // Not recursive: on the root nothing (no SNode); on a only a.
    perturb();
    retailVehicleSceneResetTransform(scene, root, false);
    require(expected(originalResetTransformSingle, 1, 0).empty() && trs(*a) == perturbed,
            "resetTransform(root, false) writes nothing");
    retailVehicleSceneResetTransform(scene, *a, false);
    require(trs(*a) == expected(originalResetTransformSingle, 1, 1) && trs(*b) == perturbed,
            "resetTransform(a, false): only a");
    // Through the part (repair's +16 and +324 calls).
    perturb();
    rig.host.resetTransform(v, RetailVehicleNode::scene);
    require(trs(*a) == expected(originalResetTransformRecursive, 1, 0), "resetTransform(+16) through the part");
    v.bindSceneNodes(nullptr, v.pooledScene().wheels, v.pooledScene().exterior); // OG-370: +324 = NULL
    require(!rejection([&] { rig.host.resetTransform(v, RetailVehicleNode::skin); }).empty(),
            "resetTransform(+324) of a vehicle without the pooled skin node");
    return words;
}

// ---------------------------------------------------------------- the part over its native owners
void hostPart() {
    Rig rig;
    auto &v = rig.load();
    using Node = RetailVehicleNode;
    // player: PlayerTest::GetPlayer (NULL before step 9).
    require(rig.k08.player() == nullptr, "GetPlayer() NULL before the Player exists");
    // texture: CTextureManager::getTexture; one record per name, NULL for a missing file.
    const void *texture = rig.k08.texture("./car_texture.tga");
    require(texture && texture == rig.textures.texture(1) && rig.k08.texture("./car_texture.tga") == texture &&
                rig.textures.size() == 1,
            "texture: the driver's Texture record of getTexture(name)");
    require(rig.k08.texture("./car_texture_damage.tga") == nullptr, "texture: no file is NULL");
    // constructAnimator / animatorTimeline: the OG-169 bindings (a missing resource is NULL).
    require(rig.k08.constructAnimator("./anim_car_explode.bdae") == nullptr, "constructAnimator of a missing file");
    auto animator = RetailColladaAnimator::create(explodeLibrary());
    require(rig.k08.animatorTimeline(*animator) == animator->timeline().get(), "animatorTimeline identity");
    // rootRecord: a scene no CarFactory composition registered throws.
    require(!rejection([&] { rig.k08.rootRecord(*v.sceneNode()); }).empty(), "rootRecord of an unregistered scene");
    // sceneOperations: only a scene of the CCarFactory construction has a retained owner.
    RetailActorScene foreign(carSource());
    require(!rejection([&] { rig.k08.sceneOperations(v, foreign); }).empty(), "sceneOperations without an owner");
    require(&rig.k08.gameFactory() == &rig.gameScenes, "gameFactory is CGameFactory");
    require(&rig.k08.carSoundCallbacks() == &rig.sound.callbacks, "carSoundCallbacks are K12's");
    // hasNode / node operations of a non-pooled vehicle: the scene root only.
    require(rig.k08.hasNode(v, Node::scene) && !rig.k08.hasNode(v, Node::shadow) && !rig.k08.hasNode(v, Node::siren) &&
                !rig.k08.hasNode(v, Node::repairGlass) && !rig.k08.hasNode(v, Node::interior),
            "hasNode is the original pointer test");
    auto &root = v.sceneNode()->root();
    rig.k08.setVisible(v, Node::scene, false);
    require(!root.locallyVisible(), "setVisible(+16, false)");
    rig.k08.setVisible(v, Node::scene, true);
    require(!rejection([&] { rig.k08.setVisible(v, Node::shadow, false); }).empty(), "setVisible of a NULL node");
    rig.k08.setNodePosition(v, Node::scene, {1, 2, 3});
    require(root.position() == std::array<float, 3>{1, 2, 3}, "setNodePosition: vt+0xb4");
    // GS3DStuff material helpers on the scene's material (the mesh node's material 0).
    auto *mesh = root.findUid("a")->children().front();
    for (auto *child : root.findUid("a")->children())
        if (child->materialCount())
            mesh = child;
    auto &state = mesh->materialOwner(0)->state();
    RetailMaterialState reference = state;
    rig.k08.setColor(v, Node::scene, 0xff123456u, 2);
    rig.k08.setAlpha(v, Node::scene, 0x40, 0);
    rig.k08.setMaterialFlag(v, Node::scene, 0x200, false);
    reference.setColor(0xff123456u, 2);
    reference.setAlpha(0x40, 0);
    reference.setFlag(0x200, false);
    require(state.ambient == reference.ambient && state.diffuse == reference.diffuse && state.flags == reference.flags &&
                state.emissive == reference.emissive && state.specular == reference.specular,
            "SetColor / SetAlpha / SetMaterialFlag are the native GS3DStuff helpers");
    rig.k08.setMaterialFiltering(v, Node::scene, false, true);
    require(rig.filtering.calls.size() == 1 && rig.filtering.calls[0].first == &root && rig.filtering.calls[0].second == 2,
            "setMaterialFiltering: the texture-filter owner on the node");
    // OG-234: GS3DStuff::SetMaterialType 0x2dc0a5 is the native setter (setRetailActorMaterialType): every
    // material of the subtree takes the type, and every mesh node with materials is re-registered.
    {
        std::vector<RetailActorSceneNode *> nodes{&root};
        for (std::size_t i = 0; i < nodes.size(); ++i)
            for (auto *child : nodes[i]->children())
                nodes.push_back(child);
        std::size_t materials = 0, meshes = 0;
        struct Saved {
            RetailActorMaterial *material;
            std::uint32_t type, dirty;
        };
        std::vector<Saved> saved;
        std::vector<bool> changed;
        for (auto *n : nodes) {
            changed.push_back(n->materialPasses().changed);
            n->materialPasses().changed = false;
            for (std::size_t i = 0; i < n->materialCount(); ++i)
                saved.push_back({n->materialOwner(i).get(), n->materialOwner(i)->type(),
                                 n->materialOwner(i)->state().dirtyFlags});
        }
        rig.k08.setMaterialType(v, Node::scene, 25);
        for (auto *n : nodes) {
            for (std::size_t i = 0; i < n->materialCount(); ++i, ++materials)
                require(n->materialOwner(i)->type() == 25, "SetMaterialType stores SMaterial +4 on every material");
            const bool mesh = n->type() == retailSceneMeshType || n->type() == retailSceneSkinnedMeshType;
            require(n->materialPasses().changed == (mesh && n->materialCount() != 0),
                    "SetMaterialType notifies (+0x155) the mesh nodes that have materials");
            meshes += mesh ? 1 : 0;
        }
        require(materials && meshes, "the vehicle scene has mesh materials");
        // Restore the fixture (the rest of this test reads the scene as constructed).
        for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
            it->material->setType(it->type);
            it->material->state().dirtyFlags = it->dirty;
        }
        for (std::size_t i = 0; i < nodes.size(); ++i)
            nodes[i]->materialPasses().changed = changed[i];
    }
    // addPooledChild of a scene that no edge grabs (not a pool scene): the native lifetime refusal.
    {
        const auto refused = rejection([&] { rig.k08.addPooledChild(v, root, foreign); });
        require(refused.find("0x273479") != std::string::npos && foreign.root().parent() == nullptr &&
                    std::find(root.children().begin(), root.children().end(), &foreign.root()) == root.children().end(),
                "addPooledChild of an edgeless scene throws before any change, naming the original");
    }
    // OG-246: the first-animator timeline rows. This fixture vehicle has no smoke dummy, so no pooled
    // repairGlass / repairLight root: the original dereferences the NULL node (the retail pooled roots'
    // timelines are checked in retail_collada_scene_tail_assets).
    for (const auto &refused :
         {rejection([&] { rig.k08.timeline(v, Node::repairGlass); }),
          rejection([&] { rig.k08.jumpTimeline(v, Node::repairGlass, 0); }),
          rejection([&] { rig.k08.setTimelineScale(v, Node::repairLight, 1); }),
          rejection([&] { rig.k08.setTimelineLoop(v, Node::repairGlass, false); })})
        require(refused.find("the vehicle node is NULL") != std::string::npos, "timeline rows on an absent pooled root");
    // The scene root's first animator is the vehicle's own constructScene(true) animator, when it has one.
    if (v.sceneNode()->root().animatorCount()) {
        const auto *first = retailFirstAnimatorTimeline(v.sceneNode()->root());
        const auto t = rig.k08.timeline(v, Node::scene);
        require(first ? t && t->start == first->startTime() && t->end == first->endTime() : !t,
                "timeline: getTimelineCtrl's +0x10 / +0x14");
    }
    // Sounds: stopSound(id) = SoundManager::stop(id, -1, 0); updateCarSounds = the sound feed.
    rig.sound.log = &rig.log;
    rig.k08.stopSound(119);
    require(rig.log == Log({1u, 119u, 0xffffffffu, 0u}), "stopSound(id): stop(id, -1, 0)");
    rig.sound.log = nullptr;
    rig.k08.stopCarSounds(v);
    require(v.soundFeed().mode == 2, "stopCarSounds: +448 = 2");
    // vehicleDestroyed: EvVehicleDestroyed (20) with the vehicle.
    rig.k08.vehicleDestroyed(v);
    require(rig.destroyed.events.size() == 1 && rig.destroyed.events[0].first == 20 &&
                rig.destroyed.events[0].second == &v,
            "vehicleDestroyed raises EvVehicleDestroyed (20)");
    // displayOnMinimap without a MiniMap: the LevelObject +4 0x20 flag only.
    rig.k08.displayOnMinimap(v, true, true);
    require((v.flags() & 0x20u) != 0, "displayOnMinimap(true) sets flags4 0x20");
    rig.k08.displayOnMinimap(v, false, true);
    require((v.flags() & 0x20u) == 0, "displayOnMinimap(false) clears it");

    // Explosion animation (K09 startExplosionAnimation / removeExplosionAnimation).
    require(v.explosionAnimatorObject() && v.explosionTimelineObject(), "loadExplosion stored the animator / timeline");
    auto *collada = dynamic_cast<RetailColladaAnimator *>(v.explosionAnimatorObject().get());
    auto &timeline = *collada->timeline();
    const auto animatorsBefore = root.animatorCount();
    rig.k08.startExplosionAnimation(v);
    require(root.animatorCount() == animatorsBefore + 1 && !timeline.getLoop() && timeline.currentClipIndex() == 0 &&
                timeline.timeMs() == timeline.startTime(),
            "explode: addAnimator, setClip(0), setLoop(false), jumpTo(startTime)");
    rig.host.log = &rig.log;
    rig.log.clear();
    timeline.update(0);
    timeline.update(100000);
    rig.host.log = nullptr;
    require(v.state().explosionFinished && !v.state().exploding && rig.log == Log({20u, 0u}),
            "VehicleExplosionAnimCallback: postExplosion (immobilize, hideWheels)");
    rig.k08.removeExplosionAnimation(v);
    require(root.animatorCount() == animatorsBefore, "repair: removeAnimator(explosionAnimator)");

    // ~Vehicle's sound and animator teardown.
    rig.sound.station = 9;
    rig.k08.saveAndStopRadio(v);
    require(v.radio().savedStation == 9, "saveAndStopRadio: +196 = radioStation");
    std::weak_ptr<RetailActorSceneAnimator> held = v.explosionAnimatorObject();
    rig.k08.destroyCarSounds(v);
    require(!v.carSoundsObject(), "destroyCarSounds: delete carSounds");
    require(!rejection([&] { rig.k08.updateCarSounds(v, 0, 1); }).empty(), "UpdateCarSounds without CarSounds");
    rig.k08.dropExplosionAnimator(v);
    require(!v.explosionAnimatorObject() && held.expired(), "dropExplosionAnimator: the construction reference");
    // The rest of ~Vehicle with both released (vehicleDestroyed once more).
    rig.vehicle.reset();
    require(rig.destroyed.events.size() == 2, "~Vehicle raises EvVehicleDestroyed");
}

// ---------------------------------------------------------------- OG-344: CustomBillboardSceneNode
// og344_oracle.py's tree: a CCarFactory / CGameFactory billboard 'bb' (billboard=1) with, in child order,
// a container 'k', a mesh and a nested scene root 'r' (addChild edge) whose container 'g' is an SNode of
// that scene's own source. The nested scene's visual-scene container (CSceneNode with a NULL SNode, as
// the oracle's 'r') writes nothing.
std::size_t billboardResetCases() {
    const auto outer = std::make_shared<RetailActorSceneSource>();
    {
        auto &m = outer->model;
        m.path = "og344_billboard.bdae";
        m.materialCatalog = {{"material", CityMaterial{}}};
        CityMesh mesh;
        mesh.name = "quad";
        mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        mesh.buffers.push_back({"symbol", {0, 1, 2}});
        mesh.rawBoundsCm = {{{0, 0, 0}, {1, 1, 0}}};
        m.meshes.push_back(mesh);
        m.nodes.push_back(authoredNode("bb", -1, {-12.5f, 40.0f, 7.25f}, {0.0f, 0.38268343f, 0.0f, 0.9238795f},
                                       {2.0f, 2.0f, 0.5f}));
        m.nodes[0].userProperties = "billboard=1;";
        m.nodes[0].geometry.push_back({"", "quad", {{"", "material", 0}}});
        m.nodes[0].instances.push_back({3, 0, "", "quad", false});
        m.nodes.push_back(authoredNode("k", 0, {3.0f, -4.0f, 5.5f}, {0.5f, -0.5f, 0.5f, 0.5f}, {1.0f, 1.5f, 2.0f}));
        m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    }
    const auto inner = std::make_shared<RetailActorSceneSource>();
    {
        auto &m = inner->model;
        m.path = "og344_nested.bdae";
        // The nested scene's own SNode 0 differs from the outer one: resolving 'g' against the outer
        // source would restore bb's TRS.
        m.nodes.push_back(authoredNode("g", -1, {0.0f, 0.0f, 250.0f}, {0, 0, 0, 1}, {0.75f, 0.75f, 0.75f}));
        m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    }
    std::size_t words = 0;
    for (const auto factory : {RetailActorNodeFactory::carFactory, RetailActorNodeFactory::gameFactory}) {
        RetailActorGraph graph;
        auto scene = std::make_shared<RetailActorScene>(outer, factory);
        auto nested = std::make_shared<RetailActorScene>(inner, factory);
        graph.attachActor(scene);
        RetailActorSceneNode *bb = nullptr;
        for (const auto &node : scene->nodes())
            if (node->customBillboard())
                bb = node.get();
        require(bb && bb->type() == retailActorRootType && bb->sourceIndex() == 0u,
                "billboard=1: a CustomBillboardSceneNode carrying its SNode (+0x16c)");
        auto *k = bb->findUid("k");
        auto *g = nested->root().findUid("g");
        RetailActorSceneNode *mesh = nullptr;
        for (auto *child : bb->children())
            if (child->mesh())
                mesh = child;
        require(k && g && mesh, "billboard fixture nodes");
        graph.addChild(*bb, RetailActorGraph::reference(nested));
        require(bb->children().back() == &nested->root() && k->parent() == bb, "the nested scene under the billboard");
        const auto perturb = [&]() {
            for (auto *n : {bb, k, mesh, &nested->root(), g}) {
                n->setPosition({1234, 5678, 9});
                n->setRotation({0.1f, 0.2f, 0.3f, 0.9f});
                n->setScale({7, 7, 7});
            }
        };
        const auto trs = [](const RetailActorSceneNode &n) {
            std::vector<std::uint32_t> w;
            for (float f : n.position())
                w.push_back(bits(f));
            for (float f : n.rotation())
                w.push_back(bits(f));
            for (float f : n.scale())
                w.push_back(bits(f));
            return w;
        };
        // Rows per node index (bb k m r g) in call order.
        const auto expected = [](const std::vector<std::vector<std::int64_t>> &rows, std::size_t node) {
            std::vector<std::uint32_t> flat;
            for (const auto &row : rows)
                if (std::size_t(row[0]) == node)
                    for (std::size_t i = 2; i < row.size(); ++i)
                        flat.push_back(std::uint32_t(row[i]));
            return flat;
        };
        require(originalBillboardSNodeWord - originalBillboardSceneNodeOffset == 0x16c,
                "the original billboard ctor stores its SNode as its CSceneNode's +0x16c");
        perturb();
        const auto perturbed = trs(*mesh);
        retailVehicleSceneResetTransform(*scene, *bb, true);
        for (auto [node, index] : {std::pair{bb, 0u}, std::pair{k, 1u}, std::pair{g, 4u}}) {
            const auto e = expected(originalBillboardResetTransformRecursive, index);
            require(e.size() == 10 && trs(*node) == e,
                    "CSceneNode::resetTransform(true) on a CustomBillboardSceneNode: node " + std::to_string(index));
            words += e.size();
        }
        require(trs(*mesh) == perturbed && trs(nested->root()) == perturbed,
                "the mesh (bx lr) and the nested CRootSceneNode (NULL SNode) keep their TRS");
        perturb();
        retailVehicleSceneResetTransform(*scene, *bb, false);
        require(trs(*bb) == expected(originalBillboardResetTransformSingle, 0) && trs(*k) == perturbed &&
                    trs(*g) == perturbed && expected(originalBillboardResetTransformSingle, 1).empty(),
                "CSceneNode::resetTransform(false) on a CustomBillboardSceneNode: only its own SNode");
        // From the outer scene root (repair's +16): the root has no SNode; the billboard and below reset.
        perturb();
        retailVehicleSceneResetTransform(*scene, scene->root(), true);
        require(trs(*bb) == expected(originalBillboardResetTransformRecursive, 0) &&
                    trs(*g) == expected(originalBillboardResetTransformRecursive, 4),
                "resetTransform(root, true) reaches the billboard and the nested scene");
    }
    return words;
}

// OG-248: Vehicle::grabSceneNode 0x310499's mount->addChild(pooled scene) (ISceneNode::addChild 0x273479)
// through the part: the pooled scene (under the global root since SceneNodeManager's Node constructor
// 0x321659) moves under the vehicle-scene mount by RetailActorGraph's nested edge, which grabs it.
void pooledChild() {
    Rig rig;
    auto &v = rig.load();
    auto &root = v.sceneNode()->root();
    auto *mountA = root.findUid("a");
    auto *mountC = root.findUid("c");
    require(mountA && mountC, "the fixture's mounts");
    const int pool = rig.pools.findOrCreatePool("og248_smoke.bdae", 2, &rig.gameScenes);
    auto *glass = rig.pools.grab(pool, nullptr, 0, nullptr);
    auto *light = rig.pools.grab(pool, nullptr, 0, nullptr);
    require(glass && light && glass != light, "two pooled scenes");
    const auto isChild = [](RetailActorSceneNode &parent, RetailActorSceneNode &child) {
        return std::find(parent.children().begin(), parent.children().end(), &child) != parent.children().end();
    };
    require(glass->root().parent() == &rig.graph.root() && isChild(rig.graph.root(), glass->root()),
            "a pool scene starts under the global root");
    const auto before = mountA->children().size();
    rig.k08.addPooledChild(v, *mountA, *glass);
    rig.k08.addPooledChild(v, *mountA, *light);
    require(glass->root().parent() == mountA && light->root().parent() == mountA &&
                mountA->children().size() == before + 2 && mountA->children()[before] == &glass->root() &&
                mountA->children()[before + 1] == &light->root(),
            "addPooledChild appends the pooled roots under the mount in call order");
    require(!isChild(rig.graph.root(), glass->root()) && !isChild(rig.graph.root(), light->root()),
            "addChild's remove(): the pooled roots leave the global root");
    require(RetailActorGraph::edgeReference(glass->root()).actorScene() == glass &&
                RetailActorGraph::edgeReference(light->root()).actorScene() == light,
            "the mount's edge grabs the pooled scene");
    require(glass->root().sceneManager() == &rig.graph && rig.graph.hierarchyChanged(),
            "setParent inherits the mount's manager and the manager is notified");
    // The pooled scene stays invisible (the Node constructor's setVisible(false)) under the mount.
    require(!glass->root().visible(), "visibility re-inherited: the hidden pool scene stays hidden");
    // addChild of the mount itself changes nothing (0x273484 child == this).
    rig.k08.addPooledChild(v, glass->root(), *glass);
    require(glass->root().parent() == mountA && mountA->children().size() == before + 2, "self addChild is a no-op");
    // Re-adding under another mount moves the scene (a re-grabbed scene still under an old mount).
    rig.k08.addPooledChild(v, *mountC, *glass);
    require(glass->root().parent() == mountC && mountC->children().back() == &glass->root() &&
                mountA->children().size() == before + 1 && mountA->children()[before] == &light->root(),
            "addPooledChild reparents a scene already under another mount");
}

// A vehicle destroyed mid-explosion: its explosion animator stays on the (factory-retained) scene and
// the timeline runs on. The original leaves VehicleExplosionAnimCallback(this) on the timeline (a
// use-after-free at its end); dropExplosionAnimator clears it, so the end calls nothing.
void destroyedMidExplosion() {
    Rig rig;
    auto &v = rig.load();
    auto &root = v.sceneNode()->root();
    rig.k08.startExplosionAnimation(v);
    auto *collada = dynamic_cast<RetailColladaAnimator *>(v.explosionAnimatorObject().get());
    require(collada != nullptr, "the explosion animator is the RetailColladaAnimator");
    const std::shared_ptr<RetailTimeline> timeline = collada->timeline();
    const auto animators = root.animatorCount();
    rig.vehicle.reset(); // ~Vehicle: destroyCarSounds, dropExplosionAnimator (the scene keeps its reference)
    require(root.animatorCount() == animators && rig.factory.made.size() == 1,
            "the scene still lists the explosion animator after ~Vehicle");
    rig.host.log = &rig.log;
    rig.log.clear();
    timeline->update(0);
    timeline->update(100000);
    rig.host.log = nullptr;
    require(rig.log.empty(), "no postExplosion of the destroyed vehicle at the timeline's end");
}
} // namespace

int main() {
    try {
        const auto cleanup = cleanupCases();
        const auto reset = resetCases();
        const auto billboard = billboardResetCases();
        hostPart();
        pooledChild();
        destroyedMidExplosion();
        std::cout << "OG-193 K08 matched original execution: Vehicle::_cleanupSounds (" << cleanup
                  << " call words), CSceneNode::resetTransform (" << reset
                  << " TRS words), the CustomBillboardSceneNode C1 / resetTransform (" << billboard
                  << " TRS words); K08 RetailVehicleHost part, the pooled-child edge and the mid-explosion teardown checked.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
