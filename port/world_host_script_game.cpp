#include "world_host_script_game.h"

#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_controls.h"
#include "retail_game_object_manager.h"
#include "retail_level_object_kinds.h"
#include "retail_player_object.h"
#include "retail_weapon_manager.h"
#include "world_host_achievements.h"
#include "world_session.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <typeinfo>

// ---------------------------------------------------------------- the world session's owners
RetailWorldSession &RetailWorldSessionScriptGameOwners::s() {
    if (!bound)
        throw std::logic_error("ScriptManager::resetGame / loadGame before the RetailWorldSession is bound.");
    return *bound;
}
RetailGameObjectManagerLists *RetailWorldSessionScriptGameOwners::gameObjectLists() {
    auto *gom = s().loader().manager();
    return gom ? &gom->lists() : nullptr;
}
RetailLevelObjectTables &RetailWorldSessionScriptGameOwners::levelTables() { return s().tables(); }
RetailPlayerObject *RetailWorldSessionScriptGameOwners::player() { return s().player().get(); }
RetailWeaponManager *RetailWorldSessionScriptGameOwners::weaponManager() { return s().weaponManager(); }
bool RetailWorldSessionScriptGameOwners::gameLoaded() { return s().loader().gameLoaded(); }
bool &RetailWorldSessionScriptGameOwners::tutoCallContact() { return s().kindGlobals().tutoCallContact; }
bool &RetailWorldSessionScriptGameOwners::tutoWantedLevel() { return s().host().wantedTutorialShown(); }
RetailWorldAchievements &RetailWorldSessionScriptGameOwners::achievements() { return s().achievements(); }

// ---------------------------------------------------------------- SaveGame::LoadAndApply's world
// The world callees of SaveGame::LoadAndApply 0x34425d (retailLoadAndApply). The WeaponManager
// blocks are RetailWeaponSaveTarget's over Application +0x50; the rest are PlayerTest, the statics
// and AchievementManager. ScriptManager::resetGame(true, -1), findScript and Script::setState go to
// the session's ScriptManager (retail_script_vm.cpp ScriptManagerSaveTarget) and never reach here.
class RetailWorldScriptGame::SaveWorld final : public RetailWeaponSaveTarget {
  public:
    SaveWorld(RetailWorldScriptGame &world, RetailWeaponManager &manager)
        : RetailWeaponSaveTarget(manager), w(world), boundManager(manager) {}
    RetailWeaponManager &weapons() const { return boundManager; }

    bool gameLoaded() override { return w.o.world.gameLoaded(); } // GSLoading::isGameLoaded 0x2e2b19
    void resetGame() override { notScriptManager("ScriptManager::resetGame"); }
    bool findScript(std::int32_t) override { notScriptManager("ScriptManager::findScript"); }
    void completeScript(std::int32_t, std::int32_t) override { notScriptManager("Script::setState"); }
    // Block 1: PlayerTest::setCash 0x300ded.
    void setCash(std::int32_t cash) override { w.setPlayerCash(cash); }
    // Block 4: PlayerTest +4 vt+0x40 (Character::SetPosition 0x2f2c61), then PlayerTest::Respawn.
    void respawnAt(const SavePosition &position) override {
        w.player().setPosition(position);
        w.o.respawn.respawn();
    }
    // Blocks 6, 7, 9, 10, 11, 18, 19: `s = false; if (value > 0) s = true` (retailLoadAndApply
    // passes value > 0).
    void setFlag(RetailSaveFlag flag, bool value) override { w.setFlag(flag, value); }
    // Block 8: AchievementManager::s_statCount, then s_stats[id].value = value; updateStat(id)
    // 0x3457d9 (RetailAchievementState::setStat).
    std::int32_t statCount() override {
        const auto count = w.o.world.achievements().state().statCount();
        return static_cast<std::int32_t>(std::min<std::size_t>(count, std::numeric_limits<std::int32_t>::max()));
    }
    void setStat(std::int32_t id, std::int32_t value) override {
        if (id < 0)
            throw std::out_of_range("AchievementManager s_stats[" + std::to_string(id) + "]: before the array.");
        w.o.world.achievements().state().setStat(static_cast<std::size_t>(id), value);
    }
    // Block 16: AchievementManager::completeAchievement 0x345255 (the original indexes
    // s_achievements unchecked; an ID outside the catalogue throws).
    void completeAchievement(std::int32_t id) override {
        if (id < 0)
            throw std::out_of_range("AchievementManager::completeAchievement(" + std::to_string(id) +
                                    "): before s_achievements.");
        w.o.world.achievements().state().complete(static_cast<std::size_t>(id));
    }
    // Block 12: PlayerTest::switchContext(context, false) 0x301a75.
    void switchContext(std::int32_t context) override { w.player().switchContext(context, false); }
    // Block 14: PlayerTest +0x17f = 1.
    void setPlayerFlag383() override { w.player().flag383 = true; }
    // Block 17: PlayerTest +0x1fc[+0x1ac] = min(value, 200) (the clamp is retailLoadAndApply's).
    void setActiveContextArmor(std::int32_t value) override { w.storeActiveContextArmor(value); }
    // The drain after the blocks: hasNewCompletedAchievements 0x34505d / popCompletedAchievement
    // 0x345c1d on s_completedAchievements (RetailAchievementState's queue).
    bool hasNewCompletedAchievements() override { return w.o.world.achievements().state().hasNewCompletedAchievements(); }
    void popCompletedAchievement() override { w.o.world.achievements().state().popCompletedAchievement(); }

