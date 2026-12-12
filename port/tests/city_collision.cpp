#include "city_assets.h"
#include "city_particles.h"
#include "city_view.h"
#include "city_vehicle_fixture.h"
#include "filesystem.h"
#include "retail_animation.h"
#include "retail_events.h"
#include "retail_factions.h"
#include "retail_height.h"
#include "retail_hud.h"
#include "retail_material.h"
#include "retail_mission.h"
#include "retail_player.h"
#include "retail_wanted_test_host.h"
#include "retail_script_vm.h"
#include "retail_achievements.h"
#include "retail_minimap.h"
#include "retail_random48.h"
#include "retail_save.h"
#include "retail_scene.h"
#include "retail_sprite.h"
#include "retail_visibility.h"
#include "texture.h"
#include "world_host_ai.h" // OG-345: GameObjectManager::spawnNPC's metatype rolls

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>

namespace {
CityTerrain flatTerrain()
{
    CityTerrain terrain;
    terrain.ground = {
        {{{-2000, -2000, 0}, {2000, -2000, 0}, {2000, 2000, 0}}},
        {{{-2000, -2000, 0}, {2000, 2000, 0}, {-2000, 2000, 0}}}
    };
    return terrain;
}

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

// OG-264: the CHudManager +152 SpyGauge a condition list is bound to (StayBetween / ProtectCar reach it):
// RetailHudSpyGauge(140, 141, 143, 109, 177) over a sprite whose frame 140 has a 100-wide first module.
struct TestSpyGauge final : RetailSpyGaugeHud {
    RetailSprite sprite = [] {
        RetailSprite value;
        value.modules.push_back({0, 0, 0, 100, 16});
        value.parts.push_back({0, 0, 0, 0, 0});
        value.frames.resize(141);
        return value;
    }();
    RetailHudSpyGauge gauge{sprite, 140, 141, 143, 109, 177};
    void showSpyGauge(bool show) override { show ? gauge.show() : gauge.hide(); }
    void useSpyBGInSpyGauge() override { gauge.useSpyBG(); }
    void useDriveBadBGInSpyGauge() override { gauge.useDriveBadBG(); }
    void useDriveWellBGInSpyGauge() override { gauge.useDriveWellBG(); }
    void setSpyGaugePercentage(float value) override { gauge.setPercentage(value); }
    const RetailHudSpyGauge& spyGaugeComponent() const override { return gauge; }
};

// OG-149: the one Mission over a playback's condition list, bound as production binds it
// (CityRender::mission with CityMissionHost's RetailMissionConditionSlots and the frame tail's
// CityPlayback::presentMissionFailure; OG-264: the list reaches a CHudManager spy gauge). Callees outside
// the conditions change nothing here.
class PlaybackMission final : public RetailMissionHost {
public:
    PlaybackMission(CityPlayback& playback, const CityOpening& opening)
        : playback(playback), opening(opening), slots(playback.missionConditions), mission(text)
    {
        mission.load({{-1, 0, -1, {}, 0, 0, "intro", -1, 0}});
        playback.missionConditions.bindSpyGauge(&spyGauge);
    }
    // Mission::start(0, 0), then Mission::update until state 4 (the conditions are evaluated there).
    void play()
    {
        require(mission.start(*this, 0, 0), "Mission::start rejected the playback test record.");
        for (int step = 0; step < 100 && mission.getState() != 4; ++step) mission.update(*this, 100);
        require(mission.getState() == 4, "The playback test mission did not reach state 4.");
    }
    // GSFailure's retry: ScriptManager's s_failure path runs Mission::idle, and the rewound script's
    // MissionStart plays the mission again.
    void retry()
    {
        mission.idle(*this);
        play();
    }
    // One retail game update (Mission::update), then the frame tail's failure presentation.
    void update(int32_t elapsed)
    {
        mission.update(*this, elapsed);
        playback.presentMissionFailure(mission, presented);
    }

    void clearInCutscene() override {}
    void sampleAndSave() override {}
    void setText(int32_t, int32_t) override {}
    void setTouchScreenInputs(bool) override {}
    void loadIntroSprite(const std::string&) override {}
    void setIntroAnimation(int32_t) override {}
    void restartIntroAnimation() override {}
    int32_t introAnimation() override { return -1; }
    bool introAnimationOver() override { return true; }
    void updateIntroAnimation(int32_t) override {}
    void drawIntroAnimation() override {}
    void soundStop(int32_t) override {}
    void playPriorityAudio(int32_t) override {}
    void playSound(int32_t, bool) override {}
    bool hudVisible() override { return false; }
    void hideHud() override {}
    void showHud() override {}
    void resetWantedLevel() override {}
    bool screenPressed() override { return false; }
    bool blockingCommandsSkipped() override { return false; }
    bool inCinematic() override { return false; }
    void unloadAllSounds() override {}
    void clearPhotoTargets() override {}
    void addCash(int32_t, int32_t) override {}
    void recordMissionCash(int32_t) override {}
    void recordMissionEnded() override {}
    int32_t ambientSound() override { return 101; }
    bool evaluateCondition(int32_t index, int32_t elapsed) override
    {
        slots.setFrame(playback.missionConditionFrame(opening));
        return slots.evaluate(index, elapsed);
    }
    int32_t conditionCause(int32_t index) override { return slots.cause(index); }
    void drawCondition(int32_t index) override { slots.draw(index); }
    void deleteCondition(int32_t index) override { slots.remove(index); }
    std::array<int32_t, 2> screenDimensions() override { return {480, 320}; }
    void drawRectangle(uint8_t, int32_t, int32_t) override {}

    CityPlayback& playback;
    const CityOpening& opening;
    RetailMissionConditionSlots slots;
    RetailMissionTextState text;
    RetailMission mission;
    int32_t presented = 0;
    TestSpyGauge spyGauge;
};

// OG-115 script checks: RetailScriptExecution delegates to the Script VM. Fixtures build the
// payloads and the retail level facts (category/metatype/checkpoint data) the VM reads.
std::vector<uint8_t> scriptWord(int32_t value)
{
    const auto bits = static_cast<uint32_t>(value);
    return {static_cast<uint8_t>(bits >> 24), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
            static_cast<uint8_t>(bits)};
}

std::vector<uint8_t> scriptText(std::string_view value)
{
    auto bytes = scriptWord(static_cast<int32_t>(value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
    return bytes;
}

std::vector<uint8_t> scriptArgs(std::initializer_list<std::vector<uint8_t>> parts)
{
    std::vector<uint8_t> bytes;
    for (const auto& part : parts) bytes.insert(bytes.end(), part.begin(), part.end());
    return bytes;
}

const auto noDispatch = [](const CityScriptCommand&, int32_t) { return false; };

// name -> record type; metatype n is the n-th entry and s_type[n] its record type.
RetailScriptObjectIndex scriptObjects(std::initializer_list<std::pair<std::string, int32_t>> objects)
{
    RetailScriptObjectIndex index;
    index.category.fill(-1);
    int32_t metatype = 0;
    for (const auto& [name, tag] : objects) {
        RetailScriptObjectRecord record;
        record.tag = tag;
        record.metatype = metatype;
        if (tag == 6 || tag == 13) record.checkpoint = RetailScriptCheckpointFields{100, -1, -1, false};
        index.category[metatype++] = tag;
        index.objects.emplace(name, record);
    }
    return index;
}

std::string unboundMessage(const std::function<void()>& body)
{
    try {
        body();
    } catch (const RetailScriptError& error) {
        return error.what();
    }
    return {};
}

// A cinematic (state 2) without a mission, for ScriptManager::skipCutscene.
void bindSkippableCinematic(RetailMissionHooks& mission)
{
    mission.cinematicPhase = [] { return RetailCinematicPhase::mission; };
    mission.missionState = [] { return 0; };
}

void verifyVehiclePursuit()
{
    auto terrain = flatTerrain();
    CityVehiclePose vehicle{{0, 0, 0}, 0};
    pursueCityVehicle(vehicle, terrain, {1000, 0, 0}, 1, 50);
    require(std::abs(vehicle.position[0] - 50) < 0.01f && vehicle.wheelTravel == 50,
            "Vehicle pursuit did not advance toward its live target.");
    for (int step = 0; step < 20; ++step)
        pursueCityVehicle(vehicle, terrain, {1000, 0, 0}, 1, 50);
    require(std::abs(vehicle.position[0] - 650) < 0.01f && vehicle.wheelTravel == 650,
            "Vehicle pursuit did not stop at the following distance.");
    terrain.walls.push_back({{{700, -2000, 0}, {700, 2000, 0}, {700, -2000, 500}}});
    const auto before = vehicle.position;
    pursueCityVehicle(vehicle, terrain, {1500, 0, 0}, 1, 50);
    require(vehicle.position == before, "Vehicle pursuit drove into an impassable wall.");
}

void verifyTaggedKillTargets()
{
    // NPC::tagForKill sets one flag bit while TagForKill counts every command, and NPC death
    // calls taggedKilled once: a target tagged twice keeps the wait open (retail behavior).
    const CityScriptCommand first{85, scriptText("A")};
    const CityScriptCommand second{85, scriptText("B")};
    const auto objects = scriptObjects({{"A", 5}, {"B", 5}});
    RetailTravelHooks travel;
    travel.objects = &objects;
    std::vector<std::string> tagged, cleared;
    std::set<std::string, std::less<>> dead;
    size_t clears = 0;
    RetailMissionHooks mission;
    mission.factionsAttack = [&] { ++clears; };
    mission.tagKillTarget = [&](std::string_view target) { tagged.emplace_back(target); };
    mission.actorKilled = [&](std::string_view target) { return dead.count(target) != 0; };
    mission.clearKilledTarget = [&](std::string_view target) { cleared.emplace_back(target); };
    RetailScriptExecution twice({{{46, {}}, first, second, first, {91, {}}}});
    twice.unlock(0, 0, 0);
    const auto tick = [&](RetailScriptExecution& script) {
        script.execute(0, 0, 0, noDispatch, [] {}, [] {}, false, &travel, {}, &mission);
    };
    tick(twice);
    require(clears == 1 && tagged == std::vector<std::string>{"A", "B", "A"} && cleared.empty(),
            "Tagged kill target commands did not run in script order.");
    dead = {"A", "B"};
    tick(twice);
    require(twice.state(0) == RetailScriptState::active && cleared == std::vector<std::string>{"A", "B"} &&
            twice.vm().manager().taggedCount == 1,
            "A doubly tagged target must leave one retail tag count after both deaths.");
    tagged.clear();
    cleared.clear();
    dead.clear();
    RetailScriptExecution once({{first, second, {91, {}}}});
    once.unlock(0, 0, 0);
    tick(once);
    require(once.state(0) == RetailScriptState::active && tagged.size() == 2, "Tagged kill wait passed early.");
    dead.insert("A");
    tick(once);
    require(once.state(0) == RetailScriptState::active, "Tagged kill wait passed with a surviving target.");
    dead.insert("B");
    tick(once);
    require(once.state(0) == RetailScriptState::locked && cleared == std::vector<std::string>{"A", "B"},
            "Tagged kill wait did not clear completed tags.");
}

void verifyScriptExecution()
{
    RetailScriptExecution execution({
        {{1, scriptWord(1)}, {3, scriptWord(2)}, {66, scriptWord(0x4010)}},
        {{60, scriptWord(4)}},
        {{60, scriptWord(5)}}
    });
    using State = RetailScriptState;
    execution.unlock(0, 1, 0);
    require(execution.state(0) == State::frozen, "Script ignored its requested player context.");
    execution.unlock(0, -1, 0);
    int refreshes = 0, saves = 0;
    std::vector<uint32_t> sounds, objectives;
    RetailMissionHooks mission;
    mission.showObjective = [&](uint32_t id) { objectives.push_back(id); };
    const std::function<void(const CityAudioCue&)> audio = [&](const CityAudioCue& cue) { sounds.push_back(cue.soundId); };
    RetailMissionTextState missionText;
    RetailTravelHooks travel;
    travel.missionText = &missionText;
    const auto refresh = [&] { ++refreshes; };
    const auto save = [&] { ++saves; };
    bool dispatched = false;
    const auto step = [&](uint32_t id) {
        execution.execute(id, 16, 0, [&](const CityScriptCommand&, int32_t) { return dispatched = true; },
                          refresh, save, false, &travel, audio, &mission);
    };
    step(0);
    require(execution.state(0) == State::waitingForChild && execution.state(1) == State::active &&
            refreshes == 1 && saves == 0, "PlayScript did not suspend the parent.");
    step(1);
    require(execution.state(1) == State::locked && execution.state(0) == State::active &&
            sounds == std::vector<uint32_t>{4} && refreshes == 2 && saves == 0,
            "Child completion did not resume its parent.");
    step(0);
    require(execution.state(2) == State::active && objectives == std::vector<uint32_t>{0x4010} &&
            sounds == std::vector<uint32_t>{4, 224} && missionText.lastObjectiveText == 0x4010 &&
            execution.state(0) == State::locked && refreshes == 4 && saves == 1,
            "UnlockScript, MissionObjective or root completion changed.");
    execution.unlock(0, 0, 0);
    step(0);
    require(execution.state(1) == State::active && !dispatched,
            "Completed script did not rewind, or the retired dispatcher was called.");
}

void verifyScriptChapterCommands()
{
    RetailScriptExecution scripts({{{106, scriptText("Car")},
                                     {47, {0, 0, 0x30, 0x67, 0, 0, 0x30, 0x66}},
                                     {111, scriptWord(4)},
                                     {99, scriptText("Player")},
                                     {48, {}}, {113, {}}}});
    RetailAchievements catalog;
    catalog.stats.resize(25);
    RetailAchievementState achievements(std::move(catalog));
    RetailMissionHooks mission;
    RetailTravelHooks travel;
    std::string car;
    unsigned blinks = 0, saves = 0, shown = 0, hidden = 0, stops = 0;
    int32_t depth = 0;
    bool tutorials = false;
    mission.explodeVehicle = [&](std::string_view name) { car = name; };
    mission.tutorialsEnabled = [&] { return tutorials; };
    mission.menuDepth = [&] { return depth; };
    mission.showTutorial = [&](const CityScriptTutorial& tutorial) {
        require(tutorial.title == 0x3066 && tutorial.text == 0x3067, "Script tutorial IDs were reversed.");
        ++shown;
        depth = 1;
    };
    travel.stopObject = [&](std::string_view actor) {
        require(actor == "Player", "StopObject did not decode the named actor.");
        ++stops;
    };
    mission.hideTutorial = [&] {
        require(stops == 2 && depth == 1, "HideTutorial ran before StopObject or without a tutorial.");
        ++hidden;
        depth = 0;
    };
    mission.blinkHud = [&](int32_t target) {
        require(target == 4, "HUD blink target did not decode.");
        ++blinks;
    };
    mission.recordChapterEnd = [&] { achievements.recordChapterEnd(); };
    const auto run = [&] {
        scripts.unlock(0, 0, 0);
        scripts.execute(0, 16, 0, noDispatch, [] {}, [&] { ++saves; }, false, &travel, {}, &mission);
    };
    run();
    require(car == "Car" && blinks == 0 && shown == 0 && hidden == 0 && stops == 1 &&
            achievements.stat(24) == 1 && saves == 1,
            "Vehicle explosion or chapter end did not dispatch with tutorials disabled.");
    tutorials = true;
    run();
    require(blinks == 1 && shown == 1 && hidden == 1 && stops == 2 && achievements.stat(24) == 2 && saves == 2,
            "Tutorial, HUD blink or HideTutorial (MenuManager::popTo) changed.");
}

// OG-331: ShowTutorial 0x33abb8 pops an already shown Tutorial state (getState("Tutorial")->GetDepth
// non-zero -> MenuManager::popAll(true)) before pushing the next; HideTutorial 0x33ab78 pops only at a
// positive MenuManager::getDepth. Without a menuDepth owner ShowTutorial stops at MenuState::GetDepth.
void verifyScriptTutorialMenuStack()
{
    const std::vector<uint8_t> first{0, 0, 0x30, 0x67, 0, 0, 0x30, 0x66};
    const std::vector<uint8_t> second{0, 0, 0x30, 0x69, 0, 0, 0x30, 0x68};
    const CityScriptProgram program{{{47, first}, {47, second}, {48, {}}, {48, {}}}};
    RetailScriptExecution scripts(program);
    RetailMissionHooks mission;
    RetailTravelHooks travel;
    std::vector<std::string> calls;
    int32_t depth = 0;
    mission.tutorialsEnabled = [] { return true; };
    mission.menuDepth = [&] { return depth; };
    mission.showTutorial = [&](const CityScriptTutorial& tutorial) {
        calls.push_back("show " + std::to_string(tutorial.title));
        depth = 1;
    };
    mission.hideTutorial = [&] {
        calls.push_back("hide");
        depth = 0;
    };
    scripts.unlock(0, 0, 0);
    scripts.execute(0, 16, 0, [](const CityScriptCommand&, int32_t) { return false; }, [] {}, [] {}, false,
                    &travel, {}, &mission);
    require(calls == std::vector<std::string>{"show 12390", "hide", "show 12392", "hide"} && depth == 0 &&
                scripts.state(0) == RetailScriptState::locked,
            "ShowTutorial over a shown Tutorial (popAll, push) or HideTutorial at depth 0 changed.");

    RetailScriptExecution unbound(program);
    RetailMissionHooks fight;
    fight.tutorialsEnabled = [] { return true; };
    fight.showTutorial = [](const CityScriptTutorial&) {};
    unbound.unlock(0, 0, 0);
    bool threw = false;
    try {
        unbound.execute(0, 16, 0, [](const CityScriptCommand&, int32_t) { return false; }, [] {}, [] {}, false,
                        &travel, {}, &fight);
    } catch (const std::exception& error) {
        threw = std::string(error.what()).find("MenuState::GetDepth 0x002e7351 (menuDepth)") != std::string::npos;
    }
    require(threw, "ShowTutorial without a menuDepth owner did not stop at MenuState::GetDepth.");
}

void verifyActorMovement()
{
    using Action = CityScriptActorMovement::Action;
    constexpr std::array<uint32_t, 4> opcodes{25, 26, 34, 35};
    constexpr std::array actions{Action::walkTo, Action::runTo, Action::walkPath, Action::runPath};
    const std::vector<uint8_t> names{0, 0, 0, 1, 'P', 0, 0, 0, 1, 'Q'};
    const std::vector<uint8_t> terminated{0, 0, 0, 2, 'P', 0, 0, 0, 0, 2, 'Q', 0};
    auto trailing = names;
    trailing.push_back(0);
    const std::vector<std::vector<uint8_t>> malformed{
        {}, {0, 0, 0}, {0, 0, 0, 2, 'P'}, {0, 0, 0, 1, 'P'},
        {0, 0, 0, 1, 'P', 0, 0, 0, 2, 'Q'},
        {0, 0, 0, 0, 0, 0, 0, 1, 'Q'}, {0, 0, 0, 1, 'P', 0, 0, 0, 0},
        {0, 0, 0, 3, 'P', 0, 'X', 0, 0, 0, 1, 'Q'},
        {0, 0, 0, 1, 'P', 0, 0, 0, 3, 'Q', 0, 'X'}, trailing
    };
    for (size_t i = 0; i < opcodes.size(); ++i) {
        for (const auto& payload : {names, terminated}) {
            const auto cue = decodeCityScriptActorMovement({opcodes[i], payload});
            require(cue.action == actions[i] && cue.actor == "P" && cue.target == "Q",
                    "Actor movement reversed its names, changed string framing, or selected the wrong action.");
        }
        for (const auto& payload : malformed) {
            bool rejected = false;
            try { decodeCityScriptActorMovement({opcodes[i], payload}); }
            catch (const std::runtime_error&) { rejected = true; }
            require(rejected, "Actor movement accepted an empty name or malformed payload.");
        }
    }
    for (const uint32_t opcode : {24u, 33u, 36u}) {
        bool rejected = false;
        try { decodeCityScriptActorMovement({opcode, names}); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "Actor movement accepted a different original command opcode.");
    }

    RetailScriptExecution scripts({{{25, names}, {5, {0, 0, 0, 1, 'P'}},
                                    {26, names}, {35, names}, {34, names}}});
    std::vector<Action> moved;
    unsigned relocated = 0, refreshed = 0, saved = 0;
    bool moving = true;
    RetailMissionHooks mission;
    mission.actorMove = [&](const CityScriptActorMovement& cue) {
        require(cue.actor == "P" && cue.target == "Q", "Actor movement dispatched different object names.");
        moved.push_back(cue.action);
    };
    mission.placeActor = [&](const CityScriptActorPlacement& cue) {
        require(cue.action == CityScriptActorAction::moveTo && cue.actor == "P" && cue.marker == "Q" && moved.empty(),
                "Skipped movement did not use moveObject placement before the following paths.");
        ++relocated;
    };
    mission.objectMotion = [&](std::string_view actor) {
        require(actor == "P", "Movement completion queried a different actor.");
        return RetailScriptObjectMotion{1, moving ? 2u : 1u, 0, false};
    };
    const auto step = [&](bool skip = false) {
        scripts.execute(0, 16, 0, [](const auto&, int32_t) -> bool {
            throw std::runtime_error("Bound actor movement reached the fallback dispatcher.");
        }, [&] { ++refreshed; }, [&] { ++saved; }, skip, nullptr, {}, &mission);
    };
    scripts.unlock(0, 0, 0);
    step();
    step();
    require(moved == std::vector{Action::walkTo} && relocated == 0 && refreshed == 1 && saved == 0,
            "Movement was replayed while WaitForStop blocked or a later command ran early.");
    moving = false;
    step();
    require(moved == std::vector{Action::walkTo, Action::runTo, Action::runPath, Action::walkPath} &&
            relocated == 0 && refreshed == 5 && saved == 1 && scripts.state(0) == RetailScriptState::locked,
            "Actor movement did not resume once in original command order (34 walks, 35 runs).");
    moved.clear();
    refreshed = saved = 0;
    moving = true;
    bindSkippableCinematic(mission);
    scripts.unlock(0, 0, 0);
    step(true);
    require(moved == std::vector{Action::runPath, Action::walkPath} && relocated == 2 &&
            moving && refreshed == 5 && saved == 1,
            "Skipping destination movement must relocate, while both path commands must still run.");

    for (const auto opcode : opcodes) {
        for (const bool skip : {false, true}) {
            const bool relocate = skip && (opcode == 25 || opcode == 26);
            RetailMissionHooks host;
            if (skip) bindSkippableCinematic(host);
            const auto unrelated = [] { throw std::runtime_error("Movement used an unrelated host hook."); };
            if (relocate) host.actorMove = [&](const auto&) { unrelated(); };
            else host.placeActor = [&](const auto&) { unrelated(); };
            RetailScriptExecution unbound({{{opcode, names}}});
            unsigned applied = 0, saves = 0;
            unbound.unlock(0, 0, 0);
            const auto tick = [&] {
                unbound.execute(0, 16, 0, noDispatch, [] {}, [&] { ++saves; }, skip, nullptr, {}, &host);
            };
            require(unboundMessage(tick).rfind("unbound host: ", 0) == 0 && saves == 0 &&
                        unbound.state(0) == RetailScriptState::active,
                    "Actor movement without its required binding did not report an unbound host.");
            if (relocate) host.placeActor = [&](const auto&) { ++applied; };
            else host.actorMove = [&](const auto&) { ++applied; };
            tick();
            require(applied == 1 && saves == 1 && unbound.state(0) == RetailScriptState::locked,
                    "Actor movement did not resume after its missing host binding became available.");
        }
    }

    // The VM ignores record tails like ScriptManager::loadScript; the native hook decoder rejects them.
    RetailScriptExecution malformedScript({{{25, trailing}}});
    malformedScript.unlock(0, 0, 0);
    bool rejected = false;
    try {
        malformedScript.execute(0, 16, 0, noDispatch, [] {}, [] {}, false, nullptr, {}, &mission);
    } catch (const std::runtime_error&) { rejected = true; }
    require(rejected && moved == std::vector{Action::runPath, Action::walkPath} && relocated == 2,
            "Malformed movement changed native host state before payload validation.");
}

void verifyIndexedMaterialLoader()
{
    namespace fs = std::filesystem;
    struct TemporaryScene {
        fs::path directory;
        bool owned = false;
        ~TemporaryScene() {
            if (!owned) return;
            std::error_code ignored;
            fs::remove(directory / "materials.bdae", ignored);
            fs::remove(directory, ignored);
        }
    } temporary{fs::temp_directory_path() / ("OpenGangstar-materials-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
    temporary.owned = fs::create_directory(temporary.directory);
    require(temporary.owned, "Could not create material fixture directory.");
    ResourceFileSystem assets(temporary.directory);
    // Independent fixed32-bit BRES fixture: root32, two88-byte effects at156,
    // two64-byte materials at332, colors460/464, then strings. No geometry.
    std::vector<unsigned char> bytes(1536);
    const auto word = [&](size_t offset, uint32_t value) {
        for (unsigned byte = 0; byte < 4; ++byte) bytes.at(offset + byte) = static_cast<unsigned char>(value >> (8 * byte));
    };
    const auto text = [&](size_t offset, std::string_view value) {
        std::copy(value.begin(), value.end(), bytes.begin() + offset);
    };
    text(0, "BRES");
    word(4, 0xfffe); word(8, 32); word(12, static_cast<uint32_t>(bytes.size()));
    word(20, 32); word(24, 32); word(28, 32);
    word(32 + 60, 2); word(32 + 64, 156);
    word(32 + 68, 2); word(32 + 72, 332);
    text(468, "same-effect"); text(480, "first"); text(488, "second");
    word(460, 0x11223344); word(464, 0xaabbccdd);
    for (uint32_t i = 0; i < 2; ++i) {
        const auto effect = 156 + i * 88, material = 332 + i * 64;
        word(effect, 468); // Equal names must not collapse indexed identity.
        word(effect + 20, 460 + i * 4);
        word(effect + 12, 460); word(effect + 28, 464);
        word(effect + 56, 0x3f800000); // Opacity1.0f.
        word(material, 480 + i * 8);
        word(material + 12, 468);
        word(material + 24, i);
        word(material + 36, UINT32_MAX); word(material + 40, UINT32_MAX);
    }
    bytes[156 + 88 + 48] = 1;
    const auto load = [&] {
        std::ofstream output(temporary.directory / "materials.bdae", std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        output.close();
        require(bool(output), "Could not write serialized material fixture.");
        return loadCityScene(assets, "materials.bdae");
    };
    const auto verify = [](const CityScene& scene) {
        require(scene.materials.size() == 2 && scene.materials.at("first").state.diffuse == 0x11223344 &&
                scene.materials.at("first").mode == CityMaterialMode::solid &&
                scene.materials.at("second").state.diffuse == 0xaabbccdd &&
                scene.materials.at("second").mode == CityMaterialMode::alphaChannel,
                "Material effect indices collapsed distinct records with equal names.");
    };
    verify(load());
    word(332 + 12, 0); word(332 + 64 + 12, 0);
    verify(load()); // Original construction does not guard on the source URL.
    for (const uint32_t invalidIndex : {2u, UINT32_MAX}) {
        word(332 + 64 + 24, invalidIndex);
        bool rejected = false;
        try { load(); } catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "A null target hid an invalid effect index or invented a null-effect fallback.");
    }
    word(332 + 64 + 24, 1);
    // Source image precedence is independent of effect texture availability.
    word(32 + 52, 2); word(32 + 56, 512);
    word(512 + 8, 552); word(532 + 8, 564);
    text(552, "effect.tga"); text(564, "override.tga");
    bytes[156 + 16] = 1;
    word(156 + 20, 600); word(600, 1); word(604, 608);
    word(608, 0); word(628, 0x3f800000); word(632, 0x3f800000);
    word(156 + 72, 1); word(156 + 76, 648); word(648, 0);
    word(156 + 80, 1); word(156 + 84, 580); word(580, 0);
    word(332 + 36, 1);
    require(load().materials.at("first").texture == "override.tga",
            "Source image must override a nonempty effect texture at layer zero.");
    word(600, 0);
    require(load().materials.at("first").texture == "override.tga",
            "Source image must also bind layer zero when the effect texture list is empty.");
    word(332 + 36, UINT32_MAX); word(600, 1);
    require(load().materials.at("first").texture == "effect.tga",
            "An absent source image must preserve the effect's layer-zero texture.");
    word(332 + 36, 2);
    bool rejected = false;
    try { load(); } catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "Out-of-range source image index was accepted.");
    // Independent original postLoadProcess oracle: records -> sampler[2,0] -> images[2,0,1].
    word(32 + 52, 3); word(32 + 56, 900);
    for (uint32_t i = 0; i < 3; ++i) {
        word(900 + i * 20 + 8, 1000 + i * 16);
        text(1000 + i * 16, "tex" + std::to_string(i) + ".tga");
    }
    word(156 + 20, 720); word(720, 2); word(724, 728);
    word(728, 0); word(756, 1);
    word(156 + 72, 2); word(156 + 76, 800); word(800, 2); word(804, 0);
    word(156 + 80, 3); word(156 + 84, 816); word(816, 2); word(820, 0); word(824, 1);
    const auto scalar = [&](size_t offset, float value) {
        uint32_t bits; std::memcpy(&bits, &value, sizeof bits); word(offset, bits);
    };
    for (size_t record : {728u, 756u}) {
        scalar(record + 8, 0); scalar(record + 12, 0); scalar(record + 16, 0);
        scalar(record + 20, 1); scalar(record + 24, 1);
    }
    scalar(728 + 8, 0.25f); scalar(728 + 12, -0.5f);
    scalar(728 + 20, 2); scalar(728 + 24, 3);
    word(332 + 36, UINT32_MAX);
    auto indexed = load().materials.at("first");
    require(indexed.texture == "tex1.tga" && indexed.additionalTextures == std::vector<std::string>{"tex2.tga"},
            "Texture records did not preserve indexed sampler/image-list selection.");
    require(indexed.textureTransforms[0] == CityTextureTransform{2, 0, 0.25f, 0, 3, -0.5f},
            "Original zero-center texture transform lost output-axis scale or translation.");
    word(332 + 36, 0); word(332 + 40, 1);
    indexed = load().materials.at("first");
    require(indexed.mode == CityMaterialMode::reflection && indexed.texture == "tex0.tga" &&
            indexed.additionalTextures[0] == "tex1.tga" && indexed.textureTransforms[0][2] == 0.25f,
            "Reflection overrides lost stage identity or reset the prepared texture matrix.");
    word(332 + 48, 1);
    require(load().materials.at("first").mode == CityMaterialMode::transparentReflection,
            "Original transparent reflection source selector was lost.");
    bytes[156 + 8] = 1; word(156 + 12, 840); word(840, 1); word(844, 848); word(848, 1);
    scalar(156 + 64, 0.25f);
    word(332 + 28, 1);
    indexed = load().materials.at("first");
    require(indexed.mode == CityMaterialMode::lightmap && indexed.additionalTextures[0] == "tex2.tga" &&
            indexed.texture == "tex0.tga" && indexed.textureTransforms[0][0] == 2 &&
            indexed.state.ambient == 0xffffffff && indexed.state.emissive == 0,
            "Late lightmap selection did not override reflection/additive while retaining matrices.");
    const auto reject = [&] {
        bool invalid = false;
        try { load(); } catch (const std::runtime_error&) { invalid = true; }
        require(invalid, "Malformed original material resource chain was accepted.");
    };
    word(332 + 36, UINT32_MAX); reject(); word(332 + 36, 0);
    word(848, 2); reject(); word(848, 1);
    word(804, 3); reject(); word(804, 0);
    word(816, 3); reject(); word(816, 2);
    word(840, 0); reject(); word(840, 1);
    // Original image loops compare SImage+12 with zero: any nonzero word is an
    // animated CImageFileList, which is rejected explicitly (OG-133).
    word(900 + 12, 1); reject();
    word(900 + 12, 2); reject();
    word(900 + 12, 0);
    require(load().materials.at("first").texture == "tex0.tga", "A zero SImage+12 record stopped loading.");
    require(cityImageOwners("tex0.tga") == std::vector<std::string>{"materials.bdae"},
            "Decoded image records did not register their owning BRES.");
    // Original prepareMaterial fixtures, independent literal outputs from ARM:
    // diffuse alpha truncates before late source/additive overrides; ambient,
    // emissive, specular and dirty88 remain genuine prepared state.
    std::fill(bytes.begin(), bytes.end(), 0);
    text(0, "BRES"); word(4, 0xfffe); word(8, 32); word(12, static_cast<uint32_t>(bytes.size()));
    word(20, 32); word(24, 32); word(28, 32);
    word(32 + 60, 1); word(32 + 64, 156); word(32 + 68, 1); word(32 + 72, 244);
    word(156, 320); text(320, "effect"); word(244, 328); text(328, "mat");
    word(156 + 12, 308); word(308, 0xff112233);
    word(156 + 20, 312); word(312, 0x80402010);
    word(156 + 28, 316); word(316, 0xff445566);
    scalar(156 + 56, 0.5f); scalar(156 + 64, 0.25f);
    word(244 + 24, 0); word(244 + 32, 0x87abcdef);
    word(244 + 36, UINT32_MAX); word(244 + 40, UINT32_MAX);
    auto prepared = load().materials.at("mat");
    require(prepared.state.vertexColorControl == 1 && prepared.state.flags == 0x187 &&
            prepared.state.ambient == 0xff112233 && prepared.state.emissive == 0x3f3f3f3f &&
            prepared.state.specular == 0xff445566 && prepared.state.diffuse == 0x40402010 &&
            prepared.state.dirtyFlags == 0xfd && prepared.mode == CityMaterialMode::alphaChannel,
            "Prepared material scalar state differs from original alpha/ambient/emissive/specular/dirty order.");
    for (const uint8_t type : {uint8_t(2), uint8_t(255)}) {
        bytes[156 + 16] = type;
        require(load().materials.at("mat").state.diffuse == 0x40402010,
                "Original diffuse selector compares exactly with1; other values are color-valued.");
    }
    bytes[156 + 16] = 0;
    word(244 + 28, 1);
    prepared = load().materials.at("mat");
    require(prepared.state.diffuse == 0x87abcdef && prepared.mode == CityMaterialMode::additive,
            "Additive must select literal source color without requiring a source image.");
    word(244 + 28, 0); bytes[156 + 16] = 1; word(156 + 20, 340); // Empty authored texture list.
    require(load().materials.at("mat").state.diffuse == 0xffffffff,
            "Textured diffuse must retain original current white rather than interpreting its vector as color.");
    word(32 + 52, 2); word(32 + 56, 360);
    word(360 + 8, 400); text(400, "base.tga"); word(380 + 8, 416); text(416, "refl.tga");
    word(244 + 36, 0); word(244 + 40, 1); word(244 + 28, 1); word(244 + 32, 0x87123456);
    prepared = load().materials.at("mat");
    require(prepared.mode == CityMaterialMode::additive && prepared.state.diffuse == 0x87123456,
            "Additive must follow reflection selection and retain literal source current RGBA.");
    for (bool firstFlag : {false, true}) for (bool secondFlag : {false, true}) for (bool suppress : {false, true}) {
        word(244 + 56, firstFlag); word(244 + 60, secondFlag); word(156 + 68, suppress);
        const auto state = load().materials.at("mat").state;
        const uint32_t expectedFlags = 0x187 | ((!suppress && firstFlag) ? 512 : 0) |
                                               ((!suppress && secondFlag) ? 1024 : 0);
        require(state.flags == expectedFlags && state.dirtyFlags == 0xfd,
                "Effect suppression must follow the source512/1024 flag assignments.");
    }
    auto state = prepared.state;
    state.setFlag(4, false);
    require(!state.usesVertexColors(true), "Lighting-requested material with public flag4 false must use current RGBA.");
    state.setColor(state.diffuse, 1);
    require((state.flags & 4) && !state.usesVertexColors(true),
            "Internal color-material mask4 must not be confused with public vertex-color flag4.");
    state.setFlag(2, false);
    require(state.usesVertexColors(true) && !state.usesVertexColors(false),
            "Actual primary stream presence and flags2 must control selection independently.");
    state.setFlag(2, true); state.setFlag(4, true);
    require(state.usesVertexColors(true) && retailMaterialRgba(0x87123456) ==
            std::array<float, 4>{86.f / 255, 52.f / 255, 18.f / 255, 135.f / 255},
            "Restored vertex flag or literal current RGBA lanes changed.");
}

void verifyMaterialModes()
{
    using Mode = CityMaterialMode;
    CityMaterialStageState stages;
    for (auto mode : {Mode::reflection, Mode::transparentReflection, Mode::solid, Mode::additive,
                      Mode::alphaChannel, Mode::alphaReference, Mode::textureVertexAlpha}) {
        stages.bind(mode);
        require(stages.alpha == CityStageOneAlpha::textureTimesPrevious, "Fresh stage1 alpha state changed.");
    }
    stages.bind(Mode::lightmap);
    for (auto mode : {Mode::reflection, Mode::transparentReflection, Mode::solid, Mode::alphaChannel,
                      Mode::textureVertexAlpha, Mode::reflection}) {
        stages.bind(mode);
        require(stages.alpha == CityStageOneAlpha::previousSquared, "Unset/reset/one-stage binding lost inherited alpha.");
    }
    const auto transformed = cityTextureTransform(0.5f, {0.25f, -0.5f}, {2, 3});
    const CityTextureTransform original{1.7551651000976562f, -0.9588510990142822f, 0.25f,
                                      1.4382766485214233f, 2.6327476501464844f, -0.5f};
    for (size_t i = 0; i < original.size(); ++i)
        require(std::abs(transformed[i] - original[i]) < 1e-6f, "Texture transform differs from actual original ARM oracle.");
    for (auto mode : {Mode::lightmap, Mode::reflection, Mode::transparentReflection})
        require(cityMaterialModeSupported(mode), "Original two-stage material remains unsupported.");
    CityMaterialSelection selection{false, UINT32_MAX, false, 0, 1, 0};
    require(selectCityMaterialMode(selection) == Mode::solid, "Default retail material was not solid.");
    selection.effectTransparency = 1;
    require(selectCityMaterialMode(selection) == Mode::alphaChannel, "Texture transparency did not select type 14.");
    selection.effectTransparency = 2;
    require(selectCityMaterialMode(selection) == Mode::solid, "Transparency selector must compare exactly with 1.");
    selection.opacity = 0;
    require(selectCityMaterialMode(selection) == Mode::alphaChannel, "Nonunit opacity did not select type 14.");
    selection.reflectionImage = true;
    require(selectCityMaterialMode(selection) == Mode::reflection, "Reflection did not precede ordinary alpha selection.");
    selection.sourceTransparency = 1;
    require(selectCityMaterialMode(selection) == Mode::transparentReflection, "Transparent reflection did not select type 17.");
    selection.additive = true;
    require(selectCityMaterialMode(selection) == Mode::additive, "Additive did not override reflection and transparency.");
    selection.lightmap = 1;
    require(selectCityMaterialMode(selection) == Mode::lightmap, "Late lightmap selection did not override the earlier modes.");
    require(!cityMaterialModeSupported(static_cast<Mode>(UINT32_MAX)), "An unknown material ID was silently supported.");
    for (const uint32_t mode : {14u, 16u, 17u, 26u})
        require(cityParticleMaterialMode(static_cast<Mode>(mode)) == Mode::textureVertexAlpha,
                "Particle preparation did not convert the original transparent mode to type 25.");
    for (const auto mode : {Mode::solid, Mode::additive, Mode::textureVertexAlpha})
        require(cityParticleMaterialMode(mode) == mode, "Particle preparation changed a preserved original material mode.");
    CityMaterial material;
    material.mode = Mode::alphaChannel;
    material.texture = "props_alpha_02.tga";
    material.additionalTextures = {"props_alpha_01.tga"};
    require(citySurfaceMaterialMode(material, true) == Mode::alphaChannel,
            "An additional texture incorrectly selected the layer-0 alpha-reference override.");
    material.texture = "./props_alpha_01.tga";
    require(citySurfaceMaterialMode(material, true) == Mode::alphaReference &&
            citySurfaceMaterialMode(material, false) == Mode::alphaChannel &&
            !cityMaterialTransparent(Mode::alphaReference) && cityMaterialTransparent(Mode::alphaChannel),
            "Placed city alpha-reference selection or transparent pass classification changed.");
    CitySurface near{}, far{};
    near.node = std::make_shared<CitySurfaceNode>(CitySurfaceNode{{2, 0, 0}});
    far.node = std::make_shared<CitySurfaceNode>(CitySurfaceNode{{3, 0, 0}});
    require(cityTransparentSurfaceBefore(far, near, {}) && !cityTransparentSurfaceBefore(near, far, {}),
            "Transparent node ordering must use descending squared origin distance.");
    near.node->cameraOffset = 6;
    require(cityTransparentSurfaceBefore(near, far, {}), "Transparent sorting lost the original camera-offset bias.");
    far.node->renderingLayer = 1;
    require(cityTransparentSurfaceBefore(far, near, {}), "Rendering layer must precede transparent distance.");
    near.node = far.node;
    near.materialMode = Mode::alphaChannel;
    far.materialMode = Mode::additive;
    require(cityTransparentSurfaceBefore(near, far, {}), "Equal-distance material ties lost the original mode-hash prefix.");
    near.materialMode = Mode::textureVertexAlpha;
    require(cityTransparentSurfaceBefore(near, far, {}) && !cityTransparentSurfaceBefore(far, near, {}),
            "Native material identity ordering must remain strict for mode prefixes separated by INT32_MIN.");
    std::vector<CitySurface> ties;
    for (const auto mode : {Mode::solid, Mode::lightmap, Mode::reflection, Mode::additive, Mode::alphaChannel,
                            Mode::alphaReference, Mode::transparentReflection, Mode::textureVertexAlpha})
        for (const auto* texture : {"a.tga", "b.tga"}) {
            auto surface = near;
            surface.materialMode = mode;
            surface.texture = texture;
            ties.push_back(std::move(surface));
        }
    const auto before = [](const auto& a, const auto& b) { return cityTransparentSurfaceBefore(a, b, {}); };
    for (const auto& a : ties) {
        require(!before(a, a), "Transparent material tie ordering must be irreflexive.");
        for (const auto& b : ties) {
            require(!before(a, b) || !before(b, a), "Transparent material tie ordering must be antisymmetric.");
            for (const auto& c : ties)
                require(!before(a, b) || !before(b, c) || before(a, c),
                        "Transparent material tie ordering must be transitive.");
        }
    }
}

void verifyStopObject()
{
    for (const bool player : {false, true}) {
        const int32_t category = player ? 5 : 1;
        require(RetailScriptObjectMotion{category, 0xffffff01, 100, player}.stopped(),
                "StopObject used unrelated flags or speed for a player/category-1 object.");
        for (uint32_t bit = 2; bit <= 0x80; bit <<= 1)
            require(!RetailScriptObjectMotion{category, bit, 0, player}.stopped(),
                    "StopObject ignored a player/category-1 movement flag.");
    }
    for (const int32_t category : {2, 3}) {
        for (const float speed : {0.f, -0.f})
            require(RetailScriptObjectMotion{category, UINT32_MAX, speed, false}.stopped(),
                    "StopObject must accept either sign of zero from GetSpeed().");
        for (const float speed : {1.f, -1.f, std::numeric_limits<float>::denorm_min(),
                                  std::numeric_limits<float>::infinity(),
                                  -std::numeric_limits<float>::infinity(),
                                  std::numeric_limits<float>::quiet_NaN()})
            require(!RetailScriptObjectMotion{category, 0, speed, false}.stopped(),
                    "StopObject replaced the original exact zero-speed comparison.");
    }
    require(RetailScriptObjectMotion{5, 0x4000, 100, false}.stopped() &&
            !RetailScriptObjectMotion{5, 0xffffbfff, 0, false}.stopped(),
            "StopObject must wait for the NPC's completion bit to be set.");
    for (const int32_t category : {-1, 0, 4, 6})
        require(RetailScriptObjectMotion{category, UINT32_MAX, 100, false}.stopped(),
                "StopObject incorrectly blocked an unhandled original object category.");

    const CityScriptCommand playerStop{5, {0, 0, 0, 1, 'P'}};
    const CityScriptCommand npcStop{5, {0, 0, 0, 3, 'N', 'P', 'C'}};
    require(decodeCityWaitForStop(playerStop) == "P" &&
            decodeCityWaitForStop({5, {0, 0, 0, 2, 'P', 0}}) == "P",
            "WaitForStop did not preserve the original string framing.");
    for (const CityScriptCommand invalid : {
            CityScriptCommand{6, playerStop.payload}, {5, {}}, {5, {0, 0, 0, 2, 'P'}},
            {5, {0, 0, 0, 0}}, {5, {0, 0, 0, 3, 'P', 0, 'Q'}},
            {5, {0, 0, 0, 1, 'P', 0}}}) {
        bool rejected = false;
        try { decodeCityWaitForStop(invalid); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "WaitForStop accepted an invalid opcode or malformed object payload.");
    }
    // OG-176: opcode 99 is StopObject (LevelObject::Stop), not ActorGetOut (39).
    require(decodeCityStopObject({99, {0, 0, 0, 7, 'P', 'l', 'a', 'y', 'e', 'r', 0}}) == "Player",
            "StopObject (99) did not decode its object.");
    for (const CityScriptCommand invalid : {
            CityScriptCommand{39, {0, 0, 0, 7, 'P', 'l', 'a', 'y', 'e', 'r', 0}},
            CityScriptCommand{5, {0, 0, 0, 7, 'P', 'l', 'a', 'y', 'e', 'r', 0}}, {99, {}}}) {
        bool rejected = false;
        try { decodeCityStopObject(invalid); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "StopObject (99) accepted ActorGetOut, WaitForStop or an empty payload.");
    }

    RetailScriptExecution scripts({{{5, scriptText("Player")}, {48, {}}, npcStop, {48, {}}}});
    RetailScriptObjectMotion player{8, 2, 100, true}, npc{5, 0, 0, false};
    unsigned hidden = 0, refreshed = 0, saved = 0;
    RetailMissionHooks mission;
    mission.objectMotion = [&](std::string_view name) {
        require(name == "Player" || name == "NPC", "WaitForStop resolved the wrong object name.");
        return name == "Player" ? player : npc;
    };
    mission.menuDepth = [] { return 1; };
    mission.hideTutorial = [&] { ++hidden; };
    const auto step = [&](int32_t elapsedMs) {
        scripts.execute(0, elapsedMs, 0, [](const auto&, int32_t) -> bool {
            throw std::runtime_error("Bound WaitForStop reached the fallback dispatcher.");
        }, [&] { ++refreshed; }, [&] { ++saved; }, false, nullptr, {}, &mission);
    };
    scripts.unlock(0, 0, 0);
    step(0);
    step(100000);
    require(hidden == 0 && refreshed == 0 && saved == 0 && player.flags == 2,
            "WaitForStop cancelled movement or advanced while its player was moving.");
    player.flags = 1;
    step(16);
    require(hidden == 1 && refreshed == 2 && saved == 0 &&
            scripts.state(0) == RetailScriptState::active && npc.flags == 0,
            "WaitForStop did not resume in order and wait for the NPC completion bit.");
    npc.flags = 0x4000;
    step(16);
    require(hidden == 2 && refreshed == 4 && saved == 1 && scripts.state(0) == RetailScriptState::locked,
            "WaitForStop failed to requery a blocked object or finish after it stopped.");

    RetailScriptExecution unbound({{{5, scriptText("Player")}}});
    RetailMissionHooks unboundMission;
    unbound.unlock(0, 0, 0);
    require(unboundMessage([&] {
                unbound.execute(0, 16, 0, noDispatch, [] {}, [] {}, false, nullptr, {}, &unboundMission);
            }).rfind("unbound host: PlayerTest flags240", 0) == 0 &&
                unbound.state(0) == RetailScriptState::active,
            "WaitForStop silently advanced without an object-state binding.");
}

void verifyWaitForLock()
{
    RetailScriptExecution scripts({{{108, scriptText("Loco_00")}, {29, scriptArgs({scriptText("Loco_00"), scriptText("Player")})}}});
    RetailMissionHooks mission;
    bool locked = false, killed = false, marked = false;
    unsigned saves = 0, attacks = 0;
    mission.actorLocked = [&](std::string_view target) { return locked && target == "Loco_00"; };
    mission.actorKilled = [&](std::string_view target) { return killed && target == "Loco_00"; };
    mission.markLockTarget = [&](std::string_view target, bool visible) {
        require(target == "Loco_00", "WaitForLock marked the wrong actor.");
        marked = visible;
    };
    mission.actorAttack = [&](const CityActorAttack& attack) {
        require(!marked && attack.attacker == "Loco_00" && attack.target == "Player",
                "ActorAttack dispatched before the marker cleared or reversed its actors.");
        ++attacks;
    };
    // OG-181: ActorAttack on the Player writes Factions::s_factions with Loco_00's +424 word.
    RetailFactions factions;
    factions.init();
    RetailTravelHooks travel;
    travel.factions = &factions;
    travel.npcFaction = [](std::string_view) { return 2; };
    const auto step = [&] { scripts.execute(0, 16, 0, noDispatch, [] {}, [&] { ++saves; }, false, &travel, {}, &mission); };
    scripts.unlock(0, 0, 0);
    step();
    require(marked && saves == 0 && attacks == 0, "WaitForLock did not mark and wait for the actor.");
    locked = true;
    step();
    require(!marked && saves == 1 && attacks == 1, "Target lock did not clear the mark and release ActorAttack.");
    locked = false;
    scripts.unlock(0, 0, 0);
    step();
    require(marked && saves == 1, "WaitForLock did not mark the actor again.");
    killed = true;
    step();
    require(!marked && saves == 2 && attacks == 2, "WaitForLock did not release after the actor died.");
}

// OG-181: ActorAttack 29 (0x0033b186) of an NPC on the Player reads the NPC +424 word
// (0x0033c8da `movs r3, #0xd4; lsls r3, r3, #1; ldr r0, [r5, r3]`) and calls
// Factions::setFactionAsEnemy 0x002fbfcd (0x0033c8e0) on the ONE application table; on another
// target it leaves the table alone. Without the table or the word the call is unbound.
void verifyActorAttackFactions()
{
    RetailMissionHooks mission;
    unsigned attacks = 0, reads = 0;
    mission.actorAttack = [&](const CityActorAttack&) { ++attacks; };
    const auto run = [&](const char* target, RetailTravelHooks& travel) {
        RetailScriptExecution scripts({{{29, scriptArgs({scriptText("Loco_00"), scriptText(target)})}}});
        scripts.unlock(0, 0, 0);
        scripts.execute(0, 16, 0, noDispatch, [] {}, [] {}, false, &travel, {}, &mission);
    };
    RetailFactions factions;
    factions.init();
    RetailTravelHooks travel;
    travel.factions = &factions;
    travel.npcFaction = [&](std::string_view npc) {
        require(npc == "Loco_00", "ActorAttack read the faction of the wrong NPC.");
        ++reads;
        return 4;
    };
    run("Player", travel);
    require(attacks == 1 && reads == 1 &&
                (factions.relations() == std::array<std::int32_t, 6>{0, 1, 2, 0, 2, 0}),
            "ActorAttack on the Player did not make the attacker's faction an enemy.");
    run("Loco_01", travel);
    require(attacks == 2 && reads == 1 &&
                (factions.relations() == std::array<std::int32_t, 6>{0, 1, 2, 0, 2, 0}),
            "ActorAttack on a non-Player target touched Factions::s_factions.");
    travel.npcFaction = [](std::string_view) { return 6; };
    bool outside = false;
    try {
        run("Player", travel);
    } catch (const std::out_of_range&) {
        outside = true;
    }
    require(outside, "setFactionAsEnemy accepted an NPC +424 word outside s_factions[0..5].");
    travel.npcFaction = nullptr;
    require(unboundMessage([&] { run("Player", travel); }).rfind("unbound host: NPC +424 faction", 0) == 0,
            "ActorAttack on the Player ran without the NPC +424 word.");
    travel.npcFaction = [](std::string_view) { return 3; };
    travel.factions = nullptr;
    require(unboundMessage([&] { run("Player", travel); }).rfind("unbound host: Factions::setFactionAsEnemy", 0) == 0,
            "ActorAttack on the Player dropped the Factions::setFactionAsEnemy write.");
    require(attacks == 2 && (factions.relations() == std::array<std::int32_t, 6>{0, 1, 2, 0, 2, 0}),
            "A failed ActorAttack attacked or changed Factions::s_factions.");
}

void verifyWaitKilled()
{
    const auto loco = scriptText("Loco_00");
    RetailScriptExecution scripts({{{87, loco}, {48, {}}, {23, loco}}});
    const auto objects = scriptObjects({{"Loco_00", 5}});
    RetailTravelHooks travel;
    travel.objects = &objects;
    RetailMissionHooks mission;
    unsigned cleared = 0, hidden = 0, saves = 0;
    std::vector<bool> immediateDisables;
    bool killed = false, marked = false, cinematic = false;
    mission.actorKilled = [&](std::string_view target) {
        require(target == "Loco_00", "WaitKilled did not resolve its named actor.");
        return killed;
    };
    mission.markLockTarget = [&](std::string_view, bool visible) { marked = visible; };
    mission.clearKilledTarget = [&](std::string_view target) {
        require(target == "Loco_00", "WaitKilled cleared the wrong target.");
        ++cleared;
        marked = false;
    };
    mission.menuDepth = [] { return 1; };
    mission.hideTutorial = [&] {
        require(cleared == hidden + 1, "WaitKilled did not clear the target before resuming.");
        ++hidden;
    };
    mission.disableActor = [&](std::string_view target, bool immediate) {
        require(target == "Loco_00" && hidden == immediateDisables.size() + 1,
                "Actor cleanup used the wrong target or ran before the tutorial was cleared.");
        immediateDisables.push_back(immediate);
    };
    mission.cinematicPhase = [&] { return cinematic ? RetailCinematicPhase::mission : RetailCinematicPhase::gameplay; };
    mission.missionState = [] { return 0; };
    const auto step = [&](bool skip) {
        scripts.execute(0, 16, 0, noDispatch, [] {}, [&] { ++saves; }, skip, &travel, {}, &mission);
    };
    scripts.unlock(0, 0, 0);
    step(false);
    step(false);
    require(cleared == 0 && hidden == 0 && saves == 0 && marked, "WaitKilled advanced while its actor was alive.");
    killed = true;
    step(false);
    require(cleared == 1 && hidden == 1 && saves == 1 && !marked, "WaitKilled did not resume after the actor died.");
    scripts.unlock(0, 0, 0);
    killed = false;
    cinematic = true;
    step(true);
    require(cleared == 2 && hidden == 2 && saves == 2, "WaitKilled skip failed to clear the target.");
    require(immediateDisables == std::vector<bool>{false, true},
            "Release did not distinguish normal playback (flag 0x400) from skip (disable).");
}

void verifyScriptWait()
{
    // OG-114 oracle: the first Wait call only loads the counter; it completes below zero.
    RetailScriptExecution execution({
        {{57, scriptWord(32)}, {2, scriptWord(1)}},
        {{57, scriptWord(32)}}
    });
    using State = RetailScriptState;
    int refreshes = 0, saves = 0;
    bool cinematic = false;
    RetailMissionHooks mission;
    mission.cinematicPhase = [&] { return cinematic ? RetailCinematicPhase::mission : RetailCinematicPhase::gameplay; };
    mission.missionState = [] { return 0; };
    const auto dispatch = [](const CityScriptCommand&, int32_t) -> bool {
        throw std::runtime_error("Native script command reached the host dispatcher.");
    };
    const auto step = [&](uint32_t id, int32_t elapsed, bool skip = false) {
        execution.execute(id, elapsed, 0, dispatch, [&] { ++refreshes; }, [&] { ++saves; }, skip, nullptr, {}, &mission);
    };
    execution.unlock(0, -1, 0);
    execution.unlock(1, -1, 0);
    step(0, 16);
    step(1, 16);
    step(0, 16);
    step(0, 16);
    require(execution.state(0) == State::active && execution.vm().counter(0) == 0 && refreshes == 0,
            "Retail Wait advanced when its counter reached exactly zero.");
    step(0, 1);
    require(execution.state(0) == State::locked && execution.state(1) == State::locked &&
            refreshes == 2 && saves == 1, "Wait completion or LockScript state changed.");
    execution.unlock(1, -1, 0);
    step(1, 16);
    require(execution.state(1) == State::active && execution.vm().counter(1) == 16 && refreshes == 2,
            "LockScript lost the blocked script's remaining time.");
    step(1, 16);
    step(1, 16);
    require(execution.state(1) == State::locked && refreshes == 3 && saves == 2, "Resumed Wait did not complete.");
    execution.unlock(1, -1, 0);
    step(1, 16);
    require(execution.state(1) == State::active && execution.vm().counter(1) == 32 && refreshes == 3,
            "Completed Wait did not reset its duration.");
    cinematic = true;
    step(1, 0, true);
    require(execution.state(1) == State::locked && refreshes == 4 && saves == 3,
            "Cutscene skip did not release the blocked Wait.");
}

void simulateParticles()
{
    // The simulation is the original irr::ps port (retail_particles_test compares it with original
    // execution); this checks the city billboard adapter over one retail-shaped particle.
    RetailParticleSettings settings;
    settings.maxParticles = 2;
    settings.birthRate = 10;
    settings.life = 1;
    settings.targetSize = 20;
    settings.speed = 10;
    settings.direction = {0, 0, 0.5f};
    RetailParticleSystem system(settings);
    const CityParticleFrame origin{{0, 0, 50}};
    const auto world = cityParticleWorld(origin);
    system.worldMatrix = &world;
    system.update(0.05f);
    require(system.particles().empty(), "Fractional particle birth was rounded up.");
    system.update(0.1f);
    require(system.particles().size() == 1, "Original fractional birth accumulation changed.");
    const auto particles = cityParticles(system);
    require(particles.size() == 1, "City particle view lost the live particle.");
    // OG-160: getRenderData quads expanded through their indices {0, 1, 2, 0, 2, 3}; the view
    // matrix's first two columns span the billboard (Irrlicht CMatrix4 element order).
    constexpr std::array<float, 16> view{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::vector<RetailParticleVertex> source;
    std::vector<uint16_t> indices;
    system.renderData(view, 0xff102030u, source, indices);
    std::array<CityVertex, 6> quad{};
    require(poseCityParticles(system, view, 0xff102030u, quad.data()) == 6 && indices.size() == 6,
            "Particle billboard did not expand to two triangles.");
    for (size_t i = 0; i < quad.size(); ++i)
        require(quad[i].position == source[indices[i]].position && quad[i].uv == source[indices[i]].uv &&
                quad[i].normal == source[indices[i]].normal &&
                quad[i].color == retailMaterialRgba(source[indices[i]].color),
                "Particle billboard vertex did not come from the original render data.");
    require(quad[0].color == retailMaterialRgba(0xff102030u), "Untracked particle lost the material color.");
    system.update(0.4f);
    require(system.particles().size() == 2, "Particle limit was exceeded.");
    system.settings.birthRate = 0;
    system.update(2.f);
    require(system.particles().empty(), "Expired particles were not removed.");
}

void verifyScriptCheckpoints()
{
    auto objects = scriptObjects({{"Gate", 6}, {"Car", 3}});
    RetailScriptExecution execution({
        {{105, scriptArgs({scriptText("Gate"), scriptText("Car")})}},
        {{2, scriptWord(0)}},
        {{64, scriptText("Gate")}}
    });
    using State = RetailScriptState;
    int active = 0, inactive = 0, saves = 0;
    std::array<float, 3> player{1000, 0, 0};
    RetailTravelHooks hooks;
    hooks.objects = &objects;
    hooks.setActive = [&](std::string_view name, bool enabled) {
        require(name == "Gate", "Wrong checkpoint bound to script.");
        if (enabled) ++active;
        else ++inactive;
    };
    hooks.occupiedVehicle = [] { return std::string_view{}; };
    hooks.objectPosition = [&](std::string_view name) -> std::optional<std::array<float, 3>> {
        if (name == "Player") return player;
        return std::nullopt;
    };
    RetailMissionTextState missionText;
    RetailPlayerScriptState playerState;
    hooks.missionText = &missionText;
    hooks.player = &playerState;
    hooks.playerCarState = [] { return std::optional<int32_t>(0); };
    RetailMissionHooks mission;
    mission.wantedLevel = [] { return 0; };
    const auto step = [&](uint32_t id) {
        execution.execute(id, 16, 0, noDispatch, [] {}, [&] { ++saves; }, false, &hooks, {}, &mission);
    };
    execution.unlock(0, -1, 0);
    step(0);
    step(0);
    require(active == 1 && inactive == 0 && saves == 0 && execution.state(0) == State::active,
            "Waiting outside the checkpoint reactivated or consumed it.");
    execution.unlock(1, -1, 0);
    step(1);
    require(execution.state(0) == State::locked && inactive == 1 && saves == 1,
            "LockScript did not release the target's checkpoint.");
    execution.unlock(2, -1, 0);
    step(2);
    require(active == 2 && execution.state(2) == State::active, "WaitCheckpoint did not activate its marker.");
    // Inside the radius the checkpoint completes end to end: marker released, Mission::message(-1)
    // and the PlayerTest +312/+368 stores, then the script ends.
    player = {50, 0, 0};
    step(2);
    require(inactive == 2 && execution.state(2) == State::locked && saves == 2 &&
                missionText.currentMessage == -1 && missionText.hud.textId == -1 && missionText.hudRequests == 1,
            "Checkpoint completion did not release the marker, clear the mission message and finish.");
}

void verifyScriptEscape()
{
    const CityScriptCommand command{101, scriptArgs({scriptText("Gate"), scriptWord(5)})};
    RetailScriptExecution execution(CityScriptProgram{{command}});
    auto objects = scriptObjects({{"Gate", 10}});
    RetailTravelHooks travel;
    travel.objects = &objects;
    execution.unlock(0, -1, 0);
    // WaitEscape reads the target's scene-node visibility and shows a minimap marker; no
    // native backend exists for either yet.
    require(unboundMessage([&] {
                execution.execute(0, 16, 0, noDispatch, [] {}, [] {}, false, &travel);
            }) == "unbound host: ISceneNode::isVisible (LevelObject +20) [script 0 opcode 101 record 0]" &&
                execution.state(0) == RetailScriptState::active,
            "WaitEscape did not report its unbound scene-node visibility.");
}

void verifyScriptAudio()
{
    const std::vector<CityScriptCommand> commands{
        {60, {0, 0, 1, 16}}, {61, {0, 0, 1, 16}}, {62, {0, 0, 0, 7}}, {63, {0, 0, 0, 7}}
    };
    RetailScriptExecution execution({commands});
    std::vector<std::pair<CityAudioAction, uint32_t>> audio;
    RetailMissionHooks mission;
    bindSkippableCinematic(mission);
    const auto run = [&](bool skip) {
        execution.unlock(0, -1, 0);
        execution.execute(0, 16, 0, noDispatch, [] {}, [] {}, skip, nullptr,
                          [&](const CityAudioCue& cue) { audio.emplace_back(cue.action, cue.soundId); }, &mission);
    };
    using Action = CityAudioAction;
    run(false);
    require(audio == decltype(audio){{Action::playOnce, 272}, {Action::stop, 272},
                                     {Action::playPriorityLoop, 7}, {Action::stop, 7}},
            "Retail sound opcodes lost their playback mode, order, or sound ID.");
    audio.clear();
    run(true);
    require(audio == decltype(audio){{Action::stop, 272}, {Action::stop, 7}},
            "Skipping a retail cutscene suppressed stop commands or started audio.");
}

void verifyScriptConditions()
{
    RetailScriptExecution execution({
        {{70, {0, 0, 0, 3, 'C', 'a', 'r', 0, 0, 0, 10}}, {57, {0, 0, 0, 0}},
         {68, {}}, {66, {0, 0, 0x40, 0x10}}}
    });
    auto objects = scriptObjects({{"Car", 3}});
    RetailTravelHooks travel;
    travel.objects = &objects;
    RetailMissionTextState missionText;
    travel.missionText = &missionText;
    std::vector<uint32_t> sounds;
    const std::function<void(const CityAudioCue&)> audio = [&](const CityAudioCue& cue) { sounds.push_back(cue.soundId); };
    RetailMissionConditions conditions;
    TestSpyGauge spyGauge; // OG-264: the script's ProtectCar / StayBetween reach a CHudManager
    conditions.bindSpyGauge(&spyGauge);
    std::optional<uint32_t> objective;
    const RetailMissionHooks mission{&conditions, [&](uint32_t textId) { objective = textId; }};
    execution.unlock(0, -1, 0);
    const auto step = [&](int32_t elapsed) {
        execution.execute(0, elapsed, 0, noDispatch, [] {}, [] {}, false, &travel, audio, &mission);
    };
    int lookups = 0;
    const auto update = [&] {
        return conditions.update(16, false, {}, [&](std::string_view name) {
            require(name == "Car", "Wrong protection target dispatched.");
            ++lookups;
            return std::optional{RetailMissionTargetState{{}, false, false}};
        });
    };
    step(0);
    update();
    require(lookups == 1 && !objective, "Interpreter advanced past Wait while registering ProtectCar.");
    step(1);
    update();
    require(lookups == 1 && execution.state(0) == RetailScriptState::locked,
            "MissionClearConditions did not remove the registered condition.");
    require(objective == 0x4010 && missionText.lastObjectiveText == 0x4010 && missionText.hud.textId == 0x4010 &&
                sounds == std::vector<uint32_t>{224},
            "MissionObjective did not dispatch the packed retail text ID through Mission::objective/message.");
}

void verifyMissionCompletion()
{
    RetailScriptExecution execution({{{67, {}}}, {{60, scriptWord(1)}}, {{60, scriptWord(1)}}, {{60, scriptWord(1)}}});
    using State = RetailScriptState;
    execution.restoreUnlocks({{0, int32_t{0}}, {15, SavePair{1, 1}},
                              {12, int32_t{1}}, {15, SavePair{2, 0}},
                              {0, int32_t{3}}, {0, int32_t{100}}}, 0);
    require(execution.state(0) == State::active && execution.state(1) == State::frozen &&
            execution.state(2) == State::frozen && execution.state(3) == State::active,
            "Saved scripts did not respect the ordered player context.");
    int finishes = 0, saves = 0;
    const RetailMissionHooks mission{nullptr, {}, [&] {
        require(execution.state(1) == State::frozen, "Script woke before the mission completion callback.");
        ++finishes;
    }};
    execution.execute(0, 16, 1, noDispatch, [] {}, [&] { ++saves; }, false, nullptr, {}, &mission);
    require(finishes == 1 && saves == 1 && execution.state(1) == State::active &&
            execution.state(2) == State::frozen, "MissionOver did not release the matching frozen scripts.");
    execution.unlockFrozenScripts(0);
    require(execution.state(2) == State::active, "Frozen script could not resume in its saved context.");
}

void verifyScriptReset()
{
    RetailScriptExecution execution({{{4, {}}, {57, {0, 0, 0, 10}}}, {{60, scriptWord(1)}}, {{4, {}}}});
    using State = RetailScriptState;
    int refreshes = 0, saves = 0;
    const auto step = [&](uint32_t id, int32_t elapsed) {
        execution.execute(id, elapsed, 0, noDispatch, [&] { ++refreshes; }, [&] { ++saves; });
    };
    require(execution.reset(0, false) == 2, "New game reset did not count its two opcode-4 startup scripts.");
    require(execution.state(0) == State::active && execution.state(1) == State::locked &&
            execution.state(2) == State::active, "New game did not select all opcode-4 startup scripts.");
    step(0, 9);
    require(refreshes == 1 && saves == 0 && execution.vm().counter(0) == 10,
            "Startup marker did not advance to the timer.");
    execution.reset(0, false);
    step(0, 2);
    require(refreshes == 2 && saves == 0 && execution.vm().counter(0) == 10,
            "Game reset preserved the previous command or timer.");
    require(execution.reset(0, true) == 0, "Save loading counted startup scripts.");
    require(execution.state(0) == State::locked && execution.state(2) == State::locked,
            "Save loading activated default new-game startup scripts.");
    require(execution.reset(0, true, 1) == 0, "Explicit startup counted its selected script.");
    require(execution.state(0) == State::locked && execution.state(1) == State::active &&
            execution.state(2) == State::locked, "Explicit startup did not activate just its selected script.");
    require(execution.reset(0, false, 1) == 0, "Explicit new-game startup counted opcode-4 scripts.");
    bool outside = false;
    try { execution.reset(0, false, 3); } catch (const std::out_of_range&) { outside = true; }
    require(outside, "Reset accepted a startup script outside the loaded scripts.");
}

void verifyScriptTick()
{
    RetailScriptExecution execution({
        {{60, scriptWord(0)}},
        {{3, scriptWord(0)}, {1, scriptWord(2)}, {60, scriptWord(1)}},
        {{60, scriptWord(2)}}
    });
    using State = RetailScriptState;
    std::vector<uint32_t> visited;
    int saves = 0, refreshes = 0;
    const auto tick = [&] {
        execution.tick(16, 0, noDispatch, [&] { ++refreshes; }, [&] { ++saves; }, false, nullptr,
                       [&](const CityAudioCue& cue) { visited.push_back(cue.soundId); });
    };
    execution.unlock(1, -1, 0);
    tick();
    require(visited == std::vector<uint32_t>{2} && refreshes == 3 && saves == 0 &&
            execution.state(0) == State::active && execution.state(1) == State::active,
            "Script tick missed a newly active later script or reran an earlier index.");
    tick();
    require(visited == std::vector<uint32_t>{2, 0, 1} && saves == 2 && refreshes == 5,
            "Script tick did not finish the earlier script and resume the parent in index order.");
}

void verifyWantedEscape()
{
    RetailWantedState wanted;
    RetailWantedTestHost host;
    wanted.bindHost(&host);
    wanted.setLevel(2);
    wanted.setPursuers(1);
    if (wanted.update(20000) || wanted.escaping())
        throw std::runtime_error("Wanted level dropped during active pursuit.");
    wanted.setPursuers(0);
    wanted.update(0);
    wanted.update(10000);
    if (wanted.escaping() || wanted.update(0) || !wanted.escaping())
        throw std::runtime_error("Wanted level did not begin blinking on the retail tick.");
    wanted.setPursuers(1);
    if (wanted.update(5000) || wanted.escaping() || wanted.level() != 2)
        throw std::runtime_error("Renewed pursuit did not reset the wanted timer.");
    wanted.setPursuers(0);
    for (int32_t expected = 1; expected >= 0; --expected) {
        wanted.update(0);
        wanted.update(10000);
        wanted.update(0);
        if (!wanted.escaping() || wanted.update(5000) || !wanted.update(0) ||
            wanted.level() != expected || wanted.escaping())
            throw std::runtime_error("Wanted level did not drop one star after the retail escape delay.");
    }
}

void verifyCinematicCommands()
{
    RetailScriptExecution execution({{{15, {}}, {16, {}}, {17, {}}, {18, {}}}});
    using Phase = RetailCinematicPhase;
    auto phase = Phase::gameplay;
    std::vector<Phase> requests;
    int refreshes = 0, saves = 0;
    RetailMissionHooks mission{nullptr, {}, {}, [&] { return phase; },
        [&](Phase requested, bool skip) {
            requests.push_back(requested);
            phase = skip && requested == Phase::leavingStartup ? Phase::gameplay : requested;
        }};
    mission.menuDepth = [] { return 0; };
    mission.missionState = [] { return 0; };
    mission.playerScriptedMovement = [] { return false; };
    RetailTravelHooks travel;
    travel.occupiedVehicle = [] { return std::string_view{}; };
    const auto tick = [&](bool skip = false) {
        execution.tick(16, 0, noDispatch, [&] { ++refreshes; }, [&] { ++saves; }, skip, &travel, {}, &mission);
    };
    execution.unlock(0, -1, 0);
    tick();
    tick();
    require(requests == std::vector{Phase::enteringMission} && refreshes == 0,
            "Cinematic entry advanced before the transition or requested it twice.");
    phase = Phase::mission;
    tick();
    require(requests.back() == Phase::leavingMission && refreshes == 1 && saves == 0,
            "Cinematic exit did not wait for gameplay.");
    phase = Phase::gameplay;
    tick(true);
    require(requests.back() == Phase::enteringStartup && refreshes == 2 && saves == 0,
            "A skip request outside a cinematic changed the startup entry.");
    phase = Phase::startup;
    tick(true);
    require(requests == std::vector{Phase::enteringMission, Phase::leavingMission, Phase::enteringStartup,
                                    Phase::leavingStartup, Phase::gameplay} &&
            phase == Phase::gameplay && refreshes == 4 && saves == 1 &&
            !execution.vm().areBlockingCommandsSkipped(),
            "Skipping the startup cinematic did not leave through states 6 and 0 and resume blocking commands.");
}

void verifyScriptCameras()
{
    RetailScriptExecution execution({{{12, {0, 0, 0, 3, 'C', 'a', 'm', 0, 0, 1, 244}},
                                      {13, {0, 0, 3, 232}}}});
    std::vector<CityScriptCamera> cameras;
    RetailMissionHooks mission{};
    bool cinematic = false;
    mission.selectCamera = [&](const CityScriptCamera& camera) { cameras.push_back(camera); };
    mission.cinematicPhase = [&] { return cinematic ? RetailCinematicPhase::mission : RetailCinematicPhase::gameplay; };
    mission.missionState = [] { return 0; };
    RetailTravelHooks travel;
    travel.occupiedVehicle = [] { return std::string_view{}; };
    const auto run = [&](bool skip) {
        cinematic = skip;
        execution.unlock(0, -1, 0);
        execution.tick(16, 0, noDispatch, [] {}, [] {}, skip, &travel, {}, &mission);
    };
    run(false);
    run(true);
    require(cameras.size() == 4 && cameras[0].scene == "Cam" && cameras[0].transitionMs == 500 &&
            !cameras[1].scene && cameras[1].transitionMs == 1000 &&
            cameras[2].scene == "Cam" && cameras[2].transitionMs == 0 &&
            !cameras[3].scene && cameras[3].transitionMs == 1000,
            "Script camera selection, blend timing, or skip behavior changed.");
}

void verifyScriptFades()
{
    require(retailMissionRevealBrightness(0) == 0 && retailMissionRevealBrightness(500) == 128.f / 255 &&
            retailMissionRevealBrightness(1000) == 1 && retailMissionRevealBrightness(1500) == 1,
            "Mission reveal did not preserve its one-second duration or integer alpha.");
    RetailScriptExecution execution({{{41, {0, 0, 0, 10}}, {42, {0, 0, 0, 10}}}});
    std::vector<uint8_t> opacity;
    RetailMissionHooks mission{};
    mission.setFadeOpacity = [&](uint8_t alpha) { opacity.push_back(alpha); };
    // In a cinematic the fades only lock controls (never unlock), which the native already has.
    bindSkippableCinematic(mission);
    mission.controlsLocked = [] { return true; };
    int saves = 0;
    const auto tick = [&](int32_t elapsed, bool skip = false) {
        execution.tick(elapsed, 0, noDispatch, [] {}, [&] { ++saves; }, skip, nullptr, {}, &mission);
    };
    execution.unlock(0, -1, 0);
    tick(8);
    tick(5);
    tick(10);
    require(opacity == std::vector<uint8_t>{255, 127, 0} && saves == 0,
            "FadeIn consumed its entry tick, rounded alpha incorrectly, or advanced early.");
    tick(0);
    require(opacity == std::vector<uint8_t>{255, 127, 0, 0} && execution.worldFields().missionSkipFade == false,
            "FadeOut did not start transparent after FadeIn completed.");
    tick(5);
    require(opacity.back() == 128 && saves == 0, "FadeOut half opacity or timing changed.");
    tick(0, true);
    require(opacity.back() == 255 && saves == 1 && execution.worldFields().missionSkipFade,
            "Skipping FadeOut did not finish opaque.");
}

void verifyScriptActors()
{
    const std::vector<uint8_t> markerAndActor{0, 0, 0, 4, 'G', 'a', 't', 'e', 0, 0, 0, 1, 'P'};
    RetailScriptExecution execution({{{21, markerAndActor}, {24, markerAndActor},
        {6, {0, 0, 0, 1, 'A', 0, 0, 0, 1, 'P'}},
        {7, {0, 0, 0, 1, 'A', 0, 0, 0, 1, 'B', 0, 0, 0, 1, 'P'}},
        {22, {0, 0, 0, 1, 'P'}}}});
    auto objects = scriptObjects({{"Gate", 10}, {"P", 5}});
    objects.objects.at("Gate").position = {0, 0, 0};
    RetailTravelHooks travel;
    travel.objects = &objects;
    travel.objectPosition = [](std::string_view name) -> std::optional<std::array<float, 3>> {
        if (name == "P") return std::array<float, 3>{500, 0, 0};
        return std::nullopt;
    };
    using Action = CityScriptActorAction;
    std::vector<Action> placements;
    std::vector<std::optional<std::string>> loops;
    RetailMissionHooks mission{};
    mission.placeActor = [&](const CityScriptActorPlacement& placement) {
        require(placement.actor == "P" && placement.marker == (placement.action == Action::disable ? "" : "Gate"),
                "Actor command decoded its marker and actor in the wrong order.");
        placements.push_back(placement.action);
    };
    mission.animateActor = [&](const CityScriptActorAnimation& animation) {
        require(animation.actor == "P" && animation.first == "A" && placements.size() == 2,
                "Script animation decoded incorrectly or ran before actor placement.");
        loops.push_back(animation.loop);
    };
    execution.unlock(0, -1, 0);
    execution.tick(16, 0, noDispatch, [] {}, [] {}, false, &travel, {}, &mission);
    require(placements == decltype(placements){Action::enable, Action::moveTo, Action::disable} &&
            loops == decltype(loops){std::nullopt, std::string("B")} &&
            execution.state(0) == RetailScriptState::locked,
            "Script actor placement and animation commands did not all dispatch.");
}

void verifyMissionStart()
{
    RetailScriptExecution scripts({
        {{64, {0, 0, 0, 4, 'G', 'a', 't', 'e'}}},
        {{65, {0, 0, 0, 7}}, {67, {}}},
        {{57, {0, 0, 0, 20}}}
    });
    using State = RetailScriptState;
    auto objects = scriptObjects({{"Gate", 6}});
    unsigned activated = 0, released = 0, finished = 0;
    RetailTravelHooks travel;
    travel.objects = &objects;
    travel.setActive = [&](std::string_view name, bool enabled) {
        require(name == "Gate", "MissionStart released the wrong checkpoint.");
        if (enabled) ++activated;
        else ++released;
    };
    travel.occupiedVehicle = [] { return std::string_view{}; };
    travel.objectPosition = [](std::string_view name) -> std::optional<std::array<float, 3>> {
        if (name == "Player") return std::array<float, 3>{1000, 0, 0};
        return std::nullopt;
    };
    int32_t phase = 0;
    bool cinematic = false;
    std::vector<int32_t> durations;
    RetailMissionHooks mission{};
    mission.missionState = [&] { return phase; };
    mission.menuDepth = [] { return 0; };
    mission.wantedLevel = [] { return 0; };
    mission.cinematicPhase = [&] { return cinematic ? RetailCinematicPhase::mission : RetailCinematicPhase::gameplay; };
    mission.startMission = [&](uint32_t id, int32_t duration) {
        require(id == 7, "MissionStart decoded the wrong mission index.");
        durations.push_back(duration);
        phase = 1;
    };
    mission.finishMission = [&] { ++finished; phase = 0; };
    const auto step = [&](uint32_t id, int32_t context, bool skip = false) {
        scripts.execute(id, 16, context, noDispatch, [] {}, [] {}, skip, &travel, {}, &mission);
    };
    scripts.unlock(0, -1, 0);
    scripts.unlock(1, -1, 0);
    scripts.unlock(2, -1, 1);
    step(0, 0);
    step(1, 0);
    step(1, 0);
    require(activated == 1 && released == 1 && durations == std::vector<int32_t>{-1} &&
            scripts.state(0) == State::frozen && scripts.state(1) == State::active &&
            scripts.state(2) == State::active && finished == 0,
            "MissionStart repeated, advanced early, or froze the wrong scripts.");
    phase = 3;
    step(1, 0);
    require(scripts.state(0) == State::active && scripts.state(1) == State::locked && finished == 1,
            "Mission aborted its transition or failed to resume the checkpoint script.");
    scripts.unlock(1, -1, 0);
    cinematic = true;
    step(1, 0, true);
    require(durations == std::vector<int32_t>{-1, 0} && finished == 2,
            "Skipped MissionStart did not use a zero-duration title and advance.");
}

void verifyScriptDialogueAndWeaponHud()
{
    RetailScriptExecution scripts({{{80, {0, 0, 0, 0}},
        {56, {0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0x40, 2}}, {81, {}}}});
    unsigned cleared = 0, saved = 0;
    int32_t weaponManagerLimit = 0;
    std::vector<int32_t> hudLimits;
    bool cinematic = false;
    RetailMissionHooks mission{};
    mission.clearDialogue = [&] { ++cleared; };
    mission.limitHudWeapon = [&](int32_t limit) { hudLimits.push_back(limit); };
    mission.weaponManagerLimit = [&] { return weaponManagerLimit; };
    mission.cinematicPhase = [&] { return cinematic ? RetailCinematicPhase::mission : RetailCinematicPhase::gameplay; };
    mission.missionState = [] { return 0; };
    const auto tick = [&](bool skip = false) {
        scripts.tick(16, 0, noDispatch, [] {}, [&] { ++saved; }, skip, nullptr, {}, &mission);
    };
    scripts.unlock(0, -1, 0);
    // A played Dialog reads the MenuManager dialog text slot and layout, which no native hook backs.
    require(unboundMessage([&] { tick(); }) ==
                "unbound host: MenuManager::getTextId 0x002e3f31 [script 0 opcode 56 record 1]" &&
                hudLimits == std::vector<int32_t>{0} && saved == 0,
            "Dialog did not report its unbound MenuManager text slot.");
    cinematic = true;
    tick(true);
    require(cleared == 1 && saved == 1 && hudLimits == std::vector<int32_t>{0, -1},
            "Skipped Dialog did not clear, or the weapon HUD limit was not released.");
    weaponManagerLimit = -1;
    scripts.unlock(0, -1, 0);
    tick(true);
    require(cleared == 2 && saved == 2 && hudLimits == std::vector<int32_t>{0, -1, 0},
            "Skipped Dialog or an already-unlimited weapon HUD changed.");
}

void verifyWaitStolen()
{
    const CityScriptCommand wait{89, {0, 0, 0, 4, 'C', 'a', 'r', 's'}};
    RetailScriptExecution scripts(CityScriptProgram{{wait}});
    auto objects = scriptObjects({{"Cars", 3}});
    std::string occupied;
    std::vector<bool> tracking;
    unsigned moved = 0;
    bool cinematic = false;
    RetailTravelHooks travel;
    travel.objects = &objects;
    travel.occupiedVehicle = [&]() -> std::string_view { return occupied; };
    travel.trackVehicle = [&](std::string_view name, bool visible) {
        require(name == "Cars", "WaitStolen highlighted the wrong vehicle.");
        tracking.push_back(visible);
    };
    travel.vehicleExploding = [](std::string_view) { return false; };
    RetailMissionHooks mission;
    mission.placeActor = [&](const CityScriptActorPlacement& placement) {
        require(placement.action == CityScriptActorAction::moveTo && placement.actor == "Player" &&
                placement.marker == "Cars", "Skipped WaitStolen did not move the player to the vehicle.");
        ++moved;
    };
    mission.cinematicPhase = [&] { return cinematic ? RetailCinematicPhase::mission : RetailCinematicPhase::gameplay; };
    mission.missionState = [] { return 0; };
    const auto tick = [&](bool skip = false) {
        scripts.tick(16, 0, noDispatch, [] {}, [] {}, skip, &travel, {}, &mission);
    };
    scripts.unlock(0, -1, 0);
    tick();
    occupied = "cars";
    tick();
    require(tracking == std::vector<bool>{true} && scripts.state(0) == RetailScriptState::active,
            "WaitStolen accepted the wrong vehicle or republished the marker.");
    occupied = "Cars";
    tick();
    require(tracking == std::vector<bool>{true, false} && scripts.state(0) == RetailScriptState::locked,
            "Entering the named vehicle did not clear WaitStolen.");
    scripts.unlock(0, -1, 0);
    occupied.clear();
    cinematic = true;
    tick(true);
    require(tracking.size() == 2 && moved == 1 && scripts.state(0) == RetailScriptState::locked,
            "Skipping WaitStolen activated a vehicle marker or did not move the player.");
}

// OG-425 review: CityVehiclePose::updateLights (the brake / reverse light pairs Vehicle::UpdatePhysic selects) stays
// the default path's light owner; its checks move here from the removed scaffold drive test (driveAndReverse).
void verifyVehicleLights()
{
    CityVehiclePose vehicle{{0, 0, 0}, 0};
    vehicle.speed = 100;
    vehicle.updateLights(true);
    require(vehicle.lightEffects == std::array{true, false}, "Forward braking did not select the first pair of lights.");
    require(vehicle.lightTimeMs == 0, "Selecting a light pair did not restart its timeline.");
    vehicle.speed = 0;
    vehicle.updateLights(true, 20);
    require(vehicle.lightEffects == std::array{true, false},
            "Holding the brake at rest did not retain the selected light pair.");
    require(vehicle.lightTimeMs == 20, "A retained light pair did not advance its timeline.");
    vehicle.updateLights(false, 20);
    require(vehicle.lightEffects == std::array{false, false}, "Releasing the brake did not hide both pairs of lights.");
    require(vehicle.lightTimeMs == 0, "Brake release did not reset the light timeline.");
    vehicle.speed = -100;
    vehicle.updateLights(true);
    require(vehicle.lightEffects == std::array{false, true},
            "Reversing with the brake held did not select the second pair of lights.");
    vehicle.rearDeformation = 1.f;
    vehicle.speed = 100;
    vehicle.updateLights(true);
    require(vehicle.lightEffects == std::array{false, true}, "The rear deformation gate did not retain the previous pair.");
    vehicle.updateLights(false);
    vehicle.updateLights(true);
    require(vehicle.lightEffects == std::array{false, false},
            "A deformed rear activated a light pair after brake release.");
}

void walkAndSlide()
{
    CityOpening world;
    world.runSpeed = 140;
    CityActor player{};
    player.name = "Player";
    player.position = {-150, 0, 0};
    world.actors.push_back(player);
    auto terrain = flatTerrain();
    terrain.walls = {
        {{{0, -2000, 0}, {0, 2000, 0}, {0, 2000, 200}}},
        {{{0, -2000, 0}, {0, 2000, 200}, {0, -2000, 200}}}
    };

    CityPlayback playback;
    for (int i = 0; i < 100; ++i) playback.walk(world, terrain, {-1, 0}, 20, {0, -1, 0});
    const auto atWall = playback.player->position;
    require(atWall[0] <= -28 && atWall[0] > -32, "Player crossed or stopped too far from a wall.");

    for (int i = 0; i < 20; ++i) playback.walk(world, terrain, {-1, 1}, 20, {0, -1, 0});
    require(playback.player->position[0] <= -28 && playback.player->position[1] < -30,
            "Player could not slide along a wall.");

    for (auto& wall : terrain.walls)
        for (auto& vertex : wall) vertex[2] -= 250;
    for (int i = 0; i < 40; ++i) playback.walk(world, terrain, {-1, 0}, 20, {0, -1, 0});
    require(playback.player->position[0] > 0, "Obstacle below the deck blocked movement.");
}

void poseRetailDoor(const std::filesystem::path& root)
{
    ResourceFileSystem assets(root);
    const auto inventory = auditCityScripts(assets);
    const auto program = loadCityScriptProgram(assets);
    RetailScriptExecution scripts(program);
    std::array<size_t, 4> movementCounts{};
    for (const auto& script : program) {
        for (const auto& command : script) {
            if (command.opcode != 25 && command.opcode != 26 && command.opcode != 34 && command.opcode != 35) continue;
            const auto cue = decodeCityScriptActorMovement(command);
            ++movementCounts.at(static_cast<size_t>(cue.action));
        }
    }
    // Action order walkTo, runTo, runPath (35, 36 commands), walkPath (34, 12 commands).
    require(movementCounts == std::array<size_t, 4>{264, 161, 36, 12},
            "Retail actor destination/path command coverage changed.");
    std::cout << "473 retail actor movement commands validated.\n";
    using ScriptState = RetailScriptState;
    scripts.reset(0, false);
    require(inventory.chapterStarts == std::vector<uint32_t>{94, 32, 45, 48, 52, 67} &&
            scripts.state(94) == ScriptState::active && scripts.state(17) == ScriptState::locked,
            "Retail chapter startup data or default new-game activation changed.");
    std::vector<uint32_t> startupDispatch;
    unsigned startupRefreshes = 0;
    using Phase = RetailCinematicPhase;
    auto startupPhase = Phase::gameplay;
    std::vector<CityScriptCamera> startupCameras;
    std::vector<uint8_t> startupOpacity;
    std::vector<int32_t> startupAnimations;
    std::vector<std::pair<CityAudioAction, uint32_t>> startupAudio;
    unsigned startupSaves = 0;
    RetailMissionHooks startupMission{nullptr, {}, {}, [&] { return startupPhase; },
        [&](Phase phase, bool) { startupPhase = phase; },
        [&](const CityScriptCamera& camera) { startupCameras.push_back(camera); },
        [&](uint8_t opacity) { startupOpacity.push_back(opacity); },
        [&](int32_t animation) { startupAnimations.push_back(animation); }};
    startupMission.missionState = [] { return 0; };
    startupMission.menuDepth = [] { return 0; };
    startupMission.controlsLocked = [] { return true; };
    startupMission.playerScriptedMovement = [] { return false; };
    RetailTravelHooks startupTravel;
    startupTravel.occupiedVehicle = [] { return std::string_view{}; };
    const auto tickStartup = [&] { scripts.tick(16, 0, [&](const CityScriptCommand& command, int32_t) {
        startupDispatch.push_back(command.opcode);
        return false;
    }, [&] { ++startupRefreshes; }, [&] { ++startupSaves; }, false, &startupTravel,
        [&](const CityAudioCue& cue) { startupAudio.emplace_back(cue.action, cue.soundId); },
        &startupMission); };
    tickStartup();
    require(startupDispatch.empty() && startupRefreshes == 1 && startupPhase == Phase::enteringStartup,
            "Retail startup did not request its cinematic transition.");
    startupPhase = Phase::startup;
    tickStartup();
    require(startupDispatch.empty() && startupRefreshes == 5 &&
            startupCameras.size() == 2 && startupCameras[0].scene == "SceneCamera_C2M0_08" &&
            startupCameras[0].transitionMs == 0 && startupCameras[1].scene == "SceneCamera_C2M0_07" &&
            startupCameras[1].transitionMs == 20000,
            "Retail startup did not dispatch its two scene cameras in authored order.");
    for (int frame = 0; frame < 2500 && scripts.state(94) == ScriptState::active; ++frame) {
        if (startupPhase == Phase::leavingStartup) startupPhase = Phase::gameplay;
        tickStartup();
    }
    require(startupDispatch.empty() && startupRefreshes == 15 && startupSaves == 1 &&
            scripts.state(94) == ScriptState::locked && scripts.state(17) == ScriptState::active &&
            startupAnimations == std::vector<int32_t>{1, -1} &&
            startupAudio == decltype(startupAudio){{CityAudioAction::playOnce, 4}, {CityAudioAction::stop, 4}} &&
            !startupOpacity.empty() && startupOpacity.front() == 255 && startupOpacity.back() == 255,
            "Retail startup failed to reach the scripted handoff with its fade, sound, and animation commands.");
    int32_t openingMissionState = 0;
    std::optional<uint32_t> openingMissionId;
    auto openingHost = startupMission;
    openingHost.controlsLocked = [] { return false; };
    openingHost.missionState = [&] { return openingMissionState; };
    openingHost.startMission = [&](uint32_t id, int32_t duration) {
        require(duration == -1, "Retail mission did not request its default title duration.");
        openingMissionId = id;
        openingMissionState = 1;
    };
    scripts.tick(16, 0, [](const CityScriptCommand&, int32_t) -> bool {
        throw std::runtime_error("Retail opening advanced past the mission title gate.");
    }, [] {}, [] {}, false, &startupTravel, {}, &openingHost);
    require(openingMissionId == 0 && openingMissionState == 1 && startupPhase == Phase::gameplay,
            "Script 17 did not start retail mission 0 and wait for its title.");
    for (const auto id : inventory.chapterStarts) {
        scripts.reset(0, false, id);
        require(scripts.state(id) == ScriptState::active, "Retail chapter startup could not be activated.");
    }
    if (const std::unique_ptr<IFileStream> save(assets.openResource(retailSaveFilename)); save) {
        scripts.reset(0, true);
        scripts.restoreUnlocks(readRetailSave(*save), 0);
        require(scripts.state(17) == ScriptState::active && scripts.state(94) == ScriptState::locked,
                "Supplied retail save did not restore script 17 in place of new-game startup.");
    }
    const auto city = loadCityAssets(assets);
    require(!city.spawnGroups.empty(), "Retail spawn group table was empty.");
    CitySpawnPool retailPool(city.spawnGroups);
    CityDrawData ambientGeometry;
    CityAnimationLibraries libraries(assets); // OG-389: the load's one owner, as the renderer's load passes it
    const auto ambientMeshes = appendCitySpawnMeshes(ambientGeometry, city, retailPool, assets, libraries);
    require(ambientMeshes.size() == retailPool.capacity() && ambientGeometry.skins.empty(),
            "Ambient meshes did not retain their own skin ranges.");
    size_t animatedSlots = 0;
    for (size_t slot = 0; slot < ambientMeshes.size(); ++slot) {
        if (city.spawnMetatypes.at(retailPool.metatype(slot)).objectType != 5) continue;
        const auto& mesh = ambientMeshes[slot];
        require(mesh.actor->fightIdle && !mesh.skins.empty(), "Missing retail idle clip or ambient skin.");
        const double duration = mesh.actor->fightIdle->durationMs;
        require(duration > 0, "Retail ambient idle clip has no duration.");
        std::vector<CityVertex> first(mesh.source.size()), middle(mesh.source.size()), loop(mesh.source.size());
        poseCitySpawnMesh(mesh, {500, 500, 30}, {0, 0, 45}, 0, first.data());
        poseCitySpawnMesh(mesh, {500, 500, 30}, {0, 0, 45}, duration * 0.37, middle.data());
        poseCitySpawnMesh(mesh, {500, 500, 30}, {0, 0, 45}, duration, loop.data());
        const auto samePosition = [](const CityVertex& a, const CityVertex& b) { return a.position == b.position; };
        require(!std::equal(first.begin(), first.end(), middle.begin(), samePosition) &&
                std::equal(first.begin(), first.end(), loop.begin(), samePosition),
                "Retail ambient idle did not deform the mesh and loop at the clip boundary.");
        ++animatedSlots;
    }
    require(animatedSlots > 0, "The retail spawn pool has no animated character slots.");
    {
        // OG-332: every SpawnPoint car metatype as the player's car: Vehicle::Load's Structs::Car fields over the
        // spawn model and the player's car clips (Vehicle::isLowVehicle over Car text +108).
        std::map<uint8_t, const CityActor*> spawnActors;
        size_t carMetatypes = 0;
        for (size_t slot = 0; slot < ambientMeshes.size(); ++slot)
            spawnActors.emplace(retailPool.metatype(slot), ambientMeshes[slot].actor.get());
        for (const auto& [id, actor] : spawnActors) carMetatypes += city.spawnMetatypes.at(id).objectType == 3;
        const auto playerModel = loadCityScene(assets, "./char_pthug.bdae");
        const auto cars = loadCitySpawnCars(assets, city, spawnActors, playerModel, libraries);
        require(carMetatypes > 0 && cars.size() == carMetatypes, "Not every SpawnPoint car metatype has a player car binding.");
        for (const auto& [id, car] : cars) {
            const auto record = readCityVehicleDefinition(city.metatypes.records.at(id));
            const auto& spawn = *spawnActors.at(id);
            require(car.actor.name == spawn.name && car.actor.scale == spawn.scale && !car.actor.fightIdle,
                    "A SpawnPoint car binding is not its spawn model.");
            require(car.actor.vehicleHealth == record.vehicleWords[(128 - 72) / 4] &&
                    car.actor.vehicleMaxHealth == record.vehicleWords[(156 - 72) / 4],
                    "A SpawnPoint car binding did not take Vehicle::Load's health words.");
            const bool low = retailVehicleEnterAnimIsLow(record.textFields.at(108));
            require(car.seated && car.seated->name == (low ? "car_seated_idle_low" : "car_seated_idle_hi") && car.clips,
                    "A SpawnPoint car binding has no seated clip for its enterAnim height.");
            for (size_t side = 0; side < 2; ++side) {
                const auto& clips = (*car.clips)[side];
                require(clips.open.durationMs > 0 && clips.enter.durationMs > 0 && clips.close.durationMs > 0 &&
                        clips.exit.durationMs > 0, "A SpawnPoint car binding has an empty player car clip.");
                require(record.textFields.at(side == 0 ? 132 : 172).empty() == car.actor.doorClips[side].empty(),
                        "A SpawnPoint car binding did not load its Car door library.");
            }
        }
    }
    for (const auto metatype : {38, 48, 161}) {
        std::array<std::optional<size_t>, 3> police{};
        for (auto& slot : police) slot = retailPool.acquire(static_cast<uint8_t>(metatype));
        require(police[0] && police[1] && police[2] && !retailPool.acquire(static_cast<uint8_t>(metatype)),
                "An authored police metatype did not resolve to exactly three spawn slots.");
        for (const auto slot : police) require(retailPool.release(*slot), "Could not release a retail police slot.");
    }
    for (const auto& district : city.districts) {
        for (const auto& point : district.spawnPoints) {
            const auto& group = city.spawnGroups.at(point.group);
            require(group.objectType == point.objectType && group.metatypes.size() == point.values.size() &&
                    std::equal(group.metatypes.begin(), group.metatypes.end(), point.values.begin()),
                    "Retail spawn point did not bind to its authored group.");
            require(group.choose(0) == group.metatypes.front() &&
                    group.choose(static_cast<uint32_t>(group.metatypes.size() * 2 - 1)) == group.metatypes.back(),
                    "Retail spawn group modulo selection changed.");
        }
    }
    const auto opening = loadCityOpening(assets, city, RetailLanguage::english, libraries);
    require(opening.walk.name == "move_walk" && opening.run.name == "move_run" &&
                opening.walk.source && opening.walk.source->index == 202 &&
                opening.run.source && opening.run.source->index == 188 &&
                opening.runSpeed > opening.walkSpeed && opening.walkSpeed > 0,
            "Retail interactive running and cinematic walking do not retain their distinct original clips/speeds.");
    std::cout << "Player locomotion: run " << opening.runSpeed << " cm/s, cinematic walk "
              << opening.walkSpeed << " cm/s.\n";
    {
        // OG-439: the melee AI's Character animation ids are anim_ingame.bdae clip indices (41
        // civil_man_walk_to_idle is NPC::Stop's getSpecificAnimation(212) in context 1).
        const auto fighter = std::find_if(opening.actors.begin(), opening.actors.end(), [](const CityActor& actor) {
            return actor.payphoneOnly && actor.npcRecord && !actor.combatClips.empty();
        });
        require(fighter != opening.actors.end(), "No retail fight NPC carries the melee clips.");
        for (const auto& [id, name] : cityMeleeClipNames) {
            const auto clip = fighter->combatClips.find(id);
            require(clip != fighter->combatClips.end() && clip->second.source &&
                        clip->second.source->index == uint32_t(id) && clip->second.name == name,
                    "A melee clip is not the anim_ingame.bdae clip of its Character animation id.");
        }
    }
    require(opening.heightMap.meshes.size() == 1, "Retail opening heightmap mesh changed.");
    const auto& heightMesh = opening.heightMap.meshes.front();
    const auto& openingPoints = city.districts.at(opening.district).spawnPoints;
    require(!openingPoints.empty(), "Missing retail opening spawn points.");
    size_t linkedTriangles = 0, totalSpawns = 0;
    for (const auto& district : city.districts) {
        totalSpawns += district.spawnPoints.size();
        for (const auto& point : district.spawnPoints)
            linkedTriangles += point.terrainTriangle(heightMesh).has_value();
    }
    std::cout << linkedTriangles << '/' << totalSpawns << " world spawn terrain links resolved.\n";
    require(linkedTriangles == totalSpawns, "Retail spawn point had an invalid world terrain triangle.");
    size_t roadFlagCount = 0, movingPoints = 0;
    using Material = CityNavigation::Material;
    const auto& navigation = opening.navigation;
    require(navigation.materialBuffers.at(static_cast<size_t>(Material::road)) == 1 &&
            navigation.materialBuffers.at(static_cast<size_t>(Material::cliff)) == 3 &&
            navigation.cliffVertexKeys.size() == 14542 && navigation.cliffTriangles.size() == 15156,
            "Retail navigation material or cliff tables changed.");
    size_t cliffFaces = 0, cliffVertices = 0;
    for (size_t vertex = 0; vertex < heightMesh.positions.size(); ++vertex) {
        const auto faces = navigation.cliffFaces(static_cast<uint16_t>(vertex));
        cliffVertices += !faces.empty();
        cliffFaces += faces.size();
        for (const auto face : faces)
            require(face.vertices(heightMesh).has_value(), "A retail cliff face did not resolve.");
    }
    require(cliffVertices == 3850 && cliffFaces == 15156, "Retail cliff face links changed.");
    std::cout << cliffFaces << " cliff face links across " << cliffVertices << " heightmap vertices.\n";
    size_t overlapCount = 0;
    for (const auto& buffer : navigation.buffers)
        for (const auto& overlaps : buffer.overlaps) overlapCount += overlaps.size();
    require(overlapCount == 27472, "Retail navigation overlap table changed.");
    std::cout << overlapCount << " retail navigation overlap links resolved.\n";
    size_t edgeLinks = 0, boundaryEdges = 0, waypoints = 0;
    for (size_t buffer = 0; buffer < navigation.buffers.size(); ++buffer) {
        for (size_t triangle = 0; triangle < navigation.buffers[buffer].roadFlags.size(); ++triangle) {
            const CityNavigation::TriangleRef source{static_cast<uint16_t>(buffer),
                                                     static_cast<uint16_t>(triangle * 3)};
            for (size_t edge = 0; edge < 3; ++edge) {
                const auto target = navigation.neighbor(source, edge);
                edgeLinks += target.has_value();
                boundaryEdges += !target;
                if (target) waypoints += CityNavigation::edgeWaypoint(heightMesh, source, *target, {}).has_value();
            }
        }
    }
    require(edgeLinks && boundaryEdges && !navigation.neighbor({0, 1}, 0),
            "Retail navigation edge links or boundary sentinel changed.");
    std::cout << edgeLinks << " retail navigation edge links, " << boundaryEdges << " boundaries.\n";
    require(waypoints > 0 && waypoints <= edgeLinks, "Retail navigation edge waypoints were unavailable.");
    std::vector<CityNavigation::TriangleRef> movingTriangles;
    for (const auto& point : openingPoints)
        if (point.objectType == 3) movingTriangles.push_back({point.terrainBuffer, point.terrainIndexOffset});
    require(movingTriangles.size() > 1, "Missing retail moving spawn endpoints.");
    const auto spawnRoute = navigation.findRoute(heightMesh, movingTriangles.front(), movingTriangles.back());
    require(spawnRoute.size() > 2 && spawnRoute.front().indexOffset == movingTriangles.front().indexOffset &&
            spawnRoute.back().indexOffset == movingTriangles.back().indexOffset,
            "Could not find a route between retail moving spawn points.");
    for (size_t i = 1; i < spawnRoute.size(); ++i)
        require(CityNavigation::edgeWaypoint(heightMesh, spawnRoute[i - 1], spawnRoute[i], {}).has_value(),
                "Retail route included a transition without an edge waypoint.");
    require(navigation.findRoute(heightMesh, {0, 1}, movingTriangles.back()).empty(),
            "Route accepted an unaligned triangle offset.");
    std::cout << spawnRoute.size() << " triangles in retail spawn-point route.\n";
    std::cout << waypoints << '/' << edgeLinks << " retail edge links yielded shared-vertex waypoints.\n";
    std::set<unsigned> roadSpeeds;
    for (const auto& buffer : opening.navigation.buffers) roadFlagCount += buffer.roadFlags.size();
    for (const auto& district : city.districts) {
        for (const auto& point : district.spawnPoints) {
            if (point.objectType != 3) continue;
            const auto flags = opening.navigation.roadFlags(point);
            require(flags.has_value(), "Moving spawn point had no world road flag.");
            roadSpeeds.insert(*flags >> 6);
            ++movingPoints;
        }
    }
    require(movingPoints > 0 && roadFlagCount > movingPoints && !roadSpeeds.empty(),
            "Retail moving spawn road metadata was empty.");
    std::cout << roadFlagCount << " retail triangle flag bytes, " << movingPoints
              << " moving spawn points with road flags, " << roadSpeeds.size() << " speed codes.\n";
    const auto minimap = loadRetailMinimap(assets);
    const auto hud = loadRetailStatusHud(assets);
    // OG-162: the star blink is RetailHudWantedMeter (retail_wanted meterCases, WANTED.md).
    const auto& armor = hud.gauges[armorGauge];
    const auto& life = hud.gauges[lifeGauge];
    require(armor.layers[1].image.width == 171 && armor.layers[1].y == 17 &&
            armor.layers[2].x == 543 &&
            life.layers[1].image.width == 171 && life.layers[1].y == 8 &&
            std::any_of(armor.layers[1].image.bgra.begin(), armor.layers[1].image.bgra.end(),
                        [](uint32_t pixel) { return (pixel >> 24) != 0; }) &&
            std::any_of(life.layers[1].image.bgra.begin(), life.layers[1].image.bgra.end(),
                        [](uint32_t pixel) { return (pixel >> 24) != 0; }) &&
            retailGaugeFillLeft(171, 100, 200) == 86 && retailGaugeFillLeft(171, 200, 200) == 0 &&
            retailGaugeFillLeft(171, 0, 300) == 171, "Retail HUD gauge frames or integer fill clipping changed.");
    for (const auto& glyph : hud.cashGlyphs)
        require(std::any_of(glyph.bgra.begin(), glyph.bgra.end(), [](uint32_t pixel) { return pixel >> 24; }),
                "Retail cash glyph has no visible pixels.");
    require(formatRetailCash(0, RetailLanguage::english) == "$0" &&
            formatRetailCash(1234567, RetailLanguage::english) == "$1,234,567" &&
            formatRetailCash(9999, RetailLanguage::french) == "9999 $" &&
            formatRetailCash(10000, RetailLanguage::french) == "10 000 $" &&
            formatRetailCash(1234, RetailLanguage::german) == "1.234 $" &&
            formatRetailCash(1234, RetailLanguage::italian) == "1 234$" &&
            formatRetailCash(1234, RetailLanguage::japanese) == "1.234 $" &&
            formatRetailCash(12345, RetailLanguage::spanish) == "$12 345",
            "Retail cash currency placement or grouping changed.");
    RetailHealthBlink blink;
    blink.update(149, 499);
    require(!blink.hideFill, "Health fill blinked before 500 ms.");
    blink.update(149, 1);
    require(blink.hideFill, "Low health fill remained visible at 500 ms.");
    blink.update(149, 500);
    require(!blink.hideFill, "Low health fill did not return at 1000 ms.");
    blink.update(150, 500);
    require(!blink.hideFill, "Health fill blinked at the healthy threshold.");
    const auto benchLod = readCityLodGroup(loadCityScene(assets, "bench_wood_00.bdae"));
    require(benchLod.levels.size() == 3 && benchLod.select(1000.f * 1000) != benchLod.select(6000.f * 6000) &&
            !benchLod.select(7100.f * 7100), "Retail bench LOD thresholds did not decode.");
    const auto dealerSign = readCityLodGroup(loadCityScene(assets, "dale_deal_sign.bdae"));
    require(dealerSign.levels.size() == 3 && dealerSign.maximumSquared == 8000.f * 8000 &&
            dealerSign.select(8000.f * 8000).has_value() && !dealerSign.select(8001.f * 8001),
            "Retail dealer sign lost its adjacent LOD assignments.");
    require(opening.vehicleObjective && opening.vehicleObjective->icon == 46 &&
            minimap.checkpointAnimationId == 46 && opening.checkpoint,
            "WaitStolen highlight did not resolve to the retail minimap animation.");
    const auto factory = loadCityScene(assets, "s_factory_03.bdae");
    const auto factoryMesh = std::find_if(factory.meshes.begin(), factory.meshes.end(),
        [](const CityMesh& mesh) { return mesh.name == "s_factory_05-mesh"; });
    require(factoryMesh != factory.meshes.end() && !factoryMesh->colors.empty() &&
            factoryMesh->secondaryColors.size() == factoryMesh->positions.size() &&
            factoryMesh->colors.front() == std::array<float, 4>{1, 1, 1, 1} &&
            factoryMesh->secondaryColors.front() == std::array<float, 4>{68.f / 255, 56.f / 255, 56.f / 255, 1},
            "Factory mesh lost its distinct secondary BGRA vertex colors.");
    const auto suburbs = loadCityScene(assets, "suburbs_low.bdae");
    const auto suburbsMesh = std::find_if(suburbs.meshes.begin(), suburbs.meshes.end(),
        [](const CityMesh& mesh) { return mesh.name == "Object72-mesh"; });
    require(suburbsMesh != suburbs.meshes.end() && !suburbsMesh->auxiliaryTexCoords.empty() &&
            suburbsMesh->auxiliaryTexCoords.size() == suburbsMesh->positions.size() &&
            std::abs(suburbsMesh->auxiliaryTexCoords.front()[0] - 6216.0876f) < 0.002f &&
            std::abs(suburbsMesh->auxiliaryTexCoords.front()[1] - 2658.3771f) < 0.002f,
            "Suburbs mesh did not decode the distinct auxiliary texture coordinates.");
    const auto hospitalSign = loadCityScene(assets, "hospital_logo_00.bdae");
    const auto& hospitalMaterial = hospitalSign.materials.at("hospital_logo_00_mat");
    require(hospitalMaterial.mode == CityMaterialMode::alphaChannel && hospitalMaterial.texture == "props_alpha_02.tga" &&
            hospitalMaterial.additionalTextures.empty() && hospitalSign.images ==
                std::vector<std::string>{"props_alpha_02.tga", "props_alpha_01.tga"},
            "Hospital sampler selection confused an unused image-list entry with a bound texture.");
    require(loadCityScene(assets, "p_fire_00.bdae").materials.at("p_fire_00").mode == CityMaterialMode::additive &&
            loadCityScene(assets, "health_crate.bdae").materials.at("props_00").mode == CityMaterialMode::alphaChannel,
            "Retail fire additive precedence or health-crate opacity selection changed.");
    const auto parkingLight = loadCityScene(assets, "light_park_00.bdae");
    require(!parkingLight.meshes.empty() && parkingLight.meshes.front().colors.size() > 1 &&
            parkingLight.meshes.front().colors[1] == std::array<float, 4>{1, 1, 172.f / 255, 1},
            "Retail parking light lost literal primary RGBA color channels.");
    const auto& highlight = *opening.vehicleObjective;
    require(std::filesystem::path(highlight.model.path).filename() == "target_car.bdae" &&
            !highlight.model.nodes.empty() && highlight.animation.durationMs &&
            !highlight.animation.channels.empty(),
            "WaitStolen did not load the animated retail vehicle highlight.");
    CityPlayback approach;
    require(!approach.vehicleObjectivePosition(opening), "Vehicle marker was visible before the walking checkpoint.");
    approach.timeAfterCheckpointMs = opening.checkpoint->nextTutorial.startMs;
    require(approach.vehicleObjectivePosition(opening) == opening.actors.at(*opening.vehicleActor).position,
            "WaitStolen marker did not appear over the authored vehicle.");
    approach.vehicle = CityVehiclePose{{100, 200, 300}, 0};
    require(approach.vehicleObjectivePosition(opening) == approach.vehicle->position,
            "WaitStolen marker ignored the live vehicle position.");
    CityOpening staticOpening;
    staticOpening.district = opening.district;
    const auto staticCity = prepareCityView(city, staticOpening);
    require(staticCity.terrain.walls.size() > 100, "Retail external collision planes did not reach the world.");
    require(!staticCity.terrain.jumpRamps.empty(), "Retail jump surfaces did not reach the world.");
    std::cout << staticCity.terrain.jumpRamps.size() << " authored jump ramps.\n";
    std::cout << staticCity.terrain.walls.size() << " authored district collision-plane triangles.\n";
    size_t hospitalBindings = 0;
    for (const auto& district : city.districts)
        for (const auto& node : district.scene.nodes)
            for (const auto& instance : node.geometry) {
                if (std::filesystem::path(instance.sourcePath).filename() != "hospital_logo_00.bdae") continue;
                const auto& library = cityGeometryLibrary(city, district.scene, instance);
                const auto mesh = std::find_if(library.meshes.begin(), library.meshes.end(),
                    [&](const CityMesh& value) { return value.name == instance.meshName; });
                require(mesh != library.meshes.end(), "Placed hospital mesh is missing.");
                for (size_t buffer = 0; buffer < mesh->buffers.size(); ++buffer) {
                    const auto material = resolveCityMaterial(city, district.scene, library, instance, *mesh, buffer);
                    require(citySurfaceMaterialMode(material, true) == CityMaterialMode::alphaChannel &&
                            material.texture == "props_alpha_02.tga" && material.additionalTextures.empty(),
                            "Actual placed hospital material did not retain its indexed alpha-channel binding.");
                    ++hospitalBindings;
                }
            }
    require(hospitalBindings, "Retail fixture did not resolve a placed hospital instance.");
    auto markerDraw = prepareCityView(city, opening);
    size_t hospitalSurfaces = 0, shadowSurfaces = 0;
    for (const auto& surface : markerDraw.surfaces) {
        require(surface.node != nullptr, "A rendered mesh buffer lost its original node sorting metadata.");
        shadowSurfaces += surface.node->renderingLayer == 1;
        if (surface.texture == "props_alpha_02.tga" && surface.materialMode == CityMaterialMode::alphaChannel &&
            surface.additionalTextures.empty()) {
            require(surface.materialMode == CityMaterialMode::alphaChannel && surface.tintAndCutoff[3] == 0,
                    "Resolved placed hospital surfaces must use alpha-channel blending, not alpha-reference.");
            ++hospitalSurfaces;
        }
    }
    require(hospitalSurfaces && shadowSurfaces,
            "Retail fixtures did not cover placed hospital materials and layer-1 character/vehicle shadows.");
    const auto policeCar = retailPool.acquire(38);
    require(policeCar.has_value(), "Retail police car has no spawn geometry slot.");
    const auto& policeFootprint = ambientMeshes[*policeCar].footprint;
    require(policeFootprint.radius > 0, "Retail police car has no measured traffic footprint.");
    const auto& trafficTerrain = markerDraw.terrain;
    const auto& trafficSpawnPoints = city.districts[opening.district].spawnPoints;
    const auto movesOnRoad = [&](const CitySpawnPoint& point) {
        if (point.objectType != 3) return false;
        const auto ground = trafficTerrain.groundContact(point.position, std::nullopt, 300, 300);
        if (!ground) return false;
        CityPlayerPose pose{point.position, point.rotation[2]};
        pose.position[2] = ground->height;
        pose.groundTriangle = ground->triangle;
        CityAmbientDrive drive;
        for (int frame = 0; frame < 20; ++frame) drive.advance(trafficTerrain, pose, policeFootprint, 30, 33);
        return pose.groundTriangle && pose.groundTriangle != ground->triangle;
    };
    require(std::any_of(trafficSpawnPoints.begin(), trafficSpawnPoints.end(), movesOnRoad),
            "Ambient car could not cross an authored Santa Monica road edge.");
    require(retailPool.release(*policeCar), "Could not return the retail police car slot.");
    size_t propCutouts = 0;
    for (size_t surfaceIndex = 0; surfaceIndex < markerDraw.districtSurfaceCount; ++surfaceIndex) {
        const auto& surface = markerDraw.surfaces[surfaceIndex];
        const auto name = std::filesystem::path(surface.texture).filename();
        if (name != "props_alpha.tga" && name != "props_alpha_01.tga") continue;
        require(surface.materialMode == CityMaterialMode::alphaReference && surface.tintAndCutoff[3] == 0.5f,
                "Retail prop alpha-reference override was not applied after material resolution.");
        ++propCutouts;
    }
    require(propCutouts > 0, "No retail prop alpha-test surfaces were found.");
    std::cout << propCutouts << " retail prop alpha-test surfaces.\n";
    require(markerDraw.terrain.groundNavigation.size() == markerDraw.terrain.ground.size(),
            "Opening ground triangles lost their navigation references.");
    const auto cliffBuffer = navigation.materialBuffers.at(static_cast<size_t>(Material::cliff));
    const std::set<uint16_t> cliffOffsets(navigation.cliffTriangles.begin(), navigation.cliffTriangles.end());
    size_t authoredWalls = 0;
    for (size_t i = 0; i < markerDraw.terrain.groundNavigation.size(); ++i) {
        const auto reference = markerDraw.terrain.groundNavigation[i];
        if (reference.buffer != cliffBuffer || !cliffOffsets.count(reference.indexOffset)) continue;
        require(authoredWalls < markerDraw.terrain.walls.size() &&
                markerDraw.terrain.walls[authoredWalls] == markerDraw.terrain.ground[i],
                "Authored cliff face was omitted from live wall collision.");
        ++authoredWalls;
    }
    require(authoredWalls == cliffOffsets.size(), "Retail cliff collision wall count changed.");
    std::cout << authoredWalls << " authored cliff faces in wall collision.\n";
    size_t districtSurfaces = 0, renderedDistricts = 0;
    for (const auto& district : city.districts) {
        size_t surfaces = 0;
        for (const auto& node : district.scene.nodes) {
            if (node.name.find("Plane") != std::string::npos || node.name.find("Jump") != std::string::npos)
                continue;
            for (const auto& instance : node.geometry) {
                const auto& library = cityGeometryLibrary(city, district.scene, instance);
                const auto mesh = std::find_if(library.meshes.begin(), library.meshes.end(),
                    [&](const CityMesh& candidate) { return candidate.name == instance.meshName; });
                require(mesh != library.meshes.end(), "Missing retail district mesh.");
                surfaces += mesh->buffers.size();
            }
        }
        districtSurfaces += surfaces;
        renderedDistricts += surfaces != 0;
    }
    // OG-138: the original keeps LOD level 0 only (VISIBILITY.md); no alternate surfaces are built.
    require(renderedDistricts > 1 && markerDraw.districtSurfaceCount == districtSurfaces,
            "City draw data omitted high-detail districts.");
    require(std::all_of(markerDraw.surfaces.begin(),
                        markerDraw.surfaces.begin() + markerDraw.districtSurfaceCount,
                        [](const CitySurface& surface) { return surface.bounds.has_value(); }),
            "A district surface lost its frustum bounds.");
    const auto& markerMeshes = markerDraw.checkpointMeshes[2];
    require(opening.vehicleActor && markerDraw.vehicleObjectiveFirstSurface && !markerMeshes.empty(),
            "Retail vehicle marker was not added to the city draw data.");
    const auto& car = opening.actors.at(*opening.vehicleActor);
    require(car.model.morphControllers.size() == 1, "Retail Lincoln lost its body morph controller.");
    const auto& morph = car.model.morphControllers.front();
    require(morph.name == "car_body-mesh-morpher" && morph.source == "car_body-mesh" &&
            morph.method == 0 && morph.targets.size() == 2, "Retail Lincoln body morph header did not decode.");
    const auto base = std::find_if(car.model.meshes.begin(), car.model.meshes.end(),
        [&](const CityMesh& mesh) { return mesh.name == morph.source; });
    require(base != car.model.meshes.end(), "Retail Lincoln body morph lost the source mesh.");
    constexpr std::array targetNames{"car_body_damage_back-mesh", "car_body_damage_front-mesh"};
    for (size_t i = 0; i < targetNames.size(); ++i) {
        const auto& target = morph.targets.at(i);
        const auto& mesh = car.model.meshes.at(target.mesh);
        require(mesh.name == targetNames[i] && target.weight == 0 &&
                mesh.positions.size() == base->positions.size() && mesh.positions != base->positions,
                "Retail Lincoln damage target lost its geometry, default weight, or authored order.");
    }
    require(car.lights.has_value() &&
            car.model.nodes.at(car.lights->mountNodes[0]).name == "dummy_light_01-node" &&
            car.model.nodes.at(car.lights->mountNodes[1]).name == "dummy_light_02-node",
            "Retail Lincoln light mounts did not resolve.");
    for (const auto& effect : car.lights->effects) {
        // OG-160: sampled with the verified OG-132 color-track sampler (sampleCityDiffuseColor
        // was removed); the alpha byte is independent of the relocated base word.
        const auto lightTracks = readCityColorAnimationTracks(effect);
        const auto alpha = [&](int32_t ms) {
            return sampleRetailColorTrack(lightTracks.front(), ms, true, lightTracks.front().baseWord).color >> 24;
        };
        require(effect.diffuseColors.size() == 6 && effect.diffuseColors.back().timeMs == 166 &&
                lightTracks.size() == 1 && lightTracks.front().property == 25 &&
                alpha(0) == 0 && alpha(166) == 255 && alpha(49) > 0 && alpha(49) < 255,
                "Retail light opacity keys did not decode and interpolate.");
        size_t surfaces = 0;
        for (const auto& node : effect.nodes) for (const auto& geometry : node.geometry) {
            const auto& library = cityGeometryLibrary(city, effect, geometry);
            const auto mesh = std::find_if(library.meshes.begin(), library.meshes.end(),
                [&](const CityMesh& candidate) { return candidate.name == geometry.meshName; });
            require(mesh != library.meshes.end() && !mesh->positions.empty() &&
                    mesh->texCoords.size() == mesh->positions.size(), "Retail light mesh lost its UVs.");
            for (size_t i = 0; i < mesh->buffers.size(); ++i) {
                const auto material = resolveCityMaterial(city, effect, library, geometry, *mesh, i);
                require(material.texture == "gloweffects.tga" && material.state.diffuse == 0x00ffffff &&
                        material.state.usesVertexColors(!mesh->colors.empty()),
                        "Retail light must select its authored primary stream and ignore current-color alpha zero.");
                ++surfaces;
            }
        }
        require(surfaces > 0, "Retail Lincoln light effect has no drawable surfaces.");
    }
    const std::unique_ptr<IFileStream> lightAtlas(assets.openResource("gloweffects.tga"));
    require(lightAtlas != nullptr, "Retail light atlas could not be opened.");
    const auto lightImage = readTexture(*lightAtlas, true);
    require(!lightImage.bgra.empty(), "Retail light atlas could not be decoded.");
    auto& posedCar = *approach.vehicle;
    posedCar.position = car.position;
    posedCar.yaw = car.rotationDegrees[2];
    const auto lightFrames = cityVehicleLightFrames(car, posedCar);
    require(lightFrames && (*lightFrames)[0].origin != (*lightFrames)[1].origin,
            "Retail Lincoln lights shared a mount position.");
    auto turnedCar = posedCar;
    turnedCar.position = {130, -70, 35};
    turnedCar.yaw += 90;
    const auto turnedLights = cityVehicleLightFrames(car, turnedCar);
    for (size_t light = 0; light < lightFrames->size(); ++light) {
        const auto& start = lightFrames->at(light);
        const auto& turned = turnedLights->at(light);
        require(std::abs(turned.origin[0] - (turnedCar.position[0] - (start.origin[1] - posedCar.position[1]))) < 0.01f &&
                std::abs(turned.origin[1] - (turnedCar.position[1] + (start.origin[0] - posedCar.position[0]))) < 0.01f &&
                std::abs(turned.origin[2] - (turnedCar.position[2] + (start.origin[2] - posedCar.position[2]))) < 0.01f,
                "Retail Lincoln light mount did not follow the vehicle pose.");
        for (size_t axis = 0; axis < start.axes.size(); ++axis)
            require(std::abs(turned.axes[axis][0] + start.axes[axis][1]) < 0.001f &&
                    std::abs(turned.axes[axis][1] - start.axes[axis][0]) < 0.001f &&
                    std::abs(turned.axes[axis][2] - start.axes[axis][2]) < 0.001f,
                    "Retail Lincoln light mount basis did not rotate with the vehicle.");
    }
    const auto firstVertex = markerMeshes.front().firstVertex;
    const auto poseMarker = [&](double time) {
        poseCityVehicleObjective(opening, &posedCar, markerMeshes, time, markerDraw.vertices.data());
        return markerDraw.vertices.at(firstVertex).position;
    };
    const auto initial = poseMarker(0);
    const auto initialNormal = markerDraw.vertices.at(firstVertex).normal;
    require(initialNormal != std::array<float, 3>{}, "Retail marker lost its authored normal.");
    posedCar.yaw += 90;
    poseMarker(0);
    const auto turnedNormal = markerDraw.vertices.at(firstVertex).normal;
    require(std::abs(turnedNormal[0] + initialNormal[1]) < 0.001f &&
            std::abs(turnedNormal[1] - initialNormal[0]) < 0.001f &&
            std::abs(turnedNormal[2] - initialNormal[2]) < 0.001f,
            "Retail marker normal did not rotate with the vehicle.");
    posedCar.yaw = car.rotationDegrees[2];
    posedCar.position[0] += 100;
    require(std::abs(poseMarker(0)[0] - initial[0] - 100) < 0.1f,
            "Retail vehicle marker vertices did not follow the car.");
    posedCar.position = car.position;
    require(poseMarker(highlight.animation.durationMs) == initial &&
            poseMarker(highlight.animation.durationMs / 2.0) != initial,
            "Retail vehicle marker did not animate and loop.");
    approach.enteredVehicle = true;
    require(!approach.vehicleObjectivePosition(opening), "Vehicle marker stayed visible after entry.");
    require(opening.dialogue.size() >= 3 && opening.dialogue[0].portrait == 0 &&
            opening.dialogue[1].portrait == 1 && opening.dialogue[2].portrait == 0,
            "Opening captions lost their retail speaker portrait IDs.");
    const auto pthug = rasterRetailDialoguePortrait(assets, 0);
    const auto juan = rasterRetailDialoguePortrait(assets, 1);
    const auto hasPixels = [](const Image& image) {
        return std::any_of(image.bgra.begin(), image.bgra.end(), [](uint32_t pixel) { return pixel >> 24; });
    };
    require(hasPixels(pthug) && hasPixels(juan) && pthug.bgra != juan.bgra,
            "Retail speaker slots did not rasterize distinct portraits.");
    CityStartupPlayback startup(loadCityScriptProgram(assets), opening.startupScript);
    bool reachedHandoff = false, visible = false, showedBars = false;
    std::vector<std::pair<CityAudioAction, uint32_t>> playbackCues;
    for (int frame = 0; frame < 2500 && !reachedHandoff; ++frame) {
        reachedHandoff = startup.advance(opening, 16, [&](const CityAudioCue& cue) {
            playbackCues.emplace_back(cue.action, cue.soundId);
        });
        visible |= startup.brightness() == 1;
        showedBars |= startup.showsBars();
    }
    require(reachedHandoff && visible && startup.brightness() == 0 && startup.camera() &&
            startup.camera()->durationMs == 20000 &&
            playbackCues == decltype(playbackCues){{CityAudioAction::playOnce, 4}, {CityAudioAction::stop, 4}} &&
            std::none_of(opening.audio.begin(), opening.audio.end(), [&](const CityAudioCue& cue) {
                return cue.timeMs < opening.handoffMs;
            }), "Windows startup playback did not deliver the interpreter's camera, fades, and sound.");
    require(opening.missionTitle && startup.beginMission(opening.nextScript) == opening.missionTitle->id &&
            opening.missionTitle->id == 0 && opening.missionTitle->text == "NOBODY WALKS IN L.A." &&
            opening.missionTitle->animation == 0,
            "Live mission title did not use the retail script and catalog.");
    require(showedBars && !startup.showsBars(), "Startup animation command did not show and clear the bars.");
    const auto bars = rasterRetailSpriteFrame(assets, "cinematics_hud.bsprite", "BARS", 480, 320);
    const auto barsUp = rasterRetailSpriteAnimation(assets, "cinematics_hud.bsprite", "BARS_UP", 480, 320);
    const auto barsDown = rasterRetailSpriteAnimation(assets, "cinematics_hud.bsprite", "BARS_DOWN", 480, 320);
    require(barsUp.size() == 1 && barsDown.size() == 1 &&
            barsUp.front().image.bgra == bars.bgra && barsDown.front().image.bgra == bars.bgra &&
            std::any_of(bars.bgra.begin(), bars.bgra.end(), [](uint32_t pixel) { return pixel >> 24; }),
            "Startup bars texture does not match the retail animation frames.");
    const auto vmCameraCommands = startup.takeCameraCommands();
    require(vmCameraCommands.size() >= 2 && vmCameraCommands.front().scene &&
                opening.namedCameras.count(*vmCameraCommands.front().scene) && vmCameraCommands.front().transitionMs == 0 &&
                vmCameraCommands.back().scene && vmCameraCommands.back().transitionMs == 20000,
            "The startup Script VM's CamSet commands did not reach the host CameraManager.");
    CityStartupPlayback skipped(loadCityScriptProgram(assets), opening.startupScript);
    std::vector<CityAudioCue> skippedAudio;
    const auto collectAudio = [&](const CityAudioCue& cue) { skippedAudio.push_back(cue); };
    require(!skipped.advance(opening, 16, collectAudio, true),
            "Escape skipped before the startup cinematic entered.");
    require(skipped.advance(opening, 16, collectAudio, true) && skipped.brightness() == 0 &&
            !skipped.showsBars() && skipped.camera() && skipped.camera()->durationMs == 0 &&
            skippedAudio.size() == 1 && skippedAudio.front().soundId == 4 &&
            skippedAudio.front().action == CityAudioAction::stop,
            "Escape did not apply retail skip rules and hand off immediately.");
    require(opening.vehicleActor.has_value(), "Opening vehicle is missing.");
    require(opening.vehicleCharacterClips.has_value(), "Player vehicle clips are missing.");
    require(opening.vehicleSeated && opening.vehicleSeated->name == "car_seated_idle_low",
            "Retail Lincoln did not select the low seated clip.");
    auto geometry = prepareCityView(city, opening);
    {
        // OG-181: the production-bound ActorAttack 29 on the Player. Every retail fight actor carries
        // its type-5 record's NPC +424 word (offset 88); a spawned opponent keeps it, AttackAsGood/Bad
        // rewrite it, and ActorAttack makes that faction an enemy in Factions::s_factions.
        // The independent decode: GameObjectManager::Load's frames over each district's level objects,
        // Structs::NPC::Read 0x3153a5 (GameObjectBasic, then the 11 words +72..+112) and NPC::Load's
        // +424 = word +88 (unknown72[4]) of every type-5 record, through the canonical CityDataStream.
        std::map<std::string, int32_t, std::less<>> recordFactions;
        for (const auto& district : city.districts) {
            CityDataStream stream(district.objectsPath, district.objects);
            const auto count = stream.readInt();
            for (int32_t i = 0; i < count; ++i) {
                const auto size = stream.readInt();
                const auto end = static_cast<int64_t>(stream.tell()) + size;
                if (stream.peek4() == 5) {
                    const auto basic = stream.readGameObjectBasic();
                    std::array<int32_t, 11> words{};
                    for (auto& word : words) word = stream.readInt();
                    recordFactions.emplace(basic.name, words[4]);
                }
                stream.seek(end);
            }
        }
        size_t fighters = 0;
        for (const auto& actor : opening.actors)
            if (actor.npcHealth) {
                const auto record = recordFactions.find(actor.name);
                require(record != recordFactions.end() && actor.npcFaction == record->second,
                        "A retail NPC actor's faction is not its record's NPC::Load +424 word.");
                ++fighters;
            }
        const auto fighter = std::find_if(opening.actors.begin(), opening.actors.end(),
                                          [](const CityActor& actor) { return actor.payphoneOnly && actor.npcHealth; });
        require(fighters > 0 && fighter != opening.actors.end(), "No retail fight actor to spawn.");
        CityPlayback playback;
        playback.spawnFightOpponent(opening, geometry.terrain,
                                    CityCinematicPlacement{0, fighter->name, fighter->position, fighter->rotationDegrees, true},
                                    true);
        const auto parsed = *fighter->npcFaction;
        require(playback.locoOpponents.at(fighter->name).faction == parsed && playback.npcFaction(opening, fighter->name) == parsed,
                "A spawned fight opponent did not keep its parsed NPC +424 word.");
        RetailFactions factions;
        factions.init();
        RetailTravelHooks travel;
        travel.factions = &factions;
        travel.npcFaction = [&](std::string_view name) { return *playback.npcFaction(opening, name); };
        RetailMissionHooks mission;
        mission.actorAttack = [](const CityActorAttack&) {};
        const auto attack = [&] {
            RetailScriptExecution scripts({{{29, scriptArgs({scriptText(fighter->name), scriptText("Player")})}}});
            scripts.unlock(0, 0, 0);
            scripts.execute(0, 16, 0, noDispatch, [] {}, [] {}, false, &travel, {}, &mission);
        };
        attack();
        require(factions.isFactionEnemy(parsed), "Production ActorAttack did not make the parsed faction an enemy.");
        auto expected = std::array<std::int32_t, 6>{0, 1, 2, 0, 0, 0};
        expected[static_cast<size_t>(parsed)] = RetailFactions::enemy;
        require(factions.relations() == expected, "Production ActorAttack wrote another faction.");
        playback.locoOpponents.at(fighter->name).faction = 1; // AttackAsGood's +424 store
        attack();
        expected[1] = RetailFactions::enemy;
        require(factions.relations() == expected, "ActorAttack did not read the opponent's rewritten +424 word.");
        std::cout << "Factions: " << fighters << " retail NPC actors carry +424; " << fighter->name << " faction "
                  << parsed << ".\n";
    }
    size_t animatedMarkers = 0;
    const auto verifyMarker = [&](const CityCheckpoint& marker, const std::vector<CityCheckpointMesh>& meshes) {
        if (!marker.animation) return;
        ++animatedMarkers;
        require(!meshes.empty(), "Animated checkpoint has no uploaded geometry.");
        const auto duration = marker.animation->durationMs;
        poseCityCheckpoint(marker, meshes, 0, geometry.vertices.data());
        const auto start = geometry.vertices;
        poseCityCheckpoint(marker, meshes, duration / 3.0, geometry.vertices.data());
        size_t moved = 0;
        for (const auto& mesh : meshes) {
            for (size_t i = mesh.firstVertex; i < mesh.firstVertex + mesh.positions.size(); ++i) {
                const auto& a = start[i].position;
                const auto& b = geometry.vertices[i].position;
                moved += std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) > 0.1;
            }
        }
        require(moved > 0, "Checkpoint clip did not move any geometry.");
        poseCityCheckpoint(marker, meshes, duration, geometry.vertices.data());
        for (const auto& mesh : meshes)
            for (size_t i = mesh.firstVertex; i < mesh.firstVertex + mesh.positions.size(); ++i)
                require(start[i].position == geometry.vertices[i].position, "Checkpoint clip did not loop.");
        std::cout << marker.name << " animated " << moved << " vertices.\n";
    };
    if (opening.checkpoint) verifyMarker(*opening.checkpoint, geometry.checkpointMeshes[0]);
    if (opening.payphone) verifyMarker(opening.payphone->destination, geometry.checkpointMeshes[1]);
    require(animatedMarkers > 0, "No opening checkpoint used a retail animation.");
    const auto& footprint = geometry.terrain.vehicleFootprint;
    const auto width = footprint.radius * 2;
    const auto length = footprint.longitudinalCenters.back() - footprint.longitudinalCenters.front() + width;
    require(width > 160 && width < 250 && length > 400 && length < 640,
            "Vehicle footprint was outside the expected Lincoln proportions.");
    require(width != 188 || length != 488, "Vehicle footprint fell back to the synthetic defaults.");
    const auto& actor = opening.actors[*opening.vehicleActor];
    require(actor.suspension && actor.suspension->wheelMass == 425 && actor.suspension->springRate == 35000 &&
            actor.suspension->damping == 5 && actor.suspension->upperTravel == 15 &&
            std::abs(actor.suspension->lowerTravel - 130.f * 1000 / 3600) < 0.001f,
            "Lincoln suspension settings did not decode from the retail vehicle fields.");
    require(actor.gearProfile == 1, "Lincoln did not select its authored gear profile.");
    require(actor.drive && actor.drive->massKg == 1700 && actor.drive->forwardForce == 5000 &&
            actor.drive->reverseForce == 25000 && actor.drive->topSpeedKmh == 130,
            "Lincoln drivetrain settings did not decode.");
    // OG-425: the Lincoln's drive (acceleration, gears, braking, top speed, steering) runs through its retail Vehicle
    // record: city_vehicle_steering_test checks it.
    require(actor.v6EngineSpeedRange == 130, "Lincoln did not select its retail V6 engine sound profile.");
    CityVehiclePose engine{{}, 0};
    require(engine.v6EngineRpm(1, 130) == 1000, "Lincoln V6 idle RPM is incorrect.");
    engine.speed = 1000;
    require(engine.v6EngineRpm(1, 130) == 1830, "Lincoln V6 did not map first-gear speed to retail RPM.");
    require(actor.vehicleCamera && actor.vehicleCamera->setback == 820 &&
            actor.vehicleCamera->eyeHeight == 290 && actor.vehicleCamera->targetHeight == 250 &&
            actor.vehicleCamera->targetForward == 0 && actor.vehicleCamera->minimumSetback == 600,
            "Lincoln camera settings did not decode from the retail vehicle fields.");
    CityPlayback cameraPlayback;
    cameraPlayback.vehicle = CityVehiclePose{{100, 200, 300}, 90};
    cameraPlayback.vehicle->occupied = true;
    const auto followReadyMs = double(*opening.followCameraMs) + opening.followCameraBlendMs;
    require(opening.followCameraBlendMs == 0, "Retail opening CamDefault was expected to switch immediately.");
    CityCameraWorld vehicleCamera;
    const CityCameraScene vehicleScene{opening, geometry.terrain, cameraPlayback};
    cityCameraLoad(vehicleCamera, vehicleScene, false);
    cityCameraDefault(vehicleCamera, vehicleScene, 0);
    cityCameraUpdate(vehicleCamera, vehicleScene, 100);
    const auto matrix = cityCameraMatrix(vehicleCamera.manager.node, 1.5f);
    const auto project = [&](size_t row, float x, float y, float z) {
        return matrix[row][0] * x + matrix[row][1] * y + matrix[row][2] * z + matrix[row][3];
    };
    require(std::abs(project(3, -720, 200, 590)) < 0.001f &&
            std::abs(project(1, -720, 200, 590)) < 0.001f &&
            std::abs(project(0, 100, 200, 550)) < 0.001f &&
            std::abs(project(1, 100, 200, 550)) < 0.001f,
            "Vehicle camera eye or center did not follow the retail offsets at 90 degrees.");
    require(actor.collisionDamageScale == 19660.f / 65536,
            "Lincoln impact multiplier did not decode from the retail record.");
    std::cout << "Retail vehicle footprint " << width << " x " << length << " cm.\n";
    require(opening.vehicleProtection && opening.vehicleProtection->target == actor.name &&
            opening.vehicleProtection->startMs >= opening.handoffMs && actor.vehicleHealth == 500 &&
            actor.vehicleMaxHealth == 500 && actor.vehicleDamageEnabled,
            "Opening vehicle protection or retail health did not resolve.");
    CityPlayback protectedCar;
    PlaybackMission protectedMission(protectedCar, opening);
    protectedMission.play();
    protectedCar.elapsedMs = opening.vehicleProtection->startMs - 1;
    protectedCar.updateMission(opening, 16, protectedMission.mission);
    require(!protectedCar.protectionRegistered && protectedMission.mission.registeredConditions() == 0,
            "Vehicle protection was registered before its command.");
    ++protectedCar.elapsedMs;
    protectedCar.updateMission(opening, 16, protectedMission.mission);
    require(protectedCar.protectionRegistered && !protectedCar.missionFailure &&
                protectedMission.mission.registeredConditions() == 1 && protectedCar.missionConditions.size() == 1,
            "Vehicle protection did not register against the placed Lincoln.");
    protectedCar.vehicle = CityVehiclePose{actor.position, actor.rotationDegrees[2]};
    auto& protectedPose = *protectedCar.vehicle;
    protectedPose.health = *actor.vehicleHealth;
    protectedPose.maxHealth = actor.vehicleMaxHealth;
    using DamageEffect = CityVehiclePose::DamageEffect;
    protectedPose.health = 150;
    require(protectedPose.damageEffect() == DamageEffect::none, "Smoke activated at 30 percent health.");
    protectedPose.health = 149;
    require(protectedPose.damageEffect() == DamageEffect::smoke, "Smoke did not activate below 30 percent health.");
    protectedPose.health = *actor.vehicleHealth;
    protectedPose.damageEnabled = actor.vehicleDamageEnabled;
    protectedPose.applyDamage(1);
    require(protectedPose.health == 499, "Retail damage flag did not permit damage while unoccupied.");
    protectedPose.damageEnabled = false;
    protectedPose.applyDamage(500);
    require(protectedPose.health == 499, "Undriven vehicle ignored its damage enable flag.");
    protectedPose.occupied = true;
    protectedPose.speed = 600;
    protectedPose.steering = 25;
    protectedPose.applyDamage(499);
    protectedCar.elapsedMs = std::max(protectedCar.elapsedMs, followReadyMs);
    protectedCar.updateMission(opening, 4999, protectedMission.mission);
    protectedMission.update(16);
    require(protectedPose.health == 0 && protectedPose.damageEffect() == DamageEffect::fire &&
            !protectedPose.exploded && !protectedCar.missionFailure,
            "Protected vehicle failed before its explosion event.");
    protectedCar.updateMission(opening, 1, protectedMission.mission);
    require(protectedPose.exploded && !protectedCar.missionFailure,
            "The vehicle explosion failed the mission outside Mission::update.");
    protectedMission.update(16);
    require(protectedPose.exploded && protectedCar.missionFailure == opening.vehicleProtection->failureCause &&
                protectedMission.mission.getState() == 6 &&
                protectedMission.mission.failureCause() == opening.vehicleProtection->failureCause &&
                protectedMission.mission.failureCount() == 1 && protectedMission.mission.registeredConditions() == 0 &&
                protectedCar.missionConditions.size() == 0,
            "Protected vehicle explosion did not fail Mission::update with the retail failure cause.");
    require(protectedPose.speed == 0 && protectedPose.steering == 0 &&
            protectedPose.damageEffect() == DamageEffect::none,
            "Exploded vehicle did not stop.");
    require(protectedCar.cameraShakeTimer == 1000,
            "Vehicle explosion did not start the camera shake.");
    protectedCar.cameraShakeTimer = 983;
    protectedCar.updateMission(opening, 16, protectedMission.mission);
    protectedMission.update(16);
    require(protectedCar.cameraShakeTimer == 983,
            "An exploded vehicle restarted the camera shake.");
    require(protectedCar.missionFailureCount == 1, "Latched mission failure was counted more than once.");
    require(opening.vehicleProtection->failureTitle == "MISSION FAILED" &&
            opening.vehicleProtection->failureCause == -1,
            "Opening protection did not select its retail title and empty reason.");
    require(opening.vehicleProtection->failurePrompt == "Touch the screen to continue",
            "Opening failure selected the wrong retail input prompt.");
    require(!protectedCar.acknowledgeFailure(opening, 999, true, true, protectedMission.mission, protectedMission) &&
            !protectedCar.acknowledgeFailure(opening, 1, true, false, protectedMission.mission, protectedMission) &&
            !protectedCar.acknowledgeFailure(opening, 1, false, true, protectedMission.mission, protectedMission),
            "Opening failure accepted input before both gates or without a press.");
    require(protectedCar.acknowledgeFailure(opening, 0, true, true, protectedMission.mission, protectedMission) &&
            protectedCar.elapsedMs == opening.handoffMs && !protectedCar.vehicle &&
            !protectedCar.protectionRegistered && !protectedCar.missionFailure,
            "Opening retry did not restore the authored script handoff.");
    // OG-443: the retry's playback rebuild keeps the CHudManager binding, and ~MissionConditionProtectCar
    // 0x3378dc left the spy background (useSpyBGInSpyGauge 0x323811).
    auto& protectedGauge = protectedMission.spyGauge.gauge;
    require(protectedCar.missionConditions.spyGaugeHud() == &protectedMission.spyGauge &&
                protectedGauge.fillFrame == protectedGauge.spyFrame,
            "Opening retry lost the CHudManager spy gauge binding.");
    protectedMission.retry();
    protectedCar.elapsedMs = opening.vehicleProtection->startMs;
    protectedCar.updateMission(opening, 16, protectedMission.mission);
    require(protectedCar.protectionRegistered && !protectedCar.missionFailure &&
                protectedMission.mission.registeredConditions() == 1,
            "Opening retry reused the failed car's state.");
    // MissionConditionProtectCar ctor 0x337718: CHudManager::useDriveBadBGInSpyGauge 0x323820 on the same HUD.
    require(protectedGauge.fillFrame == protectedGauge.driveBadFrame,
            "The retried ProtectCar did not select the DriveBad spy gauge background.");
    require(protectedCar.missionFailureCount == 1, "Opening retry lost the mission failure count.");
    protectedCar.vehicle = CityVehiclePose{actor.position, actor.rotationDegrees[2]};
    protectedCar.updateMission(opening, 5000, protectedMission.mission);
    protectedMission.update(16);
    require(protectedCar.missionFailureCount == 2 && protectedMission.mission.failureCount() == 2,
            "Second mission failure did not increment the failure count.");

    require(opening.payphone && opening.payphone->clearConditionsOnDeparture,
            "Opening route lost its MissionClearConditions command.");
    const auto& payphoneTutorial = opening.payphone->destination.nextTutorial;
    require(payphoneTutorial.speaker == "Mini-Map" &&
            payphoneTutorial.text == "GO TO THE HOTSPOT INDICATED ON THE MINI-MAP",
            "Payphone checkpoint lost its retail tutorial title or objective after WaitEscape.");
    CityPlayback departing;
    PlaybackMission departingMission(departing, opening);
    departingMission.play();
    departing.elapsedMs = opening.vehicleProtection->startMs;
    departing.updateMission(opening, 0, departingMission.mission);
    require(departing.protectionRegistered, "Departure fixture did not activate protection.");
    departing.enteredVehicle = true;
    const auto& route = *opening.payphone;
    require(route.gameplayFadeMs == 250, "Payphone handoff lost its authored gameplay fade duration.");
    const auto& fists = city.weaponMetatypes.at(50);
    require(city.weaponMetatypes.size() >= 10 && fists.name == "Fists" && fists.weaponType == 0 &&
            fists.range == 150 && fists.damage == 12 && fists.cone == 25 &&
            route.handRangeCm == 150 && route.handDamage == 12,
            "Retail weapon metatype values did not reach the live fight setup.");
    require(decodeCityWaitForLock({108, route.lockCommandPayload}) == "Loco_00",
            "Payphone handoff lost its authored lock target.");
    require(decodeCityDeferredDisable({23, route.disableCommandPayload}) == "Loco_00",
            "Payphone fight lost its authored actor cleanup target.");
    const auto& postFight = route.postFight;
    require(postFight.nextCheckpoint && postFight.nextCheckpoint->marker.name == "CheckpointMission_LC" &&
            postFight.nextCheckpoint->marker.radius > 0 && postFight.nextCheckpoint->marker.animation &&
            postFight.nextCheckpoint->fadeMs == 350 && postFight.nextCheckpoint->title.id == 1 &&
            !postFight.nextCheckpoint->title.text.empty() &&
            decodeCityScriptCheckpoint({64, postFight.nextCheckpoint->payload}).object == "CheckpointMission_LC",
            "Script 18 did not resolve its authored checkpoint gate.");
    const auto& nextScene = postFight.nextCheckpoint->cinematic;
    require(postFight.nextCheckpoint->targetVehicle == "aHummer_00" &&
            !postFight.nextCheckpoint->vehicleObjective.empty(),
            "Script 18 lost its retail vehicle objective.");
    const auto& hummerRoute = *postFight.nextCheckpoint;
    const auto shopGate = decodeCityScriptCheckpoint({105, hummerRoute.weaponShopDriveWait});
    require(hummerRoute.weaponShopDriveCheckpoint && shopGate.object == "CheckpointDrive_C2M5weapon" &&
            shopGate.vehicle == "aHummer_00" && !hummerRoute.weaponShopObjective.empty() &&
            markerDraw.weaponShopDriveFirstSurface && !markerDraw.checkpointMeshes[5].empty(),
            "Weapon shop drive did not resolve its objective, Hummer gate, and animated marker.");
    const auto& shopScene = hummerRoute.weaponShopCinematic;
    const auto approachGate = decodeCityScriptCheckpoint({64, hummerRoute.weaponShopApproachWait});
    require(hummerRoute.weaponShopApproach && approachGate.object == "CheckpointArrow_ShopTuto" &&
            !approachGate.vehicle && hummerRoute.weaponShopEntrance == "CheckpointShopWeapon_santamonica00" &&
            !hummerRoute.weaponShopTutorial.text.empty() &&
            markerDraw.weaponShopApproachFirstSurface && !markerDraw.checkpointMeshes[6].empty(),
            "Weapon shop approach lost its retail gate, arrow, entrance name, or tutorial.");
    const auto enterShop = decodeCityScriptCheckpoint({64, hummerRoute.weaponShopEntranceWait});
    require(hummerRoute.weaponShopEntranceMarker && hummerRoute.weaponShopEntranceMarker->radius > 0 &&
            markerDraw.weaponShopEntranceFirstSurface && enterShop.object == hummerRoute.weaponShopEntrance &&
            decodeCityShopLock({77, hummerRoute.weaponShopUnlock}) == enterShop.object &&
            decodeCityScriptTutorial({47, hummerRoute.weaponShopTutorialCommand}).title == 0x3072,
            "Weapon shop unlock did not resolve the retail entrance checkpoint and tutorial.");
    const auto& entrance = *hummerRoute.weaponShopEntranceMarker;
    const CityScriptCommand returnToHummer{89, hummerRoute.returnToHummerWait};
    const CityScriptCommand returnToLc{105, hummerRoute.returnToLcWait};
    const auto returnGate = decodeCityScriptCheckpoint(returnToLc);
    require(hummerRoute.returnToLcCheckpoint && returnGate.object == "CheckpointDrive_LC" &&
            decodeCityWaitStolen(returnToHummer) == hummerRoute.targetVehicle &&
            returnGate.vehicle == hummerRoute.targetVehicle && markerDraw.returnToLcFirstSurface &&
            !markerDraw.checkpointMeshes[8].empty() && !hummerRoute.returnToHummerObjective.empty() &&
            !hummerRoute.returnToLcObjective.empty(), "Retail return to LC lost its Hummer gate or destination.");
    const auto& lcClosing = hummerRoute.lcClosingCinematic;
    require(hummerRoute.returnToLcFadeMs == 200 && hummerRoute.returnToLcWaitMs == 200 &&
            cityTrackBrightness(lcClosing.fades, 0) == 0, "Retail LC arrival fade or wait changed.");
    require(hummerRoute.lcUnlockedScript == 25, "Retail LC closing script link changed.");
    const auto postLcGate = decodeCityScriptCheckpoint({64, hummerRoute.postLcCheckpointWait});
    require(postLcGate.object == hummerRoute.marker.name && postLcGate.object == "CheckpointMission_LC" &&
            hummerRoute.postLcFadeMs == 350 && hummerRoute.postLcTitle && hummerRoute.postLcTitle->id == 8,
            "Script 25 lost its retail checkpoint, fade, or mission title.");
    const auto& postLcIntro = hummerRoute.postLcIntro;
    require(postLcIntro.cameras.size() >= 5 && postLcIntro.dialogue.size() == 3 &&
            postLcIntro.motions.size() == 3 && !hummerRoute.postLcDriveObjective.empty() &&
            cityTrackBrightness(postLcIntro.fades, 0) == 0,
            "Script 25 lost its introductory cameras, dialogue, movements, or first objective.");
    const auto drivePostLc = decodeCityScriptCheckpoint({105, hummerRoute.postLcDriveWait});
    const auto protectPostLc = decodeCityMissionCondition({70, hummerRoute.postLcVehicleProtection});
    require(decodeCityWaitStolen({89, hummerRoute.postLcVehicleWait}) == hummerRoute.targetVehicle &&
            protectPostLc && protectPostLc->target == hummerRoute.targetVehicle &&
            drivePostLc.object == "CheckpointDrive_C2M201" && drivePostLc.vehicle == hummerRoute.targetVehicle &&
            hummerRoute.postLcDriveCheckpoint && markerDraw.postLcDriveFirstSurface &&
            !markerDraw.checkpointMeshes[9].empty(), "Script 25 lost its playable drive gates.");
    const auto& ambush = hummerRoute.postLcAmbush;
    require(hummerRoute.postLcTitle && hummerRoute.postLcTitle->cashReward == 200 &&
            hummerRoute.locoUnlockedScript == 26 && hummerRoute.locoNextFadeMs == 400 &&
            hummerRoute.locoNextTitle && hummerRoute.locoNextTitle->id == 9 &&
            hummerRoute.locoNextIntro.cameras.size() == 4 && hummerRoute.locoNextIntro.dialogue.size() == 2 &&
            !hummerRoute.locoNextObjective.empty(), "Retail Loco reward or script 26 handoff changed.");
    require(hummerRoute.cooperNextTitle && hummerRoute.cooperNextTitle->id == 11 &&
            hummerRoute.cooperNextFadeMs == 400 && hummerRoute.cooperNextIntro.cameras.size() == 2 &&
            hummerRoute.cooperNextIntro.dialogue.size() == 1 && hummerRoute.cooperNextDriveCommands.size() == 3 &&
            hummerRoute.cooperNextDriveCheckpoint && hummerRoute.cooperNextDriveCheckpoint->name == "CheckpointDrive_C2M501" &&
            markerDraw.cooperNextDriveFirstSurface && !markerDraw.checkpointMeshes[13].empty(),
            "Retail script 27 lost its title, opening, or protected drive checkpoint.");
    const auto& basketball = hummerRoute.basketballArrival;
    require(hummerRoute.basketballCheckpoint && hummerRoute.basketballCheckpoint->name == "CheckpointDrive_bball" &&
            markerDraw.basketballFirstSurface && !markerDraw.checkpointMeshes[14].empty() &&
            basketball.cameras.size() == 3 && basketball.dialogue.size() == 2 && basketball.followCameraMs &&
            basketball.followCameraTransitionMs == 1000 && !hummerRoute.basketballFightObjective.empty(),
            "Retail basketball checkpoint, camera transition, or objective changed.");
    require(hummerRoute.basketballFightTargets == std::vector<std::string>{"LocoGuard_00", "LocoGuard_01", "LocoGuard_02"} &&
            hummerRoute.basketballFightCommands.size() == 8 && !hummerRoute.basketballTutorial.text.empty(),
            "Retail basketball fight tutorial or target sequence changed.");
    const auto& closing = hummerRoute.cooperNextClosing;
    require(hummerRoute.cooperNextTitle->cashReward == 400 && hummerRoute.brawlUnlockedScript == 28 &&
            closing.cameras.size() == 2 && closing.dialogue.size() == 2 && closing.followCameraMs &&
            closing.audio.back().action == CityAudioAction::stop,
            "Retail C2M501 closing cues, payout, or script 28 link changed.");
    require(hummerRoute.brawlNextFadeMs == 400 && hummerRoute.brawlNextTitle &&
            hummerRoute.brawlNextTitle->id == 12 && hummerRoute.brawlNextIntro.cameras.size() == 2 &&
            hummerRoute.brawlNextIntro.dialogue.size() == 1 && !hummerRoute.brawlNextObjective.empty(),
            "Retail script 28 entrance or objective changed.");
    const auto& arrival = hummerRoute.cooperNextArrival;
    require(hummerRoute.cooperNextArrivalFadeMs == 300 && arrival.cameras.size() == 4 &&
            arrival.dialogue.size() == 4 && arrival.motions.size() == 3 && arrival.followCameraMs &&
            arrival.deferredDisables.size() == 1 && arrival.deferredDisables.front().second == "aHummer_00" &&
            !hummerRoute.cooperNextFightObjective.empty(),
            "Retail C2M501 arrival lost its cinematics, walking cues, or objective.");
    const auto& cooperScene = hummerRoute.locoCooperIntro;
    require(cooperScene.cameras.size() == 1 && cooperScene.dialogue.size() == 2 &&
            cooperScene.vehicleDrives.size() == 1 && cooperScene.deferredDisables.size() == 1 &&
            cooperScene.deferredDisables.front().second == "LocoGuard_00" &&
            !hummerRoute.locoCooperObjective.empty() && markerDraw.cooperGeometry &&
            markerDraw.cooperGeometry->vehicleVertexCount > 0,
            "Retail Cooper cinematic data or independent geometry changed.");
    const CityTerrain cooperTerrain;
    require(hummerRoute.cooperDriverPlacement &&
            hummerRoute.cooperDriverPlacement->actor == "Loco_00" && hummerRoute.cooperUnlockedScript == 27 &&
            hummerRoute.cooperEscapeCommands.size() == 5 &&
            decodeCityWaitEscape({101, hummerRoute.cooperEscapeCommands.front().second}).distanceCm == 20000 &&
            hummerRoute.locoNextTitle->cashReward == 300,
            "Retail Cooper driver, escape threshold, or reward changed.");
    const auto& cooperDrive = cooperScene.vehicleDrives.front();
    const auto cooperParked = cityStagedVehiclePose(cooperScene, cooperDrive.actor, cooperTerrain, cooperDrive.startMs - 1.);
    const auto cooperMoving = cityStagedVehiclePose(cooperScene, cooperDrive.actor, cooperTerrain, cooperDrive.startMs + 500.);
    require(cooperDrive.actor == "aCooper_00" && std::abs(cooperDrive.speedCmPerMs - 60.f / 36) < 0.001f &&
            !cityStagedVehiclePose(cooperScene, cooperDrive.actor, cooperTerrain, 0) && cooperParked && cooperMoving &&
            cooperMoving->position != cooperParked->position && cooperMoving->wheelTravel > 0,
            "Retail Cooper did not spawn and drive at its authored timing.");
    const auto& fightIntro = hummerRoute.postLcFightIntro;
    require(fightIntro.cameras.size() == 1 && fightIntro.dialogue.size() == 3 &&
            fightIntro.fades.size() == 4 && fightIntro.fades.front().durationMs == 350 &&
            !fightIntro.fades.front().fadeIn && fightIntro.followCameraMs &&
            !hummerRoute.postLcFightObjective.empty(),
            "Script 25 lost the retail Loco fight introduction or localized objective.");
    require(fightIntro.dialogue[0].durationMs == 900 && fightIntro.dialogue[1].durationMs == 250 &&
            fightIntro.dialogue[2].durationMs == 0 && fightIntro.dialogue[0].text == fightIntro.dialogue[2].text,
            "Script 25 lost the split timing of the Loco fight dialogue.");
    const auto& phone = hummerRoute.postLcPhone;
    const auto& phoneAnimations = phone.actorAnimations.at("Player");
    require(phone.cameras.size() == 3 && phone.dialogue.size() == 4 && phone.followCameraMs &&
            phone.fades.front().durationMs == 500 && !phone.fades.front().fadeIn &&
            phone.fades.back().durationMs == 500 && phone.fades.back().fadeIn &&
            phoneAnimations.size() == 4 && phoneAnimations.front().first.name == "cut_cellphoneTalk_answer" &&
            phoneAnimations[2].first.name == "cut_cellphoneTalk_hangup" &&
            phoneAnimations.back().first.name == "move_idle",
            "Script 25 lost authored phone cameras, dialogue, fades, or animation.");
    const auto& tail = hummerRoute.postLcTail;
    const auto& confrontation = hummerRoute.postLcConfrontation;
    require(!tail.fades.empty() && !tail.fades.back().fadeIn && tail.fades.back().durationMs == 250 &&
            tail.fades.back().startMs + tail.fades.back().durationMs == tail.durationMs,
            "Script 25 lost the tailing fade before clearing conditions.");
    require(confrontation.cameras.size() == 4 && confrontation.dialogue.size() == 2 &&
            confrontation.motions.size() == 4 && confrontation.actorAnimations.size() == 6 &&
            confrontation.followCameraMs && !hummerRoute.postLcConfrontationObjective.empty(),
            "Script 25 lost authored confrontation cues or its next objective.");
    constexpr std::array walkNames{"CheckpointWalk_C2M203", "CheckpointWalk_C2M202", "CheckpointWalk_C2M204"};
    for (size_t i = 0; i < walkNames.size(); ++i) {
        const auto& checkpoint = hummerRoute.postLcWalkCheckpoints[i];
        const auto wait = decodeCityScriptCheckpoint({64, hummerRoute.postLcWalkWaits[i]});
        require(checkpoint && checkpoint->name == walkNames[i] && wait.object == checkpoint->name &&
                checkpoint->animation && markerDraw.postLcWalkFirstSurfaces[i] &&
                !markerDraw.checkpointMeshes[10 + i].empty(), "Script 25 lost a retail animated walking checkpoint.");
    }
    require(hummerRoute.postLcArrivalFadeMs == 300 && !ambush.cameras.empty() &&
            ambush.dialogue.size() == 3 && !ambush.placements.empty() &&
            !hummerRoute.postLcAmbushObjective.empty(),
            "Script 25 lost its arrival fade, Loco cinematic or objective.");
    require(ambush.vehicleDrives.size() == 1, "Script 25 lost its Hummer drive command.");
    const auto& drive = ambush.vehicleDrives.front();
    require(drive.startMs == 4876 && drive.actor == hummerRoute.targetVehicle &&
            drive.destination == std::array<float, 3>{-29778, -24907, 134} &&
            std::abs(drive.speedCmPerMs - 50.f / 36) < 0.001f,
            "Script 25 Hummer drive timing, speed, or marker changed.");
    const CityVehiclePose hummer{hummerRoute.postLcDriveCheckpoint->position, 0};
    const CityTerrain noGround;
    const auto moving = cityCinematicVehiclePose(ambush, drive.actor, hummer, noGround, drive.startMs + 1000.);
    const auto arrived = cityCinematicVehiclePose(ambush, drive.actor, hummer, noGround, drive.startMs + 10000.);
    require(!cityCinematicVehiclePose(ambush, drive.actor, hummer, noGround, drive.startMs - 1.) &&
            moving && moving->position != hummer.position && moving->position != drive.destination &&
            std::abs(moving->wheelTravel - 50000. / 36) < 0.01 &&
            arrived && arrived->position == drive.destination,
            "The cinematic Hummer must roll toward the authored destination without overshooting.");
    require(ambush.motions.size() == 2, "Script 25 lost authored Loco path commands.");
    for (const auto& motion : ambush.motions) {
        const auto& travel = motion.travel;
        require(travel.waypoints.size() == 4 && travel.durationMs > 0 &&
                cityCinematicTravelPosition(travel, travel.startMs) == travel.from &&
                cityCinematicTravelPosition(travel, travel.startMs + travel.durationMs + 1.) == travel.to,
                "Retail Loco path lost its vertices or endpoints.");
    }
    const CityCinematicWalk corner{100, 300, "Walker", {0, 0, 10}, {100, 200, 20},
                                   {{100, 0, 10}, {100, 200, 20}}};
    require(cityCinematicTravelPosition(corner, 200) == std::array<float, 3>{100, 0, 10} &&
            cityCinematicTravelPosition(corner, 300) == std::array<float, 3>{100, 100, 15},
            "Cinematic waypoints must be sampled by segment length.");
    require(lcClosing.cameras.size() >= 4 && lcClosing.dialogue.size() == 3,
            "Retail LC camera or dialogue cues changed.");
    require(lcClosing.motions.size() == 3 && lcClosing.actorAnimations.at("LC_00").size() == 4,
            "Retail LC movement or gestures changed.");
    CityPlayback shopVisitor;
    const auto& missionEnd = opening.payphone->postFight;
    require(opening.missionTitle && opening.missionTitle->cashReward == 250 &&
            opening.missionTitle->completionText == "FIND L.C." &&
            missionEnd.missionOverMs == missionEnd.durationMs,
            "Opening mission lost its retail reward or completion cue.");
    const auto rewardFrames = rasterRetailSpriteAnimation(assets, "huds.bsprite", "MISSION_END", 480, 320, true);
    require(rewardFrames.size() == 6 && rewardFrames.front().duration == 1 &&
            rewardFrames.front().image.bgra != rewardFrames.back().image.bgra,
            "Opening mission reward lost its retail animation frames.");
    const auto rewardCash = rasterRetailMissionCash(assets, 250, RetailLanguage::english);
    size_t visibleCashPixels = 0;
    for (size_t i = 0; i < rewardCash.bgra.size(); ++i) {
        if (!(rewardCash.bgra[i] >> 24)) continue;
        const auto x = i % rewardCash.width;
        const auto y = i / rewardCash.width;
        require(x >= 8 && x < 60 && y >= 152 && y < 172, "Retail reward cash left its authored bounds.");
        ++visibleCashPixels;
    }
    require(visibleCashPixels > 0 &&
            rewardCash.bgra != rasterRetailMissionCash(assets, 250, RetailLanguage::french).bgra,
            "Retail reward cash did not render its localized glyph layout.");
    const auto objectiveIn = rasterRetailSpriteAnimation(assets, "huds.bsprite", "OBJECTIVE", 480, 320, true);
    const auto objectiveOut = rasterRetailSpriteAnimation(assets, "huds.bsprite", "OBJECTIVE_END", 480, 320, true);
    require(objectiveIn.size() == 6 && objectiveOut.size() == 3 &&
            objectiveIn.back().duration == 2 &&
            objectiveIn.back().image.bgra == objectiveOut.front().image.bgra &&
            objectiveIn.front().image.bgra == objectiveOut.back().image.bgra &&
            objectiveIn.front().image.bgra != objectiveIn.back().image.bgra,
            "Retail mission objective opening and closing artwork changed.");
    require(shopVisitor.creditOpeningMission(0, opening.missionTitle->cashReward) &&
            !shopVisitor.creditOpeningMission(0, opening.missionTitle->cashReward) && shopVisitor.playerCash == 250,
            "Opening mission reward was omitted or paid twice.");
    require(hummerRoute.title.id == 1 && hummerRoute.title.cashReward == 100 &&
            hummerRoute.title.completionText == "FETCH LITTLE T.", "LC completion reward data changed.");
    require(shopVisitor.creditOpeningMission(1, hummerRoute.title.cashReward) &&
            !shopVisitor.creditOpeningMission(1, hummerRoute.title.cashReward) && shopVisitor.playerCash == 350,
            "LC completion lost its once-only reward.");
    require(std::any_of(lcClosing.placements.begin(), lcClosing.placements.end(), [&](const auto& placement) {
                return placement.actor == hummerRoute.targetVehicle && !placement.visible;
            }), "LC completion lost its Hummer cleanup.");
    shopVisitor.playerCash = 250;
    require(!shopVisitor.canEnterShop(entrance), "Shop opened before the player spawned.");
    shopVisitor.player = CityPlayerPose{entrance.position, 0};
    require(shopVisitor.canEnterShop(entrance), "Player on foot could not enter the shop.");
    shopVisitor.vehicle.emplace();
    shopVisitor.vehicle->occupied = true;
    require(!shopVisitor.canEnterShop(entrance), "Shop opened while driving.");
    shopVisitor.vehicle.reset();
    shopVisitor.player->position[0] += 2 * entrance.radius;
    require(!shopVisitor.canEnterShop(entrance), "Shop opened from outside the marker.");
    const auto& shopInventory = hummerRoute.weaponShopInventory;
    require(shopInventory.size() == 8, "Weapon shop inventory lost retail rows.");
    const std::array<uint32_t, 8> shopPrices{100, 200, 250, 750, 1000, 1500, 2500, 5000};
    for (size_t i = 0; i < shopInventory.size(); ++i) {
        require(shopInventory[i].price == shopPrices[i] && !shopInventory[i].label.empty(),
                "Weapon shop item lost its retail price or localized label.");
    }
    shopVisitor.playerHealth = 35;
    const auto healthPrice = shopInventory.front().price;
    require(shopVisitor.buyShopService(CityShopService::health, healthPrice) &&
            shopVisitor.playerHealth == CityPlayback::playerMaxHealth &&
            shopVisitor.playerCash == 150, "Retail health purchase did not restore health and charge $100.");
    shopVisitor.playerCash = 99;
    shopVisitor.playerHealth = 35;
    require(!shopVisitor.buyShopService(CityShopService::health, healthPrice) && shopVisitor.playerCash == 99 &&
            shopVisitor.playerHealth == 35, "An unaffordable purchase changed player state.");
    const auto vestPrice = shopInventory[1].price;
    shopVisitor.playerCash = 250;
    require(shopVisitor.buyShopService(CityShopService::vest, vestPrice) && shopVisitor.playerArmor == 200 &&
            shopVisitor.playerCash == 50 && shopVisitor.playerHealth == 35, "Vest purchase did not equip armor.");
    shopVisitor.damagePlayer(180);
    require(shopVisitor.playerArmor == 20 && shopVisitor.playerHealth == 35, "Armor did not absorb the hit.");
    shopVisitor.damagePlayer(5, true);
    require(shopVisitor.playerArmor == 20 && shopVisitor.playerHealth == 30, "Bypass hit did not reach health.");
    shopVisitor.damagePlayer(35);
    require(shopVisitor.playerArmor == 0 && shopVisitor.playerHealth == 15, "Damage beyond armor was lost.");
    require(shopScene.cameras.size() == 2 && shopScene.cameras.front().startMs == 1000 &&
            shopScene.dialogue.size() == 1 && shopScene.dialogue.front().startMs == 2500 &&
            shopScene.followCameraMs == 3000 && shopScene.durationMs == 3250 &&
            shopScene.placements.front().actor == "aHummer_00" && shopScene.placements.front().timeMs == 1000 &&
            shopScene.actorAnimations.count("Matadore_00") == 1,
            "Weapon shop cinematic lost its retail staging, dialogue, or camera handoff.");
    require(shopScene.motions.size() == 3, "Weapon shop cinematic lost one of its three walks.");
    for (const std::string_view actor : {"Player", "Juan_00", "Matadore_00"}) {
        const auto* motion = cityCinematicMotion(shopScene, actor, 1000);
        require(motion && motion->clip.name == "move_walk" && motion->travel.durationMs > 0 &&
                !cityCinematicMotion(shopScene, actor, 999) &&
                cityCinematicTravelPosition(motion->travel, 1000) == motion->travel.from &&
                cityCinematicTravelPosition(motion->travel, 1000. + motion->travel.durationMs) == motion->travel.to,
                "Weapon shop walk did not bind its actor and authored travel endpoints.");
    }
    const auto& pierScene = hummerRoute.pierCinematic;
    require(pierScene.cameras.size() == 4 && pierScene.cameras.front().startMs == 700 &&
            pierScene.dialogue.size() == 2 && pierScene.dialogue.front().startMs == 3200 &&
            pierScene.dialogue.back().startMs == 9800 && pierScene.followCameraMs == 10050 &&
            pierScene.durationMs == 10300 && pierScene.actorAnimations.at("Matadore_00").size() == 1,
            "Hummer pier cinematic lost its retail camera, dialogue, actor, or handoff timing.");
    require(pierScene.motions.size() == 1 && pierScene.motions.front().travel.actor == "Matadore_00" &&
            pierScene.motions.front().travel.startMs == 3600 && pierScene.motions.front().travel.durationMs > 0 &&
            pierScene.motions.front().travel.from != pierScene.motions.front().travel.to &&
            pierScene.motions.front().clip.name == "move_run",
            "Pier cinematic did not bind Matadore's authored run marker.");
    require(hummerRoute.vehicleCheckpoint &&
            hummerRoute.vehicleCheckpoint->name == "CheckpointDrive_C2M1_Pier_Park" &&
            decodeCityScriptCheckpoint({105, hummerRoute.vehicleCheckpointWait}).vehicle == "aHummer_00",
            "Script 18 lost its Hummer-only pier checkpoint.");
    require(markerDraw.hummerRouteFirstSurface && !markerDraw.checkpointMeshes[4].empty() &&
            hummerRoute.vehicleCheckpoint->animation,
            "Hummer pier checkpoint did not prepare animated world geometry.");
    RetailScriptExecution hummerScript(CityScriptProgram{{{89, hummerRoute.vehicleEntryWait},
        {57, hummerRoute.vehicleRouteDelay}, {112, hummerRoute.vehicleTutorialCommand},
        {70, hummerRoute.vehicleProtectionCommand},
        {105, hummerRoute.vehicleCheckpointWait}}});
    // OG-115: the VM reads the retail level records (category, metatype, checkpoint data).
    const auto scriptObjectIndex = buildRetailScriptObjectIndex(city, loadCityMetatypeCatalog(assets));
    const auto* pierRecord = scriptObjectIndex.find(hummerRoute.vehicleCheckpoint->name);
    require(pierRecord && pierRecord->checkpoint &&
            pierRecord->checkpoint->radius == static_cast<int32_t>(hummerRoute.vehicleCheckpoint->radius) &&
            pierRecord->position == hummerRoute.vehicleCheckpoint->position &&
            scriptObjectIndex.category[scriptObjectIndex.find("aHummer_00")->metatype] == 3,
            "Script object index disagrees with the decoded pier checkpoint or Hummer.");
    RetailTravelHooks travel;
    travel.objects = &scriptObjectIndex;
    RetailMissionTextState hummerText;
    RetailPlayerScriptState hummerPlayer;
    travel.missionText = &hummerText;
    travel.player = &hummerPlayer;
    travel.playerCarState = [&] { return std::optional<int32_t>(travel.occupiedVehicle().empty() ? 0 : 5); };
    std::string_view occupiedVehicle;
    std::array<float, 3> hummerPosition{0, 0, 0};
    bool pierMarker = false;
    bool tutorialShown = false, tutorialDismissed = false;
    RetailMissionHooks tutorialHost;
    RetailMissionConditions hummerProtection;
    TestSpyGauge hummerSpyGauge; // OG-264: the ProtectCar ctor reaches a CHudManager
    hummerProtection.bindSpyGauge(&hummerSpyGauge);
    tutorialHost.conditions = &hummerProtection;
    tutorialHost.tutorialsEnabled = [] { return true; };
    tutorialHost.wantedLevel = [] { return 0; };
    tutorialHost.blockingTutorial = [&](const CityScriptTutorial& cue) {
        require(hummerRoute.vehicleTutorial.speaker == "Radio Station" && cue.title == 0x3076 && cue.text == 0x3077,
                "Hummer tutorial lost its retail title or body ID.");
        tutorialShown = true;
        return tutorialDismissed;
    };
    travel.occupiedVehicle = [&] { return occupiedVehicle; };
    travel.trackVehicle = [](std::string_view, bool) {};
    travel.vehicleExploding = [](std::string_view) { return false; };
    travel.stopObject = [](std::string_view name) { require(name == "Player", "Pier checkpoint stopped another object."); };
    travel.objectPosition = [&](std::string_view name) -> std::optional<std::array<float, 3>> {
        if (name == "aHummer_00" || name == "Player") return hummerPosition;
        return std::nullopt;
    };
    travel.setActive = [&](std::string_view name, bool active) {
        require(name == hummerRoute.vehicleCheckpoint->name, "Hummer route marked the wrong checkpoint.");
        pierMarker = active;
    };
    const auto tickHummer = [&](int32_t ms) {
        hummerScript.execute(0, ms, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {}, false,
                             &travel, {}, &tutorialHost);
    };
    hummerScript.unlock(0, 0, 0);
    tickHummer(1000);
    require(!pierMarker, "Pier was marked before Hummer entry.");
    occupiedVehicle = "aHummer_00";
    tickHummer(500);
    // The first Wait call loads its counter; it then needs the authored delay plus one millisecond.
    const auto& delayBytes = hummerRoute.vehicleRouteDelay;
    require(delayBytes.size() == 4, "Hummer route delay is not one word.");
    const auto delay = static_cast<int32_t>(uint32_t(delayBytes[0]) << 24 | uint32_t(delayBytes[1]) << 16 |
                                            uint32_t(delayBytes[2]) << 8 | delayBytes[3]);
    tickHummer(delay);
    require(!tutorialShown && !pierMarker, "Pier was marked before the retail wait elapsed.");
    tickHummer(1);
    // GSBlockingTutorial's ctor pauses the ScriptManager, but the running Script::execute
    // finishes its tick: ProtectCar registers and the pier checkpoint activates (StateMachine::
    // _pushState runs the ctor immediately; ScriptManager::update tests `paused` only on entry).
    require(tutorialShown && pierMarker && hummerScript.vm().commandIndex(0) == 4,
            "Blocking tutorial did not let the current tick reach the pier checkpoint.");
    const auto verifyProtection = [&] {
        return hummerProtection.update(16, false, {}, [](std::string_view target) {
            require(target == "aHummer_00", "ProtectCar checked the wrong vehicle.");
            return RetailMissionTargetState{{}, true, true};
        }).failureCause;
    };
    require(verifyProtection() == -1, "Hummer destruction lost its authored failure code.");
    hummerPosition = hummerRoute.vehicleCheckpoint->position;
    tickHummer(1);
    require(pierMarker && hummerScript.state(0) == RetailScriptState::active,
            "Scripts ran while the blocking tutorial paused the ScriptManager.");
    // Dismissing resumes the scripts; arriving completes the checkpoint end to end.
    tutorialDismissed = true;
    tickHummer(1);
    require(!pierMarker && hummerScript.state(0) == RetailScriptState::locked && hummerText.currentMessage == -1,
            "Hummer arrival did not release the pier checkpoint.");
    require(nextScene.cameras.size() == 8 && nextScene.cameras.front().startMs == 0 &&
            nextScene.dialogue.size() == 11 && nextScene.dialogue.front().portrait == 2 &&
            nextScene.placements.size() == 8 && nextScene.placements.front().actor == "aHummer_00" &&
            nextScene.audio.size() == 3 && nextScene.audio.front().soundId == 2 &&
            nextScene.audio.back().action == CityAudioAction::stop && nextScene.nextScript == 84 &&
            nextScene.followCameraMs && nextScene.durationMs == *nextScene.followCameraMs + 250,
            "Script 18 opening cinematic lost its retail track or return-to-gameplay timing.");
    const auto& lcClips = nextScene.actorAnimations.at("LC_00");
    require(nextScene.actorAnimations.at("Player").size() == 3 &&
            nextScene.actorAnimations.at("Juan_00").size() == 4 && lcClips.size() == 7 &&
            lcClips.front().first.name == "cut_gesture_talk_angryhand" &&
            lcClips[5].first.name == "cut_gesture_pointright",
            "Script 18 opening cinematic lost a player, Juan, or LC animation.");
    for (const std::string_view name : {"LC_00", "aHummer_00"}) {
        const auto actor = std::find_if(opening.actors.begin(), opening.actors.end(), [&](const auto& entry) {
            return entry.payphoneOnly && entry.name == name;
        });
        require(actor != opening.actors.end() && !actor->model.meshes.empty() &&
                (name != "LC_00" || !actor->skins.empty()),
                "Script 18 opening cinematic lost the LC or Hummer model.");
        CitySurface surface{};
        surface.payphoneActor = actor - opening.actors.begin();
        CityPlayback resumed;
        require(!citySurfaceVisible(surface, opening, resumed, route.cinematicDurationMs),
                "LC mission actor appeared before the cinematic.");
        resumed.nextMissionVehicleActive = true;
        require(citySurfaceVisible(surface, opening, resumed, route.cinematicDurationMs) == (name == "aHummer_00"),
                "LC mission did not retain only the objective vehicle after the cinematic.");
        if (name == "aHummer_00") {
            require(markerDraw.nextVehicleGeometry && markerDraw.nextVehicleFootprint &&
                    markerDraw.nextVehicleGeometry->vehicleVertexCount > 0 &&
                    markerDraw.nextVehicleGeometry->vehicleFirstVertex > markerDraw.vehicleFirstVertex &&
                    markerDraw.nextVehicleGeometry->wheels.size() == 4 &&
                    markerDraw.nextVehicleFootprint->radius > 0,
                    "Hummer geometry did not resolve its own wheels and collision footprint.");
            const auto& geometry = *markerDraw.nextVehicleGeometry;
            const auto begin = markerDraw.vertices.begin() + geometry.vehicleFirstVertex;
            const std::vector<CityVertex> source(begin, begin + geometry.vehicleVertexCount);
            auto posed = source;
            CityVehiclePose shifted{actor->position, actor->rotationDegrees[2]};
            shifted.position[0] += 100;
            poseCityVehicle(*actor, shifted, source, geometry.wheels, geometry.vehicleMorphs, posed.data());
            require(std::abs(posed.front().position[0] - source.front().position[0] - 100) < 0.05f,
                    "Hummer render geometry did not follow its vehicle pose.");
            require(actor->drive && actor->suspension && actor->vehicleHealth && actor->vehicleCamera &&
                    actor->gearProfile && actor->drive->massKg > 0 && !actor->doorClips[0].empty(),
                    "Hummer lost its authored vehicle tuning or left door clips.");
            CityOpening world;
            auto& hummer = world.actors.emplace_back(*actor);
            hummer.position = {0, 0, 0};
            hummer.rotationDegrees = {};
            world.vehicleActor = 0;
            world.checkpoint.emplace();
            CityPlayback driver;
            driver.timeAfterCheckpointMs = 0;
            driver.player = CityPlayerPose{{100, 0, 0}, 0};
            RetailRandom48 random48;
            driver.random48 = &random48;
            const auto terrain = cityVehicleFlatTerrain();
            driver.drive(world, terrain, {}, 0, true);
            require(driver.vehicle && driver.vehicle->occupied &&
                    driver.vehicle->health == *hummer.vehicleHealth,
                    "Hummer did not initialize or accept entry with its authored data.");
            for (unsigned frame = 0; frame < 120; ++frame)
                driver.drive(world, terrain, {0, 1}, 16, false);
            require(driver.vehicle->speed > 0 && driver.vehicle->position != hummer.position,
                    "Hummer did not drive using the decoded tuning.");
            driver.nextMissionVehicleActive = true;
            driver.nextMissionVehicleAcquired = true;
            PlaybackMission driverMission(driver, world);
            driverMission.play();
            require(retailMissionRegisterCondition(driverMission.mission, driver.missionConditions,
                                                   {70, hummerRoute.vehicleProtectionCommand}),
                    "The Hummer ProtectCar did not take a Mission slot.");
            driver.vehicle->health = 0;
            driver.vehicle->exploded = true;
            driver.updateMission(world, 16, driverMission.mission);
            driverMission.update(16);
            require(driver.missionFailure == -1 && driver.missionFailureCount == 1,
                    "Live Hummer state did not trigger ProtectCar.");
            require(driver.acknowledgeFailure(world, 1000, true, true, driverMission.mission, driverMission) &&
                    driver.nextMissionVehicleActive && !driver.nextMissionVehicleAcquired && !driver.vehicle &&
                    !driver.missionFailure && driver.missionFailureCount == 1,
                    "Retry did not retain the active Hummer mission and reset the route.");
        }
    }
    require(postFight.placements.size() == 6 && postFight.placements[0].actor == "Juan_00" &&
            postFight.placements[1].actor == "Player" && postFight.placements[0].timeMs == 1500 &&
            postFight.placements[1].timeMs == 1500 &&
            postFight.placements[0].position != postFight.placements[1].position,
            "Post-fight staging lost Juan or the player marker.");
    const auto& juanClips = postFight.actorAnimations.at("Juan_00");
    const auto& playerClips = postFight.actorAnimations.at("Player");
    require(juanClips.size() == 5 && juanClips.front().first.name == "cut_cellphonetalk_idle" &&
            juanClips[1].startMs == 4000 && juanClips[2].first.name == "cut_cellphonetalk_hangup" &&
            playerClips.size() == 4 && playerClips.front().first.name == "cut_gesture_annoyed_idle" &&
            playerClips.back().loop.name == "move_idle",
            "Post-fight Juan or player animation cues did not resolve.");
    require(postFight.cameras.size() == 2 && postFight.cameras[1].startMs == 1500 &&
            postFight.cameras[1].durationMs == 20000 && postFight.fades.size() == 4 &&
            postFight.fades[0].startMs == 1000 && !postFight.fades[0].fadeIn &&
            postFight.fades[1].startMs == 1500 && postFight.fades[1].fadeIn &&
            postFight.fades[2].startMs == 8225 && !postFight.fades[2].fadeIn &&
            postFight.fades[3].startMs == 8725 && postFight.fades[3].fadeIn && postFight.followCameraMs == 8725,
            "Post-fight scene lost its retail camera and fade timing.");
    require(postFight.dialogue.size() == 7 && postFight.dialogue.front().startMs == 3000 &&
            postFight.dialogue.back().startMs == 8225 && postFight.durationMs == 8975 &&
            postFight.dialogue.front().portrait == 1 && postFight.dialogue.back().portrait == 0 &&
            postFight.audio.size() == 2 && postFight.audio.front().timeMs == 1500 &&
            postFight.audio.front().soundId == 16 && postFight.audio.back().action == CityAudioAction::stop &&
            postFight.audio.back().timeMs == 8975 && postFight.nextScript == 84 && postFight.unlockedScript == 18,
            "Post-fight dialogue, audio, or subscript handoff changed.");
    CityPayphonePlayback postFightPlayback;
    unsigned postFightLoops = 0;
    for (size_t line = 0; line < postFight.dialogue.size(); ++line) {
        require(!postFightPlayback.advance(postFight, postFight.durationMs, false,
                    [&](const auto&) { ++postFightLoops; }) && postFightPlayback.activeDialogue() == line,
                "Post-fight playback skipped a blocking line.");
        require(!postFightPlayback.advance(postFight, 0, true, {}),
                "Post-fight playback skipped the return-to-gameplay subscript.");
    }
    require(postFightPlayback.advance(postFight, 750, false, [&](const auto&) { ++postFightLoops; }) &&
            postFightLoops == 2, "Post-fight audio loop start and stop did not dispatch once each.");
    const auto attack = decodeCityActorAttack({29, route.attackCommandPayload});
    require(attack.attacker == "Loco_00" && attack.target == "Player",
            "Payphone handoff lost its authored attacker or victim.");
    require(route.gameplayObjective == "GIVE THE PUNK A BEATIN'" &&
            route.gameplayTutorial.speaker == "Combat" &&
            route.gameplayTutorial.text.find("attack icon") != std::string::npos,
            "Payphone handoff lost its retail fight objective or tutorial.");
    require(route.walk && route.walk->actor == "Juan_00" && route.walk->from != route.walk->to &&
            route.walk->startMs == 10600 && route.walk->durationMs > 0,
            "Payphone scene lost Juan's retail WalkTo marker.");
    const auto walkMs = route.walk->durationMs;
    const auto* farPlayer = cityPayphonePlacement(route, "Player", 500);
    const auto* closePlayer = cityPayphonePlacement(route, "Player", 8800);
    require(!cityPayphonePlacement(route, "Player", 499) && farPlayer && closePlayer &&
            farPlayer->visible && closePlayer->visible && farPlayer->position != closePlayer->position &&
            cityPayphonePlacement(route, "Player", 8799) == farPlayer,
            "Payphone cinematic lost its two authored player placements.");
    const auto* closeJuan = cityPayphonePlacement(route, "Juan_00", 8800);
    const auto* hiddenJuan = cityPayphonePlacement(route, "Juan_00", route.cinematicDurationMs);
    require(route.cinematicPlacements.size() == 7 &&
            closeJuan && closeJuan->visible && hiddenJuan && !hiddenJuan->visible,
            "Payphone cinematic lost Juan's placement or disable cue.");
    const auto* phoneLoco = cityPayphonePlacement(route, "Loco_00", route.cinematicDurationMs - 1);
    const auto* fightLoco = cityPayphonePlacement(route, "Loco_00", route.cinematicDurationMs);
    require(phoneLoco && fightLoco && fightLoco->visible && phoneLoco->position != fightLoco->position,
            "Payphone handoff did not move Loco to the fight marker.");
    for (const std::string_view name : {"Juan_00", "Loco_00"}) {
        const auto actor = std::find_if(opening.actors.begin(), opening.actors.end(), [&](const auto& entry) {
            return entry.payphoneOnly && entry.name == name;
        });
        require(actor != opening.actors.end() && !actor->skins.empty() && actor->animations.size() > 1,
                "Payphone NPC model or animation clips are missing.");
        if (name == "Loco_00")
            require(actor->animations.back().startMs == route.cinematicDurationMs &&
                    actor->animations.back().first.name == "idle_to_combat_hand" &&
                    actor->handPunches && (*actor->handPunches)[0].name == "combat_hand_rightpunch" &&
                    (*actor->handPunches)[1].name == "combat_hand_leftpunch" &&
                    actor->defeatAnimation && actor->defeatAnimation->first.name == "move_idle_to_dead" &&
                    actor->defeatAnimation->loop.name == "move_dead_idle",
                    "Loco lost his scripted combat stance, punch clips, or defeat clips.");
        CitySurface surface{};
        surface.payphoneActor = actor - opening.actors.begin();
        require(!citySurfaceVisible(surface, opening, departing) &&
                !citySurfaceVisible(surface, opening, departing, 499) &&
                citySurfaceVisible(surface, opening, departing, 500) &&
                citySurfaceVisible(surface, opening, departing, route.cinematicDurationMs) == (name == "Loco_00"),
                "Payphone NPC visibility did not match the authored cues.");
    }
    const auto& shots = route.cinematicCameras;
    require(shots.size() == 4 && shots[1].startMs == 500 && shots[1].durationMs == 6000 &&
            shots[3].startMs == 8800 && shots[3].durationMs == 15000 &&
            shots[1].first.eye == opening.namedCameras.at("SceneCamera_payphoneFar_00").eye &&
            shots[3].second.eye == opening.namedCameras.at("SceneCamera_payphoneClose02").eye,
            "Payphone cinematic lost its retail camera timing or endpoints.");
    const auto& fades = route.cinematicFades;
    require(fades.size() == 5 && fades.front().startMs == 0 && fades.front().durationMs == 500 &&
            !fades.front().fadeIn && fades[3].startMs == 8800 && fades[3].fadeIn &&
            fades.back().startMs == 15400 + walkMs && !fades.back().fadeIn,
            "Payphone cinematic lost its authored fade sequence.");
    const auto& lines = route.cinematicDialogue;
    require(lines.size() == 2 && lines[0].startMs == 14600 + walkMs && lines[0].portrait == 18 &&
            lines[1].startMs == 15400 + walkMs && lines[1].portrait == 1 &&
            lines[0].durationMs == 0 && lines[1].durationMs == 0 &&
            !lines[0].text.empty() && !lines[1].text.empty(),
            "Payphone cinematic lost its localized blocking dialogue cues.");
    const auto& audio = route.cinematicAudio;
    require(audio.size() == 2 && audio[0].timeMs == 500 && audio[1].timeMs == 15900 + walkMs &&
            audio[0].soundId == 42 && audio[1].soundId == 42 &&
            audio[0].action == CityAudioAction::playPriorityLoop && audio[1].action == CityAudioAction::stop,
            "Payphone cinematic lost its priority sound start or stop.");
    CityPayphonePlayback payphone;
    std::vector<CityAudioAction> played;
    const auto advancePayphone = [&](double delta, bool pressed = false) {
        return payphone.advance(route, delta, pressed, [&](const auto& cue) { played.push_back(cue.action); });
    };
    require(!advancePayphone(route.cinematicDurationMs) && payphone.elapsedMs() == lines[0].startMs &&
            payphone.activeDialogue() == 0 && played == std::vector{CityAudioAction::playPriorityLoop},
            "Payphone timeline passed its first dialogue or played the stop too early.");
    require(!advancePayphone(1000) && payphone.elapsedMs() == lines[0].startMs && payphone.activeDialogue() == 0,
            "Payphone timeline advanced during manual dialogue.");
    require(!advancePayphone(1000, true) && !payphone.activeDialogue() &&
            !advancePayphone(800) && payphone.activeDialogue() == 1,
            "Payphone timeline did not wait for a separate dismissal of its second line.");
    require(!advancePayphone(0, true) && advancePayphone(500) && route.cinematicDurationMs == 15900 + walkMs &&
            played == std::vector{CityAudioAction::playPriorityLoop, CityAudioAction::stop},
            "Payphone timeline did not complete with the authored audio stop.");
    auto outside = route.departure;
    outside[2] += route.departureRadius - 1;
    departing.player = CityPlayerPose{outside, 0};
    departing.advancePayphone(opening, route.departureDelayMs, departingMission.mission, departingMission);
    require(!departing.payphoneActive, "WaitEscape advanced below its authored distance.");
    departing.player->position[2] += 1;
    departing.advancePayphone(opening, 0, departingMission.mission, departingMission);
    departing.vehicle = CityVehiclePose{actor.position, actor.rotationDegrees[2]};
    departing.vehicle->exploded = true;
    departing.updateMission(opening, 0, departingMission.mission);
    departingMission.update(16);
    require(departing.payphoneActive && !departing.missionFailure &&
                departingMission.mission.registeredConditions() == 0 && departing.missionConditions.size() == 0,
            "Opening still failed on vehicle destruction after clearing conditions.");
    departing.player->position = route.destination.position;
    departing.player->position[2] += route.destination.radius;
    departing.advancePayphone(opening, 0, departingMission.mission, departingMission);
    require(!departing.payphoneReached, "Checkpoint accepted the exact radius boundary.");
    departing.player->position[2] -= 1;
    departing.advancePayphone(opening, 0, departingMission.mission, departingMission);
    require(departing.payphoneReached, "Checkpoint did not accept a position inside its radius.");

    const auto failure = rasterRetailSpriteAnimation(assets, "cinematics_hud.bsprite", "FAILED", 480, 320);
    require(failure.size() == 5 && failure.back().duration == 1 &&
            std::all_of(failure.begin(), failure.end() - 1, [](const auto& step) { return step.duration == 3; }),
            "Retail failure animation timing changed.");
    require(failure.back().image.bgra != failure[failure.size() - 2].image.bgra &&
            std::any_of(failure.back().image.bgra.begin(), failure.back().image.bgra.end(),
                        [](uint32_t pixel) { return pixel >> 24; }),
            "Retail failure artwork was not composed.");
    std::cout << "Opening ProtectCar command registered and gated failure on the explosion flag.\n";
    CityVehiclePose anchored{actor.position, actor.rotationDegrees[2]};
    const auto origin = cityVehicleSmokeFrame(actor, anchored);
    anchored.position[0] += 50;
    const auto movedOrigin = cityVehicleSmokeFrame(actor, anchored);
    require(origin && movedOrigin && std::abs(movedOrigin->origin[0] - origin->origin[0] - 50) < 0.01f,
            "Smoke anchor did not follow the retail Lincoln.");
    for (const auto& [path, emitter] : std::array<std::pair<const char*, const char*>, 3>{{
        {"p_smoke_00.bdae", "IrrPCloud01-emitter"},
        {"p_fire_00.bdae", "p_fire_00-emitter"},
        {"p_explosion_00.bdae", "dirt02-emitter"}
    }}) {
        const auto effect = loadCityScene(assets, path);
        require(effect.particleEmitters.size() == 1 && effect.particleEmitters.front().name == emitter,
                "Retail vehicle effect emitter did not decode.");
        require(cityParticleTexture(effect) == (std::string_view(path) == "p_smoke_00.bdae" ? "smoke.tga" : "fire.tga"),
                "Retail vehicle effect texture did not bind.");
        require(effect.materials.size() == 1 && cityParticleMaterialMode(effect.materials.begin()->second.mode) ==
                (std::string_view(path) == "p_smoke_00.bdae" ? CityMaterialMode::textureVertexAlpha : CityMaterialMode::additive),
                "Retail smoke, fire, or explosion selected the wrong prepared particle material mode.");
        const auto& definition = effect.particleEmitters.front();
        const auto node = std::find_if(effect.nodes.begin(), effect.nodes.end(), [&](const CityNode& entry) {
            return std::find(entry.particleEmitters.begin(), entry.particleEmitters.end(), definition.name) !=
                   entry.particleEmitters.end();
        });
        require(node != effect.nodes.end(), "Particle instance did not bind to a scene node.");
        const auto clip = readCityParticleClip(libraries, effect); // OG-393: the load's owner
        const auto nodeIndex = static_cast<size_t>(node - effect.nodes.begin());
        const auto& birthRate = definition.tracks.at(CityParticleParameter::birthRate);
        const bool fire = definition.name == "p_fire_00-emitter";
        const bool explosion = definition.name == "dirt02-emitter";
        require(effect.diffuseColors.size() == (fire ? 31 : explosion ? 34 : 101),
                "Particle material track did not retain its retail key count.");
        // OG-160: the bound DiffuseColorTrack is the original getValue (retail_particles_test
        // compares it with original execution); alpha-only tracks keep the copied base word 4.
        const auto colorSystem = cityParticleSystem(effect);
        require(static_cast<bool>(colorSystem.diffuseColorTrack), "Particle material track was not bound.");
        const auto lateColor = colorSystem.diffuseColorTrack(
            static_cast<int32_t>(effect.diffuseColors.back().timeMs * 0.95f), 0, 0);
        require((lateColor >> 24) < 255 && (lateColor >> 24) > 0, "Particle material opacity did not fade with age.");
        if (fire) require((colorSystem.diffuseColorTrack(0, 0, 0) & 0xffffff) == 4,
                          "Particle alpha track lost the original copied base word.");
        require(definition.direction == std::array<float, 3>{0, 0, fire ? 0.5f : 1.f} &&
                definition.directionVariation == (explosion ? 0.3f : fire ? 0.25f : 0.1f),
                "Retail particle direction or direction variation changed.");
        require(definition.type == 0 && definition.maxParticles > 0 && definition.targetSize >= 200 &&
                definition.dimensions[0] > 0 && birthRate.front().timeMs == 0 && birthRate.front().value == 0 &&
                birthRate.at(1).timeMs == 33 && birthRate.at(1).value > 0,
                "Retail vehicle emitter parameters or birth-rate track changed.");
        if (explosion) {
            const auto first = cityParticleFrame(effect, nodeIndex, clip, 0, {});
            const auto later = cityParticleFrame(effect, nodeIndex, clip, clip.durationMs, {});
            require(first.origin[2] != later.origin[2] && clip.durationMs == 1100,
                    "Retail explosion scene did not move its emitter along its Z track.");
            require(definition.tracks.size() == 5 && birthRate.at(1).value == 300 &&
                    birthRate.at(7).timeMs == 233 && birthRate.at(7).value == 0,
                    "Explosion emission did not match its retail burst.");
            auto burst = cityParticleSystem(effect);
            burst.settings.birthRate = cityParticleBirthRate(definition, 100);
            burst.update(0.1f);
            require(burst.particles().size() == 30, "Explosion track did not reach its retail particle limit.");
            require(std::any_of(burst.particles().begin(), burst.particles().end(), [](const RetailParticle& particle) {
                return std::abs(particle.velocity[0]) > 1 && std::abs(particle.velocity[1]) > 1;
            }), "Explosion emitted only along its authored axis.");
            require(std::all_of(burst.particles().begin(), burst.particles().end(), [](const RetailParticle& particle) {
                const auto& v = particle.velocity;
                const auto speed = std::hypot(v[0], v[1], v[2]);
                return v[2] > 0 && speed >= 225 && speed <= 375;
            }), "Explosion direction variance changed the authored speed range.");
            burst.settings.birthRate = 0;
            burst.update(1.3f);
            require(burst.particles().empty(), "Explosion burst persisted beyond its retail lifetime.");
        }
    }
    const auto first = geometry.vertices.begin() + geometry.vehicleFirstVertex;
    const std::vector<CityVertex> rest(first, first + geometry.vehicleVertexCount);
    require(geometry.wheels.size() == 4 &&
            std::count_if(geometry.wheels.begin(), geometry.wheels.end(),
                          [](const CityWheelRange& wheel) { return wheel.steers; }) == 2,
            "Lincoln wheel geometry did not bind to two front and two rear wheels.");
    CityVehiclePose wheelPose{actor.position, actor.rotationDegrees[2]};
    std::vector<CityVertex> posed(rest.size());
    {
        CityTerrain slope;
        const auto point = [&](float x, float y) {
            return std::array{actor.position[0] + x, actor.position[1] + y, actor.position[2] + 0.07f*x + 0.03f*y};
        };
        slope.ground = {{point(-500, -500), point(500, -500), point(500, 500)},
                        {point(-500, -500), point(500, 500), point(-500, 500)}};
        const auto offsets = cityVehicleWheelOffsets(actor, wheelPose, geometry.wheels, slope);
        const auto mounts = cityVehicleLightFrames(actor, wheelPose);
        const auto raisedMounts = cityVehicleLightFrames(actor, wheelPose, geometry.wheels, offsets);
        poseCityVehicle(actor, wheelPose, rest, geometry.wheels, geometry.vehicleMorphs, posed.data(), offsets);
        std::array<bool, 2> matched{};
        for (size_t i = 0; i < geometry.wheels.size(); ++i) {
            const auto& wheel = geometry.wheels[i];
            const auto height = 0.07f*(wheel.pivot[0] - actor.position[0]) + 0.03f*(wheel.pivot[1] - actor.position[1]);
            require(std::abs(offsets.at(i) - height) < 0.005f &&
                    std::abs(posed[wheel.firstVertex].position[2] - rest[wheel.firstVertex].position[2] - height) < 0.005f,
                    "Retail Lincoln wheel did not follow its sampled height.");
            if (wheel.steers) continue;
            const auto side = wheel.left ? 1u : 0u;
            require(!matched[side] && std::abs(raisedMounts->at(side).origin[2] - mounts->at(side).origin[2] - height) < 0.005f,
                    "Retail Lincoln light mount did not follow its own rear wheel.");
            matched[side] = true;
        }
        require(matched[0] && matched[1], "Retail Lincoln did not bind both rear wheel heights.");
        auto running = wheelPose;
        updateCityVehicleSuspension(actor, running, geometry.wheels, slope, 20);
        const auto suspended = cityVehicleWheelOffsets(actor, running, geometry.wheels, slope);
        require(std::hypot(running.chassisTilt[0], running.chassisTilt[1]) > 1,
                "The four wheel contacts did not tilt the Lincoln chassis.");
        const auto tiltedMounts = cityVehicleLightFrames(actor, running);
        require(tiltedMounts->front().axes != mounts->front().axes,
                "The light mount did not follow the Lincoln chassis rotation.");
        poseCityVehicle(actor, running, rest, geometry.wheels, geometry.vehicleMorphs, posed.data());
        const auto firstBodyVertex = geometry.vehicleMorphs.front().firstVertex;
        require(posed[firstBodyVertex].position != rest[firstBodyVertex].position &&
                posed[firstBodyVertex].normal != rest[firstBodyVertex].normal,
                "The Lincoln chassis rotation did not affect the body pose.");
        for (size_t i = 0; i < offsets.size(); ++i) {
            require(std::abs(running.suspension.at(i).speed + 0.196f) < 0.0001f &&
                    std::abs(suspended.at(i) + offsets[i] + 0.00392f) < 0.0001f,
                    "Retail suspension impulse or ground change was integrated incorrectly.");
        }
        updateCityVehicleSuspension(actor, running, geometry.wheels, slope, 20);
        for (size_t i = 0; i < offsets.size(); ++i) {
            const float speed = -0.196f + 0.02f * (-35000.f / 425 * suspended[i] + 5 * 0.196f - 9.8f);
            require(std::abs(running.suspension.at(i).speed - speed) < 0.0001f,
                    "Retail spring and damper did not carry velocity into the next tick.");
        }
        CityTerrain rampTerrain;
        rampTerrain.jumpRamps.push_back({slope.ground[0], slope.ground[1]});
        const auto flat = [&](float x, float y) {
            return std::array{actor.position[0] + x, actor.position[1] + y, actor.position[2] - 25};
        };
        rampTerrain.ground = {{flat(-500, -500), flat(500, -500), flat(500, 500)},
                              {flat(-500, -500), flat(500, 500), flat(-500, 500)}};
        const auto rampOffsets = cityVehicleWheelOffsets(actor, wheelPose, geometry.wheels, rampTerrain);
        require(rampOffsets == offsets, "Wheel contacts selected the ground below the jump ramp.");
        auto rampPose = wheelPose;
        updateCityVehicleSuspension(actor, rampPose, geometry.wheels, rampTerrain, 20);
        require(rampPose.chassisTilt == running.chassisTilt, "Ramp contact did not carry the authored slope into chassis tilt.");
        rampPose.airborne = true;
        updateCityVehicleSuspension(actor, rampPose, geometry.wheels, rampTerrain, 20);
        require(rampPose.chassisTilt == running.chassisTilt &&
                rampPose.suspension.front().lastGround == rampOffsets.front(),
                "Airborne suspension picked up a new terrain contact.");
        const auto previousTilt = running.chassisTilt;
        updateCityVehicleSuspension(actor, running, geometry.wheels, CityTerrain{}, 0);
        require(running.chassisTilt == previousTilt && running.suspension.front().lastGround == offsets.front(),
                "A missing wheel contact injected a false terrain sample.");
    }
    const auto checkWheelPose = [&](const CityVehiclePose& pose, bool frontOnly) {
        poseCityVehicle(actor, pose, rest, geometry.wheels, geometry.vehicleMorphs, posed.data());
        size_t moved = 0, expected = 0;
        for (const auto& wheel : geometry.wheels) {
            require(wheel.radius > 20 && wheel.radius < 60, "Unexpected retail tire radius.");
            size_t wheelMoved = 0;
            for (size_t i = wheel.firstVertex; i < wheel.firstVertex + wheel.vertexCount; ++i) {
                const auto& a = rest[i].position;
                const auto& b = posed[i].position;
                wheelMoved += std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) > 0.1;
            }
            const bool shouldMove = !frontOnly || wheel.steers;
            require((wheelMoved > 0) == shouldMove, "Wheel pose moved the wrong nodes.");
            expected += wheelMoved;
        }
        for (size_t i = 0; i < rest.size(); ++i) {
            const auto& a = rest[i].position;
            const auto& b = posed[i].position;
            moved += std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) > 0.1;
        }
        require(moved == expected, "Wheel pose deformed a non-wheel part.");
    };
    wheelPose.steering = 25;
    checkWheelPose(wheelPose, true);
    wheelPose.steering = 0;
    wheelPose.wheelTravel = 50;
    checkWheelPose(wheelPose, false);
    CityPlayback playback;
    playback.elapsedMs = actor.startMs;
    playback.vehicle = CityVehiclePose{actor.position, actor.rotationDegrees[2]};
    require(geometry.vehicleMorphs.size() == 1, "Retail Lincoln lost its body morph draw range.");
    const auto& bodyRange = geometry.vehicleMorphs.front();
    const auto& bodyMorph = actor.model.morphControllers.at(bodyRange.controller);
    require(std::any_of(geometry.skins.begin(), geometry.skins.end(), [&](const CitySkinRange& skin) {
        return skin.actor == *opening.vehicleActor &&
               skin.firstVertex == geometry.vehicleFirstVertex + bodyRange.firstVertex;
    }), "Retail Lincoln body morph did not bind to the animated body skin.");
    const auto checkBodyMorph = [&](size_t targetIndex, float weight, bool animateDoor) {
        auto& vehicle = *playback.vehicle;
        vehicle.doorAction.reset();
        if (animateDoor) vehicle.doorAction = CityVehiclePose::DoorAction{0, false, 400};
        const auto pose = [&] {
            poseCityVehicle(actor, vehicle, rest, geometry.wheels, geometry.vehicleMorphs,
                            geometry.vertices.data() + geometry.vehicleFirstVertex);
            poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
        };
        vehicle.rearDeformation = vehicle.frontDeformation = 0;
        pose();
        const auto first = geometry.vertices.begin() + geometry.vehicleFirstVertex + bodyRange.firstVertex;
        const auto& shape = actor.model.meshes.at(bodyMorph.targets.at(targetIndex).mesh);
        const std::vector<CityVertex> before(first, first + shape.positions.size());
        (targetIndex == 0 ? vehicle.rearDeformation : vehicle.frontDeformation) = weight;
        pose();
        size_t moved = 0, changedNormals = 0;
        for (size_t i = 0; i < shape.positions.size(); ++i) {
            const auto& vertex = first[i];
            const auto& local = shape.positions[i];
            moved += vertex.position != before[i].position;
            changedNormals += vertex.normal != before[i].normal;
            if (animateDoor) continue;
            for (size_t axis = 0; axis < 3; ++axis) {
                const auto& bind = bodyRange.bindTransform;
                const float full = bind[3][axis] + local[0]*bind[0][axis] + local[1]*bind[1][axis] + local[2]*bind[2][axis];
                const float expected = before[i].position[axis] * (1 - weight) + full * weight;
                require(std::abs(vertex.position[axis] - expected) < 0.005f,
                        "Vehicle damage did not interpolate toward the authored body shape.");
            }
        }
        require(moved > 0 && changedNormals > 0, "The damage morph did not reach the body positions and normals.");
        vehicle.doorAction.reset();
        vehicle.rearDeformation = vehicle.frontDeformation = 0;
        pose();
    };
    checkBodyMorph(0, 1.f, false);
    checkBodyMorph(1, 0.5f, false);
    checkBodyMorph(0, 1.f, true);
    const auto countInterior = [&](bool visible) {
        return std::count_if(geometry.surfaces.begin(), geometry.surfaces.end(), [&](const CitySurface& surface) {
            return !surface.payphoneActor && surface.vehicleInterior &&
                citySurfaceVisible(surface, opening, playback) == visible;
        });
    };
    const auto interior = countInterior(false);
    require(interior > 0 && countInterior(true) == 0, "Closed Lincoln exposed its interior surfaces.");
    const auto exterior = std::count_if(geometry.surfaces.begin(), geometry.surfaces.end(),
        [](const CitySurface& surface) { return !surface.payphoneActor && surface.vehicleExterior; });
    const auto countCulled = [&] {
        return std::count_if(geometry.surfaces.begin(), geometry.surfaces.end(),
            [&](const CitySurface& surface) { return !surface.payphoneActor && citySurfaceCullBackfaces(surface, playback); });
    };
    require(exterior > 0 && countCulled() == exterior, "Closed Lincoln exterior did not cull backfaces.");
    float roofArea = 0;
    for (const auto& surface : geometry.surfaces) {
        if (surface.payphoneActor || !surface.vehicleExterior) continue;
        for (size_t i = surface.firstIndex; i < surface.firstIndex + surface.indexCount; i += 3) {
            const auto& a = geometry.vertices[geometry.indices[i]].position;
            const auto& b = geometry.vertices[geometry.indices[i + 1]].position;
            const auto& c = geometry.vertices[geometry.indices[i + 2]].position;
            if (std::min({a[2], b[2], c[2]}) - actor.position[2] < 125) continue;
            roofArea += (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        }
    }
    require(roofArea > 0, "Lincoln roof winding would cull the outward faces.");

    for (const size_t side : {0u, 1u}) {
        for (const double sampleMs : {400.0, 700.0, 566.0}) {
            auto& vehicle = *playback.vehicle;
            const bool exiting = sampleMs == 566.0;
            vehicle.doorAction = CityVehiclePose::DoorAction{side, exiting, sampleMs};
            require(countInterior(true) == interior && countInterior(false) == 0,
                    "Door transition did not render the interior surfaces.");
            require(countCulled() == 0, "Door transition still culled the exterior backfaces.");
            poseCityVehicle(actor, vehicle, rest, geometry.wheels, geometry.vehicleMorphs,
                            geometry.vertices.data() + geometry.vehicleFirstVertex);
            poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
            size_t moved = 0, stationary = 0;
            for (size_t i = 0; i < rest.size(); ++i) {
                const auto& a = rest[i].position;
                const auto& b = geometry.vertices[geometry.vehicleFirstVertex + i].position;
                const auto distance = std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
                require(std::isfinite(distance) && distance < 250, "Door animation displaced a vertex outside the vehicle.");
                if (distance > 1) ++moved;
                else ++stationary;
            }
            require(moved && stationary, "Door animation did not move part of the vehicle.");
            const char* phase = exiting ? " exit" : sampleMs == 400.0 ? " opening" : " closing";
            std::cout << (side == 0 ? "Left" : "Right") << phase
                      << " displaced " << moved << " of " << rest.size() << " vehicle vertices.\n";
        }
    }
    const auto playerRange = std::find_if(geometry.skins.begin(), geometry.skins.end(),
        [&](const CitySkinRange& range) { return opening.actors[range.actor].name == "Player"; });
    require(playerRange != geometry.skins.end(), "Opening player skin is missing.");
    const auto& player = opening.actors[playerRange->actor];
    playback.elapsedMs = std::max(player.startMs, actor.startMs);
    playback.player = CityPlayerPose{actor.position, actor.rotationDegrees[2]};
    for (const size_t side : {0u, 1u}) {
        const auto& clips = (*opening.vehicleCharacterClips)[side];
        const auto& skin = player.skins[playerRange->skin];
        const auto samplePlayer = [&](bool exiting, double ms) {
            playback.vehicle->doorAction = CityVehiclePose::DoorAction{side, exiting, ms};
            poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
            const auto begin = geometry.vertices.begin() + playerRange->firstVertex;
            return std::vector<CityVertex>(begin, begin + skin.vertices.size());
        };
        const auto baseline = samplePlayer(false, 0);
        const auto sampleChangesPose = [&](bool exiting, double ms) {
            const auto posed = samplePlayer(exiting, ms);
            size_t moved = 0;
            for (size_t i = 0; i < posed.size(); ++i) {
                const auto& position = posed[i].position;
                const auto& rest = baseline[i].position;
                const auto distance = std::hypot(position[0] - rest[0], position[1] - rest[1], position[2] - rest[2]);
                require(std::isfinite(distance) && distance < 500, "Unbounded player vehicle pose.");
                moved += distance > 1;
            }
            require(moved > posed.size() / 2, "Player vehicle clip did not update the skin.");
        };
        sampleChangesPose(false, clips.open.durationMs / 2.0);
        sampleChangesPose(false, clips.open.durationMs + clips.enter.durationMs / 2.0);
        sampleChangesPose(false, clips.open.durationMs + clips.enter.durationMs + clips.close.durationMs / 2.0);
        sampleChangesPose(true, clips.exit.durationMs / 2.0);
        std::cout << (side == 0 ? "Left" : "Right") << " player door, entry, close, and exit poses passed.\n";
    }
    auto& vehicle = *playback.vehicle;
    vehicle.doorAction.reset();
    vehicle.occupied = true;
    require(countInterior(false) == interior, "Closed interior stayed visible while driving.");
    require(countCulled() == exterior, "Exterior culling did not resume while driving.");
    vehicle.seatedMs = 125;
    poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
    const auto start = geometry.vertices[playerRange->firstVertex].position;
    vehicle.position[0] += 120;
    vehicle.seatedMs += opening.vehicleSeated->durationMs;
    poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
    const auto end = geometry.vertices[playerRange->firstVertex].position;
    require(std::abs(end[0] - start[0] - 120) < 0.05f &&
            std::abs(end[1] - start[1]) < 0.05f && std::abs(end[2] - start[2]) < 0.05f,
            "Seated player did not follow the vehicle or loop its pose.");
    std::cout << "Seated player stays attached to the vehicle across an idle loop.\n";
    vehicle.occupied = false;
    const auto& gestures = opening.payphone->playerAnimations;
    require(gestures.size() == 1 && gestures.front().startMs == 2300 &&
            gestures.front().first.name == "cut_gesture_talk_angryhand" &&
            gestures.front().loop.name == "move_idle",
            "Payphone player gesture or idle transition did not resolve.");
    const auto sampleGesture = [&](double time) {
        poseCityActors(opening, geometry.skins, playback, geometry.vertices.data(), time);
        return geometry.vertices[playerRange->firstVertex].position;
    };
    const auto gestureStart = sampleGesture(gestures.front().startMs);
    const auto gestureMiddle = sampleGesture(gestures.front().startMs + gestures.front().first.durationMs / 2.);
    require(gestureStart != gestureMiddle, "Payphone gesture did not change the player skin pose.");
}

// OG-415: the ported melee AI (NPC::attackTarget() 0x2ff5d1, Character::punch 0x2f710d, Character::punched 0x2f6c45,
// NPC::Update 0x2ffe0d's get-up) over CityPlayback. Clips are synthetic: each id's interval is its own, a punch lasts
// 600 ms, the run / walk roots move 400 cm/s.
CityAnimationClip meleeTestClip(int32_t id, const char* name)
{
    uint32_t duration = 600;
    switch (id) {
    case 36: case 39: case 40: case 89: case 165: case 188: case 202: duration = 1000; break;
    case 83: case 84: case 85: duration = 400; break;
    case 86: case 175: duration = 800; break;
    case 162: duration = 500; break;
    case 164: duration = 700; break;
    case 143: duration = 300; break;
    case 50: duration = 1000; break; // OG-422: the gun clips' anim_ingame lengths
    case 51: duration = 866; break;
    case 52: duration = 100; break;
    case 53: duration = 200; break;
    case 54: duration = 267; break;
    case 140: duration = 134; break;
    default: break;
    }
    const int32_t start = id * 10000;
    CityAnimationClip clip{name, duration, {}, CityAnimationSource{uint32_t(id), start, start + int32_t(duration)}};
    if (id == 39 || id == 40 || id == 188 || id == 202) {
        CityAnimationChannel root{};
        root.transform = CityAnimationTransform::translation;
        root.target = "Bip01-node";
        root.clipStartMs = start;
        root.keys = CityAnimationKeys{{start, {0, 0, 0, 0}}, {start + int32_t(duration), {0, 400, 0, 0}}};
        clip.channels.push_back(root);
    }
    return clip;
}

std::map<int32_t, CityAnimationClip> meleeTestClips()
{
    std::map<int32_t, CityAnimationClip> clips;
    for (const auto& [id, name] : cityMeleeClipNames) clips.emplace(id, meleeTestClip(id, name));
    return clips;
}

// Loco_00's record words (shared_gameplay.gmap): +4 0x244, category 6, context 1, delay 500..1500, +392 weapon 1
// (the Beretta). OG-422: the unarmed tests below give the NPC weapon 0 (an NPCWeapon(Loco_00, 0)).
CityNpcRecord meleeTestRecord(uint32_t flags4 = 0x244, int32_t weapon = 0)
{
    return {flags4, {6, 1, 69, 1, 2, 0, 100, 1500, 500, 4000000, weapon}};
}

CityOpening meleeTestOpening(float attackerYaw)
{
    CityOpening opening;
    auto& route = opening.payphone.emplace();
    route.handRangeCm = 150; // Fists (metatype 50): range 150, cone 25, damage 12
    route.handConeDegrees = 25;
    route.handDamage = 12;
    // OG-453: the player's Weapon (WeaponManager::getCurrentWeapon: Fists) for PlayerTest::attack's range reads.
    route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
    route.cinematicPlacements.push_back({0, "Loco_00", {0, 0, 0}, {0, 0, attackerYaw}, true});
    auto& attacker = opening.actors.emplace_back();
    attacker.name = "Loco_00";
    attacker.payphoneOnly = true;
    attacker.npcRecord = meleeTestRecord();
    attacker.npcHealth = 100;
    attacker.combatClips = meleeTestClips();
    auto& player = opening.actors.emplace_back();
    player.name = "Player";
    player.handPunches = std::array{CityAnimationClip{"right", 100, {}}, CityAnimationClip{"left", 200, {}}};
    player.combatClips = meleeTestClips();
    return opening;
}

void verifyMeleeAi()
{
    auto terrain = flatTerrain();
    RetailRandom48 random;
    {
        // Pursuit and the punch contact (the payphone attacker, ActorAttack(Loco_00, Player)).
        auto opening = meleeTestOpening(0); // facing (0, -1): the player
        CityPlayback playback;
        playback.random48 = &random;
        playback.player = CityPlayerPose{{0, -400, 0}, 0};
        playback.updateLocoFight(opening, terrain, 16);
        require(!playback.payphonePursuer, "Pursuit began before ActorAttack.");
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        const auto& melee = playback.payphoneMelee;
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.payphonePursuer && (melee.flags356 & 0x40u) && melee.target == std::optional<std::string>("Player"),
                "ActorAttack did not issue NPC::attackTarget(Player).");
        require(melee.clock.animation == 39 && melee.clock.rootMotion && melee.clock.loop,
                "Out of range, the NPC did not run (context 1: civil_man_run, 39).");
        int frames = 0;
        for (; frames < 200 && melee.clock.animation != 89; ++frames) {
            playback.updateLocoFight(opening, terrain, 16);
            require(playback.playerHealth == 300, "The NPC hit the player while out of range.");
        }
        const auto distance = std::abs(playback.payphonePursuer->position[1] - playback.player->position[1]);
        require(melee.clock.animation == 89 && distance <= 150 && distance > 150 - 6.5f,
                "The NPC did not stop in Fists range at combat idle (89).");
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == 288 && melee.clock.animation == 94 && melee.clock.cursor == 0,
                "The first punch did not hit in the frame NPC::attackTarget() threw it (rightpunch 94).");
        require(playback.playerCombat.clock.animation == 84 && melee.punchIndex == 2,
                "The player did not take Character::punched's rightpunch reaction (84), or nextPunch did not run.");
        require(melee.attackDelay >= 500 && melee.attackDelay < 1500 && melee.attackTime == int32_t(playback.meleeRealTimeMs),
                "The attack delay is not lrand48 % (max - min) + min from the attack's time.");
        // The cadence: a hit only from combat idle once the delay has passed; the fourth hit is the uppercut (95),
        // a knockdown (86) the punches cannot hit, then 164 the NPC waits for.
        std::vector<int32_t> hits{94};
        bool sawKnockdown = false, sawGetUp = false;
        for (int step = 0; step < 900; ++step) {
            const auto before = melee;
            const auto healthBefore = playback.playerHealth;
            const auto reactionBefore = playback.playerCombat.clock.animation;
            const auto reactionCursor = playback.playerCombat.clock.cursor;
            playback.updateLocoFight(opening, terrain, 16);
            if (melee.attackTime != before.attackTime)
                require(melee.attackDelay >= 500 && melee.attackDelay < 1500, "An attack delay left [500, 1500).");
            if (playback.playerHealth < healthBefore) {
                require(healthBefore - playback.playerHealth == 12, "A punch did not deal the Fists damage.");
                require(before.clock.animation == 89 &&
                            playback.meleeRealTimeMs > uint32_t(before.attackTime + before.attackDelay),
                        "A punch hit before the attack delay passed or outside combat idle.");
                // The player's reaction updates first: a 164 that ends this frame leaves the player hittable.
                require(reactionBefore != 86 && (reactionBefore != 164 || reactionCursor + 16 >= 700),
                        "A punch hit the knocked-down player.");
                hits.push_back(melee.clock.animation);
            }
            if (playback.playerCombat.clock.animation == 86) {
                sawKnockdown = true;
                require(playback.playerReactionLocked(), "The knockdown did not lock the player.");
            }
            if (playback.playerCombat.clock.animation == 164) sawGetUp = true;
            if (sawGetUp && playback.playerCombat.clock.animation == -1 && hits.size() >= 5) break;
        }
        require(hits.size() >= 5 && hits[1] == 92 && hits[2] == 93 && hits[3] == 95 && hits[4] == 94,
                "The punches did not cycle 94, 92, 93, 95 (s_fistsCombatSequence) on each hit.");
        require(sawKnockdown && sawGetUp, "The uppercut did not knock the player down (86) and up (164).");
        // Out of reach the NPC runs again instead of punching.
        playback.player->position[1] -= 300;
        const auto health = playback.playerHealth;
        for (int step = 0; step < 3; ++step) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == health && (melee.clock.animation == 39 || melee.clock.animation == 94 ||
                                                    melee.clock.animation == 92 || melee.clock.animation == 93 ||
                                                    melee.clock.animation == 95),
                "The NPC punched a player out of reach.");
    }
    {
        // Facing: an NPC in range facing away turns turnStep (10) degrees a frame before its first punch.
        auto opening = meleeTestOpening(180); // facing (0, 1), away from the player
        CityPlayback playback;
        playback.random48 = &random;
        playback.player = CityPlayerPose{{0, -100, 0}, 0};
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        int frames = 0;
        for (; frames < 40 && playback.playerHealth == 300; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == 288 && frames >= 15 && frames <= 22,
                "The NPC did not turn to face the player (isFacingTarget, 10 degrees a frame) before punching.");
    }
    {
        // OG-415 review: the run root motion stops short of a solid wall (crossesWall), as the old pursuit did.
        auto opening = meleeTestOpening(0);
        auto walled = flatTerrain();
        walled.walls = {{{{-100, -40, 0}, {100, -40, 0}, {100, -40, 200}}},
                        {{{-100, -40, 0}, {100, -40, 200}, {-100, -40, 200}}}};
        CityPlayback playback;
        playback.random48 = &random;
        playback.player = CityPlayerPose{{0, -400, 0}, 0};
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        for (int step = 0; step < 40; ++step) playback.updateLocoFight(opening, walled, 16);
        require(playback.payphonePursuer && playback.payphonePursuer->position[1] > -40 &&
                    playback.payphoneMelee.clock.animation == 39 && playback.playerHealth == 300,
                "The NPC's run crossed a solid wall.");
    }
    {
        // The player's punch: Character::punched on the NPC with +4 bit 2 (OG-453: the first press goes to the idle,
        // so Character::punch selects 144 idle_to_combat_hand_rightpunch -> flinch 83).
        // OG-423: PlayerTest::attack 0x305a1d -> Character::punch 0x2f710d calls Character::punched in the same
        // call, so the flinch and the damage land in the frame of the press; the clip's later frames add nothing.
        // OG-447: without bit 2 Character::punch's filter (0x2f71cc) reaches no punched: no flinch, no damage.
        auto opening = meleeTestOpening(0);
        for (const uint32_t flags4 : {0x244u, 0x240u}) {
            opening.actors.front().npcRecord = meleeTestRecord(flags4);
            CityPlayback fighter;
            fighter.random48 = &random;
            fighter.player = CityPlayerPose{{0, 0, 0}, 0};
            fighter.payphonePursuer = CityPlayerPose{{0, 80, 0}, 0};
            fighter.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
            fighter.payphoneMelee.flags4 = flags4;
            // OG-453: standing (civil_man_idle 36): at -1 Character::isDown holds, and PlayerTest::attack kicks.
            fighter.payphoneMelee.clock.animation = 36;
            fighter.payphoneMelee.clock.loop = true;
            fighter.payphoneOpponentHealth = 20;
            fighter.punchPayphoneOpponent(opening, terrain, 0, true, true);
            require(fighter.payphoneOpponentHealth == (flags4 & 4 ? 8 : 20) &&
                        fighter.payphoneMelee.clock.animation == (flags4 & 4 ? 83 : 36),
                    "The player's punch did not apply Character::punched in the frame of the press, or reached an "
                    "NPC without +4 bit 2 (Character::punch's filter).");
            fighter.punchPayphoneOpponent(opening, terrain, 50, false, true);
            fighter.punchPayphoneOpponent(opening, terrain, 50, false, true);
            require(fighter.payphoneOpponentHealth == (flags4 & 4 ? 8 : 20),
                    "The player's punch landed a second contact during its clip.");
            fighter.playerCombat.clock.animation = 86; // knocked down: no new punch
            fighter.playerCombat.clock.loop = false;
            fighter.punchPayphoneOpponent(opening, terrain, 50, false, true);
            fighter.punchPayphoneOpponent(opening, terrain, 0, true, true);
            require(!fighter.playerPunching(), "The knocked-down player started a punch.");
        }
    }
    {
        // NPC against NPC (opcode 46's scripted fights): the uppercut knocks the victim down (86, then -1) and
        // NPC::Update selects 164 once +448 passes 2999 ms.
        auto opening = meleeTestOpening(0);
        auto& friendActor = opening.actors.emplace_back(opening.actors.front());
        friendActor.name = "Juan_00";
        CityPlayback playback;
        playback.random48 = &random;
        playback.player = CityPlayerPose{{20000, 0, 0}, 0};
        playback.spawnFightOpponent(opening, terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
        playback.spawnFightOpponent(opening, terrain, {0, "Juan_00", {0, -120, 0}, {0, 0, 180}, true}, false);
        auto& loco = playback.locoOpponents.at("Loco_00");
        auto& juan = playback.locoOpponents.at("Juan_00");
        loco.side = CityFightOpponent::Side::hostile;
        juan.side = CityFightOpponent::Side::friendly;
        loco.scriptedMelee = juan.scriptedMelee = true;
        loco.faction = 2; // AttackAsBad / AttackAsGood's +424 stores
        juan.faction = 1;
        loco.health = juan.health = 1000;
        RetailFactions factions;
        factions.init();
        playback.factions = &factions;
        // OG-423: opcode 46 issues NPC::attackTarget(NULL) (getAttackableTarget picks the other faction).
        playback.factionsAttack(opening, terrain);
        require(loco.melee.target == std::optional<std::string>("Juan_00") &&
                    juan.melee.target == std::optional<std::string>("Loco_00"),
                "Opcode 46 did not aim each faction at the other.");
        int frames = 0;
        for (; frames < 2000 && juan.melee.clock.animation != 86; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(juan.melee.clock.animation == 86, "The scripted NPC fight did not reach an uppercut knockdown.");
        for (frames = 0; frames < 200 && juan.melee.clock.animation == 86; ++frames)
            playback.updateLocoFight(opening, terrain, 16);
        require(juan.melee.clock.animation == -1 || juan.melee.clock.animation == 162, "The knockdown did not end down.");
        int down = 0;
        while (down < 400 && juan.melee.clock.animation != 164) {
            playback.updateLocoFight(opening, terrain, 16);
            ++down;
        }
        require(juan.melee.clock.animation == 164 && down == 188,
                "The downed NPC did not get up (164) on the frame +448 passed 2999 ms.");
    }
    std::cout << "Melee AI pursues, faces, punches on its own frame after the attack delay, cycles the fists, knocks "
                 "down and gets up.\n";
}

// OG-422: the armed NPC (NPC::attackTarget() 0x2ff5d1's gun branch, NPC::equipWeapon 0x2fe269, Character::shoot
// 0x2f55d1, LevelObject::CastRay 0x3179d5, Character::shooted 0x2f6b31, PlayerTest::applyDamage 0x30142d). The
// Characters have a synthetic skeleton: the weapon nodes 120 cm up, a skinned box from -10 to 180 cm.
CityScene armedTestModel()
{
    CityScene model;
    const auto node = [&](const char* name, int32_t parent, std::array<float, 3> translation) {
        CityNode entry{};
        entry.name = name;
        entry.parent = parent;
        entry.translation = translation;
        entry.rotation = {0, 0, 0, 1};
        entry.scale = {1, 1, 1};
        model.nodes.push_back(entry);
    };
    node("Bip01-node", -1, {0, 0, 0});
    node("r_h_weapon-node", 0, {20, 0, 120});
    node("l_h_weapon-node", 0, {-20, 0, 120});
    node("head-node", 0, {0, 0, 170});
    return model;
}

CitySkin armedTestSkin()
{
    CitySkin skin{};
    for (const size_t joint : {size_t(0), size_t(3)}) skin.joints.push_back({joint, retailSceneIdentity, ""});
    skin.jointBoundsCm = std::vector<std::array<std::array<float, 3>, 2>>{{{{-30, -30, -10}, {30, 30, 10}}},
                                                                          {{{-15, -15, -10}, {15, 15, 10}}}};
    return skin;
}

// The flat ground's heightmap (buffer 2's two triangles), as the teleport test binds it.
CityTerrain armedTestTerrain(float extent = 2000)
{
    auto terrain = flatTerrain();
    const float e = extent;
    terrain.ground = {{{{-e, -e, 0}, {e, -e, 0}, {e, e, 0}}}, {{{-e, -e, 0}, {e, e, 0}, {-e, e, 0}}}};
    terrain.groundNavigation = {{2, 0}, {2, 3}};
    const std::array<float, 3> translation{0, 0, 0};
    CityMesh heightmap;
    for (const auto& corner : std::vector<std::array<float, 3>>{{-extent, -extent, 0}, {extent, -extent, 0}, {extent, extent, 0}, {-extent, extent, 0}})
        heightmap.positions.push_back(corner);
    heightmap.buffers = {{"", {}}, {"", {}}, {"", {0, 1, 2, 0, 2, 3}}};
    CityNavigation arrays;
    arrays.buffers.resize(3);
    for (auto& buffer : arrays.buffers) {
        const auto count = &buffer == &arrays.buffers[2] ? 2u : 0u;
        buffer.roadFlags.assign(count, 0);
        for (size_t lane = 0; lane < buffer.neighbors.size(); ++lane)
            buffer.neighbors[lane].assign(count, lane < 6 ? UINT16_MAX : 0);
        buffer.overlaps.resize(count);
    }
    arrays.cliffVertexKeys.assign(heightmap.positions.size() * 2, 0);
    terrain.bindHeightmap(heightmap, arrays, translation);
    return terrain;
}

CityOpening armedTestOpening(float attackerYaw)
{
    auto opening = meleeTestOpening(attackerYaw);
    auto& route = *opening.payphone;
    // metatypes.gmap: Fists (50) and the Beretta (8): range 2000, cone 35, damage 40, 3 shots/s, clip 12.
    route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
    route.weaponMetatypes[8] = CityWeaponMetatype{"Beretta", 1, 12, 35, 40, 1, "beretta_flash.bdae", false, false,
                                                  2000, 3, 1, "gun_beretta.bdae"};
    CityNode dummy{};
    dummy.name = "flash_dummy_gun-node";
    dummy.parent = -1;
    dummy.translation = {25, 0, 6.5f};
    dummy.rotation = {0, 0, 0, 1};
    dummy.scale = {1, 1, 1};
    route.weaponModels[8] = {dummy, true};
    for (auto& actor : opening.actors) {
        actor.model = armedTestModel();
        actor.skins = {armedTestSkin()};
        actor.scale = {1, 1, 1};
    }
    opening.actors.front().npcRecord = meleeTestRecord(0x244, 1);
    return opening;
}

void verifyArmedNpc()
{
    const auto terrain = armedTestTerrain();
    RetailRandom48 random;
    const auto armed = [&](CityPlayback& playback) {
        playback.random48 = &random;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
    };
    {
        // The range switch: out of Fists range the NPC equips its +392 Beretta (equipWeapon, goToCombatIdle 50);
        // at 150 cm or less it goes back to Fists (equipWeapon(true), 89); out of range again, the gun again.
        auto opening = armedTestOpening(0);
        CityPlayback playback;
        armed(playback);
        playback.player = CityPlayerPose{{0, -1000, 0}, 0};
        playback.updateLocoFight(opening, terrain, 16);
        const auto& melee = playback.payphoneMelee;
        // NPC::attackTarget(obj) 0x2fe339's equipWeapon(false, false) creates the record's Beretta at once; the
        // first NPC::attackTarget() goes to its gun combat idle (50) without attacking.
        require(melee.weapon.type == 1 && melee.weapon.metatype == 8 && melee.weapon.clip == 12 && melee.weapon.lastShot == 0,
                "NPC::attackTarget(obj) did not equip the record weapon (WeaponManager::createWeapon(1)).");
        require(melee.clock.animation == 50 && melee.attackTime == 0 && (melee.movementFlags & 0x4000000u),
                "The armed NPC did not go to its gun combat idle (50).");
        playback.player->position = {0, -100, 0};
        playback.updateLocoFight(opening, terrain, 16);
        // equipWeapon(true) and goToCombatIdle (89), then (the attack delay is still 0: NPC::attackTarget(obj)
        // equipped the gun at once, so no attack ran at 1000 cm) the first punch (94).
        require(melee.weapon.type == 0 && melee.clock.animation == 94 && melee.attackCount == 1,
                "At 150 cm or less the armed NPC did not switch to Fists (equipWeapon(true), combat idle 89).");
        // The punch ends in combat idle (switchCombatAnimation clears its 0x10000000); out of Fists range again the
        // NPC equips a new gun.
        for (int frame = 0; frame < 60 && melee.clock.animation != 89; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(melee.clock.animation == 89 && melee.weapon.type == 0, "The punch did not end in Fists combat idle.");
        playback.player->position = {0, -1000, 0};
        playback.updateLocoFight(opening, terrain, 16);
        require(melee.weapon.type == 1 && melee.weapon.clip == 12 && melee.clock.animation == 50,
                "Out of Fists range again, no new gun.");
        // NPCWeapon(Loco_00, 0) (NPC +392 = 0): the NPC stays on Fists and runs to the player.
        playback.setNpcWeapon(opening, terrain, "Loco_00", 0);
        require(melee.weapon.type == 0 && playback.npcWeaponTypes.at("Loco_00") == 0,
                "NPCWeapon(0) did not replace the gun by Fists.");
        for (int frame = 0; frame < 60 && melee.clock.animation != 39; ++frame) {
            playback.updateLocoFight(opening, terrain, 16);
            require(melee.weapon.type == 0, "The +392 0 NPC equipped a gun.");
        }
        require(melee.clock.animation == 39, "The +392 0 NPC did not run to the player once its punch ended.");
    }
    {
        // The cadence, the hit test and the damage: in the 800..1200 band the NPC turns, then fires one shot per
        // attack delay (lrand48 % 1000 + 1500 ms) at the end of its 53 clip (200 ms); each hit deals the Beretta's 40,
        // the armour first (PlayerTest::applyDamage), plays 129 and the HUD hit warning; each shot plays 270 and
        // starts a bullet trace from the gun's flash dummy.
        auto opening = armedTestOpening(0);
        CityPlayback playback;
        armed(playback);
        playback.player = CityPlayerPose{{0, -1000, 0}, 0};
        playback.playerHealth = 10000; // every hit counted (no death)
        playback.playerArmor = 30;
        const auto& melee = playback.payphoneMelee;
        std::vector<uint32_t> shotTimes;
        int hits = 0, misses = 0;
        bool armourHit = false, traceExpired = false;
        for (int frame = 0; frame < 3000 && shotTimes.size() < 12; ++frame) {
            const auto shots = playback.npcShots;
            const auto health = playback.playerHealth, armor = playback.playerArmor;
            const auto before = melee;
            playback.meleeSounds.clear();
            playback.hitWarning.reset();
            playback.hitWarnings.clear();
            playback.updateLocoFight(opening, terrain, 16);
            require(playback.payphonePursuer && playback.payphonePursuer->position[1] == 0,
                    "The armed NPC moved while in its firing band.");
            if (playback.npcShots == shots) {
                require(playback.playerHealth == health && playback.playerArmor == armor, "Damage without a shot.");
                if (cityBulletTraces(playback).empty() && !shotTimes.empty())
                    traceExpired = true;
                continue;
            }
            require(playback.npcShots == shots + 1 && before.clock.animation == 53 && melee.clock.animation == 50,
                    "A shot did not fire at the end of the 53 clip (switchCombatAnimation shootThen(50)).");
            require(std::count(playback.meleeSounds.begin(), playback.meleeSounds.end(), 270) == 1,
                    "A Beretta shot did not play sound 270 (Weapon::playShootSound).");
            require(melee.weapon.clip == before.weapon.clip - 1 && melee.weapon.lastShot == playback.meleeRealTimeMs,
                    "Weapon::shoot did not take a round and stamp the shot time.");
            const auto traces = cityBulletTraces(playback);
            require(!traces.empty(), "A shot left no bullet trace.");
            if (shotTimes.empty()) // OG-438 review: a detachedCopy starts without the playback's BulletTraceManager
                require(cityBulletTraces(playback.detachedCopy()).empty(), "detachedCopy shared the bullet traces.");
            const auto trace = traces.back();
            require(trace.start[2] == 126.5f, "The bullet trace does not start at the gun's flash_dummy_gun-node.");
            require(playback.muzzleFlash && (*playback.muzzleFlash)[2] == 126.5f,
                    "Weapon::drawMuzzleFlash did not show the flash at the gun's muzzle.");
            // OG-431: the flash's setVisible(true) time CityRender's flash scene restarts on, and the armed body
            // poseCityActors reports: the gun hangs from r_h_weapon-node, whose flash_dummy_gun-node is the trace start.
            require(melee.weapon.muzzleShownMs[0] == std::optional<uint32_t>(playback.meleeRealTimeMs) &&
                        !melee.weapon.muzzleShownMs[1],
                    "OG-431: Weapon::drawMuzzleFlash's setVisible(true) did not record the flash time.");
            if (shotTimes.empty()) {
                std::vector<CityArmedHand> hands;
                std::vector<CityVertex> vertices(16);
                auto drawn = opening; // the skin's (empty) source mesh, which poseSkinnedMesh looks up by name
                drawn.actors.front().model.meshes.emplace_back();
                poseCityActors(drawn, {CitySkinRange{0, 0, 0}}, playback, vertices.data(), 0.0, std::nullopt, nullptr,
                               nullptr, &hands);
                require(hands.size() == 1 && hands[0].name == "Loco_00" && hands[0].metatype == 8 &&
                            hands[0].muzzleShownMs == melee.weapon.muzzleShownMs,
                        "OG-431: poseCityActors did not report the armed payphone attacker.");
                RetailSceneMatrix dummy = retailSceneIdentity;
                dummy[12] = 25;
                dummy[14] = 6.5f;
                const auto muzzle = retailSceneMultiply(hands[0].rightHand, dummy);
                require(std::abs(hands[0].rightHand[14] - 120) < 1e-3f && std::abs(hands[0].leftHand[14] - 120) < 1e-3f &&
                            std::abs(muzzle[12] - trace.start[0]) < 1e-3f && std::abs(muzzle[13] - trace.start[1]) < 1e-3f &&
                            std::abs(muzzle[14] - trace.start[2]) < 1e-3f,
                        "OG-431: the reported hand weapon node is not the one the bullet trace starts under.");
            }
            if (!shotTimes.empty())
                require(playback.meleeRealTimeMs - shotTimes.back() >= 1500 &&
                            playback.meleeRealTimeMs - shotTimes.back() <= 2500 + 32,
                        "Shots are not one per attack delay (lrand48 % 1000 + 1500 ms).");
            shotTimes.push_back(playback.meleeRealTimeMs);
            const auto lost = (health - playback.playerHealth) + (armor - playback.playerArmor);
            if (lost) {
                ++hits;
                require(lost == 40, "A hit did not deal the Beretta's 40.");
                if (armor > 0) {
                    armourHit = true;
                    require(playback.playerArmor == std::max(0, armor - 40) &&
                                playback.playerHealth == health - std::max(0, 40 - armor),
                            "A hit did not take the armour first (PlayerTest::applyDamage).");
                }
                require(std::count(playback.meleeSounds.begin(), playback.meleeSounds.end(), 129) == 1 &&
                            playback.hitWarning && *playback.hitWarning >= 0 && *playback.hitWarning <= 3,
                        "A hit did not play 129 (Character::shooted) and raise the HUD hit warning.");
                require(playback.hitWarnings == std::vector<int32_t>{*playback.hitWarning},
                        "OG-431: a hit did not queue its hit warning side for CityRender's CHudManager.");
                require(!trace.showImpact, "A hit's bullet trace shows an impact (Weapon::shoot(true)).");
            } else {
                ++misses;
                require(!playback.hitWarning && playback.hitWarnings.empty(), "A miss raised the hit warning.");
            }
        }
        require(shotTimes.size() == 12 && hits >= 3 && misses >= 1 && armourHit && traceExpired,
                "The armed NPC did not fire twelve shots, some hitting (40, armour first), some missing, traces "
                "expiring (BulletTraceManager::OnAnimate).");
        require(melee.weapon.clip == 0, "Twelve shots did not empty the clip (NPC isReady ignores the clip).");
        std::cout << "Armed NPC: " << hits << " of " << shotTimes.size() << " shots hit at 1000 cm.\n";
    }
    {
        // The NPC shot by another NPC (Character::shooted on a fight opponent): an NPC between the shooter and the
        // player takes the shot (CastRay's nearest body) unless it is of the shooter's faction.
        auto opening = armedTestOpening(0);
        auto& other = opening.actors.emplace_back(opening.actors.front());
        other.name = "Juan_00";
        other.npcRecord = meleeTestRecord(0x244, 0);
        other.npcRecord->fields[4] = 1;
        CityPlayback playback;
        armed(playback);
        playback.player = CityPlayerPose{{0, -1000, 0}, 0};
        playback.spawnFightOpponent(opening, terrain, {0, "Juan_00", {0, -900, 0}, {0, 0, 0}, true}, false);
        auto& juan = playback.locoOpponents.at("Juan_00");
        juan.health = 100000;
        juan.taggedForKill = true;
        for (int frame = 0; frame < 3000 && playback.npcShots < 6; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(playback.npcShots == 6 && juan.health < 100000 && playback.playerHealth == 300,
                "Shots through a fight NPC did not hit that NPC first (CastRay's nearest accepted body).");
        require(juan.melee.clock.animation == 84 || juan.melee.clock.animation == 85 || juan.melee.lastAnimation == 84 ||
                    juan.melee.lastAnimation == 85,
                "The shot NPC did not take Character::shooted's 84 / 85 reaction.");
    }
    std::cout << "Armed NPC equips its gun out of Fists range, fists up close, fires per attack delay, hits through "
                 "CastRay, damages armour first.\n";
}

// OG-438 / OG-444: verifyFightAi's script 27 ally and EvNPC 26 range cases, in their own frame (verifyFightAi's
// Debug frame no longer fits the default 1 MB stack with them).
void verifyFightAllyAndSearchRange()
{
    const auto terrain = armedTestTerrain();
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    const auto prepare = [&](CityPlayback& playback, std::array<float, 3> player) {
        playback.random48 = &random;
        playback.factions = &factions;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
        playback.player = CityPlayerPose{player, 0};
    };
    const auto record = [](int32_t category, uint32_t flags4, int32_t faction, int32_t weapon) {
        auto value = meleeTestRecord(flags4, weapon);
        value.fields[0] = category;
        value.fields[4] = faction;
        return value;
    };
    const auto addActor = [](CityOpening& opening, const std::string& name, const CityNpcRecord& value) {
        auto& actor = opening.actors.emplace_back(opening.actors.front());
        actor.name = name;
        actor.npcRecord = value;
        actor.npcFaction = value.fields[4];
    };
    const auto spawn = [&](CityPlayback& playback, const CityOpening& opening, const std::string& name,
                           std::array<float, 3> position, float yaw) -> CityFightOpponent& {
        playback.spawnFightOpponent(opening, terrain, {0, name, position, {0, 0, yaw}, true}, false);
        return playback.locoOpponents.at(name);
    };
    {
        // OG-438: script 27's ally (Juan_00 / LC_00: faction 1, +4 0x240, Fists). After opcode 46 the Loco goes for
        // the player and the ally for the Loco. The ally's punches hurt the Loco (+4 0x244), whose
        // NPC::notifyAttacked (SetTarget(source)) turns it on the ally; the Loco's punches never reach the ally
        // (Character::punch 0x2f710d: a non-player target needs +4 bit 2, 0x2f71cc, then category 5 or 3), so
        // he neither flinches nor loses health. The ally keeps punching below 25 health (the
        // health test is for a faction 2 attacker: 0x31607e, NPC::attackCurrentTarget), and once the Loco is dead finds
        // no other target: goToIdle, 0x40 cleared.
        auto opening = armedTestOpening(180);
        opening.actors.front().npcRecord = record(6, 0x244, 2, 0);
        addActor(opening, "Juan_00", record(6, 0x240, 1, 0));
        CityPlayback playback;
        prepare(playback, {0, 600, 0});
        playback.playerHealth = 100000;
        auto& loco = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        auto& juan = spawn(playback, opening, "Juan_00", {0, -300, 0}, 180);
        playback.factionsAttack(opening, terrain);
        require(loco.melee.target == std::optional<std::string>("Player") &&
                    juan.melee.target == std::optional<std::string>("Loco_00") && juan.melee.weapon.type == 0,
                "Opcode 46 did not aim the Loco at the player and the ally (Fists) at the Loco.");
        int frames = 0;
        for (; frames < 3000 && loco.health == 100; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(loco.health < 100 && loco.melee.target == std::optional<std::string>("Juan_00"),
                "The ally's punch did not hurt the Loco and turn it on the ally (NPC::notifyAttacked).");
        bool flinched = false;
        for (frames = 0; frames < 6000 && loco.health > 0; ++frames) {
            playback.updateLocoFight(opening, terrain, 16);
            const auto a = juan.melee.clock.animation;
            flinched |= a == 84 || a == 85 || a == 86 || a == 162;
            require(juan.health == 100, "The Loco's punch hurt the ally (+4 0x240).");
            if (loco.health > 0 && loco.health <= 25)
                require(juan.melee.target == std::optional<std::string>("Loco_00") && (juan.melee.flags356 & 0x40u),
                        "The faction 1 ally stopped attacking a Loco at or below 25 health.");
        }
        require(loco.health == 0 && !flinched, "The ally did not finish the Loco, or the Loco's punch reached him.");
        for (frames = 0; frames < 10; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(!juan.melee.target && !(juan.melee.flags356 & 0x40u),
                "The ally did not give up the fight once no faction 2 NPC was left (acquireTarget found none).");
    }
    {
        // OG-444: EvNPC 26's range is twice the weapon's (0x3003a0..0x3003b8: getRange << 1, i2f, then
        // Character::isTargetInRange). An armed guard outside its search radius whose target is inside its cone,
        // beyond the Beretta's 2000 cm but within 4000 cm, takes no EvNPC 26 (no wait, not state 2). NPC::_detect then
        // loses the target (beyond its 2000 cm radius: EvNPC 19, state 10).
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 1);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        playback.playerHealth = 10000;
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) && guard.melee.weapon.type == 1,
                "The guard did not detect the player with its Beretta.");
        guard.pose.position = {1500, 1500, 0}; // 2121 cm from its search origin
        guard.pose.yaw = 0;                    // its front is -Y
        playback.player->position = {1500, 1500 - 3000, 0}; // straight ahead, 3000 cm: range < d < 2 * range
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(10) && !(guard.melee.flags356 & 8u) &&
                    guard.melee.waitDuration != 5,
                "EvNPC 26 was raised for a target in the cone within twice the weapon range.");
    }
    std::cout << "Opcode 46's faction 1 ally fights a Loco unhurt and keeps on below 25 health; no EvNPC 26 within "
                 "twice the weapon range.\n";
}

// OG-447: the player's lock and punch in a fight. The punch press is PlayerTest::attack 0x305a1d: acquireTarget
// 0x3035d1 first (no target: PlayerTest::getAttackableTarget 0x303315, the ported retailPlayerGetAttackableTarget,
// becomes the lock), then the punch, whose contact passes Character::punch 0x2f710d's target filter
// (retailCharacterPunchTarget). The lock press is PlayerTest::toggleLock 0x301359: it lets a target go and takes none.
// Each case runs in its own lambda (its own Debug frame).
void verifyPlayerLock()
{
    const auto terrain = armedTestTerrain();
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    // CameraManager's camera SViewFrustum (LevelObject::isVisibleOnScreen 0x31696d).
    const auto view = [](std::array<float, 3> eye, std::array<float, 3> target) {
        RetailVisibilityCamera camera;
        camera.position = eye;
        camera.target = target;
        camera.aspect = 1.5f;
        return std::make_shared<const RetailVisibilityFrustum>(retailVisibilityFrustum(camera));
    };
    // Behind the player (who faces -Y from the origin), looking past it: every body near it is on screen.
    const auto behind = view({0, 500, 300}, {0, -100, 90});
    const auto record = [](int32_t category, uint32_t flags4, int32_t faction) {
        auto value = meleeTestRecord(flags4, 0);
        value.fields[0] = category;
        value.fields[4] = faction;
        return value;
    };
    // Loco_00 / Loco_01 (faction 2, +4 0x244), Juan_00 (faction 1, +4 0x240: the script 27 allies' word).
    const auto fightOpening = [&]() {
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(6, 0x244, 2);
        for (const auto& [name, value] : {std::pair{"Loco_01", record(6, 0x244, 2)}, std::pair{"Juan_00", record(6, 0x240, 1)}}) {
            auto& actor = opening.actors.emplace_back(opening.actors.front());
            actor.name = name;
            actor.npcRecord = value;
            actor.npcFaction = value.fields[4];
        }
        return opening;
    };
    const auto prepare = [&](CityPlayback& playback, const CityOpening& opening,
                             const std::vector<std::pair<std::string, std::array<float, 3>>>& bodies) {
        playback.random48 = &random;
        playback.factions = &factions;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, -100, 90};
        playback.player = CityPlayerPose{{0, 0, 0}, 0}; // front (0, -1, 0)
        playback.viewFrustum = behind;
        for (const auto& [name, position] : bodies)
            playback.spawnFightOpponent(opening, terrain, {0, name, position, {0, 0, 0}, true}, false);
    };
    // Scoring: (front . direction) * (1 - d2 / range2) (* 0.6 for NPC +428 1), not the nearest; with Fists only
    // within twice the range (2 * 150 cm).
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -250, 0}}, {"Loco_01", {0, 120, 0}}});
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_00"),
                "PlayerTest::getAttackableTarget took the nearer Loco behind the player over the one ahead "
                "(front . direction scoring).");
        playback.locoOpponents.at("Loco_00").pose.position = {0, -301, 0};
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_01"),
                "PlayerTest::getAttackableTarget took a Loco beyond twice the Fists range.");
        playback.locoOpponents.at("Loco_00").pose.position = {0, -100, 0};
        playback.locoOpponents.at("Loco_01").pose.position = {0, -200, 0};
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_00"),
                "PlayerTest::getAttackableTarget did not prefer the nearer Loco ahead (1 - d2 / range2).");
    }();
    [&] {
        auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {0, -200, 0}}});
        // Loco_00: NPC +428 1 (0.6), set after its Enable (an AIManager controller for +428 1 is not ported here).
        opening.actors.front().npcRecord->fields[0] = 1;
        // 0.6 * (1 - 10000 / 90000) = 0.533 < 1 - 40000 / 90000 = 0.556.
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_01"),
                "PlayerTest::getAttackableTarget did not weigh an NPC +428 1 by 0.6.");
    }();
    // On screen: an NPC outside the camera's frustum is no candidate; no frustum is refused.
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {-200, -100, 0}}});
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_00"),
                "PlayerTest::getAttackableTarget did not take the best Loco on screen.");
        playback.viewFrustum = view({-200, 0, 150}, {-200, -100, 90}); // sees Loco_01 only
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_01"),
                "PlayerTest::getAttackableTarget took a Loco off screen (LevelObject::isVisibleOnScreen).");
        playback.viewFrustum = view({0, -500, 300}, {0, -1500, 90}); // looks away from both
        require(!playback.playerAttackableTarget(opening, terrain),
                "PlayerTest::getAttackableTarget took a Loco with none on screen.");
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(!playback.locoLockTarget && playback.locoOpponents.at("Loco_00").health == 100,
                "The punch press locked or hurt a Loco off screen.");
        playback.viewFrustum.reset();
        bool refused = false;
        try {
            playback.playerAttackableTarget(opening, terrain);
        } catch (const std::logic_error&) {
            refused = true;
        }
        require(refused, "PlayerTest::getAttackableTarget ran without a camera view frustum.");
    }();
    // Hostility: with a gun only an NPC hostile to the player (NPC::isHostileTo: +356 0x40 and the player as +260
    // or an enemy faction) is a candidate, at any distance; with Fists (0x30333c) any targetable NPC within twice the
    // range. The ally (+4 0x240) is never one: NPC::isTargetable 0x3011e5 needs +4 bit 2.
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {0, -1500, 0}}, {"Juan_00", {0, -50, 0}}});
        auto& far = playback.locoOpponents.at("Loco_01");
        far.melee.flags356 |= 0x40u;
        far.melee.target = "Player";
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_00"),
                "With Fists PlayerTest::getAttackableTarget did not take the nearest targetable NPC ahead, hostile "
                "or not (0x30333c), or took the ally.");
        playback.playerCombat.weapon = {1, 8}; // the Beretta (range 2000)
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_01"),
                "With a gun PlayerTest::getAttackableTarget took an NPC not hostile to the player (0x3033a2).");
        far.melee.flags356 &= ~0x40u;
        require(!playback.playerAttackableTarget(opening, terrain),
                "With a gun PlayerTest::getAttackableTarget took an NPC that is not attacking (NPC::isHostileTo).");
        playback.playerCombat.weapon = {};
        playback.locoOpponents.at("Loco_00").health = 0;
        require(!playback.playerAttackableTarget(opening, terrain),
                "PlayerTest::getAttackableTarget took the ally (+4 0x240) or a dead Loco.");
        // NPC::tagForKill sets +4 bit 2, so a tagged body without it in its record becomes targetable (OG-447 review).
        playback.locoOpponents.at("Juan_00").taggedForKill = true;
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Juan_00"),
                "PlayerTest::getAttackableTarget did not take an NPC tagged for kill (NPC::tagForKill's +4 bit 2).");
    }();
    // The lock button takes no target and lets one go; the punch press takes one, which holds (no switching) until
    // the button, its death or a near-vertical direction lets it go (PlayerTest::Update).
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {0, -280, 0}}});
        playback.punchLocoOpponent(opening, terrain, 0, false, true);
        require(!playback.locoLockTarget, "The lock button took a target (PlayerTest::toggleLock takes none).");
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_00") &&
                    playback.locoOpponents.at("Loco_00").health == 88,
                "The punch press did not lock the best Loco and punch it in the same press.");
        playback.locoOpponents.at("Loco_00").pose.position = {0, -290, 0};
        playback.locoOpponents.at("Loco_01").pose.position = {0, -60, 0};
        playback.playerCombat.clock = {}; // OG-453: the punch clip over (the idle)
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "The punch press switched the lock (acquireTarget returns while Character +260 is set).");
        playback.punchLocoOpponent(opening, terrain, 0, false, true);
        require(!playback.locoLockTarget, "The lock button did not let the target go (_SetTarget(0, true)).");
        playback.playerCombat.clock = {}; // OG-453: the punch clip over (the idle)
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_01"),
                "The punch press after a release did not take the best Loco.");
        playback.locoOpponents.at("Loco_01").health = 0;
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        require(!playback.locoLockTarget, "A dead target kept the lock (PlayerTest::Update).");
        playback.locoLockTarget = "Loco_00";
        playback.locoOpponents.at("Loco_00").pose.position = {0, -50, 200}; // 76 degrees above the horizontal
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        require(!playback.locoLockTarget, "A near-vertical target kept the lock (|n . Z| > cos 15 degrees).");
        playback.locoLockTarget = "Loco_00";
        playback.locoOpponents.at("Loco_00").pose.position = {0, -50, 150}; // 72 degrees: kept
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "A target under the vertical limit lost the lock.");
        playback.locoOpponents.at("Loco_00").disabled = true; // LevelObject::disable: its scene node is hidden
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        require(!playback.locoLockTarget, "A hidden (disabled) target kept the lock (PlayerTest::Update).");
    }();
    // The payphone (script 17 108 WaitForLock): before ActorAttack the attacker is its cinematic placement; the punch
    // press takes it once it is visible, on screen and within twice the Fists range (OG-447 review).
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {});
        CityCinematicPlacement placement{};
        placement.actor = "Loco_00";
        placement.position = {0, -150, 0};
        placement.visible = true;
        require(playback.acquirePayphoneLock(opening, terrain, placement),
                "The punch press did not lock the payphone attacker's placement on screen within range.");
        placement.position = {0, -301, 0};
        require(!playback.acquirePayphoneLock(opening, terrain, placement),
                "The punch press locked the payphone attacker beyond twice the Fists range.");
        placement.position = {0, -150, 0};
        playback.viewFrustum = view({0, -500, 300}, {0, -1500, 90}); // looks away from it
        require(!playback.acquirePayphoneLock(opening, terrain, placement),
                "The punch press locked the payphone attacker off screen.");
        playback.viewFrustum = behind;
        placement.visible = false;
        require(!playback.acquirePayphoneLock(opening, terrain, placement),
                "The punch press locked a hidden payphone placement.");
    }();
    // Character::punch 0x2f710d's filter on the player's punch: a locked ally (+4 0x240) takes nothing (no flinch,
    // sound, damage or NPC::notifyAttacked); a Loco (+4 0x244) flinches (84) and takes the Fists damage.
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Juan_00", {0, -80, 0}}});
        auto& juan = playback.locoOpponents.at("Juan_00");
        juan.attacking = false;
        // OG-453: standing (36): an enabled Character is at -1 (Character::enable), which Character::isDown takes as
        // down, and PlayerTest::attack kicks a downed target (Character::kick has no +4 filter).
        juan.melee.clock.animation = 36;
        juan.melee.clock.loop = true;
        playback.locoLockTarget = "Juan_00"; // a lock the original cannot take: the filter alone guards the punch
        playback.meleeSounds.clear();
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(playback.locoLockTarget == std::optional<std::string>("Juan_00") && playback.playerPunching(),
                "The player did not punch the locked ally.");
        // OG-453: only the swing sound (Character::punch 0x2f71a8, before the filter).
        require(juan.melee.clock.animation == 36 && juan.health == 100 && playback.meleeSounds.size() == 1 &&
                    !juan.melee.target,
                "The player's punch reached the ally (Character::punch needs +4 bit 2 for a non-player target).");
        CityPlayback loco;
        prepare(loco, opening, {{"Loco_00", {0, -80, 0}}});
        loco.locoOpponents.at("Loco_00").melee.clock.animation = 36;
        loco.locoOpponents.at("Loco_00").melee.clock.loop = true;
        loco.locoLockTarget = "Loco_00";
        loco.punchLocoOpponent(opening, terrain, 0, true, false);
        const auto& victim = loco.locoOpponents.at("Loco_00");
        require(victim.melee.clock.animation == 83 && victim.health == 88 && // OG-453: 144 from the idle
                    victim.melee.target == std::optional<std::string>("Player"),
                "The player's punch did not reach the Loco (Character::punched).");
    }();
    std::cout << "The player's lock: PlayerTest::getAttackableTarget's scoring, on-screen test, Fists / gun hostility "
                 "and NPC::isTargetable; acquired by the punch press, let go by the lock button; Character::punch's "
                 "filter keeps the player's punch off an ally.\n";
}

// OG-449 / OG-451 fixtures: the OG-447 fight (Loco_00 / Loco_01 faction 2, +4 0x244; Juan_00 faction 1, +4 0x240)
// seen by a camera behind the player, who stands at the origin facing -Y.
struct TapLockFixture {
    CityTerrain terrain = armedTestTerrain();
    RetailRandom48 random;
    RetailFactions factions;
    CityOpening opening;
    CityPlayback playback;
    CityCameraWorld camera;
    bool payphoneLocked = false;
    static std::shared_ptr<const RetailVisibilityFrustum> view(std::array<float, 3> eye, std::array<float, 3> target)
    {
        RetailVisibilityCamera c;
        c.position = eye;
        c.target = target;
        c.aspect = 1.5f;
        return std::make_shared<const RetailVisibilityFrustum>(retailVisibilityFrustum(c));
    }
    TapLockFixture(const std::vector<std::pair<std::string, std::array<float, 3>>>& bodies)
    {
        factions.init();
        const auto record = [](int32_t category, uint32_t flags4, int32_t faction) {
            auto value = meleeTestRecord(flags4, 0);
            value.fields[0] = category;
            value.fields[4] = faction;
            return value;
        };
        opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(6, 0x244, 2);
        for (const auto& [name, value] : {std::pair{"Loco_01", record(6, 0x244, 2)}, std::pair{"Juan_00", record(6, 0x240, 1)}}) {
            auto& actor = opening.actors.emplace_back(opening.actors.front());
            actor.name = name;
            actor.npcRecord = value;
            actor.npcFaction = value.fields[4];
        }
        camera.random = &random;
        playback.random48 = &random;
        playback.factions = &factions;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, -100, 90};
        playback.player = CityPlayerPose{{0, 0, 0}, 0};
        playback.viewFrustum = view({0, 500, 300}, {0, -100, 90});
        for (const auto& [name, position] : bodies)
            playback.spawnFightOpponent(opening, terrain, {0, name, position, {0, 0, 0}, true}, false);
        cityCameraLoad(camera, scene(), false);
    }
    CityCameraScene scene() { return {opening, terrain, playback, payphoneLocked}; }
    // The 480 x 320 point a world point projects to through the frustum (CMatrix4 row-vector transform, the
    // inverse of getRayFromScreenCoordinates' dx / dy).
    std::array<int16_t, 2> screen(std::array<float, 3> p) const
    {
        const auto& m = playback.viewFrustum->viewProjection;
        const float x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        const float y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        const float w = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
        return {static_cast<int16_t>(std::lround(240 + 240 * x / w)), static_cast<int16_t>(std::lround(160 - 160 * y / w))};
    }
    std::array<int16_t, 2> body(const std::string& name) const
    {
        const auto& p = playback.locoOpponents.at(name).pose.position;
        return screen({p[0], p[1], p[2] + 90});
    }
    // One camera touch at `point`, `ms` long, released at `time`; a tap runs cityCameraTap.
    std::pair<RetailCameraReleaseAction, CityCameraTap> touch(std::array<int16_t, 2> point, uint32_t time, uint32_t ms = 0)
    {
        cityCameraTouch(camera, {}, time - ms, false, false, point);
        const auto action = cityCameraRelease(camera, scene(), time, false, false, 0);
        CityCameraTap tap;
        if (action == RetailCameraReleaseAction::tap) tap = cityCameraTap(camera, scene(), 0, nullptr);
        return {action, tap};
    }
};

// OG-449: CameraManager::processTouchRelease 0x333095's on-foot tap: tappedTarget 0x332f95 casts
// getRayFromScreenCoordinates 0x282681 from the release point and takes getClickedTarget 0x332cf5's hit (on screen,
// +4 bit 2, alive); it becomes the player's target, the same target tapped again or a miss lets it go. A drag
// (more than 499 ms) locks nothing. Each case runs in its own lambda (its own Debug frame).
void verifyCameraTapLock()
{
    // getRayFromScreenCoordinates: the screen centre looks down the camera axis; a point's ray ends where it projects.
    [] {
        TapLockFixture f({});
        const auto& frustum = *f.playback.viewFrustum;
        const auto centre = retailVisibilityRayFromScreen(frustum, 240, 160, 480, 320);
        require(centre[0] == std::array<float, 3>{0, 500, 300}, "getRayFromScreenCoordinates did not start at the camera.");
        const auto along = retailSceneNormalizeVector(
            {centre[1][0] - centre[0][0], centre[1][1] - centre[0][1], centre[1][2] - centre[0][2]});
        const auto axis = retailSceneNormalizeVector({0, -600, -210});
        require(along[0] * axis[0] + along[1] * axis[1] + along[2] * axis[2] > 0.9999f,
                "getRayFromScreenCoordinates' screen centre is not the camera axis.");
        for (const auto& [x, y] : {std::pair{0, 0}, std::pair{480, 0}, std::pair{100, 300}}) {
            const auto ray = retailVisibilityRayFromScreen(frustum, x, y, 480, 320);
            const auto back = f.screen(ray[1]);
            require(std::abs(back[0] - x) <= 1 && std::abs(back[1] - y) <= 1,
                    "getRayFromScreenCoordinates' far point does not project back to its screen point "
                    "(farLeftUp + leftToRight * dx + upToDown * dy).");
        }
        const auto left = retailVisibilityRayFromScreen(frustum, 0, 160, 480, 320);
        require(left[1][0] > 0, "getRayFromScreenCoordinates' left edge is not the camera's left (+X seen from +Y).");
    }();
    // A tap on a Loco locks it; the same tap again lets it go; a tap on the other Loco switches; a miss lets go.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}, {"Loco_01", {-90, -200, 0}}});
        auto [action, tap] = f.touch(f.body("Loco_00"), 10000);
        require(action == RetailCameraReleaseAction::tap && tap.action == CityCameraTapAction::locked &&
                    tap.target == std::optional<std::string>("Loco_00") &&
                    f.playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "A tap on a Loco did not lock it (tappedTarget -> PlayerTest::_SetTarget(hit, true)).");
        cityCameraTrackTarget(f.camera, f.scene(), 0);
        require(f.camera.manager.mode == 1, "The tap lock did not enter the lock camera (mode 1).");
        std::tie(action, tap) = f.touch(f.body("Loco_00"), 11000);
        require(action == RetailCameraReleaseAction::tap && tap.action == CityCameraTapAction::released &&
                    !f.playback.locoLockTarget && f.camera.manager.mode == 0,
                "A tap on the locked Loco did not let it go (_SetTarget(0, true)).");
        f.touch(f.body("Loco_00"), 12000);
        std::tie(action, tap) = f.touch(f.body("Loco_01"), 13000);
        require(tap.action == CityCameraTapAction::locked && f.playback.locoLockTarget == std::optional<std::string>("Loco_01"),
                "A tap on another Loco did not take it as the target.");
        std::tie(action, tap) = f.touch({470, 10}, 14000);
        require(tap.action == CityCameraTapAction::released && !f.playback.locoLockTarget,
                "A tap on nothing did not let the target go (0x3331f8).");
        std::tie(action, tap) = f.touch({470, 10}, 15000);
        require(action == RetailCameraReleaseAction::tap && tap.action == CityCameraTapAction::none,
                "A tap on nothing with no target did something.");
        // Two taps within 499 ms: the second is processTouchRelease's double tap, which lets the target go.
        f.touch(f.body("Loco_00"), 16000);
        std::tie(action, tap) = f.touch(f.body("Loco_00"), 16300);
        require(action == RetailCameraReleaseAction::doubleTap && !f.playback.locoLockTarget,
                "A double tap did not let the tapped target go.");
    }();
    // A drag (held more than 499 ms) is no tap: nothing is locked.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        const auto [action, tap] = f.touch(f.body("Loco_00"), 20000, 600);
        require(action == RetailCameraReleaseAction::drag && tap.action == CityCameraTapAction::none &&
                    !f.playback.locoLockTarget,
                "A drag release locked the Loco under it.");
        const auto [held, heldTap] = f.touch(f.body("Loco_00"), 22000, 499);
        require(held == RetailCameraReleaseAction::tap && heldTap.action == CityCameraTapAction::locked,
                "A 499 ms touch was not a tap (processTouchRelease: more than 499 ms is a drag).");
    }();
    // The ally (+4 0x240, no bit 2), a dead Loco and a Loco off screen are ignored.
    [] {
        TapLockFixture f({{"Juan_00", {60, -150, 0}}, {"Loco_00", {-90, -200, 0}}});
        auto [action, tap] = f.touch(f.body("Juan_00"), 30000);
        require(action == RetailCameraReleaseAction::tap && tap.action == CityCameraTapAction::none &&
                    !f.playback.locoLockTarget,
                "A tap on the ally locked it (getClickedTarget needs +4 bit 2).");
        f.playback.locoOpponents.at("Juan_00").taggedForKill = true; // NPC::tagForKill sets bit 2
        std::tie(action, tap) = f.touch(f.body("Juan_00"), 31000);
        require(f.playback.locoLockTarget == std::optional<std::string>("Juan_00"),
                "A tap on an NPC tagged for kill did not lock it (+4 bit 2).");
        f.touch(f.body("Juan_00"), 32000);
        const auto point = f.body("Loco_00");
        f.playback.locoOpponents.at("Loco_00").health = 0;
        std::tie(action, tap) = f.touch(point, 33000);
        require(tap.action == CityCameraTapAction::none && !f.playback.locoLockTarget, "A tap locked a dead Loco.");
        f.playback.locoOpponents.at("Loco_00").health = 100;
        const auto ray = retailVisibilityRayFromScreen(*f.playback.viewFrustum, point[0], point[1], 480, 320);
        require(f.playback.tappedTarget(f.opening, ray, 0) == std::optional<std::string>("Loco_00"),
                "tappedTarget missed the Loco under the point.");
        f.playback.viewFrustum = TapLockFixture::view({0, -500, 300}, {0, -1500, 90}); // looks away from it
        require(!f.playback.tappedTarget(f.opening, ray, 0),
                "tappedTarget took a Loco off screen (LevelObject::isVisibleOnScreen).");
    }();
    // The payphone attacker's placement (script 17, before ActorAttack) is a tap candidate; its lock is the caller's.
    [] {
        TapLockFixture f({});
        CityCinematicPlacement placement{};
        placement.actor = "Loco_00";
        placement.position = {0, -250, 0};
        placement.visible = true;
        const auto point = f.screen({0, -250, 90});
        cityCameraTouch(f.camera, {}, 40000, false, false, point);
        require(cityCameraRelease(f.camera, f.scene(), 40000, false, false, 0) == RetailCameraReleaseAction::tap,
                "The payphone tap was no tap.");
        const auto tap = cityCameraTap(f.camera, f.scene(), 0, &placement);
        require(tap.action == CityCameraTapAction::locked && tap.target == std::optional<std::string>("Loco_00") &&
                    !f.playback.locoLockTarget,
                "A tap on the payphone attacker's placement did not lock it.");
        f.payphoneLocked = true;
        cityCameraTouch(f.camera, {}, 41000, false, false, point);
        cityCameraRelease(f.camera, f.scene(), 41000, false, false, 0);
        require(cityCameraTap(f.camera, f.scene(), 0, &placement).action == CityCameraTapAction::released,
                "A tap on the locked payphone attacker did not let it go.");
    }();
    // In a car (mode 2) the tap has no production Lock: nothing is locked.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        f.camera.manager.mode = 2;
        cityCameraTouch(f.camera, {}, 50000, false, false, f.body("Loco_00"));
        cityCameraRelease(f.camera, f.scene(), 50000, false, false, 0);
        require(cityCameraTap(f.camera, f.scene(), 0, nullptr).action == CityCameraTapAction::none &&
                    !f.playback.locoLockTarget,
                "A tap in a car took a player target.");
    }();
    std::cout << "The camera tap lock: getRayFromScreenCoordinates from the release point, getClickedTarget's "
                 "on-screen / +4 bit 2 / alive tests; a tap locks, the same tap or a miss releases, a drag or an ally "
                 "tap does nothing.\n";
}

// OG-451: with no lock the player's punch hits nothing (Character::punch 0x2f71b4: +260 NULL lands on no body), and
// still swings (its clip, lrand48 and sound come before the target test). There is no nearest-opponent stand-in.
void verifyNoLockPunch()
{
    [] {
        TapLockFixture f({{"Loco_00", {0, -80, 0}}});
        f.playback.viewFrustum = TapLockFixture::view({0, -500, 300}, {0, -1500, 90}); // the Loco is off screen
        f.playback.player->yaw = 90;
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, true, false);
        const auto& loco = f.playback.locoOpponents.at("Loco_00");
        require(!f.playback.locoLockTarget && f.playback.playerPunching() && loco.health == 100 &&
                    loco.melee.clock.animation == -1 && !loco.melee.target && f.playback.player->yaw == 90,
                "The punch with no lock reached, faced or locked the Loco in reach (Character::punch +260 NULL).");
    }();
    [] {
        // No opponent at all, then only the ally: the press still swings (no stand-in target gates it).
        TapLockFixture f({});
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, true, false);
        require(f.playback.playerPunching() && !f.playback.locoLockTarget,
                "The punch press with no target did not swing.");
        f.playback.punchLocoOpponent(f.opening, f.terrain, 16, false, false);
        f.playback.updateLocoFight(f.opening, f.terrain, 16);
        require(f.playback.playerPunching() && f.playback.playerCombat.clock.cursor > 0,
                "The swing with no target was cut short.");
        TapLockFixture ally({{"Juan_00", {0, -80, 0}}});
        ally.playback.punchLocoOpponent(ally.opening, ally.terrain, 0, true, false);
        const auto& juan = ally.playback.locoOpponents.at("Juan_00");
        require(ally.playback.playerPunching() && !ally.playback.locoLockTarget && juan.health == 100 &&
                    juan.melee.clock.animation == -1,
                "The punch with only the ally near locked or reached it.");
    }();
    std::cout << "The player's punch with no lock swings and hits nothing.\n";
}

// OG-453: the player's punch is Character::punch 0x2f710d in full (retailCharacterPunch over the player's Character,
// from PlayerTest::attack 0x305a1d's melee tail). It runs only from 89 or the idle 165, picks its clip from that
// animation (the idle: s_fistsCombatSequence[0] 144, +224 = +228 = 1; 89: [+224], reset to 1 when +224 == +228),
// draws lrand48() % 3 (0x2f716c) for the swing sound (0: 145, 1: 146, 2: 154; 0x2f71a8 / 0x2f72a0 / 0x2f721e) and
// only then tests its target (0x2f71b4) and calls Character::punched with the clip. The first press (more than 500 ms
// after the last release: CControlManager unknown45) goes to the idle first (Character::goToIdle 0x2f1cfd).
namespace {
// The lrand48 draws that take a fresh default stream to `state` (-1: none within `limit`).
int drawsTo(std::uint64_t state, int limit = 16)
{
    RetailRandom48 reference;
    for (int draws = 0; draws <= limit; ++draws) {
        if (reference.state() == state) return draws;
        reference.lrand48();
    }
    return -1;
}

int32_t swingSound(int32_t draw)
{
    static constexpr int32_t ids[] = {145, 146, 154};
    return ids[draw % 3];
}

// The payphone attacker as the player's victim, with its AI off (its ActorAttack names no Player), so that only the
// player's attack and the victim's Character::punched draw. Each is about 80 KB (CityOpening): the tests hold them on
// the heap, since a dozen in one frame overflow the Debug build's 1 MB stack.
struct PunchFixture {
    RetailRandom48 random;
    CityOpening opening = meleeTestOpening(0);
    CityTerrain terrain = flatTerrain();
    CityPlayback fighter;
    bool locked;
    explicit PunchFixture(bool target, uint32_t flags4 = 0x244, std::array<float, 3> at = {0, 80, 0}) : locked(target)
    {
        opening.actors.front().npcRecord = meleeTestRecord(flags4);
        fighter.random48 = &random;
        fighter.player = CityPlayerPose{{0, 0, 0}, 0};
        fighter.payphonePursuer = CityPlayerPose{at, 0};
        fighter.payphoneAttack = CityActorAttack{"Loco_00", "Juan_00"};
        fighter.payphoneMelee.flags4 = flags4;
        // Standing (civil_man_idle 36, looped): at -1 Character::isDown holds and PlayerTest::attack would kick.
        fighter.payphoneMelee.clock.animation = 36;
        fighter.payphoneMelee.clock.loop = true;
    }
    void press() { fighter.punchPayphoneOpponent(opening, terrain, 0, true, locked); }
    void release() { fighter.punchPayphoneOpponent(opening, terrain, 0, false, locked, true); }
    void advance(int ms)
    {
        for (int time = 0; time < ms; time += 10) {
            fighter.punchPayphoneOpponent(opening, terrain, 10, false, locked);
            fighter.updateLocoFight(opening, terrain, 10);
        }
    }
    int32_t clip() const { return fighter.playerCombat.clock.animation; }
};
} // namespace

void verifyPlayerPunchSwing()
{
    // No target: one draw, its swing sound, clip 144 from the idle, nothing hit (the draw precedes 0x2f71b4).
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        RetailRandom48 reference;
        const auto draw = reference.lrand48();
        require(drawsTo(f.random.state()) == 1 && f.fighter.meleeSounds == std::vector<int32_t>{swingSound(draw)},
                "The player's punch with no target did not draw lrand48 once and play its swing sound.");
        require(f.clip() == 144 && f.fighter.playerCombat.punchIndex == 1 && f.fighter.playerCombat.punchLast == 1 &&
                    f.fighter.playerPunching() && (f.fighter.playerCombat.movementFlags & 0x1c000000u) == 0x1c000000u,
                "From the idle Character::punch did not select 144 with +224 = +228 = 1 and +240 |= 0x1c000000.");
        require(f.fighter.payphoneOpponentHealth == 100 && f.fighter.payphoneMelee.clock.animation == 36,
                "The punch with no target hit the attacker.");
    }
    // A target in reach: the swing draw and sound first, then Character::punched's draws and sounds (a voice draw,
    // perhaps the voice, and the hit sound) with the clip 144 (flinch 83) and the Fists damage.
    {
        auto fOwner = std::make_unique<PunchFixture>(true);
        auto& f = *fOwner;
        f.press();
        RetailRandom48 reference;
        const auto swing = reference.lrand48();
        int draws = 2;
        std::vector<int32_t> sounds{swingSound(swing)};
        if (reference.lrand48() % 100 < 30) {
            static constexpr int32_t voices[] = {245, 231, 240}; // driver behaviour 0
            sounds.push_back(voices[reference.lrand48() % 3]);
            ++draws;
        }
        static constexpr int32_t hits[] = {152, 128, 139};
        sounds.push_back(hits[reference.lrand48() % 3]);
        ++draws;
        require(drawsTo(f.random.state()) == draws && f.fighter.meleeSounds == sounds,
                "The player's punch on a target did not draw the swing before Character::punched's draws, or its "
                "sounds are not the swing then the victim's.");
        require(f.fighter.payphoneOpponentHealth == 88 && f.fighter.payphoneMelee.clock.animation == 83 &&
                    f.fighter.playerCombat.punchIndex == 2,
                "The punch did not land Character::punched(144) (flinch 83, damage 12) and nextPunch.");
    }
    // A target the filter or the range refuses: still exactly the swing (draw and sound), no damage.
    for (const auto& [flags4, at] : {std::pair{0x240u, std::array<float, 3>{0, 80, 0}},
                                     std::pair{0x244u, std::array<float, 3>{0, 400, 0}}}) {
        auto fOwner = std::make_unique<PunchFixture>(true, flags4, at);
        auto& f = *fOwner;
        f.press();
        require(drawsTo(f.random.state()) == 1 && f.fighter.meleeSounds.size() == 1 &&
                    f.fighter.payphoneOpponentHealth == 100,
                "A punch the target filter or isTargetInRange refuses did not swing exactly once, or hit.");
    }
    // Each draw residue picks its sound (0: 145, 1: 146, 2: 154).
    {
        std::set<int32_t> seen;
        for (uint32_t seed = 1; seed <= 24; ++seed) {
            auto fOwner = std::make_unique<PunchFixture>(false);
            auto& f = *fOwner;
            f.random.srand48(seed);
            RetailRandom48 reference;
            reference.srand48(seed);
            const auto draw = reference.lrand48();
            f.press();
            require(f.fighter.meleeSounds == std::vector<int32_t>{swingSound(draw)},
                    "The swing sound is not lrand48() % 3's (145 / 146 / 154).");
            seen.insert(f.fighter.meleeSounds.front());
        }
        require(seen == std::set<int32_t>{145, 146, 154}, "The seeds did not reach all three swing sounds.");
    }
    // The clip follows the player's animation, not the draw: after a clip the player is in 89; a press within 500 ms
    // of the release is attack(false): from 89 the miss chain resets to s_fistsCombatSequence[1] 94, the hit chain
    // takes [+224] (92 after one hit). A press later than that goes to the idle first: 144 again.
    {
        auto missOwner = std::make_unique<PunchFixture>(false);
        auto& miss = *missOwner;
        miss.press();
        miss.advance(620);
        require(miss.clip() == 89 && !(miss.fighter.playerCombat.movementFlags & 0x10000000u) &&
                    (miss.fighter.playerCombat.movementFlags & 0x20000000u),
                "The punch clip's end did not select 89 (switchCombatAnimation: +240 &= ~0x10000000, |= 0x20000000).");
        miss.release();
        miss.press();
        require(miss.clip() == 94 && drawsTo(miss.random.state()) == 2,
                "From 89 after a miss the punch did not reset to 94, or did not draw once.");
        auto hitOwner = std::make_unique<PunchFixture>(true);
        auto& hit = *hitOwner;
        hit.press();
        hit.advance(620);
        hit.release();
        const auto before = hit.fighter.meleeSounds.size();
        hit.press();
        require(hit.clip() == 92 && hit.fighter.payphoneMelee.clock.animation == 85 &&
                    hit.fighter.meleeSounds.size() > before,
                "From 89 after a hit the punch did not take s_fistsCombatSequence[2] 92 (flinch 85).");
        auto lateOwner = std::make_unique<PunchFixture>(false);
        auto& late = *lateOwner;
        late.press();
        late.advance(620);
        late.release();
        late.advance(530); // unknown45 is the last CControlManager::update's: now <= release + 500 there
        late.press();
        require(late.clip() == 144 && late.fighter.playerCombat.punchIndex == 1,
                "A press more than 500 ms after the release did not go to the idle first (144).");
        // Review: no release yet is no window (the CControlManager ctor zeroes unknown28[2], far behind the device's
        // real time): from 89 (the lock's goToCombatIdle) the first press goes to the idle first, 144, not [1] 94.
        auto freshOwner = std::make_unique<PunchFixture>(false);
        auto& fresh = *freshOwner;
        fresh.fighter.playerGoToCombatIdle(fresh.opening, fresh.terrain);
        fresh.advance(100);
        fresh.press();
        require(fresh.clip() == 144, "The first press with no release yet ran in the 500 ms window (attack(false)).");
    }
    // A punch in progress: a press within the window returns at Character::punch's animation test (no draw, the clip
    // goes on) and is buffered (unknown28[3]); the buffered press fires once at the clip's end. A press past the
    // window (attack(true)) goes to the idle, which a punch clip does not refuse: a new 144 and draw.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        f.release();
        f.advance(100);
        const auto cursor = f.fighter.playerCombat.clock.cursor;
        f.press();
        require(drawsTo(f.random.state()) == 1 && f.clip() == 144 && f.fighter.playerCombat.clock.cursor == cursor &&
                    f.fighter.attackControl.buffered,
                "A press during the punch clip drew, restarted it or was not buffered.");
        f.advance(520);
        require(f.clip() == 89 || f.clip() == 144, "The buffered press did not leave the player fighting.");
        require(drawsTo(f.random.state()) == 2, "The buffered press did not punch exactly once at the clip's end.");
        // CControlManager::update returns while +240 has 0x10000000, so the Released raise waits for this clip's end.
        require(f.fighter.attackControl.buffered && f.fighter.attackControl.autoPressed,
                "The buffered press was released during its own punch.");
        f.advance(620);
        require(!f.fighter.attackControl.buffered && !f.fighter.attackControl.autoPressed &&
                    drawsTo(f.random.state()) == 2,
                "The buffered press was not released (EvVirtualButton Released) or punched twice.");
        auto againOwner = std::make_unique<PunchFixture>(false);
        auto& again = *againOwner;
        again.advance(700);
        again.press();
        again.advance(100);
        again.press();
        require(drawsTo(again.random.state()) == 2 && again.clip() == 144 &&
                    again.fighter.playerCombat.clock.cursor == 0,
                "A press past the window during a punch did not go to the idle and punch again.");
    }
    // A knocked-down player (86: a ControlManager lock) neither draws nor punches.
    {
        auto fOwner = std::make_unique<PunchFixture>(true);
        auto& f = *fOwner;
        f.fighter.playerCombat.clock.animation = 86;
        f.fighter.playerCombat.clock.loop = false;
        f.fighter.playerCombat.clock.endMs = 800;
        f.press();
        require(drawsTo(f.random.state()) == 0 && f.fighter.meleeSounds.empty() && !f.fighter.playerPunching(),
                "The knocked-down player swung.");
    }
    std::cout << "The player's punch: Character::punch's clip from 89 / the idle, the lrand48 % 3 swing sound before "
                 "the target test, Character::punched after it, the 500 ms attack window and the buffered press.\n";
}

// OG-423: opcode 46 0x33ac02 (NPC::attackTarget(NULL) on every faction 1 / 2 NPC, the target from the ported
// getAttackableTarget), the GuardController 0x3420cc that Enable's AIManager::addAI gives a +428 5 NPC (state 3,
// NPC::_detect's EvNPC 18 / 19, NPC::notifyAttacked's EvNPC 9), and no once-hit trigger.
void verifyFightAi()
{
    const auto terrain = armedTestTerrain();
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    const auto prepare = [&](CityPlayback& playback, std::array<float, 3> player) {
        playback.random48 = &random;
        playback.factions = &factions;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
        playback.player = CityPlayerPose{player, 0};
    };
    // A record: +428 category, LevelObject +4, +424 faction, +392 weapon.
    const auto record = [](int32_t category, uint32_t flags4, int32_t faction, int32_t weapon) {
        auto value = meleeTestRecord(flags4, weapon);
        value.fields[0] = category;
        value.fields[4] = faction;
        return value;
    };
    const auto addActor = [](CityOpening& opening, const std::string& name, const CityNpcRecord& value) {
        auto& actor = opening.actors.emplace_back(opening.actors.front());
        actor.name = name;
        actor.npcRecord = value;
        actor.npcFaction = value.fields[4];
    };
    const auto spawn = [&](CityPlayback& playback, const CityOpening& opening, const std::string& name,
                           std::array<float, 3> position, float yaw) -> CityFightOpponent& {
        playback.spawnFightOpponent(opening, terrain, {0, name, position, {0, 0, yaw}, true}, false);
        return playback.locoOpponents.at(name);
    };
    const auto attackIssued = [](const CityFightOpponent& opponent) {
        return opponent.attacking && opponent.melee.attackIssued && (opponent.melee.flags356 & 0x40u);
    };
    const auto idle = [](const CityFightOpponent& opponent) {
        return !opponent.attacking && !opponent.melee.attackIssued && !(opponent.melee.flags356 & 0x40u) &&
               !opponent.melee.target;
    };
    for (const uint32_t juanFlags4 : {0x244u, 0x240u}) {
        // Opcode 46's targets: the faction 2 and 1 NPCs only (not 5 or 0), a disabled one skipped. Each takes the
        // getAttackableTarget choice: the faction 2 Loco the nearer attackable faction 1 NPC (Juan with +4 bit 2),
        // else the Player; the faction 1 Juan the nearest attackable faction 2 NPC (never the Player).
        auto opening = armedTestOpening(180);
        opening.actors.front().npcRecord = record(6, 0x244, 2, 0);
        addActor(opening, "Juan_00", record(6, juanFlags4, 1, 0));
        addActor(opening, "YakuzaA_00", record(6, 0x244, 5, 0));
        addActor(opening, "GirlA_00", record(6, 0x244, 0, 0));
        addActor(opening, "Loco_01", record(6, 0x244, 2, 0));
        CityPlayback playback;
        prepare(playback, {0, 1500, 0});
        auto& loco = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        auto& juan = spawn(playback, opening, "Juan_00", {0, -300, 0}, 180);
        auto& yakuza = spawn(playback, opening, "YakuzaA_00", {300, 0, 0}, 0);
        auto& girl = spawn(playback, opening, "GirlA_00", {-300, 0, 0}, 0);
        auto& released = spawn(playback, opening, "Loco_01", {0, 300, 0}, 0);
        released.disabled = true;
        require(!playback.fightAiState("Loco_00") && !playback.fightAi,
                "A +428 6 fight NPC got an AIManager controller (Enable adds none for 6).");
        require(idle(loco) && idle(juan), "A fight NPC attacked before opcode 46.");
        playback.factionsAttack(opening, terrain);
        require(attackIssued(loco) && attackIssued(juan),
                "Opcode 46 did not issue NPC::attackTarget(NULL) on the faction 2 and 1 NPCs.");
        require(idle(yakuza) && idle(girl) && idle(released),
                "Opcode 46 reached an NPC of faction 5 or 0, or a disabled NPC.");
        const auto locoTarget = juanFlags4 & 4u ? std::optional<std::string>("Juan_00") : std::optional<std::string>("Player");
        require(loco.melee.target == locoTarget,
                "Opcode 46's faction 2 NPC did not take getAttackableTarget's choice (the attackable Juan, else the "
                "Player).");
        require(juan.melee.target == std::optional<std::string>("Loco_00"),
                "Opcode 46's faction 1 NPC did not take the nearest attackable faction 2 NPC.");
    }
    {
        // Attack before any hit: after opcode 46 the faction 2 Loco closes and punches the player, unhit. Without
        // it a player's punch (NPC::notifyAttacked: SetTarget(Player), EvNPC 9 with no consumer for a +428 6 NPC)
        // does not start an attack.
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(6, 0x244, 2, 0);
        CityPlayback playback;
        prepare(playback, {0, -400, 0});
        auto& loco = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        for (int frame = 0; frame < 120; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == 300 && idle(loco), "A fight NPC attacked with no attack trigger.");
        playback.player->position = {0, -80, 0};
        // OG-447: the punch press takes the lock (PlayerTest::getAttackableTarget: the Loco on screen).
        playback.viewFrustum = std::make_shared<const RetailVisibilityFrustum>(
            retailVisibilityFrustum({{0, -500, 300}, {0, 0, 90}}));
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(loco.health == 88 && loco.melee.target == std::optional<std::string>("Player"),
                "The player's punch did not damage the NPC and give it the Player as target (notifyAttacked).");
        require(!loco.attacking && !(loco.melee.flags356 & 0x40u), "A hit started an attack (the once-hit trigger).");
        for (int frame = 0; frame < 300; ++frame) {
            playback.punchLocoOpponent(opening, terrain, 16, false, false);
            playback.updateLocoFight(opening, terrain, 16);
        }
        require(playback.playerHealth == 300 && !(loco.melee.flags356 & 0x40u), "The hit NPC attacked the player.");
        playback.player->position = {0, -400, 0};
        playback.factionsAttack(opening, terrain);
        int frames = 0;
        for (; frames < 400 && playback.playerHealth == 300; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth < 300, "After opcode 46 the NPC did not close and punch the player.");
    }
    {
        // The GuardController of a +428 5 NPC: state 3 at its Enable (clearOnAlert, goToIdle, SetTarget(Player),
        // +356 |= 0x80), no attack while the player is outside the search radius (2000 cm); NPC::_detect raises
        // EvNPC 18 once the player is in sight in front (state 8: NPC::attackTarget(target)), EvNPC 19 once it is
        // lost (state 10: 0x40 cleared, runToLocation), 18 again in state 10 (state 8).
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 0);
        CityPlayback playback;
        prepare(playback, {1900, 1900, 0});
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(3) && (guard.melee.flags356 & 0x80u) &&
                    guard.melee.target == std::optional<std::string>("Player") && !(guard.melee.flags356 & 0x40u) &&
                    !guard.attacking && guard.melee.clock.animation != -1,
                "Enable did not give the +428 5 NPC a GuardController in state 3 (0x80, the Player, idle).");
        for (int frame = 0; frame < 30; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(3) && !(guard.melee.flags356 & 0x40u) &&
                    playback.playerHealth == 300,
                "The guard attacked a player outside its search radius.");
        playback.player->position = {0, -1000, 0};
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) && attackIssued(guard) &&
                    (guard.melee.flags356 & 0x200u),
                "NPC::_detect did not raise EvNPC 18 for the player in sight (GuardController state 8).");
        playback.player->position = {1900, 1900, 0};
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(10) && !(guard.melee.flags356 & 0x240u),
                "NPC::_detect did not raise EvNPC 19 for the lost player (GuardController state 10).");
        playback.player->position = {guard.pose.position[0], guard.pose.position[1] + 300, guard.pose.position[2]};
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) && (guard.melee.flags356 & 0x40u),
                "EvNPC 18 in state 10 did not return the guard to state 8.");
    }
    {
        // EvNPC 9 (NPC::notifyAttacked) in state 3: a faction 1 NPC's punch makes the guard attack it (state 8,
        // NPC::attackTarget of the new target) while the player stays out of sight.
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 0);
        addActor(opening, "Juan_00", record(6, 0x240, 1, 0));
        CityPlayback playback;
        prepare(playback, {1900, 1900, 0});
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 180);
        auto& juan = spawn(playback, opening, "Juan_00", {0, -100, 0}, 0);
        juan.rangedTarget = "Loco_00"; // ActorAttack(Juan_00, Loco_00): Juan attacks the guard
        int frames = 0;
        for (; frames < 400 && guard.health == 100; ++frames) {
            require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(3) && !(guard.melee.flags356 & 0x40u),
                    "The unhit guard left state 3 with the player out of sight.");
            playback.updateLocoFight(opening, terrain, 16);
        }
        // The guard updates before Juan (actor order): the hit frame's state 8 is EvNPC 9's, not NPC::_detect's.
        require(guard.health < 100 && playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) &&
                    guard.melee.target == std::optional<std::string>("Juan_00") && (guard.melee.flags356 & 0x40u),
                "EvNPC 9 did not take the hit guard to state 8 against its attacker.");
    }
    {
        // The armed guard shoots during the approach: state 8 from NPC::_detect at 1000 cm draws the record
        // Beretta (NPC::attackTarget(obj)'s equipWeapon) and fires before the player has hit it.
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 1);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        playback.playerHealth = 10000;
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        int frames = 0;
        for (; frames < 600 && playback.npcShots == 0; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(playback.npcShots > 0 && guard.health == 100 && guard.melee.weapon.type == 1 &&
                    playback.fightAiState("Loco_00") == std::optional<uint32_t>(8),
                "The armed guard did not shoot the approaching player before any hit.");
    }
    int waitFrames = 0;
    {
        // OG-439: the guard gives up. The player runs beyond the search radius (2000 cm): NPC::_detect's EvNPC 19
        // (state 10: runToLocation to where the player was); NPC::Update's movement branch steers the run and, within
        // the setDestination limit (100 cm), NPC::Stop and EvNPC 1 (state 2: wait(5)); the wait branch raises EvNPC 5
        // once +352 / 1000 exceeds 5 (6000 ms; state 1: runToLocation(+360), +356 |= 0x80000); the arrival's EvNPC 1
        // returns the guard to state 3 (goToIdle, SetTarget(Player), 0x80) at its search origin; a player in sight
        // again is re-acquired (EvNPC 18, state 8).
        const auto wide = armedTestTerrain(8000);
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 0);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        const auto state = [&] { return playback.fightAiState("Loco_00"); };
        const auto distanceTo = [&](std::array<float, 3> point) {
            return std::hypot(guard.pose.position[0] - point[0], guard.pose.position[1] - point[1]);
        };
        playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(8) && attackIssued(guard), "The guard did not detect the player.");
        playback.player->position = {0, -2600, 0};
        playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(10) && !(guard.melee.flags356 & 0x40u) &&
                    (guard.melee.flags356 & 2u) && guard.melee.destination[1] == -2600 &&
                    guard.melee.destinationLimitSquared == 10000,
                "The guard did not run after the player it lost (state 10, runToLocation, limit 100 cm).");
        playback.player->position = {0, -7000, 0}; // the player keeps running
        int runFrames = 0;
        for (; runFrames < 1000 && state() == std::optional<uint32_t>(10); ++runFrames)
            playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(2) && distanceTo({0, -2600, 0}) < 100 &&
                    (guard.melee.flags356 & 0x4008u) == 0x4008u && !(guard.melee.flags356 & 0x43u) &&
                    guard.melee.waitDuration == 5 && guard.melee.waitElapsed == 0 &&
                    guard.melee.clock.animation == 36 && (guard.melee.movementFlags & 0xffu) == 1 &&
                    playback.playerHealth == 300,
                "The guard's run did not end in NPC::Stop (mode byte 1) and EvNPC 1 (state 2: wait(5), idle 36).");
        for (; waitFrames < 1000 && state() == std::optional<uint32_t>(2); ++waitFrames)
            playback.updateLocoFight(opening, wide, 16);
        require(waitFrames == 375 && state() == std::optional<uint32_t>(1) && !(guard.melee.flags356 & 8u) &&
                    (guard.melee.flags356 & 0x80002u) == 0x80002u && guard.melee.destination[0] == 0 &&
                    guard.melee.destination[1] == 0 && guard.melee.clock.animation == 39,
                "The wait did not raise EvNPC 5 after 6000 ms (state 1: runToLocation(+360), 0x80000).");
        int homeFrames = 0;
        for (; homeFrames < 1000 && state() == std::optional<uint32_t>(1); ++homeFrames)
            playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(3) && distanceTo({0, 0, 0}) < 100 &&
                    (guard.melee.flags356 & 0x80u) && !(guard.melee.flags356 & 0x43u) &&
                    guard.melee.target == std::optional<std::string>("Player") && guard.melee.clock.animation == 36,
                "The guard did not return to its search origin and state 3 (idle, the Player, 0x80).");
        for (int frame = 0; frame < 120; ++frame) playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(3) && distanceTo({0, 0, 0}) < 100,
                "The idle guard left state 3 or its post with the player out of sight.");
        playback.player->position = {guard.pose.position[0], guard.pose.position[1] - 400, 0};
        playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(8) && attackIssued(guard),
                "The guard back at its post did not re-acquire the player (EvNPC 18, state 8).");
        std::cout << "Guard give-up: " << runFrames << " run frames, " << waitFrames << " wait frames, " << homeFrames
                  << " frames back to the post.\n";
    }
    for (const int32_t weapon : {1, 0}) {
        // OG-439: EvNPC 26 (NPC::Update step 3): an armed guard in state 8 farther than 2000 cm from its search origin
        // whose target is not in Character::isTargetInRange(2 * range, cone) goes to state 2 (wait(5): 8 set; 0x40
        // stays, so the attack branch keeps precedence). Not inside the radius, and not with Fists (type 0).
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, weapon);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        playback.playerHealth = 10000;
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) && guard.melee.weapon.type == weapon,
                "The guard did not detect the player with its record weapon.");
        guard.pose.yaw = 0;
        playback.player->position = {0, 800, 0}; // behind the guard (its front is -Y), in its search radius
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8),
                "EvNPC 26 was raised inside the search radius.");
        guard.pose.position = {1500, 1500, 0};
        guard.pose.yaw = 0;
        guard.melee.flags356 |= 0x15u; // movement / path / freeze bits NPC::wait clears (0x17)
        playback.player->position = {1500, 1900, 0};
        playback.updateLocoFight(opening, terrain, 16);
        if (weapon != 0)
            require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(2) && (guard.melee.flags356 & 0x48u) == 0x48u &&
                        !(guard.melee.flags356 & 0x17u) && guard.melee.waitDuration == 5,
                    "The armed guard outside its search radius without the target in range did not take EvNPC 26 to "
                    "state 2.");
        else
            require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8),
                    "EvNPC 26 was raised for a guard with Fists (weapon type 0).");
    }
    {
        // OG-439: the opponents' clear drops their AIManager (NPC::clean's removeAI): no stale controller, and a new
        // spawn gets a fresh GuardController in state 3.
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 0);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8), "The guard did not detect the player.");
        playback.clearFightOpponents();
        require(playback.locoOpponents.empty() && !playback.fightAi && !playback.fightAiState("Loco_00"),
                "Clearing the fight opponents kept their AIManager controllers.");
        playback.player->position = {1900, 1900, 0};
        spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        require(playback.fightAi && playback.fightAiState("Loco_00") == std::optional<uint32_t>(3),
                "A guard spawned after the clear did not get a fresh GuardController in state 3.");
        // OG-444: a test step's copy (detachedCopy) never shares the AIManager: one holding a controller cannot be
        // copied (refused), and a copy of one without controllers gets its own.
        bool refused = false;
        try {
            (void)playback.detachedCopy();
        } catch (const std::logic_error&) {
            refused = true;
        }
        require(refused, "detachedCopy shared or copied an AIManager that holds a GuardController.");
        opening.actors.front().npcRecord = record(6, 0x244, 2, 0);
        spawn(playback, opening, "Loco_00", {0, 0, 0}, 0); // the respawn drops the controller (removeAI), adds none
        require(playback.fightAi && !playback.fightAiState("Loco_00"), "The +428 6 respawn kept its controller.");
        // OG-438 review: nor the renderer's impact-scene consumer (a sentinel: detachedCopy never dereferences it).
        playback.bulletTraceView = reinterpret_cast<RetailBulletTraceHost*>(&playback);
        auto copy = playback.detachedCopy();
        playback.bulletTraceView = nullptr;
        require(copy.fightAi && copy.fightAi != playback.fightAi && copy.locoOpponents.count("Loco_00"),
                "detachedCopy shared the playback's AIManager.");
        require(!copy.bulletTraceView && !copy.bulletTraces, "detachedCopy shared the bullet traces or their view.");
    }
    std::cout << "Opcode 46 aims the faction 1 / 2 NPCs (getAttackableTarget) at once; a GuardController detects, "
                 "loses and re-detects the player, answers a hit, gives up after " << waitFrames
              << " wait frames and returns to its post; no hit starts an attack.\n";
}

void verifyDoorSounds(const CityActor& retailCar)
{
    CityOpening world;
    world.checkpoint.emplace();
    world.vehicleActor = 0;
    world.followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world.cameras.push_back({initial, initial, 0, 0});
    // OG-425: the retail opening car (its Vehicle needs the Structs::Car record) with the fixture's door clip lengths.
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    for (auto& side : car.doorClips)
        side = {{"car_open_door", 500, {}}, {"car_close_door", 750, {}}, {"car_exit_car", 1000, {}}};
    world.actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world.actors.push_back(std::move(player));
    const auto terrain = cityVehicleFlatTerrain();
    CityPlayback playback;
    RetailRandom48 random48;
    playback.random48 = &random48;
    playback.player = CityPlayerPose{{100, 0, 0}, 0};
    playback.timeAfterCheckpointMs = 0;
    const auto check = [&](double delta, bool interact, bool expectOpening, bool expectClosed) {
        playback.elapsedMs += delta;
        const auto sounds = playback.drive(world, terrain, {}, delta, interact);
        require(sounds.opening == expectOpening && sounds.closed == expectClosed,
                "Unexpected vehicle door sound event.");
    };
    check(0, true, true, false);
    check(500, false, false, false);
    check(749, false, false, false);
    check(1, false, false, true);
    check(1, false, false, false);
    check(0, true, true, false);
    check(999, false, false, false);
    check(1, false, false, true);
    check(1, false, false, false);
    check(0, true, true, false);
    check(1250, false, false, true);
    require(playback.vehicle->occupied, "Scripted exit fixture did not enter the vehicle.");
    auto& route = world.payphone.emplace();
    route.departure = {0, 1000, 0};
    route.departureRadius = 500;
    // OG-425: the car moves under its own Vehicle (the throttle); nothing else sets its speed.
    for (int i = 0; i < 10 && playback.vehicle->speed <= 0; ++i) playback.drive(world, terrain, {0, 1}, 16, false);
    const auto moving = playback.vehicle->speed;
    require(moving > 0, "The door fixture car did not move under the throttle.");
    route.destination.position = playback.vehicle->position;
    route.destination.radius = 200;
    PlaybackMission payphoneMission(playback, world);
    playback.advancePayphone(world, 0, payphoneMission.mission, payphoneMission);
    // OG-176: the payphone checkpoint is followed by StopObject(Player) (99, PlayerTest::Stop): the
    // player stays seated; there is no exit animation. OG-180: the stop itself is the caller's, through
    // the bound travel.stopObject (vulkan.cpp stopCityObject); advancePayphone keeps no copy of it.
    require(playback.payphoneReached && !playback.scriptedVehicleExit && playback.vehicle->occupied &&
            playback.vehicle->speed == moving && !playback.vehicle->doorAction,
            "Payphone checkpoint must be reached without an exit or a second StopObject copy.");
    check(0, false, false, false);
    require(playback.vehicle->occupied && !playback.vehicle->doorAction,
            "A stopped car must keep the player seated until the cinematic's MoveTo.");
    // OG-179: the exit is the cinematic's MoveTo(marker, Player): PlayerTest::teleportTo on the
    // native RetailPlayer (tests/retail_player.cpp), whose player callees reach these helpers.
    CityCinematicPlacement seat{500, "Player", {40, 300, 0}, {0, 0, 90}, true};
    seat.playerTeleport = false;
    bool threw = false;
    try {
        (void)cityTeleportTarget(seat);
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "A placement that is not a Player teleport (a vehicle target) is no teleportTo target.");
    seat.playerTeleport = true;
    seat.targetMaterial = 2; // the Transformation's authored GetMatID / GetTriID
    seat.targetTriangle = 3;
    auto navigated = terrain;
    // OG-425: the car's heightmap stays the fixture's; this terrain starts without one, on the +-2000 cm ground.
    navigated.heightmap.reset();
    navigated.ground = flatTerrain().ground;
    navigated.groundNavigation = {{2, 0}, {2, 3}};
    const auto target = cityTeleportTarget(seat);
    require(target.material == 2 && target.triangle == 3 && target.position == seat.position &&
            std::abs(target.rotation[2] - std::sin(0.785398163f)) < 1e-6f &&
            std::abs(target.rotation[3] - std::cos(0.785398163f)) < 1e-6f,
            "teleportTo target reads differ from the Transformation (euler rotation, authored ids).");
    require(cityTransformationTriangle(1, 693) == std::array<uint16_t, 2>{1, 693} &&
            cityTransformationTriangle(59999, 7) == std::array<uint16_t, 2>{59999, 7} &&
            cityTransformationTriangle(60000, 7) == std::array<uint16_t, 2>{0, 0} &&
            cityTransformationTriangle(0x10005, 0x10006) == std::array<uint16_t, 2>{5, 6},
            "Transformation::Load u16 stores and the > 59999 clear.");
    playback.setTeleportedPlayerRotation(target.rotation);
    playback.storeTeleportedPlayerFacing();
    // LevelObject::GetFront: minus the second column of the node matrix of quaternion::set(0, 0, 90 degrees).
    require(std::abs(playback.playerFacing[0] + 1) < 1e-6f && std::abs(playback.playerFacing[1]) < 1e-6f,
            "GetFront of a player rotated 90 degrees is (-1, 0, 0).");
    playback.setTeleportedPlayerPosition(target.position);
    // OG-313: without a retail heightmap there is no PhysicAttributes::s_heightmap to Init on.
    threw = false;
    try {
        playback.initTeleportedPlayerPhysics(navigated, target.material, target.triangle, target.position);
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()).find("PhysicAttributes::Init 0x3200f9") != std::string::npos;
    }
    require(threw && !playback.playerPhysicInfo(), "PhysicAttributes::Init without a heightmap must be unbound.");
    // The heightmap of the flat ground: buffer 2 holds its two triangles (ground 0 and 1), its vertices
    // relative to the node's absolute translation.
    const std::array<float, 3> translation{100, -50, 0};
    CityMesh heightmap;
    for (const auto& corner : std::vector<std::array<float, 3>>{{-2000, -2000, 0}, {2000, -2000, 0}, {2000, 2000, 0}, {-2000, 2000, 0}})
        heightmap.positions.push_back({corner[0] - translation[0], corner[1] - translation[1], corner[2] - translation[2]});
    heightmap.buffers = {{"", {}}, {"", {}}, {"", {0, 1, 2, 0, 2, 3}}};
    CityNavigation arrays;
    arrays.buffers.resize(3);
    for (auto& buffer : arrays.buffers) {
        const auto count = &buffer == &arrays.buffers[2] ? 2u : 0u;
        buffer.roadFlags.assign(count, 0);
        for (size_t lane = 0; lane < buffer.neighbors.size(); ++lane)
            buffer.neighbors[lane].assign(count, lane < 6 ? UINT16_MAX : 0);
        buffer.overlaps.resize(count);
    }
    arrays.cliffVertexKeys.assign(heightmap.positions.size() * 2, 0);
    navigated.bindHeightmap(heightmap, arrays, translation);
    playback.initTeleportedPlayerPhysics(navigated, target.material, target.triangle, target.position);
    require(std::abs(playback.player->yaw - 90) < 1e-3f && playback.player->position[0] == 40 &&
            playback.player->position[1] == 300 && playback.player->position[2] == 0 &&
            playback.player->groundTriangle == size_t{1} && !playback.player->walking,
            "teleportTo did not place the playback pose on the marker.");
    // RetailHeightController::init (PhysicAttributes::Init 0x3200f9): PhysicInfo[0] selects s_heightmap
    // triangle 2/3 with its translated vertices (ground 1, word for word), the normalized
    // (v2 - v1) x (v0 - v1) normal and the cached position; changed (+0x3c) is not written.
    const auto* info = playback.playerPhysicInfo();
    require(info && info->triangle.buffer == 2 && info->triangle.indexOffset == 3 && info->hasHeightmap &&
            std::memcmp(info->vertices.data(), navigated.ground[1].data(), sizeof info->vertices) == 0 &&
            info->normal == std::array<float, 3>{0, 0, 1} && info->cached == target.position && !info->changed,
            "PhysicAttributes::Init did not select the heightmap triangle of the target.");
    // Init writes no position: a pose above the ground keeps its height (the next GetHeight would
    // move it, not Init).
    playback.setTeleportedPlayerPosition({40, 300, 25});
    playback.initTeleportedPlayerPhysics(navigated, target.material, target.triangle, {40, 300, 25});
    require(playback.player->position == std::array<float, 3>{40, 300, 25} &&
            playback.player->groundTriangle == size_t{1} && playback.playerPhysicInfo()->cached[2] == 25,
            "PhysicAttributes::Init moved the pose.");
    threw = false;
    try {
        playback.initTeleportedPlayerPhysics(navigated, 9, 9, target.position);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw && playback.playerPhysicInfo()->triangle.indexOffset == 3,
            "PhysicAttributes::Init on a triangle the heightmap does not have must throw.");

    // OG-324: PlayerTest::Update 0x304ec9's floor (GetHeight 0x3053bc, then setPosition(x, y, floor))
    // puts the teleported standing player on the ground in the next frame. A sloped heightmap
    // (z = x / 10 + 3, the same plane under both triangles, node translation (100, -50, 0)) in buffer 0
    // whose triangles are edge neighbours (0/0 edge 2 is 0/3 edge 0), so GetHeight can follow a walked
    // pose. The expected floors, selected pairs and cached words are the ORIGINAL's: Init 0x3200f9 then
    // GetHeight 0x31ff49(position, 0, false) on this fixture under unicorn (OG-324 oracle over the OG-015
    // heightmap oracle): 7.0 (0/3), -57.0 (0/3), -57.0 (0/3), 53.0 (0/0).
    const auto slope = [](float x, float y) { return std::array<float, 3>{x, y, x * 0.1f + 3}; };
    auto sloped = navigated;
    const std::array<std::array<float, 3>, 4> corners{slope(-2000, -2000), slope(2000, -2000), slope(2000, 2000),
                                                       slope(-2000, 2000)};
    sloped.ground = {{corners[0], corners[1], corners[2]}, {corners[0], corners[2], corners[3]}};
    sloped.groundNavigation = {{0, 0}, {0, 3}};
    CityMesh slopedMesh;
    for (const auto& corner : corners)
        slopedMesh.positions.push_back({corner[0] - translation[0], corner[1] - translation[1], corner[2] - translation[2]});
    slopedMesh.buffers = {{"", {0, 1, 2, 0, 2, 3}}};
    CityNavigation slopedArrays;
    slopedArrays.buffers.resize(1);
    auto& slopedBuffer = slopedArrays.buffers[0];
    slopedBuffer.roadFlags.assign(2, 0);
    for (size_t lane = 0; lane < slopedBuffer.neighbors.size(); ++lane)
        slopedBuffer.neighbors[lane].assign(2, lane < 6 ? UINT16_MAX : 0);
    slopedBuffer.overlaps.resize(2);
    slopedBuffer.neighbors[2][0] = 3; // triangle 0/0 edge 2 (vertices 2-0) -> offset 3
    slopedBuffer.neighbors[5][0] = 0; //                                    -> buffer 0
    slopedBuffer.neighbors[0][1] = 0; // triangle 0/3 edge 0 (vertices 0-2) -> offset 0
    slopedBuffer.neighbors[3][1] = 0; //                                    -> buffer 0
    slopedArrays.cliffVertexKeys.assign(slopedMesh.positions.size() * 2, 0);
    sloped.bindHeightmap(slopedMesh, slopedArrays, translation);
    CityPlayback standing = playback;
    standing.vehicle->occupied = false; // teleportTo's stopDriving left the seat (CityPlayerCarHost)
    standing.playerPhysicAttributes.reset();
    // A pose no Init seeded (a vulkan-era placement) is not floored.
    standing.player = CityPlayerPose{{40, 300, 90}, 0};
    standing.updatePlayerFloor(sloped);
    require(standing.player->position[2] == 90 && !standing.playerPhysicInfo(),
            "The floor queried a PhysicInfo no Init seeded for the pose.");
    // The teleport: SetPosition at the marker (20 cm above the ground, 7 cm there), then Init.
    standing.setTeleportedPlayerPosition({40, 300, 27});
    standing.initTeleportedPlayerPhysics(sloped, 0, 3, {40, 300, 27});
    require(standing.player->position[2] == 27 && standing.player->physicInfoInit,
            "PhysicAttributes::Init moved the sloped pose.");
    // Seated (movementFlags 0x800, the playback's occupied car): Update takes the hidden-mesh branch.
    standing.vehicle->occupied = true;
    standing.updatePlayerFloor(sloped);
    require(standing.player->position[2] == 27, "The floor ran with the mesh hidden in the car.");
    standing.vehicle->occupied = false;
    // The next frame: x, y kept, Z = GetHeight(position, 0, false) = the ground under (40, 300).
    standing.updatePlayerFloor(sloped);
    const auto* floorInfo = standing.playerPhysicInfo();
    require(standing.player->position[0] == 40 && standing.player->position[1] == 300 &&
            standing.player->position[2] == 7.f && floorInfo->cached == standing.player->position &&
            floorInfo->triangle.indexOffset == 3 && standing.player->groundTriangle == size_t{1},
            "The standing player's floor is not the heightmap height under the teleport.");
    // A marker below the ground rises to it.
    standing.setTeleportedPlayerPosition({-600, 100, -90});
    standing.initTeleportedPlayerPhysics(sloped, 0, 3, {-600, 100, -90});
    standing.updatePlayerFloor(sloped);
    require(standing.player->position[2] == -57.f && standing.player->groundTriangle == size_t{1},
            "A teleport below the ground did not rise to the floor.");
    // Standing still keeps the floor; a walked pose (kept Init-seeded) crosses into the neighbour
    // triangle and the pose's ground index follows GetHeight's selection.
    const auto still = standing.player->position;
    standing.updatePlayerFloor(sloped);
    require(standing.player->position == still, "A standing player's floor moved.");
    standing.player->position = {500, -200, 0};
    standing.updatePlayerFloor(sloped);
    require(standing.player->position[2] == 53.f && standing.playerPhysicInfo()->cached == standing.player->position && standing.playerPhysicInfo()->triangle.indexOffset == 0 &&
            standing.player->groundTriangle == size_t{0},
            "GetHeight did not follow the walked pose into the neighbour triangle.");
    // The PhysicAttributes belongs to one heightmap: another terrain's floor is an error.
    threw = false;
    try {
        standing.updatePlayerFloor(navigated);
    } catch (const std::logic_error& error) {
        threw = std::string(error.what()).find("PlayerTest::Update 0x3053bc") != std::string::npos;
    }
    require(threw, "The floor on a terrain the player's PhysicAttributes is not bound to must throw.");

    // OG-340: the first PhysicAttributes on a heightmap context creates PhysicAttributes::s_world together
    // with the terrain, and Init's UpdateEdgesCollisions(0) next to a cliff puts the local cliff body in
    // that world (b2World::InRange, then CreateBody). The heightmap is one vertical triangle 0/0, its own
    // cliff face (buffer 0 is Material::cliff; every vertex keys it). When the PhysicAttributes ctor read
    // the world before the terrain accessor had created it (unspecified argument order; MSVC), the
    // controller held a NULL b2World and this Init crashed in b2World::InRange (cp20 / cp29 / cp31).
    const std::array<std::array<float, 3>, 3> face{{{100, 0, 0}, {0, 0, 0}, {100, 0, 100}}};
    auto cliffed = navigated;
    cliffed.ground = {face};
    cliffed.groundNavigation = {{0, 0}};
    CityMesh cliffMesh;
    for (const auto& corner : face)
        cliffMesh.positions.push_back({corner[0] - translation[0], corner[1] - translation[1], corner[2] - translation[2]});
    cliffMesh.buffers = {{"", {0, 1, 2}}};
    CityNavigation cliffArrays;
    cliffArrays.buffers.resize(1);
    auto& cliffBuffer = cliffArrays.buffers[0];
    cliffBuffer.roadFlags.assign(1, 0);
    for (size_t lane = 0; lane < cliffBuffer.neighbors.size(); ++lane)
        cliffBuffer.neighbors[lane].assign(1, lane < 6 ? UINT16_MAX : 0);
    cliffBuffer.overlaps.resize(1);
    cliffArrays.cliffVertexKeys = {0, 1, 1, 1, 2, 1};
    cliffArrays.cliffTriangles = {0, 0, 0};
    cliffed.bindHeightmap(cliffMesh, cliffArrays, translation);
    CityPlayback cliffPlayback = standing;
    cliffPlayback.playerPhysicAttributes.reset();
    cliffPlayback.setTeleportedPlayerPosition({50, 0, 0});
    cliffPlayback.initTeleportedPlayerPhysics(cliffed, 0, 0, {50, 0, 0});
    const auto* cliffController = cliffPlayback.playerPhysicAttributesController();
    require(cliffController && cliffController->bodies(0).size() == 1 && cliffController->bodies(0).front() &&
                cliffPlayback.player->groundTriangle == size_t{0},
            "PhysicAttributes::Init next to a cliff did not create its local cliff body in s_world.");
}

// OG-148: the production camera is the original CameraManager (retail_camera, CAMERA.md). These
// checks drive it through the production host (CityCameraWorld/CityCameraScene) and compare the
// node with the original formulas.
struct CameraFixture {
    CityOpening world;
    CityTerrain terrain = flatTerrain();
    CityPlayback playback;
    RetailRandom48 random; // OG-345: the application's lrand48 stream the camera borrows
    CityCameraWorld camera;
    CameraFixture()
    {
        camera.random = &random;
        CityActor player{};
        player.name = "Player";
        player.scale = {1, 1, 1};
        world.actors.push_back(std::move(player));
    }
    CityCameraScene scene() { return {world, terrain, playback}; }
    void update(double ms) { cityCameraUpdate(camera, scene(), ms); }
    const RetailCameraNode& node() const { return camera.manager.node; }
};

bool near3(const std::array<float, 3>& a, const std::array<float, 3>& b, float tolerance = 0.01f)
{
    return std::abs(a[0] - b[0]) <= tolerance && std::abs(a[1] - b[1]) <= tolerance && std::abs(a[2] - b[2]) <= tolerance;
}

std::array<float, 3> projectRows(const CityCameraMatrix& matrix, const std::array<float, 3>& point)
{
    std::array<float, 3> out{};
    for (size_t row : {0u, 1u, 3u})
        out[row == 3 ? 2 : row] = matrix[row][0] * point[0] + matrix[row][1] * point[1] +
                                  matrix[row][2] * point[2] + matrix[row][3];
    return out;
}

void verifyProductionCameraManager()
{
    // World load: far 9000, enterMode(0, player, 0, 0) and touch input outside a cinematic.
    CameraFixture f;
    f.playback.player = CityPlayerPose{{200, 50, 0}, 90};
    cityCameraLoad(f.camera, f.scene(), false);
    require(f.node().farValue == 9000.f && f.camera.manager.touchScreenInputs && f.camera.manager.mode == 0,
            "World load did not set far 9000, follow mode and touch input.");
    f.update(16);
    // FollowCamera::init: 450 behind GetFront (yaw 90: front (1,0,0)), eye Z = player Z + 150,
    // look-at the physics ground + 180; the Character camera offset points from the player to the eye.
    require(near3(f.node().position, {-250, 50, 150}) && near3(f.node().target, {200, 50, 180}),
            "FollowCamera::init did not place the eye 450 behind the player front.");
    require(near3(f.playback.playerCameraOffset, {-1, 0, 0}, 0.0001f),
            "FollowCamera::init did not write the Character camera offset.");
    // Walking: the eye translates with the player along the camera offset and keeps its height
    // above the ground; it does not rotate with the player's heading.
    f.playback.player->position = {260, 80, 20};
    f.playback.player->yaw = 0;
    f.update(16);
    require(near3(f.node().position, {-190, 80, 170}) && near3(f.node().target, {260, 80, 200}),
            "Follow camera did not translate along the Character camera offset.");
    // A moving player's basis is player - CameraManager::getPosition(): forward (1,0,0) here.
    const auto forward = cityCameraMoveForward(f.camera, f.scene());
    require(std::abs(forward[1]) < 0.001f && forward[0] > 0, "Movement basis does not come from the camera position.");

    // Drag: updateAngles doubles dx on foot; the rate is radians per second through fromAngleAxis.
    // dx 8 -> 2 * 8 = 16 -> ((16 / 480) * 100) * 600 / 1000 = 2 rad/s; 100 ms -> 0.2 rad yaw.
    const auto before = f.node().position;
    const auto pivot = f.playback.player->position;
    cityCameraTouch(f.camera, {8, 0}, 1000, false, false);
    f.update(100);
    const auto angleBefore = std::atan2(before[1] - pivot[1], before[0] - pivot[0]);
    const auto& eye = f.node().position;
    const auto angleAfter = std::atan2(eye[1] - pivot[1], eye[0] - pivot[0]);
    // fromAngleAxis(+0.2, +Z) through quaternion * vector turns the eye clockwise seen from +Z.
    const auto yawStep = std::remainder(angleAfter - angleBefore, 6.2831853f);
    require(std::abs(yawStep + 0.2f) < 0.002f,
            "Camera drag did not apply the original radians-per-second yaw rate.");
    require(std::abs(f.playback.playerCameraOffset[1]) > 0.1f, "Camera drag did not rewrite the camera offset.");
    // Release: more than 499 ms after the first touch (or more than 9 summed pixels) is a drag.
    require(cityCameraRelease(f.camera, f.scene(), 1600, false, false, 0) == RetailCameraReleaseAction::drag,
            "A long press was not classified as a drag release.");
    const auto heldEye = f.node().position;
    f.update(100);  // release frame: elapsed 0, no rotation
    require(near3(f.node().position, heldEye, 0.05f), "The release frame rotated the camera.");

    // Tap / double tap: unsigned now - last <= 499 ms.
    cityCameraTouch(f.camera, {}, 3000, false, false);
    require(cityCameraRelease(f.camera, f.scene(), 3000, false, false, 0) == RetailCameraReleaseAction::tap,
            "A short press was not a tap.");
    cityCameraTouch(f.camera, {}, 3500, false, false);
    require(cityCameraRelease(f.camera, f.scene(), 3500, false, false, 0) == RetailCameraReleaseAction::tap,
            "A 500 ms gap counted as a double tap.");
    cityCameraTouch(f.camera, {}, 3999, false, false);
    f.playback.locoLockTarget = "nobody";
    require(cityCameraRelease(f.camera, f.scene(), 3999, false, false, 0) == RetailCameraReleaseAction::doubleTap &&
                !f.playback.locoLockTarget && f.camera.manager.mode == 0,
            "An on-foot double tap did not clear the player target (PlayerTest::_SetTarget(0, true)).");
    require(f.camera.manager.positionTransition.duration == 0.3f,
            "An on-foot double tap with flags240 & 0xfe clear did not re-enter follow over 0.3 s.");
    f.update(400);
    f.update(16);

    // CamSet (0 ms) holds the SceneCamera pose; CamDefault blends back to a fresh FollowCamera::init.
    const CityCamera shot{{100, 700, 400}, {100, 0, 100}, 2000, 60, 1};
    cityCameraSceneShot(f.camera, f.scene(), shot, 0);
    require(!f.camera.manager.touchScreenInputs, "CamSet did not disable touch input.");
    f.update(16);
    require(near3(f.node().position, shot.eye, 0.001f) && near3(f.node().target, shot.target, 0.001f),
            "A 0 ms CamSet did not write the SceneCamera pose in one frame.");
    const auto heldShot = f.node().position;
    cityCameraTouch(f.camera, {50, 0}, 5000, false, false);
    f.update(100);
    require(f.node().position == heldShot, "Scene mode accepted a camera drag.");
    cityCameraDefault(f.camera, f.scene(), 400);
    require(f.camera.manager.touchScreenInputs && f.camera.manager.mode == 0, "CamDefault did not return to follow.");
    const auto followEye = f.camera.manager.follow.position;
    f.update(200);
    for (size_t axis = 0; axis < 3; ++axis)
        require(std::abs(f.node().position[axis] - (shot.eye[axis] + (followEye[axis] - shot.eye[axis]) * 0.5f)) < 0.01f,
                "CamDefault did not interpolate linearly towards the frozen FollowCamera::init pose.");
    f.update(200);
    require(near3(f.node().position, followEye), "CamDefault did not finish at the FollowCamera::init pose.");
    f.update(16);  // enter(), then follow updates resume

    // Pitch limits: the angle from +Z must stay inside [45, 80] degrees.
    for (int i = 0; i < 40; ++i) {
        cityCameraTouch(f.camera, {0, 3}, 6000 + i, false, false);
        f.update(100);
    }
    const auto& high = f.node().position;
    const auto& look = f.playback.player->position;
    const auto toEye = std::array<float, 3>{high[0] - look[0], high[1] - look[1], high[2] - look[2]};
    const auto polar = std::acos(toEye[2] / std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2])) *
                       57.29578f;
    require(polar >= 44.5f && polar < 60.f, "Vertical drag did not stop at the original 45 degree pitch limit.");

    // CamDefault with the player in a car: enterMode(2, car, 0.1).
    CameraFixture car;
    car.world.vehicleActor = 1;
    CityActor lincoln{};
    lincoln.scale = {1, 1, 1};
    lincoln.vehicleCamera = CityVehicleCamera{820, 290, 250, 0, 600};
    car.world.actors.push_back(std::move(lincoln));
    car.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    car.playback.vehicle = CityVehiclePose{{100, 200, 10}, 0};
    car.playback.vehicle->occupied = true;
    cityCameraLoad(car.camera, car.scene(), false);
    cityCameraDefault(car.camera, car.scene(), 750);
    require(car.camera.manager.mode == 2 && car.camera.manager.positionTransition.duration == 0.1f,
            "CamDefault in a car did not enter the vehicle camera over 0.1 s.");
    car.update(100);
    car.update(16);
    require(car.camera.vehicleCameraEnters == 1, "Vehicle::onCameraEnter did not run once after the transition.");
    // Double tap in a car: stationary (getVelDirec 0) recentres over 0.3 s; moving does nothing.
    car.playback.vehicle->speed = 10;
    cityCameraDoubleTap(car.camera, car.scene(), 0);
    require(car.camera.manager.positionTransition.progress >= 1.f, "Double tap reset a moving vehicle camera.");
    car.playback.vehicle->speed = 0;
    cityCameraDoubleTap(car.camera, car.scene(), 0);
    require(car.camera.manager.mode == 2 && car.camera.manager.positionTransition.duration == 0.3f &&
                car.camera.manager.positionTransition.end == std::array<float, 3>{100, 1020, 300},
            "Stationary double tap did not re-enter the vehicle camera behind the car over 0.3 s.");
}

void verifyExplosionCameraShake()
{
    CameraFixture f;
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(f.camera, f.scene(), false);
    f.update(16);
    f.update(16);
    const auto eye = f.node().position, target = f.node().target;
    // A transition suspends the shake: the timer does not advance and lrand48 is not drawn.
    f.playback.cameraShakeTimer = 1000;
    cityCameraEnterMode(f.camera, f.scene(), 0, CityCameraWorld::player, 0.5f, 0);
    f.update(100);
    require(f.playback.cameraShakeTimer == 1000, "A camera transition advanced the explosion shake.");
    f.update(500);
    RetailRandom48 expected;
    f.update(16);  // enter(), then the first shaken frame (1000 - 16)
    for (int i = 0; i < 3; ++i) expected.lrand48();
    // t += elapsed * -1000; amount (100 * t / 1000) * ((lrand48 % 100) / 100) per axis, X, Y, Z.
    f.update(500);
    require(f.playback.cameraShakeTimer == 484, "Explosion shake lost its original decay.");
    const float amount = 100.f * 484.f / 1000.f;
    std::array<float, 3> offset{};
    for (auto& axis : offset) axis = amount * (static_cast<float>(expected.lrand48() % 100) / 100.f);
    for (size_t axis = 0; axis < 3; ++axis)
        require(std::abs(f.node().position[axis] - (eye[axis] + offset[axis])) < 0.001f &&
                    std::abs(f.node().target[axis] - (target[axis] + offset[axis])) < 0.001f,
                "Explosion shake did not add the same lrand48 offset to the eye and target.");
    f.update(600);
    require(f.playback.cameraShakeTimer == 0 && near3(f.node().position, eye, 0.001f), "Explosion shake did not expire.");
}

// OG-345: the original draws every lrand48 call from libc's one process-wide stream, seeded once by
// Application::Init 0x2d56ea from the device clock. Two subsystems borrowing the application stream (the
// camera shake, CameraManager::update 0x33283c..0x332848, and GameObjectManager::spawnNPC 0x3162dc / 0x3162ce
// / 0x316238) must see consecutive values of that one stream in their call order.
void verifySharedRandom48Stream()
{
    CameraFixture f;
    RetailSimulatedClock clock;
    clock.advance(0x2271);
    require(retailApplicationSeedRandom48(f.random, clock) == 0x2271 &&
                f.random.state() == ((std::uint64_t{0x2271} << 16) | 0x330eu),
            "Application::Init did not srand48 the device clock's getRealTime.");
    RetailRandom48 expected;
    expected.srand48(0x2271);
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(f.camera, f.scene(), false);
    f.update(16);
    f.update(16);
    const auto eye = f.node().position, target = f.node().target;
    require(f.random.state() == expected.state(), "The camera drew lrand48 without a shake.");
    f.playback.cameraShakeTimer = 1000;
    cityCameraEnterMode(f.camera, f.scene(), 0, CityCameraWorld::player, 0.5f, 0);
    f.update(100);
    f.update(500);
    f.update(16); // the first shaken frame: draws 1..3 (X, Y, Z)
    for (int i = 0; i < 3; ++i) expected.lrand48();
    require(f.random.state() == expected.state(), "The camera shake did not draw three values of the shared stream.");
    // spawnNPC(-1, -1, -1): variant (draw 4), chance (draw 5), roll (draw 6) on the same stream.
    RetailRandom48 twin;
    twin.srand48(0x2271);
    for (int i = 0; i < 3; ++i) twin.lrand48();
    const auto metatype = retailGameObjectManagerSpawnNpcMetatype(f.random, -1, -1, -1);
    require(metatype == retailGameObjectManagerSpawnNpcMetatype(twin, -1, -1, -1),
            "spawnNPC did not roll draws 4..6 of the shared stream.");
    for (int i = 0; i < 3; ++i) expected.lrand48();
    require(f.random.state() == expected.state(), "spawnNPC did not draw three values after the camera shake.");
    // The next shaken frame continues with draws 7..9.
    f.update(500);
    require(f.playback.cameraShakeTimer == 484, "Explosion shake lost its original decay.");
    const float amount = 100.f * 484.f / 1000.f;
    for (size_t axis = 0; axis < 3; ++axis) {
        const float offset = amount * (static_cast<float>(expected.lrand48() % 100) / 100.f);
        require(std::abs(f.node().position[axis] - (eye[axis] + offset)) < 0.001f &&
                    std::abs(f.node().target[axis] - (target[axis] + offset)) < 0.001f,
                "The second shaken frame did not draw the shared stream after spawnNPC.");
    }
    require(f.random.state() == expected.state(), "The shared stream was not left after draw 9.");
    // An unbound camera stream throws instead of drawing a private one.
    CameraFixture unbound;
    unbound.camera.random = nullptr;
    unbound.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(unbound.camera, unbound.scene(), false);
    unbound.update(16);
    unbound.update(16);
    unbound.playback.cameraShakeTimer = 1000;
    cityCameraEnterMode(unbound.camera, unbound.scene(), 0, CityCameraWorld::player, 0.5f, 0);
    bool threw = false;
    try {
        unbound.update(100);
        unbound.update(500);
        unbound.update(16);
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "A shaken frame without the application's lrand48 stream did not throw.");
}

void verifyVehicleCamera()
{
    CameraFixture f;
    f.world.vehicleActor = 1;
    CityActor car{};
    car.scale = {1, 1, 1};
    car.vehicleCamera = CityVehicleCamera{820, 290, 250, 0, 600};  // side 820, min 600
    f.world.actors.push_back(std::move(car));
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    f.playback.vehicle = CityVehiclePose{{0, 0, 0}, 0};
    f.playback.vehicle->occupied = true;
    cityCameraLoad(f.camera, f.scene(), false);
    cityCameraEnterMode(f.camera, f.scene(), 2, CityCameraWorld::vehicle, 0, 0);
    f.update(16);
    // VehicleCamera::init: eye = position - GetFront * side, Z + positionHeight; look-at
    // position + GetFront * lookAhead, Z + lookHeight. Yaw 0: GetFront (0,-1,0).
    require(f.node().position == std::array<float, 3>{0, 820, 290} && f.node().target == std::array<float, 3>{0, 0, 250},
            "VehicleCamera::init did not place the eye behind the car.");
    f.update(16);
    auto& vehicle = f.camera.manager.vehicle;
    require(vehicle.distance == 820, "Vehicle camera distance did not start at the side distance.");
    // Behind the car (facing . +0x50 < -0.9, exactly -1 excluded): + side * (dSpeed / 1000) *
    // elapsed, clamped to side. The car turned 10 degrees under the trailing eye.
    f.playback.vehicle->yaw = 10;
    f.playback.vehicle->speed = 1000;  // GetSpeed 36 km/h
    f.update(100);
    require(vehicle.distance == 820, "Accelerating behind the car exceeded the side distance.");
    f.playback.vehicle->speed = 0;
    f.update(100);
    require(std::abs(vehicle.distance - (820 + 820 * (-36.f / 1000) * 0.1f)) < 0.01f,
            "Braking behind the car did not shorten the vehicle camera distance.");
    for (int i = 0; i < 40; ++i) {
        f.playback.vehicle->speed = i % 2 ? 0.f : 8000.f;
        f.update(100);
    }
    require(vehicle.distance >= 600 && vehicle.distance <= 820, "Vehicle camera distance left [min, side].");
    // The eye trails the car: it keeps its direction from the car while the car moves forward.
    f.playback.vehicle->speed = 1000;
    f.playback.vehicle->position = {0, -100, 0};
    f.update(16);
    require(std::abs(f.node().position[0]) < 0.01f && f.node().position[1] > 0, "Vehicle camera stopped trailing the car.");
    // The car turns: the eye keeps trailing behind it (orbit only applies beyond |dot| 0.5).
    f.playback.vehicle->yaw = 40;
    f.update(16);
    const auto eye = f.node().position;
    require(std::hypot(eye[0], eye[1] + 100) > 590 && std::hypot(eye[0], eye[1] + 100) < 830 && eye[2] == 290,
            "Vehicle camera lost its distance or height while the car turned.");
    // goToSide (PlayerTest leaving the car): 0.3 s to the side, distance side.
    cityCameraGoToSide(f.camera, f.scene(), true);
    require(f.camera.manager.positionTransition.duration == 0.3f, "goToSide did not start its 0.3 s transition.");
}

void verifyFollowCameraGoBehind()
{
    // OG-174: PlayerTest::initDriving 0x301911 calls CameraManager::goBehind 0x332201 with +368,
    // the car the player walks to. cityCameraGoBehind binds it to the production player car:
    // FollowCamera::goBehind 0x3339bd puts the eye 450 behind the player, away from the car,
    // Z + 150, looks at the player Z + 180, and the manager blends both in 0.3 s.
    CameraFixture f;
    f.world.vehicleActor = 1;
    CityActor car{};
    car.scale = {1, 1, 1};
    f.world.actors.push_back(std::move(car));
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    f.playback.vehicle = CityVehiclePose{{300, 400, 0}, 0};
    cityCameraLoad(f.camera, f.scene(), false);
    f.update(16);
    const auto before = f.camera.manager.follow.position;
    cityCameraGoBehind(f.camera, f.scene(), CityCameraWorld::vehicle);
    const auto& manager = f.camera.manager;
    require(near3(manager.follow.position, {-270, -360, 150}) && near3(manager.follow.lookAt, {0, 0, 180}),
            "FollowCamera::goBehind did not move the eye behind the player, away from the car.");
    require(manager.positionTransition.duration == 0.3f && near3(manager.positionTransition.start, before) &&
                near3(manager.positionTransition.end, {-270, -360, 150}) && manager.targetTransition.duration == 0.3f,
            "CameraManager::goBehind did not start its 0.3 s transitions.");
    // A null object returns before reading the owner (FollowCamera::goBehind's first test).
    CameraFixture none;
    none.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(none.camera, none.scene(), false);
    const auto unchanged = none.camera.manager.follow.position;
    cityCameraGoBehind(none.camera, none.scene(), retailCameraNull);
    require(near3(none.camera.manager.follow.position, unchanged) && none.camera.manager.positionTransition.duration == 0.3f,
            "goBehind(null) changed the follow camera.");
}

void verifyGameplayMovementAxes()
{
    // OG-148: PlayerTest::move's basis is player - CameraManager::getPosition(). With the follow
    // camera freshly init'd 450 behind GetFront, that direction is the player's front, the same
    // heading the pre-OG-148 followCameraYaw used, so the four headings and four input directions
    // keep their expected screen axes.
    for (const float yaw : {0.f, 90.f, 180.f, 270.f}) {
        for (const auto input : {std::array{1.f, 0.f}, std::array{-1.f, 0.f},
                                 std::array{0.f, 1.f}, std::array{0.f, -1.f}}) {
            CameraFixture f;
            f.world.walkSpeed = 140;
            f.world.runSpeed = 420;
            f.playback.player = CityPlayerPose{{0, 0, 0}, yaw};
            cityCameraLoad(f.camera, f.scene(), false);
            f.update(16);
            f.update(16);
            const auto camera = cityCameraMatrix(f.node(), 1.5f);
            f.playback.walk(f.world, f.terrain, input, 50, cityCameraMoveForward(f.camera, f.scene()));
            const auto& displacement = f.playback.player->position;
            require(std::abs(std::hypot(displacement[0], displacement[1]) - 21.f) < 0.001f,
                    "Interactive movement uses cinematic walking speed instead of authored running speed.");
            const auto projectDirection = [&](size_t row) {
                return camera[row][0] * displacement[0] + camera[row][1] * displacement[1];
            };
            require(input[0] == 0 || projectDirection(0) * input[0] > 0,
                    "Gameplay left/right input moves opposite the rendered camera right axis.");
            require(input[1] == 0 || projectDirection(3) * input[1] > 0,
                    "Gameplay forward/backward input moves opposite the rendered camera forward axis.");
        }
    }
    // After a drag the basis follows the camera, not the player heading.
    CameraFixture f;
    f.world.runSpeed = 420;
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(f.camera, f.scene(), false);
    f.update(16);
    f.update(16);
    for (int i = 0; i < 8; ++i) {
        cityCameraTouch(f.camera, {40, 0}, 100 + i, false, false);
        f.update(100);
    }
    const auto camera = cityCameraMatrix(f.node(), 1.5f);
    f.playback.walk(f.world, f.terrain, {1, 0}, 50, cityCameraMoveForward(f.camera, f.scene()));
    const auto& moved = f.playback.player->position;
    require(camera[0][0] * moved[0] + camera[0][1] * moved[1] > 0 &&
                std::abs(camera[3][0] * moved[0] + camera[3][1] * moved[1]) < 1.f,
            "After a camera drag, right input did not follow the rendered camera right axis.");
}

void verifyVehicleCameraAfterOpening(const CityActor& retailCar)
{
    CityOpening world;
    world.durationMs = 1000;
    world.followCameraMs = 0;
    world.checkpoint.emplace();
    world.vehicleActor = 0;
    const CityCamera shot{{0, 450, 150}, {0, 0, 0}, 2000, 60, 1};
    world.cameras.push_back({shot, shot, 0, 0});
    // OG-425: the retail opening car (its Vehicle needs the Structs::Car record) with the fixture's chase camera.
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.vehicleCamera = CityVehicleCamera{450, 200, 0, 0, 450};
    car.doorClips = {}; // no entry animation: the player is seated at the first frame
    world.actors.push_back(car);
    CityActor actor{};
    actor.name = "Player";
    actor.scale = {1, 1, 1};
    world.actors.push_back(actor);
    const auto terrain = cityVehicleFlatTerrain();
    CityPlayback playback;
    RetailRandom48 random48;
    playback.random48 = &random48;
    CityCameraWorld camera;
    const CityCameraScene scene{world, terrain, playback};
    playback.elapsedMs = world.durationMs;
    playback.player = CityPlayerPose{{100, 0, 0}, 0};
    playback.timeAfterCheckpointMs = 0;
    cityCameraLoad(camera, scene, false);
    CityCameraTimeline timeline;
    timeline.advance(camera, scene, &world.cameras, world.cameras, world.followCameraMs, 0, playback.elapsedMs);
    require(camera.manager.mode == 0, "The opening CamDefault did not reach the follow camera.");
    cityCameraUpdate(camera, scene, 16);
    playback.drive(world, terrain, {}, 0, true);
    require(playback.vehicle && playback.vehicle->occupied, "Gameplay camera fixture did not enter its vehicle.");
    // CControlManager::enterCar (PlayerTest +372 entered): enterMode(2, vehicle, 0.1, 0).
    cityCameraEnterMode(camera, scene, 2, CityCameraWorld::vehicle, 0.1f, 0);
    cityCameraUpdate(camera, scene, 50);
    const auto entryEye = camera.manager.node.position;
    for (int i = 0; i < 10; ++i) {
        playback.advance(world, 50, false);
        playback.drive(world, terrain, {0, 1}, 50, false);
        cityCameraUpdate(camera, scene, 50);
    }
    require(camera.manager.positionTransition.progress >= 1.f && camera.vehicleCameraEnters == 1,
            "Vehicle entry camera transition stays active after the opening timeline ends.");
    require(camera.manager.node.position != entryEye, "Vehicle camera eye remains at the entry position after driving.");
    const auto matrix = cityCameraMatrix(camera.manager.node, 1.5f);
    const auto& position = playback.vehicle->position;
    const auto projected = projectRows(matrix, {position[0], position[1], position[2]});
    require(std::abs(projected[0]) < 0.01f && std::abs(projected[1]) < 0.01f && projected[2] > 0,
            "Gameplay camera projection does not track the occupied vehicle position.");
    playback.vehicle->speed = 0;
    playback.drive(world, terrain, {}, 0, true);
    require(!playback.vehicle->occupied, "Gameplay camera fixture did not leave its vehicle.");
    // PlayerTest case 6 goToSide (0.3 s), then CControlManager::exitCar enterMode(0, player, 0.3, 0).
    cityCameraGoToSide(camera, scene, true);
    cityCameraEnterMode(camera, scene, 0, CityCameraWorld::player, 0.3f, 0);
    require(camera.manager.positionTransition.duration == 0.3f, "Exit did not start the original 0.3 s handoff.");
    for (int i = 0; i < 7; ++i) cityCameraUpdate(camera, scene, 50);
    require(camera.manager.positionTransition.progress >= 1.f && camera.manager.mode == 0,
            "Vehicle exit camera transition stays active.");
}

void verifyStayBetween()
{
    RetailMissionConditions conditions;
    TestSpyGauge hud;
    conditions.bindSpyGauge(&hud);
    const CityMissionConditionCommand command{25, 0, CityMissionConditionType::stayBetween, "Loco_00", 2000, -1, 200};
    const auto lookup = [](std::string_view name) -> std::optional<RetailMissionTargetState> {
        if (name == "Loco_00") return RetailMissionTargetState{{0, 0, 0}};
        return std::nullopt;
    };
    require(conditions.add(command) && hud.gauge.isVisible(), "Could not register StayBetween.");
    // OG-264: the gauge value reaches Gauge::setPercentage: fillRight = (int)(100 - 100 * p).
    const auto fillRight = [&](std::array<float, 3> player) {
        return conditions.update(0, false, player, lookup).failureCause ? -2 : hud.gauge.fillRight;
    };
    require(fillRight({0, 0, 200}) == 100 && fillRight({1100, 0, 0}) == 50 && fillRight({0, 2000, 0}) == 0,
            "StayBetween lost its inclusive 3D range or normalized gauge.");
    require(conditions.update(0, false, {0, 2001, 0}, lookup).failureCause == -1 && !hud.gauge.isVisible(),
            "StayBetween did not fail immediately outside the maximum.");
    conditions.add(command);
    require(conditions.update(0, false, {0, 0, 199}, lookup).failureCause == -1,
            "StayBetween did not fail immediately inside the minimum.");
    conditions.add(command);
    conditions.targetRemoved("Another actor");
    require(fillRight({0, 0, 200}) == 100, "StayBetween reacted to an unrelated actor-removal event.");
    conditions.targetRemoved("Loco_00");
    require(conditions.update(0, false, {0, 0, 200}, lookup).failureCause == -1,
            "StayBetween did not latch its target-removal event.");
}

void verifyStayWithin()
{
    RetailStayWithin condition(375, 12367);
    const std::array<float, 3> target{10, 20, 30};
    require(condition.evaluate({325, 20, 30}, target, 1000) && !condition.warningText() &&
            condition.remainingMs() == 10000, "StayWithin lost the retail rounded distance threshold.");
    require(condition.evaluate({10, 20, 347}, target, 9000) && condition.warningText() == 12367 &&
            condition.remainingMs() == 1000, "StayWithin did not count vertical distance or show its warning.");
    require(condition.evaluate(target, target, 2000) && !condition.warningText() &&
            condition.remainingMs() == 10000, "StayWithin did not reset when the player returned.");
    require(!condition.evaluate({10, 20, 347}, target, 10000) && condition.remainingMs() == 0,
            "StayWithin did not fail at zero.");
}

void verifyMissionConditions()
{
    RetailBeQuick timer(1500);
    auto state = timer.evaluate(700, false);
    require(state.passes && state.timerMs == 1500, "Mission timer did not report the value before the update.");
    state = timer.evaluate(12000, true);
    require(state.passes && !state.timerMs, "Mission timer did not pause and hide during a cinematic.");
    state = timer.evaluate(800, false);
    require(state.passes && state.timerMs == 800 && !timer.evaluate(0, false).passes,
            "Mission timer failed at the wrong update.");

    RetailPhotographQuickly photograph(300);
    require(photograph.evaluate(300, false).timerMs == 300, "Photo timer was not displayed.");
    state = photograph.evaluate(0, true);
    require(state.passes && !state.timerMs && state.clearPhotoTargets,
            "Photo condition did not accept a photograph before checking expiry.");
    state = photograph.evaluate(5000, false);
    require(state.passes && !state.timerMs && !state.clearPhotoTargets,
            "Photo condition did not latch success.");
    RetailPhotographQuickly missed(0);
    require(!missed.evaluate(0, false).passes, "Photo condition did not fail without a photograph.");

    using Target = RetailProtectionTarget;
    require(retailProtectionPasses(Target::character, false, false) &&
            !retailProtectionPasses(Target::character, true, false), "NPC protection used the wrong death rule.");
    require(retailProtectionPasses(Target::vehicle, true, false) &&
            !retailProtectionPasses(Target::vehicle, true, true), "Vehicle protection used the wrong explosion rule.");
    require(formatRetailMissionTimer(62199) == "01:02:1" && formatRetailMissionTimer(0) == "00:00:0",
            "Mission timer lost its retail format.");
}

void verifyMissionConditionOrder()
{
    RetailMissionConditions conditions;
    TestSpyGauge hud;
    conditions.bindSpyGauge(&hud);
    require(conditions.add(RetailProtectionTarget::vehicle, "car", 81), "Could not register vehicle protection.");
    require(conditions.add(RetailProtectionTarget::character, "contact", 82), "Could not register NPC protection.");
    require(conditions.add(RetailPhotographQuickly(500), "camera"), "Could not register photo condition.");
    std::vector<std::string> queried;
    const auto findTarget = [&](std::string_view name) -> std::optional<RetailMissionTargetState> {
        queried.emplace_back(name);
        return RetailMissionTargetState{{}, true, name == "car", false};
    };
    const auto failed = conditions.update(16, false, {}, findTarget);
    require(failed.failureCause == 81 && queried == std::vector<std::string>{"car"},
            "Mission conditions did not stop at the first failure.");
    const auto cleared = conditions.update(16, false, {}, findTarget);
    require(!cleared.failureCause && queried.size() == 1, "Mission failure did not clear active conditions.");

    for (size_t i = 0; i < 8; ++i)
        require(conditions.add(RetailBeQuick(1000)), "Mission rejected a condition below capacity.");
    require(!conditions.add(RetailBeQuick(1000)), "Mission accepted more than eight conditions.");
    conditions.clear();
    require(conditions.add(RetailStayWithin(300, 12367), "marker"), "Could not register StayWithin.");
    const auto warning = conditions.update(1000, false, {600, 0, 0}, findTarget);
    require(!warning.failureCause && warning.timerMs == 9000 && warning.warningText == 12367 &&
            queried.back() == "marker", "Mission did not return the StayWithin timer and warning.");
    const auto timedOut = conditions.update(9000, false, {600, 0, 0}, findTarget);
    require(timedOut.failureCause == -1 && !timedOut.timerMs && !timedOut.warningText,
            "Mission timeout did not return the default failure cause and clear its HUD values.");
}
}

static void checkSpawnRules()
{
    const CitySpawnGroup car{3, {7, 9, 38}}, civilian{5, {7, 9, 48}};
    const CitySpawnGroup parked{11, {7, 9}}, prisoner{16, {7, 9}};
    CitySpawnPool pool({{1, car}, {2, civilian}, {3, parked}, {4, prisoner}});
    require(pool.capacity() == 11 && !pool.acquire(255), "Retail spawn pool allocated an unexpected metatype.");
    const auto firstCop = pool.acquire(38);
    const auto secondCop = pool.acquire(38);
    const auto thirdCop = pool.acquire(38);
    require(firstCop && secondCop && thirdCop && !pool.acquire(38) && pool.spawnedCops() == 3,
            "Retail police pool must contain three instances per present police metatype.");
    require(pool.release(*secondCop) && !pool.release(*secondCop) && pool.spawnedCops() == 2 &&
            pool.acquire(38) == secondCop && pool.spawnedCops() == 3,
            "Releasing a police instance did not return its slot and update the global count.");
    const auto alternate = pool.acquire(161);
    require(alternate && pool.spawnedCops() == 4 &&
            pool.release(*alternate) && pool.release(*firstCop) &&
            pool.release(*secondCop) && pool.release(*thirdCop) && pool.spawnedCops() == 0,
            "Retail pool lost the reserved alternate officer or active police count.");
    CitySpawnTimer timer(car, 0);
    std::vector<int> calls;
    unsigned draw = 0;
    const auto random = [&]() {
        calls.push_back(-1);
        return draw++;
    };
    const auto spawn = [&](size_t, uint8_t metatype) { calls.push_back(metatype); };
    timer.advance(500, car, true, pool, 0, false, random, spawn);
    require(timer.remainingMs() == 0 && calls.empty(), "Spawn ran on the frame the timer expired.");
    timer.advance(16, car, true, pool, 0, false, random, spawn);
    require(calls == std::vector<int>{-1, 7, -1} && timer.remainingMs() == 2001,
            "Spawn attempt and respawn delay used the wrong random order.");
    calls.clear();
    timer.advance(3000, car, false, pool, 0, false, random, spawn);
    timer.advance(16, car, false, pool, 0, false, random, spawn);
    require(calls == std::vector<int>{-1} && timer.remainingMs() == 502,
            "Blocked spawn did not use the retry delay.");
    require(!pool.acquire(7), "Duplicate authored candidates created extra civilian slots.");
    CitySpawnTimer policeTimer(car, 0);
    const auto oddDraw = [] { return 1u; };
    calls.clear();
    policeTimer.advance(500, car, true, pool, 1, false, oddDraw, spawn);
    policeTimer.advance(16, car, true, pool, 1, false, oddDraw, spawn);
    require(calls == std::vector<int>{38} && pool.spawnedCops() == 1,
            "Spawn timer did not reserve the substituted police vehicle.");
    calls.clear();
    const auto evenDraw = [] { return 2u; };
    policeTimer.advance(3000, car, true, pool, 1, false, evenDraw, spawn);
    policeTimer.advance(16, car, true, pool, 1, false, evenDraw, spawn);
    require(calls.empty() && policeTimer.remainingMs() == 2002 && pool.spawnedCops() == 1,
            "A police spawn above the global cap changed the pool or respawn delay.");

    require(car.chooseForSpawn(1, 0, 1, false) == 38 &&
            civilian.chooseForSpawn(1, 0, 1, false) == 48 &&
            civilian.chooseForSpawn(1, 0, 1, true) == 161 &&
            parked.chooseForSpawn(1, 0, 1, false) == 9 &&
            prisoner.chooseForSpawn(1, 0, 1, false) == 9,
            "Wanted-level spawn substitution failed.");
    require(!car.chooseForSpawn(2, 1, 1, false) && !civilian.chooseForSpawn(2, 0, 0, true) &&
            car.chooseForSpawn(0, 0, 1, false) == 7,
            "Police cap or even-draw spawn selection changed.");
    require(car.spawnDelayMs(false, 500) == 500 && parked.spawnDelayMs(true, 1999) == 3999 &&
            civilian.spawnDelayMs(false, 999) == 1999 && prisoner.spawnDelayMs(true, 3000) == 5000,
            "Retail spawn delay bounds or modulo changed.");

    const std::array<float, 3> eye{10, 20, 30}, target{13, 24, 30};
    const auto moving = car.spawnCenters(eye, target, 55, 100.f);
    const auto walking = car.spawnCenters(eye, target, 55, 99.f);
    const auto parkedCenters = parked.spawnCenters(eye, target, 55, 100.f);
    const auto civilianCenters = civilian.spawnCenters(eye, target, 55, 100.f);
    require(std::abs(moving[0][0] - 2433.4f) < 0.01f && std::abs(moving[1][1] - 3940.f) < 0.01f &&
            std::abs(walking[0][0] - 1833.4f) < 0.01f && moving[0][2] == 55 && moving[1][2] == 55,
            "Retail moving-car spawn centers or speed threshold changed.");
    require(parkedCenters[0][0] == 1510.f && parkedCenters[1][1] == 3220.f &&
            civilianCenters[0][0] == 610.f && civilianCenters[1][1] == 1380.f &&
            civilian.spawnCenters(eye, eye, 55, std::nullopt)[0] == std::array<float, 3>{10, 20, 55},
            "Retail parked-car or civilian spawn centers changed.");

    CitySpawnPoint point{};
    CitySpawnContext context{{2500, 0, 0}, {3200, 0, 0}, {2, 2, 1, 0}};
    require(parked.canSpawn(point, context) && !car.canSpawn(point, context),
            "Spawn radius boundaries or moving vehicle gate changed.");
    context.traffic = CitySpawnTraffic{0, {0, -3000, 0}, {0, -1, 0}, 0};
    require(car.canSpawn(point, context), "Eligible moving vehicle was rejected.");
    context.traffic->actorSpeed = 30;
    require(!car.canSpawn(point, context), "A spawn separating from the faster actor was accepted.");
    context.traffic->roadFlags = 0x80;
    require(car.canSpawn(point, context), "The road speed bits did not affect the traffic check.");
    point.rotation[2] = 180;
    require(!car.canSpawn(point, context), "The spawn point's heading was ignored.");
    point.rotation[2] = 0;
    context.activeCounts[2] = 2;
    require(!parked.canSpawn(point, context) && !car.canSpawn(point, context),
            "Spawn class and global population caps were not enforced.");
    context.activeCounts[2] = 1;
    context.nearbyObjects = {
        CitySpawnNeighbor{{1, 0, 0}, 6, 1},
        CitySpawnNeighbor{{1, 0, 0}, 3, 0},
        CitySpawnNeighbor{{1000, 0, 0}, 5, 1}
    };
    require(parked.canSpawn(point, context) && car.canSpawn(point, context),
            "Checkpoint, inactive object, or radius boundary blocked spawning.");
    context.nearbyObjects.back().position = {999, 0, 5000};
    require(!parked.canSpawn(point, context) && !car.canSpawn(point, context),
            "Active object in the horizontal radius did not block vehicle spawning.");
    context.outerCenter = {3000, 0, 0};
    context.innerCenter = {2000, 0, 299};
    require(civilian.canSpawn(point, context), "Civilian spawn radius or clearance changed.");
    context.innerCenter[2] = 300;
    require(!civilian.canSpawn(point, context), "Spawn height cutoff is exclusive.");
}

static void checkSpawnScheduler()
{
    CityAssets city;
    city.spawnGroups.emplace(1, CitySpawnGroup{3, {7, 38}});
    city.districts.resize(1);
    auto& point = city.districts.front().spawnPoints.emplace_back();
    point.group = 1;
    CityNavigation navigation;
    navigation.buffers.resize(1);
    navigation.buffers.front().roadFlags = {0x80};
    const auto draw = [] { return 1u; };
    CitySpawnScheduler scheduler(city, navigation, draw);
    const CityBounds excluded{{1, 1, 1}, {2, 2, 2}}, included{{0, 0, 0}, {2, 2, 2}};
    const CityCameraPose camera{{0, -6000, 0}, {0, -5999, 0}};
    CitySpawnContext context{};
    context.traffic = CitySpawnTraffic{0, {0, -3000, 0}, {0, -1, 0}, 30};
    std::vector<size_t> slots;
    const auto spawn = [&](size_t slot, uint8_t model, const CitySpawnPoint& location) {
        require(model == 38 && location.group == 1, "Spawn used the wrong point or wanted-level metatype.");
        slots.push_back(slot);
        return slots.size() > 1;
    };
    scheduler.advance(5000, excluded, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    scheduler.advance(501, included, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    require(slots.empty(), "Spawn timer advanced outside the visibility query or on the expiry tick.");
    scheduler.advance(16, included, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    require(slots.size() == 1, "Moving spawn did not use the authored road flag.");
    scheduler.advance(2001, included, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    scheduler.advance(16, included, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    require(slots.size() == 2 && slots[0] == slots[1] && scheduler.release(slots.back()),
            "A rejected spawn did not return the slot or police capacity.");
}

static void checkAmbientPedestrianWalk()
{
    CityNavigation navigation;
    auto& sidewalk = navigation.buffers.emplace_back();
    for (auto& lane : sidewalk.neighbors) lane.assign(2, UINT16_MAX);
    sidewalk.roadFlags = {0, 0};
    sidewalk.overlaps.resize(2);
    sidewalk.neighbors[0] = {3, 0};
    sidewalk.neighbors[3] = {0, 0};
    CityTerrain terrain;
    terrain.ground = {
        CityTriangle{{{0, 0, 0}, {300, 0, 0}, {0, 300, 0}}},
        CityTriangle{{{300, 0, 0}, {300, 300, 0}, {0, 300, 0}}}
    };
    terrain.groundNavigation = {{0, 0}, {0, 3}};
    terrain.indexGround(&navigation);
    CityPlayerPose pose{{100, 100, 0}, 0};
    pose.groundTriangle = 0;
    CityPedestrianWalk walk;
    const auto draw = [] { return 0u; };
    for (int i = 0; i < 6; ++i) walk.advance(terrain, pose, 100, 250, draw);
    require(pose.walking && pose.groundTriangle == 1 && pose.position[0] > 150 && pose.position[2] == 0,
            "Ambient pedestrian did not cross its authored sidewalk edge.");
    terrain.walls = {CityTriangle{{{125, 0, 0}, {125, 300, 0}, {125, 150, 200}}}};
    walk = {};
    pose = CityPlayerPose{{100, 100, 0}, 0};
    pose.groundTriangle = 0;
    walk.advance(terrain, pose, 100, 250, draw);
    require(!pose.walking && pose.position[0] == 100 && !walk.destination,
            "Ambient pedestrian walked into a wall or retained a blocked destination.");
    require(!cityPoliceHasContact(terrain, {100, 100, 0}, {200, 100, 0}) &&
            cityPoliceHasContact(terrain, {100, 100, 0}, {100, 3100, 0}) &&
            !cityPoliceHasContact(terrain, {100, 100, 0}, {100, 3101, 0}),
            "Police contact ignored a wall or crossed the retail alert range.");
    const std::array<float, 3> nearbyTarget{100, 130, 0};
    walk.advance(terrain, pose, 100, 250, draw, &nearbyTarget);
    require(!pose.walking && !walk.destination, "Police on foot continued past a nearby target.");
}

static void checkAmbientVehicleDrive()
{
    CityNavigation navigation;
    auto& road = navigation.buffers.emplace_back();
    for (auto& lane : road.neighbors) lane.assign(2, UINT16_MAX);
    road.roadFlags = {0, 0x80};
    road.overlaps.resize(2);
    road.neighbors[0] = {3, 0};
    road.neighbors[3] = {0, 0};
    CityTerrain terrain;
    terrain.ground = {
        CityTriangle{{{0, 0, 0}, {300, 0, 0}, {0, 300, 0}}},
        CityTriangle{{{300, 0, 0}, {300, 300, 0}, {0, 300, 0}}}
    };
    terrain.groundNavigation = {{0, 0}, {0, 3}};
    terrain.indexGround(&navigation);
    require(terrain.vehicleRoadSpeed(0, 30) == 600 && terrain.vehicleRoadSpeed(1, 30) == 1200,
            "Ambient vehicles did not read the retail road speed codes.");
    const CityTerrain::VehicleFootprint footprint{0, 5, {0, 0, 0}};
    CityPlayerPose pose{{100, 100, 0}, 135};
    pose.groundTriangle = 0;
    CityAmbientDrive drive;
    for (int i = 0; i < 6; ++i) drive.advance(terrain, pose, footprint, 10, 250);
    require(pose.groundTriangle == 1 && pose.position[0] > 150 && pose.position[2] == 0,
            "Ambient vehicle did not cross its directed road edge.");

    pose = CityPlayerPose{{100, 100, 0}, 135};
    pose.groundTriangle = 0;
    drive = {};
    road.roadFlags[0] = 1;
    terrain.indexGround(&navigation);
    drive.advance(terrain, pose, footprint, 10, 250);
    require(pose.position[0] == 100 && !drive.destination, "Ambient vehicle took a wrong-way road exit.");

    road.roadFlags[0] = 0;
    terrain.indexGround(&navigation);
    terrain.walls = {CityTriangle{{{125, 0, 0}, {125, 300, 0}, {125, 150, 200}}}};
    drive.advance(terrain, pose, footprint, 10, 250);
    require(pose.position[0] == 100 && drive.destination, "Ambient vehicle drove through a static wall.");

    terrain.walls.clear();
    std::vector<CityTrafficObstacle> obstacles{
        {{100, 100, 0}, 135, footprint, 1},
        {{125, 125, 0}, 135, footprint, 2}
    };
    drive.advance(terrain, pose, footprint, 10, 500, obstacles, 1);
    require(pose.position[0] == 100 && drive.destination, "Ambient car crossed a live obstacle between ticks.");
    obstacles[1].position[2] = 150;
    drive.advance(terrain, pose, footprint, 10, 500, obstacles, 1);
    require(pose.position[0] > 100, "Ambient car did not resume when the obstacle cleared its road level.");
}

static void checkNavigationWaypoint()
{
    CityMesh mesh;
    mesh.positions = {{0, 0, 0}, {4, 2, 6}, {0, 2, 0}, {5, 5, 0}, {7, 7, 0}};
    mesh.buffers = {{"", {0, 1, 2}}, {"", {1, 0, 3, 2, 3, 4}}};
    using Navigation = CityNavigation;
    require(Navigation::edgeWaypoint(mesh, {0, 0}, {1, 0}, {10, 20, 30}) ==
                std::array<float, 3>{12, 21, 36},
            "Retail shared-edge midpoint, origin, or clearance changed.");
    require(!Navigation::edgeWaypoint(mesh, {0, 0}, {1, 3}, {}) &&
            !Navigation::edgeWaypoint(mesh, {0, 1}, {1, 0}, {}),
            "An invalid or single-vertex transition produced a waypoint.");
}

static void checkNavigationRestrictions()
{
    CityMesh mesh;
    mesh.positions = {{0, 0, 0}, {4, 2, 6}, {0, 2, 0}, {5, 5, 0}};
    mesh.buffers = {{"", {0, 1, 2}}, {"", {1, 0, 3}}};
    CityNavigation navigation;
    navigation.buffers.resize(2);
    for (auto& buffer : navigation.buffers) {
        for (auto& lane : buffer.neighbors) lane = {UINT16_MAX};
        buffer.roadFlags = {0};
    }
    navigation.buffers[0].neighbors[0][0] = 0;
    navigation.buffers[0].neighbors[3][0] = 1;
    using Mode = CityNavigation::RouteMode;
    using Material = CityNavigation::Material;
    navigation.materialBuffers.fill(UINT32_MAX);
    navigation.materialBuffers[static_cast<size_t>(Material::road)] = 1;
    require(navigation.findRoute(mesh, {0, 0}, {1, 0}, Mode::vehicle).size() == 2 &&
            navigation.findRoute(mesh, {0, 0}, {1, 0}, Mode::pedestrian).empty(),
            "Navigation ignored retail material restrictions.");
    for (const auto flags : {1, 4}) {
        navigation.buffers[0].roadFlags[0] = static_cast<uint8_t>(flags);
        require(navigation.findRoute(mesh, {0, 0}, {1, 0}, Mode::vehicle).empty() &&
                navigation.findRoute(mesh, {0, 0}, {1, 0}, Mode::unrestricted).size() == 2,
                "Navigation ignored a retail wrong-way edge code.");
    }
}

static void checkNavigationScoring()
{
    CityMesh mesh;
    mesh.positions = {{0, 0, 0}, {10, 0, 0}, {5, 0, 0}};
    mesh.buffers = {{"", {0, 0, 0, 1, 1, 1, 2, 2, 2}}};
    CityNavigation navigation;
    auto& buffer = navigation.buffers.emplace_back();
    for (auto& lane : buffer.neighbors) lane.assign(3, UINT16_MAX);
    buffer.roadFlags.assign(3, 0);
    buffer.neighbors[0] = {3, UINT16_MAX, 3};
    buffer.neighbors[1][0] = 6;
    buffer.neighbors[3] = {0, 0, 0};
    buffer.neighbors[4][0] = 0;
    using Mode = CityNavigation::RouteMode;
    const auto direct = navigation.findRoute(mesh, {0, 0}, {0, 3});
    const auto retail = navigation.findRoute(mesh, {0, 0}, {0, 3}, Mode::vehicle,
                                             std::array<float, 3>{10, 0, 0});
    require(direct.size() == 2 && retail.size() == 3 && retail[1].indexOffset == 6,
            "Retail squared route scoring did not prefer two shorter steps.");

    mesh.positions = {{0, 0, 0}, {10, 0, 0}, {5, 0.25f, 0}, {5, -0.25f, 0}};
    mesh.buffers[0].indices.insert(mesh.buffers[0].indices.end(), {3, 3, 3});
    for (auto& lane : buffer.neighbors) lane.resize(4, UINT16_MAX);
    buffer.roadFlags.resize(4);
    buffer.neighbors[0] = {9, UINT16_MAX, 3, 3};
    buffer.neighbors[1][0] = 6;
    buffer.neighbors[3] = {0, 0, 0, 0};
    const auto tied = navigation.findRoute(mesh, {0, 0}, {0, 3}, Mode::vehicle,
                                           std::array<float, 3>{10, 0.1f, 0});
    require(tied.size() == 3 && tied[1].indexOffset == 9,
            "Retail frontier did not truncate the first candidate's fractional score.");
}

static void checkStackedNavigationGround()
{
    CityMesh mesh;
    mesh.positions = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0},
                      {0, 0, 40}, {10, 0, 40}, {0, 10, 40}};
    mesh.buffers = {{"", {0, 1, 2}}, {"", {3, 4, 5}}};
    CityNavigation navigation;
    navigation.buffers.resize(2);
    navigation.buffers[0].overlaps = {{{1, 0}}};
    navigation.buffers[1].overlaps = {{{0, 0}}};
    const auto upper = navigation.sampleGround(mesh, {0, 0}, {2, 2, 38}, 4, 50);
    const auto lower = navigation.sampleGround(mesh, {1, 0}, {2, 2, 2}, 4, 50);
    require(upper && upper->height == 40 && upper->triangle.buffer == 1 &&
            lower && lower->height == 0 && lower->triangle.buffer == 0,
            "Stacked navigation ground picked the wrong authored layer.");
    require(!navigation.sampleGround(mesh, {0, 0}, {2, 2, 20}, 10, 10) &&
            !navigation.sampleGround(mesh, {0, 0}, {8, 8, 1}, 50, 50),
            "Navigation ground accepted a height or position outside the query.");
}

static void checkIndexedGround()
{
    CityTerrain terrain;
    terrain.ground = {
        CityTriangle{{{-600, -600, 0}, {600, -600, 0}, {-600, 600, 0}}},
        CityTriangle{{{-600, -600, 40}, {600, -600, 40}, {-600, 600, 40}}}
    };
    const auto reference = terrain;
    terrain.indexGround();
    const auto preferred = terrain.groundContact({-550, -550, 20}, 1);
    require(preferred && preferred->triangle == 1 && preferred->height == 40,
            "The active triangle did not win an equal-height-distance tie.");
    for (const float x : {-601.f, -600.f, -512.f, -0.01f, 0.f, 512.f, 600.f, 601.f}) {
        for (const float y : {-601.f, -600.f, -512.f, -0.01f, 0.f, 512.f, 600.f, 601.f}) {
            for (const float z : {1.f, 20.f, 39.f})
                require(terrain.groundHeight({x, y, z}) == reference.groundHeight({x, y, z}),
                        "Indexed ground changed a height, tie, or cell boundary.");
        }
    }
}

static void checkGroundLinks()
{
    CityTerrain terrain;
    terrain.ground = {
        CityTriangle{{{50, 50, 0}, {60, 50, 0}, {50, 60, 0}}},
        CityTriangle{{{0, 0, 0}, {10, 0, 0}, {0, 10, 0}}},
        CityTriangle{{{0, 0, 40}, {10, 0, 40}, {0, 10, 40}}}
    };
    terrain.groundNavigation = {{0, 0}, {0, 3}, {0, 6}};
    CityNavigation navigation;
    auto& buffer = navigation.buffers.emplace_back();
    buffer.roadFlags.resize(3);
    buffer.overlaps = {{{0, 6}}, {}, {}};
    for (auto& lane : buffer.neighbors) lane.assign(3, UINT16_MAX);
    terrain.indexGround(&navigation);
    const auto overlap = terrain.groundContact({2, 2, 20}, 0);
    const auto closest = terrain.groundContact({2, 2, 1}, 0);
    require(overlap && overlap->triangle == 2 && closest && closest->triangle == 1,
            "Authored overlaps did not break ties or overrode a closer ground contact.");
    buffer.overlaps.front().clear();
    buffer.neighbors[0][0] = 6;
    buffer.neighbors[3][0] = 0;
    terrain.indexGround(&navigation);
    const auto edge = terrain.groundContact({2, 2, 20}, 0);
    require(edge && edge->triangle == 2, "Authored edge neighbor did not break a ground contact tie.");
}

static void checkIndexedWalls()
{
    CityTerrain terrain;
    terrain.walls = {
        CityTriangle{{{-600, 0, 0}, {600, 0, 0}, {600, 0, 100}}},
        CityTriangle{{{-10, 10, 0}, {10, 10, 0}, {10, 10, 100}}},
        CityTriangle{{{2000, 2000, 0}, {2200, 2000, 0}, {2200, 2000, 100}}}
    };
    terrain.indexWalls();
    require(terrain.wallCandidates(-600, -20, 600, 20) == std::vector<size_t>{0, 1},
            "Wall grid omitted, duplicated, or reordered candidates.");
    require(terrain.wallCandidates(-1600, -1600, -1400, -1400) == std::vector<size_t>{} &&
            !terrain.wallCandidates(-1000000, -1000000, 1000000, 1000000),
            "Wall grid did not distinguish empty cells from a linear fallback.");
}

static void checkStaticPlane()
{
    CityAssets city;
    auto& scene = city.districts.emplace_back().scene;
    CityMesh mesh;
    mesh.name = "wall";
    mesh.positions = {{0, 0, 0}, {0, 100, 0}, {0, 100, 200}, {0, 0, 200}};
    mesh.buffers = {{"", {0, 1, 2, 0, 2, 3}}};
    // OG-425: the SMesh box GS3DStuff::CreateStaticBodies reads (the decoded BRES mesh's bounds).
    mesh.rawBoundsCm = std::array<std::array<float, 3>, 2>{{{0, 0, 0}, {0, 100, 200}}};
    scene.meshes.push_back(mesh);
    CityNode visual{};
    visual.parent = -1;
    visual.rotation = {0, 0, 0, 1};
    visual.scale = {1, 1, 1};
    visual.geometry = {{"", "wall", {}}};
    scene.nodes.push_back(visual);
    auto proxy = visual;
    proxy.parent = 0;
    proxy.name = "Plane01-node";
    proxy.translation = {100, 200, 0};
    scene.nodes.push_back(proxy);
    const auto draw = prepareCityView(city, CityOpening{});
    require(draw.districtSurfaceCount == 1 && draw.terrain.walls.size() == 2 &&
            draw.terrain.walls.front()[1] == std::array<float, 3>{100, 300, 0},
            "A static Plane proxy was drawn or lost its world-space collision quad.");

    auto model = scene;
    city.geometryLibraries.emplace("building", std::move(model));
    visual.translation = {400, 300, 0};
    visual.geometry = {{"building", "wall", {}}, {"building", "wall", {}}};
    scene.nodes = {visual};
    const auto instance = prepareCityView(city, CityOpening{});
    require(instance.districtSurfaceCount == 2 && instance.terrain.walls.size() == 2 &&
            instance.terrain.walls.front()[1] == std::array<float, 3>{500, 600, 0},
            "External model Plane was duplicated or lost its composed placement.");
    city.geometryLibraries.at("building").meshes.front().positions =
        {{0, 0, 0}, {100, 0, 0}, {100, 100, 0}, {0, 100, 0}};
    city.geometryLibraries.at("building").meshes.front().rawBoundsCm =
        std::array<std::array<float, 3>, 2>{{{0, 0, 0}, {100, 100, 0}}};
    const auto planar = prepareCityView(city, CityOpening{});
    require(planar.terrain.walls.size() == 8 &&
            planar.terrain.walls.front()[0] == std::array<float, 3>{500, 500, -100},
            "Horizontal Plane did not create exactly four perimeter walls.");
}

static void checkReflectionMetadata()
{
    CityMesh mesh;
    mesh.name = "reflection";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.normals.assign(3, {0.25f, -0.25f, 1});
    mesh.texCoords.assign(3, {0.75f, 0.75f});
    mesh.auxiliaryTexCoords.assign(3, {0.25f, 0.25f});
    mesh.buffers = {{"material", {0, 1, 2}}};
    CityNode node{};
    node.parent = -1;
    node.translation = {100, 200, 300};
    node.rotation = {0, 0, 0, 1};
    node.scale = {2, 2, 2};
    node.geometry = {{"", "reflection", {}}};
    CityMaterial material;
    material.mode = CityMaterialMode::reflection;
    material.texture = "base.tga";
    material.additionalTextures = {"reflection.tga"};
    material.textureTransforms[1] = {2, 0, 0.25f, 0, 3, -0.5f};
    CityAssets city;
    auto& scene = city.districts.emplace_back().scene;
    scene.meshes = {mesh}; scene.nodes = {node}; scene.materials.emplace("material", material);
    const auto draw = prepareCityView(city, CityOpening{});
    require(draw.vertices[0].reflectionNormal == std::array<float, 4>{0.5f, -0.5f, 2, 1} &&
            draw.vertices[0].normal == std::array<float, 3>{0.125f, -0.125f, 0.5f} &&
            draw.vertices[0].auxiliaryUv == std::array<float, 2>{0.25f, 0.25f},
            "Reflection input used inverse-transpose/normalized normals, translation, or UV0 instead of authored UV1.");
    require(draw.surfaces[0].materialMode == CityMaterialMode::reflection &&
            draw.surfaces[0].additionalTextures == material.additionalTextures &&
            draw.surfaces[0].textureTransforms == material.textureTransforms,
            "Resolved material stage resources/transforms were lost during scene assembly.");
    scene.meshes[0].floatNormals = false;
    require(prepareCityView(city, CityOpening{}).vertices[0].reflectionNormal[3] == 0,
            "Non-float original normal stream incorrectly enabled software reflection texgen.");
    scene.meshes[0].auxiliaryTexCoords.clear();
    bool rejected = false;
    try { prepareCityView(city, CityOpening{}); } catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "Missing authored UV1 silently invented an original current-coordinate value.");
    scene.meshes[0].floatNormals = true;
    require(prepareCityView(city, CityOpening{}).vertices[0].reflectionNormal[3] == 1,
            "Valid generated reflection coordinates incorrectly required authored UV1.");
    scene.materials.at("material").mode = CityMaterialMode::lightmap;
    rejected = false;
    try { prepareCityView(city, CityOpening{}); } catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "Lightmap substituted generated reflection coordinates for missing authored UV1.");

}

static void checkNodeProperties()
{
    CityNode node{};
    node.userProperties = " lod=0 lodmax = 70;\r\nbillboard=1; label=wood bench; no-value";
    CityScene model;
    model.nodes.resize(3);
    model.nodes[0].userProperties = "lod=50; lodmax=70;";
    model.nodes[1].userProperties = "lod=0;";
    model.nodes[2].userProperties = "lod=30;";
    const auto lod = readCityLodGroup(model);
    require(lod.select(0) == 1 && lod.select(3000.f * 3000) == 1 &&
            lod.select(3001.f * 3001) == 2 && lod.select(5000.f * 5000) == 2 &&
            lod.select(7000.f * 7000) == 0 && !lod.select(7001.f * 7001),
            "Retail LOD group distance selection changed.");
    require(node.property("lod") == "0" && node.property("lodmax") == "70" &&
            node.property("billboard") == "1" && node.property("label") == "wood bench" && !node.property("no-value") && !node.property("bill"),
            "BRES node property parsing ignored a key boundary.");
}

static void checkCityFrustum()
{
    const CityCameraMatrix identity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    const auto frustum = cityFrustum(identity);
    require(cityBoundsVisible({{-2, -2, -2}, {2, 2, 2}}, frustum),
            "Frustum rejected a box enclosing the view.");
    require(cityBoundsVisible({{1, -0.5f, 0}, {2, 0.5f, 1}}, frustum),
            "Frustum rejected a box touching the edge.");
    require(!cityBoundsVisible({{-0.5f, -0.5f, -2}, {0.5f, 0.5f, -0.1f}}, frustum) &&
            !cityBoundsVisible({{-0.5f, -0.5f, 1.1f}, {0.5f, 0.5f, 2}}, frustum) &&
            !cityBoundsVisible({{1.1f, -0.5f, 0}, {2, 0.5f, 1}}, frustum),
            "Frustum accepted a box outside the Vulkan clip planes.");
}

int wmain(int argc, wchar_t** argv)
{
    // OG-425: --vehicles <data> runs only the fixtures that drive the retail opening car's Vehicle (the player car
    // needs its Structs::Car record), so ctest can run them without the rest of the retail-data checks.
    if (argc == 3 && std::wstring(argv[1]) == L"--vehicles") {
        try {
            ResourceFileSystem files{std::filesystem::path(argv[2])};
            const auto city = loadCityAssets(files);
            CityAnimationLibraries libraries(files);
            const auto opening = loadCityOpening(files, city, RetailLanguage::english, libraries);
            const auto& retailCar = cityRetailVehicleActor(opening);
            verifyDoorSounds(retailCar);
            verifyVehicleCameraAfterOpening(retailCar);
            std::cout << "city_collision vehicle fixtures passed\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc > 2) {
        std::cerr << "Usage: city_collision_test [extracted game data directory] | --vehicles <data directory>\n";
        return 2;
    }
    try {
        verifyGameplayMovementAxes();
        checkCityFrustum();
        checkNodeProperties();
        checkReflectionMetadata();
        checkStaticPlane();
        checkNavigationWaypoint();
        checkNavigationRestrictions();
        checkNavigationScoring();
        checkStackedNavigationGround();
        checkIndexedGround();
        checkGroundLinks();
        checkIndexedWalls();
        checkSpawnRules();
        checkSpawnScheduler();
        checkAmbientPedestrianWalk();
        checkAmbientVehicleDrive();
        verifyVehicleLights();
        walkAndSlide();
        simulateParticles();
        verifyVehiclePursuit();
        verifyTaggedKillTargets();
        verifyScriptExecution();
        verifyScriptChapterCommands();
        verifyScriptTutorialMenuStack();
        verifyIndexedMaterialLoader();
        verifyMaterialModes();
        verifyActorMovement();
        verifyStopObject();
        verifyWaitKilled();
        verifyWaitForLock();
        verifyActorAttackFactions();
        verifyScriptWait();
        verifyScriptCheckpoints();
        verifyScriptEscape();
        verifyScriptAudio();
        verifyScriptConditions();
        verifyMissionCompletion();
        verifyScriptReset();
        verifyScriptTick();
        verifyWantedEscape();
        verifyCinematicCommands();
        verifyScriptCameras();
        verifyScriptFades();
        verifyScriptActors();
        verifyMissionStart();
        verifyScriptDialogueAndWeaponHud();
        verifyWaitStolen();
        verifyMeleeAi();
        verifyArmedNpc();
        verifyFightAi();
        verifyFightAllyAndSearchRange();
        verifyPlayerLock();
        verifyCameraTapLock();
        verifyNoLockPunch();
        verifyPlayerPunchSwing();
        verifyExplosionCameraShake();
        verifySharedRandom48Stream();
        verifyProductionCameraManager();
        verifyFollowCameraGoBehind();
        verifyStayBetween();
        verifyStayWithin();
        verifyMissionConditions();
        verifyMissionConditionOrder();
        verifyVehicleCamera();
        if (argc == 2) poseRetailDoor(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
