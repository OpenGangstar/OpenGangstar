// OG-136 world-load driver. Synthetic checks always run: the GSLoading /
// GS3DStuff::load step machine over in-memory files, SpawnGameObject,
// InitWorld, the canonical Vehicle/NPC creators. With `--assets <dir>` the
// native driver runs GSLoading::update over the retail data to completion
// (steps 0..13, NPC::init on every NPC, OG-145) and the complete trace is
// compared with the digest of the projected ORIGINAL ARM execution
// (port/build/reviews/OG-156/og156_world.py: the OG156 mixin over OG-157's
// og157_world.py, which extends OG-145 og145_world.py with the real
// setupSceneNode / bindAnimation / loadExplosion / Init*Sounds); with
// `--assets <dir> <og156_original.trace>` it is compared line by line, and
// `--dump <dir> <out>` writes the native trace.
#include "retail_world_load.h"
#include "retail_player_object.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "retail_actor_animation_host.h"
#include "retail_actor_graph.h"
#include "retail_minimap.h"
#include "retail_scene.h"
#include "retail_world_resources.h"
#ifdef RETAIL_WORLD_LOAD_SESSION
#include "retail_achievements.h"
#include "retail_hud.h"
#include "retail_session.h"
#include "retail_sprite.h"
#include "world_host_achievements.h"
#include "world_host_hud.h"
#include "world_host_wanted.h"
#endif

#include <algorithm>
#include <deque>
#include <exception>
#include <iterator>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<unsigned char>;
using Lines = std::vector<std::string>;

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
[[noreturn]] void unreached(const char *what) {
    throw std::logic_error(std::string("Host call not reached by the world-load fixtures: ") + what);
}

std::string hex(const std::string &value) {
    static const char digits[] = "0123456789abcdef";
    std::string out = "s:";
    for (unsigned char c : value) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}
std::string hexName(const char *value) { return value ? hex(value) : "null"; }
std::string bits(float value) {
    std::uint32_t word;
    std::memcpy(&word, &value, 4);
    char text[16];
    std::snprintf(text, sizeof text, "%08x", word);
    return text;
}
std::string hexWord(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "%x", value);
    return text;
}
std::string stripDot(std::string name) { return name.rfind("./", 0) == 0 ? name.substr(2) : name; }

// ------------------------------------------------------------------ trace
struct Trace {
    Lines lines;
    std::int32_t step = -1; // GS3DStuff::load step being run, -1 outside.
    int ctx = -1;           // Ordinal whose canonical ctor/Load is running.
    bool inPool = false;
    bool teardown = false; // set once the rig releases the manager (~Vehicle / ~NPC hosts)
    Lines pending;         // OG-159: `x159` observations, written after the step (og159_world.py)
    void line(std::string s) { lines.push_back(std::move(s)); }
    // A landmark of the ORIGINAL call sequence that this host call stands for.
    void call(const std::string &s) { lines.push_back("call " + (step < 0 ? std::string("-") : std::to_string(step)) + " " + s); }
    void ext(const std::string &s) { lines.push_back("ext " + std::to_string(ctx) + " " + s); }
};

// ------------------------------------------------------------------ files
class MemoryStream final : public IFileStream {
  public:
    explicit MemoryStream(Bytes b) : data(std::move(b)) {}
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
    Bytes data;
    std::size_t at = 0;
};

// ResStream boundary: every opened resource is logged (name without "./").
class Files final : public FileSystemBase {
  public:
    Files(Trace &t, FileSystemBase *disk) : trace(t), inner(disk) {}
    std::map<std::string, Bytes> memory;
    const char *getRootPath() const override { return ""; }
    const char *getResourcesPath() const override { return ""; }
    const char *getSaveFilesPath() const override { return ""; }
    void closeFile(IFileStream *&file) override {
        delete file;
        file = nullptr;
    }
    IFileStream *openFile(const char *) override { unreached("FileSystemBase::openFile"); }
    IFileStream *openSavefile(const char *) override { unreached("FileSystemBase::openSavefile"); }
    IFileStream *openResource(const char *name) override {
        const auto key = stripDot(name);
        Bytes bytes;
        if (const auto found = memory.find(key); found != memory.end()) {
            bytes = found->second;
        } else if (inner) {
            const std::unique_ptr<IFileStream> file(inner->openResource(name));
            if (!file)
                return nullptr;
            bytes.resize(static_cast<std::size_t>(file->size()));
            file->read(bytes.data(), bytes.size());
        } else {
            return nullptr;
        }
        // OG-159: loadCityScriptProgram (the native allscripts.gmap framing that
        // ScriptManager::loadScript composes) also validates ScriptChapterStartup.array, a read
        // the original loadScript does not make. It is written as a `nativeread` line, which the
        // comparison counts and excludes.
        trace.line((key == "ScriptChapterStartup.array" ? "nativeread " : "resstream ") + hex(key) + " " +
                   std::to_string(bytes.size()));
        return new MemoryStream(std::move(bytes));
    }

  private:
    Trace &trace;
    FileSystemBase *inner;
};

// ------------------------------------------------------------------ scenes
std::shared_ptr<const RetailActorSceneSource> sourceFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "game-object.bdae";
    CityMaterial value;
    m.materialCatalog = {{"material", value}};
    for (const char *name : {"body", "shadow-mesh"}) {
        CityMesh mesh;
        mesh.name = name;
        mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        mesh.buffers.push_back({"symbol", {0, 1, 2}});
        mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -1, -1}, {1, 1, 1}}};
        m.meshes.push_back(mesh);
    }
    const auto add = [&](const char *uid, const char *mesh) {
        CityNode node{};
        node.name = uid;
        node.parent = -1;
        node.rotation = {0, 0, 0, 1};
        node.scale = {1, 1, 1};
        if (mesh) {
            node.geometry.push_back({"", mesh, {{"", "", 0}}});
            node.instances.push_back({3, 0, "", mesh, false});
        }
        m.nodes.push_back(node);
    };
    add("body-node", "body");
    // OG-157: every UID the Vehicle/NPC scene setups look up. Each is present
    // in every retail car_*.bdae (vehicle UIDs) and char_*.bdae (NPC UIDs);
    // the shadow-node carries its authored ordinary first mesh child.
    add("Bip01-node", nullptr);
    add("shadow-node", "shadow-mesh");
    for (const char *uid : {"l_h_weapon-node", "r_h_weapon-node", "dummy_door_front_left-node",
                            "dummy_door_front_right-node", "car_body-mesh-morpher-skin", "interior-node",
                            "wheel_front_left-node", "wheel_front_right-node", "wheel_back_left-node",
                            "wheel_back_right-node", "car_body-node", "dummy_p_smoke_00-node"})
        add(uid, nullptr);
    m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    return result;
}

struct Timer final : RetailScenePoolTimer {
    Trace &trace;
    std::uint32_t now = 1000;
    explicit Timer(Trace &t) : trace(t) {}
    std::uint32_t getRealTime() override {
        trace.inPool = true;
        return now += 10;
    }
};

// CGameFactory / CCarFactory construction boundary (both log like OG-116).
struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source = sourceFixture();
    Trace &trace;
    // Every construction's genuine owner (CGameFactory and CCarFactory alike), for
    // the scene operations' retained actor.
    static std::map<const RetailActorScene *, std::weak_ptr<RetailActorScene>> &builtScenes() {
        static std::map<const RetailActorScene *, std::weak_ptr<RetailActorScene>> scenes;
        return scenes;
    }
    explicit Factory(Trace &t) : trace(t) {}
    std::shared_ptr<RetailActorScene> make() {
        auto scene = std::make_shared<RetailActorScene>(source);
        builtScenes()[scene.get()] = scene;
        return scene;
    }
    std::shared_ptr<RetailActorScene> owner(RetailActorScene &scene) const {
        const auto found = builtScenes().find(&scene);
        auto live = found == builtScenes().end() ? nullptr : found->second.lock();
        if (!live)
            throw std::logic_error("Scene without its genuine construction owner.");
        return live;
    }
    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override {
        if (!trace.inPool)
            trace.line("scene " + hex(name));
        return make();
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &scene, const std::string &node) override {
        trace.line("node " + hex(scene) + " " + hex(node));
        return make();
    }
};

// ------------------------------------------------------------------ scene operations (OG-157)
// Labels of the identities the setups store (og157_world.py labels).
struct Labels {
    std::map<const void *, std::string> name;
    std::map<const void *, std::weak_ptr<RetailActorSceneAnimator>> animators;
    std::deque<int> tokens; // texture / record / timeline handles
    const std::string &of(const void *p) const {
        static const std::string null = "null", unlabeled = "unlabeled";
        if (!p)
            return null;
        const auto found = name.find(p);
        return found == name.end() ? unlabeled : found->second;
    }
    const void *token(const std::string &label) {
        tokens.push_back(0);
        name[&tokens.back()] = label;
        return &tokens.back();
    }
};

// The existing RetailActorAnimationHost over a genuine retained scene; each
// operation is recorded as the original endpoint call it implements (the
// canonical `ext` lines of og157_world.py), then performed by the real host.
// releaseAnimatorReference (IReferenceCounted::drop) and registerShadow (the
// root addChild) are compared through state: the animator reference counts
// and the shadow's parent in the `params` lines.
struct SceneOps final : RetailActorAnimationSceneHost {
    Trace &trace;
    Labels &labels;
    int n;
    RetailActorAnimationHost inner;
    std::string animator;
    SceneOps(Trace &t, Labels &l, int ordinal, std::shared_ptr<RetailActorScene> scene, RetailActorGraph &graph,
             RetailActorAnimationGlobals &globals)
        : trace(t), labels(l), n(ordinal), inner(std::move(scene), graph, globals) {
        labels.name[inner.actorInstance()] = "scene";
    }
    void ext(const std::string &s) { trace.line("ext " + std::to_string(n) + " " + s); }
    const CityScene &sourceModel() const override { return inner.sourceModel(); }
    const void *actorInstance() const override { return inner.actorInstance(); }
    void constructAnimator(std::string_view resource) override {
        ext("constructAnimator " + hex(std::string(resource)) + " default");
        animator = "anim:" + hex(std::string(resource));
        inner.constructAnimator(resource);
    }
    bool hasSharedTimeline() const override { return inner.hasSharedTimeline(); }
    void retainAnimatorTimeline(const std::array<std::int32_t, 7> &fists) override {
        ext("getTimelineCtrl " + animator);
        inner.retainAnimatorTimeline(fists);
    }
    void clearAnimatorTimeline() override {
        ext("setTimelineCtrl " + animator + " null");
        inner.clearAnimatorTimeline();
    }
    void bindAnimatorToActor() override {
        ext("onBind " + animator + " scene");
        inner.bindAnimatorToActor();
    }
    void releaseAnimatorReference() override { inner.releaseAnimatorReference(); }
    const void *findNodeByUID(std::string_view uid) override {
        ext("getSceneNodeFromUID scene " + hex(std::string(uid)));
        const void *node = inner.findNodeByUID(uid);
        if (node)
            labels.name[node] = "uid:" + hex(std::string(uid));
        return node;
    }
    void setFirstChildRenderingLayer(const void *node, std::int32_t layer) override {
        ext("setRenderingLayer child:" + labels.of(node) + " " + std::to_string(layer));
        inner.setFirstChildRenderingLayer(node, layer);
    }
    void setColor(const void *node, std::uint32_t color, std::uint32_t type) override {
        ext("SetColor " + labels.of(node) + " " + hexWord(color) + " " + std::to_string(type));
        inner.setColor(node, color, type);
    }
    void setMaterialFlag(const void *node, std::uint32_t flag, bool value) override {
        ext("SetMaterialFlag " + labels.of(node) + " " + hexWord(flag) + " " + (value ? "1" : "0"));
        inner.setMaterialFlag(node, flag, value);
    }
    void registerShadow(const void *node) override { inner.registerShadow(node); }
    const void *findMesh() override {
        ext("FindAMesh scene");
        const void *mesh = inner.findMesh();
        labels.name[mesh] = "mesh";
        return mesh;
    }
};

// CColladaDatabase::constructAnimator's animator (DefaultFactory resource):
// its onBind is the node's addAnimator (vt+0x7c) observation.
struct TestAnimator final : RetailActorSceneAnimator {
    Trace &trace;
    Labels &labels;
    TestAnimator(Trace &t, Labels &l) : trace(t), labels(l) {}
    void onBind(RetailActorSceneNode &node) override {
        trace.ext("addAnimator " + labels.of(&node) + " " + labels.of(this));
    }
    void onUnbind(RetailActorSceneNode &) noexcept override {}
    void animateNode(RetailActorSceneNode &, std::uint32_t) override {}
};
struct SoundCallbacks final : CarSoundCallbacks {
    bool isSoundPlaying(int, int) override { unreached("CarSounds isSoundPlaying"); }
    int play(int, bool, float, float) override { unreached("CarSounds play"); }
    void stop(int, int) override { unreached("CarSounds stop"); }
    void setPitch(int, int, float) override { unreached("CarSounds setPitch"); }
    void setVolume(int, int, float) override { unreached("CarSounds setVolume"); }
};

struct TargetHosts final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    RetailCharacterTarget &player() override { unreached("PlayerTest::GetPlayer during loading"); }
    RetailLevelObjectLock &lock() override { unreached("Lock::getInstance during loading"); }
    void removeChild(RetailActorScene &, RetailActorScene &) override { unreached("highlight removeChild"); }
};

// ------------------------------------------------------------------ objects
// Identity of every created object: ordinal and kind in creation order.
struct Registry {
    int next = 0;
    std::vector<RetailLevelObject *> byOrdinal; // nullptr for SpawnPoints
    std::vector<std::string> kinds;
    std::map<const void *, int> ordinal;
    int add(RetailLevelObject *object, const std::string &kind) {
        const int n = next++;
        byOrdinal.push_back(object);
        kinds.push_back(kind);
        if (object)
            ordinal[object] = n;
        return n;
    }
    int of(const void *object) const {
        const auto found = ordinal.find(object);
        if (found == ordinal.end())
            throw std::logic_error("Unknown object identity.");
        return found->second;
    }
};

std::string basicTokens(const CityGameObjectBasic &b) {
    std::ostringstream out;
    out << b.objectType << ' ' << hex(b.name) << ' ' << hexWord(static_cast<std::uint32_t>(b.objectFields[0]))
        << ' ' << b.objectFields[1] << ' ' << b.objectFields[2] << ' ' << b.objectFields[3] << ' ' << hex(b.model)
        << ' ' << hex(b.node) << ' ' << b.poolSize;
    for (float v : b.position)
        out << ' ' << bits(v);
    for (float v : b.rotation)
        out << ' ' << bits(v);
    for (float v : b.scale)
        out << ' ' << bits(v);
    return out.str();
}
struct Tail {
    std::ostringstream out;
    Tail &i(std::int32_t v) {
        out << ' ' << v;
        return *this;
    }
    Tail &s(const std::string &v) {
        out << ' ' << hex(v);
        return *this;
    }
    Tail &f(float v) {
        out << ' ' << bits(v);
        return *this;
    }
    Tail &b(bool v) {
        out << ' ' << (v ? 1 : 0);
        return *this;
    }
};

// ------------------------------------------------------------------ hosts
// Teardown-only sinks: the manager's final release runs ~Vehicle / ~NPC, which
// is outside the load proof; outside teardown these calls are unreached. An
// object released while an exception unwinds (a failed creation) does not
// throw a second time from its destructor: the first exception is reported.
#define TEARDOWN(name)     do {         if (!trace.teardown && !std::uncaught_exceptions())             unreached(name);     } while (0)

struct VehicleHost final : RetailVehicleHost {
    Trace &trace;
    Registry &registry;
    VehicleHost(Trace &t, Registry &r) : trace(t), registry(r) {}
    // OG-157 owners the rig binds.
    Labels *labels = nullptr;
    Factory *gameScenes = nullptr;
    RetailScenePoolFactory *game = nullptr;
    RetailActorGraph *graph = nullptr;
    RetailActorAnimationGlobals *animation = nullptr;
    RetailLevelObjectTables *tables = nullptr;
    std::map<const RetailActorScene *, std::string> *setupKinds = nullptr;
    SoundCallbacks sounds;
    // Vehicle::loadExplosion / setupSceneNode endpoints (og157_world.py configuration).
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource) override {
        trace.ext("constructAnimator " + hex(resource) + " default");
        auto animator = std::make_shared<TestAnimator>(trace, *labels);
        labels->name[animator.get()] = "anim:" + hex(resource);
        labels->animators[animator.get()] = animator;
        return animator;
    }
    const void *animatorTimeline(RetailActorSceneAnimator &animator) override {
        trace.ext("getTimelineCtrl " + labels->of(&animator));
        return labels->token("timeline");
    }
    const void *texture(const std::string &name) override {
        trace.ext("getTexture " + hex(name));
        return labels->token("tex:" + hex(name));
    }
    void *rootRecord(RetailActorScene &) override { return const_cast<void *>(labels->token("record")); }
    // The setup marker (og157_world.py `setup` line) precedes every setup
    // operation; WarmUp manages its pool with 19 words.
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &v, RetailActorScene &scene) override {
        const int n = registry.of(static_cast<RetailLevelObject *>(&v));
        trace.ctx = n;
        trace.line("setup Vehicle " + std::to_string(n) + " pool=" +
                   std::to_string(tables->poolId[v.cachedMetatype()]) + " count=19");
        (*setupKinds)[&scene] = "Vehicle";
        return std::make_unique<SceneOps>(trace, *labels, n, gameScenes->owner(scene), *graph, *animation);
    }
    RetailScenePoolFactory &gameFactory() override { return *game; }
    CarSoundCallbacks &carSoundCallbacks() override { return sounds; }
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &, int count, b2Body &) override { unreached("RetailVehicleHost::createPhysicAttributes"); }
    const RetailLevelObject *player() override {
        TEARDOWN("RetailVehicleHost::player");
        return nullptr;
    }
    RetailVehicle *playerVehicle() override { unreached("RetailVehicleHost::playerVehicle"); }
    void driftFinished() override { unreached("RetailVehicleHost::driftFinished"); }
    void jumpFinished() override { unreached("RetailVehicleHost::jumpFinished"); }
    void addDistanceDriven(float) override { unreached("RetailVehicleHost::addDistanceDriven"); }
    void addCurrentDriftDistance(float) override { unreached("RetailVehicleHost::addCurrentDriftDistance"); }
    void addCurrentJumpDistance(float) override { unreached("RetailVehicleHost::addCurrentJumpDistance"); }
    void recordOnJump(std::int32_t flags) override { unreached("RetailVehicleHost::recordOnJump"); }
    bool hasLightMounts(RetailVehicle &) override { unreached("RetailVehicleHost::hasLightMounts"); }
    float rearDamage(RetailVehicle &) override { unreached("RetailVehicleHost::rearDamage"); }
    std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &) override { unreached("RetailVehicleHost::lightMountOffsets"); }
    void setLightMounts(RetailVehicle &, const RetailVehiclePoint &rear, const RetailVehiclePoint &front) override { unreached("RetailVehicleHost::setLightMounts"); }
    void selectLights(RetailVehicle &, std::int32_t direction) override { unreached("RetailVehicleHost::selectLights"); }
    void lightsOff(RetailVehicle &) override { unreached("RetailVehicleHost::lightsOff"); }
    void siren(RetailVehicle &, bool on) override { unreached("RetailVehicleHost::siren"); }
    void loadScene(RetailVehicle &, RetailActorScene &, const CityVehicleDefinition &) override { unreached("RetailVehicleHost::loadScene"); }
    void finishLoadScene(RetailVehicle &, RetailActorScene &) override { unreached("RetailVehicleHost::finishLoadScene"); }
    bool hasNode(RetailVehicle &, RetailVehicleNode) override {
        TEARDOWN("RetailVehicleHost::hasNode");
        return false;
    }
    void setVisible(RetailVehicle &, RetailVehicleNode, bool) override { unreached("RetailVehicleHost::setVisible"); }
    void setMaterialType(RetailVehicle &, RetailVehicleNode, std::int32_t type) override { unreached("RetailVehicleHost::setMaterialType"); }
    void setMaterialFlag(RetailVehicle &, RetailVehicleNode, std::int32_t flag, bool) override { unreached("RetailVehicleHost::setMaterialFlag"); }
    void setAlpha(RetailVehicle &, RetailVehicleNode, std::uint8_t alpha, std::int32_t color) override { unreached("RetailVehicleHost::setAlpha"); }
    void setColor(RetailVehicle &, RetailVehicleNode, std::uint32_t argb, std::int32_t color) override { unreached("RetailVehicleHost::setColor"); }
    void setMaterialFiltering(RetailVehicle &, RetailVehicleNode, bool, bool) override { unreached("RetailVehicleHost::setMaterialFiltering"); }
    void setBodyTexture(RetailVehicle &, bool damaged) override { unreached("RetailVehicleHost::setBodyTexture"); }
    void resetTransform(RetailVehicle &, RetailVehicleNode) override { unreached("RetailVehicleHost::resetTransform"); }
    std::optional<RetailVehicleTimeline> timeline(RetailVehicle &, RetailVehicleNode) override { unreached("RetailVehicleHost::timeline"); }
    void jumpTimeline(RetailVehicle &, RetailVehicleNode, std::int32_t time) override { unreached("RetailVehicleHost::jumpTimeline"); }
    void setTimelineScale(RetailVehicle &, RetailVehicleNode, float scale) override { unreached("RetailVehicleHost::setTimelineScale"); }
    void enableSkinning(RetailVehicle &, bool) override { unreached("RetailVehicleHost::enableSkinning"); }
    void toggleInterior(RetailVehicle &, bool) override { unreached("RetailVehicleHost::toggleInterior"); }
    void enableBackfaceCulling(RetailVehicle &, bool) override { unreached("RetailVehicleHost::enableBackfaceCulling"); }
    void startExplosionAnimation(RetailVehicle &) override { unreached("RetailVehicleHost::startExplosionAnimation"); }
    void removeExplosionAnimation(RetailVehicle &) override { unreached("RetailVehicleHost::removeExplosionAnimation"); }
    void resetLights(RetailVehicle &) override { unreached("RetailVehicleHost::resetLights"); }
    void setWheelsVisible(RetailVehicle &, bool) override { unreached("RetailVehicleHost::setWheelsVisible"); }
    void setDoorSoundSuppression(RetailVehicle &, std::int32_t) override { unreached("RetailVehicleHost::setDoorSoundSuppression"); }
    bool isDoorOpened(RetailVehicle &, bool left) override { unreached("RetailVehicleHost::isDoorOpened"); }
    bool doorInTransition(RetailVehicle &, bool left) override { unreached("RetailVehicleHost::doorInTransition"); }
    void closeDoor(RetailVehicle &, bool left) override { unreached("RetailVehicleHost::closeDoor"); }
    bool isSoundPlaying(std::int32_t id) override { unreached("RetailVehicleHost::isSoundPlaying"); }
    std::int32_t playSound(std::int32_t id, bool loop, bool flag) override { unreached("RetailVehicleHost::playSound"); }
    void stopSound(std::int32_t id) override { TEARDOWN("RetailVehicleHost::stopSound"); }
    std::int32_t lrand48() override { unreached("RetailVehicleHost::lrand48"); }
    void saveAndStopRadio(RetailVehicle &) override { TEARDOWN("RetailVehicleHost::saveAndStopRadio"); }
    std::int32_t carSoundMode(RetailVehicle &) override { unreached("RetailVehicleHost::carSoundMode"); }
    void stopCarSounds(RetailVehicle &) override { TEARDOWN("RetailVehicleHost::stopCarSounds"); }
    void updateCarSounds(RetailVehicle &, float enginePitchSpeed, std::uint32_t gear) override { TEARDOWN("RetailVehicleHost::updateCarSounds"); }
    // OG-142 host surface (step / _processAIFlags / siren callees); not reached by world load.
    void raiseVehicleEvent(RetailVehicle &, std::int32_t) override { unreached("RetailVehicleHost::raiseVehicleEvent"); }
    void setNodePosition(RetailVehicle &, RetailVehicleNode, const RetailVehiclePoint &) override { unreached("RetailVehicleHost::setNodePosition"); }
    void setNodeRotation(RetailVehicle &, RetailVehicleNode, const RetailSceneQuaternion &) override { unreached("RetailVehicleHost::setNodeRotation"); }
    void stopSoundChannel(std::int32_t, std::int32_t, std::int32_t) override { TEARDOWN("RetailVehicleHost::stopSoundChannel"); }
    void setSoundSourcePosition(std::int32_t, std::int32_t, const RetailVehiclePoint &) override { unreached("RetailVehicleHost::setSoundSourcePosition"); }
    bool canSeeLevelObject(RetailVehicle &, RetailLevelObject &, RetailVehiclePoint &) override { unreached("RetailVehicleHost::canSeeLevelObject"); }
    float objectSpeed(RetailLevelObject &) override { unreached("RetailVehicleHost::objectSpeed"); }
    std::int32_t randomizerRand() override { unreached("RetailVehicleHost::randomizerRand"); }
    const RetailLevelObject *playerUnknown312() override { unreached("RetailVehicleHost::playerUnknown312"); }
    bool playerUnknown372() override { unreached("RetailVehicleHost::playerUnknown372"); }
    // OG-161: the trail loops are native (no wheel trail is ever allocated here).
    RetailTrailManager &trailManager() override { unreached("RetailVehicleHost::trailManager"); }
    void setTimelineLoop(RetailVehicle &, RetailVehicleNode, bool) override { unreached("RetailVehicleHost::setTimelineLoop"); }
    void addPooledChild(RetailVehicle &, RetailActorSceneNode &, RetailActorScene &) override { unreached("RetailVehicleHost::addPooledChild"); }
    std::uint32_t realTime() override { unreached("RetailVehicleHost::realTime"); }
    void killPlayer() override { unreached("RetailVehicleHost::killPlayer"); }
    void vehicleDestroyed(RetailVehicle &) override { TEARDOWN("RetailVehicleHost::vehicleDestroyed"); }
    void displayOnMinimap(RetailVehicle &, bool, bool) override { TEARDOWN("RetailVehicleHost::displayOnMinimap"); }
    void taggedKilled() override { unreached("RetailVehicleHost::taggedKilled"); }
    void recordVehicleSpeed(std::int32_t) override { unreached("RetailVehicleHost::recordVehicleSpeed"); }
    void recordDamage(std::int32_t) override { unreached("RetailVehicleHost::recordDamage"); }
    void recordDestroyedVehicle(RetailVehicle &) override { unreached("RetailVehicleHost::recordDestroyedVehicle"); }
    bool blockingCommandsSkipped() override { unreached("RetailVehicleHost::blockingCommandsSkipped"); }
    void drawExplosion(const RetailVehiclePoint &position, const RetailVehiclePoint &size) override { unreached("RetailVehicleHost::drawExplosion"); }
    void applyExplosionDamage(RetailVehicle &, const RetailVehiclePoint &, float radius, std::int32_t) override { unreached("RetailVehicleHost::applyExplosionDamage"); }
    std::vector<RetailCharacterLastHitVehicle *> characterLastHitVehicles() override { unreached("RetailVehicleHost::characterLastHitVehicles"); }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override { unreached("RetailVehicleHost::playerLastHitVehicle"); }
    const RetailVehicle *playerMoveTarget() override { unreached("RetailVehicleHost::playerMoveTarget"); }
    void playerLeaveDestroyedVehicle() override { unreached("RetailVehicleHost::playerLeaveDestroyedVehicle"); }
    void playerStopMovingTo() override { unreached("RetailVehicleHost::playerStopMovingTo"); }
    void destroyCarSounds(RetailVehicle &) override { TEARDOWN("RetailVehicleHost::destroyCarSounds"); }
    void dropExplosionAnimator(RetailVehicle &) override { TEARDOWN("RetailVehicleHost::dropExplosionAnimator"); }
    void removeShadow(RetailVehicle &) override { unreached("RetailVehicleHost::removeShadow"); }
    void vehicleDeactivated(RetailVehicle &) override { unreached("RetailVehicleHost::vehicleDeactivated"); }
    void startCarSounds(RetailVehicle &) override { unreached("RetailVehicleHost::startCarSounds"); }
};

