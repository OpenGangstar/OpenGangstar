#pragma once

// OG-228 (HOST_INVENTORY.md cluster K41): the production SaveGame source and the Preferences source /
// target, every callee bound to its native owner or an explicit throw naming the original.
//
// RetailWorldSave is the world's RetailSaveSource: what SaveGame::SampleAndSave 0x344821 reads (the K30
// mission host's sampleAndSave writes Gangstar2.sav through it, RetailSaveGame). Its owners are the
// K28 world owners (RetailScriptGameOwners: PlayerTest::GetPlayer, Application +0x50, GSLoading::
// s_bGameLoaded, the K13 AchievementManager), the K28 RetailWorldScriptGame (the seven tutorial /
// cutscene statics, RetailWorldScriptGame::flag) and the session's ScriptManager:
//
//   gameLoaded           GSLoading::isGameLoaded 0x2e2b19 (the loader's s_bGameLoaded word)
//   scriptCount          ScriptManager +0x08: RetailScriptVm::scriptCount; 0 before loadScript (the ctor
//                        0x33cfb9 zeroes +8, so the original loop runs zero times)
//   savedScript          ScriptManager::findScript 0x33d021 (NULL for count <= id), Script::getParent
//                        0x339109 (+0x3c) NULL and Script::getState 0x3390e1 (+0x34) != 0: Script +0x38
//                        (RetailScriptVm::parent / state / context)
//   cash                 PlayerTest +0x1a4 (RetailPlayerWeaponState::cash)
//   ammo / weapon / weaponLimit  WeaponManager::getAmmo 0x331409 / getWeaponInList 0x3314d5 (isLocked,
//                        getClip, getClipSize) / getWeaponLimitedTo(-1) 0x3311d1 on Application +0x50:
//                        RetailWeaponSaveSource (retail_weapon_manager.h) over the native manager
//   contextArmor         PlayerTest +0x1fc[context] (RetailPlayerObject::contextArmor)
//   position             (PlayerTest +4) vt+0x30 GetPosition (RetailLevelObject::getPosition)
//   flag                 the seven statics (RetailWorldScriptGame::flag)
//   statCount / stat     AchievementManager::s_statCount / Stat::getValue 0x344d8d (+0xc):
//                        RetailAchievementState::statCount / stat
//   achievementCount     AchievementManager::s_achievementCount 0x4bb3ec: the catalogue count
//                        (RetailAchievementState::achievementCount)
//   achievementCompleted getAchievementFromID 0x344d91 +0x14 bit 1: RetailAchievementState::completed
//   context              PlayerTest +0x1ac (RetailPlayerObject::context)
//   playerFlag383        PlayerTest +0x17f byte (RetailPlayerObject::flag383)
//
// RetailWorldPreferences is the application's Preferences source and target (Preferences::SampleAndSave
// 0x3438e5 / LoadAndApply 0x343a39), over Application +0x44 StringManager (RetailStringManager),
// SoundManager (RetailAudio), MenuManager (RetailMenuManager) and ScriptManager::getInstance 0x33d360:
//
//   languagePack         StringManager +0x04 (RetailStringManager::currentPack)
//   scriptFlag4e / setScriptFlag4e  ScriptManager +0x4e byte (SampleAndSave `ldrb` 0x343996; LoadAndApply
//                        block 3 `strb` 1 at 0x343c16 for a nonzero value, `strb` 0 at 0x343c5c): the K29
//                        RetailWorldScriptManagerHost's byte (RetailScriptManagerTutorials, OG-254)
//   effectsVolume / musicVolume  SoundManager +0x60 / +0x5c (RetailAudio::effectsVolume / musicVolume)
//   loadPack / switchPack        StringManager::loadPack 0x34bb9d / switchPack 0x34b315
//   enableAsianFont      MenuManager::enableAsianFont 0x2e3f61 (+0x198 byte, RetailMenuManager::asianFont)
//   setSfxVolume / setMusicVolume  SoundManager::setSfxVolume 0x352bbd / setMusicVolume 0x352d29
//   preloadGlyphs        MenuManager::preloadGlyphs 0x2e5e4d on the menu's host (RetailMenuHost::
//                        preloadGlyphs; OG-285a menu_runtime_fx.h retailMenuPreloadGlyphs). That body
//                        throws RetailMenuError at RenderFX::ClearFonts 0x3eee95 (`all`) or
//                        RenderFX::PreloadGlyphs 0x3edc7d: the gameswf glyph caches have no native
//                        owner. A host without the MenuFX layer keeps the default throw.
//   steeringMode / throttleMode        (OG-277) CHudManager +0x18 / +0x1c (Application +0x4c): the
//                                      RetailHudModes words (RetailHud::steeringMode / throttleMode)
//   setSteeringMode / setThrottleMode  (OG-277) CHudManager::setSteeringMode 0x2ebd29 / setThrottleMode
//                                      0x2ebc9d: RetailHudModes (with a world the K11 RetailWorldHud: the
//                                      word store, the CDrivingHud flag edit and its vt+8 / vt+4 / vt+0
//                                      reshow; OG-398 without one the application's RetailApplicationHud)
//   orientation          Menus::OptionGameSettings::GetOrientation 0x2e7355 over GS3DStuff::b_isAutoOri
//                        0x4b53a0 / s_orientation 0x4b539c (OG-283a RetailGS3DOrientation::optionOrientation)
//   setOrientation       Menus::OptionGameSettings::SetOrientation 0x2e7611 -> 0x2e75f0:
//                        GS3DStuff::SetCurrentOrientation(0) 0x2dc289 (the application driver's ortho / 3D
//                        orientation), b_isAutoOri = 0; the argument is not read
//                        (RetailGS3DOrientation::setOptionOrientation)

