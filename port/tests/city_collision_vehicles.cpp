// city_collision_test (OG-448 split): vehicle lights, and the retail opening car's door sounds and camera (--vehicles).
#include "city_collision_fixture.h"
#include "retail_ai.h" // OG-442: RetailAiEvent
#include "retail_vehicle.h"
#include "Box2D.h" // OG-419: the static overlap
#include "retail_physics.h" // OG-419: Box2DUserInfo
#include "world_host_wanted.h" // OG-175: RetailWorldDriveWellVehicles
#include "retail_wanted_test_host.h" // OG-524

#include <limits>
#include <set>

namespace city_collision {
namespace {
// OG-459: used by this TU only (moved from city_collision_fixture.h).
std::array<float, 3> projectRows(const CityCameraMatrix& matrix, const std::array<float, 3>& point)
{
    std::array<float, 3> out{};
    for (size_t row : {0u, 1u, 3u})
        out[row == 3 ? 2 : row] = matrix[row][0] * point[0] + matrix[row][1] * point[1] +
                                  matrix[row][2] * point[2] + matrix[row][3];
    return out;
}
} // namespace

// OG-425 review: CityVehiclePose::updateLights (the brake / reverse light pairs Vehicle::UpdatePhysic selects) stays
// the default path's light owner; its checks move here from the removed scaffold drive test (driveAndReverse).
void verifyVehicleLights()
{
    CityVehiclePose vehicle{{0, 0, 0}, 0};
    vehicle.speed = 100;
    vehicle.updateLights(true);
    require(vehicle.lightEffects == std::array{true, false}, "Forward braking did not select the first pair of lights.");
    require(vehicle.lightTimeMs == 0, "Selecting a light pair did not restart its timeline.");
    vehicle.speed = 0;
    vehicle.updateLights(true, 20);
    require(vehicle.lightEffects == std::array{true, false},
            "Holding the brake at rest did not retain the selected light pair.");
    require(vehicle.lightTimeMs == 20, "A retained light pair did not advance its timeline.");
    vehicle.updateLights(false, 20);
    require(vehicle.lightEffects == std::array{false, false}, "Releasing the brake did not hide both pairs of lights.");
    require(vehicle.lightTimeMs == 0, "Brake release did not reset the light timeline.");
    vehicle.speed = -100;
    vehicle.updateLights(true);
    require(vehicle.lightEffects == std::array{false, true},
            "Reversing with the brake held did not select the second pair of lights.");
    vehicle.rearDeformation = 1.f;
    vehicle.speed = 100;
    vehicle.updateLights(true);
    require(vehicle.lightEffects == std::array{false, true}, "The rear deformation gate did not retain the previous pair.");
    vehicle.updateLights(false);
    vehicle.updateLights(true);
    require(vehicle.lightEffects == std::array{false, false},
            "A deformed rear activated a light pair after brake release.");
}

void verifyDoorSounds(const CityActor& retailCar)
{
    CityOpening world;
    world.checkpoint.emplace();
    world.vehicleActor = 0;
    world.followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world.cameras.push_back({initial, initial, 0, 0});
    // OG-425: the retail opening car (its Vehicle needs the Structs::Car record) with the fixture's door clip lengths.
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    for (auto& side : car.doorClips)
        side = {{"car_open_door", 500, {}}, {"car_close_door", 750, {}}, {"car_exit_car", 1000, {}}};
    world.actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world.actors.push_back(std::move(player));
    const auto terrain = cityVehicleFlatTerrain();
    CityPlayback playback;
    RetailRandom48 random48;
    playback.random48 = &random48;
    playback.player = CityPlayerPose{{100, 0, 0}, 0};
    playback.timeAfterCheckpointMs = 0;
    const auto check = [&](double delta, bool interact, bool expectOpening, bool expectClosed) {
        playback.elapsedMs += delta;
        const auto sounds = playback.drive(world, terrain, {}, delta, interact);
        require(sounds.opening == expectOpening && sounds.closed == expectClosed,
                "Unexpected vehicle door sound event.");
    };
    check(0, true, true, false);
    check(500, false, false, false);
    check(749, false, false, false);
    check(1, false, false, true);
    check(1, false, false, false);
    check(0, true, true, false);
    // OG-500: the exit's CControlManager lock (PlayerTest::stopDriving 0x3047c6) holds until the exit animation ends
    // (finishedStopDriving 0x301e9a unlock); CDrivingControlHandler::onEvent 0x32dab2 / COnFootControlHandler::onEvent
    // 0x32ed6a drop the car button under it, so a press during the exit neither re-enters nor plays a door.
    require(!playback.vehicle->occupied && playback.vehicle->doorAction && playback.controlsLocked() &&
                !playback.carButtonAccepted(),
            "The exit press did not start the exit under a CControlManager lock.");
    check(500, true, false, false);
    require(!playback.vehicle->occupied && playback.vehicle->doorAction && playback.vehicle->doorAction->exiting,
            "A car press during the exit animation's lock was not dropped.");
    check(499, false, false, false);
    check(1, false, false, true);
    require(!playback.vehicle->occupied && !playback.controlsLocked() && playback.carButtonAccepted(),
            "The exit animation's end did not unlock the car button.");
    check(1, false, false, false);
    check(0, true, true, false);
    check(1250, false, false, true);
    require(playback.vehicle->occupied, "Scripted exit fixture did not enter the vehicle.");
    auto& route = world.payphone.emplace();
    route.departure = {0, 1000, 0};
    route.departureRadius = 500;
    // OG-425: the car moves under its own Vehicle (the throttle); nothing else sets its speed.
    for (int i = 0; i < 10 && playback.vehicle->speed <= 0; ++i) playback.drive(world, terrain, {0, 1}, 16, false);
    const auto moving = playback.vehicle->speed;
    require(moving > 0, "The door fixture car did not move under the throttle.");
    route.destination.position = playback.vehicle->position;
    route.destination.radius = 200;
    PlaybackMission payphoneMission(playback, world);
    playback.advancePayphone(world, 0, payphoneMission.mission, payphoneMission);
    // OG-176: the payphone checkpoint is followed by StopObject(Player) (99, PlayerTest::Stop): the
    // player stays seated; there is no exit animation. OG-180: the stop itself is the caller's, through
    // the bound travel.stopObject (vulkan.cpp stopCityObject); advancePayphone keeps no copy of it.
    require(playback.payphoneReached && !playback.scriptedVehicleExit && playback.vehicle->occupied &&
            playback.vehicle->speed == moving && !playback.vehicle->doorAction,
            "Payphone checkpoint must be reached without an exit or a second StopObject copy.");
    check(0, false, false, false);
    require(playback.vehicle->occupied && !playback.vehicle->doorAction,
            "A stopped car must keep the player seated until the cinematic's MoveTo.");
    // OG-179: the exit is the cinematic's MoveTo(marker, Player): PlayerTest::teleportTo on the
    // native RetailPlayer (tests/retail_player.cpp), whose player callees reach these helpers.
    CityCinematicPlacement seat{500, "Player", {40, 300, 0}, {0, 0, 90}, true};
    seat.playerTeleport = false;
    bool threw = false;
    try {
        (void)cityTeleportTarget(seat);
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "A placement that is not a Player teleport (a vehicle target) is no teleportTo target.");
    seat.playerTeleport = true;
    seat.targetMaterial = 2; // the Transformation's authored GetMatID / GetTriID
    seat.targetTriangle = 3;
    auto navigated = terrain;
    // OG-425: the car's heightmap stays the fixture's; this terrain starts without one, on the +-2000 cm ground.
    navigated.heightmap.reset();
    navigated.ground = flatTerrain().ground;
    navigated.groundNavigation = {{2, 0}, {2, 3}};
    const auto target = cityTeleportTarget(seat);
    require(target.material == 2 && target.triangle == 3 && target.position == seat.position &&
            std::abs(target.rotation[2] - std::sin(0.785398163f)) < 1e-6f &&
            std::abs(target.rotation[3] - std::cos(0.785398163f)) < 1e-6f,
            "teleportTo target reads differ from the Transformation (euler rotation, authored ids).");
    require(cityTransformationTriangle(1, 693) == std::array<uint16_t, 2>{1, 693} &&
            cityTransformationTriangle(59999, 7) == std::array<uint16_t, 2>{59999, 7} &&
            cityTransformationTriangle(60000, 7) == std::array<uint16_t, 2>{0, 0} &&
            cityTransformationTriangle(0x10005, 0x10006) == std::array<uint16_t, 2>{5, 6},
            "Transformation::Load u16 stores and the > 59999 clear.");
    playback.setTeleportedPlayerRotation(target.rotation);
    playback.storeTeleportedPlayerFacing();
    // LevelObject::GetFront: minus the second column of the node matrix of quaternion::set(0, 0, 90 degrees).
    require(std::abs(playback.playerFacing[0] + 1) < 1e-6f && std::abs(playback.playerFacing[1]) < 1e-6f,
            "GetFront of a player rotated 90 degrees is (-1, 0, 0).");
    playback.setTeleportedPlayerPosition(target.position);
    // OG-313: without a retail heightmap there is no PhysicAttributes::s_heightmap to Init on.
    threw = false;
    try {
        playback.initTeleportedPlayerPhysics(navigated, target.material, target.triangle, target.position);
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()).find("PhysicAttributes::Init 0x3200f9") != std::string::npos;
    }
    require(threw && !playback.playerPhysicInfo(), "PhysicAttributes::Init without a heightmap must be unbound.");
    // The heightmap of the flat ground: buffer 2 holds its two triangles (ground 0 and 1), its vertices
    // relative to the node's absolute translation.
    const std::array<float, 3> translation{100, -50, 0};
    CityMesh heightmap;
    for (const auto& corner : std::vector<std::array<float, 3>>{{-2000, -2000, 0}, {2000, -2000, 0}, {2000, 2000, 0}, {-2000, 2000, 0}})
        heightmap.positions.push_back({corner[0] - translation[0], corner[1] - translation[1], corner[2] - translation[2]});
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
    navigated.bindHeightmap(heightmap, arrays, translation);
    playback.initTeleportedPlayerPhysics(navigated, target.material, target.triangle, target.position);
    require(std::abs(playback.player->yaw + 90) < 1e-3f && playback.player->position[0] == 40 &&
            playback.player->position[1] == 300 && playback.player->position[2] == 0 &&
            playback.player->groundTriangle == size_t{1} && !playback.player->walking,
            "teleportTo did not place the playback pose on the marker.");
    // RetailHeightController::init (PhysicAttributes::Init 0x3200f9): PhysicInfo[0] selects s_heightmap
    // triangle 2/3 with its translated vertices (ground 1, word for word), the normalized
    // (v2 - v1) x (v0 - v1) normal and the cached position; changed (+0x3c) is not written.
    const auto* info = playback.playerPhysicInfo();
    require(info && info->triangle.buffer == 2 && info->triangle.indexOffset == 3 && info->hasHeightmap &&
            std::memcmp(info->vertices.data(), navigated.ground[1].data(), sizeof info->vertices) == 0 &&
            info->normal == std::array<float, 3>{0, 0, 1} && info->cached == target.position && !info->changed,
            "PhysicAttributes::Init did not select the heightmap triangle of the target.");
    // Init writes no position: a pose above the ground keeps its height (the next GetHeight would
    // move it, not Init).
    playback.setTeleportedPlayerPosition({40, 300, 25});
    playback.initTeleportedPlayerPhysics(navigated, target.material, target.triangle, {40, 300, 25});
    require(playback.player->position == std::array<float, 3>{40, 300, 25} &&
            playback.player->groundTriangle == size_t{1} && playback.playerPhysicInfo()->cached[2] == 25,
            "PhysicAttributes::Init moved the pose.");
    threw = false;
    try {
        playback.initTeleportedPlayerPhysics(navigated, 9, 9, target.position);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw && playback.playerPhysicInfo()->triangle.indexOffset == 3,
            "PhysicAttributes::Init on a triangle the heightmap does not have must throw.");

    // OG-324: PlayerTest::Update 0x304ec9's floor (GetHeight 0x3053bc, then setPosition(x, y, floor))
    // puts the teleported standing player on the ground in the next frame. A sloped heightmap
    // (z = x / 10 + 3, the same plane under both triangles, node translation (100, -50, 0)) in buffer 0
    // whose triangles are edge neighbours (0/0 edge 2 is 0/3 edge 0), so GetHeight can follow a walked
    // pose. The expected floors, selected pairs and cached words are the ORIGINAL's: Init 0x3200f9 then
    // GetHeight 0x31ff49(position, 0, false) on this fixture under unicorn (OG-324 oracle over the OG-015
    // heightmap oracle): 7.0 (0/3), -57.0 (0/3), -57.0 (0/3), 53.0 (0/0).
    const auto slope = [](float x, float y) { return std::array<float, 3>{x, y, x * 0.1f + 3}; };
    auto sloped = navigated;
    const std::array<std::array<float, 3>, 4> corners{slope(-2000, -2000), slope(2000, -2000), slope(2000, 2000),
                                                       slope(-2000, 2000)};
    sloped.ground = {{corners[0], corners[1], corners[2]}, {corners[0], corners[2], corners[3]}};
    sloped.groundNavigation = {{0, 0}, {0, 3}};
    CityMesh slopedMesh;
    for (const auto& corner : corners)
        slopedMesh.positions.push_back({corner[0] - translation[0], corner[1] - translation[1], corner[2] - translation[2]});
    slopedMesh.buffers = {{"", {0, 1, 2, 0, 2, 3}}};
    CityNavigation slopedArrays;
    slopedArrays.buffers.resize(1);
    auto& slopedBuffer = slopedArrays.buffers[0];
    slopedBuffer.roadFlags.assign(2, 0);
    for (size_t lane = 0; lane < slopedBuffer.neighbors.size(); ++lane)
        slopedBuffer.neighbors[lane].assign(2, lane < 6 ? UINT16_MAX : 0);
    slopedBuffer.overlaps.resize(2);
    slopedBuffer.neighbors[2][0] = 3; // triangle 0/0 edge 2 (vertices 2-0) -> offset 3
    slopedBuffer.neighbors[5][0] = 0; //                                    -> buffer 0
    slopedBuffer.neighbors[0][1] = 0; // triangle 0/3 edge 0 (vertices 0-2) -> offset 0
    slopedBuffer.neighbors[3][1] = 0; //                                    -> buffer 0
    slopedArrays.cliffVertexKeys.assign(slopedMesh.positions.size() * 2, 0);
    sloped.bindHeightmap(slopedMesh, slopedArrays, translation);
    CityPlayback standing = playback;
    standing.vehicle->occupied = false; // teleportTo's stopDriving left the seat (CityPlayerCarHost)
    standing.playerPhysicAttributes.reset();
    // A pose no Init seeded (a vulkan-era placement) is not floored.
    standing.player = CityPlayerPose{{40, 300, 90}, 0};
    standing.updatePlayerFloor(sloped);
    require(standing.player->position[2] == 90 && !standing.playerPhysicInfo(),
            "The floor queried a PhysicInfo no Init seeded for the pose.");
    // The teleport: SetPosition at the marker (20 cm above the ground, 7 cm there), then Init.
    standing.setTeleportedPlayerPosition({40, 300, 27});
    standing.initTeleportedPlayerPhysics(sloped, 0, 3, {40, 300, 27});
    require(standing.player->position[2] == 27 && standing.player->physicInfoInit,
            "PhysicAttributes::Init moved the sloped pose.");
    // Seated (movementFlags 0x800, the playback's occupied car): Update takes the hidden-mesh branch.
    standing.vehicle->occupied = true;
    standing.updatePlayerFloor(sloped);
    require(standing.player->position[2] == 27, "The floor ran with the mesh hidden in the car.");
    standing.vehicle->occupied = false;
    // The next frame: x, y kept, Z = GetHeight(position, 0, false) = the ground under (40, 300).
    standing.updatePlayerFloor(sloped);
    const auto* floorInfo = standing.playerPhysicInfo();
    require(standing.player->position[0] == 40 && standing.player->position[1] == 300 &&
            standing.player->position[2] == 7.f && floorInfo->cached == standing.player->position &&
            floorInfo->triangle.indexOffset == 3 && standing.player->groundTriangle == size_t{1},
            "The standing player's floor is not the heightmap height under the teleport.");
    // A marker below the ground rises to it.
    standing.setTeleportedPlayerPosition({-600, 100, -90});
    standing.initTeleportedPlayerPhysics(sloped, 0, 3, {-600, 100, -90});
    standing.updatePlayerFloor(sloped);
    require(standing.player->position[2] == -57.f && standing.player->groundTriangle == size_t{1},
            "A teleport below the ground did not rise to the floor.");
    // Standing still keeps the floor; a walked pose (kept Init-seeded) crosses into the neighbour
    // triangle and the pose's ground index follows GetHeight's selection.
    const auto still = standing.player->position;
    standing.updatePlayerFloor(sloped);
    require(standing.player->position == still, "A standing player's floor moved.");
    standing.player->position = {500, -200, 0};
    standing.updatePlayerFloor(sloped);
    require(standing.player->position[2] == 53.f && standing.playerPhysicInfo()->cached == standing.player->position && standing.playerPhysicInfo()->triangle.indexOffset == 0 &&
            standing.player->groundTriangle == size_t{0},
            "GetHeight did not follow the walked pose into the neighbour triangle.");
    // The PhysicAttributes belongs to one heightmap: another terrain's floor is an error.
    threw = false;
    try {
        standing.updatePlayerFloor(navigated);
    } catch (const std::logic_error& error) {
        threw = std::string(error.what()).find("PlayerTest::Update 0x3053bc") != std::string::npos;
    }
    require(threw, "The floor on a terrain the player's PhysicAttributes is not bound to must throw.");

    // OG-340: the first PhysicAttributes on a heightmap context creates PhysicAttributes::s_world together
    // with the terrain, and Init's UpdateEdgesCollisions(0) next to a cliff puts the local cliff body in
    // that world (b2World::InRange, then CreateBody). The heightmap is one vertical triangle 0/0, its own
    // cliff face (buffer 0 is Material::cliff; every vertex keys it). When the PhysicAttributes ctor read
    // the world before the terrain accessor had created it (unspecified argument order; MSVC), the
    // controller held a NULL b2World and this Init crashed in b2World::InRange (cp20 / cp29 / cp31).
    const std::array<std::array<float, 3>, 3> face{{{100, 0, 0}, {0, 0, 0}, {100, 0, 100}}};
    auto cliffed = navigated;
    cliffed.ground = {face};
    cliffed.groundNavigation = {{0, 0}};
    CityMesh cliffMesh;
    for (const auto& corner : face)
        cliffMesh.positions.push_back({corner[0] - translation[0], corner[1] - translation[1], corner[2] - translation[2]});
    cliffMesh.buffers = {{"", {0, 1, 2}}};
    CityNavigation cliffArrays;
    cliffArrays.buffers.resize(1);
    auto& cliffBuffer = cliffArrays.buffers[0];
    cliffBuffer.roadFlags.assign(1, 0);
    for (size_t lane = 0; lane < cliffBuffer.neighbors.size(); ++lane)
        cliffBuffer.neighbors[lane].assign(1, lane < 6 ? UINT16_MAX : 0);
    cliffBuffer.overlaps.resize(1);
    cliffArrays.cliffVertexKeys = {0, 1, 1, 1, 2, 1};
    cliffArrays.cliffTriangles = {0, 0, 0};
    cliffed.bindHeightmap(cliffMesh, cliffArrays, translation);
    CityPlayback cliffPlayback = standing;
    cliffPlayback.playerPhysicAttributes.reset();
    cliffPlayback.setTeleportedPlayerPosition({50, 0, 0});
    cliffPlayback.initTeleportedPlayerPhysics(cliffed, 0, 0, {50, 0, 0});
    const auto* cliffController = cliffPlayback.playerPhysicAttributesController();
    require(cliffController && cliffController->bodies(0).size() == 1 && cliffController->bodies(0).front() &&
                cliffPlayback.player->groundTriangle == size_t{0},
            "PhysicAttributes::Init next to a cliff did not create its local cliff body in s_world.");
}

// OG-175: the production RetailTravelHooks::driveWellVehicle target (vulkan.cpp bindRetailScriptWorld): the CityPlayback
// car's RetailVehicle, by the opening vehicle actor's name, once CityPlayback::drive created it. A
// MissionConditionDriveWell (ctor 0x337151, evaluate 0x336e11) over its adapter reads the genuine Vehicle +511: a set
// bit 2 costs 20 points and evaluate stores +511 without it (0x3370b4..0x3370b6), the other bits kept.
void verifyScriptRetailVehicle(const CityActor& retailCar)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    for (auto& side : car.doorClips)
        side = {{"car_open_door", 500, {}}, {"car_close_door", 750, {}}, {"car_exit_car", 1000, {}}};
    world->actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world->actors.push_back(std::move(player));
    const std::string carName = world->actors[0].name;
    require(!carName.empty(), "The retail opening car has no name.");
    const auto terrain = cityVehicleFlatTerrain();
    auto playback = std::make_unique<CityPlayback>();
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    require(!cityScriptRetailVehicle(*playback, *world, carName), "A RetailVehicle before the car's first frame.");
    auto adapters = std::make_shared<RetailWorldDriveWellVehicles<RetailVehicle>>(
        [&](std::string_view name) { return cityScriptRetailVehicle(*playback, *world, name); });
    // OG-472: bindRetailScriptWorld's release observer on the car's vehicle world, bound before
    // the world exists (CityHeightmapContext::create passes it on).
    cityBindVehicleReleased(terrain, retailDriveWellReleaseObserver(std::weak_ptr(adapters)));
    // verifyDoorSounds' entry: open / close, open / close, then the seated entry (the door clip lengths above).
    for (const auto& [delta, interact] : std::vector<std::pair<double, bool>>{
             {0, true}, {500, false}, {749, false}, {1, false}, {1, false}, {0, true}, {999, false}, {1, false},
             {1, false}, {0, true}, {1250, false}}) {
        playback->elapsedMs += delta;
        playback->drive(*world, terrain, {}, delta, interact);
    }
    for (int i = 0; i < 10; ++i) playback->drive(*world, terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->occupied && playback->vehicle->physics,
            "The fixture car has no Vehicle after the entry.");
    RetailVehicle* vehicle = cityScriptRetailVehicle(*playback, *world, carName);
    require(vehicle == &playback->vehicle->physics->vehicle(),
            "cityScriptRetailVehicle is not the CityPlayback car's RetailVehicle.");
    require(!cityScriptRetailVehicle(*playback, *world, "Player") && !cityScriptRetailVehicle(*playback, *world, ""),
            "cityScriptRetailVehicle answered a name that is not the CityPlayback car.");

    RetailDriveWellVehicle* adapter = (*adapters)(carName);
    require(adapter && (*adapters)(carName) == adapter && !(*adapters)("Player"),
            "RetailWorldDriveWellVehicles: one adapter for the car, none for another name.");
    auto wanted = std::make_unique<RetailWantedState>();
    auto gauge = std::make_unique<TestSpyGauge>();
    std::vector<std::pair<int32_t, double>> log;
    RetailDriveWellSlot slot(*adapter, *wanted, *gauge, [&](int32_t kind, double value) { log.emplace_back(kind, value); });
    require(slot.fields().vehicleHealth == vehicle->tuning().health && slot.hud().shown &&
                slot.hud().driveWellBackground,
            "MissionConditionDriveWell ctor 0x337151 over the CityPlayback car's RetailVehicle.");
    const auto kept = static_cast<std::uint8_t>(vehicle->stopFlags() & ~2);
    vehicle->setStopFlags(static_cast<std::uint8_t>(kept | 2)); // Vehicle::collision 0x313820's type-5/8 store
    require(slot.evaluate(0), "evaluate failed after one pedestrian.");
    require(vehicle->stopFlags() == kept && slot.fields().remainingScore == 980.0f,
            "evaluate 0x336e11 did not take 20 points and store the RetailVehicle's +511 without bit 2.");
    require(slot.evaluate(0) && slot.fields().remainingScore == 980.0f, "A cleared +511 bit 2 was counted again.");

    // OG-472: the port destroys the car (playback.vehicle.reset(), as hummerRemovalReady, activatePostLcDrive and
    // activateNextMissionVehicle do) while the condition holds it. The original's Vehicle outlives the despawn, so the
    // condition goes on reading its last state: a pedestrian flag set just before the reset still costs 20 points
    // and evaluate stores +511 without it into that state, with no read of the freed RetailVehicle.
    vehicle->setStopFlags(static_cast<std::uint8_t>(kept | 2));
    const int32_t lastHealth = vehicle->tuning().health;
    require(adapters->released() == 0, "A live car's adapter was released.");
    playback->vehicle.reset(); // ~CityVehiclePhysics: the observer freezes the adapter, then ~RetailVehicle
    require(adapters->released() == 1, "~CityVehiclePhysics did not release the DriveWell car's adapter.");
    require(adapter->flags511() == (kept | 2) && adapter->health() == lastHealth,
            "The released adapter does not keep the Vehicle's last +511 and health.");
    require(slot.evaluate(0) && slot.fields().remainingScore == 960.0f && adapter->flags511() == kept,
            "evaluate 0x336e11 after the reset did not take 20 points and store +511 without bit 2.");
    require(slot.evaluate(0) && slot.fields().remainingScore == 960.0f, "The frozen +511 bit 2 was counted again.");
    require(!cityScriptRetailVehicle(*playback, *world, carName) && !(*adapters)(carName),
            "A destroyed car still answers the script name.");
    slot.destroy();
}

