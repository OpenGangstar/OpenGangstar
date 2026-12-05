#pragma once

#include "retail_actor_scene.h"

#include <memory>

// Native lifetime guard for the original borrowed scene-manager pointer.
// This is the manager's actual hierarchy-dirty state, not a second graph.
struct RetailActorGraphState {
    bool hierarchyDirty = true;
};

// Actual moved records/resources, with no strong reference to their old actor.
class RetailActorSubtree {
  public:
    ~RetailActorSubtree();
    RetailActorSubtree(const RetailActorSubtree &) = delete;
    RetailActorSubtree &operator=(const RetailActorSubtree &) = delete;
    RetailActorSceneNode &root() const { return *rootNode; }
    const RetailActorSceneSource &source() const { return *decoded; }
    const std::vector<std::unique_ptr<RetailActorSceneNode>> &nodes() const { return liveNodes; }
    const std::vector<std::unique_ptr<RetailActorSceneMesh>> &meshes() const { return liveMeshes; }

  private:
    friend class RetailActorScene;
    friend class RetailActorGraph;
    RetailActorSubtree() = default;
    std::shared_ptr<const RetailActorSceneSource> decoded;
    std::vector<std::unique_ptr<RetailActorSceneNode>> liveNodes;
    std::vector<std::unique_ptr<RetailActorSceneMesh>> liveMeshes;
    RetailActorSceneNode *rootNode = nullptr;
};

// A genuine retained root reference, corresponding to an extra original grab.
// Shadow references own only the moved subtree and immutable source.
class RetailActorGraphReference {
  public:
    RetailActorGraphReference() = default;
    explicit operator bool() const { return bool(actor) || bool(subtree); }
    RetailActorSceneNode &root() const;
    RetailActorScene *actorScene() const { return actor.get(); }
    RetailActorSubtree *detachedSubtree() const { return subtree.get(); }

  private:
    friend class RetailActorGraph;
    std::shared_ptr<RetailActorScene> actor;
    std::shared_ptr<RetailActorSubtree> subtree;
};

// OG-366: a child of the scene manager's root that no actor scene owns: GS3DStuff::loadCityPart 0x2df1f5's
// city node, load step 4's city lights, the CameraManager camera, the sky box, the sun glow billboard,
// Trail::CreateMeshSceneNode's mesh nodes and the BulletTraceManager (SCENE_MANAGER.md "The root's Children").
// Its owner registers it at the original addChild (RetailActorGraph::addRootChild) into the root's ONE
// Children list, beside the actor scenes; the root walks reach it in that order. Each method is the node's
// own virtual; an unported one throws a std::logic_error naming the original function and address.
class RetailSceneRootChild {
  public:
    virtual ~RetailSceneRootChild() = default;
    // vt+0x14 OnAnimate, as the root's ISceneNode::OnAnimate 0x273335 calls it.
    virtual void onAnimate(std::uint32_t timeMs) = 0;
    // CSceneManager::collectAllNodes(ISceneNode*) 0x219535 on this node and its subtree: `listed` when the node
    // (getType vt+0xd4 not emty / dmmy / daen / smgr) or a descendant enters the +0x3ac list, `animated` when one
    // has animators (the +0x3c0 list). The entry stands for its whole subtree in both lists; a subtree the port
    // does not hold as live nodes is one such entry, whose onRegisterSceneNode throws.
    struct Collected {
        bool listed = false;
        bool animated = false;
    };
    virtual Collected collect() = 0;
    // vt+0x10 OnRegisterSceneNode, as CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 calls it per listed node.
    virtual void onRegisterSceneNode() = 0;
};

