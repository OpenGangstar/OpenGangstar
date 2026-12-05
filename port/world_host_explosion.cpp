#include "world_host_explosion.h"

#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_character.h"
#include "retail_collada_animator.h"
#include "retail_game_object_list.h"
#include "retail_level_object.h"
#include "retail_player_object.h"
#include "retail_rocket_object.h"
#include "retail_spawn_point.h"
#include "retail_timeline.h"
#include "retail_vehicle.h"
#include "retail_world_load.h"
#include "world_host_targets.h"

#include <exception>
#include <stdexcept>
#include <string>

namespace {
RetailLevelObject &object(RetailEffectObject value, const char *call) {
    if (!value)
        throw std::logic_error(std::string(call) + " on a NULL LevelObject (the original dereferences it).");
    return *value;
}

// The Character prefix reads (Character +176 / +236, Character::isPlayer): the original reinterprets
// the LevelObject; natively the object must be a Character.
RetailCharacter &character(RetailEffectObject value, const char *call) {
    auto *result = dynamic_cast<RetailCharacter *>(&object(value, call));
    if (!result)
        throw std::logic_error(std::string(call) + " on a LevelObject that is not a Character (the original "
                                                   "reads a Character field it does not have).");
    return *result;
}

RetailActorSceneNode &node(void *value, const char *call) {
    if (!value)
        throw std::logic_error(std::string(call) + " on a NULL ISceneNode (the original calls through it).");
    return *static_cast<RetailActorSceneNode *>(value);
}

// The PhysicsBodyData owner identity a live LevelObject's body record carries (NULL: no body record).
const RetailPhysicsOwnerState *bodyOwner(RetailLevelObject &candidate) {
    if (auto *c = dynamic_cast<RetailCharacter *>(&candidate)) {
        // Character::initPhysic 0x2f4465 / the PlayerTest ctor: {this, getSkinMesh()} over the
        // PhysicAttributes owner identity.
        auto *physics = c->characterPhysics();
        return physics ? &physics->actor().ownerState() : nullptr;
    }
    if (auto *v = dynamic_cast<RetailVehicle *>(&candidate))
        return &v->ownerIdentity(); // Vehicle::Load's Box2DUserInfo owner
    if (auto *r = dynamic_cast<RetailRocketObject *>(&candidate)) {
        // Rocket::launch 0x330015: new PhysicsBodyData(this, FindAMesh(sceneNode)) as the body's user data.
        b2Body *body = r->rocket().body();
        const auto *data = body ? static_cast<const RetailPhysicsBodyData *>(body->GetUserData()) : nullptr;
        return data ? data->owner : nullptr;
    }
    return nullptr;
}
} // namespace

void retailExplosionAnimCallback(RetailTimeline &, void *data) {
    node(data, "ExplosionAnimCallback 0x32f611 callbackData").setVisible(false); // vt+0x50 setVisible(false)
}

RetailWorldExplosion::RetailWorldExplosion(const RetailWorldExplosionOwners &owners) : o(owners) {
    static_assert(RetailWorldExplosionOwners::spawnPoolSize == RetailSpawnPointSystem::poolSize);
    if (!o.gom || !o.player || !o.spawnPool)
        throw std::invalid_argument("RetailWorldExplosion needs the GameObjectManager, Player and SpawnPoint pool owners.");
}

RetailWorldExplosion::~RetailWorldExplosion() {
    // Native lifetime: the explosion timeline's callbackData is this host's scene root. The scene manager
    // root may keep the scene animating after the host is gone, so the callback is detached first (the
    // original's s_explosion lives for the process).
    // Only the timeline restartExplosionTimeline armed on the scene root (a scene without an animator has
    // none; retailFirstAnimatorTimeline would throw out of this destructor).
    if (scene && armed)
        armed->setCallback(nullptr, nullptr);
}

