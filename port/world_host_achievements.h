#pragma once

// OG-188 (HOST_INVENTORY.md cluster K13): the AchievementManager callees of the world hosts,
// bound to the native AchievementManager owner, RetailAchievementState (retail_achievements.h).
//
// RetailWorldAchievements is a facade part (HOST_INVENTORY.md "Implementation pattern"): a plain
// class whose methods are the bodies of the ten K13 host methods. The facade owners of the host
// interfaces (K04/K05 RetailPlayerObjectHost, K08/K09 RetailVehicleHost, K14 RetailWeaponHost,
// K17 RetailCharacterHost / RetailNpcHost, K27 RetailLevelObjectKindsHost) forward each override
// here:
//
//   RetailCharacterHost::recordDeath(RetailCharacter &)     -> recordDeath          0x345ba5
//   RetailLevelObjectKindsHost::recordShopCarRental(id)      -> recordShopCarRental  0x345915
//   RetailLevelObjectKindsHost::recordShopWeapon(id)         -> recordShopWeapon     0x345925
//   RetailNpcHost::recordRanOverPed()                        -> recordRanOverPed     0x345a49
//   RetailPlayerObjectHost::recordDamage(amount)             -> recordDamage         0x345881
//   RetailVehicleHost::recordOnJump(flags)                   -> recordOnJump         0x345905
//   RetailVehicleHost::recordVehicleSpeed(kph)               -> recordVehicleSpeed   0x3458c5
//   RetailVehicleHost::recordDamage(damage)                  -> recordDamage         0x345881
//   RetailVehicleHost::recordDestroyedVehicle(RetailVehicle&)-> recordDestroyedVehicle 0x345ae5
//   RetailWeaponHost::recordWeapon(type, locked)             -> recordWeapon         0x345935
//
// Original layout. AchievementManager has no instance state: setup() 0x344f3d returns a
// function-static empty object, stored in s_achievementManager (0x4bb404) by the static
// initializer, and every method works on the class statics:
//   s_statCount 0x4bb3e4, s_ruleCount 0x4bb3e8, s_achievementCount 0x4bb3ec,
//   s_stats 0x4bb3f0 (Stat[36 bytes]: +0 type, +4 format, +8 text, +0xc value, +0x10 rule IDLinks),
//   s_rules 0x4bb3f4 (AchievementRule[36]: +0 operation, +4 stat, +8 threshold, +0xc flags
//     (bit 2 = latched), +0x10 achievement IDLinks),
//   s_achievements 0x4bb3f8 (Achievement[24]: +0 category, +4 rule count, +8 rule IDs,
//     +0xc/+0x10 texts, +0x14 flags (bit 2 = completed)),
//   s_completedAchievements (STLport list of Achievement*, the notification queue).
// RetailAchievementState holds the same data: stats (value words), ruleComplete (rule bit 2),
// achievementComplete (achievement bit 2), statRules / ruleAchievements (the IDLinks built by
// init 0x3450d9) and notifications (the completed list, as IDs). The `this` the methods take
// is never read, so the part keeps a reference to the one state and no manager object.
//
// One state, one owner. The session (K01) owns the RetailAchievementState and constructs this
// part over it; every world host reaches the same state through it. vulkan.cpp's
// CityRender::achievements is a second owner that OG-151 deletes (port/HOST_INVENTORY.md K13).

#include <cstdint>

class RetailAchievementState;
class RetailCharacter;
class RetailVehicle;

// The three reads AchievementManager::recordDeath 0x345ba5 makes of its Character, in order:
// Character::isPlayer 0x2f1999 (call at 0x345bb0); for a non-player, the NPC word +428
// (ldr [r4, #0x1ac] at 0x345bbc, the Character static_cast to NPC); NPC::isCop 0x2fd635 (call at
// 0x345bdc), read only for categories 5 and 6.
class RetailAchievementDeathSubject {
  public:
    virtual ~RetailAchievementDeathSubject() = default;
    virtual bool isPlayer() = 0;
    virtual std::int32_t category428() = 0;
    virtual bool isCop() = 0;
};

class RetailWorldAchievements {
  public:
    explicit RetailWorldAchievements(RetailAchievementState &state) : achievements(state) {}

    // AchievementManager::recordDeath 0x345ba5: player -> stat 5; NPC -> per category (0/1 -> 2,
    // 2 -> 3, 3 -> 4, 5/6 -> 4 for a cop else 3, other categories none), then stat 1. The
    // RetailCharacter overload reads RetailCharacter::isPlayer, npcCategory428 and, for an NPC,
    // RetailNpc::isCop. A non-player Character that is not a RetailNpc throws std::logic_error
    // (the original static_casts every non-player Character to NPC).
    void recordDeath(RetailCharacter &character);
    void recordDeath(RetailAchievementDeathSubject &subject);
    // 0x345915 / 0x345925: updateMaskStat(38 / 37, id) with the Shop id as the bit.
    void recordShopCarRental(std::int32_t id);
    void recordShopWeapon(std::int32_t id);
    // 0x345a49: incrementStat(20, 1).
    void recordRanOverPed();
    // 0x345881: setMaxStat(18, amount) (both PlayerTest::applyDamage 0x3014c6 and
    // Vehicle::collision 0x31360e reach it); the two getValue reads around it are discarded.
    void recordDamage(std::int32_t amount);
    // 0x345905: updateMaskStat(41, flags). Vehicle::UpdatePhysic 0x30f58c passes the jump state
    // byte +0x71 (+113, RetailVehiclePhysic::jumpFlags) as a bit index, not a mask.
    void recordOnJump(std::int32_t flags);
    // 0x3458c5: setMaxStat(14, kph).
    void recordVehicleSpeed(std::int32_t kph);
    // 0x345ae5: incrementStat(12, 1). The Vehicle is not read, so both overloads are the same body.
    void recordDestroyedVehicle(RetailVehicle &vehicle);
    void recordDestroyedVehicle();
    // 0x345935: stat 28 bit `type` cleared when locked, set when unlocked; updateStat(28).
    void recordWeapon(std::int32_t type, bool locked);

    RetailAchievementState &state() const { return achievements; }

  private:
    RetailAchievementState &achievements;
};
