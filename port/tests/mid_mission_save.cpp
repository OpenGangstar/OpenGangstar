// OG-236: a save written while a mission is running (the post-Script-20 checkpoint).
//
// Original evidence (llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so):
// - Script::finalize 0x339c81: rewind, setState(0, -1), then getParent; a root script calls
//   ScriptManager::saveGame 0x33e8fd, which is SaveGame::SampleAndSave 0x344821.
// - SampleAndSave reads ScriptManager +8 / findScript / getParent / getState / +0x38, PlayerTest,
//   WeaponManager, GameObjectManager and AchievementManager only. It never reads ScriptManager
//   +0x3c (the Mission): no block stores the Mission's currentMissionId or state.
// - SaveGame::LoadAndApply 0x34425d calls ScriptManager::resetGame(true, -1) 0x33ed95 (at
//   0x344734), whose first statement is ScriptManager::missionIdle 0x33d2e1 -> Mission::idle
//   0x3365a5 (currentMissionId = -1, state 0).
// - ScriptManager::missionOver 0x33e889 -> Mission::end 0x336961, which returns 0 at once when
//   currentMissionId < 0 (0x336976..0x33697c): no addCash, no recordMissionCash (stats 8 / 9), no
//   recordMissionEnded (stat 49).
// So a save made mid-mission resumes with the Mission idle, and the later MissionOver of that
// mission pays nothing. With --assets the retail scripts are checked to be that case: root script 20
// starts mission 3 and ends with UnlockScript(32) and no MissionOver; script 32 has no MissionStart
// and its child script 9 has the MissionOver.
#include "game_assets.h"
#include "script_program.h"
#include "filesystem.h"
#include "retail_mission_lifecycle.h"
#include "retail_save.h"
#include "retail_script_vm.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace {
[[noreturn]] void fail(const std::string& message) { throw std::runtime_error(message); }
void require(bool condition, const std::string& message)
{
    if (!condition) fail(message);
}

constexpr int32_t script20 = 20;
constexpr int32_t script32 = 32;
constexpr int32_t script20Mission = 3; // script 20 command 2: MissionStart(3)

// Mission.cpp's callees, recorded. Every call the test does not expect is a failure.
class RecordingMissionHost final : public RetailMissionHost {
public:
    std::vector<std::string> calls;
    int32_t cash = 0, missionCash = 0, missionsEnded = 0;

    void clearInCutscene() override { calls.push_back("clearInCutscene"); }
    void sampleAndSave() override { unexpected("sampleAndSave"); }
    void setText(int32_t slot, int32_t textId) override
    {
        calls.push_back("setText " + std::to_string(slot) + ' ' + std::to_string(textId));
    }
    void setTouchScreenInputs(bool) override { unexpected("setTouchScreenInputs"); }
    void loadIntroSprite(const std::string&) override { unexpected("loadIntroSprite"); }
    void setIntroAnimation(int32_t) override { unexpected("setIntroAnimation"); }
    void restartIntroAnimation() override { unexpected("restartIntroAnimation"); }
    int32_t introAnimation() override { unexpected("introAnimation"); }
    bool introAnimationOver() override { unexpected("introAnimationOver"); }
    void updateIntroAnimation(int32_t) override { unexpected("updateIntroAnimation"); }
    void drawIntroAnimation() override { unexpected("drawIntroAnimation"); }
    void soundStop(int32_t sound) override { calls.push_back("soundStop " + std::to_string(sound)); }
    void playPriorityAudio(int32_t sound) override { calls.push_back("playPriorityAudio " + std::to_string(sound)); }
    void playSound(int32_t sound, bool) override { calls.push_back("playSound " + std::to_string(sound)); }
    bool hudVisible() override { unexpected("hudVisible"); }
    void hideHud() override { unexpected("hideHud"); }
    void showHud() override { unexpected("showHud"); }
    void resetWantedLevel() override { calls.push_back("resetWantedLevel"); }
    bool screenPressed() override { unexpected("screenPressed"); }
    bool blockingCommandsSkipped() override { unexpected("blockingCommandsSkipped"); }
    bool inCinematic() override { unexpected("inCinematic"); }
    void unloadAllSounds() override { calls.push_back("unloadAllSounds"); }
    void clearPhotoTargets() override { calls.push_back("clearPhotoTargets"); }
    void addCash(int32_t amount, int32_t) override
    {
        calls.push_back("addCash " + std::to_string(amount));
        cash += amount;
    }
    void recordMissionCash(int32_t amount) override
    {
        calls.push_back("recordMissionCash");
        missionCash += amount;
    }
    void recordMissionEnded() override
    {
        calls.push_back("recordMissionEnded");
        ++missionsEnded;
    }
    int32_t ambientSound() override { return 101; }
    bool evaluateCondition(int32_t, int32_t) override { unexpected("evaluateCondition"); }
    int32_t conditionCause(int32_t) override { unexpected("conditionCause"); }
    void drawCondition(int32_t) override { unexpected("drawCondition"); }
    void deleteCondition(int32_t) override { unexpected("deleteCondition"); }
    std::array<int32_t, 2> screenDimensions() override { unexpected("screenDimensions"); }
    void drawRectangle(uint8_t, int32_t, int32_t) override { unexpected("drawRectangle"); }

private:
    [[noreturn]] static void unexpected(const char* name) { fail(std::string("Unexpected Mission callee ") + name); }
};

