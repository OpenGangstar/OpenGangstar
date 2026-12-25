#pragma once

#include "bres_animation.h"
#include "bres_scene.h"
#include "bres_texture.h"
#include "game_assets.h"
#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_text.h"
#include "script_program.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

class FileSystemBase;

struct CitySpawnNeighbor {
    std::array<float, 3> position;
    int32_t objectType;
    uint32_t flags;
};

// OG-659: the one conversion between an authored rotation and a CityRender pose. An authored yaw t (degrees: a level
// record's or a marker's third rotation int, or a scene quaternion's Z angle) faces (-sin t, -cos t): SetRotation's
// quaternion::set 0x2185c9 drawn through getMatrix_transposed 0x1c7f4d (LevelObject::GetFront 0x31782d,
// Transformation::GetFront 0x30794d). A pose yaw y (CityPlayerPose, CityVehiclePose, CityTrafficObstacle and every
// atan2(dx, -dy) heading) faces (sin y, -cos y). So y = -t. Every field named rotationDegrees / targetRotationDegrees
// and every record's `rotation` holds authored degrees, never a pose yaw.
// OPENGANGSTAR_OG659_LEGACY_MIRRORED_YAW=1 (review diagnostic only) takes the authored angles as pose angles, as before;
// the regression pins that depend on a heading (vulkan.cpp) follow it.
bool cityOg659LegacyMirroredYaw();
float authoredPoseYaw(float authoredDegrees);
// The inverse: the authored yaw whose front is the pose's (an authored field written from a live pose).
float poseAuthoredYaw(float poseDegrees);
// The whole authored rotation as pose angles (X, Y, yaw), the arguments of city_view's placementTransform: the same
// matrix as retailSceneRelative of the authored Euler quaternion. Without an X or Y tilt it is {0, 0, authoredPoseYaw(Z)}.
std::array<float, 3> authoredPoseRotation(const std::array<float, 3>& authoredDegrees);
// A character's pose yaw from a whole authored rotation: the heading of its GetFront. authoredPoseYaw(Z) unless the record
// has an X or Y tilt (Marker_C2M10Loco05's (-180, 25, 175) is the only such character marker). A car's is always
// authoredPoseYaw(Z): Vehicle::ResetBodyPosition 0x30b68d reads the Euler Z.
float authoredPoseHeading(const std::array<float, 3>& authoredDegrees);

struct CitySpawnTraffic {
    uint8_t roadFlags;
    std::array<float, 3> actorPosition;
    std::array<float, 3> actorForward;
    float actorSpeed;
};

struct CitySpawnContext {
    std::array<float, 3> innerCenter, outerCenter;
    std::array<unsigned, 4> activeCounts; // Moving vehicles, civilians, parked vehicles, prisoners.
    std::vector<CitySpawnNeighbor> nearbyObjects;
    std::optional<CitySpawnTraffic> traffic;
};

inline constexpr bool cityRoadAllowsExit(uint8_t flags, size_t edge)
{
    const auto code = edge + 1;
    return (flags & 3) != code && ((flags >> 2) & 3) != code;
}

inline constexpr float cityRoadSpeedPerFrame(uint8_t flags)
{
    const auto code = flags >> 6;
    return (code ? code : 1) * 20.f;
}

inline constexpr bool isCityPoliceMetatype(uint8_t metatype)
{
    return metatype == 38 || metatype == 48 || metatype == 161;
}

// SpawnPoint::hasCloseNeighbors 0x306d2d over a SpawnPoint at `position`: a GameObjectManager list-0 object that is
// not a checkpoint (s_type 6), is enabled (+4 bit 0) and lies within 1000 cm of it in the plane (Z zeroed:
// xx + yy + 0 * 0 < 1000000). canSpawn's car groups and ScriptManager::setState's parking search (OG-495) share it.
bool citySpawnPointHasCloseNeighbors(const std::array<float, 3>& position, const std::vector<CitySpawnNeighbor>& objects);

struct CityCamera {
    std::array<float, 3> eye;
    std::array<float, 3> target;
    float farPlane;
    float fovDegrees;
    float nearPlane;
};

struct CityCameraMove {
    CityCamera first;
    CityCamera second;
    uint32_t startMs;
    uint32_t durationMs;
};

struct CityActorAnimation {
    uint32_t startMs;
    CityAnimationClip first;
    CityAnimationClip loop;
};

struct CityVehicleCharacterClips {
    CityAnimationClip open, enter, close, exit;
};

struct CityVehicleCamera {
    float setback, eyeHeight, targetHeight, targetForward, minimumSetback;
};

struct CityVehicleSuspension {
    float wheelMass, springRate, damping, lowerTravel, upperTravel;
};

struct CityVehicleLights {
    std::array<size_t, 2> mountNodes;
    std::array<CityScene, 2> effects;
};

struct CityVehicleDrive {
    float massKg;
    float forwardForce;
    float reverseForce;
    float topSpeedKmh;
};

// OG-415: NPC::Load 0x2fe6c1's record words. fields[i] is unknown72[i]: 0 +428 category, 1 animation context,
// 2 +416 cash, 3 +412 combat SFX type, 4 +424 faction, 5 Character +240 driver behaviour, 6 health, 7 +408 attack
// delay maximum, 8 +404 minimum, 9 search radius squared, 10 +392 weapon type.
struct CityNpcRecord {
    uint32_t flags4 = 0;
    std::array<int32_t, 11> fields{};
};

