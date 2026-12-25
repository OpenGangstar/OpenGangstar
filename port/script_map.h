#pragma once

// The checked file of the mission scripts and the readers of its command payloads (script_program.cpp).

#include "asset_reader.h"
#include "script_program.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

std::optional<CityMissionConditionCommand> readMissionCondition(CityDataReader& command, uint32_t opcode,
                                                               uint32_t script = 0, uint32_t index = 0);
CityAudioCue readAudioCommand(CityDataReader& command, uint32_t opcode, uint32_t timeMs);
uint32_t readMissionObjective(CityDataReader& command);
CityScriptCamera readCameraCommand(CityDataReader& command, uint32_t opcode);
CityFade readFadeCommand(CityDataReader& command, uint32_t opcode, uint32_t timeMs);
CityScriptActorPlacement readActorPlacement(CityDataReader& command, uint32_t opcode);
CityScriptActorMovement readActorMovement(CityDataReader& command, uint32_t opcode);
CityScriptActorAnimation readActorAnimation(CityDataReader& command, uint32_t opcode);
CityScriptDialogue readDialogueCommand(CityDataReader& command);
CityScriptCheckpoint readCheckpointCommand(CityDataReader& command, uint32_t opcode);
CityWaitEscape readWaitEscape(CityDataReader& command);
CityScriptTutorial readScriptTutorial(CityDataReader& command);
std::string readScriptObject(CityDataReader& command);
CityActorAttack readActorAttack(CityDataReader& command);

constexpr char chapterStartupPath[] = "ScriptChapterStartup.array";
constexpr char scriptMapPath[] = "allscripts.gmap";

class CityScriptMap {
public:
    explicit CityScriptMap(FileSystemBase& assets)
        : path(scriptMapPath), bytes(readAsset(assets, path, 16 * 1024 * 1024))
    {
        CityDataReader stream(path, bytes);
        const auto count = stream.integer();
        if (!count || count > (bytes.size() - 4) / 4)
            throw std::runtime_error("Invalid retail script count.");
        starts.reserve(count);
        std::set<uint32_t> opcodes;
        for (uint32_t script = 0; script < count; ++script) {
            starts.push_back(stream.position());
            const auto commands = stream.integer();
            auto& offsets = records.emplace_back();
            for (uint32_t i = 0; i < commands; ++i) {
                offsets.push_back(stream.position());
                auto command = stream.record();
                const auto opcode = command.integer();
                ++inventory.commands;
                opcodes.insert(opcode);
                if (opcode >= 1 && opcode <= 3) { // PlayScript, LockScript, and UnlockScript.
                    if (command.integer() >= count)
                        throw std::runtime_error("Out-of-range script link in retail script " + std::to_string(script));
                    command.finish();
                    ++inventory.links;
                }
                if (opcode == 4) command.finish(); // New-game startup marker.
                if (opcode == 6 || opcode == 7) readActorAnimation(command, opcode);
                if (opcode == 12 || opcode == 13) readCameraCommand(command, opcode);
                if (opcode >= 15 && opcode <= 18) command.finish(); // Cinematic transitions.
                if (opcode == 21 || opcode == 22 || opcode == 24) readActorPlacement(command, opcode);
                if (opcode == 25 || opcode == 26 || opcode == 34 || opcode == 35)
                    readActorMovement(command, opcode);
                if (opcode == 29) readActorAttack(command);
                if (opcode == 41 || opcode == 42) readFadeCommand(command, opcode, 0);
                if (opcode == 43) {
                    command.signedInteger(); // Cinematic animation index.
                    command.finish();
                }
                if (opcode == 47 || opcode == 112) readScriptTutorial(command);
                if (opcode == 48) command.finish(); // HideTutorial.
                if (opcode == 56) readDialogueCommand(command);
                if (opcode == 80) {
                    command.signedInteger(); // Limit weapon HUD.
                    command.finish();
                }
                if (opcode == 81) command.finish(); // Release weapon HUD limit.
                if (opcode == 57) { // Wait
                    command.signedInteger();
                    command.finish();
                }
                if (opcode == 64 || opcode == 105) readCheckpointCommand(command, opcode);
                if (opcode == 5 || opcode == 23 || opcode == 76 || opcode == 77 || opcode == 87 || opcode == 89 ||
                    opcode == 99 || opcode == 106 || opcode == 108)
                    readScriptObject(command);
                if (opcode == 111) {
                    command.signedInteger(); // HUD blink target.
                    command.finish();
                }
                if (opcode == 113) command.finish(); // Record chapter completion.
                if (opcode == 101) readWaitEscape(command);
                if (opcode >= 60 && opcode <= 63) readAudioCommand(command, opcode, 0);
                if (opcode == 65) { // MissionStart.
                    inventory.missionStarts.push_back({script, i, command.integer()});
                    command.finish();
                }
                if (opcode == 66) readMissionObjective(command);
                if (opcode == 67 || opcode == 68) command.finish(); // MissionOver and MissionClearConditions.
                if (auto condition = readMissionCondition(command, opcode, script, i))
                    inventory.conditions.push_back(std::move(*condition));
            }
        }
        stream.finish(2);
        inventory.scripts = starts.size();
        inventory.opcodes = opcodes.size();

        const std::string chaptersPath = chapterStartupPath;
        const auto chapterBytes = readAsset(assets, chaptersPath, 64 * 1024);
        CityDataReader chapters(chaptersPath, chapterBytes);
        const auto chapterCount = chapters.integer();
        if (!chapterCount) throw std::runtime_error("No retail chapter startup scripts.");
        for (uint32_t i = 0; i < chapterCount; ++i) {
            const auto script = chapters.integer();
            if (script >= count) throw std::runtime_error("Invalid retail chapter startup script.");
            inventory.chapterStarts.push_back(script);
        }
        chapters.finish();
    }

