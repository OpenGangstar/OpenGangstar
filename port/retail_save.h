#pragma once

#include "retail_text.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

class IFileStream;
class ResourceFileSystem;

struct SavePair { int32_t first, second; };
struct SaveAmmo { int32_t type, context, count; };
struct SaveWeapon { int32_t id, clipSize, clip, context; uint8_t locked; };
using SavePosition = std::array<float, 3>;
using SaveBytes = std::vector<uint8_t>;
using SaveValue = std::variant<int32_t, SavePair, SaveAmmo, SaveWeapon, SavePosition, std::string, SaveBytes>;

struct SaveBlock {
    int32_t id;
    SaveValue value;
};

struct SaveScriptCompletion { int32_t script, context; };

// State supplied by the save after the retail reset, with absent fields left unset.
struct RetailSavedState {
    std::optional<int32_t> cash, context, weaponLimit;
    std::optional<SavePosition> position;
    std::optional<bool> callContactTutorial, wantedTutorial, deathCutscene,
        bustedCutscene, failedMissionCutscene, cameraTutorial, sniperTutorial;
    bool playerFlag383 = false;
    std::array<std::optional<int32_t>, 2> armor;
    // Keys are (context, weapon ID) and (context, ammo type).
    std::map<std::pair<int32_t, int32_t>, SaveWeapon> weapons;
    std::map<std::pair<int32_t, int32_t>, int32_t> ammo;
    std::vector<SaveScriptCompletion> completedScripts;
    std::vector<SavePair> statUpdates;
    std::vector<int32_t> completedAchievements;
};

struct RetailAudioPreferences {
    float effects = 0.8f;
    float music = 0.8f;
};

inline constexpr char retailPreferencesFilename[] = "Gangstar2.preferences";
inline constexpr char retailSaveFilename[] = "Gangstar2.sav";
inline constexpr char windowsCheckpointFilename[] = "OpenGangstar.sav";
inline constexpr int32_t windowsOpeningCheckpointScript = 18;
inline constexpr int32_t windowsPostLcCheckpointScript = 25;
inline constexpr int32_t windowsPostLocoCheckpointScript = 26;
inline constexpr int32_t windowsPostCooperCheckpointScript = 27;
inline constexpr int32_t windowsPostBrawlCheckpointScript = 28;
inline constexpr int32_t windowsPostBasketballCheckpointScript = 29;
inline constexpr int32_t windowsPostDeliveryCheckpointScript = 30;
inline constexpr int32_t windowsPostCooperDeliveryCheckpointScript = 31;
inline constexpr int32_t windowsPostVanCheckpointScript = 19;
inline constexpr int32_t windowsPostScript19CheckpointScript = 20;
inline constexpr int32_t windowsPostScript20CheckpointScript = 32;
inline constexpr int32_t windowsPostScript32CheckpointScript = 33;
inline constexpr int32_t windowsPostScript33CheckpointScript = 36;
inline constexpr int32_t windowsPostScript33ParallelScript = 43;
inline constexpr int32_t windowsPostScript36CheckpointScript = 37;
inline constexpr int32_t windowsOpeningCheckpointVersion = 0x30500;
RetailAudioPreferences readRetailAudioPreferences(IFileStream& file);
std::optional<RetailLanguage> readRetailLanguagePreference(IFileStream& file);
// OG-398: the preferences' only writer is Preferences::SampleAndSave 0x3438e5 (sampleAndSaveRetailPreferences over
// the application's RetailWorldPreferences), reached from Widgets::Volumes::OnEvent and Widgets::Language::OnEvent.

std::vector<SaveBlock> decodeRetailSave(const SaveBytes& bytes);
std::vector<SaveBlock> readRetailSave(IFileStream& file);
SaveBytes encodeRetailSave(const std::vector<SaveBlock>& blocks);
// SaveGame::LoadAndApply's dispatch into the reset-then-restore state model. scriptCount is the
// loaded game's ScriptManager +8 (OG-315): ScriptManager::findScript 0x33d021 is non-null only for
// ids below it, so block 0 / 15 scripts past the table are not restored. nullopt is the save codec
// alone (no game and no ScriptManager): every block 0 / 15 script is recorded as saved.
RetailSavedState restoreRetailSavedState(const std::vector<SaveBlock>& blocks, int32_t resetContext,
                                         std::optional<int32_t> scriptCount = std::nullopt);
