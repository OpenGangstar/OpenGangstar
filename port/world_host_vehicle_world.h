#pragma once

// OG-198 (HOST_INVENTORY.md cluster K10): RetailWorldVehicleWorld, the vehicle player / mission /
// event part of the world hosts: the RetailVehicleHost callees of Vehicle::UpdatePhysic 0x30d6c9 /
// Update 0x313b01 / explode 0x3130a1 / _processAIFlags 0x312081 / isDrivenByPlayer /
// immobilize 0x30a231 that read the Player's statistics, the ScriptManager, the EventManager, the
// Explosion statics and the AI target. RetailWorldSession composes it (vehicleWorld()). The K08
// RetailVehicleHost facade (no production file yet; the rig facades of the tests) forwards each
// override of the same name to this part, as it forwards the K08 / K09 rows to
// RetailWorldVehicleScene / RetailWorldVehiclePhysics. See VEHICLE.md "OG-198".
//
// Ported here (no native owner before OG-198; the five PlayerTest words are RetailPlayerObject's
// statDistanceDriven / statDriftDistance / statJumpDistance, +472 / +476 / +480):
//   driftFinished            PlayerTest::driftFinished 0x301821
//   jumpFinished             PlayerTest::jumpFinished 0x3017ed
//   addDistanceDriven        PlayerTest::addDistanceDriven 0x301855
//   addCurrentDriftDistance  PlayerTest::addCurrentDriftDistance 0x300e2d
//   addCurrentJumpDistance   PlayerTest::addCurrentJumpDistance 0x300e4d
//   killPlayer               explode 0x31333e / Update 0x314a88: GetPlayer() +0xe0 (Character health) = 0
//   objectSpeed              LevelObject vt+0x58: LevelObject::GetSpeed 0x2f1431 (0.0f) for every class
//                            but Vehicle, whose Vehicle::GetSpeed 0x307ba5 is RetailVehicle::getSpeedKmh
// Native owners:
//   the K13 AchievementManager (recordDrift 0x345a31 / recordJump 0x345871 / recordKmDriven
//     0x345ab5)               the session's RetailAchievementState
//   raiseVehicleEvent        the session's EventManager (EvNPCVehicle 19 {type +8, vehicle +12})
//   taggedKilled / blockingCommandsSkipped   the session's ScriptManager state (RetailScriptVm::
//                            taggedKilled 0x33cfed / areBlockingCommandsSkipped 0x33d03d)
//   drawExplosion / applyExplosionDamage     retailDrawExplosion / retailApplyExplosionDamage over the
//                            session's Explosion statics (RetailExplosionGlobals)
//   randomizerRand           the application's irr::os::Randomizer (RetailIrrlichtRandomizer::rand 0x1e07ed)
//   playerUnknown312 / playerUnknown372   the K21 RetailWorldAiWorld rows of the same PlayerTest words
//                            (RetailPlayerScriptState::nearVehicle -> K04 vehicleObject; RetailPlayer::carState)
// Other clusters' callees are constructor dependencies: the K15 RetailExplosionHost (the Explosion
// bodies' scene / Box2D / LevelObject operations) and LevelObject::canSeeLevelObject 0x317381, the
// K21 owner's RetailWorldAiSight dependency (its PhysicAttributes::IntersectSegmentWithHeightMap
// 0x31da29 is unported).

#include "retail_vehicle.h"

#include <cstdint>
#include <functional>

class RetailAchievementState;
class RetailEventManager;
class RetailExplosionHost;
class RetailIrrlichtRandomizer;
class RetailPlayerObject;
class RetailScriptVm;
class RetailWorldAi;
struct RetailExplosionGlobals;

