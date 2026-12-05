#include "world_host_npc_combat.h"

#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_camera.h"
#include "retail_collada_animator.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_factions.h"
#include "retail_level_object.h"
#include "retail_lock.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_scene_pool.h"
#include "retail_timeline.h"
#include "retail_vehicle.h"
#include "world_host_ai.h"
#include "world_host_hud.h"
#include "world_host_sound.h"
#include "world_host_spawn.h"

#include <stdexcept>
#include <string>

namespace {
// IEvent ids (retail_ai.h): EvNPC 16 {state +8, npc +12}, EvNPCDespawn 18 {target +8}.
constexpr std::int32_t evNpc = 16, evNpcDespawn = 18;

[[noreturn]] void refuse(const std::string &what) { throw RetailCombatError(what); }

RetailLevelObject &requireObject(RetailCombatObject object, const char *caller) {
    if (!object)
        refuse(std::string(caller) + ": the LevelObject is NULL (the original dereferences it).");
    return *object;
}

RetailCharacter &requireCharacter(RetailCombatObject object, const char *caller) {
    auto *character = dynamic_cast<RetailCharacter *>(&requireObject(object, caller));
    if (!character)
        refuse(std::string(caller) + " on a LevelObject that is not a Character (the original reads Character "
                                     "fields of it).");
    return *character;
}

RetailCombatPoint point(const RetailCameraVector &v) { return {v[0], v[1], v[2]}; }
} // namespace

// ================================================================== ported callees
void retailVehicleShooted(RetailVehicle &vehicle, std::int32_t amount, RetailLevelObject *,
                          const std::function<RetailLockInstance &()> &lock) {
    if (vehicle.isDead()) // 0x308e88 vt+0x54 Vehicle::isDead 0x307b71
        return;
    vehicle.applyDamage(amount); // 0x308e9e vt+0x84 Vehicle::applyDamage 0x30a2e1(amount, source, false)
    // 0x308ea8 Lock::getInstance() +4 == this, then 0x308eb2 getInstance() +8 billboard byte +0x1fc = 1.
    auto &locks = lock();
    if (locks.targets(vehicle))
        locks.activateBillboardAnimation();
}

void retailBloodSplashAnimCallback(RetailTimeline &, void *data) {
    if (!data)
        refuse("BloodSplashAnimCallback 0x2f2c35 with NULL callbackData (the original calls through it).");
    auto &node = *static_cast<RetailActorSceneNode *>(data);
    // 0x2f2c38 getAnimators() (no empty-list test): firstAnimator throws on an empty list.
    auto *timeline = retailFirstAnimatorTimeline(node);
    if (!timeline)
        refuse("BloodSplashAnimCallback 0x2f2c35: getTimelineCtrl() of a detached animator is NULL (the original "
               "calls jumpTo through it).");
    timeline->jumpTo(timeline->startTime()); // 0x2f2c4e vt+0xc jumpTo(+0x10)
    timeline->setScale(0.0f);                // 0x2f2c58 vt+0x48 setScale(0.0f)
}

// ================================================================== the host
RetailWorldCharacterCombat::RetailWorldCharacterCombat(const RetailWorldCharacterCombatOwners &owners) : o(owners) {
    if (!o.player || !o.tables || !o.events || !o.pools || !o.graph || !o.timer || !o.lock || !o.factions ||
        !o.camera || !o.controls || !o.ai || !o.sound || !o.hud)
        throw std::invalid_argument("RetailWorldCharacterCombat needs every owner accessor "
                                    "(RetailWorldCharacterCombatOwners).");
}

RetailPlayerObject &RetailWorldCharacterCombat::requirePlayer(const char *caller) {
    auto *player = o.player();
    if (!player)
        refuse(std::string(caller) + " reads PlayerTest::GetPlayer() 0x300dc9 before GS3DStuff::load step 9 "
                                     "created the Player (the original dereferences NULL).");
    return *player;
}

std::int32_t RetailWorldCharacterCombat::combatRand48() { return o.random.lrand48(); }

void RetailWorldCharacterCombat::combatPlaySound(std::int32_t id) { o.sound().combatPlaySound(id); } // K12

std::uint32_t RetailWorldCharacterCombat::combatRealTime() { return o.timer().getRealTime(); }

// ---------------------------------------------------------------- other objects
std::int32_t RetailWorldCharacterCombat::objectCategory(RetailCombatObject object) {
    // LevelObject::s_type[objectType (+36)]: the table read, not the virtual getSpawnType.
    return o.tables().category[requireObject(object, "LevelObject::s_type").cachedMetatype()];
}

RetailCombatPoint RetailWorldCharacterCombat::objectPosition(RetailCombatObject object) {
    return requireObject(object, "LevelObject vt+0x30 GetPosition").getPosition();
}

