// city_collision_test (OG-448 split): the production CameraManager and the gameplay movement axes.
#include "city_collision_fixture.h"

namespace city_collision {
namespace {
// OG-148: the production camera is the original CameraManager (retail_camera, CAMERA.md). These
// checks drive it through the production host (CityCameraWorld/CityCameraScene) and compare the
// node with the original formulas.
struct CameraFixture {
    // OG-448: the opening on the heap (city_collision_fixture.h), so that a test can hold several fixtures.
    std::unique_ptr<CityOpening> worldOwner = std::make_unique<CityOpening>();
    CityOpening& world = *worldOwner;
    CityTerrain terrain = flatTerrain();
    CityPlayback playback;
    RetailRandom48 random; // OG-345: the application's lrand48 stream the camera borrows
    CityCameraWorld camera;
    CameraFixture()
    {
        camera.random = &random;
        CityActor player{};
        player.name = "Player";
        player.scale = {1, 1, 1};
        world.actors.push_back(std::move(player));
    }
    CityCameraScene scene() { return {world, terrain, playback}; }
    void update(double ms) { cityCameraUpdate(camera, scene(), ms); }
    const RetailCameraNode& node() const { return camera.manager.node; }
};

bool near3(const std::array<float, 3>& a, const std::array<float, 3>& b, float tolerance = 0.01f)
{
    return std::abs(a[0] - b[0]) <= tolerance && std::abs(a[1] - b[1]) <= tolerance && std::abs(a[2] - b[2]) <= tolerance;
}

} // namespace

// OG-556: CamSet (12) read while blocking commands are skipped enters mode 3 with transition 0 (Script::executeCommand
// 0x33b5e8..0x33b600, the 0.0f at 0x33b77c) instead of argument2 / 1000.0f: CityCameraTimeline::advance with the run's
// CityCinematicSkips snaps a CamSet in a skipped span; one outside it (and every CamSet without skips) keeps its blend.
void verifySkippedCinematicCamSet()
{
    const CityCamera first{{100, 700, 400}, {100, 0, 100}, 2000, 60, 1};
    const CityCamera second{{-300, 200, 600}, {0, 0, 100}, 2000, 60, 1};
    const std::vector<CityCameraMove> moves{{first, first, 0, 0}, {second, second, 1000, 15000}};
    CityCinematicSkips skips;
    skips.spans.emplace_back(500., 4999.9);
    CameraFixture skipped;
    skipped.playback.player = CityPlayerPose{{200, 50, 0}, 90};
    cityCameraLoad(skipped.camera, skipped.scene(), true);
    CityCameraTimeline timeline;
    timeline.advance(skipped.camera, skipped.scene(), &moves, moves, std::nullopt, 0, 0, &skips);
    skipped.update(16);
    timeline.advance(skipped.camera, skipped.scene(), &moves, moves, std::nullopt, 0, 4999.9, &skips);
    require(skipped.camera.manager.mode == 3 && skipped.camera.manager.positionTransition.duration == 0.f,
            "A CamSet read while blocking commands were skipped kept its transition.");
    skipped.update(16);
    require(near3(skipped.node().position, second.eye, 0.001f) && near3(skipped.node().target, second.target, 0.001f),
            "A skipped CamSet did not snap to its SceneCamera.");
    CameraFixture played;
    played.playback.player = CityPlayerPose{{200, 50, 0}, 90};
    cityCameraLoad(played.camera, played.scene(), true);
    CityCameraTimeline unskipped;
    unskipped.advance(played.camera, played.scene(), &moves, moves, std::nullopt, 0, 0, &skips);
    played.update(16);
    unskipped.advance(played.camera, played.scene(), &moves, moves, std::nullopt, 0, 4999.9);
    require(played.camera.manager.mode == 3 && played.camera.manager.positionTransition.duration == 15.f,
            "An unskipped CamSet did not blend over argument2 / 1000.");
    played.update(16);
    require(!near3(played.node().position, second.eye, 1.f), "An unskipped CamSet snapped.");
    std::cout << "  OG-556 skipped CamSet: transition 0 (0x33b5e8), unskipped 15 s blend.\n";
}

void verifyProductionCameraManager()
{
    // World load: far 9000, enterMode(0, player, 0, 0) and touch input outside a cinematic.
    CameraFixture f;
    f.playback.player = CityPlayerPose{{200, 50, 0}, 90};
    cityCameraLoad(f.camera, f.scene(), false);
    require(f.node().farValue == 9000.f && f.camera.manager.touchScreenInputs && f.camera.manager.mode == 0,
            "World load did not set far 9000, follow mode and touch input.");
    f.update(16);
    // FollowCamera::init: 450 behind GetFront (yaw 90: front (1,0,0)), eye Z = player Z + 150,
    // look-at the physics ground + 180; the Character camera offset points from the player to the eye.
    require(near3(f.node().position, {-250, 50, 150}) && near3(f.node().target, {200, 50, 180}),
            "FollowCamera::init did not place the eye 450 behind the player front.");
    require(near3(f.playback.playerCameraOffset, {-1, 0, 0}, 0.0001f),
            "FollowCamera::init did not write the Character camera offset.");
    // Walking: the eye translates with the player along the camera offset and keeps its height
    // above the ground; it does not rotate with the player's heading.
    f.playback.player->position = {260, 80, 20};
    f.playback.player->yaw = 0;
    f.update(16);
    require(near3(f.node().position, {-190, 80, 170}) && near3(f.node().target, {260, 80, 200}),
            "Follow camera did not translate along the Character camera offset.");
    // A moving player's basis is player - CameraManager::getPosition(): forward (1,0,0) here.
    const auto forward = cityCameraMoveForward(f.camera, f.scene());
    require(std::abs(forward[1]) < 0.001f && forward[0] > 0, "Movement basis does not come from the camera position.");

    // Drag: updateAngles doubles dx on foot; the rate is radians per second through fromAngleAxis.
    // dx 8 -> 2 * 8 = 16 -> ((16 / 480) * 100) * 600 / 1000 = 2 rad/s; 100 ms -> 0.2 rad yaw.
    const auto before = f.node().position;
    const auto pivot = f.playback.player->position;
    cityCameraTouch(f.camera, {8, 0}, 1000, false, false);
    f.update(100);
    const auto angleBefore = std::atan2(before[1] - pivot[1], before[0] - pivot[0]);
    const auto& eye = f.node().position;
    const auto angleAfter = std::atan2(eye[1] - pivot[1], eye[0] - pivot[0]);
    // fromAngleAxis(+0.2, +Z) through quaternion * vector turns the eye clockwise seen from +Z.
    const auto yawStep = std::remainder(angleAfter - angleBefore, 6.2831853f);
    require(std::abs(yawStep + 0.2f) < 0.002f,
            "Camera drag did not apply the original radians-per-second yaw rate.");
    require(std::abs(f.playback.playerCameraOffset[1]) > 0.1f, "Camera drag did not rewrite the camera offset.");
    // Release: more than 499 ms after the first touch (or more than 9 summed pixels) is a drag.
    require(cityCameraRelease(f.camera, f.scene(), 1600, false, false, 0) == RetailCameraReleaseAction::drag,
            "A long press was not classified as a drag release.");
    const auto heldEye = f.node().position;
    f.update(100);  // release frame: elapsed 0, no rotation
    require(near3(f.node().position, heldEye, 0.05f), "The release frame rotated the camera.");

    // Tap / double tap: unsigned now - last <= 499 ms.
    cityCameraTouch(f.camera, {}, 3000, false, false);
    require(cityCameraRelease(f.camera, f.scene(), 3000, false, false, 0) == RetailCameraReleaseAction::tap,
            "A short press was not a tap.");
    cityCameraTouch(f.camera, {}, 3500, false, false);
    require(cityCameraRelease(f.camera, f.scene(), 3500, false, false, 0) == RetailCameraReleaseAction::tap,
            "A 500 ms gap counted as a double tap.");
    cityCameraTouch(f.camera, {}, 3999, false, false);
    f.playback.locoLockTarget = "nobody";
    require(cityCameraRelease(f.camera, f.scene(), 3999, false, false, 0) == RetailCameraReleaseAction::doubleTap &&
                !f.playback.locoLockTarget && f.camera.manager.mode == 0,
            "An on-foot double tap did not clear the player target (PlayerTest::_SetTarget(0, true)).");
    require(f.camera.manager.positionTransition.duration == 0.3f,
            "An on-foot double tap with flags240 & 0xfe clear did not re-enter follow over 0.3 s.");
    f.update(400);
    f.update(16);

    // CamSet (0 ms) holds the SceneCamera pose; CamDefault blends back to a fresh FollowCamera::init.
    const CityCamera shot{{100, 700, 400}, {100, 0, 100}, 2000, 60, 1};
    cityCameraSceneShot(f.camera, f.scene(), shot, 0);
    require(!f.camera.manager.touchScreenInputs, "CamSet did not disable touch input.");
    f.update(16);
    require(near3(f.node().position, shot.eye, 0.001f) && near3(f.node().target, shot.target, 0.001f),
            "A 0 ms CamSet did not write the SceneCamera pose in one frame.");
    const auto heldShot = f.node().position;
    cityCameraTouch(f.camera, {50, 0}, 5000, false, false);
    f.update(100);
    require(f.node().position == heldShot, "Scene mode accepted a camera drag.");
    cityCameraDefault(f.camera, f.scene(), 400);
    require(f.camera.manager.touchScreenInputs && f.camera.manager.mode == 0, "CamDefault did not return to follow.");
    const auto followEye = f.camera.manager.follow.position;
    f.update(200);
    for (size_t axis = 0; axis < 3; ++axis)
        require(std::abs(f.node().position[axis] - (shot.eye[axis] + (followEye[axis] - shot.eye[axis]) * 0.5f)) < 0.01f,
                "CamDefault did not interpolate linearly towards the frozen FollowCamera::init pose.");
    f.update(200);
    require(near3(f.node().position, followEye), "CamDefault did not finish at the FollowCamera::init pose.");
    f.update(16);  // enter(), then follow updates resume

    // Pitch limits: the angle from +Z must stay inside [45, 80] degrees.
    for (int i = 0; i < 40; ++i) {
        cityCameraTouch(f.camera, {0, 3}, 6000 + i, false, false);
        f.update(100);
    }
    const auto& high = f.node().position;
    const auto& look = f.playback.player->position;
    const auto toEye = std::array<float, 3>{high[0] - look[0], high[1] - look[1], high[2] - look[2]};
    const auto polar = std::acos(toEye[2] / std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2])) *
                       57.29578f;
    require(polar >= 44.5f && polar < 60.f, "Vertical drag did not stop at the original 45 degree pitch limit.");

    // CamDefault with the player in a car: enterMode(2, car, 0.1).
    CameraFixture car;
    car.world.vehicleActor = 1;
    CityActor lincoln{};
    lincoln.scale = {1, 1, 1};
    lincoln.vehicleCamera = CityVehicleCamera{820, 290, 250, 0, 600};
    car.world.actors.push_back(std::move(lincoln));
    car.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    car.playback.vehicle = CityVehiclePose{{100, 200, 10}, 0};
    car.playback.vehicle->occupied = true;
    cityCameraLoad(car.camera, car.scene(), false);
    cityCameraDefault(car.camera, car.scene(), 750);
    require(car.camera.manager.mode == 2 && car.camera.manager.positionTransition.duration == 0.1f,
            "CamDefault in a car did not enter the vehicle camera over 0.1 s.");
    car.update(100);
    car.update(16);
    require(car.camera.vehicleCameraEnters == 1, "Vehicle::onCameraEnter did not run once after the transition.");
    // Double tap in a car: stationary (getVelDirec 0) recentres over 0.3 s; moving does nothing.
    car.playback.vehicle->speed = 10;
    cityCameraDoubleTap(car.camera, car.scene(), 0);
    require(car.camera.manager.positionTransition.progress >= 1.f, "Double tap reset a moving vehicle camera.");
    car.playback.vehicle->speed = 0;
    cityCameraDoubleTap(car.camera, car.scene(), 0);
    require(car.camera.manager.mode == 2 && car.camera.manager.positionTransition.duration == 0.3f &&
                car.camera.manager.positionTransition.end == std::array<float, 3>{100, 1020, 300},
            "Stationary double tap did not re-enter the vehicle camera behind the car over 0.3 s.");
}

