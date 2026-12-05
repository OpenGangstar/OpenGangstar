#include "world_host_targets.h"

#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_camera.h"
#include "retail_events.h"
#include "retail_npc.h"
#include "retail_player_camera.h"
#include "retail_weapon_manager.h"

#include <algorithm>
#include <stdexcept>

// ---- NPC::notifyTargeted 0x2fedad --------------------------------------------------------------
void retailNpcNotifyTargeted(RetailLevelObject &npc, bool targeted, RetailLevelObject *character,
                             const RetailWeaponState *currentWeapon, RetailEventManager &events,
                             const std::function<void(RetailLevelObject *)> &storeTargetingCharacter) {
    constexpr std::int32_t evNpc = 16;
    std::int32_t state = 4;
    if (targeted) {
        storeTargetingCharacter(character); // NPC +312 (0x2fee08)
        if (!currentWeapon)
            throw std::logic_error("NPC::notifyTargeted(true) dereferences a NULL current weapon.");
        if (currentWeapon->isGun() || currentWeapon->isProjectile())
            state = 3;
    }
    // EvNPC on the stack: vtable, id 16 (+4), state (+8), npc (+12); raise; ~EvNPC.
    events.raise(RetailAiEvent(evNpc, state, &npc));
}

// ---- CameraManager ---------------------------------------------------------------------------
RetailWorldTargetCamera::RetailWorldTargetCamera(RetailCameraManager &camera, RetailPlayerCameraHost &cameraHost)
    : manager(camera), host(cameraHost) {}

std::int32_t RetailWorldTargetCamera::mode() { return manager.mode; }

void RetailWorldTargetCamera::enterMode(std::int32_t mode, RetailTargetEntity &source, float transition,
                                        bool opaqueFlag) {
    manager.enterMode(host, mode, host.identity(source), transition, opaqueFlag ? 1 : 0);
}

// ---- PlayerTest::_SetTarget callees -------------------------------------------------------------
RetailWorldPlayerTargets::RetailWorldPlayerTargets(RetailEventManager &eventManager, RetailWeaponManager &weaponManager,
                                                   RetailPlayerTargetCamera &camera, RetailPlayerCombatSource &player,
                                                   RetailLockInstance &lock)
    : events(eventManager), weapons(weaponManager), cameraView(camera), combat(player), locks(lock) {}

void RetailWorldPlayerTargets::notifyNpcTargeted(RetailTargetEntity &entity, bool targeted, RetailTargetEntity &source) {
    auto *npc = dynamic_cast<RetailNpc *>(&entity);
    if (!npc)
        throw std::logic_error("NPC::notifyTargeted: the category-5 target is not a native NPC.");
    auto *character = dynamic_cast<RetailLevelObject *>(&source);
    if (!character)
        throw std::logic_error("NPC::notifyTargeted: the Character argument is not a LevelObject.");
    retailNpcNotifyTargeted(*npc, targeted, character, weapons.getCurrentWeapon(), events,
                            [npc](RetailLevelObject *value) { npc->setTargetingCharacter(value); });
}

RetailPlayerTargetCamera &RetailWorldPlayerTargets::camera() { return cameraView; }

void RetailWorldPlayerTargets::combatIdle(RetailTargetEntity &source) {
    retailCharacterGoToCombatIdle(combat.playerCombat(source));
}

RetailPlayerTargetLock &RetailWorldPlayerTargets::lock() {
    locks.getInstance();
    return locks;
}

// ---- LevelObject target / highlight hosts ---------------------------------------------------------
RetailWorldLevelObjectTargets::RetailWorldLevelObjectTargets(
    RetailCharacterHost &characterHost, RetailLockInstance &lock, RetailActorGraph &sceneGraph,
    std::function<const RetailLevelObjectHighlights *()> highlightOwner)
    : characters(characterHost), locks(lock), graph(sceneGraph), highlights(std::move(highlightOwner)) {}

RetailCharacterTarget &RetailWorldLevelObjectTargets::player() {
    auto *player = characters.player();
    if (!player)
        throw std::logic_error("PlayerTest::GetPlayer() is NULL; the original dereferences it (+264).");
    return player->target();
}

RetailLevelObjectLock &RetailWorldLevelObjectTargets::lock() {
    locks.getInstance();
    return locks;
}

void RetailWorldLevelObjectTargets::removeChild(RetailActorScene &main, RetailActorScene &highlight) {
    // ISceneNode::removeChild 0x2731f5 on the main scene's root (OG-244 nested edge): a non-child
    // returns false with no effect; a child loses its Parent / SceneManager and the edge's grab.
    graph.removeChild(main.root(), &highlight.root());
}

const RetailLevelObjectHighlights &RetailWorldLevelObjectTargets::highlightTables() {
    const auto *tables = highlights ? highlights() : nullptr;
    if (!tables)
        throw std::logic_error("LevelObject::s_highlights / s_highlightsIcons: the session's RetailSessionHost (the "
                               "LevelObject::loadHighlights 0x316a85 owner) does not exist yet.");
    return *tables;
}

// ---- Explosion's Lock rows --------------------------------------------------------------------
RetailLockExplosionTargets::RetailLockExplosionTargets(RetailLockInstance &lock) : locks(lock) {}

RetailEffectObject RetailLockExplosionTargets::lockTarget() { return locks.getInstance().target(); }

void RetailLockExplosionTargets::lockClearTarget() { locks.getInstance().setTarget(nullptr); }
