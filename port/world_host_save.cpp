#include "world_host_save.h"

#include "retail_achievements.h"
#include "retail_audio.h"
#include "retail_gs3d_orientation.h"
#include "retail_menu.h"
#include "retail_player_object.h"
#include "retail_script_vm.h"
#include "retail_text.h"
#include "retail_weapon_manager.h"
#include "world_host_achievements.h"
#include "world_host_script_manager.h"
#include "world_host_hud.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
[[noreturn]] void unowned(const std::string &what) { throw RetailSaveHostUnowned(what); }

std::int32_t countWord(std::size_t count) {
    return static_cast<std::int32_t>(std::min<std::size_t>(count, std::numeric_limits<std::int32_t>::max()));
}
}

// ---------------------------------------------------------------- RetailWorldSave
// The WeaponManager reads of SampleAndSave are RetailWeaponSaveSource's over Application +0x50 (bound when
// first reached: the native WeaponManager exists from world-load step 9). Its other reads are this
// source's.
class RetailWorldSave::WeaponReads final : public RetailWeaponSaveSource {
  public:
    WeaponReads(RetailWorldSave &save, RetailWeaponManager &manager) : RetailWeaponSaveSource(manager), s(save) {}
    bool gameLoaded() override { return s.gameLoaded(); }
    std::int32_t scriptCount() override { return s.scriptCount(); }
    std::optional<std::int32_t> savedScript(std::int32_t id) override { return s.savedScript(id); }
    std::int32_t cash() override { return s.cash(); }
    std::int32_t contextArmor(std::int32_t context) override { return s.contextArmor(context); }
    SavePosition position() override { return s.position(); }
    bool flag(RetailSaveFlag value) override { return s.flag(value); }
    std::int32_t statCount() override { return s.statCount(); }
    std::int32_t stat(std::int32_t id) override { return s.stat(id); }
    std::int32_t achievementCount() override { return s.achievementCount(); }
    bool achievementCompleted(std::int32_t id) override { return s.achievementCompleted(id); }
    std::int32_t context() override { return s.context(); }
    std::uint8_t playerFlag383() override { return s.playerFlag383(); }

  private:
    RetailWorldSave &s;
};

RetailWorldSave::RetailWorldSave(const RetailWorldSaveOwners &owners) : o(owners) {}
RetailWorldSave::~RetailWorldSave() = default;

// PlayerTest::GetPlayer 0x300dc9, dereferenced unchecked by SampleAndSave.
RetailPlayerObject &RetailWorldSave::player() {
    auto *value = o.world.player();
    if (!value)
        throw std::logic_error("SaveGame::SampleAndSave 0x344821: PlayerTest::GetPlayer() is NULL (original NULL "
                               "dereference): no step-9 Player.");
    return *value;
}

// Application::GetInstance() +0x50, read once at 0x34489e.
RetailWeaponSaveSource &RetailWorldSave::weapons() {
    auto *manager = o.world.weaponManager();
    if (!manager)
        throw std::logic_error("SaveGame::SampleAndSave 0x344821: Application +0x50 WeaponManager does not exist yet "
                               "(the native world creates it at world-load step 9).");
    if (weaponReads && manager != boundManager)
        throw std::logic_error("Application +0x50 WeaponManager changed under the SaveGame source.");
    if (!weaponReads) {
        weaponReads = std::make_unique<WeaponReads>(*this, *manager);
        boundManager = manager;
    }
    return *weaponReads;
}

// GSLoading::isGameLoaded 0x2e2b19: the s_bGameLoaded byte.
bool RetailWorldSave::gameLoaded() { return o.world.gameLoaded(); }

// ScriptManager::getInstance() +0x08 (re-read every iteration of the block-15 loop).
std::int32_t RetailWorldSave::scriptCount() {
    const auto *scripts = o.scriptManager();
    return scripts ? countWord(scripts->scriptCount()) : 0;
}

// 0x3448ee..0x344d58: findScript(id) 0x33d021 is `count <= id ? NULL : scripts[id]`; a found root script
// (getParent 0x339109 NULL) whose getState 0x3390e1 is not 0 is written with its +0x38 context.
std::optional<std::int32_t> RetailWorldSave::savedScript(std::int32_t id) {
    if (id < 0)
        throw std::out_of_range("ScriptManager::findScript(" + std::to_string(id) +
                                ") 0x33d021 reads before the script table.");
    const auto *scripts = o.scriptManager();
    if (!scripts || id >= countWord(scripts->scriptCount()))
        return std::nullopt;
    const auto script = static_cast<std::uint32_t>(id);
    if (scripts->parent(script) || scripts->state(script) == RetailScriptVm::State::locked)
        return std::nullopt;
    return scripts->context(script);
}

