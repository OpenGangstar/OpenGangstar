#include "world_host_gs3d.h"

// OG-272: see world_host_gs3d.h. Every body below is the retail ARM function of the same name
// (llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so); comments give the original addresses.
//
// Strict stops (callees with no native owner; each throws naming the original):
//   Vehicle::isDoorClear(bool, b2Body*) 0x30a731     checkVehicleProximity 0x2dc854 / 0x2dc938, for a
//                                                    Vehicle inside its +928 box (K09 / K06 doors, OG-273)
//
// Vehicle::initializeDriver 0x30a8bd (OG-649) has no stop left: Character::positionInVehicle 0x2f4a79 of an NPC
// driver is the K19 RetailNpcCombatBindingHost row, the Player's the K04 RetailPlayerHost row; Character::show
// 0x2f4659 is RetailCharacter::show for both (OG-349).

#include "retail_character.h"
#include "retail_deviation_log.h"
#include "retail_game_object_manager.h"
#include "retail_jump_surface.h"
#include "retail_level_object.h"
#include "retail_level_object_kinds.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_spawn_point.h"
#include "retail_vehicle.h"
#include "retail_visibility.h"
#include "world_host_ai.h"
#include "world_host_hud.h"
#include "world_host_npc.h"
#include "world_host_player.h"
#include "world_host_vehicle_attributes.h"
#include "world_host_vehicle_driver.h"

#include "Common/b2BlockAllocator.h"

#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
// GS3DStuff::checkForDespawn's literals: 0x2dd324 (9000000, s_outterCenterCiv) and 0x2dd334 (32397042,
// s_outterCenterCar), compared as __aeabi_i2f; 0x2dd338 15000.0f (the kept chase range).
constexpr std::int32_t civilianDespawnSquared = 9000000;
constexpr std::int32_t carDespawnSquared = 32397042;
constexpr float chaseRange = 15000.0f;
static_assert(civilianDespawnSquared == retailSpawnCivilianConstants.unknown32 &&
                  carDespawnSquared == retailSpawnCarConstants.unknown32,
              "the despawn literals are the spawn constants' outer-center maxima");
// checkPickableProximity's ranges: 0x2decf4 300.0f (in a vehicle), 0x2decf8 100.0f (on foot).
constexpr float vehiclePickRange = 300.0f;
constexpr float footPickRange = 100.0f;

// __aeabi_fmul / __aeabi_fadd in the original's order: (x*x + y*y) + z*z.
float squaredLength(float x, float y, float z) {
    const float xx = x * x;
    const float yy = y * y;
    const float xy = xx + yy;
    const float zz = z * z;
    return xy + zz;
}
// __aeabi_f2d, sqrt, __aeabi_d2f.
float length(float x, float y, float z) {
    return static_cast<float>(std::sqrt(static_cast<double>(squaredLength(x, y, z))));
}

[[noreturn]] void nullPlayer(const char *where) {
    throw std::logic_error(std::string(where) + ": PlayerTest::GetPlayer() is NULL (the original dereferences it).");
}
} // namespace

