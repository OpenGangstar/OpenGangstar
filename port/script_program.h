#pragma once

// The commands of the mission scripts (allscripts.gmap) and their decoded payloads.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class FileSystemBase;

struct CityFade {
    uint32_t startMs;
    uint32_t durationMs;
    bool fadeIn;
};

enum class CityAudioAction { playOnce, playPriorityLoop, stop };

struct CityAudioCue {
    uint32_t timeMs;
    uint32_t soundId;
    CityAudioAction action;
};

struct CityMissionStart {
    uint32_t script, command, mission;
};

enum class CityMissionConditionType : uint32_t {
    protectNpc = 69, protectCar = 70, stayWithin = 71, beQuick = 73, stayBetween = 100, photographQuickly = 117
};

struct CityMissionConditionCommand {
    uint32_t script, command;
    CityMissionConditionType type;
    std::string target;
    int32_t argument;
    int32_t warningText = -1;
    int32_t minimumDistanceCm = 0;
};

struct CityScriptInventory {
    size_t scripts = 0, commands = 0, opcodes = 0, links = 0;
    std::vector<uint32_t> chapterStarts;
    std::vector<CityMissionStart> missionStarts;
    std::vector<CityMissionConditionCommand> conditions;
};

struct CityScriptCommand {
    uint32_t opcode;
    std::vector<uint8_t> payload;
};

using CityScriptProgram = std::vector<std::vector<CityScriptCommand>>;

// OG-180: the entrance of a cinematic scene in its script (CityScriptMap::sceneEntrance). It runs from the world wait before
// the scene (WaitCheckpoint, WaitKilled, the tagged-kill wait 91, WaitEscape, the race-end wait 104 and others, or a cinematic
// end, 16) to the scene's first Dialog (56), MoveTo(Player) (24) or world wait at or after the scene's start. firstCommand and
// lastCommand are its inclusive command indices, startCommand is the scene's first command.
// playerGetsOut: it holds an ActorGetOut (39) of the Player (Script::executeCommand 0x33af0c: PlayerTest::stopDriving
// 0x304700). playerStopped: a StopObject (99) of the Player (0x33a280: LevelObject::Stop, vt+0x70, PlayerTest::Stop 0x301a3c).
// OG-540: cinematicStartCommand (15), playerStopCommand (99) and fadeOutCommand (42) are command indices. Script::execute
// 0x33cf54 stops at the 15 (it returns 0 until ScriptManager +16 is 2, 0x33b62c), so a 99 or 42 after it waits for the bars.
struct CityScriptEntrance {
    uint32_t script = 0, firstCommand = 0, startCommand = 0, lastCommand = 0;
    bool playerGetsOut = false, playerStopped = false;
    std::optional<uint32_t> cinematicStartCommand, playerStopCommand, fadeOutCommand;
};

std::optional<CityMissionConditionCommand> decodeCityMissionCondition(const CityScriptCommand& command);

struct CityScriptCamera {
    std::optional<std::string> scene;
    int32_t transitionMs;
};

CityScriptCamera decodeCityScriptCamera(const CityScriptCommand& command);

struct CityScriptTutorial {
    uint32_t title, text;
};

CityScriptTutorial decodeCityScriptTutorial(const CityScriptCommand& command);
enum class CityScriptActorAction { enable, disable, moveTo };

struct CityScriptActorPlacement {
    CityScriptActorAction action;
    std::string actor;
    std::string marker;
};

CityScriptActorPlacement decodeCityScriptActorPlacement(const CityScriptCommand& command);

struct CityScriptActorMovement {
    enum class Action { walkTo, runTo, runPath, walkPath };
    Action action;
    std::string actor;
    std::string target;
};

CityScriptActorMovement decodeCityScriptActorMovement(const CityScriptCommand& command);

struct CityScriptActorAnimation {
    std::string actor;
    std::string first;
    std::optional<std::string> loop;
};

CityScriptActorAnimation decodeCityScriptActorAnimation(const CityScriptCommand& command);

struct CityScriptDialogue {
    int32_t durationMs;
    int32_t speaker;
    uint32_t textId;
};

struct CityScriptCheckpoint {
    std::string object;
    std::optional<std::string> vehicle;
};

struct CityWaitEscape {
    std::string target;
    int32_t distanceCm;
};

struct CityActorAttack {
    std::string attacker;
    std::string target;
};

CityActorAttack decodeCityActorAttack(const CityScriptCommand& command);
CityScriptProgram loadCityScriptProgram(FileSystemBase& assets);
CityScriptInventory auditCityScripts(FileSystemBase& assets);