// OG-415: the Character animation ids (anim_ingame.bdae clip indices) the melee AI reaches, with their clip names.
struct CityMeleeClipName {
    int32_t id;
    const char* name;
};
inline constexpr CityMeleeClipName cityMeleeClipNames[] = {
    // Character::getSpecificAnimation 0x2f1a31 context 1 (NPC::Load unknown72[1]): 165 -> 36, 188 -> 39, 202 -> 40.
    {36, "civil_man_idle"}, {39, "civil_man_run"}, {40, "civil_man_walk"},
    // OG-439: 212 -> 41, the clip NPC::Stop 0x2fd821 (Character::Stop 0x2f1d3d) selects at a run's arrival.
    {41, "civil_man_walk_to_idle"},
    {83, "combat_hand_flinch_00"}, {84, "combat_hand_flinch_01"}, {85, "combat_hand_flinch_02"},
    {86, "combat_hand_flinch_03_to_hurt"}, {89, "combat_hand_idle"}, {90, "combat_hand_kick_01"},
    {91, "combat_hand_kick_02"}, {92, "combat_hand_leftpunch"}, {93, "combat_hand_righthook"},
    {94, "combat_hand_rightpunch"}, {95, "combat_hand_rightuppercut"},
    // OG-457: Character::goFromCombatToIdle 0x2f27c9 selects 96 from 89 (anim_ingame clip 96).
    {96, "combat_hand_to_idle"}, {143, "idle_to_combat_hand"},
    {144, "idle_to_combat_hand_rightpunch"}, {162, "move_hurt_flinch"}, {164, "move_hurt_to_idle"},
    {165, "move_idle"}, {175, "move_idle_to_dead"}, {188, "move_run"}, {202, "move_walk"},
    // OG-422: the armed NPC's one-handed gun clips (Beretta, weapon type 1, a non-cop NPC): goToCombatIdle 50,
    // ready 140, shoot 53 (type 5's 52), the reload 51 and the return to idle 54.
    {50, "combat_gun_1handed_idle"}, {51, "combat_gun_1handed_reload"}, {52, "combat_gun_1handed_shoot2"},
    {53, "combat_gun_1handed_shoot"}, {54, "combat_gun_1handed_to_idle"}, {140, "idle_to_combat_gun_1handed"},
    // OG-498: the dual guns' clips (weapon types 2 / 6): goToCombatIdle 59, ready 142, shoot 62 (type 6's 61), the
    // reload 60 and the return to idle 63; the two-handed guns' (types 3 / 4, the rifle low pose): goToCombatIdle 73,
    // ready 146, shoot 78 (type 4's 77), the reload 76 (type 4's 75) and the return to idle 80; and
    // getSpecificAnimation 0x2f1a31's two-handed idle 166 (request 165) and run 189 (request 188), which a two-handed
    // weapon (Weapon::isTwoHanded 0x330391) gives the player's own idle and run.
    {59, "combat_gun_duals_idle"}, {60, "combat_gun_duals_reload"}, {61, "combat_gun_duals_shoot2"},
    {62, "combat_gun_duals_shoot"}, {63, "combat_gun_duals_to_idle"}, {142, "idle_to_combat_gun_duals"},
    {73, "combat_gun_rifle_low_idle"}, {75, "combat_gun_rifle_low_reload2"}, {76, "combat_gun_rifle_low_reload"},
    {77, "combat_gun_rifle_low_shoot2"}, {78, "combat_gun_rifle_low_shoot"}, {80, "combat_gun_rifle_low_to_idle"},
    {146, "idle_to_combat_rifle_low"}, {166, "move_idle_armed2handed"}, {189, "move_run_armed2handed"},
    // OG-504: the sniper's (weapon type 8, the rifle high pose): Character::goToCombatIdle 0x2f2581's 64 (the
    // CControlManager::enterSniping pose), setReloadAnimation's 68, Character::goFromCombatToIdle 0x2f27c9's 71
    // (exitSniping) and Character::ready 0x2f26ad's 145 (anim_ingame's ids: 67 is the RPG's
    // combat_gun_rifle_hi_reload2, 68 the sniper's combat_gun_rifle_hi_reload).
    {64, "combat_gun_rifle_hi_idle"}, {68, "combat_gun_rifle_hi_reload"}, {71, "combat_gun_rifle_hi_to_idle"},
    {145, "idle_to_combat_rifle_hi"},
    // OG-487: Character::hitByCar 0x2f6299's clips by the impact direction (the jump table at 0x2f62e2, vt+0xa0
    // setAnimation 0x2f62f2..0x2f644a: 0 / 1 19, 2 18, 3 17, 6 / 7 20, 4 / 5 21) for the player (PlayerTest, OG-485's car
    // hit), the payphone attacker and the fight NPCs.
    {17, "car_hit_back01"}, {18, "car_hit_back02"}, {19, "car_hit_front"}, {20, "car_hit_left"}, {21, "car_hit_right"}};
// OG-489: the clips a SpawnPoint pedestrian's own NPC code selects on CityRender's path (CityActor::combatClips of a
// tag-5 spawn metatype): Character::hitByCar 0x2f6299's 17..21, Character::shooted 0x2f6b31's 84 / 85 (162 while down),
// Character::die 0x2f2d95's 175 (86 with +236 0x08000000), NPC::Update's 164 get-up and switchCombatAnimation's idle
// after it (getSpecificAnimation(165): context 1 36, context 2 42, context 0 165). OG-501: NPC::flee 0x2fea79's
// Character::runToLocation 0x2f3fa5 run (getSpecificAnimation(188): context 1 39, context 2 44, context 0 188).
inline constexpr CityMeleeClipName cityPedestrianClipNames[] = {
    {17, "car_hit_back01"}, {18, "car_hit_back02"}, {19, "car_hit_front"}, {20, "car_hit_left"}, {21, "car_hit_right"},
    {36, "civil_man_idle"}, {39, "civil_man_run"}, {42, "civil_woman_idle"}, {44, "civil_woman_run"},
    {84, "combat_hand_flinch_01"}, {85, "combat_hand_flinch_02"}, {86, "combat_hand_flinch_03_to_hurt"},
    {162, "move_hurt_flinch"}, {164, "move_hurt_to_idle"}, {165, "move_idle"}, {175, "move_idle_to_dead"},
    {188, "move_run"}};
// OG-524: a cop's (NPC +428 3) Beretta clips: Character::goToCombatIdle 0x2f2581's 55 and Character::ready 0x2f26ad's 141
// for weapon type 1 and category 5 with +428 3, Character::shoot 0x2f55d1's 57 from 55, switchCombatAnimation's
// shootThen(55) at 57's end, the reload 56 and the return to idle 58 (anim_ingame clip ids).
inline constexpr CityMeleeClipName cityCopClipNames[] = {
    {55, "combat_gun_2handed_idle"}, {56, "combat_gun_2handed_reload"}, {57, "combat_gun_2handed_shoot"},
    {58, "combat_gun_2handed_to_idle"}, {141, "idle_to_combat_gun_2handed"}};