  private:
    [[noreturn]] static void notScriptManager(const char *callee) {
        throw std::logic_error(std::string(callee) +
                               " reached the SaveGame world target: it is the session ScriptManager's "
                               "(ScriptManagerSaveTarget).");
    }
    RetailWorldScriptGame &w;
    RetailWeaponManager &boundManager;
};

// ---------------------------------------------------------------- RetailWorldScriptGame
RetailWorldScriptGame::RetailWorldScriptGame(const RetailScriptGameWorldOwners &owners) : o(owners) {}
RetailWorldScriptGame::~RetailWorldScriptGame() = default;

RetailScriptObject RetailWorldScriptGame::handle(const RetailLevelObject *object) {
    return reinterpret_cast<RetailScriptObject>(object);
}

RetailLevelObject &RetailWorldScriptGame::levelObject(RetailScriptObject value, const char *callee) {
    if (!value)
        throw std::logic_error(std::string(callee) + " on a NULL LevelObject (original NULL dereference).");
    return *reinterpret_cast<RetailLevelObject *>(value);
}

RetailGameObjectManagerLists &RetailWorldScriptGame::lists() {
    auto *gom = o.world.gameObjectLists();
    if (!gom)
        throw std::logic_error("GameObjectManager::GetFirst on a NULL GS3DStuff::s_gom (before "
                               "GameObjectManager::Setup).");
    return *gom;
}

// A handle firstGameObject / nextGameObject produced: a linked GameObjectManager LevelObject.
RetailLevelObject &RetailWorldScriptGame::object(RetailScriptObject value) {
    if (!value)
        throw std::logic_error("ScriptManager::resetGame dereferences a NULL LevelObject.");
    auto *level = reinterpret_cast<RetailLevelObject *>(value);
    if (!level->objectList())
        throw std::invalid_argument("RetailScriptObject is not a GameObjectManager list object.");
    return *level;
}

RetailPlayerObject &RetailWorldScriptGame::player() {
    auto *value = o.world.player();
    if (!value)
        throw std::logic_error("PlayerTest::GetPlayer() is NULL (original NULL dereference): no step-9 Player.");
    return *value;
}

RetailWeaponManager &RetailWorldScriptGame::weapons() {
    auto *value = o.world.weaponManager();
    if (!value)
        throw std::logic_error("Application +0x50 WeaponManager does not exist yet (the native world "
                               "creates it at world-load step 9).");
    return *value;
}

// GameObjectManager::GetFirst(s_gom, 0) 0x314ff5: the head of list 0.
RetailScriptObject RetailWorldScriptGame::firstGameObject() {
    auto *entry = lists().first(0);
    if (!entry)
        return 0;
    auto *level = dynamic_cast<RetailLevelObject *>(entry);
    if (!level)
        throw std::logic_error("GameObjectManager list 0 holds an object that is not a LevelObject.");
    return handle(level);
}

// LevelObject +0xc (the intrusive next), read after the object's own calls: a Shop that
// Shop::lock's disable moved to list 2 continues in list 2, as in the original.
RetailScriptObject RetailWorldScriptGame::nextGameObject(RetailScriptObject value) {
    auto *entry = object(value).next();
    if (!entry)
        return 0;
    auto *level = dynamic_cast<RetailLevelObject *>(entry);
    if (!level)
        throw std::logic_error("GameObjectManager list holds an object that is not a LevelObject.");
    return handle(level);
}

// LevelObject::s_type[+0x24 byte] (ldrb [obj, #0x24]; s_type[byte]).
std::int32_t RetailWorldScriptGame::objectCategory(RetailScriptObject value) {
    return o.world.levelTables().category[object(value).cachedMetatype()];
}

// ScriptManager::displayOnMinimap(LevelObject*, bool, bool) 0x33e975.
void RetailWorldScriptGame::displayOnMinimap(RetailScriptObject value, bool visible, bool flag) {
    retailScriptManagerDisplayOnMinimap(o.minimap, object(value), visible, flag);
}

// LevelObject +0x10 (sceneNode) vt+0x50: ISceneNode::setVisible.
void RetailWorldScriptGame::setSceneNodeVisible(RetailScriptObject value, bool visible) {
    auto *scene = object(value).sceneNode();
    if (!scene)
        throw std::logic_error("ScriptManager::resetGame: LevelObject +0x10 is NULL (original NULL dereference).");
    scene->root().setVisible(visible);
}

