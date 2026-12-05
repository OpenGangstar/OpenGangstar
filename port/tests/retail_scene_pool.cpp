// OG-103 native SceneNodeManager pool. Expected rows reproduce every phase of
// the OG-100 original policy probe (port/build/reviews/OG-100/policy-results.json),
// except the final extend phase, which checks the documented safe adaptation
// against the recorded original identity loss.
#include "retail_scene_pool.h"

#include "retail_actor_graph.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, const char *message) {
    bool caught = false;
    try {
        f();
    } catch (const std::exception &) {
        caught = true;
    }
    require(caught, message);
}

std::shared_ptr<const RetailActorSceneSource> sourceFixture() {
    auto source = std::make_shared<RetailActorSceneSource>();
    CityNode node{};
    node.name = "pooled-root";
    node.parent = -1;
    node.rotation = {0, 0, 0, 1};
    node.scale = {1, 1, 1};
    source->model.path = "pool.bdae";
    source->model.nodes.push_back(node);
    source->model.visualScenes.push_back({"visual", "visual", 0, 1});
    return source;
}

constexpr std::uintptr_t ownerMarker = 0x12345678;

// Real scene identities in construction order, shared across fixtures like the
// probe's global scene list. Destruction is observed by an animator unbind.
struct World {
    RetailActorGraph graph;
    std::shared_ptr<const RetailActorSceneSource> source = sourceFixture();
    std::vector<std::string> events;
    std::vector<std::weak_ptr<RetailActorScene>> scenes;
    std::vector<RetailActorScene *> raw;
    std::vector<RetailActorSceneNode *> roots;
    std::vector<int> state; // 0 attached, 1 dropped
    std::size_t reported = 0;
    std::vector<int> destroyed;

    int index(const RetailActorScene *scene) const {
        for (std::size_t i = 0; i < raw.size(); ++i)
            if (raw[i] == scene && state[i] == 0)
                return static_cast<int>(i);
        throw std::runtime_error("Unknown live pooled scene identity");
    }
    bool member(RetailActorSceneNode *root) const {
        const auto &children = graph.root().children();
        return std::find(children.begin(), children.end(), root) != children.end();
    }
    bool attachedHidden(int n) const {
        auto scene = scenes[static_cast<std::size_t>(n)].lock();
        return scene && !scene->root().locallyVisible() && scene->root().parent() == &graph.root() &&
               member(&scene->root());
    }
    // Derives the scene-side events from real state: each new scene must be
    // hidden and attached to the actual root; each destroyed scene must have
    // left the actual root's children.
    std::vector<std::string> take() {
        std::vector<std::string> out;
        for (const auto &event : events) {
            out.push_back(event);
            if (event.rfind("construct ", 0) == 0) {
                const int n = std::stoi(event.substr(10));
                if (static_cast<std::size_t>(n) >= reported) {
                    require(state[static_cast<std::size_t>(n)] == 1 || attachedHidden(n),
                            "Node constructor must hide then attach to the actual global root");
                    out.push_back("visible " + std::to_string(n) + " 0");
                    out.push_back("add " + std::to_string(n));
                }
            }
        }
        // DestroyProbe verified detachment at the destruction moment; a stale
        // root address may since have been reused by a newer scene.
        for (const int n : destroyed) {
            out.push_back("remove " + std::to_string(n));
            out.push_back("drop " + std::to_string(n));
        }
        destroyed.clear();
        events.clear();
        reported = raw.size();
        return out;
    }
};

struct DestroyProbe final : RetailActorSceneAnimator {
    World &world;
    int n;
    DestroyProbe(World &world, int n) : world(world), n(n) {}
    void onBind(RetailActorSceneNode &) override {}
    void onUnbind(RetailActorSceneNode &node) noexcept override {
        // Only the final construction-reference drop destroys the scene; by then
        // the graph edge (an owning reference) must already be gone.
        if (node.parent() || world.member(&node))
            std::terminate();
        world.state[static_cast<std::size_t>(n)] = 1;
        world.destroyed.push_back(n);
    }
    void animateNode(RetailActorSceneNode &, std::uint32_t) override {}
};

