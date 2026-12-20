// city_collision_test (OG-448 split): the Script VM, its commands, and the mission and its conditions.
#include "city_collision_fixture.h"

namespace city_collision {
namespace {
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

} // namespace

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
    // OG-183: ScriptManager::loadGame(false) 0x33ef25 over the save (retailCheckpointLoadGame).
    retailCheckpointLoadGame(encodeRetailSave({{0, int32_t{0}}, {15, SavePair{1, 1}},
                                               {12, int32_t{1}}, {15, SavePair{2, 0}},
                                               {0, int32_t{3}}, {0, int32_t{100}}}),
                             execution);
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

// OG-491: the Dialog (56, 0x33ad44) callees through RetailMissionHooks' menu hooks (CityRender's failure cutscene
// scripts), over script 91's commands: CinematicStart, Dialog(0, 2, 0x305c), CinematicEnd, then Script::finalize's
// saveGame. Also retailScriptManagerCinematicBarsStep, the bar switch RetailScriptManager::update and that run share.
void verifyScriptDialogueMenuHooks()
{
    struct Fixture {
        RetailScriptExecution scripts{CityScriptProgram{{{15, {}},
            {56, {0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x30, 0x5c}}, {16, {}}}}}; // big-endian words
        int32_t state = 0, textId = -1, character = -1, bottom = 260, layoutHeight = 40;
        bool arrow = false, pressed = false;
        unsigned saved = 0, hidden = 0;
        std::vector<int32_t> states, texts;
        RetailMissionHooks mission{};
        RetailTravelHooks travel{};
    };
    const auto make = [] {
        auto f = std::make_unique<Fixture>();
        auto& x = *f;
        x.mission.cinematicPhase = [&x] { return static_cast<RetailCinematicPhase>(x.state); };
        x.mission.setCinematicPhase = [&x](RetailCinematicPhase phase, bool) {
            x.state = static_cast<int32_t>(phase);
            x.states.push_back(x.state);
        };
        x.mission.menuDepth = [] { return 0; };
        x.mission.hideTutorial = [&x] { ++x.hidden; };
        x.mission.menuTextId = [&x](int32_t slot) {
            require(slot == 2, "Dialog read a slot other than 2.");
            return x.textId;
        };
        x.mission.menuText = [&x](int32_t slot, int32_t id, int32_t* layout) {
            require(slot == 2 && (id == -1) == (layout == nullptr), "Dialog set slot 2 without its layout rule.");
            x.textId = id;
            x.texts.push_back(id);
            if (layout) *layout = x.layoutHeight;
        };
        x.mission.dialogArrow = [&x](bool shown) { x.arrow = shown; };
        x.mission.dialogBottomLimit = [&x] { return x.bottom; };
        x.mission.screenDimensions = [] { return std::array<int32_t, 2>{480, 320}; };
        x.mission.dialogCharacterAnimation = [&x](int32_t animation) { x.character = animation; };
        x.mission.screenPressed = [&x] { return x.pressed; };
        x.travel.occupiedVehicle = [] { return std::string_view{}; };
        x.scripts.unlock(0, -1, 0);
        return f;
    };
    const auto tick = [](Fixture& x) {
        x.scripts.tick(16, 0, noDispatch, [] {}, [&x] { ++x.saved; }, false, &x.travel, {}, &x.mission);
    };
    {
        const auto owned = make();
        auto& x = *owned;
        tick(x); // CinematicStart: State1, waits for State2
        require(x.states == std::vector<int32_t>{1} && x.texts.empty(), "CinematicStart did not enter State1 alone.");
        x.state = 2; // the bars are down (ScriptManager::update's switch)
        tick(x);     // CinematicStart returns; Dialog's first call
        require(x.texts == std::vector<int32_t>{0x305c} && x.arrow && x.character == 2 &&
                    x.scripts.vm().manager().unknown88 == 0 && x.scripts.vm().manager().unknown84 == 1,
                "Dialog's first call did not set text 0x305c, the arrow, portrait 2 and bars 0 / 1.");
        for (int i = 0; i < 5; ++i) tick(x);
        require(x.texts.size() == 1 && x.arrow, "Dialog(0) ended without a press.");
        x.pressed = true;
        tick(x); // the press clears the line; CinematicEnd: State3
        require(x.texts == std::vector<int32_t>({0x305c, -1}) && !x.arrow && x.character == -1 &&
                    x.states == std::vector<int32_t>({1, 3}) && x.saved == 0,
                "The press did not clear Dialog's line, arrow and portrait and run CinematicEnd.");
        x.pressed = false;
        x.state = 0; // the bars are up
        tick(x);
        require(x.saved == 1 && x.scripts.state(0) == RetailScriptState::locked,
                "CinematicEnd at State0 did not finalize the root script through saveGame.");
    }
    {
        // A line whose layout reaches below the dialog bottom limit takes the higher bars 7 / 8.
        const auto owned = make();
        auto& x = *owned;
        x.layoutHeight = 100; // 320 - 100 < 260
        tick(x);
        x.state = 2;
        tick(x);
        require(x.scripts.vm().manager().unknown88 == 7 && x.scripts.vm().manager().unknown84 == 8,
                "Dialog did not select BARS_HIGHER_DOWN / UP for a tall line.");
    }
    {
        // Without the menu hooks a played Dialog stays unbound, as before.
        const auto owned = make();
        auto& x = *owned;
        x.mission.menuText = nullptr;
        x.mission.menuTextId = nullptr;
        tick(x);
        x.state = 2;
        require(unboundMessage([&] { tick(x); }) ==
                    "unbound host: MenuManager::getTextId 0x002e3f31 [script 0 opcode 56 record 1]",
                "Dialog without the menu hooks did not stay unbound.");
    }
    {
        // retailScriptManagerCinematicBarsStep: State1 sets +88 and moves to State2 once over; State3 sets +84 and moves
        // to State0; State2 re-selects +88 over another bar animation; the bars update while not over.
        struct World {
            int32_t state = 1, animation = -1, updates = 0;
            bool over = false;
            std::vector<int32_t> set;
            int32_t cinematicState() { return state; }
            void setManagerState(int32_t s) { state = s; }
            void setBarsAnimation(int32_t a) { animation = a, set.push_back(a); }
            int32_t barsAnimation() { return animation; }
            bool barsAnimationOver() { return over; }
            void updateBars(int32_t) { ++updates; }
        };
        auto world = std::make_unique<World>();
        retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
        require(world->state == 1 && world->set == std::vector<int32_t>{7} && world->updates == 1,
                "State1 did not set +88 and update the bars.");
        world->over = true;
        retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
        require(world->state == 2 && world->updates == 1, "State1 did not reach State2 once the bars were over.");
        world->animation = 0;
        retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
        require(world->animation == 7, "State2 did not re-select +88 over another bar animation.");
        world->state = 3;
        retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
        require(world->state == 0 && world->animation == 8, "State3 did not set +84 and reach State0.");
        world->state = 4;
        retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
        require(world->state == 5, "State4 did not move to State5.");
        world->state = 6;
        retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
        require(world->state == 0, "State6 did not move to State0.");
    }
}

// OG-502: CityRender's CHudManager show / hide (city_view.h): the one ScriptManager::setState 0x33f1ed body
// (cityScriptManagerSetState) against its disassembly's statement order per jump-table branch, the timeline cinematics'
// CinematicStart / CinematicEnd states (cityTimelineCinematicStates) and the per-frame CHudManager calls (cityHudFrameSync:
// the shop menus' ctor hide / dtor show, then walking / driving from the seat). Heap fixtures that log every call.
void verifyCityHudState()
{
    struct World {
        int32_t state = 0;
        std::vector<std::string> calls;
        int32_t cinematicState() const { return state; }
        void storeCinematicState(int32_t s) { state = s, calls.push_back("store " + std::to_string(s)); }
        void hudShow() { calls.push_back("CHudManager::show"); }
        void hudHide() { calls.push_back("CHudManager::hide"); }
        void setTouchScreenInputs(bool on) { calls.push_back(on ? "touch on" : "touch off"); }
        void playerSetNextAnimation(int32_t a) { calls.push_back("setNextAnimation " + std::to_string(a)); }
        void unlockControls() { calls.push_back("CControlManager::unlock"); }
        void lockControls() { calls.push_back("CControlManager::lock"); }
        void setInCutscene(bool on) { calls.push_back(on ? "bIsInCutscene 1" : "bIsInCutscene 0"); }
        void storeBarsAnimation(int32_t a) { calls.push_back("bars +0x10 " + std::to_string(a)); }
        void showSkipButton() { calls.push_back("showSkipButton"); }
        void hideSkipButton() { calls.push_back("hideSkipButton"); }
        void resumeSkippedCutscene() { calls.push_back("+0x4d resume"); } // OG-541
        void playerClearTarget() { calls.push_back("_SetTarget"); }
        void playerGoToIdle() { calls.push_back("goToIdle"); }
        void cameraUpdateUpVector(float v) { calls.push_back(v == 0.f ? "updateUpVector 0" : "updateUpVector ?"); }
        void storeWantedLevel() { calls.push_back("storeWantedLevel"); }
        void resetWantedLevel() { calls.push_back("resetWantedLevel"); }
        void lockWantedLevel(int32_t l) { calls.push_back("lock " + std::to_string(l)); }
        void unlockWantedLevel() { calls.push_back("unlock"); }
        void restoreWantedLevel() { calls.push_back("restoreWantedLevel"); }
        void forceDespawn(int32_t t) { calls.push_back("forceDespawn " + std::to_string(t)); }
        void relocateLastUsedVehicle() { calls.push_back("+0x13c relocation"); }
        void clearPlayerUnknown377() { calls.push_back("+0x179 = 0"); }
    };
    using Calls = std::vector<std::string>;
    const Calls state1{"bIsInCutscene 1", "CHudManager::hide", "showSkipButton", "_SetTarget", "goToIdle", "touch off",
                       "updateUpVector 0", "CControlManager::lock", "storeWantedLevel", "resetWantedLevel", "lock 0",
                       "forceDespawn 3", "forceDespawn 5", "+0x13c relocation"};
    const auto run = [](int32_t from, int32_t to) {
        auto world = std::make_unique<World>();
        world->state = from;
        cityScriptManagerSetState(*world, to);
        return world->calls;
    };
    // 0x33f3fa: show, setTouchScreenInputs(1), vt+0x98(-1), CControlManager::unlock, then the +0x10 store.
    require(run(3, 0) == Calls{"CHudManager::show", "touch on", "setNextAnimation -1", "CControlManager::unlock", "store 0"},
            "setState(0) did not run 0x33f3fa's statements in order.");
    auto expected = state1;
    expected.push_back("store 1");
    require(run(0, 1) == expected, "setState(1) did not run 0x33f246's statements in order.");
    expected = Calls{"bIsInCutscene 1", "bars +0x10 -1"};
    expected.insert(expected.end(), state1.begin(), state1.end());
    expected.push_back("store 4");
    require(run(0, 4) == expected, "setState(4) did not run 0x33f234 and then 0x33f246.");
    const Calls state3{"hideSkipButton", "+0x4d resume", "unlock", "restoreWantedLevel", "+0x179 = 0", "bIsInCutscene 0"};
    for (const int32_t s : {3, 6}) {
        auto want = state3;
        want.push_back("store " + std::to_string(s));
        require(run(2, s) == want, "setState(3 / 6) did not run 0x33f3c6's statements in order.");
    }
    for (const int32_t s : {2, 5, 7, -1})
        require(run(1, s) == Calls{"store " + std::to_string(s)}, "setState(2 / 5 / above 6) was not the store only.");
    for (const int32_t s : {0, 1, 3, 4, 6})
        require(run(s, s).empty(), "An unchanged setState did not return at once (0x33f1fa..0x33f206).");

    // cityTimelineCinematicStates (OG-505): CinematicStart's 1 when the scene time reaches its 15, CinematicEnd's 3 with
    // the bar switch's 0 when it reaches its 16; a scene that leaves between them gives 3, 0 as it leaves; a replacing
    // scene gives 1 only once its own 15 is reached.
    int a = 0, b = 0;
    using States = std::vector<int32_t>;
    using Phase = CityTimelineCinematicPhase;
    {
        Phase phase;
        require(cityTimelineCinematicStates(0, phase, nullptr, false, false).empty() && !phase.scene,
                "No timeline cinematic changed ScriptManager +16.");
        // The scene runs its Waits before the 15 (weaponShop: 500 ms): +16 stays 0.
        require(cityTimelineCinematicStates(0, phase, &a, false, false).empty() && phase.scene == &a && !phase.started,
                "A timeline cinematic set ScriptManager +16 before its CinematicStart.");
        require(cityTimelineCinematicStates(0, phase, &a, true, false) == States{1} && phase.started,
                "A timeline cinematic did not reach State1 at its CinematicStart.");
        require(cityTimelineCinematicStates(2, phase, &a, true, false).empty(),
                "A timeline cinematic between its 15 and 16 changed ScriptManager +16.");
        // Its 16 comes before the scene's stop (script36Arrival: 800 ms earlier): 3, then 0, once.
        require(cityTimelineCinematicStates(2, phase, &a, true, true) == States{3, 0} && phase.ended,
                "A timeline cinematic did not give 3, 0 at its CinematicEnd.");
        require(cityTimelineCinematicStates(0, phase, &a, true, true).empty(),
                "A timeline cinematic repeated its CinematicEnd.");
        require(cityTimelineCinematicStates(0, phase, nullptr, false, false).empty() && !phase.scene,
                "A timeline cinematic that had run its CinematicEnd changed +16 as it left.");
    }
    {
        Phase phase;
        require(cityTimelineCinematicStates(0, phase, &a, true, true) == States{1, 3, 0},
                "A timeline cinematic that reached its 15 and 16 in one frame was not 1, 3, 0.");
    }
    {
        Phase phase;
        cityTimelineCinematicStates(0, phase, &a, true, false);
        require(cityTimelineCinematicStates(2, phase, nullptr, false, false) == States{3, 0},
                "A timeline cinematic that left before its CinematicEnd ran did not end at 3, 0.");
        cityTimelineCinematicStates(0, phase, &a, true, false);
        require(cityTimelineCinematicStates(2, phase, &b, false, false) == States{3, 0} && phase.scene == &b &&
                    !phase.started,
                "A replacing timeline cinematic before its own 15 was not 3, 0.");
        require(cityTimelineCinematicStates(0, phase, &b, true, false) == States{1},
                "A replacing timeline cinematic did not reach State1 at its own 15.");
        require(cityTimelineCinematicStates(2, phase, &a, true, false) == States{3, 0, 1},
                "A replaced timeline cinematic was not 3, 0, 1.");
    }
    bool refused = false;
    try {
        Phase phase;
        cityTimelineCinematicStates(5, phase, &a, true, false);
    } catch (const std::logic_error&) {
        refused = true;
    }
    require(refused, "A timeline cinematic started over another owner's +16 without a refusal.");
    {
        Phase phase;
        require(cityTimelineCinematicStates(5, phase, &a, false, false).empty(),
                "A timeline cinematic before its 15 refused another owner's +16.");
    }

    // cityHudFrameSync: the menu's ctor hide / dtor show once per change, then (OG-506) the active IHud from the seat
    // only where no PlayerTest call reaches CHudManager (`seated` set); nullopt leaves the IHud to enterCar / exitCar.
    struct Frame {
        bool menu = false, hid = false, driving = false;
        std::optional<bool> seated = false;
        Calls calls;
        bool shopMenuOnTop() const { return menu; }
        bool shopMenuHidHud() const { return hid; }
        void setShopMenuHidHud(bool v) { hid = v; }
        std::optional<bool> seatWithoutPlayerTest() const { return seated; }
        bool drivingHudActive() const { return driving; }
        void hudShow() { calls.push_back("show"); }
        void hudHide() { calls.push_back("hide"); }
        void hudDriving() { driving = true, calls.push_back("driving"); }
        void hudWalking() { driving = false, calls.push_back("walking"); }
    };
    auto frame = std::make_unique<Frame>();
    cityHudFrameSync(*frame);
    require(frame->calls.empty(), "An unchanged frame made a CHudManager call.");
    frame->menu = true;
    cityHudFrameSync(*frame);
    cityHudFrameSync(*frame);
    require(frame->calls == Calls{"hide"} && frame->hid, "The shop menu's ctor hide did not run once.");
    frame->menu = false;
    frame->seated = true;
    cityHudFrameSync(*frame);
    require(frame->calls == Calls{"hide", "show", "driving"} && !frame->hid,
            "The shop menu's dtor show and the seat's CHudManager::driving did not run in order.");
    frame->seated = false;
    cityHudFrameSync(*frame);
    cityHudFrameSync(*frame);
    require(frame->calls == Calls{"hide", "show", "driving", "walking"}, "Leaving the seat did not run walking once.");
    // OG-506: with the native PlayerTest owning the switch (nullopt) no seat change reaches CHudManager here.
    frame->seated.reset();
    frame->driving = true;
    cityHudFrameSync(*frame);
    frame->driving = false;
    cityHudFrameSync(*frame);
    require(frame->calls == Calls{"hide", "show", "driving", "walking"},
            "The frame sync switched the IHud while the native PlayerTest owned it.");
    std::cout << "  OG-502 CityRender CHudManager state: setState branches, timeline states, frame sync.\n";
}

// OG-541: a skipped mission cinematic section (ScriptManager::skipCutscene 0x33d3f1: +0x14 > 0). CityPlayback::advance with
// `skipping` runs the section's commands up to its CinematicEnd in one call (Wait 57 and Dialog 56 return at once: no line
// held, none left up), still holds an unreleased CinematicStart (0x33b62c waits for +16 == 2 whatever +0x14 is), and the
// 16 then holds as usual until +16 is 0; cityTimelineCinematicStates gives the skipped 16's 3 and 0 together with the bars
// span (0x33cafe..0x33cb04); setState's State3 resumes between hideSkipButton and the WantedLevelManager calls (verified
// in verifyCityHudState). CityPayphonePlayback runs the skipped commands' audio cues in that call: stops only (PlaySfx /
// PlayMusic play nothing while skipped).
void verifyCitySkippedCinematic()
{
    using Blocks = std::vector<CityTimelineBlock>;
    const auto never = [](size_t) -> std::optional<double> { return std::nullopt; };
    const auto always = [](size_t) -> std::optional<double> { return 0.; };
    // A 15 at 400 ms, Dialogs at 400 (press), 700 (2000 ms hold) and 3000 ms, a 16 at 5000 ms after them, the end at 6000.
    const std::vector<CityDialogue> lines{{400, 0, "", "a"}, {700, 2000, "", "b"}, {3000, 0, "", "c"}};
    const Blocks blocks{{400, false}, {5000, true}};
    {
        auto playback = std::make_unique<CityPlayback>();
        auto& p = *playback;
        for (int frame = 0; frame < 30 && !p.heldBlock; ++frame) p.advance(lines, blocks, 6000, 16, false, never);
        require(p.heldBlock == 0u, "OG-541 fixture: the 15 did not hold.");
        const auto held = p.elapsedMs;
        p.advance(lines, blocks, 6000, 16, false, never, true);
        require(p.heldBlock == 0u && p.elapsedMs == held && !p.activeDialogue,
                "A skipped section ran past its CinematicStart before +16 was 2.");
        p.advance(lines, blocks, 6000, 16, false, always, true);
        require(p.heldBlock == 1u && p.nextBlock == 2 && p.elapsedMs < 5000 && p.elapsedMs > 4999.99 &&
                    !p.activeDialogue && p.nextDialogue == 3,
                "A skipped section did not run its Dialogs and Waits at once up to its CinematicEnd.");
        p.advance(lines, blocks, 6000, 16, false, never, true);
        require(p.heldBlock == 1u && p.elapsedMs < 5000, "A skipped CinematicEnd did not hold until +16 was 0.");
        p.advance(lines, blocks, 6000, 16, false, always);
        require(!p.heldBlock && p.elapsedMs == 5000, "The commands after a skipped CinematicEnd did not go on from it.");
        p.advance(lines, blocks, 6000, 100, false, never);
        require(p.elapsedMs == 5100, "The commands after a skipped CinematicEnd did not run unskipped.");
    }
    {
        // Skipped during a Dialog hold (the second line, 2000 ms) in the section: it ends at once and the rest follows.
        auto playback = std::make_unique<CityPlayback>();
        auto& p = *playback;
        for (int frame = 0; frame < 30 && !p.heldBlock; ++frame) p.advance(lines, blocks, 6000, 16, false, never);
        p.advance(lines, blocks, 6000, 16, false, always);
        p.advance(lines, blocks, 6000, 16, true, never);
        for (int frame = 0; frame < 40 && p.activeDialogue != 1u; ++frame) p.advance(lines, blocks, 6000, 16, false, never);
        require(p.activeDialogue == 1u && p.elapsedMs == 700, "OG-541 fixture: the timed Dialog did not hold.");
        p.advance(lines, blocks, 6000, 16, false, never, true);
        require(p.heldBlock == 1u && !p.activeDialogue && p.nextDialogue == 3 && p.elapsedMs > 4999.99,
                "A section skipped during a Dialog hold did not end the line and run on to its CinematicEnd.");
    }
    {
        // A scene whose 16 is at its end (no recorded 16): the skip runs to the end and holds there.
        auto playback = std::make_unique<CityPlayback>();
        auto& p = *playback;
        const Blocks endBlocks{{0, false}, {6000, true}};
        p.advance(lines, endBlocks, 6000, 16, false, never);
        p.advance(lines, endBlocks, 6000, 16, false, always, true);
        require(p.heldBlock == 1u && p.elapsedMs > 5999.99 && p.nextDialogue == 3 && !p.activeDialogue,
                "A skipped section whose CinematicEnd is the scene's end did not hold at the end.");
    }
    {
        // CityPayphonePlayback: the skipped commands' PlaySfx / PlayMusic cues play nothing (Script::executeCommand 60
        // 0x33acc6 / 62 0x33addc test areBlockingCommandsSkipped first), their StopSfx / StopMusic still stop (61 / 63
        // have no skip branch); the scene ends after the 16, whose later cues play unskipped.
        CityMissionCinematic scene;
        scene.durationMs = 6000;
        scene.cinematicStart = CityMissionCinematic::CinematicCommand{400};
        scene.cinematicEnd = CityMissionCinematic::CinematicCommand{5000};
        scene.dialogue = lines;
        scene.audio = {CityAudioCue{100, 0, CityAudioAction::playOnce}, CityAudioCue{2500, 0, CityAudioAction::playOnce},
                       CityAudioCue{2600, 0, CityAudioAction::playPriorityLoop}, CityAudioCue{3000, 0, CityAudioAction::stop},
                       CityAudioCue{5500, 0, CityAudioAction::playOnce}};
        std::vector<uint32_t> played;
        const auto audio = [&](const CityAudioCue& cue) { played.push_back(cue.timeMs); };
        auto cinematic = std::make_unique<CityPayphonePlayback>();
        for (int frame = 0; frame < 30 && !cinematic->heldBlock(); ++frame) cinematic->advance(scene, 16, false, audio, never);
        require(played == std::vector<uint32_t>{100}, "OG-541 fixture: the scene's first cue did not play before its 15.");
        cinematic->advance(scene, 16, false, audio, always, true);
        require(cinematic->heldBlock() == 1u && played == std::vector<uint32_t>({100, 3000}),
                "A skipped scene played its section's PlaySfx / PlayMusic or did not run its StopSfx / StopMusic.");
        bool finished = cinematic->advance(scene, 16, false, audio, always);
        for (int frame = 0; frame < 100 && !finished; ++frame) finished = cinematic->advance(scene, 16, false, audio, never);
        require(finished && played == std::vector<uint32_t>({100, 3000, 5500}),
                "A skipped scene did not run its commands after the CinematicEnd unskipped to its end.");
        auto fixture = std::make_unique<CityPayphonePlayback>();
        fixture->advance(scene, 16, false, audio);
        bool refused = false;
        try {
            fixture->advance(scene, 16, false, audio, never, true);
        } catch (const std::logic_error&) {
            refused = true;
        }
        require(refused, "A playback without its blocks skipped.");
    }
    {
        // cityTimelineCinematicStates: with the bars span the 16 gives 3 alone, a skipped 16 gives 3 and 0 together.
        int a = 0;
        CityTimelineCinematicPhase phase;
        cityTimelineCinematicStates(0, phase, &a, true, false, true);
        require(cityTimelineCinematicStates(2, phase, &a, true, true, true, true) == std::vector<int32_t>({3, 0}),
                "A skipped CinematicEnd did not give 3 and 0 together.");
        CityTimelineCinematicPhase unskipped;
        cityTimelineCinematicStates(0, unskipped, &a, true, false, true);
        require(cityTimelineCinematicStates(2, unskipped, &a, true, true, true, false) == std::vector<int32_t>({3}),
                "An unskipped CinematicEnd with the bars span did not give 3 alone.");
    }
    {
        // OG-556: the skipped advance records its span (before, after] (CityCinematicSkips); unskipped advances record none.
        auto playback = std::make_unique<CityPlayback>();
        auto& p = *playback;
        for (int frame = 0; frame < 30 && !p.heldBlock; ++frame) p.advance(lines, blocks, 6000, 16, false, never);
        p.advance(lines, blocks, 6000, 16, false, always);
        p.advance(lines, blocks, 6000, 16, true, never);
        require(p.skippedCommands.empty(), "An unskipped advance recorded skipped commands.");
        const auto before = p.elapsedMs;
        p.advance(lines, blocks, 6000, 16, false, never, true);
        require(p.skippedCommands.spans.size() == 1 && p.skippedCommands.spans[0].first == before &&
                    p.skippedCommands.spans[0].second == p.elapsedMs && p.elapsedMs > 4999.99 &&
                    !p.skippedCommands.skipped(before) && p.skippedCommands.skipped(before + 1) &&
                    p.skippedCommands.skipped(4999) && !p.skippedCommands.skipped(5000),
                "A skipped advance did not record the span of the commands it read.");
        p.advance(lines, blocks, 6000, 16, false, never, true);
        require(p.skippedCommands.spans.size() == 1, "A held skipped advance recorded an empty span.");
    }
    {
        // OG-556: ActorWalkTo / ActorRunTo (25 / 26) read while skipped are ScriptManager::moveObject (0x33ba06 /
        // 0x33bac0): the actor stands on the target with its rotation from the walk's time; a walk begun before the
        // skip, and a path walk (34 / 35, no skip branch), keep walking. CarDriveTo (52) read while skipped is moveObject
        // too (0x33ba96): the car takes the target's position and rotation.
        CityMissionCinematic scene;
        scene.durationMs = 9000;
        scene.placements = {CityCinematicPlacement{0, "Npc", {0, 0, 0}, {0, 0, 10}, true},
                            CityCinematicPlacement{0, "Early", {0, 0, 0}, {0, 0, 20}, true},
                            CityCinematicPlacement{0, "Path", {0, 0, 0}, {0, 0, 30}, true}};
        const auto walk = [](uint32_t start, const char* actor, bool path) {
            CityCinematicWalk travel{start, 0, actor, {0, 0, 0}, {1000, 0, 0}};
            travel.destinations = {{1000, 0, 0}};
            travel.speedCmPerMs = 0.1f;
            travel.followsPath = path;
            travel.targetRotationDegrees = {0, 0, 90};
            travel.targetTransformation = true;
            travel.targetMaterial = 3;
            travel.targetTriangle = 7;
            arriveCityCinematicWalk(travel, false);
            return CityMissionCinematic::Motion{travel, {}};
        };
        scene.motions = {walk(2000, "Npc", false), walk(200, "Early", false), walk(2000, "Path", true)};
        scene.motions[2].travel.waypoints.clear();
        CityCinematicSkips skips;
        skips.spans.emplace_back(500., 4999.9);
        const auto& npc = scene.motions[0].travel;
        require(npc.durationMs > 3000 && npc.to[0] < 1000.f, "OG-556 fixture: the walk did not end at its radius.");
        require(cityCinematicWalkSkipped(npc, &skips) && !cityCinematicWalkSkipped(npc, nullptr) &&
                    !cityCinematicWalkSkipped(scene.motions[1].travel, &skips) &&
                    !cityCinematicWalkSkipped(scene.motions[2].travel, &skips),
                "A walk read while skipped was not moveObject, or one begun before the skip / a path walk was.");
        require(cityCinematicTravelPosition(npc, 5000, &skips) == std::array<float, 3>{1000, 0, 0} &&
                    cityCinematicTravelPosition(npc, 1999, &skips) == std::array<float, 3>{0, 0, 0} &&
                    cityCinematicTravelPosition(npc, 5000, nullptr) == cityCinematicTravelPosition(npc, 5000),
                "A skipped walk's actor was not on moveObject's target from the walk's time.");
        auto placement = scene.placements[0];
        require(cityApplyCinematicMotion(placement, scene, 9000, &skips) &&
                    placement.position == std::array<float, 3>{1000, 0, 0} &&
                    placement.rotationDegrees == std::array<float, 3>{0, 0, 90},
                "The scene-end placement of a skipped walk was not moveObject's target position and rotation.");
        auto early = scene.placements[1];
        require(cityApplyCinematicMotion(early, scene, 3000, &skips) &&
                    early.position == cityCinematicTravelPosition(scene.motions[1].travel, 3000) &&
                    early.position[0] > 0.f && early.position[0] < 1000.f && early.rotationDegrees[2] == 20.f,
                "A walk begun before the skip did not keep walking.");
        auto unskipped = scene.placements[0];
        require(cityApplyCinematicMotion(unskipped, scene, 5000, nullptr) &&
                    unskipped.position == cityCinematicTravelPosition(npc, 5000) && unskipped.position[0] < 1000.f &&
                    unskipped.rotationDegrees[2] == 10.f,
                "An unskipped walk's scene-end placement changed.");
        const auto teleport = citySkippedWalkTeleport(npc);
        require(teleport.playerTeleport && teleport.timeMs == 2000 && teleport.position == npc.destinations.front() &&
                    teleport.rotationDegrees[2] == 90.f && teleport.targetMaterial == 3 && teleport.targetTriangle == 7,
                "A skipped Player walk's teleportTo target was not moveObject's target.");
        auto actorTarget = npc;
        actorTarget.targetTransformation = false;
        bool unbound = false;
        try {
            citySkippedWalkTeleport(actorTarget);
        } catch (const RetailScriptError&) {
            unbound = true;
        }
        require(unbound, "A skipped walk to an actor target invented a Transformation's GetMatID / GetTriID.");

        scene.vehicleDrives = {CityMissionCinematic::VehicleDrive{2000, "Car", {1000, 0, 0}, 0.1f, {0, 0, 45}}};
        const auto terrain = flatTerrain();
        const CityVehiclePose initial{{0, 0, 0}, 180};
        const auto driven = cityCinematicVehiclePose(scene, "Car", initial, terrain, 3000);
        const auto skipped = cityCinematicVehiclePose(scene, "Car", initial, terrain, 3000, &skips);
        require(driven && std::abs(driven->position[0] - 100.f) < 0.01f && skipped && skipped->position[0] == 1000.f &&
                    skipped->position[1] == 0.f && skipped->yaw == 45.f && skipped->wheelTravel == initial.wheelTravel,
                "A CarDriveTo read while skipped did not place the car on its target with the target's rotation.");
    }
    std::cout << "  OG-541 skipped mission cinematic: section run to its 16, held 15, no skipped PlaySfx / PlayMusic, "
                 "3 / 0; OG-556 moveObject for skipped walks / drives.\n";
}

// OG-539: the timeline cinematics' bars span. CityPlayback's blocks (CityTimelineBlock) hold the clock at a CinematicStart
// (15) / CinematicEnd (16) until ScriptManager +16 releases them (cityTimelineBlockReleased: 2 / 0), as Script::execute
// asks the blocking command again each update (0x33b62c / 0x33b3f4); cityTimelineBlocks gives a scene's 15 / 16 (a 16 at
// the end when none was recorded); cityTimelineCinematicStates with the span gives 3 alone at the 16 (the bar switch
// gives 0). A heap fixture runs them with retailScriptManagerCinematicBarsStep over an AnimObject of the
// cinematics_hud.bsprite bar animations' length (1 aframe of 3 ticks, frameStep 0.5: IsAnimOver 0x349444 after 6
// updates), at GameLoop FramePerSecond 60 in 16 ms frames.
void verifyCityTimelineBars()
{
    using Blocks = std::vector<CityTimelineBlock>;
    const auto never = [](size_t) -> std::optional<double> { return std::nullopt; };
    const auto always = [](size_t) -> std::optional<double> { return 0.; };
    {
        // A 15 at 400 ms before a Dialog at 400 ms, a 16 at 1000 ms after a Dialog at 1000 ms.
        const std::vector<CityDialogue> lines{{400, 0, "", "a"}, {1000, 0, "", "b"}};
        const Blocks blocks{{400, false}, {1000, true}};
        auto playback = std::make_unique<CityPlayback>();
        auto& p = *playback;
        for (int frame = 0; frame < 30 && !p.heldBlock; ++frame) p.advance(lines, blocks, 1500, 16, false, never);
        require(p.heldBlock == 0u && p.elapsedMs < 400 && p.elapsedMs > 399.99 && !p.activeDialogue && p.nextBlock == 1,
                "The timeline did not hold just below its CinematicStart before the Dialog at its time.");
        const auto held = p.elapsedMs;
        for (int frame = 0; frame < 10; ++frame) p.advance(lines, blocks, 1500, 16, true, never);
        require(p.elapsedMs == held && p.heldBlock == 0u && !p.activeDialogue,
                "The timeline ran past its CinematicStart while +16 was not 2.");
        p.advance(lines, blocks, 1500, 16, false, always);
        require(!p.heldBlock && p.elapsedMs == 400 && p.activeDialogue == 0u,
                "The CinematicStart's release did not run the Dialog at its time in the same update with no time spent.");
        p.advance(lines, blocks, 1500, 16, true, never); // the press clears it, no time spent
        require(!p.activeDialogue && p.elapsedMs == 400, "The Dialog press spent time.");
        for (int frame = 0; frame < 60 && !p.activeDialogue; ++frame) p.advance(lines, blocks, 1500, 16, false, never);
        require(p.activeDialogue == 1u && p.elapsedMs == 1000 && !p.heldBlock,
                "The Dialog before the CinematicEnd at its time did not run first.");
        p.advance(lines, blocks, 1500, 16, true, never);
        require(p.heldBlock == 1u && p.elapsedMs == 1000 && !p.activeDialogue,
                "The CinematicEnd after a Dialog at its time did not hold at its time.");
        p.advance(lines, blocks, 1500, 16, false, never);
        require(p.elapsedMs == 1000 && p.heldBlock == 1u, "The timeline ran past its CinematicEnd while +16 was not 0.");
        p.advance(lines, blocks, 1500, 100, false, [](size_t) -> std::optional<double> { return 30.; });
        require(!p.heldBlock && p.elapsedMs == 1030,
                "The CinematicEnd's release did not go on with the frame time left after the releasing update.");
        p.advance(lines, blocks, 1500, 100, false, never);
        require(p.elapsedMs == 1130, "The timeline did not go on after its CinematicEnd.");
    }
    {
        // A 15 at the scene's start holds at 0; the release order is by index (0: State2, 1: State0).
        auto playback = std::make_unique<CityPlayback>();
        auto& p = *playback;
        const Blocks blocks{{0, false}, {500, true}};
        p.advance({}, blocks, 500, 16, false, never);
        require(p.heldBlock == 0u && p.elapsedMs == 0, "A CinematicStart at time 0 was not held at 0.");
        require(cityTimelineBlockReleased(2, 0) && !cityTimelineBlockReleased(1, 0) && !cityTimelineBlockReleased(0, 0) &&
                    cityTimelineBlockReleased(0, 1) && !cityTimelineBlockReleased(3, 1) &&
                    !cityTimelineBlockReleased(2, 1),
                "cityTimelineBlockReleased did not wait for State2 / State0.");
        bool refused = false;
        try {
            cityTimelineBlockReleased(0, 2);
        } catch (const std::logic_error&) {
            refused = true;
        }
        require(refused, "A third timeline block was not refused.");
    }
    {
        // cityTimelineBlocks: none without a 15; a 15 without a recorded 16 ends at the scene's end; a 16 alone throws.
        CityMissionCinematic scene;
        scene.durationMs = 3000;
        require(cityTimelineBlocks(scene).empty(), "A scene without a CinematicStart had blocks.");
        scene.cinematicStart = CityMissionCinematic::CinematicCommand{200};
        auto blocks = cityTimelineBlocks(scene);
        require(blocks.size() == 2 && blocks[0].timeMs == 200 && !blocks[0].afterDialogue && blocks[1].timeMs == 3000 &&
                    blocks[1].afterDialogue,
                "A scene without a recorded CinematicEnd did not end its span at its end.");
        scene.cinematicEnd = CityMissionCinematic::CinematicCommand{2500};
        blocks = cityTimelineBlocks(scene);
        require(blocks[1].timeMs == 2500, "A scene's CinematicEnd was not its block.");
        scene.cinematicStart.reset();
        bool refused = false;
        try {
            cityTimelineBlocks(scene);
        } catch (const std::logic_error&) {
            refused = true;
        }
        require(refused, "A CinematicEnd without a CinematicStart was not refused.");
    }
    {
        // CityPayphonePlayback: a playback not advanced yet counts as one with its blocks (the scene's first frame
        // presents it before its first advance); one first advanced without them (the smoke fixtures) goes on without
        // them, and one advanced with them refuses to go on without.
        CityMissionCinematic scene;
        scene.durationMs = 1000;
        scene.cinematicStart = CityMissionCinematic::CinematicCommand{0};
        const auto audio = [](const CityAudioCue&) {};
        auto fresh = std::make_unique<CityPayphonePlayback>();
        require(fresh->usesBlocks() && !fresh->blockReached(0), "A fresh playback did not count as one with its blocks.");
        fresh->advance(scene, 16, false, audio, never);
        require(fresh->usesBlocks() && fresh->heldBlock() == 0u && fresh->elapsedMs() == 0,
                "A CinematicStart at time 0 did not hold the scene.");
        bool refused = false;
        try {
            fresh->advance(scene, 16, false, audio);
        } catch (const std::logic_error&) {
            refused = true;
        }
        require(refused, "A playback with its blocks went on without them.");
        auto fixture = std::make_unique<CityPayphonePlayback>();
        fixture->advance(scene, 16, false, audio);
        fixture->advance(scene, 16, false, audio, never);
        require(!fixture->usesBlocks() && !fixture->heldBlock() && fixture->elapsedMs() == 32,
                "A fixture playback advanced without its blocks took them up.");
    }
    {
        // With the span the 16 gives 3 alone; without it 3, 0 (the OPENGANGSTAR_OG539_NO_BARS_SPAN diagnostic).
        int a = 0;
        CityTimelineCinematicPhase phase;
        require(cityTimelineCinematicStates(0, phase, &a, true, false, true) == std::vector<int32_t>{1},
                "The span's CinematicStart was not 1.");
        require(cityTimelineCinematicStates(2, phase, &a, true, true, true) == std::vector<int32_t>{3},
                "The span's CinematicEnd was not 3 alone.");
        require(cityTimelineCinematicStates(3, phase, &a, true, true, true).empty(),
                "The span's CinematicEnd repeated or stored the bar switch's 0.");
        CityTimelineCinematicPhase plain;
        cityTimelineCinematicStates(0, plain, &a, true, false, false);
        require(cityTimelineCinematicStates(2, plain, &a, true, true, false) == std::vector<int32_t>({3, 0}),
                "Without the span the CinematicEnd was not 3, 0.");
    }
    {
        // The frame loop: 16 ms frames; ScriptManager::update's bar switch at each 16.7 ms retail update before the
        // frame's timeline advance, the states after it.
        struct World {
            int32_t state = 0, animation = -1;
            float frame = 0;
            std::vector<int32_t> stores;
            int32_t cinematicState() { return state; }
            void setManagerState(int32_t s) { state = s, stores.push_back(s); }
            void setBarsAnimation(int32_t a)
            {
                if (a != animation) animation = a, frame = 0; // AnimObject::SetAnim restarts on a new id
            }
            int32_t barsAnimation() { return animation; }
            bool barsAnimationOver() { return frame + 0.5f >= 3; } // IsAnimOver: duration 3, frameStep 0.5, speed 1
            void updateBars(int32_t) { frame += 0.5f; }
        };
        auto owned = std::make_unique<World>();
        auto& world = *owned;
        const std::vector<CityDialogue> lines{{400, 1000, "", "a"}};
        const Blocks blocks{{400, false}, {1600, true}};
        auto playback = std::make_unique<CityPlayback>();
        auto& p = *playback;
        CityTimelineCinematicPhase phase;
        int scene = 0;
        double retailMs = 0;
        int updates = 0, state1Updates = 0, state3Updates = 0;
        std::optional<double> releasedStart, releasedEnd;
        for (int frame = 0; frame < 400; ++frame) {
            retailMs += 16;
            while (retailMs >= 1000. / 60) {
                retailMs -= 1000. / 60;
                ++updates;
                if (world.state >= 1 && world.state <= 3) {
                    if (world.state == 1) ++state1Updates;
                    if (world.state == 3) ++state3Updates;
                    retailScriptManagerCinematicBarsStep(world, 1, 0, 16);
                }
            }
            const bool startHeld = p.heldBlock == 0u, endHeld = p.heldBlock == 1u;
            p.advance(lines, blocks, 2000, 16, false, [&](size_t index) -> std::optional<double> {
                if (!cityTimelineBlockReleased(world.state, index)) return std::nullopt;
                return 0.;
            });
            if (startHeld && !p.heldBlock) releasedStart = p.elapsedMs;
            if (endHeld && !p.heldBlock) releasedEnd = p.elapsedMs;
            for (const auto s :
                 cityTimelineCinematicStates(world.state, phase, &scene, p.nextBlock > 0, p.nextBlock > 1, true))
                world.setManagerState(s);
            if (p.elapsedMs >= 2000) break;
        }
        require(world.stores == std::vector<int32_t>({1, 2, 3, 0}),
                "The span did not run 1, 2 (bars down), 3, 0 (bars up).");
        require(state1Updates == 6 && state3Updates == 6,
                "The bar switch did not run 6 retail updates in State1 and in State3 (IsAnimOver at duration 3).");
        require(releasedStart == 400. && releasedEnd == 1600.,
                "The commands after the 15 / 16 did not run from their time once released.");
        require(world.animation == 1, "The bars did not end on the +84 bars-up animation.");
    }
    std::cout << "  OG-539 timeline cinematic bars span: blocks held until State2 / State0, 6 retail updates each.\n";
}

// OG-506: CControlManager::enterCar 0x32d38d's CHudManager statements (cityControlManagerEnterCarHud: the radio toggle
// from Vehicle +344 bit 23 at 0x32d3c8, then CHudManager::driving at 0x32d3dc) and CarBar::update 0x327735
// (cityCarBarUpdate: GetPlayer, flags240 0x400, getVehicle, then fillLeft = w - w * health / max with C division), over
// heap fixtures that log every call and a real RetailHudBar.
void verifyCityDrivingHud()
{
    using Calls = std::vector<std::string>;
    struct EnterCar {
        bool radio = true;
        Calls calls;
        bool vehicleRadioOn() { return calls.push_back("Vehicle +344 & 0x800000"), radio; }
        void setRadioToggle(bool t) { calls.push_back(t ? "toggled 1" : "toggled 0"); }
        void hudDriving() { calls.push_back("CHudManager::driving"); }
    };
    for (const bool radio : {true, false}) {
        auto world = std::make_unique<EnterCar>();
        world->radio = radio;
        cityControlManagerEnterCarHud(*world);
        require(world->calls == Calls{"Vehicle +344 & 0x800000", radio ? "toggled 1" : "toggled 0", "CHudManager::driving"},
                "CControlManager::enterCar's radio toggle and CHudManager::driving did not run in order.");
    }

    struct Car {
        int32_t health = 0, maxHealth = 0;
    };
    struct CarBarWorld {
        RetailHudBar* bar = nullptr;
        bool player = true, seat = true;
        const Car* car = nullptr;
        int zero = 0;
        bool playerPresent() const { return player; }
        bool seatFlag() const { return seat; }
        const Car* vehicle() const { return car; }
        RetailHudBar& carBar() { return *bar; }
        void zeroMaxHealth() { ++zero; }
    };
    // CarBar(sprite, 112, 113, 114): Gauge's fillWidth is the background frame's first module width (171 in huds), from a
    // sprite whose frame 112's first part is a 171-wide module.
    auto sprite = std::make_unique<RetailSprite>();
    sprite->modules.push_back({0, 0, 0, 171, 9});
    sprite->parts.push_back({0, 0, 0, 0, 0});
    sprite->frames.resize(115, RetailSpriteFrame{0, 1, {}, {}});
    auto bar = std::make_unique<RetailHudBar>(*sprite, 112, 113, 114);
    require(bar->fillWidth == 171 && !bar->isVisible(), "CarBar's Gauge ctor did not take the background module width.");
    auto car = std::make_unique<Car>(Car{1000, 1000});
    auto world = std::make_unique<CarBarWorld>();
    world->bar = bar.get();
    world->car = car.get();
    const auto update = [&](int32_t health, int32_t maxHealth) {
        car->health = health;
        car->maxHealth = maxHealth;
        cityCarBarUpdate(*world);
        return bar->fillLeft;
    };
    require(update(1000, 1000) == 0 && update(500, 1000) == 86 && update(1, 1000) == 171 - 171 / 1000 &&
            update(0, 1000) == 171 && update(-10, 1000) == 171 - (171 * -10) / 1000 && update(300, 700) == 171 - 51300 / 700,
            "CarBar::update did not store fillWidth - fillWidth * health / max (C division).");
    bar->fillLeft = 42;
    world->player = false;
    require(update(0, 1000) == 42, "CarBar::update changed the fill without PlayerTest::GetPlayer.");
    world->player = true;
    world->seat = false;
    require(update(0, 1000) == 42, "CarBar::update changed the fill without flags240 0x400.");
    world->seat = true;
    world->car = nullptr;
    require(update(0, 1000) == 42, "CarBar::update changed the fill without a vehicle.");
    world->car = car.get();
    require(update(0, 0) == 42 && world->zero == 1, "CarBar::update divided by a zero maximum health uncounted.");
    // CarBar::draw2d 0x3279b5 over the updated fill: hidden draws nothing, visible paints 112, 113 clipped, 114.
    update(250, 1000);
    RetailHudDrawList out;
    bar->drawCarBar(true, false, out);
    require(out.empty(), "A hidden CarBar drew.");
    bar->flags |= 1;
    bar->drawCarBar(true, false, out);
    require(out.size() == 3 && out[0].frame == 112 && out[1].frame == 113 && out[1].clip == std::array<int32_t, 4>{171 - 171 * 250 / 1000, 0, -1, -1} &&
                out[2].frame == 114,
            "CarBar::draw2d did not paint the background, the clipped fill and the overlay.");
    std::cout << "  OG-506 CityRender driving HUD: enterCar radio toggle / driving, CarBar update and draw.\n";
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

// OG-458: script 33's wait race end (104, 0x339f64) after a lost race (CityPlayback::failLostRace): setText(12, -1),
// Race::reset and ScriptManager::missionFail every tick. Mission::fail 0x335d8d fails only a running Mission
// (state 4 -> 6, failures + 1; the next ScriptManager::update's s_failure 1 pushes GSFailure); in any other state
// it only unloads the sounds (0x335daa), so no failure (and no failure screen or retry) follows, every tick.
void verifyLostRaceFailure()
{
    const auto opening = heapOpening([] { return CityOpening{}; });
    const auto lost = [](CityPlayback& playback, int rank) {
        playback.script33Race.emplace(CityVehiclePose{});
        playback.script33Race->finished = true;
        playback.script33Race->rank = rank;
    };
    {
        // A running Mission: the first tick fails it (state 6) and reports the failure; later ticks see the
        // failure (the GSFailure pauses the ScriptManager) and do nothing.
        auto playback = std::make_unique<CityPlayback>();
        auto mission = std::make_unique<PlaybackMission>(*playback, *opening);
        mission->play();
        lost(*playback, 2);
        require(playback->failLostRace(mission->mission, *mission) && playback->missionFailure == -1 &&
                    playback->missionFailureCount == 1 && mission->mission.getState() == 6 &&
                    mission->mission.failureCount() == 1 && mission->unloadedSounds == 1,
                "A lost race did not fail the running Mission.");
        require(!playback->failLostRace(mission->mission, *mission) && mission->unloadedSounds == 1 &&
                    playback->missionFailureCount == 1,
                "A lost race failed the Mission again after its failure.");
    }
    {
        // An idle Mission (not in state 4): Mission::fail unloads the sounds and changes nothing else, every tick.
        auto playback = std::make_unique<CityPlayback>();
        auto mission = std::make_unique<PlaybackMission>(*playback, *opening);
        lost(*playback, 2);
        for (int tick = 0; tick < 3; ++tick)
            require(!playback->failLostRace(mission->mission, *mission), "A lost race failed an idle Mission.");
        require(!playback->missionFailure && playback->missionFailureCount == 0 && mission->mission.getState() == 0 &&
                    mission->mission.failureCount() == 0 && mission->unloadedSounds == 3,
                "A lost race with an idle Mission did not only unload the sounds on every tick.");
    }
    {
        // A won race and a race still running do not reach the failing branch.
        auto playback = std::make_unique<CityPlayback>();
        auto mission = std::make_unique<PlaybackMission>(*playback, *opening);
        mission->play();
        lost(*playback, 1);
        require(!playback->failLostRace(mission->mission, *mission), "A won race failed the Mission.");
        playback->script33Race->rank = 2;
        playback->script33Race->finished = false;
        require(!playback->failLostRace(mission->mission, *mission) && mission->unloadedSounds == 0 &&
                    mission->mission.getState() == 4,
                "A race still running failed the Mission.");
    }
}

// OG-460: GSFailure::draw2d's text 5 is Mission::failureCause 0x335c9d (+232) for a 0x304d failure
// (RetailGSFailure::reasonText, which presentCity hands to MenuManager slot 5). Mission::update's failing condition
// stores the condition's cause before Mission::fail; Mission::start clears it to -1, and Mission::fail itself (a
// lost race's ScriptManager::missionFail) stores none, so a lost race after a MissionStart has no reason line.
void verifyFailureReason()
{
    const auto opening = heapOpening([] { return CityOpening{}; });
    {
        auto playback = std::make_unique<CityPlayback>();
        auto mission = std::make_unique<PlaybackMission>(*playback, *opening);
        playback->player = CityPlayerPose{{0, 0, 0}, 0}; // the conditions' frame needs a player position
        mission->play();
        require(mission->mission.failureCause() == -1, "Mission::start did not clear the failure cause.");
        require(retailMissionRegisterCondition(mission->mission, playback->missionConditions,
                                               RetailBeQuick(16), "", 0x3051),
                "Could not register the failing timer condition.");
        for (int step = 0; step < 4 && mission->mission.getState() == 4; ++step) mission->update(16);
        require(mission->mission.getState() == 6 && mission->mission.failureCause() == 0x3051 &&
                    playback->missionFailure == 0x3051,
                "A failing condition did not leave its cause as Mission::failureCause.");
        // The retry's MissionStart clears it again; the lost race then fails with no cause.
        mission->retry();
        require(mission->mission.failureCause() == -1, "The retry's Mission::start kept the old failure cause.");
        playback->missionFailure.reset();
        playback->script33Race.emplace(CityVehiclePose{});
        playback->script33Race->finished = true;
        playback->script33Race->rank = 0;
        require(playback->failLostRace(mission->mission, *mission) && mission->mission.getState() == 6 &&
                    mission->mission.failureCause() == -1,
                "A lost race stored a failure cause.");
    }
}

// OG-462: GSFailure's press only pops the failure screen; the next ScriptManager::update's rewind (rewindFailedAttempt)
// rewinds the attempt. In a scripted mission (nextMissionVehicleActive) nothing is rebuilt: the player, the cash, the
// paid missions and the health stay, and Script::rewind 0x3399f1 keeps the script's car only for a player seated in it
// (+4 |= 0x400 at 0x339c32), else disables it (Vehicle::disable, vt+0x78 at 0x339afa).
void verifyRetryRewind()
{
    const auto opening = heapOpening([] { return CityOpening{}; });
    for (const bool seated : {false, true}) {
        auto playback = std::make_unique<CityPlayback>();
        auto mission = std::make_unique<PlaybackMission>(*playback, *opening);
        playback->player = CityPlayerPose{{120, -40, 3}, 30};
        playback->vehicle.emplace();
        playback->vehicle->occupied = seated;
        playback->nextMissionVehicleActive = playback->nextMissionVehicleAcquired = true;
        playback->playerCash = 777;
        playback->openingMissionsPaid[10] = true;
        playback->playerHealth = 120;
        playback->missionFailure = -1;
        playback->missionFailureCount = 1;
        require(!playback->rewindFailedAttempt(*opening, mission->mission, *mission, seated),
                "A failure was rewound before GSFailure's press.");
        require(!playback->acknowledgeFailure(999, true) && !playback->failureAcknowledged,
                "GSFailure took the press before its 1000 ms timer.");
        require(playback->acknowledgeFailure(1, true) && playback->failureAcknowledged && playback->missionFailure &&
                    playback->vehicle && playback->nextMissionVehicleAcquired,
                "GSFailure's press rewound the attempt instead of only popping the failure screen.");
        require(!playback->acknowledgeFailure(16, true), "A second press was taken after GSFailure was popped.");
        require(playback->rewindFailedAttempt(*opening, mission->mission, *mission, seated) &&
                    !playback->missionFailure && !playback->failureAcknowledged && playback->failureElapsedMs == 0,
                "The rewind did not end the failed attempt.");
        require(playback->vehicle.has_value() == seated,
                seated ? "The rewind disabled the car the player is seated in (Script::rewind keeps it)."
                       : "The rewind kept the script's car the player is not seated in (Script::rewind disables it).");
        // OG-495 review: the kept car carries +4 0x400 (0x339c32) until a new pose (its next Enable).
        require(!seated || playback->vehicle->rewindKept, "The car Script::rewind kept has no +4 0x400 (rewindKept).");
        require(playback->player && playback->player->position == std::array<float, 3>{120, -40, 3} &&
                    playback->playerCash == 777 && playback->openingMissionsPaid[10] && playback->playerHealth == 120 &&
                    playback->missionFailureCount == 1 && !playback->nextMissionVehicleAcquired &&
                    playback->nextMissionVehicleActive,
                "The scripted mission's rewind moved the player or reset the cash, the paid missions or the health.");
        require(!playback->rewindFailedAttempt(*opening, mission->mission, *mission, seated),
                "The rewind ran twice for one failure.");
    }
    {
        // The opening's rebuild (the rewound opening script) keeps the cash and the paid missions as well.
        auto playback = std::make_unique<CityPlayback>();
        auto mission = std::make_unique<PlaybackMission>(*playback, *opening);
        playback->player = CityPlayerPose{{1, 2, 3}, 0};
        playback->vehicle.emplace();
        playback->playerCash = 55;
        playback->openingMissionsPaid[0] = true;
        playback->missionFailure = -1;
        playback->missionFailureCount = 2;
        require(playback->acknowledgeFailure(1000, true) &&
                    playback->rewindFailedAttempt(*opening, mission->mission, *mission, true) && !playback->vehicle &&
                    !playback->player && playback->playerCash == 55 && playback->openingMissionsPaid[0] &&
                    playback->missionFailureCount == 2 && !playback->missionFailure,
                "The opening rebuild lost the cash or the paid missions, or kept the failed attempt.");
    }
    for (const bool seated : {false, true}) {
        // OG-561: rewindRunningScripts 0x33ec05 outside a mission attempt (the route's main script at its entrance
        // WaitCheckpoint): no rebuild and no Script::rewind car disable; only the acknowledged failure ends.
        auto playback = std::make_unique<CityPlayback>();
        auto mission = std::make_unique<PlaybackMission>(*playback, *opening);
        playback->player = CityPlayerPose{{-25132, -26798, -10}, 90};
        playback->vehicle.emplace();
        playback->vehicle->occupied = seated;
        playback->nextMissionVehicleActive = true;
        playback->playerCash = 4875;
        playback->openingMissionsPaid[1] = true;
        playback->playerHealth = 300;
        playback->missionFailure = -1;
        playback->missionFailureCount = 1;
        require(!playback->rewindRunningScriptsOnly(mission->mission, *mission),
                "OG-561: a failure was rewound before GSFailure's press.");
        require(playback->acknowledgeFailure(1000, true) &&
                    playback->rewindRunningScriptsOnly(mission->mission, *mission) && !playback->missionFailure &&
                    !playback->failureAcknowledged && playback->failureElapsedMs == 0,
                "OG-561: the rewind outside an attempt did not end the failure.");
        require(playback->vehicle && playback->vehicle->occupied == seated && !playback->vehicle->rewindKept &&
                    playback->player && playback->player->position == std::array<float, 3>{-25132, -26798, -10} &&
                    playback->playerCash == 4875 && playback->openingMissionsPaid[1] && playback->playerHealth == 300 &&
                    playback->missionFailureCount == 1 && playback->nextMissionVehicleActive,
                "OG-561: the rewind outside an attempt rebuilt the playback, dropped the car or moved the player.");
        require(!playback->rewindRunningScriptsOnly(mission->mission, *mission),
                "OG-561: the rewind outside an attempt ran twice for one failure.");
    }
}

} // namespace city_collision

namespace city_collision {

// OG-466: Script::rewind 0x3399f1's keep test (cityRewindKeepsPlayerCar, behind cityRewindPlayerSeatedInCar), in its
// order: not Vehicle::isDead 0x307b71 (+920 health > 0, 0x339be2), PlayerTest::getVehicle is the car (0x339c04),
// flags240 & 0x400 (0x339c1a), Character::getVehicle set (0x339c26). A dead car goes to Vehicle::disable even under a
// seated player (the burning car a ProtectCar failure leaves); without the player car clips the occupancy is the state.
void verifyRetrySeatTest()
{
    {
        // Without the clips (no native PlayerTest).
        auto car = std::make_unique<std::optional<CityVehiclePose>>();
        require(!cityRewindKeepsPlayerCar(*car, nullptr, false), "Script::rewind kept a car that does not exist.");
        car->emplace();
        (*car)->occupied = true;
        (*car)->health = 1;
        require(cityRewindKeepsPlayerCar(*car, nullptr, false),
                "Script::rewind disabled the live car the player is seated in (no clips).");
        (*car)->health = 0;
        require(!cityRewindKeepsPlayerCar(*car, nullptr, false),
                "Script::rewind kept a dead car (Vehicle::isDead, +920 <= 0) under a seated player (no clips).");
        (*car)->health = -25;
        require(!cityRewindKeepsPlayerCar(*car, nullptr, false), "Script::rewind kept a car below 0 health (no clips).");
        (*car)->health = 80;
        (*car)->occupied = false;
        require(!cityRewindKeepsPlayerCar(*car, nullptr, false),
                "Script::rewind kept a live car the player is not seated in (no clips).");
    }
    {
        // With the clips: the native PlayerTest's seat bit and vehicle word.
        auto car = std::make_unique<std::optional<CityVehiclePose>>(CityVehiclePose{});
        auto player = std::make_unique<RetailPlayer>();
        (*car)->health = 80;
        (*car)->occupied = false; // the clips' state is the PlayerTest, not the pose
        player->flags240 = RetailPlayer::inVehicleFlag;
        player->vehicle = RetailPlayerObjectWord(1);
        require(cityRewindKeepsPlayerCar(*car, player.get(), true),
                "Script::rewind disabled the live car the player is seated in (clips).");
        require(!cityRewindKeepsPlayerCar(*car, player.get(), false),
                "Script::rewind kept a car that is not PlayerTest::getVehicle (clips).");
        (*car)->health = 0;
        require(!cityRewindKeepsPlayerCar(*car, player.get(), true),
                "Script::rewind kept a dead car (Vehicle::isDead) under a seated player (clips).");
        (*car)->health = 80;
        player->flags240 = 0;
        require(!cityRewindKeepsPlayerCar(*car, player.get(), true),
                "Script::rewind kept a car without the 0x400 seat bit (mid-exit, clips).");
        player->flags240 = RetailPlayer::inVehicleFlag;
        player->vehicle = RetailPlayerObjectWord{};
        require(!cityRewindKeepsPlayerCar(*car, player.get(), true),
                "Script::rewind kept a car without the Character vehicle word (clips).");
    }
    {
        // GSFailure::update's camera test (0x2e21c4..0x2e21e2, cityFailureCameraSeated): the seat bit and the vehicle
        // word only; a dead car under a seated player still gets enterMode(2, ...).
        auto car = std::make_unique<std::optional<CityVehiclePose>>();
        require(!cityFailureCameraSeated(*car, nullptr), "GSFailure's camera followed a car that does not exist.");
        car->emplace();
        (*car)->health = 0;
        (*car)->occupied = true;
        require(cityFailureCameraSeated(*car, nullptr),
                "GSFailure's camera test read Vehicle::isDead (no clips): a seated player gets enterMode(2).");
        (*car)->occupied = false;
        require(!cityFailureCameraSeated(*car, nullptr), "GSFailure's camera followed an empty car (no clips).");
        auto player = std::make_unique<RetailPlayer>();
        player->flags240 = RetailPlayer::inVehicleFlag;
        player->vehicle = RetailPlayerObjectWord(1);
        require(cityFailureCameraSeated(*car, player.get()),
                "GSFailure's camera test read Vehicle::isDead or the pose (clips): seat bit and word give enterMode(2).");
        player->flags240 = 0;
        require(!cityFailureCameraSeated(*car, player.get()), "GSFailure's camera test ignored the 0x400 seat bit.");
        player->flags240 = RetailPlayer::inVehicleFlag;
        player->vehicle = RetailPlayerObjectWord{};
        require(!cityFailureCameraSeated(*car, player.get()),
                "GSFailure's camera test ignored the Character vehicle word.");
    }
}

// OG-466: GSFailure::dtor 0x2e1f65's playback statements (CityPlayback::failureScreenDestroyed): CControlManager::unlock
// (0x2e1fc2), then PlayerTest::Stop 0x301a3d (0x2e1fce): Character::Stop ends the walk, Vehicle::Stop on the Character
// vehicle word's car (0x301a4a..0x301a52) and _SetTarget(NULL, false) (0x301a68) drops the fight lock.
// OG-468: PlayerTest::Respawn 0x304ac4..0x304b7a: the first list-2 metatype-125 object is taken, a later one only when
// its squared distance (dx * dx + dy * dy) + dz * dz is strictly less; an empty list skips teleportTo.
void verifyRespawnNearest()
{
    const auto at = [](std::array<float, 3> position) {
        CityCinematicPlacement target{};
        target.position = position;
        target.playerTeleport = true;
        return target;
    };
    require(!cityNearestRespawnTarget({}, {0, 0, 0}), "Respawn teleported without a metatype-125 object.");
    const std::vector<CityCinematicPlacement> tie{at({300, 0, 0}), at({0, 400, 0}), at({-300, 0, 0}), at({0, 0, 300})};
    require(cityNearestRespawnTarget(tie, {0, 0, 0}) == size_t{0}, "Respawn did not keep the first of equal distances.");
    const std::vector<CityCinematicPlacement> later{at({500, 0, 0}), at({0, 0, 499}), at({0, 499, 0})};
    require(cityNearestRespawnTarget(later, {0, 0, 0}) == size_t{1}, "Respawn did not take a strictly nearer later object.");
    // The z term counts: a marker below the player is farther than a level one at a smaller x/y distance.
    const std::vector<CityCinematicPlacement> height{at({0, 0, -1000}), at({900, 0, 0})};
    require(cityNearestRespawnTarget(height, {0, 0, 0}) == size_t{1}, "Respawn ignored the height difference.");
    std::cout << "PlayerTest::Respawn's nearest metatype-125 object: first wins, later only strictly nearer\n";
}

// OG-471: GSFailure::update's despawn after a death's Respawn (0x2e226e..0x2e229a) walks list 0 in Add order and
// despawns each object with LevelObject +4 bit 7 (LevelObject::OnSpawn 0x317818's 0x81): on CityRender's path the
// SpawnPoint objects, never a script-enabled fight NPC, the payphone attacker or the released production car.
void verifyFailureDespawnObjects()
{
    using Kind = CityListZeroObject::Kind;
    require(cityFailureDespawnObjects({}).empty(), "GSFailure's despawn found an object in an empty list 0.");
    const std::vector<CityListZeroObject> list{{7, Kind::spawnSlot, 3},       {2, Kind::fightOpponent, 0},
                                               {5, Kind::spawnSlot, 1},       {1, Kind::payphoneAttacker, 0},
                                               {5, Kind::spawnSlot, 4},       {9, Kind::releasedCar, 0},
                                               {3, Kind::spawnSlot, 0}};
    const auto despawned = cityFailureDespawnObjects(list);
    std::vector<size_t> slots;
    for (const auto& object : despawned) {
        require(object.kind == Kind::spawnSlot, "GSFailure's despawn took a list-0 object without +4 bit 7.");
        slots.push_back(object.index);
    }
    // Add order 3, 5, 5, 7; the two objects added at 5 keep the caller's order.
    require(slots == std::vector<size_t>{0, 1, 4, 3}, "GSFailure's despawn did not walk list 0 in Add order.");
    for (const auto kind : {Kind::fightOpponent, Kind::payphoneAttacker, Kind::releasedCar})
        require(!cityListZeroObjectSpawned({0, kind, 0}), "A script-enabled list-0 object carries +4 bit 7.");
    require(cityListZeroObjectSpawned({0, Kind::spawnSlot, 0}), "A SpawnPoint object lacks OnSpawn's +4 bit 7.");
    std::cout << "GSFailure's despawn after Respawn: the +4 bit 7 SpawnPoint objects, in list 0's Add order\n";
}

void verifyFailureScreenStop()
{
    for (const bool word : {true, false}) {
        auto playback = std::make_unique<CityPlayback>();
        playback->player = CityPlayerPose{{5, 6, 7}, 45};
        playback->player->walking = true;
        playback->vehicle.emplace();
        playback->vehicle->speed = 12.5f;
        playback->locoLockTarget = "aLoco_00";
        playback->controlLockWord = true;
        playback->failureScreenDestroyed(word);
        require(!playback->controlLockWord, "GSFailure::dtor did not unlock the controls (CControlManager::unlock).");
        require(!playback->player->walking, "GSFailure::dtor's PlayerTest::Stop did not end the walk (Character::Stop).");
        require(!playback->locoLockTarget,
                "GSFailure::dtor's PlayerTest::Stop kept the lock target (_SetTarget(NULL, false)).");
        require(playback->vehicle->speed == (word ? 0.f : 12.5f),
                word ? "PlayerTest::Stop did not stop the Character vehicle word's car (Vehicle::Stop)."
                     : "PlayerTest::Stop stopped a car the player does not hold (+0xc0 clear).");
        require(playback->player->position == std::array<float, 3>{5, 6, 7},
                "PlayerTest::Stop moved the player.");
    }
}

} // namespace city_collision
