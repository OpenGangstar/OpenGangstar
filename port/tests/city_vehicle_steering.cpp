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
#include "retail_ai.h"
#include "retail_collada_animator.h"
#include "retail_mission_car_explosion.h"
#include "retail_random48.h"
#include "retail_randomizer.h"
#include "retail_scene.h"
#include "retail_vehicle.h"
#include "win32_touch.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <optional>
#include <set>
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
    RetailIrrlichtRandomizer randomizer; // OG-441: a pursuit's side offset (flags344 0x100000)

    explicit Rig(const CityActor& car, float yaw = 0, std::array<float, 3> position = {0, 0, 0},
                 std::vector<CityStaticBodySource> statics = {},
                 std::optional<std::array<uint32_t, 8>> materials = std::nullopt, float groundCm = 0)
    {
        if (materials || groundCm != 0)
            terrain = cityVehicleFlatTerrain(150000, materials.value_or(std::array<uint32_t, 8>{0, 2, 3, 4, 5, 1, 6, 7}),
                                             groundCm);
        terrain.staticBodies = std::move(statics);
        world.checkpoint.emplace();
        world.checkpoint->position[2] = position[2]; // placeOpeningVehicle puts the car on the checkpoint's floor
        world.vehicleActor = 0;
        auto& actor = world.actors.emplace_back(car);
        actor.position = position;
        actor.rotationDegrees = {0, 0, poseAuthoredYaw(yaw)}; // `yaw` is the pose heading
        actor.doorClips = {}; // no entry animation: the player is seated at the first frame
        CityActor player{};
        player.name = "Player";
        player.scale = {1, 1, 1};
        world.actors.push_back(player);
        owner->player = CityPlayerPose{{position[0] + 100, position[1], position[2]}, 0};
        owner->timeAfterCheckpointMs = 0;
        owner->random48 = &random48;
        callees.random48 = &random48;
        callees.randomizer = &randomizer;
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

// OG-464: the ContactFilter's vertical test (ShouldCollide 0x31dc7d) reads the hull's Box2DUserInfo +4 node, the car's
// CustomSkinnedMeshSceneNode: getTransformedBoundingBox 0x307fc5 transforms its local box by the node's cached absolute
// matrix (+0x24) and updates nothing. The original keeps that absolute at the car with Application::_Draw's scene root
// walk (CCustomSceneManager::update 0x2d7179 -> the car root's OnAnimate, ISceneNode::OnAnimate 0x273335 for a visible
// node: updateAbsolutePosition, then the children), and the car's root is visible once enabled (LevelObject::enable
// 0x316f55: +4 |= 3, setVisible(true)). On a plane 10 m up, a wall whose Z extent covers the car stops it; with the
// absolute left at the load pose (z 0) the hull box missed the wall's Z extent and the car drove through it.
void elevatedWall(const CityActor& car)
{
    constexpr float ground = 1000;
    CityStaticBodySource wall;
    wall.identity = wall.ownerIdentity = wall.uid = "wall";
    wall.verticesCm = {{{-1000, -50, ground}, {1000, -50, ground}, {1000, 50, ground}, {-1000, 50, ground}}};
    wall.indices345 = {0, 2, 3};
    wall.placementBox = {{{-1000, -50, ground - 100}, {1000, 50, ground + 500}}};
    Rig rig(car, 0, {0, 3000, ground}, {wall}, std::nullopt, ground);
    auto& v = rig.vehicle();
    require(v.sceneNode() && v.sceneNode()->root().visible() && (v.flags() & 3u) == 3u,
            "The CityRender Vehicle's scene root is not visible with +4 & 3 (LevelObject::enable's state).");
    auto& skin = *v.pooledScene().skin;
    const auto start = v.state().health;
    float lowest = 1e9f;
    int frames = 0;
    for (; frames < 1000 && v.state().health == start; ++frames) {
        rig.frame(20, 1, 0);
        const auto box = skin.transformedBoundingBox();
        lowest = std::min(lowest, box[0][2]);
        require(box[0][2] > ground - 100 && box[0][2] < v.getPosition()[2] + 200,
                "The hull's ContactFilter box (the skin's absolute) is at z " + std::to_string(box[0][2]) + ".." +
                    std::to_string(box[1][2]) + ", not at the car (z " + std::to_string(v.getPosition()[2]) + ").");
    }
    require(v.state().health < start, car.name + " drove through a wall 10 m up (at y " +
                                          std::to_string(v.getPosition()[1]) + " after " + std::to_string(frames) +
                                          " frames).");
    require(v.getPosition()[1] > 0, car.name + " passed the wall's middle before it hit.");
    std::cout << "elevated wall: " << car.name << " hits a wall 10 m up after " << frames
              << " frames (hull box from z " << lowest << ")\n";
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
    // OG-434: Vehicle::Update's death-water branch also sets +901 (explosionFinished) and +421; every later frame
    // takes the finished branch, so the dead car never reaches the 5000 ms explode timer and shows no fire.
    require(rig.owner->vehicle->explosionFinished, "Death water did not finish the car's Vehicle (+901).");
    for (int i = 0; i < 500; ++i) {
        rig.owner->drive(rig.world, rig.terrain, {}, 16, false);
        rig.owner->vehicle->updateExplosion(16); // CityPlayback::updateMission's call
    }
    require(!rig.owner->vehicle->exploded && rig.owner->vehicle->damageEffect() == CityVehiclePose::DamageEffect::none,
            "A car the death water finished exploded or burned 8000 ms later (Vehicle::Update's finished branch).");
    std::cout << "death water: no explosion and no fire 8000 ms later (Vehicle +901 finished branch)\n";
}

// OG-435: a second car of the player car's world (CityVehicleBody: a SpawnPoint parked or traffic car).
struct OtherCar {
    const CityTerrain& terrain;
    CityVehicleBody body;
    std::array<float, 3> position;
    float yaw;
    std::optional<size_t> ground;
    OtherCar(const CityActor& actor, const CityTerrain& t, std::array<float, 3> at, float heading, bool following)
        : terrain(t), position(at), yaw(heading)
    {
        if (const auto contact = terrain.groundContact(position)) ground = contact->triangle;
        body.attach(actor, terrain, position, yaw, ground, following);
    }
    RetailVehicle& vehicle() { return body.physics->vehicle(); }
    // One CityRender mover frame (updateCitySpawns' order, after the world's step): held, the pose is the Vehicle's;
    // else the mover moves `velocity` cm/s and the Vehicle follows.
    bool move(std::array<float, 2> velocity, double ms)
    {
        if (!body.moverFrame(terrain, position, yaw, ground)) return false;
        position[0] += velocity[0] * static_cast<float>(ms / 1000);
        position[1] += velocity[1] * static_cast<float>(ms / 1000);
        return body.follow(terrain, position, yaw, ground, ms);
    }
};

std::int32_t collisionDamage(RetailVehicle& v)
{
    // Vehicle::collision 0x313385: damage = (int)(damageFactor * impactKmh / 100 * 90) above 10 km/h.
    return static_cast<std::int32_t>(v.tuning().damageFactor * (v.state().impactSpeed / 100.0f) * 90.0f);
}

// OG-435: the player car rams a parked car broadside. ContactListener::Add calls Vehicle::collision on both
// (0x3204ee / 0x3207e4): each loses damageFactor * its impact km/h / 100 * 90; the parked car (not the player's,
// no 0x1000, no scripted kind 6) takes +511 bit 0 (0x31352a..0x313532); the cars do not pass through each other.
void ramParkedCar(const CityActor& car, const CityActor& parkedActor)
{
    Rig rig(car, 0, {0, 3000, 0});
    OtherCar parked(parkedActor, rig.terrain, {0, 0, 0}, 90, false);
    auto& player = rig.vehicle();
    auto& other = parked.vehicle();
    const auto playerStart = player.state().health, parkedStart = other.state().health;
    require(rig.physics().worldVehicles() == 2,
            "The parked car is not a Vehicle of the player car's world.");
    float lowestY = rig.owner->vehicle->position[1];
    int frames = 0;
    for (; frames < 400 && other.state().health == parkedStart; ++frames) {
        const auto f = rig.frame(20, 1, 0);
        parked.move({0, 0}, 20);
        lowestY = std::min(lowestY, f.position[1]);
    }
    require(other.state().health < parkedStart && player.state().health < playerStart,
            "A ram into a parked car did not damage both cars (player " + std::to_string(playerStart - player.state().health) +
                ", parked " + std::to_string(parkedStart - other.state().health) + ").");
    require(playerStart - player.state().health == collisionDamage(player) &&
                parkedStart - other.state().health == collisionDamage(other),
            "The ram's damage is not Vehicle::collision's on each car.");
    require(rig.physics().collisions() > 0 && parked.body.physics->collisions() > 0,
            "The ram reached Vehicle::collision of one car only.");
    const auto parkedHit = parked.position;
    for (int i = 0; i < 100; ++i) {
        const auto f = rig.frame(20, 1, 0);
        parked.move({0, 0}, 20);
        lowestY = std::min(lowestY, f.position[1]);
    }
    // No pass-through: the player's car (its centre) never reaches the parked car's centre line; the parked car
    // was pushed along the ram.
    require(lowestY > parked.position[1] + 100, "The player's car drove through the parked car (lowest y " +
                                                    std::to_string(lowestY) + ", parked y " +
                                                    std::to_string(parked.position[1]) + ").");
    require(parked.position[1] < parkedHit[1] - 10 || parkedHit[1] < -10, "The ram did not push the parked car.");
    std::cout << "ram parked: " << car.name << " into " << parkedActor.name << ": player -"
              << playerStart - player.state().health << ", parked -" << parkedStart - other.state().health
              << ", parked pushed to y " << parked.position[1] << "\n";
}

// OG-484: PlayerTest::getVehicle 0x301231 is NULL in a cinematic while the player's +0x178 is clear (the exit's door
// sequence): the world frame's getVehicle reads (CityVehicleCallees::playerVehicleHidden) find no player car, though the
// car still drives. Vehicle::Update's recordVehicleSpeed (the `host.playerVehicle() == this` test) then skips the car;
// with getVehicle back, it records again.
void hiddenPlayerVehicle(const CityActor& car, const CityActor& parkedActor)
{
    const auto rigOwner = std::make_unique<Rig>(car, 0.f, std::array<float, 3>{0, 3000, 0}); // on the heap
    auto& rig = *rigOwner;
    const auto parkedOwner = std::make_unique<OtherCar>(parkedActor, rig.terrain, std::array<float, 3>{0, 0, 0}, 90.f, false);
    auto& parked = *parkedOwner;
    auto& player = rig.vehicle();
    const auto playerStart = player.state().health;
    rig.callees.playerVehicleHidden = true;
    int frames = 0;
    for (; frames < 400 && player.state().health == playerStart; ++frames) {
        rig.frame(20, 1, 0);
        parked.move({0, 0}, 20);
    }
    require(player.state().health < playerStart, "The hidden player car did not reach the parked car.");
    require(rig.forwardSpeed() != 0 || frames > 1, "The hidden player car did not drive.");
    require(rig.statistics.highestSpeedKmh == 0,
            "Vehicle::Update recorded the speed (" + std::to_string(rig.statistics.highestSpeedKmh) +
                " km/h) of a car PlayerTest::getVehicle does not return.");
    // Vehicle::collision 0x313385 (the +240 == 6 test at 0x313526) records the damage of a +240 == 6 car whoever drives it: the fixture car is one, so the
    // ram records with or without getVehicle (the `|| unknown240 == 6` arm).
    require(player.kind240() != 6 || rig.statistics.peakDamage == playerStart - player.state().health,
            "Vehicle::collision dropped a +240 == 6 car's damage record with getVehicle NULL.");
    rig.callees.playerVehicleHidden = false;
    for (int i = 0; i < 5; ++i) {
        rig.frame(20, 1, 0);
        parked.move({0, 0}, 20);
    }
    require(rig.statistics.highestSpeedKmh > 0, "Vehicle::Update did not record the player car's speed with getVehicle back.");
    std::cout << "hidden player vehicle: " << frames << " frames to the ram, no speed record; "
              << rig.statistics.highestSpeedKmh << " km/h recorded after\n";
}

// OG-484: a mission car's list-0 place is its script Enable's (every city Vehicle record is disabled at load, +4 0x244):
// CityPlayback::spawnVehicle appends it (LevelObject::enable 0x316faa -> GameObjectManager::Add); an Enable of the car
// still the playback car returns at once (isEnabled 0x31683d) and keeps its place; a car gone from the world, or another
// level car, is appended again.
void listZeroEnablePlace(const CityActor& car, const CityActor& otherActor)
{
    const auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain());
    const auto playback = std::make_unique<CityPlayback>();
    playback->nextListZeroAdd(); // 1: a SpawnPoint object spawned before the Enable
    require(playback->spawnVehicle(car, *terrain, {0, 0, 0}, 0) && playback->vehicle->listZeroAdded == 2 &&
                playback->vehicle->listZeroActor == car.name,
            "spawnVehicle did not append the enabled car to list 0.");
    playback->nextListZeroAdd(); // 3: spawned after it
    require(playback->spawnVehicle(car, *terrain, {500, 0, 0}, 90) && playback->vehicle->listZeroAdded == 2 &&
                playback->listZeroAdds == 3,
            "An Enable of the enabled car moved its list-0 place.");
    playback->vehicle.reset(); // gone (despawned or disabled)
    require(playback->spawnVehicle(car, *terrain, {0, 0, 0}, 0) && playback->vehicle->listZeroAdded == 4,
            "A re-enabled car did not take a new list-0 place.");
    require(playback->spawnVehicle(otherActor, *terrain, {0, 0, 0}, 0) && playback->vehicle->listZeroAdded == 5 &&
                playback->vehicle->listZeroActor == otherActor.name,
            "Another level car kept the previous car's list-0 place.");
    std::cout << "list-0 Enable place: " << car.name << " 2, kept 2, again 4; " << otherActor.name << " 5\n";
}

