#pragma once
// OG-190 test only: strict implementations of the K04 facade's other-cluster parts
// (world_host_player.h; the K05 / K06 / K07 parts are the session's RetailWorldPlayerFrame / RetailWorldPlayerVehicle /
// RetailWorldPlayerScript, OG-203 / OG-280 / OG-205). Every method records its reach (cluster and name) and throws
// RetailOtherClusterReached, as tests/world_session_strict_hosts.h does for the host interfaces.

#include "world_host_player.h"
#include "world_host_targets.h"
#include "world_session_reach.h"

struct StrictPlayerHudPart : RetailPlayerHudPart {
    bool isNearShop() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::isNearShop"); }
    void nearShop() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::nearShop"); }
    void notNearShop() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::notNearShop"); }
    void switchWeapon() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::switchWeapon"); }
    void walking() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::walking"); }
    RetailWeaponHud &weaponHud() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::weaponHud"); }
    void showCash(bool) override { retailWorldSessionReach("K11", "RetailPlayerHudPart::showCash"); }
    void retroEffect(bool) override { retailWorldSessionReach("K11", "RetailPlayerHudPart::retroEffect"); }
};

struct StrictPlayerSoundPart : RetailPlayerSoundPart {
    void playSound(std::int32_t, bool) override { retailWorldSessionReach("K12", "RetailPlayerSoundPart::playSound"); }
    void stopSound(std::int32_t) override { retailWorldSessionReach("K12", "RetailPlayerSoundPart::stopSound"); }
};

struct StrictPlayerCombatSource : RetailPlayerCombatSource {
    RetailCharacterCombatContext playerCombat(RetailTargetEntity &) override {
        retailWorldSessionReach("K05", "RetailPlayerCombatSource::playerCombat");
    }
};