// OG-579: a level car left beside the car the player drives stays the Vehicle it is: found by name with its pose, stepped by
// the same world frame, hurt by its own Vehicle::applyDamage, never placed a second time, and untouched when the player's car
// changes. A CityPlayback car that is not the rewound script's survives the rewind.
void verifyLeftCar(const CityActor& retailCar)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    CityActor parked = car;
    parked.name = "Parked";
    parked.payphoneOnly = true;
    parked.position = {3000, 0, 0};
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    const std::string name = car.name;
    world->actors.push_back(std::move(car));
    world->actors.push_back(std::move(player));
    world->actors.push_back(std::move(parked));
    const auto terrain = cityVehicleFlatTerrain();
    auto playback = std::make_unique<CityPlayback>();
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->nextMissionVehicleActive = playback->postLcVehicleActive = true;
    playback->drive(*world, terrain, {}, 16, false);
    require(playback->vehicle.has_value(), "OG-579: the script's car was not placed.");
    playback->playerCarVehicle(*world, terrain); // OG-602: creates the Vehicle
    auto* const vehicle = &playback->vehicle->physics->vehicle();
    playback->drive(*world, terrain, {}, 16, false);
    const auto stood = playback->vehicle->position;
    const auto health = playback->vehicle->health;

    playback->leftCars.emplace(name, CityLeftCar{0, std::move(*playback->vehicle), false});
    playback->vehicle.reset();
    playback->drive(*world, terrain, {}, 16, false);
    require(!playback->vehicle, "OG-579: a second car was placed beside the left one.");

    world->vehicleActor = 2;
    require(playback->spawnVehicle(world->actors[2], terrain, world->actors[2].position, 0), "OG-579: no second car.");
    playback->playerCarVehicle(*world, terrain);
    playback->vehicle->occupied = true;
    const auto frame = [&](std::array<float, 2> input) {
        playback->pushLeftCars(*world, terrain);
        playback->drive(*world, terrain, input, 16, false);
        playback->readLeftCars(terrain, 16);
    };
    for (int i = 0; i < 60; ++i) frame({0, 1});
    const auto* left = playback->namedCar(*world, name);
    require(left && left == &playback->leftCars.at(name).pose && playback->namedCar(*world, "Parked") == &*playback->vehicle &&
                !playback->namedCar(*world, "nobody"),
            "OG-579: namedCar does not find both cars by name.");
    require(cityScriptRetailVehicle(*playback, *world, name) == vehicle &&
                playback->scriptObjectPosition(*world, name) == std::optional{left->position},
            "OG-579: the script's commands do not find the left car.");
    require(std::hypot(left->position[0] - stood[0], left->position[1] - stood[1]) < 10 && left->health == health &&
                std::hypot(playback->vehicle->position[0] - 3000, playback->vehicle->position[1]) > 100,
            "OG-579: driving the other car moved the left one, or did not drive.");
    vehicle->applyDamage(30);
    frame({});
    require(left->health == health - 30, "OG-579: the left car's own damage did not reach its pose.");

    auto mission = std::make_unique<PlaybackMission>(*playback, *world);
    playback->missionFailure = -1;
    playback->failureAcknowledged = true;
    require(playback->rewindFailedAttempt(*world, mission->mission, *mission, false, false) && playback->vehicle &&
                playback->namedCar(*world, "Parked") && !playback->vehicle->rewindKept,
            "OG-579: the rewind took a car that is not the script's.");
    playback->missionFailure = -1;
    playback->failureAcknowledged = true;
    require(playback->rewindFailedAttempt(*world, mission->mission, *mission, false) && !playback->vehicle,
            "OG-579: the rewind did not disable the script's car.");
}

// OG-472: without the release observer (a destruction path that skips RetailWorldDriveWellVehicles::release), the
// tracked RetailVehicle (owned by CityVehiclePhysics' std::shared_ptr) makes the next DriveWell read throw instead of
// reading freed memory.
void verifyUnreleasedDriveWellVehicle(const CityActor& retailCar)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {}; // no entry animation: the player is seated at the first frame
    world->actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world->actors.push_back(std::move(player));
    const std::string carName = world->actors[0].name;
    const auto terrain = cityVehicleFlatTerrain();
    auto playback = std::make_unique<CityPlayback>();
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, terrain, {}, 0, true);
    for (int i = 0; i < 3; ++i) playback->drive(*world, terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->physics, "The unreleased fixture car has no Vehicle.");
    auto adapters = std::make_unique<RetailWorldDriveWellVehicles<RetailVehicle>>(
        [&](std::string_view name) { return cityScriptRetailVehicle(*playback, *world, name); });
    RetailDriveWellVehicle* adapter = (*adapters)(carName);
    require(adapter && adapter->health() == playback->vehicle->physics->vehicle().tuning().health,
            "The unreleased fixture adapter does not read its RetailVehicle.");
    playback->vehicle.reset();
    bool threw = false;
    try {
        adapter->health();
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "A DriveWell read of a RetailVehicle destroyed without release did not throw.");
}

// OG-495: ScriptManager::setState State1's PlayerTest +0x13c relocation (0x33f2b0..0x33f48e) on the CityPlayback car
// the player drove, left and then died away from (PlayerTest::Respawn without the vehicle word keeps +0x13c): the
// type-11 SpawnPoint search over the scheduler's points (group table type, the `best && !(d < bestD)` order and
// SpawnPoint::hasCloseNeighbors), the driver / Mission state 4 and name / Release tests, and the placement
// (GetHeight, SetRotation, SetPosition, without Stop or PhysicAttributes::Init).
void verifyLastUsedCarRelocation(const CityActor& retailCar)
{
    // The search alone: group 1 is a parked-car group (type 11), group 2 a traffic group (3) and group 3 a group whose
    // table is type 3 although this point's own type is 11 (the table is the group's first point's).
    {
        auto assets = std::make_unique<CityAssets>();
        assets->spawnGroups.emplace(1, CitySpawnGroup{11, {7}});
        assets->spawnGroups.emplace(2, CitySpawnGroup{3, {7}});
        assets->spawnGroups.emplace(3, CitySpawnGroup{3, {7}});
        assets->districts.resize(1);
        const auto add = [&](uint8_t group, std::array<float, 3> position, int32_t type) {
            auto& point = assets->districts.front().spawnPoints.emplace_back();
            point.group = group;
            point.position = position;
            point.objectType = type;
        };
        add(2, {100, 0, 0}, 3);     // 0: nearest, traffic group
        add(3, {200, 0, 0}, 11);    // 1: type-11 point of a type-3 group table
        add(1, {3000, 0, 0}, 11);   // 2: equal distance with 3, first in the walk
        add(1, {-3000, 0, 0}, 11);  // 3
        add(1, {1500, 0, 0}, 11);   // 4: nearest parked point, with a neighbour
        add(1, {0, 2000, 900}, 11); // 5: farther in 3D (2000^2 + 900^2) than 4, nearer than 2
        CityNavigation navigation;
        navigation.buffers.resize(1);
        navigation.buffers.front().roadFlags = {0};
        const auto draw = [] { return 1u; };
        CitySpawnScheduler scheduler(*assets, navigation, draw);
        const std::array<float, 3> from{0, 0, 0};
        const std::vector<CitySpawnNeighbor> neighbour{{{1500, 999, 5000}, 5, 1}}; // planar 999 cm: Z is ignored
        require(cityNearestFreeParkedCarPoint(scheduler, from, {}) == std::optional<size_t>{4},
                "The parked-car search did not take the nearest type-11 group point (group table, not point type).");
        require(cityNearestFreeParkedCarPoint(scheduler, from, neighbour) == std::optional<size_t>{5},
                "SpawnPoint::hasCloseNeighbors (planar < 1000 cm) or the 3D distance did not decide the next point.");
        const std::vector<CitySpawnNeighbor> ignored{{{1500, 0, 0}, 6, 1}, {{1500, 0, 0}, 5, 0}, {{0, 2000, 0}, 5, 2}};
        require(cityNearestFreeParkedCarPoint(scheduler, from, ignored) == std::optional<size_t>{4},
                "hasCloseNeighbors counted a checkpoint (s_type 6) or an object without +4 bit 0.");
        const std::vector<CitySpawnNeighbor> two{{{1500, 0, 0}, 5, 1}, {{0, 2000, 0}, 5, 1}};
        require(cityNearestFreeParkedCarPoint(scheduler, from, two) == std::optional<size_t>{2},
                "Of two free points at the same distance the walk did not keep the first (!(d < bestD) skips).");
        const std::vector<CitySpawnNeighbor> all{{{1500, 0, 0}, 5, 1}, {{0, 2000, 0}, 5, 1}, {{3000, 0, 0}, 3, 1},
                                                 {{-3000, 0, 0}, 3, 1}};
        require(!cityNearestFreeParkedCarPoint(scheduler, from, all), "A parked-car search with no free point found one.");
    }

    // Drive the opening car, stop, get out and walk away: +0x13c names it, unoccupied.
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {};
    world->actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world->actors.push_back(std::move(player));
    const auto terrain = cityVehicleFlatTerrain();
    auto playback = std::make_unique<CityPlayback>();
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, terrain, {}, 0, true);
    for (int i = 0; i < 20; ++i) playback->drive(*world, terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->occupied && playback->vehicle->physics,
            "The relocation fixture car has no Vehicle after the drive.");
    playback->vehicle->speed = 0;
    playback->drive(*world, terrain, {}, 0, true);
    require(!playback->vehicle->occupied, "The relocation fixture did not leave its car.");
    for (int i = 0; i < 5; ++i) playback->drive(*world, terrain, {}, 16, false);
    auto& vehicle = *playback->vehicle;
    const auto parked = vehicle.position;
    const auto parkedYaw = vehicle.yaw;
    playback->player->position = {parked[0] + 400, parked[1], parked[2]}; // the player walked off and died here

    auto assets = std::make_unique<CityAssets>();
    assets->spawnGroups.emplace(1, CitySpawnGroup{11, {7}});
    assets->districts.resize(1);
    const auto addPoint = [&](std::array<float, 3> position, float yaw) {
        auto& point = assets->districts.front().spawnPoints.emplace_back();
        point.group = 1;
        point.position = position;
        point.rotation = {0, 0, yaw};
        point.objectType = 11;
    };
    addPoint({parked[0] + 4000, parked[1] + 2000, 500}, 90); // nearest to the player
    addPoint({parked[0] - 9000, parked[1], 0}, 0);
    addPoint({parked[0] + 300, parked[1], 0}, 0); // nearest of all, beside the car and the player: not free
    CityNavigation navigation;
    navigation.buffers.resize(1);
    navigation.buffers.front().roadFlags = {0};
    const auto draw = [] { return 1u; };
    CitySpawnScheduler scheduler(*assets, navigation, draw);
    const auto from = playback->player->position;
    const std::vector<CitySpawnNeighbor> objects{{from, 5, 1}, {vehicle.position, 3, 1}};
    const auto unchanged = [&](const char* message) {
        require(vehicle.position == parked && vehicle.yaw == parkedYaw, message);
    };

    // A driver (the player seated again) in Mission state 4 ends it; in any other state the relocation goes on.
    vehicle.occupied = true;
    require(cityRelocateLastUsedCar(vehicle, true, true, 4, scheduler, from, objects) ==
                CityLastUsedCarRelocation::driverInMission,
            "A driven car in Mission state 4 was not left alone (0x33f43e..0x33f44e).");
    unchanged("A driven car in Mission state 4 moved.");
    vehicle.occupied = false;
    // A named car without Release's +4 0x400 stays.
    require(cityRelocateLastUsedCar(vehicle, true, false, 3, scheduler, from, objects) ==
                CityLastUsedCarRelocation::notReleased,
            "A named car without +4 & 0x400 was relocated (0x33f434..0x33f43c).");
    unchanged("A named car without +4 & 0x400 moved.");
    // No free point: the original's NULL best dereference, reported to the caller.
    const std::vector<CitySpawnNeighbor> crowded{{{parked[0] + 4000, parked[1] + 2000, 0}, 5, 1},
                                                 {{parked[0] - 9000, parked[1], 0}, 5, 1},
                                                 {{parked[0] + 300, parked[1], 0}, 5, 1}};
    require(cityRelocateLastUsedCar(vehicle, false, false, 3, scheduler, from, crowded) ==
                CityLastUsedCarRelocation::noFreePoint,
            "A relocation with no free type-11 SpawnPoint did not report it.");
    unchanged("A relocation with no free point moved the car.");
    // No Vehicle yet (the car before its first drive frame): no PhysicAttributes for GetHeight.
    {
        CityVehiclePose fresh{};
        fresh.position = {1, 2, 3};
        require(cityRelocateLastUsedCar(fresh, false, false, 3, scheduler, from, objects) ==
                    CityLastUsedCarRelocation::noVehicle && fresh.position == std::array<float, 3>{1, 2, 3},
                "A car without its Vehicle was placed.");
    }

    // Released (named, +4 0x400) and unnamed (a SpawnPoint car): both go to the nearest free point.
    for (const bool named : {true, false}) {
        auto& physics = *vehicle.physics;
        const auto height = physics.height({parked[0] + 4000, parked[1] + 2000, 500});
        require(cityRelocateLastUsedCar(vehicle, named, named, 3, scheduler, from, objects) ==
                    CityLastUsedCarRelocation::relocated,
                "A released or unnamed last-used car was not relocated.");
        const std::array<float, 3> expected{parked[0] + 4000, parked[1] + 2000, height};
        const auto near = [&](const std::array<float, 3>& p) {
            return std::abs(p[0] - expected[0]) < 0.01f && std::abs(p[1] - expected[1]) < 0.01f &&
                   std::abs(p[2] - expected[2]) < 0.01f;
        };
        require(near(vehicle.position) && vehicle.position == physics.frame().position,
                "The relocation did not place the car at the point with PhysicAttributes::GetHeight's Z.");
        require(std::abs(vehicle.yaw + 90.f) < 0.01f && vehicle.physicsSync &&
                    vehicle.physicsSync->position == vehicle.position && vehicle.physicsSync->yaw == vehicle.yaw,
                "The relocation did not take the point's rotation or left a physics sync that reads as a teleport.");
        // The next frame steps the placed Vehicle (no teleport, no Stop): it stays at the point.
        playback->drive(*world, terrain, {}, 16, false);
        require(std::abs(vehicle.position[0] - expected[0]) < 1.f && std::abs(vehicle.position[1] - expected[1]) < 1.f,
                "The frame after the relocation did not keep the placed car.");
        // Back to the parking place for the next case.
        vehicle.physics->place(parked, parkedYaw);
        vehicle.position = parked;
        vehicle.yaw = parkedYaw;
        vehicle.physicsSync->position = parked;
        vehicle.physicsSync->yaw = parkedYaw;
    }
}

void verifyVehicleCameraAfterOpening(const CityActor& retailCar)
{
    CityOpening world;
    world.durationMs = 1000;
    world.followCameraMs = 0;
    world.checkpoint.emplace();
    world.vehicleActor = 0;
    const CityCamera shot{{0, 450, 150}, {0, 0, 0}, 2000, 60, 1};
    world.cameras.push_back({shot, shot, 0, 0});
    // OG-425: the retail opening car (its Vehicle needs the Structs::Car record) with the fixture's chase camera.
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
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
    require(camera.manager.mode == 0, "The opening CamDefault did not reach the follow camera.");
    cityCameraUpdate(camera, scene, 16);
    playback.drive(world, terrain, {}, 0, true);
    require(playback.vehicle && playback.vehicle->occupied, "Gameplay camera fixture did not enter its vehicle.");
    // CControlManager::enterCar (PlayerTest +372 entered): enterMode(2, vehicle, 0.1, 0).
    cityCameraEnterMode(camera, scene, 2, CityCameraWorld::vehicle, 0.1f, 0);
    cityCameraUpdate(camera, scene, 50);
    const auto entryEye = camera.manager.node.position;
    for (int i = 0; i < 10; ++i) {
        playback.advance(world, 50, false);
        playback.drive(world, terrain, {0, 1}, 50, false);
        cityCameraUpdate(camera, scene, 50);
    }
    require(camera.manager.positionTransition.progress >= 1.f && camera.vehicleCameraEnters == 1,
            "Vehicle entry camera transition stays active after the opening timeline ends.");
    require(camera.manager.node.position != entryEye, "Vehicle camera eye remains at the entry position after driving.");
    const auto matrix = cityCameraMatrix(camera.manager.node, 1.5f);
    const auto& position = playback.vehicle->position;
    const auto projected = projectRows(matrix, {position[0], position[1], position[2]});
    require(std::abs(projected[0]) < 0.01f && std::abs(projected[1]) < 0.01f && projected[2] > 0,
            "Gameplay camera projection does not track the occupied vehicle position.");
    playback.vehicle->speed = 0;
    playback.drive(world, terrain, {}, 0, true);
    require(!playback.vehicle->occupied, "Gameplay camera fixture did not leave its vehicle.");
    // PlayerTest case 6 goToSide (0.3 s), then CControlManager::exitCar enterMode(0, player, 0.3, 0).
    cityCameraGoToSide(camera, scene, true);
    cityCameraEnterMode(camera, scene, 0, CityCameraWorld::player, 0.3f, 0);
    require(camera.manager.positionTransition.duration == 0.3f, "Exit did not start the original 0.3 s handoff.");
    for (int i = 0; i < 7; ++i) cityCameraUpdate(camera, scene, 50);
    require(camera.manager.positionTransition.progress >= 1.f && camera.manager.mode == 0,
            "Vehicle exit camera transition stays active.");
}

