#pragma once

// OG-424: the parts of Vehicle::explode 0x3130a1 (retail_vehicle_explosion.h) that reach other objects, for the
// production mission car (the CityPlayback car, vulkan.cpp CityMissionCarExplosion), which has no RetailVehicle:
//  * its Vehicle +344 word (the highlight344 / stopSiren / cleanupTargetDetection gates);
//  * Explosion::applyExplosionDamage 0x32f769 (0x31325a: radius 700, damage 800, source the car) over the
//    CityRender LevelObjects (retail_weapon_effects.cpp retailApplyExplosionDamage, the one body), with the
//    victims' applyDamage (vt+0x84) and NPC::notifyAttacked's EvNPC raise.
//
// Original evidence (llvm-objdump --mcpu=arm1136jf-s, libsanangeles.so):
//  * Vehicle +344: Vehicle(int) 0x30a955 stores 0x800000 (0x30aa58..0x30aa5e). The only writers of the bits explode reads are
//    Vehicle::rent 0x308129 (bit 16, 0x10000; called only by PlayerTest::setLastUsedVehicle 0x301ee4 with
//    false, rent(true) only by Menus::ServiceCarRental::Update), Vehicle::playSiren 0x312021 (bit 27; called only
//    from Vehicle::_processAIFlags) and Vehicle::_processAIFlags 0x312081 (bit 14; called only from
//    Vehicle::Update 0x313db8). A scan of 0x2f0000..0x360000 for +344 accesses with those masks (immediate and
//    literal-pool forms) finds no other writer (OG-424 notes).
//  * Explosion::applyExplosionDamage 0x32f769: b2World::Query 0x32f7e4 over (position -/+ radius) / 100 with
//    100 shapes, then per owner (skipping NULL and the source) applyDamage vt+0x84 at 0x32f81c with
//    (amount, NULL, true) (`movs r2, #0x0; movs r3, #0x1`).
//  * PlayerTest::applyDamage 0x30142d: CControlManager::exitSniping(!isInCinematic) 0x32d45c (returns unless
//    the current handler is the SniperControlHandler, +0 == +0xc); the +382 byte (written only by
//    PlayerTest(b2World*) 0x3037d4..0x3037de); seated (+0xf0 bit 0x400 with +0xc0) the vehicle's applyDamage
//    and AchievementManager::recordDamage; else the armor (only when the bool argument is 0) and +0xe0 -= amount.
//    OG-426: the seated branch is 0x30146a..0x301470 (`ldr r3, [r5, #0xf0]; lsls r2, r3, #0x15; bmi`), then
//    0x3014a8..0x3014ae (+0xc0 NULL -> the on-foot branch), 0x3014b0..0x3014bc (+0xc0's vt+0x84 with (amount,
//    source, bool): Vehicle::applyDamage 0x30a2e1, the Vehicle vtable's +0x84) and 0x3014be..0x3014c6
//    (AchievementManager::recordDamage 0x345881(amount): Stat::getValue, setMaxStat(18, amount), getValue). No
//    store to +0xe0 on this branch.
//  * Vehicle::applyDamage 0x30a2e1: +4 bit 2 (0x30a2e8 lsls #0x1d) or the driver (+0x2b8) == PlayerTest::GetPlayer()
//    + 4 (0x30a2f8..0x30a30a) -> health (+0x398) -= amount, unclamped.
//  * The seated PlayerTest's body (OG-426): Character::removeCollisions 0x2f2b69 only zeroes the shapes' filters
//    (Refilter), so the circle stays in the broad phase and b2World::Query (which ignores filters) still returns
//    it. Nothing moves it while the player drives: SetPosition / SetXForm run only at the door placement
//    (updateCarInteraction +372 1), positionInVehicle (the entry's anims 2 / 4 and the exits) and the exits'
//    SetXForm (+372 9 / 14), and PlayerTest::Update 0x304ec9 skips updateAnim (the body's root-motion
//    velocity) while +0xf0 bit 0x800 (hideMesh, set by PlayerTest::startDriving 0x303ab9) is set. The body
//    stays where the player got in.
//  * NPC::applyDamage 0x2fed91: +4 bit 2 -> +0xdc -= amount, NPC::notifyAttacked 0x2fed45: SetTarget (vt+0xdc)
//    only for a non-NULL source, then EventManager::raise 0x35494d of EvNPC {id 0x10, +8 = 9, +12 = this}.
//  * EvNPC (16) receivers (every EventManager::attach call site, 39 in all): WantedLevelManager() (onEvent
//    0x343141), MissionConditionStayBetween (onEvent 0x337d5c: +8 == 9 and +12 == its target ->
//    targetRemoved), and the Civ / Cop / Guard NPC controllers (NPCController::onEvent 0x34228d: only the event
//    of their own NPC).
//
// Bodies: a Character's body is one circle of radius 0.5 m at its position / 100 (PlayerTest(b2World*)
// 0x303701, NPC: RetailActorPhysics::initializeBody). The query runs b2World::Query on a scratch
// PhysicAttributes::s_world (InitWorld's bounds, RetailPhysicAttributesWorld) holding those circles, so the
// broad phase (Box2D 2.0.1's quantised AABBs) decides membership; the shape order follows the scratch
// creation order (player, then the victims in the given order), not the original level's proxy order: the
// victims of one explosion change only their own state, so the order is not observable here.
//
// OG-427: the ambient victims. A SpawnPoint pedestrian with its CityRender body (CityCharacterBody) and every Vehicle of
// the CityRender world other than the source (the traffic, the race rival, the Cooper) are queried in that world
// itself (RetailCityExplosionWorldQuery: the same b2World::Query box over PhysicAttributes::s_world, each Vehicle once
// per shape); a pedestrian takes NPC::applyDamage 0x2fed91 (+4 bit 2: +0xdc -= amount, then notifyAttacked(NULL): EvNPC
// 9; its NPC::Update's Character::Update death test then runs NPC::die), a Vehicle its Vehicle::applyDamage 0x30a2e1.
// A car the blast leaves dead (+0x398 <= 0) is Vehicle::isDead; OG-509: its own Vehicle::Update dead timer explodes it
// after 5000 ms (0x313b01, `hasNode(repairLight) && isDead()`; VEHICLE.md "OG-509"), with this same applyExplosionDamage.

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// Vehicle(int) 0x30a955: the whole +344 word.
inline constexpr std::uint32_t retailVehicleCtorFlags344 = 0x800000u;
inline constexpr std::uint32_t retailVehicleRentedFlag344 = 0x10000u;         // bit 16 (Vehicle::rent)
inline constexpr std::uint32_t retailVehicleTargetDetectedFlag344 = 0x4000u;  // bit 14 (_processAIFlags)
inline constexpr std::uint32_t retailVehicleSirenFlag344 = 0x8000000u;        // bit 27 (playSiren)