std::vector<SaveBlock> sampleRetailSave(const RetailSavedState& state, int32_t version, int32_t resetContext);
void writeRetailSave(const ResourceFileSystem& files, const RetailSavedState& state,
                     int32_t version, int32_t resetContext);
void writeWindowsOpeningCheckpoint(const ResourceFileSystem& files, const RetailSavedState& state);
// The Windows checkpoint (OpenGangstar.sav). Validates the player fields every production checkpoint
// stores; the restored scripts are those of SaveGame::LoadAndApply over a ScriptManager of
// scriptCount scripts (see restoreRetailSavedState). Which of them production can stage is
// windowsCheckpointHandoff's question, asked when Continue loads the game, not here.
std::optional<RetailSavedState> readWindowsOpeningCheckpoint(const ResourceFileSystem& files,
                                                             std::optional<int32_t> scriptCount = std::nullopt);
// OG-315: the scripts a Windows checkpoint leaves running (SaveGame::LoadAndApply 0x34425d after
// ScriptManager::resetGame(true, -1) 0x33ed95: every script locked, then Script::setState(2, context)
// 0x33922d per restored block 0 / 15) mapped to the production handoff that stages them: the
// checkpoint script id (windows*CheckpointScript). nullopt: production has no Script VM site that
// runs that set (scripts past 37, a lone 37 or 43, a context other than -1, ...).
std::optional<int32_t> windowsCheckpointHandoff(const std::vector<SaveScriptCompletion>& running);
// windowsCheckpointHandoff, or a RetailSaveError naming ScriptManager::update 0x33f511 /
// Script::execute 0x33cf55 and the restored scripts production cannot run.
int32_t requireWindowsCheckpointHandoff(const RetailSavedState& state);

// ---------------------------------------------------------------------------------------------
// Original SaveGame / Persistence / Preferences (OG-127). See SAVES.md.

class RetailSaveError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// The tutorial and cutscene booleans, by the block ID that stores each one.
enum class RetailSaveFlag : int32_t {
    callContactTutorial = 6,    // Checkpoint::s_bTutoCallContact
    wantedTutorial = 7,         // WantedLevelManager::s_bTutoWantedLevel
    deathCutscene = 9,          // GSFailure::s_bCutsceneDie
    bustedCutscene = 10,        // GSFailure::s_bCutsceneBusted
    failedMissionCutscene = 11, // GSFailure::s_bCutsceneMissionFailed
    cameraTutorial = 18,        // CControlManager::s_cameraTutorial
    sniperTutorial = 19,        // CControlManager::s_sniperTutorial
};
inline constexpr std::array<RetailSaveFlag, 7> retailSaveFlags{
    RetailSaveFlag::callContactTutorial, RetailSaveFlag::wantedTutorial, RetailSaveFlag::deathCutscene,
    RetailSaveFlag::bustedCutscene, RetailSaveFlag::failedMissionCutscene, RetailSaveFlag::cameraTutorial,
    RetailSaveFlag::sniperTutorial};

struct RetailSaveWeaponState {
    bool locked = true;   // Weapon::isLocked 0x330379
    int32_t clip = 0;     // Weapon::getClip 0x330361
    int32_t clipSize = 0; // Weapon::getClipSize 0x33035d
};

