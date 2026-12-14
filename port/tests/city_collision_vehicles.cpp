// city_collision_test (OG-448 split): vehicle lights, and the retail opening car's door sounds and camera (--vehicles).
#include "city_collision_fixture.h"
#include "retail_vehicle.h"
#include "world_host_wanted.h" // OG-175: RetailWorldDriveWellVehicles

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
    check(999, false, false, false);
    check(1, false, false, true);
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
    require(std::abs(playback.player->yaw - 90) < 1e-3f && playback.player->position[0] == 40 &&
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

} // namespace city_collision