// OG-435: the player car rams a traffic car crossing its path. The traffic car follows its mover until the ram
// holds it (it touches the player's car, or Vehicle::collision's +511 bit 0 is set: a later contact's
// Vehicle::collision clears it first, 0x3133b0); held, the mover stops and the Vehicle moves alone; once the player's
// car is gone (placed 60 m away) and the bit is clear, the mover resumes from the Vehicle's pose.
void ramTrafficCar(const CityActor& car, const CityActor& trafficActor)
{
    Rig rig(car, 0, {0, 3000, 0});
    // Crossing at 8 m/s (+x), timed to meet the player's car near x = 0.
    OtherCar traffic(trafficActor, rig.terrain, {-2400, 0, 0}, 90, true);
    auto& player = rig.vehicle();
    auto& other = traffic.vehicle();
    const auto playerStart = player.state().health, trafficStart = other.state().health;
    float lowestY = rig.owner->vehicle->position[1];
    bool held = false;
    int frames = 0;
    for (; frames < 600 && !held; ++frames) {
        const auto f = rig.frame(20, 1, 0);
        lowestY = std::min(lowestY, f.position[1]);
        held = !traffic.move({800, 0}, 20);
    }
    require(held, "The rammed traffic car kept following its mover.");
    // The hold starts at the first touch the world's frame left; the contact's Vehicle::collision calls come with
    // ContactListener::Add in the next b2World::Step.
    for (int i = 0; i < 10 && held && other.state().health == trafficStart; ++i) {
        const auto f = rig.frame(20, 1, 0);
        lowestY = std::min(lowestY, f.position[1]);
        held = !traffic.move({800, 0}, 20);
    }
    require(other.state().health < trafficStart && player.state().health < playerStart,
            "A ram into a traffic car did not damage both cars (player " +
                std::to_string(playerStart - player.state().health) + " at " + std::to_string(player.state().impactSpeed) +
                " km/h, traffic " + std::to_string(trafficStart - other.state().health) + " at " +
                std::to_string(other.state().impactSpeed) + " km/h, traffic x " + std::to_string(traffic.position[0]) + ").");
    require(playerStart - player.state().health == collisionDamage(player) &&
                trafficStart - other.state().health == collisionDamage(other),
            "The traffic ram's damage is not Vehicle::collision's on each car.");
    // Held: the mover does not move it. The player's car leaves (SetPosition / Stop, as a script MoveTo).
    const auto heldAt = traffic.position;
    rig.physics().teleport({0, 9000, 0}, 0, std::nullopt);
    int heldFrames = 0;
    for (int i = 0; i < 1500 && held; ++i, ++heldFrames) {
        const auto f = rig.frame(20, 0, 0);
        lowestY = std::min(lowestY, f.position[1]);
        held = !traffic.move({800, 0}, 20);
    }
    require(!held && (other.stopFlags() & 1u) == 0, "The rammed traffic car never resumed after its hold.");
    require(lowestY > heldAt[1] + 100, "The player's car drove through the traffic car (lowest y " +
                                           std::to_string(lowestY) + ", traffic y " + std::to_string(heldAt[1]) + ").");
    const auto resumed = traffic.position;
    for (int i = 0; i < 25; ++i) {
        rig.frame(20, 0, 0);
        traffic.move({800, 0}, 20);
    }
    require(traffic.position[0] > resumed[0] + 300, "The traffic car did not follow its mover again after the hold.");
    std::cout << "ram traffic: " << trafficActor.name << " hit at " << other.state().impactSpeed << " km/h: -"
              << trafficStart - other.state().health << " (player -" << playerStart - player.state().health
              << "), held " << heldFrames << " frames, then follows again\n";
}

// OG-435: a traffic car following its mover at 36 km/h into a parked car broadside. The follower's bodies carry the
// mover's velocity, so ContactListener::Add projects a real impact: the parked car takes Vehicle::collision's damage
// for about 36 km/h, the traffic car its own, and the traffic car is held against it.
void trafficIntoParkedCar(const CityActor& car, const CityActor& otherActor)
{
    Rig rig(car, 0, {0, 6000, 0});
    OtherCar parked(otherActor, rig.terrain, {0, 0, 0}, 0, false);
    OtherCar traffic(otherActor, rig.terrain, {-2000, 0, 0}, 90, true);
    const auto parkedStart = parked.vehicle().state().health, trafficStart = traffic.vehicle().state().health;
    bool held = false;
    for (int i = 0; i < 200 && !held; ++i) {
        rig.frame(20, 0, 0);
        parked.move({0, 0}, 20);
        held = !traffic.move({1000, 0}, 20);
    }
    auto& hit = parked.vehicle();
    require(held, "The traffic car drove on through the parked car.");
    // ContactListener::Add comes with the next b2World::Step (see ramTrafficCar).
    for (int i = 0; i < 10 && hit.state().health == parkedStart; ++i) {
        rig.frame(20, 0, 0);
        parked.move({0, 0}, 20);
        traffic.move({1000, 0}, 20);
    }
    require(hit.state().health < parkedStart && traffic.vehicle().state().health < trafficStart,
            "A 36 km/h follower did not damage both cars (parked " + std::to_string(parkedStart - hit.state().health) +
                ", traffic " + std::to_string(trafficStart - traffic.vehicle().state().health) + ").");
    require(parkedStart - hit.state().health == collisionDamage(hit) || hit.state().impactSpeed <= 10,
            "The parked car's damage is not Vehicle::collision's.");
    require(traffic.position[0] < parked.position[0] - 150, "The traffic car drove through the parked car.");
    std::cout << "traffic into parked: parked -" << parkedStart - hit.state().health << ", traffic -"
              << trafficStart - traffic.vehicle().state().health << " at a 36 km/h follower\n";
}

// OG-435: a traffic car driving slowly (below Vehicle::collision's 10 km/h) into a parked car takes no damage and
// no +511 bit, but cannot drive through it: touching a Vehicle that does not follow a mover holds it.
void blockedTrafficCar(const CityActor& car, const CityActor& otherActor)
{
    Rig rig(car, 0, {0, 6000, 0});
    OtherCar parked(otherActor, rig.terrain, {0, 0, 0}, 0, false);
    OtherCar traffic(otherActor, rig.terrain, {-1500, 0, 0}, 90, true);
    const auto start = traffic.vehicle().state().health;
    bool held = false;
    for (int i = 0; i < 400; ++i) {
        rig.frame(20, 0, 0);
        parked.move({0, 0}, 20);
        held = !traffic.move({200, 0}, 20) || held;
    }
    require(held, "A traffic car pushing a parked car was never held.");
    require(traffic.vehicle().state().health == start, "A 7 km/h touch damaged the traffic car.");
    require(traffic.position[0] < parked.position[0] - 150, "The traffic car drove through the parked car (x " +
                                                              std::to_string(traffic.position[0]) + ", parked " +
                                                              std::to_string(parked.position[0]) + ").");
    std::cout << "blocked traffic: stops at x " << traffic.position[0] << " against the parked car at x "
              << parked.position[0] << "\n";
}

// OG-435 review: the player car rams a parked car whose GetMetatype is 38 (the cop car metatype; the test gives the
// pickup's record that metatype, so only the identity changes). ContactListener::Add 0x32096e..0x3209c2 raises
// EvPlayer {22, 4} through CityVehicleCallees::raisePlayerEvent; a car of another metatype raises nothing.
void ramCopCar(const CityActor& car, const CityActor& pickup)
{
    auto cop = pickup;
    cop.vehicleMetatype = 38;
    for (const bool isCop : {true, false}) {
        Rig rig(car, 0, {0, 3000, 0});
        std::vector<std::int32_t> events;
        rig.callees.raisePlayerEvent = [&](std::int32_t state) { events.push_back(state); };
        OtherCar parked(isCop ? cop : pickup, rig.terrain, {0, 0, 0}, 90, false);
        auto& other = parked.vehicle();
        require(other.metatype() == (isCop ? 38 : *pickup.vehicleMetatype), "The parked car's metatype is not its actor's.");
        for (int i = 0; i < 400 && rig.physics().collisions() == 0; ++i) {
            rig.frame(20, 1, 0);
            parked.move({0, 0}, 20);
        }
        require(rig.physics().collisions() > 0, "The player's car never reached the parked car.");
        if (isCop) {
            require(!events.empty() && std::all_of(events.begin(), events.end(), [](std::int32_t s) { return s == 4; }),
                    "Ramming a metatype-38 car did not raise EvPlayer 4 (" + std::to_string(events.size()) + " events).");
            std::cout << "ram cop car: EvPlayer {22, 4} raised " << events.size() << " time(s)\n";
        } else {
            require(events.empty(), "Ramming a car that is not metatype 38 raised EvPlayer.");
        }
    }
}

// ---------------------------------------------------------------- OG-441: the vehicle AI
float planarDistance(const std::array<float, 3>& a, const std::array<float, 3>& b)
{
    return std::hypot(a[0] - b[0], a[1] - b[1]);
}

