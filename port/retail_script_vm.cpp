#include "retail_script_vm.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
using Object = RetailScriptObject;
using V = RetailScriptVec3;

// Script::eScriptAction bits (Script.h names ActiveObject and MinimapObject).
constexpr int32_t actionActive = 1, actionHighlight = 2, actionMinimap = 4, actionShopLocked = 8,
                  actionShopUnlocked = 16, actionTagged = 32, actionRace = 64, actionWeaponLimit = 128,
                  actionItems = 256, actionCinematic = 512, actionStartupCinematic = 1024;
// LevelObject::s_type categories used by executeCommand.
constexpr int32_t categoryCharacter = 1, categoryVehicle = 3, categoryNpc = 5, categoryPlayer = 8, categoryShop = 13;
constexpr int32_t dialogSlot = 2, raceSlot = 12;
constexpr int32_t movingOut = 7; // playertest::PlayerCarState::MovingOut
const char tutorialState[] = "Tutorial";

float length(const V& a, const V& b)
{
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z); // irr::core::vector3d<float>::getLength
}

V negate(const V& v) { return {-v.x, -v.y, -v.z}; }

int32_t clampWanted(int32_t level)
{
    level = level > 5 ? 5 : level;
    return level < 0 ? 0 : level;
}

const std::vector<RetailScriptOpcodeInfo> opcodeTable = {
    {0, "SetMe", "S", 0x339cf8},
    {1, "PlayScript", "I", 0x33b722},
    {2, "LockScript", "I", 0x33b67a},
    {3, "UnlockScript", "I", 0x33b716},
    {4, "NoPayloadCommand", "", 0x339cda},
    {5, "WaitForStop", "S", 0x33b6be},
    {6, "SetAnim", "SS", 0x33b642},
    {7, "SetAnim2", "SSS", 0x33b686},
    {8, "SetAnimSpeed", "SI", 0x33b34c},
    {9, "DebugScript", "S", 0x339cda},
    {12, "CamSet", "SI", 0x33b5c0},
    {13, "CamDefault", "I", 0x33b552},
    {15, "NoPayloadCommand", "", 0x33b614},
    {16, "NoPayloadCommand", "", 0x33b3e6},
    {17, "NoPayloadCommand", "", 0x33b460},
    {18, "NoPayloadCommand", "", 0x33b43c},
    {21, "Enable", "SS", 0x33b490},
    {22, "Disable", "S", 0x33b250},
    {23, "Release", "S", 0x33b322},
    {24, "MoveTo", "SS", 0x33b270},
    {25, "ActorWalkTo", "SS", 0x33b37c},
    {26, "ActorRunTo", "SS", 0x33b1e4},
    {29, "ActorAttack", "SS", 0x33b186},
    {32, "ActorFollow", "SS", 0x33b168},
    {33, "ActorStopFollow", "S", 0x33b152},
    {34, "ActorWalkPath", "SS", 0x33b0ec},
    {35, "ActorRunPath", "SS", 0x33b084},
    {36, "ActorLoopPath", "S", 0x33afa4},
    {37, "VehicleChasePlayer", "SS", 0x33afda},
    {38, "ActorGetIn", "SS", 0x33af38},
    {39, "ActorGetOut", "S", 0x33af0c},
    {41, "FadeIn", "I", 0x33aeb0},
    {42, "FadeOut", "I", 0x33ae4a},
    {43, "SetDecal", "I", 0x33ae38},
    {44, "AttackAsGood", "S", 0x33ac9a},
    {45, "AttackAsBad", "S", 0x33ac6e},
    {46, "NoPayloadCommand", "", 0x33ac02},
    {47, "ShowTutorial", "II", 0x33abb8},
    {48, "NoPayloadCommand", "", 0x33ab78},
    {49, "WaitPathEnded", "S", 0x33ab38},
    {52, "CarDriveTo", "SS", 0x33aaf2},
    {53, "CarSetSpeed", "SI", 0x33aaca},
    {55, "CarSetPath", "SS", 0x33ad9e},
    {56, "Dialog", "III", 0x33ad44},
    {57, "Wait", "I", 0x33ad06},
    {60, "PlaySfx", "I", 0x33acc6},
    {61, "StopSfx", "I", 0x33ae1e},
    {62, "PlayMusic", "I", 0x33addc},
    {63, "StopMusic", "I", 0x33aab0},
    {64, "WaitCheckpoint", "S", 0x33a8fe},
    {65, "MissionStart", "I", 0x33a89a},
    {66, "MissionObjective", "I", 0x33a888},
    {67, "NoPayloadCommand", "", 0x33a872},
    {68, "NoPayloadCommand", "", 0x33a864},
    {69, "ProtectNPC", "IS", 0x33a820},
    {70, "ProtectCar", "SI", 0x33a7dc},
    {71, "StayWithin", "SII", 0x33a7ac},
    {72, "NoPayloadCommand", "", 0x33a76c},
    {73, "BeQuick", "I", 0x33a734},
    {74, "SetUsUpTheBomb", "IS", 0x33a6f0},
    {76, "LockShop", "S", 0x33a6d2},
    {77, "UnlockShop", "S", 0x33a6b4},
    {79, "GiveWeapon", "I", 0x33a698},
    {80, "LimitToWeapon", "I", 0x33a67c},
    {81, "NoPayloadCommand", "", 0x33a64c},
    {82, "NPCWeapon", "SI", 0x33a616},
    {83, "PlaceItem", "IS", 0x33a5e6},
    {84, "NoPayloadCommand", "", 0x33a510},
    {85, "TagForKill", "S", 0x33a59c},
    {86, "NoPayloadCommand", "", 0x33a3a8},
    {87, "WaitKilled", "S", 0x33a526},
    {88, "WaitShot", "S", 0x33a484},
    {89, "WaitStolen", "S", 0x33a2aa},
    {90, "WaitWantedLevel", "I", 0x33a292},
    {91, "NoPayloadCommand", "", 0x33a470},
    {96, "SetWantedLevel", "I", 0x33a44e},
    {97, "RaiseWantedLevel", "I", 0x33a4de},
    {98, "DropWantedLevel", "I", 0x33a356},
    {99, "StopObject", "S", 0x33a280},
    {100, "SpyTarget", "SII", 0x33a242},
    {101, "WaitEscape", "SI", 0x33a0a2},
    {102, "StartRace", "S", 0x339ffc},
    {103, "AddRacer", "SIS", 0x339fa2},
    {104, "NoPayloadCommand", "", 0x339f64},
    {105, "WaitCheckpointCar", "SS", 0x33a8fe},
    {106, "DestroyCar", "S", 0x339f54},
    {107, "KillNPC", "S", 0x339f42},
    {108, "WaitForLock", "S", 0x339ee6},
    {109, "NoPayloadCommand", "", 0x339e76},
    {110, "NoPayloadCommand", "", 0x339e06},
    {111, "HudHighlight", "I", 0x339de8},
    {112, "ShowTutorial", "II", 0x339dbc},
    {113, "NoPayloadCommand", "", 0x339dac},
    {114, "SetPhotoTarget", "S", 0x339d68},
    {115, "FlagAsInRace", "S", 0x339d4a},
    {116, "WaitIfNotPhotographed", "SI", 0x339d0c},
    {117, "PhotographQuickly", "SI", 0x33b40a},
};

// Big-endian DataStream fields inside one record payload (the opcode word is
// already split off by loadCityScriptProgram, which owns the record framing).
class PayloadReader {
public:
    explicit PayloadReader(const std::vector<uint8_t>& bytes) : bytes(bytes) {}
    int32_t integer()
    {
        need(4);
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) value = (value << 8) | bytes[offset++];
        int32_t result;
        std::memcpy(&result, &value, sizeof result);
        return result;
    }
    std::string string()
    {
        const auto size = static_cast<uint32_t>(integer());
        need(size);
        std::string value(reinterpret_cast<const char*>(bytes.data() + offset), size);
        offset += size;
        // DataStream::ReadAndAllocateString yields a C string: it ends at the first NUL.
        if (const auto nul = value.find('\0'); nul != std::string::npos) value.resize(nul);
        return value;
    }
    size_t remaining() const { return bytes.size() - offset; }

private:
    void need(size_t count) const
    {
        if (count > bytes.size() - offset) throw RetailScriptError("Truncated retail script command payload.");
    }
    const std::vector<uint8_t>& bytes;
    size_t offset = 0;
};
} // namespace

const std::vector<RetailScriptOpcodeInfo>& retailScriptOpcodes() { return opcodeTable; }

const RetailScriptOpcodeInfo* findRetailScriptOpcode(int32_t opcode)
{
    for (const auto& info : opcodeTable)
        if (info.opcode == opcode) return &info;
    return nullptr;
}

