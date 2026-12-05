#pragma once

// OG-206 (HOST_INVENTORY.md cluster K18): RetailWorldCharacterCombat, the production
// RetailCharacterCombatHost: the world the Character combat code (retail_character.cpp, OG-143:
// shoot 0x2f55d1, attack 0x2f7415, punch / kick, switchMoveAnimation 0x2f661d,
// switchCombatAnimation 0x2f517d, showBloodSplash 0x2f30d5, ...) calls. It holds no game state of its
// own: every owner is the world's (resolved per call, as the original reads its singletons).
//
// The 32 K18 rows and their implementation:
//   combatRand48          libc lrand48: the application's RetailRandom48 stream
//   combatRealTime        Application::GetDevice()->getTimer()->getRealTime() (the device timer)
//   objectCategory        LevelObject::s_type[objectType (+36)] (RetailLevelObjectTables::category)
//   objectPosition        vt+0x30 GetPosition (LevelObject 0x31684d / NPC 0x2fd70d / Transformation):
//                         RetailLevelObject::getPosition
//   objectAnimation       Character +124 currentAnimation (RetailCharacter::currentAnimationId)
//   objectIsDead          vt+0x54 isDead (LevelObject 0x2f74f5 / Character 0x2f1f1d / Vehicle 0x307b71)
//   objectFlags4          LevelObject +4 (RetailLevelObject::flags)
//   objectFaction         NPC +424 (RetailNpc::faction424; Load writes it)
//   objectPunched         Character::punched 0x2f6c45 (RetailCharacter::punched)
//   objectApplyDamage     vt+0x84: NPC::applyDamage 0x2fed91 / PlayerTest::applyDamage 0x30142d
//                         (RetailCharacter::applyDamage), Vehicle::applyDamage 0x30a2e1
//                         (RetailVehicle::applyDamage; source and flag unread), every other
//                         LevelObject LevelObject::applyDamage 0x2f74fd (`bx lr`)
//   objectShooted         vt+0x9c: Character::shooted 0x2f6b31 (RetailCharacter::shooted),
//                         Vehicle::shooted 0x308e81 (retailVehicleShooted, ported here), every other
//                         LevelObject LevelObject::shooted 0x2f7511 (`bx lr`)
//   castRay               LevelObject::CastRay 0x3179d5 (detailed false): the K21 sight
//                         (RetailWorldAiSight::castRay; production RetailWorldLevelObjectSight,
//                         retail_raycast.h, OG-271)
//   playerObject          PlayerTest::GetPlayer 0x300dc9 +4 (NULL stays NULL: Character::isPlayer
//                         0x2f1999 compares without a dereference)
//   playerVehicle         GetPlayer()->getVehicle() (vt+0xbc: PlayerTest::getVehicle 0x301231) as
//                         the Vehicle LevelObject (the K20 seat owner)
//   playerUnknown372      PlayerTest +372 (RetailPlayer::carState)
//   playerFlags240        PlayerTest +240 (Character +236 movementFlags)
//   playerClearHitByCar   switchCombatAnimation 0x2f5542..0x2f5552: GetPlayer() +0xc8 (the Player's
//                         Character +196, RetailCharacter::lastHitVehicleWord) = 0 (r7 = 0, 0x2f521c),
//                         then a second GetPlayer() +0x180 (byte unknown384[0],
//                         RetailPlayerObject::hitByCar384) = 0 (OG-274). A NULL Player throws at
//                         each GetPlayer (0x2f5548 / 0x2f5552 dereference it)
//   cameraPosition        CameraManager::getPosition 0x331ff1 (RetailCameraManager::position)
//   cameraLookAt          CameraManager::getLookAt 0x332001 (RetailCameraManager::lookAt)
//   controlUnlock         Application +0x48 CControlManager::unlock 0x32d445 (RetailControlManager)
//   addNpcAi / addVehicleAi   AIManager::getInstance 0x2dbae9 ->addAI(NPC*) 0x340455 /
//                         addAI(Vehicle*) 0x340305: the K21 RetailWorldAi's manager over its views
//   raiseNpcEvent         EventManager::raise 0x35494d(EvNPC(16, state, npc))
//   raiseNpcDespawn       EventManager::raise 0x35494d(EvNPCDespawn(18, npc))
//   grabBloodSplash       SceneNodeManager::getInstance 0x321b21 ->grab(pool, 0, 0, 0) 0x322389
//   setMaterialFlag       GS3DStuff::SetMaterialFlag 0x2dc0ed (setRetailActorMaterialFlag)
//   addToRoot             device->getSceneManager()->getRootSceneNode()->addChild (RetailActorGraph)
//   setNodeVisible / setNodePosition / updateNodeAbsolutePosition   ISceneNode vt+0x50 / vt+0xb4 /
//                         vt+0xd0 on the grabbed scene's root
//   restartBloodSplashTimeline   showBloodSplash 0x2f3116..0x2f314e: (*getAnimators().begin())
//                         ->getTimelineCtrl() (no empty-list test); when present setLoop(false),
//                         jumpTo(+0x10 startTime), setScale(1.0f), +8 = BloodSplashAnimCallback
//                         0x2f2c35 (retailBloodSplashAnimCallback, ported here), +0xc = the node
// and the three rows of other clusters, which this facade forwards: combatPlaySound (K12,
// RetailWorldSound::combatPlaySound), hitWarning (K11, RetailWorldHud::hitWarning) and factions
// (Factions::s_factions: the session's RetailFactions table).
//
// The blood splash node identity (`void *`, Character::m_bloodSplash) is the RetailActorScene this
// host's grabBloodSplash returned; any other pointer is refused (the original would call through it).
//
// K19 (RetailNpcCombatHost derives from RetailCharacterCombatHost) composes this host through
// RetailWorldCharacterCombatForward<RetailNpcCombatHost>, which forwards the inherited rows here.