// OG-689: the words of a Character getting into or out of a car (+236 bit 0x10000) that 0x32f8fe..0x32f93c read and write
// when the damage leaves it dead: it is hidden where it is, half in the car. Character::die 0x2f2d95 runs later, in its
// own Character::Update 0x2f405d.
struct RetailCityExplosionInVehicle {
    std::uint32_t* flags4 = nullptr;             // LevelObject +4: bit 2 (value 2) cleared, 0x32f8fe..0x32f906
    std::function<void(bool)> setSceneVisible;   // +16's vt+0x50 setVisible(false), 0x32f90c..0x32f912
    std::function<void(bool)> setShadowVisible;  // +176's vt+0x50 setVisible(false), 0x32f914..0x32f91e
    std::function<bool()> lockTarget;            // Lock::getInstance() 0x2fd1cd: +4 == this, 0x32f92a..0x32f932
    std::function<void()> clearLockTarget;       // Lock::setTarget(NULL) 0x2fd205, 0x32f936..0x32f93c
    bool bound() const { return flags4 && setSceneVisible && setShadowVisible && lockTarget && clearLockTarget; }
};

// One CityRender LevelObject an explosion can reach.
struct RetailCityExplosionVictim {
    enum class Kind : std::uint8_t {
        player,     // PlayerTest (LevelObject::s_type[254] = 8)
        npc,        // a script NPC (category 5): a CityPlayback fight opponent
        // an ambient SpawnPoint NPC (category 5). OG-427: with `worldBody` its body is in the CityRender world and
        // NPC::applyDamage 0x2fed91 applies to `health`; without one it has no CityRender health word (a stop).
        pedestrian,
        // any Vehicle other than the source (category 3). OG-427: with `worldBody` its Box2D bodies are in the CityRender
        // world and `vehicleApplyDamage` is its Vehicle::applyDamage 0x30a2e1; without one it has no CityRender bodies.
        vehicle,
    };
    Kind kind = Kind::npc;
    std::string name;
    // The body's position (its circle's centre * 100). OG-426: for a seated player, where its body stays while
    // it drives (where it got in, not the vehicle's position).
    std::array<float, 3> position{};
    std::int32_t* health = nullptr; // player: PlayerTest +0xe0; npc: Character +0xdc
    std::uint32_t flags4 = 0;       // npc: LevelObject +4
    std::uint32_t flags240 = 0;     // npc: Character +236
    // OG-689: npc / pedestrian with +236 bit 0x10000 (a police car's crew during its exit clip: Character::
    // getOutOfVehicle 0x2f4ead sets it, exitVehicle 0x2f6001 clears it): the rows of the dead-in-vehicle branch.
    RetailCityExplosionInVehicle inVehicle;
    std::int32_t npcCategory = 0;   // npc: NPC +428
    // player: PlayerTest +0xf0 bit 0x400 with a vehicle (+0xc0): PlayerTest::applyDamage's seated branch (OG-426:
    // the receivers' vehicleApplyDamage and recordDamage, no +0xe0 store).
    bool seated = false;
    // The health word holds a dead object as 0 (CityPlayback's representation: CityPlayback::playerHealth and
    // CityFightOpponent::health are written clamped at 0 by every writer and read as dead at == 0). The
    // original's unclamped store (+0xe0 / +0xdc -= amount) is then written as max(health - amount, 0): the same
    // value while it stays positive, and a dead object stays dead.
    bool zeroIsDead = false;
    // OG-427: the victim's Box2D shapes are in the CityRender world (PhysicAttributes::s_world), so the world query
    // (RetailCityExplosionWorldQuery) returns them, not the scratch circles; a pedestrian (its Character body) or a
    // Vehicle (its hull, caps and collision bodies) only.
    bool worldBody = false;
    // OG-427: the caller's identity of a world-body victim (its world query matches shapes to victims by it).
    const void* identity = nullptr;
    // OG-427: a world pedestrian's NPC::notifyAttacked 0x2fed45 with a NULL source: no SetTarget (0x2fed4e), then
    // EventManager::raise 0x35494d of EvNPC {16, 9, this} to every receiver of the application EventManager.
    // OG-509 review: a live script NPC's (npc, +4 bit 2) as well: the raise through the AIManager's EventManager reaches
    // the WantedLevelManager and its own NPC controller (NPCController::onEvent 0x34228d); the StayBetween conditions
    // take it from the receivers.
    std::function<void()> notifyAttacked;
    // OG-427: a world Vehicle's vt+0x84 Vehicle::applyDamage 0x30a2e1 with (amount, NULL, true): +4 bit 2 or a driver
    // that is GetPlayer() + 4, then health (+0x398) -= amount, unclamped (the Vehicle's own test and store).
    // OG-509 review: also a CityRender car pose's whose Vehicle CityRender has not built (vehicleShapes).
    std::function<void(std::int32_t amount)> vehicleApplyDamage;
    // OG-509 review: a Vehicle without `worldBody` (a CityRender car pose whose Vehicle CityRender builds only later: the
    // CityPlayback car before its first drive, the Cooper before its chase): how many of the shapes Vehicle::CreateBody
    // 0x30fac9 gives it at its pose b2World::Query 0x32f7e4 returns for the box (lower, upper, in metres; the caller
    // builds them in a scratch world). Empty: such a Vehicle within reach stops the explosion (OG-424).
    std::function<std::size_t(float lowerX, float lowerY, float upperX, float upperY)> vehicleShapes;
};

