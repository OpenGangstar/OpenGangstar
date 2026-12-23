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
#include "retail_player.h"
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

// OG-635: PlayerTest::getVehicle 0x301231 reads only the two ScriptManager states; no other callee is reached.
class GetVehicleHost final : public RetailPlayerHost {
public:
    bool cinematic = false, skipped = false;
    bool isInCinematic() override { return cinematic; }
    bool areBlockingCommandsSkipped() override { return skipped; }
    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord) override { unreached("vehicleFields"); }
    void playerDrives(RetailPlayerObjectWord) override { unreached("playerDrives"); }
    void lockControls() override { unreached("lockControls"); }
    void unlockControls() override { unreached("unlockControls"); }
    void enterCar(bool) override { unreached("enterCar"); }
    void exitCar(bool) override { unreached("exitCar"); }
    void switchHudWeapon() override { unreached("switchHudWeapon"); }
    void cameraFollowPlayer() override { unreached("cameraFollowPlayer"); }
    void cameraGoBehind(RetailPlayerObjectWord) override { unreached("cameraGoBehind"); }
    void cameraGoToSide(bool) override { unreached("cameraGoToSide"); }
    void setTouchScreenInputs(bool) override { unreached("setTouchScreenInputs"); }
    void raisePlayerEvent(int32_t) override { unreached("raisePlayerEvent"); }
    void playSound(int32_t, bool) override { unreached("playSound"); }
    void stopSound(int32_t) override { unreached("stopSound"); }
    void setDoorVehicle(RetailPlayerObjectWord) override { unreached("setDoorVehicle"); }
    bool switchCombatAnimation() override { unreached("switchCombatAnimation"); }
    bool isCurrentAnimation(int32_t) override { unreached("isCurrentAnimation"); }
    int32_t specificAnimation(int32_t) override { unreached("specificAnimation"); }
    void setAnimation(RetailPlayerObjectWord, int32_t, float, bool, bool, bool) override { unreached("setAnimation"); }
    void setAnim(int32_t, bool, bool, bool, float) override { unreached("setAnim"); }
    void removeCollisions() override { unreached("removeCollisions"); }
    void resetCollisions() override { unreached("resetCollisions"); }
    void positionInVehicle(bool) override { unreached("positionInVehicle"); }
    void moveToDoor(RetailPlayerObjectWord, RetailPlayerDoor) override { unreached("moveToDoor"); }
    void syncBodyToPosition() override { unreached("syncBodyToPosition"); }
    void faceAwayFromVehicleRight(RetailPlayerObjectWord) override { unreached("faceAwayFromVehicleRight"); }
    void alignRotationToSceneUp() override { unreached("alignRotationToSceneUp"); }
    void rotateSceneToVehicle(RetailPlayerObjectWord) override { unreached("rotateSceneToVehicle"); }
    void copyVehiclePhysicInfo(RetailPlayerObjectWord) override { unreached("copyVehiclePhysicInfo"); }
    void setTarget(bool) override { unreached("setTarget"); }
    int32_t ambientSound() override { unreached("ambientSound"); }
    void showWeapon(bool) override { unreached("showWeapon"); }
    bool weaponUsableFromVehicle() override { unreached("weaponUsableFromVehicle"); }
    void hideMesh() override { unreached("hideMesh"); }
    void showMesh() override { unreached("showMesh"); }
    void justStoleCar(RetailPlayerObjectWord) override { unreached("justStoleCar"); }
    void setVehicle(RetailPlayerObjectWord) override { unreached("setVehicle"); }
    uint32_t lrand48() override { unreached("lrand48"); }
    int32_t metatype(RetailPlayerObjectWord) override { unreached("metatype"); }
    void immobilize(RetailPlayerObjectWord) override { unreached("immobilize"); }
    void mobilize(RetailPlayerObjectWord) override { unreached("mobilize"); }
    void openDoor(RetailPlayerObjectWord, bool) override { unreached("openDoor"); }
    void openDoorFromInside(RetailPlayerObjectWord, bool) override { unreached("openDoorFromInside"); }
    void closeDoor(RetailPlayerObjectWord, bool) override { unreached("closeDoor"); }
    RetailPlayerDoor nearestDoor(RetailPlayerObjectWord) override { unreached("nearestDoor"); }
    void setDriverToPlayer(RetailPlayerObjectWord) override { unreached("setDriverToPlayer"); }
    void vehicleStartDriving(RetailPlayerObjectWord) override { unreached("vehicleStartDriving"); }
    void vehicleStopDriving(RetailPlayerObjectWord) override { unreached("vehicleStopDriving"); }
    float vehicleSpeed(RetailPlayerObjectWord) override { unreached("vehicleSpeed"); }
    void vehicleStop(RetailPlayerObjectWord) override { unreached("vehicleStop"); }
    void clearDoorVehicle() override { unreached("clearDoorVehicle"); }
    void storeFacingFromFront() override { unreached("storeFacingFromFront"); }
    void setCameraOffset(const std::array<float, 3>&) override { unreached("setCameraOffset"); }
    void hudWalking() override { unreached("hudWalking"); }
    void setSceneRotation(const std::array<float, 4>&) override { unreached("setSceneRotation"); }
    void setPosition(const std::array<float, 3>&) override { unreached("setPosition"); }
    std::array<float, 3> position() override { unreached("position"); }
    void initPhysicAttributes(uint16_t, uint16_t, const std::array<float, 3>&) override { unreached("initPhysicAttributes"); }