// OG-537: a police car crew NPC's car clips (a +428 3 spawn metatype: GameObjectManager::spawnNPCInVehicle 0x316331's FatCop):
// Character::initInVehicle 0x2f48b1's Vehicle::getSeatedAnimation 0x308f1d (isLowVehicle ? 25 : 24) and Character::
// getOutOfVehicle 0x2f4ead's left exit, Vehicle::getLeftExitAnimation (isLowVehicle ? 15 : 13), whose end
// (Character::switchAnimation 0x2f6af1's 13 / 15) runs Character::exitVehicle 0x2f6001. Each id is its anim_ingame clip
// index (the load checks the name there).
inline constexpr CityMeleeClipName cityCrewClipNames[] = {
    {13, "car_exit_hi_left"}, {15, "car_exit_low_left"}, {24, "car_seated_idle_hi"}, {25, "car_seated_idle_low"}};

struct CityActor {
    std::string name;
    CityScene model;
    std::array<float, 3> position;
    std::array<float, 3> rotationDegrees; // authored (OG-659: authoredPoseYaw)
    std::array<float, 3> scale;
    uint32_t startMs;
    std::vector<CityActorAnimation> animations;
    std::vector<CitySkin> skins;
    uint32_t endMs = UINT32_MAX;
    std::optional<uint32_t> radioStation;
    std::array<std::vector<CityAnimationClip>, 2> doorClips;
    std::optional<int32_t> vehicleHealth;
    int32_t vehicleMaxHealth = 0;
    bool vehicleDamageEnabled = false;
    float collisionDamageScale = 0;
    std::optional<CityVehicleCamera> vehicleCamera;
    std::optional<CityVehicleLights> lights;
    std::optional<CityVehicleSuspension> suspension;
    std::optional<unsigned> gearProfile;
    std::optional<CityVehicleDrive> drive;
    // OG-425: the Structs::Car record Vehicle::Load 0x30ff41 reads (RetailVehicle, city_vehicle_physics.h) and the
    // record's metatype index (GetMetatypeFromName of its name).
    std::optional<CityVehicleDefinition> vehicleRecord;
    std::optional<int32_t> vehicleMetatype;
    std::optional<float> v6EngineSpeedRange;
    bool payphoneOnly = false;
    std::optional<CityAnimationClip> pursuitWalk;
    std::optional<CityAnimationClip> fightIdle;
    std::optional<int32_t> npcHealth;
    std::optional<int32_t> npcFaction; // OG-181: NPC +424 (NPC::Load record offset 88)
    std::optional<CityWeaponMetatype> scriptedRangedWeapon;
    std::optional<CityAnimationClip> scriptedAim;
    std::optional<std::array<CityAnimationClip, 2>> handPunches;
    std::optional<CityActorAnimation> defeatAnimation;
    // OG-415: the NPC record NPC::Load 0x2fe6c1 reads (LevelObject +4 flags from objectFields[0]; unknown72[0..10]
    // at record offset 72 + 4 i) and the anim_ingame clips the ported melee AI selects by Character animation id
    // (CityMeleeClipNames), bound to this actor's model.
    std::optional<CityNpcRecord> npcRecord;
    std::map<int32_t, CityAnimationClip> combatClips;
    // OG-487: LevelObject::GetMetatype 0x316a51 of a placed NPC (GameObjectManager::GetMetatypeFromName 0x315a41 of its
    // name over metatypes.gmap; -1: no metatype name prefixes it), as NPC::isCop 0x2fd635 reads it (48, 49, 111, 161,
    // 162). The loader sets it for the payphone attacker and the fight actors.
    int32_t npcMetatype = -1;
};

struct CityDialogue {
    uint32_t startMs;
    uint32_t durationMs;
    std::string speaker;
    std::string text;
    int32_t portrait = -1;
};

struct CityCheckpoint {
    std::string name;
    CityScene model;
    std::array<float, 3> position;
    std::array<float, 3> rotationDegrees; // authored (OG-659: authoredPoseYaw)
    std::array<float, 3> scale;
    float radius;
    CityDialogue tutorial;
    CityDialogue nextTutorial;
    std::optional<CityAnimationClip> animation;
};

struct CityCinematicWalk {
    uint32_t startMs;
    uint32_t durationMs;
    std::string actor;
    std::array<float, 3> from;
    std::array<float, 3> to;
    std::vector<std::array<float, 3>> waypoints;
    std::string targetActor;
    // OG-420: the authored destinations (the marker, or the path's waypoints) and the locomotion clip's root
    // speed. arriveCityCinematicWalk ends the walk inside the arrival radius of the last one, so `to` and
    // `waypoints` hold the walked points, not these.
    std::vector<std::array<float, 3>> destinations;
    float speedCmPerMs = 0;
    // OG-556: what ScriptManager::moveObject 0x33f0f9 reads of the target when the walk's ActorWalkTo / ActorRunTo
    // (25 / 26) is read while blocking commands are skipped (cityCinematicWalkSkipped): GetRotation (the target's
    // authored rotation, degrees) and, for the Player's teleportTo, GetMatID / GetTriID (cityTransformationTriangle of a
    // Transformation target; targetTransformation is false for an actor target). Its position is destinations' one
    // entry. followsPath: an ActorWalkPath / ActorRunPath (34 / 35), which has no skip branch.
    std::array<float, 3> targetRotationDegrees{};
    uint16_t targetMaterial = 0, targetTriangle = 0;
    bool targetTransformation = false;
    bool followsPath = false;
};

// OG-420: the arrival radius of every scripted walk. NPC::walkToLocation 0x2fd7c5 / runToLocation 0x2fd789,
// PlayerTest::walkToLocation 0x301535 / runToLocation 0x3014ed and NPC::goToLocation (a path's waypoints) all
// call Character::setDestination 0x2f2105 with 100, which stores 100 * 100 (an int) at Character +0x78
// (PlayerTest +0x7c). NPC::Update 0x300558 and PlayerTest::Update 0x305192 end the walk on the first update
// whose XY squared distance to the destination is below (float) that word (fcmplt, strict; no z term), and
// stop the actor where it is: Stop() changes the animation and clears the velocity, never the position.
constexpr float cityCinematicArrivalRadius = 100;

// OG-420: ends a scripted walk the way the original does. From travel.from, the actor heads straight for each
// of travel.destinations in turn (Character::turnToward 0x2f3e98 every update) and leaves it for the next one
// (a path: EvNPC 1, NPC::goToNextPoint 0x2fe085) or stops (the last) once its XY distance is below
// cityCinematicArrivalRadius. At travel.speedCmPerMs the walk ends on the first millisecond whose distance is
// strictly inside the radius; a walk that starts inside it ends at once. Sets durationMs, `to` (the stop
// position) and, for a path (`path`), `waypoints` (the points where each leg ends); z follows each leg.
void arriveCityCinematicWalk(CityCinematicWalk& travel, bool path);