struct CharacterHost final : RetailCharacterHost {
    RetailCharacter *player() override { unreached("RetailCharacterHost::player"); }
    bool inCinematic() override { return false; }
    void playSound(std::int32_t) override { unreached("RetailCharacterHost::playSound"); }
    void activateLockBillboard() override { unreached("RetailCharacterHost::activateLockBillboard"); }
    void recordDeath(RetailCharacter &) override { unreached("RetailCharacterHost::recordDeath"); }
    void raiseNpcEvent(std::int32_t, RetailCharacter &) override { unreached("RetailCharacterHost::raiseNpcEvent"); }
    void raisePlayerEvent(std::int32_t) override { unreached("RetailCharacterHost::raisePlayerEvent"); }
    void showBloodPuddle(RetailCharacter &, const RetailActorHeadingPoint &) override { unreached("RetailCharacterHost::showBloodPuddle"); }
    void reloadRocket(RetailWeapon &) override { unreached("RetailCharacterHost::reloadRocket"); }
};

struct NpcHost final : RetailNpcHost {
    Trace &trace;
    Registry &registry;
    std::vector<std::unique_ptr<RetailWeapon>> weapons;
    NpcHost(Trace &t, Registry &r) : trace(t), registry(r) {}
    int n(RetailNpc &npc) const { return registry.of(static_cast<RetailLevelObject *>(&npc)); }
    // OG-157: NPC::Load's pool-255 tail (the NPC's own scene, inside its Load
    // context) and NPC::setupSceneNode (a pool scene; the setup marker first,
    // WarmUp manages its pool with 6 words).
    Labels *labels = nullptr;
    Factory *gameScenes = nullptr;
    RetailActorGraph *graph = nullptr;
    RetailActorAnimationGlobals *animation = nullptr;
    std::map<const RetailActorScene *, std::string> *setupKinds = nullptr;
    std::unique_ptr<RetailActorAnimationSceneHost> animationScene(RetailNpc &npc, RetailActorScene &scene) override {
        // The Load tail runs inside the canonical creator (its ordinal is the trace context).
        const int ordinal = npc.sceneNode() == &scene ? trace.ctx : n(npc);
        if (npc.sceneNode() != &scene) {
            trace.ctx = ordinal;
            trace.line("setup NPC " + std::to_string(ordinal) + " pool=" +
                       std::to_string(tables->poolId[npc.cachedMetatype()]) + " count=6");
            (*setupKinds)[&scene] = "NPC";
        }
        return std::make_unique<SceneOps>(trace, *labels, ordinal, gameScenes->owner(scene), *graph, *animation);
    }
    // Step 10 NPC::init: SetWeapon's first call is WeaponManager::createWeapon(0).
    // Configured exactly as og145_world.py: createWeapon(0) yields a Weapon of
    // metatype `fists` (retail 50 "Fists", the metatype its case 0 creates)
    // with the decoded Fists values getWeaponType 0 and isTwoHanded false; it
    // performs LevelObject::Load's first-load s_type[fists] = 4 (the record's
    // objectType) and its own AddGameObjectOfType(s_type[fists]).
    RetailLevelObjectTables *tables = nullptr;
    const RetailWorldLoader *loader = nullptr;
    int fists = 50;
    RetailWeapon *createWeapon(std::int32_t type) override {
        trace.line("weapon " + std::to_string(type));
        auto &category = tables->category[static_cast<std::size_t>(fists)];
        if (category == -1)
            category = 4;
        loader->manager()->lists().addGameObjectOfType(category);
        CityWeaponMetatype values{};
        values.name = "Fists";
        values.weaponType = 0;
        values.twoHanded = false;
        weapons.push_back(std::make_unique<RetailWeapon>(values));
        return weapons.back().get();
    }
    // SetWeapon's AddGameObjectOfType(s_type[weapon byte 36]).
    std::int32_t weaponCategory(RetailWeapon &) override { return tables->category[static_cast<std::size_t>(fists)]; }
    void removeAI(RetailNpc &) override { TEARDOWN("RetailNpcHost::removeAI"); }
    void removeAndDestroy(RetailWeapon &) override { TEARDOWN("RetailNpcHost::removeAndDestroy"); }
    void detect(RetailNpc &) override { unreached("RetailNpcHost::detect"); }
    void attackTarget(RetailNpc &, const std::shared_ptr<RetailTargetEntity> &) override { unreached("RetailNpcHost::attackTarget"); }
    bool attackCurrentTarget(RetailNpc &) override { unreached("RetailNpcHost::attackCurrentTarget"); }
    void triggerCombatSFX(std::int32_t) override { unreached("RetailNpcHost::triggerCombatSFX"); }
    bool isTargetInRange(RetailNpc &, float, float) override { unreached("RetailNpcHost::isTargetInRange"); }
    bool updateAnimation(RetailNpc &, float) override { unreached("RetailNpcHost::updateAnimation"); }
    void switchAnimation(RetailNpc &) override { unreached("RetailNpcHost::switchAnimation"); }
    void goToCombatIdle(RetailNpc &) override { unreached("RetailNpcHost::goToCombatIdle"); }
    void updateSceneNode(RetailNpc &) override { unreached("RetailNpcHost::updateSceneNode"); }
    void enterVehicle(RetailNpc &, bool, bool, bool) override { unreached("RetailNpcHost::enterVehicle"); }
    void getOutOfVehicle(RetailNpc &, bool, bool) override { unreached("RetailNpcHost::getOutOfVehicle"); }
    void die(RetailNpc &, bool) override { unreached("RetailNpcHost::die"); }
    void initPhysic(RetailNpc &) override { unreached("RetailNpcHost::initPhysic"); }
    void setMaterialType(RetailActorScene &, std::int32_t) override { TEARDOWN("RetailNpcHost::setMaterialType"); }
    void setAlpha(RetailActorScene &, std::uint8_t, std::int32_t) override { TEARDOWN("RetailNpcHost::setAlpha"); }
    void forceDespawn(RetailNpc &) override { unreached("RetailNpcHost::forceDespawn"); }
    void displayOnMinimap(RetailNpc &, bool, bool) override { unreached("RetailNpcHost::displayOnMinimap"); }
    void taggedKilled() override { unreached("RetailNpcHost::taggedKilled"); }
    void recordRanOverPed() override { unreached("RetailNpcHost::recordRanOverPed"); }
    RetailNpcRandomPosition &randomPosition(RetailNpc &) override { unreached("RetailNpcHost::randomPosition"); }
    float targetSpeed(RetailTargetEntity &) override { unreached("RetailNpcHost::targetSpeed"); }
    bool targetVehicleHasDriver(RetailTargetEntity &) override { unreached("RetailNpcHost::targetVehicleHasDriver"); }
};

struct Random final : RetailRandomPositionSource {
    std::int32_t lrand48() override { unreached("lrand48 during loading"); }
};
struct ReloadSound final : RetailWeaponReloadSound {
    void playReloadSound(RetailWeapon &) override { unreached("reload sound during loading"); }
};

// The canonical Vehicle/NPC creators (decorated only to log their record and
// identity) plus OG-116 captures for every kind that is not yet ported.
// OG-155: the Item / Checkpoint / Shop / Path host. Loading reaches only the
// wanted level (Item::Load of itemType 3), the MiniMap (Shop::Load) and the Item
// pool setup (Item::WarmUp's manage); everything else is unreached.
RetailSprite minimapSprite() {
    RetailSprite sprite;
    sprite.modules.push_back({0, 0, 0, 64, 64});
    sprite.parts.push_back({0, 0, 0, 0, 0});
    for (int i = 0; i < 23; ++i)
        sprite.frames.push_back({0, 1, "", {}});
    return sprite;
}
struct KindsHost final : RetailLevelObjectKindsHost {
    Trace &trace;
    Registry &registry;
    RetailSprite sprite = minimapSprite();
    RetailTargetMarker marker;
    RetailMiniMap map{sprite, marker};
    KindsHost(Trace &t, Registry &r) : trace(t), registry(r) {}
    std::array<float, 3> cameraPosition() override { unreached("RetailLevelObjectKindsHost::cameraPosition"); }
    RetailMiniMap *minimap() override { return &map; }
    void loopCheckpointAnimation(RetailActorScene &) override { unreached("RetailLevelObjectKindsHost::loopCheckpointAnimation"); }
    bool tutorialsEnabled() override { unreached("RetailLevelObjectKindsHost::tutorialsEnabled"); }
    std::int32_t missionFailureCount() override { unreached("RetailLevelObjectKindsHost::missionFailureCount"); }
    bool inCinematic() override { unreached("RetailLevelObjectKindsHost::inCinematic"); }
    void setTutorialIds(std::int32_t, std::int32_t) override { unreached("RetailLevelObjectKindsHost::setTutorialIds"); }
    std::int32_t menuDepth() override { unreached("RetailLevelObjectKindsHost::menuDepth"); }
    void menuPopAll() override { unreached("RetailLevelObjectKindsHost::menuPopAll"); }
    void menuPushTutorial() override { unreached("RetailLevelObjectKindsHost::menuPushTutorial"); }
    bool playerClosestShopIs(const RetailShopObject &) override { unreached("RetailLevelObjectKindsHost::playerClosestShopIs"); }
    std::array<float, 3> playerPosition() override { unreached("RetailLevelObjectKindsHost::playerPosition"); }
    void setClosestShop(RetailShopObject &) override { unreached("RetailLevelObjectKindsHost::setClosestShop"); }
    std::uint32_t playerFlags() override { unreached("RetailLevelObjectKindsHost::playerFlags"); }
    bool playerDriving() override { unreached("RetailLevelObjectKindsHost::playerDriving"); }
    bool playerHasVehicle() override { unreached("RetailLevelObjectKindsHost::playerHasVehicle"); }
    std::array<float, 3> vehiclePosition() override { unreached("RetailLevelObjectKindsHost::vehiclePosition"); }
    std::int32_t vehicleHealth() override { unreached("RetailLevelObjectKindsHost::vehicleHealth"); }
    std::int32_t vehicleMaxHealth() override { unreached("RetailLevelObjectKindsHost::vehicleMaxHealth"); }
    std::int32_t vehicleRepairPrice() override { unreached("RetailLevelObjectKindsHost::vehicleRepairPrice"); }
    bool richAsCroesus() override { unreached("RetailLevelObjectKindsHost::richAsCroesus"); }
    std::int32_t playerCash() override { unreached("RetailLevelObjectKindsHost::playerCash"); }
    void setRepairCost(std::int32_t) override { unreached("RetailLevelObjectKindsHost::setRepairCost"); }
    void pushCarRentalMenu() override { unreached("RetailLevelObjectKindsHost::pushCarRentalMenu"); }
    void pushWeaponShopMenu() override { unreached("RetailLevelObjectKindsHost::pushWeaponShopMenu"); }
    void pushCarRepairMenu() override { unreached("RetailLevelObjectKindsHost::pushCarRepairMenu"); }
    void recordShopCarRental(std::int32_t) override { unreached("RetailLevelObjectKindsHost::recordShopCarRental"); }
    void recordShopWeapon(std::int32_t) override { unreached("RetailLevelObjectKindsHost::recordShopWeapon"); }
    void scriptMessage(std::int32_t) override { unreached("RetailLevelObjectKindsHost::scriptMessage"); }
    // WantedLevelManager::getInstance (configured +8 = 0, as og155_world.py). OG-159: in the
    // session rig, the session's WantedLevelManager (constructed by this first getInstance).
    std::function<std::int32_t()> sessionWanted;
    std::int32_t wantedLevel() override {
        trace.ext("_ZN18WantedLevelManager11getInstanceEv");
        return sessionWanted ? sessionWanted() : 0;
    }
    void setupItemSceneNode(RetailItem &item, int poolID, RetailActorScene &, int count, void **) override {
        trace.line("setup Item " + std::to_string(registry.of(static_cast<RetailLevelObject *>(&item))) +
                   " pool=" + std::to_string(poolID) + " count=" + std::to_string(count));
    }
    void animateItem(RetailItem &, RetailActorScene &) override { unreached("RetailLevelObjectKindsHost::animateItem"); }
    void placeItemBillboard(RetailItem &, RetailActorScene &, const void *, RetailActorScene &) override {
        unreached("RetailLevelObjectKindsHost::placeItemBillboard");
    }
    void showItemBillboard(RetailItem &, RetailActorScene &) override { unreached("RetailLevelObjectKindsHost::showItemBillboard"); }
    RetailItemPickupHost &itemPickup() override { unreached("RetailLevelObjectKindsHost::itemPickup"); }
};

// OG-156: the Weapon, Rocket and SpawnPoint owners. No retail level file holds a Weapon or a
// Rocket, and SpawnPoint::Load reaches none of its host; every method is unreached during
// loading. The synthetic Rocket check configures the few that Rocket(int) / Rocket::Load reach.
struct WeaponHost final : RetailWeaponHost {
    std::uint32_t realTime() override { unreached("RetailWeaponHost::realTime"); }
    void playSound(std::int32_t) override { unreached("RetailWeaponHost::playSound"); }
    void recordWeapon(std::int32_t, bool) override { unreached("RetailWeaponHost::recordWeapon"); }
    void toggleWeaponSelector(bool) override { unreached("RetailWeaponHost::toggleWeaponSelector"); }
    void launchRocket(RetailLevelObject *, const RetailWeaponPoint &) override { unreached("RetailWeaponHost::launchRocket"); }
    void playBulletTrace(const RetailWeaponPoint &, const RetailWeaponPoint &, bool, const RetailWeaponPoint &) override {
        unreached("RetailWeaponHost::playBulletTrace");
    }
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode) override { unreached("RetailWeaponHost::muzzleOrigin"); }
    void setPhotoTaken() override { unreached("RetailWeaponHost::setPhotoTaken"); }
    void setVisible(RetailWeaponNode, bool) override { unreached("RetailWeaponHost::setVisible"); }
    void addChild(RetailWeaponNode, RetailWeaponNode) override { unreached("RetailWeaponHost::addChild"); }
    void removeAll(RetailWeaponNode) override { unreached("RetailWeaponHost::removeAll"); }
    void remove(RetailWeaponNode) override { unreached("RetailWeaponHost::remove"); }
    void updateAbsolutePosition(RetailWeaponNode, bool) override { unreached("RetailWeaponHost::updateAbsolutePosition"); }
    void drop(RetailWeaponNode) override { unreached("RetailWeaponHost::drop"); }
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view) override { unreached("RetailWeaponHost::sceneNodeFromUid"); }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode) override { unreached("RetailWeaponHost::firstTimeline"); }
    void setLoop(RetailWeaponTimeline, bool) override { unreached("RetailWeaponHost::setLoop"); }
    void jumpToStart(RetailWeaponTimeline) override { unreached("RetailWeaponHost::jumpToStart"); }
    void jumpToEnd(RetailWeaponTimeline) override { unreached("RetailWeaponHost::jumpToEnd"); }
    void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode) override { unreached("RetailWeaponHost::setFlashCallback"); }
    RetailWeaponNode constructFlash(const std::string &) override { unreached("RetailWeaponHost::constructFlash"); }
    RetailWeaponNode constructSecondary(const std::string &) override { unreached("RetailWeaponHost::constructSecondary"); }
    void setMaterialFlag(RetailWeaponNode, std::uint32_t, bool) override { unreached("RetailWeaponHost::setMaterialFlag"); }
    void addToRoot(RetailWeaponNode) override { unreached("RetailWeaponHost::addToRoot"); }
};
struct ExplosionHost final : RetailExplosionHost {
    int loads = 0;
    std::vector<RetailEffectObject> queryOwners(float, float, float, float) override { unreached("RetailExplosionHost::queryOwners"); }
    RetailEffectPoint objectPosition(RetailEffectObject) override { unreached("RetailExplosionHost::objectPosition"); }
    void objectApplyDamage(RetailEffectObject, std::int32_t, RetailEffectObject, bool) override { unreached("RetailExplosionHost::objectApplyDamage"); }
    std::int32_t objectCategory(RetailEffectObject) override { unreached("RetailExplosionHost::objectCategory"); }
    std::uint32_t objectFlags240(RetailEffectObject) override { unreached("RetailExplosionHost::objectFlags240"); }
    std::int32_t objectHealth(RetailEffectObject) override { unreached("RetailExplosionHost::objectHealth"); }
    std::uint32_t objectFlags4(RetailEffectObject) override { unreached("RetailExplosionHost::objectFlags4"); }
    void storeObjectFlags4(RetailEffectObject, std::uint32_t) override { unreached("RetailExplosionHost::storeObjectFlags4"); }
    void *objectSceneNode(RetailEffectObject) override { unreached("RetailExplosionHost::objectSceneNode"); }
    void *objectShadowNode(RetailEffectObject) override { unreached("RetailExplosionHost::objectShadowNode"); }
    bool objectIsPlayer(RetailEffectObject) override { unreached("RetailExplosionHost::objectIsPlayer"); }
    RetailEffectObject lockTarget() override { unreached("RetailExplosionHost::lockTarget"); }
    void lockClearTarget() override { unreached("RetailExplosionHost::lockClearTarget"); }
    void setNodeVisible(void *, bool) override { unreached("RetailExplosionHost::setNodeVisible"); }
    void loadExplosion(RetailExplosionGlobals &) override { ++loads; } // Rocket(int)'s Explosion::loadExplosion
    void setNodePosition(void *, const RetailEffectPoint &) override { unreached("RetailExplosionHost::setNodePosition"); }
    void updateNodeAbsolutePosition(void *, bool) override { unreached("RetailExplosionHost::updateNodeAbsolutePosition"); }
    void setMaterialFlag(void *, std::uint32_t, bool) override { unreached("RetailExplosionHost::setMaterialFlag"); }
    bool restartExplosionTimeline(void *) override { unreached("RetailExplosionHost::restartExplosionTimeline"); }
};
struct RocketPhysics final : RetailLevelObjectPhysics {};
struct RocketHost final : RetailRocketObjectHost {
    RetailCharacter *owner = nullptr; // PlayerTest::GetPlayer()+4 (NULL: no Player during loading)
    int physicAttributes = 0;
    bool launching = false; // OG-665: a launch that fails after Rocket +93 is set
    std::vector<RetailCharacter *> launched;
    RetailCharacter *rocketOwner() override { return owner; }
    std::unique_ptr<RetailLevelObjectPhysics> createPhysicAttributes(RetailRocketObject &) override {
        ++physicAttributes;
        return std::make_unique<RocketPhysics>();
    }
    const void *weaponNodeFromUID(RetailWeapon &, const char *) override { unreached("RetailRocketObjectHost::weaponNodeFromUID"); }
    void attachToWeaponNode(RetailRocketObject &, const void *) override { unreached("RetailRocketObjectHost::attachToWeaponNode"); }
    void setPhysicInfoFromOwner(RetailRocketObject &, RetailCharacter &) override { if (!launching) unreached("RetailRocketObjectHost::setPhysicInfoFromOwner"); }
    void reparentToRootKeepingTransform(RetailRocketObject &) override { unreached("RetailRocketObjectHost::reparentToRootKeepingTransform"); }
    void setRotation(RetailRocketObject &, const RetailActorHeadingQuaternion &) override { unreached("RetailRocketObjectHost::setRotation"); }
    void updateAbsolutePosition(RetailRocketObject &, bool) override { unreached("RetailRocketObjectHost::updateAbsolutePosition"); }
    void setVisible(RetailRocketObject &, bool) override { unreached("RetailRocketObjectHost::setVisible"); }
    std::int32_t physicsIndex(RetailRocketObject &) override { unreached("RetailRocketObjectHost::physicsIndex"); }
    void setIsOnGround(RetailRocketObject &, std::int32_t, bool) override { unreached("RetailRocketObjectHost::setIsOnGround"); }
    float groundHeight(RetailRocketObject &, const RetailEffectPoint &) override { unreached("RetailRocketObjectHost::groundHeight"); }
    RetailPhysicsBodyData *rocketBodyData(RetailRocketObject &) override { unreached("RetailRocketObjectHost::rocketBodyData"); }
    void ownerRocketLaunched(RetailCharacter &character) override { launched.push_back(&character); }
    void playSound(RetailRocketObject &, std::int32_t) override { unreached("RetailRocketObjectHost::playSound"); }
};
struct SpawnHost final : RetailSpawnPointHost {
    RetailSpawnVector cameraPosition() override { unreached("RetailSpawnPointHost::cameraPosition"); }
    RetailSpawnVector cameraTarget() override { unreached("RetailSpawnPointHost::cameraTarget"); }
    RetailSpawnPointActor *playerVehicle() override { unreached("RetailSpawnPointHost::playerVehicle"); }
    RetailSpawnPointActor &player() override { unreached("RetailSpawnPointHost::player"); }
    std::int32_t playerWord428() override { unreached("RetailSpawnPointHost::playerWord428"); }
    std::int32_t wantedCopLimit() override { unreached("RetailSpawnPointHost::wantedCopLimit"); }
    void physicInit(RetailLevelObject &, std::uint16_t, std::uint16_t, const RetailSpawnVector &) override { unreached("RetailSpawnPointHost::physicInit"); }
    float physicHeight(RetailLevelObject &, const RetailSpawnVector &) override { unreached("RetailSpawnPointHost::physicHeight"); }
    void vehicleNodeRotation(RetailLevelObject &, const RetailSceneQuaternion &) override { unreached("RetailSpawnPointHost::vehicleNodeRotation"); }
    void vehicleNodePosition(RetailLevelObject &, const RetailSpawnVector &) override { unreached("RetailSpawnPointHost::vehicleNodePosition"); }
    void vehicleSetSpeed(RetailLevelObject &) override { unreached("RetailSpawnPointHost::vehicleSetSpeed"); }
    void addVehicleAI(RetailLevelObject &) override { unreached("RetailSpawnPointHost::addVehicleAI"); }
    void addNpcAI(RetailLevelObject &) override { unreached("RetailSpawnPointHost::addNpcAI"); }
    void clean(RetailLevelObject &) override { unreached("RetailSpawnPointHost::clean"); }
    void releaseName(RetailLevelObject &) override { unreached("RetailSpawnPointHost::releaseName"); }
};

struct Creators final : RetailCanonicalGameObjectFactory {
    Trace &trace;
    Registry &registry;
    Factory &factory;
    std::vector<std::string> spawnNames;
    Creators(const RetailCanonicalCreatorOwners &o, Trace &t, Registry &r, Factory &f)
        : RetailCanonicalGameObjectFactory(o), trace(t), registry(r), factory(f) {}