private:
    [[noreturn]] static void unreached(const char* callee)
    {
        throw std::logic_error(std::string("OG-635: getVehicle reached RetailPlayerHost::") + callee);
    }
};

std::vector<uint8_t> text(const std::string& value)
{
    auto bytes = word(static_cast<int32_t>(value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
    return bytes;
}

// OG-635: the executeCommand vt+0xbc sites whose receiver is the Player, through the production adapter with the native
// PlayerTest bound: +0xf0 0x400 and +0xc0 stay set in every case, and only getVehicle's own tests decide which position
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
        RetailPlayer player;
        GetVehicleHost host;
        host.cinematic = c.cinematic;
        host.skipped = c.skipped;
        player.vehicleVisibleInCinematic = c.visible178;
        if (c.seated) {
            player.vehicle = RetailPlayerObjectWord(1);
            player.flags240 |= RetailPlayer::inVehicleFlag;
        }

        RetailScriptObjectIndex index;
        index.category.fill(-1);
        index.category[0] = marker;
        index.category[23] = index.category[34] = 6;
        RetailScriptObjectRecord record;
        record.tag = 10;
        record.metatype = 0;
        index.objects.emplace("Marker", record);
        for (const int32_t metatype : {23, 34}) {
            RetailScriptObjectRecord gate;
            gate.tag = 6;
            gate.metatype = metatype;
            gate.checkpoint = RetailScriptCheckpointFields{150, -1, -1, false};
            index.objects.emplace("Gate" + std::to_string(metatype), gate);
        }
        // The command at the origin; the car stands there and the Player elsewhere, or the reverse.
        const auto done = [&](int32_t opcode, std::vector<uint8_t> payload, bool carAtTarget) {
            RetailTravelHooks travel;
            RetailPlayerScriptState state;
            RetailMissionTextState missionText;
            player.script = &state;
            travel.objects = &index;
            travel.missionText = &missionText;
            travel.player = &state;
            travel.playerCar = &player;
            travel.playerCarHost = &host;
            travel.occupiedVehicle = [&]() -> std::string_view { return c.seated ? "aCooper_00" : ""; };
            travel.objectPosition = [&](std::string_view object) -> std::optional<std::array<float, 3>> {
                if (object != "Player" && object != "aCooper_00") return std::nullopt;
                return std::array<float, 3>{(object == "aCooper_00") == carAtTarget ? 0.f : 100000.f, 0, 0};
            };
            travel.playbackObject = [](std::string_view object) -> std::optional<RetailPlaybackObject> {
                if (object != "Marker") return std::nullopt;
                RetailPlaybackObject held;
                held.enabled = true;
                held.highlightVisible = true;
                return held;
            };
            travel.playbackShowHighlight = [](std::string_view, int32_t) {};
            travel.playbackDisplayOnMinimap = [](std::string_view, bool) {};
            travel.setActive = [](std::string_view, bool) {};
            travel.stopObject = [](std::string_view) {};
            // The metatype's refusal (0x3023 / 0x3024) is a Mission::message, whose cue is 224.
            const std::function<void(const CityAudioCue&)> playAudio = [](const CityAudioCue&) {};
            RetailMissionHooks mission;
            mission.wantedLevel = [] { return 0; };
            RetailScriptExecution scripts({{{static_cast<uint32_t>(opcode), std::move(payload)}}});
            scripts.unlock(0, 0, 0);
            scripts.execute(0, 16, 0, [](const CityScriptCommand&, int32_t) { return false; }, [] {}, [] {}, false,
                            &travel, playAudio, &mission);
            player.script = nullptr;
            return scripts.state(0) == RetailScriptState::locked;
        };
        // WaitEscape ends when the measured position is at least 4000 cm away from the Marker.
        require(done(101, waitEscape("Marker", 4000), true) == !c.vehicle, name + "WaitEscape with the car at the target");
        require(done(101, waitEscape("Marker", 4000), false) == c.vehicle, name + "WaitEscape with the Player at the target");
        // WaitCheckpoint: the measured position inside the radius, and the metatype's in-car requirement.
        require(done(64, text("Gate23"), true) == c.vehicle, name + "WaitCheckpoint 23 with the car at the gate");
        require(!done(64, text("Gate23"), false), name + "WaitCheckpoint 23 with the Player at the gate");
        require(!done(64, text("Gate34"), true), name + "WaitCheckpoint 34 with the car at the gate");
        require(done(64, text("Gate34"), false) == !c.vehicle, name + "WaitCheckpoint 34 with the Player at the gate");
    }
}

