#pragma once

// OG-230 (cluster K43, HOST_INVENTORY.md): the production RetailMenuMapHost, the callees of MenuManager's
// pause-map code (MenuManager_Map.cpp: initMap 0x2e7165, updateMap 0x2e6fe1, updateMarkers 0x2e6949;
// RetailMenuMapView) outside MenuManager. Each method and its native owner:
//
//   screenDimensions   Application::GetInstance 0x2d528d -> GetScreenDimensions 0x2d483d (initMap 0x2e7180):
//                      the application's screen size, the same callable the world session's mission owners
//                      carry (RetailWorldSessionMissionOwners::screenDimensions)
//   playerPosition     PlayerTest::GetPlayer 0x300dc9, then the +4 LevelObject base vt+0x30
//                      LevelObject::GetPosition 0x31684d (initMap 0x2e71cc..0x2e71de, updateMarkers
//                      0x2e695c..0x2e696a): RetailPlayerObject::getPosition
//   playerDirection    the +4 base vt+0x3c LevelObject::GetFront 0x31782d (initMap 0x2e7212..0x2e721a):
//                      RetailPlayerObject::getFront
//   playerInVehicle    PlayerTest vt+0x1c PlayerTest::getVehicle 0x301231 != NULL (initMap 0x2e71e8,
//                      updateMarkers 0x2e6974): RetailPlayerObject::getVehicle
//   vehiclePosition / vehicleDirection
//                      getVehicle's Vehicle vt+0x30 GetPosition 0x31684d / vt+0x3c GetFront 0x31782d (Vehicle
//                      does not override either): RetailCharacterVehicle::getPosition / getFront of the
//                      Player's seat
//   touches            Application +0x2c TouchScreenBase vt+0x54 getTouchIDList 0x34cbc1, then per id vt+0x44
//                      getFirstTouchPoint 0x34c479 (the origin, 0x2e701a) and vt+0x40 getTouchPoint 0x34c44d
//                      (the position, 0x2e70d8): the application's TouchScreenBase. The Point2D<short> x / y
//                      halfwords are +4 / +6. A NULL point throws (the original dereferences the origin at
//                      0x2e7022 and keeps the position for _scrollMap / _zoomMap).
//   trackedObjects / updateTrackedFrame
//                      Application +0x4c CHudManager +0x88 MiniMap +0x3c std::list (0x2e6a36..0x2e6a54): each
//                      node's +0xc AnimObject and +0x10 flag; AnimObject::UpdateFrame 0x3495b1 on the flagged
//                      ones (0x2e6a66): RetailMiniMap::tracked (the entry's marker and animate flag) and
//                      RetailAnimObject::update (Update 0x349639 is UpdateFrame) over the MiniMap's sprite. An
//                      object is the entry's position in the list.
//
// OG-478: GSInGameMenu::update 0x2e2725 pushes the MenuFX "Map" state in the retail session; its Menus::Map::GotFocus /
// Update / LostFocus reach RetailMenuMapView through RetailMenuInGameMap below (the ApplicationWorld's
// RetailMenuInGameHost, MenuRuntime::bindInGame).

#include "retail_menu.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

class RetailAchievementState;

class RetailCharacterVehicle;
class RetailMiniMap;
class RetailPlayerObject;
class TouchScreenBase;
struct RetailSprite;
struct RetailMapState;
struct RetailTargetMarker;
struct RetailMinimapObject;
struct RetailHudCommand;
using RetailHudDrawList = std::vector<RetailHudCommand>;

struct RetailMenuMapOwners {
    // Application::GetScreenDimensions 0x2d483d: {width, height}.
    std::function<std::array<std::int32_t, 2>()> screenDimensions;
    // PlayerTest::GetPlayer 0x300dc9: PlayerTest::s_player, NULL before GS3DStuff::load step 9.
    std::function<RetailPlayerObject *()> player;
    TouchScreenBase &touchScreen; // Application::GetTouchScreen (Application +0x2c)
    RetailMiniMap &minimap;       // CHudManager (Application +0x4c) +0x88
    // The MiniMap's ASprite (huds.bsprite, CHudManager's sprite): the AnimObject +0 sprite of every marker.
    const RetailSprite &minimapSprite;
};

class RetailMenuMapWorldHost final : public RetailMenuMapHost {
  public:
    explicit RetailMenuMapWorldHost(RetailMenuMapOwners owners);

    void screenDimensions(int32_t &width, int32_t &height) override;
    RetailMapVector playerPosition() override;
    RetailMapVector playerDirection() override;
    bool playerInVehicle() override;
    RetailMapVector vehiclePosition() override;
    RetailMapVector vehicleDirection() override;
    std::vector<RetailMenuTouch> touches() override;
    std::vector<std::pair<int32_t, bool>> trackedObjects() override;
    void updateTrackedFrame(int32_t object) override;