    int begin(const std::string &kind, std::int32_t tag, const CityGameObjectBasic &basic, Tail &tail) {
        const int n = registry.next;
        trace.line("create " + std::to_string(n) + " " + kind + " tag=" + std::to_string(tag));
        trace.line("data " + std::to_string(n) + " " + kind + " " + basicTokens(basic) + " |" + tail.out.str());
        return n;
    }
    template <class Make> std::shared_ptr<RetailLevelObject> canonical(const std::string &kind, Make make) {
        const int n = registry.next;
        registry.add(nullptr, kind); // reserve the ordinal (ctor order)
        trace.ctx = n;
        trace.inPool = false;
        auto object = make();
        trace.inPool = false;
        trace.ctx = -1;
        registry.byOrdinal[static_cast<std::size_t>(n)] = object.get();
        registry.ordinal[object.get()] = n;
        return object;
    }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld &w, RetailVehicleRecord r) override {
        Tail t;
        t.i(r.unknown72).i(r.unknown76).i(r.unknown80).s(r.unknown84).i(r.unknown88).i(r.unknown92).i(r.unknown96)
            .i(r.unknown100).i(r.unknown104).s(r.unknown108).f(r.unknown112).s(r.unknown116).f(r.unknown120)
            .i(r.unknown124).i(r.unknown128).s(r.unknown132);
        for (auto v : r.unknown136)
            t.i(v);
        t.s(r.unknown172).i(r.unknown176);
        for (auto v : r.unknown180)
            t.f(v);
        for (auto v : r.unknown212)
            t.i(v);
        const int n = begin("Vehicle", 3, r.basic, t);
        auto object =
            canonical("Vehicle", [&] { return RetailCanonicalGameObjectFactory::createVehicle(w, std::move(r)); });
        trace.line(soundLine(n, dynamic_cast<RetailVehicle &>(*object)));
        return object;
    }
    // OG-157: the Vehicle::Load tail's sound state (og157_world.py soundLine).
    static std::string soundLine(int n, const RetailVehicle &v) {
        const auto &f = v.soundFeed();
        const auto *c = v.carSoundsObject();
        require(c != nullptr && v.soundMaximumRpmValue().has_value(), "Vehicle::Load initialised its CarSounds");
        std::ostringstream o;
        o << "sound " << n << " mode=" << f.mode << " trigger=" << int(f.trigger) << " maxSpeed=" << bits(f.soundMaximumSpeed)
          << " countdown=" << f.loadCountdown << " duration=" << f.loadDuration << " prevLoad=" << f.previousLoad
          << " prevRpm=" << f.previousRpm << " prevGear=" << bits(f.previousGear) << " minRpm=" << f.soundMinimumRpm
          << " range=" << f.soundRpmRange << " maxRpm=" << *v.soundMaximumRpmValue() << " gear=" << v.state().gear
          << " pload=" << f.parameters.load << " |";
        const auto bank = [](const RetailCarSounds::Bank &b) {
            std::ostringstream out;
            out << b.samples.size() << ':' << bits(b.gain) << ':' << b.active << ':' << b.fade.remaining << ','
                << b.fade.state << ':';
            for (std::size_t i = 0; i < b.samples.size(); ++i)
                out << (i ? ";" : "") << b.samples[i].id << ',' << b.samples[i].referenceRpm << ',' << b.samples[i].lowerRpm
                    << ',' << b.samples[i].upperRpm << ',' << b.channels[i];
            return out.str();
        };
        o << " max=" << c->maximum() << " rpm=" << c->filteredRpmValue() << " load=" << c->loadValue()
          << " prev=" << c->previousLoadValue() << " margin=" << c->margin()
          << " sgear=" << static_cast<std::int32_t>(c->gear()) << " pgear=" << static_cast<std::int32_t>(c->previousGearValue())
          << " neutral=" << static_cast<std::int32_t>(c->neutral()) << " first=" << static_cast<std::int32_t>(c->first())
          << " clutch=" << int(c->clutch()) << " filter=" << int(c->filtering()) << " freq=" << bits(c->frequency())
          << " filtered=" << bits(c->filterState()) << " in=" << bits(c->filterInput()) << " fb=" << bits(c->filterFeedback())
          << " on=" << bank(c->onBank()) << " off=" << bank(c->offBank()) << " rumble=" << int(c->rumble())
          << " startup=" << int(c->startup()) << ',' << int(c->startupPlayed()) << ',' << c->startupId() << ','
          << c->startupChannelValue() << ',' << bits(c->startupVolume()) << " clutchEn=" << int(c->clutchSound())
          << " turbo=" << int(c->turbo()) << " smode=" << c->mode() << " enabled=" << int(c->initialized());
        return o.str();
    }
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld &w, RetailNpcRecord r) override {
        Tail t;
        for (auto v : r.unknown72)
            t.i(v);
        begin("NPC", 5, r.basic, t);
        return canonical("NPC", [&] { return RetailCanonicalGameObjectFactory::createNpc(w, std::move(r)); });
    }
    // OG-156: Weapon, SceneCamera, Transformation, Rocket and SpawnPoint are canonical too.
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld &w, RetailWeaponRecord r) override {
        Tail t;
        t.i(r.ammoType).i(r.clipSize).i(r.cone).i(r.damage).i(r.dryShootFrequency).s(r.muzzleName).b(r.doubleWeapon)
            .b(r.twoHanded).i(r.range).i(r.shootFrequency).i(r.weaponType);
        begin("Weapon", 4, r.basic, t);
        return canonical("Weapon", [&] { return RetailCanonicalGameObjectFactory::createWeapon(w, std::move(r)); });
    }
    static void checkpointTail(Tail &t, const RetailCheckpointRecord &r) {
        t.i(r.marker.unknown72).i(r.marker.unknown76).i(r.unknown80).i(r.unknown84).i(r.unknown88).b(r.unknown92);
    }
    // OG-155: Checkpoint, Shop, Path and Item are canonical (retail_level_object_kinds.h).
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld &w, RetailCheckpointRecord r) override {
        Tail t;
        checkpointTail(t, r);
        begin("Checkpoint", 6, r.marker.basic, t);
        return canonical("Checkpoint",
                         [&] { return RetailCanonicalGameObjectFactory::createCheckpoint(w, std::move(r)); });
    }
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld &w, RetailCheckpointRecord r) override {
        Tail t;
        checkpointTail(t, r);
        begin("Shop", 13, r.marker.basic, t);
        return canonical("Shop", [&] { return RetailCanonicalGameObjectFactory::createShop(w, std::move(r)); });
    }
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld &w, RetailSceneCameraRecord r) override {
        Tail t;
        t.b(r.unknown72).f(r.unknown76).f(r.unknown80).f(r.unknown84);
        for (auto v : r.unknown88)
            t.i(v);
        begin("SceneCamera", 7, r.basic, t);
        return canonical("SceneCamera",
                         [&] { return RetailCanonicalGameObjectFactory::createSceneCamera(w, std::move(r)); });
    }
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld &w, RetailMarkerRecord r) override {
        Tail t;
        t.i(r.unknown72).i(r.unknown76);
        begin("Transformation", 10, r.basic, t);
        return canonical("Transformation",
                         [&] { return RetailCanonicalGameObjectFactory::createTransformation(w, std::move(r)); });
    }
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld &w, RetailRocketRecord r) override {
        Tail t;
        for (auto v : r.unknown72)
            t.i(v);
        begin("Rocket", 12, r.basic, t);
        return canonical("Rocket", [&] { return RetailCanonicalGameObjectFactory::createRocket(w, std::move(r)); });
    }
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld &w, RetailPathRecord r) override {
        Tail t;
        t.i(static_cast<std::int32_t>(r.values.size()));
        for (auto v : r.values)
            t.i(v);
        begin("Path", 14, r.basic, t);
        return canonical("Path", [&] { return RetailCanonicalGameObjectFactory::createPath(w, std::move(r)); });
    }
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld &w, RetailItemRecord r) override {
        Tail t;
        t.i(r.marker.unknown72).i(r.marker.unknown76).i(r.unknown80).i(r.unknown84).i(r.unknown88);
        begin("Item", 15, r.marker.basic, t);
        return canonical("Item", [&] { return RetailCanonicalGameObjectFactory::createItem(w, std::move(r)); });
    }
    void createSpawnPoint(RetailLevelObjectWorld &w, RetailSpawnPointRecord r) override {
        Tail t;
        t.i(r.unknown72).i(static_cast<std::int32_t>(r.values.size()));
        for (auto v : r.values)
            t.i(v);
        t.i(r.unknown84).i(r.unknown88);
        begin("SpawnPoint", 9, r.basic, t);
        registry.add(nullptr, "SpawnPoint");
        spawnNames.push_back(r.basic.name);
        RetailCanonicalGameObjectFactory::createSpawnPoint(w, std::move(r)); // RetailSpawnPointSystem::create
    }
};

// ------------------------------------------------------------------ world-load host
// Each method emits the ORIGINAL landmark calls it stands for (the callees
// that GS3DStuff::load / GSLoading::update make directly), in original order.
// OG-158: the REAL PlayerTest(b2World*) at step 9. Its world callees, in the oracle's recorded
// form (`ext player <callee>`, og158_world.py); every other Player callee is unreached during the
// load.
struct PlayerPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { unreached("PhysicAttributes::ResetPhysicInfo"); }
};
struct StepNineHost final : RetailPlayerObjectHost {
    Trace &trace;
    RetailHeightTerrain &terrain;
    b2World &world;
    StepNineHost(Trace &t, RetailHeightTerrain &h, b2World &w) : trace(t), terrain(h), world(w) {}
    void e(const std::string &s) { trace.line("ext player " + s); }
    std::int32_t realTime() override {
        e("timer.vt+0x8");
        return 123456;
    }
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &owner) override {
        e("_ZN16PhysicAttributesC1EiP6b2Body"); // its operator new leaves no line
        return std::make_unique<PlayerPhysics>(terrain, world, owner);
    }
    // OG-170: the ctor's _SetTarget(0, false) and Factions::init are native; _SetTarget's callees
    // in the oracle's recorded form (og170_world.py): CameraManager::getInstance (mode +0x10 = 0,
    // the CameraManager ctor's store) and Lock::getInstance / Lock::setTarget (argument recorded).
    struct TargetWorld final : RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
        StepNineHost &h;
        bool lockSet = false;
        std::shared_ptr<RetailTargetEntity> lockTarget;
        explicit TargetWorld(StepNineHost &host) : h(host) {}
        void notifyNpcTargeted(RetailTargetEntity &, bool, RetailTargetEntity &) override {
            unreached("NPC::notifyTargeted");
        }
        RetailPlayerTargetCamera &camera() override {
            h.e("_ZN13CameraManager11getInstanceEv");
            return *this;
        }
        void combatIdle(RetailTargetEntity &) override { unreached("Character::goToCombatIdle"); }
        RetailPlayerTargetLock &lock() override {
            h.e("_ZN4Lock11getInstanceEv");
            return *this;
        }
        std::int32_t mode() override { return 0; }
        void enterMode(std::int32_t, RetailTargetEntity &, float, bool) override { unreached("CameraManager::enterMode"); }
        void setTarget(const std::shared_ptr<RetailTargetEntity> &t) override {
            h.e("_ZN4Lock9setTargetEP11LevelObject");
            lockSet = true;
            lockTarget = t;
        }
    } targets{*this};
    RetailPlayerTargetHost &targetWorld() override { return targets; }
#define OG158_UNREACHED(signature) signature override { unreached(#signature); }
    OG158_UNREACHED(void processWantedLevel())
    OG158_UNREACHED(void controlsUpdate())
    OG158_UNREACHED(bool hudIsNearShop())
    OG158_UNREACHED(void hudNearShop())
    OG158_UNREACHED(void hudNotNearShop())
    OG158_UNREACHED(RetailActorHeadingPoint cameraPosition())
    OG158_UNREACHED(bool updateAnimation(float))
    OG158_UNREACHED(RetailActorHeadingPoint rootBonePosition())
    OG158_UNREACHED(void raiseNpcVehicleEvent(std::int32_t, RetailPlayerObjectWord))
    OG158_UNREACHED(bool vehicleIsDead(RetailPlayerObjectWord))
    OG158_UNREACHED(bool moveTo(RetailPlayerObjectWord))
    OG158_UNREACHED(void onObjectKilled(RetailLevelObject *))
    OG158_UNREACHED(bool orientTowards(const RetailActorHeadingPoint &))
    OG158_UNREACHED(void vehicleStop(RetailPlayerObjectWord))
    OG158_UNREACHED(std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord))
    OG158_UNREACHED(RetailPlayerObjectWord vehicleWord(const RetailCharacterVehicle *))
    OG158_UNREACHED(void ready(float))
    OG158_UNREACHED(void exitSniping(bool))
    OG158_UNREACHED(void vehicleApplyDamage(RetailPlayerObjectWord, std::int32_t, RetailLevelObject *, bool))
    OG158_UNREACHED(void recordDamage(std::int32_t))
    OG158_UNREACHED(void retypeUsedVehicle(RetailPlayerObjectWord))
    OG158_UNREACHED(void releaseRentedVehicle(RetailPlayerObjectWord))
    OG158_UNREACHED(void freezeRunningScripts(std::int32_t))
    OG158_UNREACHED(void unlockFrozenScripts())
    OG158_UNREACHED(void resetWantedLevel())
    OG158_UNREACHED(std::shared_ptr<RetailActorScene> constructContextScene(const char *))
    OG158_UNREACHED(RetailPlayerContextAnimation bindContextAnimation(RetailActorScene &, const char *))
    OG158_UNREACHED(void setContextMaterialFiltering(RetailActorScene &, bool, bool))
    OG158_UNREACHED(void setContextCulling(RetailActorScene &, std::int32_t))
    OG158_UNREACHED(void bindBodyUserData(RetailActorScene &))
    OG158_UNREACHED(void hudSwitchWeapon(std::int32_t))
    OG158_UNREACHED(void hudShowCash(bool))
    OG158_UNREACHED(void updateContextSky(bool))
    OG158_UNREACHED(void setMap(std::int32_t))
    OG158_UNREACHED(void retroEffect(bool))
    OG158_UNREACHED(void sampleAndSave())
    OG158_UNREACHED(bool switchCombatAnimation())
    OG158_UNREACHED(RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord))
    OG158_UNREACHED(bool isInCinematic())
    OG158_UNREACHED(bool areBlockingCommandsSkipped())
    OG158_UNREACHED(void playerDrives(RetailPlayerObjectWord))
    OG158_UNREACHED(void lockControls())
    OG158_UNREACHED(void unlockControls())
    OG158_UNREACHED(void enterCar(bool))
    OG158_UNREACHED(void exitCar(bool))
    OG158_UNREACHED(void switchHudWeapon())
    OG158_UNREACHED(void cameraFollowPlayer())
    OG158_UNREACHED(void cameraGoBehind(RetailPlayerObjectWord))
    OG158_UNREACHED(void cameraGoToSide(bool))
    OG158_UNREACHED(void setTouchScreenInputs(bool))
    OG158_UNREACHED(void raisePlayerEvent(std::int32_t))
    OG158_UNREACHED(void playSound(std::int32_t, bool))
    OG158_UNREACHED(void stopSound(std::int32_t))
    OG158_UNREACHED(void setDoorVehicle(RetailPlayerObjectWord))
    OG158_UNREACHED(bool isCurrentAnimation(std::int32_t))
    OG158_UNREACHED(std::int32_t specificAnimation(std::int32_t))
    OG158_UNREACHED(void setAnimation(RetailPlayerObjectWord, std::int32_t, float, bool, bool, bool))
    OG158_UNREACHED(void setAnim(std::int32_t, bool, bool, bool, float))
    OG158_UNREACHED(void removeCollisions())
    OG158_UNREACHED(void resetCollisions())
    OG158_UNREACHED(void positionInVehicle(bool))
    OG158_UNREACHED(void moveToDoor(RetailPlayerObjectWord, RetailPlayerDoor))
    OG158_UNREACHED(void syncBodyToPosition())
    OG158_UNREACHED(void faceAwayFromVehicleRight(RetailPlayerObjectWord))
    OG158_UNREACHED(void alignRotationToSceneUp())
    OG158_UNREACHED(void rotateSceneToVehicle(RetailPlayerObjectWord))
    OG158_UNREACHED(void copyVehiclePhysicInfo(RetailPlayerObjectWord))
    OG158_UNREACHED(void setTarget(bool)) // the OG-140 _SetTarget(0, camera): answered by the Player
    OG158_UNREACHED(std::int32_t ambientSound())
    OG158_UNREACHED(void showWeapon(bool))
    OG158_UNREACHED(bool weaponUsableFromVehicle())
    OG158_UNREACHED(void hideMesh())
    OG158_UNREACHED(void showMesh())
    OG158_UNREACHED(void justStoleCar(RetailPlayerObjectWord))
    OG158_UNREACHED(void setVehicle(RetailPlayerObjectWord))
    OG158_UNREACHED(std::uint32_t lrand48())
    OG158_UNREACHED(std::int32_t metatype(RetailPlayerObjectWord))
    OG158_UNREACHED(void immobilize(RetailPlayerObjectWord))
    OG158_UNREACHED(void mobilize(RetailPlayerObjectWord))
    OG158_UNREACHED(void openDoor(RetailPlayerObjectWord, bool))
    OG158_UNREACHED(void openDoorFromInside(RetailPlayerObjectWord, bool))
    OG158_UNREACHED(void closeDoor(RetailPlayerObjectWord, bool))
    OG158_UNREACHED(RetailPlayerDoor nearestDoor(RetailPlayerObjectWord))
    OG158_UNREACHED(void setDriverToPlayer(RetailPlayerObjectWord))
    OG158_UNREACHED(void vehicleStartDriving(RetailPlayerObjectWord))
    OG158_UNREACHED(void vehicleStopDriving(RetailPlayerObjectWord))
    OG158_UNREACHED(float vehicleSpeed(RetailPlayerObjectWord))
    OG158_UNREACHED(void storeFacingFromFront())
    OG158_UNREACHED(void setCameraOffset(const std::array<float, 3> &))
    OG158_UNREACHED(void setSceneRotation(const std::array<float, 4> &))
    OG158_UNREACHED(void setPosition(const std::array<float, 3> &))
    std::array<float, 3> position() override { unreached("std::array<float, 3> position()"); }
    OG158_UNREACHED(void clearDoorVehicle())
    OG158_UNREACHED(void hudWalking())
    OG158_UNREACHED(void initPhysicAttributes(std::uint16_t, std::uint16_t, const std::array<float, 3> &))
#undef OG158_UNREACHED
};
// The WeaponManager the Player borrows (its init / setPlayer stay the step-9 landmarks).
struct StepNineWeapons final : RetailWeaponObjects, RetailWeaponHost, RetailWeaponManagerHost {
    RetailWeaponState *createWeapon(std::int32_t) override { unreached("WeaponManager createWeapon"); }
    RetailLevelObject *createRocket() override { unreached("createRocket"); }
    void addGameObjectOfType(RetailLevelObject *) override { unreached("addGameObjectOfType"); }
    void destroyWeapon(RetailWeaponState &) override {}
    std::uint32_t realTime() override { unreached("weapon realTime"); }
    void playSound(std::int32_t) override { unreached("weapon sound"); }
    void recordWeapon(std::int32_t, bool) override { unreached("recordWeapon"); }
    void toggleWeaponSelector(bool) override { unreached("toggleWeaponSelector"); }
    void launchRocket(RetailLevelObject *, const RetailWeaponPoint &) override { unreached("launch"); }
    void playBulletTrace(const RetailWeaponPoint &, const RetailWeaponPoint &, bool, const RetailWeaponPoint &) override {
        unreached("trace");
    }
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode) override { unreached("muzzle"); }
    void setPhotoTaken() override { unreached("photo"); }
    void setVisible(RetailWeaponNode, bool) override { unreached("visible"); }
    void addChild(RetailWeaponNode, RetailWeaponNode) override { unreached("addChild"); }
    void removeAll(RetailWeaponNode) override { unreached("removeAll"); }
    void remove(RetailWeaponNode) override { unreached("remove"); }
    void updateAbsolutePosition(RetailWeaponNode, bool) override { unreached("update"); }
    void drop(RetailWeaponNode) override { unreached("drop"); }
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view) override { unreached("uid"); }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode) override { unreached("timeline"); }
    void setLoop(RetailWeaponTimeline, bool) override { unreached("loop"); }
    void jumpToStart(RetailWeaponTimeline) override { unreached("jump"); }
    void jumpToEnd(RetailWeaponTimeline) override { unreached("jump"); }
    void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode) override { unreached("flash"); }
    RetailWeaponNode constructFlash(const std::string &) override { unreached("flash"); }
    RetailWeaponNode constructSecondary(const std::string &) override { unreached("secondary"); }
    void setMaterialFlag(RetailWeaponNode, std::uint32_t, bool) override { unreached("material"); }
    void addToRoot(RetailWeaponNode) override { unreached("root"); }
    std::uint32_t playerFlags240() override { unreached("flags240"); }
    bool playerVehicle() override { unreached("vehicle"); }
    std::int32_t playerContextArmor(std::int32_t) override { unreached("armor"); }
    RetailWeaponNode playerSceneNode() override { unreached("scene"); }
    RetailWeaponNode characterSceneNode(const void *) override { unreached("scene"); }
};
// A one-triangle navigation terrain for the Player's PhysicAttributes height slot (the retail
// heightmap and nav arrays of step 6 are host calls in this test).
struct StepNineTerrain {
    CityMesh mesh;
    CityNavigation nav;
    StepNineTerrain() {
        mesh.positions = {{0, 0, 0}, {100, 0, 0}, {0, 100, 0}};
        mesh.buffers.push_back({"", {0, 1, 2}});
        nav.buffers.resize(1);
        for (std::size_t i = 0; i < 8; ++i)
            nav.buffers[0].neighbors[i] = {std::uint16_t(i < 6 ? UINT16_MAX : 0)};
        nav.buffers[0].roadFlags = {0};
        nav.buffers[0].overlaps.resize(1);
        nav.cliffVertexKeys.resize(6);
        nav.materialBuffers.fill(0);
    }
};