#include "retail_character.h"

#include <cstdint>
#include <functional>
#include <unordered_set>

class RetailActorGraph;
class RetailActorScene;
class RetailCameraManager;
class RetailControlManager;
class RetailEventManager;
class RetailFactions;
class RetailLockInstance;
class RetailPlayerObject;
class RetailRandom48;
class RetailScenePoolManager;
class RetailScenePoolTimer;
class RetailSpawnSeatVehicles;
class RetailTimeline;
class RetailVehicle;
class RetailWorldAi;
class RetailWorldHud;
class RetailWorldSound;
struct RetailLevelObjectTables;

// ------------------------------------------------------------------ ported callees
// Vehicle::shooted(int, LevelObject*) 0x308e81:
//   if (isDead()) return;                      vt+0x54 Vehicle::isDead 0x307b71
//   applyDamage(amount, source, false);        vt+0x84 Vehicle::applyDamage 0x30a2e1
//   if (Lock::getInstance()->target == this)   0x2fd1cd, +4
//       Lock::getInstance()->billboard->activateAnimation();  (+8 byte +0x1fc = 1)
// Vehicle::applyDamage reads neither source nor the flag (RetailVehicle::applyDamage(amount)). `lock`
// is Lock::getInstance's owner, resolved only where the original first calls getInstance (0x308ea8).
void retailVehicleShooted(RetailVehicle &, std::int32_t amount, RetailLevelObject *source,
                          const std::function<RetailLockInstance &()> &lock);

// BloodSplashAnimCallback(ITimelineController*, void *data) 0x2f2c35: data is the splash's
// ISceneNode; (*getAnimators().begin())->getTimelineCtrl() (vt+0x44, no empty-list or NULL test),
// jumpTo(+0x10 startTime) (vt+0xc), setScale(0.0f) (vt+0x48). The controller argument is unread.
// `data` is the RetailActorSceneNode the timeline's callbackData holds.
void retailBloodSplashAnimCallback(RetailTimeline &, void *data);

// ------------------------------------------------------------------ owners
// Every owner is resolved at each call (a world owner exists only once its load step has run).
struct RetailWorldCharacterCombatOwners {
    std::function<RetailPlayerObject *()> player;        // PlayerTest::GetPlayer 0x300dc9 (NULL before step 9)
    std::function<RetailLevelObjectTables &()> tables;   // LevelObject::s_type
    std::function<RetailEventManager &()> events;        // Application +0x38 EventManager
    std::function<RetailScenePoolManager &()> pools;     // SceneNodeManager::getInstance 0x321b21
    std::function<RetailActorGraph &()> graph;           // device scene manager root scene node
    std::function<RetailScenePoolTimer &()> timer;       // Application::GetDevice()->getTimer()
    std::function<RetailLockInstance &()> lock;          // Lock::getInstance 0x2fd1cd (Vehicle::shooted)
    std::function<const RetailFactions &()> factions;    // Factions::s_factions (the session's table)
    std::function<RetailCameraManager &()> camera;       // CameraManager::getInstance (the application's)
    std::function<RetailControlManager &()> controls;    // Application +0x48 CControlManager
    std::function<RetailWorldAi &()> ai;                 // K21: AIManager::getInstance 0x2dbae9 and its views
    std::function<RetailWorldSound &()> sound;           // K12: SoundManager (combatPlaySound)
    std::function<RetailWorldHud &()> hud;               // K11: CHudManager (hitWarning)
    RetailRandom48 &random;                              // libc lrand48 (the application's stream)
    RetailSpawnSeatVehicles &seats;                      // K20: the Vehicle behind a Character +188 seat
};