// OG-442 / OG-487: a SpawnPoint pedestrian's body (Character::initPhysic at its spawn, cleanPhysic at its despawn), its
// NPC::Update (the velocity reset, the read back, the walk's root velocity) and the NPC branch of ContactListener::Add's
// car hit (NPC::SetTarget, Character::hitByCar over NPC::applyDamage / notifyAttacked / setHitByCar, PlayerTest::
// onObjectKilled's draws), over the seated retail car's RetailVehicle. OG-489: the car hit to its end (the clip, down,
// isUnderCar, the 164 get-up; NPC::die's drops, the dead release, the fade and despawn). Fixtures on the heap.
void verifyPedestrianBodies(const CityActor& retailCar)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {}; // no entry animation: the player is seated at the first frame
    world->actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world->actors.push_back(std::move(player));
    auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain());
    auto playback = std::make_unique<CityPlayback>();
    CityItemDropRecorder drops; // OG-490: NPC::die's Item::drop and the puddle
    playback->itemDrops = &drops;
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, *terrain, {}, 0, true);
    for (int i = 0; i < 3; ++i) playback->drive(*world, *terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->physics && playback->vehicle->occupied,
            "The pedestrian fixture car has no Vehicle.");
    RetailVehicle& vehicle = playback->vehicle->physics->vehicle();

    // metatypes.gmap's PedMan (107: +4 0x244, NPC +428 0, maximum health 100, cash 26) and FatCop (48: NPC +428 3).
    auto pedMan = std::make_unique<CityActor>();
    pedMan->name = "PedMan";
    pedMan->scale = {1, 1, 1};
    pedMan->npcRecord = CityNpcRecord{0x244, {0, 1, 26, 1, 0, 0, 100, 1500, 500, 4000000, 0}};
    auto fatCop = std::make_unique<CityActor>();
    fatCop->name = "FatCop";
    fatCop->npcRecord = CityNpcRecord{0x244, {3, 1, 64, 0, 3, 0, 100, 1500, 500, 9000000, 1}};
    // OG-489: the clips their NPC code selects (CityActor::combatClips of a spawn actor: cityPedestrianClipNames).
    for (auto* actor : {pedMan.get(), fatCop.get()}) {
        for (const auto& [id, name] : cityPedestrianClipNames) actor->combatClips.emplace(id, meleeTestClip(id, name));
        actor->scale = {1, 1, 1};
    }
    {
        // OG-696: the car hit's fall travels: 120 cm along the front in its 600 ms.
        auto& fall = pedMan->combatClips.at(19);
        CityAnimationChannel root{};
        root.transform = CityAnimationTransform::translation;
        root.target = "Bip01-node";
        root.clipStartMs = fall.source->startMs;
        root.keys = CityAnimationKeys{{fall.source->startMs, {0, 0, 0, 0}}, {fall.source->endMs, {0, -120, 0, 0}}};
        fall.channels.push_back(root);
    }
    // OG-489: the retail Weapon metatypes MeleeNpc reads (NPC::die's equipWeapon): Fists (50, +4 0x3) and the Beretta
    // (8, +4 0xb: Weapon::dropsOnNPCDeath), metatypes.gmap.
    {
        auto& route = world->payphone.emplace();
        route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
        route.weaponMetatypes[50].object.objectFields[0] = 0x3;
        route.weaponMetatypes[8] = CityWeaponMetatype{"Beretta", 1, 12, 35, 40, 1, "beretta_flash.bdae", false, false,
                                                      2000, 3, 1, "gun_beretta.bdae"};
        route.weaponMetatypes[8].object.objectFields[0] = 0xb;
    }
    {
        bool threw = false;
        try {
            CityPedestrianNpc::spawned(world->actors[1], 107);
        } catch (const std::logic_error&) {
            threw = true;
        }
        require(threw, "A pedestrian without its metatype's NPC record must throw.");
    }
    const auto spawnedMan = CityPedestrianNpc::spawned(*pedMan, 107);
    require(spawnedMan.melee.flags4 == 0x2c7u && spawnedMan.health == 100 && spawnedMan.melee.flags356 == 0 &&
                spawnedMan.melee.vehicleTarget == nullptr && !spawnedMan.physic && spawnedMan.cleanTimer == -5000 &&
                spawnedMan.melee.clock.animation == -1 && !spawnedMan.fadeAlpha,
            "OnSpawn / NPC::init / NPC::clean: +4 | 0x83 & ~0x10, health = the record's maximum, +356 and +260 clear, "
            "+420 -5000.");

    // The renderer's SpawnPoint slots (CityRender::spawnPoses): a pose and the NPC words.
    struct Slot {
        CityPlayerPose pose;
        CityPedestrianNpc npc;
    };
    auto slots = std::make_unique<std::array<std::optional<Slot>, 4>>();
    playback->pedestrian = [&](size_t slot) -> CityPlayback::PedestrianSlot {
        auto& s = slots->at(slot);
        if (!s) return {};
        return {&s->pose, &s->npc};
    };
    int ranOver = 0;
    playback->recordRanOverPed = [&] { ++ranOver; };
    std::vector<std::pair<int32_t, bool>> deaths; // AchievementManager::recordDeath (NPC +428, isCop)
    playback->recordNpcDeath = [&](int32_t category, bool cop) { deaths.emplace_back(category, cop); };
    std::vector<std::pair<int32_t, int32_t>> evNpc; // (value, NPC +428 of the subject)
    playback->aiManager()->wanted = [&](const RetailAiEvent& event) {
        if (event.eventId() != 16) return;
        const auto category = playback->pedestrianNpcCategory(event.subject());
        require(category.has_value(), "EvNPC from a subject that is no pedestrian of the playback.");
        evNpc.emplace_back(event.value(), *category);
    };
    std::vector<int32_t> playerEvents;
    playback->playerEvent = [&](int32_t state) { playerEvents.push_back(state); };
    const auto spawn = [&](size_t slot, const CityActor& actor, uint8_t metatype, std::array<float, 3> at) {
        auto& s = slots->at(slot).emplace(Slot{CityPlayerPose{at, 0}, CityPedestrianNpc::spawned(actor, metatype)});
        s.pose.groundTriangle = terrain->groundContact(at)->triangle;
        playback->spawnPedestrianBody(*world, *terrain, slot);
        return &s;
    };
    // vulkan.cpp's despawn of a slot (GameObjectManager::despawn: cleanPhysic, the slot freed).
    const auto despawn = [&](size_t slot) {
        playback->releasePedestrianBody(slot);
        slots->at(slot).reset();
    };
    const auto throws = [](const std::function<void()>& call, const char* needle) {
        try {
            call();
        } catch (const std::logic_error& error) {
            return std::string(error.what()).find(needle) != std::string::npos;
        }
        return false;
    };

    // Character::initPhysic at the spawn: an NPC circle (category 4, its own group, SetMassFromShapes) at the pose.
    auto* man = spawn(0, *pedMan, 107, {1000, 500, 0});
    require(man->npc.physic && playback->pedestrianBodyCount() == 1 && playback->pedestrianBodySpawns == 1 &&
                playback->characterBodyCount() == 1,
            "The pedestrian's spawn made no body (or not beside PlayerTest's).");
    require(throws([&] { playback->spawnPedestrianBody(*world, *terrain, 0); }, "spawned again"),
            "A second initPhysic for one slot must throw.");
    auto* body = playback->pedestrianBodyUpdate(0);
    require(body && !body->player() && body->categoryBits() == 4 && body->groupIndex() >= 1 &&
                std::abs(body->mass() - 0.785398f) < 1e-5f && body->owner().levelCategory == 5,
            "The pedestrian's body is not Character::initPhysic's NPC circle.");
    require(std::abs(body->positionCm()[0] - 1000) < 1e-3f && std::abs(body->positionCm()[1] - 500) < 1e-3f,
            "The pedestrian's body is not at its spawn point.");

    // OG-487: NPC::Update's reset of a live NPC's body (0x2ffef4..0x2ffefc): the angular velocity (+0x48) and the
    // linear velocity; a dead NPC's are kept.
    body->setAngularVelocity(2.5f);
    body->setLinearVelocity(1, -1);
    require(body->angularVelocity() == 2.5f, "b2Body +0x48 store.");
    body->zeroNpcVelocity();
    require(body->angularVelocity() == 0 && body->linearVelocity() == std::array<float, 2>{0, 0},
            "zeroNpcVelocity did not clear the angular and linear velocities.");
    body->setAngularVelocity(-1.5f);
    body->setLinearVelocity(0.5f, 0);
    playback->pedestrianBodyUpdate(0);
    require(body->angularVelocity() == 0 && body->linearVelocity() == std::array<float, 2>{0, 0},
            "A live pedestrian's NPC::Update kept its body's angular or linear velocity.");
    man->npc.health = 0;
    body->setAngularVelocity(-1.5f);
    playback->pedestrianBodyUpdate(0);
    require(body->angularVelocity() == -1.5f, "A dead pedestrian's NPC::Update reset its body's velocities.");
    body->setAngularVelocity(0);
    man->npc.health = 100;
    // An untouched live pedestrian: NPC::Update reaches its AI part (the stand-in walk), no clip of its own.
    {
        const auto update = playback->updatePedestrian(*world, *terrain, 0, 16);
        require(update.body == body && update.walk && !update.despawn && !cityPedestrianClip(man->npc).first,
                "An untouched pedestrian's NPC::Update did not hand its AI part to the walk.");
    }

    // The walk sets the body's root velocity (the step per second, m/s) and leaves the pose; the world frame moves the
    // body and the next NPC::Update reads it back.
    {
        CityPedestrianWalk walk;
        walk.destination = 1; // the other triangle's centre (-50000, 50000)
        const auto noDraw = []() -> uint32_t { throw std::logic_error("no lrand48 with a destination"); };
        walk.advance(*terrain, man->pose, 100, 250, noDraw, nullptr, body);
        const auto v = body->linearVelocity();
        const float dx = -50000.f - 1000.f, dy = 50000.f - 500.f, d = std::hypot(dx, dy);
        require(man->pose.position == std::array<float, 3>{1000, 500, 0} && man->pose.walking &&
                    std::abs(v[0] - dx / d) < 1e-5f && std::abs(v[1] - dy / d) < 1e-5f,
                "The walk moved the pose instead of setting the body's 1 m/s root velocity.");
        require(playback->stepCharacterWorld(*world, *terrain, 250, playback->characterWorldFrames(*terrain)),
                "No world frame for the pedestrian's body.");
        playback->pedestrianBodyUpdate(0);
        const auto moved = std::hypot(man->pose.position[0] - 1000, man->pose.position[1] - 500);
        require(std::abs(moved - 25) < 0.05f && body->linearVelocity() == std::array<float, 2>{0, 0},
                "NPC::UpdateSceneNode did not read the integrated body (15 steps of 1 m/s) and reset its velocity.");
    }

    // ContactListener::Add's NPC branch: SetTarget(car) (no cop: no draw), then Character::hitByCar under 50 km/h:
    // NPC::applyDamage(29) with notifyAttacked (SetTarget, EvNPC 9), the clip, setHitByCar(true) (+356 0x400,
    // recordRanOverPed). Alive: no die, no onObjectKilled.
    auto* host = body->host();
    require(host && host->npcCategory428() == 0 && !host->npcHasPathToFollow() && host->npcFlags356() == 0 &&
                host->health() == 100 && !host->dead() && !host->dying(),
            "The pedestrian's ContactListener reads (NPC +428, path, +356, health).");
    const auto seed = random48->state();
    host->setTarget(vehicle);
    host->hitByCar(1, 30, vehicle);
    require(man->npc.melee.vehicleTarget == &vehicle && man->npc.health == 71 && man->npc.melee.clock.animation == 19 &&
                man->npc.melee.flags356 == 0x400u && ranOver == 1 &&
                evNpc == std::vector<std::pair<int32_t, int32_t>>{{9, 0}} && random48->state() == seed &&
                playback->pedestrianCarHits == 1 && playback->characterCarHits == 1 && playback->meleeSounds.empty() &&
                playback->pedestrianDeaths == 0 && deaths.empty(),
            "The car hit on a pedestrian: damage 29, clip 19, +356 0x400, recordRanOverPed, EvNPC 9, no draw.");
    // Persist / Add's retarget against an ownerless body: Character::setDestination stores.
    host->setDestination({10, 20, 0}, 100);
    require(man->npc.destination == std::array<float, 3>{10, 20, 0} && man->npc.destinationLimitSquared == 10000 &&
                host->destination() == std::array<float, 3>{10, 20, 0},
            "Character::setDestination did not store the point and the squared limit.");

    // OG-489: the non-lethal car hit to the end. NPC::Update 0x2ffe0d over 16 ms frames: the 19 clip (600 ms here) runs
    // with no AI part (+356 0x400, 0x300206); at its last frame Character::switchAnim's 17..21 case removes the live
    // Character's collisions and sets -1 (Character::isDown); down, not under its car (+196 cleared each frame),
    // +448 counts to past 2999 ms, then the 164 get-up (700 ms); its end is switchCombatAnimation's: the context-1 idle
    // (36), resetCollisions, setHitByCar(false) (EvNPC 21, +356 0x400 cleared). Then the walk again.
    {
        int frames = 0;
        const auto step = [&] {
            ++frames;
            return playback->updatePedestrian(*world, *terrain, 0, 16);
        };
        auto update = step();
        require(!update.walk && cityPedestrianClip(man->npc).first == &pedMan->combatClips.at(19),
                "During the car-hit clip the pedestrian walked or showed another clip.");
        {
            // OG-696: Character::updateAnimation 0x2f3489: hitByCar's +149 makes the fall's travel the body's velocity
            // (120 cm in 600 ms: 2 m/s along the front), so the body and the drawn root stay together.
            const auto front = host->front();
            const auto v = body->linearVelocity();
            require(std::abs(v[0] - 2 * front[0]) < 0.05f && std::abs(v[1] - 2 * front[1]) < 0.05f,
                    "A car hit's clip did not move the pedestrian's body by its root motion.");
        }
        while (man->npc.melee.clock.animation == 19 && frames < 100) update = step();
        require(frames == 38 && man->npc.melee.clock.animation == -1 && man->npc.melee.lastAnimation == 19 &&
                    body->collisionsRemoved() && !update.walk,
                "The 19 clip did not end in Character::isDown (-1) with the collisions removed after 600 ms.");
        require(cityPedestrianClip(man->npc).first == &pedMan->combatClips.at(19),
                "The down pedestrian does not show its held car-hit clip.");
        const int down = frames;
        while (man->npc.melee.clock.animation == -1 && frames < 400) {
            update = step();
            require(!update.walk, "A down pedestrian walked.");
        }
        // 0x30072c: past 2999 ms (188 frames of 16 ms: 3008) setAnimation(164).
        require(frames - down == 188 && man->npc.melee.clock.animation == 164 && man->npc.melee.downMs == 0 &&
                    man->npc.health == 71 && (man->npc.melee.flags356 & 0x400u),
                "The down pedestrian did not start the 164 get-up past 2999 ms.");
        const int getUp = frames;
        while (man->npc.melee.clock.animation == 164 && frames < 600) update = step();
        // The 164 starts in the down branch and takes its first 16 ms in the same NPC::Update (0x300764's bl to
        // 0x2fff0c's updateAnimation): 43 more frames reach 700 ms.
        require(frames - getUp == 43 && man->npc.melee.clock.animation == 36 && !(man->npc.melee.flags356 & 0x400u) &&
                    !body->collisionsRemoved() && playback->pedestrianGetUps == 1 &&
                    evNpc == std::vector<std::pair<int32_t, int32_t>>{{9, 0}, {21, 0}},
                "The 164 end did not select the idle, reset the collisions and raise EvNPC 21.");
        update = step();
        require(update.walk && !cityPedestrianClip(man->npc).first && man->npc.health == 71,
                "After the get-up the pedestrian did not walk again.");
    }

    // NPC::applyDamage without LevelObject +4 bit 2: no damage and no notifyAttacked; the clip and setHitByCar remain.
    auto* sturdy = spawn(1, *pedMan, 107, {-1000, 500, 0});
    sturdy->npc.melee.flags4 &= ~4u;
    auto* sturdyHost = playback->pedestrianBodyUpdate(1)->host();
    sturdyHost->hitByCar(3, 30, vehicle);
    require(sturdy->npc.health == 100 && sturdy->npc.melee.clock.animation == 17 && sturdy->npc.melee.flags356 == 0x400u &&
                sturdy->npc.melee.vehicleTarget == nullptr && evNpc.size() == 2 && ranOver == 2,
            "NPC::applyDamage without +4 bit 2 applied damage or notified.");
    // OG-489: a hit from behind the car's sides (direction 8: no clip) still sets +356 0x400. With no clip the
    // pedestrian never lies down, so no 164 end clears the bit: NPC::Update skips its AI part (0x300206) and it stands.
    {
        auto* still = spawn(3, *pedMan, 107, {1000, -1500, 0});
        playback->pedestrianBodyUpdate(3)->host()->hitByCar(8, 30, vehicle);
        require(still->npc.melee.flags356 == 0x400u && still->npc.melee.clock.animation == -1 && still->npc.health == 71,
                "Character::hitByCar from direction 8: damage and +356 0x400, no clip.");
        for (int frame = 0; frame < 300; ++frame) {
            const auto update = playback->updatePedestrian(*world, *terrain, 3, 16);
            require(!update.walk && !cityPedestrianClip(still->npc).first && still->npc.melee.downMs == 0,
                    "A pedestrian with +356 0x400 and no clip walked, lay down or showed a clip.");
        }
        despawn(3);
    }
    sturdyHost->hitByCar(1, 80, vehicle);
    // Character::setAnimation refuses a new car-hit clip while the first one runs (selectRetailAnimation).
    require(sturdy->npc.health == 100 && playback->pedestrianDeaths == 0 && sturdy->npc.melee.clock.animation == 17,
            "+4 bit 2 clear: no damage, so no die.");
    despawn(1);

    // OG-489: the lethal car hit (50 km/h or more: the whole maximum). Character::hitByCar's NPC::die(false) 0x2ff01d:
    // Character::die(false) (+236 0x4000, AchievementManager::recordDeath, the blood puddle; the clip stays), EvNPCDeath,
    // EvNPC 14, +356 &= ~0x2df, equipWeapon(false, false) (PedMan: weapon 0, Fists: no Weapon::dropsOnNPCDeath bit), the
    // cash Item::drop(16, position, 26); then setHitByCar(true).
    sturdy = spawn(1, *pedMan, 107, {-1000, 500, 0});
    sturdyHost = playback->pedestrianBodyUpdate(1)->host();
    const auto evBeforeKill = evNpc.size();
    // OG-507: Character::die 0x2f2e9c..0x2f2eae clears Lock +4 (Lock::setTarget(NULL)) when it names the dying
    // Character, not PlayerTest +0x108: a lock on it (a stand-in name: pedestrians are no lock candidates) stays until
    // the lock block, and only Lock +4's reader (CastRay's lock test) loses it.
    playback->locoLockTarget = "pedestrian:1";
    sturdyHost->hitByCar(1, 80, vehicle);
    require(playback->locoLockTarget == std::optional<std::string>("pedestrian:1") &&
                playback->lockTargetDied == std::optional<std::string>("pedestrian:1"),
            "Character::die cleared PlayerTest +0x108 (the original clears only Lock +4) or left Lock +4 set.");
    playback->locoLockTarget.reset();
    playback->lockTargetDied.reset();
    require(sturdy->npc.health == 0 && sturdy->npc.melee.clock.animation == 19 &&
                (sturdy->npc.melee.movementFlags & 0x4000u) && !(sturdy->npc.melee.movementFlags & 0x2000u) &&
                sturdy->npc.melee.flags356 == 0x400u && playback->pedestrianDeaths == 1 &&
                deaths == std::vector<std::pair<int32_t, bool>>{{0, false}} && sturdy->npc.melee.bloodPuddle &&
                ranOver == 5,
            "A pedestrian a car killed: NPC::die(false) (0x4000, recordDeath, the puddle), setHitByCar.");
    require(evNpc.size() == evBeforeKill + 2 && evNpc[evBeforeKill] == std::pair<int32_t, int32_t>{9, 0} &&
                evNpc[evBeforeKill + 1] == std::pair<int32_t, int32_t>{14, 0},
            "The killed pedestrian's EvNPC 9 (notifyAttacked) then 14 (NPC::die).");
    require(drops.drops.size() == 1 && drops.drops[0].metatype == 16 && drops.drops[0].amount == 26 &&
                drops.drops[0].position == sturdy->pose.position && playback->droppedItemCount == 1 &&
                sturdy->npc.melee.bloodPuddleNode && drops.puddles == 1,
            "NPC::die did not drop the record's cash (Item::drop(16, position, 26)) and nothing else, or showed no "
            "puddle (Character::showBloodPuddle's grab).");
    require(sturdyHost->dead() && !sturdyHost->dying(), "The killed pedestrian's ContactListener isDead / isDying.");
    // The dead body: the clip to its end at speed 2 (300 ms), then -1: NPC::Update's dead release (DestroyBody at -1),
    // the fade (+420 from -5000: 5 s lying, then 3 s to alpha 0) and GS3DStuff::forceDespawn.
    {
        int frames = 0;
        CityPlayback::PedestrianUpdate update;
        while (sturdy->npc.melee.clock.animation == 19 && frames < 100) {
            update = playback->updatePedestrian(*world, *terrain, 1, 16);
            ++frames;
            require(!update.walk && !update.despawn, "A dying pedestrian walked or despawned.");
        }
        require(frames == 19 && sturdy->npc.melee.clock.animation == -1 && sturdy->npc.physic &&
                    playback->pedestrianBodyUpdate(1) != nullptr,
                "The killed pedestrian's clip did not end at speed 2 (300 ms).");
        update = playback->updatePedestrian(*world, *terrain, 1, 16);
        require(!update.body && !sturdy->npc.physic && playback->pedestrianBodyReleases == 1 &&
                    playback->pedestrianBodyCount() == 2 && !playback->pedestrianBodyUpdate(1),
                "The dead pedestrian's body was not released at -1 (its entry kept until the despawn).");
        require(cityPedestrianClip(sturdy->npc).first == &pedMan->combatClips.at(19),
                "The dead pedestrian does not show its held clip.");
        int fadeFrames = 0;
        while (!update.despawn && fadeFrames < 1000) {
            update = playback->updatePedestrian(*world, *terrain, 1, 16);
            ++fadeFrames;
            require(!update.walk, "A dead pedestrian walked.");
            if (sturdy->npc.cleanTimer <= 0)
                require(!sturdy->npc.fadeAlpha, "The dead pedestrian faded before its 5 s.");
        }
        require(update.despawn && sturdy->npc.cleanTimer >= 3000 && sturdy->npc.cleanTimer < 3016 &&
                    sturdy->npc.fadeAlpha == uint8_t(0) && playback->pedestrianFades == 1,
                "The dead pedestrian did not fade to 0 over 3 s after lying 5 s, then despawn.");
        despawn(1);
    }

    // A cop's NPC::SetTarget: the first target draws lrand48() % 5 (2: 79, 4: 64, 0: 97); a second one does not.
    auto* cop = spawn(1, *fatCop, 48, {-1000, -500, 0});
    auto* copHost = playback->pedestrianBodyUpdate(1)->host();
    auto expected = std::make_unique<RetailRandom48>();
    random48->srand48(442); // the same stream position for the expected draws
    expected->srand48(442);
    const auto alert = expected->lrand48() % 5;
    copHost->setTarget(vehicle);
    const std::vector<int32_t> alertSound =
        alert == 2 ? std::vector<int32_t>{79} : alert == 4 ? std::vector<int32_t>{64} : alert == 0 ? std::vector<int32_t>{97}
                                                                                                : std::vector<int32_t>{};
    require(cop->npc.melee.vehicleTarget == &vehicle && playback->meleeSounds == alertSound && random48->state() == expected->state(),
            "A cop's first SetTarget did not draw its alert line.");
    copHost->setTarget(vehicle);
    require(random48->state() == expected->state(), "A cop's second SetTarget drew again.");
    playback->meleeSounds.clear();
    // Every remainder of the alert draw: a cleared +260 draws again.
    std::set<int32_t> remainders;
    for (std::uint32_t seed = 1; seed < 200 && remainders.size() < 5; ++seed) {
        cop->npc.melee.vehicleTarget = nullptr;
        random48->srand48(seed);
        expected->srand48(seed);
        const auto r = expected->lrand48() % 5;
        remainders.insert(r);
        copHost->setTarget(vehicle);
        const std::vector<int32_t> line = r == 2 ? std::vector<int32_t>{79} : r == 4 ? std::vector<int32_t>{64}
                                        : r == 0 ? std::vector<int32_t>{97} : std::vector<int32_t>{};
        require(playback->meleeSounds == line, ("NPC::SetTarget's alert line for lrand48() % 5 == " + std::to_string(r)).c_str());
        playback->meleeSounds.clear();
    }
    require(remainders.size() == 5, "The seeds did not cover every alert remainder.");
    random48->srand48(443);
    expected->srand48(443);

    // PlayerTest::onObjectKilled's NPC branch: NPC +428 3: lrand48() % 2 == 1 plays 77, EvPlayer(22) 7 (+4 0x80);
    // +428 0: % 2 == 1 plays 93, state 0.
    const auto copLine = expected->lrand48() % 2 == 1;
    copHost->killedByPlayerVehicle();
    const auto manLine = expected->lrand48() % 2 == 1;
    host->killedByPlayerVehicle();
    std::vector<int32_t> lines;
    if (copLine) lines.push_back(77);
    if (manLine) lines.push_back(93);
    require(playback->meleeSounds == lines && playerEvents == std::vector<int32_t>{7, 0} &&
                random48->state() == expected->state(),
            "PlayerTest::onObjectKilled's kill lines or EvPlayer(22) states for a cop and a pedestrian.");
    playback->meleeSounds.clear();

    // OG-489: the cop killed by a car: its record weapon 1 (the Beretta, metatype 8: +4 0xb, Weapon::dropsOnNPCDeath)
    // is created by equipWeapon(false, false) and dropped (Item::drop(8): pickup 9, no amount) at its position, then the
    // cash 50 cm further along y (64); recordDeath (+428 3: AchievementManager::recordDeath 0x345bd8 asks NPC::isCop
    // for +428 5 and 6 only).
    drops.drops.clear();
    copHost->hitByCar(1, 80, vehicle);
    require(cop->npc.health == 0 && deaths.back() == std::pair<int32_t, bool>{3, false} &&
                drops.drops.size() == 2 && drops.drops[0].metatype == 8 &&
                !drops.drops[0].amount && drops.drops[0].position == cop->pose.position &&
                drops.drops[1].metatype == 16 && drops.drops[1].amount == 64 &&
                drops.drops[1].position ==
                    std::array<float, 3>{cop->pose.position[0], cop->pose.position[1] + 50, cop->pose.position[2]} &&
                cop->npc.melee.weapon.type == 0,
            "The killed cop did not drop its Beretta (pickup 9) and then its cash 50 cm along y.");

    // NPC::OnDespawn's cleanPhysic: the body goes with the slot; a pedestrian whose body went before its despawn stops.
    playback->releasePedestrianBody(0);
    require(playback->pedestrianBodyCount() == 1, "The despawn did not release the pedestrian's body.");
    require(throws([&] { playback->pedestrianBodyUpdate(0); }, "is gone before its despawn"),
            "An NPC::Update of a pedestrian without its body must stop.");
    slots->at(0).reset();
    require(!playback->pedestrianBodyUpdate(0), "An empty slot has no body.");
    despawn(1);
    require(playback->pedestrianBodyCount() == 0, "The pedestrians' bodies outlived their despawns.");

    // The whole path: the seated car driven into a pedestrian's body at 18..50 km/h. ContactListener::Add's
    // characterVehicle (speed > 18, the contact's km/h > 18) reaches the NPC branch through the world's contact. The
    // first victim has no +4 bit 2 (no damage, so no notifyAttacked): its +260 is characterVehicle's own SetTarget.
    const auto runInto = [&](size_t slot) {
        float speed = 0;
        for (int frame = 0; frame < 600 && speed < 30; ++frame) {
            playback->drive(*world, *terrain, {0, 1}, 16, false);
            speed = vehicle.getSpeedKmh();
        }
        require(speed >= 30 && speed < 45, "The fixture car did not reach 30..45 km/h.");
        const auto from = playback->vehicle->position;
        playback->drive(*world, *terrain, {0, 0}, 16, false);
        const auto to = playback->vehicle->position;
        const float travel = std::hypot(to[0] - from[0], to[1] - from[1]);
        require(travel > 0, "The fixture car did not move.");
        const std::array<float, 3> ahead{to[0] + (to[0] - from[0]) / travel * 400,
                                         to[1] + (to[1] - from[1]) / travel * 400, 0};
        auto* victim = spawn(slot, *pedMan, 107, ahead);
        return victim;
    };
    const auto hitsBefore = playback->pedestrianCarHits;
    const auto ranBefore = ranOver;
    const auto evBefore = evNpc.size();
    auto* untouchable = runInto(2);
    untouchable->npc.melee.flags4 &= ~4u;
    for (int frame = 0; frame < 120 && playback->pedestrianCarHits == hitsBefore; ++frame)
        playback->drive(*world, *terrain, {0, 0}, 16, false);
    require(playback->pedestrianCarHits == hitsBefore + 1 && untouchable->npc.melee.vehicleTarget == &vehicle &&
                untouchable->npc.health == 100 && untouchable->npc.melee.flags356 == 0x400u && ranOver == ranBefore + 1 &&
                evNpc.size() == evBefore && untouchable->npc.melee.clock.animation >= 17 &&
                untouchable->npc.melee.clock.animation <= 21,
            "The car driven into a pedestrian did not reach characterVehicle's SetTarget and Character::hitByCar.");
    despawn(2);
    auto* victim = runInto(2);
    for (int frame = 0; frame < 120 && playback->pedestrianCarHits == hitsBefore + 1; ++frame)
        playback->drive(*world, *terrain, {0, 0}, 16, false);
    require(playback->pedestrianCarHits == hitsBefore + 2 && victim->npc.melee.vehicleTarget == &vehicle &&
                victim->npc.health == 71 && victim->npc.melee.flags356 == 0x400u && ranOver == ranBefore + 2 &&
                evNpc.size() == evBefore + 1 && victim->npc.melee.clock.animation >= 17 &&
                victim->npc.melee.clock.animation <= 21,
            "The car driven into a pedestrian did not hit it through ContactListener::Add's NPC branch.");
    // OG-489: Character +196 is the car (ContactListener::Add's characterVehicle store). Its clip to the end, then
    // down: NPC::isUnderCar 0x2fde51 over Vehicle::getCollisionRect(corners, 50). Moved under the car, the pedestrian
    // stays down (no get-up while under it: +448 is reset by the down return while +196 is set, 0x300428), and only a
    // single NPC::Update past 999 ms applies the car's damage (int(100 x 0.29999998) = 29) with notifyAttacked.
    {
        auto* victimBody = playback->pedestrianBodyUpdate(2);
        require(victimBody && victimBody->hitByVehicle() && victimBody->lastHitVehicle() == &vehicle,
                "Character +196 does not name the car that hit the pedestrian.");
        int frames = 0;
        while (victim->npc.melee.clock.animation != -1 && frames < 100) {
            playback->updatePedestrian(*world, *terrain, 2, 16);
            ++frames;
        }
        require(victim->npc.melee.clock.animation == -1, "The run-over pedestrian's clip did not end.");
        // The down Character's collisions are removed (Entry::sync leaves its body): the body itself is placed.
        victimBody->place({playback->vehicle->position[0], playback->vehicle->position[1], 0});
        for (int frame = 0; frame < 400; ++frame) {
            const auto update = playback->updatePedestrian(*world, *terrain, 2, 16);
            require(!update.walk && victim->npc.melee.clock.animation == -1 && victim->npc.health == 71 &&
                        victim->npc.melee.downMs == 0,
                    "Under its car the pedestrian got up, walked or took damage over 16 ms frames.");
        }
        const auto evUnder = evNpc.size();
        playback->updatePedestrian(*world, *terrain, 2, 1000);
        require(victim->npc.health == 42 && playback->pedestrianUnderCarDamage == 1 && evNpc.size() == evUnder + 1 &&
                    evNpc.back() == std::pair<int32_t, int32_t>{9, 0} && victim->npc.melee.vehicleTarget == &vehicle,
                "One NPC::Update past 999 ms under the car did not apply its 29 damage (notifyAttacked).");
        // Away from the car: +196 cleared (0x30072c), the 2999 ms count, the get-up.
        victimBody->place({victim->pose.position[0] + 3000, victim->pose.position[1], 0});
        playback->updatePedestrian(*world, *terrain, 2, 16);
        require(!victimBody->hitByVehicle(), "Away from its car the down pedestrian's +196 was not cleared.");
        for (int frame = 0; frame < 400 && victim->npc.melee.clock.animation == -1; ++frame)
            playback->updatePedestrian(*world, *terrain, 2, 16);
        require(victim->npc.melee.clock.animation == 164, "Away from its car the pedestrian did not get up.");
    }
    despawn(2);
    playback.reset();
    std::cout << "OG-442 / OG-489: pedestrian bodies (initPhysic, NPC::Update, cleanPhysic) and a car hit to its end "
                 "(hitByCar, the clip, down, the 164 get-up, NPC::die's drops, the dead release, the fade).\n";
}