// `ldr [PlayerTest, #0x1a4]` (0x344934).
std::int32_t RetailWorldSave::cash() { return player().weaponState().cash; }

std::int32_t RetailWorldSave::ammo(std::int32_t type, std::int32_t context) { return weapons().ammo(type, context); }

RetailSaveWeaponState RetailWorldSave::weapon(std::int32_t id, std::int32_t context) {
    return weapons().weapon(id, context);
}

// `ldr [PlayerTest + 0x1fc + 4 * context]` (0x344a26..0x344a30).
std::int32_t RetailWorldSave::contextArmor(std::int32_t context) {
    auto &p = player();
    if (context != 0 && context != 1)
        throw std::out_of_range("PlayerTest +0x1fc[" + std::to_string(context) +
                                "]: the original reads past the two armor words.");
    return p.contextArmor[static_cast<std::size_t>(context)];
}

// (PlayerTest +4) vt+0x30 (0x344a66..0x344a6e): LevelObject::GetPosition.
SavePosition RetailWorldSave::position() { return player().getPosition(); }

// The seven byte statics (0x344ad2.. / 0x344b62.. / 0x344c94..): the K28 owners of each.
bool RetailWorldSave::flag(RetailSaveFlag value) { return o.statics.flag(value); }

// AchievementManager::s_statCount (0x344b20).
std::int32_t RetailWorldSave::statCount() { return countWord(o.world.achievements().state().statCount()); }

// s_stats[id].getValue 0x344d8d (the Stat +0xc word).
std::int32_t RetailWorldSave::stat(std::int32_t id) {
    const auto &state = o.world.achievements().state();
    if (id < 0 || static_cast<std::size_t>(id) >= state.statCount())
        throw std::out_of_range("AchievementManager s_stats[" + std::to_string(id) + "]: outside the stat array.");
    return state.stat(static_cast<std::size_t>(id));
}

// AchievementManager::s_achievementCount 0x4bb3ec (0x344c10): the catalogue count
// (RetailAchievementState::achievementCount).
std::int32_t RetailWorldSave::achievementCount() {
    return countWord(o.world.achievements().state().achievementCount());
}

// getAchievementFromID(id) 0x344d91, then the +0x14 flags bit 1 (0x344c7e).
bool RetailWorldSave::achievementCompleted(std::int32_t id) {
    if (id < 0)
        throw std::out_of_range("AchievementManager::getAchievementFromID(" + std::to_string(id) +
                                ") 0x344d91: before s_achievements.");
    return o.world.achievements().state().completed(static_cast<std::size_t>(id));
}

// `ldr [PlayerTest, #0x1ac]` (0x344bba).
std::int32_t RetailWorldSave::context() { return player().context(); }

std::int32_t RetailWorldSave::weaponLimit() { return weapons().weaponLimit(); }

// `ldrb [PlayerTest, #0x17f]` (0x344c02).
std::uint8_t RetailWorldSave::playerFlag383() { return player().flag383 ? 1 : 0; }

// ---------------------------------------------------------------- RetailWorldPreferences
// Application +0x4c (OG-277: the K11 RetailWorldHud).
RetailWorldHud &RetailWorldPreferences::hud(const char *callee) {
    if (!o.hud)
        throw std::logic_error(std::string(callee) + ": Application +0x4c CHudManager (K11 RetailWorldHud) is not bound.");
    return o.hud();
}

// Preferences::SampleAndSave 0x343956: Application +0x4c (CHudManager) +0x18.
std::int32_t RetailWorldPreferences::steeringMode() {
    return hud("Preferences::SampleAndSave 0x34395a").steeringMode();
}

// 0x34396a: CHudManager +0x1c.
std::int32_t RetailWorldPreferences::throttleMode() {
    return hud("Preferences::SampleAndSave 0x34396a").throttleMode();
}

// 0x34397e: Application +0x44 (StringManager) +0x04.
std::int32_t RetailWorldPreferences::languagePack() { return o.strings.currentPack(); }

// ScriptManager::getInstance 0x33d360: the +0x4e byte's owner (K29).
RetailScriptManagerTutorials &RetailWorldPreferences::scriptManager(const char *callee) {
    if (!o.scriptManager)
        throw std::logic_error(std::string(callee) + ": ScriptManager::getInstance 0x33d360 has no bound +0x4e owner "
                               "(the K29 RetailWorldScriptManagerHost).");
    return o.scriptManager();
}

