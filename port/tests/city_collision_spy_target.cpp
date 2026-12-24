// city_collision_test: OG-697, the target of a SpyTarget mission (MissionConditionStayBetween::onEvent 0x337d5c) takes the
// player's punch and an explosion's NPC::notifyAttacked as a Character, and each fails the condition.
#include "city_collision_fixture.h"

#include "retail_hud.h"
#include "retail_random48.h"
#include "retail_vehicle.h"

namespace city_collision {
namespace {
struct Gauge final : RetailSpyGaugeHud {
    void showSpyGauge(bool) override {}
    void useSpyBGInSpyGauge() override {}
    void useDriveBadBGInSpyGauge() override {}
    void useDriveWellBGInSpyGauge() override {}
    void setSpyGaugePercentage(float) override {}
    const RetailHudSpyGauge& spyGaugeComponent() const override { throw std::logic_error("OG-697: no gauge is drawn."); }
};
}

void verifySpiedTarget()
{
    const auto terrain = armedTestTerrain();
    // Each case: the player at the origin facing Loco_00, whom the condition names; Loco_01 behind him in the list.
    const auto run = [&](const char* attacked, bool blast) {
        auto opening = armedTestOpening(0);
        auto record = meleeTestRecord(0x244, 0);
        record.fields[0] = 6;
        record.fields[4] = 2;
        opening.actors.front().npcRecord = record;
        opening.actors.emplace_back(opening.actors.front()).name = "Loco_01";
        RetailRandom48 random;
        RetailFactions factions;
        factions.init();
        Gauge gauge;
        CityPlayback playback;
        playback.random48 = &random;
        playback.factions = &factions;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, -100, 90};
        playback.player = CityPlayerPose{{0, 0, 0}, 0};
        RetailVisibilityCamera camera; // behind the player: everybody ahead is on the screen
        camera.position = {0, 500, 300};
        camera.target = {0, -100, 90};
        camera.aspect = 1.5f;
        playback.viewFrustum = std::make_shared<const RetailVisibilityFrustum>(retailVisibilityFrustum(camera));
        playback.missionConditions.bindSpyGauge(&gauge);
        require(playback.missionConditions.add(RetailStayBetween{2000, 50}, "Loco_00"), "OG-697: StayBetween not added.");
        std::map<std::string, std::array<float, 3>> places{{"Loco_00", {0, -500, 0}}, {"Loco_01", {0, -500, 0}}};
        if (attacked) places[attacked] = {0, -100, 0};
        const RetailMissionTargetLookup find = [&](std::string_view name) -> std::optional<RetailMissionTargetState> {
            return RetailMissionTargetState{places.at(std::string(name))};
        };
        for (const auto& [name, at] : places) playback.followSpiedTarget(opening, terrain, name, &at);
        std::vector<CityListZeroObject> updated;
        playback.fightNpcObjects(opening, updated);
        require(playback.locoOpponents.size() == 2 && updated.empty(), "OG-697: a scene's target takes an NPC::Update.");
        const auto holds = [&] {
            RetailMissionConditionUpdate shown;
            return playback.missionConditions.evaluate(0, 16, false, {0, 0, 0}, find, shown);
        };
        require(holds(), "OG-697: the untouched target failed the condition.");
        if (attacked && blast) playback.fightNpcNotifyAttacked(opening, terrain, attacked);
        else if (attacked) {
            playback.punchLocoOpponent(opening, terrain, 0, true, false);
            require(playback.locoLockTarget == std::optional<std::string>(attacked) &&
                        playback.locoOpponents.at(attacked).health < 100,
                    "OG-697: the player's punch did not lock and hurt the scene's target.");
        }
        const bool target = attacked && std::string(attacked) == "Loco_00";
        require(holds() == !target, target ? "OG-697: the attacked target did not fail the condition (0x337d5c)."
                                           : "OG-697: an attack on somebody else failed the condition.");
        places["Loco_00"] = {0, -700, 0};
        playback.followSpiedTarget(opening, terrain, "Loco_00", &places["Loco_00"]);
        require(playback.locoOpponents.at("Loco_00").pose.position[1] == -700, "OG-697: the target left his scene's track.");
        playback.followSpiedTarget(opening, terrain, {}, nullptr);
        require(playback.locoOpponents.empty() && !playback.locoLockTarget, "OG-697: the target outlived the tail.");
    };
    run(nullptr, false);
    run("Loco_00", false);
    run("Loco_00", true);
    run("Loco_01", false);
    run("Loco_01", true);
}

// A car behind the walking target keeps him in its sensor, frame after frame, so _processAIFlags can brake for him. A
// Character::SetPosition in every frame (its Refilter) ends that contact, and a traffic car ran the target over.
void verifySpiedTargetInCarSensor(const CityActor& retailCar)
{
    CityOpening world;
    world.checkpoint.emplace();
    world.vehicleActor = 0;
    world.followCameraMs = 0;
    const CityCamera initial{{0, 450, 330}, {0, 0, 150}, 2000, 60, 1};
    world.cameras.push_back({initial, initial, 0, 0});
    auto armed = armedTestOpening(0);
    CityActor car = retailCar;
    car.position = {0, 0, 0};
    car.rotationDegrees = {};
    car.doorClips = {};
    world.actors.push_back(std::move(car));
    auto target = armed.actors.front();
    target.name = "Loco_00";
    auto record = meleeTestRecord(0x244, 0);
    record.fields[0] = 6;
    record.fields[4] = 2;
    target.npcRecord = record;
    world.payphone = armed.payphone;
    world.actors.push_back(std::move(target));
    CityActor player{};
    player.name = "Player";
    player.scale = {1, 1, 1};
    player.combatClips = meleeTestClips();
    player.model = armedTestModel();
    player.skins = {armedTestSkin()};
    world.actors.push_back(std::move(player));
    const auto terrain = cityVehicleFlatTerrain(15000, {1, 0, 2, 3, 4, 5, 6, 7});
    RetailRandom48 random;
    CityPlayback playback;
    playback.random48 = &random;
    playback.player = CityPlayerPose{{100, 0, 0}, 0};
    playback.timeAfterCheckpointMs = 0;
    playback.drive(world, terrain, {}, 0, true);
    for (int i = 0; i < 3; ++i) playback.drive(world, terrain, {0, 0}, 16, false);
    require(playback.vehicle && playback.vehicle->physics, "OG-697: the fixture car has no Vehicle.");
    const auto start = playback.vehicle->position;
    int counted = 0;
    for (int i = 0; i < 40; ++i) {
        const std::array<float, 3> at{start[0], start[1] - 500 - 2.f * i, 0};
        playback.followSpiedTarget(world, terrain, "Loco_00", &at);
        playback.prepareCharacterBodies(world, terrain); // the renderer's, each frame
        playback.drive(world, terrain, {0, 0}, 16, false);
        const int count = playback.vehicle->physics->vehicle().contactState().sensorContactCount;
        if (i >= 5 && count == 1) ++counted;
    }
    require(counted == 35, "OG-697: the car's sensor lost the walking target.");
}
}
