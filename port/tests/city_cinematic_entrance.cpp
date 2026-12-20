// OG-180: the Player commands before each mission cinematic, derived at load from the retail
// scripts (CityMissionCinematic::entrance, city_assets CityScriptMap::sceneEntrance).
//
// Script::executeCommand (libsanangeles.so):
// - case 39 ActorGetOut, 0x33af0c: ScriptManager::findObject(name, false); for the Player
//   (PlayerTest::GetPlayer() + 4) the branch at 0x33bf8c reaches PlayerTest::stopDriving 0x304700
//   (r2 = 1), the exit; any other character calls Character::getOutOfVehicle(1, 0) 0x2f4eac.
// - case 99 StopObject, 0x33a280: ScriptManager::findObject(name, false), then LevelObject::Stop
//   through vtable +0x70 (PlayerTest::Stop 0x301a3c for the Player). It returns 1: no wait, no exit.
//
// Before OG-180 vulkan.cpp held two hand-written per-scene tables: OG-176's cinematicStartsSeated
// (removed in OG-178, the scenes below that start with the player still seated) and
// stopSeatedPlayerBefore (the scenes whose StopObject(Player) it issues), plus the inline list of
// fade-before-scene StopObject sites. This test checks that the derived entrance gives the same
// answers for every scene those tables named, and that the entrance follows the rule on the script
// data decoded independently by the Script VM decoder (decodeRetailScriptProgram).
//
// OG-291 pins the follow-ups: the per-site Player stops read the derived flag (their windows), the
// locoCooperIntro StopObject is the guard script's own 99, and script19Closing's stop is the
// WaitCheckpoint's (Checkpoint +96, read through buildRetailScriptObjectIndex), not a StopObject.
#include "city_assets.h"
#include "filesystem.h"
#include "retail_events.h"
#include "retail_mission.h"
#include "retail_script_vm.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

using Route = CityPostFightScene::MissionCheckpoint;
using Scenes = std::vector<std::pair<const char*, const CityMissionCinematic Route::*>>;

// Every mission cinematic of the route (city_assets.h MissionCheckpoint).
const Scenes& routeScenes()
{
    static const Scenes scenes = {
        {"cinematic", &Route::cinematic},
        {"pierCinematic", &Route::pierCinematic},
        {"weaponShopCinematic", &Route::weaponShopCinematic},
        {"lcClosingCinematic", &Route::lcClosingCinematic},
        {"postLcIntro", &Route::postLcIntro},
        {"postLcAmbush", &Route::postLcAmbush},
        {"postLcTail", &Route::postLcTail},
        {"postLcConfrontation", &Route::postLcConfrontation},
        {"postLcPhone", &Route::postLcPhone},
        {"postLcFightIntro", &Route::postLcFightIntro},
        {"locoNextIntro", &Route::locoNextIntro},
        {"locoCooperIntro", &Route::locoCooperIntro},
        {"cooperNextIntro", &Route::cooperNextIntro},
        {"cooperNextArrival", &Route::cooperNextArrival},
        {"cooperNextClosing", &Route::cooperNextClosing},
        {"brawlNextIntro", &Route::brawlNextIntro},
        {"basketballArrival", &Route::basketballArrival},
        {"basketballClosing", &Route::basketballClosing},
        {"postBasketballIntro", &Route::postBasketballIntro},
        {"postBasketballAmbush", &Route::postBasketballAmbush},
        {"postBasketballBriefing", &Route::postBasketballBriefing},
        {"repairArrival", &Route::repairArrival},
        {"deliveryClosing", &Route::deliveryClosing},
        {"elToroIntro", &Route::elToroIntro},
        {"elToroArrival", &Route::elToroArrival},
        {"elToroInterlude", &Route::elToroInterlude},
        {"elToroDeparture", &Route::elToroDeparture},
        {"elToroClosing", &Route::elToroClosing},
        {"vanMissionIntro", &Route::vanMissionIntro},
        {"vanBriefing", &Route::vanBriefing},
        {"vanArrival", &Route::vanArrival},
        {"vanReentryBriefing", &Route::vanReentryBriefing},
        {"vanSecondArrival", &Route::vanSecondArrival},
        {"vanProtectionApproach", &Route::vanProtectionApproach},
        {"vanHandshake", &Route::vanHandshake},
        {"vanHandshakeBriefing", &Route::vanHandshakeBriefing},
        {"vanThirdArrival", &Route::vanThirdArrival},
        {"vanPoliceReveal", &Route::vanPoliceReveal},
        {"vanEscapeDebrief", &Route::vanEscapeDebrief},
        {"vanFourthArrival", &Route::vanFourthArrival},
        {"vanClosing", &Route::vanClosing},
        {"script19Intro", &Route::script19Intro},
        {"script19Arrival", &Route::script19Arrival},
        {"script19Interlude", &Route::script19Interlude},
        {"script19SecondDebrief", &Route::script19SecondDebrief},
        {"script19Closing", &Route::script19Closing},
        {"script20Intro", &Route::script20Intro},
        {"script20Arrival", &Route::script20Arrival},
        {"script20Interlude", &Route::script20Interlude},
        {"script20Retreat", &Route::script20Retreat},
        {"script20Closing", &Route::script20Closing},
        {"script32Intro", &Route::script32Intro},
        {"script33Intro", &Route::script33Intro},
        {"script33RaceIntro", &Route::script33RaceIntro},
        {"script33Closing", &Route::script33Closing},
        {"script36Intro", &Route::script36Intro},
        {"script36Arrival", &Route::script36Arrival},
        {"script36Debrief", &Route::script36Debrief},
        {"script36Reinforcements", &Route::script36Reinforcements},
        {"script36Closing", &Route::script36Closing},
    };
    return scenes;
}

// OG-176 cinematicStartsSeated (vulkan.cpp before f6b177a): the scenes that start with the player
// still seated, with the retail commands it cited.
const std::vector<const char*> oldStartsSeated = {
    "vanHandshake",         // script 31 115-: MoveTo(Marker_C2M9P02) at 125
    "script20Interlude",    // script 20 96-: StopObject(Player), no MoveTo
    "script20Retreat",      // script 20 147-: MoveTo(Marker_C2M11P03A) at 156
    "script20Closing",      // script 20 226-229: StopObject(Player), Dialog
    "script19SecondDebrief",// script 19 85-88: StopObject(Player), Dialog
    "script36Debrief",      // script 36 147-177: StopObject(Player), no MoveTo
    "script36Closing",      // script 36 222-: MoveTo(Marker_Pedro_C3M2_03)
    "elToroInterlude",      // script 30 86-: MoveTo(Marker_C2M8P02)
    "elToroDeparture",      // script 30 121-: MoveTo(Marker_C2M8P03)
    "basketballClosing",    // script 28 52-75: no StopObject, no MoveTo
    "cooperNextClosing",    // script 27 84-: StopObject, MoveTo(Marker_C2M5P02)
    "script36Arrival",      // script 36 65-69: StopObject, MoveTo(..._C3M2_02)
    "script36Intro",        // script 36 0-11: StopObject, MoveTo(..._C3M2_01A)
    "script33Intro",        // script 33 0-5: StopObject, MoveTo(..._C3M1_01A)
};

