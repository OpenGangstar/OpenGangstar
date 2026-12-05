#include "retail_lock.h"

#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_billboard.h"
#include "retail_character.h"
#include "retail_collada_animator.h"
#include "retail_timeline.h"
#include "retail_vehicle.h"

#include <cstdint>
#include <optional>
#include <string>

namespace {
// libgcc __aeabi_f2iz (__fixsfsi, the PLT import of Lock::render 0x2fd382): truncation toward zero,
// NaN -> 0, out-of-range values (the infinities of a zero getMaxHealth included) saturate.
std::int32_t f2iz(float value) {
    if (value != value)
        return 0;
    if (value >= 2147483648.0f)
        return 2147483647;
    if (value < -2147483648.0f)
        return -2147483647 - 1;
    return static_cast<std::int32_t>(value);
}
} // namespace

std::int32_t retailLevelObjectHealth(RetailLevelObject &object) {
    if (auto *character = dynamic_cast<RetailCharacter *>(&object))
        return character->getHealth(); // Character::getHealth 0x2f1475 (NPC and PlayerTest keep it)
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object))
        return vehicle->tuning().health; // Vehicle::getHealth 0x307b69 (+0x398)
    return 0;                            // LevelObject::getHealth 0x2f74f1 `movs r0, #0`
}

std::int32_t retailLevelObjectMaxHealth(RetailLevelObject &object) {
    if (auto *character = dynamic_cast<RetailCharacter *>(&object))
        return character->getMaxHealth(); // Character::getMaxHealth 0x2f146d
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object))
        return vehicle->tuning().maxHealth; // Vehicle::getMaxHealth 0x307b61 (+0x394)
    return 0;                               // LevelObject::getMaxHealth 0x2f74ed `movs r0, #0`
}


