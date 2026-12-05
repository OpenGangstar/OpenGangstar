#pragma once

// OG-192 (HOST_INVENTORY.md cluster K28): the production RetailScriptGameWorld, the callees of
// ScriptManager::resetGame(bool, int) 0x33ed95 and ScriptManager::loadGame(bool) 0x33ef25 outside
// the ScriptManager / Mission / WantedLevelManager that the session owns (RetailSessionHost's
// RetailScriptGameManager, retail_session.cpp). Each method is the original call over its native
// owner (SCRIPT_VM.md "OG-192"):
//
//   firstGameObject / nextGameObject  GameObjectManager::GetFirst(s_gom, 0) 0x314ff5 and LevelObject
//                                     +0xc: RetailGameObjectManagerLists::first(0) / next() of the
//                                     session's RetailGameObjectManager
//   objectCategory                    LevelObject::s_type[+0x24]: RetailLevelObjectTables::category
//   displayOnMinimap                  ScriptManager::displayOnMinimap 0x33e975
//                                     (retailScriptManagerDisplayOnMinimap over RetailMiniMap)
//   setSceneNodeVisible               LevelObject +0x10 vt+0x50: RetailActorScene root setVisible
//   shopLock                          Shop::lock 0x306341 (RetailShopObject::lock)
//   playerMaxHealth / setPlayerHealth Character::getMaxHealth 0x2f146d / the +0xe0 store on the
//                                     step-9 RetailPlayerObject
//   setPlayerCash / playerSwitchWeapon PlayerTest::setCash 0x300ded / switchWeapon(bool) 0x3016b5
//                                     (retailPlayerSetCash / retailPlayerSwitchWeapon)
//   setPlayerActiveContextArmor       PlayerTest +0x1fc[+0x1ac] (RetailPlayerObject::contextArmor)
//   setFlag                           the seven tutorial / cutscene statics, each on its one owner
//                                     (RetailScriptGameOwners / RetailFailureCutsceneStatics /
//                                     RetailControlManager)
//   lockAllWeapons                    WeaponManager::lockAllWeapons 0x3319a1 (RetailWeaponManager)
//   resetNumMissionStat               AchievementManager::resetNumMissionStat 0x344ff1 (K13
//                                     RetailWorldAchievements' RetailAchievementState)
//   playerSetAnimation                Character::setAnimation(const char*, int, bool, bool, bool)
//                                     0x2f14f9 (RetailCharacter::setAnimationByName)
//   loadAndApplySave                  SaveGame::LoadAndApply(GetDefaultFilename()) 0x34425d:
//                                     loadAndApplyRetailGame over the save directory's Gangstar2.sav
//   saveWorld                         LoadAndApply's world callees over the same owners
//
// Callees owned by other clusters are constructor dependencies (no defaults):
//   RetailPlayerWeaponHost (K14 facade, K11 parts)  PlayerTest::switchWeapon's CHudManager /
//                                                   Character / NPC callees
//   RetailPlayerRespawn (K04)                       PlayerTest::Respawn 0x3049e5 (SaveGame block 4)
// The K13 RetailWorldAchievements (the AchievementManager state) is resolved per call through
// RetailScriptGameOwners (OG-239: the session's state binds the world loader's s_bGameLoaded word,
// so it exists only after the loader the session builds after this world).
//
// RetailScriptObject is the original LevelObject*: the address of the GameObjectManager-owned
// RetailLevelObject (zero is NULL): firstGameObject / nextGameObject produce them.

#include "retail_save.h"
#include "retail_script_vm.h"

#include <cstdint>
#include <memory>

class ResourceFileSystem;
class RetailGameObjectManagerLists;
class RetailLevelObject;
struct RetailLevelObjectTables;
class RetailMiniMap;
class RetailPlayerObject;
class RetailPlayerWeaponHost;
class RetailWeaponManager;
class RetailWorldAchievements;
class RetailWorldSession;

// GSFailure::s_bCutsceneDie 0x4b6dbc, s_bCutsceneBusted 0x4b6dbd and s_bCutsceneMissionFailed
// 0x4b6dbe: .bss bytes (0 at start). No ported code reads them yet (GSFailure is unported); ONE
// application-owned instance is their owner.
struct RetailFailureCutsceneStatics {
    bool die = false;           // SaveGame block 9
    bool busted = false;        // block 10
    bool missionFailed = false; // block 11
};

// The world owners whose originals are globals read at every call. Null where the original pointer
// does not exist yet (before world-load step 2 / step 9).
class RetailScriptGameOwners {
  public:
    virtual ~RetailScriptGameOwners() = default;
    // GS3DStuff::s_gom (GameObjectManager::Setup): its three lists.
    virtual RetailGameObjectManagerLists *gameObjectLists() = 0;
    virtual RetailLevelObjectTables &levelTables() = 0;       // LevelObject::s_type
    virtual RetailPlayerObject *player() = 0;                 // PlayerTest::GetPlayer 0x300dc9
    virtual RetailWeaponManager *weaponManager() = 0;         // Application +0x50
    virtual bool gameLoaded() = 0;                            // GSLoading::isGameLoaded 0x2e2b19
    virtual bool &tutoCallContact() = 0;                      // Checkpoint::s_bTutoCallContact 0x4b7e54
    virtual bool &tutoWantedLevel() = 0;                      // WantedLevelManager::s_bTutoWantedLevel 0x4baa6c
    virtual RetailWorldAchievements &achievements() = 0;      // K13: AchievementManager (s_achievementManager)
};

