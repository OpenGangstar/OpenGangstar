#include "retail_actor_graph.h"
#include "retail_actor_pose.h"

#include <algorithm>
#include <array>
#include <functional>
#include <initializer_list>
#include <set>
#include <stdexcept>

// OG-244: the mutation guard of this graph and of every distinct live manager an edge operation
// touches (old parent's, new parent's). Reentrant mutation stays unsupported.
class RetailActorGraph::MutationScope {
  public:
    MutationScope(RetailActorGraph &self, std::initializer_list<RetailActorGraph *> others) {
        try {
            add(&self);
            for (auto *other : others)
                add(other);
        } catch (...) {
            release();
            throw;
        }
    }
    ~MutationScope() { release(); }
    MutationScope(const MutationScope &) = delete;
    MutationScope &operator=(const MutationScope &) = delete;

  private:
    void add(RetailActorGraph *graph) {
        if (!graph || std::find(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(count), graph) !=
                          held.begin() + static_cast<std::ptrdiff_t>(count))
            return;
        graph->checkMutation();
        graph->mutating = true;
        held[count++] = graph;
    }
    void release() noexcept {
        for (std::size_t i = 0; i < count; ++i)
            held[i]->mutating = false;
        count = 0;
    }
    std::array<RetailActorGraph *, 3> held{};
    std::size_t count = 0;
};

