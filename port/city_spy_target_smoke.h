#pragma once

#include "city_car_arrest_smoke.h"

#include <array>
#include <functional>
#include <string>
#include <string_view>

// OG-697: the automated runs of script 25's tail with an attack on the spied target (MISSIONS.md "OG-697").
struct CitySpyTargetSmokeHost {
    const CityCarArrestSmokeHost* common = nullptr;
    const CityTerrain* terrain = nullptr;
    std::string target;                                         // the SpyTarget's target
    std::function<bool()> tailing;                              // the tail runs
    std::function<void(const std::array<float, 3>&)> place;     // shortcut: the player on foot at a place
    std::function<void()> giveBeretta;                          // shortcut: the Beretta, current, with ammunition
    std::function<bool()> failureShown;                         // GSFailure is up
};

// `mode` (OPENGANGSTAR_OG697_SPY): "shot" (the attack button with the Beretta), "car" (the player drives into him),
// "blast" (his NPC::notifyAttacked as an explosion raises it) or "none" (the same place, no attack). Each attack must fail
// the mission through EvNPC 9 and show the failure screen; "none" must not. Throws otherwise.
void citySpyTargetSmoke(const CitySpyTargetSmokeHost& host, const CityOpening& opening, std::string_view mode);