  private:
    RetailPlayerObject &player(const char *read);
    RetailCharacterVehicle &vehicle(const char *read);
    RetailMenuMapOwners o;
};

// OG-478: MenuManager's pause-map code over the application's singletons. The Map singleton is CHudManager's (the
// RetailMapState the MiniMap draws, retail_minimap.h) and the TargetMarker the MiniMap initialised
// (RetailTargetMarker); RetailMenuMapView keeps its own field views of both (RetailMenuMapState / RetailMapMarker: the
// same words, Map +0x0..+0x38 and TargetMarker +0xc..+0x18), so each call copies them in, runs, and copies them back.
// MenuManager +0x4..+0x40 is RetailMenuManager::map.
struct RetailMenuInGameMapOwners {
    RetailMenuMapOwners world;
    RetailMapState &map;               // Map::getInstance
    RetailTargetMarker &targetMarker;  // TargetMarker::getInstance
    RetailMenuMap &fields;             // MenuManager +0x4..+0x40
};

class RetailMenuInGameMap {
  public:
    explicit RetailMenuInGameMap(RetailMenuInGameMapOwners owners);
    void initMap();       // MenuManager::initMap 0x2e7165
    void updateMap();     // MenuManager::updateMap 0x2e6fe1
    void updateMarkers(); // MenuManager::updateMarkers 0x2e6949
    // MenuManager::cleanupMap 0x2e66b5: TargetMarker::getInstance 0x32bf2d ->+0x18 = 1 (the HUD's arrow shows again).
    void cleanupMap();

  private:
    template <class Step> void run(Step step);
    RetailMenuInGameMapOwners o;
    RetailMenuMapWorldHost host;
};

// OG-478: MenuManager::_drawMap 0x2e6ab1 (MenuManager::draw 0x2e4695 while the Map state is the top one), drawn after
// Map::draw 0x328c49 (RetailMapState::draw). Map::getScaledSize 0x2e6565 (w, h) and the Map bounds +0x2c..+0x38; for
// each node of CHudManager +0x88 MiniMap +0x3c, in list order, the node's object (+0x8) by LevelObject::s_type[byte
// +0x24]:
//   13: drawn only when Shop::unlocked 0x305cc5 (LevelObject +4 bit 0, `object.itemUnlocked` here);
//   15 with +0x58 == 3: drawn only when WantedLevelManager +8 > 0 and Item::unlocked 0x2fc12d;
//   any other: drawn.
// A drawn object's GetPosition (vt+0x30): x = f2iz(i2f(w) * ((pos.x - minX) / (maxX - minX))), the y fraction
// ((-pos.y - minY) / (maxY - minY)) times i2f(h); outside left (+0xc) by x the node is skipped before y's f2iz; then
// y < top (+0x10), x > right (+0x14) or y > bottom (+0x18) skip it. Else AnimObject::SetPosition(i2f(+0x1c - left + x),
// i2f(y - top), 0) 0x3493c1 on the node's marker (+0xc) and AnimObject::Draw 0x34950d. Then TargetMarker::draw 0x32be75.
// `object` reads a tracked object (category, item kind and unlock, position) as MiniMap::draw2d's scene does; for a
// category-13 object it reports Shop::unlocked in itemUnlocked.
void retailMenuDrawMap(const RetailMenuMap &fields, const RetailMapState &map, RetailMiniMap &minimap,
                       const RetailTargetMarker &targetMarker, const RetailSprite &sprite, int32_t wantedLevel,
                       const std::function<RetailMinimapObject(uint64_t)> &object, RetailHudDrawList &out);