// ------------------------------------------------------------------ the host
class RetailWorldCharacterCombat final : public RetailCharacterCombatHost {
  public:
    explicit RetailWorldCharacterCombat(const RetailWorldCharacterCombatOwners &);
    RetailWorldCharacterCombat(const RetailWorldCharacterCombat &) = delete;
    RetailWorldCharacterCombat &operator=(const RetailWorldCharacterCombat &) = delete;

    std::int32_t combatRand48() override;
    void combatPlaySound(std::int32_t id) override; // K12
    std::uint32_t combatRealTime() override;
    // ---- other objects
    std::int32_t objectCategory(RetailCombatObject) override;
    RetailCombatPoint objectPosition(RetailCombatObject) override;
    std::int32_t objectAnimation(RetailCombatObject) override;
    bool objectIsDead(RetailCombatObject) override;
    std::uint32_t objectFlags4(RetailCombatObject) override;
    std::int32_t objectFaction(RetailCombatObject) override;
    void objectPunched(RetailCombatObject, std::int32_t animation, std::int32_t damage,
                       RetailCombatObject attacker) override;
    void objectApplyDamage(RetailCombatObject, std::int32_t amount, RetailCombatObject source, bool flag) override;
    void objectShooted(RetailCombatObject, std::int32_t damage, RetailCombatObject source) override;
    bool castRay(RetailCombatObject self, const RetailCombatPoint &source, const RetailCombatPoint &ray,
                 RetailCombatPoint &point, RetailCombatPoint &normal, RetailCombatObject &hit) override;
    // ---- the Player
    RetailCombatObject playerObject() override;
    RetailCombatObject playerVehicle() override;
    std::int32_t playerUnknown372() override;
    std::uint32_t playerFlags240() override;
    void playerClearHitByCar() override;
    const RetailFactions &factions() override;
    // ---- singletons
    RetailCombatPoint cameraPosition() override;
    RetailCombatPoint cameraLookAt() override;
    void hitWarning(std::int32_t index) override; // K11
    void controlUnlock() override;
    void addNpcAi(RetailCombatObject npc, std::int32_t state) override;
    void addVehicleAi(RetailCombatObject vehicle, std::int32_t state) override;
    void raiseNpcEvent(std::int32_t state, RetailCombatObject npc) override;
    void raiseNpcDespawn(RetailCombatObject npc) override;
    // ---- blood splash scene
    void *grabBloodSplash(std::int32_t pool) override;
    void setMaterialFlag(void *node, std::uint32_t flag, bool value) override;
    void addToRoot(void *node) override;
    void setNodeVisible(void *node, bool) override;
    void setNodePosition(void *node, const RetailCombatPoint &) override;
    void updateNodeAbsolutePosition(void *node, bool) override;
    bool restartBloodSplashTimeline(void *node) override;

    const RetailWorldCharacterCombatOwners &owners() const { return o; }
    // OG-274: Character::m_bloodSplash as a scene: the RetailActorScene this host's grabBloodSplash
    // returned (NULL or any other pointer throws, naming `caller`). GS3DStuff::updateVisibility's reads.
    RetailActorScene &bloodSplashScene(void *node, const char *caller) { return splash(node, caller); }

  private:
    RetailPlayerObject &requirePlayer(const char *caller);
    RetailActorScene &splash(void *node, const char *caller);
    RetailWorldCharacterCombatOwners o;
    std::unordered_set<const void *> grabbed; // the scenes grabBloodSplash returned
};