// Everything SaveGame::SampleAndSave 0x344821 reads, in its order of first use. Weapons, ammo and the limit
// are RetailWeaponSaveSource's (retail_weapon_manager.h) over the native RetailWeaponManager.
class RetailSaveSource {
public:
    virtual ~RetailSaveSource() = default;
    virtual bool gameLoaded() = 0;                       // GSLoading::isGameLoaded 0x2e2b19
    virtual int32_t scriptCount() = 0;                   // ScriptManager +0x08
    // findScript(id) 0x33d021 is non-null, Script::getParent is null and getState != 0:
    // the script's context (Script +0x38). Otherwise nullopt.
    virtual std::optional<int32_t> savedScript(int32_t id) = 0;
    virtual int32_t cash() = 0;                          // PlayerTest +0x1a4
    virtual int32_t ammo(int32_t type, int32_t context) = 0; // WeaponManager::getAmmo 0x331409
    // WeaponManager::getWeaponInList 0x3314d5, then isLocked, getClip and getClipSize.
    virtual RetailSaveWeaponState weapon(int32_t id, int32_t context) = 0;
    virtual int32_t contextArmor(int32_t context) = 0;   // PlayerTest +0x1fc[context]
    virtual SavePosition position() = 0;                 // PlayerTest +4 vtable +0x30 (GetPosition)
    virtual bool flag(RetailSaveFlag flag) = 0;
    virtual int32_t statCount() = 0;                     // AchievementManager::s_statCount
    virtual int32_t stat(int32_t id) = 0;                // s_stats[id].getValue 0x344d8d
    virtual int32_t achievementCount() = 0;              // AchievementManager::s_achievementCount
    virtual bool achievementCompleted(int32_t id) = 0;   // getAchievementFromID(id) +0x14 bit 1
    virtual int32_t context() = 0;                       // PlayerTest +0x1ac
    virtual int32_t weaponLimit() = 0;                   // WeaponManager::getWeaponLimitedTo(-1) 0x3311d1
    virtual uint8_t playerFlag383() = 0;                 // PlayerTest +0x17f (byte)
};

// Everything SaveGame::LoadAndApply 0x34425d calls, in its order of first use.
class RetailSaveTarget {
public:
    virtual ~RetailSaveTarget() = default;
    virtual bool gameLoaded() = 0;                       // GSLoading::isGameLoaded 0x2e2b19
    virtual void resetGame() = 0;                        // ScriptManager::resetGame(true, -1) 0x33ed95
    virtual void lockAllWeapons() = 0;                   // WeaponManager::lockAllWeapons 0x3319a1
    virtual bool findScript(int32_t id) = 0;             // ScriptManager::findScript 0x33d021 != null
    virtual void completeScript(int32_t id, int32_t context) = 0; // Script::setState(2, context) 0x33922d
    virtual void setCash(int32_t cash) = 0;              // PlayerTest::setCash 0x300ded
    // getWeaponInList(id, context) 0x3314d5; setClip 0x330385; setClipSize 0x330381;
    // unlock 0x330835 when the saved weapon is not locked.
    virtual void restoreWeapon(int32_t id, int32_t context, int32_t clip, int32_t clipSize, bool unlock) = 0;
    virtual void setAmmo(int32_t type, int32_t count, int32_t context) = 0; // WeaponManager::setAmmo 0x33161d
    virtual void respawnAt(const SavePosition& position) = 0; // SetPosition (+4 vtable +0x40), Respawn 0x3049e5
    virtual void setFlag(RetailSaveFlag flag, bool value) = 0;
    virtual int32_t statCount() = 0;                     // AchievementManager::s_statCount
    virtual void setStat(int32_t id, int32_t value) = 0; // s_stats[id].value = value; updateStat(id) 0x3457d9
    virtual void completeAchievement(int32_t id) = 0;    // AchievementManager::completeAchievement 0x345255
    virtual void switchContext(int32_t context) = 0;     // PlayerTest::switchContext(context, false) 0x301a75
    virtual void limitToWeapon(int32_t id) = 0;          // WeaponManager::limitToWeapon(id, -1) 0x331495
    virtual void setPlayerFlag383() = 0;                 // PlayerTest +0x17f = 1
    virtual void setActiveContextArmor(int32_t value) = 0; // PlayerTest +0x1fc[+0x1ac] = value (clamped)
    virtual bool hasNewCompletedAchievements() = 0;      // 0x34505d
    virtual void popCompletedAchievement() = 0;          // 0x345c1d
};

// The Persistence/SaveGame block classes. The reader picks one from the block ID, never from the
// payload size field.
enum class RetailBlockType {
    integer,  // Persistence::BlockInt (Size 12)
    pair,     // Persistence::BlockIntPair (Size 16)
    text,     // Persistence::BlockString (Size 12 + length)
    position, // SaveGame::BlockV3D (Size 20)
    ammo,     // SaveGame::BlockAmmo (Size 20)
    weapon,   // SaveGame::BlockWeapon (Size 25)
};
// The class SaveGame::LoadAndApply reads for a block ID; nullopt outside -1..19.
std::optional<RetailBlockType> retailSaveBlockType(int32_t id);

