#pragma once

// OG-668: Character::showBloodSplash 0x2f30d5's last part (0x2f3114..0x2f314e), the restart of the splash scene's
// timeline, over the scene CityRender (city_items.cpp CityItemWorld) or the retail session (world_host_npc_combat.cpp)
// grabbed from Character::s_bloodsplash's pool.

#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "retail_timeline.h"
#include "world_host_npc_combat.h"

// Returns whether the first animator has a timeline controller (0x2f3128: a NULL one ends the function).
inline bool retailRestartBloodSplashTimeline(RetailActorSceneNode &root) {
    // 0x2f3116..0x2f3122: *getAnimators().begin() with no empty-list test, then getTimelineCtrl (vt+0x44).
    if (root.animatorCount() == 0)
        throw RetailCombatError("Character::showBloodSplash 0x2f3116: the blood splash scene has no animator; the "
                               "original reads the empty list's head.");
    auto *timeline = retailFirstAnimatorTimeline(root);
    if (!timeline)
        return false;
    timeline->setLoop(false);                // 0x2f3130 vt+0x40
    timeline->jumpTo(timeline->startTime()); // 0x2f313a vt+0xc jumpTo(+0x10)
    timeline->setScale(1.0f);                // 0x2f3144 vt+0x48
    // 0x2f314c / 0x2f314e: +0xc callbackData = m_bloodSplash (its ISceneNode), +8 = BloodSplashAnimCallback.
    timeline->setCallback(retailBloodSplashAnimCallback, &root);
    return true;
}