#include "retail_save.h"
#include "world_host_script_game.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>

class RetailAudio;
class RetailGS3DOrientation;
class RetailMenuManager;
class RetailScriptManagerTutorials;
class RetailPlayerObject;
class RetailScriptVm;
class RetailStringManager;
class RetailWeaponManager;
class RetailWeaponSaveSource;
class RetailHudModes; // world_host_hud.h

// A K41 callee with no native owner (named with its original symbol and address).
class RetailSaveHostUnowned : public std::logic_error {
  public:
    using std::logic_error::logic_error;
};

// Borrowed owners; all outlive the source.
struct RetailWorldSaveOwners {
    // PlayerTest::GetPlayer, Application +0x50, GSLoading::s_bGameLoaded and AchievementManager (K28 / K13).
    RetailScriptGameOwners &world;
    // The seven tutorial / cutscene statics (K28: RetailWorldScriptGame::flag).
    RetailWorldScriptGame &statics;
    // ScriptManager::getInstance's script table (+0 / +8): null before ScriptManager::loadScript.
    std::function<const RetailScriptVm *()> scriptManager;
};

class RetailWorldSave final : public RetailSaveSource {
  public:
    explicit RetailWorldSave(const RetailWorldSaveOwners &);
    ~RetailWorldSave() override;
    RetailWorldSave(const RetailWorldSave &) = delete;
    RetailWorldSave &operator=(const RetailWorldSave &) = delete;

    bool gameLoaded() override;
    std::int32_t scriptCount() override;
    // A negative id throws: findScript 0x33d021 reads before the script table.
    std::optional<std::int32_t> savedScript(std::int32_t id) override;
    std::int32_t cash() override;
    std::int32_t ammo(std::int32_t type, std::int32_t context) override;
    RetailSaveWeaponState weapon(std::int32_t id, std::int32_t context) override;
    // A context outside 0..1 throws: the original reads past the two armor words.
    std::int32_t contextArmor(std::int32_t context) override;
    SavePosition position() override;
    bool flag(RetailSaveFlag flag) override;
    std::int32_t statCount() override;
    std::int32_t stat(std::int32_t id) override;           // an id outside s_stats throws
    std::int32_t achievementCount() override;
    bool achievementCompleted(std::int32_t id) override;   // an id outside s_achievements throws
    std::int32_t context() override;
    std::int32_t weaponLimit() override;
    std::uint8_t playerFlag383() override;

  private:
    class WeaponReads;
    RetailPlayerObject &player();
    RetailWeaponSaveSource &weapons();

    RetailWorldSaveOwners o;
    RetailWeaponManager *boundManager = nullptr;
    std::unique_ptr<WeaponReads> weaponReads;
};

// Borrowed application owners; all outlive the preferences.
struct RetailWorldPreferencesOwners {
    RetailStringManager &strings; // Application +0x44 (StringManager)
    // OG-395: SoundManager::getInstance and MenuManager::getInstance 0x2e4895, resolved per call: the application's
    // owner (RetailApplication::preferences) resolves both through its own bindings. An empty resolver throws.
    std::function<RetailAudio &()> audio;
    std::function<RetailMenuManager &()> menu;
    // ScriptManager::getInstance 0x33d360, resolved per call: its +0x4e byte's owner (K29; the world
    // session's RetailWorldScriptManagerHost). An empty resolver throws.
    std::function<RetailScriptManagerTutorials &()> scriptManager;
    // OG-277: Application +0x4c CHudManager (OG-398: RetailHudModes, the K11 RetailWorldHud with a world, the
    // application's RetailHud without one), resolved per call; an unbound owner throws naming the call.
    std::function<RetailHudModes &()> hud;
    RetailGS3DOrientation &orientation; // GS3DStuff::s_orientation / b_isAutoOri (OG-283a)
};

class RetailWorldPreferences final : public RetailPreferencesSource, public RetailPreferencesTarget {
  public:
    explicit RetailWorldPreferences(const RetailWorldPreferencesOwners &owners) : o(owners) {}

    // ---- RetailPreferencesSource (Preferences::SampleAndSave 0x3438e5)
    std::int32_t steeringMode() override;   // CHudManager +0x18
    std::int32_t throttleMode() override;   // CHudManager +0x1c
    std::int32_t languagePack() override;
    std::uint8_t scriptFlag4e() override;   // ScriptManager +0x4e (K29)
    float effectsVolume() override;
    float musicVolume() override;
    std::int32_t orientation() override;
    // ---- RetailPreferencesTarget (Preferences::LoadAndApply 0x343a39)
    void setSteeringMode(std::int32_t mode) override;  // CHudManager::setSteeringMode 0x2ebd29
    void setThrottleMode(std::int32_t mode) override;  // CHudManager::setThrottleMode 0x2ebc9d
    void loadPack(std::uint32_t pack) override;
    void switchPack(std::uint32_t pack) override;
    void enableAsianFont(bool enabled) override;
    void preloadGlyphs(bool all) override;             // the menu host's (RetailMenuHost::preloadGlyphs)
    void setScriptFlag4e(bool value) override;         // ScriptManager +0x4e (K29)
    void setSfxVolume(float volume) override;
    void setMusicVolume(float volume) override;
    void setOrientation(std::int32_t value) override;

  private:
    RetailScriptManagerTutorials &scriptManager(const char *callee);
    RetailHudModes &hud(const char *callee);
    RetailAudio &audio(const char *callee);
    RetailMenuManager &menu(const char *callee);
    RetailWorldPreferencesOwners o;
};
