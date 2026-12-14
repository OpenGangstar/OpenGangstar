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
#include "city_items.h"
#include "filesystem.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "retail_level_object.h"
#include "retail_level_object_kinds.h"
#include "retail_material.h"
#include "retail_scene.h"
#include "world_session.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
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
    // CHudManager::switchWeapon(int)(1) on the unlocked Beretta: setWeaponAnim(1), swapWeapon(1), Ammo::setWeapon; a gun
    // left current is counted (no gun scene on CityRender's Player).
    auto* beretta = manager.getWeaponInList(1);
    beretta->unlock(); // Weapon::unlock: recordWeapon(1, false), the selector shown
    require(host.stat28() == 3 && host.selector.back(), "Weapon::unlock did not set stat 28 bit 1 and show the selector.");
    weapons.hudSwitchWeapon(1);
    require(manager.getCurrentWeapon() == beretta && manager.current(0) == 1 && host.anims == std::vector<std::int32_t>{1} &&
                host.ammoWeapons == std::vector<RetailWeaponState*>{beretta},
            "CHudManager::switchWeapon(1) did not make the Beretta current with the HUD button and Ammo set.");
    require(weapons.gunSwitches() == std::map<std::int32_t, std::uint64_t>{{1, 1}},
            "The switch to the Beretta was not counted once.");
    weapons.hudSwitchWeapon(0);
    require(manager.current(0) == 0 && weapons.gunSwitches().size() == 1, "The switch back to Fists was counted.");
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
    std::cout << "City Player weapons: init, the HUD switches, the rocket stop, Revive, reload.\n";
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
                manager.getAmmo(0) == 12 && weaponsHost->anims == std::vector<std::int32_t>{1} &&
                weapons->gunSwitches() == std::map<std::int32_t, std::uint64_t>{{1, 1}},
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
    require(manager.current(0) == 4 && weaponsHost->anims.back() == 4 && weapons->gunSwitches().at(4) == 1 &&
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
}
} // namespace

int main(int argc, char** argv)
{
    try {
        spawnRootMatrix();
        playerWeapons();
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        std::cout << "City item checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