    CityDataReader script(uint32_t id) const
    {
        if (id >= starts.size()) throw std::runtime_error("Invalid retail script index.");
        CityDataReader reader(path, bytes);
        reader.skip(starts[id]);
        return reader;
    }

    // OG-180: the world waits (WaitForStop, WaitPathEnded, WaitCheckpoint, WaitKilled, WaitShot, WaitStolen,
    // WaitWantedLevel, the tagged-kill wait 91, WaitEscape, the race-end wait 104, WaitCheckpointCar, WaitForLock,
    // WaitIfNotPhotographed) and the cinematic end: Script::executeCommand returns to the world at them.
    static bool worldWait(uint32_t opcode)
    {
        for (const auto wait : {5u, 16u, 49u, 64u, 87u, 88u, 89u, 90u, 91u, 101u, 104u, 105u, 108u, 116u})
            if (opcode == wait) return true;
        return false;
    }

    // OG-496: the LimitToWeapon (80) / release (81) commands Script::executeCommand runs in the same command run after
    // command `index` of `script` (none when that command is itself a world wait): {command index, weapon (-1 for 81)}
    // up to the next world wait or the script's end.
    std::vector<std::pair<uint32_t, int32_t>> weaponLimitsAfter(uint32_t script, uint32_t index) const
    {
        std::vector<std::pair<uint32_t, int32_t>> limits;
        const auto& offsets = records.at(script);
        const auto opcodeAt = [&](uint32_t i, int32_t* weapon) {
            CityDataReader reader(path, bytes);
            reader.skip(offsets[i]);
            auto command = reader.record();
            const auto opcode = command.integer();
            if (weapon && opcode == 80) *weapon = command.signedInteger();
            return opcode;
        };
        if (worldWait(opcodeAt(index, nullptr))) return limits;
        for (auto i = index + 1; i < offsets.size(); ++i) {
            int32_t weapon = -1;
            const auto opcode = opcodeAt(i, &weapon);
            if (worldWait(opcode)) break;
            if (opcode == 80 || opcode == 81) limits.emplace_back(i, weapon);
        }
        return limits;
    }