// OG-427: Explosion::applyExplosionDamage 0x32f769 over the ambient victims of the CityRender world: b2World::Query
// 0x32f7e4 of the real world (CityPlayback::explosionShapes: each shape's owner, the static bodies left out), the
// world-body victims (appendExplosionWorldVictims: the SpawnPoint pedestrians with bodies and every Vehicle but the
// source), NPC::applyDamage 0x2fed91 / notifyAttacked's EvNPC 9 through the AIManager and Vehicle::applyDamage 0x30a2e1
// once per shape, then the killed pedestrian's NPC::Update death (NPC::die: EvNPCDeath, recordDeath, Item::drop).
// Over the seated retail car's RetailVehicle. Fixtures on the heap.
void verifyAmbientExplosionVictims(const CityActor& retailCar)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {};
    world->actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world->actors.push_back(std::move(player));
    {
        auto& route = world->payphone.emplace();
        route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
        route.weaponMetatypes[50].object.objectFields[0] = 0x3;
    }
    auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain());
    auto playback = std::make_unique<CityPlayback>();
    CityItemDropRecorder drops;
    playback->itemDrops = &drops;
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, *terrain, {}, 0, true);
    for (int i = 0; i < 3; ++i) playback->drive(*world, *terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->physics && playback->vehicle->occupied,
            "The explosion fixture car has no Vehicle.");
    RetailVehicle& source = playback->vehicle->physics->vehicle();
    const auto at = playback->vehicle->position;

    auto pedMan = std::make_unique<CityActor>();
    pedMan->name = "PedMan";
    pedMan->scale = {1, 1, 1};
    pedMan->npcRecord = CityNpcRecord{0x244, {0, 1, 26, 1, 0, 0, 100, 1500, 500, 4000000, 0}};
    for (const auto& [id, name] : cityPedestrianClipNames) pedMan->combatClips.emplace(id, meleeTestClip(id, name));
    struct Slot {
        CityPlayerPose pose;
        CityPedestrianNpc npc;
    };
    auto slots = std::make_unique<std::array<std::optional<Slot>, 4>>();
    playback->pedestrian = [&](size_t slot) -> CityPlayback::PedestrianSlot {
        auto& s = slots->at(slot);
        if (!s) return {};
        return {&s->pose, &s->npc};
    };
    std::vector<std::pair<int32_t, bool>> deaths;
    playback->recordNpcDeath = [&](int32_t category, bool cop) { deaths.emplace_back(category, cop); };
    std::vector<std::pair<int32_t, int32_t>> evNpc;
    playback->aiManager()->wanted = [&](const RetailAiEvent& event) {
        if (event.eventId() != 16) return;
        const auto category = playback->pedestrianNpcCategory(event.subject());
        require(category.has_value(), "EvNPC from a subject that is no pedestrian of the playback.");
        evNpc.emplace_back(event.value(), *category);
    };
    const auto spawn = [&](size_t slot, std::array<float, 3> position) {
        auto& s = slots->at(slot).emplace(Slot{CityPlayerPose{position, 0}, CityPedestrianNpc::spawned(*pedMan, 107)});
        s.pose.groundTriangle = terrain->groundContact(position)->triangle;
        playback->spawnPedestrianBody(*world, *terrain, slot);
        return &s;
    };
    auto* near = spawn(0, {at[0], at[1] + 250, 0});
    auto* far = spawn(1, {at[0] + 3000, at[1], 0});
    auto* untouchable = spawn(2, {at[0], at[1] - 300, 0});
    untouchable->npc.melee.flags4 &= ~4u;
    // A parked Vehicle of the same world (a SpawnPoint car: SpawnPoint::spawn's OnSpawn, CityVehicleBody::attach).
    CityVehicleBody parked;
    parked.attach(world->actors[0], *terrain, {at[0] + 350, at[1] + 400, 0}, 0, std::nullopt, false);
    RetailVehicle& parkedVehicle = parked.physics->vehicle();

    // OG-668: an NPC is a victim at its scene node, +156 above the ground.
    {
        using Victim = RetailCityExplosionVictim;
        CityNode root{};
        root.name = "Bip01-node";
        root.parent = -1;
        root.translation = {0, 0, 90};
        root.rotation = {0, 0, 0, 1};
        root.scale = {1, 1, 1};
        pedMan->model.nodes.push_back(root);
        playback->locoOpponents["Loco_00"].melee.rootHeight156 = 85;
        std::vector<Victim> listed(1);
        listed[0].kind = Victim::Kind::npc;
        listed[0].name = "Loco_00";
        listed[0].position = {1, 2, 3};
        playback->appendExplosionWorldVictims(*terrain, &source, listed, {});
        require(listed.size() == 5 && listed[0].position[2] == 88 && listed[1].position[2] == near->pose.position[2] + 90,
                "OG-668: an explosion victim's position is not its scene node's.");
        playback->locoOpponents.clear();
        pedMan->model.nodes.clear();
    }
    // The world-body victims: the three pedestrians with bodies and the parked car, not the source.
    std::vector<RetailCityExplosionVictim> victims;
    playback->appendExplosionWorldVictims(*terrain, &source, victims,
                                          [&](const RetailVehicle& v) { return &v == &parkedVehicle ? "parked" : ""; });
    require(victims.size() == 4 && victims[3].kind == RetailCityExplosionVictim::Kind::vehicle &&
                victims[3].name == "parked" && victims[3].identity == &parkedVehicle && victims[3].worldBody,
            "appendExplosionWorldVictims: the three pedestrians, then the parked car (the source left out).");
    for (size_t i = 0; i < 3; ++i)
        require(victims[i].kind == RetailCityExplosionVictim::Kind::pedestrian && victims[i].worldBody &&
                    victims[i].identity == &slots->at(i)->npc && victims[i].health == &slots->at(i)->npc.health &&
                    victims[i].npcCategory == 0 && victims[i].notifyAttacked,
                "A pedestrian's world victim is not its NPC words.");

    // The real query over (position -/+ 700) / 100: the player's body (a Character: the scratch's), the two near
    // pedestrians, the source's and the parked car's shapes; the far pedestrian and the static bodies are not owners.
    const float lx = (at[0] - 700) / 100, ly = (at[1] - 700) / 100, ux = (700 + at[0]) / 100, uy = (700 + at[1]) / 100;
    const auto shapes = playback->explosionShapes(*terrain, lx, ly, ux, uy);
    size_t characters = 0, sourceShapes = 0, parkedShapes = 0;
    std::set<size_t> pedestrians;
    for (const auto& shape : shapes) {
        characters += shape.character;
        sourceShapes += shape.vehicle == &source;
        parkedShapes += shape.vehicle == &parkedVehicle;
        if (shape.pedestrian) pedestrians.insert(*shape.pedestrian);
    }
    require(characters == 1 && pedestrians == std::set<size_t>{0, 2} && sourceShapes >= 1 && parkedShapes >= 1 &&
                characters + pedestrians.size() + sourceShapes + parkedShapes == shapes.size(),
            "explosionShapes: the player's body, pedestrians 0 and 2, the source's and the parked car's shapes.");
    const auto worldQuery = playback->explosionWorldQuery(*terrain, &source, victims);
    const auto indices = worldQuery(lx, ly, ux, uy);
    require(indices.size() == 2 + parkedShapes && std::count(indices.begin(), indices.end(), size_t(3)) == long(parkedShapes),
            "The world query: each pedestrian once, the parked car once per shape, no source and no Character.");

    // The explosion (radius 700, damage 800, the source at the car's position): scratch-free here.
    const auto amountAt = [&](const std::array<float, 3>& victim) {
        const float dx = victim[0] - at[0], dy = victim[1] - at[1], dz = victim[2] - at[2];
        const float factor = std::clamp((700.f - std::sqrt(dx * dx + dy * dy + dz * dz)) / 700.f, 0.f, 1.f);
        return static_cast<int32_t>(800.f * factor);
    };
    const auto parkedBefore = parkedVehicle.state().health;
    const auto parkedAmount = amountAt(victims[3].position);
    const auto nearAmount = amountAt(victims[0].position);
    RetailCityExplosionReceivers receivers;
    receivers.wantedLevelManager = [](int32_t, int32_t) { throw std::logic_error("no fight NPC victim here"); };
    receivers.stayBetween = [](std::string_view) { throw std::logic_error("no fight NPC victim here"); };
    retailCityApplyExplosionDamage(victims, receivers, at, 700.f, 800, worldQuery);
    require(nearAmount > 100 && near->npc.health == 100 - nearAmount,
            "The near pedestrian: NPC::applyDamage's +0xdc -= amount, unclamped.");
    require(untouchable->npc.health == 100 && far->npc.health == 100,
            "A pedestrian without +4 bit 2, or out of the query, is untouched.");
    require(evNpc == std::vector<std::pair<int32_t, int32_t>>{{9, 0}},
            "notifyAttacked(NULL): one EvNPC 9 through the AIManager (the WantedLevelManager first).");
    const bool parkedTakes = (parkedVehicle.flags() & 4u) != 0;
    require(parkedVehicle.state().health ==
                parkedBefore - (parkedTakes ? parkedAmount * static_cast<int32_t>(parkedShapes) : 0),
            "The parked car: Vehicle::applyDamage once per shape (with its +4 bit 2).");
    std::cout << "OG-427: parked car +4 0x" << std::hex << parkedVehicle.flags() << std::dec << ", " << parkedShapes
              << " shapes, health " << parkedBefore << " -> " << parkedVehicle.state().health << "\n";

    // The dead pedestrian's next NPC::Update: Character::Update's death test, NPC::die(true) (EvNPCDeath,
    // recordDeath, Item::drop of the cash).
    const auto dropsBefore = drops.drops.size();
    playback->updatePedestrian(*world, *terrain, 0, 16);
    require(deaths == std::vector<std::pair<int32_t, bool>>{{0, false}} && playback->pedestrianDeaths == 1 &&
                drops.drops.size() > dropsBefore,
            "The pedestrian the explosion killed did not die at its NPC::Update (NPC::die's recordDeath and drops).");
    // OG-427 review: after NPC::Update's dead release (Character +0xb4 = 0, 0x30001a) the dead pedestrian has no shape in
    // the world: no world victim and no query shape (cityExplosionVictims then leaves it out instead of stopping).
    for (int frame = 0; frame < 400 && near->npc.physic; ++frame) playback->updatePedestrian(*world, *terrain, 0, 16);
    require(!near->npc.physic && near->npc.health <= 0, "The dead pedestrian's body was not released.");
    std::vector<RetailCityExplosionVictim> afterRelease;
    playback->appendExplosionWorldVictims(*terrain, &source, afterRelease);
    for (const auto& v : afterRelease)
        require(v.identity != &near->npc, "A released dead pedestrian is still a world victim.");
    for (const auto& shape : playback->explosionShapes(*terrain, lx, ly, ux, uy))
        require(shape.pedestrian != std::optional<size_t>(0), "A released dead pedestrian still has a query shape.");
    parked = {};
    playback.reset();
    std::cout << "OG-427: an explosion over the CityRender world's pedestrians and Vehicles (world query, NPC::applyDamage, "
                 "Vehicle::applyDamage per shape, NPC::die).\n";
}