struct CityMissionTitle {
    uint32_t id;
    std::string sprite;
    uint32_t animation;
    std::string text;
    int32_t cashReward;
    std::string completionText;
};

struct CityMissionCinematic {
    std::vector<CityCameraMove> cameras;
    std::vector<CityFade> fades;
    std::vector<CityDialogue> dialogue;
    std::vector<CityAudioCue> audio;
    std::vector<CityCinematicPlacement> placements;
    std::map<std::string, int32_t, std::less<>> npcWeapons;
    std::vector<std::vector<uint8_t>> killTags;
    // OG-496: the scene's LimitToWeapon (80, Script::executeCommand 0x33a67c: CHudManager::limitToWeapon(weapon)
    // 0x323cdd) and release (81, 0x33a64c: limitToWeapon(-1) when WeaponManager::getWeaponLimitedTo 0x3311d1 is not -1)
    // commands, at their scene time (weapon -1 for a release), each with its retail script and command index.
    // pathWaits / stopWaits count the waits read before it (bindCityPathWaits / bindCityStopWaits delay it by those
    // waits' extra time). atEnd: a command after the scene's last one that Script::executeCommand runs in the same
    // command run (before the next world wait), so as the scene ends.
    struct WeaponLimit {
        uint32_t timeMs = 0;
        int32_t weapon = -1;
        uint32_t script = 0, command = 0;
        size_t pathWaits = 0, stopWaits = 0;
        bool atEnd = false;
    };
    std::vector<WeaponLimit> weaponLimits;
    // OG-505: the scene's CinematicStart (15, Script::executeCommand 0x33b614: MenuManager::popTo, then
    // ScriptManager::setState(1) at 0x33bd84; 2 when blocking commands are skipped) and CinematicEnd (16, 0x33b3e6:
    // setState(3) at 0x33c16c when +16 is 2) at their scene time, wherever the scene reads them (a child script's
    // PlayScript included). pathWaits / stopWaits count the waits read before each (bindCityPathWaits /
    // bindCityStopWaits delay it as they delay a weapon limit). Unset: the scene's commands hold no such command.
    struct CinematicCommand {
        uint32_t timeMs = 0;
        size_t pathWaits = 0, stopWaits = 0;
    };
    std::optional<CinematicCommand> cinematicStart, cinematicEnd;
    std::map<std::string, std::vector<CityActorAnimation>> actorAnimations;
    struct Motion {
        CityCinematicWalk travel;
        CityAnimationClip clip;
    };
    std::vector<Motion> motions;
    struct VehicleDrive {
        uint32_t startMs;
        std::string actor;
        std::array<float, 3> destination;
        float speedCmPerMs;
        // OG-556: the target marker's authored rotation (degrees), moveObject's SetRotation for a skipped drive.
        std::array<float, 3> targetRotationDegrees{};
    };
    std::vector<VehicleDrive> vehicleDrives;
    std::vector<std::pair<uint32_t, std::string>> deferredDisables;
    // OG-409: the world waits a timeline scene holds (script 25's tail, 98-113).
    // - WaitPathEnded (49, Script::executeCommand 0x33ab38) blocks until the actor's path ends
    //   (waypoint >= path size). timeMs is the wait's time as read; motions / fades / audio /
    //   tutorials count the entries read before it. bindCityPathWaits delays every later entry by the
    //   rest of the path motion, so the scene's commands after the wait start when the path ends.
    // - blocking ShowTutorial (112, 0x339dbc): with tutorials enabled, setTutorialIds(text, title) and
    //   StateMachine::pushState<GSBlockingTutorial> 0x3391f1, which holds the world until a press
    //   dismisses it. The caption is the two sheet strings.
    struct PathWait {
        uint32_t timeMs;
        std::string actor;
        size_t motions, fades, audio, tutorials;
    };
    std::vector<PathWait> pathWaits;
    // OG-413: WaitForStop (5, Script::executeCommand 0x33b6be) blocks until the named object has stopped:
    // the player (playerFlags & 0xfe clear), a Character (+0xec & 0xfe clear), an NPC (+0x164 & 0x4000,
    // which NPC::walkToLocation 0x2fd7c5 clears and NPC::Update sets at 0x300848 when the walk ends) or a
    // vehicle (speed 0). timeMs is the wait's time as read; motions counts the motions read before it;
    // entryAtTime is set when a command other than Wait (57) or another WaitForStop follows it at the
    // same time (OG-416: those entries are counted in `after` and move with the wait). bindCityStopWaits
    // delays every later timed entry to the end of the actor's walk.
    struct StopWait {
        uint32_t timeMs;
        std::string actor;
        size_t motions;
        bool entryAtTime = false;
        // OG-416: the retail script and command index of the WaitForStop (a child script's own when the
        // scene plays it through PlayScript).
        uint32_t script = 0, command = 0;
        // OG-416: the timed entries read after the wait at its own time, by kind (animations by actor);
        // bindCityStopWaits moves them with the wait. Motions read after it are found by `motions`.
        struct AtTime {
            uint32_t cameras = 0, fades = 0, dialogue = 0, audio = 0, placements = 0, drives = 0, disables = 0,
                     tutorials = 0, followCamera = 0, missionOver = 0;
            std::map<std::string, uint32_t, std::less<>> animations;
        };
        AtTime after;
    };
    std::vector<StopWait> stopWaits;
    struct BlockingTutorial {
        uint32_t timeMs;
        uint32_t title, text;
        CityDialogue caption;
    };
    std::vector<BlockingTutorial> blockingTutorials;
    uint32_t durationMs = 0;
    uint32_t nextScript = 0;
    std::optional<uint32_t> followCameraMs, missionOverMs;
    uint32_t followCameraTransitionMs = 0;
    // OG-180: the scene's entrance in its retail script, derived at load from the command where the
    // loader starts the scene (city_assets CityScriptMap::sceneEntrance). The window runs from the
    // world wait that triggers the scene (WaitCheckpoint, WaitKilled, the tagged-kill wait 91,
    // WaitEscape, the race-end wait 104, ...; or a cinematic end, 16) to the scene's first Dialog
    // (56), MoveTo(Player) (24) or world wait at or after the scene's start. firstCommand /
    // lastCommand are its inclusive command indices, startCommand the scene's first command.
    // playerGetsOut: an ActorGetOut (39) of the Player in it (Script::executeCommand 0x33af0c:
    // PlayerTest::stopDriving 0x304700); playerStopped: a StopObject (99) of the Player in it
    // (0x33a280: LevelObject::Stop through vtable +0x70, PlayerTest::Stop 0x301a3c).
    // OG-540: the command indices of the window's CinematicStart (15), StopObject(Player) (99) and
    // FadeOut (42). Script::execute 0x33cf54 runs a window's commands in order and stops at the 15
    // (case 15 returns 0 until ScriptManager +16 is 2, 0x33b62c): a StopObject or FadeOut after it
    // waits for the bars span (cityCinematicStartBeforeEntrance).
    using ScriptEntrance = CityScriptEntrance;
    std::optional<ScriptEntrance> entrance;
};