// OG-427: b2World::Query 0x32f7e4 of the CityRender world over the box (lower, upper, in metres), for the victims with
// `worldBody`: one victim index per returned shape, in the world's query order (the 100-shape array, 0x32f7e4's count;
// shapes without PhysicsBodyData or owner, the source's and the scratch victims' own bodies left out).
using RetailCityExplosionWorldQuery =
    std::function<std::vector<std::size_t>(float lowerX, float lowerY, float upperX, float upperY)>;

// The EvNPC (16) receivers that exist on the CityRender path, and (OG-426) the callees of PlayerTest::applyDamage's
// seated branch.
struct RetailCityExplosionReceivers {
    // WantedLevelManager::onEvent 0x343141 with EvNPC (+8 word, the NPC's +428 category).
    std::function<void(std::int32_t word8, std::int32_t npcCategory)> wantedLevelManager;
    // MissionConditionStayBetween::onEvent 0x337d5c for the NPC (RetailMissionConditions::targetRemoved).
    std::function<void(std::string_view npc)> stayBetween;
    // OG-426: the seated player's vehicle (PlayerTest +0xc0) vt+0x84, Vehicle::applyDamage 0x30a2e1, with
    // (amount, NULL, true). Needed only when the query returns a seated player.
    std::function<void(std::int32_t amount)> vehicleApplyDamage;
    // OG-426: AchievementManager::recordDamage 0x345881 (setMaxStat(18, amount)). Needed only with a seated player.
    std::function<void(std::int32_t amount)> recordDamage;
};