// OG-441: Race::addOpponent 0x3387f9 gives the rival its path, a VehicleController in RaceDriving (1) and the race limit;
// Vehicle::_processAIFlags 0x312081 then drives it waypoint to waypoint through its own controls (accelerate 0.5 under
// 0x400, turn towards CheckDestination's point), each arrival (< 500 cm) raising EvNPCVehicle(1), which
// civ_vehicle / scripted_vehicle's row {1, 1, 1} answers with getNextPoint's next waypoint (setCurrentWaypoint first).
// Race::evaluate's opponent test (path size == current waypoint) holds once the last waypoint was handed out.
struct RaceRun {
    float peakSpeed = 0;
    std::vector<float> closest;
    bool finished = false;
    int frames = 0;
};
RaceRun raceRival(const CityActor& car, const CityActor& rivalActor, std::array<float, 3> playerAt, bool verbose)
{
    Rig rig(car, 0, playerAt);
    // The rival heads +x (yaw 90) along y = -3000; the path runs ahead, then turns right (towards -y).
    OtherCar rival(rivalActor, rig.terrain, {-3000, -3000, 0}, 90, false);
    auto& v = rival.vehicle();
    const std::vector<std::array<float, 3>> path{{2000, -3000, 0}, {8000, -3000, 0}, {8000, -9000, 0}};
    rival.body.physics->raceOpponent(path, 100);
    const auto& tune = v.tuning();
    require(rival.body.physics->aiState() == std::optional<std::uint32_t>{1},
            "Race::addOpponent did not leave a controller in RaceDriving (1); kind " + std::to_string(v.kind240()));
    require((v.vehicleFlags() & 0x10000c00u) == 0x10000c00u,
            "The rival's +344 lacks driveToLocation's 0xc00 or the race limit 0x10000000.");
    // Vehicle::setSpeed: kind 6 keeps the race's 100 km/h (+780 = +776); any other kind takes lanes * maxSpeed / 5 (the
    // flat heightmap's wrong-way byte has no lane bits: one lane).
    const float aiSpeed = v.kind240() == 6 ? 100 * 1000.0f / 3600.0f : tune.maxSpeed / 5.0f;
    require(v.aiSpeed() == aiSpeed, "The rival's +776 is " + std::to_string(v.aiSpeed()) + ", Race::addOpponent then "
                                    "Vehicle::setSpeed give " + std::to_string(aiSpeed) + ".");
    // setSpeed's kind-6 branch: speed 0 (the bodies stopped), +780 = +776.
    require(v.aiState().unknown780 == v.aiSpeed() && v.body()->GetLinearVelocity().Length() == 0,
            "Vehicle::setSpeed did not store +780 = +776 and stop the scripted rival's bodies.");
    require(v.aiState().destination == path[0] && v.getCurrentWaypoint() == 0,
            "The rival's first destination is not the path's first waypoint.");
    if (verbose)
        std::cout << "race rival: " << rivalActor.name << " kind " << v.kind240() << ", +776 " << v.aiSpeed()
                  << " m/s (maxSpeed " << tune.maxSpeed << ")\n";
    RaceRun run;
    run.closest.assign(path.size(), 1e9f);
    int waypoint = 0;
    for (; run.frames < 6000 && !rival.body.physics->racePathFinished(); ++run.frames) {
        rig.frame(16, 0, 0);
        rival.body.moverFrame(rig.terrain, rival.position, rival.yaw, rival.ground);
        run.peakSpeed = std::max(run.peakSpeed, v.state().speed);
        const auto current = v.getCurrentWaypoint();
        require(current == waypoint || current == waypoint + 1, "The rival skipped a waypoint.");
        waypoint = current;
        if (waypoint < static_cast<int>(path.size()))
            run.closest[static_cast<size_t>(waypoint)] =
                std::min(run.closest[static_cast<size_t>(waypoint)], planarDistance(rival.position, path[waypoint]));
        // VehicleController::getNextPoint: setCurrentWaypoint(waypoint), then the waypoint's point (waypoint++).
        if (current < static_cast<int>(path.size()))
            require(v.aiState().destination == path[static_cast<size_t>(current)],
                    "The rival drives to a point that is not its current waypoint.");
    }
    run.finished = rival.body.physics->racePathFinished();
    require(run.finished, "The race rival did not finish its path in " + std::to_string(run.frames) + " frames (waypoint " +
                              std::to_string(v.getCurrentWaypoint()) + ", at " + std::to_string(rival.position[0]) + ", " +
                              std::to_string(rival.position[1]) + ").");
    require(rig.physics().worldAiControllers() == 1, "The race left other than one vehicle controller.");
    rival.body = {}; // ~Vehicle: clean's AIManager::removeAI (and EvVehicleDestroyed)
    require(rig.physics().worldAiControllers() == 0, "A destroyed rival kept its vehicle controller.");
    return run;
}

void raceRivalDrives(const CityActor& car, const CityActor& rivalActor)
{
    // The player's car parked far behind the start, then far ahead of the finish (UpdatePhysic's race limit 0x10000000:
    // maximum *= 1 - 0.7 * turn amount, then += maximum * clamp(dot(player - rival, front) / 4500, -1, 1) * 0.67).
    const auto behind = raceRival(car, rivalActor, {-20000, -3000, 0}, true);
    const auto ahead = raceRival(car, rivalActor, {20000, -3000, 0}, false);
    for (size_t i = 0; i < behind.closest.size(); ++i)
        require(behind.closest[i] < 500, "The rival passed waypoint " + std::to_string(i) + " " +
                                             std::to_string(behind.closest[i]) + " cm away (the arrival is < 500 cm).");
    require(ahead.peakSpeed > behind.peakSpeed * 1.2f,
            "The race limit did not speed the rival up behind the player (peak " + std::to_string(ahead.peakSpeed) +
                " m/s with the player ahead, " + std::to_string(behind.peakSpeed) + " behind).");
    require(ahead.frames < behind.frames, "The rival chasing the player did not finish sooner.");
    std::cout << "race rival: follows its 3 waypoints (closest " << behind.closest[0] << ", " << behind.closest[1] << ", "
              << behind.closest[2] << " cm) and finishes; peak " << behind.peakSpeed * 3.6f << " km/h with the player "
              << "behind, " << ahead.peakSpeed * 3.6f << " km/h with the player ahead\n";
}

// OG-441: script 26's VehicleChasePlayer 0x33afda: removeAI, addAI(car, 8), the target (the player's car when seated,
// else the player), +344 |= 0x400800 then | (!(lrand48() & 1) ? 0x200000 : 0x100000), and with a target +776 = +188
// (maxSpeed) and 0x1000. _processAIFlags' pursuit then drives to the target (0x200000: target + front * 300; 0x100000:
// the target +-200 cm by Randomizer::rand() & 1, a draw per frame), and below 1500 cm from a target slower than 30 km/h
// raises EvNPCVehicle(24): scripted_vehicle's {8, 24} -> 4 (freeze: 0x880), whose stop raises 23 -> 11 (the driver's
// exit; CityRender's Cooper carries no driver NPC, so only the state changes).
void chaseFoot(const CityActor& car, const CityActor& cooperActor, std::uint32_t side)
{
    Rig rig(car, 0, {0, 0, 0});
    rig.physics().setDriving(false); // the player is on foot by the parked car
    rig.owner->vehicle->occupied = false;
    // OG-463: the session's AIManager reads PlayerTest from the CityPlayback (on foot: no seat, no getVehicle).
    CityPlayback::AiScope scope(*rig.owner, rig.world, rig.terrain);
    const std::array<float, 3> player{0, -2000, 0};
    OtherCar cooper(cooperActor, rig.terrain, {0, -14000, 0}, 180, false); // yaw 180 faces +y, towards the player
    auto& v = cooper.vehicle();
    CityActor playerActor{};
    playerActor.name = "Player";
    playerActor.scale = {1, 1, 1};
    // A stream whose next draw gives `side`: `probe` runs one draw ahead of `stream`.
    RetailRandom48 stream, probe;
    while (((probe.lrand48() & 1) ? 0x100000u : 0x200000u) != side) stream.lrand48();
    cooper.body.physics->chasePlayer(stream, playerActor, player);
    require(stream.state() == probe.state(), "VehicleChasePlayer drew other than one lrand48.");
    require(cooper.body.physics->aiState() == std::optional<std::uint32_t>{8},
            "VehicleChasePlayer did not leave the Cooper's controller in state 8.");
    require((v.vehicleFlags() & 0x701800u) == (0x401800u | side),
            "The Cooper's +344 is not VehicleChasePlayer's 0x401800 | its lrand48 side.");
    require(v.aiSpeed() == v.tuning().maxSpeed, "VehicleChasePlayer did not set +776 to +188.");
    require(v.aiState().aiTarget && v.aiState().aiTarget->getPosition() == player,
            "The on-foot player is not the Cooper's target.");
    std::set<std::uint32_t> states;
    const auto randomizerBefore = rig.randomizer.state();
    int frames = 0;
    for (; frames < 1500; ++frames) {
        rig.frame(16, 0, 0);
        cooper.body.moverFrame(rig.terrain, cooper.position, cooper.yaw, cooper.ground);
        if (const auto s = cooper.body.physics->aiState()) states.insert(*s);
        if (states.count(11) && v.state().speed < 0.1f) break;
    }
    const float distance = planarDistance(cooper.position, player);
    require(states.count(4) && states.count(11),
            "The Cooper did not freeze (4) and stop for its driver (11) by the on-foot player.");
    require(distance < 1500, "The Cooper stopped " + std::to_string(distance) + " cm from the player.");
    require((side == 0x100000u) == (rig.randomizer.state() != randomizerBefore),
            "The pursuit's Randomizer draws do not follow its side flag.");
    std::cout << "chase on foot: side 0x" << std::hex << side << std::dec << ", state 8 -> 4 -> 11, stopped "
              << distance << " cm from the player after " << frames << " frames\n";
}

void chaseCar(const CityActor& car, const CityActor& cooperActor)
{
    // Seated: the target is the player's car (PlayerTest +240 0x400 and its vehicle).
    Rig rig(car, 0, {0, 0, 0});
    OtherCar cooper(cooperActor, rig.terrain, {0, 20000, 0}, 0, false); // behind the player, both facing -y
    CityPlayback::AiScope scope(*rig.owner, rig.world, rig.terrain); // OG-463: PlayerTest is the seated CityPlayback
    CityActor playerActor{};
    playerActor.name = "Player";
    cooper.body.physics->chasePlayer(rig.random48, playerActor, {0, 0, 0});
    auto& v = cooper.vehicle();
    require(v.aiState().aiTarget == &rig.vehicle(), "The seated player's car is not the Cooper's target.");
    const float start = planarDistance(cooper.position, rig.vehicle().getPosition());
    float closest = start;
    std::optional<int> horn;
    std::int32_t behavior = v.tuning().driverBehavior;
    for (int i = 0; i < 600; ++i) {
        rig.frame(16, i < 200 ? 0.5f : 0.f, 0);
        cooper.body.moverFrame(rig.terrain, cooper.position, cooper.yaw, cooper.ground);
        const auto at = rig.vehicle().getPosition();
        closest = std::min(closest, planarDistance(cooper.position, {at[0], at[1], at[2]}));
        if (!horn && v.contactState().turnSoundPlaying) horn = i;
    }
    require(closest < 1500, "The Cooper did not close on the player's car (" + std::to_string(start) + " cm to " +
                                std::to_string(closest) + ").");
    // ContactListener::Add's sensor branch: the AI car's (0x800) sensor on the player's car plays Vehicle::playHorn
    // once (+792 is never cleared after Vehicle init, 0x30ff0e), which resolves +972 when it was -1.
    require(horn.has_value(), "The Cooper's sensor reached the player's car without Vehicle::playHorn (+792).");
    require(behavior != -1 || (v.tuning().driverBehavior == 0 || v.tuning().driverBehavior == 1),
            "Vehicle::playHorn did not resolve +972 from -1 to lrand48() % 2.");
    std::cout << "chase car: the Cooper closes from " << start << " to " << closest << " cm on the player's car; horn at "
              << "frame " << *horn << " (+972 " << behavior << " -> " << v.tuning().driverBehavior << ")\n";
}

