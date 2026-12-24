// OG-697: script 25's tail with an attack on Loco_00 (city_spy_target_smoke.h).
#include "city_spy_target_smoke.h"

#include "city_vehicle_physics.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

void citySpyTargetSmoke(const CitySpyTargetSmokeHost& host, const CityOpening& opening, std::string_view mode)
{
    auto& playback = *host.common->playback;
    const auto fail = [&](const std::string& what) {
        throw std::runtime_error("OG-697 smoke (" + std::string(mode) + "): " + what);
    };
    const auto frame = [&] { host.common->update(16, false); };
    const auto target = [&]() -> CityFightOpponent& {
        const auto found = playback.locoOpponents.find(host.target);
        if (found == playback.locoOpponents.end() || !found->second.spied) fail(host.target + " is not the tail's target.");
        return found->second;
    };
    const auto distance = [&] {
        const auto& at = target().pose.position;
        const auto& from = playback.vehicle && playback.vehicle->occupied ? playback.vehicle->position : playback.player->position;
        return std::hypot(at[0] - from[0], at[1] - from[1]);
    };
    // At the ring's near part, away from the edges the condition itself fails at.
    const auto stand = [&] {
        const auto& at = target().pose.position;
        const float dx = playback.player->position[0] - at[0], dy = playback.player->position[1] - at[1];
        const float length = std::max(std::hypot(dx, dy), 1.f);
        host.place({at[0] + dx / length * 600.f, at[1] + dy / length * 600.f, at[2]});
    };
    // The first Mission::update after the tutorial makes his Character.
    for (int step = 0; step < 60 && !playback.locoOpponents.count(host.target); ++step) frame();
    if (!host.tailing() || playback.missionFailure) fail("the tail does not run.");
    stand();
    frame();
    target().health = 5000; // shortcut: the hit does not kill him, so only the event can end the mission
    const auto attacks = playback.spiedTargetAttacks;
    const auto shots = playback.playerShots;
    const auto carHits = playback.fightNpcCarHits;
    float last = distance();
    int frames = 0;
    const auto run = [&](int limit) {
        for (; frames < limit && host.tailing() && !playback.missionFailure; ++frames) {
            last = distance();
            frame();
        }
    };
    if (mode == "none") {
        for (; frames < 600 && host.tailing() && !playback.missionFailure; ++frames) {
            last = distance();
            if (last < 300 || last > 1500) stand();
            frame();
        }
    } else if (mode == "shot") {
        host.giveBeretta();
        host.common->key('F', true);
        run(300);
        host.common->key('F', false);
    } else if (mode == "blast") {
        playback.fightNpcNotifyAttacked(opening, *host.terrain, host.target);
        run(60);
    } else if (mode == "car") {
        if (!host.common->stealCar(true, {})) fail("the player did not get a car.");
        if (!host.tailing() || playback.missionFailure) fail("the mission ended before the player had the car.");
        // Shortcut: the car stands behind him, its front towards him.
        const auto at = target().pose.position;
        for (int step = 0; step < 16; ++step) {
            const float angle = step * 0.39269908f;
            std::array<float, 3> from{at[0] - std::sin(angle) * 900.f, at[1] + std::cos(angle) * 900.f, at[2]};
            const auto ground = host.terrain->groundContact(from, std::nullopt, 60, 60);
            if (!ground) continue;
            from[2] = ground->height;
            playback.vehicle->physics->teleport(from, angle * 57.29577951f,
                                               host.terrain->groundNavigation.at(ground->triangle));
            break;
        }
        frame();
        host.common->key('W', true);
        run(400);
        host.common->key('W', false);
    } else {
        fail("no such mode.");
    }
    const auto raised = playback.spiedTargetAttacks - attacks;
    const bool failed = playback.missionFailure.has_value();
    std::cout << "OG-697 (" << mode << "): " << playback.playerShots - shots << " shots, " << playback.fightNpcCarHits - carHits
              << " car hits, " << raised << " EvNPC 9 of " << host.target << "; the mission " << (failed ? "failed" : "goes on")
              << " after " << frames << " frames, the player " << std::lround(last) << " cm from him.\n" << std::flush;
    if (mode == "none") {
        if (failed || raised || !host.tailing()) fail("the untouched target ended the mission.");
        return;
    }
    if (!raised) fail("no EvNPC 9 reached the condition.");
    if (!failed) fail("the attacked target did not fail the mission.");
    if (last <= 200 || last >= 2000) fail("the distance, not the attack, failed the mission.");
    if (*playback.missionFailure != -1) fail("the failure has a cause (" + std::to_string(*playback.missionFailure) + ").");
    for (int step = 0; step < 300 && !host.failureShown(); ++step) frame();
    if (!host.failureShown()) fail("GSFailure did not come.");
    for (int step = 0; step < 60; ++step) frame();
    std::cout << "OG-697 (" << mode << "): the failure screen came.\n" << std::flush;
}
