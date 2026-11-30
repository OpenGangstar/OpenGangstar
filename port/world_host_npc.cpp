#include "world_host_npc.h"

#include "retail_actor_animation_host.h"
#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_actor_target.h"
#include "retail_collada_animator.h"
#include "retail_events.h"
#include "retail_game_object_manager.h"
#include "retail_level_object_kinds.h"
#include "retail_lock.h"
#include "retail_minimap.h"
#include "retail_player_object.h"
#include "retail_session.h"
#include "retail_spawn_point.h"
#include "retail_vehicle.h"
#include "retail_weapon_manager.h"
#include "world_host_achievements.h"
#include "world_host_ai.h"
#include "world_host_player.h"
#include "world_session.h"

#include "Box2D.h"

#include <cstring>
#include <stdexcept>
#include <string>

namespace {
// IEvent ids (retail_ai.h): EvNPC 16 {state +8, npc +12}, EvNPCDespawn 18 {target +8}, EvPlayer 22.
constexpr std::int32_t evNpc = 16, evNpcDespawn = 18, evPlayer = 22;

[[noreturn]] void nullDereference(const std::string &what) {
    throw std::logic_error(what + " (original NULL dereference).");
}

RetailLevelObject &levelObject(RetailTargetEntity &target, const char *what) {
    auto *object = dynamic_cast<RetailLevelObject *>(&target);
    if (!object)
        throw std::logic_error(std::string(what) + ": the target is not a canonical LevelObject.");
    return *object;
}

bool despawnCategory(std::int32_t category) { return category == 5 || category == 3; }
} // namespace

// ================================================================== ported free functions
bool retailCharacterUpdateAnimation(RetailCharacter &character, RetailActorAnimationBinding &binding,
                                    float elapsed, RetailAnimationPoseEvaluator *pose, b2Body *body) {
    if (&binding.boundClock() != &character.movementState().animation)
        throw std::logic_error("Character::updateAnimation: the AnimationInfo is not bound to this Character's clock.");
    // 0x2f349a: AnimationInfo +168 (the animated root) NULL -> return true (0x2f3748), nothing read.
    auto *root = const_cast<RetailActorSceneNode *>(static_cast<const RetailActorSceneNode *>(binding.rootInstance()));
    if (!root)
        return true;
    // 0x2f34a6: an animation of -1 returns true (0x2f3748) with no evaluation; advance answers it with
    // lastFrame = true and evaluated = false.
    // The scene node (+16) is read only on the velocity path (0x2f35de vt+0x38 getAbsoluteTransformation):
    // elapsed * rate > 0 (0x2f357a), root motion +149 (0x2f3584), not directional +150 (0x2f359a; that
    // branch reads the stored direction +56 / +60, which advance rejects) and the body +180 (0x2f35b4).
    // advanceRetailAnimation reads the matrix on exactly that path; elsewhere it is not read.
    const auto &clock = character.movementState().animation;
    const bool velocityPath = clock.animation != -1 && elapsed * clock.rate > 0 && clock.rootMotion &&
                              !clock.directionalMotion && body != nullptr;
    std::array<float, 16> absolute{};
    if (velocityPath) {
        auto *scene = character.sceneNode();
        if (!scene)
            nullDereference("Character::updateAnimation 0x2f35de: sceneNode (+16) getAbsoluteTransformation");
        absolute = scene->root().absolute();
    }
    const auto step = binding.advance(elapsed, absolute, body != nullptr, std::nullopt,
                                      RetailAnimationInterpolation::linear, pose);
    if (step.bodyVelocity && !velocityPath)
        throw std::logic_error("Character::updateAnimation: a body velocity outside the 0x2f35de velocity path.");
    if (!step.evaluated)
        return step.lastFrame;
    if (step.bodyVelocity) {
        // 0x2f35d2..0x2f3658: WakeUp (flags &= ~8, sleepTime = 0), then linearVelocity (+0x40 / +0x44).
        if (step.wakeBody)
            body->WakeUp();
        body->SetLinearVelocity(b2Vec2((*step.bodyVelocity)[0], (*step.bodyVelocity)[1]));
    }
    // 0x2f3670..0x2f3678: +156 = the evaluated root's Z (advance stored it as the clock's rootHeight;
    // RetailCharacter keeps the combat reads of the same word).
    character.setHeight156(character.movementState().animation.rootHeight);
    // 0x2f367a..0x2f368a: root->setPosition(0, 0, 0) (vt+0xb4).
    root->setPosition(step.visualRootTranslation);
    return step.lastFrame;
}