void verifyExplosionCameraShake()
{
    CameraFixture f;
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(f.camera, f.scene(), false);
    f.update(16);
    f.update(16);
    const auto eye = f.node().position, target = f.node().target;
    // A transition suspends the shake: the timer does not advance and lrand48 is not drawn.
    f.playback.cameraShakeTimer = 1000;
    cityCameraEnterMode(f.camera, f.scene(), 0, CityCameraWorld::player, 0.5f, 0);
    f.update(100);
    require(f.playback.cameraShakeTimer == 1000, "A camera transition advanced the explosion shake.");
    f.update(500);
    RetailRandom48 expected;
    f.update(16);  // enter(), then the first shaken frame (1000 - 16)
    for (int i = 0; i < 3; ++i) expected.lrand48();
    // t += elapsed * -1000; amount (100 * t / 1000) * ((lrand48 % 100) / 100) per axis, X, Y, Z.
    f.update(500);
    require(f.playback.cameraShakeTimer == 484, "Explosion shake lost its original decay.");
    const float amount = 100.f * 484.f / 1000.f;
    std::array<float, 3> offset{};
    for (auto& axis : offset) axis = amount * (static_cast<float>(expected.lrand48() % 100) / 100.f);
    for (size_t axis = 0; axis < 3; ++axis)
        require(std::abs(f.node().position[axis] - (eye[axis] + offset[axis])) < 0.001f &&
                    std::abs(f.node().target[axis] - (target[axis] + offset[axis])) < 0.001f,
                "Explosion shake did not add the same lrand48 offset to the eye and target.");
    f.update(600);
    require(f.playback.cameraShakeTimer == 0 && near3(f.node().position, eye, 0.001f), "Explosion shake did not expire.");
}