struct CityPostFightScene : CityMissionCinematic {
    std::optional<uint32_t> unlockedScript;
    struct MissionCheckpoint {
        CityCheckpoint marker;
        std::vector<uint8_t> payload;
        uint32_t fadeMs;
        CityMissionTitle title;
        CityMissionCinematic cinematic;
        std::string vehicleObjective;
        std::string targetVehicle;
        std::vector<uint8_t> vehicleEntryWait;
        std::vector<uint8_t> vehicleRouteDelay;
        std::vector<uint8_t> vehicleTutorialCommand;
        std::vector<uint8_t> vehicleProtectionCommand;
        CityDialogue vehicleTutorial{};
        std::vector<uint8_t> vehicleCheckpointWait;
        std::optional<CityCheckpoint> vehicleCheckpoint;
        CityMissionCinematic pierCinematic;
        std::string weaponShopObjective;
        std::vector<uint8_t> weaponShopDriveWait;
        std::optional<CityCheckpoint> weaponShopDriveCheckpoint;
        CityMissionCinematic weaponShopCinematic;
        std::optional<CityCheckpoint> weaponShopApproach;
        std::vector<uint8_t> weaponShopApproachWait;
        std::string weaponShopEntrance;
        std::optional<CityCheckpoint> weaponShopEntranceMarker;
        std::vector<uint8_t> weaponShopUnlock;
        std::vector<uint8_t> weaponShopHudBlink; // OG-404: script 18 145 HudHighlight (111)
        std::vector<uint8_t> weaponShopTutorialCommand;
        std::vector<uint8_t> weaponShopEntranceWait;
        CityDialogue weaponShopTutorial{};
        std::string returnToHummerObjective, returnToLcObjective;
        std::vector<uint8_t> returnToHummerWait, returnToLcWait;
        std::optional<CityCheckpoint> returnToLcCheckpoint;
        uint32_t returnToLcFadeMs = 0, returnToLcWaitMs = 0;
        CityMissionCinematic lcClosingCinematic;
        std::optional<uint32_t> lcUnlockedScript;
        std::optional<CityMissionTitle> postLcTitle;
        std::vector<uint8_t> postLcCheckpointWait;
        uint32_t postLcFadeMs = 0;
        CityMissionCinematic postLcIntro;
        std::string postLcDriveObjective;
        std::vector<uint8_t> postLcVehicleWait, postLcVehicleProtection, postLcDriveWait;
        std::optional<CityCheckpoint> postLcDriveCheckpoint;
        uint32_t postLcArrivalFadeMs = 0;
        CityMissionCinematic postLcAmbush;
        std::string postLcAmbushObjective;
        CityMissionCinematic postLcTail;
        CityMissionCinematic postLcConfrontation;
        std::string postLcConfrontationObjective;
        std::array<std::optional<CityCheckpoint>, 3> postLcWalkCheckpoints;
        std::array<std::vector<uint8_t>, 3> postLcWalkWaits;
        CityMissionCinematic postLcPhone;
        CityMissionCinematic postLcFightIntro;
        std::string postLcFightObjective;
        std::optional<uint32_t> locoUnlockedScript;
        std::vector<uint8_t> locoNextCheckpointWait;
        uint32_t locoNextFadeMs = 0;
        std::optional<CityMissionTitle> locoNextTitle;
        CityMissionCinematic locoNextIntro;
        std::string locoNextObjective;
        CityMissionCinematic locoCooperIntro;
        std::string locoCooperObjective;
        std::optional<CityCinematicPlacement> cooperDriverPlacement;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> cooperEscapeCommands;
        std::optional<uint32_t> cooperUnlockedScript;
        std::vector<uint8_t> cooperNextCheckpointWait;
        uint32_t cooperNextFadeMs = 0;
        std::optional<CityMissionTitle> cooperNextTitle;
        CityMissionCinematic cooperNextIntro;
        std::string cooperNextDriveObjective;
        std::optional<CityCheckpoint> cooperNextDriveCheckpoint;
        uint32_t cooperNextArrivalFadeMs = 0;
        CityMissionCinematic cooperNextArrival;
        std::string cooperNextFightObjective;
        CityMissionCinematic cooperNextClosing;
        std::optional<uint32_t> brawlUnlockedScript;
        std::vector<uint8_t> brawlNextCheckpointWait;
        uint32_t brawlNextFadeMs = 0;
        std::optional<CityMissionTitle> brawlNextTitle;
        CityMissionCinematic brawlNextIntro;
        std::string brawlNextObjective;
        std::optional<CityCheckpoint> basketballCheckpoint;
        std::vector<uint8_t> basketballWait;
        CityMissionCinematic basketballArrival;
        CityMissionCinematic basketballClosing;
        uint32_t basketballTutorialHideMs = 0;
        uint32_t basketballMissionOverMs = 0;
        std::optional<uint32_t> basketballUnlockedScript;
        std::vector<uint8_t> postBasketballCheckpointWait;
        uint32_t postBasketballFadeMs = 0;
        std::optional<CityMissionTitle> postBasketballTitle;
        CityMissionCinematic postBasketballIntro;
        std::string postBasketballObjective;
        std::optional<CityCheckpoint> postBasketballDestination;
        std::vector<uint8_t> postBasketballDestinationWait;
        std::string postBasketballVehicle;
        std::vector<CityCinematicPlacement> postBasketballApproach;
        CityMissionCinematic postBasketballAmbush;
        std::vector<std::string> postBasketballAmbushTargets;
        std::string postBasketballAmbushObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> postBasketballEscapeCommands;
        std::string postBasketballEscapeMarker;
        std::array<float, 3> postBasketballEscapePosition{};
        uint32_t postBasketballBriefingFadeMs = 0;
        CityMissionCinematic postBasketballBriefing;
        std::string repairDriveObjective;
        std::optional<CityCheckpoint> repairDriveCheckpoint;
        std::vector<uint8_t> repairDriveWait;
        CityMissionCinematic repairArrival;
        CityDialogue repairTutorial;
        std::optional<CityCheckpoint> repairShopApproach, repairShopEntrance;
        int32_t repairPriceAtZeroHealth = 0;
        std::string deliveryObjective;
        std::optional<CityCheckpoint> deliveryCheckpoint;
        std::vector<uint8_t> deliveryWait;
        CityMissionCinematic deliveryClosing;
        std::vector<uint32_t> deliveryUnlockedScripts;
        std::optional<CityCheckpoint> elToroCheckpoint;
        std::vector<uint8_t> elToroCheckpointWait;
        uint32_t elToroFadeMs = 0;
        std::optional<CityMissionTitle> elToroTitle;
        CityMissionCinematic elToroIntro;
        std::string elToroObjective;
        std::optional<CityCheckpoint> elToroDestination;
        std::vector<uint8_t> elToroDestinationWait;
        CityMissionCinematic elToroArrival;
        std::string elToroFightObjective;
        std::vector<std::string> elToroFightTargets;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> elToroFightCommands;
        CityMissionCinematic elToroInterlude;
        std::vector<std::string> elToroSecondFightTargets;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> elToroSecondFightCommands;
        CityMissionCinematic elToroDeparture;
        std::string elToroDriveObjective;
        std::optional<CityCheckpoint> elToroDriveCheckpoint;
        std::vector<uint8_t> elToroDriveWait, elToroCooperProtection;
        std::optional<std::array<CityVehicleCharacterClips, 2>> elToroCooperClips;
        std::optional<CityAnimationClip> elToroCooperSeated;
        uint32_t elToroClosingFadeMs = 0;
        CityMissionCinematic elToroClosing;
        std::optional<uint32_t> elToroUnlockedScript;
        std::vector<uint8_t> vanEntranceWait;
        uint32_t vanEntranceFadeMs = 0;
        std::optional<CityMissionTitle> vanMissionTitle;
        CityMissionCinematic vanMissionIntro;
        std::string vanMissionObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanAcquisitionCommands;
        std::optional<std::array<CityVehicleCharacterClips, 2>> vanVehicleClips;
        std::optional<CityAnimationClip> vanVehicleSeated;
        CityMissionCinematic vanBriefing;
        std::string vanDriveObjective;
        std::optional<CityCheckpoint> vanDriveCheckpoint;
        std::vector<uint8_t> vanDriveWait;
        uint32_t vanArrivalFadeMs = 0;
        CityMissionCinematic vanArrival, vanReentryBriefing;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanReentryCommands;
        std::optional<CityCheckpoint> vanSecondDriveCheckpoint;
        std::vector<uint8_t> vanSecondDriveWait;
        uint32_t vanSecondArrivalFadeMs = 0;
        CityMissionCinematic vanSecondArrival;
        std::string vanProtectObjective;
        CityMissionCinematic vanProtectionApproach;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanProtectionCommands;
        CityMissionCinematic vanHandshake, vanHandshakeBriefing;
        std::optional<uint32_t> vanHandshakeEntryMs;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanHandshakeCommands;
        std::optional<CityCheckpoint> vanThirdDriveCheckpoint;
        std::vector<uint8_t> vanThirdDriveWait;
        uint32_t vanThirdArrivalFadeMs = 0;
        CityMissionCinematic vanThirdArrival, vanPoliceReveal;
        std::string vanPoliceWaitObjective, vanPoliceObjective;
        std::vector<uint8_t> vanPoliceWait;
        std::optional<int32_t> vanPoliceWantedLevel;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanPoliceEscapeCommands;
        std::string vanLosePoliceObjective, vanEscapeClearedObjective, vanFourthDriveObjective;
        uint32_t vanEscapeClearedObjectiveId = 0;
        CityMissionCinematic vanEscapeDebrief;
        std::optional<CityCheckpoint> vanFourthDriveCheckpoint;
        std::vector<uint8_t> vanFourthDriveWait, vanFinalEntryWait;
        uint32_t vanFourthArrivalFadeMs = 0;
        CityMissionCinematic vanFourthArrival;
        std::string vanFinalEntryObjective;
        uint32_t vanClosingFadeMs = 0;
        CityMissionCinematic vanClosing;
        uint32_t vanUnlockedScript = 0;
        std::vector<uint8_t> vanUnlockedWait;
        uint32_t script19EntranceFadeMs = 0;
        std::optional<CityMissionTitle> script19Title;
        CityMissionCinematic script19Intro, script19Arrival;
        uint32_t script19ArrivalFadeMs = 0, script19ArrivalWaitMs = 0;
        std::string script19FightObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script19FightCommands;
        uint32_t script19InterludeFadeMs = 0;
        CityMissionCinematic script19Interlude, script19SecondDebrief;
        std::vector<CityCinematicPlacement> script19SecondFightPlacements;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script19SecondFightCommands;
        uint32_t script19SecondFightFadeMs = 0;
        std::vector<CityCinematicPlacement> script19ThirdFightPlacements;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script19ThirdFightCommands;
        std::optional<CityCheckpoint> script19ReturnCheckpoint;
        std::string script19ReturnObjective;
        CityMissionCinematic script19Closing;
        uint32_t script19ClosingFadeMs = 0, script19ClosingWaitMs = 0, script19MissionOverMs = 0;
        uint32_t script19UnlockedScript = 0;
        std::vector<uint8_t> script19UnlockedWait;
        uint32_t script20EntranceFadeMs = 0;
        std::optional<CityMissionTitle> script20Title;
        CityMissionCinematic script20Intro, script20Arrival, script20Interlude, script20Retreat, script20Closing;
        uint32_t script20UnlockedScript = 0;
        std::optional<CityCheckpoint> script32Checkpoint;
        std::string script32Objective;
        std::vector<uint8_t> script32CheckpointWait;
        uint32_t script32EntranceFadeMs = 0;
        CityMissionCinematic script32Intro;
        uint32_t script32UnlockedScript = 0;
        std::optional<CityCheckpoint> script33Checkpoint, script33DriveCheckpoint;
        std::vector<uint8_t> script33CheckpointWait;
        uint32_t script33EntranceFadeMs = 0;
        std::optional<CityMissionTitle> script33Title;
        CityMissionCinematic script33Intro, script33RaceIntro, script33Closing;
        std::array<uint32_t, 2> script33UnlockedScripts{};
        std::array<std::optional<CityCheckpoint>, 2> script33UnlockedCheckpoints;
        std::vector<uint8_t> script36EntranceWait, script36TravelWait;
        uint32_t script36EntranceFadeMs = 0, script36ArrivalFadeMs = 0;
        std::optional<CityMissionTitle> script36Title;
        CityMissionCinematic script36Intro, script36Arrival, script36Debrief, script36Reinforcements, script36Closing;
        uint32_t script36ClosingFadeMs = 0, script36UnlockedScript = 0;
        std::optional<CityCheckpoint> script37Checkpoint;
        std::string script36PickupObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script36PickupCommands;
        std::optional<CityAnimationClip> pickupSeated;
        std::optional<std::array<CityVehicleCharacterClips, 2>> pickupClips;
        std::optional<CityCheckpoint> script36TravelCheckpoint;
        std::string script36TravelObjective, script36FightObjective, script36SecondFightObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script36FightCommands, script36SecondFightCommands;
        uint32_t script33RaceFadeMs = 0;
        std::optional<CityCheckpoint> script33RaceMarker;
        std::vector<std::array<float, 3>> script33RaceCourse, script33RivalPath;
        std::string script33Rival;
        int32_t script33RivalSpeedKmh = 0;
        std::string script33EntryObjective, script33DriveObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script33DriveCommands;
        std::optional<CityAnimationClip> lincolnSeated;
        std::optional<std::array<CityVehicleCharacterClips, 2>> lincolnClips;
        uint32_t script20ArrivalFadeMs = 0;
        std::string script20DriveObjective, script20FightObjective, script20RetreatObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script20FightCommands, script20SecondFightCommands, script20RetreatCommands;
        std::optional<CityCheckpoint> script20DriveCheckpoint;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script20DriveCommands;
        std::string script19VehicleObjective, script19DriveObjective;
        std::optional<CityCheckpoint> script19DriveCheckpoint;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script19DriveCommands;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> postBasketballVehicleCommands;
        std::optional<std::array<CityVehicleCharacterClips, 2>> postBasketballVehicleClips;
        std::optional<CityAnimationClip> postBasketballVehicleSeated;
        std::string basketballFightObjective;
        CityDialogue basketballTutorial;
        std::vector<std::string> basketballFightTargets;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> basketballFightCommands;
        std::vector<std::string> cooperFightTargets;
        // OG-438: the NPCs script 27's C2M501 arrival enables (21) and leaves enabled at its end whose faction (NPC +424,
        // NPC::Load) is 1 or 2 and that are not kill targets: opcode 46 (75) sends them into the fight too (LC_00 and
        // Juan_00, faction 1, Fists), in the scene's placement order.
        std::vector<std::string> cooperFightAllies;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> cooperFightCommands;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> cooperNextDriveCommands;
        std::optional<CityCinematicPlacement> locoGuardPlacement;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> locoGuardCommands;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> postLcFightCommands;
        // OG-422: script 25 228 / 229 NPCWeapon(Loco_00 / Loco_01, 0) (0x33a616), before the fight's commands.
        std::map<std::string, int32_t, std::less<>> postLcFightWeapons;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> postLcTailConditions;
        std::optional<std::array<CityVehicleCharacterClips, 2>> vehicleCharacterClips;
        std::optional<CityAnimationClip> vehicleSeated;
    };
    std::optional<MissionCheckpoint> nextCheckpoint;
};