RetailGameObjectListEntity *retailGameObjectDespawn(RetailLevelObject &object, const RetailDespawnOwners &o) {
    auto &lock = o.lock.getInstance(); // Lock::getInstance 0x2fd1cd (constructs s_lock when NULL)
    if (lock.targets(object))
        o.lock.getInstance().setTarget(nullptr);
    if (despawnCategory(o.tables.category[object.cachedMetatype()]))
        o.events.raise(RetailAiEvent(evNpcDespawn, 0, &object)); // EvNPCDespawn: target +8
    if (object.name()) {
        auto *next = object.next();
        object.disable(); // vt+0x78
        return next;
    }
    object.onDespawn(); // vt+0x1c
    if (despawnCategory(o.tables.category[object.cachedMetatype()])) {
        if (!o.spawnPoints)
            throw std::logic_error("SpawnPoint::releaseSpawnObject 0x306569 before GameObjectManager::Setup.");
        o.spawnPoints->releaseSpawnObject(object);
        return o.gom.remove(object); // GameObjectManager::Remove
    }
    return o.gom.removeAndDestroy(&object); // RemoveAndDestroy 0x315f05
}

float retailLevelObjectGetSpeed(RetailTargetEntity &target) {
    auto &object = levelObject(target, "LevelObject vt+0x58 GetSpeed");
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object))
        return vehicle->getSpeedKmh(); // Vehicle::GetSpeed 0x307ba5
    if (auto *player = dynamic_cast<RetailPlayerObject *>(&object)) {
        // PlayerTest vt+0x58 -> 0x2f1449 (`ldr r0, [r0, #0x10c]`): Character +268 as the float result.
        const std::int32_t word = player->getSpawnType();
        float value;
        std::memcpy(&value, &word, sizeof value);
        return value;
    }
    return 0.f; // LevelObject::GetSpeed 0x2f1431
}

// ================================================================== RetailWorldSessionNpcView
RetailWorldSessionNpcView::RetailWorldSessionNpcView(std::function<RetailWorldSession *()> resolve, RetailMiniMap *minimap,
                                                     RetailRandomPositionSource &random)
    : current(std::move(resolve)), map(minimap), stream(random) {
    if (!current)
        throw std::invalid_argument("RetailWorldSessionNpcView requires the session resolver.");
}
RetailWorldSession &RetailWorldSessionNpcView::session() {
    auto *s = current();
    if (!s)
        throw std::logic_error("K17 host call without a world session (GS3DStuff is not running).");
    return *s;
}
RetailActorGraph &RetailWorldSessionNpcView::graph() { return session().graph(); }
RetailActorAnimationGlobals &RetailWorldSessionNpcView::animation() { return session().animation(); }
std::shared_ptr<RetailActorScene> RetailWorldSessionNpcView::sceneOwner(RetailActorScene &scene) {
    auto &s = session();
    auto owner = s.gameFactory().owner(scene);
    return owner ? owner : s.carFactory().owner(scene);
}
RetailScenePoolManager &RetailWorldSessionNpcView::pools() { return session().pools(); }
RetailLevelObjectTables &RetailWorldSessionNpcView::tables() { return session().tables(); }
RetailCharacterGlobals &RetailWorldSessionNpcView::characterGlobals() { return session().characterGlobals(); }
RetailCharacterCombatGlobals &RetailWorldSessionNpcView::combatGlobals() { return session().combatGlobals(); }
RetailGameObjectManager *RetailWorldSessionNpcView::manager() { return session().loader().manager(); }
RetailSpawnPointSystem *RetailWorldSessionNpcView::spawnPoints() { return session().spawnPoints(); }
RetailHeightTerrain *RetailWorldSessionNpcView::terrain() { return session().terrain(); }
b2World &RetailWorldSessionNpcView::physicsWorld() { return session().physics().world(); }
RetailWeaponManager *RetailWorldSessionNpcView::weaponManager() { return session().weaponManager(); }
RetailPlayerObject *RetailWorldSessionNpcView::player() { return session().player().get(); }
RetailSessionHost &RetailWorldSessionNpcView::sessionHost() { return session().host(); }
RetailEventManager &RetailWorldSessionNpcView::events() { return session().host().events(); }
RetailLockInstance &RetailWorldSessionNpcView::lock() { return session().lock(); }

