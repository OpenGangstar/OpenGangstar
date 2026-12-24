// OG-490: CityRender's GameObjectManager Items and Character blood puddles (city_items.h). Synthetic: the spawn root
// matrix a puddle hangs from. --assets (heap fixtures over metatypes.gmap and the retail models): Item::drop's Item in
// list 1, Item::Update's show into list 0 (camera distance 5000), the list-0 walk's pickable vector,
// GS3DStuff::checkPickableProximity on foot (100) and in a car (300), Item::pickup's cash (PlayerTest::addCash,
// recordDroppedCash, sound 147, Item::lock's RemoveAndDestroy), GS3DStuff::checkForDespawn's 30 m civilian limit, a
// weapon Item without a WeaponManager, the draw (model and glow billboard), the reservation, the blood puddle (grab,
// placement under the Character's root, the fade's material type 25 and alpha, removal without a pool return) and a
// level reload.
// OG-493: CityPlayerWeapons (the Player's WeaponManager): synthetic weapon records for GS3DStuff::load step 9's
// WeaponManager::init / setPlayer, CHudManager::switchWeapon(int) / switchWeapon() (the gun count, the Rocket stop),
// Revive's lockAllWeapons and the reload's WeaponManager::clean; --assets: Item::pickup of real weapon Items over the
// real metatypes.gmap weapon records through the retail RetailItem (Item::add's addWeapon: the unlock and HUD switch,
// the second Beretta, the weapon limit, the shotgun switch, the rocket launcher's stop; Item::addAmmo).

#include "city_assets.h"
#include "city_blood_splash.h"
#include "city_collision_fixture.h" // OG-496: the armed fight fixture (CityPlayback over synthetic Characters)
#include "city_items.h"
#include "filesystem.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "retail_level_object.h"
#include "retail_level_object_kinds.h"
#include "retail_material.h"
#include "retail_scene.h"
#include "retail_timeline.h"
#include "world_session.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

// OG-493: CityPlayerWeapons' renderer side, recorded: the PlayerTest reads, CHudManager::toggleWeaponSelector and the
// HUD's AnimatedButton / Ammo; AchievementManager::recordWeapon reaches a standalone RetailAchievementState (stat 28).
struct WeaponsHost final : RetailWeaponManagerHost, RetailWeaponHud {
    std::vector<bool> selector;                  // toggleWeaponSelector(show)
    std::vector<std::int32_t> anims;             // setWeaponAnim(type)
    std::vector<RetailWeaponState*> ammoWeapons; // Ammo::setWeapon
    bool seated = false;
    std::optional<RetailAchievementState> achievements;
    WeaponsHost()
    {
        RetailAchievements catalog;
        catalog.stats.assign(50, RetailAchievementStat{0, 0, 0});
        achievements.emplace(std::move(catalog));
    }
    std::int32_t stat28() const { return achievements->stat(28); }
    void toggleWeaponSelector(bool show) override { selector.push_back(show); }
    std::uint32_t playerFlags240() override { return seated ? 0x400u : 0u; }
    bool playerVehicle() override { return seated; }
    std::int32_t playerContextArmor(std::int32_t) override { return 0; }
    RetailWeaponNode playerSceneNode() override { throw std::logic_error("playerSceneNode (CityPlayerWeapons' own)"); }
    RetailWeaponNode characterSceneNode(const void*) override { throw std::logic_error("characterSceneNode"); }
    void setWeaponAnim(std::int32_t type) override { anims.push_back(type); }
    void setAmmoWeapon(RetailWeaponState* weapon) override { ammoWeapons.push_back(weapon); }
    CityPlayerWeapons::Owners owners(const std::map<uint32_t, CityWeaponMetatype>& records)
    {
        return {records, *this, *this, achievements};
    }
};

// OG-496: the gun scene CityPlayback binds for a Weapon.cpp call (CityPlayerArmory::bindWeaponScene): the device timer
// and the sound, recorded; the others are not reached by Weapon::isReady.
struct WeaponScene final : RetailWeaponHost {
    std::uint32_t now = 0;
    std::vector<std::int32_t> sounds;
    std::uint32_t realTime() override { return now; }
    void playSound(std::int32_t id) override { sounds.push_back(id); }
    [[noreturn]] static void unreached(const char* name) { throw std::logic_error(std::string("WeaponScene: ") + name); }
    void recordWeapon(std::int32_t, bool) override { unreached("recordWeapon"); }
    void toggleWeaponSelector(bool) override { unreached("toggleWeaponSelector"); }
    void launchRocket(RetailLevelObject*, const RetailWeaponPoint&) override { unreached("launchRocket"); }
    void playBulletTrace(const RetailWeaponPoint&, const RetailWeaponPoint&, bool, const RetailWeaponPoint&) override
    {
        unreached("playBulletTrace");
    }
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode) override { unreached("muzzleOrigin"); }
    void setPhotoTaken() override { unreached("setPhotoTaken"); }
    void setVisible(RetailWeaponNode, bool) override { unreached("setVisible"); }
    void addChild(RetailWeaponNode, RetailWeaponNode) override { unreached("addChild"); }
    void removeAll(RetailWeaponNode) override { unreached("removeAll"); }
    void remove(RetailWeaponNode) override { unreached("remove"); }
    void updateAbsolutePosition(RetailWeaponNode, bool) override { unreached("updateAbsolutePosition"); }
    void drop(RetailWeaponNode) override { unreached("drop"); }
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view) override { unreached("sceneNodeFromUid"); }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode) override { unreached("firstTimeline"); }
    void setLoop(RetailWeaponTimeline, bool) override { unreached("setLoop"); }
    void jumpToStart(RetailWeaponTimeline) override { unreached("jumpToStart"); }
    void jumpToEnd(RetailWeaponTimeline) override { unreached("jumpToEnd"); }
    void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode) override { unreached("setFlashCallback"); }
    RetailWeaponNode constructFlash(const std::string&) override { unreached("constructFlash"); }
    RetailWeaponNode constructSecondary(const std::string&) override { unreached("constructSecondary"); }
    void setMaterialFlag(RetailWeaponNode, std::uint32_t, bool) override { unreached("setMaterialFlag"); }
    void addToRoot(RetailWeaponNode) override { unreached("addToRoot"); }
};

// The renderer side, recorded.
struct Host final : RetailItemPickupHost {
    CityPlayerWeapons* weapons = nullptr; // OG-493: the Player's WeaponManager (null: none, as before OG-493)
    std::array<float, 3> camera{0, 0, 0}, player{0, 0, 0}, car{0, 0, 0}, outer{0, 0, 0};
    bool seated = false;
    std::int32_t wanted = 0, cash = 0, health = 100, armor = 0;
    std::vector<std::pair<std::int32_t, std::int32_t>> cashAdds; // (amount, duration)
    std::vector<std::int32_t> droppedCash, sounds;

    // The renderer's snapshot (CityItemFrame) of this state.
    CityItemFrame frame() const
    {
        CityItemFrame f;
        f.cameraPosition = camera;
        f.wantedLevel = wanted;
        f.outerCenterCivilian = outer;
        f.playerFlags240 = seated ? 0x400u : 0u;
        f.playerHasVehicle = seated;
        f.playerPosition = player;
        if (seated) f.playerVehiclePosition = car;
        f.weaponManagerBound = weapons && weapons->loaded();
        return f;
    }
    std::int32_t playerGetHealth() override { return health; }
    std::int32_t playerGetMaxHealth() override { return 300; }
    std::int32_t playerHealthWord() override { return health; }
    std::int32_t playerMaxHealthWord() override { return 300; }
    void setPlayerHealthWord(std::int32_t value) override { health = value; }
    std::int32_t playerContextArmor() override { return armor; }
    void setPlayerContextArmor(std::int32_t value) override { armor = value; }
    void addCash(std::int32_t amount, std::int32_t duration) override
    {
        cashAdds.push_back({amount, duration});
        cash += amount;
    }
    void setWantedLevel(std::int32_t) override { throw std::logic_error("setWantedLevel"); }
    void processWantedLevel() override { throw std::logic_error("processWantedLevel"); }
    void recordDroppedCash(std::int32_t amount) override { droppedCash.push_back(amount); }
    void recordArmor(std::int32_t) override { throw std::logic_error("recordArmor"); }
    void recordHealthPack(std::int32_t) override { throw std::logic_error("recordHealthPack"); }
    void recordBadgesEscaped(std::int32_t) override { throw std::logic_error("recordBadgesEscaped"); }
    // OG-493: as CityRenderItemHost (vulkan.cpp): context -1 over CityPlayerWeapons.
    RetailWeaponManager& manager()
    {
        if (!weapons) throw std::logic_error("A WeaponManager callee without CityPlayerWeapons.");
        return weapons->manager();
    }
    RetailWeaponState* getWeaponInList(std::int32_t id) override { return manager().getWeaponInList(id, -1); }
    bool weaponIsLocked(RetailWeaponState& weapon) override { return weapon.isLocked(); }
    void weaponUnlock(RetailWeaponState& weapon) override { weapon.unlock(); }
    std::int32_t getWeaponLimitedTo() override { return manager().getWeaponLimitedTo(-1); }
    RetailWeaponState* getCurrentWeapon() override { return manager().getCurrentWeapon(); }
    std::int32_t weaponType(RetailWeaponState& weapon) override { return weapon.weaponType(); }
    std::int32_t getAmmo(std::int32_t type) override { return manager().getAmmo(type, -1); }
    void setAmmo(std::int32_t type, std::int32_t count) override { manager().setAmmo(type, count, -1); }
    void hudSwitchWeapon(std::int32_t type) override
    {
        manager();
        weapons->hudSwitchWeapon(type);
    }
    void playSound(std::int32_t id) override { sounds.push_back(id); }
};

RetailSceneMatrix translation(float x, float y, float z)
{
    auto m = retailSceneIdentity;
    m[12] = x;
    m[13] = y;
    m[14] = z;
    return m;
}

void spawnRootMatrix()
{
    auto actor = std::make_shared<CityActor>();
    actor->scale = {2, 2, 2};
    CitySpawnMesh mesh{0, 0, 0, actor, {}, {}, {}, {}};
    const auto m = citySpawnRootMatrix(mesh, {100, 200, 300}, {0, 0, 90});
    // placementTransform: the yaw's rotation scaled by the actor scale, then the position.
    require(std::abs(m[0]) < 1e-5f && std::abs(m[1] - 2) < 1e-5f && std::abs(m[4] + 2) < 1e-5f &&
                std::abs(m[10] - 2) < 1e-5f && m[12] == 100 && m[13] == 200 && m[14] == 300 && m[15] == 1,
            "citySpawnRootMatrix is not the spawn placement (yaw 90, scale 2, position).");
}

// OG-493: synthetic metatypes.gmap weapon records for WeaponManager::init's ten metatypes (retailWeaponTypeMetatypes):
// weapon type = list index, ammo type = the Item::add mapping (Beretta / double Beretta 0, ..., 7 the projectile),
// clip size 10 + type; the double Beretta (2) is double.
std::map<uint32_t, CityWeaponMetatype> syntheticWeapons()
{
    std::map<uint32_t, CityWeaponMetatype> records;
    const std::array<std::int32_t, 10> ammoTypes{0, 0, 0, 1, 2, 3, 3, 4, 5, 6};
    for (std::int32_t type = 0; type < 10; ++type) {
        CityWeaponMetatype record{};
        record.name = "weapon" + std::to_string(type);
        record.weaponType = type;
        record.ammoType = ammoTypes[size_t(type)];
        record.clipSize = 10 + type;
        record.range = 100;
        record.shootFrequency = 4;    // OG-496: Weapon::isReady 0x330a49's 1000 / 4 = 250 ms
        record.dryShootFrequency = 2; // 500 ms between dry clicks
        record.doubleWeapon = type == 2;
        records.emplace(static_cast<uint32_t>(retailWeaponTypeMetatypes[size_t(type)]), record);
    }
    return records;
}