// OG-345: the original draws every lrand48 call from libc's one process-wide stream, seeded once by
// Application::Init 0x2d56ea from the device clock. Two subsystems borrowing the application stream (the
// camera shake, CameraManager::update 0x33283c..0x332848, and GameObjectManager::spawnNPC 0x3162dc / 0x3162ce
// / 0x316238) must see consecutive values of that one stream in their call order.
void verifySharedRandom48Stream()
{
    CameraFixture f;
    RetailSimulatedClock clock;
    clock.advance(0x2271);
    require(retailApplicationSeedRandom48(f.random, clock) == 0x2271 &&
                f.random.state() == ((std::uint64_t{0x2271} << 16) | 0x330eu),
            "Application::Init did not srand48 the device clock's getRealTime.");
    RetailRandom48 expected;
    expected.srand48(0x2271);
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(f.camera, f.scene(), false);
    f.update(16);
    f.update(16);
    const auto eye = f.node().position, target = f.node().target;
    require(f.random.state() == expected.state(), "The camera drew lrand48 without a shake.");
    f.playback.cameraShakeTimer = 1000;
    cityCameraEnterMode(f.camera, f.scene(), 0, CityCameraWorld::player, 0.5f, 0);
    f.update(100);
    f.update(500);
    f.update(16); // the first shaken frame: draws 1..3 (X, Y, Z)
    for (int i = 0; i < 3; ++i) expected.lrand48();
    require(f.random.state() == expected.state(), "The camera shake did not draw three values of the shared stream.");
    // spawnNPC(-1, -1, -1): variant (draw 4), chance (draw 5), roll (draw 6) on the same stream.
    RetailRandom48 twin;
    twin.srand48(0x2271);
    for (int i = 0; i < 3; ++i) twin.lrand48();
    const auto metatype = retailGameObjectManagerSpawnNpcMetatype(f.random, -1, -1, -1);
    require(metatype == retailGameObjectManagerSpawnNpcMetatype(twin, -1, -1, -1),
            "spawnNPC did not roll draws 4..6 of the shared stream.");
    for (int i = 0; i < 3; ++i) expected.lrand48();
    require(f.random.state() == expected.state(), "spawnNPC did not draw three values after the camera shake.");
    // The next shaken frame continues with draws 7..9.
    f.update(500);
    require(f.playback.cameraShakeTimer == 484, "Explosion shake lost its original decay.");
    const float amount = 100.f * 484.f / 1000.f;
    for (size_t axis = 0; axis < 3; ++axis) {
        const float offset = amount * (static_cast<float>(expected.lrand48() % 100) / 100.f);
        require(std::abs(f.node().position[axis] - (eye[axis] + offset)) < 0.001f &&
                    std::abs(f.node().target[axis] - (target[axis] + offset)) < 0.001f,
                "The second shaken frame did not draw the shared stream after spawnNPC.");
    }
    require(f.random.state() == expected.state(), "The shared stream was not left after draw 9.");
    // An unbound camera stream throws instead of drawing a private one.
    CameraFixture unbound;
    unbound.camera.random = nullptr;
    unbound.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(unbound.camera, unbound.scene(), false);
    unbound.update(16);
    unbound.update(16);
    unbound.playback.cameraShakeTimer = 1000;
    cityCameraEnterMode(unbound.camera, unbound.scene(), 0, CityCameraWorld::player, 0.5f, 0);
    bool threw = false;
    try {
        unbound.update(100);
        unbound.update(500);
        unbound.update(16);
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "A shaken frame without the application's lrand48 stream did not throw.");
}