struct LoadHost final : RetailWorldLoadHost, RetailLoadingHost {
    Trace &trace;
    Registry &registry;
    b2ContactListener listener;
    b2ContactFilter filter;
    LoadHost(Trace &t, Registry &r) : trace(t), registry(r) {}
    void c(const std::string &s) { trace.call(s); }
    // GSLoading::update
    void setLoadingText(const std::string &text) override {
        c("_ZN11MenuManager11getInstanceEv");
        c("MenuManager::setText 8 '" + text + "'");
    }
    void clearTouchScreen() override {
        c("_ZN11Application11GetInstanceEv");
        c("_ZN15TouchScreenBase5clearEv");
    }
    void enterGame() override { trace.line("call - _ZN12StateMachine11switchStateI9GS3DStuffEEPT_v"); }
    // step 0
    void loadPerformanceProfile(const char *) override { c("_ZN9GS3DStuff22loadPerformanceProfileEPKc"); }
    void addMaterialRenderer() override {
        c("_ZN11Application11GetInstanceEv");
        c("_ZN11Application19GetMaterialRendererEv");
        c("driver.vt+0x150");
    }
    // step 1
    void setDriverOption(std::int32_t, bool) override { c("driver.vt+0x1d4"); }
    std::uint32_t realTime() override {
        c("device.vt+0x38"); // getTimer
        c("timer.vt+0x8");   // getRealTime
        return 123456;
    }
    void setTargetFrameRate(std::int32_t) override {}
    // step 3
    void loadCityVisual(const RetailWorldDescriptor &d) override {
        c("GS3DStuff::loadCityVisual " + hex(d.objectsPath) + " " + hex(d.scenePath));
    }
    // The step-4 calls in original order (the fake city has no light nodes,
    // so the lights loop runs zero times in the oracle).
    void buildCity() override {
        for (const char *name :
             {"_ZN3irr5scene10ISceneNode19getSceneNodeFromUIDEPKc",
              "_ZN3irr5scene10ISceneNode21getSceneNodesFromTypeENS0_16ESCENE_NODE_TYPEERNS_4core5arrayIPS1_NS3_12irrAllocatorIS5_EEEE",
              "_ZN11Application11GetInstanceEv", "device.vt+0x18", "driver.vt+0x54",
              "_ZN9GS3DStuff24SetMaterialTypeConditionEPN3irr5scene10ISceneNodeENS0_5video15E_MATERIAL_TYPEEPNS4_8ITextureE",
              "driver.vt+0x54",
              "_ZN9GS3DStuff24SetMaterialTypeConditionEPN3irr5scene10ISceneNodeENS0_5video15E_MATERIAL_TYPEEPNS4_8ITextureE",
              "_ZN11OctTreeAABBC1EPN3irr5scene10ISceneNodeEj", "_ZN9GS3DStuff13SetVisibilityEPN3irr5scene10ISceneNodeEb",
              "_ZN19CCustomSceneManager12setBatchRootEPN3irr5scene10ISceneNodeE", "smgr.vt+0xd0",
              "_ZN3irr5scene13CSceneManager15collectAllNodesEv", "smgr.vt+0xcc",
              "_ZN19CCustomSceneManager12compileBatchEv", "_ZN19CCustomSceneManager15toggleCullBatchEv",
              "_ZN19CCustomSceneManager21getRenderableNodeListEv"})
            c(name);
    }
    void createAllSpawnInstances(RetailGameObjectManager &) override { c("_ZN10SpawnPoint23CreateAllSpawnInstancesEv"); }
    void setCameraFarValue(float) override {
        c("_ZN13CameraManager11getInstanceEv");
        c("_ZN13CameraManager11getInstanceEv");
        c("_ZNK13CameraManager9getCameraEv");
        c("camera.vt+0x144"); // setFarValue
    }
    void createNeighborTris(const char *path) override {
        c("constructScene " + hex(path));
        c("_ZN16PhysicAttributes18CreateNeighborTrisEPN3irr5scene10ISceneNodeEi");
        c("_ZNK3irr17IReferenceCounted4dropEv");
    }
    void loadArrays(const char *) override { c("_ZN16PhysicAttributes10LoadArraysEPc"); }
    b2ContactListener &contactListener() override { return listener; }
    b2ContactFilter &contactFilter() override { return filter; }
    void allocateVisibilityArrays() override {}
    void createSkyBox(const char *) override {
        const std::string sky = "ctor:_ZN21CustomSkyBoxSceneNodeC1EPN3irr5video8ITextureEPNS0_5scene10ISceneNodeEi";
        for (const std::string &name :
             {std::string("driver.vt+0x1d4"), std::string("driver.vt+0x54"),
              std::string("_ZN21CustomSkyBoxSceneNodeC1EPN3irr5video8ITextureEPNS0_5scene10ISceneNodeEi"),
              sky + ".vt+0x94", std::string("driver.vt+0x1d4"), std::string("smgr.vt+0x94"), std::string("root.vt+0x6c"),
              sky + ".vt+0xac", std::string("_ZNK3irr17IReferenceCounted4dropEv")})
            c(name);
    }
    // addBillboardSceneNode (smgr vt+0x58) is the "smgr.vt+0x58()" object;
    // the sun node is the step-4 getSceneNodeFromUID result ("uidNode").
    void createSunGlow(const char *) override {
        for (const char *name : {"smgr.vt+0x58", "driver.vt+0x54",
                                 "_ZN3irr5scene10ISceneNode18setMaterialTextureEjPNS_5video8ITextureE",
                                 "_ZN3irr5scene10ISceneNode15setMaterialTypeENS_5video15E_MATERIAL_TYPEE",
                                 "_ZN3irr5scene10ISceneNode15setMaterialFlagENS_5video15E_MATERIAL_FLAGEb",
                                 "_ZN3irr5scene10ISceneNode15setMaterialFlagENS_5video15E_MATERIAL_FLAGEb",
                                 "_ZN3irr5scene10ISceneNode15setMaterialFlagENS_5video15E_MATERIAL_FLAGEb",
                                 "_ZN3irr5scene10ISceneNode15setMaterialFlagENS_5video15E_MATERIAL_FLAGEb",
                                 "smgr.vt+0x58().vt+0x0", "uidNode.vt+0xb0", "_ZN3irr4core8vector3dIfE9normalizeEv",
                                 "smgr.vt+0x58().vt+0xb4", "smgr.vt+0x58().vt+0xec", "smgr.vt+0x58().vt+0x50",
                                 "smgr.vt+0xac", "smgr.vt+0xac().vt+0x6c"})
            c(name);
    }
    // OG-158: the REAL PlayerTest(b2World*) 0x303701 (retailWorldLoadCreatePlayer); objectType 254
    // and LevelObject::s_type[254] = 8 are its own stores. Its world borrows the manager's level
    // world, the Character owners the NPCs use, and the session context word.
    RetailLevelObjectTables *tables = nullptr;
    const RetailWorldLoader *loader = nullptr;
    RetailCharacterGlobals *characterGlobals = nullptr;
    RetailCharacterHost *characterHost = nullptr;
    RetailRandomPositionSource *random = nullptr;
    RetailWeaponAmmo *ammo = nullptr;
    RetailWeaponReloadSound *reloadSound = nullptr;
    std::int32_t *playerContext = nullptr;
    StepNineTerrain terrainData;
    std::unique_ptr<RetailHeightTerrain> terrain;
    std::unique_ptr<StepNineHost> playerHost;
    StepNineWeapons weaponOwners;
    std::unique_ptr<RetailWeaponManager> weaponManager;
    RetailPlayerGlobals playerGlobals;
    RetailPhysicsOwnerState playerOwner{1, 0, 0, 0};
    RetailFactions factions; // Factions::s_factions (OG-170)
    std::unique_ptr<RetailCharacterWorld> characterWorld;
    std::unique_ptr<RetailPlayerWorld> playerWorld;
    std::shared_ptr<RetailPlayerObject> player;
    std::uint8_t createPlayer(b2World &world) override {
        c("_ZN10PlayerTestC2EP7b2World");
        terrain = std::make_unique<RetailHeightTerrain>(terrainData.mesh, terrainData.nav);
        playerHost = std::make_unique<StepNineHost>(trace, *terrain, world);
        weaponManager = std::make_unique<RetailWeaponManager>(*ammo, weaponOwners, weaponOwners, weaponOwners);
        characterWorld = std::make_unique<RetailCharacterWorld>(RetailCharacterWorld{
            loader->manager()->world(), *characterGlobals, *characterHost, *random, *ammo, *reloadSound});
        playerWorld = std::make_unique<RetailPlayerWorld>(RetailPlayerWorld{
            *characterWorld, playerGlobals, *playerHost, *weaponManager, *playerContext, playerOwner, factions});
        return retailWorldLoadCreatePlayer(player, *playerWorld, world);
    }
    // The words the constructor wrote and the body it built (og158_world.py `player` line).
    std::string playerLine() const {
        auto &p = *player;
        auto *body = p.characterPhysics()->actor().body();
        auto *shape = body->GetShapeList();
        const auto filter = shape->GetFilterData();
        const auto f = [](float v) {
            std::uint32_t b;
            std::memcpy(&b, &v, 4);
            char text[16];
            std::snprintf(text, sizeof text, "%08x", b);
            return std::string(text);
        };
        char flags240[16];
        std::snprintf(flags240, sizeof flags240, "%08x", p.flags240());
        char filterText[48];
        std::snprintf(filterText, sizeof filterText, "%d,%x,%d", filter.categoryBits, filter.maskBits, filter.groupIndex);
        std::ostringstream s;
        s << "player meta=" << int(p.cachedMetatype()) << " type254=" << tables->category[254] << " flags=" << std::hex
          << p.flags() << std::dec << " health=" << p.healthField() << " max=" << p.maxHealthField()
          << " anim=" << p.currentAnimationId() << " flags240=" << flags240 << " u332=" << p.unknown332
          << " u388=" << std::int32_t(p.unknown388) << " cash=" << p.weaponState().cash << " context=" << p.context()
          << " friction=" << f(shape->GetFriction()) << " restitution=" << f(shape->GetRestitution())
          << " radius=" << f(static_cast<const b2CircleShape *>(shape)->GetRadius()) << " filter=" << filterText
          << " mass=" << f(body->GetMass());
        return s.str();
    }
    // OG-170 (og170_world.py `og170` line): the target, the lock bytes +353 / +354 / +355, the
    // Lock::setTarget argument and Factions::s_factions.
    std::string targetLine() const {
        auto &p = *player;
        const auto &t = playerHost->targets;
        std::ostringstream s;
        s << "og170 player target=" << (p.target().entity() ? "object" : "null") << " locks=" << int(p.lockRequested)
          << "," << int(p.targetLocked) << "," << int(p.lockUpdatePending)
          << " lock=" << (!t.lockSet ? "unset" : t.lockTarget ? "object" : "null") << " factions=";
        for (std::size_t i = 0; i < 6; ++i)
            s << (i ? "," : "") << factions.relations()[i];
        return s.str();
    }
    void initWeaponManager() override { c("_ZN13WeaponManager4initEv"); }
    void setWeaponManagerPlayer() override { c("_ZN13WeaponManager9setPlayerEP9Character"); }
    bool hasMinimap() override { return true; }
    void followPlayerOnMinimap() override {}
    // PlayerTest::switchContext's bindAnimation0x2f23fd effect that step 10
    // reads: the first animator's timeline becomes Character::s_timelineController.
    // The existing scene host performs the binding's timeline statements in
    // order (construct, retain when none, detach, release). The Player itself
    // (its actor binding and context scene) is unported.
    RetailActorAnimationGlobals *animation = nullptr;
    RetailActorGraph *graph = nullptr;
    std::shared_ptr<RetailActorScene> playerActor;
    void switchPlayerContext0() override {
        c("_ZN10PlayerTest13switchContextENS_8eContextEb");
        RetailActorAnimationHost bind(playerActor, *graph, *animation);
        bind.constructAnimator("./anim_ingame.bdae");
        if (!bind.hasSharedTimeline())
            bind.retainAnimatorTimeline({144, 94, 92, 93, 95, 90, 91});
        bind.clearAnimatorTimeline();
        bind.releaseAnimatorReference();
    }
    // Item+88 is the canonical Item's itemType (OG-155; before, a configured 3).
    std::int32_t itemValue88(RetailLevelObject &o) override {
        auto *item = dynamic_cast<RetailItem *>(&o);
        if (!item)
            throw std::logic_error("Category 15 object that is not an Item.");
        return item->itemType();
    }
    void registerForMapTracking(RetailLevelObject &o, bool flag) override {
        c("MiniMap::registerForMapTracking " + std::to_string(registry.of(&o)) + " " + (flag ? "1" : "0"));
    }
    void addWeapon(RetailLevelObject &) override { c("_ZN13WeaponManager9addWeaponEP6Weapon"); }
    // OG-170: the landmark, then the native GS3DStuff::CleanNode (every retail step-10 call is NULL).
    void cleanNode(RetailActorScene *scene) override {
        c(std::string("GS3DStuff::CleanNode ") + (scene ? "scene" : "null"));
        retailCleanNode(scene);
    }
    void setScriptDebug(bool) override { c("_ZN13ScriptManager11getInstanceEv"); }
    void loadMissions(const char *) override { c("_ZN13ScriptManager12loadMissionsEPKc"); }
    bool mainMenuGameContinue() override {
        c("_ZN11MenuManager11getInstanceEv");
        c("_ZNK11MenuManager8getStateEPKc");
        c("_ZNK5Menus8MainMenu12GameContinueEv");
        return false;
    }
    void loadScript(const char *, bool) override { c("_ZN13ScriptManager10loadScriptEPKcb"); }
    // LevelObject::loadHighlights0x316a85 lies in the oracle's real LevelObject.cpp
    // region, so it leaves no call landmark. OG-145 (complete retail
    // comparison): its observable line is its ResStream of the path (its two
    // findOrCreatePool requests are dropped by the projection, like every
    // `pool` line). The test host opens the same resource; the highlight
    // loading itself stays unported.
    FileSystemBase *files = nullptr;
    void loadHighlights(const char *path) override {
        IFileStream *stream = files->openResource(path);
        require(stream != nullptr, "Highlights resource");
        files->closeFile(stream);
    }
    void loadBloodObjects(const char *, const char *) override { c("_ZN9Character16loadBloodObjectsEPKcS1_"); }
    void setScriptPlayer() override {}
    void cameraEnterPlayerMode() override {
        c("_ZN13CameraManager11getInstanceEv");
        c("_ZN13CameraManager9enterModeEiP11LevelObjectfi");
    }
    void createBulletManager() override {
        c("_ZN18BulletTraceManagerC1Ev");
        c("smgr.vt+0x94");
        c("root.vt+0x6c");
        c("_ZNK3irr17IReferenceCounted4dropEv");
    }
    void createTrailManager() override {
        c("_ZN8TrailMgrC2Ev");
        c("_ZN8TrailMgr4InitEiiiiff");
    }
    void setFog() override { c("driver.vt+0xe8"); }
    void setOrientation() override {
        c("driver.vt+0x1a4");
        c("driver.vt+0x19c");
    }
    void wantedLevelManager() override { c("_ZN18WantedLevelManager11getInstanceEv"); }
    void allocSoundBuffers() override {
        c("_ZN12SoundManager11getInstanceEv");
        c("_ZN12SoundManager12allocBuffersEv");
    }
    bool inCinematic() override {
        c("_ZN13CameraManager11getInstanceEv");
        c("_ZN13ScriptManager11getInstanceEv");
        c("_ZNK13ScriptManager13isInCinematicEv");
        return false;
    }
    void setCameraTouchScreenInputs(bool) override { c("_ZN13CameraManager20setTouchScreenInputsEb"); }
    void setDrawAll(bool) override { c("_ZN11Application10SetDrawAllEb"); }
    void initControls() override {
        c("_ZN11Application11GetInstanceEv");
        c("_ZN15CControlManager4initEv");
    }
    bool controlsLocked() override {
        c("_ZNK15CControlManager8isLockedEv");
        return true;
    }
    void unlockControls() override { c("_ZN15CControlManager6unlockEv"); }
    std::int32_t playlist() override {
        c("_ZN11MenuManager11getInstanceEv");
        c("_ZNK11MenuManager11getPlaylistEv");
        return 3;
    }
    void initIPod() override {
        c("_ZN12SoundManager11getInstanceEv");
        c("_ZN12SoundManager8initIPodEv");
    }
    void useIPodRadio() override {
        c("_ZN12SoundManager11getInstanceEv");
        c("_ZN12SoundManager12useIPodRadioEv");
    }
    void setPlaylist(std::int32_t) override {
        c("_ZN12SoundManager11getInstanceEv");
        c("_ZN12SoundManager11setPlaylistEi");
    }
};

#ifdef RETAIL_WORLD_LOAD_SESSION
// ------------------------------------------------------------------ OG-159 session rig
// RetailSessionHost runs steps 7, 8 and 11..13 on the ported owners. The test supplies only
// what the session borrows: the renderer boundary (it writes the landmark of each original
// driver / scene call it stands for, and the `x159` argument observations of og159_world.py),
// the world hosts no world-load step reaches, and a decorator that writes the landmark of each
// RetailWorldLoadHost call GS3DStuff::load makes (the LoadHost lines), then calls the session.
std::string hex8(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", value);
    return text;
}
std::uint32_t wordOf(float value) {
    std::uint32_t word;
    std::memcpy(&word, &value, 4);
    return word;
}
std::string floatsHex(const float *v, std::size_t n) {
    std::string out;
    for (std::size_t i = 0; i < n; ++i)
        out += (i ? "," : "") + bits(v[i]);
    return out;
}
struct NullMedia final : RetailMediaBackend {
    void playBig(unsigned, float, bool) override { unreached("GLMediaPlayer::playSoundBig"); }
    void setVolumeBig(unsigned, float) override { unreached("GLMediaPlayer::setVolumeBig"); }
    void stopBig(unsigned) override { unreached("GLMediaPlayer::stopSoundBig"); }
    void stopAll() override { unreached("GLMediaPlayer::stopAllBig"); }
    void setPitch(unsigned, float) override { unreached("media pitch"); }
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};
// OG-240: the session's WantedLevelManager is bound to the boundary's wanted world for every
// callee; as in RetailWorldSession that is the production K32 RetailWorldWantedHost (SessionParts
// below) over this session's EventManager, wanted receiver and ScriptManager::isInCinematic. The
// owners no world-load step reaches (the tutorial menu, CDrivingHud, AnalogStick) stay unreached.
struct WantedSession final : RetailWorldWantedSession {
    RetailSessionHost *session = nullptr;
    RetailSessionBoundary &boundary;
    // OG-254: ScriptManager +0x4e. Its production owner is the world session's K29
    // RetailWorldScriptManagerHost (ScriptManager::setup's sprites); this rig has no K29 host, so it holds the
    // byte with the ScriptManager ctor 0x33cfc6 value 1.
    bool tutorials = true;
    explicit WantedSession(RetailSessionBoundary &b) : boundary(b) {}
    RetailSessionHost &host() {
        if (!session)
            unreached("RetailWorldWantedSession before the session host");
        return *session;
    }
    RetailEventManager &events() override { return host().events(); }
    RetailEventReceiver &wantedReceiver() override { return host().wantedReceiver(); }
    bool inCinematic() override { return host().inCinematic(); }
    bool scriptTutorialsArmed() override { return tutorials; }
    std::int32_t playerContext() override { return boundary.playerContext(); }
};
struct WantedTutorial final : RetailWorldWantedTutorial {
    void setTutorialIds(std::int32_t, std::int32_t) override { unreached("MenuManager::setTutorialIds"); }
    void pushBlockingTutorial() override { unreached("StateMachine::pushState<GSBlockingTutorial>"); }
};
struct HudPlayer final : RetailWorldHudPlayer {
    std::optional<std::int32_t> vehicleMetatype() override { unreached("CDrivingHud::show (PlayerTest vehicle)"); }
};
struct HudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { unreached("AnalogStick mode"); }
    void enableAccelerometer() override { unreached("accelerometer"); }
    void disableAccelerometer() override { unreached("accelerometer"); }
};
RetailSprite hudSprite(FileSystemBase &disk) {
    const std::unique_ptr<IFileStream> file(disk.openResource("huds.bsprite"));
    require(file != nullptr, "Missing huds.bsprite");
    return readRetailSprite(*file);
}
struct ControlHost final : RetailControlHost {
    bool inCinematic() override { unreached("RetailControlHost::inCinematic"); }
    bool raceStarting() override { unreached("RetailControlHost::raceStarting"); }
    bool tutorialsEnabled() override { unreached("RetailControlHost::tutorialsEnabled"); }
    void skipCutscene() override { unreached("RetailControlHost::skipCutscene"); }
    uint32_t realTime() override { unreached("RetailControlHost::realTime"); }
    bool playerExists() override { unreached("RetailControlHost::playerExists"); }
    uint32_t playerFlags240() override { unreached("RetailControlHost::playerFlags240"); }
    int32_t playerHealth() override { unreached("RetailControlHost::playerHealth"); }
    bool playerIsDown() override { unreached("RetailControlHost::playerIsDown"); }
    bool playerTargetLocked() override { unreached("RetailControlHost::playerTargetLocked"); }
    bool playerCombatMode() override { unreached("RetailControlHost::playerCombatMode"); }
    void setPlayerCombatMode(bool) override { unreached("RetailControlHost::setPlayerCombatMode"); }
    int32_t playerWeaponType() override { unreached("RetailControlHost::playerWeaponType"); }
    int32_t currentWeaponType() override { unreached("RetailControlHost::currentWeaponType"); }
    RetailControlObject playerVehicle() override { unreached("RetailControlHost::playerVehicle"); }
    void goFromCombatToIdle() override { unreached("RetailControlHost::goFromCombatToIdle"); }
    void goToCombatIdle() override { unreached("RetailControlHost::goToCombatIdle"); }
    void startDriving() override { unreached("RetailControlHost::startDriving"); }
    void setMovementKey(int32_t, bool) override { unreached("RetailControlHost::setMovementKey"); }
    void stopMoving(bool) override { unreached("RetailControlHost::stopMoving"); }
    void resumeAttacking() override { unreached("RetailControlHost::resumeAttacking"); }
    void move(float, float) override { unreached("RetailControlHost::move"); }
    void attack(bool) override { unreached("RetailControlHost::attack"); }
    void toggleLock() override { unreached("RetailControlHost::toggleLock"); }
    void initDriving(bool) override { unreached("RetailControlHost::initDriving"); }
    void switchWeapon(bool) override { unreached("RetailControlHost::switchWeapon"); }
    bool hasClosestShop() override { unreached("RetailControlHost::hasClosestShop"); }
    void triggerClosestShop() override { unreached("RetailControlHost::triggerClosestShop"); }
    void stopDriving(int32_t, bool) override { unreached("RetailControlHost::stopDriving"); }
    void exitVehicleToSidewalk(RetailControlObject) override { unreached("RetailControlHost::exitVehicleToSidewalk"); }
    void rotatePlayer(float) override { unreached("RetailControlHost::rotatePlayer"); }
    void hudWalking() override { unreached("RetailControlHost::hudWalking"); }
    void hudDriving() override { unreached("RetailControlHost::hudDriving"); }
    void hudSniping() override { unreached("RetailControlHost::hudSniping"); }
    void minimapFollow(RetailControlCameraTarget) override { unreached("RetailControlHost::minimapFollow"); }
    void setRadioToggle(bool) override { unreached("RetailControlHost::setRadioToggle"); }
    bool radioToggleToggled() override { unreached("RetailControlHost::radioToggleToggled"); }
    bool vehicleRadioOn(RetailControlObject) override { unreached("RetailControlHost::vehicleRadioOn"); }
    void setVehicleRadioOn(RetailControlObject, bool) override { unreached("RetailControlHost::setVehicleRadioOn"); }
    void vehicleAccelerate(RetailControlObject, float) override { unreached("RetailControlHost::vehicleAccelerate"); }
    void vehicleBrake(RetailControlObject, float) override { unreached("RetailControlHost::vehicleBrake"); }
    void vehicleTurn(RetailControlObject, bool, float) override { unreached("RetailControlHost::vehicleTurn"); }
    void vehicleShoot(RetailControlObject) override { unreached("RetailControlHost::vehicleShoot"); }
    void setVehicleControl(RetailControlObject, int32_t, float) override { unreached("RetailControlHost::setVehicleControl"); }
    bool vehicleExitBlocked(RetailControlObject) override { unreached("RetailControlHost::vehicleExitBlocked"); }
    bool vehicleCanExit(RetailControlObject, bool) override { unreached("RetailControlHost::vehicleCanExit"); }
    void cameraEnterMode(int32_t, RetailControlCameraTarget, float, int32_t) override { unreached("RetailControlHost::cameraEnterMode"); }
    void cameraUpdateUpVector(float) override { unreached("RetailControlHost::cameraUpdateUpVector"); }
    void fpsZoom(int32_t) override { unreached("RetailControlHost::fpsZoom"); }
    void fpsIncVerticalAngle(float) override { unreached("RetailControlHost::fpsIncVerticalAngle"); }
    int32_t orientation() override { unreached("RetailControlHost::orientation"); }
    void pauseAllSounds() override { unreached("RetailControlHost::pauseAllSounds"); }
    void pushInGameMenu() override { unreached("RetailControlHost::pushInGameMenu"); }
    void playRadio(int32_t) override { unreached("RetailControlHost::playRadio"); }
    void stopRadio() override { unreached("RetailControlHost::stopRadio"); }
    void nextRadioStation() override { unreached("RetailControlHost::nextRadioStation"); }
    void setTutorialIds(int32_t, int32_t) override { unreached("RetailControlHost::setTutorialIds"); }
    int32_t menuDepth() override { unreached("RetailControlHost::menuDepth"); }
    void popAllMenus(bool) override { unreached("RetailControlHost::popAllMenus"); }
    void pushMenu(const char *, bool) override { unreached("RetailControlHost::pushMenu"); }
    void debugKey(RetailControlHandlerKind, int32_t, bool) override { unreached("RetailControlHost::debugKey"); }
};

// The retail santa_monica.bdae sun_dummy-node translation og159_world.py configures as the
// step-4 sun node's getPosition (its float bits); checked against the decoded scene.
constexpr std::array<std::uint32_t, 3> retailSunBits{0xc789fc80u, 0xc7ad9fe6u, 0x45e0e400u};

