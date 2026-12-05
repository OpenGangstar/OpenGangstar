#include "world_host_vehicle_world.h"

#include "retail_achievements.h"
#include "retail_ai.h"
#include "retail_events.h"
#include "retail_player_object.h"
#include "retail_randomizer.h"
#include "retail_script_vm.h"
#include "retail_weapon_effects.h"
#include "world_host_ai.h"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
// libgcc __aeabi_f2iz: truncation toward zero; NaN gives 0 and out-of-range values saturate.
std::int32_t f2iz(float value) {
    if (std::isnan(value))
        return 0;
    if (value >= 2147483648.0f)
        return std::numeric_limits<std::int32_t>::max();
    if (value <= -2147483648.0f)
        return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(value);
}

// The shared add body of 0x301855 / 0x300e2d / 0x300e4d: __aeabi_i2f, __aeabi_fadd, __aeabi_f2iz.
std::int32_t addDistance(std::int32_t word, float distance) {
    return f2iz(static_cast<float>(word) + distance);
}

// __aeabi_idiv(word, 100): C truncating division (no division by zero is possible).
std::int32_t metres(std::int32_t word) { return word / 100; }
} // namespace

RetailWorldVehicleWorld::RetailWorldVehicleWorld(const RetailWorldVehicleWorldOwners &owners) : o(owners) {
    if (!o.player || !o.achievements || !o.events || !o.scriptManager)
        throw std::invalid_argument("RetailWorldVehicleWorld needs the Player, AchievementManager, EventManager and "
                                    "ScriptManager owners.");
}

RetailPlayerObject &RetailWorldVehicleWorld::requirePlayer(const char *caller) {
    auto *player = o.player();
    if (!player)
        throw std::logic_error(std::string(caller) + " on PlayerTest::GetPlayer() 0x300dc9 before GS3DStuff::load step 9 "
                                                     "created the Player (the original dereferences NULL).");
    return *player;
}

// ---------------------------------------------------------------- PlayerTest statistics
void RetailWorldVehicleWorld::driftFinished() {
    auto &player = requirePlayer("PlayerTest::driftFinished 0x301821");
    const auto value = metres(player.statDriftDistance); // ldr [r0, #0x1dc]; __aeabi_idiv(+476, 100)
    if (value > 0)
        o.achievements().recordDrift(value); // AchievementManager::recordDrift 0x345a31
    player.statDriftDistance = 0;
}

void RetailWorldVehicleWorld::jumpFinished() {
    auto &player = requirePlayer("PlayerTest::jumpFinished 0x3017ed");
    const auto value = metres(player.statJumpDistance); // __aeabi_idiv(+480, 100)
    if (value > 0)
        o.achievements().recordJump(value); // AchievementManager::recordJump 0x345871 (setMaxStat(16))
    player.statJumpDistance = 0;
}

void RetailWorldVehicleWorld::addDistanceDriven(float distance) {
    auto &player = requirePlayer("PlayerTest::addDistanceDriven 0x301855");
    player.statDistanceDriven = addDistance(player.statDistanceDriven, distance); // str [r5, #0x1d8]
    if (player.statDistanceDriven > 99999) { // cmp r0, 0x1869f; ble
        player.statDistanceDriven = 0;
        o.achievements().recordKilometerDriven(); // AchievementManager::recordKmDriven 0x345ab5 (incrementStat(17, 1))
    }
}

void RetailWorldVehicleWorld::addCurrentDriftDistance(float distance) {
    auto &player = requirePlayer("PlayerTest::addCurrentDriftDistance 0x300e2d");
    player.statDriftDistance = addDistance(player.statDriftDistance, distance);
}

void RetailWorldVehicleWorld::addCurrentJumpDistance(float distance) {
    auto &player = requirePlayer("PlayerTest::addCurrentJumpDistance 0x300e4d");
    player.statJumpDistance = addDistance(player.statJumpDistance, distance);
}

void RetailWorldVehicleWorld::killPlayer() {
    // explode 0x31333e / Update 0x314a88: str 0, [GetPlayer(), #0xe0] (PlayerTest +224, the health
    // word of its Character at +4). No other word is written (no death event, no achievement).
    requirePlayer("Vehicle::explode / Update GetPlayer()->health = 0").setHealth(0);
}

// ---------------------------------------------------------------- EventManager / ScriptManager
void RetailWorldVehicleWorld::raiseVehicleEvent(RetailVehicle &vehicle, std::int32_t type) {
    // EvNPCVehicle {vtable + 8, id 0x13 (+4), type (+8), vehicle (+12)} on the stack, raised, then its D1.
    o.events().raise(RetailAiEvent(19, type, &vehicle));
}

void RetailWorldVehicleWorld::taggedKilled() {
    auto *scripts = o.scriptManager();
    if (!scripts)
        throw std::logic_error("ScriptManager::taggedKilled 0x33cfed before loadScript built the ScriptManager state "
                               "(a vehicle's tag bit comes from a loaded script's TagForKill).");
    scripts->taggedKilled(); // +0x60 > 0 -> --+0x60
}

bool RetailWorldVehicleWorld::blockingCommandsSkipped() {
    // +0x14 > 0. The ScriptManager constructor's +0x14 is 0 and only the loaded Script table's
    // skipBlockingCommands raises it, so the state before loadScript answers false.
    const auto *scripts = o.scriptManager();
    return scripts ? scripts->areBlockingCommandsSkipped() : false;
}

// ---------------------------------------------------------------- Explosion
void RetailWorldVehicleWorld::drawExplosion(const RetailVehiclePoint &position, const RetailVehiclePoint &) {
    // 0x32f6dd keeps only r0 (the position): loadExplosion, s_explosion vt+0x50 / vt+0xb4 / vt+0xd0,
    // SetMaterialFlag(2, false), the first animator's timeline restart, s_cameraShakeTimer = 1000.
    retailDrawExplosion(o.explosion, o.explosionHost, position);
}

void RetailWorldVehicleWorld::applyExplosionDamage(RetailVehicle &vehicle, const RetailVehiclePoint &position,
                                                   float radius, std::int32_t damage) {
    retailApplyExplosionDamage(o.explosionHost, &vehicle, position, radius, damage);
}

// ---------------------------------------------------------------- the AI target
bool RetailWorldVehicleWorld::canSeeLevelObject(RetailVehicle &vehicle, RetailLevelObject &target,
                                                RetailVehiclePoint &point) {
    return o.ai.owners().dependencies.sight.canSeeLevelObject(vehicle, target, point);
}

float RetailWorldVehicleWorld::objectSpeed(RetailLevelObject &object) {
    // vt+0x58: Vehicle::GetSpeed 0x307ba5 (+976 / 1000.0f * 3600.0f) is the only override of
    // LevelObject::GetSpeed 0x2f1431 (`return 0.0f`) in the LevelObject vtables.
    if (const auto *vehicle = dynamic_cast<const RetailVehicle *>(&object))
        return vehicle->getSpeedKmh();
    return 0.0f;
}

std::int32_t RetailWorldVehicleWorld::randomizerRand() { return o.randomizer.rand(); }

const RetailLevelObject *RetailWorldVehicleWorld::playerUnknown312() { return o.ai.world().playerUnknown312(); }

bool RetailWorldVehicleWorld::playerUnknown372() { return o.ai.world().playerUnknown372(); }
