#include "world_host_visibility.h"

#include "retail_actor_scene.h"
#include "retail_batch_grid.h"
#include "retail_character.h"
#include "retail_game_object_manager.h"
#include "retail_level_object_kinds.h"
#include "retail_lock.h"
#include "retail_player_object.h"
#include "retail_spawn_point.h"
#include "retail_vehicle.h"
#include "retail_weapon_effects.h"
#include "world_host_boundary.h"
#include "world_host_explosion.h"
#include "world_host_gs3d.h"
#include "world_host_npc_combat.h"

#include <stdexcept>
#include <string>

namespace {
// irr::scene::ESNT_MESH ('mesh'): smgr->addMeshSceneNode's CMeshSceneNode (Trail::CreateMeshSceneNode
// 0x348cfd).
constexpr std::uint32_t meshSceneNodeType = 0x6873656d;
} // namespace

RetailWorldVisibilityHost::RetailWorldVisibilityHost(const RetailWorldVisibilityOwners &owners) : o(owners) {
    if (!o.world || !o.stream || !o.spawnPoints || !o.manager || !o.player || !o.boundary || !o.lock)
        throw std::invalid_argument("RetailWorldVisibilityHost needs every GS3DStuff::updateVisibility owner.");
}

RetailWorldVisibilityHost::~RetailWorldVisibilityHost() = default;

// GS3DStuff::load step 4: BuildRootNodes 0x2dbbc9 hid roots.hiddenNodes (setVisible(false)) and moved
// the billboard roots under the scene root; SetVisibility(city, true) then showed again every node of
// the city subtree whose getMaterialCount() is not 0 (GS3DStuff::SetVisibility: the mesh / skinned
// CColladaMeshSceneNodes; a LODSceneNode keeps ISceneNode's 0), so the billboard roots and the LOD
// roots stay hidden. The compile drawAll detached the registered CColladaMeshSceneNodes. Bound at the
// first query after both exist.
void RetailWorldVisibilityHost::bindCity() const {
    const auto *world = o.world();
    const auto *stream = o.stream();
    if (!world || !stream)
        throw std::logic_error("GS3DStuff::updateVisibility 0x2dd7e1 before GS3DStuff::load step 4 built the city "
                               "graph and its batches.");
    if (city == world)
        return;
    const auto count = world->graph.size();
    shown.assign(count, 1);
    std::vector<std::uint8_t> billboard(count, 0);
    for (const auto node : world->roots.billboardNodes)
        billboard.at(node) = 1;
    for (const auto node : world->roots.hiddenNodes) {
        const auto type = world->graph.at(node).type;
        const bool materials = type == retailVisibilityMeshType || type == retailVisibilitySkinType;
        if (billboard[node] || !materials)
            shown[node] = 0;
    }
    detached.assign(count, 0);
    for (const auto node : stream->registeredNodes)
        detached.at(node) = 1;
    city = world;
    dynamics.clear();
}

std::uint32_t RetailWorldVisibilityHost::cityNodes() const {
    bindCity();
    return static_cast<std::uint32_t>(city->graph.size());
}

const RetailVisibilityWorld &RetailWorldVisibilityHost::cityWorld() const {
    bindCity();
    return *city;
}

const RetailBatchCityStream &RetailWorldVisibilityHost::cityStream() const {
    bindCity();
    return *o.stream();
}

std::uint32_t RetailWorldVisibilityHost::add(Kind kind, const void *object) const {
    Dynamic entry{kind, object};
    if (kind == Kind::actor)
        for (const auto *at = static_cast<const RetailActorSceneNode *>(object); at; at = at->parent())
            if (const auto *scene = at->rootScene()) {
                entry.scene = scene->recordLifetime();
                entry.ownedByScene = true;
                break;
            }
    dynamics.push_back(std::move(entry));
    return cityNodes() + static_cast<std::uint32_t>(dynamics.size());
}

const RetailWorldVisibilityHost::Dynamic &RetailWorldVisibilityHost::dynamic(std::uint32_t node) const {
    const auto n = cityNodes();
    if (node <= n || node - n - 1 >= dynamics.size())
        throw std::out_of_range("GS3DStuff::updateVisibility: scene node identity " + std::to_string(node) +
                                " is not one of this pass.");
    return dynamics[node - n - 1];
}