// ================================================================== RetailWorldNpcRandomPosition
RetailWorldNpcRandomPosition::RetailWorldNpcRandomPosition(RetailNpc &n, RetailWorldNpcSession &s,
                                                           std::unique_ptr<RetailRandomPosition> &shared)
    : npc(n), session(s), search(shared) {}

RetailNpcPathPoint RetailWorldNpcRandomPosition::getNextRandomPos(std::int32_t slot, std::int32_t mode,
                                                                  const RetailNpcPathPoint &position) {
    auto *physics = npc.characterPhysics();
    if (!physics)
        nullDereference("PhysicAttributes::GetNextRandomPos on the NPC's NULL PhysicAttributes (+24)");
    if (slot < 0)
        throw std::logic_error("PhysicAttributes::GetNextRandomPos: negative PhysicInfo slot.");
    auto *terrain = session.terrain();
    if (!terrain)
        throw std::logic_error("PhysicAttributes::GetNextRandomPos before LoadArrays (step 6) built the arrays.");
    if (!search)
        search = std::make_unique<RetailRandomPosition>(*terrain, session.random());
    return search->next(physics->actor().heightController(), static_cast<std::size_t>(slot), mode, position);
}

// ================================================================== the facade
// The NPC's combat binding and GetNextRandomPos provider. The AI view is the K21 owner's
// (RetailWorldAi::npcView) and the PhysicAttributes owner identity is the NPC's own
// (RetailNpc::physicsIdentity), so a record holds no identity that outlives or predates its NPC.
struct RetailWorldNpcHost::Npc {
    Npc(RetailNpc &npc, RetailWorldNpcHost &host)
        : combat(npc, host, host.parts.combatBindings, host.parts.combatWorld, host.session.characterGlobals(),
                 host.session.combatGlobals()),
          random(npc, host.session, host.randomSearch) {}
    RetailNpcCombatBinding combat;
    RetailWorldNpcRandomPosition random;
};

RetailWorldNpcHost::RetailWorldNpcHost(RetailWorldNpcSession &s, const RetailWorldNpcParts &p)
    : RetailAiBoundNpcHost(p.aiManager, p.aiGlobals, p.combatSfx, p.detection), session(s), parts(p) {}

RetailWorldNpcHost::~RetailWorldNpcHost() = default;

// The original keeps no per-NPC host state (its NPC is the binding), so a record only adapts the
// NPC's own fields. Records follow the AI views' identity and retirement (retail_object_views.h): an
// NPC later constructed at a dead NPC's address gets a fresh record, the dead NPC's record is retired
// (kept for the host's lifetime, never handed out again), and the dying NPC's own destruction
// (NPC D2 -> NPC::clean) still finds its record.
RetailWorldNpcHost::Npc &RetailWorldNpcHost::record(RetailNpc &npc) {
    return npcs.get(npc, [&] { return std::make_unique<Npc>(npc, *this); }, "K17 NPC record");
}

RetailAiNpcBinding &RetailWorldNpcHost::aiBinding(RetailNpc &npc) { return parts.ai.npcView(npc); }
RetailNpcCombatContext RetailWorldNpcHost::combat(RetailNpc &npc) { return record(npc).combat.context(); }

// ---- Character::updateAnimation 0x2f3489
bool RetailWorldNpcHost::updateAnimation(RetailNpc &npc, float elapsed) {
    // NPC +164: the pool node's AnimationInfo (grabSceneNode) or the pool-255 Load tail's own. Its
    // +168 root lives in the binding: a Character without an AnimationInfo (the ctor's zeros, or
    // NPC::dropSceneNode 0x2fdbc5 storing 0 to +164 and +168) has a NULL +168, which 0x2f349a answers
    // with true before reading +164.
    const auto *bound = npc.animationBinding();
    if (!bound || !bound->rootInstance())
        return true;
    RetailActorAnimationSceneHost *operations = nullptr;
    if (const auto *pooled = npc.grabbedAnimation())
        operations = pooled->scene.get();
    else
        operations = npc.ownAnimationScene();
    if (!operations)
        throw std::logic_error("Character::updateAnimation: the AnimationInfo (+164) has no scene operations.");
    auto *host = dynamic_cast<RetailActorAnimationHost *>(operations);
    if (!host)
        throw std::logic_error("Character::updateAnimation: the AnimationInfo's scene operations are not the "
                               "actor's RetailActorAnimationHost (its animator evaluates the pose).");
    const auto pose = host->pose(); // the animator +164 holds (0x2f34e2), retained for the call
    auto *physics = npc.characterPhysics();
    auto *body = physics ? physics->actor().body() : nullptr;
    auto &binding = const_cast<RetailActorAnimationBinding &>(*bound); // the NPC's live AnimationInfo
    const bool last = retailCharacterUpdateAnimation(npc, binding, elapsed, pose.get(), body);
    if (physics)
        physics->actor().ownerState().rootZCm = npc.movementState().animation.rootHeight; // +156 owner read
    return last;
}

