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