struct Clock final : RetailScenePoolTimer {
    World &world;
    std::uint32_t now = 0;
    explicit Clock(World &world) : world(world) {}
    std::uint32_t getRealTime() override {
        world.events.push_back("time " + std::to_string(now));
        return now;
    }
};

struct Factory final : RetailScenePoolFactory {
    World &world;
    std::vector<std::string> names;
    explicit Factory(World &world) : world(world) {}
    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override {
        names.push_back(name);
        // The previous scene's Node constructor completed before this call.
        if (!world.raw.empty() && world.state.back() == 0)
            require(world.attachedHidden(static_cast<int>(world.raw.size() - 1)),
                    "Node hide/attach must precede the next construction");
        auto scene = std::make_shared<RetailActorScene>(world.source);
        const int n = static_cast<int>(world.raw.size());
        world.scenes.push_back(scene);
        world.raw.push_back(scene.get());
        world.roots.push_back(&scene->root());
        world.state.push_back(0);
        scene->root().addAnimator(std::make_shared<DestroyProbe>(world, n));
        world.events.push_back("construct " + std::to_string(n));
        return scene;
    }
};

struct Owner final : RetailScenePoolOwner {
    World &world;
    explicit Owner(World &world) : world(world) {}
    void setupSceneNode(int poolID, RetailActorScene &scene, int count, void **parameters) override {
        const int n = world.index(&scene);
        require(world.attachedHidden(n), "setupSceneNode must follow hide/attach");
        world.events.push_back("setup " + std::to_string(poolID) + " " + std::to_string(n) + " " +
                               std::to_string(count) + " " + (parameters ? "1" : "0"));
        if (parameters)
            parameters[0] = reinterpret_cast<void *>(ownerMarker);
    }
};

constexpr long long nullParams = -1;
struct ExpectedNode {
    int scene;
    bool free;
    bool parameters;
    long long parameter0;
    std::uint32_t stamp;
};
struct ExpectedRow {
    const char *label;
    int result; // -1 when the probe row has result null
    int used, minimum;
    std::uint32_t poolStamp;
    std::vector<ExpectedNode> nodes;
    std::vector<std::string> events;
    int countdown;
};

void check(World &world, const RetailScenePoolManager &manager, const ExpectedRow &row, int result) {
    const std::string at = std::string(row.label) + ": ";
    require(result == row.result, at + "result " + std::to_string(result));
    const auto &pool = manager.pool(0);
    require(pool.used() == row.used, at + "used " + std::to_string(pool.used()));
    require(pool.minimum() == row.minimum, at + "minimum " + std::to_string(pool.minimum()));
    require(pool.timestamp() == row.poolStamp, at + "pool stamp " + std::to_string(pool.timestamp()));
    require(pool.size() == row.nodes.size(), at + "node count " + std::to_string(pool.size()));
    for (std::size_t i = 0; i < row.nodes.size(); ++i) {
        const auto &node = pool.node(i);
        const auto &expected = row.nodes[i];
        const std::string where = at + "node " + std::to_string(i) + " ";
        require(world.index(&node.scene()) == expected.scene, where + "scene");
        require(node.free() == expected.free, where + "free");
        require((node.parameters() != nullptr) == expected.parameters, where + "parameters");
        const long long p0 =
            node.parameters() ? static_cast<long long>(reinterpret_cast<std::uintptr_t>(node.parameters()[0]))
                              : nullParams;
        require(p0 == expected.parameter0, where + "parameter0");
        require(node.lastReturnTime() == expected.stamp, where + "stamp");
    }
    const auto events = world.take();
    if (events != row.events) {
        std::string text;
        for (const auto &e : events)
            text += "[" + e + "]";
        throw std::runtime_error(at + "events " + text);
    }
    require(manager.updateTimeRemaining() == row.countdown, at + "countdown");
    require(manager.updateInterval() == 10000, at + "interval");
}

