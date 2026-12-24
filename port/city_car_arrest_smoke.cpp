#include "city_car_arrest_smoke.h"

#include "city_vehicle_physics.h"
#include "retail_vehicle.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("OG-595 smoke: " + what); }

const char* interruptionNames[] = {"none",          "throttle",         "exit press",      "player hurt",
                                   "player killed", "attacker killed",  "attacker hit",    "attacker despawned",
                                   "car destroyed", "wanted level 0",   "second officer",  "car rolls",
                                   "mission failure", "mission scene", "door blocked"};
constexpr int interruptionCount = static_cast<int>(std::size(interruptionNames));
} // namespace

void cityCarArrestSeat(const CityCarArrestSmokeHost& host)
{
    auto& playback = *host.playback;
    host.enterOpeningCar();
    for (int step = 0; step < 900 && !(host.seated() && !playback.vehicle->doorAction); ++step) host.update(16, false);
    if (!host.seated() || !playback.vehicle || !playback.vehicle->physics) fail("the player does not sit in the opening car.");
    playback.vehicle->speed = 0;
    std::cout << "OG-595: the player sits in the opening car at rest (presented " << host.presented() << ").\n" << std::flush;
}

void cityCarArrestCheck(const CityCarArrestSmokeHost& host)
{
    auto& playback = *host.playback;
    std::cout << "OG-595: " << playback.vehicleApproaches << " approach(es) to a car, " << playback.vehicleDoorsOpened
              << " door(s) opened, " << playback.playerThrowOuts << " pull-out(s) of the player, "
              << playback.playerThrownClipEnds << " thrown-out clip end(s), +372 " << host.carState() << ", seated "
              << host.seated() << ".\n" << std::flush;
    if (playback.playerThrowOuts != 1 || playback.playerThrownClipEnds != 1 || !playback.vehicleDoorsOpened ||
        host.seated() || !playback.driverPulls.empty())
        fail("the officer did not pull the player out of the car once.");
    if (playback.vehicle && playback.vehicle->physics) {
        const auto& car = playback.vehicle->physics->vehicle();
        if (playback.vehicle->occupied || car.driverObject() || car.state().immobilized)
            fail("the car the player was pulled out of is not empty and free.");
    }
}

