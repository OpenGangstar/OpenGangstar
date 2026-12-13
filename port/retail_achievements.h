#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

class FileSystemBase;
class ResourceFileSystem;
struct SaveBlock;
struct RetailSavedState;

struct RetailAchievementRule {
    int32_t operation, stat, threshold;
    bool matches(int32_t value) const;
};

struct RetailAchievement {
    int32_t category;
    std::vector<int32_t> rules;
    int32_t textId1, textId2;
};

struct RetailAchievementStat { int32_t type, format, textId; };

struct RetailAchievements {
    std::vector<RetailAchievementRule> rules;
    std::vector<RetailAchievement> achievements;
    std::vector<RetailAchievementStat> stats;
    std::vector<uint8_t> trailer;
    // Defaults match the recovered manager when the constants asset is unavailable.
    int32_t missionCount = 63;
    int32_t missionPercent = 90;
};

RetailAchievements readRetailAchievements(FileSystemBase& files);

// GSLoading::s_bGameLoaded (GSLoading::isGameLoaded 0x2e2b19) is read by addCompletedAchievement
// 0x34520d at every completion: updateProgressStat runs only while the game is loaded (OG-192). In
// a world the state reads the loader's word (RetailWorldLoader::gameLoadedWord, which world-load
// step 11 sets). A standalone state (the menus, the city playback, tests) owns its word.
class RetailAchievementState {
public:
    // Reads gameLoaded at each completion; the word outlives the state.
    RetailAchievementState(RetailAchievements catalog, const bool& gameLoaded);
    RetailAchievementState(RetailAchievements catalog, const bool&& gameLoaded) = delete;
    // Standalone: its own word, loaded (the in-game owners); setGameLoaded changes it.
    explicit RetailAchievementState(RetailAchievements catalog);
    // The standalone word's store; a state bound to an external word throws.
    void setGameLoaded(bool value);
    bool gameLoaded() const { return gameLoadedSource ? *gameLoadedSource : ownGameLoaded; }
    void reset();
    void restore(const std::vector<SaveBlock>& blocks);
    // OG-476: SaveGame::LoadAndApply 0x34425d over an opened file with GSLoading::s_bGameLoaded clear (GSMainMenu::ctor
    // 0x2e3014): retailLoadAndApply, so only the stat (8) and achievement (16) blocks apply, in file order and up to a
    // block cut short (the blocks read before it stay applied). Returns LoadAndApply's result. OG-478: over the live
    // state, with no reset (GSMainMenu::ctor resets nothing first, and LoadAndApply clears no stat or achievement):
    // what no block writes keeps its value, and an empty file changes nothing. The completed-achievement queue is
    // drained (LoadAndApply's hasNewCompletedAchievements / popCompletedAchievement loop).
    bool loadAndApply(const std::vector<uint8_t>& file); // SaveBytes
    // OG-478: the state the world leaves when it ends, as an application-lifetime AchievementManager: a copy reading its
    // own GSLoading::s_bGameLoaded word (`gameLoaded`) instead of the world loader's.
    RetailAchievementState detached(bool gameLoaded) const;
    // OG-479: the reverse, the application-lifetime AchievementManager the next world session keeps: a copy reading the
    // world loader's GSLoading::s_bGameLoaded word (`gameLoaded`, which outlives the copy).
    RetailAchievementState attached(const bool& gameLoaded) const;
    RetailAchievementState attached(const bool&& gameLoaded) const = delete;
    // OG-479: AchievementManager::getAchievementFromID 0x344d91's catalogue entry (+0 category, +12 / +16 text ids).
    const RetailAchievement& achievement(size_t id) const { return catalog.achievements.at(id); }
    // OG-481: AchievementManager::getStatFromID 0x344dc9's catalogue entry (+0 flags, +4 format, +8 text id).
    const RetailAchievementStat& statInfo(size_t id) const { return catalog.stats.at(id); }
    // OG-476: AchievementManager after ScriptManager::loadGame 0x33ef25 when SaveGame::LoadAndApply returned false
    // (game loaded): reset(), then the stat (8) and achievement (16) blocks that `state` holds (the ones LoadAndApply
    // applied before the short read; resetGame never clears the others), then loadGame's resetGame(false, -1) 0x33ef74
    // -> resetNumMissionStat 0x344ff1 (stats 24 / 49, achievements 0..5). Stat 28's bits of the weapon types
    // lockAllWeapons 0x3319a1 locks are not cleared here (no Weapon::getType catalogue): the caller reports it.
    void applyLoadGameFallback(const RetailSavedState& state);
    void capture(RetailSavedState& state) const;
    void setStat(size_t id, int32_t value);
    void recordJump(int32_t meters);
    void recordVehicleSpeed(int32_t kilometersPerHour);
    void recordDamage(int32_t healthLoss);
    void recordKilometerDriven();
    void recordChapterEnd();
    void recordMissionCash(int32_t amount);
    void recordMissionEnded();
    void recordCashSpent(int32_t amount);
    void recordRepair(int32_t amount);
    void recordJumpRamps(uint32_t mask);
    // OG-188: the AchievementManager counters this state lacked. Each one is the original body:
    // incrementStat 0x3459b1 is a wrapping s_stats[id] += amount and updateMaskStat 0x3458d5 is
    // s_stats[id] |= 1 << bit, both followed by updateStat(id) whatever the result. The stat IDs
    // index the catalog unchecked in the original; here an ID outside it throws std::out_of_range.
    void recordOnJump(int32_t bit);                // 0x345905: updateMaskStat(41, bit)
    void recordShopCarRental(int32_t bit);         // 0x345915: updateMaskStat(38, bit)
    void recordShopWeapon(int32_t bit);            // 0x345925: updateMaskStat(37, bit)
    void recordWeapon(int32_t type, bool locked);  // 0x345935: stat 28 bit set (unlocked) or cleared
    void recordWantedLevel(int32_t level);         // 0x345989: s_stats[26] = level; updateStat(26)
    void recordDeliverySideMission();              // 0x3459f1: incrementStat(48, 1)
    void recordAmbulanceSideMission();             // 0x345a01: incrementStat(47, 1)
    void recordTaxiSideMission();                  // 0x345a11: incrementStat(46, 1)
    void recordDrift(int32_t value);               // 0x345a31: setMaxStat(15), incrementStat(43, 1)
    void recordRanOverPed();                       // 0x345a49: incrementStat(20, 1)
    void recordBadgesEscaped(int32_t count);       // 0x345a59: incrementStat(22, count)
    void recordNbArrests();                        // 0x345a69: incrementStat(23, 1)
    void recordCarStolen(int32_t type);            // 0x345a79: incrementStat(21, 1), stat 29 |= 1 << type
    void recordDestroyedVehicle();                 // 0x345ae5: incrementStat(12, 1) (the Vehicle is unread)
    void recordArmor(int32_t itemId);              // 0x345b1d: incrementStat(7, 1), updateMaskStat(40, id)
    void recordHealthPack(int32_t itemId);         // 0x345b41: incrementStat(6, 1), updateMaskStat(39, id)
    void recordDroppedCash(int32_t amount);        // 0x345b85: incrementStat(8 and 10, amount)
    // AchievementManager::recordDeath 0x345ba5, after its Character::isPlayer test: the player
    // branch, and the NPC branch on the +428 category (cop is read for categories 5 and 6 only).
    void recordPlayerDeath();
    void recordNpcDeath(int32_t category, bool cop);
    // 0x344ff1: stats 24 and 49 = 0 and achievements 0..5 uncompleted, without updateStat, then
    // updateProgressStat. Rule latches and the completed-achievement queue are untouched.
    void resetNumMissionStat();
    void complete(size_t id);
    // OG-192: the SaveGame::LoadAndApply reads of the AchievementManager statics.
    size_t statCount() const { return stats.size(); }              // AchievementManager::s_statCount
    // OG-228: AchievementManager::s_achievementCount 0x4bb3ec, the catalogue count init reads from
    // the achievement file (readRetailAchievements' count(20)); SaveGame::SampleAndSave 0x344c10.
    size_t achievementCount() const { return achievementComplete.size(); }
    // 0x34505d: s_completedAchievements is not empty (the original counts the list nodes).
    bool hasNewCompletedAchievements() const { return !notifications.empty(); }
    // 0x345c1d: unlink and free the first node; its Achievement* (NULL for an empty list) as an ID.
    std::optional<size_t> popCompletedAchievement();
    int32_t stat(size_t id) const { return stats.at(id); }
    bool completed(size_t id) const { return achievementComplete.at(id); }
    size_t completedCount() const;
    std::deque<size_t> takeNotifications();

private:
    bool evaluateRule(size_t id);
    void updateProgress();
    void incrementStat(size_t id, int32_t amount);  // AchievementManager::incrementStat 0x3459b1
    void setMaxStat(size_t id, int32_t value);      // AchievementManager::setMaxStat 0x34582d
    void maskStat(size_t id, int32_t bit);    // AchievementManager::updateMaskStat 0x3458d5