const std::string poolName = "./pool.bdae";
constexpr long long P = static_cast<long long>(ownerMarker);

void originalPolicyPhases() {
    World world;
    Clock clock(world);
    Factory factory(world);
    Owner owner(world);
    // Rows below are policy-results.json rows 0..13, verbatim.
    std::vector<int> ids;
    {
        RetailScenePoolManager manager(world.graph, clock);
        require(manager.updateTimeRemaining() == 10000 && manager.updateInterval() == 10000, "ctor interval");
        require(manager.findOrCreatePool(poolName, 3, &factory) == 0, "first pool id");
        require(manager.pool(0).mode() == 0 && manager.pool(0).name() == poolName &&
                    manager.pool(0).factory() == &factory,
                "pool name/factory/mode");
        check(world, manager,
              {"preallocate3", -1, 0, 3, 0,
               {{0, true, false, nullParams, 0}, {1, true, false, nullParams, 0}, {2, true, false, nullParams, 0}},
               {"time 0", "construct 0", "visible 0 0", "add 0", "construct 1", "visible 1 0", "add 1",
                "construct 2", "visible 2 0", "add 2"},
               10000},
              -1);
        const std::vector<ExpectedRow> grabs = {
            {"grab1", 0, 1, 3, 0,
             {{2, true, false, nullParams, 0}, {1, true, false, nullParams, 0}, {0, false, true, 0, 0}}, {}, 10000},
            {"grab2", 2, 2, 3, 0, {{1, true, false, nullParams, 0}, {2, false, true, 0, 0}, {0, false, true, 0, 0}},
             {}, 10000},
            {"grab3", 1, 3, 3, 0, {{1, false, true, 0, 0}, {2, false, true, 0, 0}, {0, false, true, 0, 0}}, {}, 10000},
            {"grab4", 3, 4, 3, 0,
             {{1, false, true, 0, 0}, {2, false, true, 0, 0}, {0, false, true, 0, 0}, {3, false, true, P, 0}},
             {"construct 3", "visible 3 0", "add 3", "setup 0 3 2 1"}, 10000},
        };
        for (const auto &row : grabs) {
            void **out = reinterpret_cast<void **>(static_cast<std::uintptr_t>(0xdeadbeef));
            auto *scene = manager.grab(0, &owner, 2, &out);
            require(scene != nullptr, "grab result");
            const int result = world.index(scene);
            ids.push_back(result);
            check(world, manager, row, result);
            bool found = false;
            for (std::size_t i = 0; i < manager.pool(0).size(); ++i)
                if (&manager.pool(0).node(i).scene() == scene)
                    found = out == manager.pool(0).node(i).parameters();
            require(found, "grab returns the node's own parameter array");
        }
        clock.now = 17;
        require(manager.drop(0, world.raw[static_cast<std::size_t>(ids[1])]), "return-middle");
        check(world, manager,
              {"return-middle", -1, 3, 3, 17,
               {{2, true, true, 0, 17}, {1, false, true, 0, 0}, {0, false, true, 0, 0}, {3, false, true, P, 0}},
               {"time 17"}, 10000},
              -1);
        require(!manager.drop(0, world.raw[static_cast<std::size_t>(ids[1])]), "double-return");
        check(world, manager,
              {"double-return", -1, 3, 3, 17,
               {{2, true, true, 0, 17}, {1, false, true, 0, 0}, {0, false, true, 0, 0}, {3, false, true, P, 0}},
               {}, 10000},
              -1);
        const int reused = world.index(manager.grab(0, &owner, 2, nullptr));
        check(world, manager,
              {"reuse-returned", 2, 4, 3, 17,
               {{2, false, true, 0, 17}, {1, false, true, 0, 0}, {0, false, true, 0, 0}, {3, false, true, P, 0}},
               {}, 10000},
              reused);
        require(manager.manage(0, &owner, 2), "manage");
        check(world, manager,
              {"manage-existing-parameters", -1, 4, 3, 17,
               {{2, false, true, 0, 17}, {1, false, true, 0, 0}, {0, false, true, 0, 0}, {3, false, true, P, 0}},
               {}, 10000},
              -1);
        for (const int id : ids) {
            ++clock.now;
            require(manager.drop(0, world.raw[static_cast<std::size_t>(id)]), "return-all");
        }
        check(world, manager,
              {"return-all", -1, 0, 3, 21,
               {{0, true, true, 0, 18}, {2, true, true, 0, 19}, {1, true, true, 0, 20}, {3, true, true, P, 21}},
               {"time 18", "time 19", "time 20", "time 21"}, 10000},
              -1);
        clock.now = manager.pool(0).timestamp() + 60000;
        manager.reclaimGarbage();
        check(world, manager,
              {"age-equal60000", -1, 0, 3, 21,
               {{0, true, true, 0, 18}, {2, true, true, 0, 19}, {1, true, true, 0, 20}, {3, true, true, P, 21}},
               {"time 60021"}, 10000},
              -1);
        ++clock.now;
        manager.reclaimGarbage();
        const std::vector<ExpectedNode> aged = {
            {3, true, true, P, 21}, {2, true, true, 0, 19}, {1, true, true, 0, 20}};
        check(world, manager,
              {"age-over60000", -1, 0, 3, 21, aged, {"time 60022", "remove 0", "drop 0"}, 10000}, -1);
        manager.update(10000);
        check(world, manager, {"update-countdown-equal0", -1, 0, 3, 21, aged, {}, 0}, -1);
        manager.update(1);
        check(world, manager, {"update-countdown-negative-reset", -1, 0, 3, 21, aged, {}, 10000}, -1);
        manager.tearDown();
        world.take();
    }

    // Rows 14..15, then the checked extend adaptation instead of row 16.
    clock.now = 0;
    RetailScenePoolManager manager(world.graph, clock);
    require(manager.findOrCreatePool(poolName, 1, &factory) == 0, "growth pool");
    check(world, manager,
          {"growth-preallocate1", -1, 0, 1, 0, {{4, true, false, nullParams, 0}},
           {"time 0", "construct 4", "visible 4 0", "add 4"}, 10000},
          -1);
    for (int i = 0; i < 3; ++i)
        require(manager.grab(0, nullptr, 0, nullptr) != nullptr, "growth grab");
    check(world, manager,
          {"growth-active3", -1, 3, 1, 0,
           {{4, false, false, nullParams, 0}, {5, false, false, nullParams, 0}, {6, false, false, nullParams, 0}},
           {"construct 5", "visible 5 0", "add 5", "construct 6", "visible 6 0", "add 6"}, 10000},
          -1);
    // Original row 16 (extend-minimum-after-dynamic-growth) constructed 7,8,9
    // at old-minimum indices 1..3, leaving [9 free, 4 used, 7 free, 8 free] with
    // used=3 and losing live scenes 5 and 6 without remove/drop. Native keeps them.
    const std::set<int> originalLost = {5, 6};
    require(manager.findOrCreatePool(poolName, 4, &factory) == 0, "extend pool id");
    check(world, manager,
          {"extend-minimum-after-dynamic-growth(adapted)", -1, 3, 4, 0,
           {{7, true, false, nullParams, 0},
            {4, false, false, nullParams, 0},
            {5, false, false, nullParams, 0},
            {6, false, false, nullParams, 0}},
           {"time 0", "construct 7", "visible 7 0", "add 7"}, 10000},
          -1);
    for (const int lost : originalLost)
        require(world.attachedHidden(lost) && world.state[static_cast<std::size_t>(lost)] == 0,
                "Original lost identity survives the adapted extend");
    // Every used scene is still returnable exactly once.
    for (const int n : {4, 5, 6})
        require(manager.drop(0, world.raw[static_cast<std::size_t>(n)]), "live identity returns");
    world.take();
    for (const auto &name : factory.names)
        require(name == poolName, "constructScene receives the owned pool name");
}