// OG-463: the session's one AIManager (CityAiManager, CityPlayback::ai). The CityPlayback's vehicle world binds it
// (stepVehiclePhysics), so the Cooper's VehicleController is in the manager the fight NPCs use, and one
// EventManager::raise reaches the WantedLevelManager (attached first for 22, 16 and 19) and then the controllers:
//  - EvPlayer 9 (PlayerTest::startDriving 0x303b0e, after setVehicle): VehicleController::onEvent 0x342585 case 22
//    retargets a state-8 pursuit of the player to getVehicle; EvPlayer 10 (stopDriving 0x304828, the seat bit cleared,
//    getVehicle still the car) back to the player;
//  - the pursuit's EvNPCVehicle raises (Vehicle::Update) reach the WantedLevelManager too (it attaches 19);
//  - the vehicle world cannot move to another AIManager while its cars hold controllers.
void sharedAiManager(const CityActor& car, const CityActor& cooperActor)
{
    auto rig = std::make_unique<Rig>(car, 0.f, std::array<float, 3>{0, 0, 0});
    rig->physics().setDriving(false);
    rig->owner->vehicle->occupied = false;
    bool holdsCar = false;
    rig->owner->playerHoldsCar = [&holdsCar] { return holdsCar; };
    auto cooper = std::make_unique<OtherCar>(cooperActor, rig->terrain, std::array<float, 3>{0, -14000, 0}, 180.f, false);
    auto& v = cooper->vehicle();
    auto manager = rig->owner->aiManager();
    struct Delivery {
        std::int32_t id, value;
        RetailLevelObject* cooperTarget; // the Cooper's +140 when the WantedLevelManager got the event
    };
    std::vector<Delivery> wanted;
    manager->wanted = [&](const RetailAiEvent& e) { wanted.push_back({e.eventId(), e.value(), v.aiTarget()}); };
    CityPlayback::AiScope scope(*rig->owner, rig->world, rig->terrain);
    CityActor playerActor{};
    playerActor.name = "Player";
    playerActor.scale = {1, 1, 1};
    cooper->body.physics->chasePlayer(rig->random48, playerActor, {0, -2000, 0});
    require(manager->manager().vehicleControllers().size() == 1 && cooper->body.physics->aiState() == std::optional<std::uint32_t>{8},
            "The Cooper's VehicleController is not in the CityPlayback's AIManager.");
    require(v.aiTarget() == manager->playerObject(), "The on-foot pursuit's target is not the AIManager's player.");
    // A controller attached and removed again before any raise (both only queued) is not left in a group.
    {
        auto passing = std::make_unique<OtherCar>(cooperActor, rig->terrain, std::array<float, 3>{3000, -14000, 0}, 180.f, false);
        passing->body.physics->chasePlayer(rig->random48, playerActor, {0, -2000, 0});
        require(manager->manager().vehicleControllers().size() == 2, "The second pursuit is not in the AIManager.");
    }
    require(manager->manager().vehicleControllers().size() == 1, "The removed car's controller is still in the AIManager.");
    auto& events = manager->eventManager();
    events.refresh();
    for (std::int32_t g = 0; g < events.groupCount(); ++g)
        if (events.groupEventId(g) == 22)
            require(events.receivers(g).size() == 3,
                    "EvPlayer has " + std::to_string(events.receivers(g).size()) +
                        " receivers, not the WantedLevelManager, the native cops (OG-499) and the Cooper (a removed "
                        "controller stayed attached).");
    // PlayerTest::startDriving: setVehicle (getVehicle answers the car), the seat, then EvPlayer 9.
    holdsCar = true;
    rig->owner->vehicle->occupied = true;
    rig->owner->raisePlayerEvent(rig->world, rig->terrain, 9);
    require(wanted.size() == 1 && wanted[0].id == 22 && wanted[0].value == 9,
            "EvPlayer 9 did not reach the WantedLevelManager once.");
    require(wanted[0].cooperTarget == manager->playerObject(),
            "The WantedLevelManager did not get EvPlayer 9 before the Cooper's controller (attach order).");
    require(v.aiTarget() == &rig->vehicle(), "EvPlayer 9 did not retarget the state-8 pursuit to the player's car.");
    // PlayerTest::stopDriving: the seat bit goes, getVehicle still names the car, then EvPlayer 10.
    rig->owner->vehicle->occupied = false;
    rig->owner->raisePlayerEvent(rig->world, rig->terrain, 10);
    require(wanted.size() == 2 && wanted[1].value == 10 && v.aiTarget() == manager->playerObject(),
            "EvPlayer 10 did not retarget the pursuit back to the player.");
    holdsCar = false;
    // The pursuit's own EvNPCVehicle raises (24 by the player, 23 at the freeze's stop) reach the WantedLevelManager.
    for (int frame = 0; frame < 1500 && cooper->body.physics->aiState() != std::optional<std::uint32_t>{11}; ++frame) {
        manager->placePlayer({0, -2000, 0});
        rig->frame(16, 0, 0);
    }
    const auto vehicleEvents = std::count_if(wanted.begin(), wanted.end(), [](const Delivery& d) { return d.id == 19; });
    require(cooper->body.physics->aiState() == std::optional<std::uint32_t>{11} && vehicleEvents >= 2,
            "The Cooper's EvNPCVehicle raises did not reach the WantedLevelManager (" + std::to_string(vehicleEvents) +
                ").");
    // Another AIManager cannot take the world while the Cooper holds a controller.
    auto other = std::make_unique<CityPlayback>();
    bool refused = false;
    try {
        other->bindAiWorld(rig->terrain);
    } catch (const std::logic_error&) {
        refused = true;
    }
    require(refused, "A second AIManager took the vehicle world while its car held a controller.");
    std::cout << "shared AIManager: EvPlayer 9 / 10 retarget the Cooper (WantedLevelManager first), " << vehicleEvents
              << " EvNPCVehicle raises reached the WantedLevelManager\n";
}

// OG-441: SpawnPoint::spawn 0x3067d5's traffic part (CityVehiclePhysics::spawnTraffic, not yet called by CityRender):
// Vehicle::setSpeed (one lane on the flat heightmap: +776 = maxSpeed / 5, the bodies moving along the front), then
// AIManager::addAI(vehicle, 0): civ_vehicle's initial state 1 drives to GetNextRandomPos(slot 0, mode 1), one lrand48
// roll (RetailRandomPosition::next), and raises EvNPCVehicle(1) on arrival for the next random point.
void trafficCar(const CityActor& car, const CityActor& trafficActor)
{
    Rig rig(car, 0, {0, 3000, 0});
    // The opening's pickup record is a scripted car (kind 6); a SpawnPoint traffic car's record is kind 0
    // (Structs::Car word 72, Vehicle::Load's +240): the pickup record with word 72 = 0 stands for one.
    auto civ = trafficActor;
    civ.vehicleRecord->vehicleWords[0] = 0;
    OtherCar traffic(civ, rig.terrain, {-2400, 0, 0}, 90, false);
    auto& v = traffic.vehicle();
    rig.frame(16, 0, 0); // the car's first Update tracks its ground triangle (PhysicInfo slot 0)
    RetailRandom48 stream, probe;
    traffic.body.physics->spawnTraffic(stream);
    int draws = 0;
    for (; draws < 16 && probe.state() != stream.state(); ++draws) probe.lrand48();
    require(draws == 1, "SpawnPoint's addAI drew " + std::to_string(draws) + " lrand48, GetNextRandomPos draws one.");
    require(traffic.body.physics->aiState() == std::optional<std::uint32_t>{1} && v.kind240() == 0,
            "A kind-0 traffic car's controller is not civ_vehicle's state 1 (kind " + std::to_string(v.kind240()) + ").");
    require((v.vehicleFlags() & 0xf80u) == 0xc00u, "The traffic car's +344 is not driveToLocation's 0xc00.");
    require(v.aiSpeed() == v.tuning().maxSpeed / 5.0f, "Vehicle::setSpeed did not give one lane's maxSpeed / 5.");
    require(std::abs(v.state().speed - v.aiSpeed()) < 0.01f || v.body()->GetLinearVelocity().Length() > 0,
            "Vehicle::setSpeed did not set the traffic car moving.");
    rig.frame(16, 0, 0);
    traffic.body.moverFrame(rig.terrain, traffic.position, traffic.yaw, traffic.ground);
    require(traffic.position[0] > -2400, "The traffic car did not move along its front after setSpeed.");
    std::cout << "traffic car: kind 0, state 1, +776 " << v.aiSpeed() << " m/s, destination " << v.aiState().destination[0]
              << ", " << v.aiState().destination[1] << " (one lrand48)\n";
}

// OG-469: SpawnPoint::spawn 0x3067d5's car part on CityRender's default path (CityVehicleBody::spawn, which
// updateCitySpawns' spawn callback calls): OnSpawn's Vehicle at the spawn pose, then for a traffic group (3)
// setSpeed 0x3069ac and AIManager::addAI(vehicle, 0) 0x3069ba in the CityPlayback's one AIManager (one lrand48);
// a parked group (11, cmp #0xb at 0x3069a6) gets no AI; OG-531: a kind-3 car gets its CopVehicleController
// (0x340398: state 1's GetNextRandomPos, then onEvent(EvWantedLevelChanged); at wanted level 1 its pursuit's side
// lrand48. At level 0 the event's switchState(1) takes a second GetNextRandomPos from the cached edge, which the
// flat fixture's two neighbourless triangles cannot give: the live smoke covers it). The AI car then drives itself in the world's frames (each arrival's EvNPCVehicle {19, 1} runs
// civ_vehicle's getNextPoint: one more GetNextRandomPos lrand48), its pose is its Vehicle's, and its despawn
// (~Vehicle: clean's removeAI) takes its controller out of the AIManager.
// Follows a stream from the libc default seed (RetailRandom48 cannot be copied): draws since the last sync.
struct Lrand48Counter {
    RetailRandom48 probe;
    std::size_t sync(const RetailRandom48& stream)
    {
        std::size_t draws = 0;
        for (; draws < 100000 && probe.state() != stream.state(); ++draws) probe.lrand48();
        require(probe.state() == stream.state(), "The lrand48 stream did not advance by whole draws.");
        return draws;
    }
};

void spawnPointCars(const CityActor& car, const CityActor& trafficActor)
{
    auto rig = std::make_unique<Rig>(car, 0.f, std::array<float, 3>{0, 6000, 0});
    auto civ = std::make_unique<CityActor>(trafficActor);
    civ->vehicleRecord->vehicleWords[0] = 0; // a SpawnPoint traffic record's kind 0 (see trafficCar)
    auto cop = std::make_unique<CityActor>(trafficActor);
    cop->vehicleRecord->vehicleWords[0] = 3; // a cop car's kind 3 (Structs::Car word 72 -> +240)
    const auto ground = [&](const std::array<float, 3>& at) {
        const auto contact = rig->terrain.groundContact(at);
        require(contact.has_value(), "The flat fixture has no ground under a spawn point.");
        return std::optional<size_t>{contact->triangle};
    };
    // The player's car settles first (its landing plays Vehicle::Update's impact sound: one lrand48).
    for (int frame = 0; frame < 30; ++frame) rig->frame(33, 0, 0);
    const auto controllers = rig->physics().worldAiControllers();
    auto counter = std::make_unique<Lrand48Counter>();
    counter->sync(rig->random48);

    // Parked (group 11): the Vehicle alone, no draw, no controller.
    auto parked = std::make_unique<CityVehicleBody>();
    require(!parked->spawn(*civ, rig->terrain, {2400, -3000, 0}, 0, ground({2400, -3000, 0}), 11, *rig->owner, rig->world),
            "A parked SpawnPoint car was given the vehicle AI.");
    require(parked->physics && !parked->physics->following() && !parked->physics->aiState() &&
                counter->sync(rig->random48) == 0 && rig->physics().worldAiControllers() == controllers,
            "A parked SpawnPoint car drew lrand48, follows a mover or holds a controller.");

    // OG-531: cop traffic (group 3, kind 3): its CopVehicleController (state 1) at wanted level 1, two lrand48 (the
    // constructor's switchState(1) and the pursuit's side), +344 0x2000; the AIManager's player takes the player's scene.
    std::int32_t level = 1;
    rig->owner->aiManager()->wantedLevel = [&level]() -> std::int32_t& { return level; };
    rig->owner->playerCarState372 = [] { return 0; };
    auto police = std::make_unique<CityVehicleBody>();
    require(police->spawn(*cop, rig->terrain, {-2400, -6000, 0}, 0, ground({-2400, -6000, 0}), 3, *rig->owner, rig->world),
            "A cop traffic car was not given its CopVehicleController.");
    const auto copDraws = counter->sync(rig->random48);
    require(!police->physics->following() && police->physics->aiState() == std::optional<std::uint32_t>{1} &&
                copDraws == 2 && rig->physics().worldAiControllers() == controllers + 1 &&
                (police->physics->vehicle().vehicleFlags() & 0x2000u) && rig->owner->aiManager()->playerHasScene(),
            "A cop traffic car is not CopVehicleController's state 1 pursuing the player (" + std::to_string(copDraws) +
                " lrand48).");
    police.reset(); // ~Vehicle: clean's removeAI
    require(rig->physics().worldAiControllers() == controllers, "The despawned cop car's controller stayed.");

    // Civilian traffic (group 3, kind 0): setSpeed, addAI(vehicle, 0), one lrand48.
    auto traffic = std::make_unique<CityVehicleBody>();
    const std::array<float, 3> start{-2400, 0, 0};
    require(traffic->spawn(*civ, rig->terrain, start, 90, ground(start), 3, *rig->owner, rig->world),
            "A civilian traffic car was not given the vehicle AI.");
    auto& v = traffic->physics->vehicle();
    require(counter->sync(rig->random48) == 1, "SpawnPoint's addAI did not draw one lrand48.");
    require(traffic->physics->aiState() == std::optional<std::uint32_t>{1} && !traffic->physics->following() &&
                rig->physics().worldAiControllers() == controllers + 1 && (v.vehicleFlags() & 0xf80u) == 0xc00u &&
                v.aiSpeed() == v.tuning().maxSpeed / 5.0f,
            "The civilian traffic car is not civ_vehicle's state 1 with setSpeed's +776 and driveToLocation's 0xc00.");
    require(rig->owner->aiManager()->manager().vehicleControllers().size() == controllers + 1,
            "The traffic car's controller is not in the CityPlayback's AIManager.");
    bool refused = false;
    try {
        traffic->spawn(*civ, rig->terrain, start, 90, ground(start), 3, *rig->owner, rig->world);
    } catch (const std::logic_error&) {
        refused = true;
    }
    require(refused, "SpawnPoint::spawn reused a car slot that holds a Vehicle.");

    parked.reset();
    // The world's frames drive it towards its GetNextRandomPos destination (the player's car stands still): its
    // pose is its Vehicle's, and no frame draws lrand48 before the arrival (within 500 cm: EvNPCVehicle {19, 1} ->
    // getNextPoint's next GetNextRandomPos). The flat fixture's two triangles have no neighbours, so the walk past
    // the arrival is the live smoke's (retail navigation); the test stops 1500 cm short of it.
    auto pose = start;
    float yaw = 90;
    auto triangle = ground(start);
    const auto destination = v.aiState().destination;
    const auto remaining = [&] { return std::hypot(destination[0] - pose[0], destination[1] - pose[1]); };
    const auto initial = remaining();
    int frames = 0;
    for (; frames < 900 && remaining() > 1500; ++frames) {
        rig->frame(33, 0, 0);
        require(counter->sync(rig->random48) == 0, "A traffic car's frame drew lrand48 before its arrival (no collision "
                                                   "here).");
        require(v.aiState().destination == destination, "The traffic car's destination changed before its arrival.");
        require(!traffic->moverFrame(rig->terrain, pose, yaw, triangle), "An AI traffic car followed a mover.");
        const auto f = traffic->frame();
        require(pose == f.position && yaw == f.yawDegrees, "The AI traffic car's pose is not its Vehicle's.");
    }
    require(initial > 1500 && remaining() <= 1500,
            "The AI traffic car did not drive to its random destination (" + std::to_string(initial) + " -> " +
                std::to_string(remaining()) + " cm).");
    require(traffic->physics->aiState() == std::optional<std::uint32_t>{1}, "The traffic car left civ_vehicle's state 1.");

    // Despawn: ~Vehicle runs clean's removeAI first.
    traffic.reset();
    require(rig->physics().worldAiControllers() == controllers &&
                rig->owner->aiManager()->manager().vehicleControllers().size() == controllers,
            "The despawned traffic car's controller stayed in the AIManager.");
    std::cout << "SpawnPoint cars: parked without AI, cop traffic CopVehicleController 1, civilian traffic civ_vehicle 1 (one lrand48), "
              << initial << " -> " << remaining() << " cm in " << frames << " frames without a draw, controller gone at despawn\n";
}

