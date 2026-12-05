#pragma once

// OG-211 (HOST_INVENTORY.md cluster K15): RetailWorldExplosion, the production RetailExplosionHost: the
// callees of Explosion::loadExplosion 0x32f669 / drawExplosion 0x32f6dd / applyExplosionDamage 0x32f769
// (Explosion.cpp; the bodies themselves are retail_weapon_effects.cpp retailDrawExplosion /
// retailApplyExplosionDamage, OG-143) over the world's native owners. RetailWorldSession composes it
// (explosionHost()); the application's RetailExplosionHost facade forwards every row to it.
//
// The node identity (`void *node`) of every scene row is a RetailActorSceneNode: the explosion scene's
// root (Explosion::s_explosion, RetailExplosionGlobals::explosion), a LevelObject's scene root (+16) or a
// Character's shadow node (+176). ISceneNode is a single class in the original, so the rows are uniform.
//
// Native owners:
//   queryOwners               b2World::Query over PhysicAttributes::s_world (retailExplosionQueryOwners);
//                             PhysicsBodyData::owner (the LevelObject) is natively the owner's
//                             RetailPhysicsOwnerState identity, resolved here to the live LevelObject
//                             whose body record names it (resolveOwner)
//   objectPosition            LevelObject vt+0x30 GetPosition (RetailLevelObject::getPosition)
//   objectApplyDamage         vt+0x84: NPC 0x2fed91 / PlayerTest 0x30142d (RetailCharacter::applyDamage),
//                             Vehicle 0x30a2e1 (RetailVehicle::applyDamage), Rocket (LevelObject's empty
//                             weak body 0x2f74fd, Rocket vtable 0x4acaf8 +0x84)
//   objectCategory            LevelObject::s_type[+36] (RetailLevelObjectTables::category)
//   objectFlags240            Character +236 (RetailCharacter::flags240)
//   objectHealth              vt+0x50: Character 0x2f1475 (+220), Vehicle 0x307b69 (+920, Tuning health),
//                             Rocket (LevelObject 0x2f74f1 returns 0)
//   objectFlags4 / storeObjectFlags4   LevelObject +4 load / store (RetailLevelObject::flags / storeFlags4)
//   objectSceneNode           LevelObject +16 (its scene's root node)
//   objectShadowNode          Character +176 (RetailCharacter::shadowNode)
//   objectIsPlayer            Character::isPlayer 0x2f1999
//   lockTarget / lockClearTarget   K03 RetailLockExplosionTargets (Lock::s_lock)
//   setNodeVisible / setNodePosition / updateNodeAbsolutePosition   ISceneNode vt+0x50 / vt+0xb4 / vt+0xd0
//   loadExplosion             CColladaDatabase::constructScene("./p_explosion_00.bdae", true, DefaultFactory)
//                             0x297e44 (RetailActorScene over the CColladaFactory nodes and the
//                             constructScene(true) animator tail), GS3DStuff::SetMaterialFlag 0x2dc0ed /
//                             SetMaterialType 0x2dc0a5 (setRetailActorMaterialFlag / Type), setVisible and
//                             the scene manager root's addChild (RetailActorGraph)
//   setMaterialFlag           GS3DStuff::SetMaterialFlag 0x2dc0ed (setRetailActorMaterialFlag)
//   restartExplosionTimeline  the first animator's ITimelineController (retailFirstAnimatorTimeline):
//                             setLoop(false), jumpTo(+0x10), callback ExplosionAnimCallback 0x32f611

#include "retail_weapon_effects.h"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>

class FileSystemBase;
class RetailActorGraph;
class RetailActorLoadedResource;
class RetailActorScene;
class RetailActorSceneNode;
class RetailColladaAnimatorDatabase;
class RetailGameObjectManagerLists;
class RetailLevelObject;
class RetailLockExplosionTargets;
class RetailPhysicAttributesWorld;
class RetailPlayerObject;
class RetailTimeline;
struct RetailLevelObjectTables;

// ExplosionAnimCallback 0x32f611: static_cast<ISceneNode *>(callbackData)->setVisible(false) (vt+0x50).
// The callback data is the explosion scene root this host stored (RetailActorSceneNode).
void retailExplosionAnimCallback(RetailTimeline &, void *node);

