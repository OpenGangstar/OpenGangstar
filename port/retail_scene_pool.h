#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class FileSystemBase;
class RetailActorGraph;
class RetailActorLoadedResource;
class RetailActorScene;
class RetailColladaAnimatorDatabase;
class RetailCustomBillboard;
struct RetailActorBillboardCamera;

// Original ITimer::getRealTime, reached through device vtable+0x38 then timer
// vtable+0x8 by drop0x3219cd, reclaimGarbage0x3218d9, Pool::extend0x3225bd and
// report0x321721. The native device timer owner is not yet ported, so the host
// injects its genuine real-time source. Values are unsigned milliseconds.
class RetailScenePoolTimer {
  public:
    virtual ~RetailScenePoolTimer() = default;
    virtual std::uint32_t getRealTime() = 0;
};

// Original CColladaDatabase::constructScene(name, factory)0x297ddc boundary.
// The database cache and CColladaFactory dispatch are not a ported generic owner,
// so each pool borrows the host-supplied factory for its lifetime. A call returns
// the sole construction reference to a genuine native scene, or throws. It must
// never return null; the pool rejects null instead of inventing a scene.
class RetailScenePoolFactory {
  public:
    virtual ~RetailScenePoolFactory() = default;
    virtual std::shared_ptr<RetailActorScene> constructScene(const std::string &name) = 0;
};

// Original LevelObject::setupSceneNode, owner vtable+0x8, called by grab only for
// newly constructed scenes and by manage for nodes lacking a parameter array.
// `parameters` is the node's unmanaged array (NULL when count <= 0 at creation).
class RetailScenePoolOwner {
  public:
    virtual ~RetailScenePoolOwner() = default;
    virtual void setupSceneNode(int poolID, RetailActorScene &scene, int parameterCount,
                                void **parameters) = 0;
};

// Native canonical SceneNodeManager (scene-node pool). It owns the pool records
// and their construction references; the hierarchy edges live only in the
// borrowed real RetailActorGraph. There is no second graph or registry.
// Original static getInstance0x321b21 storage becomes this host-owned object.
class RetailScenePoolManager {
  public:
    // Original Node: free byte0, scene4, unmanaged parameters8, last-return12.
    class Node {
      public:
        ~Node();
        Node(const Node &) = delete;
        Node &operator=(const Node &) = delete;
        bool free() const { return available; }
        RetailActorScene &scene() const { return *sceneNode; }
        void **parameters() const { return unmanaged.get(); }
        std::uint32_t lastReturnTime() const { return stamp; }

      private:
        friend class RetailScenePoolManager;
        Node(RetailActorGraph &, std::shared_ptr<RetailActorScene>);
        void setupUnmanaged(int parameterCount);
        // The manager's borrowed graph: the port's entry for ISceneNode::remove.
        RetailActorGraph &sceneGraph;
        bool available = true;
        std::shared_ptr<RetailActorScene> sceneNode;
        std::unique_ptr<void *[]> unmanaged;
        std::uint32_t stamp = 0;
    };

    // Original Pool: owned name0, borrowed factory4, mode8, timestamp12,
    // used16, minimum20, node vector24..32. Free prefix, used suffix.
    class Pool {
      public:
        ~Pool();
        Pool(const Pool &) = delete;
        Pool &operator=(const Pool &) = delete;
        const std::string &name() const { return poolName; }
        RetailScenePoolFactory *factory() const { return borrowedFactory; }
        int mode() const { return poolMode; }
        std::uint32_t timestamp() const { return lastTime; }
        int used() const { return activeCount; }
        int minimum() const { return constructedCount; }
        std::size_t size() const { return nodes.size(); }
        const Node &node(std::size_t index) const { return *nodes.at(index); }

      private:
        friend class RetailScenePoolManager;
        Pool(std::string name, RetailScenePoolFactory *, int mode);
        std::string poolName;
        RetailScenePoolFactory *borrowedFactory;
        int poolMode;
        std::uint32_t lastTime = 0;
        int activeCount = 0;
        int constructedCount = 0;
        std::vector<std::unique_ptr<Node>> nodes;
    };

    // Borrowed endpoints must outlive this manager; its destructor tears down.
    RetailScenePoolManager(RetailActorGraph &, RetailScenePoolTimer &);
    ~RetailScenePoolManager();
    RetailScenePoolManager(const RetailScenePoolManager &) = delete;
    RetailScenePoolManager &operator=(const RetailScenePoolManager &) = delete;

    void setup() {} // Original setup0x32141d is literally `bx lr`.
    void tearDown();
    void update(int elapsedMs);
    void reclaimGarbage();
    bool manage(int poolID, RetailScenePoolOwner *owner, int count);
    int findOrCreatePool(const std::string &name, int size, RetailScenePoolFactory *factory);
    RetailActorScene *grab(int poolID, RetailScenePoolOwner *owner, int parameterCount,
                           void ***parameters);
    bool drop(int poolID, const RetailActorScene *scene);
    // OG-282: the Node's scene (+4) as the IReferenceCounted object an ISceneNode::addChild
    // 0x273479 of it grabs. A grabbed pool scene may have no parent edge left to retain (an
    // earlier removeChild dropped it), so a nested attach takes the pool's own reference. A
    // scene that is not a node of pool `poolID` throws.
    std::shared_ptr<RetailActorScene> sceneReference(int poolID, const RetailActorScene &scene) const;
    std::uint32_t crc(const std::string &name) const;
    int getPoolID(int key) const;
    int getPoolID(const std::string &path) const;
    // Original report0x321721 text; returned instead of written by puts/printf.
    std::string report() const;

