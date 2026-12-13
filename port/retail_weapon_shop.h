#pragma once
// OG-483: MenuManager::s_WeaponShopData, the one weapon shop table of the port (no game-object dependencies, so the
// asset loader's CityRender route and the retail WeaponManager / Menus::ServiceWeaponShop share it).
#include <array>
#include <cstdint>

// MenuManager::s_WeaponShopData 0x47b074 (20-byte records; count s_WeaponShopDataCount 0x41922c = 8): the price word,
// the +4 word whose low halfword is the category (163 weapon, 73 health/armor) and whose high
// halfword (asr 16) is the weapon index (category 73: 1 the vest, 2 the health), the +8 item text id, the +0xc
// icon frame label and the +0x10 word Menus::ServiceWeaponShop::Refresh 0x2e7ac5 reads as "not sold outside the
// in-game shop" (OG-483: Menus::ServiceWeaponShop and getKeepWeaponsWhenBustedCost read this one table).
struct RetailWeaponShopEntry {
    std::int32_t price;
    std::uint32_t code;
    std::int32_t textId = -1;
    const char *frame = nullptr;
    std::int32_t restricted = 0;
};
inline constexpr std::array<RetailWeaponShopEntry, 8> retailWeaponShopData{{
    {100, 0x00020049, 0x3045, "health", 0},
    {200, 0x00010049, 0x3046, "vest", 1},
    {250, 0x000100a3, 0x303f, "beretta", 0},
    {750, 0x000500a3, 0x3040, "uzi", 0},
    {1000, 0x000400a3, 0x3041, "shotgun", 0},
    {1500, 0x000300a3, 0x3042, "ak47", 1},
    {2500, 0x000800a3, 0x3043, "sniper", 1},
    {5000, 0x000700a3, 0x3044, "rpg", 1},
}};