// ---------------------------------------------------------------- b2World::Query and the owners
RetailLevelObject *RetailWorldExplosion::resolveOwner(const RetailPhysicsOwnerState &owner) {
    if (auto *player = o.player())
        if (bodyOwner(*player) == &owner)
            return player;
    if (auto *lists = o.gom()) {
        for (const std::int32_t selector : {0, 1, 2})
            for (auto *entity = lists->first(selector); entity; entity = entity->next())
                if (auto *candidate = dynamic_cast<RetailLevelObject *>(entity))
                    if (bodyOwner(*candidate) == &owner)
                        return candidate;
    }
    if (auto *pool = o.spawnPool())
        for (auto *candidate : *pool)
            if (candidate && bodyOwner(*candidate) == &owner)
                return candidate;
    throw std::logic_error("Explosion::applyExplosionDamage: a PhysicsBodyData owner identity that no live "
                           "LevelObject (the Player, the GameObjectManager lists, the SpawnPoint pool) carries.");
}

std::vector<RetailEffectObject> RetailWorldExplosion::queryOwners(float lowerX, float lowerY, float upperX,
                                                                  float upperY) {
    // 0x32f7d8: PhysicAttributes::s_world->Query(bounds, shapes, 100). Before InitWorld s_world is NULL.
    if (!o.physics.initialised())
        throw std::logic_error("Explosion::applyExplosionDamage 0x32f769 before PhysicAttributes::InitWorld "
                               "(s_world is NULL; the original calls Query through it).");
    return retailExplosionQueryOwners(o.physics.world(), lowerX, lowerY, upperX, upperY,
                                      [this](const RetailPhysicsOwnerState &owner) { return resolveOwner(owner); });
}

// ---------------------------------------------------------------- LevelObject reads and writes
RetailEffectPoint RetailWorldExplosion::objectPosition(RetailEffectObject value) {
    return object(value, "LevelObject vt+0x30 GetPosition").getPosition();
}

void RetailWorldExplosion::objectApplyDamage(RetailEffectObject value, std::int32_t amount, RetailEffectObject source,
                                             bool flag) {
    auto &target = object(value, "LevelObject vt+0x84 applyDamage");
    if (auto *c = dynamic_cast<RetailCharacter *>(&target)) {
        c->applyDamage(amount, source, flag); // NPC 0x2fed91 / PlayerTest 0x30142d
        return;
    }
    if (auto *v = dynamic_cast<RetailVehicle *>(&target)) {
        v->applyDamage(amount); // Vehicle 0x30a2e1 (the source and flag are unread)
        return;
    }
    if (dynamic_cast<RetailRocketObject *>(&target))
        return; // Rocket vtable +0x84: LevelObject::applyDamage 0x2f74fd (`bx lr`)
    throw std::logic_error("LevelObject vt+0x84 applyDamage on a LevelObject class whose vtable slot is not ported "
                           "(only Character, Vehicle and Rocket own Box2D bodies with an owner).");
}

std::int32_t RetailWorldExplosion::objectCategory(RetailEffectObject value) {
    // LevelObject::s_type[objectType (+36)] (ldrb, the 256-entry table).
    return o.tables.category[object(value, "LevelObject::s_type[getObjectType()]").cachedMetatype()];
}

std::uint32_t RetailWorldExplosion::objectFlags240(RetailEffectObject value) {
    return character(value, "Character +236 (movement flags)").flags240();
}

std::int32_t RetailWorldExplosion::objectHealth(RetailEffectObject value) {
    auto &target = object(value, "LevelObject vt+0x50 getHealth");
    if (auto *c = dynamic_cast<RetailCharacter *>(&target))
        return c->getHealth(); // Character 0x2f1475 (+220)
    if (auto *v = dynamic_cast<RetailVehicle *>(&target))
        return v->tuning().health; // Vehicle 0x307b69 (+920)
    if (dynamic_cast<RetailRocketObject *>(&target))
        return 0; // Rocket vtable +0x50: LevelObject::getHealth 0x2f74f1 (`movs r0, #0`)
    throw std::logic_error("LevelObject vt+0x50 getHealth on a LevelObject class whose vtable slot is not ported "
                           "(only Character, Vehicle and Rocket own Box2D bodies with an owner).");
}

std::uint32_t RetailWorldExplosion::objectFlags4(RetailEffectObject value) {
    return object(value, "LevelObject +4").flags(); // 0x32f8fe ldr r3, [r7, #4]
}

void RetailWorldExplosion::storeObjectFlags4(RetailEffectObject value, std::uint32_t flags) {
    object(value, "LevelObject +4 store").storeFlags4(flags); // 0x32f906 str r3, [r7, #4]
}

void *RetailWorldExplosion::objectSceneNode(RetailEffectObject value) {
    auto *scene = object(value, "LevelObject +16 (sceneNode)").sceneNode();
    return scene ? &scene->root() : nullptr;
}