// Shop::lock 0x306341 on a category-13 object.
void RetailWorldScriptGame::shopLock(RetailScriptObject value) {
    auto *shop = dynamic_cast<RetailShopObject *>(&object(value));
    if (!shop)
        throw std::logic_error("Shop::lock on a category-13 LevelObject that is not a native Shop.");
    shop->lock();
}

// (PlayerTest +4) vt+0x4c: Character::getMaxHealth 0x2f146d (PlayerTest does not override it).
std::int32_t RetailWorldScriptGame::playerMaxHealth() { return player().getMaxHealth(); }

// `str r0, [PlayerTest, #0xe0]`: the Character health word.
void RetailWorldScriptGame::setPlayerHealth(std::int32_t health) { player().setHealth(health); }

// PlayerTest::setCash 0x300ded.
void RetailWorldScriptGame::setPlayerCash(std::int32_t cash) { retailPlayerSetCash(player().weaponState(), cash); }

// PlayerTest::switchWeapon(bool) 0x3016b5 over the Player's +0x1f8 lock word and Application +0x50.
void RetailWorldScriptGame::playerSwitchWeapon(bool unarmed) {
    auto &p = player();
    retailPlayerSwitchWeapon(p.weaponState(), o.playerWeapons, weapons(), unarmed);
}

void RetailWorldScriptGame::storeActiveContextArmor(std::int32_t value) {
    auto &p = player();
    const auto context = p.context();
    if (context != 0 && context != 1)
        throw std::out_of_range("PlayerTest +0x1fc[+0x1ac] store with context " + std::to_string(context) +
                                ": the original writes outside the two armor words.");
    p.contextArmor[static_cast<std::size_t>(context)] = value;
}

// `str 0, [PlayerTest + 0x1fc + 4 * (+0x1ac)]`.
void RetailWorldScriptGame::setPlayerActiveContextArmor(std::int32_t value) { storeActiveContextArmor(value); }

bool &RetailWorldScriptGame::flagWord(RetailSaveFlag flag) {
    switch (flag) {
    case RetailSaveFlag::callContactTutorial: return o.world.tutoCallContact();
    case RetailSaveFlag::wantedTutorial: return o.world.tutoWantedLevel();
    case RetailSaveFlag::deathCutscene: return o.failure.die;
    case RetailSaveFlag::bustedCutscene: return o.failure.busted;
    case RetailSaveFlag::failedMissionCutscene: return o.failure.missionFailed;
    case RetailSaveFlag::cameraTutorial: return RetailControlManager::cameraTutorialShown;
    case RetailSaveFlag::sniperTutorial: return RetailControlManager::sniperTutorialShown;
    }
    throw std::invalid_argument("No tutorial / cutscene static has save block " +
                                std::to_string(static_cast<std::int32_t>(flag)) + '.');
}

// The byte stores `strb r4, [static]` of resetGame (0x33ee40..0x33ee78).
void RetailWorldScriptGame::setFlag(RetailSaveFlag flag, bool value) { flagWord(flag) = value; }
bool RetailWorldScriptGame::flag(RetailSaveFlag value) { return flagWord(value); }

// Application::GetInstance()->+0x50, WeaponManager::lockAllWeapons 0x3319a1.
void RetailWorldScriptGame::lockAllWeapons() { weapons().lockAllWeapons(); }

// AchievementManager::resetNumMissionStat 0x344ff1 (s_achievementManager; `this` is unread).
void RetailWorldScriptGame::resetNumMissionStat() { o.world.achievements().state().resetNumMissionStat(); }

// (PlayerTest::GetPlayer() +4) vt+0x8c: Character::setAnimation(const char*, int, bool, bool, bool)
// 0x2f14f9 (PlayerTest's secondary vtable slot 0x8c, 0x4aaff8).
void RetailWorldScriptGame::playerSetAnimation(const char *name, std::int32_t speed, bool a, bool b, bool c) {
    player().setAnimationByName(name, speed, a, b, c);
}

// SaveGame game; game.LoadAndApply(SaveGame::GetDefaultFilename()): FileStream(name, 1) on the save
// directory's Gangstar2.sav; an absent file is the invalid stream (false, no LoadAndApply body).
bool RetailWorldScriptGame::loadAndApplySave(RetailSaveTarget &target) {
    return loadAndApplyRetailGame(o.files, target, retailSaveFilename);
}

RetailSaveTarget &RetailWorldScriptGame::saveWorld() {
    auto &manager = weapons();
    if (save && &save->weapons() != &manager)
        throw std::logic_error("Application +0x50 WeaponManager changed under the SaveGame world.");
    if (!save)
        save = std::make_unique<SaveWorld>(*this, manager);
    return *save;
}