std::vector<std::vector<RetailScriptCommand>> decodeRetailScriptProgram(const CityScriptProgram& program,
                                                                        RetailScriptDecodeReport* report)
{
    RetailScriptDecodeReport local;
    auto& r = report ? *report : local;
    r = {};
    std::vector<std::vector<RetailScriptCommand>> scripts;
    scripts.reserve(program.size());
    for (const auto& records : program) {
        ++r.scripts;
        auto& commands = scripts.emplace_back();
        for (uint32_t i = 0; i < records.size(); ++i) {
            ++r.records;
            const auto& record = records[i];
            const auto opcode = static_cast<int32_t>(record.opcode);
            const auto* info = findRetailScriptOpcode(opcode);
            if (!info) { // loadCommand returns null; loadScript skips the record.
                ++r.dropped;
                continue;
            }
            RetailScriptCommand command;
            command.opcode = opcode;
            command.sourceIndex = i;
            PayloadReader reader(record.payload);
            int argument = 1;
            for (const char* kind = info->operands; *kind; ++kind, ++argument) {
                if (*kind == 'S') command.strings[argument] = reader.string();
                else command.integers[argument] = reader.integer();
            }
            r.trailingBytes += reader.remaining(); // loadScript seeks to the record end.
            ++r.opcodeCounts[opcode];
            ++r.commands;
            commands.push_back(std::move(command));
        }
    }
    return scripts;
}

RetailScriptVm::RetailScriptVm(std::vector<std::vector<RetailScriptCommand>> program)
{
    scripts.resize(program.size());
    for (size_t i = 0; i < program.size(); ++i) {
        auto& s = scripts[i];
        s.commands = std::move(program[i]);
        // Script::addCommand 0x003390a5: MissionStart records the mission id.
        for (const auto& command : s.commands)
            if (command.opcode == 65) s.missionId = command.number(1);
    }
}

RetailScriptHost& RetailScriptVm::host()
{
    if (world) return *world;
    if (!worldOwner) throw RetailScriptError("Script VM has no bound RetailScriptHost.");
    return *worldOwner;
}

void RetailScriptVm::setOwner(RetailScriptHost& host)
{
    if (worldOwner && worldOwner != &host) throw RetailScriptError("Script VM already has another owner.");
    if (world && world != &host) throw RetailScriptError("Script VM is bound to a host that is not its owner.");
    worldOwner = &host;
}

void RetailScriptVm::bind(RetailScriptHost* host)
{
    if (host && worldOwner && host != worldOwner)
        throw RetailScriptError("Script VM runs on its owner alone: the object handles of its scripts are the owner's.");
    world = host;
}

RetailScriptVm::Script& RetailScriptVm::script(uint32_t id)
{
    if (id >= scripts.size()) throw RetailScriptError("Invalid script id " + std::to_string(id) + ".");
    return scripts[id];
}

const RetailScriptVm::Script& RetailScriptVm::script(uint32_t id) const
{
    if (id >= scripts.size()) throw RetailScriptError("Invalid script id " + std::to_string(id) + ".");
    return scripts[id];
}

RetailScriptVm::Script& RetailScriptVm::findScript(int32_t id)
{
    // ScriptManager::findScript 0x0033d021 returns null past scriptCount; every
    // executeCommand caller dereferences it.
    if (id < 0 || id >= static_cast<int32_t>(scripts.size()))
        throw RetailScriptError("Script command references missing script " + std::to_string(id) + ".");
    return scripts[id];
}

const RetailScriptCommand* RetailScriptVm::peekCommand(uint32_t id, int32_t offset) const
{
    const auto& s = script(id);
    const int32_t index = s.commandIndex + offset;
    if (index >= 0 && index < static_cast<int32_t>(s.commands.size())) return &s.commands[index];
    return nullptr;
}

RetailScriptObject RetailScriptVm::findObject(const std::string& name)
{
    if (name == "Player") return host().player();
    if (name == "Me") return m.me;
    return host().gameObjectByName(name, false); // The warning printf has no state effect.
}

RetailScriptObject RetailScriptVm::require(RetailScriptObject object, const RetailScriptCommand& command) const
{
    // The original dereferences these pointers unconditionally.
    if (!object)
        throw RetailScriptError("Script opcode " + std::to_string(command.opcode) + " (record " +
                                std::to_string(command.sourceIndex) + ") dereferences a missing object.");
    return object;
}

bool RetailScriptVm::isInCinematic()
{
    const auto state = host().cinematicState();
    return state == 1 || state == 3 || state == 2 || state == 4 || state == 6 || state == 5;
}

void RetailScriptVm::resumeBlockingCommands()
{
    if (static_cast<int32_t>(m.commandCursor) > 0) {
        if (m.commandCursor == 1) host().missionUpdate(0);
        --m.commandCursor;
    }
}

void RetailScriptVm::setAction(Script& s, Object object, int32_t action) { s.actions[object] |= action; }

void RetailScriptVm::unsetAction(Script& s, Object object, int32_t action)
{
    const auto it = s.actions.find(object);
    if (it == s.actions.end()) return;
    it->second &= ~action;
    if (it->second == 0) s.actions.erase(it);
}

void RetailScriptVm::setState(uint32_t id, State newState, int32_t newContext)
{
    auto& s = script(id);
    s.state = newState;
    if (newState != State::running) return;
    const int32_t playerContext = host().playerContext();
    if (newContext == anyContext) newContext = playerContext;
    else if (newContext != playerContext) s.state = State::frozen;
    s.context = newContext;
}

int32_t RetailScriptVm::activateStartupScripts()
{
    int32_t count = 0;
    for (uint32_t id = 0; id < scripts.size(); ++id) {
        const auto* first = peekCommand(id, 0);
        if (!first) throw RetailScriptError("Empty script " + std::to_string(id) + " (peekCommand(0) is null).");
        if (first->opcode == 4) {
            ++count;
            setState(id, State::running, anyContext);
        }
    }
    return count;
}

int32_t RetailScriptVm::resetScripts(bool skipAutomaticScripts, int32_t scriptId)
{
    // The loaded scripts are never NULL: findScript(id) is non-null for every id < +8.
    struct Table {
        RetailScriptVm& vm;
        int32_t count() const { return static_cast<int32_t>(vm.scripts.size()); }
        bool find(int32_t id) const { return id >= 0 && id < count(); }
        void rewind(int32_t id) { vm.rewind(static_cast<uint32_t>(id)); }
        void setState(int32_t id, State state, int32_t context) { vm.setState(static_cast<uint32_t>(id), state, context); }
        const RetailScriptCommand* peekCommand(int32_t id) const { return vm.peekCommand(static_cast<uint32_t>(id), 0); }
    } table{*this};
    return retailResetGameScriptLoop(table, skipAutomaticScripts, scriptId);
}

void RetailScriptVm::executeRunningScripts(int32_t elapsed)
{
    for (uint32_t id = 0; id < scripts.size(); ++id)
        if (scripts[id].state == State::running) execute(id, elapsed);
}

void RetailScriptVm::execute(uint32_t id, int32_t elapsed)
{
    auto& s = script(id);
    host();
    while (s.state == State::running && !s.ended()) {
        if (!executeCommand(id, s.commands[s.commandIndex], elapsed, -1)) break;
        nextCommand(id, -1);
        host().refreshEvents();
    }
    if (s.ended()) finalize(id);
}

bool RetailScriptVm::nextCommand(uint32_t id, int32_t index)
{
    auto& s = script(id);
    const auto count = static_cast<int32_t>(s.commands.size());
    if (index == -1) {
        if (s.commandIndex < count) {
            ++s.commandIndex; // printCommand is empty.
            s.unknown72 = 0;
            s.source = 0;
        }
        return s.commandIndex < count;
    }
    skipBlockingCommands();
    while (!s.ended() && s.state == State::running && s.commands[s.commandIndex].opcode != index) {
        const auto opcode = s.commands[s.commandIndex].opcode;
        if (host().missionState() == 0 && (opcode == 64 || opcode == 105)) break;
        executeCommand(id, s.commands[s.commandIndex], 0, index);
        host().refreshEvents();
        nextCommand(id, -1);
    }
    resumeBlockingCommands();
    if (s.ended()) finalize(id);
    // finalize rewinds commandIndex to 0, so the original read stays in range.
    if (s.commands.empty()) throw RetailScriptError("nextCommand on an empty script.");
    return s.commands[s.commandIndex].opcode == index;
}

void RetailScriptVm::cameraToPlayer(float seconds)
{
    auto& h = host();
    const Object player = h.player();
    const Object car = h.vehicle(player);
    if (car && h.isEnabled(car)) h.cameraEnterMode(2, h.vehicle(player), 0.1f, 0);
    else h.cameraEnterMode(0, player, seconds, 0);
}