std::int32_t RetailWorldCharacterCombat::objectAnimation(RetailCombatObject object) {
    return requireCharacter(object, "Character +124 currentAnimation").currentAnimationId();
}

bool RetailWorldCharacterCombat::objectIsDead(RetailCombatObject object) {
    return requireObject(object, "LevelObject vt+0x54 isDead").isDead();
}

std::uint32_t RetailWorldCharacterCombat::objectFlags4(RetailCombatObject object) {
    return requireObject(object, "LevelObject +4").flags();
}

std::int32_t RetailWorldCharacterCombat::objectFaction(RetailCombatObject object) {
    auto *npc = dynamic_cast<RetailNpc *>(&requireObject(object, "NPC +424"));
    if (!npc)
        refuse("NPC +424 read of a LevelObject that is not an NPC.");
    const auto faction = npc->faction424();
    if (!faction)
        refuse("NPC +424 read of an NPC whose +424 was never written (NPC::Load writes it; the NPC ctor leaves "
               "it uninitialised).");
    return *faction;
}

void RetailWorldCharacterCombat::objectPunched(RetailCombatObject object, std::int32_t animation, std::int32_t damage,
                                               RetailCombatObject attacker) {
    requireCharacter(object, "Character::punched 0x2f6c45").punched(animation, damage, attacker);
}

void RetailWorldCharacterCombat::objectApplyDamage(RetailCombatObject object, std::int32_t amount,
                                                   RetailCombatObject source, bool flag) {
    auto &target = requireObject(object, "LevelObject vt+0x84 applyDamage");
    if (auto *character = dynamic_cast<RetailCharacter *>(&target)) {
        character->applyDamage(amount, source, flag); // NPC 0x2fed91 / PlayerTest 0x30142d
        return;
    }
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&target)) {
        vehicle->applyDamage(amount); // Vehicle::applyDamage 0x30a2e1 (source and flag unread)
        return;
    }
    // Every other LevelObject vtable keeps LevelObject::applyDamage 0x2f74fd: `bx lr`.
}

void RetailWorldCharacterCombat::objectShooted(RetailCombatObject object, std::int32_t damage,
                                               RetailCombatObject source) {
    auto &target = requireObject(object, "LevelObject vt+0x9c shooted");
    if (auto *character = dynamic_cast<RetailCharacter *>(&target)) {
        character->shooted(damage, source); // Character::shooted 0x2f6b31 (NPC and PlayerTest keep it)
        return;
    }
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&target)) {
        retailVehicleShooted(*vehicle, damage, source, o.lock); // Vehicle::shooted 0x308e81
        return;
    }
    // Every other LevelObject vtable keeps LevelObject::shooted 0x2f7511: `bx lr`.
}

bool RetailWorldCharacterCombat::castRay(RetailCombatObject self, const RetailCombatPoint &source,
                                         const RetailCombatPoint &ray, RetailCombatPoint &point,
                                         RetailCombatPoint &normal, RetailCombatObject &hit) {
    // LevelObject::CastRay(source, ray, point, normal, hit, false) 0x3179d5 (OG-271): the K21 owner's
    // LevelObject sight (RetailWorldLevelObjectSight, retail_raycast.h).
    auto &caster = requireObject(self, "LevelObject::CastRay 0x3179d5");
    return o.ai().owners().dependencies.sight.castRay(caster, source, ray, point, normal, hit, false);
}

// ---------------------------------------------------------------- the Player
RetailCombatObject RetailWorldCharacterCombat::playerObject() {
    return o.player(); // GetPlayer() +4: the Character base; NULL stays NULL (Character::isPlayer 0x2f1999)
}

RetailCombatObject RetailWorldCharacterCombat::playerVehicle() {
    // vt+0xbc (the PlayerTest secondary vtable's thunk to PlayerTest::getVehicle 0x301231).
    const auto seat = requirePlayer("PlayerTest::getVehicle 0x301231").getVehicle();
    if (!seat)
        return nullptr;
    return &o.seats.vehicle(*seat);
}

std::int32_t RetailWorldCharacterCombat::playerUnknown372() {
    return requirePlayer("PlayerTest +372").carState().carState;
}

std::uint32_t RetailWorldCharacterCombat::playerFlags240() {
    return requirePlayer("PlayerTest +240").movementState().movementFlags;
}

void RetailWorldCharacterCombat::playerClearHitByCar() {
    requirePlayer("Character::switchCombatAnimation 0x2f5542 GetPlayer()");
    refuse("Character::switchCombatAnimation 0x2f5542: GetPlayer() +0xc8 (the Player's Character +196 "
           "lastHitVehicle) = 0 has no native owner (OG-197 / K04: RetailVehicleHost::playerLastHitVehicle), and "
           "the following GetPlayer() +0x180 (unknown384[0]) = 0 has no RetailPlayerObject store.");
}

const RetailFactions &RetailWorldCharacterCombat::factions() { return o.factions(); }