// ------------------------------------------------------------------ K19 composition
// A RetailCharacterCombatHost-derived interface (RetailNpcCombatHost) whose inherited rows are this
// cluster's: each forwards to the RetailWorldCharacterCombat. The derived interface's own rows stay
// the deriving class's.
template <class Base> class RetailWorldCharacterCombatForward : public Base {
  public:
    explicit RetailWorldCharacterCombatForward(RetailWorldCharacterCombat &host) : characterCombat(host) {}

    std::int32_t combatRand48() override { return characterCombat.combatRand48(); }
    void combatPlaySound(std::int32_t id) override { characterCombat.combatPlaySound(id); }
    std::uint32_t combatRealTime() override { return characterCombat.combatRealTime(); }
    std::int32_t objectCategory(RetailCombatObject o) override { return characterCombat.objectCategory(o); }
    RetailCombatPoint objectPosition(RetailCombatObject o) override { return characterCombat.objectPosition(o); }
    std::int32_t objectAnimation(RetailCombatObject o) override { return characterCombat.objectAnimation(o); }
    bool objectIsDead(RetailCombatObject o) override { return characterCombat.objectIsDead(o); }
    std::uint32_t objectFlags4(RetailCombatObject o) override { return characterCombat.objectFlags4(o); }
    std::int32_t objectFaction(RetailCombatObject o) override { return characterCombat.objectFaction(o); }
    void objectPunched(RetailCombatObject o, std::int32_t animation, std::int32_t damage,
                       RetailCombatObject attacker) override {
        characterCombat.objectPunched(o, animation, damage, attacker);
    }
    void objectApplyDamage(RetailCombatObject o, std::int32_t amount, RetailCombatObject source, bool flag) override {
        characterCombat.objectApplyDamage(o, amount, source, flag);
    }
    void objectShooted(RetailCombatObject o, std::int32_t damage, RetailCombatObject source) override {
        characterCombat.objectShooted(o, damage, source);
    }
    bool castRay(RetailCombatObject self, const RetailCombatPoint &source, const RetailCombatPoint &ray,
                 RetailCombatPoint &point, RetailCombatPoint &normal, RetailCombatObject &hit) override {
        return characterCombat.castRay(self, source, ray, point, normal, hit);
    }
    RetailCombatObject playerObject() override { return characterCombat.playerObject(); }
    RetailCombatObject playerVehicle() override { return characterCombat.playerVehicle(); }
    std::int32_t playerUnknown372() override { return characterCombat.playerUnknown372(); }
    std::uint32_t playerFlags240() override { return characterCombat.playerFlags240(); }
    void playerClearHitByCar() override { characterCombat.playerClearHitByCar(); }
    const RetailFactions &factions() override { return characterCombat.factions(); }
    RetailCombatPoint cameraPosition() override { return characterCombat.cameraPosition(); }
    RetailCombatPoint cameraLookAt() override { return characterCombat.cameraLookAt(); }
    void hitWarning(std::int32_t index) override { characterCombat.hitWarning(index); }
    void controlUnlock() override { characterCombat.controlUnlock(); }
    void addNpcAi(RetailCombatObject npc, std::int32_t state) override { characterCombat.addNpcAi(npc, state); }
    void addVehicleAi(RetailCombatObject vehicle, std::int32_t state) override {
        characterCombat.addVehicleAi(vehicle, state);
    }
    void raiseNpcEvent(std::int32_t state, RetailCombatObject npc) override { characterCombat.raiseNpcEvent(state, npc); }
    void raiseNpcDespawn(RetailCombatObject npc) override { characterCombat.raiseNpcDespawn(npc); }
    void *grabBloodSplash(std::int32_t pool) override { return characterCombat.grabBloodSplash(pool); }
    void setMaterialFlag(void *node, std::uint32_t flag, bool value) override {
        characterCombat.setMaterialFlag(node, flag, value);
    }
    void addToRoot(void *node) override { characterCombat.addToRoot(node); }
    void setNodeVisible(void *node, bool value) override { characterCombat.setNodeVisible(node, value); }
    void setNodePosition(void *node, const RetailCombatPoint &p) override { characterCombat.setNodePosition(node, p); }
    void updateNodeAbsolutePosition(void *node, bool recursive) override {
        characterCombat.updateNodeAbsolutePosition(node, recursive);
    }
    bool restartBloodSplashTimeline(void *node) override { return characterCombat.restartBloodSplashTimeline(node); }

  protected:
    RetailWorldCharacterCombat &characterCombat;
};