void RetailScriptVm::rewind(uint32_t id)
{
    auto& s = script(id);
    auto& h = host();
    if (!s.ended()) {
        if (h.raceState() != 0) h.raceReset();
        for (const auto& [object, actions] : s.actions) {
            if (actions & actionActive) {
                const Object player = h.player();
                if (h.objectCategory(object) == categoryVehicle && !h.isDead(object) && object == h.vehicle(player)) {
                    if ((h.playerFlags() & 0x400u) == 0x400u && h.vehicle(player))
                        h.setObjectFlags(object, h.objectFlags(object) | 0x400);
                    else
                        h.disable(object);
                } else {
                    h.disable(object);
                }
            }
            if (actions & actionHighlight) h.showHighlight(object, -1);
            if (actions & actionMinimap) h.displayOnMinimap(object, false, true);
            if (actions & actionShopLocked) h.shopUnlock(object);
            else if (actions & actionShopUnlocked) h.shopLock(object);
            if (actions & actionRace) {
                h.unlockWantedLevel();
                h.restoreWantedLevel();
            }
            if (actions & actionTagged) {
                switch (h.objectCategory(object)) {
                case categoryVehicle: h.vehicleTagForKill(object, false); break;
                case categoryNpc: h.npcTagForKill(object, false); break;
                }
            }
            if (actions & actionWeaponLimit) {
                if (h.weaponLimitedTo(anyContext) != -1) h.hudLimitToWeapon(-1);
            }
            if (actions & actionItems) h.removeAllPlacedItems();
            if (actions & (actionCinematic | actionStartupCinematic)) {
                h.setManagerState((actions & actionCinematic) ? 3 : 6);
                h.setSceneCamera(0);
                cameraToPlayer(0.0f);
                h.setTouchScreenInputs(true);
            }
        }
        m.taggedCount = 0;
    }
    s.actions.clear();
    s.commandIndex = 0;
    s.unknown72 = 0;
    s.source = 0;
    s.unknown40 = -1;
    if (driveBad.points > 0.0f) {
        h.hudShowSpyGauge(false);
        driveBad.points = 0.0f;
    }
}

void RetailScriptVm::finalize(uint32_t id)
{
    rewind(id);
    setState(id, State::locked, anyContext);
    auto& s = script(id);
    if (s.parent) setState(*s.parent, State::running, anyContext);
    else host().saveGame();
}

void RetailScriptVm::releaseCheckpoint(Script& target)
{
    auto& h = host();
    h.displayOnMinimap(target.source, false, true);
    unsetAction(target, target.source, actionMinimap);
    h.disable(target.source);
    unsetAction(target, target.source, actionActive);
    target.source = 0;
    target.unknown72 = 0;
}

void RetailScriptVm::lockScript(int32_t id)
{
    auto& target = findScript(id);
    if (target.commands.empty() || target.ended())
        throw RetailScriptError("LockScript target has no current command (peekCommand(0) is null).");
    const int32_t opcode = target.commands[target.commandIndex].opcode;
    if ((opcode == 64 || opcode == 105) && target.source) releaseCheckpoint(target);
    setState(static_cast<uint32_t>(id), State::locked, anyContext);
}

void RetailScriptVm::unlockScript(int32_t id)
{
    findScript(id);
    setState(static_cast<uint32_t>(id), State::running, anyContext);
}

void RetailScriptVm::executeSubScript(uint32_t id, int32_t childId, int32_t command)
{
    auto& child = findScript(childId);
    child.parent = id;
    setState(static_cast<uint32_t>(childId), State::running, anyContext);
    setState(id, State::waitingForChild, anyContext);
    if (command != -1) nextCommand(static_cast<uint32_t>(childId), command);
}

void RetailScriptVm::freezeRunningScripts(std::optional<uint32_t> except, int32_t context)
{
    auto& h = host();
    int32_t target = context;
    if (target == anyContext) target = h.playerContext();
    for (uint32_t i = 0; i < scripts.size(); ++i) {
        auto& s = scripts[i];
        if ((!except || *except != i) && s.state == State::running && s.context == target) {
            if (s.commands.empty() || s.ended())
                throw RetailScriptError("freezeRunningScripts: peekCommand(0) is null.");
            const int32_t opcode = s.commands[s.commandIndex].opcode;
            if ((opcode == 64 || opcode == 105) && s.source) releaseCheckpoint(s);
            setState(i, State::frozen, anyContext);
        }
    }
}

void RetailScriptVm::unlockFrozenScripts()
{
    const int32_t context = host().playerContext();
    for (uint32_t i = 0; i < scripts.size(); ++i)
        if (scripts[i].state == State::frozen && scripts[i].context == context)
            setState(i, State::running, anyContext);
}

void RetailScriptVm::rewindRunningScripts()
{
    m.fadeTime = -999;
    m.fadeIntensity = -999;
    const int32_t target = host().playerContext();
    for (uint32_t i = 0; i < scripts.size(); ++i) {
        if (scripts[i].context != target) continue;
        // getParent 0x339108 is read after Script::rewind (0x33ec94), which leaves +0x3c as it is.
        const auto step = retailRewindRunningScriptStep(scripts[i].state, scripts[i].parent.has_value());
        if (step.rewind) rewind(i);
        if (step.state) setState(i, *step.state, anyContext);
    }
    host().missionIdle();
}

RetailRewindStep retailRewindRunningScriptStep(RetailScriptVm::State state, bool hasParent)
{
    using State = RetailScriptVm::State;
    switch (state) {
    case State::running: // 0x33ec50 cmp #2 -> 0x33ec88
        if (hasParent) return {true, State::locked};
        return {true, std::nullopt};
    case State::waitingForChild: // 0x33ec54 cmp #3 -> 0x33ec70
    case State::frozen:          // 0x33ec58 cmp #1 -> 0x33ec70
        return {true, State::running};
    default: // any other state falls through to the loop's next script (0x33ec5c)
        return {};
    }
}

RetailScriptStateTable::State RetailScriptStateTable::state(int32_t id) const
{
    const auto found = scripts.find(id);
    return found == scripts.end() ? State::locked : found->second.state;
}

void RetailScriptStateTable::setState(int32_t id, State newState, int32_t newContext, int32_t playerContext)
{
    auto& s = scripts[id];
    s.state = newState;
    if (newState != State::running) return;
    if (newContext == RetailScriptVm::anyContext) newContext = playerContext;
    else if (newContext != playerContext) s.state = State::frozen;
    s.context = newContext;
}

void RetailScriptStateTable::finalize(int32_t id)
{
    const auto found = scripts.find(id);
    if (found == scripts.end() || found->second.state == State::locked)
        throw RetailScriptError("Script::finalize of script " + std::to_string(id) + ", which is not running.");
    found->second.state = State::locked; // Script::finalize 0x339c81: setState(0, -1); no getParent here
}

std::vector<RetailScriptStateTable::Rewound> RetailScriptStateTable::rewindRunningScripts(int32_t playerContext)
{
    std::vector<Rewound> rewound;
    for (auto& [id, s] : scripts) {
        if (s.context != playerContext) continue;
        const auto step = retailRewindRunningScriptStep(s.state, false);
        if (!step.rewind) continue;
        if (step.state) setState(id, *step.state, RetailScriptVm::anyContext, playerContext);
        rewound.push_back({id, s.state});
    }
    return rewound;
}

std::vector<int32_t> RetailScriptStateTable::running() const
{
    std::vector<int32_t> ids;
    for (const auto& [id, s] : scripts)
        if (s.state == State::running) ids.push_back(id);
    return ids;
}

void RetailScriptVm::reachRunningCommand(int32_t command)
{
    std::vector<uint32_t> running;
    for (uint32_t i = 0; i < scripts.size(); ++i)
        if (scripts[i].state == State::running) running.push_back(i);
    for (const auto id : running) nextCommand(id, command);
}

void RetailScriptVm::addAi(Object object, bool shop)
{
    auto& h = host();
    const int32_t type = h.objectCategory(object);
    if (type == categoryNpc) {
        const uint32_t category = h.npcCategory(object);
        if (category != 0xffffffffu && category != 6) h.aiAddNpc(object, 0);
    } else if (type == categoryVehicle) {
        if (h.vehicleAiState(object) != -1) h.aiAddVehicle(object, 0);
    } else if (shop && type == categoryShop) {
        h.shopTrigger(object, false);
    }
}

