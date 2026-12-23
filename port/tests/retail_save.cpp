#include "filesystem.h"
#include "retail_save.h"
#include "retail_achievements.h"
#include "retail_mission.h"
#include "retail_script_vm.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>

namespace {
void verifyCodec()
{
    // Independently laid out weapon block, followed by an unknown block.
    const SaveBytes original{
        2, 0, 0, 0, 17, 0, 0, 0,
        4, 0, 0, 0, 10, 0, 0, 0, 6, 0, 0, 0, 1, 0, 0, 0, 0,
        99, 0, 0, 0, 2, 0, 0, 0, 0x42, 0x00
    };
    const auto decoded = decodeRetailSave(original);
    if (decoded.size() != 2 || decoded[0].id != 2 || decoded[1].id != 99)
        throw std::runtime_error("Unexpected save block IDs.");
    const auto weapon = std::get<SaveWeapon>(decoded[0].value);
    if (weapon.id != 4 || weapon.clipSize != 10 || weapon.clip != 6 || weapon.context != 1 || weapon.locked != 0 ||
        std::get<SaveBytes>(decoded[1].value) != SaveBytes{0x42, 0x00} || encodeRetailSave(decoded) != original)
        throw std::runtime_error("Weapon layout or unknown save payload changed.");

    const std::vector<SaveBlock> values{
        {-1, int32_t{1}}, {1, int32_t{-3}}, {3, SaveAmmo{5, 1, 19}},
        {4, SavePosition{-1.25f, 3.f, -0.f}}, {5, std::string("a\0b", 3)},
        {8, SavePair{3, 70}}
    };
    const auto encoded = encodeRetailSave(values);
    if (encodeRetailSave(decodeRetailSave(encoded)) != encoded)
        throw std::runtime_error("Save block round trip failed.");

    auto broken = original;
    broken.pop_back();
    try {
        decodeRetailSave(broken);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("Truncated save block was accepted.");
}

void verifyRestore()
{
    for (int32_t operation : {1, 2, 3, 4, 5, 8}) {
        const RetailAchievementRule rule{operation, 0, 3};
        const int32_t match = operation == 2 ? 4 : operation == 4 ? 2 : operation == 8 ? 7 : 3;
        const int32_t miss = operation == 4 || operation == 5 ? 4 : 1;
        if (!rule.matches(match) || rule.matches(miss))
            throw std::runtime_error("Retail achievement comparison failed.");
    }
    const auto state = restoreRetailSavedState({
        {0, int32_t{25}}, {1, int32_t{50}}, {2, SaveWeapon{4, 10, 6, 1, 0}},
        {2, SaveWeapon{4, 12, 3, 1, 1}}, {3, SaveAmmo{5, 1, 19}},
        {4, SavePosition{1.f, 2.f, 3.f}}, {8, SavePair{3, 70}},
        {17, SavePair{1, 240}}, {12, int32_t{1}}, {17, SavePair{0, 150}},
        {14, int32_t{0}}, {15, SavePair{26, 1}}, {16, int32_t{7}},
        {18, int32_t{-1}}, {19, int32_t{1}}, {99, SaveBytes{2}}
    }, 0);
    const auto weapon = state.weapons.at({1, 4});
    if (state.cash != 50 || state.context != 1 || state.armor[0] != 200 || state.armor[1] != 150 ||
        !state.playerFlag383 || state.cameraTutorial != false || state.sniperTutorial != true ||
        state.wantedTutorial || state.position != SavePosition{1.f, 2.f, 3.f} ||
        weapon.locked || weapon.clip != 3 || weapon.clipSize != 12 || state.ammo.at({1, 5}) != 19 ||
        state.completedScripts.size() != 2 || state.completedScripts[0].context != -1 ||
        state.completedScripts[1].script != 26 || state.completedScripts[1].context != 1 ||
        state.statUpdates.size() != 1 || state.statUpdates[0].second != 70 ||
        state.completedAchievements != std::vector<int32_t>{7})
        throw std::runtime_error("Retail save state restoration failed.");
    try {
        restoreRetailSavedState({{12, int32_t{2}}}, 0);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("Invalid save context was accepted.");
}

// OG-183: a ScriptManager of `count` scripts, the allscripts.gmap shape: each script is one command, opcode 4
// (an automatic script, which resetGame(false, -1) starts) for the ids in `automatic`, else opcode 15.
std::unique_ptr<RetailScriptExecution> scriptTable(int32_t count, std::vector<int32_t> automatic = {})
{
    auto program = std::make_unique<CityScriptProgram>(static_cast<size_t>(count));
    for (int32_t id = 0; id < count; ++id) {
        const bool start = std::find(automatic.begin(), automatic.end(), id) != automatic.end();
        (*program)[static_cast<size_t>(id)].push_back({start ? 4u : 15u, {}});
    }
    return std::make_unique<RetailScriptExecution>(std::move(*program));
}

bool running(const RetailScriptExecution& scripts, uint32_t id)
{
    return scripts.vm().state(id) == RetailScriptVm::State::running;
}

// OG-183: Continue's ScriptManager::loadGame(false) 0x33ef25 (retailScriptManagerLoadGame) over a ScriptManager
// table and the checkpoint (retailCheckpointLoadGame): resetGame(true, -1) 0x33ed95 locks every script and starts
// none, SaveGame::LoadAndApply 0x34425d restarts the saved ones (findScript 0x33d021 bounded by +8), and a failed
// LoadAndApply ends in resetGame(false, -1), a New Game. Then the production checkpoint handoffs (OG-315).
void verifyScriptManagerRestore()
{
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    const std::vector<std::string> resetCalls{
        "ScriptManager::missionIdle 0x33d2e1", "GameObjectManager::GetFirst(s_gom, 0) 0x314ff5",
        "PlayerTest +0xe0 = getMaxHealth()", "PlayerTest::switchWeapon(true) 0x3016b5", "WantedLevelManager +8 = 0",
        "WantedLevelManager::_processWantedLevel 0x342e05", "AchievementManager::resetNumMissionStat 0x344ff1"};
    auto loadCalls = std::make_unique<std::vector<std::string>>(1, "PlayerTest setAnimation(\"move_idle\")");
    loadCalls->insert(loadCalls->end(), resetCalls.begin(), resetCalls.end());

    // A ScriptManager of 106 scripts (allscripts.gmap): 105 is the last; 106 and 200 are NULL. Script 3 is
    // automatic, and script 7 runs before the load.
    auto scripts = scriptTable(106, {3});
    scripts->unlock(7, -1, 0);
    const auto checkpoint = std::make_unique<std::vector<SaveBlock>>(std::vector<SaveBlock>{
        {-1, int32_t{windowsOpeningCheckpointVersion}}, {0, int32_t{59}}, {1, int32_t{5}},
        {2, SaveWeapon{3, 8, 2, 0, 0}}, {0, int32_t{106}}, {15, SavePair{105, 1}}, {15, SavePair{200, -1}},
        {0, int32_t{105}}, {17, SavePair{0, 150}}, {4, SavePosition{1.f, 2.f, 3.f}}, {6, int32_t{1}},
        {8, SavePair{49, 4}}, {12, int32_t{0}}});
    const auto file = std::make_unique<SaveBytes>(encodeRetailSave(*checkpoint));
    auto game = std::make_unique<RetailCheckpointGame>(retailCheckpointLoadGame(*file, *scripts));
    const auto& restored = game->state.completedScripts;
    require(game->loaded && game->unknown92 == 0, "LoadAndApply failed, or resetGame(true, -1) started a script.");
    require(game->cityCalls == *loadCalls,
            "loadGame / resetGame did not reach the CityRender callees once each, in the original order.");
    require(restored.size() == 2 && restored[0].script == 59 && restored[0].context == -1 &&
                restored[1].script == 105 && restored[1].context == -1,
            "findScript did not bound the restored scripts by the ScriptManager count, or a restarted "
            "script did not keep one entry with its last context.");
    require(running(*scripts, 59) && running(*scripts, 105) && scripts->vm().context(105) == 0 &&
                !running(*scripts, 3) && !running(*scripts, 7) &&
                scripts->vm().state(7) == RetailScriptVm::State::locked,
            "The Script table is not the reset table with the saved scripts restarted.");
    require(game->state.cash == 5 && !game->state.weapons.at({0, 3}).locked && game->state.armor[0] == 150 &&
                game->state.position == SavePosition{1.f, 2.f, 3.f} && game->state.callContactTutorial == true &&
                game->state.statUpdates.size() == 1 && game->state.context == 0,
            "LoadAndApply lost the player fields.");

    // A save whose last block is cut short: LoadAndApply restores the whole blocks and returns false, so
    // loadGame's resetGame(false, -1) returns the saved fields to their reset values, locks every script and
    // starts the automatic ones (+0x5c counts them). The stat blocks stay (resetGame stores no stat).
    auto truncated = std::make_unique<SaveBytes>(*file);
    truncated->pop_back();
    scripts = scriptTable(106, {3, 9});
    game = std::make_unique<RetailCheckpointGame>(retailCheckpointLoadGame(*truncated, *scripts));
    loadCalls->insert(loadCalls->end(), resetCalls.begin(), resetCalls.end());
    require(!game->loaded && game->unknown92 == 2 && game->cityCalls == *loadCalls,
            "A failed LoadAndApply did not end in resetGame(false, -1).");
    require(game->state.completedScripts.empty() && !running(*scripts, 59) && !running(*scripts, 105) &&
                running(*scripts, 3) && running(*scripts, 9),
            "resetGame(false, -1) did not lock the restored scripts and start the automatic ones.");
    require(!game->state.cash && !game->state.armor[0] && !game->state.callContactTutorial &&
                game->state.weapons.at({0, 3}).locked && game->state.position && game->state.statUpdates.size() == 1,
            "resetGame did not return cash, the active armor, the flags and the weapons to their reset values.");

    // An empty save: LoadAndApply returns false without its reset, then loadGame's resetGame(false, -1).
    scripts = scriptTable(4, {0});
    game = std::make_unique<RetailCheckpointGame>(retailCheckpointLoadGame(SaveBytes{}, *scripts));
    require(!game->loaded && game->unknown92 == 1 && running(*scripts, 0) &&
                game->cityCalls.size() == 1 + resetCalls.size(),
            "An empty save did not run loadGame's resetGame(false, -1) once.");

    // The player context the restored scripts read: block 12 switches it between the script blocks.
    scripts = scriptTable(4);
    game = std::make_unique<RetailCheckpointGame>(retailCheckpointLoadGame(
        encodeRetailSave({{0, int32_t{0}}, {15, SavePair{1, 1}}, {12, int32_t{1}}, {15, SavePair{2, 0}},
                          {0, int32_t{3}}, {0, int32_t{100}}}),
        *scripts));
    using ScriptState = RetailScriptVm::State;
    require(scripts->vm().state(0) == ScriptState::running && scripts->vm().state(1) == ScriptState::frozen &&
                scripts->vm().state(2) == ScriptState::frozen && scripts->vm().state(3) == ScriptState::running &&
                scripts->vm().context(3) == 1 && game->state.completedScripts.size() == 4,
            "Saved scripts did not read the player context block 12 left.");

    bool negative = false;
    try {
        scripts = scriptTable(106);
        retailCheckpointLoadGame(encodeRetailSave({{0, int32_t{-1}}}), *scripts);
    } catch (const RetailSaveError& error) {
        negative = std::string(error.what()).find("ScriptManager::findScript 0x0033d021") != std::string::npos;
    }
    require(negative, "A negative script ID did not stop at ScriptManager::findScript.");
    // The codec alone (no ScriptManager) keeps every saved script.
    require(restoreRetailSavedState({{0, int32_t{200}}}, 0).completedScripts.size() == 1,
            "The save codec dropped a saved script without a ScriptManager.");
    RetailSavedStateTarget target(0);
    applyRetailSaveBlocks({{1, int32_t{5}}, {2, SaveWeapon{3, 8, 2, 0, 0}}}, target);
    target.lockAllWeapons();
    require(target.resets == 1 && target.state.weapons.at({0, 3}).locked, "lockAllWeapons did not lock the held weapons.");
    target.resetGame();
    require(target.resets == 2 && !target.state.cash && target.state.weapons.empty(),
            "The codec's resetGame did not return the saved fields to the reset state.");

    // The production handoffs, and an explicit stop for every other running set.
    using Running = std::vector<SaveScriptCompletion>;
    for (const int32_t script : {18, 19, 20, 25, 26, 27, 28, 29, 30, 31, 32, 33})
        require(windowsCheckpointHandoff(Running{{script, -1}}) == script, "A staged checkpoint lost its handoff.");
    require(windowsCheckpointHandoff(Running{{36, -1}, {43, -1}}) == 36 &&
                windowsCheckpointHandoff(Running{{37, -1}, {43, -1}}) == 37,
            "The paired script 36 / 37 checkpoints lost their handoff.");
    for (const auto& unstaged : {Running{}, Running{{36, -1}}, Running{{37, -1}}, Running{{43, -1}},
                                 Running{{38, -1}}, Running{{59, -1}}, Running{{62, -1}}, Running{{18, 0}},
                                 Running{{43, -1}, {37, -1}}, Running{{37, -1}, {43, 0}},
                                 Running{{18, -1}, {43, -1}}, Running{{37, -1}, {43, -1}, {59, -1}}})
        require(!windowsCheckpointHandoff(unstaged), "An unstaged running set got a production handoff.");
    RetailSavedState later;
    later.completedScripts = {{59, -1}};
    bool stopped = false;
    try {
        requireWindowsCheckpointHandoff(later);
    } catch (const RetailSaveError& error) {
        const std::string what = error.what();
        stopped = what.find("ScriptManager::update 0x0033f511") != std::string::npos &&
                  what.find("SaveGame::LoadAndApply 0x0034425d") != std::string::npos &&
                  what.find("[59]") != std::string::npos;
    }
    require(stopped, "A script 59 checkpoint did not stop explicitly at ScriptManager::update.");
}

// OG-476: the AchievementManager the original leaves after a refused save. RetailAchievementState::loadAndApply is
// GSMainMenu::ctor's SaveGame::LoadAndApply (game not loaded): the stat (8) and achievement (16) blocks read before a
// short read stay applied. applyLoadGameFallback is the game-loaded ScriptManager::loadGame fallback: the blocks the
// refused LoadAndApply applied, then resetGame(false, -1)'s resetNumMissionStat (stats 24 / 49, achievements 0..5).
// OG-476: WeaponManager::lockAllWeapons 0x3319a1 over the save codec's model: the active context alone, list
// entries 1..9 locked (entry 0 stays), the active context's ammo 0; the other context keeps both.
// OG-492: the Windows checkpoint's tutorial / cutscene statics (WindowsCheckpointFlags: blocks 7, 9, 10, 11) through
// retail_save: each block in SampleAndSave 0x344821's place (7 after block 4 at 0x344b08, 9 / 10 / 11 after the stats
// at 0x344b78 / 0x344b8e / 0x344ba4, before block 12 at 0x344bc6), one BlockInt of the static's byte; read back by
// the codec (the menu's read), by Continue's ScriptManager::loadGame (retailCheckpointLoadGame) and by
// LoadAndApply's value > 0 test (0x344526..0x344530). OG-647: blocks 18 / 19 too, so the sniper and camera tutorials seen
// once stay away after a restart. Block 6 has no CityRender setter and stays unwritten.
void verifyCheckpointFlags()
{
    const auto require = [](bool condition, const std::string& message) {
        if (!condition) throw std::runtime_error("OG-492: " + message);
    };
    auto scripts = scriptTable(106);
    const auto cases = std::make_unique<std::vector<WindowsCheckpointFlags>>(std::vector<WindowsCheckpointFlags>{
        {false, false, false, false}, {true, false, false, false}, {false, true, false, false},
        {false, false, true, false}, {false, false, false, true}, {false, false, false, false, true, false},
        {false, false, false, false, false, true}, {true, true, true, true, true, true}});
    for (const auto& flags : *cases) {
        auto state = std::make_unique<RetailSavedState>();
        state->cash = 250;
        state->context = 0;
        state->position = SavePosition{1.f, 2.f, 3.f};
        state->armor[0] = 75;
        state->completedScripts = {{windowsOpeningCheckpointScript, -1}};
        state->statUpdates = {{0, 4}, {49, 2}};
        storeWindowsCheckpointFlags(*state, flags);
        const auto bytes = std::make_unique<SaveBytes>(encodeWindowsOpeningCheckpoint(*state));
        const auto blocks = std::make_unique<std::vector<SaveBlock>>(decodeRetailSave(*bytes));
        std::vector<int32_t> ids;
        for (const auto& block : *blocks) ids.push_back(block.id);
        require(ids == std::vector<int32_t>{-1, 0, 1, 17, 4, 7, 8, 8, 9, 10, 11, 12, 18, 19},
                "the checkpoint blocks are not in SampleAndSave's order (7 after 4, 9..11 after the stats, 18 / 19 last).");
        const bool values[6] = {flags.wantedTutorial, flags.deathCutscene, flags.bustedCutscene,
                                flags.failedMissionCutscene, flags.cameraTutorial, flags.sniperTutorial};
        const int32_t flagIds[6] = {7, 9, 10, 11, 18, 19};
        for (int i = 0; i < 6; ++i) {
            const auto block = std::find_if(blocks->begin(), blocks->end(),
                                            [&](const SaveBlock& entry) { return entry.id == flagIds[i]; });
            require(std::get<int32_t>(block->value) == int32_t{values[i]},
                    "block " + std::to_string(flagIds[i]) + " does not hold its static's byte.");
            // The BlockInt bytes: id, payload size 4, the value (Persistence::WriteBlock 0x3434ed).
            const SaveBytes expected{static_cast<uint8_t>(flagIds[i]), 0, 0, 0, 4, 0, 0, 0,
                                     static_cast<uint8_t>(values[i]), 0, 0, 0};
            require(std::search(bytes->begin(), bytes->end(), expected.begin(), expected.end()) != bytes->end(),
                    "block " + std::to_string(flagIds[i]) + " is not a BlockInt.");
        }
        require(windowsCheckpointFlags(restoreRetailSavedState(*blocks, 0)) == flags,
                "the codec's read did not restore the four statics.");
        const auto game = std::make_unique<RetailCheckpointGame>(retailCheckpointLoadGame(*bytes, *scripts));
        require(game->loaded && windowsCheckpointFlags(game->state) == flags,
                "Continue's ScriptManager::loadGame did not restore the four statics.");
        require(!game->state.callContactTutorial, "block 6 was written without a CityRender setter.");
        requireWindowsCheckpointState(game->state);
    }
    // Absent blocks leave resetGame(true, -1)'s cleared statics; a present block stores value > 0.
    require(windowsCheckpointFlags(RetailSavedState{}) == WindowsCheckpointFlags{},
            "an absent block did not read as resetGame's false.");
    const auto loose = std::make_unique<std::vector<SaveBlock>>(std::vector<SaveBlock>{
        {-1, int32_t{windowsOpeningCheckpointVersion}}, {4, SavePosition{1.f, 2.f, 3.f}}, {7, int32_t{-2}},
        {9, int32_t{5}}, {10, int32_t{0}}, {11, int32_t{1}}, {9, int32_t{0}}, {11, int32_t{2}}});
    const auto looseGame =
        std::make_unique<RetailCheckpointGame>(retailCheckpointLoadGame(encodeRetailSave(*loose), *scripts));
    require(windowsCheckpointFlags(looseGame->state) == WindowsCheckpointFlags{false, false, false, true},
            "LoadAndApply's value > 0 test or its last-block-wins store was not followed.");
}

void verifyLockAllWeaponsModel()
{
    for (const int32_t active : {0, 1}) {
        auto target = std::make_unique<RetailSavedStateTarget>(0);
        target->restoreWeapon(0, active, -1, -1, true);
        target->restoreWeapon(3, active, 4, 6, true);
        target->restoreWeapon(9, active, 0, 0, true);
        target->restoreWeapon(4, 1 - active, 2, 8, true);
        target->setAmmo(1, 20, active);
        target->setAmmo(1, 25, 1 - active);
        target->switchContext(active);
        target->lockAllWeapons();
        const auto& state = target->state;
        const auto weapon = [&](int32_t context, int32_t id) { return state.weapons.at({context, id}); };
        if (weapon(active, 0).locked || !weapon(active, 3).locked || !weapon(active, 9).locked ||
            weapon(active, 3).clip != 4 || weapon(active, 3).clipSize != 6 || weapon(1 - active, 4).locked ||
            state.ammo.at({active, 1}) != 0 || state.ammo.at({1 - active, 1}) != 25)
            throw std::runtime_error("lockAllWeapons did not lock the active context's weapons 1..9 and zero its ammo "
                                     "alone (context " + std::to_string(active) + ").");
    }
}

void verifyLoadGameFallbackAchievements()
{
    const auto makeCatalog = [] {
        auto catalog = std::make_unique<RetailAchievements>();
        catalog->stats.resize(50);
        catalog->missionCount = 10;
        catalog->missionPercent = 80;
        catalog->achievements.assign(8, RetailAchievement{0, {}, 0, 0});
        return catalog;
    };
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    // The menu read over a save cut inside its last block: everything before the cut is applied.
    const auto blocks = std::make_unique<std::vector<SaveBlock>>(std::vector<SaveBlock>{
        {-1, int32_t{0x30302}}, {8, SavePair{7, 9}}, {16, int32_t{6}}, {8, SavePair{24, 4}}, {16, int32_t{2}},
        {1, int32_t{500}}, {8, SavePair{11, 3}}});
    auto file = std::make_unique<SaveBytes>(encodeRetailSave(*blocks));
    file->pop_back(); // block 8 {11, 3} comes up short
    auto menu = std::make_unique<RetailAchievementState>(*makeCatalog());
    menu->setGameLoaded(false);
    require(!menu->loadAndApply(*file), "LoadAndApply accepted a save cut inside its last block.");
    require(menu->stat(7) == 9 && menu->stat(24) == 4 && menu->stat(11) == 0 && menu->completed(6) &&
                menu->completed(2) && menu->completedCount() == 2 && menu->takeNotifications().empty(),
            "The menu's LoadAndApply did not keep the stat and achievement blocks read before the short read.");
    // OG-478: GSMainMenu::ctor's LoadAndApply runs over the live AchievementManager with no reset: an empty file
    // changes nothing.
    require(!menu->loadAndApply(SaveBytes{}) && menu->completedCount() == 2 && menu->stat(7) == 9 &&
                menu->stat(24) == 4,
            "The menu's LoadAndApply over an empty file reset the live state.");
    // A whole file: the same, with the last stat.
    file = std::make_unique<SaveBytes>(encodeRetailSave(*blocks));
    require(menu->loadAndApply(*file) && menu->stat(11) == 3, "The menu's LoadAndApply refused a whole save.");
    // OG-478: what no block writes keeps the live value (a stat and an achievement the game set after the save), and
    // the completed-achievement queue the blocks fill is drained.
    {
        auto live = std::make_unique<RetailAchievementState>(*makeCatalog());
        live->setStat(30, 8);
        live->complete(5);
        live->setStat(7, 1);
        auto detached = std::make_unique<RetailAchievementState>(live->detached(false));
        require(!detached->gameLoaded() && detached->stat(30) == 8 && detached->completed(5),
                "RetailAchievementState::detached did not copy the live state with its own cleared word.");
        require(detached->loadAndApply(*file) && detached->stat(30) == 8 && detached->completed(5) &&
                    detached->stat(7) == 9 && detached->stat(11) == 3 && detached->completed(6) &&
                    detached->completed(2) && detached->completedCount() == 3 && detached->takeNotifications().empty(),
                "The menu's LoadAndApply over a live state reset what the save does not write.");
        // OG-479: the reverse, the next world session's copy of the menu's manager, reading the loader's word.
        auto loaded = std::make_unique<bool>(false);
        auto attached = std::make_unique<RetailAchievementState>(detached->attached(*loaded));
        require(!attached->gameLoaded() && attached->stat(30) == 8 && attached->completed(5) &&
                    attached->completed(6) && attached->completedCount() == 3,
                "RetailAchievementState::attached did not copy the menu state.");
        *loaded = true;
        require(attached->gameLoaded() && !detached->gameLoaded(),
                "RetailAchievementState::attached does not read the given word.");
        bool threw = false;
        try {
            attached->setGameLoaded(false);
        } catch (const std::exception&) {
            threw = true;
        }
        require(threw, "RetailAchievementState::attached kept a word of its own.");
        require(attached->achievement(0).category == makeCatalog()->achievements.at(0).category,
                "RetailAchievementState::achievement did not answer the catalogue entry.");
    }

    // The game-loaded fallback.
    auto saved = std::make_unique<RetailSavedState>();
    saved->statUpdates = {{7, 9}, {24, 5}, {49, 3}, {28, 7}};
    saved->completedAchievements = {2, 6, 5};
    auto game = std::make_unique<RetailAchievementState>(*makeCatalog());
    game->setStat(30, 8); // replaced: the state starts again
    game->applyLoadGameFallback(*saved);
    require(game->stat(7) == 9 && game->stat(24) == 0 && game->stat(49) == 0 && game->stat(28) == 7 &&
                game->stat(30) == 0,
            "applyLoadGameFallback did not keep the stats but 24 / 49.");
    require(!game->completed(2) && !game->completed(5) && game->completed(6) && game->completedCount() == 1 &&
                game->takeNotifications().empty(),
            "applyLoadGameFallback did not keep the achievements but 0..5.");
}

void verifyAchievementState()
{
    RetailAchievements catalog;
    catalog.stats.resize(50);
    catalog.missionCount = 10;
    catalog.missionPercent = 80;
    catalog.rules = {{3, 1, 5}, {1, 2, 6}};
    catalog.achievements = {{0, {0, 1}, 0, 0}, {0, {}, 0, 0}};
    RetailAchievementState menuState(catalog);
    menuState.setGameLoaded(false); // the main menu: GSLoading::s_bGameLoaded clear
    menuState.restore({{8, SavePair{0, 33}}, {16, int32_t{1}}});
    if (menuState.stat(0) != 33 || menuState.completedCount() != 1)
        throw std::runtime_error("Main menu recalculated saved progress before game load.");
    RetailAchievementState state(std::move(catalog));
    state.recordMissionCash(250);
    state.recordMissionEnded();
    state.recordCashSpent(100);
    state.recordCashSpent(200);
    if (state.stat(8) != 250 || state.stat(9) != 250 || state.stat(11) != 300 ||
        state.stat(49) != 1 || state.stat(0) != 8)
        throw std::runtime_error("Mission completion or spending did not update retail stats and progress.");
    state.setStat(49, 63);
    state.recordJump(12);
    state.recordJump(7);
    state.recordVehicleSpeed(130);
    state.recordVehicleSpeed(95);
    state.recordDamage(35);
    state.recordDamage(12);
    state.recordKilometerDriven();
    state.recordKilometerDriven();
    state.recordJumpRamps(1u << 4);
    state.recordJumpRamps(1u << 2);
    state.recordJumpRamps(1u << 4);
    if (state.stat(41) != ((1 << 4) | (1 << 2)))
        throw std::runtime_error("Ramp visits did not preserve previously recorded bits.");
    if (state.stat(16) != 12)
        throw std::runtime_error("Longest jump did not keep the maximum meter count.");
    state.setStat(1, 5);
    state.setStat(1, 0);
    if (state.completed(0)) throw std::runtime_error("Achievement completed before all rules matched.");
    state.setStat(2, 6);
    state.setStat(2, 6);
    if (!state.completed(0) || state.stat(0) != 90 || state.takeNotifications() != std::deque<size_t>{0})
        throw std::runtime_error("Achievement rule latching or notification failed.");

    RetailSavedState snapshot;
    snapshot.cash = 250;
    state.capture(snapshot);
    if (snapshot.cash != 250 || snapshot.statUpdates.size() != 50 ||
        snapshot.statUpdates.at(16).first != 16 || snapshot.statUpdates.at(16).second != 12 ||
        snapshot.statUpdates.at(41).second != ((1 << 4) | (1 << 2)) ||
        snapshot.completedAchievements != std::vector<int32_t>{0})
        throw std::runtime_error("Achievement capture lost retail stat or completion records.");
    const auto blocks = decodeRetailSave(encodeRetailSave(sampleRetailSave(snapshot, 0x30500, 0)));
    state.restore(blocks);
    if (!state.completed(0) || state.stat(14) != 130 || state.stat(16) != 12 || state.stat(17) != 2 ||
        state.stat(18) != 35 || state.stat(41) != ((1 << 4) | (1 << 2)) ||
        !state.takeNotifications().empty())
        throw std::runtime_error("Achievement snapshot failed to round-trip through the retail save codec.");

    state.restore({
        {8, SavePair{49, 63}}, {16, int32_t{1}}, {8, SavePair{0, 12}},
        {8, SavePair{99, 7}}, {16, int32_t{-1}}
    });
    if (state.completed(0) || !state.completed(1) || state.stat(0) != 12 || !state.takeNotifications().empty())
        throw std::runtime_error("Achievement save order, reset, or notification suppression failed.");
    verifyLoadGameFallbackAchievements();
}

void verifyFile(const std::filesystem::path& path, const std::filesystem::path& saveDirectory)
{
    const auto full = std::filesystem::absolute(path);
    ResourceFileSystem files(full.parent_path());
    const auto name = full.filename().u8string();
    const std::unique_ptr<IFileStream> file(files.openResource(name.c_str()));
    if (!file) throw std::runtime_error("Could not open retail save.");
    const auto blocks = readRetailSave(*file);
    const auto restored = restoreRetailSavedState(blocks, 0);
    if (std::filesystem::exists(full.parent_path() / "Achievements.gmap")) {
        const auto catalog = readRetailAchievements(files);
        for (const auto stat : restored.statUpdates)
            if (static_cast<size_t>(stat.first) >= catalog.stats.size())
                throw std::runtime_error("Save stat ID is outside the retail catalog.");
        for (const auto achievement : restored.completedAchievements)
            if (achievement < 0 || static_cast<size_t>(achievement) >= catalog.achievements.size())
                throw std::runtime_error("Save achievement ID is outside the retail catalog.");
        RetailAchievementState state(catalog);
        state.restore(blocks);
        for (const auto achievement : restored.completedAchievements)
            if (!state.completed(achievement))
                throw std::runtime_error("Saved achievement was not restored.");
        std::cout << catalog.achievements.size() << " achievements, " << catalog.rules.size() << " rules, "
                  << catalog.stats.size() << " stats validated against the save.\n";
    }
    if (!saveDirectory.empty()) {
        ResourceFileSystem menuFiles(full.parent_path(), saveDirectory);
        auto state = loadMenuAchievementState(menuFiles);
        if (!state || !state->takeNotifications().empty())
            throw std::runtime_error("Main-menu save restore failed.");
        for (const auto achievement : restored.completedAchievements)
            if (!state->completed(achievement))
                throw std::runtime_error("Main-menu restore lost a completed achievement.");
        std::cout << state->completedCount() << " achievements restored through the main-menu loader.\n";
    }
    if (std::filesystem::exists(full.parent_path() / "Achievements.gmap")) {
        // OG-476: the menu's LoadAndApply over an OpenGangstar.sav the codec refuses (the retail save cut inside its
        // last block): the stat and achievement blocks before the cut apply, as GSMainMenu::ctor 0x2e3014 does.
        namespace fs = std::filesystem;
        struct Scratch {
            fs::path path;
            ~Scratch()
            {
                std::error_code ignored;
                fs::remove_all(path, ignored);
            }
        } scratch{fs::temp_directory_path() / ("OpenGangstar-menu-save-" + std::to_string(GetCurrentProcessId()) + '-' +
                   std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
        ResourceFileSystem menuFiles(full.parent_path(), scratch.path);
        SaveBytes cut(static_cast<size_t>(file->size()));
        file->seek(0);
        if (file->read(cut.data(), cut.size()) != cut.size()) throw std::runtime_error("Could not read the retail save.");
        cut.pop_back();
        menuFiles.replaceSaveFile(windowsCheckpointFilename, cut);
        const auto menu = loadMenuAchievementSave(menuFiles, windowsCheckpointFilename);
        if (!menu) throw std::runtime_error("The menu's LoadAndApply skipped a truncated OpenGangstar.sav.");
        RetailSavedStateTarget applied(0);
        if (retailLoadAndApply(cut, applied)) throw std::runtime_error("LoadAndApply accepted the truncated save.");
        std::map<int32_t, int32_t> stats;
        for (const auto& stat : applied.state.statUpdates) stats[stat.first] = stat.second;
        for (const auto& [id, value] : stats)
            if (menu->stat(static_cast<size_t>(id)) != value)
                throw std::runtime_error("The menu's LoadAndApply lost stat " + std::to_string(id) + '.');
        for (const auto id : applied.state.completedAchievements)
            if (!menu->completed(static_cast<size_t>(id)))
                throw std::runtime_error("The menu's LoadAndApply lost achievement " + std::to_string(id) + '.');
        std::cout << menu->completedCount() << " achievements and " << stats.size()
                  << " stats applied from a truncated OpenGangstar.sav by the main-menu LoadAndApply.\n";
    }
    const auto serialized = encodeRetailSave(blocks);
    SaveBytes original(static_cast<size_t>(file->size()));
    file->seek(0);
    if (file->read(original.data(), original.size()) != original.size() || serialized != original)
        throw std::runtime_error("Retail save round trip changed the file bytes.");
    std::cout << blocks.size() << " save blocks round-tripped byte for byte.\n";
}

// OG-474: Continue over an OpenGangstar.sav. SaveGame::LoadAndApply 0x34425d returns false for an empty file
// (FileStream::Size() <= 0, before its resetGame) and for a block cut short (Persistence::ReadBlock); then
// ScriptManager::loadGame 0x33ef25 runs resetGame(false, -1) at 0x33ef74 and Continue is a New Game. Whatever
// LoadAndApply accepts loads as in the original: another version word, a missing version block, a trailing
// partial block header, a payload size word that disagrees with the block type, no cash or armor block.
// OG-476: a checkpoint cut inside its last block. The blocks before the cut stay applied, and loadGame's
// resetGame(false, -1) resets only what it stores: the New Game keeps the other context's ammo, the weapons' clips
// (locked on the active context), the position, the stats and achievements, the weapon limit and +0x17f.
// retailCheckpointFallbackUnmodelled lists what the CityRender start cannot hold.
void verifyCheckpointFallbackKeeps(ResourceFileSystem& files, const CityScriptProgram& program)
{
    const auto require = [](bool condition, const std::string& message) {
        if (!condition) throw std::runtime_error(message);
    };
    const auto blocks = std::make_unique<std::vector<SaveBlock>>(std::vector<SaveBlock>{
        {-1, int32_t{windowsOpeningCheckpointVersion}}, {0, int32_t{19}}, {1, int32_t{700}},
        {2, SaveWeapon{0, -1, -1, 0, 0}}, {2, SaveWeapon{3, 6, 4, 0, 0}}, {2, SaveWeapon{4, 8, 2, 1, 0}},
        {3, SaveAmmo{1, 0, 20}}, {3, SaveAmmo{1, 1, 25}}, {4, SavePosition{4.f, 5.f, 6.f}},
        {8, SavePair{7, 9}}, {8, SavePair{24, 5}}, {16, int32_t{6}}, {16, int32_t{2}}, {13, int32_t{3}},
        {14, int32_t{0}}, {17, SavePair{0, 30}}, {12, int32_t{0}}});
    auto file = std::make_unique<SaveBytes>(encodeRetailSave(*blocks));
    file->pop_back(); // block 12 comes up short
    files.replaceSaveFile(windowsCheckpointFilename, *file);
    const auto game = loadWindowsCheckpointGame(files, program);
    require(game && !game->loaded, "A checkpoint cut inside block 12 was not refused.");
    const auto& state = game->state;
    require(!state.cash && !state.armor[0] && state.completedScripts.empty(),
            "loadGame's resetGame(false, -1) left the cash, the armor or the scripts.");
    require(state.ammo.at({0, 1}) == 0 && state.ammo.at({1, 1}) == 25,
            "lockAllWeapons did not zero the active context's ammo alone.");
    require(!state.weapons.at({0, 0}).locked && state.weapons.at({0, 3}).locked && state.weapons.at({0, 3}).clip == 4 &&
                !state.weapons.at({1, 4}).locked,
            "lockAllWeapons did not lock the active context's weapons 1..9 alone.");
    require(state.position == SavePosition{4.f, 5.f, 6.f} && state.weaponLimit == 3 && state.playerFlag383 &&
                state.statUpdates.size() == 2 && state.completedAchievements.size() == 2,
            "The refused checkpoint's New Game lost what resetGame(false, -1) does not reset.");
    const auto unmodelled = retailCheckpointFallbackUnmodelled(*game);
    const auto has = [&](const std::string& prefix) {
        return std::any_of(unmodelled.begin(), unmodelled.end(),
                           [&](const std::string& line) { return line.rfind(prefix, 0) == 0; });
    };
    require(unmodelled.size() == 6 && has("ammo type 1 of context 1: 25") && has("weapon 3 of context 0 locked, clip 4") &&
                has("weapon 4 of context 1 unlocked, clip 2") && has("the respawn at the Respawn object nearest") &&
                has("the weapon limit 3") && has("PlayerTest +0x17f set"),
            "retailCheckpointFallbackUnmodelled did not list the kept values the CityRender start drops (" +
                std::to_string(unmodelled.size()) + " lines).");
    // An empty file keeps nothing.
    files.replaceSaveFile(windowsCheckpointFilename, SaveBytes{});
    const auto empty = loadWindowsCheckpointGame(files, program);
    require(empty && !empty->loaded && retailCheckpointFallbackUnmodelled(*empty).empty(),
            "An empty checkpoint's New Game kept a value.");
    // A loaded checkpoint ran no New Game.
    auto loaded = std::make_unique<RetailCheckpointGame>();
    loaded->loaded = true;
    bool refused = false;
    try {
        (void)retailCheckpointFallbackUnmodelled(*loaded);
    } catch (const std::logic_error&) {
        refused = true;
    }
    require(refused, "retailCheckpointFallbackUnmodelled accepted a loaded checkpoint.");
}

void verifyContinueFallback(ResourceFileSystem& files, const CityScriptProgram& program)
{
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    const auto put = [&](const SaveBytes& bytes) { files.replaceSaveFile(windowsCheckpointFilename, bytes); };
    // loadGame's move_idle, LoadAndApply's resetGame(true, -1) unless the file is empty, then loadGame's
    // resetGame(false, -1): 7 CityRender callees each.
    const auto refuses = [&](const SaveBytes& bytes) {
        put(bytes);
        const auto game = loadWindowsCheckpointGame(files, program);
        return game && !game->loaded && game->cityCalls.size() == (bytes.empty() ? 8u : 15u);
    };
    auto checkpoint = std::make_unique<RetailSavedState>();
    checkpoint->cash = 700;
    checkpoint->context = 0;
    checkpoint->position = SavePosition{4.f, 5.f, 6.f};
    checkpoint->armor[0] = 20;
    checkpoint->completedScripts = {{windowsPostLcCheckpointScript, -1}};
    const auto whole = std::make_unique<SaveBytes>(
        encodeRetailSave(sampleRetailSave(*checkpoint, windowsOpeningCheckpointVersion, 0)));

    // Refused: empty, and a cut into the last block's payload (block 12, 12 bytes: its 8-byte header stays whole,
    // so Persistence::PeekBlock succeeds and ReadBlock comes up short).
    require(refuses(SaveBytes{}), "An empty OpenGangstar.sav was not a New Game.");
    for (const size_t cut : {size_t{1}, size_t{3}, size_t{4}}) {
        auto truncated = std::make_unique<SaveBytes>(*whole);
        truncated->resize(whole->size() - cut);
        require(refuses(*truncated), "A truncated OpenGangstar.sav was not a New Game.");
    }
    // The menu still offers it (FileStream::Exist): the file is there, and the codec read refuses it.
    put(SaveBytes{});
    bool menuRefused = false;
    try {
        readWindowsOpeningCheckpoint(files);
    } catch (const std::runtime_error&) {
        menuRefused = true;
    }
    require(menuRefused && std::unique_ptr<IFileStream>(files.openSavedFile(windowsCheckpointFilename)) != nullptr,
            "The empty checkpoint vanished or the codec accepted it.");

    // Loaded: the whole file, and the same file with a trailing partial block header (Persistence::PeekBlock fails,
    // the loop ends with the result true).
    const auto loads = [&](const SaveBytes& bytes) {
        put(bytes);
        auto game = loadWindowsCheckpointGame(files, program);
        require(game && game->loaded && game->cityCalls.size() == 8, "LoadAndApply refused a checkpoint it accepts.");
        return std::move(game->state);
    };
    auto state = std::make_unique<RetailSavedState>(loads(*whole));
    require(state->cash == 700 && state->armor[0] == 20 && requireWindowsCheckpointHandoff(*state) == windowsPostLcCheckpointScript,
            "The whole checkpoint lost its fields.");
    for (const size_t extra : {size_t{1}, size_t{7}}) {
        auto trailing = std::make_unique<SaveBytes>(*whole);
        trailing->insert(trailing->end(), extra, 0x2a);
        state = std::make_unique<RetailSavedState>(loads(*trailing));
        require(state->cash == 700 && requireWindowsCheckpointHandoff(*state) == windowsPostLcCheckpointScript,
                "A trailing partial block header changed the checkpoint.");
    }
    // A cut that leaves less than the last block's header: the same, without that block (block 12, context 0).
    for (const size_t cut : {size_t{5}, size_t{11}}) {
        auto truncated = std::make_unique<SaveBytes>(*whole);
        truncated->resize(whole->size() - cut);
        state = std::make_unique<RetailSavedState>(loads(*truncated));
        require(state->cash == 700 && !state->context && state->position == checkpoint->position,
                "A cut inside the last block header did not load the earlier blocks.");
    }
    // Another version word, then no version block: LoadAndApply never compares block -1.
    auto blocks = std::make_unique<std::vector<SaveBlock>>(sampleRetailSave(*checkpoint, 0x12345, 0));
    state = std::make_unique<RetailSavedState>(loads(encodeRetailSave(*blocks)));
    require(state->cash == 700, "Another version word was refused.");
    blocks->erase(blocks->begin());
    state = std::make_unique<RetailSavedState>(loads(encodeRetailSave(*blocks)));
    require(state->cash == 700, "A checkpoint without the version block was refused.");
    // A cash block whose payload size word says 8: Persistence::ReadBlock reads by the block type and never
    // checks that word, so LoadAndApply restores the cash and reads the next block from the following bytes.
    auto sized = std::make_unique<SaveBytes>(*whole);
    for (size_t at = 0; at + 12 <= sized->size();) {
        int32_t id, size;
        std::memcpy(&id, sized->data() + at, 4);
        std::memcpy(&size, sized->data() + at + 4, 4);
        if (id == 1) {
            (*sized)[at + 4] = 8;
            break;
        }
        at += 8 + static_cast<size_t>(size);
    }
    state = std::make_unique<RetailSavedState>(loads(*sized));
    require(state->cash == 700 && requireWindowsCheckpointHandoff(*state) == windowsPostLcCheckpointScript,
            "A disagreeing payload size word changed what LoadAndApply restores.");
    // No cash and no armor block: resetGame's 0 (unset).
    checkpoint->cash.reset();
    checkpoint->armor[0].reset();
    state = std::make_unique<RetailSavedState>(
        loads(encodeRetailSave(sampleRetailSave(*checkpoint, windowsOpeningCheckpointVersion, 0))));
    require(!state->cash && !state->armor[0], "A checkpoint without cash or armor was refused.");
    // Still refused (no CityRender owner): context 1, and a negative cash.
    for (const auto& unsupported : {std::vector<SaveBlock>{{-1, int32_t{windowsOpeningCheckpointVersion}},
                                                           {0, int32_t{19}}, {4, SavePosition{1.f, 1.f, 1.f}},
                                                           {12, int32_t{1}}},
                                    std::vector<SaveBlock>{{0, int32_t{19}}, {1, int32_t{-5}},
                                                           {4, SavePosition{1.f, 1.f, 1.f}}}}) {
        put(encodeRetailSave(unsupported));
        bool refused = false;
        try {
            loadWindowsCheckpointGame(files, program);
        } catch (const std::runtime_error& error) {
            refused = std::string(error.what()).rfind("Unsupported Windows opening checkpoint: ", 0) == 0;
        }
        require(refused, "A checkpoint the CityRender start cannot restore was not refused.");
    }
    verifyCheckpointFallbackKeeps(files, program);
}

// OG-474: requireCheckpointResetState, the production check after Continue's restoreOpeningCheckpoint.
void verifyCheckpointResetState()
{
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    auto scripts = scriptTable(40);
    const auto file = std::make_unique<SaveBytes>(encodeRetailSave(
        {{-1, int32_t{windowsOpeningCheckpointVersion}}, {0, int32_t{windowsPostLcCheckpointScript}},
         {1, int32_t{5}}, {2, SaveWeapon{0, -1, -1, 0, 0}}, {2, SaveWeapon{3, 8, 2, 0, 1}},
         {4, SavePosition{1.f, 2.f, 3.f}}, {8, SavePair{24, 2}}, {8, SavePair{49, 3}}, {8, SavePair{49, 4}},
         {16, int32_t{1}}, {16, int32_t{9}}}));
    const auto game = std::make_unique<RetailCheckpointGame>(retailCheckpointLoadGame(*file, *scripts));
    require(game->loaded, "The reset-state fixture did not load.");
    // The state restoreOpeningCheckpoint leaves after the LC handoff.
    const auto good = [] {
        auto city = std::make_unique<RetailCheckpointCityState>();
        city->shopUnlocked = true;
        city->playerHealth = city->playerMaxHealth = 300;
        city->playerOnFoot = true;
        city->missionStats = std::array<int32_t, 2>{2, 4};
        city->missionAchievements = std::array<bool, 6>{false, true, false, false, false, false};
        return city;
    };
    requireCheckpointResetState(*game, *good());
    auto noCatalogue = good();
    noCatalogue->missionStats.reset();
    noCatalogue->missionAchievements.reset();
    requireCheckpointResetState(*game, *noCatalogue);

    const auto stops = [&](const RetailCheckpointGame& checked, const RetailCheckpointCityState& city,
                           const char* call) {
        try {
            requireCheckpointResetState(checked, city);
        } catch (const std::logic_error& error) {
            return std::string(error.what()).find(call) != std::string::npos;
        }
        return false;
    };
    using Edit = void (*)(RetailCheckpointCityState&);
    const std::vector<std::pair<Edit, const char*>> broken{
        {[](RetailCheckpointCityState& c) { c.missionState = 3; }, "ScriptManager::missionIdle"},
        {[](RetailCheckpointCityState& c) { c.missionId = 1; }, "ScriptManager::missionIdle"},
        {[](RetailCheckpointCityState& c) { c.missionConditions = 1; }, "ScriptManager::missionIdle"},
        {[](RetailCheckpointCityState& c) { c.shopUnlocked = false; }, "GameObjectManager::GetFirst"},
        {[](RetailCheckpointCityState& c) { c.shopLockUnlocked = true; }, "GameObjectManager::GetFirst"}, // OG-611
        {[](RetailCheckpointCityState& c) { c.shopTriggered = true; }, "GameObjectManager::GetFirst"},
        {[](RetailCheckpointCityState& c) { c.shopOpen = true; }, "GameObjectManager::GetFirst"},
        {[](RetailCheckpointCityState& c) { c.playerHealth = 299; }, "getMaxHealth"},
        {[](RetailCheckpointCityState& c) { c.wantedLevel = 1; }, "WantedLevelManager +8 = 0"},
        {[](RetailCheckpointCityState& c) { c.wantedPursuit = true; }, "WantedLevelManager +8 = 0"},
        {[](RetailCheckpointCityState& c) { c.playerOnFoot = false; }, "move_idle"},
        {[](RetailCheckpointCityState& c) { (*c.missionStats)[0] = 0; }, "resetNumMissionStat"},
        {[](RetailCheckpointCityState& c) { (*c.missionStats)[1] = 3; }, "resetNumMissionStat"},
        {[](RetailCheckpointCityState& c) { (*c.missionAchievements)[1] = false; }, "resetNumMissionStat"},
        {[](RetailCheckpointCityState& c) { (*c.missionAchievements)[0] = true; }, "resetNumMissionStat"}};
    for (const auto& [edit, call] : broken) {
        auto city = good();
        edit(*city);
        require(stops(*game, *city, call), "A broken reset value passed the Continue reset-state check.");
    }
    // The opening checkpoint (script 18) keeps the weapon shop locked.
    scripts = scriptTable(40);
    auto opening = std::make_unique<RetailCheckpointGame>(retailCheckpointLoadGame(
        encodeRetailSave({{0, int32_t{windowsOpeningCheckpointScript}}, {4, SavePosition{1.f, 2.f, 3.f}}}), *scripts));
    auto city = good();
    city->missionStats = std::array<int32_t, 2>{0, 0};
    city->missionAchievements = std::array<bool, 6>{};
    require(stops(*opening, *city, "GameObjectManager::GetFirst"), "Script 18 accepted an unlocked weapon shop.");
    city->shopUnlocked = false;
    requireCheckpointResetState(*opening, *city);
    // A weapon the save unlocks (other than Fists, weapon 0): the CityRender player has Fists alone.
    scripts = scriptTable(40);
    auto armed = std::make_unique<RetailCheckpointGame>(retailCheckpointLoadGame(
        encodeRetailSave({{0, int32_t{windowsOpeningCheckpointScript}}, {2, SaveWeapon{3, 8, 2, 0, 0}},
                          {4, SavePosition{1.f, 2.f, 3.f}}}), *scripts));
    require(stops(*armed, *city, "switchWeapon(true)"), "An unlocked saved weapon passed the unarmed check.");
    // The recorded calls: out of order, missing, unknown, or a New Game fallback.
    auto reordered = std::make_unique<RetailCheckpointGame>(*opening);
    std::swap(reordered->cityCalls[1], reordered->cityCalls[2]);
    require(stops(*reordered, *city, "out of the original order"), "Reordered loadGame calls passed.");
    reordered = std::make_unique<RetailCheckpointGame>(*opening);
    reordered->cityCalls.pop_back();
    require(stops(*reordered, *city, "out of the original order"), "A missing loadGame call passed.");
    reordered = std::make_unique<RetailCheckpointGame>(*opening);
    reordered->cityCalls.push_back("PlayerTest::unknown");
    require(stops(*reordered, *city, "out of the original order"), "An unknown loadGame call passed.");
    reordered = std::make_unique<RetailCheckpointGame>(*opening);
    reordered->loaded = false;
    require(stops(*reordered, *city, "New Game"), "A New Game fallback was checked as a restored checkpoint.");
}

// OG-647: Preferences::LoadAndApply over every block and every kind of damaged Gangstar2.preferences: what is applied, what
// loadRetailPreferences returns and reports, and that the file stays as it was.
void verifyPreferencesLoad(ResourceFileSystem& files, const std::filesystem::path& saves)
{
    struct Record final : RetailPreferencesTarget {
        std::string calls;
        void add(const char* name, int32_t value) { calls += name + std::to_string(value) + ' '; }
        void setSteeringMode(int32_t mode) override { add("steering", mode); }
        void setThrottleMode(int32_t mode) override { add("throttle", mode); }
        void loadPack(uint32_t) override {}
        void switchPack(uint32_t pack) override { add("pack", int32_t(pack)); }
        void enableAsianFont(bool) override {}
        void preloadGlyphs(bool) override {}
        void setScriptFlag4e(bool value) override { add("tutorials", value); }
        void setSfxVolume(float volume) override { add("sfx", int32_t(std::lround(volume * 100))); }
        void setMusicVolume(float volume) override { add("music", int32_t(std::lround(volume * 100))); }
        void setOrientation(int32_t value) override { add("orientation", value); }
    };
    const auto blocks = [](std::initializer_list<std::pair<int32_t, int32_t>> values) {
        SaveBytes bytes;
        for (const auto& [id, value] : values) writeRetailBlock(bytes, id, value);
        return bytes;
    };
    const auto all = blocks({{-1, 1}, {0, 2}, {1, 0x1c0000}, {2, 5}, {3, 0}, {4, 30}, {5, 40}, {6, 1}});
    const auto cut = [&](size_t size) { return SaveBytes(all.begin(), all.begin() + std::ptrdiff_t(size)); };
    auto unknown = cut(5 * 12); // -1..3, then an ID LoadAndApply never gets past
    const auto stray = blocks({{99, 0}, {4, 30}});
    unknown.insert(unknown.end(), stray.begin(), stray.end());
    struct Case {
        const char* name;
        std::optional<SaveBytes> file;
        bool applied;
        const char* damage; // the start of the report, "" when there is none
        const char* calls;
    };
    const std::vector<Case> cases{
        {"missing", std::nullopt, false, "", ""},
        {"intact", all, true, "", "steering2 throttle1835008 pack5 tutorials0 sfx30 music40 orientation1 "},
        {"block 0", blocks({{0, 0x200000}}), true, "", "steering2097152 "},
        {"block 3 set", blocks({{3, 1}}), true, "", "tutorials1 "},
        {"block 3 clear", blocks({{3, 0}}), true, "", "tutorials0 "},
        {"empty", SaveBytes{}, false, "The file is empty.", ""},
        {"payload cut", cut(6 * 12 - 2), false, "The file ends inside a block.", "steering2 throttle1835008 pack5 tutorials0 "},
        {"header cut", cut(5 * 12 + 3), true, "The file ends inside a block header.", "steering2 throttle1835008 pack5 tutorials0 "},
        {"unknown block", unknown, false, "Preferences::LoadAndApply does not terminate on block ID 99", "steering2 throttle1835008 pack5 tutorials0 "},
        // Case 1 falls into case 2, so the block after the throttle is read as the language, whatever its ID.
        {"block 1 last", blocks({{1, 0x30004}}), false, "The file ends inside a block.", "throttle196612 "},
    };
    for (const auto& test : cases) {
        const auto fail = [&](const std::string& what) {
            throw std::runtime_error(std::string("Preferences, ") + test.name + ": " + what);
        };
        std::error_code ignored;
        std::filesystem::remove(saves / retailPreferencesFilename, ignored);
        if (test.file) files.replaceSaveFile(retailPreferencesFilename, *test.file);
        Record record;
        const auto loaded = loadRetailPreferences(files, record);
        if (loaded.applied != test.applied) fail("LoadAndApply's return value is wrong.");
        if (test.damage[0] ? loaded.damage.rfind(test.damage, 0) != 0 : !loaded.damage.empty())
            fail("reported '" + loaded.damage + "'.");
        if (record.calls != test.calls) fail("applied " + record.calls);
        const std::unique_ptr<IFileStream> file(files.openSavedFile(retailPreferencesFilename));
        if (bool(file) != test.file.has_value()) fail("the file appeared or went away.");
        if (!file) continue;
        // The single-owner readers stop at the same place and never throw for damage.
        const std::string calls = test.calls;
        const auto volumes = readRetailAudioPreferences(*file);
        const bool hasVolumes = calls.find("sfx30") != std::string::npos;
        if (volumes.effects != (hasVolumes ? 0.3f : RetailAudioPreferences{}.effects) ||
            volumes.music != (hasVolumes ? 0.4f : RetailAudioPreferences{}.music))
            fail("the volumes reader disagrees.");
        const std::unique_ptr<IFileStream> again(files.openSavedFile(retailPreferencesFilename));
        const bool hasPack = calls.find("pack5") != std::string::npos;
        if (readRetailLanguagePreference(*again) != (hasPack ? std::optional{RetailLanguage::japanese} : std::nullopt))
            fail("the language reader disagrees.");
        const std::unique_ptr<IFileStream> last(files.openSavedFile(retailPreferencesFilename));
        SaveBytes left(size_t(last->size()));
        if (!left.empty()) last->read(left.data(), left.size());
        if (left != *test.file) fail("loading changed the file.");
    }
}

void verifySaveDirectory()
{
    namespace fs = std::filesystem;
    struct Scratch {
        fs::path path;
        ~Scratch()
        {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    } scratch{fs::temp_directory_path() / ("OpenGangstar-save-" + std::to_string(GetCurrentProcessId()) + '-' +
               std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
    const auto data = scratch.path / "retail";
    const auto saves = scratch.path / "saves";
    fs::create_directories(data);
    std::ofstream(data / "Gangstar2.sav", std::ios::binary) << "retail";
    ResourceFileSystem files(data, saves);
    const SaveBytes preferences{
        4, 0, 0, 0, 4, 0, 0, 0, 35, 0, 0, 0,
        5, 0, 0, 0, 4, 0, 0, 0, 120, 0, 0, 0
    };
    files.replaceSaveFile("Gangstar2.preferences", preferences);
    {
        const std::unique_ptr<IFileStream> file(files.openSavedFile("Gangstar2.preferences"));
        if (!file) throw std::runtime_error("Could not open retail preferences fixture.");
        const auto volumes = readRetailAudioPreferences(*file);
        if (volumes.effects != 0.35f || volumes.music != 1)
            throw std::runtime_error("Retail volume preferences were misrouted or not clamped.");
    }

    // Block 2 (the StringManager pack) is read by main.cpp before Application::Init; the volume blocks are kept.
    SaveBytes withLanguage = preferences;
    for (const uint8_t byte : {2, 0, 0, 0, 4, 0, 0, 0, 5, 0, 0, 0}) withLanguage.push_back(byte);
    files.replaceSaveFile(retailPreferencesFilename, withLanguage);
    {
        const std::unique_ptr<IFileStream> file(files.openSavedFile(retailPreferencesFilename));
        if (!file || readRetailLanguagePreference(*file) != RetailLanguage::japanese)
            throw std::runtime_error("Retail language pack was not read from block 2.");
        const auto volumes = readRetailAudioPreferences(*file);
        if (volumes.effects != 0.35f || volumes.music != 1)
            throw std::runtime_error("The language block changed the read volume levels.");
    }
    verifyPreferencesLoad(files, saves);
    const auto first = encodeRetailSave({{1, int32_t{10}}});
    const auto replacement = encodeRetailSave({{1, int32_t{20}}, {99, SaveBytes{2}}});
    files.replaceSaveFile("Gangstar2.sav", first);
    const auto read = [&] {
        const std::unique_ptr<IFileStream> file(files.openSavedFile("Gangstar2.sav"));
        if (!file || file->canWrite()) throw std::runtime_error("Save read opened a writable or missing file.");
        return encodeRetailSave(readRetailSave(*file));
    };
    if (read() != first) throw std::runtime_error("Could not read the first save.");
    files.replaceSaveFile("Gangstar2.sav", replacement);
    if (read() != replacement) throw std::runtime_error("Save replacement did not publish the new bytes.");

    struct Lock {
        HANDLE handle;
        ~Lock() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    };
    bool failed = false;
    {
        const Lock lock{CreateFileW((saves / "Gangstar2.sav").c_str(), GENERIC_READ, FILE_SHARE_READ,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
        if (lock.handle == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not lock test save.");
        try {
            files.replaceSaveFile("Gangstar2.sav", first);
        } catch (const std::system_error&) {
            failed = true;
        }
    }
    if (!failed || read() != replacement)
        throw std::runtime_error("A failed rename changed the previous save.");
    for (const auto& entry : fs::directory_iterator(saves))
        if (entry.path().extension() == L".tmp") throw std::runtime_error("Failed write left a temporary file.");

    RetailSavedState snapshot;
    snapshot.cash = 381;
    snapshot.armor = {20, 55};
    snapshot.position = SavePosition{1.f, -2.f, 3.f};
    snapshot.context = 0;
    snapshot.callContactTutorial = false;
    snapshot.wantedTutorial = true;
    snapshot.weapons.emplace(std::make_pair(1, 4), SaveWeapon{4, 12, 6, 1, 0});
    snapshot.ammo[{0, 2}] = 19;
    snapshot.completedScripts = {{17, -1}, {26, 1}};
    snapshot.statUpdates = {{3, 70}};
    snapshot.completedAchievements = {15, 18};
    writeRetailSave(files, snapshot, 0x30500, 0);
    const auto sampled = decodeRetailSave(read());
    const auto restored = restoreRetailSavedState(sampled, 0);
    if (sampled.front().id != -1 || std::get<int32_t>(sampled.front().value) != 0x30500 ||
        restored.cash != snapshot.cash || restored.position != snapshot.position ||
        restored.armor != snapshot.armor || restored.context != snapshot.context ||
        restored.callContactTutorial != false || restored.wantedTutorial != true ||
        restored.weapons.at({1, 4}).clip != 6 || restored.ammo != snapshot.ammo ||
        restored.completedScripts.size() != 2 || restored.completedScripts[0].context != -1 ||
        restored.completedScripts[1].context != 1 || restored.completedScripts[1].script != 26 ||
        restored.statUpdates.size() != 1 || restored.statUpdates[0].second != 70 ||
        restored.completedAchievements != snapshot.completedAchievements)
        throw std::runtime_error("Writing a sampled game state lost retail save fields.");
    RetailSavedState checkpoint;
    checkpoint.cash = 250;
    checkpoint.context = 0;
    checkpoint.position = SavePosition{10.f, 20.f, 30.f};
    checkpoint.armor[0] = 0;
    checkpoint.completedScripts = {{windowsOpeningCheckpointScript, -1}};
    checkpoint.statUpdates = {{49, 1}};
    if (readWindowsOpeningCheckpoint(files))
        throw std::runtime_error("A retail save incorrectly enabled the Windows checkpoint.");
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto resumed = readWindowsOpeningCheckpoint(files);
    if (!resumed || resumed->cash != checkpoint.cash || resumed->position != checkpoint.position ||
        resumed->armor != checkpoint.armor || resumed->statUpdates.size() != 1 || read() != encodeRetailSave(sampled))
        throw std::runtime_error("Windows checkpoint lost state or replaced the imported retail save.");
    checkpoint.cash = 350;
    checkpoint.completedScripts = {{windowsPostLcCheckpointScript, -1}};
    checkpoint.statUpdates = {{49, 2}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postLc = readWindowsOpeningCheckpoint(files);
    if (!postLc || postLc->cash != 350 || postLc->completedScripts.front().script != windowsPostLcCheckpointScript ||
        postLc->statUpdates.front().second != 2 || read() != encodeRetailSave(sampled))
        throw std::runtime_error("The LC checkpoint did not preserve the new handoff.");
    checkpoint.cash = 550;
    checkpoint.completedScripts = {{windowsPostLocoCheckpointScript, -1}};
    checkpoint.statUpdates = {{49, 3}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postLoco = readWindowsOpeningCheckpoint(files);
    if (!postLoco || postLoco->cash != 550 || postLoco->completedScripts.front().script != windowsPostLocoCheckpointScript ||
        postLoco->statUpdates.front().second != 3 || read() != encodeRetailSave(sampled))
        throw std::runtime_error("The Loco checkpoint did not preserve the payout and next mission.");
    checkpoint.cash = 850;
    checkpoint.completedScripts = {{windowsPostCooperCheckpointScript, -1}};
    checkpoint.statUpdates = {{49, 4}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postCooper = readWindowsOpeningCheckpoint(files);
    if (!postCooper || postCooper->cash != 850 ||
        postCooper->completedScripts.front().script != windowsPostCooperCheckpointScript ||
        postCooper->statUpdates.front().second != 4 || read() != encodeRetailSave(sampled))
        throw std::runtime_error("The Cooper checkpoint did not preserve the payout and next mission.");
    checkpoint.cash = 1250;
    checkpoint.completedScripts = {{windowsPostBrawlCheckpointScript, -1}};
    checkpoint.statUpdates = {{49, 5}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postBrawl = readWindowsOpeningCheckpoint(files);
    if (!postBrawl || postBrawl->cash != 1250 ||
        postBrawl->completedScripts.front().script != windowsPostBrawlCheckpointScript ||
        postBrawl->statUpdates.front().second != 5 || read() != encodeRetailSave(sampled))
        throw std::runtime_error("The C2M501 checkpoint did not preserve the payout and next mission.");

    checkpoint.cash = 3950;
    checkpoint.completedScripts = {{windowsPostVanCheckpointScript, -1}};
    checkpoint.statUpdates = {{49, 9}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postVan = readWindowsOpeningCheckpoint(files);
    if (!postVan || postVan->cash != 3950 ||
        postVan->completedScripts.front().script != windowsPostVanCheckpointScript ||
        postVan->statUpdates.front().second != 9 || read() != encodeRetailSave(sampled))
        throw std::runtime_error("The van checkpoint did not preserve the payout and next mission.");

    checkpoint.completedScripts = {{windowsPostScript19CheckpointScript, -1}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postScript19 = readWindowsOpeningCheckpoint(files);
    if (!postScript19 || postScript19->cash != checkpoint.cash ||
        postScript19->completedScripts.front().script != windowsPostScript19CheckpointScript ||
        read() != encodeRetailSave(sampled))
        throw std::runtime_error("Script 20 unlock did not survive a Windows checkpoint round trip.");

    checkpoint.completedScripts = {{windowsPostScript20CheckpointScript, -1}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postScript20 = readWindowsOpeningCheckpoint(files);
    if (!postScript20 || postScript20->cash != checkpoint.cash ||
        postScript20->completedScripts.front().script != windowsPostScript20CheckpointScript ||
        postScript20->statUpdates.size() != 1 || postScript20->statUpdates.front().second != 9 ||
        read() != encodeRetailSave(sampled))
        throw std::runtime_error("Script 32 unlock did not survive a Windows checkpoint round trip.");

    checkpoint.completedScripts = {{windowsPostScript32CheckpointScript, -1}};
    checkpoint.statUpdates = {{24, 1}, {49, 10}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postScript32 = readWindowsOpeningCheckpoint(files);
    if (!postScript32 || postScript32->cash != checkpoint.cash ||
        postScript32->completedScripts.front().script != windowsPostScript32CheckpointScript ||
        postScript32->statUpdates.size() != 2 || postScript32->statUpdates.front().second != 1 ||
        postScript32->statUpdates.back().second != 10 || read() != encodeRetailSave(sampled))
        throw std::runtime_error("Script 33 unlock did not preserve chapter and mission progress.");

    checkpoint.completedScripts = {{windowsPostScript33CheckpointScript, -1},
                                   {windowsPostScript33ParallelScript, -1}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postScript33 = readWindowsOpeningCheckpoint(files);
    if (!postScript33 || postScript33->cash != checkpoint.cash || postScript33->completedScripts.size() != 2 ||
        postScript33->completedScripts[0].script != windowsPostScript33CheckpointScript ||
        postScript33->completedScripts[1].script != windowsPostScript33ParallelScript ||
        read() != encodeRetailSave(sampled))
        throw std::runtime_error("Script 33 did not preserve both mission unlocks.");

    checkpoint.completedScripts[0].script = windowsPostScript36CheckpointScript;
    writeWindowsOpeningCheckpoint(files, checkpoint);
    const auto postScript36 = readWindowsOpeningCheckpoint(files);
    if (!postScript36 || postScript36->cash != checkpoint.cash || postScript36->completedScripts.size() != 2 ||
        postScript36->completedScripts[0].script != windowsPostScript36CheckpointScript ||
        postScript36->completedScripts[1].script != windowsPostScript33ParallelScript ||
        read() != encodeRetailSave(sampled))
        throw std::runtime_error("Script 36 did not preserve the next and parallel mission unlocks.");

    // OG-315: a checkpoint past script 37 is read (Continue is offered) with its running scripts
    // as LoadAndApply restores them over the ScriptManager; the stop is Continue's handoff.
    // OG-183: Continue's load is ScriptManager::loadGame(false) over a ScriptManager of the program.
    checkpoint.completedScripts = {{59, -1}};
    writeWindowsOpeningCheckpoint(files, checkpoint);
    auto program = std::make_unique<CityScriptProgram>(106, std::vector<CityScriptCommand>{{15u, {}}});
    const auto postScript58Game = loadWindowsCheckpointGame(files, *program);
    const auto* postScript58 = postScript58Game && postScript58Game->loaded ? &postScript58Game->state : nullptr;
    program->resize(59);
    const auto shortTableGame = loadWindowsCheckpointGame(files, *program);
    const auto* shortTable = shortTableGame && shortTableGame->loaded ? &shortTableGame->state : nullptr;
    const auto menuRead = readWindowsOpeningCheckpoint(files);
    if (!postScript58 || postScript58->completedScripts.size() != 1 ||
        postScript58->completedScripts.front().script != 59 || postScript58->cash != checkpoint.cash ||
        !menuRead || postScript58->statUpdates.size() != menuRead->statUpdates.size() ||
        postScript58->statUpdates.back().second != menuRead->statUpdates.back().second ||
        postScript58->position != checkpoint.position ||
        !shortTable || !shortTable->completedScripts.empty() || windowsCheckpointHandoff(postScript58->completedScripts))
        throw std::runtime_error("A script 59 checkpoint was not restored over the ScriptManager table.");
    // A checkpoint without the player fields is refused by Continue's load as by the menu's read.
    files.replaceSaveFile(windowsCheckpointFilename,
                          encodeRetailSave({{-1, int32_t{windowsOpeningCheckpointVersion}}, {1, int32_t{5}}}));
    bool refused = false;
    try {
        loadWindowsCheckpointGame(files, *program);
    } catch (const std::runtime_error& error) {
        refused = std::string(error.what()).rfind("Unsupported Windows opening checkpoint: no block 4", 0) == 0;
    }
    if (!refused) throw std::runtime_error("Continue loaded a checkpoint without the player fields.");
    verifyContinueFallback(files, *program);
    // OG-476: GSMainMenu::ctor's LoadAndApply returns before any block for an absent or empty file.
    files.replaceSaveFile(windowsCheckpointFilename, SaveBytes{});
    if (loadMenuAchievementSave(files, windowsCheckpointFilename) ||
        loadMenuAchievementSave(files, "OpenGangstar-absent.sav"))
        throw std::runtime_error("The menu's LoadAndApply read an absent or empty save.");
    ResourceFileSystem fresh(data, scratch.path / "fresh");
    if (loadWindowsCheckpointGame(fresh, *program) || readWindowsOpeningCheckpoint(fresh))
        throw std::runtime_error("An absent Windows checkpoint was loaded.");

    if (files.openSavedFile("../retail/Gangstar2.sav") || files.openSavefile("../retail/Gangstar2.sav"))
        throw std::runtime_error("A save filename escaped the save directory.");
    bool overlapRejected = false;
    try {
        ResourceFileSystem overlapping(data / "", data / "nested" / "saves");
    } catch (const std::runtime_error&) {
        overlapRejected = true;
    }
    if (!overlapRejected) throw std::runtime_error("Save directory overlapped retail resources.");

    {
        const std::unique_ptr<IFileStream> stream(files.openSavefile("compatibility.sav"));
        if (!stream || !stream->canWrite() || stream->write(first.data(), first.size()) != first.size() ||
            stream->size() != first.size()) throw std::runtime_error("The retail writable stream contract failed.");
        stream->seek(0);
        if (encodeRetailSave(readRetailSave(*stream)) != first)
            throw std::runtime_error("Could not read back the writable save stream.");
    }
    std::ifstream retail(data / "Gangstar2.sav", std::ios::binary);
    std::string marker;
    retail >> marker;
    if (marker != "retail") throw std::runtime_error("Save operation wrote into retail data.");
}
}

int wmain(int argc, wchar_t** argv)
try {
    if (argc > 3) {
        std::cerr << "Usage: retail_save_test [Gangstar2.sav [Windows save directory]]\n";
        return 2;
    }
    verifyCodec();
    verifyLockAllWeaponsModel();
    verifyRestore();
    verifyScriptManagerRestore();
    verifyCheckpointFlags();
    verifyCheckpointResetState();
    verifyAchievementState();
    verifySaveDirectory();
    if (argc >= 2) verifyFile(argv[1], argc == 3 ? argv[2] : L"");
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