RetailActorSceneNode &RetailActorGraphReference::root() const {
    if (actor)
        return actor->root();
    if (subtree)
        return subtree->root();
    throw std::logic_error("Empty retained actor graph reference.");
}
RetailActorSubtree::~RetailActorSubtree() {
    if (!rootNode)
        return;
    RetailActorGraph::detachOwnedRoot(*rootNode);
    RetailActorGraph::releaseForeignChildren(*rootNode);
    for (auto &node : liveNodes)
        node->detachAnimators();
    liveMeshes.clear();
    liveNodes.clear();
}
RetailActorGraph::RetailActorGraph()
    : state(std::make_shared<RetailActorGraphState>()), rootNode(new RetailActorSceneNode) {
    rootNode->runtimeType = 0x72676d73;
    rootNode->manager = this;
    rootNode->managerState = state;
}
RetailActorGraph::~RetailActorGraph() {
    mutating = true;
    rootNode->detachAnimators();
    // Last edge references die while the real global parent/manager still exist.
    while (!rootNode->childNodes.empty())
        removeLink(*rootNode, rootNode->childNodes.front());
}
void RetailActorGraph::checkMutation() const {
    if (framing || mutating)
        throw std::logic_error("Reentrant graph mutation during frame/ownership transfer is unsupported.");
}
RetailActorGraphReference RetailActorGraph::edgeReference(const RetailActorSceneNode &node) {
    RetailActorGraphReference reference;
    reference.actor = node.edgeActor;
    reference.subtree = node.edgeSubtree;
    return reference;
}
RetailActorGraph::Identified RetailActorGraph::identify(const RetailActorSceneNode &from, const void *identity,
                                                       bool rawNodes) {
    if (!identity)
        return {};
    for (auto *child : from.children()) {
        if (rawNodes && child == identity)
            return {child, nullptr};
        if (child->edgeGrabbed())
            if (auto *scene = edgeReference(*child).actorScene(); scene == identity)
                return {child, scene};
        if (const auto found = identify(*child, identity, rawNodes); found.node)
            return found;
    }
    return {};
}
RetailActorGraphReference RetailActorGraph::reference(std::shared_ptr<RetailActorScene> actor) {
    if (!actor)
        throw std::invalid_argument("A scene reference requires an actual live owner.");
    RetailActorGraphReference reference;
    reference.actor = std::move(actor);
    return reference;
}
RetailActorGraphReference RetailActorGraph::takeGrab(RetailActorSceneNode &node) noexcept {
    RetailActorGraphReference grab;
    grab.actor = std::move(node.edgeActor);
    grab.subtree = std::move(node.edgeSubtree);
    node.edgeActor.reset();
    node.edgeSubtree.reset();
    return grab;
}
RetailActorGraphReference RetailActorGraph::retain(RetailActorSceneNode &node) const {
    // The grab of the node's current parent edge (any parent: the global root or a node of
    // another scene), i.e. a genuine extra reference on the edge's owner.
    if (auto reference = edgeReference(node))
        return reference;
    throw std::logic_error("Node is not an actual retained actor/subtree root; extract its ownership first.");
}
void RetailActorGraph::inheritManager(RetailActorSceneNode &node, RetailActorGraph *ignored) {
    if (!node.parentNode)
        throw std::logic_error("Original manager inheritance requires a real parent.");
    node.manager = node.parentNode->sceneManager();
    node.managerState = node.parentNode->managerState;
    for (auto *child : node.childNodes)
        inheritManager(*child, ignored);
    // All supported default Player/root/ordinary/skin nodes use literal empty
    // ISceneNode::onChangedSceneManager0x217311. Cameras are not constructed.
}
void RetailActorGraph::assignParent(RetailActorSceneNode &node, RetailActorSceneNode *parent) {
    for (auto *ancestor = parent; ancestor; ancestor = ancestor->parentNode)
        if (ancestor == &node)
            throw std::logic_error("Cyclic original actor hierarchy is unsupported.");
    if (node.parentNode)
        removeLink(*node.parentNode, &node);
    node.parentNode = parent;
    node.flags |= 0x80;
    if (parent && node.manager != parent->sceneManager())
        inheritManager(node, node.manager);
}
bool RetailActorGraph::removeLink(RetailActorSceneNode &parent, RetailActorSceneNode *child) {
    const auto found = std::find(parent.childNodes.begin(), parent.childNodes.end(), child);
    if (found == parent.childNodes.end())
        return false;
    auto *manager = parent.sceneManager();
    child->parentNode = nullptr;
    child->manager = nullptr;
    child->managerState.reset();
    // Original drop (removeChild 0x2731f5 at 0x273238) precedes linked-record erasure and
    // hierarchy notification, for every parent. This may destroy the actual detached
    // resources/actor before this erase; an authored child holds no grab and drops nothing.
    { const auto dropped = takeGrab(*child); }
    parent.childNodes.erase(found);
    if (manager)
        manager->notifyHierarchyChanged();
    return true;
}
void RetailActorGraph::detachOwnedRoot(RetailActorSceneNode &root) noexcept {
    if (!root.parentNode)
        return;
    // An unlinked pointer-only setParent is a borrowed-parent domain. Avoid
    // dereferencing an expired manager during native failure cleanup.
    if (root.manager && root.managerState.expired()) {
        root.parentNode = nullptr;
        root.manager = nullptr;
        return;
    }
    try {
        removeLink(*root.parentNode, &root);
    } catch (...) {
        std::terminate();
    }
    root.parentNode = nullptr;
    root.manager = nullptr;
    root.managerState.reset();
}
void RetailActorGraph::append(RetailActorSceneNode &parent, const RetailActorGraphReference &reference) {
    if (!reference)
        return; // addChild(NULL) 0x273480
    auto retained = reference; // The original grab BEFORE remove protects identity.
    auto &child = retained.root();
    if (&child == rootNode.get() || &child == &parent)
        return; // addChild(this) 0x273484
    checkMutation();
    if (child.manager && child.managerState.expired())
        throw std::logic_error("Expired borrowed scene manager before reparent.");
    if (parent.manager && parent.managerState.expired())
        throw std::logic_error("Expired borrowed scene manager of the new parent.");
    // The original links any parent without a test; a cycle (the child an ancestor of its new
    // parent) is outside the supported domain and refused before any change.
    for (auto *ancestor = &parent; ancestor; ancestor = ancestor->parentNode)
        if (ancestor == &child)
            throw std::logic_error("Cyclic original actor hierarchy is unsupported.");
    auto *old = child.parentNode ? child.parentNode->sceneManager() : nullptr;
    MutationScope scope(*this, {old, parent.sceneManager()});
    parent.childNodes.reserve(parent.childNodes.size() + 1);
    // 0x27349c child->remove() (vt+0x78); 0x2734a2..0x2734cc the Children entry appended at the
    // tail, holding the grab; 0x2734d2 setParent; 0x2734e6 the parent's manager (+0x118) vt+0xc0;
    // 0x273502 child vt+0x100 with the parent's isVisible (+0x12c).
    if (child.parentNode)
        removeLink(*child.parentNode, &child);
    parent.childNodes.push_back(&child);
    child.edgeActor = retained.actor;
    child.edgeSubtree = retained.subtree;
    assignParent(child, &parent);
    if (auto *manager = parent.sceneManager())
        manager->notifyHierarchyChanged();
    child.notifyVisibilityChanged(parent.effectiveVisible);
}
void RetailActorGraph::attachActor(std::shared_ptr<RetailActorScene> actor) {
    if (!actor)
        throw std::invalid_argument("Global actor registration requires an actual live owner.");
    RetailActorGraphReference reference;
    reference.actor = std::move(actor);
    append(*rootNode, reference);
}
RetailActorSubtree &RetailActorGraph::registerShadow(RetailActorScene &actor, RetailActorSceneNode &shadow) {
    checkMutation();
    const auto active = retain(actor.root());
    if (active.actor.get() != &actor)
        throw std::logic_error("Shadow requires its genuine active actor owner.");
    return registerShadow(active.actor, shadow);
}
RetailActorSubtree &RetailActorGraph::registerShadow(std::shared_ptr<RetailActorScene> actor,
                                                     RetailActorSceneNode &shadow) {
    return registerShadowImpl(std::move(actor), shadow, nullptr);
}
RetailActorSubtree &RetailActorGraph::registerShadow(std::shared_ptr<RetailActorScene> actor,
                                                     RetailActorSceneNode &shadow, RetailActorPose &pose) {
    return registerShadowImpl(std::move(actor), shadow, &pose);
}
RetailActorSubtree &RetailActorGraph::registerShadowImpl(std::shared_ptr<RetailActorScene> actor,
                                                       RetailActorSceneNode &shadow, RetailActorPose *pose) {
    checkMutation();
    if (!actor)
        throw std::invalid_argument("Shadow registration requires its genuine retained actor owner.");
    if (auto *previous = actor->root().sceneManager(); previous && previous != this)
        previous->checkMutation();
    if (shadow.childNodes.empty() || !shadow.childNodes.front()->runtimeMesh ||
        shadow.childNodes.front()->runtimeMesh->skin())
        throw std::logic_error("Authored ordinary shadow needs its genuine first mesh child.");
    if (pose) {
        if (!pose->boundTo(*actor))
            throw std::logic_error("Shadow pose must belong to this genuine live actor.");
        bool actualTarget = false;
        for (std::size_t i = 0; i < pose->bindingCount(); ++i)
            actualTarget = actualTarget || pose->target(i) == &shadow;
        if (!actualTarget)
            throw std::logic_error("Bound shadow must be an actual target of the supplied plain pose.");
    }
    auto owned = actor->extractOrdinarySubtree(shadow, pose);
    // The legacy standalone operation includes its layer setup. Character's
    // bound-pose path already writes that actual child before color/flags.
    if (!pose) owned->root().childNodes.front()->setRenderingLayer(1);
    RetailActorGraphReference reference;
    reference.subtree = std::move(owned);
    append(*rootNode, reference);
    return *reference.subtree;
}
void RetailActorGraph::addChild(RetailActorSceneNode *child) {
    if (!child || child == rootNode.get())
        return;
    append(*rootNode, retain(*child));
}
void RetailActorGraph::addChild(const RetailActorGraphReference &child) { append(*rootNode, child); }
RetailActorSceneNode *RetailActorGraph::rootChildEntry(const RetailSceneRootChild &child) const {
    for (const auto &entry : rootChildEntries)
        if (entry->rootChildOwner == &child)
            return entry->parentNode == rootNode.get() ? entry.get() : nullptr;
    return nullptr;
}
RetailActorSceneNode &RetailActorGraph::addRootChild(RetailSceneRootChild &child) {
    checkMutation();
    RetailActorSceneNode *entry = nullptr;
    for (const auto &owned : rootChildEntries)
        if (owned->rootChildOwner == &child)
            entry = owned.get();
    if (!entry) {
        rootChildEntries.emplace_back(new RetailActorSceneNode);
        entry = rootChildEntries.back().get();
        entry->rootChildOwner = &child;
    }
    MutationScope scope(*this, {});
    rootNode->childNodes.reserve(rootNode->childNodes.size() + 1);
    // addChild 0x273479 on the root: child->remove() (0x27349c), the Children entry appended at the tail
    // (0x2734a2..0x2734cc), setParent 0x273415 (parent pointer, flag 0x80, the root's manager), the manager
    // notified (0x2734e6). The child's own visibility stays its owner's (no actor visibility propagation).
    if (entry->parentNode)
        removeLink(*entry->parentNode, entry);
    rootNode->childNodes.push_back(entry);
    assignParent(*entry, rootNode.get());
    notifyHierarchyChanged();
    return *entry;
}
bool RetailActorGraph::removeRootChild(RetailSceneRootChild &child) {
    checkMutation();
    auto *entry = rootChildEntry(child);
    if (!entry)
        return false;
    MutationScope scope(*this, {});
    return removeLink(*rootNode, entry); // removeChild 0x2731f5: Parent / SceneManager cleared, erased, notified
}
void RetailActorGraph::releaseRootChild(RetailSceneRootChild &child) noexcept {
    for (auto it = rootChildEntries.begin(); it != rootChildEntries.end(); ++it) {
        auto &entry = **it;
        if (entry.rootChildOwner != &child)
            continue;
        if (entry.parentNode) {
            auto &siblings = entry.parentNode->childNodes;
            siblings.erase(std::remove(siblings.begin(), siblings.end(), &entry), siblings.end());
        }
        // A stale collected snapshot must not keep the entry.
        collected.erase(std::remove(collected.begin(), collected.end(), &entry), collected.end());
        animated.erase(std::remove(animated.begin(), animated.end(), &entry), animated.end());
        rootChildEntries.erase(it);
        return;
    }
}
bool RetailActorGraph::removeChild(RetailActorSceneNode *child) { return removeChild(*rootNode, child); }
void RetailActorGraph::addChild(RetailActorSceneNode &parent, const RetailActorGraphReference &child) {
    append(parent, child);
}
bool RetailActorGraph::removeChild(RetailActorSceneNode &parent, RetailActorSceneNode *child) {
    checkMutation();
    const auto found = std::find(parent.childNodes.begin(), parent.childNodes.end(), child);
    if (found == parent.childNodes.end())
        return false; // the Children loop ends without a match: no drop, no notification
    if (!child->edgeGrabbed() && !child->rootChildOwner) // OG-366: a non-actor root child's owner keeps it
        throw std::logic_error("ISceneNode::removeChild 0x2731f5 of the authored node '" + child->uid() +
                               "': its drop would free a node its scene's vectors own (unported).");
    MutationScope scope(*this, {parent.sceneManager()});
    return removeLink(parent, child);
}
void RetailActorGraph::removeAll(RetailActorSceneNode &parent) {
    checkMutation();
    for (auto *child : parent.childNodes)
        if (!child->edgeGrabbed() && !child->rootChildOwner)
            throw std::logic_error("ISceneNode::removeAll 0x273b4d of '" + parent.uid() + "' with the authored child '" +
                                   child->uid() + "': its drop would free a node its scene's vectors own (unported).");
    auto *manager = parent.sceneManager();
    MutationScope scope(*this, {manager});
    // 0x273b5a..0x273b7e: per entry, Parent (+0xec) and SceneManager (+0x118) cleared, then the
    // drop; the list freed after the loop (0x273b8a); the manager notified (0x273bb4).
    for (std::size_t i = 0; i < parent.childNodes.size(); ++i) {
        auto *child = parent.childNodes[i];
        child->parentNode = nullptr;
        child->manager = nullptr;
        child->managerState.reset();
        const auto dropped = takeGrab(*child);
    }
    parent.childNodes.clear();
    if (manager)
        manager->notifyHierarchyChanged();
}
void RetailActorGraph::remove(RetailActorSceneNode &node) {
    if (node.parentNode) // 0x272906
        removeChild(*node.parentNode, &node); // Parent vt+0x70
}
void RetailActorGraph::releaseForeignChildren(RetailActorSceneNode &node) noexcept {
    for (std::size_t i = 0; i < node.childNodes.size();) {
        auto *child = node.childNodes[i];
        if (!child->edgeGrabbed()) {
            releaseForeignChildren(*child);
            ++i;
            continue;
        }
        child->parentNode = nullptr;
        child->manager = nullptr;
        child->managerState.reset();
        node.childNodes.erase(node.childNodes.begin() + static_cast<std::ptrdiff_t>(i));
        const auto dropped = takeGrab(*child); // may destroy that scene here, as the original drop
    }
    // removeAll 0x273b4d notifies the node's SceneManager (+0x118) unconditionally (0x273bb4),
    // also for an authored node without nested children: the descendants of a removed scene root
    // keep the manager removeChild 0x2731f5 cleared only on the root, so a scene that dies after
    // its removal (a host's last construction reference) marks the manager's hierarchy dirty.
    if (node.manager && !node.managerState.expired())
        node.manager->notifyHierarchyChanged();
}
void RetailActorGraph::setParent(const RetailActorGraphReference &retained, RetailActorSceneNode *parent) {
    checkMutation();
    if (!retained)
        throw std::invalid_argument("setParent requires an actual retained owner.");
    if (parent && parent != rootNode.get())
        throw std::logic_error("Generic external borrowed parent is outside the global-root domain.");
    auto keepAlive = retained;
    if (keepAlive.root().parentNode) {
        if (auto *previous = keepAlive.root().parentNode->sceneManager(); previous && previous != this)
            previous->checkMutation();
    }
    assignParent(keepAlive.root(), parent);
}
void RetailActorGraph::inheritSceneManager(RetailActorSceneNode &node, RetailActorGraph *ignored) {
    checkMutation();
    inheritManager(node, ignored);
}
void RetailActorGraph::releaseActor(RetailActorScene &actor, RetailActorSceneNode *shadow,
                                    std::uint8_t poolId) {
    checkMutation();
    if (actor.root().parentNode != rootNode.get() || actor.root().edgeActor.get() != &actor)
        throw std::logic_error("Actor is not attached to this genuine global root.");
    if (shadow && (shadow->parentNode != rootNode.get() || !shadow->edgeSubtree))
        throw std::logic_error("Actor shadow must be its actual independently retained global subtree.");
    if (shadow && poolId == 0xff)
        removeChild(shadow);
    // Do not retain/copy the actor owner here. The last actual parent edge may
    // free the remaining pose graph, independently of a pooled shadow edge.
    removeChild(&actor.root());
}
void RetailActorGraph::collect(RetailActorSceneNode &node) {
    if (node.rootChildOwner) {
        // OG-366: a non-actor root child's own collectAllNodes 0x219535 visit (its entry stands for its subtree).
        const auto entered = node.rootChildOwner->collect();
        if (entered.listed)
            collected.push_back(&node);
        if (entered.animated)
            animated.push_back(&node);
        return;
    }
    const auto type = node.type();
    if (type != 0x79746d65 && type != 0x796d6d64 && type != 0x6e656164 && type != 0x72676d73)
        collected.push_back(&node);
    if (node.animatorCount())
        animated.push_back(&node);
    for (auto *child : node.childNodes)
        collect(*child);
}
void RetailActorGraph::collectAllNodes() {
    if (!state->hierarchyDirty)
        return;
    collected.clear();
    animated.clear();
    collect(*rootNode);
    state->hierarchyDirty = false;
}
void RetailActorGraph::lateFrame(std::uint32_t time) {
    checkMutation();
    collectAllNodes();
    animateRoot(time);
}
void RetailActorGraph::animateRoot(std::uint32_t time) {
    checkMutation();
    framing = true;
    try {
        rootNode->onAnimate(time);
    } catch (...) {
        framing = false;
        throw;
    }
    framing = false;
}