// OG-430: what a route script restarts at when Script::rewind 0x3399f1 resets it to command 0 (or when the route's
// UnlockScript starts it): the entrance WaitCheckpoint read from that script's own first commands (script 32's is
// command 1, after its MissionObjective 66, which CityRender derives from script32Unlocked). The scripts are named by
// the ids the route's UnlockScript (3) commands carry. Returns nullopt for a script the route does not unlock (the
// caller fails loudly), and a null wait for a route script whose commands CityRender does not run: script 36's
// UnlockScript(37) and script 33's parallel UnlockScript(43) (only their markers are drawn).
std::optional<const std::vector<uint8_t>*> cityRouteScriptEntranceWait(const CityPostFightScene::MissionCheckpoint& route,
                                                                        uint32_t script);

struct CityPayphoneRoute {
    CityCheckpoint destination;
    std::array<float, 3> departure;
    float departureRadius;
    uint32_t departureDelayMs;
    bool clearConditionsOnDeparture = false;
    std::vector<CityCameraMove> cinematicCameras;
    std::vector<CityFade> cinematicFades;
    std::vector<CityDialogue> cinematicDialogue;
    std::vector<CityAudioCue> cinematicAudio;
    uint32_t cinematicDurationMs = 0;
    std::vector<CityCinematicPlacement> cinematicPlacements;
    std::vector<CityActorAnimation> playerAnimations;
    std::optional<CityCinematicWalk> walk;
    uint32_t gameplayFadeMs = 0;
    std::string gameplayObjective;
    CityDialogue gameplayTutorial{};
    std::vector<uint8_t> blinkCommandPayload; // OG-404 review: script 17 103 HudHighlight (111)
    std::vector<uint8_t> lockCommandPayload;
    std::vector<uint8_t> attackCommandPayload;
    std::vector<uint8_t> killedCommandPayload;
    std::vector<uint8_t> disableCommandPayload;
    float handRangeCm = 0;
    int32_t handDamage = 0;
    int32_t handConeDegrees = 0; // OG-415: the Fists metatype cone (Weapon +0x44)
    // OG-422: the weapon metatypes (metatypes.gmap type-4 records by metatype id) WeaponManager::createWeapon
    // 0x33172d builds an NPC's weapon from (weapon type -> metatype {50, 8, 41, 0, 128, 155, 42, 123, 130, 11}),
    // and per metatype id the gun model's flash_dummy_gun-node (the node Weapon::loadWeaponFlash 0x3305c9 parents
    // the muzzle flash to; Weapon::shoot's PlayBulletTrace start is its absolute position) and whether the muzzle
    // flash scene has an animator (getAnimators 0x272915: the timeline drawMuzzleFlash restarts).
    struct WeaponModel {
        std::optional<CityNode> flashDummy;
        bool muzzleTimeline = false;
    };
    std::map<uint32_t, CityWeaponMetatype> weaponMetatypes;
    std::map<uint32_t, WeaponModel> weaponModels;
    // OG-422: script 17's NPCWeapon (82, 0x33a616) before its ActorAttack: NPC::SetWeapon 0x2fda11 (+392) and
    // NPC::equipWeapon(false, false) on the payphone attacker.
    std::map<std::string, int32_t, std::less<>> npcWeapons;
    CityPostFightScene postFight;
    // OG-505: script 17's CinematicStart (15, 0x33b614) and CinematicEnd (16, 0x33b3e6: the cinematic's leave) at
    // payphone cinematic time (set at load; the payphone cinematic reads exactly one of each).
    uint32_t cinematicStartMs = 0, cinematicEndMs = 0;
};