RetailActorSceneNode *RetailWorldVisibilityHost::actorNode(std::uint32_t node) const {
    const auto n = cityNodes();
    if (node <= n || node - n - 1 >= dynamics.size())
        return nullptr;
    const auto &entry = dynamics[node - n - 1];
    return entry.kind == Kind::actor ? static_cast<RetailActorSceneNode *>(const_cast<void *>(entry.object)) : nullptr;
}

bool RetailWorldVisibilityHost::actorDestroyed(std::uint32_t node) const {
    const auto n = cityNodes();
    if (node <= n || node - n - 1 >= dynamics.size())
        return false;
    const auto &entry = dynamics[node - n - 1];
    return entry.ownedByScene && entry.scene.expired();
}

RetailWorldVisibilityHost::NodeClass RetailWorldVisibilityHost::nodeClass(std::uint32_t node) const {
    const auto n = cityNodes();
    if (node < n)
        return NodeClass::city;
    if (node == n)
        return NodeClass::bulletManager;
    switch (dynamic(node).kind) {
    case Kind::skyBox:
        return NodeClass::skyBox;
    case Kind::sunGlow:
        return NodeClass::sunGlow;
    case Kind::trail:
        return NodeClass::trail;
    case Kind::actor:
        return NodeClass::actor;
    }
    throw std::logic_error("Unknown RetailWorldVisibilityHost dynamic kind.");
}

const RetailTrailMeshNode *RetailWorldVisibilityHost::trailNode(std::uint32_t node) const {
    const auto n = cityNodes();
    if (node <= n || node - n - 1 >= dynamics.size())
        return nullptr;
    const auto &entry = dynamics[node - n - 1];
    return entry.kind == Kind::trail ? static_cast<const RetailTrailMeshNode *>(entry.object) : nullptr;
}

std::optional<std::uint32_t> RetailWorldVisibilityHost::actor(RetailActorSceneNode *node) const {
    if (!node)
        return std::nullopt;
    return add(Kind::actor, node);
}

std::optional<std::uint32_t> RetailWorldVisibilityHost::scene(RetailActorScene *value) const {
    return value ? actor(&value->root()) : std::nullopt;
}

// Trail +68: the CMeshSceneNode Trail::CreateMeshSceneNode built (the boundary's trail mesh node).
std::optional<std::uint32_t> RetailWorldVisibilityHost::trail(const void *value) const {
    if (!value)
        return std::nullopt;
    auto *boundary = o.boundary();
    if (boundary)
        for (const auto &mesh : boundary->trailMeshes())
            if (mesh.trail == value)
                return add(Kind::trail, &mesh);
    throw std::logic_error("Trail +68: a Vehicle wheel trail with no Trail::CreateMeshSceneNode 0x348cfd node.");
}

// ---------------------------------------------------------------- ISceneNode queries
std::uint32_t RetailWorldVisibilityHost::type(std::uint32_t node) const {
    const auto n = cityNodes();
    if (node < n)
        return city->graph[node].type;
    if (node == n)
        return retailVisibilityUnknownType; // BulletTraceManager: ISceneNode::getType ESNT_UNKNOWN
    const auto &entry = dynamic(node);
    switch (entry.kind) {
    case Kind::skyBox:
        return retailVisibilitySkyBoxType;
    case Kind::trail:
        return meshSceneNodeType;
    case Kind::actor:
        return static_cast<const RetailActorSceneNode *>(entry.object)->type();
    case Kind::sunGlow:
        break;
    }
    throw std::logic_error("GS3DStuff::updateVisibility only pushes the sun glow billboard (+4); it never reads "
                           "its type.");
}

bool RetailWorldVisibilityHost::visible(std::uint32_t node) const {
    const auto n = cityNodes();
    if (node < n)
        return shown[node] != 0;
    if (node > n) {
        const auto &entry = dynamic(node);
        if (entry.kind == Kind::actor)
            return static_cast<const RetailActorSceneNode *>(entry.object)->locallyVisible();
        if (entry.kind == Kind::trail)
            return static_cast<const RetailTrailMeshNode *>(entry.object)->trail->visible();
    }
    throw std::logic_error("GS3DStuff::updateVisibility never reads IsVisible of the bullet manager, sky box or sun "
                           "glow.");
}

