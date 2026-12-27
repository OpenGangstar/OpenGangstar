// OG-293: WaitEscape (Script opcode 101, Script::executeCommand 0x33a0a2) as a world session runs it: the Script VM on the
// RetailScriptHostFacade over native NPCs, Vehicles and Markers (world_host_script_host_rig.h; OG-746: before, the hook
// host of the removed city game).
//
// The expected rows are retail_mission_wait_escape_original.inc, written by
// port/build/reviews/OG-293/og293_oracle.py from the ORIGINAL ARM Script::executeCommand (opcode 101 and
// its out-of-line stubs) with the original LevelObject::isEnabled 0x31683d: each scenario's
// LevelObject::showHighlight 0x316d09 and ScriptManager::displayOnMinimap 0x33e975 calls in order, then
// "= wait" or "= done". The other callees are LevelObject::isDead (vt+0x54, base 0x2f74f5), Character::getVehicle
// 0x2f1459 and PlayerTest::getVehicle 0x301231.
#include "world_host_script_host_rig.h"

#include <iostream>

namespace {
using namespace script_rig;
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

// Runs a program of one command for one frame. Script::finalize locks the script exactly when the command is done.
bool runCommand(ScriptHostRig& rig, uint32_t opcode, std::vector<uint8_t> payload, bool skipped = false)
{
    auto scripts = rig.run({{{opcode, std::move(payload)}}});
    if (skipped) scripts->vm().skipBlockingCommands(); // ScriptManager::skipCutscene 0x33d3f1
    scripts->vm().executeRunningScripts(16);
    return scripts->state(0) == RetailScriptState::locked;
}

std::vector<std::string> run(const World& world)
{
    ScriptHostRig rig;
    rig.placePlayer({0, 0, 0});
    std::map<std::string, RetailVehicle*> cars;
    for (const auto& object : world.objects) {
        if (object.category != vehicle) continue;
        auto& car = rig.vehicle(object.name, object.position, object.flags);
        if (object.dead) car.setHealth(0);
        require(car.isDead() == object.dead, object.name + ": Vehicle vt+0x54");
        if (object.node) rig.giveHighlight(car, *object.node);
        cars[object.name] = &car;
    }
    for (const auto& object : world.objects) {
        if (object.category == marker) rig.marker(object.name, object.position, object.flags);
        if (object.category != npc) continue;
        auto& person = rig.npc(object.name, object.position, object.flags);
        if (object.dead) person.movementState().movementFlags |= 0x4000u;
        require(person.isDead() == object.dead, object.name + ": Character vt+0x54");
        if (object.node) rig.giveHighlight(person, *object.node);
        if (!object.vehicle.empty()) rig.seat(person, *cars.at(object.vehicle), (object.movement & 0x400u) != 0);
    }
    if (!world.playerVehicle.empty()) rig.seatPlayer(cars.at(world.playerVehicle));
    rig.log.take();
    const bool done = runCommand(rig, 101, scriptPayload(world.target, world.minimum), world.skipped);
    auto rows = rig.log.take();
    rows.push_back(done ? "= done" : "= wait");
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

// A name that no object has: the original dereferences the NULL of ScriptManager::findObject; the VM stops with the opcode.
void verifyMissing()
{
    ScriptHostRig rig;
    try {
        runCommand(rig, 101, scriptPayload("Loco_00", 4000));
    } catch (const RetailScriptError& error) {
        require(std::string(error.what()).find("101") != std::string::npos,
                std::string("WaitEscape without its target: ") + error.what());
        return;
    }
    throw std::runtime_error("WaitEscape without its target did not stop.");
}

// The states of PlayerTest::getVehicle 0x301231: +0xf0 0x400 and +0xbc stay set, and only its own tests decide.
void setPlayer(ScriptHostRig& rig, RetailVehicle* car, bool cinematic, bool visible178, bool skipped)
{
    rig.seatPlayer(car);
    rig.ScriptRigBase::player->carState().vehicleVisibleInCinematic = visible178;
    rig.manager.state = cinematic ? 2 : 0;
    rig.playerHost.blockingCommandsSkipped = [skipped] { return skipped; };
}

// OG-635: the executeCommand vt+0xbc sites whose receiver is the Player: only getVehicle's own tests decide which position
// the command measures from. WaitEscape 101 (0x33a136) and WaitCheckpoint 64 (0x33bec8, and 0x33c070 for a metatype-34
// checkpoint: on foot it completes, in a car it does not; 0x33ca32 for metatype 23: the reverse).
void verifyPlayerGetVehicle()
{
    struct Case {
        const char* name;
        bool cinematic, visible178, skipped, seated;
        bool vehicle; // getVehicle non-NULL
    };
    const Case cases[] = {
        {"outside a cinematic, +0x178 clear", false, false, false, true, true},
        {"a cinematic, +0x178 set", true, true, false, true, true},
        {"a cinematic, +0x178 clear", true, false, false, true, false},
        {"a cinematic, +0x178 clear, blocking commands skipped", true, false, true, true, true},
        {"on foot", false, true, false, false, false},
    };
    for (const auto& c : cases) {
        const std::string name = std::string("OG-635 ") + c.name + ": ";
        // The command at the origin; the car stands there and the Player elsewhere, or the reverse.
        const auto done = [&](int32_t opcode, const std::vector<uint8_t>& payload, bool carAtTarget) {
            ScriptHostRig rig;
            auto& car = rig.vehicle("aCooper_00", {carAtTarget ? 0.f : 90000.f, 0, 0});
            rig.placePlayer({carAtTarget ? 90000.f : 0.f, 0, 0});
            rig.marker("Marker");
            rig.checkpoint("Gate23", {0, 0, 0}, 150, false, 23);
            rig.checkpoint("Gate34", {0, 0, 0}, 150, false, 34);
            auto scripts = rig.run({{{static_cast<uint32_t>(opcode), payload}}});
            setPlayer(rig, c.seated ? &car : nullptr, c.cinematic, c.visible178, c.skipped);
            scripts->vm().executeRunningScripts(16);
            return scripts->state(0) == RetailScriptState::locked;
        };
        // WaitEscape ends when the measured position is at least 4000 cm away from the Marker.
        const auto escape = scriptPayload("Marker", 4000);
        require(done(101, escape, true) == !c.vehicle, name + "WaitEscape with the car at the target");
        require(done(101, escape, false) == c.vehicle, name + "WaitEscape with the Player at the target");
        // WaitCheckpoint: the measured position inside the radius, and the metatype's in-car requirement.
        require(done(64, scriptPayload("Gate23"), true) == c.vehicle, name + "WaitCheckpoint 23 with the car at the gate");
        require(!done(64, scriptPayload("Gate23"), false), name + "WaitCheckpoint 23 with the Player at the gate");
        require(!done(64, scriptPayload("Gate34"), true), name + "WaitCheckpoint 34 with the car at the gate");
        require(done(64, scriptPayload("Gate34"), false) == !c.vehicle,
                name + "WaitCheckpoint 34 with the Player at the gate");
    }
}

// OG-646: MoveTo (24, 0x33b270..0x33b318 and 0x33baf6..0x33bb50) of the Player. Both positions are always read
// (LevelObject::GetPosition 0x31684d); within 10 cm (x and y) a Player who is not seated (+0xf0 0x400 with getVehicle,
// 0x33baf6) gets Character::setTurnDirection 0x2f2119(-GetFront(target) 0x31782d) and Character::startTurn 0x2f1781(8.0f),
// every other one ScriptManager::moveObject 0x33f0f9.
void verifyPlayerMoveTo()
{
    struct Case {
        const char* name;
        bool seated, hidden; // hidden: a cinematic with +0x178 clear, getVehicle NULL
        float distance;
        bool turns;
    };
    const Case cases[] = {
        {"on foot, far", false, false, 5000.f, false},
        {"on foot, 10 cm", false, false, 10.f, true},
        {"on foot, 10.1 cm", false, false, 10.1f, false},
        {"seated, far", true, false, 5000.f, false},
        {"seated, 0 cm", true, false, 0.f, false},
        {"seated with getVehicle NULL, 0 cm", true, true, 0.f, true},
    };
    for (const auto& c : cases) {
        ScriptHostRig rig;
        rig.k37->recordMoves = true;
        auto& target = rig.marker("Marker", {100, 200, 900}); // the height is not in the distance
        // A quarter turn about z: GetFront = (1, 0, 0) or (-1, 0, 0), whose negation the direction must be.
        target.setRotation(std::array<float, 4>{0, 0, 0.70710678f, 0.70710678f});
        auto& car = rig.vehicle("aCooper_00", {100 + c.distance, 200, 0});
        rig.placePlayer({100 + c.distance, 200, 0});
        auto scripts = rig.run({{{24, scriptPayload("Marker", "Player")}}});
        setPlayer(rig, c.seated ? &car : nullptr, c.hidden, !c.hidden, false);
        rig.log.take();
        scripts->vm().executeRunningScripts(16);
        require(scripts->state(0) == RetailScriptState::locked, "OG-646: MoveTo did not complete.");
        const auto rows = rig.log.take();
        const std::string name = std::string("OG-646 MoveTo(Player) ") + c.name + ": ";
        std::string all;
        for (const auto& row : rows) all += row + " | ";
        if (!c.turns) {
            require(rows == std::vector<std::string>{"moveObject Player Marker"}, name + all);
            continue;
        }
        require(rows.size() == 3 && rows[0] == "front Marker" && rows[1].rfind("direction Player ", 0) == 0 &&
                    rows[2] == "turn Player 8", name + all);
        const auto front = rig.host.front(objectHandle(target));
        require(std::abs(std::abs(front.x) - 1.f) < 1e-5f, name + "the Marker's front");
        require(rows[1] == "direction Player " + shortNumber(-front.x) + " " + shortNumber(-front.y) + " " +
                               shortNumber(-front.z), name + all);
    }
}
} // namespace

int main()
{
    try {
        const auto sections = verifyOriginal();
        verifyMissing();
        verifyPlayerGetVehicle();
        verifyPlayerMoveTo();
        std::cout << "retail_mission_wait_escape: " << sections << " original scenarios matched\n";
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_wait_escape: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