struct Boundary final : RetailSessionBoundary {
    Trace &trace;
    RetailBillboardPoint sun{};
    std::map<std::uint64_t, std::string> textures; // identity -> og159 label
    std::uint64_t next = 0x100;
    LoadHost &frontier;
    Boundary(Trace &t, LoadHost &f) : trace(t), frontier(f) {}
    void c(const std::string &s) { trace.call(s); }
    void x(const std::string &s) { trace.pending.push_back("x159 " + std::to_string(trace.step) + " " + s); }
    std::string label(std::uint64_t t) const {
        if (!t)
            return "null";
        const auto found = textures.find(t);
        return found == textures.end() ? "unlabeled" : found->second;
    }
    std::uint64_t texture(const char *path) override {
        const std::string p = path;
        if (p == retailSkyBoxSunTexturePath) {
            // Inside the sky ctor (the original's `deep` getTexture): the ctor has begun.
            c("_ZN21CustomSkyBoxSceneNodeC1EPN3irr5video8ITextureEPNS0_5scene10ISceneNodeEi");
        } else {
            c("driver.vt+0x54");
        }
        const auto id = next++;
        textures[id] = p == retailSkyBoxTexturePath ? "bg" : hex(p);
        return id;
    }
    RetailBillboardPoint sunPosition() override { return sun; }
    void attachSkyBox(RetailSkyBox &) override {
        // getMaterial(0) (the skyBoxTexture read) is the real CustomSkyBoxSceneNode method: no landmark.
        // OG-186: setOption(16, true) (driver.vt+0x1d4) is the frontier's setDriverOption landmark.
        for (const char *name : {"smgr.vt+0x94", "root.vt+0x6c",
                                 "_ZN3irr5scene10ISceneNode11setRotationERKNS_4core10quaternionE",
                                 "_ZNK3irr17IReferenceCounted4dropEv"})
            c(name);
    }
    void addSunGlowBillboard() override { c("smgr.vt+0x58"); }
    void attachSunGlow(RetailSunGlow &glow) override {
        const auto &m = glow.billboard.material();
        c("_ZN3irr5scene10ISceneNode18setMaterialTextureEjPNS_5video8ITextureE");
        x("materialTexture 0 " + label(m.textures[0]));
        c("_ZN3irr5scene10ISceneNode15setMaterialTypeENS_5video15E_MATERIAL_TYPEE");
        x("materialType " + std::to_string(m.type));
        for (int i = 0; i < 4; ++i)
            c("_ZN3irr5scene10ISceneNode15setMaterialFlagENS_5video15E_MATERIAL_FLAGEb");
        c("smgr.vt+0x58().vt+0x0");
        x("glowSize " + floatsHex(glow.billboard.size().data(), 2));
        c("uidNode.vt+0xb0");
        c("_ZN3irr4core8vector3dIfE9normalizeEv");
        c("smgr.vt+0x58().vt+0xb4");
        x("glowPosition " + floatsHex(glow.position.data(), 3));
        c("smgr.vt+0x58().vt+0xec");
        x("glowLayer " + std::to_string(glow.renderingLayer));
        c("smgr.vt+0x58().vt+0x50");
        x("glowVisible " + std::to_string(int(glow.visible)));
        c("smgr.vt+0xac");
        c("smgr.vt+0xac().vt+0x6c");
    }
    // OG-171: ScriptManager::loadGame / resetGame run in the session. og171_world.py runs the
    // original bodies; their callees outside the allowed code are its recording endpoints
    // (`deep` lines, not compared: "Comparison projection") and return 0. The rig mirrors that:
    // the GOM list 0 and its categories are the loaded objects', the PlayerTest +0xe0 and
    // +0x1fc[+0x1ac] stores are the real Player's, and the endpoints record nothing.
    struct ScriptWorld final : RetailScriptGameWorld {
        LoadHost &f;
        explicit ScriptWorld(LoadHost &frontier) : f(frontier) {}
        static RetailScriptObject handle(RetailGameObjectListEntity *e) {
            return reinterpret_cast<RetailScriptObject>(e);
        }
        static RetailLevelObject &object(RetailScriptObject o) {
            auto *level = dynamic_cast<RetailLevelObject *>(reinterpret_cast<RetailGameObjectListEntity *>(o));
            require(level != nullptr, "GOM list 0 entry that is not a LevelObject");
            return *level;
        }
        RetailScriptObject firstGameObject() override { return handle(f.loader->manager()->lists().first(0)); }
        RetailScriptObject nextGameObject(RetailScriptObject o) override {
            return handle(reinterpret_cast<RetailGameObjectListEntity *>(o)->next());
        }
        std::int32_t objectCategory(RetailScriptObject o) override {
            return f.tables->category[object(o).cachedMetatype()];
        }
        // The retail list 0 holds no category 6 or 13 object at step 11 (og171: no such call).
        void displayOnMinimap(RetailScriptObject, bool, bool) override { unreached("resetGame displayOnMinimap"); }
        void setSceneNodeVisible(RetailScriptObject, bool) override { unreached("resetGame setVisible"); }
        void shopLock(RetailScriptObject) override { unreached("resetGame Shop::lock"); }
        std::int32_t playerMaxHealth() override { return 0; } // Character::getMaxHealth endpoint (0)
        void setPlayerHealth(std::int32_t health) override { f.player->setHealth(health); }
        void setPlayerCash(std::int32_t) override {}             // PlayerTest::setCash endpoint
        void playerSwitchWeapon(bool) override {}               // PlayerTest::switchWeapon endpoint
        // `str 0, [player + 0x1fc + 4 * (+0x1ac)]`. PlayerTest::switchContext is a step-9 endpoint
        // in the oracle, so the context word is still the ctor's -1 here and the store lands on
        // +0x1f8 (the weaponSwitchLocked word). A real switchContext(Context0) would make it +0x1fc.
        void setPlayerActiveContextArmor(std::int32_t value) override {
            const auto context = f.player->context();
            if (context == 0 || context == 1)
                f.player->contextArmor[static_cast<std::size_t>(context)] = value;
            else if (context == -1)
                f.player->weaponState().weaponSwitchLocked = (value & 0xff) != 0;
            else
                unreached("resetGame armor store outside the PlayerTest words");
        }
        void setFlag(RetailSaveFlag, bool) override {}          // the statics (no state line)
        void lockAllWeapons() override {}                       // WeaponManager::lockAllWeapons endpoint
        void resetNumMissionStat() override {}                  // AchievementManager endpoint
        void playerSetAnimation(const char *, std::int32_t, bool, bool, bool) override {} // Character::setAnimation endpoint
        bool loadAndApplySave(RetailSaveTarget &) override { unreached("SaveGame::LoadAndApply (New Game load)"); }
        RetailSaveTarget &saveWorld() override { unreached("SaveGame world (New Game load)"); }
    } scriptWorld{frontier};
    RetailScriptGameWorld &scriptGameWorld() override { return scriptWorld; }
    // Mission::idle's MenuManager::setText(10/9, -1) endpoints (deep lines); no condition is
    // registered at step 11.
    struct MissionWorld final : RetailMissionHost {
        void clearInCutscene() override { unreached("Mission clearInCutscene"); }
        void sampleAndSave() override { unreached("Mission sampleAndSave"); }
        void setText(std::int32_t, std::int32_t) override {}
        void setTouchScreenInputs(bool) override { unreached("Mission setTouchScreenInputs"); }
        void loadIntroSprite(const std::string &) override { unreached("Mission loadIntroSprite"); }
        void setIntroAnimation(std::int32_t) override { unreached("Mission setIntroAnimation"); }
        void restartIntroAnimation() override { unreached("Mission restartIntroAnimation"); }
        std::int32_t introAnimation() override { unreached("Mission introAnimation"); }
        bool introAnimationOver() override { unreached("Mission introAnimationOver"); }
        void updateIntroAnimation(std::int32_t) override { unreached("Mission updateIntroAnimation"); }
        void drawIntroAnimation() override { unreached("Mission drawIntroAnimation"); }
        void soundStop(std::int32_t) override { unreached("Mission soundStop"); }
        void playPriorityAudio(std::int32_t) override { unreached("Mission playPriorityAudio"); }
        void playSound(std::int32_t, bool) override { unreached("Mission playSound"); }
        bool hudVisible() override { unreached("Mission hudVisible"); }
        void hideHud() override { unreached("Mission hideHud"); }
        void showHud() override { unreached("Mission showHud"); }
        void resetWantedLevel() override { unreached("Mission resetWantedLevel"); }
        bool screenPressed() override { unreached("Mission screenPressed"); }
        bool blockingCommandsSkipped() override { unreached("Mission blockingCommandsSkipped"); }
        bool inCinematic() override { unreached("Mission inCinematic"); }
        void unloadAllSounds() override { unreached("Mission unloadAllSounds"); }
        void clearPhotoTargets() override { unreached("Mission clearPhotoTargets"); }
        void addCash(std::int32_t, std::int32_t) override { unreached("Mission addCash"); }
        void recordMissionCash(std::int32_t) override { unreached("Mission recordMissionCash"); }
        void recordMissionEnded() override { unreached("Mission recordMissionEnded"); }
        std::int32_t ambientSound() override { unreached("Mission ambientSound"); }
        bool evaluateCondition(std::int32_t, std::int32_t) override { unreached("Mission evaluateCondition"); }
        std::int32_t conditionCause(std::int32_t) override { unreached("Mission conditionCause"); }
        void drawCondition(std::int32_t) override { unreached("Mission drawCondition"); }
        void deleteCondition(std::int32_t) override { unreached("Mission deleteCondition"); }
        std::array<std::int32_t, 2> screenDimensions() override { unreached("Mission screenDimensions"); }
        void drawRectangle(std::uint8_t, std::int32_t, std::int32_t) override { unreached("Mission drawRectangle"); }
    } missionWorld;
    RetailMissionHost &missionHost() override { return missionWorld; }
    // PlayerTest::GetPlayer() +428: the step-9 Player's context word (OG-158 RetailPlayerObject).
    std::int32_t playerContext() override {
        require(frontier.player != nullptr, "Script::setState before the step-9 Player");
        return frontier.player->context();
    }
    void createTrailMesh(const RetailTrail &) override { x("CreateMeshSceneNode"); }
    void applyFog(const RetailSessionFog &f) override {
        c("driver.vt+0xe8");
        x("fog " + hex8(f.color) + " " + std::to_string(f.fogType) + " " + hex8(wordOf(f.start)) + " " +
          hex8(wordOf(f.end)) + " " + hex8(wordOf(f.density)) + " " + std::to_string(int(f.pixelFog)) + " " +
          std::to_string(int(f.rangeFog)));
    }
    void applyOrientation(std::int32_t orientation3D, std::int32_t ortho) override {
        c("driver.vt+0x1a4");
        x("orientation3D " + std::to_string(orientation3D));
        c("driver.vt+0x19c");
        x("orthoOrientation " + std::to_string(ortho));
    }
    RetailWantedHost *wanted = nullptr; // SessionParts::wantedHost (K32, OG-240)
    RetailWantedHost &wantedWorld() override {
        if (!wanted)
            unreached("RetailSessionBoundary::wantedWorld before the K32 host");
        return *wanted;
    }
    void decodePreloadSound(int id) override { x("getSoundData " + std::to_string(id)); }
    void createBulletImpacts() override {
        for (int i = 0; i < 8; ++i)
            x("impactScene " + hex("./beretta_flash.bdae") + " 1");
    }
    struct BulletHost final : RetailBulletTraceHost {
        std::int32_t traceRand48() override { unreached("BulletTraceManager lrand48"); }
        void impactSetVisible(std::size_t, bool) override { unreached("impact setVisible"); }
        void impactSetPosition(std::size_t, const RetailEffectPoint &) override { unreached("impact setPosition"); }
        void impactSetRotation(std::size_t, const RetailActorHeadingQuaternion &) override { unreached("impact setRotation"); }
        void impactUpdateAbsolutePosition(std::size_t, bool) override { unreached("impact updateAbsolutePosition"); }
        bool impactRestartTimeline(std::size_t) override { unreached("impact timeline"); }
        RetailEffectPoint cameraAbsolutePosition() override { unreached("BulletTraceManager render"); }
        void setMaterialAndIdentity() override { unreached("BulletTraceManager render"); }
        void drawTriangles(const std::array<RetailBulletTraceVertex, 24> &, const std::array<std::uint16_t, 24> &,
                           std::uint32_t, std::uint32_t) override {
            unreached("BulletTraceManager render");
        }
    } bulletHost;
    RetailBulletTraceHost &bulletTraceHost() override { return bulletHost; }
    void attachBulletManager(RetailBulletTraceManager &) override {
        c("smgr.vt+0x94");
        c("root.vt+0x6c");
        c("_ZNK3irr17IReferenceCounted4dropEv");
    }
};

// The landmark of each RetailWorldLoadHost call that GS3DStuff::load makes (the LoadHost
// lines), then the session; the session's frontier is the LoadHost itself.
struct Tracing final : RetailWorldLoadHost {
    Trace &trace;
    RetailSessionHost &s;
    Tracing(Trace &t, RetailSessionHost &session) : trace(t), s(session) {}
    void c(const std::string &line) { trace.call(line); }
    // OG-167: the session owns GS3DStuff::loadPerformanceProfile; its entry landmark (the call
    // GS3DStuff::load makes), then the native body (the oracle runs the real one).
    void loadPerformanceProfile(const char *p) override {
        c("_ZN9GS3DStuff22loadPerformanceProfileEPKc");
        s.loadPerformanceProfile(p);
    }
    // OG-168: the session owns addMaterialRenderer; the three landmarks GS3DStuff::load makes.
    void addMaterialRenderer() override {
        c("_ZN11Application11GetInstanceEv");
        c("_ZN11Application19GetMaterialRendererEv");
        c("driver.vt+0x150");
        s.addMaterialRenderer();
    }
    void setDriverOption(std::int32_t o, bool v) override { s.setDriverOption(o, v); }
    std::uint32_t realTime() override { return s.realTime(); }
    void setTargetFrameRate(std::int32_t v) override { s.setTargetFrameRate(v); }
    void loadCityVisual(const RetailWorldDescriptor &d) override { s.loadCityVisual(d); }
    void buildCity() override { s.buildCity(); }
    void createAllSpawnInstances(RetailGameObjectManager &m) override { s.createAllSpawnInstances(m); }
    void setCameraFarValue(float v) override { s.setCameraFarValue(v); }
    void createNeighborTris(const char *p) override { s.createNeighborTris(p); }
    void loadArrays(const char *p) override { s.loadArrays(p); }
    b2ContactListener &contactListener() override { return s.contactListener(); }
    b2ContactFilter &contactFilter() override { return s.contactFilter(); }
    void allocateVisibilityArrays() override { s.allocateVisibilityArrays(); }
    void createSkyBox(const char *p) override { s.createSkyBox(p); }
    void createSunGlow(const char *p) override { s.createSunGlow(p); }
    std::uint8_t createPlayer(b2World &w) override { return s.createPlayer(w); }
    void initWeaponManager() override { s.initWeaponManager(); }
    void setWeaponManagerPlayer() override { s.setWeaponManagerPlayer(); }
    bool hasMinimap() override { return s.hasMinimap(); }
    void followPlayerOnMinimap() override { s.followPlayerOnMinimap(); }
    void switchPlayerContext0() override { s.switchPlayerContext0(); }
    std::int32_t itemValue88(RetailLevelObject &o) override { return s.itemValue88(o); }
    void registerForMapTracking(RetailLevelObject &o, bool f) override { s.registerForMapTracking(o, f); }
    void addWeapon(RetailLevelObject &o) override { s.addWeapon(o); }
    // OG-170: the session owns GS3DStuff::CleanNode (retailCleanNode); its landmark is written here.
    void cleanNode(RetailActorScene *n) override {
        c(std::string("GS3DStuff::CleanNode ") + (n ? "scene" : "null"));
        s.cleanNode(n);
    }
    void setScriptDebug(bool v) override {
        c("_ZN13ScriptManager11getInstanceEv");
        s.setScriptDebug(v);
    }
    void loadMissions(const char *p) override {
        c("_ZN13ScriptManager12loadMissionsEPKc");
        s.loadMissions(p);
    }
    // OG-151: the session owns GameContinue; the three landmarks GS3DStuff::load makes.
    bool mainMenuGameContinue() override {
        c("_ZN11MenuManager11getInstanceEv");
        c("_ZNK11MenuManager8getStateEPKc");
        c("_ZNK5Menus8MainMenu12GameContinueEv");
        return s.mainMenuGameContinue();
    }
    void loadScript(const char *p, bool continuing) override {
        c("_ZN13ScriptManager10loadScriptEPKcb");
        s.loadScript(p, continuing);
    }
    // LevelObject::loadHighlights lies in the oracle's real LevelObject.cpp region: no landmark.
    void loadHighlights(const char *p) override { s.loadHighlights(p); }
    void loadBloodObjects(const char *a, const char *b) override {
        c("_ZN9Character16loadBloodObjectsEPKcS1_");
        s.loadBloodObjects(a, b);
    }
    void setScriptPlayer() override { s.setScriptPlayer(); }
    // OG-173: the session owns CameraManager::enterMode(0, player, 0, 0); the two landmarks
    // GS3DStuff::load makes (og159_world.py records enterMode as an endpoint). This rig's step-9
    // switchPlayerContext0 runs only the binding's timeline statements, so the Player has no
    // context scene: the native enterMode stops at LevelObject::GetPosition's scene read, where the
    // original dereferences +0x10. The enterMode over a Player with its context scene is
    // retail_player_camera_test (original execution, OG-173).
    void cameraEnterPlayerMode() override {
        c("_ZN13CameraManager11getInstanceEv");
        c("_ZN13CameraManager9enterModeEiP11LevelObjectfi");
        std::string message;
        try {
            s.cameraEnterPlayerMode();
        } catch (const std::runtime_error &e) {
            message = e.what();
        }
        require(message == "LevelObject position requires its current scene.",
                "The session's enterMode reaches the Player's GetPosition (" + message + ")");
    }
    void createBulletManager() override {
        c("_ZN18BulletTraceManagerC1Ev");
        s.createBulletManager();
    }
    void createTrailManager() override {
        c("_ZN8TrailMgrC2Ev");
        c("_ZN8TrailMgr4InitEiiiiff");
        s.createTrailManager();
    }
    void setFog() override { s.setFog(); }
    void setOrientation() override { s.setOrientation(); }
    void wantedLevelManager() override {
        c("_ZN18WantedLevelManager11getInstanceEv");
        s.wantedLevelManager();
    }
    void allocSoundBuffers() override {
        c("_ZN12SoundManager11getInstanceEv");
        c("_ZN12SoundManager12allocBuffersEv");
        s.allocSoundBuffers();
    }
    bool inCinematic() override {
        c("_ZN13CameraManager11getInstanceEv");
        c("_ZN13ScriptManager11getInstanceEv");
        c("_ZNK13ScriptManager13isInCinematicEv");
        return s.inCinematic();
    }
    void setCameraTouchScreenInputs(bool v) override {
        c("_ZN13CameraManager20setTouchScreenInputsEb");
        s.setCameraTouchScreenInputs(v);
    }
    void setDrawAll(bool v) override {
        c("_ZN11Application10SetDrawAllEb");
        s.setDrawAll(v);
    }
    void initControls() override {
        c("_ZN11Application11GetInstanceEv");
        c("_ZN15CControlManager4initEv");
        s.initControls();
    }
    bool controlsLocked() override {
        c("_ZNK15CControlManager8isLockedEv");
        return s.controlsLocked();
    }
    void unlockControls() override {
        c("_ZN15CControlManager6unlockEv");
        s.unlockControls();
    }
    std::int32_t playlist() override {
        c("_ZN11MenuManager11getInstanceEv");
        c("_ZNK11MenuManager11getPlaylistEv");
        return s.playlist();
    }
    void initIPod() override {
        c("_ZN12SoundManager11getInstanceEv");
        c("_ZN12SoundManager8initIPodEv");
        s.initIPod();
    }
    void useIPodRadio() override {
        c("_ZN12SoundManager11getInstanceEv");
        c("_ZN12SoundManager12useIPodRadioEv");
        s.useIPodRadio();
    }
    void setPlaylist(std::int32_t v) override {
        c("_ZN12SoundManager11getInstanceEv");
        c("_ZN12SoundManager11setPlaylistEi");
        s.setPlaylist(v);
    }
};

struct SessionParts {
    RetailCharacterCombatGlobals combat;
    RetailAudio audio;
    RetailCameraManager camera;
    ControlHost controlHost;
    Boundary boundary;
    // OG-240: the K32 wanted host over the application's CHudManager (a RetailHud over huds.bsprite),
    // the retail AchievementManager and this session (WantedSession::session, set below). The
    // boundary's wantedWorld() is that host before the session binds its WantedLevelManager.
    RetailSprite hudSprites;
    RetailHud hud;
    bool hudInCutscene = false;
    HudPlayer hudPlayer;
    HudControls hudControls;
    RetailWorldHud worldHud;
    RetailAchievementState achievementState;
    RetailWorldAchievements achievements;
    WantedSession wantedSession;
    WantedTutorial wantedTutorial;
    RetailWorldWantedHost wantedHost;
    bool wantedBound;
    // og159_world.py: MenuManager::getState("MainMenu") returns a MainMenu whose GameContinue byte
    // is 0 (a New Game load), the ctor's value.
    RetailMainMenuState mainMenu;
    // OG-168: the driver after Application::Init (createMaterialRenderers, the GameSWF render
    // handler) and Application::s_materialRenderer.
    RetailMaterialRendererRegistry materialRenderers;
    std::shared_ptr<RetailMaterialRenderer> gameSwfRenderer;
    std::shared_ptr<RetailMaterialRenderer> applicationMaterialRenderer = retailCreateApplicationMaterialRenderer();
    bool applicationDrawAll = false; // Application +0x68 (Application() 0x2d522a stores 0)
    RetailSessionHost session;
    Tracing tracing;
    static RetailMaterialRendererRegistry &started(RetailMaterialRendererRegistry &driver,
                                                   std::shared_ptr<RetailMaterialRenderer> &handler) {
        retailCreateMaterialRenderers(driver);
        require(retailRenderHandlerMaterialRenderer(driver, handler) == 27, "The GameSWF renderer is not id 27");
        return driver;
    }
    SessionParts(Trace &trace, FileSystemBase &files, FileSystemBase &disk, RetailScenePoolManager &pools,
                 RetailScenePoolFactory &gameFactory, RetailCharacterGlobals &character, LoadHost &frontier)
        : audio(readRetailSoundIndex(disk), std::make_unique<NullMedia>()), boundary(trace, frontier),
          hudSprites(hudSprite(disk)), hud(hudSprites), worldHud(hud, hudInCutscene, hudPlayer, hudControls),
          achievementState(readRetailAchievements(disk)), achievements(achievementState), wantedSession(boundary),
          wantedHost(RetailWorldWantedOwners{wantedSession, worldHud, achievements, wantedTutorial, {}}),
          wantedBound((boundary.wanted = &wantedHost, true)),
          session(RetailSessionOwners{files, pools, gameFactory, character, combat, audio, camera, controlHost,
                                      frontier, boundary, mainMenu, frontier.player,
                                      started(materialRenderers, gameSwfRenderer), applicationMaterialRenderer,
                                      &applicationDrawAll}),
          tracing(trace, session) {
        wantedSession.session = &session;
        const auto scene = loadCityScene(disk, "santa_monica.bdae");
        const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                                       [](const CityNode &n) { return n.name == retailSunNodeUid; });
        require(node != scene.nodes.end(), "santa_monica.bdae has no sun_dummy-node");
        for (int i = 0; i < 3; ++i) {
            boundary.sun[static_cast<std::size_t>(i)] = node->translation[static_cast<std::size_t>(i)];
            require(wordOf(boundary.sun[static_cast<std::size_t>(i)]) == retailSunBits[static_cast<std::size_t>(i)],
                    "The retail sun_dummy-node translation differs from the configured oracle value");
        }
    }
};
#endif

// ------------------------------------------------------------------ rig
// Character's application animation owners (RetailActorAnimationGlobals). The
// retail run loads anim_ingame.bdae from the disk directly (it is a resource
// of the Player's switchContext, not a ResStream of GS3DStuff::load); the
// synthetic run uses an indexed fixture library.
std::unique_ptr<RetailActorAnimationGlobals> animationGlobals(FileSystemBase *disk) {
    if (disk) {
        CityAnimationLibraries libraries(*disk); // the session passes its RetailColladaAnimatorDatabase
        return std::make_unique<RetailActorAnimationGlobals>(libraries);
    }
    std::vector<CityAnimationClip> clips;
    for (std::uint32_t i = 0; i < 213; ++i) {
        CityAnimationClip clip{"clip" + std::to_string(i), 100 + i, {}};
        clip.source = CityAnimationSource{i, std::int32_t(i * 1000), std::int32_t(i * 1000 + 100 + i)};
        clips.push_back(std::move(clip));
    }
    auto library = std::make_shared<CityAnimationLibrary>();
    library->path = "./anim_ingame.bdae";
    library->tracks.push_back({0, "source", "Bip01-node", CityAnimationTransform::translation, 1, 0, 1,
                               {{0, {0, 0, 0, 0}}, {100, {1, 0, 0, 0}}}});
    library->tracks.push_back({1, "source", "shadow-node", CityAnimationTransform::translation, 1, 0, 1,
                               {{0, {0, 0, 0, 0}}, {100, {1, 0, 0, 0}}}});
    return std::make_unique<RetailActorAnimationGlobals>(
        std::make_shared<const RetailActorAnimationCatalog>(std::move(clips)), std::move(library));
}