// ------------------------------------------------------------------ GS3DStuff::checkForDespawn 0x2dd0c1
RetailGs3dObject retailGs3dCheckForDespawn(RetailGs3dWorld &w, RetailGs3dObject object) {
    // 0x2dd0cc..0x2dd0da: +4 & 0x490 (0x92 << 3) == 0 keeps the object.
    if (!(w.flags4(object) & 0x490u))
        return object;
    const bool player = w.getPlayer(); // 0x2dd0ea (r8)
    std::int32_t type = w.category(object);
    bool recheck = false; // reached 0x2dd1bc: s_type re-read, 3 -> the car center
    if (type == 5) {
        if (w.isDead(object)) {           // 0x2dd19c vt+0x54
            type = w.category(object);    // 0x2dd1a8, then 0x2dd102
        } else {
            // 0x2dd1d6: the Player's (+4 vt+0x30) and the object's positions.
            if (!player)
                nullPlayer("GS3DStuff::checkForDespawn 0x2dd1d8");
            const auto p = w.playerPosition();
            const auto q = w.position(object);
            const float dx = p[0] - q[0];
            const float dy = p[1] - q[1];
            if (w.npcState428(object) == 3 && (w.npcFlags356(object) & 0x200u)) { // 0x2dd20c / 0x2dd216
                const float dz = p[2] - q[2];
                if (length(dx, dy, dz) < chaseRange) // 0x2dd25a
                    return object;
            }
            recheck = true;
        }
    }
    if (!recheck && type == 3) {
        if (!w.isDead(object)) { // 0x2dd1b0 vt+0x54
            // 0x2dd264
            if (!player)
                nullPlayer("GS3DStuff::checkForDespawn 0x2dd266");
            const auto p = w.playerPosition();
            const auto q = w.position(object);
            const float dx = p[0] - q[0];
            const float dy = p[1] - q[1];
            if (w.vehicleKind240(object) == 3 && (w.vehicleFlags344(object) & 0x1000u)) { // 0x2dd298 / 0x2dd2cc
                const float dz = p[2] - q[2];
                if (length(dx, dy, dz) < chaseRange) // 0x2dd310
                    return object;
            }
            // 0x2dd29c..0x2dd2c2: PlayerTest +368, +312, +316.
            using Field = RetailGs3dWorld::PlayerField;
            if (w.playerFieldIs(Field::moveToTarget368, object) || w.playerFieldIs(Field::nearVehicle312, object) ||
                w.playerFieldIs(Field::lastUsedVehicle316, object))
                return object;
        }
        recheck = true;
    }
    const bool car = recheck && w.category(object) == 3; // 0x2dd1bc..0x2dd1ca
    const std::int32_t limit = car ? carDespawnSquared : civilianDespawnSquared;
    // 0x2dd10e: +4 bit 0x800 despawns at once.
    if (!(w.flags4(object) & 0x800u)) {
        const auto q = w.position(object); // 0x2dd11c
        const auto c = car ? w.outerCenterCar() : w.outerCenterCivilian();
        const float dx = q[0] - c[0];
        const float dy = q[1] - c[1];
        const float dz = q[2] - c[2];
        const float squared = squaredLength(dx, dy, dz);
        if (!(squared >= static_cast<float>(limit)) && w.category(object) != 12) // 0x2dd174 / 0x2dd188
            return object;
    }
    return w.despawn(object); // 0x2dd194 GS3DStuff::gom->despawn
}

// ------------------------------------------------------------------ GS3DStuff::checkVehicleProximity 0x2dc715
void retailGs3dCheckVehicleProximity(RetailGs3dWorld &w) {
    const auto p = w.playerPosition(); // 0x2dc72a: GS3DStuff::playerTest +4 vt+0x30
    if (w.vehicleCount() != 0) {
        RetailGs3dObject best = nullptr;           // sp+0x2c
        float bestX = 0.f, bestY = 0.f, bestZ = 0.f; // sp+0x1c / +0x18 / +0x14
        for (std::size_t i = 0; i < w.vehicleCount(); ++i) { // size re-read at 0x2dc878
            const auto q = w.position(w.vehicle(i));
            const float dx = q[0] - p[0];
            const float dy = q[1] - p[1];
            const auto radius = static_cast<float>(w.vehicleRadius928(w.vehicle(i))); // 0x2dc79c +928
            if (!(radius > std::fabs(dx)) || !(radius > std::fabs(dy))) // 0x2dc7aa / 0x2dc7b8
                continue;
            const float dz = q[2] - p[2];
            if (!(radius > std::fabs(dz))) // 0x2dc7d0
                continue;
            if (best && !(squaredLength(dx, dy, dz) < squaredLength(bestX, bestY, bestZ))) // 0x2dc83c
                continue;
            if (!w.isDoorClear(w.vehicle(i), true) && !w.isDoorClear(w.vehicle(i), false)) // 0x2dc854 / 0x2dc938
                continue;
            best = w.vehicle(i);
            bestX = dx, bestY = dy, bestZ = dz;
        }
        if (best && !w.isDead(best) && !w.hudIsNearShop()) { // 0x2dc88e / 0x2dc906
            w.hudNearCar();            // 0x2dc914
            w.setPlayerNearVehicle(best); // 0x2dc928
            return;
        }
    }
    // 0x2dc896: +312 = 0; +312 (now NULL) is read again, then +368.
    w.setPlayerNearVehicle(nullptr);
    const auto target = w.playerMoveToTarget();
    if (target && !w.isDead(target) && !w.isInCinematic()) { // 0x2dc8de / 0x2dc8ea
        w.hudNearCar(); // 0x2dc8f8
        return;
    }
    w.hudNotNearCar(); // 0x2dc8be
}

