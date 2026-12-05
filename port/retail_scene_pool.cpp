#include "retail_scene_pool.h"

#include "retail_actor_graph.h"
#include "retail_actor_resource.h"
#include "retail_billboard.h"
#include "retail_collada_animator.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace {
// Original crcReflect0x3213f1 used by the manager constructor's table loop.
std::uint32_t crcReflect(std::uint32_t value, int bits) {
    std::uint32_t result = 0;
    for (int index = 1; index <= bits; ++index) {
        if (value & 1u)
            result |= 1u << (bits - index);
        value >>= 1;
    }
    return result;
}

template <class... Args> void appendFormat(std::string &out, const char *format, Args... args) {
    const int length = std::snprintf(nullptr, 0, format, args...);
    if (length < 0)
        throw std::runtime_error("Scene pool report formatting failed.");
    std::string text(static_cast<std::size_t>(length) + 1, '\0');
    std::snprintf(text.data(), text.size(), format, args...);
    text.resize(static_cast<std::size_t>(length));
    out += text;
}
} // namespace

// Node constructor0x321659: free=1, scene, parameters=NULL, stamp=0; then
// scene->setVisible(false) (vtable+0x50) and global root addChild (+0x6c).
RetailScenePoolManager::Node::Node(RetailActorGraph &graph, std::shared_ptr<RetailActorScene> scene)
    : sceneGraph(graph), sceneNode(std::move(scene)) {
    sceneNode->root().setVisible(false);
    graph.attachActor(sceneNode);
}

// Node destructor0x3215f1: when scene is set (0x3215fc), scene->remove()
// (vtable+0x78, 0x321604), then the original IReferenceCounted::drop of the
// construction reference (0x321614), then delete[] params (0x32161c).
RetailScenePoolManager::Node::~Node() {
    if (sceneNode) {
        // ISceneNode::remove 0x2728fd detaches from the current parent, whatever
        // it is: the global root the Node constructor attached it to, or a nested
        // mount (a vehicle light/siren/smoke dummy, a blood-puddle host) an owner
        // re-parented the scene under through the OG-244 nested addChild edge.
        sceneGraph.remove(sceneNode->root());
        sceneNode.reset();
    }
    unmanaged.reset();
}

// Node::setupUnmanaged0x321631: allocate zeroed only when NULL and count > 0.
void RetailScenePoolManager::Node::setupUnmanaged(int parameterCount) {
    if (unmanaged || parameterCount <= 0)
        return;
    unmanaged.reset(new void *[static_cast<std::size_t>(parameterCount)]);
    std::memset(unmanaged.get(), 0, static_cast<std::size_t>(parameterCount) * sizeof(void *));
}

// Pool constructor0x3218a1: copies name, borrows factory, stores mode and zeros
// timestamp/used/minimum/vector.
RetailScenePoolManager::Pool::Pool(std::string name, RetailScenePoolFactory *factory, int mode)
    : poolName(std::move(name)), borrowedFactory(factory), poolMode(mode) {}

// Pool destructor0x322155: name storage, then each Node in vector order.
RetailScenePoolManager::Pool::~Pool() {
    for (auto &node : nodes)
        node.reset();
    nodes.clear();
}

// Manager constructor0x321aa1: empty map/vector, countdown1060 = interval1064
// = 10000, then the reflected 0x04c11db7 table (standard CRC32).
RetailScenePoolManager::RetailScenePoolManager(RetailActorGraph &graph, RetailScenePoolTimer &timer)
    : graph(graph), timer(timer), countdown(10000), interval(10000) {
    for (std::uint32_t index = 0; index < 256; ++index) {
        std::uint32_t value = crcReflect(index, 8) << 24;
        for (int bit = 0; bit < 8; ++bit)
            value = (value << 1) ^ ((value & 0x80000000u) ? 0x04c11db7u : 0u);
        crcTable[index] = crcReflect(value, 32);
    }
}

// Destructor0x322209 calls tearDown.
RetailScenePoolManager::~RetailScenePoolManager() { tearDown(); }

// tearDown0x3221ad: delete pools in vector order, clear vector, then the map.
void RetailScenePoolManager::tearDown() {
    for (auto &pool : pools)
        pool.reset();
    pools.clear();
    poolIndex.clear();
}

// update0x321421: countdown only; never reclaims.
void RetailScenePoolManager::update(int elapsedMs) {
    if (interval > 0) {
        countdown -= elapsedMs;
        if (countdown < 0)
            countdown = interval;
    }
}