// stopSeatedPlayerBefore's table (vulkan.cpp 2eaf46f): the scenes it stopped the Player for.
const std::set<std::string> oldStopBefore = {
    "script20Interlude", "script20Closing", "script19SecondDebrief", "script36Debrief",
    "cooperNextClosing", "script36Arrival", "script36Intro", "script33Intro",
};

// The pending scenes that start after a FadeOut (vulkan.cpp fadeBeforeScene, 2eaf46f) and the ones
// whose fade end issued stopCityObject(Player) there: briefing (script 29), script 19 arrival and
// interlude; script 20 arrival and script 32 intro have no StopObject.
const std::vector<std::pair<const char*, bool>> oldFadeStops = {
    {"postBasketballBriefing", true}, {"script19Arrival", true}, {"script19Interlude", true},
    {"script20Arrival", false}, {"script32Intro", false},
};

bool worldWait(int32_t opcode)
{
    // The Script VM's world waits (retailScriptOpcodes; 91 is the tagged-kill wait 0x33a470, 104
    // the race-end wait 0x339f64) and the cinematic end (16).
    for (const auto wait : {5, 16, 49, 64, 87, 88, 89, 90, 91, 101, 104, 105, 108, 116})
        if (opcode == wait) return true;
    return false;
}

bool sceneContent(const RetailScriptCommand& command)
{
    return worldWait(command.opcode) || command.opcode == 56 ||
           (command.opcode == 24 && command.text(2) == "Player");
}

void checkRule(const char* name, const CityMissionCinematic::ScriptEntrance& entrance,
               const std::vector<std::vector<RetailScriptCommand>>& scripts)
{
    const std::string scene = name;
    require(entrance.script < scripts.size(), scene + ": entrance script out of range");
    const auto& commands = scripts[entrance.script];
    require(entrance.firstCommand <= entrance.startCommand && entrance.startCommand <= entrance.lastCommand &&
                entrance.lastCommand < commands.size(),
            scene + ": entrance window out of range");
    // The window starts after a world wait (the scene's trigger), or at the script's start.
    require(entrance.firstCommand == 0 || worldWait(commands[entrance.firstCommand - 1].opcode),
            scene + ": entrance does not start after a world wait");
    // No world wait between the trigger and the scene's start, and the window ends at the first
    // Dialog, MoveTo(Player) or world wait at or after the start, or at the script's end.
    for (auto i = entrance.firstCommand; i < entrance.startCommand; ++i)
        require(!worldWait(commands[i].opcode), scene + ": entrance crosses a world wait at " + std::to_string(i));
    require(!worldWait(commands[entrance.startCommand].opcode) || entrance.startCommand + 1 == commands.size(),
            scene + ": scene starts at its trigger");
    for (auto i = entrance.startCommand; i < entrance.lastCommand; ++i)
        require(!sceneContent(commands[i]), scene + ": entrance crosses scene content at " + std::to_string(i));
    require(sceneContent(commands[entrance.lastCommand]) || entrance.lastCommand + 1 == commands.size(),
            scene + ": entrance does not end at scene content");
    bool getsOut = false, stopped = false;
    for (auto i = entrance.firstCommand; i <= entrance.lastCommand; ++i) {
        const auto& command = commands[i];
        if (command.opcode == 39 && command.text(1) == "Player") getsOut = true;
        if (command.opcode == 99 && command.text(1) == "Player") stopped = true;
    }
    require(getsOut == entrance.playerGetsOut, scene + ": derived ActorGetOut(Player) differs from the script");
    require(stopped == entrance.playerStopped, scene + ": derived StopObject(Player) differs from the script");
    // OG-540: the window's CinematicStart (15) and its first StopObject(Player) (99) and FadeOut (42), on the
    // independently decoded commands.
    std::optional<uint32_t> start, stop, fade;
    for (auto i = entrance.firstCommand; i <= entrance.lastCommand; ++i) {
        const auto& command = commands[i];
        if (command.opcode == 15) {
            require(!start, scene + ": two CinematicStart (15) commands in the entrance");
            start = i;
        }
        if (command.opcode == 99 && command.text(1) == "Player" && !stop) stop = i;
        if (command.opcode == 42 && !fade) fade = i;
    }
    require(start == entrance.cinematicStartCommand && stop == entrance.playerStopCommand &&
                fade == entrance.fadeOutCommand,
            scene + ": derived CinematicStart / StopObject(Player) / FadeOut indices differ from the script");
}

