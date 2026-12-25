#include "script_program.h"
#include "script_map.h"

#include <stdexcept>
#include <utility>

std::optional<CityMissionConditionCommand> readMissionCondition(CityDataReader& command, uint32_t opcode,
                                                               uint32_t script, uint32_t index)
{
    using Type = CityMissionConditionType;
    const auto type = static_cast<Type>(opcode);
    CityMissionConditionCommand result{script, index, type, {}, 0};
    switch (type) {
    case Type::protectNpc:
        // ProtectNPC stores its failure cause before the object name.
        result.argument = command.signedInteger();
        result.target = command.string();
        break;
    case Type::protectCar:
    case Type::photographQuickly:
    case Type::stayWithin:
        result.target = command.string();
        result.argument = command.signedInteger();
        if (type == Type::stayWithin) result.warningText = command.signedInteger();
        break;
    case Type::stayBetween:
        result.target = command.string();
        result.argument = command.signedInteger();
        result.minimumDistanceCm = command.signedInteger();
        if (result.minimumDistanceCm < 0 || result.argument <= result.minimumDistanceCm)
            throw std::runtime_error("Invalid retail StayBetween distance range.");
        break;
    case Type::beQuick:
        result.argument = command.signedInteger();
        break;
    default:
        return std::nullopt;
    }
    command.finish();
    return result;
}

CityAudioCue readAudioCommand(CityDataReader& command, uint32_t opcode, uint32_t timeMs)
{
    const auto sound = command.integer();
    command.finish();
    const auto action = opcode == 60 ? CityAudioAction::playOnce :
        opcode == 62 ? CityAudioAction::playPriorityLoop : CityAudioAction::stop;
    return {timeMs, sound, action};
}

uint32_t readMissionObjective(CityDataReader& command)
{
    const auto textId = command.integer();
    command.finish();
    return textId;
}

CityScriptCamera readCameraCommand(CityDataReader& command, uint32_t opcode)
{
    std::optional<std::string> scene;
    if (opcode == 12) {
        scene = command.string();
        if (scene->empty()) throw std::runtime_error("Empty retail scene camera name.");
    }
    const auto milliseconds = command.signedInteger();
    command.finish();
    return {std::move(scene), milliseconds};
}

CityFade readFadeCommand(CityDataReader& command, uint32_t opcode, uint32_t timeMs)
{
    const auto duration = command.signedInteger();
    command.finish();
    return {timeMs, static_cast<uint32_t>(std::max(0, duration)), opcode == 41};
}

CityScriptActorPlacement readActorPlacement(CityDataReader& command, uint32_t opcode)
{
    const auto action = opcode == 21 ? CityScriptActorAction::enable :
        opcode == 22 ? CityScriptActorAction::disable : CityScriptActorAction::moveTo;
    CityScriptActorPlacement placement{action, {}, {}};
    if (action != CityScriptActorAction::disable) placement.marker = command.string();
    placement.actor = command.string();
    command.finish();
    return placement;
}

CityScriptActorMovement readActorMovement(CityDataReader& command, uint32_t opcode)
{
    using Action = CityScriptActorMovement::Action;
    Action action;
    switch (opcode) {
    case 25: action = Action::walkTo; break;
    case 26: action = Action::runTo; break;
    // Script::executeCommand case 34 is ActorWalkPath (clears NPC flags356 0x8000) and
    // case 35 is ActorRunPath (sets it).
    case 34: action = Action::walkPath; break;
    case 35: action = Action::runPath; break;
    default: throw std::runtime_error("Expected a retail actor movement opcode.");
    }
    CityScriptActorMovement movement{action, command.string(), command.string()};
    command.finish();
    if (movement.actor.empty() || movement.target.empty())
        throw std::runtime_error("Empty retail actor movement object name.");
    return movement;
}

CityScriptActorAnimation readActorAnimation(CityDataReader& command, uint32_t opcode)
{
    CityScriptActorAnimation animation;
    animation.first = command.string();
    if (opcode == 7) animation.loop = command.string();
    animation.actor = command.string();
    command.finish();
    return animation;
}