void *RetailWorldExplosion::objectShadowNode(RetailEffectObject value) {
    return character(value, "Character +176 (shadow node)").shadowNode();
}

bool RetailWorldExplosion::objectIsPlayer(RetailEffectObject value) {
    return character(value, "Character::isPlayer 0x2f1999").isPlayer();
}

RetailEffectObject RetailWorldExplosion::lockTarget() { return o.lock.lockTarget(); }

void RetailWorldExplosion::lockClearTarget() { o.lock.lockClearTarget(); }

// ---------------------------------------------------------------- the scene rows
void RetailWorldExplosion::setNodeVisible(void *value, bool visible) {
    node(value, "ISceneNode::setVisible (vt+0x50)").setVisible(visible);
}

void RetailWorldExplosion::loadExplosion(RetailExplosionGlobals &globals) {
    // 0x32f672: `if (s_explosion) return`.
    if (globals.explosion)
        return;
    // 0x32f684: constructScene("./p_explosion_00.bdae", true, &DefaultFactory): one CResFileManager load,
    // a fresh scene over CColladaFactory's nodes (collada::CSceneNode, the particle systems), then the
    // constructScene(true) animator tail (constructAnimator() const and root->addAnimator).
    if (!resource)
        resource = RetailActorLoadedResource::load(o.files, sceneName);
    std::shared_ptr<RetailActorScene> built;
    try {
        built = std::make_shared<RetailActorScene>(resource, RetailActorNodeFactory::colladaDefault);
    } catch (const std::exception &e) {
        throw std::runtime_error(std::string("CColladaDatabase::constructScene(\"") + sceneName +
                                 "\", true, DefaultFactory) 0x297e44: " + e.what());
    }
    o.animators.attachSceneAnimator(*built, sceneName);
    // 0x32f68a: s_explosion = the scene (its construction reference is never dropped).
    scene = built;
    auto &root = scene->root();
    globals.explosion = &root;
    setRetailActorMaterialFlag(root, 2, false);  // 0x32f68e SetMaterialFlag(s_explosion, 2, false)
    setRetailActorMaterialFlag(root, 16, true);  // 0x32f698 SetMaterialFlag(s_explosion, 16, true)
    setRetailActorMaterialType(root, 13);        // 0x32f6a0 SetMaterialType(s_explosion, 13)
    root.setVisible(false);                      // 0x32f6ac vt+0x50 setVisible(false)
    // 0x32f6ae..0x32f6c8: Application device (+0x24) getSceneManager (vt+0x24) getRootSceneNode (vt+0x94)
    // vt+0x6c addChild(s_explosion).
    o.graph.addChild(RetailActorGraph::reference(scene));
}

void RetailWorldExplosion::setNodePosition(void *value, const RetailEffectPoint &position) {
    node(value, "ISceneNode::setPosition (vt+0xb4)").setPosition(position);
}

void RetailWorldExplosion::updateNodeAbsolutePosition(void *value, bool recursive) {
    node(value, "ISceneNode::updateAbsolutePosition (vt+0xd0)").updateAbsolutePosition(recursive);
}

void RetailWorldExplosion::setMaterialFlag(void *value, std::uint32_t flag, bool enabled) {
    setRetailActorMaterialFlag(node(value, "GS3DStuff::SetMaterialFlag 0x2dc0ed"), flag, enabled);
}

bool RetailWorldExplosion::restartExplosionTimeline(void *value) {
    // 0x32f71a: (*getAnimators().begin())->getTimelineCtrl() (vt+0x44); an empty list throws.
    auto &target = node(value, "ISceneNode::getAnimators 0x272915");
    auto *timeline = retailFirstAnimatorTimeline(target);
    if (!timeline)
        return false;
    timeline->setLoop(false);              // 0x32f734 vt+0x40 setLoop(false)
    timeline->jumpTo(timeline->startTime()); // 0x32f73e vt+0xc jumpTo(+0x10)
    // 0x32f746 / 0x32f748: callbackData (+0xc) = s_explosion, callback (+8) = ExplosionAnimCallback.
    timeline->setCallback(&retailExplosionAnimCallback, &target);
    if (scene && &target == &scene->root())
        armed = timeline;
    return true;
}