void extendWithFreePrefix() {
    World world;
    Clock clock(world);
    Factory factory(world);
    RetailScenePoolManager manager(world.graph, clock);
    manager.findOrCreatePool(poolName, 1, &factory); // A
    auto *a = manager.grab(0, nullptr, 0, nullptr);
    manager.grab(0, nullptr, 0, nullptr); // B
    manager.grab(0, nullptr, 0, nullptr); // C
    clock.now = 40;
    require(manager.drop(0, a), "drop A");
    // [A free, B, C]: A was already the first active slot.
    std::vector<int> before;
    for (std::size_t i = 0; i < 3; ++i)
        before.push_back(world.index(&manager.pool(0).node(i).scene()));
    require(before == std::vector<int>({0, 1, 2}), "pre-extend order");
    // Raising minimum within the live size only stores it.
    clock.now = 50;
    world.take();
    manager.findOrCreatePool(poolName, 2, &factory);
    require(manager.pool(0).minimum() == 2 && manager.pool(0).size() == 3 && world.take().empty(),
            "requested <= live size raises minimum only");
    manager.findOrCreatePool(poolName, 2, &factory);
    require(world.take().empty(), "requested <= minimum is a no-op");
    manager.findOrCreatePool(poolName, 5, &factory);
    std::vector<int> after;
    for (std::size_t i = 0; i < manager.pool(0).size(); ++i)
        after.push_back(world.index(&manager.pool(0).node(i).scene()));
    // resize [A,B,C,N3,N4]; swaps (2,4),(1,3): [A,N3,N4,B,C].
    require(after == std::vector<int>({0, 3, 4, 1, 2}), "adapted extend preserves free/used partition");
    require(manager.pool(0).used() == 2 && manager.pool(0).minimum() == 5 && manager.pool(0).timestamp() == 50,
            "adapted extend counters");
    for (std::size_t i = 0; i < 5; ++i)
        require(manager.pool(0).node(i).free() == (i < 3), "free prefix");
}