CityScriptDialogue readDialogueCommand(CityDataReader& command)
{
    CityScriptDialogue dialogue{command.signedInteger(), command.signedInteger(), command.integer()};
    command.finish();
    return dialogue;
}

CityScriptCheckpoint readCheckpointCommand(CityDataReader& command, uint32_t opcode)
{
    CityScriptCheckpoint result{command.string(), std::nullopt};
    if (opcode == 105) result.vehicle = command.string();
    command.finish();
    if (result.object.empty() || (result.vehicle && result.vehicle->empty()))
        throw std::runtime_error("Empty retail script checkpoint target.");
    return result;
}

CityWaitEscape readWaitEscape(CityDataReader& command)
{
    CityWaitEscape result{command.string(), command.signedInteger()};
    command.finish();
    if (result.target.empty()) throw std::runtime_error("Empty retail WaitEscape target.");
    return result;
}

CityScriptTutorial readScriptTutorial(CityDataReader& command)
{
    const auto text = command.integer();
    const auto title = command.integer();
    command.finish();
    return {title, text};
}

std::string readScriptObject(CityDataReader& command)
{
    auto object = command.string();
    command.finish();
    if (object.empty()) throw std::runtime_error("Empty retail script object name.");
    return object;
}

CityActorAttack readActorAttack(CityDataReader& command)
{
    CityActorAttack attack{command.string(), command.string()};
    command.finish();
    if (attack.attacker.empty() || attack.target.empty())
        throw std::runtime_error("Empty retail ActorAttack object name.");
    return attack;
}

CityScriptInventory auditCityScripts(FileSystemBase& assets)
{
    return CityScriptMap(assets).inventory;
}

CityActorAttack decodeCityActorAttack(const CityScriptCommand& command)
{
    if (command.opcode != 29) throw std::runtime_error("Expected the retail ActorAttack opcode.");
    const std::string path = "retail ActorAttack";
    CityDataReader reader(path, command.payload);
    return readActorAttack(reader);
}

CityScriptTutorial decodeCityScriptTutorial(const CityScriptCommand& command)
{
    if (command.opcode != 47 && command.opcode != 112)
        throw std::runtime_error("Expected a retail tutorial opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readScriptTutorial(reader);
}

CityScriptCamera decodeCityScriptCamera(const CityScriptCommand& command)
{
    if (command.opcode != 12 && command.opcode != 13)
        throw std::runtime_error("Expected a retail camera opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readCameraCommand(reader, command.opcode);
}

CityScriptActorPlacement decodeCityScriptActorPlacement(const CityScriptCommand& command)
{
    if (command.opcode != 21 && command.opcode != 22 && command.opcode != 24)
        throw std::runtime_error("Expected a retail actor placement opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readActorPlacement(reader, command.opcode);
}

CityScriptActorMovement decodeCityScriptActorMovement(const CityScriptCommand& command)
{
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readActorMovement(reader, command.opcode);
}

CityScriptActorAnimation decodeCityScriptActorAnimation(const CityScriptCommand& command)
{
    if (command.opcode != 6 && command.opcode != 7)
        throw std::runtime_error("Expected a retail actor animation opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readActorAnimation(reader, command.opcode);
}

std::optional<CityMissionConditionCommand> decodeCityMissionCondition(const CityScriptCommand& command)
{
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readMissionCondition(reader, command.opcode);
}

CityScriptProgram loadCityScriptProgram(FileSystemBase& assets)
{
    const CityScriptMap scripts(assets);
    CityScriptProgram program(scripts.inventory.scripts);
    for (uint32_t id = 0; id < program.size(); ++id) {
        auto stream = scripts.script(id);
        const auto count = stream.integer();
        auto& commands = program[id];
        commands.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            auto command = stream.record();
            const auto opcode = command.integer();
            commands.push_back({opcode, command.remainingBytes()});
        }
    }
    return program;
}