// Persistence over an opened file image. The FileStream reads like fread (a short read at the end
// of the file advances to the end) and Persistence compares the bytes consumed with Block::Size.
class RetailPersistenceReader {
public:
    // BlockString lengths from this size on are refused: the original allocates length + 1
    // bytes and stores text[length], which the port does not reproduce.
    static constexpr int32_t stringLimit = 1 << 20;
    explicit RetailPersistenceReader(const SaveBytes& bytes) : bytes(bytes) {}
    size_t tell() const { return offset; }
    // Persistence::PeekBlock 0x343309: reads a block header and seeks back.
    bool peekBlock(int32_t& id, int32_t& payloadSize);
    // Persistence::ReadBlock 0x343559. value and id receive what was read even when it fails
    // (DataStream::ReadInt zero-fills a short read).
    bool readBlock(RetailBlockType type, SaveValue& value, int32_t& id);
    // Persistence::SeekBlock 0x34365d.
    bool seekBlock(int32_t id);

private:
    uint32_t readWord();
    size_t take(size_t count);
    const SaveBytes& bytes;
    size_t offset = 0;
};

// Persistence::WriteBlock 0x3434ed with the Block::Write of the value's block class: ID, then
// Size() - 8, then the fields (BlockWeapon writes ID, clipSize, clip, context, locked).
void writeRetailBlock(SaveBytes& file, int32_t id, const SaveValue& value);

// SaveGame::SampleAndSave 0x344821: nullopt when no game is loaded (nothing is written).
std::optional<SaveBytes> retailSampleAndSave(RetailSaveSource& source);
// SaveGame::LoadAndApply 0x34425d over an opened file. Throws RetailSaveError where the original
// does not terminate (a block ID outside -1..19) or writes before s_stats (a negative stat ID).
bool retailLoadAndApply(const SaveBytes& file, RetailSaveTarget& target);
// The same dispatch over already decoded blocks (restoreRetailSavedState and the achievement
// restore). Blocks outside -1..19 are skipped here instead.
bool applyRetailSaveBlocks(const std::vector<SaveBlock>& blocks, RetailSaveTarget& target);

// SaveGame::GetDefaultFilename is <save path>Gangstar2.sav. These write and read it in the
// ResourceFileSystem save directory, never in the retail data directory.
bool sampleAndSaveRetailGame(const ResourceFileSystem& files, RetailSaveSource& source,
                             const char* filename = retailSaveFilename);
bool loadAndApplyRetailGame(const ResourceFileSystem& files, RetailSaveTarget& target,
                            const char* filename = retailSaveFilename);

// RetailSaveTarget into a RetailSavedState: the reset-then-restore model of restoreRetailSavedState.
// state.completedScripts are the scripts Script::setState(2, context) restarts: with a ScriptManager
// (scriptCount), the running set of its script table after LoadAndApply, since resetGame(true, -1)
// locks every script first and starts none (skipAutomaticScripts).
class RetailSavedStateTarget final : public RetailSaveTarget {
public:
    explicit RetailSavedStateTarget(int32_t resetContext, std::optional<int32_t> scriptCount = std::nullopt);
    RetailSavedState state;
    int32_t resets = 0; // ScriptManager::resetGame(true, -1) calls
    bool gameLoaded() override { return true; }
    // ScriptManager::resetGame(true, -1) 0x33ed95 over the state model: every field the save can set
    // returns to unset (the reset values), the script table to all-locked and the context to the reset one.
    void resetGame() override;
    // WeaponManager::lockAllWeapons 0x3319a1: every weapon the model holds is locked.
    void lockAllWeapons() override;
    // ScriptManager::findScript 0x33d021 != NULL: id < +8 (signed compare). A negative id throws:
    // the original reads before the script table. Without a ScriptManager every id is recorded.
    bool findScript(int32_t id) override;
    // Script::setState(2, context) 0x33922d: a script restarted again keeps one entry, with the new context.
    void completeScript(int32_t id, int32_t context) override;
    void setCash(int32_t cash) override { state.cash = cash; }
    void restoreWeapon(int32_t id, int32_t context, int32_t clip, int32_t clipSize, bool unlock) override;
    void setAmmo(int32_t type, int32_t count, int32_t context) override { state.ammo[{context, type}] = count; }
    void respawnAt(const SavePosition& position) override { state.position = position; }
    void setFlag(RetailSaveFlag flag, bool value) override;
    int32_t statCount() override;
    void setStat(int32_t id, int32_t value) override { state.statUpdates.push_back({id, value}); }
    void completeAchievement(int32_t id) override { state.completedAchievements.push_back(id); }
    void switchContext(int32_t context) override;
    void limitToWeapon(int32_t id) override { state.weaponLimit = id; }
    void setPlayerFlag383() override { state.playerFlag383 = true; }
    void setActiveContextArmor(int32_t value) override { state.armor[context] = value; }
    bool hasNewCompletedAchievements() override { return false; }
    void popCompletedAchievement() override {}

private:
    int32_t resetContext, context;
    std::optional<int32_t> scriptCount;
};