void reclaimSwapOrderAndUnsigned() {
    World world;
    Clock clock(world);
    Factory factory(world);
    RetailScenePoolManager manager(world.graph, clock);
    manager.findOrCreatePool(poolName, 1, &factory);
    std::vector<RetailActorScene *> s;
    for (int i = 0; i < 4; ++i)
        s.push_back(manager.grab(0, nullptr, 0, nullptr));
    clock.now = 10;
    manager.drop(0, s[0]);
    clock.now = 20;
    manager.drop(0, s[1]);
    world.take();
    // [s0 f10, s1 f20, s2 u, s3 u]; minimum 1.
    clock.now = 20 + 60001;
    manager.reclaimGarbage();
    // delete s0: nodes[0]=nodes[1]; nodes[1]=nodes[3] -> [s1,s3,s2];
    // delete s1: nodes[0]=nodes[0]; nodes[0]=nodes[2] -> [s2,s3].
    require(manager.pool(0).size() == 2 && manager.pool(0).used() == 2, "reclaim counts");
    require(world.index(&manager.pool(0).node(0).scene()) == 2 && world.index(&manager.pool(0).node(1).scene()) == 3,
            "reclaim deletion swap order");
    require(world.take() == std::vector<std::string>({"time 60021", "remove 0", "drop 0", "remove 1", "drop 1"}),
            "reclaim events");

    // Unsigned wraparound: a stamp after `now` is a huge age and reclaims.
    World other;
    Clock late(other);
    Factory otherFactory(other);
    RetailScenePoolManager wrap(other.graph, late);
    wrap.findOrCreatePool(poolName, 1, &otherFactory);
    auto *x = wrap.grab(0, nullptr, 0, nullptr);
    auto *y = wrap.grab(0, nullptr, 0, nullptr);
    late.now = 70000;
    wrap.drop(0, x);
    wrap.drop(0, y);
    other.take();
    late.now = 5; // 5 - 70000 wraps above 60000
    wrap.reclaimGarbage();
    require(wrap.pool(0).size() == 1, "unsigned wrapped age reclaims down to minimum");
    // A stamp just below wrap is a small unsigned age and does not reclaim.
    late.now = 0xffffff00u;
    auto *z = wrap.grab(0, nullptr, 0, nullptr);
    auto *w = wrap.grab(0, nullptr, 0, nullptr);
    wrap.drop(0, z);
    wrap.drop(0, w);
    late.now = 100; // 100 - 0xffffff00 = 356
    other.take();
    wrap.reclaimGarbage();
    require(wrap.pool(0).size() == 2 && other.take() == std::vector<std::string>({"time 100"}),
            "small unsigned age does not reclaim");
    // A used first entry blocks reclaim entirely.
    late.now = 200000;
    wrap.grab(0, nullptr, 0, nullptr);
    wrap.grab(0, nullptr, 0, nullptr);
    wrap.reclaimGarbage();
    require(wrap.pool(0).size() == 2, "used first entry blocks reclaim");
}