// ---- NPC::UpdateSceneNode 0x2fd801: Character::updatePosition 0x2f42cd(GetRotation())
namespace {
struct NpcHeading final : RetailActorHeadingHost {
    explicit NpcHeading(RetailNpc &n) : npc(n) {}
    RetailActorHeadingPoint getPosition() override { return npc.getPosition(); }
    RetailActorHeadingPoint getRight() override { return npc.getRight(); }
    RetailActorHeadingPoint getFront() override { return npc.getFront(); }
    RetailActorHeadingQuaternion getRotation() override { return npc.sceneNode()->root().rotation(); }
    void setRotation(const RetailActorHeadingQuaternion &q) override { npc.setRotation(q); }
    RetailNpc &npc;
};
} // namespace

void RetailWorldNpcHost::updateSceneNode(RetailNpc &npc) {
    if (!npc.sceneNode())
        nullDereference("NPC::UpdateSceneNode: GetRotation of the NULL scene node (+16)");
    auto *physics = npc.characterPhysics();
    if (!physics)
        nullDereference("Character::updatePosition: getPhysicAttributes()->info");
    if (!npc.shadowNode())
        nullDereference("Character::updatePosition: shadowNode (+176)");
    NpcHeading heading(npc);
    const RetailActorFloorState floor{npc.shadowHeight()}; // Character +160
    updateRetailNpcSceneNode(heading, npc.sceneNode()->root(), *npc.shadowNode(), physics->actor().body(), floor,
                             physics->actor().heightController().state(0));
}

// ---- K20
void RetailWorldNpcHost::enterVehicle(RetailNpc &npc, bool left, bool a, bool b) { parts.seats.enterVehicle(npc, left, a, b); }
void RetailWorldNpcHost::getOutOfVehicle(RetailNpc &npc, bool a, bool b) { parts.seats.getOutOfVehicle(npc, a, b); }

// ---- Character::initPhysic 0x2f4465
void RetailWorldNpcHost::initPhysic(RetailNpc &npc) {
    auto *physics = npc.characterPhysics();
    if (physics && physics->actor().body())
        return; // 0x2f4480: collisionBody (+180) already set
    if (!physics) {
        // 0x2f45ea: +24 = new PhysicAttributes(1, 0) 0x31b29d, whose owner identity is the NPC's own
        // (it outlives the PhysicAttributes ~LevelObject deletes; see RetailNpc::physicsIdentity).
        auto *terrain = session.terrain();
        if (!terrain)
            throw std::logic_error("Character::initPhysic before LoadArrays (step 6): PhysicAttributes has no arrays.");
        auto &identity = npc.physicsIdentity();
        identity = RetailPhysicsOwnerState{session.tables().category[npc.cachedMetatype()], 0, 0, 0};
        npc.adoptCharacterPhysics(std::make_unique<RetailWorldPlayerPhysics>(*terrain, session.physicsWorld(), identity));
        physics = npc.characterPhysics();
    }
    // 0x2f449a: Character +188 set -> SetPhysicInfo(vehicle PhysicAttributes ->info, 0).
    if (auto vehicle = npc.getVehicle())
        parts.seats.copyVehiclePhysicInfo(npc, *vehicle, *physics);
    // 0x2f44ae..0x2f45e2: CreateBody at GetPosition() / 100 (allowSleep false), circle 0.5 / density
    // 1 / friction 0.3, category (GetPlayer() + 4 == this ? 2 : 4), mask 0xffff, group
    // PhysicAttributes +0 + 1, SetMassFromShapes, user data {this, getSkinMesh() (+172), 0 x4, 0, 0}:
    // RetailActorPhysics::initializeLive.
    auto *scene = npc.sceneNode();
    if (!scene)
        nullDereference("Character::initPhysic: Box2DUserInfo of a Character without a scene node");
    auto *skin = npc.skinMeshNode();
    if (!skin)
        throw std::logic_error("Character::initPhysic: getSkinMesh() (+172) is NULL; the ContactFilter dereferences "
                               "the Box2DUserInfo node.");
    auto owner = session.sceneOwner(*scene);
    if (!owner)
        throw std::logic_error("Character::initPhysic: the NPC scene has no session factory construction.");
    auto binding = std::make_shared<RetailActorCollisionBinding>(physics->actor().ownerState(),
                                                                 npc.movementState().animation, owner, scene->root(),
                                                                 *skin);
    const RetailPhysicsOwnerState *player = nullptr;
    if (auto *p = session.player(); p && static_cast<RetailCharacter *>(p) == static_cast<RetailCharacter *>(&npc))
        player = &physics->actor().ownerState();
    physics->actor().initializeLive(npc.getPosition(), std::move(binding), player);
}