// OG-501: SpawnPoint::spawn's AIManager::addAI(npc, 0) 0x306966 for the CityRender pedestrians (a CivPassiveController
// on civ_passive for +428 0, none for +428 3 here), and a pedestrian an explosion hits that survives: notifyAttacked's
// EvNPC 9, CivPassiveController 1 -> 5 (switchState 0x340b6d: NPC::flee(GetNextRandomPos(0, 0, GetPosition())), NPC::flee
// 0x2fea79 (+356 0x400006, Character::runToLocation's +236 mode 4 and run clip, sound 65), the run's root motion and
// NPC::Update's movement branch toward the flee point, its arrival (EvNPC 1, no NPC::Stop: 0x400000), 0x30029a's
// goToNextPoint at the idle, the killed pedestrian's controller going at its NPC::die (EvNPCDeath), the despawn's
// removeAI and detachedCopy with pedestrian controllers. Fixtures on the heap.
void verifyPedestrianFlee(const CityActor& retailCar)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {};
    world->actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world->actors.push_back(std::move(player));
    {
        auto& route = world->payphone.emplace();
        route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
        route.weaponMetatypes[50].object.objectFields[0] = 0x3;
    }
    // The flat ground as LoadArrays' sidewalk buffer (MATERIAL_TYPE_SIDEWALK = buffer 0): GetNextRandomPos' mode-0
    // fallback, PhysicAttributes::GetRandomDestination over the sidewalk, has the ground's two triangles to choose from
    // (150 m: their centres' squared distances stay under its 1e9 initial best score).
    auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain(15000, {1, 0, 2, 3, 4, 5, 6, 7}));
    auto playback = std::make_unique<CityPlayback>();
    CityItemDropRecorder drops;
    playback->itemDrops = &drops;
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, *terrain, {}, 0, true);
    for (int i = 0; i < 3; ++i) playback->drive(*world, *terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->physics && playback->vehicle->occupied,
            "The flee fixture car has no Vehicle.");
    RetailVehicle& source = playback->vehicle->physics->vehicle();
    const auto at = playback->vehicle->position;

    auto pedMan = std::make_unique<CityActor>();
    pedMan->name = "PedMan";
    pedMan->scale = {1, 1, 1};
    pedMan->npcRecord = CityNpcRecord{0x244, {0, 1, 26, 1, 0, 0, 100, 1500, 500, 4000000, 0}};
    for (const auto& [id, name] : cityPedestrianClipNames) pedMan->combatClips.emplace(id, meleeTestClip(id, name));
    auto copMan = std::make_unique<CityActor>(*pedMan);
    copMan->npcRecord->fields[0] = 3;
    struct Slot {
        CityPlayerPose pose;
        CityPedestrianNpc npc;
    };
    auto slots = std::make_unique<std::array<std::optional<Slot>, 4>>();
    playback->pedestrian = [&](size_t slot) -> CityPlayback::PedestrianSlot {
        auto& s = slots->at(slot);
        if (!s) return {};
        return {&s->pose, &s->npc};
    };
    playback->recordNpcDeath = [](int32_t, bool) {};
    std::vector<std::pair<int32_t, int32_t>> evNpc;
    playback->aiManager()->wanted = [&](const RetailAiEvent& event) {
        if (event.eventId() != 16) return;
        const auto category = playback->pedestrianNpcCategory(event.subject());
        require(category.has_value(), "EvNPC from a subject that is no pedestrian of the playback.");
        evNpc.emplace_back(event.value(), *category);
    };
    // OG-524: the +428 3 pedestrian's CopController reads WantedLevelManager +8 (level 0 here: no pursuit).
    int32_t wantedLevel = 0;
    playback->aiManager()->wantedLevel = [&]() -> int32_t& { return wantedLevel; };
    playback->aiManager()->processWantedLevel = [] { throw std::logic_error("no wanted level change here"); };
    const auto spawn = [&](size_t slot, const CityActor& actor, std::array<float, 3> position) {
        auto& s = slots->at(slot).emplace(Slot{CityPlayerPose{position, 0}, CityPedestrianNpc::spawned(actor, 107)});
        s.pose.groundTriangle = terrain->groundContact(position)->triangle;
        playback->spawnPedestrianBody(*world, *terrain, slot);
        playback->addPedestrianAi(*world, *terrain, slot);
        return &s;
    };
    auto* killed = spawn(0, *pedMan, {at[0], at[1] + 250, 0});
    auto* survivor = spawn(1, *pedMan, {at[0], at[1] + 650, 0});
    auto* cop = spawn(2, *copMan, {at[0] + 3000, at[1], 0});
    // The constructor's goToNextPoint (state 1) of a pedestrian that never ran leaves NPC::init's words.
    // OG-524: the +428 3 one gets its CopController (AIManager::addAI's category 3), state 1 too.
    require(playback->pedestrianAiState(0) == 1u && playback->pedestrianAiState(1) == 1u &&
                playback->pedestrianAiState(2) == 1u && playback->aiManager()->manager().npcControllers().size() == 3,
            "addAI: a CivPassiveController in state 1 for each +428 0 pedestrian, a CopController for the +428 3 one.");
    require(survivor->npc.melee.flags356 == 0 && survivor->npc.melee.movementFlags == 0 && cop->npc.melee.flags356 == 0,
            "The CivPassiveController's first goToNextPoint changed NPC::init's words.");
    // OG-444's detachedCopy keeps working with pedestrian controllers (they stay this playback's).
    {
        auto copy = playback->detachedCopy();
        require(!copy.pedestrianAi && copy.ai != playback->ai, "detachedCopy shared the pedestrians' controllers.");
    }

    // The explosion (radius 700, damage 800): the pedestrian at 250 cm dies, the one at 650 cm keeps 100 - 57.
    std::vector<RetailCityExplosionVictim> victims;
    playback->appendExplosionWorldVictims(*terrain, &source, victims);
    const auto worldQuery = playback->explosionWorldQuery(*terrain, &source, victims);
    RetailCityExplosionReceivers receivers;
    receivers.wantedLevelManager = [](int32_t, int32_t) { throw std::logic_error("no fight NPC victim here"); };
    receivers.stayBetween = [](std::string_view) { throw std::logic_error("no fight NPC victim here"); };
    const auto randomBefore = random48->state();
    const auto soundsBefore = playback->meleeSounds.size();
    retailCityApplyExplosionDamage(victims, receivers, at, 700.f, 800, worldQuery);
    require(killed->npc.health <= 0 && survivor->npc.health == 100 - 57, "The explosion's damage changed.");
    require(evNpc == std::vector<std::pair<int32_t, int32_t>>{{9, 0}, {9, 0}}, "notifyAttacked's EvNPC 9 of both.");
    // CivPassiveController 1 -> 5 for both; NPC::flee of the killed one returns at isDead (its GetNextRandomPos ran).
    require(playback->pedestrianAiState(0) == 5u && playback->pedestrianAiState(1) == 5u,
            "EvNPC 9 did not take the CivPassiveControllers 1 -> 5.");
    require(killed->npc.melee.flags356 == 0 && (killed->npc.melee.movementFlags & 0xffu) != 4u,
            "NPC::flee ran on the killed pedestrian.");
    auto& m = survivor->npc.melee;
    require(m.flags356 == 0x400006u && (m.movementFlags & 0xffu) == 4u && m.clock.animation == 39 && m.clock.loop &&
                m.clock.rootMotion && m.destinationLimitSquared == 10000 && survivor->npc.destination &&
                *survivor->npc.destination == m.destination && playback->pedestrianFlees == 1,
            "NPC::flee of the surviving pedestrian: +356 0x400006, +236 mode 4, the run clip 39, setDestination(point, 100).");
    require(playback->meleeSounds.size() == soundsBefore + 1 && playback->meleeSounds.back() == 65,
            "NPC::flee's SoundManager::playEx(65) (+240 0) once.");
    // GetNextRandomPos 0x31cf75 on the flat ground (no neighbour): one lrand48 roll per call, then the mode-0
    // GetRandomDestination over the sidewalk, which takes the ground triangle whose centre is nearest (minimum = maximum
    // = 0); the cursor holds that triangle with no edge.
    require(random48->state() != randomBefore, "GetNextRandomPos did not draw the application lrand48 stream.");
    const std::array<std::array<float, 3>, 2> centres{{{5000, -5000, 0}, {-5000, 5000, 0}}};
    const auto distanceTo = [&](const std::array<float, 3>& c) {
        return std::hypot(c[0] - survivor->pose.position[0], c[1] - survivor->pose.position[1]);
    };
    const auto& expected = distanceTo(centres[0]) <= distanceTo(centres[1]) ? centres[0] : centres[1];
    require(std::abs(m.destination[0] - expected[0]) < 1 && std::abs(m.destination[1] - expected[1]) < 1,
            "The flee point is not GetRandomDestination's nearest sidewalk triangle centre.");
    require(survivor->npc.randomEdge.buffer == 0 && survivor->npc.randomEdge.edge == UINT16_MAX,
            "GetNextRandomPos did not leave its cursor on the chosen sidewalk triangle.");
    require(cityPedestrianClip(survivor->npc).first == &pedMan->combatClips.at(39),
            "The fleeing pedestrian does not show its run clip.");

    // The killed one's NPC::Update: NPC::die's EvNPCDeath removes its controller (AIManager::onEvent 0x340741).
    playback->updatePedestrian(*world, *terrain, 0, 16);
    require(!playback->pedestrianAiState(0) && playback->pedestrianAiState(1) == 5u,
            "NPC::die's EvNPCDeath did not remove the killed pedestrian's controller.");

    // The run: NPC::Update's root motion and movement branch toward the flee point (no stand-in walk).
    const auto startDistance = distanceTo(m.destination);
    for (int frame = 0; frame < 60; ++frame) {
        const auto update = playback->updatePedestrian(*world, *terrain, 1, 16);
        require(!update.walk, "The stand-in walk took a fleeing pedestrian.");
        require(playback->stepCharacterWorld(*world, *terrain, 16, playback->characterWorldFrames(*terrain)),
                "The Characters' world frame did not step.");
    }
    playback->updatePedestrian(*world, *terrain, 1, 16);
    const auto ranDistance = distanceTo(m.destination);
    require(ranDistance < startDistance - 200 && survivor->pose.walking && m.clock.animation == 39,
            "The fleeing pedestrian did not run toward its flee point.");
    std::cout << "OG-501: flee run " << startDistance << " -> " << ranDistance << " cm from the flee point\n";

    // The arrival (harness: the flee point moved next to the pedestrian): +356 &= ~3, no NPC::Stop (0x400000), |= 0x4000,
    // EvNPC 1 (CivPassiveController has no row for it in state 5), the run clip goes on.
    m.destination = {survivor->pose.position[0] + 40, survivor->pose.position[1], survivor->pose.position[2]};
    evNpc.clear();
    playback->updatePedestrian(*world, *terrain, 1, 16);
    require(m.flags356 == 0x404004u && playback->pedestrianFleeArrivals == 1 && m.clock.animation == 39 &&
                evNpc == std::vector<std::pair<int32_t, int32_t>>{{1, 0}} && playback->pedestrianAiState(1) == 5u,
            "The flee's arrival: +356 0x404004, EvNPC 1, no NPC::Stop, state 5 kept.");

    // 0x30029a (harness: the idle a shot's flinch end selects during a flee, NPC::switchAnim): +356 |= 0x8000 and
    // NPC::goToNextPoint: the run mask (0xffffbfe2) and walkToLocation's mode 2 hand the pedestrian to the stand-in walk.
    m.clock.animation = 36;
    m.clock.startMs = 36 * 10000;
    m.clock.endMs = m.clock.startMs + 1000;
    m.clock.cursor = 0;
    m.clock.rate = 1;
    m.clock.loop = true;
    m.clock.rootMotion = false;
    const auto update = playback->updatePedestrian(*world, *terrain, 1, 16);
    require(m.flags356 == 0x408000u && (m.movementFlags & 0xffu) == 2u && update.walk &&
                !cityPedestrianClip(survivor->npc).first,
            "0x30029a's goToNextPoint did not end the flee.");

    // The despawn: NPC::OnDespawn's EvNPCDespawn / NPC::clean's removeAI.
    playback->releasePedestrianBody(1);
    require(!playback->pedestrianAiState(1) && playback->aiManager()->manager().npcControllers().size() == 1,
            "The despawn did not remove the pedestrian's controller.");
    playback->releasePedestrianBody(0);
    // OG-524: NPC::OnDespawn 0x2fee69 of a cop with +356 0x200 (_detect's target in sight, harness-set): EvNPC {16, 19,
    // the cop} (the WantedLevelManager's +72 decrement) and 0x200 cleared, then removeAI.
    evNpc.clear();
    cop->npc.melee.flags356 |= 0x200u;
    playback->releasePedestrianBody(2);
    require(evNpc == std::vector<std::pair<int32_t, int32_t>>{{19, 3}} && !(cop->npc.melee.flags356 & 0x200u) &&
                !playback->pedestrianAiState(2) && playback->aiManager()->manager().npcControllers().empty(),
            "NPC::OnDespawn of a detected cop: EvNPC 19 once, +356 0x200 cleared, its CopController removed.");
    playback.reset();
    std::cout << "OG-501: a SpawnPoint pedestrian's CivPassiveController and its flee (addAI, EvNPC 9, NPC::flee, "
                 "GetNextRandomPos, the run, the arrival, goToNextPoint, EvNPCDeath, removeAI).\n";
}

// OG-524: a SpawnPoint police pedestrian (+428 3) with its CopController (AIManager::addAI 0x340455 category 3) next to
// the player seated in his car: the EvPlayer(22, 2) shot within 30 m (NPC::attackTarget of the player's car, the raise
// to wanted level 1 with _processWantedLevel), EvWantedLevelChanged's pursuit, EvNPC 9's state 1 -> 8 (setTarget, +356 |=
// 0x180, 0x40000 at level <= 1 and, the player seated, NPC::goToVehicle's arrest attempt, counted unbound), the stand-in
// pursuers' setPursuers delta beside a cop's own 18, a gang member's CivAgressiveController (EvNPC 9: state 8, attackTarget)
// and, at the despawn, NPC::OnDespawn's EvNPC 19. Fixtures on the heap.
void verifyPedestrianCop(const CityActor& retailCar)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {};
    world->actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world->actors.push_back(std::move(player));
    {
        auto& route = world->payphone.emplace();
        route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
        route.weaponMetatypes[50].object.objectFields[0] = 0x3;
    }
    auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain(15000, {1, 0, 2, 3, 4, 5, 6, 7}));
    auto playback = std::make_unique<CityPlayback>();
    CityItemDropRecorder drops;
    playback->itemDrops = &drops;
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, *terrain, {}, 0, true);
    for (int i = 0; i < 3; ++i) playback->drive(*world, *terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->physics && playback->vehicle->occupied,
            "The cop fixture car has no Vehicle.");
    const auto at = playback->vehicle->position;

    auto copMan = std::make_unique<CityActor>();
    copMan->name = "FatCop";
    copMan->scale = {1, 1, 1};
    copMan->npcRecord = CityNpcRecord{0x244, {3, 1, 26, 1, 0, 0, 100, 1500, 500, 9000000, 0}};
    for (const auto& [id, name] : cityPedestrianClipNames) copMan->combatClips.emplace(id, meleeTestClip(id, name));
    for (const auto& [id, name] : cityMeleeClipNames) copMan->combatClips.emplace(id, meleeTestClip(id, name));
    struct Slot {
        CityPlayerPose pose;
        CityPedestrianNpc npc;
    };
    auto slots = std::make_unique<std::array<std::optional<Slot>, 2>>();
    playback->pedestrian = [&](size_t slot) -> CityPlayback::PedestrianSlot {
        auto& s = slots->at(slot);
        if (!s) return {};
        return {&s->pose, &s->npc};
    };
    playback->recordNpcDeath = [](int32_t, bool) {};
    // The session's WantedLevelManager as the CityAiManager forwards to it: EvNPC 18 / 19 of a +428 3 NPC move +72.
    RetailWantedTestHost wantedHost;
    RetailWantedState wanted;
    wanted.bindHost(&wantedHost);
    std::vector<std::pair<int32_t, int32_t>> evNpc;
    playback->aiManager()->wanted = [&](const RetailAiEvent& event) {
        if (event.eventId() != 16) return;
        const auto category = playback->pedestrianNpcCategory(event.subject());
        require(category.has_value(), "EvNPC from a subject that is no pedestrian of the playback.");
        evNpc.emplace_back(event.value(), *category);
        if (*category == 3 && (event.value() == 18 || event.value() == 19))
            wanted.manager().onEvent({retailWantedEvNpc, event.value(), 3}, wanted.host());
    };
    int processed = 0;
    playback->aiManager()->wantedLevel = [&]() -> int32_t& { return wanted.manager().level; };
    playback->aiManager()->processWantedLevel = [&] { ++processed; };
    // The native stand-in units: a cop with its CopController is none of them (cityNativeCopUnits), the cop cars are.
    playback->aiManager()->nativeCops = [] { return std::vector<std::array<float, 3>>{}; };
    // 15 m off the car along +x, facing it (the city front is (sin yaw, -cos yaw): yaw 270 faces -x).
    auto& s = slots->at(0).emplace(Slot{CityPlayerPose{{at[0] + 1500, at[1], 0}, 270}, CityPedestrianNpc::spawned(*copMan, 48)});
    s.pose.groundTriangle = terrain->groundContact(s.pose.position)->triangle;
    playback->spawnPedestrianBody(*world, *terrain, 0);
    playback->addPedestrianAi(*world, *terrain, 0);
    auto& m = s.npc.melee;
    require(playback->pedestrianAiState(0) == 1u && playback->pedestrianHasAi(0) && m.flags356 == 0,
            "addAI: the +428 3 pedestrian's CopController in state 1 (no wanted level: no pursuit).");

    // WantedLevelManager +8 = 1 (harness: opcode 96 SetWantedLevel's store), then its EvWantedLevelChanged (23): pursue
    // (setTarget(player), +356 |= 0x80; no 0x100 below level 3).
    wanted.manager().level = 1;
    {
        CityPlayback::AiScope scope(*playback, *world, *terrain); // the session's EventManager (CityWantedHost::raise)
        scope.manager().raise(RetailAiEvent(23, 0, nullptr));
    }
    require((m.flags356 & 0x1c0u) == 0x80u, "CopController's EvWantedLevelChanged did not pursue (+356 0x80, no 0x100).");
    // NPC::notifyAttacked's EvNPC 9 (harness: CityPlayback::pedestrianNotifyAttacked; NPC::_detect's EvNPC 18 takes the
    // same 1 -> 8 row and needs the retail skinned bodies of its ray world: the --pedestrian-hit-smoke-test covers it):
    // state 8 at level 1 with the player seated: setTarget, +356 0x180 and 0x40000 (Fists), then the arrest attempt
    // goToVehicle (counted: NPC::goToVehicle is not ported), no attackTarget.
    playback->pedestrianNotifyAttacked(0);
    require(evNpc == std::vector<std::pair<int32_t, int32_t>>{{9, 3}} && playback->pedestrianAiState(0) == 8u &&
                wanted.manager().copCount == 0,
            "EvNPC 9: CopController state 1 -> 8 (no +72: only 18 / 19 count).");
    require((m.flags356 & 0x40180u) == 0x40180u && !(m.flags356 & 0x40u) && playback->pedestrianAttackTargets == 0 &&
                playback->pedestrianUnboundCalls.count("NPC::goToVehicle 0x2fe169 (CopController arrest of the seated "
                                                       "player)") == 1,
            "CopController state 8: +356 0x40180 and the counted NPC::goToVehicle arrest attempt.");
    // EvPlayer(22, 2) within 30 m: NPC::attackTarget(the player's car); the raise to 1 is no change (no
    // _processWantedLevel). Review (OG-524): the cop's Character +260 cleared first (harness) so that the stored target is
    // attackTarget's own object (the seated player's car, the player's token), not NPC::acquireTarget's fallback
    // (getAttackableTarget: NULL for this faction-0 cop).
    m.target.reset();
    playback->raisePlayerEvent(*world, *terrain, 2);
    require(wanted.manager().level == 1 && processed == 0 && (m.flags356 & 0x40u) && playback->pedestrianAttackTargets == 1,
            "CopController's EvPlayer(22, 2): attackTarget, the level kept.");
    require(m.target == std::optional<std::string>("Player"),
            "CopController's EvPlayer(22, 2): NPC::attackTarget did not store its object (the player) in +260.");
    // From level 0 the same shot raises it: +8 = 1 and _processWantedLevel once.
    wanted.manager().level = 0;
    playback->raisePlayerEvent(*world, *terrain, 2);
    require(wanted.manager().level == 1 && processed == 1 && playback->pedestrianAttackTargets == 2,
            "CopController's EvPlayer(22, 2) at level 0: the raise to 1 with _processWantedLevel.");

    // The stand-in pursuers' count (the cop cars) moves +72 by its own change only: a cop's own EvNPC 18 (harness: the
    // WantedLevelManager's onEvent, as the CityAiManager forwards it) stays counted.
    wanted.manager().onEvent({retailWantedEvNpc, 18, 3}, wanted.host());
    wanted.setPursuers(2);
    require(wanted.manager().copCount == 3, "setPursuers(2) beside a cop's own EvNPC 18.");
    wanted.setPursuers(0);
    require(wanted.manager().copCount == 1, "setPursuers(0) removed a cop's own EvNPC 18.");

    // A gang member (+428 2; Fists: the fixture route has only that weapon metatype): AIManager::addAI's CivAgressiveController (state 1); NPC::notifyAttacked's
    // EvNPC 9 takes it 1 -> 8, whose switchState runs NPC::attackTarget(NPC +260): none here, so NPC::acquireTarget's
    // GameObjectManager::getAttackableTarget (the Player), +356 |= 0x40.
    auto gang = std::make_unique<CityActor>(*copMan);
    gang->name = "GangMafiaA";
    gang->npcRecord->fields[0] = 2;
    auto& g = slots->at(1).emplace(Slot{CityPlayerPose{{at[0], at[1] + 2500, 0}, 0}, CityPedestrianNpc::spawned(*gang, 57)});
    g.pose.groundTriangle = terrain->groundContact(g.pose.position)->triangle;
    playback->spawnPedestrianBody(*world, *terrain, 1);
    playback->addPedestrianAi(*world, *terrain, 1);
    require(playback->pedestrianAiState(1) == 1u, "addAI: the +428 2 pedestrian's CivAgressiveController in state 1.");
    evNpc.clear();
    const auto attacks = playback->pedestrianAttackTargets;
    playback->pedestrianNotifyAttacked(1);
    require(evNpc == std::vector<std::pair<int32_t, int32_t>>{{9, 2}} && playback->pedestrianAiState(1) == 8u &&
                (g.npc.melee.flags356 & 0x40u) && playback->pedestrianAttackTargets == attacks + 1,
            "CivAgressiveController's EvNPC 9: state 1 -> 8 and NPC::attackTarget.");
    playback->releasePedestrianBody(1);
    require(!playback->pedestrianHasAi(1), "The gang member's despawn did not remove its controller.");

    // NPC::OnDespawn with +356 0x200 (_detect's sight, harness-set): EvNPC 19 (+72 back to 0), 0x200 cleared, then
    // removeAI.
    evNpc.clear();
    m.flags356 |= 0x200u;
    playback->releasePedestrianBody(0);
    require(evNpc == std::vector<std::pair<int32_t, int32_t>>{{19, 3}} && wanted.manager().copCount == 0 &&
                !(m.flags356 & 0x200u) && !playback->pedestrianHasAi(0),
            "NPC::OnDespawn of the detected cop: EvNPC 19 and its CopController removed.");
    playback.reset();
    std::cout << "OG-524: a SpawnPoint cop's CopController (addAI, EvPlayer 22/2, attackTarget, the wanted raise, "
                 "EvWantedLevelChanged's pursuit, EvNPC 9's state 8, goToVehicle counted, setPursuers' delta, "
                 "OnDespawn's EvNPC 19) and a gang member's CivAgressiveController (EvNPC 9, attackTarget).\n";
}