// Opcodes 64/105 (branch 0x0033a8fe). The structured form below follows the
// label graph of Script.cpp executeCommand case 64 statement for statement.
bool RetailScriptVm::waitCheckpoint(uint32_t id, const RetailScriptCommand& command)
{
    auto& s = script(id);
    auto& h = host();
    if (!s.source) {
        s.source = require(findObject(command.text(1)), command);
        if (!areBlockingCommandsSkipped()) {
            h.enable(s.source);
            addAi(s.source, true);
            setAction(s, s.source, actionActive);
        }
    }
    if (areBlockingCommandsSkipped()) {
        if (h.missionState() == 0) return false;
        if (isInCinematic()) return false;
        if (h.isEnabled(s.source) && h.objectCategory(s.source) != categoryShop) {
            h.disable(s.source);
            h.displayOnMinimap(s.source, false, true);
            unsetAction(s, s.source, actionMinimap);
            unsetAction(s, s.source, actionActive);
        }
        h.moveObject(h.player(), s.source);
        m.unknown100 = -1;
        return true;
    }
    const Object player = h.player();
    Object playerObject = player;
    if ((h.playerFlags() & 0x400) && h.vehicle(player)) playerObject = h.vehicle(player);
    // Argument calls are sequenced explicitly: the original evaluates them left to right.
    const V playerPosition = h.position(playerObject);
    const float distance = length(playerPosition, h.position(s.source));
    bool done = false;
    int32_t message = -1;
    bool requirements = true;
    if (h.objectCategory(s.source) == categoryShop) {
        h.shopUnlock(s.source);
        setAction(s, s.source, actionShopUnlocked);
        done = h.shopTriggered(s.source) || areBlockingCommandsSkipped();
    } else {
        const int32_t metatype = h.metatype(s.source);
        const bool inside = distance < static_cast<float>(h.checkpointRadius(s.source));
        switch (metatype) {
        case 23: {
            requirements = (h.playerFlags() & 0x400) && h.vehicle(player);
            if (command.opcode == 105) {
                if (!s.unknown72) s.unknown72 = findObject(command.text(2));
                if (s.unknown72) {
                    if (!requirements || playerObject != s.unknown72) {
                        h.showHighlight(s.unknown72, 1);
                        h.displayOnMinimap(s.unknown72, true, true);
                        setAction(s, s.unknown72, actionHighlight);
                        setAction(s, s.unknown72, actionMinimap);
                        if (h.isEnabled(s.source)) h.disable(s.source);
                        requirements = false;
                    } else {
                        h.showHighlight(s.unknown72, -1);
                        h.displayOnMinimap(s.unknown72, false, true);
                        unsetAction(s, s.unknown72, actionHighlight);
                        unsetAction(s, s.unknown72, actionMinimap);
                        if (!h.isEnabled(s.source)) {
                            h.enable(s.source);
                            addAi(s.source, false);
                        }
                    }
                }
            }
            if (!requirements) {
                if (!inside) {
                    if (command.opcode == 105 && !h.vehicle(player) &&
                        h.missionLastObjectiveText() != 0x3059) {
                        m.unknown100 = h.missionLastObjectiveText();
                        h.missionObjective(0x3059, false);
                    }
                    break;
                }
                message = 0x3023;
            } else if (command.opcode == 105 && m.unknown100 != -1 &&
                       h.missionLastObjectiveText() != m.unknown100) {
                h.missionObjective(m.unknown100, false);
            }
            break;
        }
        case 34:
            if ((h.playerFlags() & 0x400) && h.vehicle(player)) {
                requirements = false;
                if (inside) message = 0x3024;
            }
            break;
        }
        // test64b/test64/test64i/t64f.
        if (requirements && inside) done = true;
        else done = areBlockingCommandsSkipped();
        // join64.
        bool showMarker;
        if (!areBlockingCommandsSkipped()) {
            showMarker = true;
            if (done) {
                const int32_t minimum = h.checkpointMinimumWanted(s.source);
                const int32_t maximum = h.checkpointMaximumWanted(s.source);
                const int32_t wanted = h.wantedLevel();
                if ((maximum == -1 || maximum >= wanted) && (minimum == -1 || minimum <= wanted)) {
                    showMarker = false;
                } else {
                    message = wanted < minimum ? 0x3022 : 0x3021;
                    done = false;
                    showMarker = true;
                }
            }
        } else {
            showMarker = !done;
        }
        if (!done && command.opcode == 105 && !requirements) {
            unsetAction(s, s.source, actionMinimap);
            h.displayOnMinimap(s.source, false, true);
        } else {
            if (showMarker) setAction(s, s.source, actionMinimap);
            h.displayOnMinimap(s.source, showMarker, true);
        }
        if (!done) {
            if (message != -1) h.missionMessage(message);
            return false;
        }
        if (h.checkpointStopsPlayer(s.source)) h.stop(player);
        if (h.objectCategory(s.source) != categoryShop) {
            h.disable(s.source);
            unsetAction(s, s.source, actionActive);
        }
        h.missionMessage(-1);
    }
    // tail64.
    if (!done) return false;
    m.unknown100 = -1;
    h.setPlayerCheckpointObject(0);
    // OG-708, a deliberate deviation: a Player who is getting into a car (+372 1..5, or 12 / 13, pulling its driver out)
    // goes on and sits down. The original clears +312 and +372 here. In 2 and 4 it ends in the seat as well: the clip goes
    // on, and GS3DStuff::checkVehicleProximity 0x2dc715 stores the car again, unless the clip ends first or another car is
    // nearer. In the other steps, and in that frame, it dereferences NULL (switchAnim 0x303bb9, startDriving 0x303ab9,
    // positionInVehicle 0x2f4a79 in stopDriving).
    const int32_t carState = h.playerCarState();
    if ((carState >= 1 && carState <= 5) || carState == 12 || carState == 13) {
        h.setPlayerFlags(h.playerFlags() & ~0x1000u);
        return true;
    }
    h.setPlayerPendingVehicle(0);
    h.setPlayerFlags(h.playerFlags() & ~0x1000u);
    if (h.playerCarState() < 5) {
        h.setPlayerCarState(0);
        return true;
    }
    if (h.playerCarState() != 5) h.playerStopDriving(movingOut, true);
    return true;
}

// Opcode 101 (branch 0x0033a0a2).
bool RetailScriptVm::waitEscape(uint32_t id, const RetailScriptCommand& command)
{
    auto& s = script(id);
    auto& h = host();
    const Object original = require(findObject(command.text(1)), command);
    const int32_t minimum = command.number(2);
    Object target = original;
    if (h.objectCategory(original) == categoryNpc &&
        (!h.isEnabled(original) || ((h.movementFlags(original) & 0x400) && h.vehicle(original))))
        target = require(h.vehicle(original), command);
    if (!h.sceneNodeVisible(original)) {
        if (h.objectCategory(original) == categoryNpc) {
            h.showHighlight(original, 0);
            if (const Object car = h.vehicle(original)) {
                h.showHighlight(car, 0);
                setAction(s, car, actionHighlight);
            }
        } else {
            h.showHighlight(original, -1);
        }
        h.displayOnMinimap(original, true, true);
        setAction(s, original, actionHighlight);
        setAction(s, original, actionMinimap);
    }
    const Object player = h.player();
    V playerPosition;
    if ((h.playerFlags() & 0x400) && h.vehicle(player)) playerPosition = h.position(h.vehicle(player));
    else playerPosition = h.position(player);
    const float distance = length(playerPosition, h.position(target));
    if (h.isEnabled(target)) {
        const int32_t type = h.objectCategory(target);
        if (((type != categoryNpc && type != categoryVehicle) || !h.isDead(target)) &&
            !(distance >= static_cast<float>(minimum)) && !areBlockingCommandsSkipped())
            return false;
    }
    h.showHighlight(original, -1);
    if (h.objectCategory(original) == categoryNpc) {
        if (const Object car = h.vehicle(original)) {
            h.showHighlight(car, -1);
            unsetAction(s, car, actionHighlight);
        }
    }
    h.displayOnMinimap(original, false, true);
    unsetAction(s, original, actionActive);
    unsetAction(s, original, actionHighlight);
    unsetAction(s, original, actionMinimap);
    return true;
}

// Opcode 86 drive-badly objective (branch 0x0033a3a8). The penalty printf calls
// are diagnostics without state effects and are not reproduced.
bool RetailScriptVm::driveBadly(uint32_t id, int32_t elapsed)
{
    auto& s = script(id);
    auto& h = host();
    auto& d = driveBad;
    if (!s.source) {
        d.points = 1000.0f;
        d.vehicle = h.vehicle(h.player());
        s.source = d.vehicle;
        if (!d.vehicle) return false;
        d.lastHealth = h.vehicleHealth(d.vehicle);
        d.speed = 0.0f;
        d.jumping = 0.0f;
        d.lastWanted = h.wantedLevel();
        h.hudShowSpyGauge(true);
        m.unknown100 = h.missionLastObjectiveText();
    }
    if (!d.vehicle) return false;
    if (h.vehicle(h.player()) == d.vehicle) {
        if (h.missionLastObjectiveText() != m.unknown100) {
            h.missionObjective(m.unknown100, false);
            h.showHighlight(d.vehicle, -1);
            h.displayOnMinimap(d.vehicle, false, true);
            unsetAction(s, d.vehicle, actionMinimap);
            h.hudShowSpyGauge(true);
            d.lastHealth = h.vehicleHealth(d.vehicle);
        }
        const float health = h.vehicleHealth(d.vehicle);
        if (health != d.lastHealth) {
            if (health < d.lastHealth) {
                const float penalty = (d.lastHealth - health) * 5;
                if (penalty > 0.0f) d.points -= penalty;
            }
            d.lastHealth = health;
        }
        const uint8_t events = h.vehicleEventFlags(d.vehicle);
        if (events & 2) {
            h.setVehicleEventFlags(d.vehicle, static_cast<uint8_t>(events & ~2));
            d.points -= 20.0f;
        }
        if (h.speed(d.vehicle) > 75.0f) {
            const float penalty = (elapsed * 25) / 1000.0f;
            if (penalty > 0.0f) {
                d.speed += penalty;
                d.points -= penalty;
            }
        } else if (d.speed > 0.0f) {
            d.speed = 0.0f;
        }
        const auto wheels = h.vehicleWheelContacts(d.vehicle);
        const bool airborne = !wheels[0] && !wheels[1] && !wheels[2] && !wheels[3];
        if (airborne) {
            const float penalty = (elapsed * 50) / 1000.0f;
            if (penalty > 0.0f) {
                d.jumping += penalty;
                d.points -= penalty;
            }
        }
        if (!airborne && d.jumping > 0.0f) d.jumping = 0.0f;
        if (h.vehicleSkid(d.vehicle) > 0.0f) {
            const float penalty = (elapsed * 50) / 1000.0f;
            if (penalty > 0.0f) {
                d.drifting += penalty;
                d.points -= penalty;
            }
        } else if (d.drifting > 0.0f) {
            d.drifting = 0.0f;
        }
        const int32_t currentWanted = h.wantedLevel();
        if (currentWanted) {
            const float scaled = static_cast<float>(elapsed * 10);
            const float penalty = scaled / 1000.0f;
            if (penalty > 0.0f) {
                d.wanted += penalty;
                d.points += scaled / -1000.0f;
            }
        } else if (d.wanted > 0.0f) {
            d.wanted = 0.0f;
        }
        if (currentWanted != d.lastWanted) {
            if (currentWanted > d.lastWanted) {
                const float penalty = static_cast<float>((currentWanted - d.lastWanted) * 100);
                if (penalty > 0.0f) d.points -= penalty;
            }
            d.lastWanted = currentWanted;
        }
        if (d.points < 0.0f) d.points = 0.0f;
        h.hudSetSpyGauge(d.points / 1000.0f);
        if ((!airborne && d.points <= 0.0f) || areBlockingCommandsSkipped()) {
            h.hudShowSpyGauge(false);
            m.unknown100 = -1;
            return true;
        }
    } else if (h.missionLastObjectiveText() != 0x3059) {
        m.unknown100 = h.missionLastObjectiveText();
        h.missionObjective(0x3059, false);
        h.displayOnMinimap(d.vehicle, true, true);
        h.showHighlight(d.vehicle, 1);
        h.displayOnMinimap(d.vehicle, true, true);
        setAction(s, d.vehicle, actionMinimap);
        h.hudShowSpyGauge(false);
    }
    return false;
}