// The state SampleAndSave reads after root script 20 finalized: script 20 is back in state 0 and
// its last command unlocked script 32 (state 2, context 0). The mission is not a source method.
class CheckpointSource final : public RetailSaveSource {
public:
    bool gameLoaded() override { return true; }
    int32_t scriptCount() override { return 106; }
    std::optional<int32_t> savedScript(int32_t id) override
    {
        return id == script32 ? std::optional<int32_t>(0) : std::nullopt;
    }
    int32_t cash() override { return 4321; }
    int32_t ammo(int32_t, int32_t) override { return 0; }
    RetailSaveWeaponState weapon(int32_t id, int32_t) override { return {id != 0, 0, 0}; }
    int32_t contextArmor(int32_t) override { return 0; }
    SavePosition position() override { return {1.f, 2.f, 3.f}; }
    bool flag(RetailSaveFlag) override { return false; }
    int32_t statCount() override { return 0; }
    int32_t stat(int32_t) override { fail("no stats"); }
    int32_t achievementCount() override { return 0; }
    bool achievementCompleted(int32_t) override { fail("no achievements"); }
    int32_t context() override { return 0; }
    int32_t weaponLimit() override { return -1; }
    uint8_t playerFlag383() override { return 0; }
};

// ScriptManager for resetGame: missionIdle runs Mission::idle on the running Mission.
class Manager final : public RetailScriptGameManager {
public:
    Manager(RetailMission& mission, RetailMissionHost& host) : mission(mission), host(host) {}
    int32_t idles = 0;
    std::vector<SaveScriptCompletion> completed;
    void missionIdle() override
    {
        ++idles;
        mission.idle(host);
    }
    void setWantedLevel(int32_t) override {}
    void processWantedLevel() override {}
    int32_t resetScripts(bool skipAutomaticScripts, int32_t scriptId) override
    {
        require(skipAutomaticScripts && scriptId == -1, "LoadAndApply runs resetGame(true, -1)");
        return 0;
    }
    bool findScript(int32_t id) override { return id >= 0 && id < 106; }
    void completeScript(int32_t id, int32_t context) override { completed.push_back({id, context}); }

private:
    RetailMission& mission;
    RetailMissionHost& host;
};

// resetGame's other statements: no objects; the player and statics are not under test here.
class World final : public RetailScriptGameWorld {
public:
    RetailScriptObject firstGameObject() override { return 0; }
    RetailScriptObject nextGameObject(RetailScriptObject) override { return 0; }
    int32_t objectCategory(RetailScriptObject) override { fail("no objects"); }
    void displayOnMinimap(RetailScriptObject, bool, bool) override { fail("no objects"); }
    void setSceneNodeVisible(RetailScriptObject, bool) override { fail("no objects"); }
    void shopLock(RetailScriptObject) override { fail("no objects"); }
    int32_t playerMaxHealth() override { return 100; }
    void setPlayerHealth(int32_t) override {}
    void setPlayerCash(int32_t) override {}
    void playerSwitchWeapon(bool) override {}
    void setPlayerActiveContextArmor(int32_t) override {}
    void setFlag(RetailSaveFlag, bool) override {}
    void lockAllWeapons() override {}
    void resetNumMissionStat() override {}
    void playerSetAnimation(const char*, int32_t, bool, bool, bool) override {}
    bool loadAndApplySave(RetailSaveTarget&) override { fail("not loadGame"); }
    RetailSaveTarget& saveWorld() override { fail("not loadGame"); }
};