// OG-537: a police car crew pedestrian (WANTED.md "OG-537") over a parked retail car of the playback's world: Character::
// initInVehicle 0x2f48b1 (CityPlayback::pedestrianInitInVehicle: hidden, +188, the car's driver words, +236 0x400,
// collisions removed, the seat point and the seated clip), Character::getOutOfVehicle 0x2f4ead(true, false) through the
// returned AIManager NPC (+236 0x10000, Vehicle::immobilize, +256, the exit clip, the driver cleared; the CityRender car
// opens its left door from the inside: OG-546), then the exit clip's end (Character::switchAnimation's 13 / 15 -> Character::
// exitVehicle 0x2f6001: Vehicle::mobilize, +236 &= ~0x30400, the door placement, collisions back, +188 / +256 cleared,
// AIManager::removeAI then addAI(npc, 8): the CopController's switchState(8)) and the despawn (its controller goes).
// OG-621 (`carDespawns`): the police car despawns during the exit clip. Its OnDespawn's Vehicle::cleanTargets 0x30a491
// reaches the crew's getVehicle == this row: Character::setVehicle(NULL) 0x2f14ad stores +188 = NULL only; later
// cleanTargets of any car read +188 NULL; exitVehicle takes its +188 NULL path (no mobilize, no door placement).
// Fixtures on the heap.
// OG-689: `during` the exit clip: a car explosion the officer survives, or one that kills him (Explosion::
// applyExplosionDamage's 0x32f8ea..0x32f93c and Character::Update's tail 0x2f40e6..0x2f4164).
namespace {
enum class CrewExit { undisturbed, blastSurvived, blastKilled };
}
static void pedestrianCrewCase(const CityActor& retailCar, bool carDespawns, CrewExit during)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {};
    world->actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world->actors.push_back(std::move(player));
    {
        auto& route = world->payphone.emplace();
        route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
        route.weaponMetatypes[50].object.objectFields[0] = 0x3;
    }
    auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain(15000, {1, 0, 2, 3, 4, 5, 6, 7}));
    cityBindExplosionAnimators(*terrain, &vehicleFixtureAnimators()); // OG-546: the police car's door animators
    auto playback = std::make_unique<CityPlayback>();
    CityItemDropRecorder drops;
    playback->itemDrops = &drops;
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, *terrain, {}, 0, true);
    for (int i = 0; i < 3; ++i) playback->drive(*world, *terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->physics, "The crew fixture's playback car has no Vehicle.");
    const auto at = playback->vehicle->position;

    auto copMan = std::make_unique<CityActor>();
    copMan->name = "FatCop";
    copMan->scale = {1, 1, 1};
    copMan->npcRecord = CityNpcRecord{0x244, {3, 1, 26, 1, 0, 0, 100, 1500, 500, 9000000, 0}};
    for (const auto& [id, name] : cityPedestrianClipNames) copMan->combatClips.emplace(id, meleeTestClip(id, name));
    for (const auto& [id, name] : cityMeleeClipNames) copMan->combatClips.emplace(id, meleeTestClip(id, name));
    for (const auto& [id, name] : cityCrewClipNames) copMan->combatClips.emplace(id, meleeTestClip(id, name));
    struct Slot {
        CityPlayerPose pose;
        CityPedestrianNpc npc;
    };
    auto slots = std::make_unique<std::array<std::optional<Slot>, 1>>();
    playback->pedestrian = [&](size_t slot) -> CityPlayback::PedestrianSlot {
        auto& s = slots->at(slot);
        if (!s) return {};
        return {&s->pose, &s->npc};
    };
    int crewDeaths = 0;
    playback->recordNpcDeath = [&crewDeaths](int32_t, bool) { ++crewDeaths; };
    std::int32_t level = 2;
    playback->aiManager()->wantedLevel = [&level]() -> std::int32_t& { return level; };
    playback->aiManager()->processWantedLevel = [] {};
    playback->aiManager()->wanted = [](const RetailAiEvent&) {};
    playback->aiManager()->nativeCops = [] { return std::vector<std::array<float, 3>>{}; };

    // The police car: a parked Vehicle of the same world, 30 m along +y (SpawnPoint::spawn's OnSpawn).
    auto police = std::make_unique<CityVehicleBody>();
    police->attach(world->actors[0], *terrain, {at[0], at[1] + 3000, 0}, 0, std::nullopt, false);
    auto& v = police->physics->vehicle();
    const auto frame = police->physics->seatFrame(true);
    require(!v.state().immobilized && !v.driverObject(), "The crew fixture's police car starts driverless and mobile.");

    // GameObjectManager::spawnNPCInVehicle's NPC: SpawnGameObject / OnSpawn (the slot, its words, its body), then
    // Character::initInVehicle.
    const auto carPosition = v.getPosition();
    auto& s = slots->at(0).emplace(Slot{CityPlayerPose{{carPosition[0], carPosition[1], 0}, 0}, CityPedestrianNpc::spawned(*copMan, 48)});
    s.pose.groundTriangle = terrain->groundContact(s.pose.position)->triangle;
    playback->spawnPedestrianBody(*world, *terrain, 0);
    auto& npc = playback->pedestrianInitInVehicle(*world, *terrain, 0, police->physics);
    auto& m = s.npc.melee;
    const auto seat = retailCharacterSeatPosition(true, frame.low, {frame.door[12], frame.door[13], frame.door[14]},
                                                  frame.right, frame.front);
    require(s.npc.hidden && s.npc.inVehicle && s.npc.vehicle.lock() == police->physics && (m.movementFlags & 0x400u) &&
                v.driverObject() && v.tuning().driverMetatype == 48 && v.tuning().driverBehavior == 0 &&
                m.clock.animation == (frame.low ? 25 : 24) && playback->crewSeated == 1,
            "Character::initInVehicle: hidden, +188, setDriver (+696 / +968 / +972), +236 0x400, the seated clip.");
    require(std::abs(s.pose.position[0] - seat[0]) < 1 && std::abs(s.pose.position[1] - seat[1]) < 1,
            "Character::initInVehicle: the body is not at the left door's seat point.");
    require(npc.position() == police->physics->vehicle().getPosition(),
            "OG-668: a hidden, seated NPC's GetPosition 0x2fd70c is not his car's.");
    require(!playback->pedestrianHasAi(0) && playback->aiManager()->manager().npcControllers().empty(),
            "The crew NPC has a controller before its exitVehicle.");
    // OG-617: Vehicle::cleanTargets 0x30a491 over the crew's list-0 place: another car's (the playback car's) leaves
    // its +188.
    const auto cleanTargets = [&](RetailVehicle& car) {
        playback->cleanVehicleTargets(*world, *terrain, car, {{0, CityListZeroObject::Kind::spawnSlot, 0}});
    };
    cleanTargets(playback->vehicle->physics->vehicle());
    require(s.npc.inVehicle && s.npc.vehicle.lock() == police->physics,
            "OG-617: Vehicle::cleanTargets of another car changed the seated crew's Character +188.");

    // CopVehicleController's crew case: getOutOfVehicle(true, false) on the returned NPC.
    npc.getOutOfVehicle(true, false);
    require(!s.npc.hidden && s.npc.inVehicle && (m.movementFlags & 0x10000u) && !(m.movementFlags & 0x400u) &&
                s.npc.word256 && !s.npc.exitMark289 && v.state().immobilized && !v.driverObject() &&
                m.clock.animation == (frame.low ? 15 : 13) && playback->crewGetOuts == 1 &&
                playback->crewDoorsUnanimated == 0 && !v.isDoorClosed(true) && v.isDoorClosed(false) &&
                police->physics->movedDoor(true)->name == "car_exit_car" && police->physics->effects().interiorShown,
            "Character::getOutOfVehicle(true, false): shown, +236 0x10000, immobilize, +256, the exit clip, no driver.");
    require(std::abs(s.pose.position[0] - seat[0]) < 1 && std::abs(s.pose.position[1] - seat[1]) < 1,
            "Character::getOutOfVehicle's positionInVehicle(true): the body is not at the left door's seat point.");

    if (during != CrewExit::undisturbed) {
        for (int i = 0; i < 5; ++i) playback->updatePedestrian(*world, *terrain, 0, 16);
        require((m.movementFlags & 0x10000u) && s.npc.word256 && s.npc.inVehicle && playback->crewExitVehicles == 0,
                "OG-689: the crew is not in its exit clip any more.");
        require(playback->pedestrianBodyUpdate(0) && playback->pedestrianBodyUpdate(0)->collisionsRemoved(),
                "OG-689: the crew getting out collides (initInVehicle's removeCollisions).");
        // The blast 640 cm (68 damage) or 400 cm (342) from him, on the side away from his car.
        const auto blast = [&](float distance) {
            const std::array<float, 3> source{s.pose.position[0] - distance, s.pose.position[1], s.pose.position[2]};
            std::vector<RetailCityExplosionVictim> victims;
            playback->appendExplosionWorldVictims(*terrain, nullptr, victims, {});
            require(!victims.empty() && victims[0].identity == &s.npc && (victims[0].flags240 & 0x10000u) &&
                        victims[0].inVehicle.bound() && !victims[0].inVehicle.lockTarget(),
                    "OG-689: the crew getting out is no bound world victim.");
            RetailCityExplosionReceivers receivers;
            receivers.wantedLevelManager = [](int32_t, int32_t) { throw std::logic_error("no fight NPC victim here"); };
            receivers.stayBetween = [](std::string_view) { throw std::logic_error("no fight NPC victim here"); };
            retailCityApplyExplosionDamage(victims, receivers, source, 700.f, 800,
                                           playback->explosionWorldQuery(*terrain, nullptr, victims));
        };
        if (during == CrewExit::blastSurvived) {
            blast(640);
            require(s.npc.health > 0 && s.npc.health < 100 && !s.npc.hidden && !m.shadowHidden && (m.flags4 & 2u) &&
                        s.npc.inVehicle && s.npc.word256 && (m.movementFlags & 0x10000u),
                    "OG-689: a surviving crew only takes the damage (0x32f8fc)."); // the exit goes on, below
        } else {
            blast(400);
            require(s.npc.health <= 0 && s.npc.hidden && m.shadowHidden && !(m.flags4 & 2u) && s.npc.inVehicle &&
                        s.npc.word256 && crewDeaths == 0,
                    "OG-689: a killed crew is hidden with its shadow, +4 bit 2 cleared, before its Character::die.");
            // NPC::die: neither the exit clip nor 175 can be interrupted (0x2f148d), so Character::setAnimation keeps 175
            // as the next clip (0x2f1ee8..0x2f1f04) and the exit clip plays on.
            playback->updatePedestrian(*world, *terrain, 0, 16);
            require(crewDeaths == 1 && (m.movementFlags & 0x2000u) && s.npc.word256 && s.npc.inVehicle &&
                        m.clock.animation == (frame.low ? 15 : 13) && playback->crewExitsReplaced == 0,
                    "OG-689: the dead crew's exit clip does not play on, or it did not die once.");
            int until = 1, replacedAt = 0;
            bool released = false;
            for (; until < 1500 && !released; ++until) {
                released = playback->updatePedestrian(*world, *terrain, 0, 16).despawn;
                require(s.npc.hidden, "OG-689: the dead crew is shown again.");
                if (playback->crewExitsReplaced && !replacedAt) {
                    replacedAt = until;
                    require(!s.npc.inVehicle && !s.npc.vehicle.lock() && !s.npc.word256 &&
                                (m.movementFlags & 0x10000u) && !(m.movementFlags & 0x400u) && m.clock.animation == 175,
                            "OG-689: Character::Update's tail 0x2f4116: +188 / +256 cleared, +236 bit 0x10000 kept.");
                    const auto* body = playback->pedestrianBodyUpdate(0);
                    require(body && !body->collisionsRemoved(), "OG-689: the tail's Character::resetCollisions 0x2f3091.");
                }
            }
            require(released && replacedAt > 0 && replacedAt < 60 && playback->crewExitVehicles == 0 &&
                        playback->crewCopControllers == 0 && crewDeaths == 1 && playback->crewExitsReplaced == 1 &&
                        v.state().immobilized && !v.driverObject(),
                    "OG-689: the dead crew was not released once by its fade, or its exitVehicle ran.");
            playback->releasePedestrianBody(0);
            playback.reset();
            std::cout << "OG-689: a police car crew killed by a car explosion while getting out (hidden; clip 175 after the "
                         "exit clip at frame "
                      << replacedAt << ", no exitVehicle; released after " << until << " frames).\n";
            return;
        }
    }
    if (carDespawns) {
        // OG-621: the police car's despawn during the exit clip: OnDespawn's cleanTargets (0x310ec2) of its own car, whose
        // getVehicle == this row (0x30a4da) calls Character::setVehicle(NULL) 0x2f14ad: +188 only.
        const auto flags = m.movementFlags;
        cleanTargets(v);
        require(!s.npc.inVehicle && !s.npc.vehicle.lock() && m.movementFlags == flags && s.npc.word256 &&
                    !s.npc.hidden && v.state().immobilized && !v.driverObject(),
                "OG-621: Vehicle::cleanTargets' setVehicle(NULL) of the crew stores +188 = NULL and nothing else.");
        // The car leaves the world (its SpawnPoint slot is free again); any car's cleanTargets then reads +188 NULL.
        police.reset();
        cleanTargets(playback->vehicle->physics->vehicle());
        require(!s.npc.inVehicle, "OG-621: Vehicle::cleanTargets of another car after the crew's car left.");
    }
    // The exit clip's end: Character::exitVehicle (NPC::Update's updateAnimation -> switchAnimation 13 / 15).
    int frames = 0;
    for (; frames < 200 && playback->crewExitVehicles == 0; ++frames) playback->updatePedestrian(*world, *terrain, 0, 16);
    require(playback->crewExitVehicles == 1 && !s.npc.inVehicle && !s.npc.word256 && !s.npc.vehicle.lock() &&
                !(m.movementFlags & 0x30400u),
            "Character::exitVehicle: +236 &= ~0x30400, +188 / +256 cleared.");
    if (carDespawns) {
        // 0x2f6018: +188 NULL skips the car rows; positionAtDoor 0x2f3820 returns: the body stays at the seat point.
        require(std::abs(s.pose.position[0] - seat[0]) < 1 && std::abs(s.pose.position[1] - seat[1]) < 1,
                "OG-621: Character::exitVehicle with +188 NULL moved the crew (positionAtDoor returns first).");
    } else {
        require(!v.state().immobilized && !v.driverObject(), "Character::exitVehicle: mobilize, the driver cleared.");
        const auto door = police->physics->seatFrame(true).door;
        require(std::abs(s.pose.position[0] - door[12]) < 1 && std::abs(s.pose.position[1] - door[13]) < 1,
                "Character::exitVehicle's positionAtDoor: the body is not at the left door dummy.");
    }
    require(playback->crewCopControllers == 1 && playback->pedestrianAiState(0) == 8u && (m.flags356 & 0x180u) == 0x180u,
            "Character::exitVehicle's addAI(npc, 8): the CopController's switchState(8) (+356 0x180).");

    // The despawn: its controller goes.
    playback->releasePedestrianBody(0);
    require(!playback->pedestrianHasAi(0), "The crew's despawn did not remove its CopController.");
    playback.reset();
    if (during == CrewExit::blastSurvived)
        std::cout << "OG-689: a police car crew that survived a car explosion while getting out (exitVehicle after "
                  << frames << " more frames).\n";
    else if (carDespawns)
        std::cout << "OG-621: a police car crew pedestrian whose car despawned during its exit clip (setVehicle(NULL) "
                     "of +188 only, cleanTargets after the car left, exitVehicle after "
                  << frames << " frames at the seat point, its CopController in state 8, the despawn).\n";
    else
        std::cout << "OG-537: a police car crew pedestrian (initInVehicle, getOutOfVehicle(true, false), exitVehicle "
                     "after "
                  << frames << " frames at the left door, its CopController in state 8, the despawn).\n";
}

void verifyPedestrianCrew(const CityActor& retailCar, bool carDespawns)
{
    pedestrianCrewCase(retailCar, carDespawns, CrewExit::undisturbed);
    if (carDespawns) return;
    for (const auto during : {CrewExit::blastSurvived, CrewExit::blastKilled}) // OG-689
        pedestrianCrewCase(retailCar, false, during);
}

// OG-686: a traffic car's driver whom the player pulls out (CityPlayback, over a parked retail car of its world): the seat of
// Vehicle::initializeDriver (positionInVehicle(true), show), the thrown-out clip 32 with its root motion, Character::hijacked
// 0x2f64b9 at its end (+188 NULL, collisions back, +260 the car, +236 0x40000000), clip 164 and AIManager::addAI(npc, 9),
// whose EvNPC 22 makes a CivAgressiveController attack the car and a CivPassiveController flee. OG-672: a punch on a car is
// Vehicle::applyDamage(5). `aggressive`: NPC +428 2. `noGround`: no ground under the seat, so SetPhysicInfo's copy of the
// car's triangle is the driver's only one.
void verifyThrownOutDriver(const CityActor& retailCar, bool aggressive, bool noGround)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {};
    world->actors.push_back(std::move(car));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    world->actors.push_back(std::move(player));
    {
        auto& route = world->payphone.emplace();
        route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
        route.weaponMetatypes[50].object.objectFields[0] = 0x3;
        route.handRangeCm = 150; // the Fists record's range
        route.weaponMetatypes[8] = CityWeaponMetatype{"Beretta", 1, 12, 35, 40, 1, "beretta_flash.bdae", false, false,
                                                      2000, 3, 1, "gun_beretta.bdae"};
        route.weaponMetatypes[8].object.objectFields[0] = 0xb;
    }
    auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain(15000, {1, 0, 2, 3, 4, 5, 6, 7}));
    auto playback = std::make_unique<CityPlayback>();
    CityItemDropRecorder drops;
    playback->itemDrops = &drops;
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, *terrain, {}, 0, true);
    for (int i = 0; i < 3; ++i) playback->drive(*world, *terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->physics, "The driver fixture's playback car has no Vehicle.");
    const auto at = playback->vehicle->position;

    auto man = std::make_unique<CityActor>();
    man->name = aggressive ? "GangMafiaA" : "Civilian";
    man->scale = {1, 1, 1};
    man->npcRecord = CityNpcRecord{0x244, {aggressive ? 2 : 0, 1, 26, 1, 0, 0, 100, 1500, 500, 9000000, aggressive ? 1 : 0}};
    for (const auto& [id, name] : cityPedestrianClipNames) man->combatClips.emplace(id, meleeTestClip(id, name));
    for (const auto& [id, name] : cityMeleeClipNames) man->combatClips.emplace(id, meleeTestClip(id, name));
    for (const auto& [id, name] : cityDriverClipNames) {
        auto clip = meleeTestClip(id, name);
        CityAnimationChannel root{};
        root.transform = CityAnimationTransform::translation;
        root.target = "Bip01-node";
        root.clipStartMs = id * 10000;
        root.keys = CityAnimationKeys{{id * 10000, {0, 0, 0, 0}}, {id * 10000 + int32_t(clip.durationMs), {0, 300, 0, 0}}};
        clip.channels.push_back(root);
        man->combatClips.insert_or_assign(id, clip);
    }
    struct Slot {
        CityPlayerPose pose;
        CityPedestrianNpc npc;
    };
    auto slots = std::make_unique<std::array<std::optional<Slot>, 1>>();
    playback->pedestrian = [&](size_t slot) -> CityPlayback::PedestrianSlot {
        auto& s = slots->at(slot);
        if (!s) return {};
        return {&s->pose, &s->npc};
    };
    playback->recordNpcDeath = [](int32_t, bool) {};
    std::int32_t level = 0;
    playback->aiManager()->wantedLevel = [&level]() -> std::int32_t& { return level; };
    playback->aiManager()->processWantedLevel = [] {};
    playback->aiManager()->wanted = [](const RetailAiEvent&) {};
    playback->aiManager()->nativeCops = [] { return std::vector<std::array<float, 3>>{}; };

    auto traffic = std::make_unique<CityVehicleBody>();
    traffic->attach(world->actors[0], *terrain, {at[0], at[1] + 3000, 0}, 0,
                    terrain->groundContact({at[0], at[1] + 3000, 0})->triangle, false);
    auto& v = traffic->physics->vehicle();
    for (int i = 0; i < 3; ++i) playback->drive(*world, *terrain, {0, 0}, 16, false); // the world step poses its scene
    require(!playback->vehicleDriverSlot(v), "OG-686: a car without a driver names one.");
    if (noGround) { // the car keeps its selected triangle, and no ground is within the driver's reach
        auto high = v.getPosition();
        high[2] += 2000;
        v.setPosition(high);
    }
    const auto carPosition = v.getPosition();
    auto& s = slots->at(0).emplace(Slot{CityPlayerPose{{carPosition[0], carPosition[1], 0}, 0},
                                        CityPedestrianNpc::spawned(*man, aggressive ? 57 : 107)});
    if (noGround) s.pose.position[2] = carPosition[2];
    else s.pose.groundTriangle = terrain->groundContact(s.pose.position)->triangle;
    playback->spawnPedestrianBody(*world, *terrain, 0);
    playback->pedestrianInitInVehicle(*world, *terrain, 0, traffic->physics);
    require(playback->vehicleDriverSlot(v) == std::optional<size_t>(0) && s.npc.hidden,
            "OG-686: Vehicle +696 does not name the seated driver's slot.");
    playback->pedestrianPositionInVehicle(0, true);
    playback->pedestrianShow(0);
    const auto frame = traffic->physics->seatFrame(true);
    const auto seat = retailCharacterSeatPosition(true, frame.low, {frame.door[12], frame.door[13], frame.door[14]},
                                                  frame.right, frame.front);
    require(!s.npc.hidden && std::abs(s.pose.position[0] - seat[0]) < 1 && std::abs(s.pose.position[1] - seat[1]) < 1,
            "OG-686: Vehicle::initializeDriver did not show the driver in the left seat.");

    // PlayerTest::updateCarInteraction case 12: the driver's getLeftThrownAnimation.
    auto& m = s.npc.melee;
    playback->pedestrianSetAnimation(0, 32, 1.0f, false, true, false);
    int frames = 0;
    // OG-696: the clip's root motion is the body's velocity, which the world frame after each NPC::Update integrates.
    for (; frames < 200 && !playback->driversHijacked; ++frames) {
        playback->updatePedestrian(*world, *terrain, 0, 16);
        playback->stepCharacterWorld(*world, *terrain, 16, playback->characterWorldFrames(*terrain));
    }
    playback->pedestrianBodyUpdate(0); // the last frame's step
    require(playback->driversHijacked == 1 && m.clock.animation == 164 && !s.npc.inVehicle && !s.npc.vehicle.lock() &&
                (m.movementFlags & 0x40000000u) && !(m.movementFlags & 0x10400u) && m.vehicleTarget == &v,
            "Character::hijacked: clip 164, +188 NULL, +236 0x40000000, +260 the car.");
    if (noGround) {
        require(s.pose.groundTriangle.has_value(), "Character::hijacked: SetPhysicInfo did not copy the car's triangle.");
        require(std::abs(s.pose.position[2]) < 1, "OG-662: a driver pulled out of a car high above the ground stays in the air.");
        playback->releasePedestrianBody(0);
        // The player leaves a car as high: he comes to the ground too and does not wait in PlayerTest +372 8 for good.
        playback->vehicle->position[2] += 2000;
        playback->vehicle->occupied = playback->scriptedVehicleExit = true;
        playback->drive(*world, *terrain, {0, 0}, 16, false);
        require(!playback->vehicle->occupied && !playback->scriptedVehicleExit && std::abs(playback->player->position[2]) < 1,
                "The player's exit from a car high above the ground never starts.");
        return;
    }
    const float travel = std::hypot(s.pose.position[0] - seat[0], s.pose.position[1] - seat[1]);
    require(travel > 290 && travel < 310, "Character::hijacked: the driver does not lie where the clip's root motion ended.");
    require(!playback->pedestrianHasAi(0), "The thrown out driver has a controller before he got up.");
    for (frames = 0; frames < 200 && !playback->pedestrianHasAi(0); ++frames) playback->updatePedestrian(*world, *terrain, 0, 16);
    require(playback->pedestrianAiState(0) == std::optional<uint32_t>(aggressive ? 8 : 5) &&
                !(m.movementFlags & 0x40000000u),
            "The driver got up without AIManager::addAI(npc, 9) and EvNPC 22's state.");
    if (aggressive) {
        // OG-672: within WeaponManager::getWeaponInList(0)'s range NPC::attackTarget 0x2ff5d1 takes the gun out of an
        // armed NPC's hand and punches (an unarmed one runs NPC::goToVehicle, which the port holds: COMBAT.md OG-415).
        s.pose.position = {carPosition[0] + 120, carPosition[1], s.pose.position[2]};
        playback->meleeRealTimeMs += 10000; // past NPC +340 + +344
        require(m.vehicleTarget == &v, "The aggressive driver's NPC::attackTarget lost the car.");
        const auto health = v.state().health;
        for (frames = 0; frames < 3000 && !playback->vehiclePunches; ++frames)
            playback->updatePedestrian(*world, *terrain, 0, 16);
        require(playback->vehiclePunches == 1 && v.state().health == health - 5,
                "OG-672: a punch on a car is not Vehicle::applyDamage(5).");
    }
    // A driven car may be in the air at the press: its Vehicle's pose needs no ground.
    const std::array<float, 3> away{9000000, 9000000, 0};
    CityPlayback other;
    require(!other.spawnVehicle(world->actors[0], *terrain, away, 0) &&
                other.spawnVehicle(world->actors[0], *terrain, away, 0, true),
            "OG-686: CityPlayback::spawnVehicle over an existing Vehicle needs ground, or a new car needs none.");
    // PlayerTest::startDriving's hideMesh 0x300d85: the seated player is drawn in no car (OG-703: a level car neither).
    CitySurface body{0, 3, "", {1, 1, 1, 0}, 0, UINT32_MAX, true};
    other.vehicle->occupied = true;
    world->vehicleSeated = meleeTestClip(36, "seated");
    other.playerTestHideMesh(true);
    const bool levelCar = citySurfaceVisible(body, *world, other);
    other.vehicle->spawnPointCar = true;
    require(!levelCar && !citySurfaceVisible(body, *world, other),
            "OG-686 / OG-703: the seated player is drawn in a SpawnPoint car or in a level car.");
    playback->releasePedestrianBody(0);
    playback.reset();
    std::cout << "OG-686: a pulled out " << (aggressive ? "aggressive" : "passive") << " driver (the seat, clip 32's root motion, "
              << "hijacked, clip 164, controller state " << (aggressive ? "8, a punch on the car" : "5") << ").\n";
}

