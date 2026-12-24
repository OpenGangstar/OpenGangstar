// OG-448: the shared fixtures and helpers of city_collision_test, and the suites its translation units define.
// The test was one 6600-line file (it needed /bigobj); each city_collision_*.cpp now holds one subject, and
// city_collision.cpp runs them in the original order.
//
// Debug stack: MSVC's Debug build gives every local and temporary of a function its own stack slot (scopes do not
// share them), and a CityOpening is about 77 KiB. A test that keeps several on its stack sums them into one frame and
// overflows the 1 MiB stack (0xC00000FD). Each case that builds one runs in its own lambda (its own frame), and
// fixtures that live longer hold theirs on the heap (heapOpening). Keep every test frame under 200 KiB.
#pragma once

#include "city_assets.h"
#include "city_particles.h"
#include "city_view.h"
#include "city_vehicle_fixture.h"
#include "filesystem.h"
#include "retail_animation.h"
#include "retail_events.h"
#include "retail_factions.h"
#include "retail_height.h"
#include "retail_hud.h"
#include "retail_material.h"
#include "retail_mission.h"
#include "retail_physics.h" // OG-419: cityStaticOverlap
#include "retail_player.h"
#include "retail_wanted_test_host.h"
#include "retail_script_vm.h"
#include "retail_achievements.h"
#include "retail_minimap.h"
#include "retail_random48.h"
#include "retail_save.h"
#include "retail_scene.h"
#include "retail_sprite.h"
#include "retail_visibility.h"
#include "texture.h"
#include "world_host_ai.h" // OG-345: GameObjectManager::spawnNPC's metatype rolls

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace city_collision {
// OG-490: CityPlayback::itemDrops for the fixtures without a renderer: NPC::die's Item::drop calls recorded in order, and
// Character::showBloodPuddle / removeBloodPuddle over a distinct non-NULL word per puddle (the item world's pooled scene).
struct CityItemDropRecorder final : CityItemDrops {
    struct Drop {
        int32_t metatype;
        std::array<float, 3> position;
        int32_t amount;
    };
    std::vector<Drop> drops;
    std::array<char, 64> puddleWords{};
    size_t puddles = 0, removedPuddles = 0;
    void dropItem(int32_t metatype, const std::array<float, 3>& position, int32_t amount) override
    {
        drops.push_back({metatype, position, amount});
    }
    void showBloodPuddle(void*& puddle) override
    {
        if (!puddle) puddle = &puddleWords.at(puddles++);
    }
    void removeBloodPuddle(void*& puddle) override
    {
        if (puddle) ++removedPuddles;
        puddle = nullptr;
    }
};

// A CityOpening built in place on the heap (`make` returns one by value; C++17 elides the copy into the new object).
template <typename Make> std::unique_ptr<CityOpening> heapOpening(Make&& make)
{
    return std::unique_ptr<CityOpening>(new CityOpening(make()));
}

inline CityTerrain flatTerrain()
{
    CityTerrain terrain;
    terrain.ground = {
        {{{-2000, -2000, 0}, {2000, -2000, 0}, {2000, 2000, 0}}},
        {{{-2000, -2000, 0}, {2000, 2000, 0}, {-2000, 2000, 0}}}
    };
    return terrain;
}

inline void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

// OG-264: the CHudManager +152 SpyGauge a condition list is bound to (StayBetween / ProtectCar reach it):
// RetailHudSpyGauge(140, 141, 143, 109, 177) over a sprite whose frame 140 has a 100-wide first module.
struct TestSpyGauge final : RetailSpyGaugeHud {
    RetailSprite sprite = [] {
        RetailSprite value;
        value.modules.push_back({0, 0, 0, 100, 16});
        value.parts.push_back({0, 0, 0, 0, 0});
        value.frames.resize(141);
        return value;
    }();
    RetailHudSpyGauge gauge{sprite, 140, 141, 143, 109, 177};
    void showSpyGauge(bool show) override { show ? gauge.show() : gauge.hide(); }
    void useSpyBGInSpyGauge() override { gauge.useSpyBG(); }
    void useDriveBadBGInSpyGauge() override { gauge.useDriveBadBG(); }
    void useDriveWellBGInSpyGauge() override { gauge.useDriveWellBG(); }
    void setSpyGaugePercentage(float value) override { gauge.setPercentage(value); }
    const RetailHudSpyGauge& spyGaugeComponent() const override { return gauge; }
};

// OG-149: the one Mission over a playback's condition list, bound as production binds it
// (CityRender::mission with CityMissionHost's RetailMissionConditionSlots and the frame tail's
// CityPlayback::presentMissionFailure; OG-264: the list reaches a CHudManager spy gauge). Callees outside
// the conditions change nothing here.
class PlaybackMission final : public RetailMissionHost {
public:
    PlaybackMission(CityPlayback& playback, const CityOpening& opening)
        : playback(playback), opening(opening), slots(playback.missionConditions), mission(text)
    {
        mission.load({{-1, 0, -1, {}, 0, 0, "intro", -1, 0}});
        playback.missionConditions.bindSpyGauge(&spyGauge);
    }
    // Mission::start(0, 0), then Mission::update until state 4 (the conditions are evaluated there).
    void play()
    {
        require(mission.start(*this, 0, 0), "Mission::start rejected the playback test record.");
        for (int step = 0; step < 100 && mission.getState() != 4; ++step) mission.update(*this, 100);
        require(mission.getState() == 4, "The playback test mission did not reach state 4.");
    }
    // GSFailure's retry: ScriptManager's s_failure path runs Mission::idle, and the rewound script's
    // MissionStart plays the mission again.
    void retry()
    {
        mission.idle(*this);
        play();
    }
    // One retail game update (Mission::update), then the frame tail's failure presentation.
    void update(int32_t elapsed)
    {
        mission.update(*this, elapsed);
        playback.presentMissionFailure(mission, presented);
    }

    void clearInCutscene() override {}
    void sampleAndSave() override {}
    void setText(int32_t, int32_t) override {}
    void setTouchScreenInputs(bool) override {}
    void loadIntroSprite(const std::string&) override {}
    void setIntroAnimation(int32_t) override {}
    void restartIntroAnimation() override {}
    int32_t introAnimation() override { return -1; }
    bool introAnimationOver() override { return true; }
    void updateIntroAnimation(int32_t) override {}
    void drawIntroAnimation() override {}
    void soundStop(int32_t) override {}
    void playPriorityAudio(int32_t) override {}
    void playSound(int32_t, bool) override {}
    bool hudVisible() override { return false; }
    void hideHud() override {}
    void showHud() override {}
    void resetWantedLevel() override {}
    bool screenPressed() override { return false; }
    bool blockingCommandsSkipped() override { return false; }
    bool inCinematic() override { return false; }
    void unloadAllSounds() override { ++unloadedSounds; } // OG-458: Mission::fail's nativeUnloadAllSounds
    void clearPhotoTargets() override {}
    void addCash(int32_t, int32_t) override {}
    void recordMissionCash(int32_t) override {}
    void recordMissionEnded() override {}
    int32_t ambientSound() override { return 101; }
    bool evaluateCondition(int32_t index, int32_t elapsed) override
    {
        slots.setFrame(playback.missionConditionFrame(opening));
        return slots.evaluate(index, elapsed);
    }
    int32_t conditionCause(int32_t index) override { return slots.cause(index); }
    void drawCondition(int32_t index) override { slots.draw(index); }
    void deleteCondition(int32_t index) override { slots.remove(index); }
    std::array<int32_t, 2> screenDimensions() override { return {480, 320}; }
    void drawRectangle(uint8_t, int32_t, int32_t) override {}

    CityPlayback& playback;
    const CityOpening& opening;
    RetailMissionConditionSlots slots;
    RetailMissionTextState text;
    RetailMission mission;
    int32_t presented = 0;
    int32_t unloadedSounds = 0;
    TestSpyGauge spyGauge;
};

// OG-115 script checks: RetailScriptExecution delegates to the Script VM. Fixtures build the
// payloads and the retail level facts (category/metatype/checkpoint data) the VM reads.
inline std::vector<uint8_t> scriptWord(int32_t value)
{
    const auto bits = static_cast<uint32_t>(value);
    return {static_cast<uint8_t>(bits >> 24), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
            static_cast<uint8_t>(bits)};
}

inline std::vector<uint8_t> scriptText(std::string_view value)
{
    auto bytes = scriptWord(static_cast<int32_t>(value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
    return bytes;
}

inline std::vector<uint8_t> scriptArgs(std::initializer_list<std::vector<uint8_t>> parts)
{
    std::vector<uint8_t> bytes;
    for (const auto& part : parts) bytes.insert(bytes.end(), part.begin(), part.end());
    return bytes;
}

inline const auto noDispatch = [](const CityScriptCommand&, int32_t) { return false; };

// OG-415: the ported melee AI (NPC::attackTarget() 0x2ff5d1, Character::punch 0x2f710d, Character::punched 0x2f6c45,
// NPC::Update 0x2ffe0d's get-up) over CityPlayback. Clips are synthetic: each id's interval is its own, a punch lasts
// 600 ms, the run / walk roots move 400 cm/s.
inline CityAnimationClip meleeTestClip(int32_t id, const char* name)
{
    uint32_t duration = 600;
    switch (id) {
    case 36: case 39: case 40: case 89: case 165: case 188: case 202: duration = 1000; break;
    case 83: case 84: case 85: duration = 400; break;
    case 86: case 175: duration = 800; break;
    case 162: duration = 500; break;
    case 164: duration = 700; break;
    case 143: duration = 300; break;
    case 50: duration = 1000; break; // OG-422: the gun clips' anim_ingame lengths
    case 51: duration = 866; break;
    case 52: duration = 100; break;
    case 53: duration = 200; break;
    case 54: duration = 267; break;
    case 140: duration = 134; break;
    // OG-498: the dual / two-handed gun clips and the two-handed idle / run (anim_ingame lengths)
    case 59: case 73: duration = 1000; break;
    case 60: duration = 1400; break;
    case 61: duration = 101; break;
    case 62: duration = 267; break;
    case 63: case 80: duration = 267; break;
    case 75: case 76: duration = 867; break;
    case 77: duration = 600; break;
    case 78: duration = 99; break;
    case 142: case 146: duration = 133; break;
    case 166: duration = 2000; break;
    case 189: duration = 733; break;
    default: break;
    }
    const int32_t start = id * 10000;
    CityAnimationClip clip{name, duration, {}, CityAnimationSource{uint32_t(id), start, start + int32_t(duration)}};
    if (id == 39 || id == 40 || id == 188 || id == 202 || id == 189) {
        CityAnimationChannel root{};
        root.transform = CityAnimationTransform::translation;
        root.target = "Bip01-node";
        root.clipStartMs = start;
        // OG-696: along the model's front (0, -1), as anim_ingame's: Character::updateAnimation turns the track itself.
        root.keys = CityAnimationKeys{{start, {0, 0, 0, 0}}, {start + int32_t(duration), {0, -400, 0, 0}}};
        clip.channels.push_back(root);
    }
    return clip;
}

inline std::map<int32_t, CityAnimationClip> meleeTestClips()
{
    std::map<int32_t, CityAnimationClip> clips;
    for (const auto& [id, name] : cityMeleeClipNames) clips.emplace(id, meleeTestClip(id, name));
    return clips;
}

// Loco_00's record words (shared_gameplay.gmap): +4 0x244, category 6, context 1, delay 500..1500, +392 weapon 1
// (the Beretta). OG-422: the unarmed tests below give the NPC weapon 0 (an NPCWeapon(Loco_00, 0)).
inline CityNpcRecord meleeTestRecord(uint32_t flags4 = 0x244, int32_t weapon = 0)
{
    return {flags4, {6, 1, 69, 1, 2, 0, 100, 1500, 500, 4000000, weapon}};
}

inline CityOpening meleeTestOpening(float attackerYaw)
{
    CityOpening opening;
    auto& route = opening.payphone.emplace();
    route.handRangeCm = 150; // Fists (metatype 50): range 150, cone 25, damage 12
    route.handConeDegrees = 25;
    route.handDamage = 12;
    // OG-453: the player's Weapon (WeaponManager::getCurrentWeapon: Fists) for PlayerTest::attack's range reads.
    route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
    route.cinematicPlacements.push_back({0, "Loco_00", {0, 0, 0}, {0, 0, attackerYaw}, true});
    auto& attacker = opening.actors.emplace_back();
    attacker.name = "Loco_00";
    attacker.scale = {1, 1, 1};
    attacker.payphoneOnly = true;
    attacker.npcRecord = meleeTestRecord();
    attacker.npcHealth = 100;
    attacker.combatClips = meleeTestClips();
    auto& player = opening.actors.emplace_back();
    player.name = "Player";
    player.handPunches = std::array{CityAnimationClip{"right", 100, {}}, CityAnimationClip{"left", 200, {}}};
    player.combatClips = meleeTestClips();
    return opening;
}

// OG-422: the armed NPC (NPC::attackTarget() 0x2ff5d1's gun branch, NPC::equipWeapon 0x2fe269, Character::shoot
// 0x2f55d1, LevelObject::CastRay 0x3179d5, Character::shooted 0x2f6b31, PlayerTest::applyDamage 0x30142d). The
// Characters have a synthetic skeleton: the weapon nodes 120 cm up, a skinned box from -10 to 180 cm.
inline CityScene armedTestModel()
{
    CityScene model;
    const auto node = [&](const char* name, int32_t parent, std::array<float, 3> translation) {
        CityNode entry{};
        entry.name = name;
        entry.parent = parent;
        entry.translation = translation;
        entry.rotation = {0, 0, 0, 1};
        entry.scale = {1, 1, 1};
        model.nodes.push_back(entry);
    };
    node("Bip01-node", -1, {0, 0, 0});
    node("r_h_weapon-node", 0, {20, 0, 120});
    node("l_h_weapon-node", 0, {-20, 0, 120});
    node("head-node", 0, {0, 0, 170});
    return model;
}

inline CitySkin armedTestSkin()
{
    CitySkin skin{};
    for (const size_t joint : {size_t(0), size_t(3)}) skin.joints.push_back({joint, retailSceneIdentity, ""});
    skin.jointBoundsCm = std::vector<std::array<std::array<float, 3>, 2>>{{{{-30, -30, -10}, {30, 30, 10}}},
                                                                          {{{-15, -15, -10}, {15, 15, 10}}}};
    return skin;
}

// The flat ground's heightmap (buffer 2's two triangles), as the teleport test binds it.
inline CityTerrain armedTestTerrain(float extent = 2000)
{
    auto terrain = flatTerrain();
    const float e = extent;
    terrain.ground = {{{{-e, -e, 0}, {e, -e, 0}, {e, e, 0}}}, {{{-e, -e, 0}, {e, e, 0}, {-e, e, 0}}}};
    terrain.groundNavigation = {{2, 0}, {2, 3}};
    const std::array<float, 3> translation{0, 0, 0};
    CityMesh heightmap;
    for (const auto& corner : std::vector<std::array<float, 3>>{{-extent, -extent, 0}, {extent, -extent, 0}, {extent, extent, 0}, {-extent, extent, 0}})
        heightmap.positions.push_back(corner);
    heightmap.buffers = {{"", {}}, {"", {}}, {"", {0, 1, 2, 0, 2, 3}}};
    CityNavigation arrays;
    arrays.buffers.resize(3);
    for (auto& buffer : arrays.buffers) {
        const auto count = &buffer == &arrays.buffers[2] ? 2u : 0u;
        buffer.roadFlags.assign(count, 0);
        for (size_t lane = 0; lane < buffer.neighbors.size(); ++lane)
            buffer.neighbors[lane].assign(count, lane < 6 ? UINT16_MAX : 0);
        buffer.overlaps.resize(count);
    }
    arrays.cliffVertexKeys.assign(heightmap.positions.size() * 2, 0);
    terrain.bindHeightmap(heightmap, arrays, translation);
    return terrain;
}

inline CityOpening armedTestOpening(float attackerYaw)
{
    auto opening = meleeTestOpening(attackerYaw);
    auto& route = *opening.payphone;
    // metatypes.gmap: Fists (50) and the Beretta (8): range 2000, cone 35, damage 40, 3 shots/s, clip 12.
    route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
    route.weaponMetatypes[8] = CityWeaponMetatype{"Beretta", 1, 12, 35, 40, 1, "beretta_flash.bdae", false, false,
                                                  2000, 3, 1, "gun_beretta.bdae"};
    CityNode dummy{};
    dummy.name = "flash_dummy_gun-node";
    dummy.parent = -1;
    dummy.translation = {25, 0, 6.5f};
    dummy.rotation = {0, 0, 0, 1};
    dummy.scale = {1, 1, 1};
    route.weaponModels[8] = {dummy, true};
    for (auto& actor : opening.actors) {
        actor.model = armedTestModel();
        actor.skins = {armedTestSkin()};
        actor.scale = {1, 1, 1};
    }
    opening.actors.front().npcRecord = meleeTestRecord(0x244, 1);
    return opening;
}

// The suites, by translation unit. city_collision.cpp's wmain calls them in the original order.

// city_collision_world.cpp: collision, walls, ground, navigation, spawning, scene assembly, materials, particles.
void walkAndSlide();
void simulateParticles();
void verifyIndexedMaterialLoader();
void verifyMaterialModes();
void checkSpawnRules();
void checkAuthoredYaw(); // OG-659
void checkSpawnScheduler();
void checkSpawnFrameCenters();
void checkSpawnListZeroWalk();
void checkListZeroAddOrder();
void checkReleasedCarListZero(); // OG-484
void checkBlockingTutorialFrame();
void checkAmbientPedestrianWalk();
void checkAmbientVehicleDrive();
void checkNavigationWaypoint();
void checkNavigationRestrictions();
void checkNavigationScoring();
void checkStackedNavigationGround();
void checkIndexedGround();
void checkGroundLinks();
void checkIndexedWalls();
void checkStaticPlane();
void checkReflectionMetadata();
void checkNodeProperties();
void checkCityFrustum();

// city_collision_script.cpp: the Script VM, its commands, and the mission and its conditions.
void verifyTaggedKillTargets();
void verifyScriptExecution();
void verifyScriptChapterCommands();
void verifyScriptTutorialMenuStack();
void verifyActorMovement();
void verifyStopObject();
void verifyWaitForLock();
void verifyActorAttackFactions();
void verifyWaitKilled();
void verifyScriptWait();
void verifyScriptCheckpoints();
void verifyScriptEscape();
void verifyScriptAudio();
void verifyScriptConditions();
void verifyMissionCompletion();
void verifyScriptReset();
void verifyScriptTick();
void verifyWantedEscape();
void verifyCinematicCommands();
void verifyScriptCameras();
void verifyScriptFades();
void verifyScriptActors();
void verifyMissionStart();
void verifyScriptDialogueAndWeaponHud();
void verifyScriptDialogueMenuHooks(); // OG-491
void verifyCityHudState();            // OG-502
void verifyCityTimelineBars();        // OG-539
void verifyCitySkippedCinematic();    // OG-541
void verifyCityDrivingHud();          // OG-506
void verifyWaitStolen();
void verifyStayBetween();
void verifyStayWithin();
void verifyMissionConditions();
void verifyMissionConditionOrder();
void verifyLostRaceFailure();
void verifyFailureReason();
void verifyRetryRewind();
void verifyRetrySeatTest();
void verifyFailureScreenStop();

// city_collision_fight.cpp: the NPC melee and armed fight AI.
void verifyMeleeAi();
void verifyFightUpdateSplit();
void verifyFightNpcListZero();
void verifyCinematicNpcUpdate();
void verifyFightNpcDespawn(); // OG-418
void verifyArmedNpc();
void verifyFightAllyAndSearchRange();
void verifyFightAi();
void verifyCharacterBodies(); // OG-485

// city_collision_lock.cpp: the player's lock, camera tap lock and punch.
void verifyPlayerLock();
void verifyCameraTapLock();
void verifyNoLockPunch();
void verifyCameraFinger(); // OG-454
void verifyPlayerPunchSwing();
void verifyPlayerCombatInput(); // OG-457
void verifyPlayerControlLocks(); // OG-461
void verifyPlayerControlLockRemainder(); // OG-465

// city_collision_camera.cpp: the production CameraManager and the gameplay movement axes.
void verifyProductionCameraManager();
void verifySkippedCinematicCamSet(); // OG-556
void verifyExplosionCameraShake();
void verifySharedRandom48Stream();
void verifyVehicleCamera();
void verifyFollowCameraGoBehind();
void verifyGameplayMovementAxes();

// city_collision_vehicles.cpp: vehicle lights, and the retail opening car's door sounds and camera (--vehicles).
void verifyVehicleLights();
void verifyDoorSounds(const CityActor& retailCar);
void verifyScriptRetailVehicle(const CityActor& retailCar); // OG-175
void verifyUnreleasedDriveWellVehicle(const CityActor& retailCar); // OG-472
void verifyLeftCar(const CityActor& retailCar); // OG-579
void verifyLastUsedCarRelocation(const CityActor& retailCar); // OG-495
void verifyFailureCinematicPlayerCallees(); // OG-495
void verifyPedestrianBodies(const CityActor& retailCar); // OG-442 / OG-487
void verifyFightNpcCarHits(const CityActor& retailCar);  // OG-487
void verifyPlayerScriptPosition(const CityActor& retailCar); // OG-646
void verifyAmbientExplosionVictims(const CityActor& retailCar); // OG-427
void verifyPedestrianFlee(const CityActor& retailCar);           // OG-501
void verifyPedestrianCop(const CityActor& retailCar);             // OG-524
void verifyPedestrianCrew(const CityActor& retailCar, bool carDespawns); // OG-537, OG-621
void verifyThrownOutDriver(const CityActor& retailCar, bool aggressive, bool noGround = false); // OG-686, OG-672
// city_collision_pull_out.cpp
void verifyPlayerPulledOut(const CityActor& retailCar); // OG-595
void verifyVehicleDoors(const CityActor& retailCar);    // OG-546, OG-703, OG-707
// OG-546: the retail animator database of the --vehicles run (city_collision.cpp), which gives a fixture's cars their door
// animators (cityBindExplosionAnimators before the first car).
RetailColladaAnimatorDatabase& vehicleFixtureAnimators(RetailColladaAnimatorDatabase* set = nullptr);

// city_collision_spy_target.cpp
void verifySpiedTarget(); // OG-697
void verifySpiedTargetInCarSensor(const CityActor& retailCar);
void verifyVehicleCameraAfterOpening(const CityActor& retailCar);
void verifyOverlappingSpawnDepenetration(const CityActor& retailCar); // OG-419
// OG-419: the deepest overlap of a Vehicle chassis with its world's static bodies (separation in cm, negative:
// inside; +infinity: no contact): the static shape's filter category (1: a CreateStaticBodies Plane or Jump, 0: a
// PhysicAttributes local cliff), whether it is a Jump surface (Box2DUserInfo +24), its group, the chassis shape's
// group, the static body's Box2DUserInfo Z words and position (m), and the Z interval ContactFilter::ShouldCollide
// 0x31dc7d gives that body against the car (verticalBounds: a Jump's lowest..highest of its four words; a cliff's, or
// inside insideRetailHeightRectangle, first..second; else -999999..second); and the hull's ContactFilter box (its skin
// node's getTransformedBoundingBox, Box2DUserInfo +4).
struct CityStaticOverlap {
    float separationCm = std::numeric_limits<float>::infinity();
    uint16_t category = 0;
    bool jump = false;
    int16_t group = 0, chassisGroup = 0;
    RetailPhysicsZBounds staticCm{};
    std::array<float, 2> staticPositionM{};
    RetailPhysicsZBounds filterCm{};
};
CityStaticOverlap cityStaticOverlap(b2Body& chassis, std::vector<CityStaticOverlap>* every = nullptr);
RetailPhysicsZBounds cityHullFilterBox(b2Body& chassis);

// city_collision_assets.cpp: the retail-data checks of the asset mode (scripts, opening, payphone, retry).
void poseRetailDoor(const std::filesystem::path& root);
void verifyRetailRespawnTargets(const CityAssets& city);
void verifyRetailScriptTransformations(const CityAssets& city); // OG-646

// city_collision_script.cpp (OG-468): PlayerTest::Respawn's nearest metatype-125 object.
void verifyRespawnNearest();
// OG-471: GSFailure::update's despawn of the +4 bit 7 list-0 objects after Respawn.
void verifyFailureDespawnObjects();
} // namespace city_collision