// ---------------------------------------------------------------- singletons
RetailCombatPoint RetailWorldCharacterCombat::cameraPosition() { return point(o.camera().position()); }

RetailCombatPoint RetailWorldCharacterCombat::cameraLookAt() { return point(o.camera().lookAt()); }

void RetailWorldCharacterCombat::hitWarning(std::int32_t index) { o.hud().hitWarning(index); } // K11

void RetailWorldCharacterCombat::controlUnlock() { o.controls().unlock(); } // 0x32d445

void RetailWorldCharacterCombat::addNpcAi(RetailCombatObject npc, std::int32_t state) {
    auto &ai = o.ai();
    auto &view = ai.npc(requireObject(npc, "AIManager::addAI(NPC*) 0x340455"));
    ai.manager().addAI(view, static_cast<std::uint32_t>(state));
}

void RetailWorldCharacterCombat::addVehicleAi(RetailCombatObject vehicle, std::int32_t state) {
    auto &ai = o.ai();
    auto &view = ai.vehicle(requireObject(vehicle, "AIManager::addAI(Vehicle*) 0x340305"));
    ai.manager().addAI(view, static_cast<std::uint32_t>(state));
}

void RetailWorldCharacterCombat::raiseNpcEvent(std::int32_t state, RetailCombatObject npc) {
    o.events().raise(RetailAiEvent(evNpc, state, npc)); // EvNPC on the stack: state +8, npc +12
}

void RetailWorldCharacterCombat::raiseNpcDespawn(RetailCombatObject npc) {
    o.events().raise(RetailAiEvent(evNpcDespawn, 0, npc)); // EvNPCDespawn: target +8
}

// ---------------------------------------------------------------- blood splash scene
RetailActorScene &RetailWorldCharacterCombat::splash(void *node, const char *caller) {
    if (!node)
        refuse(std::string(caller) + " on a NULL blood splash node (original NULL dereference).");
    if (!grabbed.count(node))
        refuse(std::string(caller) + ": the node is not a blood splash scene this host's grabBloodSplash returned.");
    return *static_cast<RetailActorScene *>(node);
}

void *RetailWorldCharacterCombat::grabBloodSplash(std::int32_t pool) {
    // SceneNodeManager::getInstance()->grab(s_bloodsplash, NULL, 0, NULL) 0x322389.
    auto *scene = o.pools().grab(pool, nullptr, 0, nullptr);
    if (scene)
        grabbed.insert(scene);
    return scene;
}

void RetailWorldCharacterCombat::setMaterialFlag(void *node, std::uint32_t flag, bool value) {
    setRetailActorMaterialFlag(splash(node, "GS3DStuff::SetMaterialFlag 0x2dc0ed").root(), flag, value);
}

void RetailWorldCharacterCombat::addToRoot(void *node) {
    // getRootSceneNode()->addChild(m_bloodSplash) 0x2f319e (vt+0x6c): the pooled scene, grabbed through its
    // current edge, moved to the end of the global root's children.
    auto &graph = o.graph();
    graph.addChild(graph.retain(splash(node, "getRootSceneNode()->addChild").root()));
}

void RetailWorldCharacterCombat::setNodeVisible(void *node, bool value) {
    splash(node, "ISceneNode::setVisible (vt+0x50)").root().setVisible(value);
}

void RetailWorldCharacterCombat::setNodePosition(void *node, const RetailCombatPoint &position) {
    splash(node, "ISceneNode::setPosition (vt+0xb4)").root().setPosition(position);
}

void RetailWorldCharacterCombat::updateNodeAbsolutePosition(void *node, bool recursive) {
    splash(node, "ISceneNode::updateAbsolutePosition (vt+0xd0)").root().updateAbsolutePosition(recursive);
}

bool RetailWorldCharacterCombat::restartBloodSplashTimeline(void *node) {
    auto &root = splash(node, "Character::showBloodSplash 0x2f3116 getAnimators").root();
    // 0x2f3116..0x2f3122: *getAnimators().begin() with no empty-list test, then getTimelineCtrl (vt+0x44).
    if (root.animatorCount() == 0)
        refuse("Character::showBloodSplash 0x2f3116: the blood splash scene has no animator; the original reads the "
               "empty list's head.");
    auto *timeline = retailFirstAnimatorTimeline(root);
    if (!timeline)
        return false; // 0x2f3128: a NULL controller ends
    timeline->setLoop(false);                // 0x2f3130 vt+0x40
    timeline->jumpTo(timeline->startTime()); // 0x2f313a vt+0xc jumpTo(+0x10)
    timeline->setScale(1.0f);                // 0x2f3144 vt+0x48
    // 0x2f314c / 0x2f314e: +0xc callbackData = m_bloodSplash (its ISceneNode), +8 = BloodSplashAnimCallback.
    timeline->setCallback(retailBloodSplashAnimCallback, &root);
    return true;
}