// ------------------------------------------------------------------ GS3DStuff::checkPickableProximity 0x2deba1
void retailGs3dCheckPickableProximity(RetailGs3dWorld &w) {
    RetailGs3dPoint p;
    float range;
    // 0x2debb8..0x2debd0: PlayerTest +240 bit 0x400 and (player + 4) vt+0xbc getVehicle.
    if ((w.playerFlags240() & 0x400u) && w.playerHasVehicle()) {
        p = w.playerVehiclePosition(); // vt+0x1c getVehicle, vt+0x30 GetPosition
        range = vehiclePickRange;
    } else {
        range = footPickRange;
        p = w.playerPosition(); // 0x2dec22
    }
    for (std::size_t i = 0; i < w.pickableCount(); ++i) { // size re-read at 0x2dec60
        const auto q = w.position(w.pickable(i));
        const float dx = q[0] - p[0];
        const float dy = q[1] - p[1];
        if (!(range > std::fabs(dx)) || !(range > std::fabs(dy))) // 0x2dec9c / 0x2dec52
            continue;
        const float dz = q[2] - p[2];
        if (!(range > std::fabs(dz))) // 0x2decb8
            continue;
        if (w.category(w.pickable(i)) == 15) // 0x2decdc
            w.pickup(w.pickable(i));         // 0x2dece0
    }
}

// ------------------------------------------------------------------ Item::pickup 0x2fcff9
void retailItemPickup(RetailItemPickupCallees &c) {
    if (!c.unlocked() || !c.isUsable())
        return;
    c.add();
    c.playPickupSound();
    c.lock();
}

// ------------------------------------------------------------------ Vehicle::resetDriver / initializeDriver
void retailVehicleResetDriver(RetailVehicleDriverCallees &c) {
    const auto metatype = c.driverMetatype(); // +968
    const auto behavior = c.driverBehavior(); // +972
    c.setDriver(c.spawnNpcInVehicle(metatype, behavior));
}

void retailVehicleInitializeDriver(RetailVehicleDriverCallees &c) {
    if ((c.flags344() & 0x800u) && !c.hasName()) // 0x30a8c8 / 0x30a8ce
        retailVehicleResetDriver(c);
    if (auto driver = c.driver()) {     // +696 (0x30a8d6)
        c.positionInVehicle(driver, true); // 0x30a8de
        c.show(c.driver());               // +696 re-read, 0x30a8e4
    }
}

// ------------------------------------------------------------------ production: RetailWorldGs3d
namespace {
RetailLevelObject &levelObject(RetailGs3dObject object, const char *callee) {
    auto *level = dynamic_cast<RetailLevelObject *>(object);
    if (!level)
        throw std::logic_error(std::string(callee) + ": a NULL or non-LevelObject object (the original dereferences it).");
    return *level;
}
RetailNpc &npcObject(RetailGs3dObject object, const char *callee) {
    auto *npc = dynamic_cast<RetailNpc *>(object);
    if (!npc)
        throw std::logic_error(std::string(callee) + ": an s_type 5 object that is not an NPC.");
    return *npc;
}
RetailVehicle &vehicleObject(RetailGs3dObject object, const char *callee) {
    auto *vehicle = dynamic_cast<RetailVehicle *>(object);
    if (!vehicle)
        throw std::logic_error(std::string(callee) + ": an object that is not a Vehicle.");
    return *vehicle;
}
} // namespace

RetailPlayerObject &RetailWorldGs3d::requirePlayer(const char *callee) {
    auto *player = o.player ? o.player() : nullptr;
    if (!player)
        nullPlayer(callee);
    return *player;
}
RetailGameObjectManager &RetailWorldGs3d::requireGom(const char *callee) {
    auto *gom = o.gom ? o.gom() : nullptr;
    if (!gom)
        throw std::logic_error(std::string(callee) + ": GS3DStuff::gom is NULL (before GameObjectManager::Setup).");
    return *gom;
}
RetailSpawnPointSystem &RetailWorldGs3d::requireSpawnPoints(const char *callee) {
    auto *spawn = o.spawnPoints ? o.spawnPoints() : nullptr;
    if (!spawn)
        throw std::logic_error(std::string(callee) + ": the SpawnPoint statics before GameObjectManager::Setup.");
    return *spawn;
}

