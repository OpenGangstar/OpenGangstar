#include "retail_lock.h"

#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_billboard.h"
#include "retail_collada_animator.h"
#include "retail_timeline.h"

#include <cstdint>
#include <optional>
#include <string>


RetailLock::RetailLock(const RetailLockWorld &world, RetailGameBillboardFactory &factory, const std::string &name)
    : tables(world.tables) {
    // +4 = NULL (the member initializer). device->getVideoDriver() (vt+0x18) is
    // CIrrDeviceStub::getVideoDriver 0x1dea21, a field read whose result is unused.
    // CColladaDatabase::constructScene(name, &factory) 0x297ddc: CResFileManager::load, then
    // constructScene(true) const 0x297d8d: the scene (CGameBillboardFactory::createScene 0x2fc25d
    // makes the CustomBillboardSceneNode root, hidden by its setParent(NULL)), then
    // constructAnimator() const 0x297c51 (CGameBillboardFactory inherits CColladaFactory::
    // createAnimator 0x29d395) and, when it returns an animator, root->addAnimator (vt+0x7c) and drop.
    auto constructed = factory.constructScene(name);
    rootAnimator = world.animators.constructAnimator(name);
    auto &root = constructed->root();
    if (rootAnimator)
        root.addAnimator(rootAnimator);
    if (root.animatorCount() != (rootAnimator ? 1u : 0u))
        throw RetailLockError("Lock::Lock: the billboard root has animators constructScene did not attach.");
    billboardState = &factory.billboard(*constructed);
    scene = constructed;

    // setLength(1000) 0x2f7a55: with a first animator whose getTimelineCtrl (vt+0x44) is
    // non-NULL, timeline->setLoop(+0x1fd) (vt+0x40) and +0x204 = getCurrentClipLength() (vt+0x34);
    // otherwise +0x204 = 1000.
    std::optional<std::uint32_t> clipLength;
    if (rootAnimator) {
        if (const auto &timeline = rootAnimator->timeline()) {
            timeline->setLoop(billboardState->loops());
            clipLength = static_cast<std::uint32_t>(timeline->currentClipLength());
        }
    }
    billboardState->setLength(1000, clipLength);

    // setChildrenMaterialType(node, 14) 0x2f7c71, then setChildrenMaterialFlag(node, flag, false)
    // 0x2f7ca9 for 0x80, 0x100, 0x200 and 0x2 (each the node's materials, then every child).
    setChildrenMaterialType(root, 14);
    for (const std::uint32_t flag : {0x80u, 0x100u, 0x200u, 0x2u})
        setRetailActorMaterialFlag(root, flag, false);

    // smgr->getRootSceneNode() (vt+0x94)->addChild(node) (vt+0x6c), then billboard->drop(): the
    // scene-root edge is the only remaining reference; Lock keeps the raw +8 word.
    world.graph.attachActor(std::move(constructed));

    // +0 = device->getTimer() (vt+0x38)->getRealTime() (CTimer vt+0x8, 0x1deb81).
    creationTime = world.timer.getRealTime();
    // ~CGameBillboardFactory 0x2fceb1 of the stack factory: the native factory is the
    // RetailLockInstance's (it owns the billboard state).
}

// CustomBillboardSceneNode::setChildrenMaterialType 0x2f7c71: ISceneNode::setMaterialType 0x2729b9
// on the node (for each getMaterial(i) of getMaterialCount() (vt+0x94 / +0x98): a different type
// is stored at SMaterial +4 and the dirty word +0x58 gets bit 0), then every child recursively.
// RetailActorMaterial has no type word (its CityMaterial::mode is the decoded type and has no
// writer), so the stored type lives in this Lock's record; the dirty bit is the material's own.
void RetailLock::setChildrenMaterialType(RetailActorSceneNode &node, std::uint32_t type) {
    for (std::size_t i = 0; i < node.materialCount(); ++i) {
        auto &material = *node.materialOwner(i);
        auto found = types.find(&material);
        if (found == types.end())
            found = types.emplace(&material, static_cast<std::uint32_t>(material.current().mode)).first;
        if (found->second != type) {
            found->second = type;
            material.state().dirtyFlags |= 1u;
        }
    }
    for (auto *child : node.children())
        setChildrenMaterialType(*child, type);
}

