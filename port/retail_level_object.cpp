#include "retail_level_object.h"

#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_batch_grid.h"
#include "retail_collada_animator.h"
#include "retail_scene.h"
#include "retail_timeline.h"
#include "retail_visibility.h"
#include "retail_world_resources.h"

#include <stdexcept>

namespace {
// GS3DStuff::SetMaterialFlag 0x2dc0ed (root, 2 / 4 / 16, true), each recursive over the subtree:
// LevelObject::Load 0x3170d2 / 0x3170dc / 0x3170ea, grabSceneNode 0x316c8e / 0x316c98 / 0x316ca2 and
// showHighlight 0x316d54 / 0x316d5e / 0x316d68 (OG-263 FOG.md "LevelObject material flags"; the
// preview's per-state mirror is cityLevelObjectMaterialFlags).
void setLevelObjectMaterialFlags(RetailActorSceneNode &root) {
    setRetailActorMaterialFlag(root, 2, true);
    setRetailActorMaterialFlag(root, 4, true);
    setRetailActorMaterialFlag(root, 16, true);
}
} // namespace

RetailLevelObjectTables::RetailLevelObjectTables() {
    category[0] = -1; // Retail .data image: only entry 0 is initialized.
    poolId[0] = noPool;
}

void RetailLevelObjectTables::setup() {
    category.fill(-1);
    poolId.fill(noPool);
    minimum.fill(0);
}

RetailLevelObject::RetailLevelObject(RetailLevelObjectWorld &world) : owners(world) {}

RetailLevelObject::~RetailLevelObject() {
    // D2 step 2 (Application->device->getSceneManager(), result discarded) has
    // no native effect. Step 3: return a pooled highlight; field NOT cleared.
    if (highlightPoolId != RetailLevelObjectTables::noPool && highlight)
        owners.pools.drop(highlightPoolId, highlight);
    // Step 4. Direct (non-virtual) dropSceneNode, which repeats the highlight
    // return; the OG-103 pool answers a double return with a defined false.
    if (scene) {
        if (poolId() != RetailLevelObjectTables::noPool)
            RetailLevelObject::dropSceneNode();
        else
            releaseConstructedScene(); // remove() then IReferenceCounted::drop.
    }
    // A scene still held here after a false pooled drop keeps the original
    // graph edge (the original leaks its reference); the native construction
    // reference is released with the members, which is memory only.
    ownedName.reset();       // Step 5: delete[] name.
    physicAttributes.reset(); // Step 6: ~PhysicAttributes + delete.
}

void RetailLevelObject::releaseConstructedScene() noexcept {
    // Non-pooled D2 path. A pool-owned scene here means the type's pool was
    // reset after the grab (tables setup mid-level); its owner is the pool, so
    // only the original remove() is reproduced, never a drop of its reference.
    // ISceneNode::remove 0x2728fd (vt+0x78): `if (Parent) Parent->removeChild(this)` from ANY parent: the
    // global root, or a node of another scene (a Rocket under the RPG's rocket_dummy_gun-node, OG-212).
    if (scene)
        owners.graph.remove(scene->root());
    constructed.reset();
}

RetailActorScene *RetailLevelObject::grabSceneNode(std::int32_t id, void ***params) {
    const auto pool = poolId();
    if (pool == RetailLevelObjectTables::noPool || scene)
        return scene;
    auto *grabbed = owners.pools.grab(pool, this, id, params);
    // Checked native deviation: the original dereferences NULL at 0x316c70.
    if (!grabbed)
        throw std::runtime_error("SceneNodeManager::grab returned no scene for a LevelObject pool.");
    scene = grabbed;
    auto &root = scene->root();
    root.setPosition({0, 0, 0});
    root.updateAbsolutePosition(false);
    setLevelObjectMaterialFlags(root);
    root.setVisible(true);
    return scene;
}

const RetailLevelObjectHighlights &RetailLevelObjectHighlightHost::highlightTables() {
    throw std::logic_error("LevelObject::s_highlights / s_highlightsIcons (LevelObject::loadHighlights 0x316a85): "
                           "this highlight host owns no highlight tables.");
}