// ---- NPC::setupSceneNode 0x2fd8bd / the pool-255 Load tail: Character::bindAnimation's scene
std::unique_ptr<RetailActorAnimationSceneHost> RetailWorldNpcHost::animationScene(RetailNpc &, RetailActorScene &scene) {
    auto owner = session.sceneOwner(scene);
    if (!owner)
        throw std::logic_error("NPC scene operations: the scene is not a CGameFactory / CCarFactory construction.");
    return std::make_unique<RetailActorAnimationHost>(std::move(owner), session.graph(), session.animation());
}

// ---- GS3DStuff::SetMaterialType 0x2dc0a5: for a node with getMaterialCount() (vt+0x98),
// ISceneNode::setMaterialType 0x2729b9 (each material: a different type is stored at SMaterial +4
// and the dirty word +0x58 gets bit 0) and notifyMaterialChanged (vt+0x9c); then every child.
// RetailActorMaterial has no type word (CityMaterial::mode is the decoded type, with no writer), so
// the stored type is kept by this host, as RetailLock keeps its billboard's (LOCK.md "Material
// type"); the dirty bit is the material's own. notifyMaterialChanged sets the mesh node's +0x155
// render cache byte, which the native draw pass does not keep (retail_actor_scene_draw.h).
void RetailWorldNpcHost::setNodeMaterialType(RetailActorSceneNode &node, std::uint32_t type) {
    for (std::size_t i = 0; i < node.materialCount(); ++i) {
        auto &material = *node.materialOwner(i);
        auto found = materialTypes.find(&material);
        if (found == materialTypes.end())
            found = materialTypes.emplace(&material, static_cast<std::uint32_t>(material.current().mode)).first;
        if (found->second != type) {
            found->second = type;
            material.state().dirtyFlags |= 1u;
        }
    }
    for (auto *child : node.children())
        setNodeMaterialType(*child, type);
}
void RetailWorldNpcHost::setMaterialType(RetailActorScene &scene, std::int32_t type) {
    setNodeMaterialType(scene.root(), static_cast<std::uint32_t>(type));
}
std::uint32_t RetailWorldNpcHost::materialType(const RetailActorMaterial &material) const {
    const auto found = materialTypes.find(&material);
    return found != materialTypes.end() ? found->second : static_cast<std::uint32_t>(material.current().mode);
}

// ---- GS3DStuff::SetAlpha 0x2df34d (setRetailActorAlpha: recognised mesh nodes change material 0
// for colour type 0, other nodes recurse).
void RetailWorldNpcHost::setAlpha(RetailActorScene &scene, std::uint8_t alpha, std::int32_t color) {
    setRetailActorAlpha(scene.root(), alpha, static_cast<std::uint32_t>(color));
}

// ---- GS3DStuff::forceDespawn(LevelObject*) 0x2db721: gom->despawn(object) 0x316579
void RetailWorldNpcHost::forceDespawn(RetailNpc &npc) {
    auto *manager = session.manager();
    if (!manager)
        nullDereference("GS3DStuff::forceDespawn: GameObjectManager::s_gom before Setup");
    retailGameObjectDespawn(npc, RetailDespawnOwners{session.lock(), session.events(), session.tables(),
                                                     manager->lists(), session.spawnPoints()});
}