std::uint32_t RetailWorldGs3d::flags4(RetailGs3dObject object) { return levelObject(object, "LevelObject +4").flags(); }
std::int32_t RetailWorldGs3d::category(RetailGs3dObject object) {
    return o.tables.category[levelObject(object, "LevelObject::s_type[+0x24]").cachedMetatype()];
}
bool RetailWorldGs3d::isDead(RetailGs3dObject object) { return levelObject(object, "LevelObject vt+0x54 isDead").isDead(); }
RetailGs3dPoint RetailWorldGs3d::position(RetailGs3dObject object) {
    return levelObject(object, "LevelObject vt+0x30 GetPosition").getPosition();
}
std::int32_t RetailWorldGs3d::npcState428(RetailGs3dObject object) {
    return npcObject(object, "GS3DStuff::checkForDespawn 0x2dd204 (NPC +428)").npcCategory428();
}
std::uint32_t RetailWorldGs3d::npcFlags356(RetailGs3dObject object) {
    return npcObject(object, "GS3DStuff::checkForDespawn 0x2dd214 (NPC +356)").flags356Value();
}
std::int32_t RetailWorldGs3d::vehicleKind240(RetailGs3dObject object) {
    return vehicleObject(object, "GS3DStuff::checkForDespawn 0x2dd290 (Vehicle +240)").kind240();
}
std::uint32_t RetailWorldGs3d::vehicleFlags344(RetailGs3dObject object) {
    return vehicleObject(object, "GS3DStuff::checkForDespawn 0x2dd2ca (Vehicle +344)").vehicleFlags();
}
std::int32_t RetailWorldGs3d::vehicleRadius928(RetailGs3dObject object) {
    return vehicleObject(object, "GS3DStuff::checkVehicleProximity 0x2dc79c (Vehicle +928)").tuning().value928;
}

bool RetailWorldGs3d::getPlayer() { return o.player && o.player() != nullptr; }
RetailGs3dPoint RetailWorldGs3d::playerPosition() {
    return requirePlayer("PlayerTest +4 vt+0x30 GetPosition").getPosition();
}
// OG-255: +368 / +312 / +316 are the Player's object words (the original pointers).
bool RetailWorldGs3d::playerFieldIs(PlayerField field, RetailGs3dObject object) {
    auto &player = requirePlayer("GS3DStuff::checkForDespawn 0x2dd2a0 (PlayerTest +368 / +312 / +316)");
    const RetailPlayerObjectWord word = field == PlayerField::moveToTarget368  ? player.scriptState().moveToTarget
                                        : field == PlayerField::nearVehicle312 ? player.scriptState().nearVehicle
                                                                               : player.lastUsedVehicle;
    // 0x2dd2a4 `cmp`: a pointer compare that never dereferences the field (a dead word equals no object).
    return player.objectWords().holds(word, dynamic_cast<const RetailLevelObject *>(object));
}
void RetailWorldGs3d::setPlayerNearVehicle(RetailGs3dObject object) {
    auto &player = requirePlayer("GS3DStuff::checkVehicleProximity (PlayerTest +312)");
    if (!object) {
        player.scriptState().nearVehicle.reset(); // 0x2dc8a4: +312 = 0
        return;
    }
    // 0x2dc928: +312 = the Vehicle (named or spawned: SpawnGameObject 0x315a15 deletes spawned names).
    player.scriptState().nearVehicle =
        player.objectWords().word(levelObject(object, "GS3DStuff::checkVehicleProximity 0x2dc928 (PlayerTest +312)"));
}
RetailGs3dObject RetailWorldGs3d::playerMoveToTarget() {
    auto &player = requirePlayer("GS3DStuff::checkVehicleProximity 0x2dc8d6 (PlayerTest +368)");
    return player.objectWords().object(player.scriptState().moveToTarget,
                                       "GS3DStuff::checkVehicleProximity 0x2dc8d6 (PlayerTest +368)");
}
std::uint32_t RetailWorldGs3d::playerFlags240() {
    return requirePlayer("GS3DStuff::checkPickableProximity 0x2debbe (PlayerTest +240)").flags240();
}
bool RetailWorldGs3d::playerHasVehicle() {
    return requirePlayer("GS3DStuff::checkPickableProximity 0x2debcc (vt+0xbc getVehicle)").getVehicle() != nullptr;
}
RetailGs3dPoint RetailWorldGs3d::playerVehiclePosition() {
    auto vehicle = requirePlayer("GS3DStuff::checkPickableProximity 0x2debd8 (vt+0x1c getVehicle)").getVehicle();
    if (!vehicle)
        throw std::logic_error("GS3DStuff::checkPickableProximity 0x2debe2: PlayerTest::getVehicle 0x301231 answered "
                               "NULL on its second call (the original dereferences it).");
    return vehicle->getPosition();
}
RetailGs3dPoint RetailWorldGs3d::outerCenterCivilian() {
    return requireSpawnPoints("SpawnPoint::s_outterCenterCiv").centers().outerCivilian;
}
RetailGs3dPoint RetailWorldGs3d::outerCenterCar() {
    return requireSpawnPoints("SpawnPoint::s_outterCenterCar").centers().outerCar;
}
RetailGs3dObject RetailWorldGs3d::despawn(RetailGs3dObject object) {
    auto &level = levelObject(object, "GameObjectManager::despawn 0x316579");
    // OG-765, a deviation: 0x2dd1b0 asks whether the car is dead before 0x2dd29c asks whether it is the Player's, so a car
    // that burns (5 s, Vehicle::Update 0x313b01) is given back with the Player in it when the camera of a cutscene or a script's move puts
    // it far from the picture. Vehicle::OnDespawn 0x310f80 then takes the car from him and leaves flag 0x400 and the
    // vehicle's camera, which reads the scene that the car no longer has. The Player's car stays until he has left it.
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&level)) {
        auto *player = o.player ? o.player() : nullptr;
        if (player && player->carState().vehicle && player->objectWords().holds(player->carState().vehicle, vehicle)) {
            retailReportDeviation("GS3DStuff::checkForDespawn 0x2dd1b0", "a burning car far from the picture stays, because "
                                                                         "the Player sits in it");
            return object;
        }
    }
    auto &gom = requireGom("GS3DStuff::checkForDespawn 0x2dd194 (GameObjectManager::despawn)");
    return retailGameObjectDespawn(level, RetailDespawnOwners{o.lock, o.events(), o.tables, gom.lists(),
                                                              o.spawnPoints ? o.spawnPoints() : nullptr});
}
std::size_t RetailWorldGs3d::vehicleCount() { return o.vehicles.size(); }
RetailGs3dObject RetailWorldGs3d::vehicle(std::size_t index) { return &o.vehicles.at(index); }
std::size_t RetailWorldGs3d::pickableCount() { return o.pickables.size(); }
RetailGs3dObject RetailWorldGs3d::pickable(std::size_t index) {
    auto item = o.pickables.at(index).lock();
    if (!item)
        throw std::logic_error("GS3DStuff::checkPickableProximity: a pickable whose object was destroyed (the "
                               "original's Item* would dangle).");
    return item.get();
}
// Vehicle::isDoorClear(left, GS3DStuff::playerTest +184) 0x30a731 (checkVehicleProximity 0x2dc854 left /
// 0x2dc938 right) over the native RetailVehicle::isDoorClear (OG-273). +184 is the Player Character's
// collisionBody (its RetailCharacterPhysics body; NULL without one).
bool RetailWorldGs3d::isDoorClear(RetailGs3dObject vehicle, bool left) {
    const char *callee = left ? "GS3DStuff::checkVehicleProximity 0x2dc854 (Vehicle::isDoorClear 0x30a731, left)"
                              : "GS3DStuff::checkVehicleProximity 0x2dc938 (Vehicle::isDoorClear 0x30a731, right)";
    auto &v = vehicleObject(vehicle, callee);
    auto *physics = requirePlayer(callee).characterPhysics();
    return v.isDoorClear(left, physics ? physics->actor().body() : nullptr);
}
bool RetailWorldGs3d::hudIsNearShop() { return o.hud.isNearShop(); }
void RetailWorldGs3d::hudNearCar() { o.hud.nearCar(); }
void RetailWorldGs3d::hudNotNearCar() { o.hud.notNearCar(); }
bool RetailWorldGs3d::isInCinematic() { return o.inCinematic(); }