// OG-478: the RetailMenuInGameHost a world binds into MenuRuntime (MenuRuntime::bindInGame): Mission::getState /
// getLastObjectiveText and the quit of Menus::Map::Update through its owners, the pause map through
// RetailMenuInGameMap.
struct RetailMenuInGameOwners {
    std::function<int32_t()> missionState;      // ScriptManager::getMission 0x33d08d -> Mission::getState 0x335c99
    std::function<int32_t()> lastObjectiveText; // Mission::getLastObjectiveText 0x335c35
    std::function<void()> quitToMainMenu;       // Menus::Map::Update 0x2ebb96..0x2ebc36
    // OG-479: ScriptManager::getAvailableMissionScripts 0x33fc01 (the Script table indices) and Mission::mission(
    // Script::getMissionId 0x3390c9) 0x335c19 of one; the world's K13 AchievementManager.
    std::function<std::vector<uint32_t>()> availableMissionScripts;
    std::function<std::optional<RetailMenuMissionRecord>(uint32_t)> scriptMission;
    std::function<const RetailAchievementState &()> achievements;
    // OG-481: Widgets::Mission::OnEvent 0x2ed215's start of a script (retailWorldMenuStartMissionScript: the
    // teleport, GSInGameMenu::skipFadeIn, ScriptManager::missionSkipFadeOut) and ScriptManager::finishReviveAnims
    // 0x33d0f1 (the K31 Revive slot).
    std::function<void(uint32_t)> startMissionScript;
    std::function<void()> finishReviveAnims;
    // OG-481: Menus::ServiceCorruption's WantedLevelManager +8 / _processWantedLevel 0x342e05 and PlayerTest +0x1a4 /
    // subCash 0x30189d, and the Menus::OptionGameSettings cheats (PlayerTest +0x17e damageDisabled, WeaponManager::
    // areAmmoUnlimited 0x331131 / unlimitedAmmo 0x331129, PlayerTest::isRichAsCroesus 0x300de5 / richAsCroesus 0x300ddd,
    // WeaponManager::unlockAllWeapons 0x331451 / lockAllWeapons 0x3319a1, ScriptManager::reachRunningCommand 0x33d271 /
    // rewindRunningScripts 0x33ec05 / resetGame 0x33ed95).
    struct World {
        std::function<int32_t()> wantedLevel;
        std::function<void(int32_t)> setWantedLevel;
        std::function<void()> processWantedLevel;
        std::function<int32_t()> playerCash;
        std::function<void(int32_t)> subPlayerCash;
        std::function<bool()> playerDamageDisabled;
        std::function<void(bool)> setPlayerDamageDisabled;
        std::function<bool()> ammoUnlimited;
        std::function<void(bool)> setAmmoUnlimited;
        std::function<bool()> richAsCroesus;
        std::function<void(bool)> setRichAsCroesus;
        std::function<void()> unlockAllWeapons;
        std::function<void()> lockAllWeapons;
        std::function<void(int32_t)> reachRunningCommand;
        std::function<void()> rewindRunningScripts;
        std::function<void(bool, int32_t)> resetGame;
        // OG-483: the Menus::ServiceWeaponShop / ServiceCarRental callees (WeaponManager::getWeaponLimitedTo 0x3311d1,
        // PlayerTest +0x1ac / +0x1fc[+0x1ac] / health, WeaponManager::unlockWeapon 0x331665 + CHudManager::switchWeapon
        // 0x323d19, the rented Vehicle of ServiceCarRental::Update 0x2eb12d) and the StateMachine::popState 0x2d63f9 of
        // the InGame shops' Hide.
        std::function<int32_t()> weaponLimitedTo;
        std::function<int32_t()> playerContext;
        std::function<int32_t()> playerArmor;
        std::function<void(int32_t)> setPlayerArmor;
        std::function<int32_t()> playerHealth;
        std::function<int32_t()> playerMaxHealth;
        std::function<void(int32_t)> setPlayerHealth;
        std::function<void(int32_t)> unlockAndSwitchWeapon;
        std::function<void(int32_t)> rentVehicle;
        std::function<void()> popApplicationState;
    } world;
};

class RetailMenuInGameBinding final : public RetailMenuInGameHost {
  public:
    RetailMenuInGameBinding(RetailMenuInGameOwners owners, RetailMenuInGameMap &map);
    int32_t missionState() override;
    int32_t lastObjectiveText() override;
    void initMap() override { map.initMap(); }
    void updateMap() override { map.updateMap(); }
    void updateMarkers() override { map.updateMarkers(); }
    void cleanupMap() override { map.cleanupMap(); }
    void quitToMainMenu() override;
    std::vector<uint32_t> availableMissionScripts() override;
    std::optional<RetailMenuMissionRecord> scriptMission(uint32_t script) override;
    int32_t achievementCount() override;
    RetailMenuAchievement achievement(int32_t id) override;
    int32_t statCount() override;
    RetailMenuStat stat(int32_t id) override;
    void startMissionScript(uint32_t script) override;
    void finishReviveAnims() override;
    int32_t wantedLevel() override;
    void setWantedLevel(int32_t level) override;
    void processWantedLevel() override;
    int32_t playerCash() override;
    void subPlayerCash(int32_t amount) override;
    bool playerDamageDisabled() override;
    void setPlayerDamageDisabled(bool value) override;
    bool ammoUnlimited() override;
    void setAmmoUnlimited(bool value) override;
    bool richAsCroesus() override;
    void setRichAsCroesus(bool value) override;
    void unlockAllWeapons() override;
    void lockAllWeapons() override;
    void reachRunningCommand(int32_t command) override;
    void rewindRunningScripts() override;
    void resetGame(bool skipAutomaticScripts, int32_t scriptId) override;
    int32_t weaponLimitedTo() override;
    int32_t playerContext() override;
    int32_t playerArmor() override;
    void setPlayerArmor(int32_t value) override;
    int32_t playerHealth() override;
    int32_t playerMaxHealth() override;
    void setPlayerHealth(int32_t value) override;
    void unlockAndSwitchWeapon(int32_t index) override;
    void rentVehicle(int32_t metatype) override;
    void popApplicationState() override;

  private:
    RetailMenuInGameOwners o;
    RetailMenuInGameMap &map;
};