// OG-646: MoveTo (24, 0x33b270..0x33b318 and 0x33baf6..0x33bb50) of the Player through the production adapter. Both
// positions are always read; within 10 cm (x and y) a Player who is not seated (+0xf0 0x400 with getVehicle, 0x33baf6)
// gets Character::setTurnDirection(-GetFront(target)) and Character::startTurn(8.0f), every other one
// ScriptManager::moveObject.
void verifyPlayerMoveTo()
{
    struct Case {
        const char* name;
        bool seated, hidden; // hidden: a cinematic with +0x178 clear, getVehicle NULL
        float distance;
        const char* calls;
    };
    const Case cases[] = {
        {"on foot, far", false, false, 5000.f, "move Marker"},
        {"on foot, 10 cm", false, false, 10.f, "front Marker direction 0.25 -1 -0.5 turn 8"},
        {"on foot, 10.1 cm", false, false, 10.1f, "move Marker"},
        {"seated, far", true, false, 5000.f, "move Marker"},
        {"seated, 0 cm", true, false, 0.f, "move Marker"},
        {"seated with getVehicle NULL, 0 cm", true, true, 0.f, "front Marker direction 0.25 -1 -0.5 turn 8"},
    };
    for (const auto& c : cases) {
        RetailPlayer player;
        GetVehicleHost host;
        host.cinematic = c.hidden;
        host.skipped = false;
        player.vehicleVisibleInCinematic = !c.hidden;
        if (c.seated) {
            player.vehicle = RetailPlayerObjectWord(1);
            player.flags240 |= RetailPlayer::inVehicleFlag;
        }
        RetailScriptObjectIndex index;
        index.category.fill(-1);
        index.category[0] = marker;
        RetailScriptObjectRecord record;
        record.tag = 10;
        record.metatype = 0;
        record.position = {100, 200, 900}; // the height is not in the distance
        index.objects.emplace("Marker", record);
        std::string calls;
        const auto run = [&](const std::function<void(RetailTravelHooks&)>& change) {
            calls.clear();
            RetailTravelHooks travel;
            travel.objects = &index;
            travel.playerCar = &player;
            travel.playerCarHost = &host;
            travel.occupiedVehicle = [&]() -> std::string_view { return c.seated ? "aCooper_00" : ""; };
            travel.objectPosition = [&](std::string_view object) -> std::optional<std::array<float, 3>> {
                if (object != "Player") return std::nullopt;
                return std::array<float, 3>{100 + c.distance, 200, 0};
            };
            travel.objectFront = [&](std::string_view object) -> std::optional<std::array<float, 3>> {
                calls += "front " + std::string(object) + " ";
                return std::array<float, 3>{-0.25f, 1, 0.5f};
            };
            const auto number = [](float value) {
                auto shown = std::to_string(value);
                shown.erase(shown.find_last_not_of('0') + 1);
                if (shown.back() == '.') shown.pop_back();
                return shown;
            };
            travel.playerSetTurnDirection = [&, number](const std::array<float, 3>& d) {
                calls += "direction " + number(d[0]) + " " + number(d[1]) + " " + number(d[2]) + " ";
            };
            travel.playerStartTurn = [&, number](float speed) { calls += "turn " + number(speed) + " "; };
            travel.movePlayer = [&](std::string_view object) { calls += "move " + std::string(object) + " "; };
            if (change) change(travel);
            auto payload = text("Marker");
            const auto actor = text("Player");
            payload.insert(payload.end(), actor.begin(), actor.end());
            RetailScriptExecution scripts({{{24, std::move(payload)}}});
            scripts.unlock(0, 0, 0);
            scripts.execute(0, 16, 0, [](const CityScriptCommand&, int32_t) { return false; }, [] {}, [] {}, false,
                            &travel, {}, nullptr);
            require(scripts.state(0) == RetailScriptState::locked, "OG-646: MoveTo did not complete.");
            if (!calls.empty()) calls.pop_back();
        };
        run({});
        require(calls == c.calls, std::string("OG-646 MoveTo(Player) ") + c.name + ": " + calls);
        // Each unset hook stays an explicit stop that names the original callee.
        const auto stops = [&](const std::function<void(RetailTravelHooks&)>& change, const char* callee) {
            try {
                run(change);
            } catch (const RetailScriptError& error) {
                require(std::string(error.what()).find(callee) != std::string::npos,
                        std::string("OG-646 MoveTo(Player) ") + c.name + ": " + error.what());
                return;
            }
            throw std::runtime_error(std::string("OG-646 MoveTo(Player) ") + c.name + ": no stop at " + callee);
        };
        stops([](RetailTravelHooks& t) { t.objectPosition = {}; }, "LevelObject::GetPosition 0x0031684d");
        if (std::string_view(c.calls).substr(0, 5) == "front") {
            stops([](RetailTravelHooks& t) { t.objectFront = {}; }, "LevelObject::GetFront 0x0031782d");
            stops([](RetailTravelHooks& t) { t.playerSetTurnDirection = {}; }, "Character::setTurnDirection 0x002f2119");
            stops([](RetailTravelHooks& t) { t.playerStartTurn = {}; }, "Character::startTurn 0x002f1781");
        } else {
            stops([](RetailTravelHooks& t) { t.movePlayer = {}; }, "ScriptManager::moveObject 0x0033f0f9");
        }
    }
}
} // namespace

int main()
{
    try {
        const auto sections = verifyOriginal();
        verifyUnbound();
        verifyPlayerGetVehicle();
        verifyPlayerMoveTo();
        std::cout << "retail_mission_wait_escape: " << sections << " original scenarios matched\n";
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_wait_escape: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