// Script::executeCommand 0x00339cb9. Each case cites its jump-table branch.
bool RetailScriptVm::executeCommand(uint32_t id, const RetailScriptCommand& command, int32_t elapsed,
                                    int32_t argument)
{
    auto& h = host();
    auto& s = script(id);
    const auto skip = [&] { return areBlockingCommandsSkipped(); };
    const auto find = [&](int n) { return require(findObject(command.text(n)), command); };
    const auto playSound = [&](int32_t sound, bool loop, int32_t fadeMs) {
        h.setSoundUnknown140(true);
        h.soundPlayEx(sound, loop, 1.0f, fadeMs, true, 1.0f);
        h.setSoundUnknown140(false);
    };
    switch (command.opcode) {
    case 0: // SetMe 0x00339cf8
        m.me = findObject(command.text(1));
        return true;
    case 1: // PlayScript 0x0033b722
        executeSubScript(id, command.number(1), argument);
        return true;
    case 2: // LockScript 0x0033b67a
        lockScript(command.number(1));
        return true;
    case 3: // UnlockScript 0x0033b716
        unlockScript(command.number(1));
        return true;
    case 5: { // WaitForStop 0x0033b6be
        if (!s.source) s.source = find(1);
        const Object player = h.player();
        if (s.source == player) return !(h.playerFlags() & 0xfe) || skip();
        switch (h.objectCategory(s.source)) {
        case 2:
        case categoryVehicle: return h.speed(s.source) == 0.0f || skip();
        case categoryCharacter: return !(h.movementFlags(s.source) & 0xfe) || skip();
        case categoryNpc: return (h.npcFlags(s.source) & 0x4000) || skip();
        }
        return true;
    }
    case 6: { // SetAnim 0x0033b642
        const Object object = find(2);
        const auto& name = command.text(1);
        if (name == "credit_dance") h.setAnimation(object, name, 1, true, true, false);
        else h.setAnimation(object, name, 1, true, false, false);
        return true;
    }
    case 7: { // SetAnim2 0x0033b686
        const Object object = find(3);
        h.setAnimation(object, command.text(1), 1, false, false, false);
        h.setNextAnimation(object, command.text(2), 1, false, false, false);
        return true;
    }
    case 8: // SetAnimSpeed 0x0033b34c
        h.setAnimationSpeedMultiplier(find(1), command.number(2));
        return true;
    case 12: { // CamSet 0x0033b5c0
        const Object camera = findObject(command.text(1));
        h.setSceneCamera(camera);
        h.cameraEnterMode(3, 0, skip() ? 0.0f : command.number(2) / 1000.0f, 0);
        h.setTouchScreenInputs(false);
        return true;
    }
    case 13: // CamDefault 0x0033b552
        h.setSceneCamera(0);
        cameraToPlayer(command.number(1) / 1000.0f);
        h.setTouchScreenInputs(true);
        return true;
    case 15: { // cinematic start 0x0033b614
        const bool skipped = skip();
        if (!isInCinematic()) {
            h.menuPopTo(tutorialState, true, true);
            h.setManagerState(skipped ? 2 : 1);
            setAction(s, 0, actionCinematic);
        }
        return h.cinematicState() == 2;
    }
    case 16: // cinematic end 0x0033b3e6
        if (h.cinematicState() == 2) {
            const bool skipped = skip();
            h.setManagerState(3);
            if (skipped) h.setManagerState(0);
            h.setPlayerFlags(h.playerFlags() & 0xffff7fffu);
            if (const Object car = h.vehicle(h.player())) h.vehicleStartDriving(car);
            unsetAction(s, 0, actionCinematic);
        }
        return h.cinematicState() == 0;
    case 17: { // startup cinematic start 0x0033b460
        const bool skipped = skip();
        if (!isInCinematic()) {
            h.menuPopTo(tutorialState, true, true);
            h.setManagerState(skipped ? 5 : 4);
            setAction(s, 0, actionStartupCinematic);
        }
        return h.cinematicState() == 5;
    }
    case 18: // startup cinematic end 0x0033b43c
        if (h.cinematicState() == 5) {
            const bool skipped = skip();
            h.setManagerState(6);
            if (skipped) h.setManagerState(0);
            h.setPlayerFlags(h.playerFlags() & 0xffff7fffu);
            if (const Object car = h.vehicle(h.player())) h.vehicleStartDriving(car);
            unsetAction(s, 0, actionStartupCinematic);
        }
        return h.cinematicState() == 0;
    case 21: { // Enable 0x0033b490
        const Object object = find(2);
        const Object marker = find(1);
        if (h.isEnabled(object) && (h.objectFlags(object) & 0x400)) h.disable(object);
        h.enable(object);
        h.setRotation(object, h.rotation(marker));
        h.setPosition(object, h.position(marker));
        const uint16_t material = h.materialId(marker);
        const uint16_t triangle = h.triangleId(marker);
        h.initPhysics(object, material, triangle, h.position(object));
        addAi(object, false);
        if (h.objectCategory(object) == categoryNpc && h.npcCategory(object) == 5)
            h.setNpcSearchOrigin(object, h.position(object));
        setAction(s, object, actionActive);
        return true;
    }
    case 22: { // Disable 0x0033b250
        const Object object = find(1);
        h.disable(object);
        unsetAction(s, object, actionActive);
        return true;
    }
    case 23: { // Release 0x0033b322
        const Object object = find(1);
        if (!skip()) h.setObjectFlags(object, h.objectFlags(object) | 0x400);
        else h.disable(object);
        return true;
    }
    case 24: { // MoveTo 0x0033b270
        const Object target = find(2);
        const Object object = find(1);
        if (h.objectCategory(target) == categoryNpc && h.objectCategory(object) == categoryVehicle) {
            h.raiseNpcDespawn(target);
            h.initInVehicle(target, object);
        } else {
            const V first = h.position(target), second = h.position(object);
            const float x = first.x - second.x, y = first.y - second.y;
            const float distance = std::sqrt(x * x + y * y + 0.0f * 0.0f);
            const int32_t type = h.objectCategory(target);
            if ((type == categoryNpc || type == categoryPlayer) && distance <= 10.0f &&
                (!(h.movementFlags(target) & 0x400) || !h.vehicle(target))) {
                h.setTurnDirection(target, negate(h.front(object)));
                h.startTurn(target, 8.0f);
            } else {
                h.moveObject(target, object);
            }
        }
        return true;
    }
    case 25: // ActorWalkTo 0x0033b37c
    case 26: { // ActorRunTo 0x0033b1e4
        const Object actor = find(1);
        const Object target = find(2);
        if (!skip()) {
            h.setTurnDirection(actor, negate(h.front(target)));
            if (command.opcode == 25) h.walkToLocation(actor, h.position(target));
            else h.runToLocation(actor, h.position(target));
        } else {
            h.moveObject(actor, target);
        }
        return true;
    }
    case 29: { // ActorAttack 0x0033b186
        const Object actor = find(1);
        const Object target = find(2);
        const Object player = h.player();
        if (actor == player) {
            h.setTarget(player, target);
            h.playerAttack(false);
        } else {
            if (target == player) h.setFactionAsEnemy(h.npcFaction(actor));
            h.setNextAnimationIndex(actor, -1, 1, false, false, false);
            h.npcAttackTarget(actor, target);
        }
        return true;
    }
    case 32: // ActorFollow 0x0033b168
    {
        const Object actor = find(1);
        h.setFollowTarget(actor, findObject(command.text(2)));
        return true;
    }
    case 33: // ActorStopFollow 0x0033b152
        h.setFollowTarget(find(1), 0);
        return true;
    case 34: // ActorWalkPath 0x0033b0ec
    case 35: { // ActorRunPath 0x0033b084
        const Object actor = find(1);
        const Object path = findObject(command.text(2));
        h.setNextAnimationIndex(actor, -1, 1, false, false, false);
        h.setNpcFlags(actor, h.npcFlags(actor) & ~0x40u);
        h.npcSetPath(actor, path);
        h.aiRemoveNpc(actor);
        if (command.opcode == 34) h.setNpcFlags(actor, h.npcFlags(actor) & ~0x8000u);
        else h.setNpcFlags(actor, h.npcFlags(actor) | 0x8000u);
        h.aiAddNpc(actor, 1);
        return true;
    }
    case 36: { // ActorLoopPath 0x0033afa4
        const Object object = find(1);
        switch (h.objectCategory(object)) {
        case categoryVehicle: h.vehicleLoopPath(object, true); break;
        case categoryNpc: h.npcLoopPath(object, true); break;
        }
        return true;
    }
    case 37: { // VehicleChasePlayer 0x0033afda
        const Object car = find(2);
        const Object object = find(1);
        if (!h.isEnabled(object)) {
            h.enable(object);
            if (h.objectCategory(object) == categoryNpc) {
                const uint32_t category = h.npcCategory(object);
                if (category != 0xffffffffu && category != 6) h.aiAddNpc(object, 0);
            }
            setAction(s, object, actionActive);
        }
        h.initInVehicle(object, car);
        h.setNpcChaseVehicle(object, car);
        h.aiRemoveVehicle(car);
        h.aiAddVehicle(car, 8);
        const Object player = h.player();
        const Object aiTarget = ((h.playerFlags() & 0x400) && h.vehicle(player)) ? h.vehicle(player) : player;
        h.setVehicleAiTarget(car, aiTarget);
        const uint32_t saved = h.vehicleFlags(car) | 0x400800u;
        h.setVehicleFlags(car, saved);
        const uint32_t flag = !(h.lrand48() & 1) ? 0x200000u : 0x100000u;
        h.setVehicleFlags(car, saved | flag);
        if (aiTarget) {
            h.setVehicleTargetSpeed(car, h.vehicleCruiseSpeed(car));
            h.setVehicleFlags(car, h.vehicleFlags(car) | 0x1000u);
        }
        return true;
    }
    case 38: { // ActorGetIn 0x0033af38
        const Object actor = find(1);
        const Object car = findObject(command.text(2));
        if (h.player() == actor) {
            h.setPlayerPendingVehicle(car);
            h.playerInitDriving(false);
        } else {
            h.goToVehicle(actor, car, true, true, false, false);
        }
        return true;
    }
    case 39: { // ActorGetOut 0x0033af0c
        const Object actor = find(1);
        if (h.player() == actor) {
            if (skip()) {
                h.playerStopDriving(movingOut, true);
                h.playerFinishedStopDriving();
            } else {
                h.playerStopDriving(6, true);
            }
        } else {
            h.getOutOfVehicle(actor, true, false);
        }
        return true;
    }
    case 41: { // FadeIn 0x0033aeb0
        const int32_t duration = command.number(1);
        const auto finish = [&] {
            if (!isInCinematic()) h.controlUnlock();
            m.fadeTime = -999;
            m.fadeIntensity = -999;
            h.missionResumeFadeOut();
            return true;
        };
        bool start = false;
        if (duration > 0 && !skip()) {
            if (m.fadeTime == -999) start = true;
            else if (m.fadeTime <= 0) return finish();
        } else {
            return finish();
        }
        h.controlLock();
        if (start) {
            m.fadeIntensity = 255;
            m.fadeTime = duration;
        } else {
            m.fadeTime -= elapsed;
            m.fadeIntensity = m.fadeTime * 255 / duration;
        }
        return false;
    }
    case 42: { // FadeOut 0x0033ae4a
        const int32_t duration = command.number(1);
        if (duration > 0 && !skip()) {
            if (m.fadeIntensity == -999) {
                h.controlLock();
                m.fadeIntensity = 0;
                m.fadeTime = duration;
                return false;
            }
            if (m.fadeTime > 0) {
                h.controlLock();
                m.fadeTime -= elapsed;
                m.fadeIntensity = 255 - m.fadeTime * 255 / duration;
                return false;
            }
        }
        if (!isInCinematic()) h.controlUnlock();
        m.fadeIntensity = 255;
        m.fadeTime = -999;
        h.missionSkipFadeOut();
        return true;
    }
    case 43: // SetDecal 0x0033ae38
        h.setIntroAnimation(command.number(1));
        return true;
    case 44: // AttackAsGood 0x0033ac9a
    case 45: { // AttackAsBad 0x0033ac6e
        const Object object = find(1);
        if (h.objectCategory(object) == categoryNpc) h.setNpcFaction(object, command.opcode == 44 ? 1 : 2);
        return true;
    }
    case 46: // all factions attack 0x0033ac02
        for (const Object object : h.gameObjects()) {
            if (h.objectCategory(object) != categoryNpc) continue;
            const int32_t faction = h.npcFaction(object);
            if (faction == 2 || faction == 1) {
                h.setNextAnimationIndex(object, -1, 1, false, false, false);
                h.npcAttackTarget(object, 0);
            }
        }
        return true;
    case 47: // ShowTutorial 0x0033abb8
        if (h.tutorialsEnabled()) {
            h.setTutorialIds(command.number(2), command.number(1));
            if (h.menuStateDepth(tutorialState) != 0) h.menuPopAll(true);
            h.menuPush(tutorialState, true);
        }
        return true;
    case 48: // HideTutorial 0x0033ab78
        if (h.menuDepth() > 0) h.menuPopTo(tutorialState, true, true);
        return true;
    case 49: { // WaitPathEnded 0x0033ab38
        if (skip()) return true;
        if (!s.source) {
            s.source = findObject(command.text(1));
            if (!s.source) return true;
        }
        Object path;
        int32_t waypoint;
        switch (h.objectCategory(s.source)) {
        case categoryVehicle:
            path = h.vehiclePath(s.source);
            waypoint = h.vehicleWaypoint(s.source);
            if (h.pathSize(require(path, command)) <= waypoint) h.vehicleSetPath(s.source, 0);
            break;
        case categoryNpc:
            path = h.npcPath(s.source);
            waypoint = h.npcWaypoint(s.source);
            break;
        default:
            return true;
        }
        if (!path) return true;
        return waypoint >= h.pathSize(path);
    }
    case 52: { // CarDriveTo 0x0033aaf2
        const Object car = find(1);
        const Object target = find(2);
        if (!skip()) {
            h.vehicleSetSpeed(car);
            h.vehicleDriveTo(car, h.position(target), true);
        } else {
            h.moveObject(car, target);
        }
        return true;
    }
    case 53: // CarSetSpeed 0x0033aaca
        h.setVehicleTargetSpeed(find(1), command.number(2) * 1000.0f / 3600.0f);
        return true;
    case 55: { // CarSetPath 0x0033ad9e
        const Object car = find(1);
        const Object path = findObject(command.text(2));
        h.vehicleSetPath(car, path);
        h.aiRemoveVehicle(car);
        h.aiAddVehicle(car, 1);
        h.vehicleSetSpeed(car);
        return true;
    }
    case 56: { // Dialog 0x0033ad44
        // ScriptManager::debugOn is true in retail, so StringManager::getString runs;
        // it is a lookup without state effects and is not reproduced.
        if (skip()) {
            s.unknown40 = -1;
            h.setTextId(dialogSlot, -1, nullptr);
            h.hideDialogArrow();
            h.setDialogCharacterAnimation(-1);
            return true;
        }
        if (command.number(3) != h.textId(dialogSlot)) {
            int32_t layout = -1;
            h.setTextId(dialogSlot, command.number(3), &layout);
            m.unknown88 = 0;
            m.unknown84 = 1;
            int32_t width = 0, height = 0;
            h.screenDimensions(width, height);
            if (height - layout < h.dialogBottomLimit()) {
                m.unknown88 = 7;
                m.unknown84 = 8;
            }
            h.setDialogCharacterAnimation(command.number(2));
            s.unknown40 = command.number(1);
            s.unknown44 = s.unknown40 == 0;
            h.showDialogArrow();
            return false;
        }
        if (s.unknown40 >= 0) {
            s.unknown40 -= elapsed;
            return false;
        }
        if (!s.unknown44 || h.screenPressed()) {
            m.unknown88 = 0;
            m.unknown84 = 1;
            s.unknown40 = -1;
            h.setTextId(dialogSlot, -1, nullptr);
            h.hideDialogArrow();
            h.setDialogCharacterAnimation(-1);
            return true;
        }
        return false;
    }
    case 57: // Wait 0x0033ad06
        if (s.unknown40 == -1) s.unknown40 = skip() ? -1 : command.number(1);
        else s.unknown40 -= elapsed;
        if (s.unknown40 < 0 || skip()) s.unknown40 = -1;
        return s.unknown40 == -1;
    case 60: // PlaySfx 0x0033acc6
        if (!skip()) playSound(command.number(1), false, 0);
        return true;
    case 61: // StopSfx 0x0033ae1e
    case 63: // StopMusic 0x0033aab0
        h.soundStop(command.number(1), -1, 0);
        return true;
    case 62: // PlayMusic 0x0033addc
        if (!skip()) {
            h.soundStop(25, -1, 0);
            h.soundStop(14, -1, 0);
            h.soundPlayPriority(command.number(1), true);
        }
        return true;
    case 64: // WaitCheckpoint 0x0033a8fe
    case 105: // WaitCheckpointCar 0x0033a8fe
        return waitCheckpoint(id, command);
    case 65: { // MissionStart 0x0033a89a
        h.menuPopTo(tutorialState, true, true);
        switch (h.missionState()) {
        case 0:
            h.missionStart(command.number(1), !skip() ? -1 : 0);
            freezeRunningScripts(id, anyContext);
            break;
        case 3:
        case 4:
            return true;
        }
        return skip();
    }
    case 66: // MissionObjective 0x0033a888
        h.missionObjective(command.number(1), false);
        return true;
    case 67: // MissionOver 0x0033a872
        h.missionOver();
        unlockFrozenScripts();
        return true;
    case 68: // MissionClearConditions 0x0033a864
        h.missionClearConditions();
        return true;
    case 69: { // ProtectNPC 0x0033a820
        const Object object = find(2);
        if (h.objectCategory(object) == categoryNpc)
            h.missionRegisterCondition({RetailScriptCondition::Kind::protectNpc, object, command.number(1)});
        return true;
    }
    case 70: { // ProtectCar 0x0033a7dc
        const Object object = find(1);
        if (h.objectCategory(object) == categoryVehicle)
            h.missionRegisterCondition({RetailScriptCondition::Kind::protectCar, object, command.number(2)});
        return true;
    }
    case 71: // StayWithin 0x0033a7ac
        h.missionRegisterCondition({RetailScriptCondition::Kind::stayWithin, findObject(command.text(1)),
                                    command.number(2), command.number(3)});
        return true;
    case 72: { // DriveWell 0x0033a76c
        if (const Object car = h.vehicle(h.player()))
            h.missionRegisterCondition({RetailScriptCondition::Kind::driveWell, car});
        return true;
    }
    case 73: // BeQuick 0x0033a734
        h.missionRegisterCondition({RetailScriptCondition::Kind::beQuick, 0, command.number(1)});
        return true;
    case 74: { // SetUsUpTheBomb 0x0033a6f0
        const Object object = find(2);
        if (h.objectCategory(object) == categoryVehicle)
            h.missionRegisterCondition({RetailScriptCondition::Kind::setUsUpTheBomb, object, command.number(1)});
        return true;
    }
    case 76: { // LockShop 0x0033a6d2
        const Object shop = find(1);
        h.shopLock(shop);
        setAction(s, shop, actionShopLocked);
        return true;
    }
    case 77: { // UnlockShop 0x0033a6b4
        const Object shop = find(1);
        h.shopUnlock(shop);
        setAction(s, shop, actionShopUnlocked);
        return true;
    }
    case 79: // GiveWeapon 0x0033a698
        h.hudSwitchWeapon(h.unlockWeapon(command.number(1)));
        return true;
    case 80: // LimitToWeapon 0x0033a67c
        h.hudLimitToWeapon(command.number(1));
        setAction(s, 0, actionWeaponLimit);
        return true;
    case 81: // release weapon limit 0x0033a64c
        if (h.weaponLimitedTo(anyContext) != -1) h.hudLimitToWeapon(-1);
        unsetAction(s, 0, actionWeaponLimit);
        return true;
    case 82: { // NPCWeapon 0x0033a616
        const Object object = find(1);
        if (h.objectCategory(object) == categoryNpc) {
            h.npcSetWeapon(object, command.number(2));
            h.npcEquipWeapon(object, false, false);
        }
        return true;
    }
    case 83: // PlaceItem 0x0033a5e6
        h.placeItem(command.number(1), h.position(find(2)));
        setAction(s, 0, actionItems);
        return true;
    case 84: // remove placed items 0x0033a510
        h.removeAllPlacedItems();
        unsetAction(s, 0, actionItems);
        return true;
    case 85: { // TagForKill 0x0033a59c
        const Object object = find(1);
        switch (h.objectCategory(object)) {
        case categoryVehicle: h.vehicleTagForKill(object, true); break;
        case categoryNpc: h.npcTagForKill(object, true); break;
        default: return true;
        }
        ++m.taggedCount;
        setAction(s, object, actionTagged);
        return true;
    }
    case 86: // drive badly 0x0033a3a8
        return driveBadly(id, elapsed);
    case 87: { // WaitKilled 0x0033a526
        if (!s.source) s.source = find(1);
        const bool exploded = h.objectCategory(s.source) != categoryVehicle || h.vehicleExplosionFinished(s.source);
        if ((h.isDead(s.source) && exploded) || skip()) {
            h.showHighlight(s.source, -1);
            h.displayOnMinimap(s.source, false, true);
            unsetAction(s, s.source, actionHighlight);
            unsetAction(s, s.source, actionMinimap);
            return true;
        }
        h.showHighlight(s.source, 0);
        h.displayOnMinimap(s.source, true, true);
        setAction(s, s.source, actionHighlight);
        setAction(s, s.source, actionMinimap);
        return false;
    }
    case 88: // WaitShot 0x0033a484
        if (!s.source) s.source = find(1);
        if (h.isPhotographed(s.source) || skip()) {
            h.showHighlight(s.source, -1);
            h.displayOnMinimap(s.source, false, true);
            unsetAction(s, s.source, actionHighlight);
            unsetAction(s, s.source, actionMinimap);
            return true;
        }
        return false;
    case 89: { // WaitStolen 0x0033a2aa
        const Object player = h.player();
        bool done = false;
        if (const Object car = h.vehicle(player)) {
            const auto name = h.objectName(car);
            done = name && *name == command.text(1);
        }
        done = done || skip();
        if (!s.source) {
            s.source = find(1);
            if (skip()) h.moveObject(player, s.source);
        }
        h.showHighlight(s.source, !done ? 1 : -1);
        h.displayOnMinimap(s.source, !done, true);
        if (h.objectCategory(s.source) == categoryVehicle && h.vehicleExploding(s.source)) h.missionFail();
        if (!done) {
            setAction(s, s.source, actionHighlight);
            setAction(s, s.source, actionMinimap);
        } else {
            unsetAction(s, s.source, actionHighlight);
            unsetAction(s, s.source, actionMinimap);
        }
        return done;
    }
    case 90: // WaitWantedLevel 0x0033a292
        return h.wantedLevel() == command.number(1) || skip();
    case 91: // wait for tagged kills 0x0033a470
        return m.taggedCount == 0 || skip();
    case 96: // SetWantedLevel 0x0033a44e
        h.setWantedLevel(clampWanted(command.number(1)));
        h.processWantedLevel();
        return true;
    case 97: // RaiseWantedLevel 0x0033a4de
        if (h.wantedLevel() < command.number(1)) {
            h.setWantedLevel(clampWanted(command.number(1)));
            h.processWantedLevel();
        }
        return true;
    case 98: // DropWantedLevel 0x0033a356
        if (h.wantedLevel() > command.number(1)) {
            h.setWantedLevel(clampWanted(command.number(1)));
            h.processWantedLevel();
        }
        return true;
    case 99: // StopObject 0x0033a280
        h.stop(find(1));
        return true;
    case 100: // SpyTarget 0x0033a242
    {
        RetailScriptCondition condition{RetailScriptCondition::Kind::stayBetween, findObject(command.text(1))};
        condition.maximum = static_cast<float>(command.number(2));
        condition.minimum = static_cast<float>(command.number(3));
        h.missionRegisterCondition(condition);
        return true;
    }
    case 101: // WaitEscape 0x0033a0a2
        return waitEscape(id, command);
    case 102: { // StartRace 0x00339ffc
        if (!s.source) {
            s.source = findObject(command.text(1));
            m.raceTimer = 3000;
            h.raceReady();
            setAction(s, 0, actionRace);
            h.storeWantedLevel();
            h.resetWantedLevel();
            h.lockWantedLevel(0);
            h.missionObjective(0x60b0, true);
        }
        if (!skip() && m.raceTimer > 0) {
            m.raceTimer -= elapsed;
            if (m.raceTimer < 0) m.raceTimer = 0;
            const int32_t seconds = (m.raceTimer + 1000) / 1000;
            if (seconds != m.raceTimeSeconds) {
                m.raceTimeSeconds = seconds;
                char buffer[12];
                std::snprintf(buffer, sizeof buffer, "%d", seconds);
                h.setTextString(raceSlot, buffer);
                playSound(221, false, 0);
            }
            return false;
        }
        playSound(216, false, 0);
        h.raceSetPlayerPath(s.source);
        h.raceGo();
        h.setTextId(raceSlot, 0x30f7, nullptr);
        h.hudShow();
        m.raceTimer = 2000;
        return true;
    }
    case 103: { // AddRacer 0x00339fa2
        const Object path = findObject(command.text(3));
        const Object car = findObject(command.text(1));
        h.raceAddOpponent(car, path, static_cast<float>(command.number(2)));
        return true;
    }
    case 104: // wait race end 0x00339f64
        if (h.raceEvaluate() && !skip()) {
            if (m.raceTimer < 0) h.setTextId(raceSlot, -1, nullptr);
            m.raceTimer -= elapsed;
            return false;
        }
        if (!h.racePlayerWinner() && !skip()) {
            h.setTextId(raceSlot, -1, nullptr);
            h.raceReset();
            h.missionFail();
            return false;
        }
        h.setTextId(raceSlot, -1, nullptr);
        h.raceReset();
        unsetAction(s, 0, actionRace);
        h.unlockWantedLevel();
        h.restoreWantedLevel();
        return true;
    case 106: // DestroyCar 0x00339f54
        h.vehicleExplode(find(1));
        return true;
    case 107: // KillNPC 0x00339f42
        h.setHealth(find(1), 0);
        return true;
    case 108: // WaitForLock 0x00339ee6
        if (!s.source) s.source = find(1);
        if (h.lockTarget() == s.source || skip() || h.isDead(s.source)) {
            h.showHighlight(s.source, -1);
            h.displayOnMinimap(s.source, false, true);
            unsetAction(s, s.source, actionHighlight);
            unsetAction(s, s.source, actionMinimap);
            return true;
        }
        h.showHighlight(s.source, 0);
        h.displayOnMinimap(s.source, true, true);
        setAction(s, s.source, actionHighlight);
        setAction(s, s.source, actionMinimap);
        return false;
    case 109: // context 0 0x00339e76
    case 110: { // context 1 0x00339e06
        h.soundStop(h.playerAmbientSound(), -1, 1000);
        s.context = command.opcode == 109 ? 0 : 1;
        h.playerSwitchContext(s.context, true);
        playSound(h.playerAmbientSound(), true, 1000);
        return true;
    }
    case 111: // HudHighlight 0x00339de8
        if (h.tutorialsEnabled()) h.hudBlink(command.number(1));
        return true;
    case 112: // blocking ShowTutorial 0x00339dbc
        if (h.tutorialsEnabled()) {
            h.setTutorialIds(command.number(2), command.number(1));
            h.pushBlockingTutorial();
        }
        return true;
    case 113: // record chapter end 0x00339dac
        h.recordEndChapter();
        return true;
    case 114: // SetPhotoTarget 0x00339d68
        if (!s.source) s.source = findObject(command.text(1));
        require(s.source, command);
        h.showHighlight(s.source, 0);
        h.displayOnMinimap(s.source, true, true);
        setAction(s, s.source, actionHighlight);
        setAction(s, s.source, actionMinimap);
        h.playerAddPhotoTarget(s.source);
        return true;
    case 115: // FlagAsInRace 0x00339d4a
        s.source = find(1);
        h.setVehicleFlags(s.source, h.vehicleFlags(s.source) | 0x10000000u);
        return true;
    case 116: // WaitIfNotPhotographed 0x00339d0c
        if (!s.source) {
            s.source = find(1);
            s.unknown40 = skip() ? -1 : command.number(2);
        }
        s.unknown40 -= elapsed;
        if (s.unknown40 <= 0 || h.isPhotographed(s.source) || skip()) s.unknown40 = -1;
        return s.unknown40 == -1;
    case 117: // PhotographQuickly 0x0033b40a
        s.source = findObject(command.text(1));
        h.missionRegisterCondition({RetailScriptCondition::Kind::photographQuickly, s.source, command.number(2)});
        return true;
    case 4: // startup marker: default branch 0x00339cda
    case 9: // DebugScript: default branch 0x00339cda
    default:
        return true;
    }
}