void RetailLevelObject::showHighlight(std::int32_t requested) {
    if (requested >= 0) {
        // 0x316d16..0x316d2a: both table reads precede every test. The tables are .bss NULL until
        // loadHighlights; an index past them reads beyond the new[] block. Both throw (checked).
        const auto &tables = owners.highlights.highlightTables();
        if (!tables.loaded)
            throw std::runtime_error("LevelObject::showHighlight 0x316d1e: s_highlights / s_highlightsIcons are NULL "
                                     "(LevelObject::loadHighlights 0x316a85 has not run).");
        const auto index = static_cast<std::size_t>(requested);
        if (index >= tables.icons.size() || index >= tables.pools.size())
            throw std::out_of_range("LevelObject::showHighlight 0x316d20: the highlight index is past "
                                    "s_highlightsIcons / s_highlights.");
        icon = tables.icons[index]; // +44
        const std::int32_t pool = tables.pools[index];
        if (highlight || !scene)
            return; // 0x316d2c / 0x316d38
        // 0x316d3a SceneNodeManager::getInstance, 0x316d46 grab(pool, NULL, 0, NULL); 0x316d4c the
        // pool's low byte to +48, 0x316d4e the result to +20.
        auto *grabbed = owners.pools.grab(pool, nullptr, 0, nullptr);
        highlightPoolId = static_cast<std::uint8_t>(pool);
        highlight = grabbed;
        if (!grabbed)
            throw std::runtime_error("LevelObject::showHighlight 0x316d54: GS3DStuff::SetMaterialFlag 0x2dc0ed of the "
                                     "NULL SceneNodeManager::grab result (the original dereferences NULL).");
        auto &root = grabbed->root();
        setLevelObjectMaterialFlags(root); // 0x316d54 / 0x316d5e / 0x316d68
        // 0x316d78 sceneNode vt+0x6c addChild(highlight): the grab is the pool node's reference.
        owners.graph.addChild(scene->root(), RetailActorGraph::reference(owners.pools.sceneReference(pool, *grabbed)));
        root.setVisible(true); // 0x316d82 vt+0x50
        // 0x316d86 getAnimators 0x272915, list head word 0 -> entry +8: the first animator; vt+0x44
        // getTimelineCtrl, then vt+0x40 setLoop(true). Neither the list nor the controller is tested.
        auto *timeline = retailFirstAnimatorTimeline(root);
        if (!timeline)
            throw std::runtime_error("LevelObject::showHighlight 0x316d9a: ITimelineController::setLoop of a NULL "
                                     "getTimelineCtrl (the original dereferences NULL).");
        timeline->setLoop(true);
        // 0x316d9c..0x316dbe: a stack matrix4 (memset, then [0]/[5]/[10]/[15] = 1.0f and the
        // identity byte +0x40 = 1) passed to vt+0x44 setRelativeTransformation 0x274185, byte included.
        root.setRelativeTransformation({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, true);
        root.updateAbsolutePosition(false); // 0x316dca vt+0xd0
        return;
    }
    if (!highlight)
        return;
    highlight->root().setVisible(false);
    if (highlightPoolId == RetailLevelObjectTables::noPool)
        return;
    if (scene)
        owners.highlights.removeChild(*scene, *highlight);
    if (owners.pools.drop(highlightPoolId, highlight))
        highlight = nullptr;
}

void RetailLevelObject::dropSceneNode() {
    const auto pool = poolId();
    if (pool == RetailLevelObjectTables::noPool || !scene)
        return;
    if (highlight && highlightPoolId != RetailLevelObjectTables::noPool)
        showHighlight(-1);
    scene->root().setVisible(false);
    if (owners.pools.drop(pool, scene)) {
        scene = nullptr; // Only a genuinely pooled scene can be returned.
        constructed.reset();
    }
}

void RetailLevelObject::setupSceneNode(int, RetailActorScene &, int, void **) {}
void RetailLevelObject::warmUp() {}
void RetailLevelObject::onSpawn() { flags4 |= 0x81; }
void RetailLevelObject::onDespawn() { flags4 &= ~std::uint32_t(1); }
void RetailLevelObject::setSpawnType(std::int32_t) {}
std::int32_t RetailLevelObject::getSpawnType() { return owners.tables.category[metatypeByte]; }
// LevelObject::GetSpeed 0x2f1431: ldr r0, =0x00000000; bx lr.
float RetailLevelObject::getSpeed() const { return 0.0f; }

void RetailLevelObject::clearPhotographed() {}

void RetailLevelObject::setPosition(const std::array<float, 3> &position) {
    if (!scene)
        return;
    scene->root().setPosition(position);
    scene->root().updateAbsolutePosition(false);
}

void RetailLevelObject::setRotationEuler(const std::array<float, 3> &degrees) {
    if (!scene)
        return;
    scene->root().setRotation(retailLevelObjectRotation(degrees));
}

RetailSceneQuaternion retailLevelObjectRotation(const std::array<float, 3> &degrees) {
    constexpr float radians = 0.017453292f; // Original float multiply (LevelObject SetRotation(vector3d) 0x316bc5).
    return retailSceneEulerQuaternion(degrees[0] * radians, degrees[1] * radians, degrees[2] * radians);
}

void retailLevelObjectSceneState(RetailActorSceneNode &root, const std::array<float, 3> &scale, std::uint32_t flags4) {
    setLevelObjectMaterialFlags(root);
    setRetailActorColor(root, 0xff000000u, 3);
    setRetailActorColor(root, 0xffffffffu, 0);
    setRetailActorColor(root, 0xffffffffu, 1);
    setRetailActorColor(root, 0xffffffffu, 2);
    root.setScale(scale);
    root.setVisible((flags4 & 3) == 3);
    root.updateAbsolutePosition(false);
}

void RetailLevelObject::setRotation(const RetailSceneQuaternion &rotation) {
    if (scene)
        scene->root().setRotation(rotation);
}

RetailActorHeadingPoint RetailLevelObject::getPosition() {
    // Original GetPosition0x31684d calls scene vt+0xb8 getAbsolutePosition with
    // an sret buffer and no NULL check: the CACHED absolute translation (the
    // shared value path retailActorCachedPosition, ACTOR_FLOOR.md), not the
    // relative translation. Matrices are not refreshed first.
    if (!scene)
        throw std::runtime_error("LevelObject position requires its current scene.");
    const auto &absolute = scene->root().absolute();
    return {absolute[12], absolute[13], absolute[14]};
}

RetailActorHeadingPoint RetailLevelObject::getRight() {
    // GetRight0x317855: scene vt+0x38 getAbsoluteTransformation, then the
    // first column with each sign bit flipped (adds 0x80000000). No NULL check.
    if (!scene)
        throw std::runtime_error("LevelObject GetRight requires its current scene.");
    const auto &m = scene->root().absolute();
    return {-m[0], -m[1], -m[2]};
}

RetailActorHeadingPoint RetailLevelObject::getFront() {
    // GetFront0x31782d: the same with the second column (M[4..6]).
    if (!scene)
        throw std::runtime_error("LevelObject GetFront requires its current scene.");
    const auto &m = scene->root().absolute();
    return {-m[4], -m[5], -m[6]};
}

void RetailLevelObject::setFlags(std::uint32_t value) { flags4 = value; }

void RetailLevelObject::releasePhysics() noexcept { physicAttributes.reset(); }

void RetailLevelObject::update(std::int32_t) {
    if (poolId() == RetailLevelObjectTables::noPool)
        return;
    if (scene) {
        if (!(flags4 & 2))
            dropSceneNode();
    } else if (flags4 & 2) {
        grabSceneNode(0, nullptr);
    }
}

void RetailLevelObject::enable() {
    flags4 &= ~std::uint32_t(0x400);
    if (flags4 & 1)
        return;
    flags4 |= 3;
    if (poolId() != RetailLevelObjectTables::noPool && !scene)
        grabSceneNode(0, nullptr);
    if (scene)
        scene->root().setVisible(true);
    // A Load-preselected, never-linked object is accepted by remove (executed
    // original no-op); a never-loaded object (NULL list) throws where the
    // original faults.
    owners.gom.remove(*this);
    owners.gom.add(*this, 0);
    owners.gom.addGameObjectOfType(owners.tables.category[metatypeByte]);
}

void RetailLevelObject::disable() {
    if (!(flags4 & 1))
        return;
    if (owners.targets.player().refersTo(*this)) {
        owners.targets.player().setRaw(nullptr); // Raw Character::SetTarget(0).
        if (owners.targets.lock().targets(*this)) // Fresh Lock+4 read.
            owners.targets.lock().setTarget(nullptr);
    }
    flags4 &= ~std::uint32_t(0x403);
    if (scene) {
        scene->root().setVisible(false);
        if (poolId() != RetailLevelObjectTables::noPool)
            dropSceneNode();
    }
    owners.gom.remove(*this);
    owners.gom.add(*this, 2);
    owners.gom.removeGameObjectOfType(getSpawnType());
    setSpawnType(owners.tables.category[metatypeByte]);
    clearPhotographed();
}

void RetailLevelObject::setName(std::string_view value) {
    if (value.find('\0') != std::string_view::npos)
        throw std::runtime_error("Embedded NUL in LevelObject name.");
    ownedName.emplace(value); // Old name released; metatype cache is kept.
}

std::int32_t RetailLevelObject::metatype() {
    if (metatypeByte == unresolvedMetatype) {
        // Original passes the name to GetMetatypeFromName0x315a41 unchecked.
        if (!ownedName)
            throw std::runtime_error("LevelObject metatype lookup requires a name.");
        metatypeByte = static_cast<std::uint8_t>(owners.metatypes.find(*ownedName));
    }
    return metatypeByte;
}

void RetailLevelObject::replaceScene(std::shared_ptr<RetailActorScene> next) {
    // Original overwrites the scene pointer without remove/drop (OG-106
    // executed), so a prior scene keeps its graph edge. Native adaptation:
    // only the construction reference is released (memory only).
    scene = next.get();
    constructed = std::move(next);
}

void RetailLevelObject::load(CityGameObjectBasic data, RetailLevelObjectFactory &factory) {
    auto &list = owners.gom.getObjectList(data.objectFields[1]);
    // Checked native precondition: re-Loading a LINKED object into another list
    // makes the original's later Remove corrupt both lists (OG-106 executed).
    if (linked() && objectList() != &list)
        throw std::runtime_error("Load would reselect another list for a linked LevelObject.");
    auto &tables = owners.tables;
    // Step 1. Native adaptation: the previous name is released, not leaked.
    ownedName = std::move(data.name);
    selector = data.objectFields[1];
    flags4 = static_cast<std::uint32_t>(data.objectFields[0]);
    metatypeByte = static_cast<std::uint8_t>(metatype()); // Stored a second time.
    icon = data.objectFields[3];
    const auto type = metatypeByte;
    // Step 2: only the first Load of a metatype fills its table entries.
    if (tables.category[type] == -1) {
        tables.category[type] = data.objectType;
        tables.minimum[type] = static_cast<std::uint8_t>(data.poolSize);
    }
    // Step 3.
    if (!data.model.empty()) {
        if (!data.node.empty()) {
            replaceScene(factory.constructNode(data.model, data.node));
        } else if (flags4 & 0x200) {
            const int pool = owners.pools.findOrCreatePool(data.model, tables.minimum[type], &factory);
            if (pool < 0 || pool >= RetailLevelObjectTables::noPool)
                throw std::runtime_error("Scene pool id exceeds the original byte domain.");
            tables.poolId[type] = static_cast<std::uint8_t>(pool);
        } else {
            replaceScene(factory.constructScene(data.model));
        }
    }
    // Step 4 (nodeName delete[] is the string's own release).
    setPosition(data.position);
    setRotationEuler(data.rotation);
    // Step 5, applied to the prior scene too when sceneName is empty.
    if (scene) {
        auto &root = scene->root();
        retailLevelObjectSceneState(root, data.scale, flags4); // OG-431: shared with CityRender's gun scenes
        // Root addChild: grab, remove from the old parent, append at the end.
        if (constructed)
            owners.graph.attachActor(constructed);
        else
            owners.graph.addChild(&root);
    }
    // Step 6: preselect only; insertion is the manager's Add.
    if (!linked())
        preselectList(&list);
    setSpawnType(tables.category[type]);
}

void RetailLevelObject::preflightDestroy() const {
    if (weak_from_this().use_count() != 1)
        throw std::runtime_error(
            "LevelObject destruction rejected: not solely owned by its manager (active target lease).");
}

void RetailLevelObject::adoptPhysics(std::unique_ptr<RetailLevelObjectPhysics> value) {
    if (!value)
        throw std::invalid_argument("Missing PhysicAttributes owner.");
    if (physicAttributes)
        throw std::logic_error("LevelObject already owns PhysicAttributes.");
    physicAttributes = std::move(value);
}

void RetailLevelObject::attachHighlight(std::uint8_t pool, RetailActorScene &node) {
    if (highlight)
        throw std::logic_error("LevelObject already has a highlight.");
    highlightPoolId = pool;
    highlight = &node;
}

// ---------------------------------------------------------------- OG-350: isVisibleOnScreen 0x31696d
bool retailLevelObjectIsVisibleOnScreen(RetailActorSceneNode *skinMesh,
                                        const std::function<const RetailVisibilityFrustum &()> &viewFrustum) {
    if (!skinMesh) // 0x31697a
        return false;
    const RetailVisibilityFrustum &frustum = viewFrustum(); // 0x31697e..0x31698e (before the box)
    const auto &box = skinMesh->transformedBoundingBox();    // 0x316996 vt+0x34
    return retailBatchFrustumIntersects(frustum, RetailBatchBox{box[0], box[1]}); // 0x3169a2 GOT +0xc10
}