// Bounded real global manager/root: actual ordered children and retained owners.
// Camera, culling, renderer and float-clock conversion remain separate hosts.
class RetailActorGraph {
  public:
    RetailActorGraph();
    ~RetailActorGraph();
    RetailActorGraph(const RetailActorGraph &) = delete;
    RetailActorGraph &operator=(const RetailActorGraph &) = delete;
    RetailActorSceneNode &root() const { return *rootNode; }
    void attachActor(std::shared_ptr<RetailActorScene>);
    RetailActorSubtree &registerShadow(RetailActorScene &, RetailActorSceneNode &actualShadow);
    // Character binds/registers shadow before Player attaches its actor root.
    // Caller supplies the genuine retained actor; this never appends that root.
    RetailActorSubtree &registerShadow(std::shared_ptr<RetailActorScene>, RetailActorSceneNode &actualShadow);
    // Character has already force-bound its actual plain pose before reparent.
    // Preserve that exact target/list ownership; no generic animator transfer.
    RetailActorSubtree &registerShadow(std::shared_ptr<RetailActorScene>, RetailActorSceneNode &actualShadow,
                                      RetailActorPose &);
    RetailActorGraphReference retain(RetailActorSceneNode &) const;
    // The addChild grab of `node`'s parent edge, or an empty reference for a node without one
    // (an authored node, or a parentless scene root).
    static RetailActorGraphReference edgeReference(const RetailActorSceneNode &);
    // A caller-held whole-scene owner as a reference addChild can grab.
    static RetailActorGraphReference reference(std::shared_ptr<RetailActorScene>);
    // OG-280: the one identity lookup of the hierarchy below `from` (depth first, in child order), shared by
    // the K14 weapon host (a LevelObject +16 scene identity) and the K19 NPC hands (a findNodeByUID
    // ISceneNode or a scene identity): the first descendant that is `identity` itself (only when `rawNodes`)
    // or that holds an addChild edge whose scene is `identity`. `scene` is that edge's scene (NULL for a raw
    // node); both NULL when nothing below `from` is `identity`.
    struct Identified {
        RetailActorSceneNode *node = nullptr;
        RetailActorScene *scene = nullptr;
    };
    static Identified identify(const RetailActorSceneNode &from, const void *identity, bool rawNodes);
    void addChild(RetailActorSceneNode *);
    void addChild(const RetailActorGraphReference &);
    bool removeChild(RetailActorSceneNode *);
    // OG-366: the root's addChild 0x273479 of a non-actor root child (RetailSceneRootChild): the child's entry is
    // appended to the root's Children list (root().children(), the same list the actor scenes are in); a child
    // already listed is removed first and appended again (child->remove()). The owner keeps the child alive while
    // it is listed (natively the owner's object, not an addChild grab); it is not visited by actor visibility.
    RetailActorSceneNode &addRootChild(RetailSceneRootChild &);
    // The root's removeChild 0x2731f5 of a listed non-actor child (a reparent's child->remove(), e.g. the sun glow
    // billboard's camera addChild): false when it is not listed.
    bool removeRootChild(RetailSceneRootChild &);
    // The listed entry of a non-actor root child (NULL when it is not a root child).
    RetailActorSceneNode *rootChildEntry(const RetailSceneRootChild &) const;
    // The owner's teardown: the entry unlinked without the mutation guard or a hierarchy notification.
    void releaseRootChild(RetailSceneRootChild &) noexcept;
    // OG-244 nested scene edges (SCENE_GRAPH.md): the ISceneNode operations on ANY parent node,
    // the global root included (the root-only forms above are these with parent = root()).
    //   addChild 0x273479: grab, child->remove(), append, setParent 0x273415 (parent pointer,
    //     flag 0x80, scene manager from the parent), the parent's manager notified, then
    //     child->notifyVisibilityChanged(parent->isVisible()). A NULL child or the parent itself
    //     changes nothing. The child must be a reference (whole scene or moved subtree root).
    //   removeChild 0x2731f5: the child's Parent and SceneManager cleared, its grab dropped, the
    //     entry erased, the parent's manager notified; false (no change) for a non-child.
    //   removeAll 0x273b4d: every child's Parent / SceneManager cleared and grab dropped in list
    //     order, the list cleared, the parent's manager notified (also for an empty list).
    //   remove 0x2728fd: Parent->removeChild(this) when Parent is set.
    // Dropping the last reference of an AUTHORED node (its scene's vectors own it) is unported:
    // removeChild / removeAll of such a child throw before any change.
    void addChild(RetailActorSceneNode &parent, const RetailActorGraphReference &child);
    bool removeChild(RetailActorSceneNode &parent, RetailActorSceneNode *child);
    void removeAll(RetailActorSceneNode &parent);
    void remove(RetailActorSceneNode &node);
    // Literal pointer-only setParent: removes old link, never appends to new.
    // The explicit retained reference and new parent must stay alive.
    void setParent(const RetailActorGraphReference &, RetailActorSceneNode *);
    void inheritSceneManager(RetailActorSceneNode &, RetailActorGraph *ignoredArgument);
    void releaseActor(RetailActorScene &, RetailActorSceneNode *shadow, std::uint8_t originalNodePoolId);
    bool hierarchyChanged() const { return state->hierarchyDirty; }
    void notifyHierarchyChanged() { state->hierarchyDirty = true; }
    void collectAllNodes();
    const std::vector<RetailActorSceneNode *> &collectedNodes() const { return collected; }
    const std::vector<RetailActorSceneNode *> &ordinaryAnimatedNodes() const { return animated; }
    // Genuine late false-pass operation after the original caller's time conversion.
    void lateFrame(std::uint32_t timeMs);
    // OG-358: the root's OnAnimate as CCustomSceneManager::update 0x2d7179 runs it (the game's manager): the root
    // node's ISceneNode::OnAnimate 0x273335 alone, without lateFrame's collectAllNodes rebuild (that is the base
    // CSceneManager::update 0x219b09, which the game's manager overrides). Mutation is refused during the walk.
    void animateRoot(std::uint32_t timeMs);