struct RetailWorldVehicleWorldOwners {
    // PlayerTest::GetPlayer 0x300dc9: GS3DStuff::playerTest (NULL before GS3DStuff::load step 9).
    std::function<RetailPlayerObject *()> player;
    // AchievementManager (K13): the session's one RetailAchievementState (built after the loader).
    std::function<RetailAchievementState &()> achievements;
    // Application::GetInstance() +0x38: the session's EventManager (RetailSessionHost::events).
    std::function<RetailEventManager &()> events;
    // ScriptManager::getInstance(): the session host's ScriptManager state (RetailScriptVm), NULL until
    // GS3DStuff::load's loadScript builds the Script table.
    std::function<RetailScriptVm *()> scriptManager;
    RetailExplosionGlobals &explosion;    // Explosion::s_explosion / s_cameraShakeTimer (the session's)
    RetailExplosionHost &explosionHost;   // K15: the Explosion bodies' callees
    RetailWorldAi &ai;                    // K21: the AI target reads and the LevelObject sight dependency
    RetailIrrlichtRandomizer &randomizer; // the application's irr::os::Randomizer
};

class RetailWorldVehicleWorld {
  public:
    explicit RetailWorldVehicleWorld(const RetailWorldVehicleWorldOwners &);
    RetailWorldVehicleWorld(const RetailWorldVehicleWorld &) = delete;
    RetailWorldVehicleWorld &operator=(const RetailWorldVehicleWorld &) = delete;

    // ---- PlayerTest statistics (every original call is GetPlayer()->...; no Player throws)
    // 0x301821: m = +476 / 100 (__aeabi_idiv); m > 0 -> AchievementManager::recordDrift(m); +476 = 0.
    void driftFinished();
    // 0x3017ed: m = +480 / 100; m > 0 -> AchievementManager::recordJump(m); +480 = 0.
    void jumpFinished();
    // 0x301855: +472 = f2iz(i2f(+472) + d); > 99999 -> +472 = 0, AchievementManager::recordKmDriven().
    void addDistanceDriven(float distance);
    void addCurrentDriftDistance(float distance); // 0x300e2d: +476 = f2iz(i2f(+476) + d)
    void addCurrentJumpDistance(float distance);  // 0x300e4d: +480 = f2iz(i2f(+480) + d)
    // explode 0x31333e / Update 0x314a88: PlayerTest::GetPlayer() +0xe0 (Character +220 health) = 0.
    void killPlayer();

    // ---- EventManager / ScriptManager
    // EventManager::raise 0x35494d of EvNPCVehicle {id 0x13, type +8, vehicle +12} (cleanupTargetDetection
    // 0x310881, _processAIFlags): synchronous dispatch to the AI controllers.
    void raiseVehicleEvent(RetailVehicle &, std::int32_t type);
    // ScriptManager::taggedKilled 0x33cfed: +0x60 > 0 -> --+0x60. No ScriptManager state throws (the
    // tag bit it answers is set only by a loaded script's TagForKill).
    void taggedKilled();
    // ScriptManager::areBlockingCommandsSkipped 0x33d03d: +0x14 > 0. Before loadScript the
    // ScriptManager's +0x14 is its constructor's 0 (false).
    bool blockingCommandsSkipped();

    // ---- Explosion
    // Explosion::drawExplosion 0x32f6dd (the size argument is never read).
    void drawExplosion(const RetailVehiclePoint &position, const RetailVehiclePoint &size);
    // Explosion::applyExplosionDamage 0x32f769 with the vehicle as its source.
    void applyExplosionDamage(RetailVehicle &, const RetailVehiclePoint &position, float radius, std::int32_t damage);

    // ---- the AI target
    // LevelObject::canSeeLevelObject 0x317381 (the K21 sight dependency).
    bool canSeeLevelObject(RetailVehicle &, RetailLevelObject &target, RetailVehiclePoint &point);
    float objectSpeed(RetailLevelObject &); // LevelObject vt+0x58 GetSpeed
    std::int32_t randomizerRand();          // irr::os::Randomizer::rand 0x1e07ed
    const RetailLevelObject *playerUnknown312(); // PlayerTest +312 (the K21 world row)
    bool playerUnknown372();                     // PlayerTest +372 != 0 (the K21 world row)

  private:
    RetailPlayerObject &requirePlayer(const char *caller);
    RetailWorldVehicleWorldOwners o;
};