void verifyVehicleCamera()
{
    CameraFixture f;
    f.world.vehicleActor = 1;
    CityActor car{};
    car.scale = {1, 1, 1};
    car.vehicleCamera = CityVehicleCamera{820, 290, 250, 0, 600};  // side 820, min 600
    f.world.actors.push_back(std::move(car));
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    f.playback.vehicle = CityVehiclePose{{0, 0, 0}, 0};
    f.playback.vehicle->occupied = true;
    cityCameraLoad(f.camera, f.scene(), false);
    cityCameraEnterMode(f.camera, f.scene(), 2, CityCameraWorld::vehicle, 0, 0);
    f.update(16);
    // VehicleCamera::init: eye = position - GetFront * side, Z + positionHeight; look-at
    // position + GetFront * lookAhead, Z + lookHeight. Yaw 0: GetFront (0,-1,0).
    require(f.node().position == std::array<float, 3>{0, 820, 290} && f.node().target == std::array<float, 3>{0, 0, 250},
            "VehicleCamera::init did not place the eye behind the car.");
    f.update(16);
    auto& vehicle = f.camera.manager.vehicle;
    require(vehicle.distance == 820, "Vehicle camera distance did not start at the side distance.");
    // Behind the car (facing . +0x50 < -0.9, exactly -1 excluded): + side * (dSpeed / 1000) *
    // elapsed, clamped to side. The car turned 10 degrees under the trailing eye.
    f.playback.vehicle->yaw = 10;
    f.playback.vehicle->speed = 1000;  // GetSpeed 36 km/h
    f.update(100);
    require(vehicle.distance == 820, "Accelerating behind the car exceeded the side distance.");
    f.playback.vehicle->speed = 0;
    f.update(100);
    require(std::abs(vehicle.distance - (820 + 820 * (-36.f / 1000) * 0.1f)) < 0.01f,
            "Braking behind the car did not shorten the vehicle camera distance.");
    for (int i = 0; i < 40; ++i) {
        f.playback.vehicle->speed = i % 2 ? 0.f : 8000.f;
        f.update(100);
    }
    require(vehicle.distance >= 600 && vehicle.distance <= 820, "Vehicle camera distance left [min, side].");
    // The eye trails the car: it keeps its direction from the car while the car moves forward.
    f.playback.vehicle->speed = 1000;
    f.playback.vehicle->position = {0, -100, 0};
    f.update(16);
    require(std::abs(f.node().position[0]) < 0.01f && f.node().position[1] > 0, "Vehicle camera stopped trailing the car.");
    // The car turns: the eye keeps trailing behind it (orbit only applies beyond |dot| 0.5).
    f.playback.vehicle->yaw = 40;
    f.update(16);
    const auto eye = f.node().position;
    require(std::hypot(eye[0], eye[1] + 100) > 590 && std::hypot(eye[0], eye[1] + 100) < 830 && eye[2] == 290,
            "Vehicle camera lost its distance or height while the car turned.");
    // goToSide (PlayerTest leaving the car): 0.3 s to the side, distance side.
    cityCameraGoToSide(f.camera, f.scene(), true);
    require(f.camera.manager.positionTransition.duration == 0.3f, "goToSide did not start its 0.3 s transition.");
}