// SaveGame::LoadAndApply's target: resetGame(true, -1) is the real ScriptManager::resetGame.
class Target final : public RetailSaveTarget {
public:
    Target(Manager& manager, World& world) : manager(manager), world(world) {}
    int32_t cash = 0;
    bool gameLoaded() override { return true; }
    void resetGame() override
    {
        int32_t unknown92 = 0;
        retailScriptManagerResetGame(manager, world, unknown92, true, -1);
    }
    void lockAllWeapons() override {}
    bool findScript(int32_t id) override { return manager.findScript(id); }
    void completeScript(int32_t id, int32_t context) override { manager.completeScript(id, context); }
    void setCash(int32_t value) override { cash = value; }
    void restoreWeapon(int32_t, int32_t, int32_t, int32_t, bool) override {}
    void setAmmo(int32_t, int32_t, int32_t) override {}
    void respawnAt(const SavePosition&) override {}
    void setFlag(RetailSaveFlag, bool) override {}
    int32_t statCount() override { return 0; }
    void setStat(int32_t, int32_t) override {}
    void completeAchievement(int32_t) override {}
    void switchContext(int32_t) override {}
    void limitToWeapon(int32_t) override {}
    void setPlayerFlag383() override {}
    void setActiveContextArmor(int32_t) override {}
    bool hasNewCompletedAchievements() override { return false; }
    void popCompletedAchievement() override {}

private:
    Manager& manager;
    World& world;
};

std::vector<CityMissionDefinition> syntheticMissions()
{
    std::vector<CityMissionDefinition> missions(5);
    for (size_t i = 0; i < missions.size(); ++i) {
        missions[i].cashReward = 100 * static_cast<int32_t>(i + 1);
        missions[i].completionTextId = 7000 + static_cast<int32_t>(i);
    }
    return missions;
}

// Mission 3 running (state 4), as script 20 leaves it when it finalizes.
void startRunning(RetailMission& mission)
{
    auto fields = mission.fields();
    fields.currentMissionId = script20Mission;
    fields.state = 4;
    mission.setFields(fields);
}

void checkMidMissionSave(const std::vector<CityMissionDefinition>& missions)
{
    const auto reward = missions.at(script20Mission).cashReward;
    require(reward > 0, "mission 3 pays a reward");

    // Without a save in between, script 32's (child 9's) MissionOver ends the running mission.
    {
        RetailMissionTextState text;
        RetailMission mission(text);
        mission.load(missions);
        RecordingMissionHost host;
        startRunning(mission);
        require(mission.end(host), "Mission::end of the running mission");
        require(host.cash == reward && host.missionCash == reward && host.missionsEnded == 1 &&
                mission.getState() == 5, "the running mission pays at its MissionOver");
    }

    // The save written at script 20's finalize, while mission 3 runs.
    RetailMissionTextState text;
    RetailMission mission(text);
    mission.load(missions);
    RecordingMissionHost host;
    startRunning(mission);
    CheckpointSource source;
    const auto bytes = retailSampleAndSave(source);
    require(bytes.has_value(), "SampleAndSave writes the file");
    const auto blocks = decodeRetailSave(*bytes);
    std::set<int32_t> ids;
    bool unlocked32 = false;
    for (const auto& block : blocks) {
        ids.insert(block.id);
        if (block.id == 15) {
            const auto pair = std::get<SavePair>(block.value);
            require(pair.first == script32 && pair.second == 0, "block 15 holds only script 32");
            unlocked32 = true;
        }
    }
    // SampleAndSave's block order (OG-228): -1, 15, 1, 3, 2, 17, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14,
    // 16, 18, 19. None is a Mission word.
    const std::set<int32_t> sampled{-1, 1, 2, 3, 4, 6, 7, 9, 10, 11, 12, 13, 14, 15, 17, 18, 19};
    require(ids == sampled && unlocked32, "the mid-mission save holds no Mission state");
    require(mission.fields().currentMissionId == script20Mission, "saving leaves the mission running");

    // Continue: LoadAndApply -> resetGame(true, -1) -> missionIdle -> Mission::idle.
    Manager manager(mission, host);
    World world;
    Target target(manager, world);
    host.calls.clear();
    require(retailLoadAndApply(*bytes, target), "LoadAndApply reads the mid-mission save");
    require(manager.idles == 1 && mission.fields().currentMissionId == -1 && mission.getState() == 0,
            "LoadAndApply leaves the Mission idle");
    require(manager.completed.size() == 1 && manager.completed[0].script == script32 &&
            manager.completed[0].context == 0 && target.cash == 4321, "LoadAndApply restores script 32 and cash");

    // Script 32's child 9 MissionOver: Mission::end early-outs.
    host.calls.clear();
    require(!mission.end(host), "Mission::end of an idle Mission returns false");
    require(host.calls == std::vector<std::string>{"clearInCutscene"} && host.cash == 0 &&
            host.missionCash == 0 && host.missionsEnded == 0 && mission.getState() == 0,
            "the resumed MissionOver pays nothing and records no mission end");
    std::cout << "mid-mission save: Mission idle after LoadAndApply; MissionOver pays 0 (running pays "
              << reward << ")\n";
}