    int updateTimeRemaining() const { return countdown; }
    int updateInterval() const { return interval; }
    std::size_t poolCount() const { return pools.size(); }
    const Pool &pool(std::size_t index) const { return *pools.at(index); }

  private:
    // Original CCustomFileSystem::getAbsolutePath returns its input unchanged.
    static const std::string &absolutePath(const std::string &path) { return path; }
    std::unique_ptr<Node> constructNode(Pool &);
    void extend(Pool &, int requested);

    RetailActorGraph &graph;
    RetailScenePoolTimer &timer;
    std::map<int, int> poolIndex;
    std::vector<std::unique_ptr<Pool>> pools;
    std::uint32_t crcTable[256];
    int countdown;
    int interval;
};

// ---- OG-169: the Item glow pools (WORLD_LOAD.md "OG-169").

// Item.cpp's CGameBillboardFactory (s_billboardFactory, derived directly from
// CColladaFactory): only createScene 0x2fc25d is overridden, returning
// `new CustomBillboardSceneNode(database, 0)` as the scene root; every other
// node is the DefaultFactory one. constructScene is
// CColladaDatabase::constructScene(name, factory) 0x297ddc: one CResFileManager
// load per name (the shared RetailActorLoadedResource), one fresh scene per call.
// The CustomBillboardSceneNode ctor zeroes its game fields and runs setParent(NULL),
// which hides the root (BILLBOARD.md); `billboard(scene)` is that game state.
// OG-235: constructScene(name, factory) passes true to constructScene(bool) 0x297e18, so every
// construction then runs the animator tail on `animators` (the application's DefaultFactory
// database, RetailColladaAnimatorDatabase::attachSceneAnimator): the root carries the
// resource's CSceneNodeAnimator when it has one (CGameBillboardFactory inherits
// CColladaFactory::createAnimator 0x29d395), none otherwise.
// The root's OnAnimate is CustomBillboardSceneNode::OnAnimate 0x2f800d (OG-754 review): it turns the billboard to the
// camera `setCamera` gives and moves it to its parent.
class RetailGameBillboardFactory final : public RetailScenePoolFactory {
  public:
    RetailGameBillboardFactory(FileSystemBase &, RetailColladaAnimatorDatabase &animators);
    ~RetailGameBillboardFactory() override;
    RetailGameBillboardFactory(const RetailGameBillboardFactory &) = delete;
    RetailGameBillboardFactory &operator=(const RetailGameBillboardFactory &) = delete;
    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override;
    // CameraManager::getInstance()->getCamera() (0x2f8030) for the billboards this factory builds from now on. A visible
    // billboard that is animated without it throws.
    void setCamera(std::function<RetailActorBillboardCamera()> value) { camera = std::move(value); }
    // The CustomBillboardSceneNode state of a live scene this factory built.
    RetailCustomBillboard &billboard(const RetailActorScene &);

  private:
    struct Built {
        std::weak_ptr<RetailActorScene> scene;
        RetailCustomBillboard *state = nullptr; // the scene root's
    };
    FileSystemBase &files;
    RetailColladaAnimatorDatabase &animators;
    std::map<std::string, std::shared_ptr<RetailActorLoadedResource>> loaded;
    std::map<const RetailActorScene *, Built> built;
    std::function<RetailActorBillboardCamera()> camera;
};

// Item::setupSceneNode 0x2fc2e5 after the empty LevelObject::setupSceneNode:
//   parameters[0] = node->getSceneNodeFromUID("collectible_glow_dummy-node");
//   if found: parameters[1] = findOrCreatePool("./collectible_glow.bdae",
//             s_nodePoolMinimumSize[type] * 2, &s_billboardFactory);
//   else:     parameters[0] = node->getSceneNodeFromUID("badge_glow_dummy-node");
//             parameters[1] = findOrCreatePool("./badge_glow.bdae",
//             s_nodePoolMinimumSize[type], &s_billboardFactory).
// The badge branch stores its lookup even when it is NULL. Word 1 is the pool id
// as an integer (Item::grabSceneNode reads it back as the billboard pool). The
// original writes both words whatever `count` is, so fewer than two throws.
// `poolMinimum` is s_nodePoolMinimumSize[object byte +0x24] (0x2fc312), i.e.
// RetailLevelObjectTables::minimum[item.cachedMetatype()]; RetailGameBillboardFactory
// is the s_billboardFactory a RetailLevelObjectKindsHost::setupItemSceneNode passes.
void retailItemSetupSceneNode(RetailActorScene &node, std::uint8_t poolMinimum, RetailScenePoolManager &pools,
                              RetailScenePoolFactory &billboardFactory, int count, void **parameters);