// OG-487: a car hit on a CityRender fight NPC and on the payphone attacker (ContactListener::Add's characterVehicle NPC
// branch over MeleeNpc: NPC::SetTarget of the car, Character::hitByCar with the NPC's maximum health, NPC::applyDamage
// and notifyAttacked, the clip, NPC::setHitByCar, NPC::die), NPC::Update's down part and 164 get-up for a fight NPC, the
// dead NPC's clip to -1, and the player's own car hit (clip 19, PlayerTest::switchAnim's 17..21 case, the 164 get-up),
// over the retail car's RetailVehicle. Fixtures on the heap.
void verifyFightNpcCarHits(const CityActor& retailCar)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {};
    world->actors.push_back(std::move(car));
    {
        CityActor player{};
        player.name = "Player";
        player.scale = {1, 1, 1};
        player.combatClips = meleeTestClips(); // OG-487: cityMeleeClipNames holds the car-hit clips 17..21
        player.model = armedTestModel();
        player.skins = {armedTestSkin()};
        world->actors.push_back(std::move(player));
    }
    // A guard (NPC +428 5: GuardController, faction 2, weapon 0, maximum health 100, cash 69) and a cop-named one
    // (GetMetatype 48 FatCop: NPC::isCop), each a fight actor (spawnFightOpponent).
    const auto fightActor = [&](const char* name, int32_t metatype) {
        auto& actor = world->actors.emplace_back();
        actor.name = name;
        actor.payphoneOnly = true;
        actor.npcRecord = CityNpcRecord{0x244, {5, 1, 69, 1, 2, 0, 100, 1500, 500, 4000000, 0}};
        actor.npcHealth = 100;
        actor.npcMetatype = metatype;
        actor.combatClips = meleeTestClips();
        actor.model = armedTestModel(); // the skinned box NPC::_detect's ray reads
        actor.skins = {armedTestSkin()};
        actor.scale = {1, 1, 1};
    };
    fightActor("Guard_00", -1);
    fightActor("CopGuard_00", 48);
    fightActor("Sturdy_00", -1);
    // The ranged model's weapon (CityActor::scriptedRangedWeapon: the Beretta), so updateFightNpc reaches that model.
    world->actors.back().scriptedRangedWeapon = CityWeaponMetatype{"Beretta", 1, 12, 35, 40, 1, "beretta_flash.bdae",
                                                                   false, false, 2000, 3, 1, "gun_beretta.bdae"};
    fightActor("Attacker_00", -1);
    world->actors.back().npcRecord->fields[0] = 6; // the payphone attacker's +428 (Loco_00's record: no controller)
    fightActor("Runover_00", -1);
    fightActor("Shooter_00", -1);
    world->actors.back().npcRecord->fields[10] = 1; // NPC +392: the Beretta
    {
        auto& route = world->payphone.emplace();
        route.handRangeCm = 150;
        route.handConeDegrees = 25;
        route.handDamage = 12;
        route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
        route.weaponMetatypes[50].object.objectFields[0] = 0x3;
        route.weaponMetatypes[8] = CityWeaponMetatype{"Beretta", 1, 12, 35, 40, 1, "beretta_flash.bdae", false, false,
                                                      2000, 3, 1, "gun_beretta.bdae"};
        route.weaponMetatypes[8].object.objectFields[0] = 0xb;
        CityNode dummy{};
        dummy.name = "flash_dummy_gun-node";
        dummy.parent = -1;
        dummy.translation = {25, 0, 6.5f};
        dummy.rotation = {0, 0, 0, 1};
        dummy.scale = {1, 1, 1};
        route.weaponModels[8] = {dummy, true};
    }
    for (const auto& actor : world->actors)
        if (actor.payphoneOnly)
            for (const int32_t id : {17, 18, 19, 20, 21})
                require(actor.combatClips.count(id) == 1, "A fight actor lacks a Character::hitByCar clip.");
    auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain());
    auto playback = std::make_unique<CityPlayback>();
    CityItemDropRecorder drops; // OG-490: NPC::die's Item::drop and the puddle
    playback->itemDrops = &drops;
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, *terrain, {}, 0, true);
    for (int i = 0; i < 3; ++i) playback->drive(*world, *terrain, {0, 1}, 16, false);
    require(playback->vehicle && playback->vehicle->physics && playback->vehicle->occupied,
            "The fight-NPC fixture car has no Vehicle.");
    RetailVehicle& vehicle = playback->vehicle->physics->vehicle();
    int ranOver = 0;
    playback->recordRanOverPed = [&] { ++ranOver; };
    std::vector<std::pair<int32_t, bool>> deaths;
    playback->recordNpcDeath = [&](int32_t category, bool cop) { deaths.emplace_back(category, cop); };
    std::vector<int32_t> playerEvents;
    playback->playerEvent = [&](int32_t state) { playerEvents.push_back(state); };
    const auto place = [&](const char* name, std::array<float, 3> at, bool attacking = false) {
        playback->spawnFightOpponent(*world, *terrain, CityCinematicPlacement{0, name, at, {0, 0, 0}, true}, attacking);
        playback->prepareCharacterBodies(*world, *terrain);
        auto* body = playback->characterBody(name);
        require(body && body->host() && !body->player(), "A spawned fight NPC has no body.");
        return body;
    };
    const auto step = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) playback->updateLocoFight(*world, *terrain, 16);
    };

    // The player's held car is the player to MeleeNpc: ContactListener::Add's NPC::SetTarget of it names "Player".
    auto* guardBody = place("Guard_00", {1000, 500, 0});
    auto& guard = playback->locoOpponents.at("Guard_00");
    require(playback->fightAiState("Guard_00") == std::optional<uint32_t>(3), "The guard's GuardController is not in 3.");
    guardBody->host()->setTarget(vehicle);
    require(guard.melee.target == std::optional<std::string>("Player") && !guard.melee.vehicleTarget,
            "NPC::SetTarget of the player's held car did not name the player.");
    // A car the player does not hold (PlayerTest::getVehicle NULL): +260 is the Vehicle, with its maximum health.
    // OG-635: CityPlayback::playerSeatedInHeldCar is the occupancy with PlayerTest::getVehicle non-NULL.
    require(playback->vehicle->occupied && playback->playerSeatedInHeldCar(), "OG-635: the seated player's held car.");
    playback->playerHoldsCar = [] { return true; };
    playback->vehicle->occupied = false;
    require(!playback->playerSeatedInHeldCar(), "OG-635: getVehicle without the seat is no seated car.");
    playback->vehicle->occupied = true;
    require(playback->playerSeatedInHeldCar(), "OG-635: the seat with getVehicle non-NULL.");
    playback->playerHoldsCar = [] { return false; };
    require(!playback->playerSeatedInHeldCar(), "OG-635: the seat with getVehicle NULL must read as on foot.");
    guardBody->host()->setTarget(vehicle);
    require(guard.melee.vehicleTarget == &vehicle && !guard.melee.target &&
                guard.melee.vehicleTargetMaxHealth == vehicle.getMaxHealth(),
            "NPC::SetTarget of a car did not store the Vehicle.");
    // Character::hitByCar under 50 km/h: getMaxHealth is the record's 100, NPC::applyDamage(29) (+4 bit 2) and
    // NPC::notifyAttacked (SetTarget(car), EvNPC 9: the GuardController's 3 -> 8, NPC::attackTarget(car)), clip 19,
    // NPC::setHitByCar(true) (+356 0x400, recordRanOverPed). No draw for a non-cop.
    // (+260 back to the player first, so the car in +260 afterwards is NPC::notifyAttacked's SetTarget.)
    guard.melee.vehicleTarget = nullptr;
    guard.melee.vehicleTargetMaxHealth = 0;
    guard.melee.target = "Player";
    const auto seed = random48->state();
    guardBody->host()->hitByCar(1, 30, vehicle);
    require(guard.health == 71 && guard.melee.clock.animation == 19 && (guard.melee.flags356 & 0x400u) &&
                guard.melee.vehicleTarget == &vehicle && !guard.melee.target &&
                guard.melee.vehicleTargetMaxHealth == vehicle.getMaxHealth() && ranOver == 1 &&
                random48->state() == seed &&
                playback->fightNpcCarHits == 1 && playback->characterCarHits == 1 && playback->fightNpcDeaths == 0 &&
                playback->fightAiState("Guard_00") == std::optional<uint32_t>(8) && deaths.empty() &&
                cityCarHitClipShown(guard.health, guard.melee),
            "The car hit on a fight NPC: damage 29, clip 19, +356 0x400, recordRanOverPed, EvNPC 9 (GuardController 8).");
    // NPC::Update: the 19 clip (600 ms) with no AI part, then Character::switchAnimation's 17..21 (collisions removed,
    // -1), down 2999 ms, the 164 get-up (700 ms), whose end is switchCombatAnimation's: idle, resetCollisions,
    // setHitByCar(false) (EvNPC 21, +356 0x400 cleared).
    {
        int frames = 0;
        while (guard.melee.clock.animation == 19 && frames < 100) {
            step(1);
            ++frames;
        }
        require(frames == 38 && guard.melee.clock.animation == -1 && guard.melee.lastAnimation == 19 &&
                    guardBody->collisionsRemoved() && cityMeleeClip(world->actors[2], guard.melee).first ==
                                                          &world->actors[2].combatClips.at(19),
                "The fight NPC's 19 clip did not end in -1 with its collisions removed (the held clip shown).");
        const int down = frames;
        while (guard.melee.clock.animation == -1 && frames < 400) {
            step(1);
            ++frames;
        }
        require(frames - down == 188 && guard.melee.clock.animation == 164 && guard.health == 71,
                "The down fight NPC did not start the 164 get-up past 2999 ms.");
        const int getUp = frames;
        while (guard.melee.clock.animation == 164 && frames < 600) {
            step(1);
            ++frames;
        }
        require(frames - getUp == 43 && !(guard.melee.flags356 & 0x400u) && !guardBody->collisionsRemoved() &&
                    playback->fightNpcGetUps == 1 && !cityCarHitClipShown(guard.health, guard.melee),
                "The fight NPC's 164 end did not reset its collisions and clear +356 0x400.");
        // EvNPC 21: GuardController::onEvent's SetTarget(ridingTarget): PlayerTest::getVehicle is NULL here (the
        // player holds no car), so GetPlayer(). NPC::attackCurrentTarget of the seated player (Fists:
        // NPC::goToVehicle, which holds) runs on.
        require(guard.melee.target == std::optional<std::string>("Player") && !guard.melee.vehicleTarget,
                "The 164 end's EvNPC 21 did not retarget the player (GuardController 21).");
        const auto at = guard.pose.position;
        step(30);
        require(guard.health == 71 && guard.pose.position == at && guard.melee.target == std::optional<std::string>("Player"),
                "The fight NPC did not hold (NPC::goToVehicle) after its get-up.");
    }
    // Character::hitByCar at 50 km/h or more: the whole maximum (health held at 0), NPC::die(false) (Character::die:
    // +236 0x4000, recordDeath (+428 5, isCop of metatype -1: false), EvNPCDeath (the controller goes), EvNPC 14, the
    // cash drop), NPC::setHitByCar. PlayerTest::onObjectKilled is ContactListener::Add's (killedByPlayerVehicle).
    guardBody->host()->hitByCar(1, 80, vehicle);
    require(guard.health == 0 && (guard.melee.movementFlags & 0x4000u) && guard.melee.clock.animation == 19 &&
                playback->fightNpcDeaths == 1 && deaths == std::vector<std::pair<int32_t, bool>>{{5, false}} &&
                !playback->fightAiState("Guard_00") && drops.drops.size() == 1 &&
                drops.drops[0].metatype == 16 && drops.drops[0].amount == 69 &&
                ranOver == 2 && cityCarHitClipShown(guard.health, guard.melee),
            "A fight NPC a car killed: NPC::die(false) (0x4000, recordDeath, EvNPCDeath, the cash), setHitByCar.");
    {
        // NPC +428 5: no kill line and no draw (retailPlayerOnKilledNpc's default); +4 without 0x80: EvPlayer(22) state 1.
        const auto before = random48->state();
        playback->meleeSounds.clear(); // the guard's combat SFX before (NPC::triggerCombatSFX)
        guardBody->host()->killedByPlayerVehicle();
        require(playback->meleeSounds.empty() && playerEvents == std::vector<int32_t>{1} && random48->state() == before,
                "PlayerTest::onObjectKilled of the killed fight NPC.");
    }
    // The dead NPC's NPC::Update: its clip at speed 2 (300 ms) to -1 (the held clip drawn over the defeat clip).
    {
        const auto defeat = guard.defeatMs;
        int frames = 0;
        while (guard.melee.clock.animation == 19 && frames < 100) {
            step(1);
            ++frames;
        }
        require(frames == 19 && guard.melee.clock.animation == -1 && guard.melee.lastAnimation == 19 &&
                    guard.defeatMs > defeat && !playback->characterBody("Guard_00"),
                "The killed fight NPC's clip did not end at speed 2 (its body released at the death).");
        step(200);
        require(guard.melee.clock.animation == -1 && guard.health == 0, "The dead fight NPC animated again.");
    }

    // A cop-named fight NPC: NPC::SetTarget's first target draws the alert line; recordDeath asks NPC::isCop (+428 5).
    auto* copBody = place("CopGuard_00", {-1000, 500, 0});
    auto& cop = playback->locoOpponents.at("CopGuard_00");
    // (Its GuardController's state 3 entry already set GetPlayer(): +260 cleared here for a first target.)
    require(cop.melee.target == std::optional<std::string>("Player"), "GuardController 3's SetTarget(Player).");
    cop.melee.target.reset();
    auto expected = std::make_unique<RetailRandom48>();
    random48->srand48(442);
    expected->srand48(442);
    const auto alert = expected->lrand48() % 5;
    playback->meleeSounds.clear();
    copBody->host()->setTarget(vehicle);
    const std::vector<int32_t> alertSound =
        alert == 2 ? std::vector<int32_t>{79} : alert == 4 ? std::vector<int32_t>{64} : alert == 0 ? std::vector<int32_t>{97}
                                                                                                : std::vector<int32_t>{};
    require(cop.melee.vehicleTarget == &vehicle && playback->meleeSounds == alertSound &&
                random48->state() == expected->state(),
            "A cop-named fight NPC's first SetTarget did not draw its alert line.");
    playback->meleeSounds.clear();
    copBody->host()->hitByCar(3, 80, vehicle);
    require(cop.health == 0 && cop.melee.clock.animation == 17 && deaths.back() == std::pair<int32_t, bool>{5, true},
            "A cop-named fight NPC a car killed: clip 17, recordDeath(5, isCop).");
    // NPC::applyDamage without +4 bit 2: no damage, no notifyAttacked; clip and setHitByCar remain.
    playback->clearFightOpponents();
    auto* sturdyBody = place("Sturdy_00", {1000, 500, 0});
    auto& sturdy = playback->locoOpponents.at("Sturdy_00");
    sturdy.melee.flags4 &= ~4u;
    sturdy.melee.target.reset();
    sturdyBody->host()->hitByCar(6, 30, vehicle);
    require(sturdy.health == 100 && sturdy.melee.clock.animation == 20 && (sturdy.melee.flags356 & 0x400u) &&
                !sturdy.melee.vehicleTarget && playback->fightAiState("Sturdy_00") == std::optional<uint32_t>(3),
            "NPC::applyDamage without +4 bit 2 applied damage or notified.");
    // A ranged-model fight NPC's car hit: the down part runs (NPC::Update returns before its AI part while +356 0x400).
    sturdy.rangedTarget = "Player";
    step(38);
    require(sturdy.melee.clock.animation == -1 && sturdy.melee.lastAnimation == 20,
            "A ranged-model fight NPC's car-hit clip did not run in NPC::Update.");
    playback->clearFightOpponents();

    // The whole path: the seated car driven into a fight NPC's body at 30..45 km/h (ContactListener::Add's
    // characterVehicle through the world's contact), then NPC::Update's down part over the +196 car: moved under it, the
    // NPC stays down, and one NPC::Update past 999 ms applies NPC::applyDamage(29) of the car (notifyAttacked).
    {
        float speed = 0;
        for (int frame = 0; frame < 600 && speed < 30; ++frame) {
            playback->drive(*world, *terrain, {0, 1}, 16, false);
            speed = vehicle.getSpeedKmh();
        }
        require(speed >= 30 && speed < 45, "The fixture car did not reach 30..45 km/h.");
        const auto from = playback->vehicle->position;
        playback->drive(*world, *terrain, {0, 0}, 16, false);
        const auto to = playback->vehicle->position;
        const float travel = std::hypot(to[0] - from[0], to[1] - from[1]);
        require(travel > 0, "The fixture car did not move.");
        auto* runBody = place("Runover_00", {to[0] + (to[0] - from[0]) / travel * 400,
                                             to[1] + (to[1] - from[1]) / travel * 400, 0});
        auto& runover = playback->locoOpponents.at("Runover_00");
        const auto hits = playback->fightNpcCarHits;
        for (int frame = 0; frame < 120 && playback->fightNpcCarHits == hits; ++frame)
            playback->drive(*world, *terrain, {0, 0}, 16, false);
        require(playback->fightNpcCarHits == hits + 1 && runover.health == 71 && (runover.melee.flags356 & 0x400u) &&
                    runover.melee.vehicleTarget == &vehicle && runover.melee.clock.animation >= 17 &&
                    runover.melee.clock.animation <= 21 && runBody->hitByVehicle() &&
                    runBody->lastHitVehicle() == &vehicle,
                "The car driven into a fight NPC did not hit it through ContactListener::Add's NPC branch.");
        for (int frame = 0; frame < 100 && runover.melee.clock.animation != -1; ++frame) step(1);
        require(runover.melee.clock.animation == -1, "The run-over fight NPC's clip did not end.");
        runBody->place({playback->vehicle->position[0], playback->vehicle->position[1], 0});
        runover.pose.position = {playback->vehicle->position[0], playback->vehicle->position[1], 0};
        for (int frame = 0; frame < 300; ++frame) {
            step(1);
            require(runover.melee.clock.animation == -1 && runover.health == 71 && runover.melee.downMs == 0,
                    "Under its car the fight NPC got up or took damage over 16 ms frames.");
        }
        playback->updateLocoFight(*world, *terrain, 1000);
        require(runover.health == 42 && runover.melee.vehicleTarget == &vehicle,
                "One NPC::Update past 999 ms under the car did not apply its 29 damage (notifyAttacked).");
        // OG-617: Vehicle::cleanTargets 0x30a491 of this car (a despawn's: CityPlayback::cleanVehicleTargets) over list
        // 0. The run-over NPC (a list-0 fight opponent): +260 NPC::SetTarget(NULL) (no alert line, +356 & 0x2800
        // cleared, 0x400 kept), +196 cleared. The payphone attacker's words outside list 0 (no ActorAttack issued) stay.
        // Every Vehicle's +0x8c naming the car is cleared. The harness stores (+356 0x2800, the attacker's +260, the
        // car's +0x8c) are labelled. The NPC is still down under the car, so the steps below (away from the car: +196
        // NULL, the 2999 ms count, the get-up) take the same branch as with the word set.
        {
            require(runBody->hitByVehicle() && runBody->lastHitVehicle() == &vehicle && !playback->payphoneAttack,
                    "OG-617: the run-over fight NPC's +196 does not name the car before its cleanTargets.");
            runover.melee.flags356 |= 0x2800u;               // harness store: NPC::goToVehicle's bits
            playback->payphoneMelee.vehicleTarget = &vehicle; // harness store: a +260 outside list 0
            vehicle.setAiTarget(&vehicle);                    // harness store: a +0x8c naming the car
            const auto og617Sounds = playback->meleeSounds;
            const auto og617Seed = random48->state();
            playback->cleanVehicleTargets(*world, *terrain, vehicle, {});
            require(!runover.melee.vehicleTarget && !runover.melee.target && runover.melee.vehicleTargetMaxHealth == 0 &&
                        !(runover.melee.flags356 & 0x2800u) && (runover.melee.flags356 & 0x400u) &&
                        !runBody->hitByVehicle() && playback->payphoneMelee.vehicleTarget == &vehicle &&
                        !vehicle.aiTarget() && playback->meleeSounds == og617Sounds && random48->state() == og617Seed,
                    "OG-617: Vehicle::cleanTargets: +260 SetTarget(NULL), +196 NULL, +0x8c NULL; out of list 0 kept.");
            playback->payphoneMelee.vehicleTarget = nullptr;
            // OnDespawn's Player rows: +0xc8 not naming the car is left; +0x108 naming it has no CityRender receiver.
            playback->cleanPlayerVehicleRows(vehicle);
            playback->playerCombat.vehicleTarget = &vehicle; // harness store
            bool stopped = false;
            try {
                playback->cleanPlayerVehicleRows(vehicle);
            } catch (const std::logic_error& error) {
                stopped = std::string(error.what()).find("OG-617") != std::string::npos;
            }
            playback->playerCombat.vehicleTarget = nullptr;
            require(stopped, "OG-617: Vehicle::OnDespawn's +0x108 row of a player naming the car did not stop.");
        }
        // Away from the car: +196 cleared, the 2999 ms count, the get-up.
        runBody->place({runover.pose.position[0] + 3000, runover.pose.position[1], 0});
        runover.pose.position[0] += 3000;
        step(1);
        require(!runBody->hitByVehicle(), "Away from its car the down fight NPC's +196 was not cleared.");
        for (int frame = 0; frame < 400 && runover.melee.clock.animation == -1; ++frame) step(1);
        require(runover.melee.clock.animation == 164, "Away from its car the fight NPC did not get up.");
    }
    playback->clearFightOpponents();

    // An armed fight NPC attacking the seated player (ActorAttack: NPC::attackTarget(Player)): Character::shoot's LevelObject::CastRay meets the car's body in
    // PhysicAttributes::s_world (its owner: PlayerTest::getVehicle's identity), so the hit is the player's vehicle:
    // Vehicle::shooted (alive: Vehicle::applyDamage of the Beretta's 40 on the CityPlayback car).
    {
        const auto at = playback->vehicle->position;
        const float yaw = playback->vehicle->yaw * 3.14159265f / 180.f;
        const std::array<float, 2> front{std::sin(yaw), -std::cos(yaw)};
        // OG-635: PlayerTest::getVehicle is the car again (the Guard_00 block above bound it to NULL).
        playback->playerHoldsCar = [] { return true; };
        place("Shooter_00", {at[0] + front[0] * 900, at[1] + front[1] * 900, 0}, true); // ActorAttack(Player)
        auto& shooter = playback->locoOpponents.at("Shooter_00");
        // The seated player's body stays where the seat began (PlayerTest::UpdateSceneNode skipped while seated): the
        // harness moves it and the pose out of the line of fire, so the ray's nearest hit is the car.
        playback->player->position = {5000, 5000, 0};
        playback->characterBody("Player")->place({5000, 5000, 0});
        shooter.pose.yaw = playback->vehicle->yaw + 180;
        const auto health = playback->vehicle->health;
        int frames = 0;
        for (; frames < 2000 && playback->vehicle->health == health; ++frames) step(1);
        require(playback->vehicle->health == health - 40 && playback->playerHealth == 300,
                "The armed guard's shot did not meet the player's car (Vehicle::shooted of the CityPlayback car).");
    }
    playback->clearFightOpponents();

    // The payphone attacker: the same NPC branch over the payphone words; killed, NPC::Update goes on over its clip.
    playback->payphoneAttack = CityActorAttack{"Attacker_00", "Player"};
    playback->payphonePursuer = CityPlayerPose{{1000, -500, 0}, 0};
    playback->payphoneOpponentHealth = 100;
    playback->payphoneMelee.flags4 = 0x244;
    playback->payphoneMelee.attackIssued = true;
    playback->prepareCharacterBodies(*world, *terrain);
    auto* attackerBody = playback->characterBody("payphone:Attacker_00");
    require(attackerBody && attackerBody->host(), "The payphone attacker has no body.");
    attackerBody->host()->hitByCar(2, 80, vehicle);
    require(playback->payphoneOpponentHealth == 0 && playback->payphoneMelee.clock.animation == 18 &&
                (playback->payphoneMelee.movementFlags & 0x4000u) && (playback->payphoneMelee.flags356 & 0x400u) &&
                playback->fightNpcDeaths == 3,
            "The payphone attacker a car killed: clip 18, NPC::die(false), setHitByCar.");
    for (int frame = 0; frame < 19; ++frame)
        playback->updateFightNpc(*world, *terrain, 16, {0, CityListZeroObject::Kind::payphoneAttacker, 0});
    require(playback->payphoneMelee.clock.animation == -1 && playback->payphoneDefeatMs > 0 &&
                cityCarHitClipShown(playback->payphoneOpponentHealth, playback->payphoneMelee),
            "The killed payphone attacker's NPC::Update did not run its clip to -1.");
    playback->payphoneAttack.reset();
    playback->payphonePursuer.reset();

    // The player's own car hit (on foot): Character::hitByCar's player branch (max / 3 x 0.29999998 = 89, clip 19,
    // +384, the line), then PlayerTest::switchAnim's 17..21 case at the clip's end (setAnimation(-1), +236 &= ~0x200)
    // and PlayerTest::Update's -1 get-up 164, whose end unlocks the controls and clears +384.
    playback->vehicle->occupied = false; // the harness shortcut: the player out of the car
    playback->prepareCharacterBodies(*world, *terrain);
    auto* playerBody = playback->characterBody("Player");
    require(playerBody && playerBody->host() && playerBody->player(), "The player on foot has no body.");
    playback->playerCombat.movementFlags |= 0x200u;
    playerBody->host()->lockPlayerControls();
    playerBody->host()->hitByCar(0, 30, vehicle);
    require(playback->playerHealth == 300 - 29 && playback->playerCombat.clock.animation == 19 &&
                playback->playerHitByCar && playback->controlLockWord,
            "The player's car hit: damage 29 (armour skipped), clip 19, +384.");
    {
        int frames = 0;
        while (playback->playerCombat.clock.animation == 19 && frames < 100) {
            playback->updateLocoFight(*world, *terrain, 16);
            ++frames;
        }
        require(frames == 38 && playback->playerCombat.clock.animation == 164 &&
                    !(playback->playerCombat.movementFlags & 0x200u),
                "PlayerTest::switchAnim's 17..21 case and PlayerTest::Update's -1 get-up did not follow the clip.");
        while (playback->playerCombat.clock.animation == 164 && frames < 200) {
            playback->updateLocoFight(*world, *terrain, 16);
            ++frames;
        }
        require(!playback->playerHitByCar && !playback->controlLockWord && playback->playerCombat.clock.animation != 164,
                "The player's 164 end did not clear +384 and unlock the controls.");
    }
    playback.reset();
    std::cout << "OG-487: car hits on a fight NPC, a cop-named one and the payphone attacker (SetTarget of the car, "
                 "Character::hitByCar, NPC::die, the down part and 164 get-up, the dead clip), and the player's clip 19.\n";
}