// crc0x3215b5: strlen-bounded standard CRC32; length <= 0 returns 0.
std::uint32_t RetailScenePoolManager::crc(const std::string &name) const {
    const char *text = name.c_str();
    const std::size_t length = std::strlen(text);
    if (length == 0)
        return 0;
    std::uint32_t value = ~0u;
    for (std::size_t index = 0; index < length; ++index)
        value = (value >> 8) ^ crcTable[(value & 0xffu) ^ static_cast<unsigned char>(text[index])];
    return ~value;
}

// getPoolID(int)0x321445: signed map lookup, -1 when absent.
int RetailScenePoolManager::getPoolID(int key) const {
    const auto found = poolIndex.find(key);
    return found == poolIndex.end() ? -1 : found->second;
}

// getPoolID(const char*)0x322099: CRC of the file system's absolute path.
int RetailScenePoolManager::getPoolID(const std::string &path) const {
    return getPoolID(static_cast<int>(crc(absolutePath(path))));
}

std::unique_ptr<RetailScenePoolManager::Node> RetailScenePoolManager::constructNode(Pool &pool) {
    if (!pool.borrowedFactory)
        throw std::logic_error("Scene pool construction requires the host's Collada factory endpoint; "
                               "the original default factory is not ported.");
    auto scene = pool.borrowedFactory->constructScene(pool.poolName);
    if (!scene)
        throw std::runtime_error("Scene pool factory returned no scene for " + pool.poolName);
    return std::unique_ptr<Node>(new Node(graph, std::move(scene)));
}

// Pool::extend0x3225bd with one checked adaptation. Original constructs from
// the OLD MINIMUM index, overwriting live dynamically grown Nodes without
// teardown. Native construction starts at the old live size, so every live
// identity survives. Otherwise identical: requested <= minimum returns;
// requested <= live size only raises minimum; growth reads the timer once,
// stamps the pool, constructs, sets minimum and moves the active suffix to
// the end with the original swap loop.
void RetailScenePoolManager::extend(Pool &pool, int requested) {
    if (requested - pool.constructedCount <= 0)
        return;
    const int previousSize = static_cast<int>(pool.nodes.size());
    if (requested <= previousSize) {
        pool.constructedCount = requested;
        return;
    }
    const std::uint32_t now = timer.getRealTime();
    std::vector<std::unique_ptr<Node>> fresh;
    fresh.reserve(static_cast<std::size_t>(requested - previousSize));
    pool.nodes.reserve(static_cast<std::size_t>(requested));
    for (int index = previousSize; index < requested; ++index)
        fresh.push_back(constructNode(pool));
    pool.lastTime = now;
    for (auto &node : fresh)
        pool.nodes.push_back(std::move(node));
    pool.constructedCount = requested;
    for (int index = 0; index < pool.activeCount; ++index)
        std::swap(pool.nodes[static_cast<std::size_t>(previousSize - index - 1)],
                  pool.nodes[static_cast<std::size_t>(requested - index - 1)]);
}

// findOrCreatePool0x32268d: absolute path, CRC key, create mode0 pool on miss
// (append then map[key] = id); an existing pool keeps its original factory.
int RetailScenePoolManager::findOrCreatePool(const std::string &name, int size,
                                             RetailScenePoolFactory *factory) {
    const std::string path(absolutePath(name).c_str());
    const int key = static_cast<int>(crc(path));
    int poolID = getPoolID(key);
    Pool *pool = nullptr;
    if (poolID == -1) {
        poolID = static_cast<int>(pools.size());
        std::unique_ptr<Pool> created(new Pool(path, factory, 0));
        pools.push_back(std::move(created));
        try {
            poolIndex[key] = poolID;
        } catch (...) {
            pools.pop_back();
            throw;
        }
        pool = pools.back().get();
    } else {
        pool = pools[static_cast<std::size_t>(poolID)].get();
    }
    if (pool->constructedCount < size)
        extend(*pool, size);
    return poolID;
}

// grab0x322389: first free only, swap with last free, lazily allocate missing
// parameters without setup; exhaustion constructs and sets up only new scenes.
RetailActorScene *RetailScenePoolManager::grab(int poolID, RetailScenePoolOwner *owner,
                                               int parameterCount, void ***parameters) {
    if (poolID < 0 || static_cast<std::size_t>(poolID) >= pools.size())
        return nullptr;
    Pool &pool = *pools[static_cast<std::size_t>(poolID)];
    const int size = static_cast<int>(pool.nodes.size());
    Node *entry = nullptr;
    if (size > 0 && pool.nodes[0]->available) {
        entry = pool.nodes[0].get();
        if (size - 1 > pool.activeCount)
            std::swap(pool.nodes[0], pool.nodes[static_cast<std::size_t>(size - pool.activeCount - 1)]);
        if (!entry->unmanaged && parameterCount)
            entry->setupUnmanaged(parameterCount);
    } else {
        pool.nodes.reserve(pool.nodes.size() + 1);
        auto node = constructNode(pool);
        node->setupUnmanaged(parameterCount);
        if (owner)
            owner->setupSceneNode(poolID, *node->sceneNode, parameterCount, node->unmanaged.get());
        pool.nodes.push_back(std::move(node));
        entry = pool.nodes.back().get();
    }
    entry->available = false;
    ++pool.activeCount;
    if (parameters)
        *parameters = entry->unmanaged.get();
    return entry->sceneNode.get();
}

