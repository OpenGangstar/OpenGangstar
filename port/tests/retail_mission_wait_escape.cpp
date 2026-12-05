// OG-293: WaitEscape (Script opcode 101, Script::executeCommand 0x33a0a2) through the production
// RetailMissionScriptHost adapter (retail_mission.cpp) over RetailTravelHooks::playbackObject /
// playbackShowHighlight / playbackDisplayOnMinimap, the native playback's NPCs, vehicles and Markers.
//
// The expected rows are retail_mission_wait_escape_original.inc, written by
// port/build/reviews/OG-293/og293_oracle.py from the ORIGINAL ARM Script::executeCommand (opcode 101 and
// its out-of-line stubs) with the original LevelObject::isEnabled 0x31683d: each scenario's
// LevelObject::showHighlight 0x316d09 and ScriptManager::displayOnMinimap 0x33e975 calls in order, then
// "= wait" or "= done". The same world facts feed the adapter here. Then the explicit-throw boundaries:
// an object the playback does not hold, and each unset hook, stay "unbound host" naming the callee.
#include "retail_mission.h"
#include "retail_script_vm.h"

#include <array>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
struct Row {
    const char* section;
    const char* line;
};
const Row originalRows[] = {
#include "retail_mission_wait_escape_original.inc"
};

void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

std::vector<uint8_t> word(int32_t value)
{
    const auto bits = static_cast<uint32_t>(value);
    return {static_cast<uint8_t>(bits >> 24), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
            static_cast<uint8_t>(bits)};
}

// The WaitEscape record payload: the target name, then the minimum distance (cm).
std::vector<uint8_t> waitEscape(const std::string& target, int32_t minimum)
{
    auto bytes = word(static_cast<int32_t>(target.size()));
    bytes.insert(bytes.end(), target.begin(), target.end());
    const auto distance = word(minimum);
    bytes.insert(bytes.end(), distance.begin(), distance.end());
    return bytes;
}

constexpr int32_t npc = 5, vehicle = 3, marker = 0;

// The world one oracle scenario sets up (og293_oracle.py `scenario`).
struct Object {
    std::string name;
    int32_t category;
    std::array<float, 3> position{};
    uint32_t flags = 1;              // LevelObject +4
    uint32_t movement = 0;           // Character +0xec
    std::string vehicle;             // getVehicle
    bool dead = false;               // vt+0x54
    std::optional<bool> node;        // +0x14: nullopt is NULL, else its isVisible
};
struct World {
    std::vector<Object> objects;
    std::string target;
    int32_t minimum = 0;
    std::string playerVehicle;       // empty: on foot at the origin
    bool skipped = false;
};

std::vector<std::string> run(const World& world)
{
    RetailScriptObjectIndex index;
    index.category.fill(-1);
    for (size_t i = 0; i < world.objects.size(); ++i) {
        RetailScriptObjectRecord record;
        record.metatype = static_cast<int32_t>(i);
        record.tag = world.objects[i].category == marker ? 10 : world.objects[i].category;
        record.flags = world.objects[i].flags;
        record.position = world.objects[i].position;
        index.category[i] = world.objects[i].category;
        index.objects.emplace(world.objects[i].name, record);
    }
    const auto find = [&](std::string_view name) -> const Object* {
        for (const auto& object : world.objects)
            if (object.name == name) return &object;
        return nullptr;
    };
    std::vector<std::string> rows;
    RetailTravelHooks travel;
    travel.objects = &index;
    travel.occupiedVehicle = [&]() -> std::string_view { return world.playerVehicle; };
    travel.objectPosition = [&](std::string_view name) -> std::optional<std::array<float, 3>> {
        if (name == "Player") {
            if (world.playerVehicle.empty()) return std::array<float, 3>{0, 0, 0};
            return std::nullopt;
        }
        if (const auto* object = find(name)) return object->position;
        return std::nullopt;
    };
    travel.playbackObject = [&](std::string_view name) -> std::optional<RetailPlaybackObject> {
        const auto* object = find(name);
        if (!object) return std::nullopt;
        RetailPlaybackObject held;
        held.enabled = (object->flags & 1u) != 0;
        if (object->category == npc) {
            held.inVehicle = (object->movement & 0x400u) != 0;
            held.vehicle = object->vehicle;
        }
        if (object->category == npc || object->category == vehicle) held.dead = object->dead;
        held.highlightVisible = object->node.value_or(false);
        return held;
    };
    travel.playbackShowHighlight = [&](std::string_view name, int32_t icon) {
        rows.push_back("showHighlight " + std::string(name) + " " + std::to_string(icon));
    };
    travel.playbackDisplayOnMinimap = [&](std::string_view name, bool visible) {
        rows.push_back("displayOnMinimap " + std::string(name) + " " + (visible ? "1" : "0"));
    };
    RetailMissionHooks mission;
    // A cinematic (state 2) without a mission, so ScriptManager::skipCutscene skips blocking commands.
    mission.cinematicPhase = [] { return RetailCinematicPhase::mission; };
    mission.missionState = [] { return 0; };
    RetailScriptExecution scripts({{{101, waitEscape(world.target, world.minimum)}}});
    scripts.unlock(0, 0, 0);
    scripts.execute(0, 16, 0, [](const CityScriptCommand&, int32_t) { return false; }, [] {}, [] {}, world.skipped,
                    &travel, {}, world.skipped ? &mission : nullptr);
    // The one-command program ends (Script::finalize locks it) exactly when WaitEscape is done.
    rows.push_back(scripts.state(0) == RetailScriptState::locked ? "= done" : "= wait");
    return rows;
}