struct CityHighlight {
    CityScene model;
    CityAnimationClip animation;
    int32_t icon;
};

std::optional<float> cityTriangleHeight(const std::array<float, 3>& a, const std::array<float, 3>& b,
                                        const std::array<float, 3>& c, const std::array<float, 3>& position);

struct CityOpening {
    using MissionTitle = CityMissionTitle;
    struct VehicleProtection {
        uint32_t startMs;
        std::string target;
        int32_t failureCause;
        std::string failureTitle;  // 0x304d (RetailGSFailure::missionCaption)
        std::string deathTitle;    // OG-458: 0x305a (RetailGSFailure::deathCaption)
        std::string arrestTitle;   // OG-458: 0x305d (RetailGSFailure::arrestCaption)
        std::string failurePrompt;
    };
    size_t district = 0;
    std::vector<CityCameraMove> cameras;
    std::map<std::string, CityCamera> namedCameras;
    std::vector<CityFade> fades;
    std::vector<CityAudioCue> audio;
    std::vector<CityActor> actors;
    std::vector<CityDialogue> dialogue;
    uint32_t durationMs = 0;
    uint32_t handoffMs = 0;
    uint32_t startupScript = 0;
    std::optional<MissionTitle> missionTitle;
    uint32_t nextScript = 0;
    std::optional<uint32_t> followCameraMs;
    uint32_t followCameraBlendMs = 0;
    std::optional<uint32_t> movementMs;
    std::optional<CityCheckpoint> checkpoint;
    std::optional<size_t> vehicleActor;
    std::optional<CityHighlight> vehicleObjective;
    std::optional<VehicleProtection> vehicleProtection;
    std::optional<std::array<CityVehicleCharacterClips, 2>> vehicleCharacterClips;
    std::optional<CityAnimationClip> vehicleSeated;
    std::optional<CityPayphoneRoute> payphone;
    CityScene heightMap;
    CityNavigation navigation;
    CityAnimationClip walk;
    float walkSpeed = 0;  // Cinematic walking, centimeters per second.
    CityAnimationClip run;
    float runSpeed = 0;   // Interactive full-stick locomotion, centimeters per second.
};