    // OG-416: the script and command index of the record the loader reads at `position`.
    std::pair<uint32_t, uint32_t> commandAt(size_t position) const
    {
        for (uint32_t script = 0; script < records.size(); ++script) {
            const auto& offsets = records[script];
            const auto found = std::lower_bound(offsets.begin(), offsets.end(), position);
            if (found != offsets.end() && *found == position)
                return {script, static_cast<uint32_t>(found - offsets.begin())};
        }
        throw std::runtime_error("Retail cinematic command is not a script command.");
    }

    // OG-180: the entrance of a scene whose first command the loader reads at `position` (the
    // stream's next record). Script::executeCommand runs the commands between two world waits
    // without yielding to the world; the window is the run that holds the scene's start, from the
    // wait that triggers the scene (or a cinematic end, 16) to the scene's first Dialog,
    // MoveTo(Player) or world wait at or after its start (CityMissionCinematic::ScriptEntrance).
    CityScriptEntrance sceneEntrance(size_t position) const
    {
        for (uint32_t script = 0; script < records.size(); ++script) {
            const auto& offsets = records[script];
            const auto found = std::lower_bound(offsets.begin(), offsets.end(), position);
            if (found == offsets.end() || *found != position) continue;
            const auto commands = static_cast<uint32_t>(offsets.size());
            struct Command {
                uint32_t opcode;
                std::string object; // 39 / 99: the object; 24: the moved object.
            };
            const auto read = [&](uint32_t index) {
                CityDataReader reader(path, bytes);
                reader.skip(offsets[index]);
                auto command = reader.record();
                Command result{command.integer(), {}};
                if (result.opcode == 39 || result.opcode == 99) result.object = readScriptObject(command);
                else if (result.opcode == 24) {
                    command.string(); // The target marker.
                    result.object = command.string();
                    command.finish();
                }
                return result;
            };
            // The world waits (WaitForStop, WaitPathEnded, WaitCheckpoint, WaitKilled, WaitShot,
            // WaitStolen, WaitWantedLevel, the tagged-kill wait 91, WaitEscape, the race-end wait 104,
            // WaitCheckpointCar, WaitForLock, WaitIfNotPhotographed) and the cinematic end.
            const auto worldWait = &CityScriptMap::worldWait;
            auto anchor = static_cast<uint32_t>(found - offsets.begin());
            // A scene read from its own trigger starts after it.
            while (anchor + 1 < commands && worldWait(read(anchor).opcode)) ++anchor;
            CityScriptEntrance entrance{script, anchor, anchor, anchor};
            while (entrance.firstCommand && !worldWait(read(entrance.firstCommand - 1).opcode)) --entrance.firstCommand;
            for (;; ++entrance.lastCommand) {
                const auto command = read(entrance.lastCommand);
                if (worldWait(command.opcode) || command.opcode == 56 ||
                    (command.opcode == 24 && command.object == "Player") || entrance.lastCommand + 1 == commands)
                    break;
            }
            for (auto i = entrance.firstCommand; i <= entrance.lastCommand; ++i) {
                const auto command = read(i);
                if (command.object != "Player") continue;
                if (command.opcode == 39) entrance.playerGetsOut = true;
                if (command.opcode == 99) entrance.playerStopped = true;
            }
            // OG-540: the window's CinematicStart (15) and its first StopObject(Player) (99) and FadeOut (42).
            for (auto i = entrance.firstCommand; i <= entrance.lastCommand; ++i) {
                const auto command = read(i);
                if (command.opcode == 15) {
                    if (entrance.cinematicStartCommand)
                        throw std::runtime_error("Retail cinematic entrance holds two CinematicStart (15) commands.");
                    entrance.cinematicStartCommand = i;
                }
                if (command.opcode == 99 && command.object == "Player" && !entrance.playerStopCommand)
                    entrance.playerStopCommand = i;
                if (command.opcode == 42 && !entrance.fadeOutCommand) entrance.fadeOutCommand = i;
            }
            return entrance;
        }
        throw std::runtime_error("Retail cinematic entrance is not a script command.");
    }

    CityScriptInventory inventory;

private:
    const std::string path;
    const std::vector<unsigned char> bytes;
    std::vector<size_t> starts;
    std::vector<std::vector<size_t>> records; // Each script's record offsets.
};
