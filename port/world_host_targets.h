#pragma once

// OG-187 (HOST_INVENTORY.md cluster K03): the production lock and targeting hosts, over the
// native Lock (retail_lock.h) and the other native owners. See LOCK.md.
//
//   RetailWorldPlayerTargets       RetailPlayerTargetHost: the callees of PlayerTest::_SetTarget
//                                  0x301261 (what RetailPlayerObjectHost::targetWorld returns)
//   RetailWorldTargetCamera        RetailPlayerTargetCamera: CameraManager::getInstance 0x332539,
//                                  its mode word +0x10 and enterMode 0x3322bd
//   RetailWorldLevelObjectTargets  RetailLevelObjectTargetHost + RetailLevelObjectHighlightHost
//   RetailLockExplosionTargets     the RetailExplosionHost lockTarget / lockClearTarget part
//                                  (Explosion::applyExplosionDamage 0x32f769's Lock reads)
//   retailNpcNotifyTargeted        NPC::notifyTargeted(bool, Character*) 0x2fedad

#include "retail_character.h"
#include "retail_character_target.h"
#include "retail_level_object.h"
#include "retail_lock.h"
#include "retail_weapon_effects.h"

#include <cstdint>
#include <functional>

class RetailActorGraph;
class RetailCameraManager;
class RetailEventManager;
class RetailPlayerCameraHost;
class RetailWeaponManager;
class RetailWeaponState;

// NPC::notifyTargeted(bool targeted, Character *character) 0x2fedad on `npc`:
//   weapon = Application->WeaponManager (+0x50)->getCurrentWeapon() 0x3314b9 (always read);
//   not targeted: EventManager (+0x38)::raise(EvNPC(16, 4, npc)), nothing else;
//   targeted: NPC +312 = character, then raise EvNPC(16, weapon->isGun() || weapon->isProjectile()
//   ? 3 : 4, npc). The targeted branch dereferences the weapon: NULL throws.
// `storeTargetingCharacter` is the NPC +312 store (RetailNpc::setTargetingCharacter), made before
// the raise as in the original. The EvNPC is the RetailAiEvent(16, state, npc) that the native
// EvNPC receivers read.
void retailNpcNotifyTargeted(RetailLevelObject &npc, bool targeted, RetailLevelObject *character,
                             const RetailWeaponState *currentWeapon, RetailEventManager &events,
                             const std::function<void(RetailLevelObject *)> &storeTargetingCharacter);

// CameraManager as PlayerTest::_SetTarget reaches it: the application RetailCameraManager driven
// through the OG-173 RetailPlayerCameraHost, whose identity() maps the LevelObject argument (the
// Player) to its camera object.
class RetailWorldTargetCamera final : public RetailPlayerTargetCamera {
  public:
    RetailWorldTargetCamera(RetailCameraManager &, RetailPlayerCameraHost &);
    std::int32_t mode() override;                                       // CameraManager +0x10
    void enterMode(std::int32_t mode, RetailTargetEntity &source, float transition,
                   bool opaqueFlag) override;                           // enterMode 0x3322bd

  private:
    RetailCameraManager &manager;
    RetailPlayerCameraHost &host;
};

// The Player's Character combat view (Character::goToCombatIdle 0x2f2581 runs on PlayerTest +4).
// Its owner is the Player frame host (HOST_INVENTORY.md K05); the native RetailPlayerObject does
// not implement RetailCharacterCombat itself.
class RetailPlayerCombatSource {
  public:
    virtual ~RetailPlayerCombatSource() = default;
    virtual RetailCharacterCombatContext playerCombat(RetailTargetEntity &player) = 0;
};

// The production RetailPlayerTargetHost: what RetailPlayerObjectHost::targetWorld() returns.
class RetailWorldPlayerTargets final : public RetailPlayerTargetHost {
  public:
    // Borrowed application owners: EventManager (Application +0x38), WeaponManager (+0x50), the
    // CameraManager view, the Player's combat view and Lock::s_lock.
    RetailWorldPlayerTargets(RetailEventManager &, RetailWeaponManager &, RetailPlayerTargetCamera &,
                             RetailPlayerCombatSource &, RetailLockInstance &);
    // NPC::notifyTargeted(targeted, source) 0x2fedad on the NPC (a native RetailNpc).
    void notifyNpcTargeted(RetailTargetEntity &npc, bool targeted, RetailTargetEntity &source) override;
    RetailPlayerTargetCamera &camera() override;      // CameraManager::getInstance 0x332539
    // Character::goToCombatIdle 0x2f2581 on the Player (retailCharacterGoToCombatIdle).
    void combatIdle(RetailTargetEntity &source) override;
    RetailPlayerTargetLock &lock() override;          // Lock::getInstance 0x2fd1cd

  private:
    RetailEventManager &events;
    RetailWeaponManager &weapons;
    RetailPlayerTargetCamera &cameraView;
    RetailPlayerCombatSource &combat;
    RetailLockInstance &locks;
};

// The production RetailLevelObjectTargetHost and RetailLevelObjectHighlightHost (the
// RetailLevelObjectWorld `targets` / `highlights` owners).
class RetailWorldLevelObjectTargets final : public RetailLevelObjectTargetHost,
                                            public RetailLevelObjectHighlightHost {
  public:
    // `characters.player()` is PlayerTest::GetPlayer 0x300dc9 (PlayerTest::s_player, Character
    // base); `locks` is Lock::s_lock.
    // `graph` is the device scene manager whose OG-244 nested edges removeChild detaches;
    // `highlights` resolves the session's LevelObject::s_highlights owner (NULL before it exists).
    RetailWorldLevelObjectTargets(RetailCharacterHost &characters, RetailLockInstance &locks, RetailActorGraph &graph,
                                  std::function<const RetailLevelObjectHighlights *()> highlights);
    // GetPlayer()'s common Character target (+264). The original dereferences without a NULL
    // check, so no Player throws.
    RetailCharacterTarget &player() override;
    RetailLevelObjectLock &lock() override; // Lock::getInstance 0x2fd1cd
    // ISceneNode::removeChild 0x2731f5 on the main scene's root: RetailActorGraph::removeChild(parent,
    // child) (OG-244, SCENE_GRAPH.md). Not a child: no effect (the original's false); a child (the
    // edge showHighlight(icon >= 0) or Character::showBloodPuddle made) is detached and its grab dropped.
    void removeChild(RetailActorScene &main, RetailActorScene &highlight) override;
    // OG-282: LevelObject::s_highlights / s_highlightsIcons, the session's RetailSessionHost::highlights.
    const RetailLevelObjectHighlights &highlightTables() override;

  private:
    RetailCharacterHost &characters;
    RetailLockInstance &locks;
    RetailActorGraph &graph;
    std::function<const RetailLevelObjectHighlights *()> highlights;
};

// RetailExplosionHost's two Lock rows (Explosion::applyExplosionDamage 0x32f769:
// `Lock::getInstance()->target == object` then `Lock::getInstance()->setTarget(0)`); the
// RetailExplosionHost facade (HOST_INVENTORY.md K15) forwards them here.
class RetailLockExplosionTargets {
  public:
    explicit RetailLockExplosionTargets(RetailLockInstance &);
    RetailEffectObject lockTarget();  // Lock::getInstance()->target (+4)
    void lockClearTarget();           // Lock::getInstance()->setTarget(0)

  private:
    RetailLockInstance &locks;
};