void RetailWorldVisibilityHost::setVisible(std::uint32_t node, bool value) {
    const auto n = cityNodes();
    if (node < n) {
        shown[node] = value ? 1 : 0;
        return;
    }
    if (node > n) {
        const auto &entry = dynamic(node);
        if (entry.kind == Kind::actor) {
            static_cast<RetailActorSceneNode *>(const_cast<void *>(entry.object))->setVisible(value);
            return;
        }
        // AddRenderables(ESNT_ANY) reaches a trail node only after its IsVisible answered true; the
        // trail's visibility is Trail's own (RetailTrail::visible), and setVisible(true) leaves it.
        if (entry.kind == Kind::trail &&
            static_cast<const RetailTrailMeshNode *>(entry.object)->trail->visible() == value)
            return;
    }
    throw std::logic_error("GS3DStuff::updateVisibility: setVisible of a node whose visibility it never changes "
                           "(bullet manager, sky box, sun glow, or a hidden trail).");
}

std::vector<std::uint32_t> RetailWorldVisibilityHost::children(std::uint32_t node) const {
    const auto n = cityNodes();
    std::vector<std::uint32_t> result;
    if (node < n) {
        for (const auto child : city->graph[node].children)
            if (!detached[child])
                result.push_back(child);
        return result;
    }
    if (node == n)
        return result; // BulletTraceManager has no children (it renders its traces itself)
    const auto &entry = dynamic(node);
    if (entry.kind == Kind::actor) {
        // Copy before numbering: add() grows `dynamics`, which holds `entry`.
        const auto nodes = static_cast<const RetailActorSceneNode *>(entry.object)->children();
        for (auto *child : nodes)
            result.push_back(add(Kind::actor, child));
    }
    return result; // CSkyBoxSceneNode / CMeshSceneNode (trail): no children
}

// ---------------------------------------------------------------- the pass's other callees
void RetailWorldVisibilityHost::updateSpawnPoint(std::int32_t spawn, std::uint32_t elapsedMs) {
    auto *spawnPoints = o.spawnPoints();
    if (!spawnPoints)
        throw std::logic_error("SpawnPoint::Update 0x307781 before GameObjectManager::Setup built the SpawnPoints.");
    spawnPoints->point(static_cast<std::size_t>(spawn)).update(static_cast<std::int32_t>(elapsedMs));
}

RetailGs3dCollisionBodies &RetailWorldVisibilityHost::collisionBodies(const char *call) const {
    auto *bodies = o.collisionBodies ? o.collisionBodies() : nullptr;
    if (!bodies)
        throw std::logic_error(std::string("GS3DStuff::updateVisibility 0x2dd7e1 ") + call +
                               ": no CreateStaticBodies 0x2ddf79 CollisionBodyDefs are bound to the visibility host "
                               "(GS3DStuff::load step 4 builds them).");
    return *bodies;
}

// 0x2dda52..0x2ddaf8: b2World::DestroyBody of every body of a CollisionBodyDef that left the query.
void RetailWorldVisibilityHost::destroyCollisionBodies(std::int32_t collision) {
    collisionBodies("b2World::DestroyBody").destroy(collision);
}

// 0x2ddd0e..0x2ddd72: b2World::CreateBody + b2Body::CreateShape of every definition of a newly
// queried CollisionBodyDef.
void RetailWorldVisibilityHost::createCollisionBodies(std::int32_t collision) {
    collisionBodies("b2World::CreateBody + CreateShape").create(collision);
}

// One list-0 object as the 0x2ddb56..0x2ddbae loop reads it.
RetailVisibilityObject RetailWorldVisibilityHost::objectNodes(RetailLevelObject &object) const {
    RetailVisibilityObject view;
    // LevelObject::s_type[byte +0x24] (0x2ddb68..0x2ddb72): the table, not the vt+0x24 override. A Vehicle answers
    // that one with its spawn type, 11 for a SpawnPoint's parked car and every car the Player has driven (OG-670).
    view.category = object.levelCategory();
    view.sceneNode = scene(object.sceneNode());    // +16
    view.shadowNode = scene(object.highlightNode()); // +20
    if (auto *item = dynamic_cast<RetailItem *>(&object))
        view.itemBillboard = scene(item->billboard()); // +84
    if (auto *character = dynamic_cast<RetailCharacter *>(&object))
        view.vehicleNode = actor(character->shadowNode()); // +176
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object)) {
        const auto &pooled = vehicle->pooledScene();
        view.characterNode = actor(pooled.shadow);            // +672
        view.characterNode816 = scene(pooled.repairGlass);    // +816
        view.characterNode896 = scene(pooled.repairLight);    // +896
        for (std::size_t k = 0; k < 4; ++k)
            view.weaponNodes[k] = trail(vehicle->tireTrails()[k]); // +796 + 4k -> Trail +68
    }
    return view;
}

