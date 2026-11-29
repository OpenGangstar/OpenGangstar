#include "retail_factions.h"

#include <stdexcept>
#include <string>

std::int32_t &RetailFactions::at(std::int32_t faction) {
    if (faction < 0 || faction >= std::int32_t(table.size()))
        throw std::out_of_range("Factions::s_factions index " + std::to_string(faction));
    return table[std::size_t(faction)];
}

std::int32_t RetailFactions::at(std::int32_t faction) const {
    return const_cast<RetailFactions *>(this)->at(faction);
}

// Factions::init 0x2fbf79: the stores in their original order ([0], [3], [4], [5] = 0, [1] = 1,
// [2] = 2).
void RetailFactions::init() {
    table[0] = neutral;
    table[3] = neutral;
    table[4] = neutral;
    table[5] = neutral;
    table[1] = friendly;
    table[2] = enemy;
}

void RetailFactions::setFactionAsNeutral(std::int32_t faction) { at(faction) = neutral; }
void RetailFactions::setFactionAsFriendly(std::int32_t faction) { at(faction) = friendly; }
void RetailFactions::setFactionAsEnemy(std::int32_t faction) { at(faction) = enemy; }
bool RetailFactions::isFactionNeutral(std::int32_t faction) const { return at(faction) == neutral; }
bool RetailFactions::isFactionFriendly(std::int32_t faction) const { return at(faction) == friendly; }
bool RetailFactions::isFactionEnemy(std::int32_t faction) const { return at(faction) == enemy; }