std::vector<std::string> expected(const std::string& section)
{
    std::vector<std::string> rows;
    for (const auto& row : originalRows)
        if (section == row.section) rows.emplace_back(row.line);
    require(!rows.empty(), "No original rows for " + section);
    return rows;
}

void compare(const std::string& section, const World& world)
{
    const auto got = run(world);
    const auto want = expected(section);
    std::string text;
    for (const auto& row : got) text += "\n  " + row;
    require(got == want, "WaitEscape '" + section + "' differs from the original:" + text);
}

// The oracle's scenarios, in its order.
size_t verifyOriginal()
{
    size_t sections = 0;
    const auto check = [&](const std::string& section, const World& world) {
        compare(section, world);
        ++sections;
    };
    const std::pair<std::optional<bool>, const char*> nodes[] = {{std::nullopt, "NULL"}, {false, "hidden"}, {true, "visible"}};
    for (const auto& [node, label] : nodes)
        for (const float x : {3000.f, 4000.f}) {
            Object loco{"Loco_00", npc, {x, 0, 0}};
            loco.node = node;
            check(std::string("npc node=") + label + " x=" + std::to_string(static_cast<int>(x)), {{loco}, "Loco_00", 4000});
        }
    {
        Object loco{"Loco_00", npc, {10, 0, 0}};
        loco.dead = true;
        check("npc dead", {{loco}, "Loco_00", 4000});
    }
    const auto driver = [] {
        Object loco{"Loco_00", npc};
        loco.movement = 0x400;
        loco.vehicle = "aCooper_00";
        return loco;
    };
    for (const float x : {19999.f, 20000.f})
        check("driver x=" + std::to_string(static_cast<int>(x)), {{driver(), {"aCooper_00", vehicle, {x, 0, 0}}}, "Loco_00", 20000});
    {
        Object car{"aCooper_00", vehicle, {5, 0, 0}};
        car.dead = true;
        check("driver car dead", {{driver(), car}, "Loco_00", 20000});
        car.dead = false;
        car.flags = 0;
        check("driver car disabled", {{driver(), car}, "Loco_00", 20000});
    }
    {
        Object loco{"Loco_00", npc};
        loco.flags = 0;
        loco.vehicle = "aCooper_00";
        check("npc disabled", {{loco, {"aCooper_00", vehicle, {5, 0, 0}}}, "Loco_00", 20000});
    }
    for (const uint32_t flags : {1u, 0u})
        for (const float x : {14999.f, 15000.f}) {
            Object mark{"Marker_C2M7T03", marker, {x, 0, 0}};
            mark.flags = flags;
            check("marker flags=" + std::to_string(flags) + " x=" + std::to_string(static_cast<int>(x)),
                  {{mark}, "Marker_C2M7T03", 15000});
        }
    for (const float x : {3999.f, 4000.f}) {
        Object loco{"Loco_00", npc};
        loco.node = true;
        check("player car x=" + std::to_string(static_cast<int>(x)),
              {{loco, {"aPimpCarF_00", vehicle, {x, 0, 0}}}, "Loco_00", 4000, "aPimpCarF_00"});
    }
    {
        Object loco{"Loco_00", npc, {10, 0, 0}};
        loco.node = true;
        World world{{loco}, "Loco_00", 4000};
        world.skipped = true;
        check("npc skipped", world);
    }
    size_t originalSections = 0;
    for (size_t i = 0; i < std::size(originalRows); ++i)
        if (i == 0 || std::string(originalRows[i].section) != originalRows[i - 1].section) ++originalSections;
    require(sections == originalSections, "Not every original WaitEscape scenario was replayed.");
    return sections;
}