void testRetail(const char* root)
{
    ResourceFileSystem files(root);
    const auto program = loadCityScriptProgram(files);
    const auto scripts = decodeRetailScriptProgram(program);

    // ActorGetOut(Player) occurs only in scripts 5, 53, 59, 62 and 64 (none of them on the route).
    std::set<size_t> getOutScripts;
    for (size_t script = 0; script < scripts.size(); ++script)
        for (const auto& command : scripts[script])
            if (command.opcode == 39 && command.text(1) == "Player") getOutScripts.insert(script);
    require(getOutScripts == std::set<size_t>{5, 53, 59, 62, 64}, "retail ActorGetOut(Player) scripts changed");

    const auto city = loadCityAssets(files);
    CityAnimationLibraries libraries(files);
    const auto opening = loadCityOpening(files, city, RetailLanguage::english, libraries);
    require(opening.payphone && opening.payphone->postFight.nextCheckpoint, "retail route missing");
    const auto& route = *opening.payphone->postFight.nextCheckpoint;
    const auto entranceOf = [&](const std::string& name) -> const CityMissionCinematic::ScriptEntrance& {
        for (const auto& [sceneName, member] : routeScenes())
            if (name == sceneName) {
                const auto& entrance = (route.*member).entrance;
                require(entrance.has_value(), name + ": no derived script entrance");
                return *entrance;
            }
        throw std::runtime_error("unknown scene " + name);
    };

    size_t derived = 0, stopped = 0;
    for (const auto& [name, member] : routeScenes()) {
        const auto& entrance = (route.*member).entrance;
        if (!entrance) {
            std::cout << name << " no entrance\n";
            continue;
        }
        ++derived;
        checkRule(name, *entrance, scripts);
        require(!entrance->playerGetsOut, std::string(name) + ": ActorGetOut(Player) before a route scene");
        stopped += entrance->playerStopped;
        std::cout << name << " script " << entrance->script << ' ' << entrance->firstCommand << '/'
                  << entrance->startCommand << '-' << entrance->lastCommand << (entrance->playerStopped ? " StopObject(Player)" : "");
        const auto index = [](const std::optional<uint32_t>& command) {
            return command ? std::to_string(*command) : std::string("-");
        };
        std::cout << " 15@" << index(entrance->cinematicStartCommand) << " 99@" << index(entrance->playerStopCommand)
                  << " 42@" << index(entrance->fadeOutCommand) << '\n';
    }

    // cinematicStartsSeated: every scene it named starts seated (no ActorGetOut(Player)).
    for (const auto* name : oldStartsSeated) require(!entranceOf(name).playerGetsOut, std::string(name) + " seated");
    // stopSeatedPlayerBefore: the derived StopObject(Player) is the old table for every scene
    // that reaches it (the tagged-fight next scenes, script 20's closing, scripts 33 and 36).
    for (const auto* name : oldStartsSeated)
        require(entranceOf(name).playerStopped == (oldStopBefore.count(name) != 0),
                std::string(name) + ": derived StopObject(Player) differs from stopSeatedPlayerBefore");
    for (const auto& [name, stops] : oldFadeStops)
        require(entranceOf(name).playerStopped == stops,
                std::string(name) + ": derived StopObject(Player) differs from the fade-before-scene stop");

    // The windows of the scenes the old tables named: script, trigger + 1, scene start, end.
    const auto window = [&](const char* name, uint32_t script, uint32_t first, uint32_t start, uint32_t last) {
        const auto& entrance = entranceOf(name);
        require(entrance.script == script && entrance.firstCommand == first && entrance.startCommand == start &&
                    entrance.lastCommand == last,
                std::string(name) + " entrance " + std::to_string(entrance.script) + " " +
                    std::to_string(entrance.firstCommand) + "/" + std::to_string(entrance.startCommand) + "-" +
                    std::to_string(entrance.lastCommand));
    };
    window("vanHandshake", 31, 114, 115, 125);          // MoveTo(Marker_C2M9P02, Player) at 125
    window("script20Interlude", 20, 95, 98, 131);       // 96 cinematic start, 97 StopObject(Player)
    window("script20Retreat", 20, 146, 148, 156);       // MoveTo(Marker_C2M11P03A, Player) at 156
    window("script20Closing", 20, 225, 226, 228);       // 227 StopObject(Player), 228 Dialog
    window("script19SecondDebrief", 19, 81, 85, 87);    // 85 StopObject(Player), 87 Dialog
    window("script36Debrief", 36, 146, 148, 160);       // 147 StopObject(Player)
    window("script36Closing", 36, 220, 222, 223);       // MoveTo(Marker_Pedro_C3M2_03, Player) at 223
    window("elToroInterlude", 30, 85, 86, 89);          // MoveTo(Marker_C2M8P02, Player) at 89
    window("elToroDeparture", 30, 120, 121, 130);       // MoveTo(Marker_C2M8P03, Player) at 130
    window("basketballClosing", 28, 52, 54, 61);
    window("cooperNextClosing", 27, 80, 84, 90);        // 89 StopObject(Player), 90 MoveTo(Marker_C2M5P02)
    window("script36Arrival", 36, 66, 69, 69);          // 66 StopObject(Player), 69 MoveTo
    window("script36Intro", 36, 1, 4, 11);              // 1 StopObject(Player), 11 MoveTo
    window("script33Intro", 33, 1, 4, 5);               // 1 StopObject(Player), 5 MoveTo
    window("postBasketballBriefing", 29, 93, 96, 97);   // 93 cinematic start, 94 FadeOut, 95 StopObject(Player)
    window("script19Arrival", 19, 30, 33, 46);          // 32 StopObject(Player), 33 cinematic start
    window("script19Interlude", 19, 60, 63, 67);        // 62 StopObject(Player), 63 cinematic start
    window("script20Arrival", 20, 31, 32, 33);          // MoveTo(Marker_C2M11P01, Player) at 33
    window("script32Intro", 32, 2, 3, 3);               // MoveTo(Marker_Pedro_C3M0_01A, Player) at 3
    // OG-540: script 29 93-95 (briefing): CinematicStart, FadeOut 200, StopObject(Player), then the scene (96 FadeIn).
    {
        const auto& briefing = entranceOf("postBasketballBriefing");
        require(briefing.cinematicStartCommand == std::optional<uint32_t>{93} &&
                    briefing.fadeOutCommand == std::optional<uint32_t>{94} &&
                    briefing.playerStopCommand == std::optional<uint32_t>{95},
                "postBasketballBriefing: the 15 does not precede its pre-scene FadeOut and StopObject(Player)");
    }
    // OG-540: the scenes whose entrance StopObject(Player) follows their 15 (vulkan.cpp cityEntranceStopAfterStart:
    // the stop waits for the 15's bars span), and those whose 15 is read before the scene's first command and before a
    // pre-scene FadeOut or StopObject(Player) (cityCinematicStartBeforeEntrance: the 15 runs as the scene becomes
    // pending). Every other scene's pre-scene FadeOut / StopObject precedes its 15.
    std::set<std::string> stopAfterStart, startBeforeEntrance;
    for (const auto& [name, member] : routeScenes()) {
        const auto& entrance = (route.*member).entrance;
        if (!entrance || !entrance->cinematicStartCommand) continue;
        const auto start = *entrance->cinematicStartCommand;
        if (entrance->playerStopCommand && start < *entrance->playerStopCommand) stopAfterStart.insert(name);
        const auto preSceneAfter = [&](const std::optional<uint32_t>& command) {
            return command && *command > start && *command < entrance->startCommand;
        };
        if (start < entrance->startCommand &&
            (preSceneAfter(entrance->fadeOutCommand) || preSceneAfter(entrance->playerStopCommand))) {
            startBeforeEntrance.insert(name);
            require((route.*member).cinematicStart && (route.*member).cinematicStart->timeMs == 0,
                    std::string(name) + ": pre-scene 15 is not the scene's time-0 CinematicStart");
        }
    }
    require(stopAfterStart == std::set<std::string>{"cooperNextClosing", "postBasketballBriefing", "repairArrival",
                                                     "vanEscapeDebrief", "script20Interlude", "script20Closing"},
            "OG-540: the scenes whose StopObject(Player) follows their 15 changed");
    require(startBeforeEntrance == std::set<std::string>{"postBasketballBriefing", "repairArrival", "script20Interlude"},
            "OG-540: the scenes whose 15 precedes their pre-scene commands changed");
    // Every route scene whose entrance stops the Player, and where the port issues that StopObject:
    std::set<std::string> stopping;
    for (const auto& [name, member] : routeScenes())
        if ((route.*member).entrance && (route.*member).entrance->playerStopped) stopping.insert(name);
    require(stopping == std::set<std::string>{
                // stopSeatedPlayerBefore (vulkan.cpp) at the tagged-fight / next-mission scenes:
                "script20Interlude", "script20Closing", "script19SecondDebrief", "script36Debrief",
                "cooperNextClosing", "script36Arrival", "script36Intro", "script33Intro",
                // the fade-before-scene stop (vulkan.cpp fadeBeforeScene, stopSeatedPlayerBefore):
                "postBasketballBriefing", "script19Arrival", "script19Interlude",
                // OG-291: stopSeatedPlayerBefore at the scene's own site, from this derived flag
                // (script 30 22 / 158, script 28 22, script 29 105, script 33 102, script 31 192):
                "elToroArrival", "elToroClosing", "basketballArrival", "repairArrival", "script33Closing",
                "vanEscapeDebrief",
                // the Script VM's own 99 (script36PickupCommands: 57, 87, 99, 57):
                "script36Reinforcements",
                // OG-291: the Script VM's own 99 in the guard script (locoGuardCommands 87, 57, 99).
                "locoCooperIntro"},
            "derived StopObject(Player) scenes changed");

    // OG-291 (3): the per-site stops read the derived entrance; their windows.
    window("basketballArrival", 28, 22, 23, 35);  // 22 StopObject(Player), 25 cinematic start, 35 Dialog
    window("repairArrival", 29, 104, 106, 111);   // 104 cinematic start, 105 StopObject(Player), 111 Dialog
    window("elToroArrival", 30, 22, 23, 26);      // 22 StopObject(Player), 26 MoveTo(Marker_C2M8P01, Player)
    window("elToroClosing", 30, 158, 161, 172);   // 158 StopObject(Player), 161 cinematic start, 172 Dialog
    window("script33Closing", 33, 101, 105, 108); // 102 StopObject(Player), 108 MoveTo(Marker_Pedro_C3M1_03, Player)
    // script 31 189-193: MissionObjective, Wait 2000, cinematic start, StopObject(Player), Dialog. The
    // debrief is hand-read; OG-291 gives it its entrance so the van site reads the flag.
    window("vanEscapeDebrief", 31, 189, 191, 193);

    // OG-291 (1): locoCooperIntro, script 26 32-35: WaitKilled(LocoGuard_00), Wait 500,
    // StopObject(Player), cinematic start. The StopObject is the last command of the guard script the
    // port runs through the Script VM (locoGuardCommands), so the VM issues it (travel.stopObject) in
    // the same command run as the cinematic start; vulkan.cpp starts the scene with no occupancy gate.
    window("locoCooperIntro", 26, 33, 35, 38);    // 33 Wait, 34 StopObject(Player), 35 start, 38 Dialog
    {
        CityScriptProgram guard(1);
        for (const auto& [opcode, payload] : route.locoGuardCommands) guard.front().push_back({opcode, payload});
        const auto decoded = decodeRetailScriptProgram(guard).front();
        require(decoded.size() == 3, "Loco guard script is not WaitKilled, Wait, StopObject");
        for (size_t i = 0; i < decoded.size(); ++i) {
            const auto& retail = scripts[26][32 + i];
            require(decoded[i].opcode == retail.opcode && decoded[i].strings == retail.strings &&
                        decoded[i].integers == retail.integers,
                    "Loco guard command " + std::to_string(i) + " differs from script 26 " + std::to_string(32 + i));
        }
        require(decoded[2].opcode == 99 && decoded[2].text(1) == "Player" && scripts[26][35].opcode == 15,
                "Loco guard script does not end with the entrance's StopObject(Player) before the cinematic start");
    }

    // OG-291 (2): script19Closing, script 19 105-110: WaitCheckpoint(Checkpoint_C2M101), FadeOut, Wait,
    // MissionClearConditions, Release(aPimpCarF_00), cinematic start. No StopObject(Player) in the
    // entrance; the stop is the WaitCheckpoint's: Script::executeCommand case 64 (0x33a8fe) calls
    // LevelObject::Stop on the player when the checkpoint's +96 (Checkpoint::Load unknown92) is set,
    // and Checkpoint_C2M101's is. The port's tagged-fight script ends with that 64, so the VM stops
    // the player when it locks; vulkan.cpp no longer zeroes the car's speed itself.
    window("script19Closing", 19, 106, 110, 112); // 110 cinematic start, 112 MoveTo(Marker_ET_P, Player)
    require(!entranceOf("script19Closing").playerStopped, "script19Closing: unexpected StopObject(Player)");
    {
        const auto& trigger = scripts[19][105];
        require(trigger.opcode == 64 && trigger.text(1) == "Checkpoint_C2M101",
                "script 19 105 is not WaitCheckpoint(Checkpoint_C2M101)");
        require(route.script19ReturnCheckpoint && route.script19ReturnCheckpoint->name == trigger.text(1), "script 19 return checkpoint changed");
        require(!route.script19ThirdFightCommands.empty(), "script 19 third fight commands missing");
        CityScriptProgram fight(1);
        fight.front().push_back({route.script19ThirdFightCommands.back().first, route.script19ThirdFightCommands.back().second});
        const auto last = decodeRetailScriptProgram(fight).front();
        require(last.size() == 1 && last[0].opcode == 64 && last[0].text(1) == trigger.text(1),
                "the tagged-fight script does not end with script 19's WaitCheckpoint");
        const auto index = buildRetailScriptObjectIndex(city, loadCityMetatypeCatalog(files));
        const auto found = index.objects.find(trigger.text(1));
        require(found != index.objects.end() && found->second.checkpoint && found->second.checkpoint->stopsPlayer,
                "Checkpoint_C2M101 +96 does not stop the player");

        // deliveryClosing, script 29 125-127: WaitCheckpointCar(CheckpointDrive_C2M701), MissionClearConditions,
        // cinematic start. The same case: no StopObject(Player) in the entrance; the stop is the
        // WaitCheckpointCar's (case 105 shares case 64's code, 0x33a8fe) since the checkpoint's +96 is
        // set. vulkan.cpp runs that 105 as deliveryScript (route.deliveryWait) and no longer zeroes the
        // car's speed itself.
        window("deliveryClosing", 29, 126, 127, 131);
        require(!entranceOf("deliveryClosing").playerStopped, "deliveryClosing: unexpected StopObject(Player)");
        const auto& delivery = scripts[29][125];
        require(delivery.opcode == 105 && delivery.text(1) == "CheckpointDrive_C2M701",
                "script 29 125 is not WaitCheckpointCar(CheckpointDrive_C2M701)");
        require(route.deliveryCheckpoint && route.deliveryCheckpoint->name == delivery.text(1),
                "delivery checkpoint changed");
        CityScriptProgram deliveryWait(1);
        deliveryWait.front().push_back({105, route.deliveryWait});
        const auto wait = decodeRetailScriptProgram(deliveryWait).front();
        require(wait.size() == 1 && wait[0].opcode == 105 && wait[0].strings == delivery.strings,
                "deliveryScript is not script 29's WaitCheckpointCar");
        const auto drive = index.objects.find(delivery.text(1));
        require(drive != index.objects.end() && drive->second.checkpoint && drive->second.checkpoint->stopsPlayer,
                "CheckpointDrive_C2M701 +96 does not stop the player");
    }

    // OG-291 (4): an ActorGetOut(Player) in an entrance is routed to PlayerTest::stopDriving(6, true)
    // (case 39 not skipped, 0x33c782); none is reachable on the route (checked above for every
    // derived entrance; the scripts holding one are 5, 53, 59, 62, 64).
    // OG-409: script 25's timeline scenes keep the commands they used to drop.
    // - 37 MoveTo(aHummer_00, Player): ScriptManager::moveObject 0x33f0f9 seats the player (s_type 3 target);
    //   it is the intro's last Player cue, which activatePostLcDrive reads.
    // - 102 blocking ShowTutorial(0x3079, 0x3078) and 107 / 108 WaitPathEnded(Loco_00 / Loco_01) in the tail.
    {
        const auto& seat = scripts[25][37];
        require(seat.opcode == 24 && seat.text(1) == "aHummer_00" && seat.text(2) == "Player",
                "script 25 37 is not MoveTo(aHummer_00, Player)");
        const CityCinematicPlacement* last = nullptr;
        for (const auto& cue : route.postLcIntro.placements)
            if (cue.actor == "Player" && cue.visible) last = &cue;
        require(last && last->seatVehicle == "aHummer_00" && !last->playerTeleport,
                "postLcIntro's last Player cue is not the aHummer_00 seat");
        const auto& tutorial = scripts[25][102];
        const auto& tail = route.postLcTail;
        require(tutorial.opcode == 112 && tail.blockingTutorials.size() == 1 &&
                    tail.blockingTutorials[0].text == static_cast<uint32_t>(tutorial.number(1)) &&
                    tail.blockingTutorials[0].title == static_cast<uint32_t>(tutorial.number(2)) &&
                    tail.blockingTutorials[0].timeMs == 2500 && !tail.blockingTutorials[0].caption.speaker.empty(),
                "postLcTail does not hold script 25 102's blocking tutorial at 2500 ms");
        require(scripts[25][107].opcode == 49 && scripts[25][107].text(1) == "Loco_00" &&
                    scripts[25][108].opcode == 49 && scripts[25][108].text(1) == "Loco_01" &&
                    tail.pathWaits.size() == 2 && tail.pathWaits[0].actor == "Loco_00" &&
                    tail.pathWaits[1].actor == "Loco_01" && tail.motions.size() == 4,
                "postLcTail does not hold script 25 107 / 108 WaitPathEnded");
        const auto ends = [](const CityMissionCinematic::Motion& motion) {
            return motion.travel.startMs + motion.travel.durationMs;
        };
        const auto pathsEnd = std::max(ends(tail.motions[0]), ends(tail.motions[1]));
        require(tail.motions[0].travel.startMs == 7500 && tail.motions[1].travel.startMs == 8000 &&
                    pathsEnd > 8000 && tail.motions[2].travel.startMs == pathsEnd &&
                    tail.motions[3].travel.startMs == pathsEnd && tail.durationMs == pathsEnd + 7000 + 250,
                "postLcTail's walks and fade do not follow both WaitPathEnded");
        // OG-409 review: 111 Wait 7000 and 112 FadeOut 250 come after both waits, so the fade starts 7000 ms
        // after the paths end; the tutorial (102) comes before them and keeps its 2500 ms.
        require(!tail.fades.empty() && tail.fades.back().startMs == pathsEnd + 7000 &&
                    tail.fades.back().durationMs == 250,
                "postLcTail's 112 FadeOut does not follow both WaitPathEnded");
        // The confrontation's 120 / 122 StopObject(Loco_00 / Loco_01) are dropped by the timeline reader. The
        // walks (109 / 110) can still run when 113 ends the tail; 121 / 123 MoveTo place each Loco, in the same
        // frame, on the walk's own destination (Marker_C2M2loco01d / 02d), so the stop changes no position.
        // OG-420: the walk itself ends inside the marker's 100 cm arrival radius; the MoveTo (ScriptManager::
        // moveObject, a SetPosition) puts the Loco on the marker.
        for (const auto* actor : {"Loco_00", "Loco_01"}) {
            const auto walk = std::find_if(tail.motions.rbegin(), tail.motions.rend(), [&](const auto& motion) {
                return motion.travel.actor == actor && motion.travel.waypoints.empty();
            });
            const auto placed = std::find_if(route.postLcConfrontation.placements.begin(),
                                             route.postLcConfrontation.placements.end(), [&](const auto& cue) {
                                                 return cue.actor == actor && cue.visible && cue.timeMs == 0;
                                             });
            require(walk != tail.motions.rend() && placed != route.postLcConfrontation.placements.end() &&
                        walk->travel.destinations.size() == 1 &&
                        placed->position[0] == walk->travel.destinations[0][0] &&
                        placed->position[1] == walk->travel.destinations[0][1] &&
                        std::hypot(placed->position[0] - walk->travel.to[0], placed->position[1] - walk->travel.to[1]) <
                            cityCinematicArrivalRadius,
                    std::string("postLcConfrontation does not place ") + actor + " on its tail walk's destination");
        }
        std::cout << "script 25 tail walks end at " << ends(tail.motions[2]) << " / " << ends(tail.motions[3])
                  << " ms\n";
        std::cout << "script 25 tail " << tail.durationMs << " ms, paths end at " << pathsEnd << " ms\n";
    }
    // OG-413: script 27's C2M501 arrival scene holds 46 WaitForStop(LC_00) (0x33b6be; NPC +0x164 & 0x4000, set by
    // NPC::Update when the walk ends) after 40 ActorWalkTo(LC_00, Marker_C2M5LC01): every timed entry after the
    // wait (47 Wait 400, then 48 SetAnim2(cut_gesture_pointFront, LC_00), the dialogue, cameras, 70 Release(aHummer_00)
    // ...) starts when LC_00's walk ends.
    {
        require(scripts[27][40].opcode == 25 && scripts[27][40].text(1) == "LC_00" &&
                    scripts[27][46].opcode == 5 && scripts[27][46].text(1) == "LC_00" && scripts[27][47].opcode == 57 &&
                    scripts[27][47].number(1) == 400 && scripts[27][48].opcode == 7 &&
                    scripts[27][48].text(1) == "cut_gesture_pointFront",
                "script 27 40-48 are not ActorWalkTo(LC_00), WaitForStop(LC_00), Wait 400, SetAnim2(LC_00)");
        const auto& arrival = route.cooperNextArrival;
        require(arrival.stopWaits.size() == 1 && arrival.stopWaits[0].actor == "LC_00" &&
                    !arrival.stopWaits[0].entryAtTime && arrival.pathWaits.empty(),
                "cooperNextArrival does not hold script 27 46 WaitForStop(LC_00)");
        const auto& wait = arrival.stopWaits[0];
        const auto walk = std::find_if(arrival.motions.rbegin() +
                                           static_cast<std::ptrdiff_t>(arrival.motions.size() - wait.motions),
                                       arrival.motions.rend(),
                                       [](const auto& motion) { return motion.travel.actor == "LC_00"; });
        require(walk != arrival.motions.rend() && walk->travel.startMs == wait.timeMs,
                "cooperNextArrival has no LC_00 walk starting at its WaitForStop");
        const auto walkEnd = walk->travel.startMs + walk->travel.durationMs;
        require(walkEnd > wait.timeMs, "cooperNextArrival's LC_00 walk does not outlast its WaitForStop");
        uint32_t firstAfter = std::numeric_limits<uint32_t>::max();
        const auto after = [&](uint32_t ms) {
            if (ms > wait.timeMs) firstAfter = std::min(firstAfter, ms);
        };
        for (const auto& camera : arrival.cameras) after(camera.startMs);
        for (const auto& line : arrival.dialogue) after(line.startMs);
        for (const auto& cue : arrival.placements) after(cue.timeMs);
        for (const auto& fade : arrival.fades) after(fade.startMs);
        for (const auto& cue : arrival.audio) after(cue.timeMs);
        for (const auto& disable : arrival.deferredDisables) after(disable.first);
        for (const auto& [actor, animations] : arrival.actorAnimations)
            for (const auto& animation : animations) after(animation.startMs);
        const auto pointFront = std::find_if(arrival.actorAnimations.at("LC_00").begin(),
                                             arrival.actorAnimations.at("LC_00").end(),
                                             [&](const auto& animation) { return animation.startMs > wait.timeMs; });
        require(firstAfter == walkEnd + 400 && pointFront != arrival.actorAnimations.at("LC_00").end() &&
                    pointFront->startMs == walkEnd + 400,
                "cooperNextArrival's entries after WaitForStop(LC_00) do not start 400 ms after LC_00's walk ends");
        require(arrival.deferredDisables.size() == 1 && arrival.deferredDisables[0].second == "aHummer_00" &&
                    arrival.deferredDisables[0].first > walkEnd,
                "cooperNextArrival's 70 Release(aHummer_00) does not follow WaitForStop(LC_00)");
        std::cout << "script 27 arrival WaitForStop(LC_00) at " << wait.timeMs << " ms, walk ends at " << walkEnd
                  << " ms, scene " << arrival.durationMs << " ms\n";
    }
    // OG-416: every WaitForStop (opcode 5, 0x33b6be) a route scene reads is bound: the scene holds nothing
    // while the actor's walk still runs, and the command after the wait (after any Waits) starts when the walk
    // ends. The retail route's waits are scripts 27 46; 29 49; 30 48; 31 129, 131, 139, 222; 32 18; 33 48
    // (the Player); 36 86, 126. Script 37's four (25, 28, 29, 72) are in commands the port does not read.
    {
        std::set<std::pair<uint32_t, uint32_t>> bound;
        for (const auto& [name, member] : routeScenes()) {
            const auto& scene = route.*member;
            uint32_t delay = 0;
            for (const auto& wait : scene.stopWaits) {
                const std::string where = std::string(name) + " WaitForStop(" + wait.actor + ") script " +
                                          std::to_string(wait.script) + " command " + std::to_string(wait.command);
                require(wait.script < scripts.size() && wait.command < scripts[wait.script].size() &&
                            scripts[wait.script][wait.command].opcode == 5 &&
                            scripts[wait.script][wait.command].text(1) == wait.actor,
                        where + ": not a retail WaitForStop");
                require(wait.motions <= scene.motions.size(), where + ": no motions");
                bound.insert({wait.script, wait.command});
                const uint32_t at = wait.timeMs + delay;
                uint32_t walkEnd = 0;
                for (size_t i = 0; i < wait.motions; ++i)
                    if (scene.motions[i].travel.actor == wait.actor)
                        walkEnd = scene.motions[i].travel.startMs + scene.motions[i].travel.durationMs;
                require(walkEnd > at, where + ": the actor's walk does not outlast the wait");
                // Nothing starts while the actor still walks (entries read before the wait are at or before it).
                std::vector<uint32_t> starts;
                for (const auto& camera : scene.cameras) starts.push_back(camera.startMs);
                for (const auto& fade : scene.fades) starts.push_back(fade.startMs);
                for (const auto& line : scene.dialogue) starts.push_back(line.startMs);
                for (const auto& cue : scene.audio) starts.push_back(cue.timeMs);
                for (const auto& cue : scene.placements) starts.push_back(cue.timeMs);
                for (const auto& disable : scene.deferredDisables) starts.push_back(disable.first);
                for (const auto& [actor, animations] : scene.actorAnimations)
                    for (const auto& animation : animations) starts.push_back(animation.startMs);
                for (size_t i = wait.motions; i < scene.motions.size(); ++i) starts.push_back(scene.motions[i].travel.startMs);
                if (scene.followCameraMs) starts.push_back(*scene.followCameraMs);
                if (scene.missionOverMs) starts.push_back(*scene.missionOverMs);
                for (const auto start : starts)
                    require(start <= at || start >= walkEnd, where + ": an entry starts at " + std::to_string(start) +
                                                                 " ms while the walk runs to " + std::to_string(walkEnd) + " ms");
                // The first command after the wait (past further WaitForStops of the same time and its Waits).
                const auto& commands = scripts[wait.script];
                uint32_t gap = 0;
                size_t next = wait.command + 1;
                bool laterWait = false; // a further WaitForStop owns the entries after it
                for (; next < commands.size() && (commands[next].opcode == 57 || commands[next].opcode == 5); ++next) {
                    if (commands[next].opcode == 57) gap += static_cast<uint32_t>(commands[next].number(1));
                    else laterWait = true;
                }
                if (next < commands.size() && !laterWait) {
                    require(std::find(starts.begin(), starts.end(), walkEnd + gap) != starts.end(),
                            where + ": command " + std::to_string(next) + " does not start " + std::to_string(gap) +
                                " ms after the walk ends at " + std::to_string(walkEnd) + " ms");
                }
                std::cout << name << " WaitForStop(" << wait.actor << ") script " << wait.script << ' ' << wait.command
                          << " at " << at << " ms, walk ends at " << walkEnd << " ms, next entry +" << gap << " ms\n";
                delay += walkEnd - at;
            }
            if (!scene.stopWaits.empty())
                std::cout << name << " scene " << scene.durationMs << " ms\n";
        }
        const std::set<std::pair<uint32_t, uint32_t>> retail = {
            {27, 46}, {29, 49}, {30, 48}, {31, 129}, {31, 131}, {31, 139}, {31, 222}, {32, 18}, {33, 48}, {36, 86}, {36, 126}};
        require(bound == retail, "the route scenes' WaitForStop commands changed");
        // OG-420: the scenes' lengths with every walk ending inside its 100 cm arrival radius. Recomputed
        // independently (OG-420 review notes, expected.py) from the OG-416 lengths and wait times: each wait's
        // delay shrinks by its walk's last 100 cm (732 ms walking, 233 ms running), and script 31's 138
        // ActorWalkTo(Juan_00) starts from where 130's walk stopped, 100 cm short of its marker (50 ms
        // shorter than from the marker).
        const std::map<std::string, uint32_t> lengths = {
            {"cooperNextArrival", 9018},   // 9750 - 732
            {"postBasketballAmbush", 11547}, // 11780 - 233
            {"elToroArrival", 17560},      // 18292 - 732
            {"vanHandshake", 10926},       // 11941 - 233 - 732 - 50
            {"vanFourthArrival", 15797},   // 16529 - 732
            {"script32Intro", 14259},      // 14991 - 732
            {"script33Intro", 20179},      // 20911 - 732
            {"script36Arrival", 15766},    // 16731 - 732 - 233
        };
        for (const auto& [name, member] : routeScenes()) {
            const auto& scene = route.*member;
            if (scene.stopWaits.empty()) continue;
            require(lengths.count(name) && scene.durationMs == lengths.at(name),
                    std::string(name) + " is " + std::to_string(scene.durationMs) + " ms, not the arrival-radius length");
        }
        // Every opcode 5 in the route's scripts (18-20, 25-33, 36) is one of them; script 37's are past its
        // checkpoint, the only command of it the port reads.
        for (const uint32_t script : {18u, 19u, 20u, 25u, 26u, 27u, 28u, 29u, 30u, 31u, 32u, 33u, 36u, 37u})
            for (uint32_t i = 0; i < scripts[script].size(); ++i)
                if (scripts[script][i].opcode == 5)
                    require(retail.count({script, i}) || (script == 37 && i > 0),
                            "unbound route WaitForStop script " + std::to_string(script) + " command " + std::to_string(i));
        // Script 31's 142 ActorEnterCar(Player, aVan_00) follows the handshake's three waits.
        require(route.vanHandshakeEntryMs && *route.vanHandshakeEntryMs < route.vanHandshake.durationMs &&
                    *route.vanHandshakeEntryMs >= route.vanHandshake.motions.back().travel.startMs +
                                                      route.vanHandshake.motions.back().travel.durationMs,
                "vanHandshake's 142 ActorEnterCar(Player, aVan_00) does not follow WaitForStop(Juan_00)");
    }
    // OG-420: every scripted walk ends inside the 100 cm arrival radius, as NPC::Update 0x300558 and
    // PlayerTest::Update 0x305192 end it: on the first update whose XY squared distance to the destination is
    // below (float)(100 * 100) (Character::setDestination 0x2f2105 stores limit * limit; fcmplt, strict, no z
    // term), with no snap (Stop() keeps the position). Checked here on every route walk and the payphone's,
    // independently of arriveCityCinematicWalk: a straight walk lasts floor((d - 100) / v) + 1 ms (0 when it
    // starts inside the radius) for the XY distance d and the clip speed v, and stops on the start->marker
    // line v * duration along it, so its XY distance to the marker is in (100 - v, 100). A path leaves each
    // waypoint 100 cm short of it and stops strictly inside the last one's radius.
    {
        const auto xy = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
            return std::hypot(double(a[0]) - b[0], double(a[1]) - b[1]);
        };
        size_t straight = 0, paths = 0, inside = 0;
        const auto check = [&](const std::string& where, const CityCinematicWalk& travel, const std::string& clip) {
            require(!travel.destinations.empty(), where + ": no destinations");
            const double v = travel.speedCmPerMs;
            // The clip's root speed: the walk and run clips the opening measures for the player (the route's
            // NPC clips have the same strides).
            if (!clip.empty())
                require(std::abs(v * 1000 - (clip == "move_run" ? opening.runSpeed : opening.walkSpeed)) < 1e-3,
                        where + ": not the " + clip + " clip speed");
            const auto& marker = travel.destinations.back();
            if (travel.waypoints.empty()) {
                require(travel.destinations.size() == 1, where + ": straight walk with several destinations");
                const double d = xy(travel.from, marker);
                if (d < cityCinematicArrivalRadius) {
                    require(travel.durationMs == 0 && travel.to == travel.from, where + ": starts inside the radius");
                    ++inside;
                    return;
                }
                const auto expected = static_cast<uint32_t>(std::floor((d - 100) / v) + 1);
                require(travel.durationMs == expected, where + ": " + std::to_string(travel.durationMs) +
                                                           " ms, not the arrival-radius " + std::to_string(expected) + " ms");
                const double along = v * expected / d;
                for (size_t axis = 0; axis < 3; ++axis)
                    require(std::abs(travel.to[axis] - (travel.from[axis] + (marker[axis] - travel.from[axis]) * along)) < 0.01,
                            where + ": does not stop on its start->marker line");
                const double left = xy(travel.to, marker);
                require(left < 100 && left > 100 - v - 1e-3, where + ": stops " + std::to_string(left) + " cm from its marker");
                ++straight;
            } else {
                require(travel.waypoints.size() == travel.destinations.size(), where + ": path legs");
                auto previous = travel.from;
                double length = 0;
                for (size_t i = 0; i < travel.waypoints.size(); ++i) {
                    const double left = xy(travel.waypoints[i], travel.destinations[i]);
                    const bool last = i + 1 == travel.waypoints.size();
                    // A waypoint already strictly inside the radius when its leg starts adds no leg.
                    const bool skipped = left < 100 && travel.waypoints[i] == previous;
                    require(last ? left < 100 && (skipped || left > 100 - v - 1e-3) : skipped || std::abs(left - 100) < 1e-2,
                            where + ": leg " + std::to_string(i) + " ends " + std::to_string(left) + " cm from its waypoint");
                    length += xy(previous, travel.waypoints[i]);
                    previous = travel.waypoints[i];
                }
                // The legs' total is walked in duration ms at the clip speed (the last leg runs to v * duration).
                require(std::abs(length - v * travel.durationMs) < 0.05, where + ": path length " + std::to_string(length) +
                                                                            " cm in " + std::to_string(travel.durationMs) + " ms");
                require(travel.to == travel.waypoints.back(), where + ": path end");
                ++paths;
            }
        };
        for (const auto& [name, member] : routeScenes())
            for (const auto& motion : (route.*member).motions)
                check(std::string(name) + " " + motion.travel.actor + " walk at " + std::to_string(motion.travel.startMs),
                      motion.travel, motion.clip.name);
        require(opening.payphone->walk.has_value(), "payphone walk missing");
        check("payphone Juan_00 walk", *opening.payphone->walk, "move_walk");
        // Pinned instances: script 27 40 ActorWalkTo(LC_00) (walk, 420.1 cm), script 29 44 ActorRunTo(Loco_00)
        // (run), script 33 42 ActorWalkTo(Player) and script 17 79 ActorWalkTo(Juan_00) (the payphone's 80
        // WaitForStop). The pre-OG-420 exact-destination durations were 3075, 2430, 3211 and 1611 ms.
        require(route.cooperNextArrival.motions[0].travel.durationMs == 2343 &&
                    route.postBasketballAmbush.motions[0].travel.durationMs == 2197 &&
                    route.script33Intro.motions[0].travel.durationMs == 2479 &&
                    opening.payphone->walk->durationMs == 879,
                "the pinned walks do not end at the arrival radius");
        // The scenes those walks hold: the payphone cinematic (17511 ms before OG-420; 80 WaitForStop(Juan_00))
        // and script 25's tail (42842 ms; 107 / 108 WaitPathEnded, the paths cut each waypoint at the radius).
        require(opening.payphone->cinematicDurationMs == 16779 && route.postLcTail.durationMs == 41679,
                "the payphone cinematic or script 25's tail is not its arrival-radius length");
        std::cout << "arrival radius: " << straight << " straight walks, " << paths << " paths, " << inside
                  << " starting inside\n";
        // The rule on synthetic walks, for the cases the retail walks do not separate: a length that is a whole
        // number of milliseconds (strict: the distance must drop below 100, so 200 cm at 0.5 cm/ms ends at 401 ms,
        // not 400), a steep walk (no z term: 150 cm of climb leaves the XY distance at 100), a start inside the
        // radius, and a path whose middle waypoint is passed within the radius.
        const auto synthetic = [](std::array<float, 3> from, std::vector<std::array<float, 3>> destinations, bool path) {
            CityCinematicWalk travel{0, 0, "synthetic", from, destinations.back()};
            travel.destinations = std::move(destinations);
            travel.speedCmPerMs = 0.5f;
            arriveCityCinematicWalk(travel, path);
            return travel;
        };
        const auto level = synthetic({0, 0, 0}, {{300, 0, 0}}, false);
        require(level.durationMs == 401 && std::abs(level.to[0] - 200.5f) < 1e-3 && level.to[1] == 0,
                "a 300 cm walk at 0.5 cm/ms does not stop at 401 ms, 99.5 cm short");
        const auto steep = synthetic({0, 0, 0}, {{300, 0, 150}}, false);
        require(steep.durationMs == 401 && std::abs(steep.to[0] - 200.5f) < 1e-3 && std::abs(steep.to[2] - 100.25f) < 1e-3,
                "the arrival test measures z");
        const auto near = synthetic({0, 0, 0}, {{99, 0, 0}}, false);
        require(near.durationMs == 0 && near.to == near.from, "a walk starting inside the radius moves");
        const auto corner = synthetic({0, 0, 0}, {{400, 0, 0}, {400, 50, 0}, {400, 400, 0}}, true);
        // Leg 1 ends at (300, 0); (400, 50) is then 111.8 cm away, so leg 2 runs 11.8 cm toward it; leg 3 runs
        // from there to 100 cm short of (400, 400).
        const double leg2 = std::hypot(100., 50.) - 100;
        const std::array<double, 2> bend{300 + 100 * leg2 / std::hypot(100., 50.), 50 * leg2 / std::hypot(100., 50.)};
        const double leg3 = std::hypot(400 - bend[0], 400 - bend[1]) - 100;
        const auto total = 300 + leg2 + leg3;
        require(corner.waypoints.size() == 3 && corner.waypoints[0] == std::array<float, 3>{300, 0, 0} &&
                    std::abs(corner.waypoints[1][0] - bend[0]) < 1e-3 && std::abs(corner.waypoints[1][1] - bend[1]) < 1e-3 &&
                    corner.durationMs == static_cast<uint32_t>(std::floor(total / 0.5) + 1) &&
                    std::abs(std::hypot(400 - corner.to[0], 400 - corner.to[1]) - (100 - (corner.durationMs * 0.5 - total))) < 1e-3,
                "a path does not leave each waypoint at the arrival radius");
    }
    std::cout << "derived entrances " << derived << " with StopObject(Player) " << stopped << '\n';
    // OG-505: every scene CityRender plays as a timeline cinematic holds its CinematicStart (15) and, unless the 16 is
    // the scene's last command, its CinematicEnd (16), at the scene times the original runs them (after the Waits /
    // fades before the 15, before the commands after the 16). postLcTail (pure gameplay) and vanProtectionApproach
    // (placements and motions only) are not played as timeline cinematics.
    size_t delayedStarts = 0, earlyEnds = 0;
    for (const auto& [name, member] : routeScenes()) {
        const auto& scene = route.*member;
        const std::string sceneName = name;
        if (sceneName == "postLcTail" || sceneName == "vanProtectionApproach") {
            require(!scene.cinematicStart && !scene.cinematicEnd, sceneName + " holds a CinematicStart / CinematicEnd");
            continue;
        }
        require(scene.cinematicStart.has_value(), sceneName + " has no CinematicStart");
        require(scene.cinematicStart->timeMs <= scene.durationMs &&
                    (!scene.cinematicEnd || (scene.cinematicStart->timeMs <= scene.cinematicEnd->timeMs &&
                                             scene.cinematicEnd->timeMs <= scene.durationMs)),
                sceneName + " has its CinematicStart / CinematicEnd outside the scene");
        delayedStarts += scene.cinematicStart->timeMs > 0;
        earlyEnds += scene.cinematicEnd && scene.cinematicEnd->timeMs < scene.durationMs;
    }
    using Times = std::array<uint32_t, 3>;
    const auto times = [](const CityMissionCinematic& scene) {
        return Times{scene.cinematicStart ? scene.cinematicStart->timeMs : UINT32_MAX,
                     scene.cinematicEnd ? scene.cinematicEnd->timeMs : UINT32_MAX, scene.durationMs};
    };
    require(times(route.weaponShopCinematic) == Times{1000, 3000, 3250} &&
                times(route.postBasketballAmbush) == Times{1600, 10897, 11547} &&
                times(route.script36Arrival) == Times{1000, 14466, 15766} &&
                times(route.script36Closing) == Times{400, 5400, 7400} &&
                times(route.script19Closing) == Times{0, 3400, 3900} &&
                times(route.vanEscapeDebrief) == Times{0, UINT32_MAX, 0} &&
                times(opening.payphone->postFight) == Times{1500, 8725, 8975},
            "OG-505 scene CinematicStart / CinematicEnd times changed");
    require(opening.payphone->cinematicStartMs == 500 && opening.payphone->cinematicEndMs == 15900 &&
                opening.payphone->cinematicDurationMs == 16779,
            "OG-505 payphone CinematicStart / CinematicEnd times changed");
    require(delayedStarts == 18 && earlyEnds == 43, "OG-505 scene count with a delayed 15 / an early 16 changed: " +
                                                        std::to_string(delayedStarts) + " / " + std::to_string(earlyEnds));
}
} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc != 3 || std::string(argv[1]) != "--assets") {
            std::cerr << "usage: city_cinematic_entrance_test --assets <retail assets>\n";
            return 2;
        }
        testRetail(argv[2]);
        std::cout << "city_cinematic_entrance ok\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