// OG-251: Node destructor 0x3215f1 calls ISceneNode::remove (vtable+0x78) on any parent.
// A pooled scene an owner re-parented under a nested mount (vehicle light/siren/smoke
// dummies through K08 addPooledChild, the blood puddle through K17 showBloodPuddle) and
// then dropped back to the pool must leave that mount when reclaimGarbage deletes its
// Node, and only then lose its last reference. Manager teardown does the same for a
// still-used nested scene.
void nestedMountRemoval() {
    World world;
    Clock clock(world);
    Factory factory(world);
    auto mountScene = std::make_shared<RetailActorScene>(world.source);
    world.graph.attachActor(mountScene);
    RetailActorSceneNode &mount = mountScene->root();
    // Releases the mount (and any scene a failed check left under it) while World's
    // event vectors still exist; World's graph is its first member, destroyed last.
    struct MountRelease {
        RetailActorGraph &graph;
        RetailActorSceneNode &mount;
        ~MountRelease() { graph.remove(mount); }
    } release{world.graph, mount};
    const auto mounted = [&](int n) {
        const auto &children = mount.children();
        return std::find(children.begin(), children.end(), world.roots[static_cast<std::size_t>(n)]) !=
               children.end();
    };
    {
        RetailScenePoolManager manager(world.graph, clock);
        manager.findOrCreatePool(poolName, 1, &factory);
        auto *s0 = manager.grab(0, nullptr, 0, nullptr);
        auto *s1 = manager.grab(0, nullptr, 0, nullptr);
        require(world.index(s0) == 0 && world.index(s1) == 1, "nested: grab identities");
        world.take(); // checks hide/attach to the global root before re-parenting
        world.graph.addChild(mount, RetailActorGraph::reference(world.scenes[0].lock()));
        world.graph.addChild(mount, RetailActorGraph::reference(world.scenes[1].lock()));
        require(mounted(0) && mounted(1) && world.roots[0]->parent() == &mount && !world.member(world.roots[0]),
                "nested: both pooled scenes listed under the non-root mount");
        clock.now = 10;
        require(manager.drop(0, s0), "nested: drop keeps the scene under its mount");
        require(mounted(0) && !world.scenes[0].expired(), "nested: dropped scene stays mounted until reclaimed");
        world.take();
        clock.now = 10 + 60001;
        manager.reclaimGarbage();
        require(manager.pool(0).size() == 1 && world.index(&manager.pool(0).node(0).scene()) == 1,
                "nested: reclaim deletes the aged free node");
        // DestroyProbe terminates unless the root had already left every parent.
        require(!mounted(0) && world.scenes[0].expired(), "nested: reclaimed scene removed from the mount and released");
        require(world.take() == std::vector<std::string>({"time 60011", "remove 0", "drop 0"}),
                "nested: reclaim events");
        require(mounted(1), "nested: the used sibling stays mounted");
    }
    require(!mounted(1) && world.scenes[1].expired(),
            "nested: teardown removes the used scene from its mount and releases it");
    require(world.take() == std::vector<std::string>({"remove 1", "drop 1"}), "nested: teardown events");
}