// ---- ScriptManager::displayOnMinimap 0x33e975 (CHudManager +0x88 minimap; icon = LevelObject +44)
void RetailWorldNpcHost::displayOnMinimap(RetailNpc &npc, bool shown, bool flag) {
    auto value = npc.flags();
    retailDisplayOnMinimap(session.minimap(), value, retailMinimapObjectId(npc), npc.highlightIcon(), shown, flag);
    npc.storeFlags4(value);
}

void RetailWorldNpcHost::taggedKilled() { parts.script.taggedKilled(); }

// ---- Weapons
RetailWeapon *RetailWorldNpcHost::createWeapon(std::int32_t type) {
    auto *weapons = session.weaponManager();
    if (!weapons)
        throw std::logic_error("WeaponManager::createWeapon 0x33172d: the session's WeaponManager (Application +0x50 "
                               "in the original) is built at load step 9.");
    auto *state = weapons->createWeapon(type);
    if (!state)
        return nullptr; // NPC::SetWeapon dereferences it (RetailNpc rejects NULL)
    created[&state->weapon()] = state;
    return &state->weapon();
}

RetailWeaponState &RetailWorldNpcHost::weaponState(RetailWeapon &weapon) {
    if (const auto found = created.find(&weapon); found != created.end())
        return *found->second;
    if (auto *weapons = session.weaponManager()) {
        for (std::int32_t context = 0; context < 2; ++context) {
            if (!weapons->hasWeaponList(context))
                continue;
            for (auto *state : weapons->weapons(context))
                if (state && state->loaded() && &state->weapon() == &weapon)
                    return *state;
        }
    }
    throw std::logic_error("Weapon call on a RetailWeapon that is no Weapon object of this world.");
}

// s_gom vt+0xc = GameObjectManager::RemoveAndDestroy 0x315f05: RemoveGameObjectOfType(s_type[+36]),
// then objectList->RemoveAndDestroy 0x314b64 (Remove 0x314b28, delete). createWeapon 0x33172d never
// links a Weapon into a list (LevelObject::Load 0x316fed only designates its objectList: getObjectList
// at 0x3171ca, the +0x20 store at 0x3171d2), so
// this is the unlinked Remove (no list or neighbour write), also while that list is being cleared
// (NPC D2 0x2fdb79 inside GameObjectManager::Clear 0x314fa0). A Weapon this world did not create,
// and a NULL s_gom, are the original's invalid states (it dereferences them): they throw before any
// count or list write (a destructor caller reports them; see retailTeardownAbort).
void RetailWorldNpcHost::removeAndDestroy(RetailWeapon &weapon) {
    auto &state = weaponState(weapon);
    auto *object = state.self().levelObject();
    auto *manager = session.manager();
    if (!manager)
        nullDereference("GameObjectManager::RemoveAndDestroy: s_gom before Setup");
    manager->lists().removeAndDestroy(object); // destroys the Weapon object (its RetailWeapon with it)
    created.erase(&weapon);                    // the address key only
}

std::int32_t RetailWorldNpcHost::weaponCategory(RetailWeapon &weapon) {
    auto *object = weaponState(weapon).self().levelObject();
    return session.tables().category[object->cachedMetatype()]; // LevelObject::s_type[+0x24]
}

void RetailWorldNpcHost::reloadRocket(RetailWeapon &weapon) { weaponState(weapon).reloadRocket(); } // 0x330581

void RetailWorldNpcHost::recordRanOverPed() { parts.achievements.recordRanOverPed(); }

RetailNpcRandomPosition &RetailWorldNpcHost::randomPosition(RetailNpc &npc) { return record(npc).random; }

float RetailWorldNpcHost::targetSpeed(RetailTargetEntity &target) { return retailLevelObjectGetSpeed(target); }

bool RetailWorldNpcHost::targetVehicleHasDriver(RetailTargetEntity &target) {
    auto *vehicle = dynamic_cast<RetailVehicle *>(&levelObject(target, "Vehicle +696"));
    if (!vehicle)
        throw std::logic_error("Vehicle +696 read of a category-3 target that is not a Vehicle.");
    return vehicle->driverObject() != nullptr;
}