  private:
    friend class RetailActorSceneNode;
    friend class RetailActorSubtree;
    friend class RetailActorScene;
    static bool removeLink(RetailActorSceneNode &, RetailActorSceneNode *);
    static void assignParent(RetailActorSceneNode &, RetailActorSceneNode *);
    static void inheritManager(RetailActorSceneNode &, RetailActorGraph *ignored);
    static void detachOwnedRoot(RetailActorSceneNode &) noexcept;
    // ~ISceneNode 0x274814's removeAll for a dying scene's nodes: every grabbed (foreign) child
    // edge below `root` is unlinked and dropped; authored children die with their owner vectors.
    // Every visited node with a live SceneManager notifies it (removeAll's unconditional 0x273bb4).
    static void releaseForeignChildren(RetailActorSceneNode &root) noexcept;
    static RetailActorGraphReference takeGrab(RetailActorSceneNode &) noexcept;
    void append(RetailActorSceneNode &parent, const RetailActorGraphReference &);
    // Sets the mutation guard of this graph and of every distinct live manager in `others`.
    class MutationScope;
    RetailActorSubtree &registerShadowImpl(std::shared_ptr<RetailActorScene>, RetailActorSceneNode &,
                                         RetailActorPose *);
    void checkMutation() const;
    void collect(RetailActorSceneNode &);
    std::shared_ptr<RetailActorGraphState> state;
    std::unique_ptr<RetailActorSceneNode> rootNode;
    // Real parent-edge ownership is each grabbed child's own edgeActor / edgeSubtree (the
    // reference its parent's Children entry holds, for every parent). Hierarchy, order, lookup
    // and frame dispatch use the nodes' childNodes.
    std::vector<RetailActorSceneNode *> collected, animated;
    // OG-366: the root Children entries of the non-actor root children (RetailSceneRootChild), listed or not.
    std::vector<std::unique_ptr<RetailActorSceneNode>> rootChildEntries;
    bool framing = false, mutating = false;
};
