// city_collision_test's driver: the suites (city_collision_fixture.h) in their original order, the --vehicles
// fixtures, and with a data directory the retail-data checks.
#include "city_collision_fixture.h"
#include "retail_collada_animator.h"

using namespace city_collision;

int wmain(int argc, wchar_t** argv)
{
    // OG-425: --vehicles <data> runs only the fixtures that drive the retail opening car's Vehicle (the player car
    // needs its Structs::Car record), so ctest can run them without the rest of the retail-data checks.
    if (argc == 3 && std::wstring(argv[1]) == L"--vehicles") {
        try {
            ResourceFileSystem files{std::filesystem::path(argv[2])};
            const auto city = loadCityAssets(files);
            CityAnimationLibraries libraries(files);
            // OG-448: on the heap (city_collision_fixture.h); a CityOpening is about 77 KiB of Debug stack.
            const auto openingOwner =
                heapOpening([&] { return loadCityOpening(files, city, RetailLanguage::english, libraries); });
            const auto& opening = *openingOwner;
            const auto& retailCar = cityRetailVehicleActor(opening);
            RetailColladaAnimatorDatabase animators(files);
            vehicleFixtureAnimators(&animators);
            verifyDoorSounds(retailCar);
            verifyScriptRetailVehicle(retailCar);
            verifyUnreleasedDriveWellVehicle(retailCar);
            verifyLeftCar(retailCar); // OG-579
            verifyLastUsedCarRelocation(retailCar);
            verifyPedestrianBodies(retailCar);
            verifyFightNpcCarHits(retailCar);
            verifyPlayerScriptPosition(retailCar); // OG-646
            verifyAmbientExplosionVictims(retailCar);
            verifyPedestrianFlee(retailCar);
            verifyPedestrianCop(retailCar);
            verifyPedestrianCrew(retailCar, false);
            verifyPedestrianCrew(retailCar, true); // OG-621
            verifyThrownOutDriver(retailCar, false); // OG-686
            verifyThrownOutDriver(retailCar, true);
            verifyThrownOutDriver(retailCar, false, true);
            verifyPlayerPulledOut(retailCar); // OG-595
            verifyVehicleDoors(retailCar);    // OG-546
            verifySpiedTargetInCarSensor(retailCar); // OG-697
            verifyVehicleCameraAfterOpening(retailCar);
            verifyOverlappingSpawnDepenetration(retailCar); // OG-419
            std::cout << "city_collision vehicle fixtures passed\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc > 2) {
        std::cerr << "Usage: city_collision_test [extracted game data directory] | --vehicles <data directory>\n";
        return 2;
    }
    try {
        verifyGameplayMovementAxes();
        checkCityFrustum();
        checkNodeProperties();
        checkReflectionMetadata();
        checkStaticPlane();
        checkNavigationWaypoint();
        checkNavigationRestrictions();
        checkNavigationScoring();
        checkStackedNavigationGround();
        checkIndexedGround();
        checkGroundLinks();
        checkIndexedWalls();
        checkSpawnRules();
        checkAuthoredYaw();
        checkSpawnScheduler();
        checkSpawnFrameCenters();
        checkSpawnListZeroWalk();
        checkListZeroAddOrder();
        checkReleasedCarListZero();
        checkBlockingTutorialFrame();
        checkAmbientPedestrianWalk();
        checkAmbientVehicleDrive();
        verifyVehicleLights();
        walkAndSlide();
        simulateParticles();
        verifyTaggedKillTargets();
        verifyScriptExecution();
        verifyScriptChapterCommands();
        verifyScriptTutorialMenuStack();
        verifyIndexedMaterialLoader();
        verifyMaterialModes();
        verifyActorMovement();
        verifyStopObject();
        verifyWaitKilled();
        verifyWaitForLock();
        verifyActorAttackFactions();
        verifyScriptWait();
        verifyScriptCheckpoints();
        verifyScriptEscape();
        verifyScriptAudio();
        verifyScriptConditions();
        verifyMissionCompletion();
        verifyScriptReset();
        verifyScriptTick();
        verifyWantedEscape();
        verifyCinematicCommands();
        verifyScriptCameras();
        verifyScriptFades();
        verifyScriptActors();
        verifyMissionStart();
        verifyScriptDialogueAndWeaponHud();
        verifyScriptDialogueMenuHooks(); // OG-491
        verifyCityHudState();            // OG-502
        verifyCityTimelineBars();        // OG-539
        verifyCitySkippedCinematic();    // OG-541
        verifyCityDrivingHud();          // OG-506
        verifyWaitStolen();
        verifyMeleeAi();
        verifyFightUpdateSplit();
        verifyFightNpcListZero();
        verifyCinematicNpcUpdate();
        verifyFightNpcDespawn();
        verifyArmedNpc();
        verifyCharacterBodies();
        verifyFightAi();
        verifyFightAllyAndSearchRange();
        verifyPlayerLock();
        verifySpiedTarget(); // OG-697
        verifyFailureCinematicPlayerCallees(); // OG-495
        verifyCameraTapLock();
        verifyNoLockPunch();
        verifyCameraFinger();
        verifyPlayerPunchSwing();
        verifyPlayerCombatInput();
        verifyPlayerControlLocks();
        verifyPlayerControlLockRemainder();
        verifyExplosionCameraShake();
        verifySharedRandom48Stream();
        verifyProductionCameraManager();
        verifySkippedCinematicCamSet(); // OG-556
        verifyFollowCameraGoBehind();
        verifyStayBetween();
        verifyStayWithin();
        verifyMissionConditions();
        verifyMissionConditionOrder();
        verifyLostRaceFailure();
        verifyFailureReason();
        verifyRetryRewind();
        verifyRetrySeatTest();
        verifyFailureScreenStop();
        verifyRespawnNearest();
        verifyFailureDespawnObjects();
        verifyVehicleCamera();
        if (argc == 2) poseRetailDoor(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