namespace {
// Item::pickup's callees over the canonical RetailItem (K27 RetailLevelObjectKinds). OG-490: the steps are the Item's
// own (OG-348: Item::isUsable / add / playPickupSound over its kinds host's RetailItemPickupHost).
struct ItemPickup final : RetailItemPickupCallees {
    RetailItem &item;
    explicit ItemPickup(RetailItem &value) : item(value) {}
    bool unlocked() override { return item.unlocked(); }          // 0x2fc12d
    bool isUsable() override { return item.isUsable(); }          // 0x2fc495 (Item::pickup 0x2fd008)
    void add() override { item.add(); }                           // 0x2fca3d (0x2fd012)
    void playPickupSound() override { item.playPickupSound(); }   // 0x2fcef9 (0x2fd018)
    void lock() override { item.lock(); }                         // 0x2fc67d
};
} // namespace

void retailItemPickup(RetailItem &item) {
    ItemPickup callees(item);
    retailItemPickup(callees);
}

void RetailWorldGs3d::pickup(RetailGs3dObject object) {
    auto *item = dynamic_cast<RetailItem *>(object);
    if (!item)
        throw std::logic_error("GS3DStuff::checkPickableProximity 0x2dece0: an s_type 15 pickable that is not an Item.");
    retailItemPickup(*item);
}