// The production owners over the world session (K01): s_gom is the loader's manager, s_type the
// session's tables, GetPlayer the step-9 Player, Application +0x50 the session's WeaponManager,
// s_bGameLoaded the loader's, s_bTutoCallContact RetailLevelObjectKindsGlobals::tutoCallContact
// and s_bTutoWantedLevel the session's WantedLevelManager state (RetailWantedLevelManager::
// tutorialShown, a class static: no getInstance) and AchievementManager the session's K13
// RetailWorldAchievements (RetailWorldSession::achievements, OG-239). The session's owners (RetailWorldSessionOwners,
// through the K02 boundary) borrow this world before the session exists, so the session is bound
// after its construction (bind); its first use is world-load step 11's loadScript. A call before
// bind throws.
class RetailWorldSessionScriptGameOwners final : public RetailScriptGameOwners {
  public:
    RetailWorldSessionScriptGameOwners() = default;
    explicit RetailWorldSessionScriptGameOwners(RetailWorldSession &session) : bound(&session) {}
    void bind(RetailWorldSession &session) { bound = &session; }
    RetailGameObjectManagerLists *gameObjectLists() override;
    RetailLevelObjectTables &levelTables() override;
    RetailPlayerObject *player() override;
    RetailWeaponManager *weaponManager() override;
    bool gameLoaded() override;
    bool &tutoCallContact() override;
    bool &tutoWantedLevel() override;
    RetailWorldAchievements &achievements() override;

  private:
    RetailWorldSession &s();
    RetailWorldSession *bound = nullptr;
};

// PlayerTest::Respawn 0x3049e5 on PlayerTest::GetPlayer(): its EventManager / WantedLevelManager /
// CControlManager / SoundManager / GameObjectManager callees, ResetPlayerTest and teleportTo are
// the Player facade's (K04). SaveGame::LoadAndApply block 4 calls it after SetPosition.
class RetailPlayerRespawn {
  public:
    virtual ~RetailPlayerRespawn() = default;
    virtual void respawn() = 0;
};

// Borrowed owners; all outlive the world.
struct RetailScriptGameWorldOwners {
    RetailScriptGameOwners &world;
    const ResourceFileSystem &files;          // SaveGame::GetDefaultFilename: the save directory
    RetailMiniMap *minimap;                   // Application +0x4c (CHudManager) +0x88; may be null
    RetailPlayerWeaponHost &playerWeapons;    // K14: PlayerTest::switchWeapon's callees
    RetailPlayerRespawn &respawn;             // K04: PlayerTest::Respawn
    RetailFailureCutsceneStatics &failure;    // GSFailure::s_bCutscene*
};

class RetailWorldScriptGame final : public RetailScriptGameWorld {
  public:
    explicit RetailWorldScriptGame(const RetailScriptGameWorldOwners &);
    ~RetailWorldScriptGame() override;
    RetailWorldScriptGame(const RetailWorldScriptGame &) = delete;
    RetailWorldScriptGame &operator=(const RetailWorldScriptGame &) = delete;

    // ---- resetGame
    RetailScriptObject firstGameObject() override;
    RetailScriptObject nextGameObject(RetailScriptObject object) override;
    std::int32_t objectCategory(RetailScriptObject object) override;
    void displayOnMinimap(RetailScriptObject object, bool visible, bool flag) override;
    void setSceneNodeVisible(RetailScriptObject object, bool visible) override;
    void shopLock(RetailScriptObject shop) override;
    std::int32_t playerMaxHealth() override;
    void setPlayerHealth(std::int32_t health) override;
    void setPlayerCash(std::int32_t cash) override;
    void playerSwitchWeapon(bool unarmed) override;
    // A context word outside 0..1 throws: the original stores outside the two armor words.
    void setPlayerActiveContextArmor(std::int32_t value) override;
    void setFlag(RetailSaveFlag flag, bool value) override;
    void lockAllWeapons() override;
    void resetNumMissionStat() override;
    // ---- loadGame
    void playerSetAnimation(const char *name, std::int32_t speed, bool a, bool b, bool c) override;
    bool loadAndApplySave(RetailSaveTarget &target) override;
    RetailSaveTarget &saveWorld() override;

    // The RetailScriptObject of a LevelObject (its address).
    static RetailScriptObject handle(const RetailLevelObject *object);
    // Its inverse: the RetailLevelObject a RetailScriptObject names. NULL throws std::logic_error naming
    // `callee` (the original NULL dereference). The one handle helper of the K33..K38 RetailScriptHost parts
    // (OG-260: it replaces their per-part copies).
    static RetailLevelObject &levelObject(RetailScriptObject value, const char *callee);
    // The seven statics (shared by setFlag and LoadAndApply's blocks 6, 7, 9..11, 18, 19).
    bool flag(RetailSaveFlag flag);

  private:
    class SaveWorld;
    RetailGameObjectManagerLists &lists();
    RetailLevelObject &object(RetailScriptObject);
    RetailPlayerObject &player();
    RetailWeaponManager &weapons();
    bool &flagWord(RetailSaveFlag);
    void storeActiveContextArmor(std::int32_t value);

    RetailScriptGameWorldOwners o;
    std::unique_ptr<SaveWorld> save;
};