// The margin around the query box inside which a Vehicle victim stops the explosion: a Vehicle's Box2D bodies
// (hull, caps, sensor and the two collision bodies, Vehicle::CreateBody) are not kept by CityRender, so any
// Vehicle whose position is this close to the box could be returned by the query. OG-477: except a Vehicle at or beyond
// the radius from the source, whose amount is 0 (Vehicle::applyDamage then changes nothing): it is no victim.
inline constexpr float retailCityExplosionVehicleReachCm = 1000.0f;

// b2World::Query 0x32f7e4 of Explosion::applyExplosionDamage over the victims' Character circles. Returns the
// victims the query returns, in query order. Throws RetailScriptError "unbound host: Explosion::
// applyExplosionDamage 0x0032f769 (...)" for a Vehicle within reach (no CityRender body). OG-426: a seated
// player's circle is at its body's position like any other Character's.
// OG-427: then the `worldBody` victims `world` returns (one entry per shape: a Vehicle with three bodies in the box
// is returned, and damaged, once per shape, as the original's loop over the shape array). The scratch victims come
// first: each victim's damage changes only its own words and raises (EvNPC 9 of an NPC victim; a Vehicle raises
// nothing), so the order between a scratch victim and a world victim is not observable. Victims with `worldBody` and
// no `world` throw std::logic_error.
// OG-509 review: a Vehicle without `worldBody` but with `vehicleShapes` (harmed: inside the radius) is returned once per
// shape that count gives, after the scratch Characters (the same order argument).
std::vector<std::size_t> retailCityExplosionQuery(const std::vector<RetailCityExplosionVictim>& victims,
                                                  const std::array<float, 3>& position, float radius,
                                                  const RetailCityExplosionWorldQuery& world = {});

// Every victim the query returns must have a native owner of what applyExplosionDamage does to it; otherwise
// this throws RetailScriptError naming the victim and the original function, before anything is applied:
//  * a pedestrian without `worldBody` (no CityRender health word for NPC::applyDamage 0x2fed91); OG-427: a world
//    pedestrian without its health word or (with +4 bit 2) its notifyAttacked is a std::logic_error;
//  * OG-427: a world Vehicle without its vehicleApplyDamage (std::logic_error);
//  * OG-509 review: a live NPC whose +4 has bit 2 without its notifyAttacked (std::logic_error: its EvNPC 9 reaches its
//    own NPC controller, NPCController::onEvent 0x34228d; a dead NPC's controller is gone: AIManager::onEvent 0x340741
//    removes it at EvNPCDeath, so the receivers take a dead one's);
//  * OG-509 review: a Vehicle without `worldBody` whose vehicleShapes is bound but not its vehicleApplyDamage
//    (std::logic_error);
//  * OG-689: an NPC or pedestrian whose +236 has bit 0x10000 without its `inVehicle` rows (std::logic_error). With them it
//    is no stop: it takes the damage like any other, and 0x32f8fe..0x32f93c hides it when the damage leaves it dead.
// The original has no such step. What is left here is a check of the caller's bindings, not of the game's state, so that a
// missing binding never leaves half an explosion behind.
void retailCityExplosionPreflight(const std::vector<RetailCityExplosionVictim>& victims,
                                  const std::array<float, 3>& position, float radius,
                                  const RetailCityExplosionWorldQuery& world = {});

// Explosion::applyExplosionDamage 0x32f769 (retailApplyExplosionDamage) of a source at sourcePosition over the
// victims, after retailCityExplosionPreflight (run here first). A seated player in the query needs the
// receivers' vehicleApplyDamage and recordDamage (std::logic_error before anything is applied otherwise).
void retailCityApplyExplosionDamage(std::vector<RetailCityExplosionVictim>& victims,
                                    const RetailCityExplosionReceivers& receivers,
                                    const std::array<float, 3>& sourcePosition, float radius, std::int32_t damage,
                                    const RetailCityExplosionWorldQuery& world = {});