void playerWeapons()
{
    const auto records = syntheticWeapons();
    WeaponsHost host;
    CityPlayerWeapons weapons(host.owners(records));
    require(!weapons.loaded(), "CityPlayerWeapons is loaded before GS3DStuff::load step 9.");
    bool refused = false;
    try {
        weapons.manager();
    } catch (const std::logic_error&) {
        refused = true;
    }
    require(refused, "The WeaponManager was readable before GS3DStuff::load step 9.");
    // WeaponManager::init: both contexts' ten Weapons, Fists unlocked (recordWeapon(0, false)) per context, the others
    // locked, the ammunition 0, toggleWeaponSelector(false); setPlayer.
    weapons.load();
    auto& manager = weapons.manager();
    require(host.stat28() == 1 && host.selector == std::vector<bool>{false},
            "WeaponManager::init did not unlock Fists (stat 28 bit 0) and hide the weapon selector.");
    for (std::int32_t context = 0; context < 2; ++context)
        for (std::int32_t id = 0; id < 10; ++id) {
            auto* weapon = manager.getWeaponInList(id, context);
            require(weapon && weapon->weaponType() == id && weapon->clip() == 10 + id &&
                        weapon->isLocked() == (id != 0),
                    "WeaponManager::init's Weapon " + std::to_string(id) + " is not its record, locked except Fists.");
        }
    require(manager.getCurrentWeapon()->weaponType() == 0 && manager.getAmmo(0) == 0 && manager.getWeaponLimitedTo(-1) == -1 &&
                weapons.weaponObjects() == 20,
            "After init the Player does not hold Fists with no ammunition and no weapon limit, or not 20 Weapons exist.");
    // CHudManager::switchWeapon(int)(1) on the unlocked Beretta: setWeaponAnim(1), swapWeapon(1), Ammo::setWeapon. OG-496:
    // no longer counted (CityPlayback fires the current gun).
    auto* beretta = manager.getWeaponInList(1);
    beretta->unlock(); // Weapon::unlock: recordWeapon(1, false), the selector shown
    require(host.stat28() == 3 && host.selector.back(), "Weapon::unlock did not set stat 28 bit 1 and show the selector.");
    weapons.hudSwitchWeapon(1);
    require(manager.getCurrentWeapon() == beretta && manager.current(0) == 1 && host.anims == std::vector<std::int32_t>{1} &&
                host.ammoWeapons == std::vector<RetailWeaponState*>{beretta},
            "CHudManager::switchWeapon(1) did not make the Beretta current with the HUD button and Ammo set.");
    // OG-496: the CityPlayerArmory face: the manager while loaded, the Beretta's metatype (8, retailWeaponTypeMetatypes),
    // and Weapon::isReady's timer and dry sound through the bound scene only.
    CityPlayerArmory& armory = weapons;
    require(armory.weaponManager() == &manager && armory.weaponMetatype(*beretta) == 8u &&
                armory.weaponMetatype(*manager.getWeaponInList(0)) ==
                    static_cast<std::uint32_t>(retailWeaponTypeMetatypes[0]),
            "CityPlayerArmory does not give the loaded WeaponManager or the Weapons' metatypes.");
    refused = false;
    try {
        beretta->isReady(false);
    } catch (const std::logic_error&) {
        refused = true;
    }
    require(refused, "Weapon::isReady reached a device timer with no gun scene bound.");
    WeaponScene scene;
    armory.bindWeaponScene(&scene);
    scene.now = 1000;
    require(beretta->isReady(false) && scene.sounds.empty(), "The loaded Beretta was not ready through the bound scene.");
    beretta->setClip(0);
    require(!beretta->isReady(false) && scene.sounds == std::vector<std::int32_t>{258},
            "The empty Beretta's Weapon::isReady did not play dry sound 258 through the bound scene.");
    scene.now += 100;
    require(!beretta->isReady(false) && scene.sounds.size() == 1, "The dry click repeated inside 1000 / 2 ms.");
    armory.bindWeaponScene(nullptr);
    beretta->setClip(beretta->clipSize());
    weapons.hudSwitchWeapon(0);
    require(manager.current(0) == 0, "The switch back to Fists did not make Fists current.");
    // OG-496: CHudManager::limitToWeapon(1) 0x323cdd: WeaponManager::limitToWeapon(1, -1), then CHudManager::switchWeapon()
    // (nextWeapon(1) under the limit reaches the Beretta); limitToWeapon(-1) frees it and switchWeapon() moves on.
    const auto animsBefore = host.anims.size();
    weapons.limitToWeapon(1);
    require(manager.getWeaponLimitedTo(-1) == 1 && manager.current(0) == 1 && host.anims.size() == animsBefore + 1 &&
                host.anims.back() == 1,
            "CHudManager::limitToWeapon(1) did not limit to and switch to the Beretta.");
    weapons.hudSwitchWeapon();
    require(manager.current(0) == 1, "CHudManager::switchWeapon() left the weapon the limit holds.");
    weapons.limitToWeapon(0);
    require(manager.getWeaponLimitedTo(-1) == 0 && manager.current(0) == 0,
            "CHudManager::limitToWeapon(0) did not hold Fists.");
    weapons.limitToWeapon(-1);
    require(manager.getWeaponLimitedTo(-1) == -1 && host.anims.size() == animsBefore + 4,
            "CHudManager::limitToWeapon(-1) did not free the limit with its switchWeapon().");
    weapons.hudSwitchWeapon(0);
    // The projectile weapon's switch reaches Weapon::reloadRocket's CreateGameObjectFromMetatype(126): no owner.
    refused = false;
    try {
        weapons.hudSwitchWeapon(7);
    } catch (const std::logic_error& error) {
        refused = std::string(error.what()).find("Rocket") != std::string::npos;
    }
    require(refused, "The rocket launcher's switch did not stop at its Rocket.");
    // CHudManager::switchWeapon(): WeaponManager::nextWeapon(1) skips locked weapons and, seated in a car (PlayerTest
    // +0xf0 0x400 and a vehicle: WeaponManager::isWeaponUsable), the types isWeaponUsableFromVehicle refuses (8).
    manager.getWeaponInList(8)->unlock();
    weapons.hudSwitchWeapon(0);
    weapons.hudSwitchWeapon();
    require(manager.current(0) == 1, "CHudManager::switchWeapon() from Fists did not reach the Beretta.");
    weapons.hudSwitchWeapon();
    require(manager.current(0) == 8, "CHudManager::switchWeapon() on foot did not reach weapon 8.");
    host.seated = true;
    weapons.hudSwitchWeapon(0);
    weapons.hudSwitchWeapon();
    weapons.hudSwitchWeapon();
    require(manager.current(0) == 1, "CHudManager::switchWeapon() in a car did not skip weapon 8 (unusable from a car).");
    host.seated = false;
    manager.getWeaponInList(8)->lock();
    weapons.hudSwitchWeapon(1);
    manager.setAmmo(0, 30);
    // Revive (death): WeaponManager::lockAllWeapons (weapons 1..9 locked: recordWeapon(type, true); the ammunition 0;
    // the selector hidden), then CHudManager::switchWeapon(): nextWeapon(1) to Fists.
    host.selector.clear();
    manager.lockAllWeapons();
    weapons.hudSwitchWeapon();
    for (std::int32_t id = 1; id < 10; ++id)
        require(manager.getWeaponInList(id)->isLocked(), "lockAllWeapons left weapon " + std::to_string(id) + " unlocked.");
    require(host.stat28() == 1 && host.selector == std::vector<bool>{false} &&
                manager.getAmmo(0) == 0 && manager.getAmmo(1) == 0 && manager.current(0) == 0 && host.anims.back() == 0,
            "Revive's lockAllWeapons and CHudManager::switchWeapon() did not leave Fists with no ammunition.");
    // A reload (restoreOpeningCheckpoint): WeaponManager::clean, then init again.
    manager.getWeaponInList(1)->unlock();
    weapons.reload();
    require(weapons.loaded() && weapons.manager().getWeaponInList(1)->isLocked() &&
                weapons.manager().getCurrentWeapon()->weaponType() == 0,
            "The reload's WeaponManager::clean and init did not give fresh Weapons.");
    require(weapons.weaponObjects() == 20, "The reload's WeaponManager::clean did not destroy the old Weapons.");
    // OG-497: the destroyed Weapons' gun scenes left the hands with them; the fresh Beretta's hangs nowhere.
    require(!weapons.gunSceneShown(*weapons.manager().getWeaponInList(1)),
            "A fresh Beretta's model is shown after the reload (a destroyed gun scene stayed under a hand).");
    std::cout << "City Player weapons: init, the HUD switches, the armory and its bound scene, LimitToWeapon, the rocket "
                 "stop, Revive, reload.\n";
}