// OG-531: a SpawnPoint police car's CopVehicleController (WANTED.md "OG-531"). At wanted level 2 addAI's
// onEvent(EvWantedLevelChanged) pursues the on-foot player (+140 the AIManager's player, +344 0x2000 and one side bit
// from lrand48); Vehicle::_processAIFlags 0x312c82 then sees him within 30 m (LevelObject::canSeeLevelObject over the
// vehicle world): +344 0x4000, EvNPCVehicle 18 (the WantedLevelManager first, then state 8: +776 = +188, 0x1000),
// Vehicle::playSiren 0x312021 (SoundManager::playEx(241, loop), bit 27) and the frame's UpdatePhysic siren(on) tail
// (the +884 node shown, flags 0x200 / 2 off, type 13); within 15 m of the standing player EvNPCVehicle 24 (state 4:
// freeze), whose 0x80 branch raises EvNPCVehicle 23 on the next frame: the crew case (spawnNPCInVehicle(48) held,
// getOutOfVehicle counted), clearOnAlert (stopSiren), +344 = 0 and EvVehicleDeactivated (the controller goes); the
// next siren(off) tail hides the node again.
// OG-537: the crew NPC CityAiManager::spawnCrew returns (CityRender: a FatCop crew slot, cityCrewSpawn). Only
// Character::getOutOfVehicle is reached in the crew case; every other member is a test failure.
struct CrewStub final : RetailAiNpc {
    std::vector<std::pair<bool, bool>> getOuts;
    [[noreturn]] static void call(const char* member) {
        throw std::logic_error(std::string("OG-537 test: the crew case reached ") + member + ".");
    }
    void getOutOfVehicle(bool left, bool markExit) override { getOuts.emplace_back(left, markExit); }
    RetailAiObject object() override { call("LevelObject"); }
    std::uint32_t& flags356() override { call("NPC +356"); }
    std::int32_t category428() override { call("NPC +428"); }
    std::uint32_t flags4() override { call("LevelObject +4"); }
    std::uint32_t& movementFlags() override { call("Character +236"); }
    RetailAiObject target() override { call("Character +260"); }
    RetailAiPoint searchOrigin() override { call("NPC +360"); }
    std::array<float, 4> rotation372() override { call("NPC +372"); }
    void goToNextPoint(bool) override { call("NPC::goToNextPoint"); }
    void wait(std::int32_t) override { call("NPC::wait"); }
    void goToLocation(const RetailAiPoint&) override { call("NPC::goToLocation"); }
    void runToLocation(const RetailAiPoint&) override { call("NPC::runToLocation"); }
    void setTarget(RetailAiObject) override { call("NPC::SetTarget"); }
    void attackTarget(RetailAiObject) override { call("NPC::attackTarget"); }
    void goToVehicle(RetailAiObject, bool, bool, bool, bool) override { call("NPC::goToVehicle"); }
    void clearOnAlert() override { call("NPC::clearOnAlert"); }
    void freeze() override { call("NPC::freeze"); }
    void flee(const RetailAiPoint&) override { call("NPC::flee"); }
    void goToIdle() override { call("Character::goToIdle"); }
    bool canSeeLevelObject(RetailAiObject, RetailAiPoint&) override { call("LevelObject::canSeeLevelObject"); }
    void setRotation(const std::array<float, 4>&) override { call("LevelObject::SetRotation"); }
    std::int32_t weaponType() override { call("Weapon::getWeaponType"); }
    RetailAiPoint position() override { call("NPC::GetPosition"); }
    RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint&) override { call("GetNextRandomPos"); }
    bool isEnabled() override { call("LevelObject::isEnabled"); }
    void enable() override { call("NPC::Enable"); }
    void disable() override { call("NPC::Disable"); }
    bool sceneVisible() override { call("ISceneNode::isVisible"); }
    void show() override { call("Character::show"); }
};

// crewMode 0: spawnCrew unbound (the held crew, as OG-531); 1 (OG-537): spawnCrew bound, returning a crew NPC (the
// crew case's spawnNPCInVehicle then getOutOfVehicle(true, false) on it; nothing held); 2 (OG-537): spawnCrew bound but
// out of crew slots (NULL: the held crew, counted).
void copCarPursuit(const CityActor& car, const CityActor& trafficActor, FileSystemBase& files, int crewMode = 0)
{
    auto rig = std::make_unique<Rig>(car, 0.f, std::array<float, 3>{0, -8000, 0});
    RetailColladaAnimatorDatabase animators(files);
    cityBindExplosionAnimators(rig->terrain, &animators); // the pool scenes' ranges (cop_lights.bdae's for +884)
    rig->physics().setDriving(false);
    rig->owner->vehicle->occupied = false;
    rig->owner->player->position = {0, 0, 0};
    auto cop = std::make_unique<CityActor>(trafficActor);
    cop->vehicleRecord->vehicleWords[0] = 3;
    auto manager = rig->owner->aiManager();
    std::int32_t level = 2;
    std::vector<std::pair<std::int32_t, std::int32_t>> wanted;
    manager->wanted = [&](const RetailAiEvent& e) { wanted.push_back({e.eventId(), e.value()}); };
    manager->wantedLevel = [&level]() -> std::int32_t& { return level; };
    manager->processWantedLevel = [] {};
    rig->owner->playerObjectWord = [](bool) -> RetailLevelObject* { return nullptr; };
    rig->owner->playerCarState372 = [] { return 0; };
    CrewStub crewNpc;
    std::vector<RetailVehicle*> crewCars;
    std::optional<CityVehiclePhysics::SeatFrame> crewSeat;
    CityVehicleBody* crewBody = nullptr;
    if (crewMode)
        manager->spawnCrew = [&](RetailVehicle& vehicle) -> RetailAiNpc* {
            crewCars.push_back(&vehicle);
            // What cityCrewSpawn's Character::initInVehicle reads: the car's scene, its left door dummy, its axes.
            if (crewBody && &crewBody->physics->vehicle() == &vehicle) crewSeat = crewBody->physics->seatFrame(true);
            return crewMode == 1 ? &crewNpc : nullptr;
        };
    for (int frame = 0; frame < 10; ++frame) rig->frame(16, 0, 0);
    const std::array<float, 3> at{0, 2500, 0};
    const auto contact = rig->terrain.groundContact(at);
    require(contact.has_value(), "The flat fixture has no ground under the police car.");
    auto police = std::make_unique<CityVehicleBody>();
    require(police->spawn(*cop, rig->terrain, at, 0, contact->triangle, 3, *rig->owner, rig->world),
            "The police car was not given its CopVehicleController.");
    auto& v = police->physics->vehicle();
    crewBody = police.get();
    const auto& e = police->physics->effects();
    require(v.aiTarget() == manager->playerObject() && (v.vehicleFlags() & 0x2000u) &&
                ((v.vehicleFlags() & 0x300000u) == 0x100000u || (v.vehicleFlags() & 0x300000u) == 0x200000u) &&
                police->physics->aiState() == std::optional<std::uint32_t>{1},
            "addAI's onEvent(EvWantedLevelChanged) at level 2 did not pursue the player (+344 0x2000 and a side bit).");
    require(e.hasSirenNode && !e.siren.visible && !e.siren.lighting, "The police car has no hidden +884 grab.");
    CityPlayback::AiScope scope(*rig->owner, rig->world, rig->terrain);
    std::vector<std::uint32_t> states;
    int sight = -1, siren = -1, lit = -1, crew = -1, hidden = -1;
    for (int frame = 0; frame < 1500 && hidden < 0; ++frame) {
        manager->placePlayer({0, 0, 0});
        rig->frame(16, 0, 0);
        if (const auto s = police->physics->aiState(); s && (states.empty() || states.back() != *s)) states.push_back(*s);
        if (sight < 0 && (v.vehicleFlags() & 0x4000u)) sight = frame;
        if (siren < 0 && police->physics->sirenPlays()) {
            siren = frame;
            require(v.vehicleFlags() & 0x08000000u, "playSiren did not set +344 bit 27.");
        }
        if (lit < 0 && e.siren.visible) {
            lit = frame;
            require(!e.siren.lighting && !e.sirenBackfaceCulling && e.siren.materialType == 13 && e.sirenLooping,
                    "The siren(on) tail did not give the +884 node flags 0x200 / 2 off and type 13.");
        }
        if (crew < 0 && (crewMode == 1 ? !crewNpc.getOuts.empty() : manager->crewHeld() == 1)) {
            crew = frame;
            require(!police->physics->aiState() && v.vehicleFlags() == 0,
                    "The crew case did not clear +344 and remove the controller (EvVehicleDeactivated).");
        }
        if (crew >= 0 && !e.siren.visible) hidden = frame;
    }
    const auto count = [&](std::int32_t value) {
        return std::count(wanted.begin(), wanted.end(), std::pair<std::int32_t, std::int32_t>{19, value});
    };
    require(sight >= 0 && siren == sight && lit == sight && count(18) == 1,
            "The police car did not see the player (+344 0x4000, EvNPCVehicle 18 to the WantedLevelManager) and play its "
            "siren, lit by the same frame's UpdatePhysic tail (sight " + std::to_string(sight) + ", siren " + std::to_string(siren) +
                ", lit " + std::to_string(lit) + ", 18 x " + std::to_string(count(18)) + ").");
    require(states.size() >= 2 && states[0] == 8 && states[1] == 4 && count(24) == 1 && count(23) == 1,
            "The pursuit did not run states 8 then 4 with EvNPCVehicle 24 and 23.");
    require(crew >= 0 && hidden == crew && police->physics->sirenPlays() == 1,
            "The crew case did not run, or the +884 node was not hidden by the frame's siren(off) tail.");
    if (crewMode) {
        require(crewCars == std::vector<RetailVehicle*>{&v} && crewSeat,
                "OG-537: GameObjectManager::spawnNPCInVehicle did not reach spawnCrew once with the police car.");
        const auto& f = *crewSeat;
        const float doorToCar = std::hypot(f.door[12] - f.position[0], f.door[13] - f.position[1]);
        require(doorToCar > 30 && doorToCar < 300 && std::abs(f.absolute[12] - f.position[0]) < 1 &&
                    std::abs(f.absolute[13] - f.position[1]) < 1,
                "OG-537: the seat frame's door dummy is not beside the car (" + std::to_string(doorToCar) + " cm).");
        // The left door is on the car's -right side (Character::positionInVehicle's seat = door + right * 118).
        const float side = (f.door[12] - f.position[0]) * f.right[0] + (f.door[13] - f.position[1]) * f.right[1];
        require(side < 0, "OG-537: dummy_door_front_left-node is not on the car's left.");
        if (crewMode == 1)
            require(crewNpc.getOuts == std::vector<std::pair<bool, bool>>{{true, false}} && manager->crewHeld() == 0,
                    "OG-537: the crew case did not run getOutOfVehicle(true, false) on the spawned crew (none held).");
        else
            require(crewNpc.getOuts.empty() && manager->crewHeld() == 1,
                    "OG-537: a NULL spawnCrew (no crew slot) did not keep the held crew.");
    }
    std::cout << "police car: pursuit at level 2, sight / playSiren at frame " << sight << ", lit at " << lit
              << ", states 8 4, crew at frame " << crew << (crewMode == 1 ? " (spawned)" : " (held)") << ", hidden at "
              << hidden << "; "
              << police->physics->sirenOnCalls() << " siren(on) / " << police->physics->sirenOffCalls()
              << " siren(off) calls\n";
}

