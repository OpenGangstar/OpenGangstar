// OG-421 / OG-425: driving on the default (switch-off) CityRender path, through the player car's original
// Vehicle (CityVehiclePhysics over RetailVehicle) and the retail opening car's Structs::Car record.
//
// Steering direction (OG-421). The real Win32TouchInput turns a held key or the gamepad left stick into the
// movement() vector that vulkan.cpp hands to CityPlayback::drive. The car must turn towards the side of the screen
// the control names, as the chase camera (cityCameraMatrix, CMatrix4::buildCameraLookAtMatrix 0x2563f5) renders it:
// screen right is cross(forward, +Z). In the original, D / Right / a stick or wheel deflected right raise
// EvLeftRightStickMove / EvWheelTurn with +8 positive = 1 (Wheel::processTouch 0x32cfcd: x - firstX > 0),
// Vehicle::turn 0x307d61 stores it at +336, and Vehicle::UpdatePhysic 0x30d6c9 multiplies the turn by
// +1.0 (0x30e3a4) for it, -1.0 (0x30f468) otherwise, and calls b2Body::SetXForm(pivot, atan2(R.col1.y,
// R.col1.x) - turn) (0x30e0bc..0x30e10a): a right control turns the body clockwise seen from +Z, towards
// cross(forward, +Z).
//
// Reversing (OG-421 review): CDrivingControlHandler::onEvent passes the event straight to Vehicle::turn
// (0x32db4a..0x32db50), the sign comes only from +336, and the speed factor reads +976 = sqrt(...) (Vehicle::Update
// 0x313f9e..0x31403c), never negative. So a right control leans the steered wheels right in reverse too.
//
// OG-425: the body UpdatePhysic turns is the steered front wheel body (+0x27c), not the chassis: the chassis follows
// through the joint and the wheels' lateral impulses (Box2D). Forwards the car's path bends towards the control's
// side; in reverse the path (rear first) still bends towards it, and the nose swings the other way, as a car's
// steered front wheels push it. The pre-OG-425 scaffold turned the chassis itself, so its reversing cases asserted
// the nose turning towards the control; they now assert the path, the side the driver sees the car go.
//
// The drive model (OG-425), with every expected value derived from the car's retail record (RetailVehicle::tuning,
// Vehicle::Load 0x30ff41) and gear_profiles::profiles (Vehicle.cpp 0x30b59d):
//  - steering (UpdatePhysic 0x30dff2..0x30e10a): the steered body's angle against the chassis is
//    steeringLimit * deg * a' * (1 - speed / maxSpeed * steerSpeedFactor) * steerScale, a' = a^1.618034 for a
//    partial control amount a (powf 0x30f246, skipped at 0 and 1, 0x30f236);
//  - at rest the wheels turn but the car does not;
//  - acceleration (Update 0x313b01): a frame's drive force is forwardForce * accelerationFactors[gear - 1] (first
//    gear at rest), doubled onto the rear body (UpdatePhysic: drive = front * (driveForce + driveForce));
//  - braking a forward car uses reverseForce (Update: unknown132 == 1);
//  - top speed: the drive force stops while speed >= maxSpeed (UpdatePhysic's maximum, healthy car).
#include "city_vehicle_fixture.h"
#include "city_assets.h"
#include "filesystem.h"
#include "retail_random48.h"
#include "retail_vehicle.h"
#include "win32_touch.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>

namespace {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

constexpr float degrees = 57.29577951308232f;

// The Vehicle of one car on a flat heightmap, driven directly (CityVehiclePhysics::advance frames).
struct Rig {
    CityTerrain terrain = cityVehicleFlatTerrain();
    std::unique_ptr<CityPlayback> owner = std::make_unique<CityPlayback>();
    CityOpening world;
    CityVehicleStatistics statistics;
    CityVehicleCallees callees;
    RetailRandom48 random48;

