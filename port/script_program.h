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

// CityMissionCinematic::ScriptEntrance (city_assets.h describes it).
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