// OG-496: CityPlayback's Player with the WeaponManager's Beretta current (playerArmory), over the armed fight fixture
// (tests/city_collision_fixture.h: Characters 120 cm weapon nodes, a skinned box, the metatypes.gmap Beretta). The
// attack button's press and hold (COnFootControlHandler::handleAttackPressed 0x32e76d / handleAttackHeld 0x32e6f9)
// reach PlayerTest::attack 0x305a1d's gun tail (retailPlayerAttackArmed), PlayerTest::shoot 0x303b6d (Character::shoot
// 0x2f55d1 over the WeaponManager's Weapon: Weapon::isReady, the 140 / 53 / 50 clips, LevelObject::CastRay,
// Weapon::shoot's round, Character::shooted on the NPC, EvPlayer(22, 2)) and Character::checkForWeaponReload 0x2f207d;
// poseCityActors draws the Beretta from the Player's hand nodes. A gun whose clips CityRender does not bind (OG-504: the
// Beretta without its shoot clip 53; the sniper now snipes, playerSniper) refuses the attack and is counted.
void playerGunFight()
{
    const auto terrain = city_collision::armedTestTerrain();
    auto opening = city_collision::armedTestOpening(0);
    opening.actors.front().npcRecord = city_collision::meleeTestRecord(0x244, 0); // category 6, faction 2, Fists
    opening.actors.front().npcFaction = 2;
    auto records = syntheticWeapons();
    records[8] = opening.payphone->weaponMetatypes.at(8);
    records[50] = opening.payphone->weaponMetatypes.at(50);
    WeaponsHost host;
    CityPlayerWeapons weapons(host.owners(records));
    weapons.load();
    auto& manager = weapons.manager();
    auto* beretta = manager.getWeaponInList(1);
    beretta->unlock();
    weapons.hudSwitchWeapon(1);
    manager.setAmmo(1, 24);
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    CityPlayback playback;
    playback.random48 = &random;
    playback.factions = &factions;
    playback.cameraPosition = std::array<float, 3>{0, -900, 300};
    playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
    playback.player = CityPlayerPose{{0, -400, 0}, 0};
    playback.viewFrustum = std::make_shared<const RetailVisibilityFrustum>(retailVisibilityFrustum({{0, -900, 300}, {0, 0, 90}}));
    playback.playerArmory = &weapons;
    std::vector<std::int32_t> events;
    playback.playerEvent = [&](std::int32_t id) { events.push_back(id); };
    playback.spawnFightOpponent(opening, terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
    auto& loco = playback.locoOpponents.at("Loco_00");
    // Opcode 46 (FactionsAttack): the faction 2 Loco attacks the Player, so NPC::isHostileTo 0x2fe0e9 holds and the
    // gun's PlayerTest::getAttackableTarget 0x303315 takes it (Fists take any NPC).
    playback.playerHealth = 100000;
    playback.factionsAttack(opening, terrain);
    // Press, then hold: shots until the clip is empty and Character::checkForWeaponReload reloads it.
    playback.punchLocoOpponent(opening, terrain, 0, true, false);
    std::uint64_t counted = 0;
    bool clipCounted = true;
    bool noPayphoneLock = false;
    std::size_t traces = 0;
    for (int frame = 0; frame < 3000 && playback.playerReloads == 0; ++frame) {
        playback.attackButtonDown = true;
        const auto shots = playback.playerShots;
        playback.updatePlayerLock(opening, noPayphoneLock); // OG-507: PlayerTest::Update's lock block
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        playback.updateLocoFight(opening, terrain, 16);
        counted += playback.playerShots - shots;
        traces = std::max(traces, cityBulletTraces(playback).size());
        if (playback.playerReloads == 0) clipCounted &= beretta->clip() == 12 - static_cast<std::int32_t>(counted);
    }
    playback.attackButtonDown = false;
    std::cout << "Player Beretta: " << playback.playerShots << " shots, " << playback.playerShotHits << " hits, "
              << playback.playerReloads << " reloads; Loco_00 health " << loco.health << "; ammunition 1 "
              << manager.getAmmo(1) << "; lock " << playback.locoLockTarget.value_or("none") << "; yaw "
              << playback.player->yaw << ".\n";
    require(playback.playerShots == 12 && clipCounted,
            "The held attack did not fire the Beretta's 12 rounds one Weapon::shoot each.");
    require(std::count(events.begin(), events.end(), 2) == 12, "PlayerTest::shoot did not raise EvPlayer(22, 2) per shot.");
    require(playback.playerShotHits > 0 && loco.health < 100, "No Beretta shot hit the fight NPC (Character::shooted).");
    require(playback.playerReloads == 1 && beretta->clip() == 12 && manager.getAmmo(1) == 12,
            "Character::checkForWeaponReload did not reload the empty Beretta from the ammunition.");
    require(traces > 0 && playback.npcShots == 0, "The Player's shots played no bullet trace, or counted as NPC shots.");
    // OG-499: the dead Loco (+428 6, +4 0x244 without bit 7) was the lock: PlayerTest::Update's lock block ran
    // PlayerTest::onObjectKilled 0x304c05 once (no kill line for +428 6, EvPlayer(22, 1)) and let it go.
    require(loco.health <= 0 && playback.playerLockKills == 1 && std::count(events.begin(), events.end(), 1) == 1 &&
                !playback.locoLockTarget,
            "The dead locked Loco did not get PlayerTest::onObjectKilled's EvPlayer(22, 1) once and lose the lock.");
    // The Beretta hangs from the Player's hand nodes (WeaponManager::setWeapon's r_h_weapon-node) on
    // its combat clip.
    {
        std::vector<CityArmedHand> hands;
        std::vector<CityVertex> vertices(16);
        const auto drawnOwner = std::make_unique<CityOpening>(opening);
        drawnOwner->actors[1].model.meshes.emplace_back();
        poseCityActors(*drawnOwner, {CitySkinRange{1, 0, 0}}, playback, vertices.data(), 0.0, std::nullopt, nullptr,
                       nullptr, &hands);
        require(hands.size() == 1 && hands[0].name == "Player" && hands[0].metatype == 8 &&
                    std::abs(hands[0].rightHand[14] - 120) < 1e-3f,
                "poseCityActors did not draw the Player's current Beretta from its hand weapon node.");
    }
    // A gun the Player has no clips for (OG-504: the Beretta without its shoot clip 53; before OG-504 the sniper) is not
    // carried: PlayerTest::attack's gun tail is not run (counted, nothing fires); OG-496 review: the press is the Fists
    // attack instead (Character::punch's clip), so the player is never left without an attack, and no gun is drawn.
    const auto shootClip = opening.actors[1].combatClips.at(53);
    opening.actors[1].combatClips.erase(53);
    const auto shots = playback.playerShots;
    bool punched = false, fistsRelease = false;
    for (int frame = 0; frame < 120; ++frame) {
        playback.punchLocoOpponent(opening, terrain, 16, frame == 60, false, frame == 61);
        const auto clip = playback.playerCombat.clock.animation;
        punched |= clip == 92 || clip == 93 || clip == 94 || clip == 95 || clip == 144;
        // handleAttackReleased's Fists branch (CControlManager +0x24), not the gun's +0x1c.
        if (frame == 61)
            fistsRelease = playback.attackControl.releaseMs.has_value() && !playback.attackControl.gunReleaseMs;
    }
    require(fistsRelease, "The attack input took its gun branches for a gun CityRender's player cannot fire.");
    require(playback.playerShots == shots && playback.playerUnboundGunAttacks.count(1) &&
                playback.playerUnboundGunAttacks.at(1) >= 1,
            "An attack with a gun CityRender has no clips for fired or was not counted.");
    require(punched, "An attack with a gun CityRender has no clips for did not fall back to the Fists punch.");
    {
        std::vector<CityArmedHand> hands;
        std::vector<CityVertex> vertices(16);
        const auto drawnOwner = std::make_unique<CityOpening>(opening);
        drawnOwner->actors[1].model.meshes.emplace_back();
        poseCityActors(*drawnOwner, {CitySkinRange{1, 0, 0}}, playback, vertices.data(), 0.0, std::nullopt, nullptr,
                       nullptr, &hands);
        require(hands.empty(), "poseCityActors drew a gun CityRender's Player cannot use.");
    }
    opening.actors[1].combatClips.emplace(53, shootClip);
    // cityPlayerGunCarried: the Beretta (type 1) needs Character.cpp's 140 / 50 / 53 / 51 / 54 on the Player; without
    // the shoot clip 53 (52 is type 5's) it is not carried.
    auto& playerActor = opening.actors[1];
    require(cityPlayerGunCarried(playerActor, *beretta), "The Player carrying 50..54 / 140 does not carry the Beretta.");
    playerActor.combatClips.erase(53);
    require(!cityPlayerGunCarried(playerActor, *beretta), "The Player without clip 53 still carries the Beretta.");
    playback.playerArmory = nullptr;
    std::cout << "City Player gun: the Beretta drawn, fired, hit and reloaded; the unbound gun counted, punched with Fists.\n";
}

// OG-499: PlayerTest::Update 0x304ec9's lock block over a dead locked fight NPC (CityPlayback::updatePlayerLock, once
// per frame before the attack path, OG-507): PlayerTest::onObjectKilled 0x304c05's NPC branch (retailPlayerOnKilledNpc) by NPC +428 and +4 bit 7:
// a cop (+428 3, bit 7) raises EvPlayer(22, 7) after its lrand48 kill-line draw, a civilian (+428 0, bit 7) EvPlayer 0
// after its draw, an NPC without bit 7 (+428 5) EvPlayer 1 with no draw; then the lock goes. A live lock is kept and
// raises nothing.
void playerLockKill()
{
    const auto terrain = city_collision::armedTestTerrain();
    struct Case {
        std::uint32_t flags4;
        std::int32_t category;
        std::int32_t state;
        int draws;
    };
    for (const auto& c : {Case{0x2c4, 3, 7, 1}, Case{0x2c4, 0, 0, 1}, Case{0x244, 5, 1, 0}}) {
        {
            auto opening = city_collision::armedTestOpening(0);
            opening.actors.front().npcRecord = city_collision::meleeTestRecord(0x244, 0); // +428 6: no AI walk
            RetailRandom48 random, probe;
            CityPlayback playback;
            playback.random48 = &random;
            playback.player = CityPlayerPose{{0, -400, 0}, 0};
            std::vector<std::int32_t> events;
            playback.playerEvent = [&](std::int32_t id) { events.push_back(id); };
            playback.spawnFightOpponent(opening, terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
            auto& loco = playback.locoOpponents.at("Loco_00");
            // The kill's words, set after the spawn (AIManager::addAI's controller for +428 0 / 3 walks NPC::goToNextPoint,
            // which the fixture's melee AI does not run): onObjectKilled reads NPC +428 and LevelObject +4 there.
            opening.actors.front().npcRecord->fields[0] = c.category;
            loco.melee.flags4 = c.flags4;
            playback.locoLockTarget = "Loco_00";
            bool noPayphoneLock = false;
            const auto step = [&] {
                playback.updatePlayerLock(opening, noPayphoneLock); // OG-507: PlayerTest::Update's lock block
                playback.punchLocoOpponent(opening, terrain, 16, false, false);
            };
            step();
            require(events.empty() && playback.locoLockTarget == std::optional<std::string>{"Loco_00"} &&
                        playback.playerLockKills == 0,
                    "A live locked fight NPC got PlayerTest::onObjectKilled or lost the lock.");
            loco.health = 0;
            step();
            for (int d = 0; d < c.draws; ++d) probe.lrand48();
            require(events == std::vector<std::int32_t>{c.state} && playback.playerLockKills == 1 &&
                        !playback.locoLockTarget && random.state() == probe.state(),
                    "PlayerTest::onObjectKilled of a dead locked fight NPC (+428 " + std::to_string(c.category) +
                        ") did not raise EvPlayer(22, " + std::to_string(c.state) + ") after " +
                        std::to_string(c.draws) + " lrand48 draws and let the lock go.");
            step();
            require(events.size() == 1, "PlayerTest::onObjectKilled ran again after the lock went.");
        }
    }
    std::cout << "City Player lock: PlayerTest::onObjectKilled of a dead locked fight NPC, EvPlayer 7 / 0 / 1.\n";
}

// OG-498: the dual guns (DoubleBeretta 2, DoubleUzi 6) and the two-handed guns (AK47 3, Shotgun 4) on CityPlayback's
// Player over the armed fight fixture, with their metatypes.gmap records (type, clip, ammunition type, damage, rate,
// double / two-handed flags): the press and hold reach PlayerTest::attack 0x305a1d's gun tail (the lock's
// goToCombatIdle 59 / 73 comes first, so Character::ready's 142 / 146 is skipped), Character::shoot 0x2f55d1's
// 62 / 61 / 78 / 77 from the 59 / 73 loop and Weapon::shoot 0x331021 per type (the
// DoubleBeretta alternates its muzzles, one round each; the DoubleUzi fires both, two rounds; the others the right
// hand's), then Character::checkForWeaponReload's 60 / 76 / 75. poseCityActors draws the gun on the hands (a double
// weapon's second gun on l_h_weapon-node). A two-handed gun gives PlayerTest's own idle and run getSpecificAnimation's
// 166 / 189 (the Character::ready test, the run's root speed). The sniper (8) stays unbound: counted, Fists.
struct PlayerGunRun {
    std::uint64_t shots = 0, hits = 0, reloads = 0;
    std::int32_t clipBefore = 0, clipAfter = 0, ammoAfter = 0;
    std::set<std::int32_t> clips;              // the player's clock animations seen
    std::array<std::uint64_t, 2> muzzle{};     // Weapon::drawMuzzleFlash shows of the right / left gun's flash
    std::size_t traces = 0;                    // most bullet traces active at once
    bool clipCounted = true;                   // clip == before - rounds per shot * shots, until the reload
    std::vector<CityArmedHand> hands;          // poseCityActors' report after the fire
    std::int32_t idle = 0;                     // the Player's getSpecificAnimation(165)
    std::int32_t readyClip = -1;               // the clip after a press with no target (Character::shoot(first))
    std::set<std::int32_t> exitClips;          // the clips of the 5000 ms combat exit (goFromCombatToIdle)
    std::int32_t exitAnimation = 0;            // the player's clock after it (-1: PlayerTest's own idle)
    float runSpeed = 0;                        // cm per s of a one-second full-stick run
};

PlayerGunRun firePlayerGun(std::int32_t type, const CityWeaponMetatype& record, std::int32_t roundsPerShot)
{
    const auto terrain = city_collision::armedTestTerrain();
    auto opening = city_collision::armedTestOpening(0);
    opening.actors.front().npcRecord = city_collision::meleeTestRecord(0x244, 0);
    opening.actors.front().npcFaction = 2;
    const auto metatype = static_cast<uint32_t>(retailWeaponTypeMetatypes[size_t(type)]);
    opening.runSpeed = 400; // the unarmed run's root speed (meleeTestClip's 188: 400 cm in 1000 ms)
    auto& route = *opening.payphone;
    route.weaponMetatypes[metatype] = record;
    route.weaponModels[metatype] = route.weaponModels.at(8); // the flash dummy under each hand's gun
    auto records = syntheticWeapons();
    records[metatype] = record;
    records[8] = route.weaponMetatypes.at(8);
    records[50] = route.weaponMetatypes.at(50);
    WeaponsHost host;
    CityPlayerWeapons weapons(host.owners(records));
    weapons.load();
    auto& manager = weapons.manager();
    auto* gun = manager.getWeaponInList(type);
    gun->unlock();
    weapons.hudSwitchWeapon(type);
    manager.setAmmo(record.ammoType, record.clipSize);
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    CityPlayback playback;
    playback.random48 = &random;
    playback.factions = &factions;
    playback.cameraPosition = std::array<float, 3>{0, -900, 300};
    playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
    playback.player = CityPlayerPose{{0, -400, 0}, 0};
    playback.viewFrustum = std::make_shared<const RetailVisibilityFrustum>(retailVisibilityFrustum({{0, -900, 300}, {0, 0, 90}}));
    playback.playerArmory = &weapons;
    std::uint64_t events = 0;
    playback.playerEvent = [&](std::int32_t id) { events += id == 2; }; // PlayerTest::shoot's EvPlayer(22, 2)
    PlayerGunRun run;
    run.idle = cityPlayerSpecificAnimation(playback, opening.actors[1], 165);
    // A press with no fight NPC (no lock), once Weapon::isReady's 1000 / frequency ms have passed: the gun tail's
    // PlayerTest::shoot(first) -> Character::shoot 0x2f55d1 with `pressed`: goToIdle, Character::ready 0x2f26ad (only
    // from getSpecificAnimation(165): 166 with a two-handed gun) to 142 / 146, switchCombatAnimation's readyThen to the
    // 59 / 73 loop, then the shot clip 62 / 78 in the same call. Without that idle nothing is selected.
    for (int frame = 0; frame < 60; ++frame) playback.updateLocoFight(opening, terrain, 16);
    playback.punchLocoOpponent(opening, terrain, 0, true, false);
    run.readyClip = playback.playerCombat.clock.animation;
    playback.punchLocoOpponent(opening, terrain, 16, false, false, true);
    playback.spawnFightOpponent(opening, terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
    playback.playerHealth = 100000;
    playback.locoOpponents.at("Loco_00").health = 100000; // every round of the clip fired at a living target
    playback.factionsAttack(opening, terrain);
    run.clipBefore = gun->clip();
    std::array<std::optional<std::uint32_t>, 2> lastShown{};
    playback.punchLocoOpponent(opening, terrain, 0, true, false);
    for (int frame = 0; frame < 6000 && playback.playerReloads == 0; ++frame) {
        playback.attackButtonDown = true;
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        playback.updateLocoFight(opening, terrain, 16);
        run.clips.insert(playback.playerCombat.clock.animation);
        run.traces = std::max(run.traces, cityBulletTraces(playback).size());
        for (std::size_t i = 0; i < 2; ++i) {
            const auto& shown = playback.playerCombat.weapon.muzzleShownMs[i];
            if (shown && shown != lastShown[i]) ++run.muzzle[i];
            lastShown[i] = shown;
        }
        if (playback.playerReloads == 0)
            run.clipCounted &= gun->clip() == run.clipBefore - roundsPerShot * static_cast<std::int32_t>(playback.playerShots);
    }
    playback.attackButtonDown = false;
    for (int frame = 0; frame < 200; ++frame) {
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        playback.updateLocoFight(opening, terrain, 16);
        run.clips.insert(playback.playerCombat.clock.animation);
    }
    run.shots = playback.playerShots;
    run.clipCounted &= events == run.shots;
    run.hits = playback.playerShotHits;
    run.reloads = playback.playerReloads;
    run.clipAfter = gun->clip();
    run.ammoAfter = manager.getAmmo(record.ammoType);
    {
        std::vector<CityVertex> vertices(16);
        const auto drawnOwner = std::make_unique<CityOpening>(opening);
        drawnOwner->actors[1].model.meshes.emplace_back();
        // The actor's idle track (CityRender's player is drawn from it out of a clip; a two-handed gun's 166 instead).
        const auto idle = city_collision::meleeTestClip(165, "move_idle");
        drawnOwner->actors[1].animations.push_back({0, idle, idle});
        poseCityActors(*drawnOwner, {CitySkinRange{1, 0, 0}}, playback, vertices.data(), 0.0, std::nullopt, nullptr,
                       nullptr, &run.hands);
    }
    // No target: CControlManager::update's 5000 ms combat exit, Character::goFromCombatToIdle (59 -> 63, 73 -> 80),
    // then switchCombatAnimation's getSpecificAnimation(165): PlayerTest's own idle (-1 on the clock).
    playback.clearFightOpponents();
    playback.locoLockTarget.reset();
    for (int frame = 0; frame < 450; ++frame) {
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        playback.updateLocoFight(opening, terrain, 16);
        run.exitClips.insert(playback.playerCombat.clock.animation);
    }
    run.exitAnimation = playback.playerCombat.clock.animation;
    // PlayerTest's run (CityPlayback::walk) at full stick for one second, out of combat.
    const auto start = playback.player->position;
    for (int frame = 0; frame < 20; ++frame) playback.walk(opening, terrain, {0, 1}, 50, {0, 1, 0});
    run.runSpeed = std::hypot(playback.player->position[0] - start[0], playback.player->position[1] - start[1]);
    playback.playerArmory = nullptr;
    return run;
}

void playerDualAndTwoHandedGuns()
{
    // metatypes.gmap's records (name, ammo type, clip, cone, damage, dry frequency, muzzle, double, two-handed, range,
    // frequency, type, model): DoubleBeretta 41, DoubleUzi 42, AK47 0, Shotgun 128 (cone and dry frequency as the
    // fixture's Beretta).
    const CityWeaponMetatype doubleBeretta{"DoubleBeretta", 0, 24, 35, 40, 1, "beretta_flash.bdae", true, false, 2000, 6, 2,
                                           "gun_beretta.bdae"};
    const CityWeaponMetatype doubleUzi{"DoubleUzi", 3, 128, 35, 30, 1, "beretta_flash.bdae", true, false, 2000, 9, 6,
                                       "gun_uzi.bdae"};
    const CityWeaponMetatype ak47{"AK47", 1, 64, 35, 30, 1, "beretta_flash.bdae", false, true, 2000, 9, 3, "gun_ak47.bdae"};
    const CityWeaponMetatype shotgun{"Shotgun", 2, 8, 35, 100, 1, "beretta_flash.bdae", false, true, 1000, 1, 4,
                                     "gun_customized_pgs.bdae"};
    const auto report = [](const char* name, const PlayerGunRun& run) {
        std::cout << "Player " << name << ": " << run.shots << " shots, " << run.hits << " hits, " << run.reloads
                  << " reloads; clip " << run.clipBefore << " -> " << run.clipAfter << ", ammunition " << run.ammoAfter
                  << "; clips";
        for (const auto clip : run.clips) std::cout << ' ' << clip;
        std::cout << "; muzzle flashes " << run.muzzle[0] << " / " << run.muzzle[1] << "; traces " << run.traces
                  << "; idle " << run.idle << ", ready " << run.readyClip << ", exit";
        for (const auto clip : run.exitClips) std::cout << ' ' << clip;
        std::cout << " -> " << run.exitAnimation << "; run " << run.runSpeed << " cm/s.\n";
    };
    const auto has = [](const PlayerGunRun& run, std::initializer_list<std::int32_t> ids) {
        return std::all_of(ids.begin(), ids.end(), [&](std::int32_t id) { return run.clips.count(id) != 0; });
    };
    const auto drawn = [](const PlayerGunRun& run, std::int32_t type) {
        return run.hands.size() == 1 && run.hands[0].name == "Player" &&
               run.hands[0].metatype == static_cast<uint32_t>(retailWeaponTypeMetatypes[size_t(type)]) &&
               std::abs(run.hands[0].rightHand[14] - 120) < 1e-3f && std::abs(run.hands[0].leftHand[14] - 120) < 1e-3f;
    };
    // DoubleBeretta: 24 rounds, one per Weapon::shoot, from alternating hands (both muzzles, two trace origins).
    const auto beretta = firePlayerGun(2, doubleBeretta, 1);
    report("DoubleBeretta", beretta);
    require(beretta.shots == 24 && beretta.clipCounted && beretta.reloads == 1 && beretta.clipAfter == 24 &&
                beretta.ammoAfter == 0,
            "The held attack did not fire the DoubleBeretta's 24 rounds one per shot and reload it.");
    require(has(beretta, {62, 59, 60}) && !has(beretta, {53}) && !has(beretta, {61}),
            "The DoubleBeretta did not play shoot 62 from the 59 loop and reload 60.");
    require(beretta.muzzle[0] == 12 && beretta.muzzle[1] == 12 && beretta.traces > 0 && beretta.hits > 0,
            "The DoubleBeretta did not alternate its muzzles (both hands' traces) or hit.");
    require(beretta.readyClip == 62 && beretta.exitClips.count(63) && beretta.exitAnimation == -1,
            "The DoubleBeretta's press with no target did not reach its shot clip 62 through Character::ready, or its "
            "combat exit was not 63.");
    require(drawn(beretta, 2) && beretta.idle == 165 && std::abs(beretta.runSpeed - 400) < 1,
            "poseCityActors did not draw the DoubleBeretta on both hands, or a dual gun changed the idle / run.");
    // DoubleUzi: both muzzles each shot, two rounds per Weapon::shoot (64 shots for 128 rounds).
    const auto uzi = firePlayerGun(6, doubleUzi, 2);
    report("DoubleUzi", uzi);
    require(uzi.shots == 64 && uzi.clipCounted && uzi.reloads == 1 && uzi.clipAfter == 128 && has(uzi, {61, 59, 60}) &&
                !has(uzi, {62}) && uzi.muzzle[0] == 64 && uzi.muzzle[1] == 64 && drawn(uzi, 6),
            "The DoubleUzi did not fire two rounds per shot from both hands with 61 and reload with 60.");
    // AK47: two-handed, the rifle low pose 146 / 78 / 73, reload 76; the idle 166 and the run 189's speed.
    const auto ak = firePlayerGun(3, ak47, 1);
    report("AK47", ak);
    require(ak.shots == 64 && ak.clipCounted && ak.reloads == 1 && ak.clipAfter == 64 && has(ak, {78, 73, 76}) &&
                !has(ak, {77, 75}) && ak.muzzle[0] == 64 && ak.muzzle[1] == 0 && ak.hits > 0 &&
                drawn(ak, 3),
            "The AK47 did not fire its 64 rounds from the right hand with 78 / 73 and reload with 76.");
    require(ak.readyClip == 78 && ak.exitClips.count(80) && ak.exitAnimation == -1,
            "The AK47's press with no target did not reach its shot clip 78 through Character::ready from the two-handed "
            "idle 166, or its combat exit did not end in PlayerTest's own idle (80, then 166 as -1).");
    require(ak.idle == 166 && std::abs(ak.runSpeed - 400.f * 1000 / 733) < 1,
            "A two-handed gun did not give PlayerTest's idle 166 and its run 189's root speed.");
    // Shotgun: 8 rounds at one per second, shoot 77 and reload 75.
    const auto pgs = firePlayerGun(4, shotgun, 1);
    report("Shotgun", pgs);
    require(pgs.shots == 8 && pgs.clipCounted && pgs.reloads == 1 && pgs.clipAfter == 8 && has(pgs, {77, 73, 75}) &&
                !has(pgs, {78, 76}) && drawn(pgs, 4) && pgs.idle == 166,
            "The Shotgun did not fire its 8 rounds with 77 / 73 and reload with 75.");
    // A two-handed gun needs the two-handed idle and run: without 166 the Player does not carry it.
    {
        auto opening = city_collision::armedTestOpening(0);
        auto records = syntheticWeapons();
        records[0] = ak47;
        WeaponsHost host;
        CityPlayerWeapons weapons(host.owners(records));
        weapons.load();
        auto& player = opening.actors[1];
        require(cityPlayerGunCarried(player, *weapons.manager().getWeaponInList(3)),
                "The Player with 73..80 / 146 / 166 / 189 does not carry the AK47.");
        player.combatClips.erase(166);
        require(!cityPlayerGunCarried(player, *weapons.manager().getWeaponInList(3)),
                "The Player without the two-handed idle 166 still carries the AK47.");
        player.combatClips = city_collision::meleeTestClips();
        player.combatClips.erase(62);
        weapons.manager().getWeaponInList(2)->unlock();
        require(!cityPlayerGunCarried(player, *weapons.manager().getWeaponInList(2)),
                "The Player without the dual shoot clip 62 still carries the DoubleBeretta.");
    }
    std::cout << "City Player dual / two-handed guns: fired, alternated, reloaded, drawn; the two-handed idle and run.\n";
}

// OG-504: the sniper on CityPlayback's Player over the armed fight fixture, its renderer callees recorded
// (CityPlayback::snipingHooks: a CameraManager that runs FPSCamera::enter / exit at the mode switches). The attack press
// with the Sniper current is COnFootControlHandler::onEvent's sniper branch: CControlManager::lock and enterSniping
// 0x32d299 (CHudManager::sniping, Character::goToCombatIdle 64, CameraManager::enterMode(4, player, 0.3, 0), the
// SniperControlHandler, the tutorial 12422 / 12423 pushed once); FPSCamera::enter hides the Player (+0xf0 0x800) and
// unlocks; the handler's keys zoom (Q: FPSCamera::zoom(50), fov 49), aim (W: incVerticalAngle(1)) and turn (A: SetRotation
// by -1 degree); its attack button snipes (PlayerTest::snipe 0x30577d: the ray from position + 75 along the camera's
// look, Character::shooted, onObjectKilled's EvPlayer(22, 1) for the dead Loco, EvPlayer(22, 2), one round, Weapon::
// snipe's trace); the exit sight button leaves (exitSniping(true): CHudManager::walking, goFromCombatToIdle (its 71
// refused by Character::setAnimation 0x2f1d91 under hideMesh's 0x800, so the player keeps 64),
// enterMode(0) -> FPSCamera::exit -> exitSniping(false), showMesh). The on-foot stick and car button are refused while
// the SniperControlHandler is active. A sniper exit also follows the player's death (CControlManager::update).
void playerSniper()
{
    const auto terrain = city_collision::armedTestTerrain();
    auto opening = city_collision::armedTestOpening(0);
    opening.actors.front().npcRecord = city_collision::meleeTestRecord(0x244, 0); // +428 6, +4 without bit 7
    auto& route = *opening.payphone;
    // metatypes.gmap's Sniper (130): ammunition 5, clip 5, damage 200, range 10000 (the fixture's flash dummy model).
    const CityWeaponMetatype sniperRecord{"Sniper", 5, 5, 35, 200, 1, "beretta_flash.bdae", false, true, 10000, 1, 8,
                                          "gun_sniper.bdae"};
    route.weaponMetatypes[130] = sniperRecord;
    route.weaponModels[130] = route.weaponModels.at(8);
    auto records = syntheticWeapons();
    records[130] = sniperRecord;
    records[8] = route.weaponMetatypes.at(8);
    records[50] = route.weaponMetatypes.at(50);
    WeaponsHost host;
    CityPlayerWeapons weapons(host.owners(records));
    weapons.load();
    auto& manager = weapons.manager();
    auto* sniper = manager.getWeaponInList(8);
    sniper->unlock();
    weapons.hudSwitchWeapon(8);
    manager.setAmmo(5, 10);
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    CityPlayback playback;
    playback.random48 = &random;
    playback.factions = &factions;
    playback.player = CityPlayerPose{{0, -400, 0}, 0};
    playback.cameraPosition = std::array<float, 3>{0, -400, 75};
    playback.cameraLookAt = std::array<float, 3>{0, 0, 75};
    playback.viewFrustum = std::make_shared<const RetailVisibilityFrustum>(retailVisibilityFrustum({{0, -900, 300}, {0, 0, 90}}));
    playback.playerArmory = &weapons;
    playback.playerHealth = 100000;
    std::vector<std::int32_t> events;
    playback.playerEvent = [&](std::int32_t id) { events.push_back(id); };
    playback.spawnFightOpponent(opening, terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
    auto& loco = playback.locoOpponents.at("Loco_00");
    // The renderer's callees, recorded.
    int cameraMode = 0, hudSniping = 0, hudWalking = 0, tutorials = 0;
    std::vector<std::int32_t> zooms, tutorialIds;
    std::vector<float> angles;
    auto& hooks = playback.snipingHooks;
    hooks.inCinematic = [] { return false; };
    hooks.tutorialsEnabled = [] { return true; };
    hooks.hudSniping = [&] { ++hudSniping; };
    hooks.hudWalking = [&] { ++hudWalking; };
    hooks.cameraEnterMode = [&](std::int32_t mode, float seconds, std::int32_t flags) {
        require(seconds == 0.3f && flags == 0, "CameraManager::enterMode not called with (0.3, 0).");
        const int previous = std::exchange(cameraMode, mode);
        if (previous == 4 && mode != 4) playback.fpsExit(opening, terrain); // the current camera's exit
    };
    hooks.cameraMode = [&] { return cameraMode; };
    hooks.fpsZoom = [&](std::int32_t fov) { zooms.push_back(fov); };
    hooks.fpsIncVerticalAngle = [&](float delta) { angles.push_back(delta); };
    hooks.setTutorialIds = [&](std::int32_t text, std::int32_t title) { tutorialIds = {text, title}; };
    hooks.menuDepth = [] { return 0; };
    hooks.popAllMenus = [](bool) { throw std::logic_error("MenuManager::popAll with an empty menu stack."); };
    hooks.pushTutorial = [&] { ++tutorials; };
    hooks.clearPlayerTarget = [] {};
    const auto clock = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) playback.advanceMeleeClock(16);
    };
    clock(120); // Weapon::isReady's 1000 / 1 ms since the last shot
    // The press: enterSniping.
    playback.punchLocoOpponent(opening, terrain, 16, true, false);
    require(playback.sniperHandlerActive() && playback.snipingEnters == 1 && playback.controlsLocked() &&
                cameraMode == 4 && hudSniping == 1 && playback.playerCombat.clock.animation == 64 && tutorials == 1 &&
                tutorialIds == std::vector<std::int32_t>{12422, 12423} && playback.sniperTutorials == 1,
            "The attack press with the Sniper did not lock and enter sniper mode (enterSniping 0x32d299).");
    // A locked frame: the SniperControlHandler drops its events (onEvent's isLocked).
    CityPlayback::SniperInput locked;
    locked.keys = {'Q'};
    playback.stepSniping(opening, terrain, locked);
    require(zooms.empty(), "The SniperControlHandler took a key under the CControlManager lock.");
    // FPSCamera::enter at the end of the transition.
    playback.fpsEnter(opening, terrain);
    require(!playback.controlsLocked() && playback.playerMeshHidden() && hudSniping == 2 && playback.fpsEnters == 1 &&
                !playback.playerStickAccepted() && !playback.carButtonAccepted(),
            "FPSCamera::enter did not hide the Player and unlock, or the on-foot stick / car button stayed accepted.");
    const float yaw = playback.player->yaw;
    CityPlayback::SniperInput keys;
    keys.keys = {'Q', 'W', 'A'};
    playback.stepSniping(opening, terrain, keys);
    require(zooms == std::vector<std::int32_t>{50} && playback.sniperFov() == 49 && angles == std::vector<float>{1.f} &&
                std::abs(playback.player->yaw - (yaw + 1.f)) < 1e-3f,
            "The SniperControlHandler's Q / W / A did not zoom, aim and turn (FPSCamera::zoom(50), incVerticalAngle(1), "
            "SetRotation by -1 degree about the scene's Z: the front (sin yaw, -cos yaw) to the player's left, yaw + 1).");
    // Fire.
    const auto clip = sniper->clip();
    const auto health = loco.health;
    CityPlayback::SniperInput fire;
    fire.attackPressed = true;
    playback.stepSniping(opening, terrain, fire);
    const auto traces = cityBulletTraces(playback).size();
    std::cout << "Player Sniper: " << playback.playerSnipes << " snipes, " << playback.playerSnipeHits << " hits; Loco_00 "
              << health << " -> " << loco.health << "; clip " << clip << " -> " << sniper->clip() << "; events";
    for (const auto id : events) std::cout << ' ' << id;
    std::cout << "; " << traces << " traces.\n";
    require(playback.playerSnipes == 1 && playback.playerSnipeHits == 1 && sniper->clip() == clip - 1 && traces == 1,
            "The SniperControlHandler's attack did not snipe once with one round and one trace (PlayerTest::snipe).");
    require(loco.health <= 0 && events == std::vector<std::int32_t>{1, 2},
            "The sniped Loco was not killed with onObjectKilled's EvPlayer(22, 1) and the snipe's EvPlayer(22, 2).");
    require(playback.attackControl.combatMode, "handleAttackPressed did not enter combat (CControlManager::enterCombat).");
    CityPlayback::SniperInput release;
    release.attackReleased = true;
    playback.stepSniping(opening, terrain, release);
    require(playback.playerSnipes == 1, "The attack release sniped.");
    // Exit.
    CityPlayback::SniperInput exit;
    exit.exitSightReleases = 1;
    playback.stepSniping(opening, terrain, exit);
    require(!playback.sniperHandlerActive() && playback.snipingExits == 1 && playback.fpsExits == 1 && cameraMode == 0 &&
                !playback.playerMeshHidden() && !playback.controlsLocked() && hudWalking == 2 &&
                playback.playerCombat.clock.animation == 64 && playback.playerStickAccepted() &&
                playback.carButtonAccepted(),
            "The exit sight button did not leave sniper mode (exitSniping(true) -> enterMode(0) -> FPSCamera::exit -> "
            "exitSniping(false)).");
    // Again, then the player dies: CControlManager::update's exit (the tutorial is not pushed twice).
    clock(120);
    playback.punchLocoOpponent(opening, terrain, 16, true, false);
    playback.fpsEnter(opening, terrain);
    require(playback.sniperHandlerActive() && tutorials == 1, "The second enterSniping did not enter, or pushed the "
                                                               "tutorial again.");
    playback.playerHealth = 0;
    playback.stepSniping(opening, terrain, {});
    require(!playback.sniperHandlerActive() && playback.snipingExits == 2 && cameraMode == 0 && !playback.playerMeshHidden(),
            "The player's death did not end sniper mode (CControlManager::update's health test).");
    // OG-433: a snipe at an NPC without LevelObject +4 bit 2 (Loco_00 spawned again with +4 0x240, not tagged for
    // kill). PlayerTest::snipe 0x30577d calls Character::shooted on any category 5 hit (0x3058a8 .. 0x30594a: no +4
    // test, unlike Character::shoot's 0x2f5b3c); Character::shooted 0x2f6b31 plays 84 / 85, but NPC::applyDamage
    // 0x2fed91 (0x2fed96: lsls #29, bpl) takes no health and skips NPC::notifyAttacked, so nothing dies (no 22 / 1).
    playback.playerHealth = 100000;
    opening.actors.front().npcRecord = city_collision::meleeTestRecord(0x240, 0);
    playback.spawnFightOpponent(opening, terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
    auto& untagged = playback.locoOpponents.at("Loco_00");
    const auto untaggedHealth = untagged.health;
    require(!(untagged.melee.flags4 & 4u) && !untagged.taggedForKill && untaggedHealth > 0 && !untagged.melee.target,
            "OG-433: the respawned Loco_00 has +4 bit 2, a kill tag, no health or a target.");
    clock(120);
    playback.punchLocoOpponent(opening, terrain, 16, true, false);
    playback.fpsEnter(opening, terrain);
    require(playback.sniperHandlerActive(), "OG-433: the third enterSniping did not enter.");
    events.clear();
    const auto snipeHits = playback.playerSnipeHits;
    playback.stepSniping(opening, terrain, fire);
    require(playback.playerSnipeHits == snipeHits + 1 &&
                (untagged.melee.clock.animation == 84 || untagged.melee.clock.animation == 85),
            "OG-433: the snipe did not reach Character::shooted (84 / 85) on the NPC without +4 bit 2.");
    require(untagged.health == untaggedHealth && !untagged.melee.target && events == std::vector<std::int32_t>{2},
            "OG-433: a sniped NPC without +4 bit 2 took damage, NPC::notifyAttacked or died (NPC::applyDamage 0x2fed91).");
    playback.stepSniping(opening, terrain, release);
    playback.stepSniping(opening, terrain, exit);
    require(!playback.sniperHandlerActive(), "OG-433: the exit sight button did not leave the third sniper mode.");
    opening.actors.front().npcRecord = city_collision::meleeTestRecord(0x244, 0);
    // The weapon button from the Sniper to a double gun: PlayerTest::switchWeapon's Weapon::show 0x3303d1 shows its
    // second gun (Weapon +0x6c; it threw "Weapon::show of a double weapon without its second gun" before OG-504).
    playback.playerHealth = 100000;
    route.weaponMetatypes[41] = records.at(41); // the synthetic double (type 2)
    route.weaponModels[41] = route.weaponModels.at(8);
    auto* dual = manager.getWeaponInList(2);
    dual->unlock();
    for (int press = 0; press < 12 && manager.getCurrentWeapon() != dual; ++press)
        playback.playerSwitchWeapon(opening, terrain, false, false);
    require(manager.getCurrentWeapon() == dual && weapons.gunSceneShown(*dual),
            "The weapon button did not switch from the Sniper to the double gun with its model shown.");
    playback.playerArmory = nullptr;
    std::cout << "City Player sniper: entered, zoomed, aimed, turned, sniped, exited; the death exit; the switch to a double.\n";
}

// OG-504 (the OG-498 latent): PlayerTest::switchAnim 0x303bb9's jump table at the last frame of a player clip that
// switchCombatAnimation does not take: a word of the common tail 0x303cac (166, the two-handed idle a deferred
// Character::goToIdle stored before a switch to a one-handed gun; 189; an id above 0xd4) clears +0xf0 0x200 and returns;
// only the table's own cases (22: the car exits) are refused as unported.
void playerSwitchAnimTail()
{
    const auto terrain = city_collision::armedTestTerrain();
    const auto opening = city_collision::armedTestOpening(0);
    const auto lastFrame = [&](std::int32_t animation) {
        CityPlayback playback;
        playback.player = CityPlayerPose{{0, -400, 0}, 0};
        auto& clock = playback.playerCombat.clock;
        clock.animation = animation;
        clock.startMs = 0;
        clock.endMs = 100;
        clock.rate = 1;
        clock.loop = false;
        playback.playerCombat.movementFlags = 0x200u;
        playback.updatePlayerFight(opening, terrain, 200);
        return playback.playerCombat.movementFlags;
    };
    for (const std::int32_t animation : {166, 189, 165, 300})
        require(lastFrame(animation) == 0, "PlayerTest::switchAnim's common tail did not clear +0xf0 0x200 for animation " +
                                               std::to_string(animation) + ".");
    bool refused = false;
    try {
        lastFrame(22);
    } catch (const std::logic_error&) {
        refused = true;
    }
    require(refused, "PlayerTest::switchAnim's own case 22 was not refused as unported.");
    std::cout << "City Player switchAnim: the common tail for 166 / 189 / 165 / 300, case 22 refused.\n";
}

// OG-497: the weapon button's COnFootControlHandler::handleWeaponSwitched 0x32e589 -> PlayerTest::switchWeapon(false)
// 0x3016b5 on CityPlayback's Player (playerSwitchWeapon) over the armed fight fixture: the empty Beretta in a combat
// clip, the Player locked on the Loco. The +0x1f8 switch lock returns with nothing done; otherwise CHudManager::
// switchWeapon() (nextWeapon(1) to Fists, the HUD button's setWeaponAnim(0), swapWeapon, Ammo::setWeapon(Fists)),
// Character::switchWeapon 0x2f28ed (+240 bit 22 and goFromCombatToIdle, whose end runs Character::ready for Fists),
// NPC::notifyTargeted(true, Player) on the locked Loco (NPC +312) and Weapon::show; the attack then punches. A second
// switch reaches the Beretta again: its model hangs from the Player's hand and is shown (Weapon::show 0x3303d1).
void playerWeaponSwitch()
{
    const auto terrain = city_collision::armedTestTerrain();
    auto opening = city_collision::armedTestOpening(0);
    opening.actors.front().npcRecord = city_collision::meleeTestRecord(0x244, 0);
    opening.actors.front().npcFaction = 2;
    auto records = syntheticWeapons();
    records[8] = opening.payphone->weaponMetatypes.at(8);
    records[50] = opening.payphone->weaponMetatypes.at(50);
    WeaponsHost host;
    CityPlayerWeapons weapons(host.owners(records));
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    CityPlayback playback;
    playback.random48 = &random;
    playback.factions = &factions;
    playback.cameraPosition = std::array<float, 3>{0, -900, 300};
    playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
    playback.player = CityPlayerPose{{0, -400, 0}, 0};
    playback.viewFrustum = std::make_shared<const RetailVisibilityFrustum>(retailVisibilityFrustum({{0, -900, 300}, {0, 0, 90}}));
    // Before GS3DStuff::load step 9 (no WeaponManager): the original's NULL Application +0x50, refused.
    bool refused = false;
    try {
        playback.playerSwitchWeapon(opening, terrain, false, false);
    } catch (const std::logic_error&) {
        refused = true;
    }
    require(refused, "PlayerTest::switchWeapon ran without the Player's WeaponManager.");
    weapons.load();
    auto& manager = weapons.manager();
    auto* fists = manager.getWeaponInList(0);
    auto* beretta = manager.getWeaponInList(1);
    beretta->unlock();
    weapons.hudSwitchWeapon(1);
    require(weapons.gunSceneShown(*beretta) && !weapons.gunSceneShown(*fists),
            "WeaponManager::setWeapon(1) did not hang the Beretta's model, shown, from the Player's hand.");
    manager.setAmmo(1, 0);
    beretta->setClip(0);
    playback.playerArmory = &weapons;
    playback.spawnFightOpponent(opening, terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
    auto& loco = playback.locoOpponents.at("Loco_00");
    playback.playerHealth = 100000;
    playback.factionsAttack(opening, terrain);
    // The attack on the empty Beretta: the lock is taken and the Player stands in a gun clip; nothing fires.
    playback.punchLocoOpponent(opening, terrain, 0, true, false);
    for (int frame = 0; frame < 30; ++frame) {
        playback.attackButtonDown = true;
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        playback.updateLocoFight(opening, terrain, 16);
    }
    playback.attackButtonDown = false;
    playback.punchLocoOpponent(opening, terrain, 16, false, false, true);
    const auto gunClip = playback.playerCombat.clock.animation;
    std::cout << "Player weapon switch: the empty Beretta's clip " << gunClip << ", lock "
              << playback.locoLockTarget.value_or("none") << ", " << playback.playerShots << " shots.\n";
    require(playback.playerShots == 0 && playback.locoLockTarget == std::string("Loco_00"),
            "The empty Beretta fired, or the attack took no lock.");
    // PlayerTest +0x1f8 (Revive's lockSwitchWeapon) set: switchWeapon returns at once.
    const auto anims = host.anims.size();
    require(!playback.playerSwitchWeapon(opening, terrain, true, false) && manager.getCurrentWeapon() == beretta &&
                host.anims.size() == anims && playback.playerWeaponSwitches == 0 && !loco.melee.targetedByPlayer,
            "PlayerTest::switchWeapon ran under the +0x1f8 switch lock.");
    require(playback.playerSwitchWeapon(opening, terrain, false, false), "PlayerTest::switchWeapon did not run.");
    const auto afterSwitch = playback.playerCombat.clock.animation;
    const auto flags = playback.playerCombat.movementFlags;
    std::cout << "Player weapon switch: switched to type " << manager.getCurrentWeapon()->weaponType() << "; clip "
              << gunClip << " -> " << afterSwitch << ", +240 bit 22 " << ((flags >> 22) & 1) << "; Loco_00 targeted "
              << loco.melee.targetedByPlayer << ".\n";
    require(manager.getCurrentWeapon() == fists && host.anims.size() == anims + 1 && host.anims.back() == 0 &&
                host.ammoWeapons.back() == fists && playback.playerWeaponSwitches == 1,
            "CHudManager::switchWeapon() did not reach Fists with the HUD button and Ammo set.");
    require(!weapons.gunSceneShown(*beretta), "The Beretta's model is still shown after the switch to Fists.");
    require(loco.melee.targetedByPlayer && playback.playerTargetNotifications == 1,
            "NPC::notifyTargeted(true, Player) did not reach the locked Loco (NPC +312).");
    // Character::switchWeapon 0x2f28ed from a combat clip: +240 |= 0x400000 and goFromCombatToIdle.
    require((flags & 0x400000u) && afterSwitch != gunClip,
            "Character::switchWeapon did not set +240 bit 22 and leave the combat clip.");
    // The Loco's own attacks would interrupt the combat-to-idle clip with hit clips (84..86), whose ends do not run
    // ready: the fixture disables it (script Disable) while the Player's clip plays out.
    loco.disabled = true;
    std::int32_t readyClip = -2;
    std::string clips;
    for (int frame = 0; frame < 300 && (playback.playerCombat.movementFlags & 0x400000u); ++frame) {
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        playback.updateLocoFight(opening, terrain, 16);
        if (readyClip != playback.playerCombat.clock.animation)
            clips += ' ' + std::to_string(playback.playerCombat.clock.animation);
        readyClip = playback.playerCombat.clock.animation;
    }
    std::cout << "Player weapon switch: the clips after the switch:" << clips << ".\n";
    require(!(playback.playerCombat.movementFlags & 0x400000u) && readyClip == 143,
            "The combat-to-idle clip's end did not run Character::ready for Fists (143; +240 bit 22 cleared).");
    // From a ready clip (143 Fists / 140 Beretta: in Character::switchWeapon's list, goFromCombatToIdle's default
    // branch) the idle 165 is set and the new weapon's Character::ready runs at once, clearing bit 22.
    const auto bit22 = [&] { return (playback.playerCombat.movementFlags & 0x400000u) != 0; };
    require(playback.playerSwitchWeapon(opening, terrain, false, false) && manager.getCurrentWeapon() == beretta &&
                playback.playerCombat.clock.animation == 140 && !bit22() && weapons.gunSceneShown(*beretta),
            "A switch from the Fists ready clip did not ready the Beretta (140) at once with its model shown.");
    require(playback.playerSwitchWeapon(opening, terrain, false, false) && manager.getCurrentWeapon() == fists &&
                playback.playerCombat.clock.animation == 143 && !bit22() && !weapons.gunSceneShown(*beretta),
            "A switch from the Beretta ready clip did not ready Fists (143) at once with the Beretta's model hidden.");
    bool punched = false;
    for (int frame = 0; frame < 60; ++frame) {
        playback.punchLocoOpponent(opening, terrain, 16, frame == 5, false, frame == 6);
        playback.updateLocoFight(opening, terrain, 16);
        const auto clip = playback.playerCombat.clock.animation;
        punched |= clip == 92 || clip == 93 || clip == 94 || clip == 95 || clip == 144;
    }
    require(punched && playback.playerShots == 0, "The attack after the switch to Fists did not punch.");
    // The next press: nextWeapon(1) from Fists reaches the (empty) Beretta again, Weapon::show shows its model.
    const auto beforeSecond = playback.playerCombat.clock.animation;
    const bool secondSwitch = playback.playerSwitchWeapon(opening, terrain, false, false);
    std::cout << "Player weapon switch: the second switch from clip " << beforeSecond << " -> "
              << playback.playerCombat.clock.animation << ", +240 bit 22 "
              << ((playback.playerCombat.movementFlags >> 22) & 1) << ".\n";
    require(secondSwitch && manager.getCurrentWeapon() == beretta &&
                host.anims.back() == 1 && weapons.gunSceneShown(*beretta),
            "The second switch did not bring the Beretta back with its model shown.");
    playback.playerArmory = nullptr;
    std::cout << "City Player weapon switch: the lock, the switch to Fists, its clips and the punch, the target, the "
                 "Beretta back.\n";
}

std::size_t transparentSurfaces(const RetailActorDrawList& list)
{
    std::size_t count = 0;
    for (const auto& registration : list.registrations) count += registration.transparentList;
    return count;
}

void actualAssets(const std::filesystem::path& directory)
{
    auto files = std::make_unique<ResourceFileSystem>(directory);
    auto animators = std::make_unique<RetailColladaAnimatorDatabase>(*files);
    auto game = std::make_unique<RetailColladaSceneFactory>(*files, *animators,
                                                            RetailColladaSceneFactory::Kind::gameFactory);
    auto host = std::make_unique<Host>();
    auto world = std::make_unique<CityItemWorld>(
        CityItemWorld::Owners{*files, *animators, *game, loadCityMetatypeCatalog(*files), *host, true});
    require(world->bloodPuddlePool() >= 0, "Character::loadBloodObjects made no puddle pool.");
    const auto reserved = world->reservationSurfaces();
    require(!reserved.empty(), "The item world reserves no surface.");
    std::cout << "Item reservation surfaces: " << reserved.size() << ".\n";

    // Item::drop(16, position, 26): metatype 16 (Cash) stays; list 1, +4 |= 0x101, OnSpawn's 0x81, unlocked.
    const std::array<float, 3> at{1000, 2000, 50};
    world->dropItem(16, at, 26);
    auto* cash = world->firstItem(1);
    require(world->itemCount() == 1 && cash && cash->itemType() == 0 && cash->amount() == 26 && cash->unlocked() &&
                (cash->flags() & 0x181u) == 0x181u && (cash->flags() & 8u) && !(cash->flags() & 2u),
            "Item::drop(16, ., 26) is not one unlocked cash Item of 26 in list 1.");
    const auto position = cash->getPosition();
    require(position[0] == at[0] && position[1] == at[1] && position[2] == at[2], "Item::SetPosition was not stored.");

    // Item::Update: beyond 5000 cm of the camera the Item stays hidden in list 1.
    host->outer = at;
    host->camera = {at[0] + 5001, at[1], at[2]};
    world->updateObjects(16, 16, host->frame());
    require(world->firstItem(1) == cash && !world->firstItem(0) && !(cash->flags() & 2u) && !cash->sceneNode(),
            "An Item beyond 5000 cm of the camera was shown.");
    // Within 5000: Item::show (the pooled ./money.bdae scene and its glow billboard) moves it to list 0, and the same
    // update's list-0 walk updates it and puts it in the pickable vector.
    host->camera = {at[0] + 4000, at[1], at[2]};
    host->player = {at[0] + 150, at[1], at[2]};
    world->updateObjects(16, 32, host->frame());
    require(world->firstItem(0) == cash && !world->firstItem(1) && (cash->flags() & 2u) && cash->sceneNode() &&
                cash->sceneNode()->root().visible() && cash->billboard() && cash->billboard()->root().visible(),
            "Item::show did not move the Item to list 0 with its visible scene and glow.");
    // OG-495 review: SpawnPoint::hasCloseNeighbors 0x306d2d reads the shown Item in list 0 (enabled, not a checkpoint).
    const auto neighbours = world->listZeroNeighbors();
    require(neighbours.size() == 1 && neighbours[0].position == at && (neighbours[0].flags & 1u) &&
                neighbours[0].objectType != 6,
            "CityItemWorld::listZeroNeighbors does not list the shown Item.");
    auto drawn = world->drawList(48, host->camera, at);
    require(!drawn.surfaces.empty() && transparentSurfaces(drawn) > 0,
            "The shown Item draws no model surface or no transparent glow surface.");
    // GS3DStuff::checkPickableProximity on foot: |dx| 150 is outside the 100 box.
    world->checkPickableProximity(host->frame());
    require(world->itemCount() == 1 && host->cashAdds.empty() && world->pickups() == 0,
            "An Item 150 cm away was picked up on foot.");
    // At 99: Item::pickup: Item::add's addCash(26, 3000) and recordDroppedCash(26), sound 147, Item::lock's
    // RemoveAndDestroy (+4 0x100).
    host->player = {at[0] + 99, at[1] - 99, at[2] + 99};
    world->updateObjects(16, 64, host->frame());
    world->checkPickableProximity(host->frame());
    require(world->itemCount() == 0 && host->cash == 26 &&
                host->cashAdds == std::vector<std::pair<std::int32_t, std::int32_t>>{{26, 3000}} &&
                host->droppedCash == std::vector<std::int32_t>{26} && host->sounds == std::vector<std::int32_t>{147} &&
                world->pickups() == 1,
            "The cash Item within the box was not picked up (addCash, recordDroppedCash, sound 147, destroyed).");
    std::cout << "Item pickup on foot: cash 0 -> " << host->cash << ".\n";

    // In a car (PlayerTest +240 0x400 with a Vehicle): the 300 box around the car, not the player.
    world->dropItem(16, at, 40);
    world->updateObjects(16, 80, host->frame());
    host->seated = true;
    host->player = {at[0] + 5000, at[1], at[2]};
    host->car = {at[0] + 301, at[1], at[2]};
    world->checkPickableProximity(host->frame());
    require(world->itemCount() == 1, "An Item 301 cm from the car was picked up.");
    host->car = {at[0] + 299, at[1] + 299, at[2] - 299};
    world->updateObjects(16, 96, host->frame());
    world->checkPickableProximity(host->frame());
    require(world->itemCount() == 0 && host->cash == 66 && world->pickups() == 2,
            "The car within 300 did not pick up the cash Item.");
    host->seated = false;

    // GS3DStuff::checkForDespawn: an Item (+4 0x80) at 30 m (9000000) or more from s_outterCenterCiv despawns
    // (GameObjectManager::despawn: OnDespawn, RemoveAndDestroy); under it stays.
    world->dropItem(16, at, 5);
    world->updateObjects(16, 112, host->frame()); // shown into list 0
    host->outer = {at[0] + 2999, at[1], at[2]};
    world->updateObjects(16, 128, host->frame());
    require(world->itemCount() == 1 && world->despawns() == 0, "An Item under 30 m of the outer centre despawned.");
    host->outer = {at[0] + 3000, at[1], at[2]};
    world->updateObjects(16, 144, host->frame());
    require(world->itemCount() == 0 && world->despawns() == 1, "An Item 30 m from the outer centre did not despawn.");
    host->outer = at;

    // A weapon: Item::drop(8) creates metatype 9 (BerettaWeapon, itemType 4, amount 12 from its record). Without the
    // Player's WeaponManager its pickup is counted once and the Item stays.
    world->dropItem(8, at, 0);
    auto* gun = world->firstItem(1);
    require(gun && gun->itemType() == 4 && gun->amount() == 12 && gun->cachedMetatype() == 9,
            "Item::drop(8) is not the BerettaWeapon Item (metatype 9, type 4, 12 rounds).");
    host->player = at;
    world->updateObjects(16, 160, host->frame());
    world->checkPickableProximity(host->frame());
    world->updateObjects(16, 176, host->frame());
    world->checkPickableProximity(host->frame());
    require(world->itemCount() == 1 && world->unboundWeaponPickups() == std::map<std::int32_t, std::uint64_t>{{4, 1}} && host->cash == 66,
            "The weapon Item's pickup without a WeaponManager was not counted once with the Item kept.");
    // OG-493: with the Player's WeaponManager (the real metatypes.gmap weapon records) the same Item is picked up:
    // Item::add's addWeapon(1) unlocks the Beretta and switches the HUD to it, addAmmo(0, 12), sound 143, Item::lock.
    const auto cityAssets = loadCityAssets(*files);
    auto weaponsHost = std::make_unique<WeaponsHost>();
    auto weapons = std::make_unique<CityPlayerWeapons>(weaponsHost->owners(cityAssets.weaponMetatypes));
    weapons->load();
    host->weapons = weapons.get();
    const auto pickupsBefore = world->pickups();
    world->updateObjects(16, 180, host->frame());
    world->checkPickableProximity(host->frame());
    auto& manager = weapons->manager();
    require(world->itemCount() == 0 && world->pickups() == pickupsBefore + 1 && world->weaponPickups() == 1 &&
                host->sounds.back() == 143,
            "The BerettaWeapon Item was not picked up with sound 143 and destroyed.");
    require(!manager.getWeaponInList(1)->isLocked() && manager.getCurrentWeapon()->weaponType() == 1 &&
                manager.getAmmo(0) == 12 && weaponsHost->anims == std::vector<std::int32_t>{1},
            "The BerettaWeapon Item's Item::add did not unlock weapon 1, switch to it and add 12 rounds.");
    std::cout << "BerettaWeapon Item: weapon 1 unlocked (clip size " << manager.getWeaponInList(1)->clipSize()
              << "), ammunition 0 = " << manager.getAmmo(0) << ".\n";
    // One more dropped weapon Item of `metatype` (Item::drop's remap), shown, then picked up on foot.
    std::uint32_t clock = 196;
    const auto pickupDropped = [&](std::int32_t metatype) -> RetailItem& {
        world->dropItem(metatype, at, 0);
        auto* item = world->firstItem(1);
        require(item != nullptr, "Item::drop(" + std::to_string(metatype) + ") made no Item.");
        world->updateObjects(16, clock += 16, host->frame());
        world->checkPickableProximity(host->frame());
        return *item;
    };
    // A second Beretta: weapon 1 is unlocked, so Item::addWeapon unlocks the double Beretta (2); its switch compares
    // the current type 1 with weapon 1's type: no switch. 12 more rounds.
    pickupDropped(8);
    require(!manager.getWeaponInList(2)->isLocked() && manager.current(0) == 1 && weaponsHost->anims.size() == 1 &&
                manager.getAmmo(0) == 24 && world->itemCount() == 0,
            "The second Beretta Item did not unlock the double Beretta without a switch, with 24 rounds.");
    // A third: both unlocked, only the rounds.
    const auto stat28 = weaponsHost->stat28();
    pickupDropped(8);
    require(manager.getAmmo(0) == 36 && weaponsHost->stat28() == stat28 && weaponsHost->anims.size() == 1,
            "The third Beretta Item did more than add its rounds.");
    // The AK47 Item (Item::drop(0) -> metatype 1, type 5: addWeapon(3), addAmmo(1)) under a weapon limit: unlocked,
    // no switch.
    manager.limitToWeapon(1, -1);
    pickupDropped(0);
    require(!manager.getWeaponInList(3)->isLocked() && manager.current(0) == 1 && weaponsHost->anims.size() == 1 &&
                manager.getAmmo(1) > 0,
            "Under a weapon limit the AK47 Item switched the HUD, or was not unlocked with its rounds.");
    manager.limitToWeapon(-1, -1);
    // The shotgun Item (Item::drop(128) -> 129, type 6: addWeapon(4)): 1 < 4, the HUD switches to weapon 4.
    pickupDropped(128);
    require(manager.current(0) == 4 && weaponsHost->anims.back() == 4 &&
                manager.getAmmo(2) > 0,
            "The shotgun Item did not switch the HUD to weapon 4 with its rounds.");
    // The rocket launcher Item (Item::drop(123) -> 124, type 8: addWeapon(7)): its switch reaches Weapon::reloadRocket's
    // Rocket, which CityRender does not own.
    bool stopped = false;
    try {
        pickupDropped(123);
    } catch (const std::logic_error& error) {
        stopped = std::string(error.what()).find("Rocket") != std::string::npos;
    }
    require(stopped, "The rocket launcher Item's pickup did not stop at Weapon::reloadRocket's Rocket.");
    std::cout << "Weapon Items: double Beretta, 36 rounds, the AK47 under a limit (" << manager.getAmmo(1)
              << " rounds), the shotgun switch (" << manager.getAmmo(2) << " rounds), the rocket launcher's stop.\n";
    host->weapons = nullptr;

    // A level reload destroys every Item.
    world->clearLevel();
    require(world->itemCount() == 0, "clearLevel kept an Item.");

    // OG-668: an NPC drops the Item at its GetPosition, the scene node about 95 cm above the ground. The player's
    // GetPosition in the box test is as high above the player's ground (CityItemFrame's position), so the Item is reached
    // from ground 60 cm lower and not from ground 110 cm lower or higher.
    world->playerRootHeight(95);
    world->dropItem(16, {at[0], at[1], at[2] + 95}, 40);
    world->updateObjects(16, clock += 16, host->frame());
    const auto onFoot = world->pickups();
    for (const float dz : {-110.f, 110.f, -60.f}) {
        host->player = {at[0], at[1], at[2] + dz};
        world->checkPickableProximity(host->frame());
        require(world->pickups() == onFoot + (dz == -60.f),
                "OG-668: the player's reach to an NPC's Item is not measured between the two scene nodes.");
    }
    world->playerRootHeight(0);

    // Character::showBloodPuddle: the grab, setPosition(0, 0, -13) under the Character's root.
    void* puddle = nullptr;
    world->showBloodPuddle(puddle);
    require(puddle != nullptr, "showBloodPuddle grabbed no puddle.");
    auto& scene = *static_cast<RetailActorScene*>(puddle);
    require(scene.root().visible() && scene.root().position() == std::array<float, 3>{0, 0, -13},
            "The puddle is not visible at (0, 0, -13).");
    void* same = puddle;
    world->showBloodPuddle(same);
    require(same == puddle, "A second showBloodPuddle grabbed another puddle.");
    // Not placed this frame: not drawn.
    drawn = world->drawList(192, host->camera, at);
    require(drawn.surfaces.empty(), "A puddle CityRender did not place was drawn.");
    world->placeBloodPuddle(puddle, CityBloodPuddlePlacement{translation(500, 600, 70), std::nullopt});
    const auto& absolute = scene.root().absolute();
    require(absolute[12] == 500 && absolute[13] == 600 && std::abs(absolute[14] - 57) < 1e-4f,
            "The puddle is not at the Character's root + (0, 0, -13).");
    drawn = world->drawList(208, host->camera, at);
    const auto solid = drawn.surfaces.size();
    require(solid > 0, "The placed puddle draws nothing.");
    require(world->unregisteredLights() == 1, "The puddle's ambient-environment-light was not counted as left out.");
    // NPC::Update's fade: SetMaterialType(25) on every material, SetAlpha(alpha) on material 0 of the mesh nodes.
    world->placeBloodPuddle(puddle, CityBloodPuddlePlacement{translation(500, 600, 70), std::uint8_t(100)});
    drawn = world->drawList(224, host->camera, at);
    bool faded = false;
    for (const auto& surface : drawn.surfaces) {
        require(surface.materialMode == CityMaterialMode::textureVertexAlpha, "A faded puddle surface is not type 25.");
        faded |= surface.material && (surface.material->diffuse >> 24) == 100;
    }
    require(faded && transparentSurfaces(drawn) == drawn.surfaces.size(),
            "The faded puddle has no alpha-100 material or is not in the transparent list.");
    // Character::removeBloodPuddle: hidden, no longer drawn, not returned to its pool.
    world->removeBloodPuddle(puddle);
    require(!puddle && !scene.root().visible(), "removeBloodPuddle kept the puddle word or its visibility.");
    require(world->bloodPuddlesHeld() == 1, "The removed puddle went back to its pool.");
    drawn = world->drawList(240, host->camera, at);
    require(drawn.surfaces.empty(), "A removed puddle was drawn.");
    void* next = nullptr;
    world->showBloodPuddle(next);
    require(next && next != &scene && world->bloodPuddlesHeld() == 2, "The next puddle is not a second grab.");
    std::cout << "City items: drop, show, pickup on foot and in a car, despawn, weapon, reload, puddle.\n";

    // OG-668: Character::m_bloodSplash through a real fight: the NPC's punch (Character::punch 0x2f710d) shows the one
    // "./p_blood_00.bdae" scene, its particles are drawn, and BloodSplashAnimCallback 0x2f2c35 stops it.
    const auto particles = [&](const RetailActorDrawList& list) {
        std::size_t count = 0;
        for (const auto& entry : list.registrations) count += entry.node->particleSystem() != nullptr;
        return count;
    };
    world->clearLevel();
    require(world->drawList(1000, host->camera, at).surfaces.empty(), "OG-668: a splash was drawn before any hit.");
    const auto terrain = city_collision::armedTestTerrain();
    auto opening = city_collision::meleeTestOpening(0);
    RetailRandom48 random;
    const auto fight = [&] {
        CityPlayback playback;
        playback.random48 = &random;
        playback.itemDrops = world.get();
        playback.player = CityPlayerPose{{0, -100, 0}, 0};
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        playback.payphoneEnabled["Loco_00"] = playback.nextListZeroAdd();
        for (int frame = 0; frame < 60 && playback.playerHealth == 300; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == 288 && playback.bloodSplash && !playback.bloodSplashRecord,
                "OG-668: the punch did not reach the item world's splash.");
        return *playback.bloodSplash;
    };
    const auto shownAt = fight();
    auto* node = static_cast<RetailActorScene*>(world->bloodSplash()->globals.bloodSplash);
    require(node && node->root().visible() && node->root().position() == shownAt && node->root().parent(),
            "OG-668: the splash scene is not visible at the hit under the root node.");
    // Plays from its start to its end in the frames' time; every frame's particles lie around the hit.
    std::uint32_t now = 1000;
    const auto play = [&] {
        int drawnFrames = 0;
        for (int frame = 0; frame < 200; ++frame) {
            const auto list = world->drawList(now += 16, {0, -600, 200}, {0, -100, 90});
            const auto count = particles(list);
            drawnFrames += count != 0;
            require(count == list.surfaces.size(), "OG-668: the splash draws something other than its particles.");
            for (const auto& vertex : list.vertices)
                require(std::hypot(vertex.position[0] - shownAt[0], vertex.position[1] - shownAt[1],
                                   vertex.position[2] - shownAt[2]) < 300,
                        "OG-668: a splash particle is not at the hit.");
        }
        const auto* timeline = retailFirstAnimatorTimeline(node->root());
        require(timeline && timeline->timeMs() == timeline->startTime() && timeline->getScale() == 0,
                "OG-668: BloodSplashAnimCallback did not stop the splash at its start.");
        require(particles(world->drawList(now += 16, {0, -600, 200}, {0, -100, 90})) == 0 && node->root().visible(),
                "OG-668: the ended splash still draws, or was hidden.");
        return drawnFrames;
    };
    const auto first = play();
    require(first > 5 && first < 190, "OG-668: the splash was drawn in " + std::to_string(first) + " of 200 frames.");
    fight();
    require(world->bloodSplash()->globals.bloodSplash == node, "OG-668: the second fight grabbed another splash.");
    require(play() > 5, "OG-668: the second hit did not restart the splash.");
    {
        // OG-668: the frame's updateAnim gives the item world the player's own +156.
        auto standing = city_collision::armedTestOpening(0);
        for (auto& actor : standing.actors) actor.model.nodes[0].translation = {0, 0, 90};
        CityPlayback playback;
        playback.itemDrops = world.get();
        playback.player = CityPlayerPose{{0, 0, 0}, 0};
        playback.playerAnimationBeforeWorldStep = true;
        host->player = {0, 0, 0};
        host->camera = host->outer = {0, 0, 0};
        world->dropItem(16, {0, 0, 150}, 1);
        world->updateObjects(16, now += 16, host->frame());
        const auto before = world->pickups();
        world->checkPickableProximity(host->frame());
        require(world->pickups() == before, "OG-668: an Item 150 cm above the player's ground was reached without +156.");
        playback.updatePlayerAnimation(standing, terrain, 16);
        world->checkPickableProximity(host->frame());
        require(world->pickups() == before + 1, "OG-668: the item world did not get the player's +156.");
    }
    // Its texture is reserved (CityRender prepares only reserved surfaces' textures).
    world->clearLevel();
    require(!world->bloodSplash()->globals.bloodSplash && world->bloodSplash()->globals.bloodSplashPool >= 0,
            "OG-668: the level reload kept m_bloodSplash (Character::freeBloodObjects 0x2f185c), or lost its pool.");
    std::cout << "City items: the blood splash of a punch drawn in " << first << " frames.\n";
}
} // namespace

int main(int argc, char** argv)
{
    try {
        spawnRootMatrix();
        playerWeapons();
        playerGunFight();
        playerLockKill();
        playerDualAndTwoHandedGuns();
        playerSniper(); // OG-504
        playerSwitchAnimTail(); // OG-504
        playerWeaponSwitch();
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        std::cout << "City item checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