bool hasOpcode(const std::vector<RetailScriptCommand>& script, int32_t opcode)
{
    return std::any_of(script.begin(), script.end(), [&](const auto& c) { return c.opcode == opcode; });
}

void checkRetailScripts(const char* root, std::vector<CityMissionDefinition>& missions)
{
    ResourceFileSystem files(root);
    const auto scripts = decodeRetailScriptProgram(loadCityScriptProgram(files));
    missions = loadCityMissions(files);
    require(scripts.size() == 106, "retail script count");
    const auto& s20 = scripts.at(script20);
    // Script 20: WaitCheckpoint, FadeOut, MissionStart(3), ..., UnlockScript(32) as its last command.
    require(s20.at(2).opcode == 65 && s20.at(2).number(1) == script20Mission, "script 20 command 2 MissionStart(3)");
    require(!hasOpcode(s20, 67), "script 20 has no MissionOver");
    require(s20.back().opcode == 3 && s20.back().number(1) == script32, "script 20 ends with UnlockScript(32)");
    // Script 20 is a root script (no PlayScript names it), so its finalize saves the game.
    for (size_t id = 0; id < scripts.size(); ++id)
        for (const auto& command : scripts[id])
            require(!(command.opcode == 1 && command.number(1) == script20), "no PlayScript(20)");
    const auto& s32 = scripts.at(script32);
    require(!hasOpcode(s32, 65), "script 32 has no MissionStart");
    const auto child = std::find_if(s32.begin(), s32.end(), [](const auto& c) { return c.opcode == 1; });
    require(child != s32.end() && child->number(1) == 9, "script 32 plays child script 9");
    // Script 32 command 54 PlayScript(9), 55 chapter end (113), 56 UnlockScript(33): the chapter end
    // and the Script 33 unlock follow the child's MissionOver whatever the Mission state.
    require(s32.size() > 56 && s32.at(54).opcode == 1 && s32.at(54).number(1) == 9 && s32.at(55).opcode == 113 &&
                s32.at(56).opcode == 3 && s32.at(56).number(1) == 33,
            "script 32 commands 54..56: PlayScript(9), chapter end, UnlockScript(33)");
    // Script 20's only unlocker is script 19 (command 132 UnlockScript(20)).
    int32_t unlockers = 0;
    for (size_t id = 0; id < scripts.size(); ++id)
        for (const auto& command : scripts[id])
            if (command.opcode == 3 && command.number(1) == script20) ++unlockers;
    require(unlockers == 1 && scripts.at(19).size() > 132 && scripts.at(19).at(132).opcode == 3 &&
                scripts.at(19).at(132).number(1) == script20,
            "script 20 is unlocked only by script 19 command 132");
    require(missions.size() > static_cast<size_t>(script20Mission) && missions.at(script20Mission).cashReward == 1500,
            "Missions.gmap mission 3 pays 1500");
    require(hasOpcode(scripts.at(9), 67) && !hasOpcode(scripts.at(9), 65),
            "child script 9 has the MissionOver and no MissionStart");
    std::cout << "retail scripts: root 20 starts mission 3 and unlocks 32; 32's child 9 ends it\n";
}
} // namespace

int main(int argc, char** argv)
{
    try {
        auto missions = syntheticMissions();
        if (argc == 3 && std::string(argv[1]) == "--assets") checkRetailScripts(argv[2], missions);
        else if (argc != 1) fail("usage: mid_mission_save_test [--assets <extracted game data>]");
        checkMidMissionSave(missions);
        std::cout << "mid_mission_save ok\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