// ---- RetailCharacterHost
RetailCharacter *RetailWorldNpcHost::player() { return session.player(); } // GetPlayer() + 4 (NULL stays NULL)
bool RetailWorldNpcHost::inCinematic() { return session.sessionHost().inCinematic(); }
void RetailWorldNpcHost::playSound(std::int32_t id) { parts.sound.playSound(id); }
void RetailWorldNpcHost::activateLockBillboard() { session.lock().activateBillboardAnimation(); }
void RetailWorldNpcHost::recordDeath(RetailCharacter &character) { parts.achievements.recordDeath(character); }
void RetailWorldNpcHost::raiseNpcEvent(std::int32_t state, RetailCharacter &npc) {
    session.events().raise(RetailAiEvent(evNpc, state, &npc)); // EvNPC on the stack
}
void RetailWorldNpcHost::raisePlayerEvent(std::int32_t code) {
    session.events().raise(RetailAiEvent(evPlayer, code, nullptr)); // EvPlayer
}

// ---- Character::showBloodPuddle 0x2f2cd9:
//   if (b_isBloodOn) { if (!bloodPuddle) bloodPuddle = SceneNodeManager::grab(s_bloodpuddle, 0, 0, 0);
//     SetMaterialFlag(bloodPuddle, 2 / 4 / 16, true); sceneNode->addChild(bloodPuddle); ... }
//   shadowNode->setVisible(false).
//   bloodPuddle->setVisible(true); getAnimators().first->animator->getTimelineCtrl()->setLoop(false);
//   bloodPuddle->setPosition(0, 0, -13).
// OG-244: the puddle's addChild under the Character's scene is RetailActorGraph's nested scene edge
// (the pooled puddle moves from the global root under the Character's root, grabbed by that edge),
// then setVisible(true). getAnimators().first then stops while the pooled scene's native CGameFactory
// construction has no root animator (constructScene(bool) 0x297d8d's, K01; OG-246). With one, the
// first animator's timeline (OG-235 retailFirstAnimatorTimeline) runs setLoop(false), then
// setPosition(0, 0, -13).
void RetailWorldNpcHost::showBloodPuddle(RetailCharacter &character, const RetailActorHeadingPoint &) {
    auto &globals = session.characterGlobals();
    if (globals.bloodOn) {
        auto *puddle = character.bloodPuddleNode();
        if (!puddle) {
            puddle = session.pools().grab(globals.bloodPuddlePool, nullptr, 0, nullptr);
            character.recordBloodPuddle(puddle);
        }
        if (!puddle)
            nullDereference("Character::showBloodPuddle: SetMaterialFlag of the NULL grabbed puddle");
        setRetailActorMaterialFlag(puddle->root(), 2, true);
        setRetailActorMaterialFlag(puddle->root(), 4, true);
        setRetailActorMaterialFlag(puddle->root(), 16, true);
        if (!character.sceneNode())
            nullDereference("Character::showBloodPuddle: sceneNode (+16) addChild");
        // 0x2f2d1c sceneNode->addChild(bloodPuddle): the pool's scene, grabbed through its current edge.
        session.graph().addChild(character.sceneNode()->root(), session.graph().retain(puddle->root()));
        puddle->root().setVisible(true);
        if (puddle->root().animatorCount() == 0)
            throw std::logic_error("Character::showBloodPuddle getAnimators().first: the pooled puddle scene's root "
                                   "has no animator; the native CGameFactory construction (RetailColladaSceneFactory, "
                                   "K01) omits constructScene(bool) 0x297d8d's (an empty original list is a NULL "
                                   "dereference).");
        // 0x2f2d2a..0x2f2d3e: (*getAnimators().begin())->getTimelineCtrl() (vt+0x44)->setLoop(false)
        // (vt+0x40), the first-animator timeline (retailFirstAnimatorTimeline, OG-235).
        auto *timeline = retailFirstAnimatorTimeline(puddle->root());
        if (!timeline)
            nullDereference("Character::showBloodPuddle: getTimelineCtrl() of a detached animator, setLoop(false)");
        timeline->setLoop(false);
        puddle->root().setPosition({0, 0, -13}); // 0x2f2d40..0x2f2d54 vt+0xb4 (0, 0, 0xc1500000)
    }
    if (!character.shadowNode())
        nullDereference("Character::showBloodPuddle: shadowNode (+176) setVisible");
    character.shadowNode()->setVisible(false);
}