// drop0x3219cd: backward scan of the active suffix only; stamps node and pool
// with one timer read, swaps into the first active slot. Never hides/detaches.
bool RetailScenePoolManager::drop(int poolID, const RetailActorScene *scene) {
    if (!scene || poolID < 0 || static_cast<std::size_t>(poolID) >= pools.size())
        return false;
    Pool &pool = *pools[static_cast<std::size_t>(poolID)];
    const int size = static_cast<int>(pool.nodes.size());
    if (!pool.activeCount)
        return false;
    const int stop = size - pool.activeCount - 1;
    for (int index = size - 1; index > stop; --index) {
        Node &node = *pool.nodes[static_cast<std::size_t>(index)];
        if (node.sceneNode.get() != scene)
            continue;
        node.available = true;
        const std::uint32_t now = timer.getRealTime();
        node.stamp = now;
        pool.lastTime = now;
        const int firstActive = size - pool.activeCount;
        if (firstActive != index)
            std::swap(pool.nodes[static_cast<std::size_t>(index)],
                      pool.nodes[static_cast<std::size_t>(firstActive)]);
        --pool.activeCount;
        return true;
    }
    return false;
}

std::shared_ptr<RetailActorScene> RetailScenePoolManager::sceneReference(int poolID,
                                                                         const RetailActorScene &scene) const {
    if (poolID >= 0 && static_cast<std::size_t>(poolID) < pools.size())
        for (const auto &node : pools[static_cast<std::size_t>(poolID)]->nodes)
            if (node->sceneNode.get() == &scene)
                return node->sceneNode;
    throw std::logic_error("SceneNodeManager: the scene is not a node of the given pool (no reference to grab).");
}

// manage0x321699: valid pool and owner required; count <= 0 succeeds
// unchanged; otherwise only nodes lacking parameters are allocated and set up.
bool RetailScenePoolManager::manage(int poolID, RetailScenePoolOwner *owner, int count) {
    if (poolID < 0 || static_cast<std::size_t>(poolID) >= pools.size() || !owner)
        return false;
    if (count > 0) {
        Pool &pool = *pools[static_cast<std::size_t>(poolID)];
        const std::size_t size = pool.nodes.size();
        for (std::size_t index = 0; index < size; ++index) {
            Node &node = *pool.nodes[index];
            if (!node.unmanaged) {
                node.setupUnmanaged(count);
                owner->setupSceneNode(poolID, *node.sceneNode, count, node.unmanaged.get());
            }
        }
    }
    return true;
}

// reclaimGarbage0x3218d9: one timer read; per pool requires size > minimum,
// unsigned pool age > 60000 and a free first entry. Walks the free prefix,
// deleting unsigned-aged > 60000 nodes with the original two-store swap order.
void RetailScenePoolManager::reclaimGarbage() {
    const std::uint32_t now = timer.getRealTime();
    for (auto &owned : pools) {
        Pool &pool = *owned;
        int size = static_cast<int>(pool.nodes.size());
        if (!(size > pool.constructedCount))
            continue;
        if (!(now - pool.lastTime > 60000u))
            continue;
        if (size <= 0)
            continue;
        int index = 0;
        Node *node = pool.nodes[0].get();
        if (!node->available)
            continue;
        for (;;) {
            if (now - node->stamp > 60000u) {
                pool.nodes[static_cast<std::size_t>(index)].reset();
                const auto lastFree = static_cast<std::size_t>(size - pool.activeCount - 1);
                const auto last = static_cast<std::size_t>(size - 1);
                // nodes[i] = nodes[lastFree]; nodes[lastFree] = nodes[size-1]; pop.
                std::swap(pool.nodes[static_cast<std::size_t>(index)], pool.nodes[lastFree]);
                std::swap(pool.nodes[lastFree], pool.nodes[last]);
                --size;
                pool.nodes.pop_back();
                if (!(size > index))
                    break;
            } else {
                ++index;
                if (!(size > index))
                    break;
            }
            node = pool.nodes[static_cast<std::size_t>(index)].get();
            if (!node->available)
                break;
            if (!(size > pool.constructedCount))
                break;
        }
    }
}