// Mission.cpp binding: RetailMissionHost::sampleAndSave is
// "SaveGame game; game.SampleAndSave(SaveGame::GetDefaultFilename())".
class RetailSaveGame {
public:
    RetailSaveGame(const ResourceFileSystem& files, RetailSaveSource& source) : files(files), source(source) {}
    bool sampleAndSave() { return sampleAndSaveRetailGame(files, source); }

private:
    const ResourceFileSystem& files;
    RetailSaveSource& source;
};

// Preferences.cpp (Gangstar2.preferences): SampleAndSave 0x3438e5, LoadAndApply 0x343a39,
// GetOrientation 0x343835.
class RetailPreferencesSource {
public:
    virtual ~RetailPreferencesSource() = default;
    virtual int32_t steeringMode() = 0;   // CHudManager +0x18
    virtual int32_t throttleMode() = 0;   // CHudManager +0x1c
    virtual int32_t languagePack() = 0;   // StringManager +0x04
    virtual uint8_t scriptFlag4e() = 0;   // ScriptManager +0x4e (byte)
    virtual float effectsVolume() = 0;    // SoundManager +0x60
    virtual float musicVolume() = 0;      // SoundManager +0x5c
    virtual int32_t orientation() = 0;    // Menus::OptionGameSettings::GetOrientation 0x2e7355
};

class RetailPreferencesTarget {
public:
    virtual ~RetailPreferencesTarget() = default;
    virtual void setSteeringMode(int32_t mode) = 0;  // CHudManager::setSteeringMode 0x2ebd29
    virtual void setThrottleMode(int32_t mode) = 0;  // CHudManager::setThrottleMode 0x2ebc9d
    virtual void loadPack(uint32_t pack) = 0;        // StringManager::loadPack 0x34bb9d
    virtual void switchPack(uint32_t pack) = 0;      // StringManager::switchPack 0x34b315
    virtual void enableAsianFont(bool enabled) = 0;  // MenuManager::enableAsianFont 0x2e3f61
    virtual void preloadGlyphs(bool all) = 0;        // MenuManager::preloadGlyphs 0x2e5e4d
    virtual void setScriptFlag4e(bool value) = 0;    // ScriptManager +0x4e
    virtual void setSfxVolume(float volume) = 0;     // SoundManager::setSfxVolume 0x352bbd
    virtual void setMusicVolume(float volume) = 0;   // SoundManager::setMusicVolume 0x352d29
    virtual void setOrientation(int32_t value) = 0;  // Menus::OptionGameSettings::SetOrientation 0x2e7611
};

SaveBytes retailPreferencesSampleAndSave(RetailPreferencesSource& source);
bool retailPreferencesLoadAndApply(const SaveBytes& file, RetailPreferencesTarget& target);
// Preferences::GetOrientation over an opened file: -1 for an empty file or when none of its first
// eight BlockInt reads has ID 6.
int32_t retailPreferencesOrientation(const SaveBytes& file);
// OG-395: "Preferences prefs; prefs.SampleAndSave(Preferences::GetDefaultFilename())" (Widgets::Volumes::OnEvent
// 0x2eff19's save tail): GetDefaultFilename 0x343785 is "%s%s" of the save directory (Application +0x28 vt+0x10) and
// "Gangstar2.preferences"; SampleAndSave 0x3438e5 writes the sampled blocks there (ResourceFileSystem::replaceSaveFile,
// the port's save-directory policy).
void sampleAndSaveRetailPreferences(const ResourceFileSystem& files, RetailPreferencesSource& source,
                                    const char* filename = retailPreferencesFilename);