// OG-531: the +884 cop_lights node as CityRender builds and draws it: the pool scene's two mesh nodes (appendScene's
// marker meshes, the grab's flag 2 off), each with its CVisibility track; cityVehicleSirenTime's looping timeline; and
// poseCityCopLights under car_cop.bdae's cop_lights-node, a hidden node's range collapsed.
void copLightsDraw(FileSystemBase& files, const CityAssets& city)
{
    const auto scene = loadCityScene(files, "cop_lights.bdae");
    RetailColladaAnimatorDatabase animators(files); // CityRender's animatorDatabase (the load's one decode)
    const auto clip = readCityCopLightsClip(animators, scene);
    std::size_t visibilityTracks = 0;
    for (const auto& channel : clip.channels)
        if (channel.transform == CityAnimationTransform::visibility) ++visibilityTracks;
    require(visibilityTracks == 2 && clip.durationMs > 0,
            "cop_lights.bdae has not its two CVisibility tracks (" + std::to_string(visibilityTracks) + " of " +
                std::to_string(clip.channels.size()) + ", " + std::to_string(clip.durationMs) + " ms).");
    CityDrawData draw;
    const auto lights = appendCityCopLights(draw, city, scene);
    require(lights.meshes.size() == 2 && lights.surfaceCount >= 2, "cop_lights.bdae did not append its two mesh nodes.");
    std::size_t triangles = 0;
    for (std::size_t i = lights.firstSurface; i < lights.firstSurface + lights.surfaceCount; ++i) {
        require(draw.surfaces[i].material && !(draw.surfaces[i].material->flags & 2u),
                "A cop_lights surface lacks the grab's SetMaterialFlag(siren, 2, false).");
        triangles += draw.surfaces[i].indexCount / 3;
    }
    // The looping timeline (on tail) and the held one (off tail), from each jumpTo.
    CityVehiclePhysics::Effects effects;
    effects.hasSirenNode = true;
    effects.siren.visible = true;
    effects.siren.timelineStartMs = 0;
    effects.siren.timelineEndMs = static_cast<int32_t>(clip.durationMs);
    effects.siren.jumps = 1;
    effects.siren.timelineScale = 1;
    effects.sirenLooping = true;
    uint32_t jumps = 0;
    float timeline = 0;
    const float end = static_cast<float>(clip.durationMs);
    auto t = cityVehicleSirenTime(effects, jumps, timeline, 20);
    require(t && *t == 20 && jumps == 1, "The siren timeline did not start at its jump.");
    t = cityVehicleSirenTime(effects, jumps, timeline, end);
    require(t && std::abs(*t - 20) < 0.01f, "The looping siren timeline did not wrap past its end.");
    effects.sirenLooping = false;
    t = cityVehicleSirenTime(effects, jumps, timeline, end);
    require(t && *t == end, "A timeline without setLoop(true) is not held at its end.");
    effects.siren.visible = false;
    require(!cityVehicleSirenTime(effects, jumps, timeline, 20), "A hidden +884 node is animated.");
    // Posed under car_cop.bdae's cop_lights-node.
    auto carActor = std::make_shared<CityActor>();
    carActor->model = loadCityScene(files, "car_cop.bdae");
    carActor->scale = {1, 1, 1};
    require(cityCarHasCopLightsMount(carActor->model), "car_cop.bdae has no cop_lights-node.");
    CitySpawnMesh mesh{0, 0, 0, carActor, {}, {}, {}, {}, {}};
    const std::array<float, 3> position{1000, 2000, 30}, rotation{0, 0, 90};
    std::array<std::size_t, 2> hiddenTimes{};
    for (uint32_t ms = 0; ms <= clip.durationMs; ms += 10) {
        poseCityCopLights(mesh, position, rotation, nullptr, scene, clip, lights, static_cast<float>(ms), draw.vertices.data());
        for (std::size_t m = 0; m < lights.meshes.size(); ++m) {
            const auto& part = lights.meshes[m];
            const auto* first = draw.vertices.data() + part.firstVertex;
            bool collapsed = true;
            for (std::size_t i = 1; i < part.positions.size(); ++i)
                if (first[i].position != first[0].position) collapsed = false;
            if (collapsed) {
                ++hiddenTimes[m];
                continue; // a degenerate range draws nothing wherever it lies
            }
            const auto& p = first[0].position;
            require(std::hypot(p[0] - position[0], p[1] - position[1]) < 400 && p[2] > position[2],
                    "A cop_lights vertex is not on the car's roof (" + std::to_string(p[0]) + ", " + std::to_string(p[1]) +
                        ", " + std::to_string(p[2]) + ").");
        }
    }
    const std::size_t samples = clip.durationMs / 10 + 1;
    require(hiddenTimes[0] > 0 && hiddenTimes[0] < samples && hiddenTimes[1] > 0 && hiddenTimes[1] < samples &&
                hiddenTimes[0] != hiddenTimes[1],
            "The cop_lights meshes do not flash by their CVisibility tracks.");
    std::cout << "cop_lights: 2 meshes (" << triangles << " triangles), clip " << clip.durationMs << " ms, hidden samples " << hiddenTimes[0] << " / "
              << hiddenTimes[1] << " of " << clip.durationMs / 10 + 1 << "\n";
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
    car.rotationDegrees = {0, 0, poseAuthoredYaw(carYaw)}; // `carYaw` is the pose heading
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

// OG-499: the native stand-in cops' CopController::onEvent 0x341381 / CopVehicleController::onEvent 0x341a3d EvPlayer
// (22, 2) case through the session's AIManager (CityAiManager::nativeCops, on a heap manager with no world): each unit
// whose squared distance to the player is at most 9000000 (30 m, z included) raises WantedLevelManager +8 to 1 and runs
// _processWantedLevel 0x342e05 once (retailAiRaiseWantedLevel); a level of 1 or more is kept and not processed. Only
// state 2 asks for the units. Unbound units with the WantedLevelManager bound throw; with no WantedLevelManager (unit
// tests) the receiver does nothing, as the forwarder.
void nativeCopsPlayerShot()
{
    auto manager = std::make_unique<CityAiManager>();
    struct Player final : CityAiManager::Player {
        bool exists() override { return true; }
        bool seated() override { return false; }
        RetailVehicle* vehicle() override { return nullptr; }
        std::optional<std::array<float, 3>> position() override { return std::array<float, 3>{1000, 2000, 50}; }
    } player;
    manager->fallback = &player;
    std::int32_t level = 0;
    int processed = 0, asked = 0;
    std::vector<std::int32_t> delivered;
    std::vector<std::array<float, 3>> cops;
    manager->wanted = [&](const RetailAiEvent& e) { delivered.push_back(e.value()); };
    manager->wantedLevel = [&]() -> std::int32_t& { return level; };
    manager->processWantedLevel = [&] {
        require(level == 1, "_processWantedLevel ran before +8 took the cops' level.");
        ++processed;
    };
    manager->nativeCops = [&] {
        ++asked;
        return cops;
    };
    const auto shot = [&](std::int32_t state = 2) { manager->raise(RetailAiEvent(22, state, nullptr)); };
    shot();
    require(level == 0 && processed == 0 && asked == 1 && delivered == std::vector<std::int32_t>{2},
            "EvPlayer(22, 2) with no cop changed the wanted level, or missed the WantedLevelManager.");
    cops = {{4000, 2000, 50}}; // exactly 30 m
    for (const std::int32_t state : {0, 1, 4, 7, 9, 10, 11}) shot(state);
    require(level == 0 && asked == 1, "An EvPlayer other than 2 ran the cops' shot rule.");
    cops = {{4001, 2000, 50}, {1000, 2000, 3051}, {1000, -1001, 50}}; // 30.01 m in x, z and y
    shot();
    require(level == 0 && processed == 0, "A shot beyond 30 m of every cop raised the wanted level.");
    cops = {{4000, 2000, 50}};
    shot();
    require(level == 1 && processed == 1, "A shot 30 m from a cop did not raise the wanted level to 1 once.");
    shot();
    require(level == 1 && processed == 1, "A second shot at level 1 ran _processWantedLevel again.");
    level = 0;
    cops = {{1100, 2000, 50}, {900, 2100, 50}, {9000, 2000, 50}}; // two cops in range: one rise
    shot();
    require(level == 1 && processed == 2, "Two cops in range did not raise the wanted level once.");
    level = 3;
    shot();
    require(level == 3 && processed == 2, "A shot near a cop lowered or reprocessed wanted level 3.");
    manager->nativeCops = nullptr;
    shot(1); // no shot: the units are not read
    manager->wanted = nullptr;
    shot(); // no WantedLevelManager: nothing
    manager->wanted = [](const RetailAiEvent&) {};
    bool threw = false;
    try {
        shot();
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "EvPlayer(22, 2) without the session's native cops did not throw.");
    std::cout << "native cops: EvPlayer(22, 2) within 30 m raises the wanted level to 1 once.\n";
}

// OG-509: a CityRender car that is not the CityPlayback car runs its own Vehicle::Update dead timer (0x313c32..0x313c60:
// +896 repairLight present and isDead, +924 += elapsed, past 4999 ms Vehicle::explode 0x3130a1), with the effect nodes'
// words (setVisible / SetMaterialFlag / jumpTo / playEx 119), explode's effects (flag 2 off, the burned colour, the
// explosion animator on the scene root, drawExplosion, recordDestroyedVehicle) and its applyExplosionDamage (radius 700,
// damage 800) over the world's Vehicles, which wrecks a second car; that car's own timer explodes it about 5 s later and
// damages a third. The unnamed car (a SpawnPoint car: SpawnPoint::spawn releases the name) fades after its explosion
// animation (postExplosion's +901) and sets +4 0x800; the named one does not fade. A car that does not own its explosion
// (the CityPlayback car's Vehicle) keeps hasNode(repairLight) false and never explodes.
void worldCarChainExplosion(const CityActor& car, const CityActor& otherActor, FileSystemBase& files)
{
    const auto rigOwner = std::make_unique<Rig>(car, 0.f, std::array<float, 3>{0, -8000, 0});
    auto& rig = *rigOwner;
    RetailColladaAnimatorDatabase animators(files);
    cityBindExplosionAnimators(rig.terrain, &animators);
    // Broadside (yaw 90: the long axis along x), 400 cm apart (A-B) and 500 cm (B-C): A's blast reaches B, not C
    // (900 cm > 700); B's reaches C.
    const auto a = std::make_unique<OtherCar>(otherActor, rig.terrain, std::array<float, 3>{0, 0, 0}, 90.f, false);
    const auto b = std::make_unique<OtherCar>(otherActor, rig.terrain, std::array<float, 3>{0, 400, 0}, 90.f, false);
    const auto c = std::make_unique<OtherCar>(otherActor, rig.terrain, std::array<float, 3>{0, 900, 0}, 90.f, false);
    const auto d = std::make_unique<OtherCar>(otherActor, rig.terrain, std::array<float, 3>{0, 6000, 0}, 90.f, false);
    auto &va = a->vehicle(), &vb = b->vehicle(), &vc = c->vehicle(), &vd = d->vehicle();
    require(a->body.physics->ownsExplosion() && !rig.physics().ownsExplosion(),
            "CityVehicleBody::attach's car does not own its explosion, or the CityPlayback car does.");
    require(a->body.physics->effects().hasEffectNodes, "The car model has no dummy_p_smoke_00-node (repairGlass / Light).");
    a->body.physics->releaseName(); // a SpawnPoint car (SpawnPoint::spawn 0x306910)
    d->body.physics->setOwnsExplosion(false);
    a->body.physics->setHealth(0);
    b->body.physics->setHealth(100);
    d->body.physics->setHealth(0);
    va.setDeathTimer(4900);
    const auto cStart = vc.state().health;
    // OG-509 review: a car pose without its Vehicle (CityPlayback::scratchVehicleShapes): the scratch Vehicle at B's pose
    // gives the shapes of A's blast box (position -/+ 700 cm) that B's own Vehicle gives in the world; out of the box
    // none.
    {
        const auto box = [&](const std::array<float, 3>& at, float r) {
            return std::array<float, 4>{(at[0] - r) / 100, (at[1] - r) / 100, (r + at[0]) / 100, (r + at[1]) / 100};
        };
        const auto worldShapes = [&](const RetailVehicle& v, const std::array<float, 4>& q) {
            size_t n = 0;
            for (const auto& shape : rig.owner->explosionShapes(rig.terrain, q[0], q[1], q[2], q[3]))
                if (shape.vehicle == &v) ++n;
            return n;
        };
        for (const auto& q : {box(va.getPosition(), 700), box({0, 1350, 0}, 700), box({0, -350, 0}, 120),
                              box({220, 400, 0}, 60), box({-220, 470, 0}, 40)}) {
            const auto real = worldShapes(vb, q);
            const auto scratch = CityPlayback::scratchVehicleShapes(otherActor, rig.terrain, b->position, b->yaw,
                                                                    b->ground, vb.state().health, q[0], q[1], q[2], q[3]);
            require(scratch == real, "The scratch Vehicle at B's pose gives " + std::to_string(scratch) +
                                         " shapes for the box, B's own Vehicle " + std::to_string(real) + ".");
        }
        require(worldShapes(vb, box(va.getPosition(), 700)) > 0 && worldShapes(vb, box({0, -350, 0}, 120)) == 0,
                "The scratch shapes test boxes do not cover both a hit and a miss.");
    }

    std::vector<std::array<float, 3>> drawn;
    int evNpc = 0;
    rig.callees.drawExplosion = [&](const std::array<float, 3>& p, const std::array<float, 3>& size) {
        require(size == std::array<float, 3>{50, 50, 50}, "drawExplosion's size is not explode's {50, 50, 50}.");
        drawn.push_back(p);
    };
    const auto victimsOf = [&](RetailVehicle& source) {
        std::vector<RetailCityExplosionVictim> victims;
        rig.owner->appendExplosionWorldVictims(rig.terrain, &source, victims, {});
        return victims;
    };
    int preflights = 0;
    rig.callees.explosionPreflight = [&](RetailVehicle& source, const std::array<float, 3>& p, float radius) {
        require(radius == 700, "The preflight's radius is not explode's 700.");
        ++preflights;
        const auto victims = victimsOf(source);
        retailCityExplosionPreflight(victims, p, radius, rig.owner->explosionWorldQuery(rig.terrain, &source, victims));
    };
    rig.callees.applyExplosionDamage = [&](RetailVehicle& source, const std::array<float, 3>& p, float radius,
                                           int32_t damage) {
        require(radius == 700 && damage == 800, "applyExplosionDamage's arguments are not explode's (700, 800).");
        auto victims = victimsOf(source);
        RetailCityExplosionReceivers receivers;
        receivers.wantedLevelManager = [&](int32_t, int32_t) { ++evNpc; };
        receivers.stayBetween = [](std::string_view) {};
        retailCityApplyExplosionDamage(victims, receivers, p, radius, damage,
                                       rig.owner->explosionWorldQuery(rig.terrain, &source, victims));
    };

    // Before the explode: the dead branch's node words (0x313c60..0x313cd8).
    rig.frame(20, 0, 0);
    const auto& ea = a->body.physics->effects();
    require(!va.state().explosionFlag && ea.light.visible && ea.glass.visible && ea.light.lighting && ea.fireSounds > 0,
            "Vehicle::Update's dead branch did not show the fire / smoke nodes (setVisible, SetMaterialFlag(2, true), "
            "playEx 119).");
    int ms = 20;
    for (; ms < 400 && !va.state().explosionFlag; ms += 20) rig.frame(20, 0, 0);
    require(va.state().explosionFlag == 1 && va.state().exploding && va.state().deathTimer == 0,
            "The dead car's +924 timer did not explode it past 4999 ms (+421, +900, +924 = 0).");
    require(ms >= 100 && ms <= 120, "The car exploded " + std::to_string(ms) + " ms after +924 = 4900.");
    require(ea.sceneColor == 0xff231919u && ea.interiorColor == 0xff231919u && !ea.sceneLighting,
            "explode did not write flag 2 off and the burned colour (0xff231919) to the scene and the interior.");
    require(ea.explosionAnimation && ea.skinning && ea.interiorShown && !ea.backfaceCulling,
            "explode did not start the anim_car_explode animator (enableSkinning, toggleInterior, culling off).");
    require(drawn.size() == 1 && std::hypot(drawn[0][0] - va.getPosition()[0], drawn[0][1] - va.getPosition()[1]) < 1,
            "drawExplosion did not run once at the exploding car.");
    require(preflights >= 1 && rig.statistics.destroyedVehicles == 1,
            "explode's owner check or AchievementManager::recordDestroyedVehicle did not run.");
    require(vb.state().health <= 0 && vb.isDead(), "A's blast (400 cm) did not wreck B (health " +
                                                       std::to_string(vb.state().health) + ").");
    require(vc.state().health == cStart, "A's blast reached C beyond its 700 cm radius.");
    require(!vd.state().explosionFlag && !d->body.physics->effects().light.visible,
            "A car that does not own its explosion ran the dead branch.");
    (void)evNpc;

    // B's own timer: its explode about 5 s after A's blast (the first frame of its dead branch is the frame after).
    const int aExplodedMs = ms;
    for (; ms < aExplodedMs + 6000 && !vb.state().explosionFlag; ms += 20) rig.frame(20, 0, 0);
    require(vb.state().explosionFlag == 1, "The car A wrecked never exploded.");
    const int chain = ms - aExplodedMs;
    require(chain >= 4980 && chain <= 5040, "B exploded " + std::to_string(chain) + " ms after A (expected ~5000).");
    require(drawn.size() == 2 && rig.statistics.destroyedVehicles == 2, "B's explode did not draw / record.");
    require(vc.state().health < cStart, "B's blast (500 cm) did not damage C.");

    // A's explosion animation ends (postExplosion: +900 = 0, +901 = 1, hideWheels), then the 3000 ms fade of an unnamed
    // car (alpha 255 - 255 * t / 3000, material type 25) to +4 0x800. B is named: no fade.
    for (; ms < aExplodedMs + 20000 && !(a->body.physics->flags4() & 0x800u); ms += 20) rig.frame(20, 0, 0);
    require(va.state().explosionFinished && !va.state().exploding && ea.wheelsHidden,
            "The explosion timeline's end did not reach postExplosion (+901, +900 = 0, hideWheels).");
    require((a->body.physics->flags4() & 0x800u) && ea.sceneAlpha == 0 && ea.sceneMaterialType == 25,
            "The unnamed wreck did not fade to alpha 0 and set +4 0x800 (GS3DStuff::checkForDespawn's despawn).");
    const auto& eb = b->body.physics->effects();
    require(!eb.sceneAlpha && !(b->body.physics->flags4() & 0x800u), "The named wreck faded.");
    require(!vd.state().explosionFlag, "A car that does not own its explosion exploded.");
    std::cout << "world car chain explosion: A at +" << aExplodedMs - 20 << " ms after +924 = 4900, B " << chain
              << " ms later, C -" << cStart - vc.state().health << ", A faded to +4 0x800 at " << ms << " ms\n";
}

// OG-511: a world car's wreck as CityRender draws it. Heap fixture: one aPickup_00 Vehicle (it owns its explosion, its
// model has dummy_p_smoke_00-node) 8000 cm from the seated car, driven through its damage levels by setHealth, then its
// own dead timer and explode; the animator database of the retail data. Checks the pool node words Vehicle::Update and
// explode write (RetailVehicle::update, CityVehiclePhysics::Effects), the renderer's node timeline
// (cityVehiclePoolNodeTime) and material type (cityVehiclePoolNodeMode), the Vehicle scene the explode animator moves
// (explosionSceneNode, citySpawnCarScene) and the drawn SpawnPoint mesh it reaches (poseCitySpawnMesh: moved nodes,
// hidden wheels, the CVisibility flags), and the smoke dummy anchor (citySpawnSmokeFrame).
void worldCarWreckDraw(const CityActor& car, const CityActor& otherActor, FileSystemBase& files)
{
    const auto rigOwner = std::make_unique<Rig>(car, 0.f, std::array<float, 3>{0, -8000, 0});
    auto& rig = *rigOwner;
    RetailColladaAnimatorDatabase animators(files);
    cityBindExplosionAnimators(rig.terrain, &animators);
    const auto a = std::make_unique<OtherCar>(otherActor, rig.terrain, std::array<float, 3>{0, 0, 0}, 90.f, false);
    auto& body = *a->body.physics;
    auto& va = a->vehicle();
    body.releaseName(); // a SpawnPoint car
    const auto& e = body.effects();
    int drawn = 0;
    rig.callees.drawExplosion = [&](const std::array<float, 3>&, const std::array<float, 3>&) { ++drawn; };
    rig.callees.explosionPreflight = [](RetailVehicle&, const std::array<float, 3>&, float) {};
    rig.callees.applyExplosionDamage = [](RetailVehicle&, const std::array<float, 3>&, float, int32_t) {};
    const auto maxHealth = va.tuning().maxHealth;

    // A healthy car: the grab's words (both hidden, smoke flag 2 off / type 25, fire type 13) and timelineStart (jump to
    // the start, scale 0) each frame; the ranges are the pool scenes' (0..3333 smoke, 0..1000 fire).
    rig.frame(20, 0, 0);
    require(e.hasEffectNodes && !e.glass.visible && !e.light.visible && !e.glass.lighting && e.light.lighting &&
                e.glass.materialType == 25 && e.light.materialType == 13,
            "A healthy car's pool nodes do not carry Vehicle::grabSceneNode's words.");
    require(e.glass.jumps > 0 && e.glass.timelineMs == 0 && e.glass.timelineScale == 0 && e.light.timelineMs == 0 &&
                e.glass.timelineStartMs == 0 && e.glass.timelineEndMs == 3333 && e.light.timelineEndMs == 1000,
            "A healthy car's nodes are not at their timelines' start (scale 0) or the ranges are not the pool scenes'.");
    uint32_t jumps[2]{};
    float time[2]{};
    require(!cityVehiclePoolNodeTime(e.glass, jumps[0], time[0], 20) && !cityVehiclePoolNodeTime(e.light, jumps[1], time[1], 20),
            "An invisible pool node is animated or drawn.");
    require(!body.explosionSceneNode("root-node"), "A car with no explosion animation answers its scene nodes.");

    // Below 30 % health (0x313d0c..: ratio < 0.3 and > 0): the smoke alone, visible, flag 2 off, at its middle (1666).
    body.setHealth(maxHealth / 5);
    rig.frame(20, 0, 0);
    require(e.glass.visible && !e.glass.lighting && e.glass.timelineMs == 1666 && e.glass.timelineScale == 1 &&
                !e.light.visible,
            "A car below 30 % health does not show its smoke alone at the middle of its timeline.");
    auto smokeTime = cityVehiclePoolNodeTime(e.glass, jumps[0], time[0], 20);
    require(smokeTime && *smokeTime == 1686, "The smoke node's timeline is not its jump plus a frame at scale 1.");
    smokeTime = cityVehiclePoolNodeTime(e.glass, jumps[0], time[0], 20); // no new jump: it runs on
    require(smokeTime && *smokeTime == 1706, "The smoke node's timeline did not run on without a jump.");
    for (int i = 0; i < 200; ++i) smokeTime = cityVehiclePoolNodeTime(e.glass, jumps[0], time[0], 20);
    require(smokeTime && *smokeTime == 3333, "The one-shot smoke timeline is not held at its end.");
    rig.frame(20, 0, 0);
    smokeTime = cityVehiclePoolNodeTime(e.glass, jumps[0], time[0], 20);
    require(smokeTime && *smokeTime == 1686, "A new jumpTo did not restart the smoke node's timeline there.");

    // Healthy again: timelineStart only; setVisible is not called, so the smoke stays visible at 0 with scale 0 (its
    // BirthRate track is 0 there: no new particle).
    body.setHealth(maxHealth);
    rig.frame(20, 0, 0);
    smokeTime = cityVehiclePoolNodeTime(e.glass, jumps[0], time[0], 20);
    require(e.glass.visible && smokeTime && *smokeTime == 0 && e.glass.timelineScale == 0,
            "A repaired car's smoke is not held at its timeline start.");

    // Dead: the fire (flag 2 on, middle 500) and the smoke (middle 1666), both visible.
    body.setHealth(0);
    va.setDeathTimer(4900);
    rig.frame(20, 0, 0);
    require(e.light.visible && e.light.lighting && e.light.timelineMs == 500 && e.glass.visible &&
                e.glass.timelineMs == 1666 && !va.state().explosionFlag,
            "The dead branch did not show the fire (flag 2 on) and the smoke at their timelines' middle.");
    const auto fireTime = cityVehiclePoolNodeTime(e.light, jumps[1], time[1], 20);
    require(fireTime && *fireTime == 520, "The fire node's timeline is not its jump plus a frame.");
    require(cityVehiclePoolNodeMode(e.light.materialType) == CityMaterialMode::additive &&
                cityVehiclePoolNodeMode(e.glass.materialType) == CityMaterialMode::textureVertexAlpha,
            "The pool nodes' material types are not the grab's 13 (fire) and 25 (smoke).");
    bool rejected = false;
    try {
        (void)cityVehiclePoolNodeMode(0);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    require(rejected, "A pool node material type other than 13 / 25 was accepted.");

    // explode: SetMaterialFlag(scene, 2, false) recurses into both pool nodes; the dead branch then sets the fire's
    // flag again in the same frame (0x313c78). The +952 animator now runs on the scene.
    int ms = 20;
    for (; ms < 400 && !va.state().explosionFlag; ms += 20) rig.frame(20, 0, 0);
    require(va.state().explosionFlag && drawn == 1 && e.explosionAnimation && !e.sceneLighting && !e.glass.lighting &&
                e.light.lighting,
            "explode's SetMaterialFlag(scene, 2, false) did not reach the pool nodes, or the dead branch did not set the "
            "fire's flag again.");
    require(!body.explosionSceneNode("no_such-node"), "A node the scene does not have was answered.");

    // The animator's tracks on the Vehicle scene, and through citySpawnCarScene on the drawn mesh.
    const auto& model = otherActor.model;
    const auto index = [&](const std::string& name) {
        const auto found = std::find_if(model.nodes.begin(), model.nodes.end(),
                                        [&](const CityNode& node) { return node.name == name; });
        require(found != model.nodes.end(), "The pickup model has no " + name + ".");
        return static_cast<size_t>(found - model.nodes.begin());
    };
    const auto wheel = index("wheel_front_left-node"), root = index("root-node"), dummy = index("dummy_p_smoke_00-node");
    for (int i = 0; i < 30; ++i, ms += 20) rig.frame(20, 0, 0); // 600 ms into the animation
    const auto wheelWords = body.explosionSceneNode("wheel_front_left-node");
    const auto authoredWheel = retailSceneRelative(model.nodes[wheel]);
    require(wheelWords && std::hypot(wheelWords->relative[12] - authoredWheel[12], wheelWords->relative[13] - authoredWheel[13],
                                     wheelWords->relative[14] - authoredWheel[14]) > 10,
            "The explode animator did not move the wheel node of the Vehicle scene.");
    CitySpawnMesh mesh{};
    mesh.actor = std::make_shared<const CityActor>(otherActor);
    // One two-vertex range per model node at its authored model-space origin (and 10 cm above it).
    const auto rest = [&] {
        std::vector<std::array<float, 16>> m(model.nodes.size());
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            const auto local = retailSceneRelative(model.nodes[i]);
            m[i] = model.nodes[i].parent < 0 ? local : retailSceneMultiply(m[static_cast<size_t>(model.nodes[i].parent)], local);
        }
        return m;
    }();
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        for (const float up : {0.f, 10.f}) {
            CityVertex vertex{};
            vertex.position = {rest[i][12], rest[i][13], rest[i][14] + up};
            vertex.normal = {0, 0, 1};
            mesh.source.push_back(vertex);
        }
        mesh.nodeRanges.push_back({i, 2 * i, 2});
    }
    const std::array<float, 3> at{1000, 2000, 50}, rotation{0, 0, 30};
    std::vector<CityVertex> authored(mesh.source.size()), posed(mesh.source.size());
    poseCitySpawnMesh(mesh, at, rotation, 0, authored.data());
    const auto scene = citySpawnCarScene(mesh, body);
    require(scene && scene->relative.size() == model.nodes.size() && scene->relative[wheel] && !scene->wheelsHidden,
            "citySpawnCarScene did not take the running animator's scene.");
    poseCitySpawnMesh(mesh, at, rotation, 0, posed.data(), false, {}, &*scene);
    const auto distance = [](const CityVertex& l, const CityVertex& r) {
        return std::hypot(l.position[0] - r.position[0], l.position[1] - r.position[1], l.position[2] - r.position[2]);
    };
    require(distance(posed[2 * wheel], authored[2 * wheel]) > 10 && distance(posed[2 * dummy], authored[2 * dummy]) < 0.01f,
            "The explode animator did not move the drawn wheel, or moved the smoke dummy (no track).");
    // The authored scene over the mesh is the authored mesh; the root-node's track moves every node under it.
    CitySpawnCarScene still;
    still.relative.assign(model.nodes.size(), std::nullopt);
    still.visible.assign(model.nodes.size(), true);
    poseCitySpawnMesh(mesh, at, rotation, 0, posed.data(), false, {}, &still);
    float worst = 0;
    for (size_t i = 0; i < posed.size(); ++i) worst = std::max(worst, distance(posed[i], authored[i]));
    require(worst < 0.01f, "The authored Vehicle scene does not draw the authored mesh.");
    auto lifted = still;
    lifted.relative[root] = retailSceneRelative(model.nodes[root]);
    (*lifted.relative[root])[14] += 100;
    poseCitySpawnMesh(mesh, at, rotation, 0, posed.data(), false, {}, &lifted);
    const auto rise = [&](size_t node) { return posed[2 * node].position[2] - authored[2 * node].position[2]; };
    require(std::abs(rise(wheel) - 100 * otherActor.scale[2]) < 0.05f && std::abs(rise(root) - 100 * otherActor.scale[2]) < 0.05f &&
                std::abs(rise(dummy)) < 0.01f,
            "The root-node's relative did not move the nodes under it (and only those).");
    auto hidden = still;
    hidden.visible[index("wheel_front_left-node1")] = false;
    poseCitySpawnMesh(mesh, at, rotation, 0, posed.data(), false, {}, &hidden);
    const auto collapsed = [&](size_t node) { return posed[2 * node].position == posed[2 * node + 1].position; };
    require(collapsed(index("wheel_front_left-node1")) && collapsed(index("wheel_front_left-node1_PIVOT")) &&
                !collapsed(wheel) && !collapsed(index("wheel_back_left-node1_PIVOT")),
            "A CVisibility-hidden node (and only its subtree) is drawn.");
    const auto anchor = citySpawnSmokeFrame(mesh, at, rotation);
    require(anchor && std::hypot(anchor->origin[0] - authored[2 * dummy].position[0],
                                 anchor->origin[1] - authored[2 * dummy].position[1],
                                 anchor->origin[2] - authored[2 * dummy].position[2]) < 0.01f,
            "The pool nodes' anchor is not dummy_p_smoke_00-node on the posed car.");

    // postExplosion's hideWheels: the four wheel nodes' meshes drawn as nothing; then the finished branch's
    // timelineStart (no emission) and the fade's SetMaterialType(scene, 25) recursion (the fire node too).
    for (; ms < 4000 && !va.state().explosionFinished; ms += 20) rig.frame(20, 0, 0);
    require(va.state().explosionFinished && e.wheelsHidden, "postExplosion did not hide the wheels.");
    const auto wrecked = citySpawnCarScene(mesh, body);
    require(wrecked && wrecked->wheelsHidden, "citySpawnCarScene did not take hideWheels.");
    poseCitySpawnMesh(mesh, at, rotation, 0, posed.data(), false, {}, &*wrecked);
    for (const auto* name : {"wheel_front_left-node", "wheel_front_right-node", "wheel_back_left-node",
                             "wheel_back_right-node", "wheel_back_right-node1_PIVOT"})
        require(collapsed(index(name)), std::string("The hidden wheels draw ") + name + ".");
    require(!collapsed(root) && !collapsed(index("car_body-node")), "hideWheels hid a node that is not a wheel.");
    rig.frame(20, 0, 0);
    require(e.glass.timelineMs == 0 && e.glass.timelineScale == 0 && e.light.timelineMs == 0 && e.light.visible,
            "The finished wreck's nodes are not held at their timelines' start.");
    for (int i = 0; i < 20; ++i) rig.frame(20, 0, 0);
    require(e.sceneMaterialType == 25 && e.glass.materialType == 25 && e.light.materialType == 25 && e.sceneAlpha &&
                *e.sceneAlpha < 255,
            "The fade's SetMaterialType(scene, 25) did not reach the pool nodes.");
    std::cout << "world car wreck draw: smoke below 30 %, fire and smoke dead, the animator on the drawn mesh (wheel "
              << distance(posed[2 * wheel], authored[2 * wheel]) << " cm), wheels hidden, fade type 25\n";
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

    nativeCopsPlayerShot();
    turnAtRest(car);
    steeringCurve(car);
    accelerationAndTopSpeed(car);
    fullSpeedRam(car);
    fullSpeedRam(cityRetailVehicleActor(opening, "aPickup_00"));
    elevatedWall(car);
    waterSurface(car);
    deathWater(car);
    ramParkedCar(car, cityRetailVehicleActor(opening, "aPickup_00"));
    hiddenPlayerVehicle(car, cityRetailVehicleActor(opening, "aPickup_00"));
    listZeroEnablePlace(car, cityRetailVehicleActor(opening, "aPickup_00"));
    ramTrafficCar(car, cityRetailVehicleActor(opening, "aPickup_00"));
    blockedTrafficCar(car, cityRetailVehicleActor(opening, "aPickup_00"));
    trafficIntoParkedCar(car, cityRetailVehicleActor(opening, "aPickup_00"));
    ramCopCar(car, cityRetailVehicleActor(opening, "aPickup_00"));
    raceRivalDrives(car, cityRetailVehicleActor(opening, "aPimpCar_00"));
    chaseFoot(car, cityRetailVehicleActor(opening, "aCooper_00"), 0x200000u);
    chaseFoot(car, cityRetailVehicleActor(opening, "aCooper_00"), 0x100000u);
    chaseCar(car, cityRetailVehicleActor(opening, "aCooper_00"));
    sharedAiManager(car, cityRetailVehicleActor(opening, "aCooper_00"));
    trafficCar(car, cityRetailVehicleActor(opening, "aPickup_00"));
    spawnPointCars(car, cityRetailVehicleActor(opening, "aPickup_00"));
    copCarPursuit(car, cityRetailVehicleActor(opening, "aPickup_00"), files); // OG-531
    copCarPursuit(car, cityRetailVehicleActor(opening, "aPickup_00"), files, 1); // OG-537: the crew spawned
    copCarPursuit(car, cityRetailVehicleActor(opening, "aPickup_00"), files, 2); // OG-537: no crew slot
    copLightsDraw(files, city);                                               // OG-531
    worldCarChainExplosion(car, cityRetailVehicleActor(opening, "aPickup_00"), files);
    worldCarWreckDraw(car, cityRetailVehicleActor(opening, "aPickup_00"), files); // OG-511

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