std::uint32_t RetailLock::materialType(const RetailActorMaterial &material) const {
    const auto found = types.find(&material);
    return found != types.end() ? found->second : static_cast<std::uint32_t>(material.current().mode);
}

RetailActorScene &RetailLock::billboardScene() const {
    auto live = scene.lock();
    if (!live)
        throw RetailLockError("Lock billboard is no longer retained by the scene root.");
    return *live;
}

RetailLevelObject *RetailLock::target() const {
    if (targetIdentity && targetLease.expired())
        throw RetailLockError("Expired nonnull Lock target (the original reads a dangling LevelObject*).");
    return targetIdentity;
}

bool RetailLock::targets(const RetailTargetEntity &object) const {
    if (!targetIdentity)
        return false;
    const auto live = targetLease.lock();
    return live && static_cast<const RetailTargetEntity *>(live.get()) == &object;
}

// CustomBillboardSceneNode::setParent 0x2f79e5 with the ISceneNode setVisible (vt+0x50) it makes:
// a new non-NULL parent is stored, arms the animation and shows the node; the same parent does
// nothing; NULL clears the parent and hides the node.
void RetailLock::setBillboardParent(RetailActorSceneNode *node) {
    const auto identity = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(node));
    const bool visibilityCall = !node || billboardState->parent() != identity;
    auto &root = billboardScene().root();
    billboardState->setParent(identity);
    parent = node;
    if (visibilityCall)
        root.setVisible(billboardState->visible());
}

void RetailLock::setTarget(RetailLevelObject *object) {
    std::weak_ptr<RetailLevelObject> lease;
    if (object) {
        lease = object->weak_from_this();
        if (lease.expired())
            throw RetailLockError("Lock::setTarget requires a canonical LevelObject owned by one std::shared_ptr.");
    }
    auto &root = billboardScene().root(); // +8: read by setScale / +0x20c and by setParent.
    targetIdentity = object;              // +4 = target
    targetLease = lease;
    if (!object) {
        setBillboardParent(nullptr);
        return;
    }
    // s_type[target byte +0x24]: the raw table read (not the virtual getSpawnType).
    if (tables.category[object->cachedMetatype()] == 3) {
        root.setScale({2.f, 2.f, 2.f}); // ISceneNode vt+0xa4, {2.0f} x3 (0x2fd28c)
        billboardState->setParentOffsetZ(100);
    } else {
        root.setScale({1.f, 1.f, 1.f}); // {1.0f} x3 (0x2fd288)
        billboardState->setParentOffsetZ(0);
    }
    auto *targetScene = object->sceneNode(); // LevelObject +0x10
    setBillboardParent(targetScene ? &targetScene->root() : nullptr);
}

RetailLockInstance::RetailLockInstance(const RetailLockWorld &owners) : world(owners), factory(owners.files) {}
RetailLockInstance::~RetailLockInstance() = default;

RetailLock &RetailLockInstance::getInstance() {
    if (!lock)
        lock = std::make_unique<RetailLock>(world, factory, retailLockSceneName); // Lock(name, NULL, true)
    return *lock;
}

void RetailLockInstance::clean() { lock.reset(); }

void RetailLockInstance::setTarget(const std::shared_ptr<RetailTargetEntity> &entity) {
    auto &current = getInstance();
    RetailLevelObject *object = nullptr;
    if (entity) {
        object = dynamic_cast<RetailLevelObject *>(entity.get());
        if (!object)
            throw RetailLockError("Lock::setTarget takes a LevelObject; the target entity is not one.");
    }
    current.setTarget(object);
}

bool RetailLockInstance::targets(const RetailTargetEntity &object) { return getInstance().targets(object); }

void RetailLockInstance::activateBillboardAnimation() { getInstance().billboard().activateAnimation(); }