void boundariesAndIdentity() {
    World world;
    Clock clock(world);
    Factory factory(world);
    Owner owner(world);
    RetailScenePoolManager manager(world.graph, clock);
    // CRC32 equals zlib.crc32 (OG-100 probe names), case/byte-sensitive.
    require(manager.crc("") == 0u, "crc empty");
    require(manager.crc("./pool.bdae") == 0x1ba5cdafu, "crc pool");
    require(manager.crc("./POOL.bdae") == 0xa83311f0u, "crc case");
    require(manager.crc("pool.bdae") == 0xfc979461u, "crc no prefix");
    require(manager.crc("./folder\\pool.bdae") == 0x705cbe29u, "crc backslash");
    require(manager.getPoolID(poolName) == -1 && manager.getPoolID(0x1ba5cdaf) == -1, "absent pool");
    require(manager.findOrCreatePool(poolName, 0, &factory) == 0, "pool zero");
    Factory ignored(world);
    require(manager.findOrCreatePool("./other.bdae", 0, nullptr) == 1, "second pool");
    require(manager.findOrCreatePool(poolName, 0, &ignored) == 0 && manager.pool(0).factory() == &factory,
            "existing pool keeps its factory");
    require(manager.getPoolID(poolName) == 0 && manager.getPoolID(static_cast<int>(0x1ba5cdafu)) == 0 &&
                manager.getPoolID("./other.bdae") == 1 && manager.getPoolID("./POOL.bdae") == -1,
            "getPoolID overloads");
    require(world.take().empty(), "zero-size pool constructs nothing");
    // Invalid inputs.
    require(!manager.grab(-1, &owner, 1, nullptr) && !manager.grab(2, &owner, 1, nullptr), "grab invalid");
    require(!manager.drop(0, nullptr) && !manager.drop(-1, world.raw.empty() ? nullptr : world.raw[0]),
            "drop invalid");
    require(!manager.manage(0, nullptr, 1) && !manager.manage(5, &owner, 1), "manage invalid");
    rejects([&] { manager.grab(1, nullptr, 0, nullptr); }, "null factory construction must reject");
    require(manager.pool(1).size() == 0 && manager.pool(1).used() == 0, "rejected grab leaves pool unchanged");
    // Negative/zero count: no parameter array, setup still called for new scene.
    void **out = reinterpret_cast<void **>(static_cast<std::uintptr_t>(1));
    auto *scene = manager.grab(0, &owner, -1, &out);
    require(out == nullptr && manager.pool(0).node(0).parameters() == nullptr, "no parameters for count <= 0");
    require(world.take() == std::vector<std::string>({"construct 0", "visible 0 0", "add 0", "setup 0 0 -1 0"}),
            "new scene setup with null parameters");
    const auto foreign = std::make_shared<RetailActorScene>(world.source);
    require(!manager.drop(0, foreign.get()), "wrong return");
    require(!manager.drop(1, scene) && !manager.drop(-1, scene) && !manager.drop(7, scene), "wrong pool return");
    // manage with count <= 0 succeeds unchanged; count > 0 sets up only missing arrays.
    require(manager.manage(0, &owner, 0) && world.take().empty(), "manage zero count");
    clock.now = 3;
    require(manager.drop(0, scene), "return");
    world.take();
    require(manager.manage(0, &owner, 3), "manage allocates");
    require(world.take() == std::vector<std::string>({"setup 0 0 3 1"}) &&
                manager.pool(0).node(0).parameters() != nullptr,
            "manage sets up nodes lacking parameters, including free ones");
    require(manager.manage(0, &owner, 3) && world.take().empty(), "manage leaves existing arrays");
    // Reused node with existing array is not resized or set up again.
    void **reuse = nullptr;
    require(manager.grab(0, &owner, 9, &reuse) == scene && reuse == manager.pool(0).node(0).parameters() &&
                world.take().empty(),
            "reuse keeps array without setup");
    // Scenes outlive nothing: the pool is their only construction owner.
    require(world.scenes[0].use_count() == 2, "construction reference plus graph edge only");
}

