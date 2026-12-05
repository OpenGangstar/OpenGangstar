#include "world_host_gs3d.h"

// OG-272: see world_host_gs3d.h. Every body below is the retail ARM function of the same name
// (llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so); comments give the original addresses.
//
// Strict stops (callees with no native owner; each throws naming the original):
//   Vehicle::isDoorClear(bool, b2Body*) 0x30a731     checkVehicleProximity 0x2dc854 / 0x2dc938, for a
//                                                    Vehicle inside its +928 box (K09 / K06 doors, OG-273)
//   Item::isUsable 0x2fc495, Item::add 0x2fca3d,     Item::pickup 0x2fd008 / 0x2fd012 / 0x2fd018, for an
//   Item::playPickupSound 0x2fcef9                   unlocked s_type 15 Item inside the pickable box (K27)
//   Character::positionInVehicle(bool) 0x2f4a79      Vehicle::initializeDriver 0x30a8de with an NPC driver
//                                                    (the K19 RetailNpcCombatBindingHost row; the Player's
//                                                    is the K04 RetailPlayerHost row)
//   Character::show 0x2f4659 of the Player           Vehicle::initializeDriver 0x30a8e4 (an NPC's is the
//                                                    K21 dependency RetailWorldAiCharacterCallees::show)

#include "retail_character.h"
#include "retail_game_object_manager.h"
#include "retail_level_object.h"
#include "retail_level_object_kinds.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_spawn_point.h"
#include "retail_vehicle.h"
#include "world_host_ai.h"
#include "world_host_hud.h"
#include "world_host_npc.h"
#include "world_host_player.h"
#include "world_host_vehicle_attributes.h"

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
// The OG-140 name store's identity: GameObjectManager::GetGameObjectByName 0x315069 without respawn.
RetailGs3dObject RetailWorldGs3d::resolveName(const std::string &name) {
    return requireGom("GameObjectManager::GetGameObjectByName 0x315069").lists().getGameObjectByName(name, false);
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
bool RetailWorldGs3d::playerFieldIs(PlayerField field, RetailGs3dObject object) {
    auto &player = requirePlayer("GS3DStuff::checkForDespawn 0x2dd2a0 (PlayerTest +368 / +312 / +316)");
    const std::optional<std::string> &name = field == PlayerField::moveToTarget368  ? player.scriptState().moveToTarget
                                             : field == PlayerField::nearVehicle312 ? player.scriptState().nearVehicle
                                                                                    : player.lastUsedVehicle;
    if (!name)
        return false; // a NULL word never equals a list object
    if (resolveName(*name) == object)
        return true;
    const char *own = object ? object->name() : nullptr;
    if (own && *name == own)
        throw std::logic_error("GS3DStuff::checkForDespawn 0x2dd2a4: the Player's name store holds \"" + *name +
                               "\", which resolves to another object (the name store needs a unique name).");
    return false;
}
void RetailWorldGs3d::setPlayerNearVehicle(RetailGs3dObject object) {
    auto &player = requirePlayer("GS3DStuff::checkVehicleProximity (PlayerTest +312)");
    if (!object) {
        player.scriptState().nearVehicle.reset(); // 0x2dc8a4: +312 = 0
        return;
    }
    const char *name = object->name();
    if (!name)
        throw std::logic_error("GS3DStuff::checkVehicleProximity 0x2dc928: PlayerTest +312 = a Vehicle without a "
                               "LevelObject name (+28); the Player's +312 is the OG-140 name store.");
    if (resolveName(name) != object)
        throw std::logic_error(std::string("GS3DStuff::checkVehicleProximity 0x2dc928: the Vehicle name \"") + name +
                               "\" resolves to another object (the name store needs a unique name).");
    player.scriptState().nearVehicle = std::string(name);
}
RetailGs3dObject RetailWorldGs3d::playerMoveToTarget() {
    auto &player = requirePlayer("GS3DStuff::checkVehicleProximity 0x2dc8d6 (PlayerTest +368)");
    const auto &name = player.scriptState().moveToTarget;
    if (!name)
        return nullptr;
    auto *found = resolveName(*name);
    if (!found)
        throw std::logic_error("GS3DStuff::checkVehicleProximity 0x2dc8d6: PlayerTest +368 names \"" + *name +
                               "\", which no GameObjectManager object has (the original holds the pointer).");
    return found;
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
// Item::pickup's callees over the canonical RetailItem (K27 RetailLevelObjectKinds).
struct ItemPickup final : RetailItemPickupCallees {
    RetailItem &item;
    explicit ItemPickup(RetailItem &value) : item(value) {}
    bool unlocked() override { return item.unlocked(); } // 0x2fc12d
    bool isUsable() override {
        throw std::logic_error("Item::isUsable 0x2fc495 (Item::pickup 0x2fd008) has no native owner (K27 Item).");
    }
    void add() override { throw std::logic_error("Item::add 0x2fca3d (Item::pickup 0x2fd012) has no native owner (K27 Item)."); }
    void playPickupSound() override {
        throw std::logic_error("Item::playPickupSound 0x2fcef9 (Item::pickup 0x2fd018) has no native owner (K27 Item).");
    }
    void lock() override { item.lock(); } // 0x2fc67d
};
} // namespace

void RetailWorldGs3d::pickup(RetailGs3dObject object) {
    auto *item = dynamic_cast<RetailItem *>(object);
    if (!item)
        throw std::logic_error("GS3DStuff::checkPickableProximity 0x2dece0: an s_type 15 pickable that is not an Item.");
    ItemPickup callees(*item);
    retailItemPickup(callees);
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
    RetailGs3dObject driver() override { return const_cast<RetailLevelObject *>(vehicle.driverObject()); }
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
        throw std::logic_error("Character::positionInVehicle(bool) 0x2f4a79 (Vehicle::initializeDriver 0x30a8de) of an "
                               "NPC driver has no native owner (K19 RetailNpcCombatBindingHost::positionInVehicle).");
    }
    void show(RetailGs3dObject driver) override {
        if (auto *npc = dynamic_cast<RetailNpc *>(driver)) {
            o.ai.owners().dependencies.characters.show(*npc); // K17 Character::show 0x2f4659
            return;
        }
        throw std::logic_error("Character::show 0x2f4659 (Vehicle::initializeDriver 0x30a8e4) of a driver that is not "
                               "an NPC (the Player) has no native owner.");
    }
};
} // namespace

void RetailWorldGs3d::initializeDriver(const std::string &name) {
    auto &gom = requireGom("Vehicle::initializeDriver 0x30a8bd (GS3DStuff::s_vehicle)");
    auto *vehicle = dynamic_cast<RetailVehicle *>(gom.lists().getGameObjectByName(name, false));
    if (!vehicle)
        throw std::logic_error("Vehicle::initializeDriver 0x30a8bd: GS3DStuff::s_vehicle \"" + name +
                               "\" names no RetailVehicle of the GameObjectManager (the original holds the pointer).");
    VehicleDriver callees(*vehicle, gom, o);
    retailVehicleInitializeDriver(callees);
}