namespace {
// Vehicle::initializeDriver's callees over one RetailVehicle.
struct VehicleDriver final : RetailVehicleDriverCallees {
    RetailVehicle &vehicle;
    RetailGameObjectManager &gom;
    const RetailWorldGs3dOwners &o;
    VehicleDriver(RetailVehicle &v, RetailGameObjectManager &g, const RetailWorldGs3dOwners &owners)
        : vehicle(v), gom(g), o(owners) {}
    std::uint32_t flags344() override { return vehicle.vehicleFlags(); }
    bool hasName() override { return vehicle.name() != nullptr; }
    // OG-710: read after resetDriver's step only (0x30a8d6, 0x30a8e4); an NPC who left the car is released first.
    RetailGs3dObject driver() override {
        retailVehicleReleaseAbsentDriver(vehicle);
        return const_cast<RetailLevelObject *>(vehicle.driverObject());
    }
    std::int32_t driverMetatype() override { return vehicle.tuning().driverMetatype; }
    std::int32_t driverBehavior() override { return vehicle.tuning().driverBehavior; }
    RetailGs3dObject spawnNpcInVehicle(std::int32_t metatype, std::int32_t behavior) override {
        return &retailGameObjectManagerSpawnNpcInVehicle(gom, o.ai.owners().random, vehicle,
                                                         o.ai.owners().dependencies.npcVehicles, metatype, behavior);
    }
    void setDriver(RetailGs3dObject driver) override {
        auto *character = dynamic_cast<RetailCharacter *>(driver);
        if (driver && !character)
            throw std::logic_error("Vehicle::setDriver 0x308e49: a driver that is not a Character.");
        retailVehicleSetDriver(vehicle, character);
    }
    bool isPlayer(RetailGs3dObject driver) const {
        auto *player = o.player ? o.player() : nullptr;
        return player && static_cast<RetailGameObjectListEntity *>(player) == driver;
    }
    void positionInVehicle(RetailGs3dObject driver, bool left) override {
        if (isPlayer(driver)) {
            auto *host = o.playerHost ? o.playerHost() : nullptr;
            if (!host)
                throw std::logic_error("Character::positionInVehicle 0x2f4a79 (Vehicle::initializeDriver 0x30a8de): "
                                       "the Player's host before step 9.");
            host->positionInVehicle(left); // K04 RetailPlayerHost::positionInVehicle
            return;
        }
        // OG-649: the one NPC body of 0x2f4a79 (OG-326), over the driver's own Character +188.
        o.npcBindings.positionInVehicle(npcObject(driver, "Vehicle::initializeDriver 0x30a8de"), left);
    }
    void show(RetailGs3dObject driver) override {
        auto *character = dynamic_cast<RetailCharacter *>(driver);
        if (!character)
            throw std::logic_error("Vehicle::initializeDriver 0x30a8e4: a Vehicle +696 driver that is not a Character.");
        character->show(); // Character::show 0x2f4659 (OG-349); the Player returns after its scene and shadow
    }
};
} // namespace

void RetailWorldGs3d::initializeDriver(RetailPlayerObjectWord word) {
    constexpr const char *callee = "Vehicle::initializeDriver 0x30a8bd (GS3DStuff::s_vehicle)";
    auto &gom = requireGom(callee);
    // OG-255: s_vehicle is a Player object word (K06 door vehicle; the original holds the pointer).
    auto *vehicle = dynamic_cast<RetailVehicle *>(&requirePlayer(callee).objectWords().require(word, callee));
    if (!vehicle)
        throw std::logic_error("Vehicle::initializeDriver 0x30a8bd: GS3DStuff::s_vehicle (object word " +
                               std::to_string(word.id()) + ") is not a RetailVehicle.");
    VehicleDriver callees(*vehicle, gom, o);
    retailVehicleInitializeDriver(callees);
}

// ------------------------------------------------------------------ CollisionBodyDef (OG-279)
namespace {
struct StaticBodyProbe : b2Shape {
    using b2Shape::Create;
    using b2Shape::Destroy;
};
std::string collisionName(std::int32_t collision) {
    return "CollisionBodyDef " + std::to_string(collision);
}
} // namespace

RetailJumpSurfaceSequence &retailGs3dCreateStaticBodiesID() {
    static RetailJumpSurfaceSequence id; // .bss 0x4b6a8c, zero-initialised
    return id;
}