void reportAndTeardown() {
    World world;
    Clock clock(world);
    Factory factory(world);
    {
        RetailScenePoolManager empty(world.graph, clock);
        clock.now = 7;
        const std::string expected =
            "+-- SceneNodeManager Report - BEGIN --------------------------------------------\n"
            "| Pool    Nodes   Minimum Usage   Idle    Mesh\n"
            "+---- TOTALS -------------------------------------------------------------------\n"
            "| Pools   Nodes   Minimum Usage   IdleAVG\n"
            "| 0000    0000    0000      0%      0s\n"
            "+-- SceneNodeManager Report - END ----------------------------------------------\n\n";
        require(empty.report() == expected, "empty report");
        require(world.take() == std::vector<std::string>({"time 7"}), "report reads timer even without pools");
    }
    RetailScenePoolManager manager(world.graph, clock);
    clock.now = 0;
    manager.findOrCreatePool(poolName, 3, &factory);
    manager.grab(0, nullptr, 0, nullptr);
    manager.findOrCreatePool("./other.bdae", 1, &factory);
    manager.grab(1, nullptr, 0, nullptr);
    clock.now = 5000;
    const std::string expected =
        "+-- SceneNodeManager Report - BEGIN --------------------------------------------\n"
        "| Pool    Nodes   Minimum Usage   Idle    Mesh\n"
        "| 0000    0003    0003     33%      5s    ./pool.bdae\n"
        "| 0001    0001    0001    100%      0s    ./other.bdae\n"
        "+---- TOTALS -------------------------------------------------------------------\n"
        "| Pools   Nodes   Minimum Usage   IdleAVG\n"
        "| 0002    0004    0004     50%      1s\n"
        "+-- SceneNodeManager Report - END ----------------------------------------------\n\n";
    require(manager.report() == expected, "pool report");
    world.take();
    // Teardown deletes pools in order, each node in vector order.
    std::vector<int> order;
    for (std::size_t p = 0; p < manager.poolCount(); ++p)
        for (std::size_t i = 0; i < manager.pool(p).size(); ++i)
            order.push_back(world.index(&manager.pool(p).node(i).scene()));
    manager.tearDown();
    require(world.destroyed == order, "teardown node order");
    require(manager.poolCount() == 0 && manager.getPoolID(poolName) == -1, "teardown clears pools and map");
    require(world.graph.root().children().empty(), "teardown removes every pooled scene");
    for (const auto &weak : world.scenes)
        require(weak.expired(), "teardown drops every pooled scene");
}
} // namespace

int main() {
    try {
        originalPolicyPhases();
        extendWithFreePrefix();
        reclaimSwapOrderAndUnsigned();
        nestedMountRemoval();
        boundariesAndIdentity();
        reportAndTeardown();
    } catch (const std::exception &error) {
        std::cerr << "retail_scene_pool: " << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_scene_pool: 16 original policy phases, adapted extend, nested-mount removal and boundaries passed\n";
    return 0;
}
