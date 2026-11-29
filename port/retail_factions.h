#pragma once

// OG-170: Factions (src/game/meta/Factions.cpp), the static faction relation table.
//
//   Factions::s_factions  int[6] in .bss (zero before the first init)
//   init                  0x2fbf79  [0], [3], [4], [5] = Neutral; [1] = Friendly; [2] = Enemy
//   setFactionAsNeutral   0x2fbf9d  setFactionAsFriendly 0x2fbfb5  setFactionAsEnemy 0x2fbfcd
//   isFactionNeutral      0x2fbfe5  isFactionFriendly    0x2fc009  isFactionEnemy    0x2fc02d
//
// ONE application-owned instance stands for the static table. PlayerTest(b2World*) 0x303701 runs
// init (RetailPlayerObject's constructor). The original indexes the table without a bound check;
// an index outside 0..5 is undefined behaviour there and throws std::out_of_range here.
//
// OG-181 ownership: production owns the ONE table as CityRender::factions (vulkan.cpp), which lives
// as long as the game world it belongs to; nothing else in production constructs one. The
// production world load runs init when it creates the CityRender (the PlayerTest ctor's 0x3039e6),
// after restoring a checkpoint (SaveGame::LoadAndApply -> PlayerTest::Respawn, 0x304ba0) and on a
// death failure's respawn (GSFailure::update -> PlayerTest::Respawn). The test-only canonical
// world (RetailPlayerObject) borrows its own owner's table the same way. Consumers borrow it:
//   RetailPlayerWorld::factions          PlayerTest ctor 0x3039e6 init
//   RetailCharacterCombatHost::factions  Character::shoot 0x2f5ce0 isFactionFriendly
//   RetailTravelHooks::factions          Script::executeCommand 0x33c8e0 setFactionAsEnemy (ActorAttack 29;
//                                        production: bindRetailScriptWorld at every script site)
//   retailNpcIsHostileTo (argument)      NPC::isHostileTo 0x2fe14e isFactionEnemy
// Original callers still unported: GameObjectManager::getDistanceFromAttackableTarget 0x316098
// (isFactionFriendly) / 0x3160c4 (isFactionEnemy), and the canonical RetailPlayerObject's Respawn
// (0x304ba0). setFactionAsNeutral, setFactionAsFriendly and isFactionNeutral have no caller in the
// original.

#include <array>
#include <cstdint>

class RetailFactions {
  public:
    enum Relation : std::int32_t { neutral = 0, friendly = 1, enemy = 2 };

    void init();                                  // 0x2fbf79
    void setFactionAsNeutral(std::int32_t faction);  // 0x2fbf9d
    void setFactionAsFriendly(std::int32_t faction); // 0x2fbfb5
    void setFactionAsEnemy(std::int32_t faction);    // 0x2fbfcd
    bool isFactionNeutral(std::int32_t faction) const;  // 0x2fbfe5
    bool isFactionFriendly(std::int32_t faction) const; // 0x2fc009
    bool isFactionEnemy(std::int32_t faction) const;    // 0x2fc02d

    const std::array<std::int32_t, 6> &relations() const { return table; }

  private:
    std::int32_t &at(std::int32_t faction);
    std::int32_t at(std::int32_t faction) const;
    std::array<std::int32_t, 6> table{}; // Factions::s_factions (.bss)
};