// GS3DStuff::CreateStaticBodies 0x2ddf79's body branch for every marker, in call order: the owner's
// getGameData (0x2de372) or new CollisionBodyDef + setGameData (0x2de568), then the bodyDefinitions /
// polygonDefinitions push_backs (0x2de386 / 0x2de392).
RetailGs3dCollisionBodies::RetailGs3dCollisionBodies(const RetailVisibilityWorld &city,
                                                     RetailJumpSurfaceSequence &id, b2World &physics)
    : world(physics) {
    if (city.collisionOwners < 0)
        throw std::logic_error("Negative CollisionBodyDef count.");
    defs.resize(static_cast<std::size_t>(city.collisionOwners));
    for (std::size_t m = 0; m < city.staticBodies.size(); ++m) {
        const auto &marker = city.staticBodies[m];
        auto &def = at(marker.collision);
        const auto identity = collisionName(marker.collision) + "/" + std::to_string(m) + "/" + marker.uid;
        def.fresh.push_back(marker.freshPlacement);
        // getMeshBuffer(0): getVertexCount 0x2a1679 is the SMesh's shared vertex count (positions), getPosition
        // 0x2a1785 indexes that shared stream and getIndices 0x2a1795 is buffer 0's (OG-279b).
        if (!marker.mesh || marker.mesh->positions.size() != 4 || marker.mesh->buffers.empty())
            throw std::runtime_error("GS3DStuff::CreateStaticBodies 0x2ddf79: marker " + identity +
                                     " has no four-vertex mesh buffer 0 (getMeshBuffer(0)->getPosition(0..3)).");
        if (marker.jump) {
            if (!def.jumps)
                def.jumps = std::make_unique<RetailJumpSurfaceCatalog>(id);
            RetailJumpSurfaceSource source;
            source.identity = identity;
            source.ownerIdentity = collisionName(marker.collision);
            source.uid = marker.uid;
            source.verticesCm = marker.mesh->positions;
            source.currentAbsolute = marker.current;
            source.placementAbsolute = marker.placement;
            // source.runtimeType: the marker passed CreateStaticBodies' getType test ('daem' / 'daes').
            if (!def.jumps->append(source))
                throw std::logic_error("RetailJumpSurfaceCatalog rejected CreateStaticBodies Jump marker " + identity);
            def.order.push_back(&def.jumps->definition(def.jumps->size() - 1));
        } else {
            const auto &indices = marker.mesh->buffers.front().indices;
            if (indices.size() < 6)
                throw std::runtime_error("GS3DStuff::CreateStaticBodies 0x2de456..0x2de4c2 reads getIndices()[3..5] "
                                         "past the index buffer of Plane marker " + identity + ".");
            RetailStaticPlaneSource source;
            source.identity = identity;
            for (std::size_t k = 0; k < 4; ++k)
                source.verticesCm[k] = marker.mesh->positions[k];
            source.indices345 = {indices[3], indices[4], indices[5]};
            source.currentAbsolute = marker.current;
            source.placementBox = marker.placementBox;
            def.planes.push_back(retailStaticPlaneDefinition(source));
            def.order.push_back(def.planes.back().get());
        }
    }
}

RetailGs3dCollisionBodies::~RetailGs3dCollisionBodies() {
    for (auto &def : defs)
        for (auto *body : def.bodies)
            world.DestroyBody(body);
}

RetailGs3dCollisionBodies::Def &RetailGs3dCollisionBodies::at(std::int32_t collision) {
    if (collision < 0 || static_cast<std::size_t>(collision) >= defs.size())
        throw std::out_of_range("GS3DStuff::updateVisibility 0x2dd7e1: " + collisionName(collision) +
                                " is not one of the city's CollisionBodyDefs.");
    return defs[static_cast<std::size_t>(collision)];
}
const RetailGs3dCollisionBodies::Def &RetailGs3dCollisionBodies::at(std::int32_t collision) const {
    return const_cast<RetailGs3dCollisionBodies *>(this)->at(collision);
}
std::size_t RetailGs3dCollisionBodies::definitions(std::int32_t collision) const {
    return at(collision).order.size();
}
// OG-279b: retailVisibilityCityWorld models every node's stored AbsoluteTransformation and the
// updateAbsolutePosition 0x273141 dirty flags from AddXRef onward (FindAMesh's updates included); a marker
// whose matrix or box still depends on a construction-time value (constructScene's own linking and
// flags, ISceneNode ctor 0x274215) is not reconstructed (VISIBILITY.md "OG-279b"). The retail city has
// none; the stop stays for any graph that would.
void RetailGs3dCollisionBodies::requireFresh(const Def &def, std::size_t index) const {
    if (!def.fresh.at(index))
        throw std::logic_error("GS3DStuff::CreateStaticBodies 0x2ddf79: " + def.order.at(index)->identity +
                               " reads a getAbsoluteTransformation / getTransformedBoundingBox value that rests on "
                               "a construction-time AbsoluteTransformation (constructScene, ISceneNode ctor 0x274215) "
                               "not recomputed by updateAbsolutePosition 0x273141 since; it is not reconstructed "
                               "(strict stop).");
}
bool RetailGs3dCollisionBodies::fresh(std::int32_t collision, std::size_t index) const {
    return at(collision).fresh.at(index);
}
const RetailJumpSurfaceDefinition &RetailGs3dCollisionBodies::definition(std::int32_t collision,
                                                                         std::size_t index) const {
    const auto &def = at(collision);
    requireFresh(def, index);
    return *def.order.at(index);
}
const std::vector<b2Body *> &RetailGs3dCollisionBodies::bodies(std::int32_t collision) const {
    return at(collision).bodies;
}