struct Rig {
    Trace trace;
    Registry registry;
    Labels labels;
    std::map<const RetailActorScene *, std::string> setupKinds;
    Files files;
    RetailActorGraph graph;
    Timer timer{trace};
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    Factory gameFactory{trace}, carFactory{trace};
    TargetHosts targets;
    RetailPhysicAttributesWorld physics;
    VehicleHost vehicleHost{trace, registry};
    CharacterHost characterHost;
    NpcHost npcHost{trace, registry};
    Random random;
    ReloadSound reloadSound;
    std::int32_t playerContext = 0;
    RetailWeaponAmmo ammo{playerContext};
    RetailCharacterGlobals characterGlobals;
    RetailNpcGlobals npcGlobals;
    RetailLevelObjectKindsGlobals kindGlobals;
    KindsHost kindHost{trace, registry}; // its MiniMap outlives the manager (~Shop deregisters)
    WeaponHost weaponHost;
    RetailExplosionGlobals explosion;
    ExplosionHost explosionHost;
    RocketHost rocketHost;
    Creators creators{RetailCanonicalCreatorOwners{physics.world(), vehicleHost, carFactory, gameFactory,
                                                   RetailNpcCreatorOwners{characterGlobals, characterHost, random,
                                                                          ammo, reloadSound, npcGlobals, npcHost},
                                                   kindGlobals, kindHost, weaponHost, explosion, explosionHost,
                                                   rocketHost},
                      trace, registry, gameFactory};
    LoadHost host{trace, registry};
#ifdef RETAIL_WORLD_LOAD_SESSION
    std::unique_ptr<SessionParts> parts; // OG-159: the session host over `host` as its frontier
#endif
    RetailWorldLoadHost &activeHost;
    RetailWorldLoader loader{RetailWorldLoadOwners{files, tables, pools, graph, targets, targets, gameFactory,
                                                   creators, physics, activeHost}};
    RetailLoadingState loading;
    std::unique_ptr<RetailActorAnimationGlobals> animation;
    // OG-156: the owners over the manager, bound after GameObjectManager::Setup (step 2) and
    // before LoadSpawnPoints (step 3). Declared after the loader: released before the manager.
    RetailIrrlichtRandomizer randomizer; // the application's one irr::os::Randomizer
    CityNavigation navigation;           // PhysicAttributes::s_neighborsWrongWay (not read by Load)
    SpawnHost spawnHost;
    std::unique_ptr<RetailSpawnPointSystem> spawnPoints;
    std::unique_ptr<RetailWeaponGameObjects> weaponObjects;
    void bindManagerOwners() {
        if (spawnPoints || !loader.manager())
            return;
        spawnPoints = std::make_unique<RetailSpawnPointSystem>(*loader.manager(), spawnHost, randomizer, navigation);
        weaponObjects = std::make_unique<RetailWeaponGameObjects>(*loader.manager());
        creators.bindSpawnPoints(*spawnPoints);
        creators.bindWeaponObjects(*weaponObjects);
    }
    // One GS3DStuff::load step, binding the manager owners once the manager exists.
    std::int32_t load(std::int32_t step, std::int32_t &percent) {
        const auto next = loader.load(step, percent);
        bindManagerOwners();
        return next;
    }
    explicit Rig(FileSystemBase *disk, bool session = false)
        : files(trace, disk),
#ifdef RETAIL_WORLD_LOAD_SESSION
          parts(session && disk ? std::make_unique<SessionParts>(trace, files, *disk, pools, gameFactory,
                                                                 characterGlobals, host)
                                : nullptr),
          activeHost(parts ? static_cast<RetailWorldLoadHost &>(parts->tracing) : host),
#else
          activeHost(host),
#endif
          animation(animationGlobals(disk)) {
        (void)session;
#ifdef RETAIL_WORLD_LOAD_SESSION
        if (parts) {
            kindHost.sessionWanted = [this] { return parts->session.wantedInstance().level; };
            trace.line("boot events " + eventWords());
            trace.line("boot controls " + controlWords());
            trace.line("boot sound " + soundWords());
        }
#endif
        host.tables = &tables;
        host.files = &files;
        host.loader = &loader;
        host.characterGlobals = &characterGlobals;
        host.characterHost = &characterHost;
        host.random = &random;
        host.ammo = &ammo;
        host.reloadSound = &reloadSound;
        host.playerContext = &playerContext;
        npcHost.tables = &tables;
        npcHost.loader = &loader;
        npcHost.fists = disk ? 50 : 5;
        characterGlobals.animation = animation.get(); // s_timelineController stays NULL until step 9
        host.animation = animation.get();
        host.graph = &graph;
        host.playerActor = std::make_shared<RetailActorScene>(sourceFixture());
        for (auto *h : {&vehicleHost.labels, &npcHost.labels})
            *h = &labels;
        vehicleHost.gameScenes = npcHost.gameScenes = &gameFactory;
        vehicleHost.game = &gameFactory;
        vehicleHost.graph = npcHost.graph = &graph;
        vehicleHost.animation = npcHost.animation = animation.get();
        vehicleHost.tables = &tables;
        vehicleHost.setupKinds = npcHost.setupKinds = &setupKinds;
    }
    // OG-157: every managed pool node's parameter words after step 5
    // (og157_world.py paramLines: pool, node, kind, labelled words).
    void paramLines() {
        for (std::size_t p = 0; p < pools.poolCount(); ++p) {
            const auto &pool = pools.pool(p);
            for (std::size_t i = 0; i < pool.size(); ++i) {
                void **words = pool.node(i).parameters();
                if (!words)
                    continue;
                // Only Vehicle/NPC setups are dumped (OG-155 Item setups have their kind states).
                const auto found = setupKinds.find(&pool.node(i).scene());
                if (found == setupKinds.end())
                    continue;
                const auto kind = found->second;
                const std::size_t count = kind == "Vehicle" ? 19 : 6;
                std::string line = "params " + std::to_string(p) + " " + std::to_string(i) + " " + kind;
                for (std::size_t k = 0; k < count; ++k) {
                    const void *word = words[k];
                    if (kind == "Vehicle" && (k == 17 || k == 18) && words[16]) {
                        line += " int:" + std::to_string(static_cast<int>(reinterpret_cast<std::intptr_t>(word)));
                        continue;
                    }
                    std::string text = labels.of(word);
                    if (kind == "NPC" && k == 0) {
                        bool binding = false;
                        for (const auto &record : npcGlobals.pooledAnimations)
                            binding = binding || record->binding.get() == word;
                        text = binding ? "info" : "unlabeled";
                    }
                    if (const auto a = labels.animators.find(word); a != labels.animators.end())
                        text += "#" + std::to_string(a->second.use_count());
                    if (text.rfind("uid:", 0) == 0 &&
                        static_cast<const RetailActorSceneNode *>(word)->parent() == &graph.root())
                        text += "@root";
                    line += " " + text;
                }
                trace.line(line);
            }
        }
    }
    ~Rig() {
        trace.teardown = true;
        host.player.reset(); // the Player borrows the loader's level world (destroyed first otherwise)
    }
    Rig(const Rig &) = delete;
    Rig &operator=(const Rig &) = delete;

    std::string objectLine(int n) {
        auto *object = registry.byOrdinal[static_cast<std::size_t>(n)];
        return "object " + std::to_string(n) + " " + registry.kinds[static_cast<std::size_t>(n)] +
               " name=" + hexName(object->name()) + " flags=" + hexWord(object->flags()) +
               " sel=" + std::to_string(object->listSelector()) + " meta=" + std::to_string(object->cachedMetatype());
    }
    void finalState() {
        auto &gom = *loader.manager();
        for (std::size_t n = 0; n < registry.byOrdinal.size(); ++n)
            if (registry.byOrdinal[n])
                trace.line(objectLine(static_cast<int>(n)));
        for (int sel = 0; sel < 3; ++sel) {
            std::string line = "list" + std::to_string(sel);
            for (auto *e = gom.lists().first(sel); e; e = e->next())
                line += " " + std::to_string(registry.of(dynamic_cast<RetailLevelObject *>(e)));
            trace.line(line);
        }
        std::string counts = "counts";
        for (int i = 0; i < 17; ++i)
            counts += " " + std::to_string(gom.lists().typeCount(i));
        trace.line(counts);
        for (int i = 0; i < 256; ++i) {
            const auto cat = tables.category[static_cast<std::size_t>(i)];
            const auto p = tables.poolId[static_cast<std::size_t>(i)];
            const auto m = tables.minimum[static_cast<std::size_t>(i)];
            if (cat != -1 || p != 255 || m != 0)
                trace.line("table " + std::to_string(i) + " cat=" + std::to_string(cat) + " pool=" + std::to_string(p) +
                           " min=" + std::to_string(m));
        }
        for (std::size_t i = 0; i < pools.poolCount(); ++i)
            trace.line("poolsummary " + std::to_string(i) + " " + hex(pools.pool(i).name()) +
                       " min=" + std::to_string(pools.pool(i).minimum()));
        paramLines();
    }
    // OG-155: after step 5, every Item / Checkpoint / Shop / Path state (og155_world.py
    // `kindStates`, same order and format), the MiniMap registrations and the class statics.
    static std::string floats(const float *v, std::size_t n) {
        std::string out;
        for (std::size_t i = 0; i < n; ++i)
            out += (i ? "," : "") + bits(v[i]);
        return out;
    }
    void kindStates() {
        std::map<std::uint64_t, int> byId;
        for (std::size_t n = 0; n < registry.byOrdinal.size(); ++n)
            if (registry.byOrdinal[n])
                byId[retailMinimapObjectId(*registry.byOrdinal[n])] = static_cast<int>(n);
        for (std::size_t n = 0; n < registry.byOrdinal.size(); ++n) {
            auto *t = dynamic_cast<RetailTransformation *>(registry.byOrdinal[n]);
            const auto &kind = registry.kinds[n];
            // The OG-155 kinds only; OG-156's Transformation / SceneCamera lines follow in newStates.
            if (!t || kind == "Transformation" || kind == "SceneCamera")
                continue;
            const auto position = t->getPosition();
            std::string line = "kind " + std::to_string(n) + " " + kind + " pos=" + floats(position.data(), 3) +
                               " rot=" + floats(t->getRotation().data(), 4);
            if (kind != "Path")
                line += " mat=" + std::to_string(t->materialID().value()) +
                        " tri=" + std::to_string(t->triangleID().value());
            if (auto *c = dynamic_cast<RetailCheckpointObject *>(t)) {
                const auto &f = c->checkpointFields();
                line += " radius=" + std::to_string(f.radius) + " u88=" + std::to_string(f.minimumWanted) +
                        " u92=" + std::to_string(f.maximumWanted) + " u96=" + std::to_string(int(f.stopsPlayer));
            }
            if (auto *shop = dynamic_cast<RetailShopObject *>(t))
                line += " id=" + (shop->id() ? std::to_string(*shop->id()) : std::string("unset")) +
                        " triggered=" + std::to_string(int(shop->triggered()));
            if (auto *item = dynamic_cast<RetailItem *>(t))
                line += " billboard=" + std::to_string(int(item->billboard() != nullptr)) +
                        " itemType=" + std::to_string(item->itemType()) +
                        " u92=" + std::to_string(std::int32_t(item->unlockDelay())) +
                        " u96=" + std::to_string(std::int32_t(item->unlockTimer())) +
                        " attached=" + std::to_string(int(item->glowNode() != nullptr)) +
                        " u104=" + std::to_string(item->amount()) +
                        " billboardPool=" + std::to_string(item->billboardPool()) + " id=" + std::to_string(item->id());
            if (auto *path = dynamic_cast<RetailPath *>(t)) {
                std::vector<float> points;
                for (std::int32_t i = 0; i < path->getSize(); ++i) {
                    RetailNpcPathPoint p{};
                    path->getWaypoint(i, p);
                    points.insert(points.end(), p.begin(), p.end());
                }
                line += " pathPos=" + floats(path->pathPosition().data(), 3) +
                        " pathRot=" + floats(path->pathRotation().data(), 4) +
                        " count=" + std::to_string(path->getSize()) + " points=" + floats(points.data(), points.size());
            }
            trace.line(line);
        }
        std::string map = "minimap";
        for (const auto &entry : kindHost.map.tracked)
            map += " " + std::to_string(byId.at(entry.object)) + ":" + std::to_string(int(entry.animate));
        trace.line(map);
        trace.line("statics healthCrate=" + std::to_string(kindGlobals.numHealthCrate) +
                   " armorVest=" + std::to_string(kindGlobals.numArmorVest) +
                   " shopRental=" + std::to_string(kindGlobals.numShopRental) +
                   " shopWeapon=" + std::to_string(kindGlobals.numShopWeapon));
    }
    // OG-156: after the OG-155 lines, og156_world.py `newStates` (same order and format): the
    // Transformation / SceneCamera states, GetRight / GetFront of every Transformation-derived
    // object, every SpawnPoint in s_spawnPoints order, the spawn groups and the Randomizer seed.
    void newStates() {
        for (std::size_t n = 0; n < registry.byOrdinal.size(); ++n) {
            const auto &kind = registry.kinds[n];
            if (kind == "Transformation") {
                auto &t = dynamic_cast<RetailTransformation &>(*registry.byOrdinal[n]);
                const auto position = t.getPosition();
                trace.line("kind " + std::to_string(n) + " " + kind + " pos=" + floats(position.data(), 3) +
                           " rot=" + floats(t.getRotation().data(), 4) + " mat=" +
                           std::to_string(t.materialID().value()) + " tri=" + std::to_string(t.triangleID().value()));
            } else if (kind == "SceneCamera") {
                auto &c = dynamic_cast<RetailSceneCameraObject &>(*registry.byOrdinal[n]);
                const auto position = c.getPosition();
                const auto &camera = c.sceneCamera();
                trace.line("kind " + std::to_string(n) + " " + kind + " pos=" + floats(position.data(), 3) +
                           " rot=" + floats(c.getRotation().data(), 4) + " camera=" + floats(camera.position.data(), 3) +
                           " look=" + floats(camera.lookAt.data(), 3) + " u112=" + floats(c.unknown112().data(), 3));
                require(!c.materialID() && !c.triangleID(), "SceneCamera::Load leaves +0x50 / +0x52 unset");
            }
        }
        for (std::size_t n = 0; n < registry.byOrdinal.size(); ++n) {
            auto *t = dynamic_cast<RetailTransformation *>(registry.byOrdinal[n]);
            if (!t)
                continue;
            const auto right = t->getRight(), front = t->getFront();
            trace.line("axes " + std::to_string(n) + " " + registry.kinds[n] + " right=" + floats(right.data(), 3) +
                       " front=" + floats(front.data(), 3));
        }
        const auto &points = spawnPoints->spawnPointList();
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto &p = *points[i];
            trace.line("spawn " + std::to_string(i) + " pos=" + floats(p.position().data(), 3) +
                       " rot=" + floats(p.rotation().data(), 4) + " mat=" + std::to_string(p.materialId()) +
                       " tri=" + std::to_string(p.triangleId()) + " timer=" + std::to_string(p.spawnTime()) +
                       " group=" + std::to_string(int(p.spawnGroup())));
        }
        if (spawnPoints->tablesAllocated())
            for (int g = 0; g < 256; ++g) {
                const auto group = static_cast<std::uint8_t>(g);
                const auto count = spawnPoints->metatypesCount(group);
                if (!count)
                    continue;
                std::string metas;
                for (auto m : spawnPoints->spawnMetatypes(group))
                    metas += (metas.empty() ? "" : ",") + std::to_string(int(m));
                trace.line("spawngroup " + std::to_string(g) + " count=" + std::to_string(int(count)) +
                           " type=" + std::to_string(spawnPoints->spawnConstants(group)->type) + " metas=" + metas);
            }
        trace.line("spawnrandom points=" + std::to_string(points.size()) +
                   " seed=" + std::to_string(randomizer.state()));
    }
    // OG-145: after step 10, the type counts and every NPC's words that
    // NPC::init writes (og145_world.py `npcStates`, same order and format).
    void npcStates() {
        std::string counts = "after-init";
        for (int i = 0; i < 17; ++i)
            counts += " " + std::to_string(loader.manager()->lists().typeCount(i));
        trace.line(counts);
        for (std::size_t n = 0; n < registry.byOrdinal.size(); ++n) {
            auto *npc = dynamic_cast<RetailNpc *>(registry.byOrdinal[n]);
            if (!npc)
                continue;
            const auto &m = npc->movementState();
            const auto &k = m.animation;
            const auto weaponType = npc->weaponTypeValue();
            trace.line("npc " + std::to_string(n) + " anim=" + std::to_string(k.animation) +
                       " start=" + std::to_string(k.startMs) + " end=" + std::to_string(k.endMs) +
                       " len=" + std::to_string(std::int64_t(k.endMs) - k.startMs) + " cursor=" + bits(k.cursor) +
                       " rate=" + bits(k.rate) + " loop=" + std::to_string(int(k.loop)) +
                       " root=" + std::to_string(int(k.rootMotion)) + " dir=" + std::to_string(int(k.directionalMotion)) +
                       " mul=" + std::to_string(k.speedMultiplier) + " next=" + std::to_string(k.nextAnimation) +
                       " flags240=" + hexWord(m.movementFlags) + " health=" + std::to_string(npc->healthField()) +
                       " max=" + std::to_string(npc->maxHealthField()) + " flags=" + hexWord(npc->flags()) +
                       " weaponType=" + (weaponType ? std::to_string(*weaponType) : std::string("unset")) +
                       " weapon=" + std::to_string(int(npc->getWeapon() != nullptr)) +
                       " w312=" + std::to_string(int(npc->targetingCharacterValue() != nullptr)) +
                       " w340=" + std::to_string(npc->attackTimeWord()) + " w344=" + std::to_string(npc->attackDelayWord()) +
                       " w348=" + std::to_string(npc->waitDurationValue()) +
                       " w352=" + std::to_string(npc->waitElapsedValue()) +
                       " w356=" + std::to_string(npc->flags356Value()));
        }
    }
#ifdef RETAIL_WORLD_LOAD_SESSION
    // OG-159: the state og159_world.py writes after the boot and after steps 7 and 11..13.
    std::string eventWords() {
        auto &e = parts->session.events();
        return "groups=" + std::to_string(e.groupCount()) + " attach=" + std::to_string(e.pendingAttachCount()) +
               " detach=" + std::to_string(e.pendingDetachCount()) + " queued=" + std::to_string(e.queuedCount());
    }
    std::string receiverName(const RetailEventReceiver *r) {
        auto &c = parts->session.controlManager();
        if (r == &c.onFoot())
            return "onFoot";
        if (r == &c.driving())
            return "driving";
        if (r == &c.sniper())
            return "sniper";
        if (r == &parts->session.wantedReceiver())
            return "wanted";
        return r ? "unlabeled" : "null";
    }
    std::string controlWords() {
        auto &c = parts->session.controlManager();
        const char *active = c.active() == RetailControlHandlerKind::onFoot   ? "onFoot"
                             : c.active() == RetailControlHandlerKind::driving ? "driving"
                                                                               : "sniper";
        const auto &f = c.onFoot();
        const auto &d = c.driving();
        return std::string("active=") + active + " locked=" + std::to_string(int(c.isLocked())) + " onFoot=" +
               std::to_string(int(f.stickEnabled)) + "," + std::to_string(int(f.stickMoved)) + "," +
               std::to_string(f.attackState) + " driving=" + hexWord(static_cast<std::uint32_t>(d.vehicle)) + "," +
               std::to_string(int(d.accelerometer)) + "," + std::to_string(int(d.unknown17)) + "," +
               std::to_string(d.cameraSetting) + " sniper=" + std::to_string(c.sniper().attackState);
    }
    std::string soundWords() {
        auto &slots = parts->audio.soundSlots();
        std::string types, channels;
        std::set<int> distinct;
        for (std::size_t i = 0; i < slots.size(); ++i) {
            types += (i ? "," : "") + hexWord(slots.type(static_cast<int>(i)));
            distinct.insert(slots.entryChannel(static_cast<int>(i)));
        }
        for (int value : distinct)
            channels += (channels.empty() ? "" : ",") + std::to_string(value);
        return "count=" + std::to_string(slots.size()) + " types=" + types + " channels=" + channels;
    }
    void sessionLines(std::int32_t step) {
        for (auto &line : trace.pending)
            trace.line(line);
        trace.pending.clear();
        auto &s = parts->session;
        if (step == 7) {
            const auto &sky = *s.skyBox();
            std::string box, indices, colors, material;
            for (const auto &corner : sky.boundingBox())
                box += (box.empty() ? "" : ",") + floatsHex(corner.data(), 3);
            for (auto index : sky.indices())
                indices += (indices.empty() ? "" : ",") + std::to_string(index);
            for (auto color : sky.colors())
                colors += (colors.empty() ? "" : ",") + hex8(color);
            const auto &m = sky.material();
            material = std::to_string(m.state.vertexColorControl) + "," + std::to_string(m.type);
            for (auto t : m.textures)
                material += "," + parts->boundary.label(t);
            for (auto v : {m.state.flags, m.state.ambient, m.state.emissive, m.state.specular, m.state.diffuse,
                           m.state.dirtyFlags})
                material += "," + hexWord(v);
            const auto &tex = s.skyTextureState();
            trace.line("sky box=" + box + " indices=" + indices + " colors=" + colors + " material=" + material +
                       " texture=" + std::to_string(tex.parameter38) + "," + std::to_string(tex.parameter39) + "," +
                       hexWord(tex.dirty) + " skyBoxTexture=" + parts->boundary.label(s.skyBoxTexture()));
            for (std::size_t v = 0; v < sky.vertices().size(); ++v) {
                const auto &x = sky.vertices()[v];
                // Vertices 44 and 45: the ctor leaves their SColor unwritten (see the projection).
                trace.line("skyvertex " + std::to_string(v) + " " + floatsHex(x.position.data(), 3) + "," +
                           floatsHex(x.normal.data(), 3) + "," + (v >= 44 ? std::string("-") : hex8(x.color)) + "," +
                           floatsHex(x.texture.data(), 2));
            }
        }
        if (step == 11) {
            // OG-151: ScriptManager::s_playerTest is the step-9 Player (GS3DStuff::playerTest).
            require(host.player && s.scriptPlayer() == host.player.get(),
                    "ScriptManager::s_playerTest is not GS3DStuff::playerTest after step 11");
            const auto *mission = s.mission();
            const auto f = mission->fields();
            const auto &r = *s.race();
            std::string race;
            for (auto v : {r.unknown4, r.unknown8, r.unknown12, r.unknown16, r.unknown20, r.unknown24, r.unknown28,
                           r.unknown32, r.unknown36})
                race += (race.empty() ? "" : ",") + std::to_string(v);
            trace.line("mission count=" + std::to_string(mission->missionCount()) + " race=" + race + " fields=" +
                       std::to_string(f.currentMissionId) + "," + std::to_string(f.unknown16) + "," +
                       std::to_string(f.state) + "," + std::to_string(f.conditionCount) + "," +
                       std::to_string(f.lastFailureCause) + "," + std::to_string(f.failures) + " flags=" +
                       std::to_string(int(f.hudWasVisible)) + "," + std::to_string(int(f.skipFade)));
            for (std::int32_t i = 0; i < mission->missionCount(); ++i) {
                const auto &d = *mission->mission(i);
                trace.line("missionrec " + std::to_string(i) + " " + std::to_string(d.field0) + " " +
                           std::to_string(d.cashReward) + " " + std::to_string(d.completionTextId) + " " +
                           hex(d.contact) + " " + std::to_string(d.field16) + " " + std::to_string(d.field20) + " " +
                           hex(d.sprite) + " " + std::to_string(d.field28) + " " + std::to_string(d.field32));
            }
            const auto &vm = s.scripts()->vm();
            const auto count = std::to_string(vm.scriptCount());
            trace.line("scripts count=" + count + " loaded=" + count + " u92=" + std::to_string(s.scriptUnknown92()) +
                       " debug=" + std::to_string(int(s.scriptDebug())));
            for (std::uint32_t id = 0; id < vm.scriptCount(); ++id) {
                std::string ops;
                for (std::int32_t k = 0; k < vm.commandCount(id); ++k)
                    ops += (k ? "," : "") + std::to_string(vm.peekCommand(id, k)->opcode);
                trace.line("script " + std::to_string(id) + " state=" + std::to_string(int(vm.state(id))) +
                           " context=" + std::to_string(vm.context(id)) + " mission=" + std::to_string(vm.missionId(id)) +
                           " index=" + std::to_string(vm.commandIndex(id)) + " ops=" + ops);
            }
            std::string pools, icons;
            for (auto v : s.highlights().pools)
                pools += (pools.empty() ? "" : ",") + std::to_string(v);
            for (auto v : s.highlights().icons)
                icons += (icons.empty() ? "" : ",") + std::to_string(v);
            trace.line("highlights pools=" + pools + " icons=" + icons);
            trace.line("blood puddle=" + std::to_string(characterGlobals.bloodPuddlePool) +
                       " splash=" + std::to_string(parts->combat.bloodSplashPool) +
                       " on=" + std::to_string(int(characterGlobals.bloodOn)));
        }
        if (step == 12) {
            const auto &t = *s.trailManager();
            std::string used;
            for (std::size_t i = 0; i < t.size(); ++i)
                used += (i ? "," : "") + std::to_string(int(t.used(i)));
            trace.line("trailmgr count=" + std::to_string(t.size()) + " used=" + used);
            for (std::size_t i = 0; i < t.size(); ++i) {
                const auto &trail = t.trail(i);
                const auto w = trail.stateWords();
                const auto n = static_cast<std::size_t>(w[3]);
                std::string points;
                for (std::size_t k = 0; k < 7 * n; ++k)
                    points += (k ? "," : "") + hex8(w[13 + k]);
                trace.line("trail " + std::to_string(i) + " " + std::to_string(std::int32_t(w[0])) + " " + hex8(w[1]) +
                           " " + std::to_string(std::int32_t(w[2])) + " " + std::to_string(std::int32_t(w[3])) + " " +
                           std::to_string(trail.vertices().size()) + " " + std::to_string(trail.indices().size()) + " " +
                           std::to_string(std::int32_t(w[4])) + " " + hex8(w[5]) + " " + hex8(w[6]) + " " +
                           hex8(w[7]) + " " + hex8(w[8]) + " " + hex8(w[9]) + " " + std::to_string(w[10]) +
                           " points=" + points);
            }
            const auto &b = *s.bulletManager();
            trace.line("bullets active=" + std::to_string(b.active()));
            for (std::size_t v = 0; v < b.vertices().size(); ++v) {
                const auto &x = b.vertices()[v];
                trace.line("bulletvertex " + std::to_string(v) + " " + floatsHex(x.position.data(), 3) + "," +
                           floatsHex(x.normal.data(), 3) + "," + hex8(x.color) + "," + bits(x.u) + "," + bits(x.v));
            }
            const auto &m = s.wanted().manager();
            std::string line = "wanted";
            for (auto v : {m.level, m.previousLevel, m.crimeCount, m.assaultCount, m.savedLevel, m.savedPreviousLevel,
                           m.savedCrimeCount, m.savedAssaultCount})
                line += " " + std::to_string(v);
            for (double d : {m.escapeDelayMs, m.blinkDelayMs, m.escapeElapsedMs, m.blinkElapsedMs}) {
                std::uint32_t words[2];
                std::memcpy(words, &d, 8);
                line += " " + hex8(words[0]) + " " + hex8(words[1]);
            }
            line += " " + std::to_string(m.copCount);
            for (bool b : {m.startEscape, m.escaping, m.blinking, m.locked})
                line += " " + std::to_string(int(b));
            trace.line(line);
        }
        if (step == 13) {
            trace.line("session cinematic=" + std::to_string(s.cinematicState()) + " drawAll=" +
                       std::to_string(int(s.drawAllNodes())) + " touchInputs=" +
                       std::to_string(int(parts->camera.touchScreenInputs)) + " playlist=" + std::to_string(s.volumes()));
            trace.line("controls " + controlWords());
            trace.line("sound " + soundWords());
            trace.line("events pending " + eventWords());
            auto &e = s.events();
            e.refresh(); // EventManager::refresh 0x3548d9 (og159_world.py calls the original)
            for (std::int32_t g = 0; g < e.groupCount(); ++g) {
                std::string line = "events group " + std::to_string(g) + " id=" + std::to_string(e.groupEventId(g));
                for (const auto *r : e.receivers(g))
                    line += " " + receiverName(r);
                trace.line(line);
            }
        }
    }