void verifyFollowCameraGoBehind()
{
    // OG-174: PlayerTest::initDriving 0x301911 calls CameraManager::goBehind 0x332201 with +368,
    // the car the player walks to. cityCameraGoBehind binds it to the production player car:
    // FollowCamera::goBehind 0x3339bd puts the eye 450 behind the player, away from the car,
    // Z + 150, looks at the player Z + 180, and the manager blends both in 0.3 s.
    CameraFixture f;
    f.world.vehicleActor = 1;
    CityActor car{};
    car.scale = {1, 1, 1};
    f.world.actors.push_back(std::move(car));
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    f.playback.vehicle = CityVehiclePose{{300, 400, 0}, 0};
    cityCameraLoad(f.camera, f.scene(), false);
    f.update(16);
    const auto before = f.camera.manager.follow.position;
    cityCameraGoBehind(f.camera, f.scene(), CityCameraWorld::vehicle);
    const auto& manager = f.camera.manager;
    require(near3(manager.follow.position, {-270, -360, 150}) && near3(manager.follow.lookAt, {0, 0, 180}),
            "FollowCamera::goBehind did not move the eye behind the player, away from the car.");
    require(manager.positionTransition.duration == 0.3f && near3(manager.positionTransition.start, before) &&
                near3(manager.positionTransition.end, {-270, -360, 150}) && manager.targetTransition.duration == 0.3f,
            "CameraManager::goBehind did not start its 0.3 s transitions.");
    // A null object returns before reading the owner (FollowCamera::goBehind's first test).
    CameraFixture none;
    none.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(none.camera, none.scene(), false);
    const auto unchanged = none.camera.manager.follow.position;
    cityCameraGoBehind(none.camera, none.scene(), retailCameraNull);
    require(near3(none.camera.manager.follow.position, unchanged) && none.camera.manager.positionTransition.duration == 0.3f,
            "goBehind(null) changed the follow camera.");
}