// GS3DStuff::updateVisibility 0x2ddd0e..0x2ddd72 (the pass sets the +0xd byte afterwards).
void RetailGs3dCollisionBodies::create(std::int32_t collision) {
    auto &def = at(collision);
    if (!def.bodies.empty())
        throw std::logic_error("GS3DStuff::updateVisibility 0x2ddd22: " + collisionName(collision) +
                               " is created while its bodies are live (its +0xd byte was clear).");
    for (std::size_t i = 0; i < def.order.size(); ++i)
        requireFresh(def, i);
    b2BlockAllocator allocator;
    for (const auto *entry : def.order) {
        auto *probe = StaticBodyProbe::Create(&entry->polygon, &allocator);
        if (!probe)
            throw std::runtime_error("Could not allocate the CreateStaticBodies polygon probe.");
        b2XForm transform;
        transform.position = entry->body.position;
        transform.R.Set(entry->body.angle);
        b2AABB bounds;
        probe->ComputeAABB(&bounds, transform);
        StaticBodyProbe::Destroy(probe, &allocator);
        if (!world.InRange(bounds))
            throw std::runtime_error("GS3DStuff::updateVisibility 0x2ddd48 b2Body::CreateShape: " + entry->identity +
                                     " is outside the world's proxy range.");
    }
    // OG-330 safety adaptation (like the range check above): every in-range shape takes one broad-phase proxy
    // (b2Body::CreateShape 0x3f0a11 -> b2Shape::CreateProxy 0x3ff27d -> b2BroadPhase::CreateProxy 0x3f1941;
    // b2World::CreateBody 0x3ffd3d takes none). The original's CreateProxy has no capacity check (asserts
    // compiled out): it pops m_freeProxy (+0x28014) unconditionally, and the ctor 0x3f1625 links a 1,024-entry
    // pool (b2_maxProxies, literal 0x3ff at 0x3f170c) ending in b2_nullProxy 0xffff, so a 1,025th proxy writes
    // through m_proxyPool[0xffff] (undefined behaviour). updateVisibility 0x2ddd3c / 0x2ddd48 creates the bodies
    // that CreateStaticBodies 0x2ddf79 defined without checking b2World::GetProxyCount 0x3ff941; the port stops
    // before any body instead.
    if (static_cast<std::size_t>(world.GetProxyCount()) + def.order.size() > static_cast<std::size_t>(b2_maxProxies))
        throw std::runtime_error("GS3DStuff::updateVisibility 0x2ddd48 b2Body::CreateShape: " + collisionName(collision) +
                                 " needs " + std::to_string(def.order.size()) + " broad-phase proxies with " +
                                 std::to_string(world.GetProxyCount()) + " live; b2BroadPhase::CreateProxy 0x3f1941 "
                                 "would index its pool with b2_nullProxy past b2_maxProxies (" +
                                 std::to_string(b2_maxProxies) + ") (strict stop).");
    for (const auto *entry : def.order) {
        auto *body = world.CreateBody(&entry->body); // 0x2ddd3c
        if (!body)
            throw std::logic_error("b2World::CreateBody 0x3ffd3d returned NULL (locked world) for " + entry->identity +
                                   "; the original dereferences it in CreateShape.");
        def.bodies.push_back(body);
        body->CreateShape(const_cast<b2PolygonDef *>(&entry->polygon)); // 0x2ddd48
    }
}

// GS3DStuff::updateVisibility 0x2dda52..0x2ddaf8 (the pass clears the +0xd byte).
void RetailGs3dCollisionBodies::destroy(std::int32_t collision) {
    auto &def = at(collision);
    for (auto *body : def.bodies)
        world.DestroyBody(body); // 0x2ddada
    def.bodies.clear();          // bodies->used = 0 (0x2ddaec)
}