// 0x343990..0x343996: ScriptManager::getInstance() `ldrb r3, [r0, #0x4e]`.
std::uint8_t RetailWorldPreferences::scriptFlag4e() {
    return scriptManager("Preferences::SampleAndSave 0x343996").tutorialsEnabled() ? 1 : 0;
}

// OG-395: SoundManager::getInstance / MenuManager::getInstance 0x2e4895, resolved per call.
RetailAudio &RetailWorldPreferences::audio(const char *callee) {
    if (!o.audio)
        throw std::logic_error(std::string(callee) + ": SoundManager::getInstance has no bound owner (the application's "
                               "RetailAudio).");
    return o.audio();
}

RetailMenuManager &RetailWorldPreferences::menu(const char *callee) {
    if (!o.menu)
        throw std::logic_error(std::string(callee) + ": MenuManager::getInstance 0x2e4895 has no bound owner (the "
                               "application's MenuRuntime).");
    return o.menu();
}

// 0x3439ae / 0x3439cc: SoundManager +0x60 (effects) and +0x5c (music).
float RetailWorldPreferences::effectsVolume() { return audio("Preferences::SampleAndSave 0x3439ae").effectsVolume(); }
float RetailWorldPreferences::musicVolume() { return audio("Preferences::SampleAndSave 0x3439cc").musicVolume(); }

// Menus::OptionGameSettings::GetOrientation 0x2e7355 (call 0x3439e6).
std::int32_t RetailWorldPreferences::orientation() { return o.orientation.optionOrientation(); }

// CHudManager::setSteeringMode 0x2ebd29 (Preferences::LoadAndApply block 0).
void RetailWorldPreferences::setSteeringMode(std::int32_t mode) {
    hud("CHudManager::setSteeringMode 0x2ebd29").setSteeringMode(mode);
}

// CHudManager::setThrottleMode 0x2ebc9d (block 1).
void RetailWorldPreferences::setThrottleMode(std::int32_t mode) {
    hud("CHudManager::setThrottleMode 0x2ebc9d").setThrottleMode(mode);
}

// StringManager::loadPack 0x34bb9d / switchPack 0x34b315 on Application +0x44 (block 2); their results
// are not read.
void RetailWorldPreferences::loadPack(std::uint32_t pack) { (void)o.strings.loadPack(pack); }
void RetailWorldPreferences::switchPack(std::uint32_t pack) { (void)o.strings.switchPack(pack); }

// MenuManager::enableAsianFont 0x2e3f61: `if (+0x198 != enabled) +0x198 = enabled` (the changed flag it
// returns is not read).
void RetailWorldPreferences::enableAsianFont(bool enabled) {
    auto &manager = menu("MenuManager::enableAsianFont 0x2e3f61");
    if (manager.asianFont != enabled)
        manager.asianFont = enabled;
}

// MenuManager::preloadGlyphs 0x2e5e4d (block 2, `all` true) on the menu's host (OG-285a,
// menu_runtime_fx.h retailMenuPreloadGlyphs): RenderFX::ClearFonts 0x3eee95 and RenderFX::PreloadGlyphs
// 0x3edc7d (the gameswf glyph caches) have no native owner there, so `all` throws at ClearFonts.
void RetailWorldPreferences::preloadGlyphs(bool all) {
    menu("MenuManager::preloadGlyphs 0x2e5e4d").renderFx().preloadGlyphs(all);
}

// Block 3: a nonzero value stores 1 (0x343c0c..0x343c16), zero stores 0 (0x343c54..0x343c5c), both after
// ScriptManager::getInstance.
void RetailWorldPreferences::setScriptFlag4e(bool value) {
    scriptManager("Preferences::LoadAndApply 0x343a39 block 3").setTutorialsEnabled(value);
}

// SoundManager::setSfxVolume 0x352bbd / setMusicVolume 0x352d29 (blocks 4 / 5).
void RetailWorldPreferences::setSfxVolume(float volume) {
    audio("SoundManager::setSfxVolume 0x352bbd").setSfxVolume(volume);
}
void RetailWorldPreferences::setMusicVolume(float volume) {
    audio("SoundManager::setMusicVolume 0x352d29").setMusicVolume(volume);
}

// Menus::OptionGameSettings::SetOrientation 0x2e7611 (block 6).
void RetailWorldPreferences::setOrientation(std::int32_t value) { o.orientation.setOptionOrientation(value); }