void verifyGameplayMovementAxes()
{
    // OG-148: PlayerTest::move's basis is player - CameraManager::getPosition(). With the follow
    // camera freshly init'd 450 behind GetFront, that direction is the player's front, the same
    // heading the pre-OG-148 followCameraYaw used, so the four headings and four input directions
    // keep their expected screen axes.
    for (const float yaw : {0.f, 90.f, 180.f, 270.f}) {
        for (const auto input : {std::array{1.f, 0.f}, std::array{-1.f, 0.f},
                                 std::array{0.f, 1.f}, std::array{0.f, -1.f}}) {
            CameraFixture f;
            f.world.walkSpeed = 140;
            f.world.runSpeed = 420;
            f.playback.player = CityPlayerPose{{0, 0, 0}, yaw};
            cityCameraLoad(f.camera, f.scene(), false);
            f.update(16);
            f.update(16);
            const auto camera = cityCameraMatrix(f.node(), 1.5f);
            f.playback.walk(f.world, f.terrain, input, 50, cityCameraMoveForward(f.camera, f.scene()));
            const auto& displacement = f.playback.player->position;
            require(std::abs(std::hypot(displacement[0], displacement[1]) - 21.f) < 0.001f,
                    "Interactive movement uses cinematic walking speed instead of authored running speed.");
            const auto projectDirection = [&](size_t row) {
                return camera[row][0] * displacement[0] + camera[row][1] * displacement[1];
            };
            require(input[0] == 0 || projectDirection(0) * input[0] > 0,
                    "Gameplay left/right input moves opposite the rendered camera right axis.");
            require(input[1] == 0 || projectDirection(3) * input[1] > 0,
                    "Gameplay forward/backward input moves opposite the rendered camera forward axis.");
        }
    }
    // After a drag the basis follows the camera, not the player heading.
    CameraFixture f;
    f.world.runSpeed = 420;
    f.playback.player = CityPlayerPose{{0, 0, 0}, 0};
    cityCameraLoad(f.camera, f.scene(), false);
    f.update(16);
    f.update(16);
    for (int i = 0; i < 8; ++i) {
        cityCameraTouch(f.camera, {40, 0}, 100 + i, false, false);
        f.update(100);
    }
    const auto camera = cityCameraMatrix(f.node(), 1.5f);
    f.playback.walk(f.world, f.terrain, {1, 0}, 50, cityCameraMoveForward(f.camera, f.scene()));
    const auto& moved = f.playback.player->position;
    require(camera[0][0] * moved[0] + camera[0][1] * moved[1] > 0 &&
                std::abs(camera[3][0] * moved[0] + camera[3][1] * moved[1]) < 1.f,
            "After a camera drag, right input did not follow the rendered camera right axis.");
}

} // namespace city_collision
