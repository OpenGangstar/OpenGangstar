// OG-490: CityRender's GameObjectManager Items and Character blood puddles (city_items.h). Synthetic: the spawn root
// matrix a puddle hangs from. --assets (heap fixtures over metatypes.gmap and the retail models): Item::drop's Item in
// list 1, Item::Update's show into list 0 (camera distance 5000), the list-0 walk's pickable vector,
// GS3DStuff::checkPickableProximity on foot (100) and in a car (300), Item::pickup's cash (PlayerTest::addCash,
// recordDroppedCash, sound 147, Item::lock's RemoveAndDestroy), GS3DStuff::checkForDespawn's 30 m civilian limit, a
// weapon Item without a WeaponManager, the draw (model and glow billboard), the reservation, the blood puddle (grab,
// placement under the Character's root, the fade's material type 25 and alpha, removal without a pool return) and a
// level reload.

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

// The renderer side, recorded.
struct Host final : RetailItemPickupHost {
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
    RetailWeaponState* getWeaponInList(std::int32_t) override { throw std::logic_error("getWeaponInList"); }
    bool weaponIsLocked(RetailWeaponState&) override { throw std::logic_error("weaponIsLocked"); }
    void weaponUnlock(RetailWeaponState&) override { throw std::logic_error("weaponUnlock"); }
    std::int32_t getWeaponLimitedTo() override { throw std::logic_error("getWeaponLimitedTo"); }
    RetailWeaponState* getCurrentWeapon() override { throw std::logic_error("getCurrentWeapon"); }
    std::int32_t weaponType(RetailWeaponState&) override { throw std::logic_error("weaponType"); }
    std::int32_t getAmmo(std::int32_t) override { throw std::logic_error("getAmmo"); }
    void setAmmo(std::int32_t, std::int32_t) override { throw std::logic_error("setAmmo"); }
    void hudSwitchWeapon(std::int32_t) override { throw std::logic_error("hudSwitchWeapon"); }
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
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        std::cout << "City item checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