RetailLock::RetailLock(const RetailLockWorld &world, RetailGameBillboardFactory &factory, const std::string &name)
    : tables(world.tables), timer(world.timer) {
    // +4 = NULL (the member initializer). device->getVideoDriver() (vt+0x18) is
    // CIrrDeviceStub::getVideoDriver 0x1dea21, a field read whose result is unused.
    // CColladaDatabase::constructScene(name, &factory) 0x297ddc: CResFileManager::load, then
    // constructScene(true) const 0x297d8d: the scene (CGameBillboardFactory::createScene 0x2fc25d
    // makes the CustomBillboardSceneNode root, hidden by its setParent(NULL)) and the animator tail
    // (constructAnimator() const, root->addAnimator, drop), all in the factory (OG-235).
    auto constructed = factory.constructScene(name);
    auto &root = constructed->root();
    billboardState = &factory.billboard(*constructed);
    scene = constructed;

    // setLength(1000) 0x2f7a55: with a non-empty animator list (+8, 0x2f7a60) whose first animator's
    // getTimelineCtrl (vt+0x44) is non-NULL, timeline->setLoop(+0x1fd) (vt+0x40) and +0x204 =
    // getCurrentClipLength() (vt+0x34); otherwise +0x204 = 1000.
    std::optional<std::uint32_t> clipLength;
    if (root.animatorCount()) {
        if (auto *timeline = retailFirstAnimatorTimeline(root)) {
            timeline->setLoop(billboardState->loops());
            clipLength = static_cast<std::uint32_t>(timeline->currentClipLength());
        }
    }
    billboardState->setLength(1000, clipLength);

    // setChildrenMaterialType(node, 14) 0x2f7c71 (OG-234: each material's SMaterial +4 type through
    // ISceneNode::setMaterialType 0x2729b9, no notifyMaterialChanged; the mesh child's +0x155 is still
    // set from its construction, so its first registration caches type 14's transparent pass), then
    // setChildrenMaterialFlag(node, flag, false) 0x2f7ca9 for 0x80, 0x100, 0x200 and 0x2 (each the
    // node's materials, then every child).
    setRetailActorChildrenMaterialType(root, 14);
    for (const std::uint32_t flag : {0x80u, 0x100u, 0x200u, 0x2u})
        setRetailActorMaterialFlag(root, flag, false);

    // smgr->getRootSceneNode() (vt+0x94)->addChild(node) (vt+0x6c), then billboard->drop(): the
    // scene-root edge is the only remaining reference; Lock keeps the raw +8 word.
    world.graph.attachActor(std::move(constructed));

    // +0 = device->getTimer() (vt+0x38)->getRealTime() (CTimer vt+0x8, 0x1deb81).
    creationTime = timer.getRealTime();
    // ~CGameBillboardFactory 0x2fceb1 of the stack factory: the native factory is the
    // RetailLockInstance's (it owns the billboard state).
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

// ISceneNode::setVisible 0x27305d through the billboard's +0x64 subobject (vt+0x50): the node's
// visibility and the CustomBillboardSceneNode state's copy of it (the same ISceneNode word).
void RetailLock::setBillboardVisible(bool value) {
    auto &root = billboardScene().root();
    billboardState->setVisible(value);
    root.setVisible(value);
}

void RetailLock::render() {
    // 0x2fd298: ldr r0, [r0, #4]; cmp r0, #0; beq (return).
    if (!targetIdentity)
        return;
    auto &object = *target();
    // 0x2fd2a0..0x2fd2a8: vt+0x50 getHealth; ble (signed) <= 0.
    if (retailLevelObjectHealth(object) <= 0) {
        // 0x2fd328..0x2fd33c: setTarget(NULL) 0x2fd205, then the shared tail with setVisible(false).
        setTarget(nullptr);
        setBillboardVisible(false);
        // billboard vt+0x24: CustomBillboardSceneNode::render 0x2f7a21 (`bx lr`).
        return;
    }
    // 0x2fd2aa..0x2fd2bc: Application::GetInstance()->device (+0x24)->getTimer() (vt+0x38)->getRealTime() (vt+0x8).
    const std::uint32_t now = timer.getRealTime();
    const std::uint32_t start = creationTime;
    auto &root = billboardScene().root();
    if (now >= start + 750u) { // 0x2fd2c0..0x2fd2c6: +0 + 0x2ee, bhs (unsigned, the sum wraps)
        if (now >= start + 1000u) {
            // 0x2fd300..0x2fd306 bhs to 0x2fd2d2: +0 = a second getTimer()->getRealTime().
            creationTime = timer.getRealTime();
        } else {
            // 0x2fd308..0x2fd326: setColor(billboard, billboard +0x64, SColor 0xffffffff) 0x2f7ce9.
            setRetailActorColor(root, 0xffffffffu, 0);
        }
    } else if (now < start + 1000u) { // 0x2fd2c8..0x2fd2d0: +0 + 1000, blo
        // 0x2fd33e..0x2fd3a2: health, then maxHealth (both virtual reads, in this order), the soft-float
        // (1.0f - (float)health / (float)maxHealth) * 255.0f, __aeabi_f2iz, the low byte v; SColor bytes
        // {v, ~v, 0, 0xff} (B, G, R, A): 0xff000000 | (255 - v) << 8 | v.
        const std::int32_t health = retailLevelObjectHealth(object);
        const std::int32_t maximum = retailLevelObjectMaxHealth(object);
        const float ratio = static_cast<float>(health) / static_cast<float>(maximum);
        const std::uint32_t v = static_cast<std::uint32_t>(f2iz((1.0f - ratio) * 255.0f)) & 0xffu;
        setRetailActorColor(root, 0xff000000u | ((~v & 0xffu) << 8) | v, 0);
    } else {
        // now < +0 + 750 but >= +0 + 1000 (only when +0 + 750 does not wrap and +0 + 1000 does).
        creationTime = timer.getRealTime();
    }
    // 0x2fd2e2..0x2fd2f6: billboard +0x64 setVisible(true), then billboard vt+0x24 render (empty).
    setBillboardVisible(true);
}

RetailLockInstance::RetailLockInstance(const RetailLockWorld &owners) : world(owners), factory(owners.files, owners.animators) {}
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

void RetailLockInstance::render() { getInstance().render(); }

void RetailLockInstance::activateBillboardAnimation() { getInstance().billboard().activateAnimation(); }