void cityCarArrestSoak(const CityCarArrestSmokeHost& host, std::uint32_t seed, std::uint32_t frames, int onlyInterruption,
                       int onlyPhase)
{
    auto& playback = *host.playback;
    std::minstd_rand random(seed + 1);
    const auto roll = [&](int n) { return static_cast<int>(random() % static_cast<std::uint32_t>(n)); };
    std::map<std::string, int> counts;
    const auto start = host.presented();
    int locked = 0, deadInSeat = 0, down = 0;
    std::string last = "start";
    // Every frame of the run: the states no player may be left in.
    const auto frame = [&](bool press = false) {
        host.update(16, press);
        const bool quiet = !host.failing() && host.controlsReady();
        const auto clip = playback.playerCombat.clock.animation;
        locked = quiet && playback.playerHealth > 0 && playback.controlsLocked() && playback.driverPulls.empty() ? locked + 1 : 0;
        deadInSeat = quiet && playback.playerHealth <= 0 ? deadInSeat + 1 : 0;
        down = quiet && playback.playerHealth > 0 && clip == 164 ? down + 1 : 0;
        if (locked > 900 || deadInSeat > 900 || down > 900)
            fail("after \"" + last + "\" the player is stuck " + (locked > 900 ? "locked" : down > 900 ? "down" : "dead") +
                 ": +372 " + std::to_string(host.carState()) + ", seated " + std::to_string(host.seated()) + ", clip " +
                 std::to_string(clip) + ", occupied " +
                 std::to_string(playback.vehicle && playback.vehicle->occupied) + ".");
    };
    const auto note = [&](const std::string& what) { // the run's trace, so that a hang or a stop names its trigger
        std::cout << "OG-595 soak " << seed << " @" << host.presented() - start << ": " << what << '\n' << std::flush;
    };
    const auto run = [&](int count) { for (int step = 0; step < count; ++step) frame(); };
    const auto releaseKeys = [&] { for (const auto k : {'W', 'S', 'A', 'D', 'E'}) host.key(k, false); };
    const auto press = [&](std::uint32_t k) {
        host.key(k, true);
        frame();
        host.key(k, false);
    };
    const auto recover = [&] {
        if (!host.failing() && playback.playerHealth > 0) return;
        ++counts[playback.playerArrested ? "arrested" : playback.playerHealth <= 0 ? "died" : "failed"];
        releaseKeys();
        note("failure screen");
        int step = 0;
        for (; step < 9000 && (host.failing() || playback.playerHealth <= 0); ++step) {
            const bool refuse = host.bribeAsked() && step % 60 == 0;
            if (refuse) press(0x1b); // Esc: no
            else frame(step % 20 == 0);
        }
        if (step == 9000) fail("the player never came back after \"" + last + "\": " + host.failure() + ", health " + std::to_string(playback.playerHealth) + ".");
        run(120);
    };
    // A mission's title and scene (the interruption "mission scene") run to their end.
    const auto watchScene = [&] {
        int step = 0;
        for (; step < 9000 && !host.controlsReady() && !host.failing(); ++step) frame(step % 20 == 0);
        if (step == 9000) fail("the scene never ended after \"" + last + "\".");
    };
    while (host.presented() - start < frames) {
        recover();
        watchScene();
        releaseKeys();
        if (!host.seated()) {
            for (int step = 0; step < 300 && playback.controlsLocked(); ++step) frame();
            const bool own = playback.vehicle && playback.vehicle->physics && !playback.vehicle->physics->vehicle().isDead();
            const int kind = own && roll(2) == 0 ? 3 : roll(5) == 0 ? 0 : 1 + roll(2);
            if (kind != 3 && roll(3) == 0 && host.movePlayer()) run(30);
            host.setWanted(0);
            note("takes a car, kind " + std::to_string(kind));
            try {
                if (kind == 0 || kind == 3) {
                    if (kind == 3) host.enterOpeningCar();
                    else host.enterParkedCar();
                    for (int step = 0; step < 900 && !host.seated() && !host.failing(); ++step) frame();
                } else {
                    host.stealCar(kind == 1, {});
                }
            } catch (const std::runtime_error& error) {
                // No car or door at this place: the harness found none, which is no finding.
                const std::string what = error.what();
                if (what.rfind("OG-686 smoke: no ", 0) != 0 && what.rfind("OG-671 smoke: ", 0) != 0 && what.rfind("Smoke ", 0) != 0)
                    throw;
                ++counts["no car"];
                run(120);
                continue;
            }
            if (!host.seated()) {
                ++counts["not seated"];
                run(60);
                continue;
            }
            ++counts[kind == 0 ? "parked" : kind == 1 ? "police car" : kind == 2 ? "traffic car" : "same car"];
            for (int step = 0; step < 300 && playback.vehicle && playback.vehicle->doorAction; ++step) frame();
        }
        for (int leg = roll(4); leg > 0 && host.seated() && !host.failing(); --leg) {
            const int steer = roll(3);
            host.key('W', true);
            host.key('A', steer == 1);
            host.key('D', steer == 2);
            run(30 + roll(90));
            releaseKeys();
        }
        if (!host.seated() || host.failing() || !playback.vehicle) continue;
        playback.vehicle->speed = 0;
        run(5);
        const int level = 1 + roll(5);
        std::vector<std::size_t> officers;
        const bool gang = roll(4) == 0;
        try {
            if (const auto attacker = gang ? host.placeAttacker() : std::nullopt) officers.push_back(*attacker);
            else officers.push_back(host.placeOfficer(3.f + roll(5), static_cast<float>(roll(12) * 30)));
        } catch (const std::runtime_error& error) {
            if (std::string(error.what()).find("no free police officer") == std::string::npos) throw;
            ++counts["no officer slot"];
            run(200);
            host.setWanted(0);
            continue;
        }
        const bool attacker = gang && host.npc(officers.front())->melee.target == "Player";
        if (!attacker) host.setWanted(level);
        ++counts[attacker ? "gang attacker" : "wanted " + std::to_string(level)];
        // The interruption comes in the approach (0), the door clip (1), the thrown-out states (2) or the get-up (3).
        const int anyInterruption = roll(interruptionCount), anyPhase = roll(4), delay = roll(25);
        const int interruption = onlyInterruption >= 0 ? onlyInterruption % interruptionCount : anyInterruption;
        const int phase = onlyPhase >= 0 ? onlyPhase % 4 : anyPhase;
        last = std::string(interruptionNames[interruption]) + " in phase " + std::to_string(phase);
        note((attacker ? "gang attacker, " : "officer at level " + std::to_string(level) + ", ") + last);
        const auto throwsBefore = playback.playerThrowOuts;
        int inPhase = 0;
        bool done = interruption == 0;
        for (int step = 0; step < 1500 && !host.failing(); ++step) {
            const auto car = host.carState();
            const bool door = !playback.driverPulls.empty();
            const int now = playback.playerThrowOuts == throwsBefore ? (door ? 1 : 0)
                            : car == 14 || car == 15 || car == 16    ? 2
                                                                     : 3;
            inPhase = now == phase ? inPhase + 1 : 0;
            if (!done && inPhase > delay) {
                done = true;
                ++counts[last];
                auto* npc = host.npc(officers.front());
                switch (interruption) {
                case 1: host.key('W', true); break;
                case 2: press('E'); break;
                case 3: playback.damagePlayer(20); break;
                case 4: playback.damagePlayer(playback.playerHealth + playback.playerArmor); break;
                case 5: if (npc) npc->health = 0; break;
                case 6: if (npc && npc->health > 0 && !npc->inVehicle) playback.pedestrianSetAnimation(officers.front(), 94, 1.f, false, true, false); break;
                case 7: if (npc) host.despawn(officers.front()); break;
                case 8: if (playback.vehicle && playback.vehicle->physics) playback.vehicle->physics->vehicle().applyDamage(100000); break;
                case 9: host.setWanted(0); break;
                case 10:
                    try {
                        officers.push_back(host.placeOfficer(4.f, static_cast<float>(roll(12) * 30)));
                    } catch (const std::runtime_error& error) {
                        if (std::string(error.what()).find("no free police officer") == std::string::npos) throw;
                    }
                    break;
                case 11: // a touch of the throttle
                    host.key('W', true);
                    for (int touch = 0; touch < 12; ++touch) frame();
                    host.key('W', false);
                    break;
                case 12:
                    if (!host.failMission()) ++counts["no mission to fail"];
                    break;
                case 13:
                    if (host.startScene()) note("on the mission's marker");
                    else ++counts["no mission waits"];
                    break;
                case 14:
                    if (!host.blockDoor()) ++counts["no car to block the door"];
                    break;
                default: break;
                }
            }
            frame();
            if (!host.controlsReady()) {
                ++counts["scene in phase " + std::to_string(now)];
                note("a scene begins, +372 " + std::to_string(host.carState()) + ", seated " + std::to_string(host.seated()));
                watchScene();
                note("the scene ended, +372 " + std::to_string(host.carState()) + ", seated " + std::to_string(host.seated()) +
                     ", locked " + std::to_string(playback.controlsLocked()));
                break;
            }
            if ((now == 3 && step > 700) || (now == 0 && step > 600)) break;
        }
        releaseKeys();
        if (playback.playerThrowOuts != throwsBefore) ++counts[attacker ? "pulled out by a gang member" : "pulled out"];
        recover();
        if (roll(2) == 0) host.setWanted(0);
        run(60 + roll(200));
    }
    recover();
    std::cout << "OG-595 soak " << seed << ": " << host.presented() - start << " frames";
    for (const auto& [what, count] : counts) std::cout << ", " << what << ' ' << count;
    std::cout << "; approaches " << playback.vehicleApproaches << ", doors " << playback.vehicleDoorsOpened << ", players out "
              << playback.playerThrowOuts << ", drivers out " << playback.driverThrowOuts << ", pulls released "
              << playback.driverPullsReleased << ", thrown clip ends " << playback.playerThrownClipEnds;
    for (const auto& [reason, count] : playback.vehicleApproachHolds) std::cout << ", held (" << reason << ") " << count;
    std::cout << ".\n" << std::flush;
}