    RetailAchievements catalog;
    std::vector<std::vector<size_t>> statRules, ruleAchievements;
    std::vector<int32_t> stats;
    std::vector<bool> ruleComplete, achievementComplete;
    std::deque<size_t> notifications;
    const bool* gameLoadedSource = nullptr; // the external GSLoading::s_bGameLoaded, or null
    bool ownGameLoaded = true;              // the standalone word
};

std::optional<RetailAchievementState> loadMenuAchievementState(ResourceFileSystem& files,
                                                                const RetailSavedState* checkpoint = nullptr);
// OG-476: the main menu's achievements, GSMainMenu::ctor 0x2e2ff5's SaveGame::LoadAndApply(SaveGame::
// GetDefaultFilename()) 0x2e3014 with the game unloaded, over `filename` in the save directory (RetailAchievementState::
// loadAndApply): a file the save codec refuses (a block cut short, a trailing partial header) still applies its
// stat and achievement blocks up to the short read. nullopt when the file is absent or empty (LoadAndApply applies
// nothing). Throws RetailSaveError where LoadAndApply does not terminate or writes before s_stats.
std::optional<RetailAchievementState> loadMenuAchievementSave(ResourceFileSystem& files, const char* filename);
// OG-478: the same LoadAndApply over a live state (the AchievementManager a quit to the menu leaves, MenuRuntime), with
// no reset. False, and nothing applied, when the file is absent or empty.
bool applyMenuAchievementSave(ResourceFileSystem& files, const char* filename, RetailAchievementState& live);