// report0x321721: reads the timer before the pool loop, even with no pools.
std::string RetailScenePoolManager::report() const {
    std::string out;
    out += "+-- SceneNodeManager Report - BEGIN --------------------------------------------\n";
    out += "| Pool    Nodes   Minimum Usage   Idle    Mesh\n";
    const std::uint32_t now = timer.getRealTime();
    int poolNumber = 0, totalNodes = 0, totalMinimum = 0, totalUsed = 0, totalIdle = 0;
    for (const auto &owned : pools) {
        const Pool &pool = *owned;
        unsigned used = 0;
        for (const auto &node : pool.nodes)
            if (!node->available)
                ++used;
        const int size = static_cast<int>(pool.nodes.size());
        totalNodes += size;
        totalMinimum += pool.constructedCount;
        unsigned usage = 0;
        if (size) {
            totalUsed += static_cast<int>(used);
            usage = used * 100u / static_cast<unsigned>(size);
        }
        unsigned idle = 0;
        if (pool.activeCount < size) {
            idle = (now - pool.lastTime) / 1000u;
            totalIdle += static_cast<int>(idle);
        }
        appendFormat(out, "| %04d    %04d    %04d    %3d%%    %3ds    %s\n", poolNumber, size,
                     pool.constructedCount, static_cast<int>(usage), static_cast<int>(idle),
                     pool.poolName.c_str());
        ++poolNumber;
    }
    int averageUsage = 0;
    if (totalNodes > 0) {
        averageUsage = totalUsed * 100 / totalNodes;
        totalIdle /= totalNodes;
    }
    out += "+---- TOTALS -------------------------------------------------------------------\n";
    out += "| Pools   Nodes   Minimum Usage   IdleAVG\n";
    appendFormat(out, "| %04d    %04d    %04d    %3d%%    %3ds\n", poolNumber, totalNodes, totalMinimum,
                 averageUsage, totalIdle);
    out += "+-- SceneNodeManager Report - END ----------------------------------------------\n\n";
    return out;
}

// ---- OG-169: CGameBillboardFactory and Item::setupSceneNode 0x2fc2e5.

RetailGameBillboardFactory::RetailGameBillboardFactory(FileSystemBase &resources,
                                                       RetailColladaAnimatorDatabase &animatorDatabase)
    : files(resources), animators(animatorDatabase) {}
RetailGameBillboardFactory::~RetailGameBillboardFactory() = default;

std::shared_ptr<RetailActorScene> RetailGameBillboardFactory::constructScene(const std::string &name) {
    if (name.find('\0') != std::string::npos)
        throw std::invalid_argument("Embedded NUL in a billboard scene name.");
    // One CResFileManager load per name; every construction is a fresh scene.
    auto &resource = loaded[name];
    if (!resource)
        resource = RetailActorLoadedResource::load(files, name);
    auto scene = std::make_shared<RetailActorScene>(resource);
    for (auto it = built.begin(); it != built.end();)
        it = it->second.scene.expired() ? built.erase(it) : std::next(it);
    // createScene 0x2fc25d: CustomBillboardSceneNode(database, 0). Its ctor zeroes
    // the game fields and calls setParent(NULL), which hides the root node.
    auto state = std::make_unique<RetailCustomBillboard>();
    state->setParent(0);
    scene->root().setVisible(false);
    built[scene.get()] = Built{scene, std::move(state)};
    // constructScene(true) const 0x297dac..0x297dce: constructAnimator() const, addAnimator, drop.
    animators.attachSceneAnimator(*scene, name);
    return scene;
}

RetailCustomBillboard &RetailGameBillboardFactory::billboard(const RetailActorScene &scene) {
    const auto found = built.find(&scene);
    if (found == built.end() || found->second.scene.expired())
        throw std::invalid_argument("Scene is not a live CGameBillboardFactory construction.");
    return *found->second.state;
}

void retailItemSetupSceneNode(RetailActorScene &node, std::uint8_t poolMinimum, RetailScenePoolManager &pools,
                              RetailScenePoolFactory &billboardFactory, int count, void **parameters) {
    if (!parameters || count < 2)
        throw std::invalid_argument("Item::setupSceneNode writes two parameter words (original unchecked).");
    auto *glow = node.root().findUid("collectible_glow_dummy-node");
    int pool;
    if (glow) {
        pool = pools.findOrCreatePool("./collectible_glow.bdae", int(poolMinimum) * 2, &billboardFactory);
    } else {
        glow = node.root().findUid("badge_glow_dummy-node");
        pool = pools.findOrCreatePool("./badge_glow.bdae", int(poolMinimum), &billboardFactory);
    }
    parameters[0] = glow;
    parameters[1] = reinterpret_cast<void *>(static_cast<std::intptr_t>(pool));
}
