#include "world_host_achievements.h"

#include "retail_achievements.h"
#include "retail_character.h"
#include "retail_npc.h"

#include <stdexcept>

namespace {
// Character::isPlayer, then the Character as NPC: RetailCharacter::isPlayer (host.player() ==
// this, as 0x2f1999 compares against PlayerTest::GetPlayer), RetailNpc::npcCategory428 (+428) and
// RetailNpc::isCop 0x2fd635.
class CharacterDeathSubject final : public RetailAchievementDeathSubject {
  public:
    explicit CharacterDeathSubject(RetailCharacter &character) : character(character) {}
    bool isPlayer() override { return character.isPlayer(); }
    std::int32_t category428() override { return npc().npcCategory428(); }
    bool isCop() override { return npc().isCop(); }

  private:
    RetailNpc &npc()
    {
        auto *npc = dynamic_cast<RetailNpc *>(&character);
        if (!npc)
            throw std::logic_error("AchievementManager::recordDeath 0x345ba5 reads a non-player Character as an NPC.");
        return *npc;
    }
    RetailCharacter &character;
};
}

void RetailWorldAchievements::recordDeath(RetailCharacter &character)
{
    CharacterDeathSubject subject(character);
    recordDeath(subject);
}

void RetailWorldAchievements::recordDeath(RetailAchievementDeathSubject &subject)
{
    if (subject.isPlayer()) {
        achievements.recordPlayerDeath();
        return;
    }
    const auto category = subject.category428();
    // 0x345bd8 jumps to 0x345bda (the isCop call) for categories 5 and 6 only.
    const bool cop = (category == 5 || category == 6) && subject.isCop();
    achievements.recordNpcDeath(category, cop);
}

void RetailWorldAchievements::recordShopCarRental(std::int32_t id) { achievements.recordShopCarRental(id); }
void RetailWorldAchievements::recordShopWeapon(std::int32_t id) { achievements.recordShopWeapon(id); }
void RetailWorldAchievements::recordRanOverPed() { achievements.recordRanOverPed(); }
void RetailWorldAchievements::recordDamage(std::int32_t amount) { achievements.recordDamage(amount); }
void RetailWorldAchievements::recordOnJump(std::int32_t flags) { achievements.recordOnJump(flags); }
void RetailWorldAchievements::recordVehicleSpeed(std::int32_t kph) { achievements.recordVehicleSpeed(kph); }
void RetailWorldAchievements::recordDestroyedVehicle(RetailVehicle &) { recordDestroyedVehicle(); }
void RetailWorldAchievements::recordDestroyedVehicle() { achievements.recordDestroyedVehicle(); }
void RetailWorldAchievements::recordWeapon(std::int32_t type, bool locked) { achievements.recordWeapon(type, locked); }