// OG-646: what a script and the mission conditions read of the Player's position over the CityPlayback car: StayWithin
// (0x338232..0x338294: +0xf0 0x400 and getVehicle), StayBetween (0x337dda..0x337e04: getVehicle only), and MoveTo (24) of
// the Player through CityPlayback's own hooks: seated, on foot far away, and on foot where he stands (the in-place turn
// PlayerTest::Update steps at 0x304eec). Fixtures on the heap.
void verifyPlayerScriptPosition(const CityActor& retailCar)
{
    auto world = std::make_unique<CityOpening>();
    world->checkpoint.emplace();
    world->vehicleActor = 0;
    world->followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world->cameras.push_back({initial, initial, 0, 0});
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {};
    const std::string carName = car.name;
    world->actors.push_back(std::move(car));
    CityActor actor{};
    actor.name = "Player";
    actor.scale = {1, 1, 1};
    actor.combatClips = meleeTestClips();
    actor.combatClips.emplace(201, meleeTestClip(201, "move_turn"));
    world->actors.push_back(std::move(actor));
    {
        auto& route = world->payphone.emplace();
        route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
        route.weaponMetatypes[50].object.objectFields[0] = 0x3;
    }
    auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain());
    auto playback = std::make_unique<CityPlayback>();
    auto random48 = std::make_unique<RetailRandom48>();
    playback->random48 = random48.get();
    playback->player = CityPlayerPose{{100, 0, 0}, 0};
    playback->playerMoveOnClock = true;
    playback->timeAfterCheckpointMs = 0;
    playback->drive(*world, *terrain, {}, 0, true);
    require(playback->vehicle && playback->vehicle->occupied, "The OG-646 fixture's player is not seated.");
    const std::array<float, 3> own{5000, 4000, 0};
    playback->player->position = own;
    const auto at = playback->vehicle->position;

    // The conditions' positions. A StayWithin of the car runs out of its 10 seconds only when it is measured from the
    // Player's own position, 64 m away.
    const auto measured = [&](const char* name, bool within, bool between) {
        const auto frame = playback->missionConditionFrame(*world);
        require(frame.stayWithinPosition == std::optional(within ? at : own),
                (std::string("OG-646: MissionConditionStayWithin's position, ") + name).c_str());
        require(frame.playerPosition == (between ? at : own),
                (std::string("OG-646: MissionConditionStayBetween's position, ") + name).c_str());
        RetailMissionConditions conditions;
        require(conditions.add(RetailStayWithin(1000, 7), carName), "OG-646: StayWithin was not registered.");
        RetailMissionConditionSlots slots(conditions);
        slots.setFrame(frame);
        require(slots.evaluate(0, 10000) == within,
                (std::string("OG-646: MissionConditionStayWithin::evaluate, ") + name).c_str());
    };
    measured("a seated player without a native PlayerTest", true, true);
    bool flag = true, holds = true;
    playback->playerInVehicleFlag = [&flag] { return flag; };
    playback->playerHoldsCar = [&holds] { return holds; };
    measured("seated", true, true);
    holds = false;
    measured("seated, getVehicle NULL", false, false);
    flag = false;
    holds = true;
    measured("the exit clip (0x400 clear, the vehicle word and the occupancy still set)", false, true);
    holds = false;
    measured("on foot beside an occupied car", false, false);
    playback->vehicle->occupied = false;
    playback->playerInVehicleFlag = {};
    playback->playerHoldsCar = {};
    measured("on foot without a native PlayerTest", false, false);

    // MoveTo (24) of the Player.
    RetailScriptTransformations transformations;
    RetailScriptObjectIndex index;
    index.category.fill(-1);
    index.category[0] = 10;
    const auto place = [&](const char* name, std::array<float, 3> position, float yaw) {
        CityCinematicPlacement target{};
        target.actor = name;
        target.position = position;
        target.rotationDegrees = {0, 0, yaw};
        target.playerTeleport = true;
        transformations.emplace(name, target);
        RetailScriptObjectRecord record;
        record.tag = 10;
        record.metatype = 0;
        record.position = position;
        index.objects.emplace(name, record);
    };
    place("Here", {own[0] + 6, own[1] - 8, 0}, 90);
    place("Far", {0, 9000, 0}, 0);
    {
        // A name the index knows and the Transformations do not (a camera record): no GetFront, no teleport.
        RetailScriptObjectRecord record;
        record.tag = 7;
        record.metatype = 0;
        record.position = own;
        index.objects.emplace("Camera", record);
    }
    std::string seat, teleported;
    const auto moveTo = [&](const char* marker) {
        teleported.clear();
        RetailTravelHooks travel;
        travel.objects = &index;
        travel.occupiedVehicle = [&]() -> std::string_view { return seat; };
        travel.objectPosition = [&](std::string_view name) { return playback->scriptObjectPosition(*world, name); };
        playback->bindPlayerScriptMove(travel, *world, *terrain, transformations,
                                       [&](const CityCinematicPlacement& target) { teleported = target.actor; });
        auto payload = scriptText(marker);
        const auto name = scriptText("Player");
        payload.insert(payload.end(), name.begin(), name.end());
        RetailScriptExecution script({{{24, std::move(payload)}}});
        script.unlock(0, 0, 0);
        script.execute(0, 16, 0, [](const CityScriptCommand&, int32_t) { return false; }, [] {}, [] {}, false, &travel);
        require(script.state(0) == RetailScriptState::locked, "OG-646: MoveTo(Player) did not complete.");
    };
    seat = carName;
    playback->vehicle->occupied = true;
    moveTo("Far");
    require(teleported == "Far" && !playback->playerTurn.turning, "OG-646: MoveTo of the seated Player.");
    moveTo("Here");
    require(teleported == "Here" && !playback->playerTurn.turning, "OG-646: MoveTo of the seated Player within 10 cm.");
    seat.clear();
    playback->vehicle->occupied = false;
    moveTo("Far");
    require(teleported == "Far" && !playback->playerTurn.turning, "OG-646: MoveTo of the Player on foot.");

    playback->updatePlayerTurn(*world, *terrain); // no turn: nothing
    moveTo("Here"); // 10 cm exactly
    auto& turn = playback->playerTurn;
    auto& clock = playback->playerCombat.clock;
    require(teleported.empty() && turn.turning && turn.speed == 8 && clock.animation == 201 && clock.loop,
            "OG-646: MoveTo within 10 cm did not start the turn (Character::startTurn(8), clip 201 looping).");
    // Transformation::GetFront of the 90 degree marker is the front of the Player whom teleportTo leaves there: the pose
    // yaw -90, (-1, 0, 0) (OG-659). The direction is its negation.
    const std::array<float, 3> front{-1, 0, 0};
    require(std::abs(turn.direction[0] - 1) < 1e-5f && std::abs(turn.direction[1]) < 1e-5f && turn.direction[2] == 0,
            "OG-646: MoveTo's turn direction is not the marker's GetFront negated.");
    const auto facing = [&] {
        const float yaw = playback->player->yaw * 0.017453292f;
        return std::sin(yaw) * front[0] - std::cos(yaw) * front[1];
    };
    require(std::abs(facing()) < 1e-3f, "OG-646: the turn's fixture starts a quarter turn away.");
    const float startYaw = playback->player->yaw;
    int steps = 0;
    float last = facing();
    for (; turn.turning && steps < 100; ++steps) {
        playback->updatePlayerTurn(*world, *terrain);
        require(!turn.turning || facing() > last, "OG-646: Character::turnToward turned away from the marker's front.");
        last = facing();
    }
    // Eight degrees each Update. The test reads the front from before the step, so the step after dot > 0.99 (88 degrees,
    // the twelfth's start) still turns: twelve steps, 96 degrees.
    require(steps == 12 && std::abs(facing() - std::cos(6 * 0.017453292f)) < 1e-3f,
            ("OG-646: the turn took " + std::to_string(steps) + " Updates.").c_str());
    require(startYaw == 0 && std::abs(playback->player->yaw + 96) < 1e-2f,
            "OG-646: the turn does not end at the yaw a teleport to the marker gives (-90), within one step.");
    require(turn.direction == std::array<float, 3>{} && clock.animation == 165 && !clock.loop &&
                playback->player->position == own,
            "OG-646: the turn's end (clip 165, +0x110 cleared, no movement).");
    // Character::startTurn with a zero direction changes nothing (0x2f17ce).
    playback->playerStartTurn(*world, *terrain, 8);
    require(!turn.turning && clock.animation == 165, "OG-646: startTurn without a direction.");
    for (const char* callee : {"LevelObject::GetFront 0x0031782d", "ScriptManager::moveObject 0x0033f0f9"}) {
        bool stopped = false;
        try {
            moveTo("Camera");
        } catch (const RetailScriptError& error) {
            stopped = std::string(error.what()).find(callee) != std::string::npos;
        }
        require(stopped, (std::string("OG-646: a target that is not a Transformation did not stop at ") + callee).c_str());
        seat = carName; // the second pass: seated, so moveObject
    }
    playback.reset();
    std::cout << "OG-646: the mission conditions' player positions and MoveTo of the Player (seated, on foot, in place: a "
                 "quarter turn in "
              << steps << " Updates).\n";
}

// OG-419: the deepest Box2D 2.0.1 narrow-phase separation between the chassis' solid shapes and the static bodies of its
// world, by the b2Collide* functions b2Contact::Evaluate runs, at the bodies' current transforms.
// OG-587: `every`, when given, also receives each static shape's deepest point (one entry per overlapping shape pair).
CityStaticOverlap cityStaticOverlap(b2Body& chassis, std::vector<CityStaticOverlap>* every)
{
    CityStaticOverlap deepest;
    auto* world = chassis.GetWorld();
    for (auto* shape = chassis.GetShapeList(); shape; shape = shape->GetNext()) {
        if (shape->IsSensor()) continue;
        b2AABB box;
        shape->ComputeAABB(&box, chassis.GetXForm());
        std::array<b2Shape*, 256> found{};
        const auto count = world->Query(box, found.data(), static_cast<int32>(found.size()));
        require(count < static_cast<int32>(found.size()), "OG-419: the static overlap query overflowed.");
        for (int32 i = 0; i < count; ++i) {
            auto* other = found[static_cast<size_t>(i)];
            if (other->IsSensor() || !other->GetBody()->IsStatic()) continue;
            // A CreateStaticBodies Plane or Jump (category 1) or a PhysicAttributes local cliff (category 0): polygons.
            require(other->GetType() == e_polygonShape, "OG-419: a static shape that is no polygon.");
            const auto* polygon = static_cast<const b2PolygonShape*>(other);
            b2Manifold manifold{};
            if (shape->GetType() == e_polygonShape)
                b2CollidePolygons(&manifold, static_cast<const b2PolygonShape*>(shape), chassis.GetXForm(), polygon,
                                  other->GetBody()->GetXForm());
            else
                b2CollidePolygonAndCircle(&manifold, polygon, other->GetBody()->GetXForm(),
                                          static_cast<const b2CircleShape*>(shape), chassis.GetXForm());
            CityStaticOverlap pair;
            for (int32 p = 0; p < manifold.pointCount; ++p) {
                const float cm = manifold.points[p].separation * 100.f;
                if (cm >= pair.separationCm) continue;
                const auto* data = static_cast<const RetailPhysicsBodyData*>(other->GetBody()->GetUserData());
                require(data != nullptr, "OG-419: a static body without its Box2DUserInfo.");
                const auto& at = other->GetBody()->GetPosition();
                const bool rectangle = at.x > -450.f && at.x < -405.f && at.y > -560.f && at.y < -420.f;
                const auto category = other->GetFilterData().categoryBits;
                const auto& h = data->heightsCm;
                const RetailPhysicsZBounds filter =
                    data->jumpSurface
                        ? RetailPhysicsZBounds{std::min({h[0], h[1], h[2], h[3]}), std::max({h[0], h[1], h[2], h[3]})}
                        : RetailPhysicsZBounds{category == 0 || rectangle ? h[0] : -999999.f, h[1]};
                pair = {cm, category, data->jumpSurface, other->GetFilterData().groupIndex,
                        shape->GetFilterData().groupIndex, {h[0], h[1]}, {at.x, at.y}, filter};
            }
            if (pair.separationCm == std::numeric_limits<float>::infinity()) continue;
            if (every) every->push_back(pair);
            if (pair.separationCm < deepest.separationCm) deepest = pair;
        }
    }
    return deepest;
}

RetailPhysicsZBounds cityHullFilterBox(b2Body& chassis)
{
    const auto* data = static_cast<const RetailPhysicsBodyData*>(chassis.GetUserData());
    require(data && data->liveNode, "OG-419: the chassis has no live ContactFilter node (Box2DUserInfo +4).");
    return data->liveNode->transformedBoundingBoxCm();
}

// OG-419: a SpawnPoint car whose body starts inside a static Plane (GS3DStuff::CreateStaticBodies 0x2ddf79's
// polygon). Nothing in CityRender moves it: the original's Box2D 2.0.1 does, when it has a contact.
//  - SpawnPoint::spawn 0x3067d5 places the car with SetRotation (vt+0x48) and SetPosition (vt+0x40).
//    Vehicle::SetPosition 0x30bc4d is LevelObject::SetPosition (the root's setPosition and its own
//    updateAbsolutePosition), b2Body::SetXForm 0x3f0cd9 (which ends in b2BroadPhase::Commit 0x3f131c: the new pairs
//    reach b2ContactManager::PairAdded 0x3f46d9 at once), ResetBodyPosition and b2World::Refilter of each shape.
//    Vehicle::CreateBody 0x30fac9's b2BodyDef is the default one (allowSleep 1, isSleeping 0 at +0x28 / +0x29): the
//    body is awake.
//  - PairAdded asks ContactFilter::ShouldCollide 0x31dc7d once. Its vertical test reads the hull's skin node box
//    (getTransformedBoundingBox 0x307fc5: the cached absolute, which only the scene root walk of Application::_Draw
//    moves). At the spawn that absolute is still the load pose's. A refused pair is m_nullContact: Box2D 2.0.1 does not
//    ask again while the proxies overlap (only Refilter or a new proxy does), so the car stays inside.
//  - An accepted pair is solved: b2Island::Solve 0x3f82a9 runs b2ContactSolver::SolvePositionConstraints 0x3f5519 with
//    b2_contactBaumgarte 0.2 (0x3f85ec) in each of b2World::Step's 10 iterations, C = 0.2 * clamp(separation +
//    b2_linearSlop 0.005 (0x3f5860), -b2_maxLinearCorrection 0.2 (0x3f5864), 0): the car is pushed out to the slop.
void verifyOverlappingSpawnDepenetration(const CityActor& retailCar)
{
    constexpr float slopCm = b2_linearSlop * 100.f;
    constexpr float inf = std::numeric_limits<float>::infinity();
    struct Result {
        CityStaticOverlap initial, final;
        RetailPhysicsZBounds spawnBox, frameBox;
        std::array<float, 3> start, end;
        float startYaw = 0, endYaw = 0;
        int32_t healthBefore = 0, healthAfter = 0;
        uint32_t steps = 0;
    };
    // The world of a flat heightmap at `ground` with one 20 m long, 1 m thick Plane across x whose +y face is at
    // y = `face` (its CollisionBodyDef's Z box: ground - 100 .. ground + 500). A first car 40 m away (CityVehicleBody:
    // its frames are the world's, CityVehiclePhysics::advance without input) has the static bodies around it, as the
    // player has around a SpawnPoint; then the SpawnPoint car (heading 0, its front -y) is placed at (3000, 0) and the
    // world runs 90 frames of 16 ms.
    const auto run = [&](float ground, float face) {
        auto terrain = std::make_unique<CityTerrain>(
            cityVehicleFlatTerrain(150000, {0, 2, 3, 4, 5, 1, 6, 7}, ground));
        const float px = 3000;
        CityStaticBodySource wall;
        wall.identity = wall.ownerIdentity = wall.uid = "wall";
        wall.verticesCm = {{{px - 1000, face - 100, ground}, {px + 1000, face - 100, ground}, {px + 1000, face, ground},
                            {px - 1000, face, ground}}};
        wall.indices345 = {0, 2, 3};
        wall.placementBox = {{{px - 1000, face - 100, ground - 100}, {px + 1000, face, ground + 500}}};
        terrain->staticBodies = {wall};
        auto random48 = std::make_unique<RetailRandom48>();
        RetailIrrlichtRandomizer randomizer;
        CityVehicleCallees callees;
        callees.random48 = random48.get();
        callees.randomizer = &randomizer;
        CityVehicleStatistics statistics;
        const std::array<float, 3> away{px, 4000, ground};
        CityVehicleBody player;
        player.attach(retailCar, *terrain, away, 0, terrain->groundContact(away)->triangle, false);
        player.physics->advance(0, 0, 0, callees, statistics); // updateVisibility's half: the Plane's body exists
        const std::array<float, 3> spot{px, 0, ground};
        CityVehicleBody parked;
        parked.attach(retailCar, *terrain, spot, 0, terrain->groundContact(spot)->triangle, false);
        auto& physics = *parked.physics;
        auto& chassis = *physics.vehicle().body();
        require(physics.worldVehicles() == 2, "OG-419: the two cars do not share a world.");
        Result r;
        r.spawnBox = cityHullFilterBox(chassis);
        r.initial = cityStaticOverlap(chassis);
        auto f = physics.frame();
        r.start = f.position;
        r.startYaw = f.yawDegrees;
        r.healthBefore = physics.vehicle().state().health;
        for (int frame = 0; frame < 90; ++frame) {
            r.steps += player.physics->advance(16, 0, 0, callees, statistics).physicsSteps;
            if (frame == 0) r.frameBox = cityHullFilterBox(chassis);
        }
        f = physics.frame();
        r.final = cityStaticOverlap(chassis);
        r.end = f.position;
        r.endYaw = f.yawDegrees;
        r.healthAfter = physics.vehicle().state().health;
        // The pose words a parked car takes (vulkan.cpp's SpawnPoint walk: moverFrame) are the Vehicle's.
        std::array<float, 3> words = r.start;
        float yaw = r.startYaw;
        std::optional<size_t> groundTriangle;
        require(!parked.moverFrame(*terrain, words, yaw, groundTriangle) && words == r.end && yaw == r.endYaw,
                "OG-419: a parked car's pose words are not its Vehicle's pose.");
        parked = {};
        player = {};
        return r;
    };
    const auto clear = run(0, -400);
    require(clear.initial.separationCm == inf && clear.final.separationCm == inf && clear.steps > 0,
            "OG-419: the clear spawn touches the Plane.");
    const float drift = std::hypot(clear.end[0] - clear.start[0], clear.end[1] - clear.start[1]);
    require(drift < 0.1f, "OG-419: the clear parked car moved.");
    const auto describe = [](const char* what, float face, const Result& r) {
        std::cout << "OG-419: " << what << " (face y " << face << "): separation " << r.initial.separationCm << " -> "
                  << r.final.separationCm << " cm, moved " << r.end[1] - r.start[1] << " cm along y, "
                  << r.end[0] - r.start[0] << " across, yaw " << r.endYaw - r.startYaw << "; hull filter box at the "
                  << "spawn " << r.spawnBox.lowerCm << ".." << r.spawnBox.upperCm << " cm, after the first frame "
                  << r.frameBox.lowerCm << ".." << r.frameBox.upperCm << " cm, Plane " << r.initial.filterCm.lowerCm
                  << ".." << r.initial.filterCm.upperCm << " cm; " << r.steps << " steps, health " << r.healthBefore
                  << " -> " << r.healthAfter << "\n";
    };
    // Accepted: the load pose's hull box (z 0) meets the Plane's Z box (its lower bound is -999999 outside
    // insideRetailHeightRectangle). The push is straight back along the Plane's normal (+y, the car's rear) by the
    // overlap less the slop it leaves, and costs no health (Vehicle::collision 0x313385 at a projected speed of 0).
    for (const float face : {-250.f, -220.f, -150.f}) {
        const auto r = run(0, face);
        describe("spawn into a Plane, pair accepted", face, r);
        require(r.initial.category == 1 && !r.initial.jump && r.initial.separationCm < -slopCm,
                "OG-419: the spawn does not start inside the Plane.");
        require(r.spawnBox.lowerCm < r.initial.filterCm.upperCm && r.spawnBox.upperCm > r.initial.filterCm.lowerCm,
                "OG-419: the accepted case's filter boxes do not meet.");
        require(r.final.separationCm >= -1.5f * slopCm && r.final.separationCm < 0,
                ("OG-419: the position solver did not push the car out to its slop (" +
                 std::to_string(r.final.separationCm) + " cm).").c_str());
        const float moved = r.end[1] - r.start[1];
        require(std::abs(moved - (r.final.separationCm - r.initial.separationCm)) <= drift + 0.05f,
                ("OG-419: the push (" + std::to_string(moved) + " cm) is not the overlap the solver removed (" +
                 std::to_string(r.final.separationCm - r.initial.separationCm) + " cm).").c_str());
        require(std::abs(r.end[0] - r.start[0]) <= drift + 0.05f && std::abs(r.endYaw - r.startYaw) < 0.01f,
                "OG-419: the push moved the car across the Plane's normal or turned it.");
        require(r.healthAfter == r.healthBefore, "OG-419: the depenetration damaged the car.");
    }
    // Refused: 10 m down, the Plane's Z box (-1100 .. -500) misses the hull box ShouldCollide reads when SetPosition
    // commits the pair (the skin's absolute still at the load pose); the box reaches the car at the first frame's root
    // walk, but the null pair is not asked again, so Box2D never solves it.
    {
        constexpr float face = -220.f;
        const auto r = run(-1000, face);
        describe("spawn into a Plane, pair refused", face, r);
        require(r.initial.category == 1 && !r.initial.jump && r.initial.separationCm < -slopCm,
                "OG-419: the refused case does not start inside the Plane.");
        require(r.spawnBox.lowerCm >= r.initial.filterCm.upperCm && r.frameBox.lowerCm < r.initial.filterCm.upperCm &&
                    r.frameBox.upperCm > r.initial.filterCm.lowerCm,
                "OG-419: the hull filter box is not the load pose's at the spawn and the car's after the first frame.");
        require(std::abs(r.final.separationCm - r.initial.separationCm) < 0.05f &&
                    std::hypot(r.end[0] - r.start[0], r.end[1] - r.start[1]) <= drift + 0.05f &&
                    r.healthAfter == r.healthBefore,
                "OG-419: a pair ContactFilter::ShouldCollide refused at the spawn was solved.");
    }
    std::cout << "OG-419: a SpawnPoint car inside a static Plane: Box2D's position solver pushes it out when the "
                 "ContactFilter accepted the pair at the spawn, and leaves it inside when it refused it.\n";
}

} // namespace city_collision