#endif
    // The GSLoading::update loop; returns the exception that stopped it, if any.
    std::string run(int maxUpdates = 100) {
        for (int updates = 0; updates < maxUpdates; ++updates) {
            const auto step = loading.step();
            trace.step = step <= 13 ? step : -1;
            trace.line("update " + std::to_string(updates) + " step=" + std::to_string(step) +
                       " percent=" + std::to_string(loading.percent()));
            bool switched = false;
            try {
                switched = loading.update(loader, host);
                bindManagerOwners();
            } catch (const std::exception &error) {
                trace.line(std::string("stopped ") + error.what());
                return error.what();
            }
            if (step == 5) {
                trace.line("after-load");
                const auto &w = loader.world();
                trace.line("world " + hexWord(static_cast<std::uint32_t>(w.unknown8)) + " " +
                           hexWord(static_cast<std::uint32_t>(w.unknown12)) + " " +
                           hexWord(static_cast<std::uint32_t>(w.flags)));
                finalState();
                kindStates();
                newStates();
            }
            if (step == 10)
                npcStates();
            if (step == 9) {
                std::string line = "after-player";
                for (int i = 0; i < 17; ++i)
                    line += " " + std::to_string(loader.manager()->lists().typeCount(i));
                trace.line(line);
                trace.line(host.playerLine()); // OG-158: the real constructor's words and body
                trace.line(host.targetLine()); // OG-170: _SetTarget and Factions::init state
            }
#ifdef RETAIL_WORLD_LOAD_SESSION
            if (parts && step == 0) {
                // OG-167: GS3DStuff::s_perfConfig and s_phonePerformanceProfile after step 0.
                const auto &p = parts->session.performanceProfile();
                const auto &suffix = p.profile.textureNameSuffix;
                trace.line("profile perfConfig=" + std::to_string(p.perfConfig) + " " +
                           std::to_string(p.profile.unknown0) + " " + std::to_string(p.profile.unknown4) + " " +
                           (suffix ? hex(*suffix) : std::string("null")));
            }
            if (parts && step >= 7 && step <= 13)
                sessionLines(step);
#endif
            if (switched) {
                trace.line("done updates=" + std::to_string(updates + 1) + " step=" + std::to_string(loading.step()) +
                           " percent=" + std::to_string(loading.percent()));
                return {};
            }
        }
        throw std::runtime_error("GSLoading never switched state.");
    }
};

// ------------------------------------------------------------------ synthetic data
struct Writer {
    Bytes out;
    Writer &i(std::int32_t v) {
        for (int s = 24; s >= 0; s -= 8)
            out.push_back(static_cast<unsigned char>(static_cast<std::uint32_t>(v) >> s));
        return *this;
    }
    Writer &s(const std::string &v) {
        i(static_cast<std::int32_t>(v.size()));
        out.insert(out.end(), v.begin(), v.end());
        return *this;
    }
    Writer &b(bool v) {
        out.push_back(v ? 1 : 0);
        return *this;
    }
    Writer &raw(const Bytes &b) {
        out.insert(out.end(), b.begin(), b.end());
        return *this;
    }
    Writer &basic(std::int32_t tag, const std::string &name, std::uint32_t flags, std::int32_t list,
                  const std::string &scene = "", const std::string &node = "", std::int32_t pool = 0) {
        i(tag).s(name).i(static_cast<std::int32_t>(flags)).i(list).i(0x77).i(-1).s(scene).s(node).i(pool);
        for (int k = 0; k < 9; ++k)
            i(k < 6 ? 10 * k : 100);
        return *this;
    }
};
// Structs::Car tail: offsets 72..224, strings at 84/108/116/132/172.
Bytes carTail() {
    Writer w;
    for (std::uint32_t offset = 72; offset <= 224; offset += 4) {
        if (offset == 84 || offset == 108 || offset == 116 || offset == 132 || offset == 172)
            w.s("anim" + std::to_string(offset));
        else
            w.i(static_cast<std::int32_t>(offset == 176 ? 2 : offset * 3 + 1));
    }
    return w.out;
}
Bytes frames(const std::vector<Bytes> &records) {
    Writer file;
    file.i(static_cast<std::int32_t>(records.size()));
    for (const auto &r : records)
        file.i(static_cast<std::int32_t>(r.size())).raw(r);
    return file.out;
}
Bytes catalogue(const std::vector<Bytes> &records) { return frames(records); }

void syntheticFiles(Files &files, bool withNpc) {
    // metatypes.gmap: 0 Car (pooled), 1 npc (pool 255 with a scene), 2 player, 3 Item, 4 spawn.
    files.memory["metatypes.gmap"] = catalogue({
        Writer().basic(3, "Car", 0x200, 0, "car.bdae", "", 2).raw(carTail()).out,
        Writer().basic(5, "npc", 0x200, 0, "n.bdae", "npc-node", 0).i(1).i(2).i(3).i(4).i(5).i(6).i(70).i(8).i(9)
            .i(10).i(11).out,
        Writer().basic(0, "player", 0, 0).out,
        Writer().basic(15, "Item", 0, 0, "item.bdae", "", 1).i(0).i(0).i(3).i(0).i(0).out,
        Writer().basic(9, "spawn", 0, 0).i(1).i(2).i(7).i(8).i(11).i(0).out,
        // 5: the createWeapon(0) Weapon metatype (retail 50 "Fists").
        Writer().basic(4, "Fists", 3, 0).i(-1).i(25).i(12).i(-1).i(0).s("").b(false).b(false).i(150).i(-1).i(0).out,
    });
    files.memory["cityparts.array"] = Writer().i(2).s("./a.array").s("./b.array").out;
    files.memory["Highlights.array"] = Writer().i(0).out;
    files.memory["a.array"] = Writer().i(1).s("a_gameplay.gmap").s("./a.bdae").s("./a_low.bdae").i(50).s("").out;
    files.memory["b.array"] = Writer().i(4).s("b_gameplay.gmap").s("./b.bdae").s("").i(50).s("").out;
    std::vector<Bytes> a{
        Writer().basic(3, "Car_01", 0x246, 0, "car.bdae", "", 2).raw(carTail()).out, // bit1, selector 0
        Writer().basic(9, "spawn_a", 0, 0).i(0).i(1).i(4).i(16).i(0).out,
    };
    if (withNpc) // bit1, selector 1
        a.push_back(Writer().basic(5, "npc_01", 0x242, 1, "n.bdae", "npc-node").i(1).i(2).i(3).i(4).i(5).i(6).i(70)
                        .i(8).i(9).i(10).i(11).out);
    files.memory["a_gameplay.gmap"] = frames(a);
    files.memory["b_gameplay.gmap"] = frames({
        Writer().basic(15, "Item_01", 0, 0, "item.bdae", "", 1).i(0).i(0).i(3).i(0).i(0).out, // list 2, itemType 3
        Writer().basic(9, "spawn_b", 0, 0).i(2).i(0).i(5).i(6).out,
    });
}

void synthetic() {
    // ---- the complete driver over in-memory files, with an NPC
    Rig rig(nullptr);
    syntheticFiles(rig.files, true);
    const auto stop = rig.run();
    // NPC::init (step 10) reaches Character::setAnimation without a
    // bindAnimation binding: it selects through Character::s_timelineController
    // (retained by the Player's switchContext at step 9) and the load completes.
    require(stop.empty(), "Complete GSLoading run with an unbound NPC: " + stop);
    const auto &t = rig.trace.lines;
    const auto has = [&](const std::string &line) { return std::find(t.begin(), t.end(), line) != t.end(); };
    const auto index = [&](const std::string &line) {
        const auto found = std::find(t.begin(), t.end(), line);
        require(found != t.end(), "Missing trace line: " + line);
        return static_cast<std::size_t>(found - t.begin());
    };
    // Percent text precedes each load and accumulates LoadingPercents (step 3 x4).
    require(has("call 0 MenuManager::setText 8 '0%'") && has("call 1 MenuManager::setText 8 '1%'") &&
                has("call 2 MenuManager::setText 8 '2%'") && has("call 3 MenuManager::setText 8 '4%'"),
            "Loading percent text");
    // Step 3: both visuals (pass 0), then both LoadSpawnPoints (pass 1): 4 calls.
    const auto v0 = index("call 3 GS3DStuff::loadCityVisual " + hex("a_gameplay.gmap") + " " + hex("./a.bdae"));
    const auto v1 = index("call 3 GS3DStuff::loadCityVisual " + hex("b_gameplay.gmap") + " " + hex("./b.bdae"));
    const auto s0 = index("create 0 SpawnPoint tag=9");
    require(v0 < v1 && v1 < s0 && has("update 7 step=4 percent=20"), "Step 3 pass order and count");
    require(rig.creators.spawnNames == std::vector<std::string>{"spawn_a", "spawn_b"}, "LoadSpawnPoints over parts");
    require(rig.loader.world().flags == 5 && rig.loader.world().unknown8 == 1, "World flags OR and unknown8");
    // Step 5 Load: SpawnPoints skipped, Vehicle/NPC/Item canonical.
    auto &gom = *rig.loader.manager();
    auto *car = dynamic_cast<RetailVehicle *>(rig.registry.byOrdinal[2]);
    auto *npc = dynamic_cast<RetailNpc *>(rig.registry.byOrdinal[3]);
    auto *syntheticItem = dynamic_cast<RetailItem *>(rig.registry.byOrdinal[4]);
    require(car && npc && syntheticItem && syntheticItem->itemType() == 3 && !syntheticItem->name(),
            "Canonical Vehicle, NPC and Item (Item::Load deletes its name)");
    require(car->cachedMetatype() == 0 && npc->cachedMetatype() == 1, "LevelObject::Load metatype lookups");
    // OG-157: the native Load tail (loadExplosion, CarSounds Init of type 176 = 2
    // V6Turbo with maximum speed word 160 = 481) and setupSceneNode.
    require(has("ext 2 constructAnimator " + hex("./anim_car_explode.bdae") + " default") &&
                has("ext 2 getTimelineCtrl anim:" + hex("./anim_car_explode.bdae")) && car->explosionTimelineObject() &&
                car->carSoundsObject() && car->carSoundsObject()->maximum() == 5000 &&
                car->carSoundsObject()->startupId() == 188 && car->soundFeed().soundMaximumSpeed == 481.f &&
                car->soundFeed().soundRpmRange == 4000,
            "Vehicle::Load pooled tail (loadExplosion; InitV6TurboSounds; maximum speed from offset 160)");
    require(has("setup Vehicle 2 pool=0 count=19") && has("ext 2 SetColor scene ff666666 3") &&
                has("ext 2 constructAnimator " + hex("anim132") + " default") &&
                has("ext 2 addAnimator scene anim:" + hex("anim172")) &&
                has("ext 2 getTexture " + hex("./car_texture_damage.tga")) &&
                has("ext 2 SetMaterialFlag uid:" + hex("shadow-node") + " 4 1"),
            "Vehicle::WarmUp manages its pool (19): the native Vehicle::setupSceneNode");
    require(has("ext 3 getSceneNodeFromUID scene " + hex("l_h_weapon-node")) &&
                has("ext 3 SetColor scene ff3f3f3f 3") &&
                has("ext 3 constructAnimator " + hex("./anim_ingame.bdae") + " default") &&
                has("ext 3 getTimelineCtrl anim:" + hex("./anim_ingame.bdae")) && npc->hasAnimationBinding() &&
                npc->leftHandNode() && npc->rightHandNode(),
            "NPC::Load pool-255 tail: bindAnimation (the first, so it retains the timeline), hands, SetColor");
    require(npc->getMaxHealth() == 70 && npc->getHealth() == 70, "NPC::Load health from word 96");
    require(gom.lists().first(0) == car && gom.lists().first(1) == npc &&
                gom.lists().first(2) == rig.registry.byOrdinal[4],
            "Load placement by flags bit1 and selector");
    require(has("call 5 _ZN10SpawnPoint23CreateAllSpawnInstancesEv") && rig.physics.initialised() &&
                rig.physics.world().GetBodyCount() == 3 && rig.host.player,
            "Step 5 spawn instances; step 6 InitWorld ground body; step 9 the Player's body");
    require(rig.loader.playerMetatype() == 254 && has("call 9 _ZN10PlayerTestC2EP7b2World") &&
                gom.lists().typeCount(8) == 1,
            "Step 9 AddGameObjectOfType(s_type[PlayerTest byte 40])");
    require(rig.loader.cityParts().empty() && rejected([&] {
                std::int32_t p = 0;
                rig.loader.load(3, p);
            }),
            "Step 5 deletes s_cityParts");
    // Step 10: list 0 (pooled Vehicle: CleanNode(NULL)) precedes list 1 (NPC init).
    require(index("call 10 GS3DStuff::CleanNode null") < index("weapon 0"), "Step 10 list order");
    // NPC::init over the (pool-255, Load-tail bound) NPC: SetWeapon (Fists:
    // createWeapon's and SetWeapon's AddGameObjectOfType(4)), then
    // setAnimation(getSpecificAnimation(165), 1, true) committed into the NPC's
    // own clock with the s_timelineController interval.
    {
        const auto &k = npc->movementState().animation;
        const auto idle = npc->getSpecificAnimation(165);
        require(npc->hasAnimationBinding() && rig.animation->sharedTimeline() && idle >= 0 && k.animation == idle &&
                    k.startMs == idle * 1000 && k.endMs == idle * 1000 + 100 + idle && k.loop && !k.rootMotion &&
                    k.cursor == 0.f && k.rate == 1.f && npc->getWeapon() && gom.lists().typeCount(4) == 2,
                "Step 10 NPC::init selects through Character::s_timelineController");
    }
    // With a NULL s_timelineController (OG-157: the NPC's own Load-tail
    // bindAnimation retained it at step 5; Character::cleanTimelineController
    // clears it) the accepted change is the original NULL dereference
    // (checked), while the clear path (setAnimation(-1)) never reads it.
    {
        Rig early(nullptr);
        syntheticFiles(early.files, true);
        std::int32_t s = 0, p = 0;
        while (s < 9)
            s = early.load(s, p);
        auto *unbound = dynamic_cast<RetailNpc *>(early.registry.byOrdinal[3]);
        require(unbound && early.animation->sharedTimeline(), "The step-5 bindAnimation retained the first timeline");
        early.animation->clearSharedTimeline();
        require(unbound && !early.animation->sharedTimeline() &&
                    !unbound->setAnimation(-1, 1.f, false, false, false) &&
                    unbound->movementState().animation.animation == -1,
                "Clear selection needs no timeline controller");
        bool nullController = false;
        try {
            unbound->init();
        } catch (const std::exception &error) {
            nullController = std::string(error.what()).find("s_timelineController") != std::string::npos;
        }
        require(nullController && unbound->movementState().animation.animation == -1,
                "NPC::init before any bindAnimation is the original NULL s_timelineController dereference");
    }
    require(rejected([&] {
                std::int32_t p = 0;
                rig.loader.load(14, p);
            }),
            "Step outside 0..13");

    // ---- without an NPC the driver completes: steps 10..13, then 14 -> 17.
    {
        Rig full(nullptr);
        syntheticFiles(full.files, false);
        require(full.run().empty(), "Complete GSLoading run without NPCs");
        const auto &u = full.trace.lines;
        const auto at = [&](const std::string &line) { return std::find(u.begin(), u.end(), line) != u.end(); };
        require(at("done updates=20 step=17 percent=45") && full.loader.gameLoaded(),
                "GSLoading: 17 load calls (step 3 four times), 3 counter updates, switch at 17, 45%");
        require(at("call 10 MiniMap::registerForMapTracking 3 0") && at("call 13 _ZN15CControlManager6unlockEv") &&
                    at("call 13 _ZN12SoundManager11setPlaylistEi"),
                "Steps 10 and 13 branches");
        require(full.loader.lastTime() == 123456, "Step 1 GS3DStuff::lastTime");
    }
    // ---- SpawnGameObject: Add to its own selector, name deleted.
    {
        Rig spawn(nullptr);
        syntheticFiles(spawn.files, true);
        std::int32_t percent = 0;
        spawn.load(2, percent);
        auto &manager = *spawn.loader.manager();
        auto &item = manager.spawnGameObject(3);
        require(item.linked() && manager.lists().first(0) == &item && item.name() == nullptr &&
                    item.cachedMetatype() == 3,
                "SpawnGameObject: wrapper, Add(selector), name cleared");
        auto &vehicle = manager.spawnGameObject(0);
        require(dynamic_cast<RetailVehicle *>(&vehicle) && vehicle.linked() && !vehicle.name() &&
                    item.next() == &vehicle,
                "SpawnGameObject of a canonical Vehicle metatype");
        require(rejected([&] { manager.spawnGameObject(4); }) && spawn.creators.spawnNames.size() == 1,
                "SpawnGameObject of a SpawnPoint payload rejects after its side effect");
        require(rejected([&] {
                    std::int32_t p = 0;
                    spawn.loader.load(2, p);
                }),
                "GameObjectManager::Setup twice rejects");
    }
    // ---- InitWorld: a body before InitWorld rejects (original NULL s_world).
    {
        RetailPhysicAttributesWorld early;
        b2BodyDef def;
        early.world().CreateBody(&def);
        b2ContactListener l;
        b2ContactFilter f;
        require(rejected([&] { early.initWorld(l, f); }), "Body before InitWorld");
        RetailPhysicAttributesWorld ok;
        ok.initWorld(l, f);
        require(ok.initialised() && ok.world().GetBodyCount() == 2 && rejected([&] { ok.initWorld(l, f); }),
                "InitWorld once");
    }
    // ---- OG-156 creators over the completed synthetic world (no level file holds these kinds).
    {
        auto &world = rig.loader.manager()->world();
        const auto record = [](std::int32_t type, const std::string &name) {
            CityGameObjectBasic b{};
            b.objectType = type;
            b.name = name;
            b.objectFields = {0, 2, 0, -1};
            b.position = {10.f, 20.f, 30.f};
            b.rotation = {0.f, 0.f, 90.f};
            b.scale = {1.f, 1.f, 1.f};
            return b;
        };
        // Transformation: Transformation::Load's ids; GetRight / GetFront rotate (-1,0,0) / (0,-1,0).
        RetailMarkerRecord marker{record(10, "player"), 12, 34};
        auto transformation = rig.creators.createTransformation(world, marker);
        auto &t = dynamic_cast<RetailTransformation &>(*transformation);
        const auto q = t.getRotation();
        require(t.getPosition() == RetailActorHeadingPoint{10.f, 20.f, 30.f} && t.materialID() == 12 &&
                    t.triangleID() == 34 && t.getRight() == retailVehicleRotate(q, {-1.f, 0.f, 0.f}) &&
                    t.getFront() == retailVehicleRotate(q, {0.f, -1.f, 0.f}),
                "createTransformation: Transformation::Load, GetRight / GetFront");
        // SceneCamera: LevelObject::Load on the Transformation base, then the Camera part.
        RetailSceneCameraRecord cameraRecord{record(7, "player"), true, 1.f, 2.f, 3.f, {100, -200, 300}};
        auto camera = rig.creators.createSceneCamera(world, cameraRecord);
        auto &c = dynamic_cast<RetailSceneCameraObject &>(*camera);
        require(static_cast<RetailLevelObject *>(&c) == camera.get() && !c.materialID() && !c.triangleID() &&
                    c.sceneCamera().position == RetailCameraVector{10.f, 20.f, 30.f} &&
                    c.sceneCamera().lookAt == RetailCameraVector{100.f, -200.f, 300.f} &&
                    c.unknown112() == std::array<float, 3>{0.f, 0.f, 0.f},
                "createSceneCamera: the +28 base, SceneCamera::Load position and look-at");
        // Rocket: Rocket(int) loadExplosion; Load without a Player owner is the NULL +60 dereference.
        RetailRocketRecord rocketRecord{record(12, "player"), {1, 2, 3, 4, 5, 6}};
        const auto explosions = rig.explosionHost.loads;
        // (new PhysicAttributes precedes the owner's getWeapon, as in the original.)
        require(rejected([&] { rig.creators.createRocket(world, rocketRecord); }) &&
                    rig.explosionHost.loads == explosions + 1 && rig.rocketHost.physicAttributes == 1,
                "createRocket without a Player rejects after Rocket(int) and new PhysicAttributes");
        // With the NPC (Fists, getWeaponType 0) as owner: the weapon is dropped (type != 7).
        auto *npc = dynamic_cast<RetailNpc *>(rig.registry.byOrdinal[3]);
        rig.rocketHost.owner = npc;
        auto rocket = rig.creators.createRocket(world, rocketRecord);
        auto &r = dynamic_cast<RetailRocketObject &>(*rocket);
        const auto &v = r.rocket().record();
        require(r.owner() == npc && !r.weapon() && !r.name() && r.physics() && rig.rocketHost.physicAttributes == 2 &&
                    v.explosionScale == 1 && v.damage == 2 && v.radius == 3 && v.bodyRadius == 4 &&
                    v.launchDuration == 5 && v.speed == 6 && !r.rocket().launched(),
                "createRocket: Rocket::Load value copy, PhysicAttributes, non-projectile weapon dropped");
        // OG-665: Rocket::launch 0x330015 fails after +93 is set and before GameObjectManager::Add, so the Rocket is in
        // no list and may outlive its owner. ~Rocket then calls onRocketLaunched on a live owner only.
        {
            auto &gom = *rig.loader.manager();
            auto modelled = rocketRecord;
            modelled.basic.model = "item.bdae"; // launch reads the scene's position before it sets +93
            const auto launchedRocket = [&](RetailCharacter &character) {
                rig.rocketHost.owner = &character;
                auto object = rig.creators.createRocket(world, modelled);
                auto &made = dynamic_cast<RetailRocketObject &>(*object);
                rig.rocketHost.launching = true;
                require(rejected([&] { made.launch({1, 0, 0}); }) && made.rocket().launched(),
                        "OG-665: the launch fails with +93 set");
                rig.rocketHost.launching = false;
                return object;
            };
            auto *shooter = dynamic_cast<RetailNpc *>(&gom.createGameObjectFromMetatype(npc->cachedMetatype()));
            require(shooter != nullptr, "OG-665: a second NPC");
            shooter->setWeapon(0); // Rocket::Load reads the owner's weapon
            auto first = launchedRocket(*shooter);
            first.reset();
            require(rig.rocketHost.launched == std::vector<RetailCharacter *>{shooter},
                    "OG-665: ~Rocket reaches Character::onRocketLaunched of its live owner");
            rig.rocketHost.launched.clear();
            auto second = launchedRocket(*shooter);
            auto &orphan = dynamic_cast<RetailRocketObject &>(*second);
            gom.preflightDestroy(*shooter);
            rig.trace.teardown = true; // ~NPC reaches its host
            gom.destroy(*shooter);
            rig.trace.teardown = false;
            require(orphan.owner() == nullptr, "OG-665: a destroyed owner is not handed out");
            rig.rocketHost.launching = true;
            std::string error;
            try {
                orphan.launch({1, 0, 0});
            } catch (const std::exception &e) {
                error = e.what();
            }
            rig.rocketHost.launching = false;
            require(error == "Rocket owner (+60) was destroyed (original dangling pointer).",
                    "OG-665: a call on the destroyed owner is refused: " + error);
            second.reset();
            require(rig.rocketHost.launched.empty(), "OG-665: ~Rocket does not touch the destroyed owner");
            rig.rocketHost.owner = npc;
        }
        // Weapon: retailCreateWeaponObject (Weapon::Load deletes the name).
        RetailWeaponRecord weaponRecord;
        weaponRecord.basic = record(4, "Fists");
        weaponRecord.weaponType = 0;
        weaponRecord.clipSize = 25;
        auto weapon = rig.creators.createWeapon(world, weaponRecord);
        auto *w = dynamic_cast<RetailWeaponObject *>(weapon.get());
        require(w && !w->name() && w->state().weapon().weaponType() == 0 && w->state().weapon().clipSize() == 25,
                "createWeapon: retailCreateWeaponObject");
        // SpawnPoint: the bound system keeps every Load (the two synthetic points).
        require(rig.spawnPoints && rig.creators.spawnPoints() == rig.spawnPoints.get() &&
                    rig.spawnPoints->pointCount() == 2 && rig.spawnPoints->spawnPointList().size() == 2,
                "createSpawnPoint forwards to the bound RetailSpawnPointSystem");
        RetailSpawnPointSystem other(*rig.loader.manager(), rig.spawnHost, rig.randomizer, rig.navigation);
        require(rejected([&] { rig.creators.bindSpawnPoints(other); }), "One RetailSpawnPointSystem per creator");
    }
    {
        Rig unbound(nullptr);
        syntheticFiles(unbound.files, false);
        std::int32_t p = 0;
        unbound.loader.load(0, p);
        unbound.loader.load(1, p);
        unbound.loader.load(2, p); // the manager exists, the owners are not bound
        RetailSpawnPointRecord point;
        point.basic.name = "spawn";
        require(rejected([&] { unbound.creators.createSpawnPoint(unbound.loader.manager()->world(), point); }) &&
                    rejected([&] {
                        unbound.creators.createWeapon(unbound.loader.manager()->world(), RetailWeaponRecord{});
                    }),
                "SpawnPoint / Weapon creators before their binding reject");
    }
    // ---- loadCityDesc domains.
    require(rejected([] { readRetailCityDesc(Writer().i(-1).out); }), "Negative city part count");
    require(readRetailCityDesc(Writer().i(1).s("./x.array").i(0).out) == std::vector<std::string>{"./x.array"},
            "loadCityDesc ignores trailing bytes");
    // ---- OG-159: the step-11 resource loaders and the step-12 fog over synthetic data.
    {
        Trace trace;
        Files files(trace, nullptr);
        files.memory["Highlights.array"] = Writer().i(2).s("./a.bdae").s("./b.bdae").i(3).i(7).i(-1).i(9).i(99).out;
        RetailActorGraph graph;
        Timer timer{trace};
        RetailScenePoolManager pools{graph, timer};
        Factory factory{trace};
        RetailLevelObjectHighlights highlights;
        retailLoadHighlights(files, "./Highlights.array", pools, factory, highlights);
        require(highlights.loaded && highlights.pools == std::vector<std::int32_t>{0, 1} &&
                    highlights.icons == std::vector<std::int32_t>{7, -1, 9} && pools.pool(0).minimum() == 6,
                "LevelObject::loadHighlights: pools of minimum 6, icons, trailing bytes unread");
        files.memory["Bad.array"] = Writer().i(-1).out;
        require(rejected([&] { retailLoadHighlights(files, "./Bad.array", pools, factory, highlights); }),
                "Negative highlight count (the original new[] of it)");
        RetailCharacterGlobals character;
        RetailCharacterCombatGlobals combat;
        character.bloodOn = false;
        retailLoadBloodObjects("./p.bdae", "./s.bdae", pools, factory, character, combat);
        require(character.bloodPuddlePool == -1 && combat.bloodSplashPool == -1 && pools.poolCount() == 2,
                "Character::loadBloodObjects does nothing while b_isBloodOn is false");
        character.bloodOn = true;
        retailLoadBloodObjects("./p.bdae", "./s.bdae", pools, factory, character, combat);
        require(character.bloodPuddlePool == 2 && combat.bloodSplashPool == 3 && pools.pool(3).minimum() == 8,
                "Character::loadBloodObjects: two pools of minimum 8");
#ifdef RETAIL_WORLD_LOAD_SESSION
        const auto fog = retailSessionFog(250);
        require(fog.color == 0xffffdaa0u && fog.fogType == 1 && fog.start == -12750.f && fog.end == 10250.f &&
                    wordOf(fog.density) == 0x3727c5acu && !fog.pixelFog && !fog.rangeFog,
                "GS3DStuff::load step 12 fog arguments");
#endif
    }
    std::cout << "Synthetic world-load checks passed\n";
}