// ---------------------------------------------------------------------------------------------
// ScriptManager::resetGame 0x0033ed95 / ScriptManager::loadGame 0x0033ef25 (OG-171)

namespace {
// SaveGame::LoadAndApply's callees as reached from loadGame: ScriptManager::getInstance()->
// resetGame(true, -1), findScript and Script::setState go to this ScriptManager; every other
// callee is the world's.
class ScriptManagerSaveTarget final : public RetailSaveTarget {
public:
    ScriptManagerSaveTarget(RetailScriptGameManager& manager, RetailScriptGameWorld& world, int32_t& unknown92)
        : manager(manager), world(world), unknown92(unknown92), save(world.saveWorld()) {}
    bool gameLoaded() override { return save.gameLoaded(); }
    void resetGame() override { retailScriptManagerResetGame(manager, world, unknown92, true, -1); }
    void lockAllWeapons() override { save.lockAllWeapons(); }
    bool findScript(int32_t id) override { return manager.findScript(id); }
    void completeScript(int32_t id, int32_t context) override { manager.completeScript(id, context); }
    void setCash(int32_t cash) override { save.setCash(cash); }
    void restoreWeapon(int32_t id, int32_t context, int32_t clip, int32_t clipSize, bool unlock) override
    {
        save.restoreWeapon(id, context, clip, clipSize, unlock);
    }
    void setAmmo(int32_t type, int32_t count, int32_t context) override { save.setAmmo(type, count, context); }
    void respawnAt(const SavePosition& position) override { save.respawnAt(position); }
    void setFlag(RetailSaveFlag flag, bool value) override { save.setFlag(flag, value); }
    int32_t statCount() override { return save.statCount(); }
    void setStat(int32_t id, int32_t value) override { save.setStat(id, value); }
    void completeAchievement(int32_t id) override { save.completeAchievement(id); }
    void switchContext(int32_t context) override { save.switchContext(context); }
    void limitToWeapon(int32_t id) override { save.limitToWeapon(id); }
    void setPlayerFlag383() override { save.setPlayerFlag383(); }
    void setActiveContextArmor(int32_t value) override { save.setActiveContextArmor(value); }
    bool hasNewCompletedAchievements() override { return save.hasNewCompletedAchievements(); }
    void popCompletedAchievement() override { save.popCompletedAchievement(); }

private:
    RetailScriptGameManager& manager;
    RetailScriptGameWorld& world;
    int32_t& unknown92;
    RetailSaveTarget& save;
};
} // namespace