struct RetailWorldExplosionOwners {
    FileSystemBase &files;                       // CResFileManager (constructScene's resource load)
    RetailColladaAnimatorDatabase &animators;    // the DefaultFactory animator database (constructScene(true))
    RetailActorGraph &graph;                     // the scene manager's root (loadExplosion's addChild)
    RetailPhysicAttributesWorld &physics;        // PhysicAttributes::s_world (NULL before InitWorld)
    RetailLevelObjectTables &tables;             // LevelObject::s_type
    RetailLockExplosionTargets &lock;            // K03: Lock::getInstance()->target / setTarget(0)
    // GameObjectManager::s_gom's lists (NULL before GameObjectManager::Setup, step 2) and
    // PlayerTest::GetPlayer 0x300dc9 (NULL before step 9): the live LevelObjects whose bodies
    // queryOwners resolves.
    std::function<RetailGameObjectManagerLists *()> gom;
    std::function<RetailPlayerObject *()> player;
    // OG-211 review: SpawnPoint::s_spawnPool (RetailSpawnPointSystem::spawnPool(); NULL before step 2). A
    // released spawn object leaves the GameObjectManager lists but keeps its Box2D body in s_world (the
    // OG-200 ContactListener lookup scans the same pool), so b2World::Query can return it.
    static constexpr std::size_t spawnPoolSize = 256; // RetailSpawnPointSystem::poolSize
    std::function<const std::array<RetailLevelObject *, spawnPoolSize> *()> spawnPool;
};

class RetailWorldExplosion final : public RetailExplosionHost {
  public:
    static constexpr const char *sceneName = "./p_explosion_00.bdae"; // .rodata explosionScene

    explicit RetailWorldExplosion(const RetailWorldExplosionOwners &);
    ~RetailWorldExplosion() override;
    RetailWorldExplosion(const RetailWorldExplosion &) = delete;
    RetailWorldExplosion &operator=(const RetailWorldExplosion &) = delete;

    std::vector<RetailEffectObject> queryOwners(float lowerX, float lowerY, float upperX, float upperY) override;
    RetailEffectPoint objectPosition(RetailEffectObject) override;
    void objectApplyDamage(RetailEffectObject, std::int32_t amount, RetailEffectObject source, bool flag) override;
    std::int32_t objectCategory(RetailEffectObject) override;
    std::uint32_t objectFlags240(RetailEffectObject) override;
    std::int32_t objectHealth(RetailEffectObject) override;
    std::uint32_t objectFlags4(RetailEffectObject) override;
    void storeObjectFlags4(RetailEffectObject, std::uint32_t) override;
    void *objectSceneNode(RetailEffectObject) override;
    void *objectShadowNode(RetailEffectObject) override;
    bool objectIsPlayer(RetailEffectObject) override;
    RetailEffectObject lockTarget() override;
    void lockClearTarget() override;
    void setNodeVisible(void *node, bool) override;
    void loadExplosion(RetailExplosionGlobals &) override;
    void setNodePosition(void *node, const RetailEffectPoint &) override;
    void updateNodeAbsolutePosition(void *node, bool) override;
    void setMaterialFlag(void *node, std::uint32_t flag, bool value) override;
    bool restartExplosionTimeline(void *node) override;

    // PhysicsBodyData::owner: the live LevelObject (the Player, then the GameObjectManager lists 0, 1, 2,
    // then the SpawnPoint pool) whose body record carries `owner` (a Character's PhysicAttributes identity, a Vehicle's
    // ownerIdentity, a Rocket body's user data owner). An identity no live object carries throws.
    RetailLevelObject *resolveOwner(const RetailPhysicsOwnerState &owner);

    // Explosion::s_explosion's construction reference (NULL before the first loadExplosion).
    const std::shared_ptr<RetailActorScene> &explosionScene() const { return scene; }

  private:
    RetailWorldExplosionOwners o;
    std::shared_ptr<RetailActorLoadedResource> resource; // one CResFileManager load of sceneName
    std::shared_ptr<RetailActorScene> scene;             // Explosion::s_explosion (never dropped)
    RetailTimeline *armed = nullptr; // the s_explosion timeline whose callbackData is the scene root
};