// Read after the spawn updates and the body destruction (0x2ddb2e..), in the original's order.
RetailVisibilityDynamic RetailWorldVisibilityHost::dynamicScene() {
    bindCity();
    dynamics.clear();
    RetailVisibilityDynamic out;
    if (o.explosion.explosion)
        out.explosion = actor(&o.parts.explosionNode(o.explosion.explosion));
    if (o.combat.bloodSplash)
        out.bloodSplash = actor(&o.parts.bloodSplashNode(o.combat.bloodSplash));
    // GameObjectManager::GetFirst(0) .. next.
    if (auto *manager = o.manager())
        for (auto *entity = manager->first(0); entity; entity = entity->next()) {
            auto *object = dynamic_cast<RetailLevelObject *>(entity);
            if (!object)
                throw std::logic_error("GameObjectManager list 0 holds an entity that is not a LevelObject.");
            out.objects.push_back(objectNodes(*object));
        }
    auto *boundary = o.boundary();
    if (!boundary)
        throw std::logic_error("GS3DStuff::updateVisibility before the session boundary exists.");
    // GS3DStuff::s_sunGlow ? s_sunGlow + 4 : NULL.
    if (boundary->sunGlowNode().created)
        out.sunGlow = add(Kind::sunGlow, &boundary->sunGlowNode());
    if (const auto &sky = boundary->skyBoxNode())
        out.skyBox = add(Kind::skyBox, sky->sky);
    if (boundary->bulletManager())
        out.bulletManager = cityNodes();
    if (auto *player = o.player()) {
        out.playerNode20 = scene(player->sceneNode()); // PlayerTest +20 (Character's LevelObject +16)
        out.playerNode180 = actor(player->shadowNode()); // PlayerTest +180 (Character +176)
    }
    out.lockBillboard = actor(&o.lock().getInstance().billboardScene().root()); // Lock::getInstance()->billboard
    if (o.explosion.explosion) // Explosion::getExplosionNode 0x32f625: s_explosion
        out.explosionNode = actor(&o.parts.explosionNode(o.explosion.explosion));
    // s_bulletManager's impacts (+0x2f4 .. 8 scenes).
    const auto &impacts = boundary->bulletImpacts();
    for (std::size_t i = 0; i < out.impacts.size() && i < impacts.size(); ++i)
        out.impacts[i] = scene(impacts[i].get());
    out.lights = city->lights; // GS3DStuff::lightsNodes (getSceneNodesFromType(ESNT_LIGHT))
    return out;
}

// ---------------------------------------------------------------- OG-274: the statics' scene nodes
RetailWorldVisibilityNodes::RetailWorldVisibilityNodes(const RetailWorldVisibilityPartOwners &owners) : o(owners) {
    if (!o.explosion || !o.combat)
        throw std::invalid_argument("RetailWorldVisibilityNodes needs the K15 Explosion and K18 combat owners.");
}

// Explosion::getExplosionNode 0x32f625 / updateVisibility's s_explosion read: loadExplosion 0x32f68a stored
// the K15 host's scene root there.
RetailActorSceneNode &RetailWorldVisibilityNodes::explosionNode(void *explosion) {
    auto *host = o.explosion();
    if (!host)
        throw std::logic_error("Explosion::s_explosion read with no K15 RetailWorldExplosion (Explosion::loadExplosion "
                               "0x32f668's owner) composed.");
    const auto &scene = host->explosionScene();
    if (!scene || explosion != &scene->root())
        throw std::logic_error("Explosion::s_explosion is not the scene Explosion::loadExplosion 0x32f668 built.");
    return scene->root();
}

// Character::m_bloodSplash: showBloodSplash 0x2f30d5's SceneNodeManager grab (the K18 host's).
RetailActorSceneNode &RetailWorldVisibilityNodes::bloodSplashNode(void *bloodSplash) {
    auto *host = o.combat();
    if (!host)
        throw std::logic_error("Character::m_bloodSplash read with no K18 RetailWorldCharacterCombat "
                               "(Character::showBloodSplash 0x2f30d5's host) composed.");
    return host->bloodSplashScene(bloodSplash, "GS3DStuff::updateVisibility 0x2dd7e1 Character::m_bloodSplash").root();
}