void retailScriptManagerResetGame(RetailScriptGameManager& manager, RetailScriptGameWorld& world,
                                  int32_t& unknown92, bool skipAutomaticScripts, int32_t scriptId)
{
    manager.missionIdle();
    // GOM list 0: category 6 leaves the minimap and hides its scene node; category 13 (Shop) locks.
    for (auto object = world.firstGameObject(); object; object = world.nextGameObject(object)) {
        const int32_t category = world.objectCategory(object);
        if (category == 6) {
            world.displayOnMinimap(object, false, true);
            world.setSceneNodeVisible(object, false);
        } else if (category == 13) {
            world.shopLock(object);
        }
    }
    world.setPlayerHealth(world.playerMaxHealth());
    world.setPlayerCash(0);
    world.playerSwitchWeapon(true);
    world.setPlayerActiveContextArmor(0);
    manager.setWantedLevel(0);
    manager.processWantedLevel();
    world.setFlag(RetailSaveFlag::wantedTutorial, false);
    world.lockAllWeapons();
    world.setFlag(RetailSaveFlag::deathCutscene, false);
    world.setFlag(RetailSaveFlag::bustedCutscene, false);
    world.setFlag(RetailSaveFlag::failedMissionCutscene, false);
    world.resetNumMissionStat();
    world.setFlag(RetailSaveFlag::callContactTutorial, false);
    world.setFlag(RetailSaveFlag::cameraTutorial, false);
    world.setFlag(RetailSaveFlag::sniperTutorial, false);
    unknown92 = 0;
    unknown92 = manager.resetScripts(skipAutomaticScripts, scriptId);
}

void retailScriptManagerLoadGame(RetailScriptGameManager& manager, RetailScriptGameWorld& world,
                                 int32_t& unknown92, bool reset)
{
    world.playerSetAnimation("move_idle", 1, false, false, false);
    // SaveGame game: SaveGame::SaveGame 0x00343ff1 / ~SaveGame 0x00343fd1 only construct and
    // destroy the Persistence base (no stream is set until LoadAndApply opens the file).
    if (reset) {
        retailScriptManagerResetGame(manager, world, unknown92, false, -1);
        return;
    }
    ScriptManagerSaveTarget target(manager, world, unknown92);
    if (!world.loadAndApplySave(target)) retailScriptManagerResetGame(manager, world, unknown92, false, -1);
}