std::string failure(const std::function<void()>& body)
{
    try {
        body();
    } catch (const RetailScriptError& error) {
        return error.what();
    }
    return {};
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// Each callee without its hook stays an explicit "unbound host" naming the original callee.
void verifyUnbound()
{
    RetailScriptObjectIndex index;
    index.category.fill(-1);
    RetailScriptObjectRecord record;
    record.tag = npc;
    record.metatype = 0;
    index.category[0] = npc;
    index.objects.emplace("Loco_00", record);
    record.tag = vehicle;
    record.metatype = 1;
    index.category[1] = vehicle;
    index.objects.emplace("aCooper_00", record);
    const auto attempt = [&](RetailTravelHooks& travel) {
        travel.objects = &index;
        travel.occupiedVehicle = []() -> std::string_view { return {}; };
        travel.objectPosition = [](std::string_view) -> std::optional<std::array<float, 3>> {
            return std::array<float, 3>{0, 0, 0};
        };
        RetailScriptExecution scripts({{{101, waitEscape("Loco_00", 4000)}}});
        scripts.unlock(0, 0, 0);
        return failure([&] {
            scripts.execute(0, 16, 0, [](const CityScriptCommand&, int32_t) { return false; }, [] {}, [] {}, false, &travel);
        });
    };
    const auto foot = [](std::string_view name) -> std::optional<RetailPlaybackObject> {
        if (name != "Loco_00") return std::nullopt;
        RetailPlaybackObject held;
        held.enabled = true;
        held.inVehicle = false;
        held.dead = false;
        return held;
    };
    {
        RetailTravelHooks travel; // no playback object: the NPC is not held
        const auto message = attempt(travel);
        require(contains(message, "unbound host: LevelObject::isEnabled 0x0031683d") && contains(message, "opcode 101"),
                "WaitEscape on an object the playback does not hold was not unbound: " + message);
    }
    {
        RetailTravelHooks travel;
        travel.playbackObject = foot;
        const auto message = attempt(travel);
        require(contains(message, "unbound host: LevelObject::showHighlight 0x00316d09 (playbackShowHighlight)"),
                "WaitEscape's showHighlight(0) without its hook was not unbound: " + message);
    }
    {
        RetailTravelHooks travel;
        travel.playbackObject = foot;
        travel.playbackShowHighlight = [](std::string_view, int32_t) {};
        const auto message = attempt(travel);
        require(contains(message, "unbound host: ScriptManager::displayOnMinimap 0x0033e975 (playbackDisplayOnMinimap)"),
                "WaitEscape's displayOnMinimap without its hook was not unbound: " + message);
    }
    {
        // The driver's car without a native isDead answer.
        RetailTravelHooks travel;
        travel.playbackObject = [](std::string_view name) -> std::optional<RetailPlaybackObject> {
            RetailPlaybackObject held;
            held.enabled = true;
            if (name == "Loco_00") {
                held.inVehicle = true;
                held.vehicle = "aCooper_00";
            }
            return held;
        };
        travel.playbackShowHighlight = [](std::string_view, int32_t) {};
        travel.playbackDisplayOnMinimap = [](std::string_view, bool) {};
        const auto message = attempt(travel);
        require(contains(message, "unbound host: LevelObject::isDead 0x002f74f5"),
                "WaitEscape's isDead without a native answer was not unbound: " + message);
    }
    {
        // A Character the playback holds but whose vehicle it cannot answer (not a Character).
        RetailTravelHooks travel;
        travel.playbackObject = [](std::string_view) -> std::optional<RetailPlaybackObject> {
            RetailPlaybackObject held;
            held.enabled = false;
            return held;
        };
        const auto message = attempt(travel);
        require(contains(message, "unbound host: Character::getVehicle 0x002f1459"),
                "A playback object without Character state answered getVehicle: " + message);
    }
}
} // namespace

int main()
{
    try {
        const auto sections = verifyOriginal();
        verifyUnbound();
        std::cout << "retail_mission_wait_escape: " << sections << " original scenarios matched\n";
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_wait_escape: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