// OG-389: each highlight's AUTO_SceneAnims_Range clip is cut from the load's one decoded library of its
// scene (CityAnimationLibraries), not from a second decode of the scene.
std::vector<CityHighlight> loadCityHighlights(FileSystemBase& assets, CityAnimationLibraries& libraries);
uint32_t decodeCityMissionObjective(const CityScriptCommand& command);
CityAudioCue decodeCityScriptAudio(const CityScriptCommand& command);
CityFade decodeCityScriptFade(const CityScriptCommand& command);
CityScriptDialogue decodeCityScriptDialogue(const CityScriptCommand& command);
CityScriptCheckpoint decodeCityScriptCheckpoint(const CityScriptCommand& command);
CityWaitEscape decodeCityWaitEscape(const CityScriptCommand& command);
std::string decodeCityWaitStolen(const CityScriptCommand& command);
std::string decodeCityWaitForStop(const CityScriptCommand& command); // opcode 5
std::string decodeCityStopObject(const CityScriptCommand& command);  // opcode 99 (LevelObject::Stop)
std::string decodeCityKillTarget(const CityScriptCommand& command);
std::string decodeCityFightSideActor(const CityScriptCommand& command);
std::string decodeCityWaitKilled(const CityScriptCommand& command);
std::string decodeCityWaitForLock(const CityScriptCommand& command);
std::string decodeCityDeferredDisable(const CityScriptCommand& command);
std::string decodeCityShopLock(const CityScriptCommand& command);
std::string decodeCityExplodeVehicle(const CityScriptCommand& command);
// OG-389: the opening's actor / player / checkpoint / highlight clips are cut from `libraries`, the
// load's one decoded owner per resource (anim_ingame.bdae: retailActorAnimationResource), which the
// caller shares with the load's other consumers (loadCitySpawnActors, loadCitySpawnCars).
CityOpening loadCityOpening(FileSystemBase& assets, const CityAssets& city, RetailLanguage language,
                            CityAnimationLibraries& libraries);

// OG-389: the ambient pedestrians' clips are cut from libraries.require(retailActorAnimationResource).
std::map<uint8_t, CityActor> loadCitySpawnActors(FileSystemBase& assets, const CityAssets& city,
                                                 CityAnimationLibraries& libraries);
// OG-332: a SpawnPoint car metatype as the player's car. Vehicle::Load 0x30ff41 over its Structs::Car record
// (metatypes.gmap, readCityVehicleDefinition): the same vehicle fields an opening placement's car gets
// (health, gear profile, camera, drive, suspension, door libraries +132 / +172), and the player's
// car_open_door / car_enter_car / car_close_door_from_inside / car_exit / car_seated_idle clips selected by
// Vehicle::isLowVehicle 0x308ef1 over the Car text +108 (enterAnim). `actor` is the spawn model's CityActor.
struct CitySpawnCar {
    CityActor actor;
    std::optional<CityAnimationClip> seated;
    std::optional<std::array<CityVehicleCharacterClips, 2>> clips;
};
std::map<uint8_t, CitySpawnCar> loadCitySpawnCars(FileSystemBase& assets, const CityAssets& city,
                                                  const std::map<uint8_t, const CityActor*>& spawnActors,
                                                  const CityScene& playerModel, CityAnimationLibraries& libraries);