// ------------------------------------------------------------------ retail comparison
#ifdef RETAIL_WORLD_LOAD_SESSION
// OG-240: the session's WantedLevelManager host is the K32 RetailWorldWantedHost (the boundary's
// wanted world), not a second implementation: a call through either one changes the one state
// (the session's EventManager and wanted receiver, the CHudManager WantedMeter, the
// AchievementManager) and is seen through the other.
void sessionWantedIsK32(SessionParts &p) {
    RetailWantedHost &viaSession = p.session.wantedHost();
    RetailWantedHost &k32 = p.wantedHost;
    require(&viaSession == &k32 && &p.boundary.wantedWorld() == &k32,
            "OG-240: the session's WantedLevelManager host is not the boundary's K32 host");
    struct Listener final : RetailEventReceiver {
        std::vector<std::int32_t> ids;
        void onEvent(const RetailEvent &event, RetailEventManager &) override { ids.push_back(event.eventId()); }
    } listener;
    auto &events = p.session.events();
    const auto attached = [&](std::int32_t id, RetailEventReceiver *r) {
        events.refresh();
        for (std::int32_t g = 0; g < events.groupCount(); ++g)
            if (events.groupEventId(g) == id)
                for (auto *x : events.receivers(g))
                    if (x == r)
                        return true;
        return false;
    };
    // EvWantedLevelChanged (23) raised through the session reaches a listener the K32 host's
    // EventManager delivers to, and EvWantedEscaped (24) raised through K32 reaches the same one.
    events.attach(23, &listener);
    events.attach(24, &listener);
    viaSession.raise(23);
    k32.raise(24);
    require(listener.ids == std::vector<std::int32_t>{23, 24},
            "OG-240: a raise through the session or K32 host is not delivered by the session's EventManager");
    // attach through one host, detach through the other: the session's wanted receiver.
    require(!attached(25, &p.session.wantedReceiver()), "OG-240: event 25 already attached");
    viaSession.attach(25);
    require(attached(25, &p.session.wantedReceiver()), "OG-240: the session's attach is not on its EventManager");
    k32.detach(25);
    require(!attached(25, &p.session.wantedReceiver()), "OG-240: K32's detach did not undo the session's attach");
    events.detach(23, &listener);
    events.detach(24, &listener);
    events.refresh();
    // The WantedMeter (+76 / +80) and the cinematic / +0x4e answers are one state.
    const auto level = p.hud.wanted.wantedLevel;
    viaSession.meterSetWantedLevel(4);
    require(p.hud.wanted.wantedLevel == 4, "OG-240: the session's meterSetWantedLevel is not K32's WantedMeter");
    k32.meterSetTimer(7);
    viaSession.meterResetTimer();
    require(p.hud.wanted.timer == 0, "OG-240: the session's meterResetTimer is not K32's WantedMeter");
    k32.meterSetWantedLevel(level);
    require(viaSession.inCinematic() == p.session.inCinematic() && k32.inCinematic() == p.session.inCinematic() &&
                viaSession.scriptTutorialsArmed() && k32.scriptTutorialsArmed(),
            "OG-240: isInCinematic / ScriptManager +0x4e differ between the session and K32");
    // OG-254: ScriptManager +0x4e is one byte read through the K32 session view (production: the K29 host's).
    p.wantedSession.tutorials = false;
    require(!viaSession.scriptTutorialsArmed() && !k32.scriptTutorialsArmed(),
            "OG-254: K32 scriptTutorialsArmed does not read the ScriptManager +0x4e owner");
    p.wantedSession.tutorials = true;
    // OG-254: RetailSessionHost::updateWantedLevel is WantedLevelManager::update 0x342fc9 on the session's manager
    // over K32: an elapsed escape timer sets the WantedMeter timer (+80) to 1.
    auto &manager = p.session.wantedInstance();
    const auto saved = manager;
    manager.copCount = 0;
    manager.startEscape = false;
    manager.escaping = true;
    manager.escapeElapsedMs = manager.escapeDelayMs;
    p.hud.wanted.timer = 0;
    p.session.updateWantedLevel(33.0);
    require(!manager.escaping && manager.blinking && p.hud.wanted.timer == 1,
            "OG-254: RetailSessionHost::updateWantedLevel does not run WantedLevelManager::update over K32");
    manager = saved;
    p.hud.wanted.timer = 0;
    std::cout << "OG-240: the session's WantedLevelManager host is the K32 host (one state)\n";
}
#endif

Lines nativeTrace(const std::filesystem::path &directory, std::string &stop) {
    ResourceFileSystem disk(directory);
#ifdef RETAIL_WORLD_LOAD_SESSION
    Rig rig(&disk, true); // OG-159: steps 7, 8 and 11..13 on RetailSessionHost
#else
    Rig rig(&disk);
#endif
    // Configured exactly as og136_world.py: PlayerTest (254, s_type 8), Item+88 = 3.
    stop = rig.run();
#ifdef RETAIL_WORLD_LOAD_SESSION
    // OG-168: step 0 registered Application::s_materialRenderer once, as the sky box's type 28.
    require(rig.parts->materialRenderers.getMaterialRendererCount() == 29 &&
                rig.parts->materialRenderers.getMaterialRenderer(retailSkyBoxMaterialType) ==
                    rig.parts->applicationMaterialRenderer.get(),
            "GS3DStuff::load stage 0 did not register the custom renderer as material type 28");
    sessionWantedIsK32(*rig.parts);
#endif
    return rig.trace.lines;
}

// Original callees that are ported natively, so no host call stands for them.
bool ported(const std::string &line) {
    for (const char *name : {" _ZN16SceneNodeManager11getInstanceEv", " _ZN16SceneNodeManager5setupEv",
                             " _ZN9GSLoading13setGameLoadedEb", " _ZN16PhysicAttributes9InitWorldEv"})
        if (line.size() > std::strlen(name) && line.compare(line.size() - std::strlen(name), std::strlen(name), name) == 0)
            return true;
    return false;
}

// Landmarks of steps 11..13 and the GSLoading switch (data independent).
Lines tailLandmarks(const Lines &lines) {
    Lines out;
    for (const auto &line : lines) {
        const bool late = line.rfind("call 11 ", 0) == 0 || line.rfind("call 12 ", 0) == 0 ||
                          line.rfind("call 13 ", 0) == 0 ||
                          line == "call - _ZN12StateMachine11switchStateI9GS3DStuffEEPT_v";
        if (late && line.find("MenuManager::setText") == std::string::npos && !ported(line))
            out.push_back(line);
    }
    return out;
}

struct Digest {
    std::size_t fullLines;
    std::uint64_t full;
    std::size_t tailLines;
    std::uint64_t tail;
};
#ifdef RETAIL_WORLD_LOAD_SESSION
#include "retail_session_original.inc"
#else
#include "retail_world_load_original.inc"
#endif

// Projection of the original trace to what the native boundary observes. Each
// rule is documented in WORLD_LOAD.md ("Comparison projection").
// The GS3DStuff::load prologue (Application::GetInstance, getVideoDriver,
// getSceneManager) follows each percent text: the loader's borrowed owners.
Lines withoutPrologue(const Lines &original) {
    Lines out;
    int prologue = 0;
    for (const auto &line : original) {
        if (line.rfind("call ", 0) == 0 && line.find(" MenuManager::setText 8 ") != std::string::npos)
            prologue = 3;
        else if (line.rfind("call ", 0) == 0 && prologue > 0) {
            --prologue;
            continue;
        }
        out.push_back(line);
    }
    return out;
}

Lines project(const Lines &original, const std::map<int, std::string> &kinds) {
    Lines out;
    bool inLoad = false;
    int prologue = 0;
    for (const auto &line : original) {
        if (line.rfind("update ", 0) == 0) {
            prologue = 0;
            inLoad = false;
        }
        if (line.rfind("call ", 0) == 0 && line.find(" MenuManager::setText 8 ") != std::string::npos)
            inLoad = true, prologue = 3;
        else if (line.rfind("call ", 0) == 0 && prologue > 0) {
            // GS3DStuff::load prologue: Application::GetInstance, getVideoDriver,
            // getSceneManager (the loader's borrowed owners).
            --prologue;
            continue;
        }
        (void)inLoad;
        if (line.rfind("call ", 0) == 0 && ported(line))
            continue;
        // OG-145: NPC::init runs for real on both sides. Its entry marker has
        // no native host call; its WeaponManager::createWeapon(0) endpoint is
        // the native NpcHost::createWeapon(0) line.
        if (line.rfind("init ", 0) == 0)
            continue;
        static const std::string createWeapon = " _ZN13WeaponManager12createWeaponEi";
        if (line.rfind("ext ", 0) == 0 && line.size() > createWeapon.size() &&
            line.compare(line.size() - createWeapon.size(), createWeapon.size(), createWeapon) == 0) {
            out.push_back("weapon 0");
            continue;
        }
        if (line.rfind("ext ", 0) == 0) {
            // OG-157: IReferenceCounted::drop and the root's addChild inside the
            // setups are compared as state (animator references, shadow parent).
            const auto name = line.substr(line.find(' ', 4) + 1);
            if (name.rfind("drop ", 0) == 0 || name.rfind("addChild root ", 0) == 0)
                continue;
        }
        if (line.rfind("params ", 0) == 0 && line.find(" NPC ") != std::string::npos) {
            // NPC word 0: the original AnimationInfo animator; native holds the
            // pooled AnimationInfo binding (RetailNpcPooledAnimation).
            std::istringstream in(line);
            std::vector<std::string> w{std::istream_iterator<std::string>(in), {}};
            if (w.size() > 4 && w[4].rfind("anim:", 0) == 0)
                w[4] = "info";
            std::string joined;
            for (const auto &t : w)
                joined += (joined.empty() ? "" : " ") + t;
            out.push_back(joined);
            continue;
        }
        if (line.rfind("add ", 0) == 0 || line.rfind("base-", 0) == 0 || line.rfind("pool ", 0) == 0 ||
            line.rfind("rec ", 0) == 0 || line.rfind("manage ", 0) == 0 || line.rfind("deep ", 0) == 0)
            continue;
        // OG-155: Shop::Load's MiniMap::registerForMapTracking endpoint is compared through the
        // native RetailMiniMap registry (the after-load `minimap` line).
        if (line.rfind("ext ", 0) == 0 && line.find(" MiniMap::registerForMapTracking ") != std::string::npos)
            continue;
        if (line.rfind("ext ", 0) == 0) {
            // Inside the real Vehicle/NPC ctor and Load: callees ported natively
            // (Character / Vehicle virtuals, soft-float helpers) and owner lookups
            // (singletons, CCarFactory) have no host call.
            const auto name = line.substr(line.find(' ', 4) + 1);
            // OG-158: inside the real PlayerTest ctor, the Box2D body construction (ported natively:
            // its result is the `player` line) and the device getters are not host calls.
            if (line.rfind("ext player ", 0) == 0 &&
                (name.rfind("_ZN7b2World", 0) == 0 || name.rfind("_ZN6b2Body", 0) == 0 ||
                 name.rfind("_ZN11b2CircleDef", 0) == 0 || name.rfind("device.vt+", 0) == 0))
                continue;
            if (name.rfind("_ZN9Character", 0) == 0 || name.rfind("_ZN7Vehicle12setSpawnType", 0) == 0 ||
                name.rfind("_ZN7Vehicle11SetPosition", 0) == 0 || name.find("@plt") != std::string::npos ||
                name.rfind("_ZN11CCarFactory11getInstance", 0) == 0 ||
                name.rfind("_ZN11Application11GetInstance", 0) == 0 ||
                name.rfind("_ZN16SceneNodeManager11getInstance", 0) == 0)
                continue;
        }
        if (line.rfind("warm ", 0) == 0) {
            const int n = std::stoi(line.substr(5));
            const auto found = kinds.find(n);
            if (found != kinds.end() && (found->second == "Vehicle" || found->second == "NPC"))
                continue; // Canonical WarmUp is observed through its pool setup calls.
        }
        if (line.rfind("resstream s:", 0) == 0) {
            // ResStream names: the native file system receives them without "./".
            const auto space = line.find(' ', 12);
            const auto hexName = line.substr(12, space - 12);
            std::string name;
            for (std::size_t i = 0; i + 1 < hexName.size(); i += 2)
                name += static_cast<char>(std::stoi(hexName.substr(i, 2), nullptr, 16));
            out.push_back("resstream " + hex(stripDot(name)) + line.substr(space));
            continue;
        }
        if (line.rfind("skyvertex 44 ", 0) == 0 || line.rfind("skyvertex 45 ", 0) == 0) {
            // OG-159: the sky ctor writes vertices 0..43 only; the S3DVertex default ctor leaves
            // the SColor of 44 and 45 uninitialized (the oracle's operator new fill), so that word
            // is not compared (native zero is not claimed).
            std::vector<std::string> w;
            std::stringstream in(line.substr(13));
            for (std::string t; std::getline(in, t, ',');)
                w.push_back(t);
            w.at(6) = "-";
            std::string joined = line.substr(0, 13);
            for (std::size_t k = 0; k < w.size(); ++k)
                joined += (k ? "," : "") + w[k];
            out.push_back(joined);
            continue;
        }
        if (line.rfind("world ", 0) == 0) {
            // World words +0 (vtable, not constructed by the harness) and +4 dropped.
            std::istringstream in(line.substr(6));
            std::vector<std::string> w{std::istream_iterator<std::string>(in), {}};
            out.push_back("world " + w[2] + " " + w[3] + " " + w[4]);
            continue;
        }
        out.push_back(line);
    }
    return out;
}

std::uint64_t fnv(const Lines &lines) {
    std::uint64_t h = 1469598103934665603ull;
    for (const auto &line : lines) {
        for (unsigned char c : line) {
            h ^= c;
            h *= 1099511628211ull;
        }
        h ^= '\n';
        h *= 1099511628211ull;
    }
    return h;
}

void retail(const std::filesystem::path &directory, const std::filesystem::path *tracePath) {
    std::string stop;
    const auto traced = nativeTrace(directory, stop);
    Lines actual;
    std::size_t nativeReads = 0;
    for (const auto &line : traced) {
        if (line.rfind("nativeread ", 0) == 0) {
            ++nativeReads;
            continue;
        }
        actual.push_back(line);
    }
#ifdef RETAIL_WORLD_LOAD_SESSION
    require(nativeReads == 1, "The session's one native-only ScriptChapterStartup.array read");
#else
    require(nativeReads == 0, "No native-only read without the session");
#endif
    // OG-145: the native driver runs every step 0..13 over the retail data,
    // including NPC::init on every loaded NPC, and switches state.
    require(stop.empty() && !actual.empty() && actual.back() == "done updates=34 step=17 percent=101",
            "Native retail world load completes GSLoading (34 updates, 101 percent): " + stop);
#ifdef RETAIL_WORLD_LOAD_SESSION
    // OG-159: the session's steps 11..13 follow the retail state (the real isLocked and
    // getPlaylist), so their landmarks are the retail run's own.
    const auto tail = tailLandmarks(actual);
#else
    // Steps 11..13 and the GSLoading tail of the complete synthetic run (data independent).
    Rig full(nullptr);
    syntheticFiles(full.files, false);
    require(full.run().empty(), "Synthetic complete run");
    const auto tail = tailLandmarks(full.trace.lines);
    require(tail == tailLandmarks(actual), "Retail and synthetic step 11..13 landmarks agree");
#endif
    std::size_t npcInits = 0;
    for (const auto &line : actual)
        npcInits += line == "weapon 0";
    if (tracePath) {
        std::ifstream input(*tracePath);
        require(bool(input), "Original trace input");
        Lines original;
        for (std::string line; std::getline(input, line);)
            if (!line.empty())
                original.push_back(line);
        std::map<int, std::string> kinds;
        std::size_t creates = 0, canonical = 0, kindObjects = 0, kindStates = 0, adds = 0, landmarks = 0, inits = 0,
                    states = 0, setups = 0, sounds = 0, params = 0;
        for (const auto &line : original) {
            if (line.rfind("create ", 0) == 0) {
                std::istringstream in(line.substr(7));
                int n;
                std::string kind;
                in >> n >> kind;
                kinds[n] = kind;
                ++creates;
                canonical += kind == "Vehicle" || kind == "NPC";
                kindObjects += kind == "Item" || kind == "Checkpoint" || kind == "Shop" || kind == "Path";
            }
            adds += line.rfind("add ", 0) == 0;
            landmarks += line.rfind("call ", 0) == 0;
            inits += line.rfind("init ", 0) == 0;
            states += line.rfind("npc ", 0) == 0;
            kindStates += line.rfind("kind ", 0) == 0;
            setups += line.rfind("setup Vehicle ", 0) == 0 || line.rfind("setup NPC ", 0) == 0;
            // (OG-159's step-13 SoundManager table line is `sound count=...`.)
            sounds += line.rfind("sound ", 0) == 0 && line.rfind("sound count=", 0) != 0;
            params += line.rfind("params ", 0) == 0;
        }
        const auto expected = project(original, kinds);
        for (std::size_t i = 0; i < std::min(expected.size(), actual.size()); ++i)
            if (expected[i] != actual[i])
                throw std::runtime_error("Trace line " + std::to_string(i) + " differs:\n original: " + expected[i] +
                                         "\n native:   " + actual[i]);
        require(expected.size() == actual.size(), "Trace lengths differ: original " + std::to_string(expected.size()) +
                                                      " native " + std::to_string(actual.size()));
        require(inits == npcInits && states == inits, "Every original NPC::init has its native counterpart");
        // OG-157: every original setupSceneNode has its parameter words; every
        // original Vehicle::Load its CarSounds state.
        require(setups == params && sounds == 21, "Every original pool setup and Vehicle::Load tail is compared");
        // kindStates counts every `kind` line: the 546 OG-155 kinds plus the OG-156 Transformation
        // and SceneCamera lines.
        std::map<std::string, std::size_t> created;
        std::size_t axes = 0, spawns = 0;
        for (const auto &[n, kind] : kinds)
            ++created[kind];
        for (const auto &line : original) {
            axes += line.rfind("axes ", 0) == 0;
            spawns += line.rfind("spawn ", 0) == 0;
        }
        const auto transforms = created["Transformation"], cameras = created["SceneCamera"];
        require(kindObjects == 546 && kindStates == kindObjects + transforms + cameras,
                "Every original Item/Checkpoint/Shop/Path (92 + 359 + 11 + 84), Transformation and SceneCamera "
                "has its state line");
        require(transforms == 1529 && cameras == 950 && created["SpawnPoint"] == 3133 && created["Rocket"] == 0 &&
                    created["Weapon"] == 0,
                "Retail creations: 1,529 Transformations, 950 SceneCameras, 3,133 SpawnPoints, no Rocket or Weapon");
        require(axes == kindObjects + transforms + cameras && spawns == created["SpawnPoint"],
                "Every Transformation-derived object has its GetRight/GetFront line and every SpawnPoint its state");
        const auto originalTail = tailLandmarks(withoutPrologue(original));
        require(originalTail == tail, "Steps 11..13 landmarks differ from the original");
        std::cout << original.size() << " original lines; " << expected.size()
                  << " projected lines match the complete native run (" << creates << " creations, " << canonical
                  << " real Vehicle/NPC, " << kindObjects << " real Item/Checkpoint/Shop/Path, " << adds << " original Add calls, " << landmarks << " original landmark calls, "
                  << inits << " real NPC::init with " << states << " NPC states, " << setups
                  << " real setupSceneNode with their parameter words, " << sounds << " Vehicle::Load sound states); " << tail.size()
                  << " step 11..13 landmarks match\n";
        std::printf("digest full=%zu:%016llx tail=%zu:%016llx\n", expected.size(),
                    static_cast<unsigned long long>(fnv(expected)), originalTail.size(),
                    static_cast<unsigned long long>(fnv(originalTail)));
    } else {
        require(actual.size() == originalDigest.fullLines && fnv(actual) == originalDigest.full,
                "Native retail world-load trace differs from the original digest (" + std::to_string(actual.size()) +
                    " lines)");
        require(tail.size() == originalDigest.tailLines && fnv(tail) == originalDigest.tail,
                "Steps 11..13 differ from the original digest");
        std::cout << actual.size() << " native lines (" << npcInits
                  << " NPC::init) match the complete original world-load digest; " << tail.size()
                  << " step 11..13 landmarks match\n";
    }
}
} // namespace

int main(int argc, char **argv) {
    // A destructor reached by an escaping exception must not hide it: report it.
    std::set_terminate([] {
        try {
            if (auto e = std::current_exception())
                std::rethrow_exception(e);
            std::cerr << "terminate without exception\n";
        } catch (const std::exception &error) {
            std::cerr << "terminate: " << error.what() << '\n';
        }
        std::_Exit(3);
    });
    try {
        synthetic();
        if (argc >= 3 && std::string(argv[1]) == "--assets") {
            const std::filesystem::path trace = argc >= 4 ? argv[3] : "";
            retail(argv[2], argc >= 4 ? &trace : nullptr);
        } else if (argc == 4 && std::string(argv[1]) == "--dump") {
            std::string stop;
            const auto lines = nativeTrace(argv[2], stop);
            std::ofstream out(argv[3]);
            for (const auto &line : lines)
                out << line << '\n';
            std::cout << lines.size() << " native trace lines written\n";
        }
        std::cout << "World-load checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
