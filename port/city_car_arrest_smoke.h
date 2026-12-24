#pragma once

#include "city_view.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

// OG-595: the automated runs of an officer who pulls the player out of a car (WANTED.md "OG-595"). The renderer's smoke
// binds what the runs need of CityRender; everything marked "shortcut" is the harness's, all the rest is the game's path.
struct CityCarArrestSmokeHost {
    CityPlayback* playback = nullptr;
    std::function<void(double ms, bool press)> update;     // one frame; `press`: a scripted screen press
    std::function<void(std::uint32_t key, bool down)> key; // the window's key messages
    std::function<void()> enterOpeningCar;                 // shortcut: beside the CityPlayback car (at first the opening car)
    std::function<void()> enterParkedCar;                  // shortcut: the player beside a parked car presses enter
    // A traffic (or police) car stolen from its driver; `frame` runs before each frame. False: it did not come to the seat.
    std::function<bool(bool police, const std::function<void(int)>& frame)> stealCar;
    std::function<std::size_t(float metres, float bearing)> placeOfficer; // shortcut: a police officer near the player
    std::function<std::optional<std::size_t>()> placeAttacker; // shortcut: an unarmed gang member who attacks the player; none: no slot
    std::function<bool()> failMission;                    // shortcut: Mission::fail, as a condition calls it; false: no mission runs
    std::function<bool()> startScene; // shortcut: the car or the player stands on the waiting mission's marker; false: none waits
    std::function<bool()> blockDoor; // shortcut: a traffic car stands held against the left door; false: none is there
    std::function<void(std::int32_t level)> setWanted;                    // shortcut: opcode 96 SetWantedLevel
    std::function<bool()> seated;                                         // PlayerTest +240 0x400
    std::function<std::int32_t()> carState;                               // PlayerTest +372
    std::function<bool()> controlsReady;                                  // no script, cinematic or menu holds the controls
    std::function<bool()> failing;           // a failure, Revive or the busted menu
    std::function<bool()> bribeAsked;        // GSBustedMenu is up: it takes an answer
    std::function<std::string()> failure;    // which of them, for a report
    std::function<CityPedestrianNpc*(std::size_t slot)> npc;              // NULL: despawned
    std::function<const CityPlayerPose*(std::size_t slot)> pose;
    std::function<void(std::size_t slot)> despawn; // shortcut
    std::function<std::uint32_t()> presented;
    std::function<bool()> movePlayer; // shortcut: another place in the city; false: none
};

// The player sits in the opening car, at rest, before cityArrestSmoke places its officer.
void cityCarArrestSeat(const CityCarArrestSmokeHost& host);
// After the arrest: the officer opened the door, pulled the player out (+372 14, 15, 16) and the car stands empty.
void cityCarArrestCheck(const CityCarArrestSmokeHost& host);
// OPENGANGSTAR_OG595_SOAK=<seed>:<frames>: cars stolen, wanted levels 1 to 5, officers at the door and an interruption in a
// random phase of each pull-out. <seed>:<frames>:<interruption>:<phase> takes one interruption (cityCarArrestSoak's names, by
// index) in one phase (0 the way, 1 the door, 2 the thrown-out states, 3 the get-up) every time. Throws when the player stays
// locked on foot, dead in the seat or a run hangs.
void cityCarArrestSoak(const CityCarArrestSmokeHost& host, std::uint32_t seed, std::uint32_t frames,
                       int onlyInterruption = -1, int onlyPhase = -1);