    explicit Rig(const CityActor& car, float yaw = 0, std::array<float, 3> position = {0, 0, 0},
                 std::vector<CityStaticBodySource> statics = {},
                 std::optional<std::array<uint32_t, 8>> materials = std::nullopt)
    {
        if (materials) terrain = cityVehicleFlatTerrain(150000, *materials);
        terrain.staticBodies = std::move(statics);
        world.checkpoint.emplace();
        world.vehicleActor = 0;
        auto& actor = world.actors.emplace_back(car);
        actor.position = position;
        actor.rotationDegrees = {0, 0, yaw};
        actor.doorClips = {}; // no entry animation: the player is seated at the first frame
        CityActor player{};
        player.name = "Player";
        player.scale = {1, 1, 1};
        world.actors.push_back(player);
        owner->player = CityPlayerPose{{position[0] + 100, position[1], 0}, 0};
        owner->timeAfterCheckpointMs = 0;
        owner->random48 = &random48;
        callees.random48 = &random48;
        // The playback creates the car's Vehicle at its first frame and seats the player (E).
        owner->drive(world, terrain, {}, 0, true);
        owner->drive(world, terrain, {}, 0, false);
        require(owner->vehicle && owner->vehicle->occupied && owner->vehicle->physics,
                "The fixture did not seat the player in a car with a Vehicle.");
    }
    CityVehiclePhysics& physics() { return *owner->vehicle->physics; }
    RetailVehicle& vehicle() { return physics().vehicle(); }
    CityVehicleFrame frame(double ms, float throttle, float steer)
    {
        return physics().advance(ms, throttle, steer, callees, statistics);
    }
    float totalMass()
    {
        auto& v = vehicle();
        return v.body()->GetMass() + v.frontWheelBody()->GetMass() + v.rearWheelBody()->GetMass();
    }
    // The chassis' linear speed along its front (-R.col2), m/s.
    float forwardSpeed()
    {
        const auto* body = vehicle().body();
        const auto& r = body->GetXForm().R;
        const auto velocity = body->GetLinearVelocity();
        return -(velocity.x * r.col2.x + velocity.y * r.col2.y);
    }
};

float expectedSteering(const RetailVehicle::Tuning& tune, float amount, float speed)
{
    const float shaped = amount == 0 || amount == 1 ? amount : std::pow(amount, 1.6180340051651f);
    return tune.steeringLimit * shaped * (1.0f - speed / tune.maxSpeed * tune.steerSpeedFactor) * tune.steerScale;
}

// Turn at rest: the wheels go to the full steering angle; the chassis stays where it is.
void turnAtRest(const CityActor& car)
{
    for (const float steer : {1.f, -1.f, 0.5f}) {
        Rig rig(car, 33);
        const auto start = rig.owner->vehicle->position;
        const auto startYaw = rig.owner->vehicle->yaw;
        CityVehicleFrame frame;
        for (int i = 0; i < 60; ++i) frame = rig.frame(16, 0, steer);
        const auto& tune = rig.vehicle().tuning();
        const float expected = expectedSteering(tune, std::abs(steer), 0);
        require(std::hypot(frame.position[0] - start[0], frame.position[1] - start[1]) < 1.f &&
                    std::abs(frame.yawDegrees - startYaw) < 0.05f,
                "A car at rest moved or turned under a steering control (" + std::to_string(steer) + ").");
        require(std::abs(std::abs(frame.steeringDegrees) - expected) < expected * 0.01f + 0.01f,
                "The wheels at rest turned " + std::to_string(frame.steeringDegrees) + " degrees, expected " +
                    std::to_string(expected) + " (steering " + std::to_string(steer) + ").");
        // A right control (positive) turns the steered body clockwise seen from +Z: a negative joint angle.
        require(frame.steeringDegrees * steer < 0, "The wheels at rest turned against the control.");
    }
    std::cout << "turn at rest: wheels at the authored angle, chassis still\n";
}

// The steering curve against speed: the angle falls linearly with speed by steerSpeedFactor.
void steeringCurve(const CityActor& car)
{
    Rig rig(car);
    const auto& tune = rig.vehicle().tuning();
    float previousAngle = 1e9f;
    int samples = 0;
    for (int i = 0; i < 400 && samples < 6; ++i) {
        rig.frame(16, 1, 0);
        if (i % 60 != 59) continue;
        // One frame of full right steering while coasting: Update stores +976 before UpdatePhysic reads it.
        const float before = rig.vehicle().state().speed;
        const auto frame = rig.frame(16, 0, 1);
        const float after = rig.vehicle().state().speed;
        const float high = expectedSteering(tune, 1, std::min(before, after));
        const float low = expectedSteering(tune, 1, std::max(before, after));
        const float angle = -frame.steeringDegrees;
        require(angle >= low - 0.05f - low * 0.01f && angle <= high + 0.05f + high * 0.01f,
                "The steering angle " + std::to_string(angle) + " at " + std::to_string(after) +
                    " m/s left the original curve [" + std::to_string(low) + ", " + std::to_string(high) + "].");
        require(angle < previousAngle, "The steering angle did not fall with speed.");
        previousAngle = angle;
        ++samples;
        rig.frame(16, 0, 0);
    }
    require(samples == 6, "The steering curve fixture did not sample six speeds.");
    std::cout << "steering curve: six speeds on steeringLimit * (1 - v / maxSpeed * " << tune.steerSpeedFactor
              << ") * " << tune.steerScale << "\n";
}

// Acceleration from rest, braking and top speed against the record's forces.
void accelerationAndTopSpeed(const CityActor& car)
{
    // Yaw 0 drives towards -Y: start near +Y's end of the heightmap so the run stays on it (and inside
    // PhysicAttributes::InitWorld's +-2000 m Box2D bounds).
    Rig rig(car, 0, {0, 140000, 0});
    const auto& tune = rig.vehicle().tuning();
    const float mass = rig.totalMass();
    require(rig.forwardSpeed() == 0, "The fixture car was moving before the throttle.");
    // The first frame places the car on the ground (PhysicInfo's first contacts); from the second on, every fixed
    // step applies the frame's drive force. First gear: forwardForce * lerp(accelerationFactors[0], [1], v / shift).
    rig.frame(50, 1, 0);
    const float v0 = rig.forwardSpeed();
    const auto first = rig.frame(50, 1, 0);
    const float f0 = retailVehicleGearAcceleration(tune.gearProfile, 0);
    const float f1 = retailVehicleGearAcceleration(tune.gearProfile, 1);
    const float fraction = std::clamp(v0 * 3.6f / retailVehicleGearShiftKmh(tune.gearProfile, 0), 0.f, 1.f);
    const float launch = tune.forwardForce * ((f1 - f0) * fraction + f0);
    const float expectedLaunch = first.physicsSteps * (launch + launch) / mass / 60.f;
    const float gained = rig.forwardSpeed() - v0;
    require(first.physicsSteps > 0 && std::abs(gained - expectedLaunch) < expectedLaunch * 0.02f,
            "A first-gear throttle frame gained " + std::to_string(gained) + " m/s, expected " +
                std::to_string(expectedLaunch) + " (first-gear force over the bodies' mass).");
    std::uint32_t highestGear = 1;
    float highest = 0;
    for (int i = 0, atTop = 0; i < 3000 && atTop < 100; ++i) {
        const auto frame = rig.frame(20, 1, 0);
        highestGear = std::max<std::uint32_t>(highestGear, static_cast<std::uint32_t>(frame.gear));
        highest = std::max(highest, rig.vehicle().state().speed);
        if (highest >= tune.maxSpeed) ++atTop;
    }
    require(rig.owner->vehicle && std::abs(rig.vehicle().getPosition()[1]) < 140000,
            "The top speed run left the fixture heightmap.");
    const auto gears = retailVehicleGearCount(tune.gearProfile);
    require(highestGear == gears, "Full throttle reached gear " + std::to_string(highestGear) + " of " +
                                      std::to_string(gears) + ".");
    require(highest >= tune.maxSpeed * 0.99f && highest <= tune.maxSpeed * 1.02f,
            "Full throttle peaked at " + std::to_string(highest * 3.6f) + " km/h, the record's top speed is " +
                std::to_string(tune.maxSpeed * 3.6f) + " km/h.");
    // At top speed UpdatePhysic's maximum test (speed >= maxSpeed: drive = 0) zeroes the brake force too, in the
    // healthy branch (only the AI branch keeps a negative drive force), and braking is not coasting (no drag).
    const float atTop = rig.forwardSpeed();
    rig.frame(50, -1, 0);
    require(std::abs(rig.forwardSpeed() - atTop) < 0.01f, "A brake frame slowed a car at its top speed.");
    // Coasting drag (coastDrag) takes it below the maximum; then a full brake frame applies reverseForce (Update:
    // unknown132 == 1, the car moving forward).
    for (int i = 0; i < 400 && rig.vehicle().state().speed >= tune.maxSpeed * 0.95f; ++i) rig.frame(20, 0, 0);
    require(rig.vehicle().state().speed < tune.maxSpeed * 0.95f, "Coasting did not slow the car.");
    const float speed = rig.forwardSpeed();
    const auto brake = rig.frame(50, -1, 0);
    const float expectedBrake = brake.physicsSteps * (tune.reverseForce + tune.reverseForce) / mass / 60.f;
    const float lost = speed - rig.forwardSpeed();
    require(std::abs(lost - expectedBrake) < expectedBrake * 0.03f,
            "A full brake frame lost " + std::to_string(lost) + " m/s, expected " + std::to_string(expectedBrake) +
                " (reverseForce over the bodies' mass).");
    std::cout << "acceleration: first gear " << gained << " m/s in " << first.physicsSteps
              << " steps; top speed " << highest * 3.6f << " km/h (record " << tune.maxSpeed * 3.6f << ") in gear "
              << highestGear << "; brake " << lost << " m/s per frame\n";
}

// OG-428: a full-speed ram into a static Plane (GS3DStuff::CreateStaticBodies' wall body): Vehicle::collision
// 0x313385's damage is damageFactor * (impactKmh / 100) * 90, truncated, with impactKmh the contact's projected
// speed (ContactListener::Add). Returns the rams of that speed the car's health takes.
int fullSpeedRam(const CityActor& car)
{
    // A 20 m x 1 m wall footprint across the path at y = 0, its Z extent covering the car.
    CityStaticBodySource wall;
    wall.identity = wall.ownerIdentity = wall.uid = "wall";
    wall.verticesCm = {{{-1000, -50, 0}, {1000, -50, 0}, {1000, 50, 0}, {-1000, 50, 0}}};
    wall.indices345 = {0, 2, 3};
    wall.placementBox = {{{-1000, -50, -100}, {1000, 50, 500}}};
    Rig rig(car, 0, {0, 140000, 0}, {wall});
    const auto& tune = rig.vehicle().tuning();
    const auto start = rig.vehicle().state().health;
    float approach = 0;
    for (int i = 0; i < 6000 && rig.vehicle().state().health == start; ++i) {
        approach = rig.vehicle().state().speed;
        rig.frame(20, 1, 0);
    }
    const auto st = rig.vehicle().state();
    require(st.health < start, car.name + " did not hit the wall.");
    require(approach >= tune.maxSpeed * 0.99f, car.name + " hit the wall below its top speed.");
    const auto loss = start - st.health;
    const auto expected = static_cast<std::int32_t>(tune.damageFactor * (st.impactSpeed / 100.0f) * 90.0f);
    require(loss == expected, car.name + " lost " + std::to_string(loss) + " health at " +
                                  std::to_string(st.impactSpeed) + " km/h, Vehicle::collision gives " +
                                  std::to_string(expected) + ".");
    require(st.impactSpeed > approach * 3.6f * 0.9f && st.impactSpeed <= approach * 3.6f * 1.01f,
            car.name + "'s impact speed " + std::to_string(st.impactSpeed) + " km/h is not its approach speed " +
                std::to_string(approach * 3.6f) + " km/h.");
    const int rams = (tune.maxHealth + loss - 1) / loss;
    std::cout << "full-speed ram: " << car.name << " at " << st.impactSpeed << " km/h (top " << tune.maxSpeed * 3.6f
              << ") loses " << loss << " of " << tune.maxHealth << " health (damageFactor " << tune.damageFactor
              << "): " << rams << " rams\n";
    return rams;
}

// OG-425 review: the Vehicle reads PhysicAttributes::MATERIAL_TYPE_* as LoadArrays leaves them (the heightmap's
// nav_mesh_arrays.bin buffers), not the .data image. With the ground buffer as MATERIAL_TYPE_WATER, UpdatePhysic
// clamps the drive maximum to 5 m/s (0x30ed00.. waterDrag) and drags the car above it.
void waterSurface(const CityActor& car)
{
    Rig rig(car, 0, {0, 0, 0}, {}, std::array<uint32_t, 8>{2, 3, 4, 5, 7, 1, 0, 6});
    float highest = 0;
    for (int i = 0; i < 300; ++i) {
        rig.frame(20, 1, 0);
        highest = std::max(highest, rig.vehicle().state().speed);
    }
    require(highest > 3.f && highest < 5.5f, "Full throttle on MATERIAL_TYPE_WATER peaked at " +
                                                 std::to_string(highest) + " m/s, UpdatePhysic clamps it to 5 m/s.");
    std::cout << "water surface: full throttle peaks at " << highest << " m/s (MATERIAL_TYPE_WATER clamp 5)\n";
}

// OG-425 review: Vehicle::Update's death water (all four wheels on MATERIAL_TYPE_DEATH_WATER): the car's health goes to
// 0, PlayerTest::GetPlayer()->health = 0 kills the seated player (the playback's player health) and
// AchievementManager::recordDestroyedVehicle counts it, instead of an unbound host throw.
void deathWater(const CityActor& car)
{
    Rig rig(car, 0, {0, 0, 0}, {}, std::array<uint32_t, 8>{2, 3, 4, 5, 6, 1, 7, 0});
    for (int i = 0; i < 30 && rig.owner->playerHealth > 0; ++i)
        rig.owner->drive(rig.world, rig.terrain, {}, 16, false);
    require(rig.owner->playerHealth == 0 && rig.owner->vehicle->health == 0 && rig.owner->destroyedVehicles == 1,
            "Death water did not kill the seated player and wreck the car (player health " +
                std::to_string(rig.owner->playerHealth) + ", car health " + std::to_string(rig.owner->vehicle->health) +
                ", destroyed " + std::to_string(rig.owner->destroyedVehicles) + ").");
    std::cout << "death water: the car's health and the seated player's go to 0, one destroyed vehicle recorded\n";
}

// Holds a control for one second of 50 ms frames in a car already moving (forward, or backward when reverse)
// under the chase camera and returns the side the car's path turned to as the camera saw it (+1 right, -1 left)
// and the side the steered wheels lean to (+1 right: a negative CityVehiclePose::steering).
std::pair<float, float> steer(const CityActor& retailCar, float carYaw, const std::function<void(Win32TouchInput&)>& hold,
            const char* control, bool reverse)
{
    CityOpening world;
    world.durationMs = 1000;
    world.followCameraMs = 0;
    world.checkpoint.emplace();
    world.vehicleActor = 0;
    const CityCamera shot{{0, 450, 150}, {0, 0, 0}, 2000, 60, 1};
    world.cameras.push_back({shot, shot, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {0, 0, carYaw};
    // The chase camera of the pre-OG-425 fixture (the retail car's own VehicleCamera frames it the same way).
    car.vehicleCamera = CityVehicleCamera{450, 200, 0, 0, 450};
    car.doorClips = {}; // no entry animation: the player is seated at the first frame
    world.actors.push_back(car);
    CityActor actor{};
    actor.name = "Player";
    actor.scale = {1, 1, 1};
    world.actors.push_back(actor);
    const auto terrain = cityVehicleFlatTerrain();
    CityPlayback playback;
    RetailRandom48 random48;
    playback.random48 = &random48;
    CityCameraWorld camera;
    const CityCameraScene scene{world, terrain, playback};
    playback.elapsedMs = world.durationMs;
    playback.player = CityPlayerPose{{100, 0, 0}, 0};
    playback.timeAfterCheckpointMs = 0;
    cityCameraLoad(camera, scene, false);
    CityCameraTimeline timeline;
    timeline.advance(camera, scene, &world.cameras, world.cameras, world.followCameraMs, 0, playback.elapsedMs);
    cityCameraUpdate(camera, scene, 16);
    playback.drive(world, terrain, {}, 0, true);
    require(playback.vehicle && playback.vehicle->occupied, std::string(control) + ": the fixture did not enter its car.");
    cityCameraEnterMode(camera, scene, 2, CityCameraWorld::vehicle, 0.1f, 0);
    std::array<float, 3> beforeStart{};
    for (int i = 0; i < 30; ++i) {
        beforeStart = playback.vehicle->position;
        playback.advance(world, 50, false);
        playback.drive(world, terrain, {0, reverse ? -1.f : 1.f}, 50, false);
        cityCameraUpdate(camera, scene, 50);
    }
    require(reverse ? playback.vehicle->speed < -320 : playback.vehicle->speed > 320,
            std::string(control) + ": the car did not reach steering speed.");
    // The chase camera's rendered axes before the turn.
    const auto matrix = cityCameraMatrix(camera.manager.node, 1.5f);
    const auto screen = [&](size_t row, const std::array<float, 3>& d) {
        return matrix[row][0] * d[0] + matrix[row][1] * d[1] + matrix[row][2] * d[2];
    };
    const auto start = playback.vehicle->position;
    {
        Win32TouchInput input(480, 320);
        hold(input);
        const auto movement = input.movement(true);
        require(movement[0] != 0 && (reverse ? movement[1] < 0 : movement[1] > 0), std::string(control) + ": the control gave no steering input.");
        std::array<float, 3> previous = start;
        for (int i = 0; i < 20; ++i) {
            previous = playback.vehicle->position;
            playback.advance(world, 50, false);
            playback.drive(world, terrain, input.movement(true), 50, false);
            cityCameraUpdate(camera, scene, 50);
        }
        const auto& end = playback.vehicle->position;
        const std::array<float, 3> heading{end[0] - previous[0], end[1] - previous[1], end[2] - previous[2]};
        const std::array<float, 3> travel{end[0] - start[0], end[1] - start[1], end[2] - start[2]};
        require(reverse ? screen(3, travel) < 0 : screen(3, travel) > 0,
                std::string(control) + ": the car did not keep its direction of travel relative to the camera.");
        // The path's turn: how the travel direction changed over the hold (the nose leads forwards, the rear in
        // reverse), on the screen's right axis. OG-425: the chase camera swings while the car reverses, so the
        // direction's change is measured, not the last direction itself.
        const auto unit = [](float x, float y) {
            const float length = std::hypot(x, y);
            return std::array<float, 3>{x / length, y / length, 0};
        };
        const auto initial = unit(start[0] - beforeStart[0], start[1] - beforeStart[1]);
        const auto final = unit(heading[0], heading[1]);
        const auto side = screen(0, {final[0] - initial[0], final[1] - initial[1], 0});
        require(std::hypot(final[0] - initial[0], final[1] - initial[1]) > 0.1f,
                std::string(control) + ": the car did not turn.");
        // OG-425 review: the pose's yaw (the drawn heading (sin yaw, -cos yaw), read back from the chassis angle) points
        // along the travel, nose first forwards and rear first in reverse.
        const float yawRadians = playback.vehicle->yaw * 0.017453292f;
        const float along = std::sin(yawRadians) * final[0] - std::cos(yawRadians) * final[1];
        require(reverse ? along < -0.7f : along > 0.7f,
                std::string(control) + ": the pose's yaw does not follow the car's direction of travel.");
        // city_view rotates a steering wheel counter-clockwise seen from +Z by a positive CityVehiclePose::steering.
        require(playback.vehicle->steering != 0, std::string(control) + ": the steered wheels did not turn.");
        return {side > 0 ? 1.f : -1.f, playback.vehicle->steering < 0 ? 1.f : -1.f};
    }
}
}

int main(int argc, char** argv) try {
    if (argc != 3 || std::string(argv[1]) != "--assets") {
        std::cerr << "usage: city_vehicle_steering_test --assets <retail assets>\n";
        return 2;
    }
    ResourceFileSystem files(argv[2]);
    const auto city = loadCityAssets(files);
    CityAnimationLibraries libraries(files);
    const auto opening = loadCityOpening(files, city, RetailLanguage::english, libraries);
    const auto& car = cityRetailVehicleActor(opening);

    turnAtRest(car);
    steeringCurve(car);
    accelerationAndTopSpeed(car);
    fullSpeedRam(car);
    fullSpeedRam(cityRetailVehicleActor(opening, "aPickup_00"));
    waterSurface(car);
    deathWater(car);

    const auto key = [](WPARAM code, WPARAM throttle = 'W') {
        return [code, throttle](Win32TouchInput& input) {
            input.message(nullptr, WM_KEYDOWN, throttle, 0);
            input.message(nullptr, WM_KEYDOWN, code, 0);
        };
    };
    const auto stick = [](SHORT x, bool brake = false) {
        return [x, brake](Win32TouchInput& input) {
            XINPUT_GAMEPAD state{};
            state.sThumbLX = x;
            (brake ? state.bLeftTrigger : state.bRightTrigger) = 255;
            input.updateGamepad(state);
        };
    };
    struct Case {
        const char* control;
        std::function<void(Win32TouchInput&)> hold;
        float expected;
        bool reverse = false;
    };
    const Case cases[] = {
        {"D", key('D'), 1.f},
        {"Right", key(VK_RIGHT), 1.f},
        {"A", key('A'), -1.f},
        {"Left", key(VK_LEFT), -1.f},
        {"gamepad left stick right", stick(32767), 1.f},
        {"gamepad left stick left", stick(-32767), -1.f},
        {"D reversing", key('D', 'S'), 1.f, true},
        {"A reversing", key('A', 'S'), -1.f, true},
        {"gamepad left stick right reversing", stick(32767, true), 1.f, true},
        {"gamepad left stick left reversing", stick(-32767, true), -1.f, true},
    };
    for (const float yaw : {0.f, 90.f, 180.f, 270.f, 33.f})
        for (const auto& c : cases) {
            const auto [path, wheels] = steer(car, yaw, c.hold, c.control, c.reverse);
            require(path == c.expected, std::string(c.control) + " at car yaw " + std::to_string(yaw) +
                                            " turned the car's path " + (c.expected > 0 ? "left" : "right") +
                                            " on screen.");
            require(wheels == c.expected, std::string(c.control) + " at car yaw " + std::to_string(yaw) +
                                              " leaned the steered wheels " + (c.expected > 0 ? "left" : "right") +
                                              ".");
        }
    std::cout << "city vehicle steering: 10 controls (4 reversing) x 5 headings turn the path and the wheels towards "
                 "their screen side\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
