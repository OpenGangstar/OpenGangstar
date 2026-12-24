// city_collision_test: OG-595, an NPC pulls the player out of the car (NPC::goToVehicle 0x2fe169, Character::enterVehicle
// 0x2f50c9, openVehicleDoor 0x2f4fed, throwOutDriver 0x2f4cf9) over the retail opening car's Vehicle.
#include "city_collision_fixture.h"

#include "retail_ai.h"
#include "retail_random48.h"
#include "retail_vehicle.h"
#include "world_host_npc_vehicle.h"
#include "world_host_wanted.h"

#include <cmath>
#include <iostream>
#include <optional>

namespace city_collision {
namespace {
CityAnimationClip rootedClip(int32_t id, const char* name, float travel)
{
    auto clip = meleeTestClip(id, name);
    CityAnimationChannel root{};
    root.transform = CityAnimationTransform::translation;
    root.target = "Bip01-node";
    root.clipStartMs = id * 10000;
    root.keys = CityAnimationKeys{{id * 10000, {0, 0, 0, 0}},
                                  {id * 10000 + int32_t(clip.durationMs), {0, travel, 0, 0}}};
    clip.channels.push_back(root);
    return clip;
}

struct Slot {
    CityPlayerPose pose;
    CityPedestrianNpc npc;
};

struct Fixture {
    std::unique_ptr<CityOpening> world = std::make_unique<CityOpening>();
    std::unique_ptr<CityTerrain> terrain;
    std::unique_ptr<CityPlayback> playback = std::make_unique<CityPlayback>();
    CityItemDropRecorder drops;
    std::unique_ptr<RetailRandom48> random48 = std::make_unique<RetailRandom48>();
    std::unique_ptr<CityActor> cop = std::make_unique<CityActor>();
    std::array<std::optional<Slot>, 2> slots;
    std::int32_t level = 1;
    std::int32_t carState = 0; // the PlayerTest stand-in's +372
    bool inVehicleFlag = true;
    int stopDrivings = 0, clipEnds = 0;
    std::vector<std::int32_t> npcEvents;

    explicit Fixture(const CityActor& retailCar)
    {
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
        player.combatClips = meleeTestClips();
        for (const int32_t id : {30, 32}) player.combatClips.insert_or_assign(id, rootedClip(id, "car_thrown_out", 200));
        player.model = armedTestModel();
        player.skins = {armedTestSkin()};
        world->actors.push_back(std::move(player));
        auto& route = world->payphone.emplace();
        route.weaponMetatypes[50] = CityWeaponMetatype{"Fists", 0, 0, 25, 12, 1, "", false, false, 150, 1, 0, ""};
        route.weaponMetatypes[50].object.objectFields[0] = 0x3;
        route.handRangeCm = 150;
        route.handConeDegrees = 25;
        route.handDamage = 12;
        terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain(15000, {1, 0, 2, 3, 4, 5, 6, 7}));
        playback->itemDrops = &drops;
        playback->random48 = random48.get();
        playback->player = CityPlayerPose{{100, 0, 0}, 0};
        playback->timeAfterCheckpointMs = 0;
        playback->drive(*world, *terrain, {}, 0, true);
        for (int i = 0; i < 3; ++i) playback->drive(*world, *terrain, {0, 0}, 16, false);
        require(playback->vehicle && playback->vehicle->physics && playback->vehicle->occupied,
                "OG-595: the fixture car has no Vehicle.");
        cop->name = "FatCop";
        cop->scale = {1, 1, 1};
        cop->model = armedTestModel();
        cop->skins = {armedTestSkin()};
        cop->npcRecord = CityNpcRecord{0x244, {3, 1, 26, 1, 0, 0, 100, 1500, 500, 9000000, 0}};
        cop->combatClips = meleeTestClips();
        for (const auto& [id, name] : cityPedestrianClipNames) cop->combatClips.emplace(id, meleeTestClip(id, name));
        // The run and the walk carry their root motion, as the retail clips do.
        for (const int32_t id : {39, 40}) cop->combatClips.insert_or_assign(id, rootedClip(id, "way", 250));
        for (const auto& [id, name] : cityDriverClipNames)
            if (!cop->combatClips.count(id)) cop->combatClips.emplace(id, rootedClip(id, name, 0));
        playback->pedestrian = [this](size_t slot) -> CityPlayback::PedestrianSlot {
            auto& s = slots.at(slot);
            if (!s) return {};
            return {&s->pose, &s->npc};
        };
        playback->recordNpcDeath = [](int32_t, bool) {};
        playback->recordRanOverPed = [] {};
        playback->aiManager()->wantedLevel = [this]() -> std::int32_t& { return level; };
        playback->aiManager()->processWantedLevel = [] {};
        playback->aiManager()->wanted = [this](const RetailAiEvent& event) {
            if (event.eventId() == 16) npcEvents.push_back(event.value());
        };
        playback->aiManager()->nativeCops = [] { return std::vector<std::array<float, 3>>{}; };
        // The native PlayerTest's rows (retail_player_test runs the real one): stopDriving(14, true) clears +0xf0 0x400,
        // raises EvPlayer 10, and updateCarInteraction case 14 selects the thrown-out clip; its end is switchAnim's 16 and
        // finishedStopDriving's unlock.
        playback->arrestPayphoneTargetLocked = [] { return false; };
        playback->arrestClearPlayerTargetScene = [] {};
        playback->playerInVehicleFlag = [this] { return inVehicleFlag; };
        playback->playerCarState372 = [this] { return carState; };
        playback->playerHoldsCar = [this] { return inVehicleFlag || carState != 0; }; // +0xc0, until finishedStopDriving
        playback->playerStopDriving = [this](std::int32_t state, bool left) {
            require(state == 14 && left, "OG-595: throwOutDriver 0x2f4d6e calls stopDriving(14, true).");
            require(!playback->vehicle->occupied && playback->player.has_value(),
                    "OG-595: the player still sits in the car when EvPlayer 10 is raised.");
            ++stopDrivings;
            inVehicleFlag = false;
            carState = 14;
            playback->raisePlayerEvent(*world, *terrain, 10);
        };
        playback->playerCarSwitchAnim = [this] {
            ++clipEnds;
            playback->playerCombat.clock.animation = -1;
            carState = 0;
            playback->vehicle->physics->vehicle().mobilize();
            playback->controlUnlock();
        };
    }

    CityVehiclePhysics& car() { return *playback->vehicle->physics; }
    Slot& officer(size_t slot, float right, float along)
    {
        const auto at = playback->vehicle->position;
        auto& s = slots[slot].emplace(
            Slot{CityPlayerPose{{at[0] + right, at[1] + along, 0}, 0}, CityPedestrianNpc::spawned(*cop, 48)});
        s.pose.groundTriangle = terrain->groundContact(s.pose.position)->triangle;
        playback->spawnPedestrianBody(*world, *terrain, slot);
        playback->addPedestrianAi(*world, *terrain, slot);
        return s;
    }
    void wanted()
    {
        CityPlayback::AiScope scope(*playback, *world, *terrain);
        scope.manager().raise(RetailAiEvent(23, 0, nullptr)); // EvWantedLevelChanged: CopController pursues
    }
    void frame()
    {
        playback->drive(*world, *terrain, {0, 0}, 16, false);
        for (size_t slot = 0; slot < slots.size(); ++slot)
            if (slots[slot]) playback->updatePedestrian(*world, *terrain, slot, 16);
        if (carState == 14) {
            playback->playerJumpOutAnimation(*world, *terrain, 32, 1.f, false, true, false);
            carState = 15;
        }
        playback->updatePlayerFight(*world, *terrain, 16);
    }
    template <class Until> int run(int limit, Until until)
    {
        int frames = 0;
        for (; frames < limit && !until(); ++frames) frame();
        return frames;
    }
    bool doorClip(size_t slot) const
    {
        const auto clip = slots[slot]->npc.melee.clock.animation;
        return (slots[slot]->npc.melee.movementFlags & 0x100000u) && (clip == 22 || clip == 23);
    }
};

// The officer sees the car, runs to its door, opens it, pulls the player out and arrests them.
void arrest(const CityActor& retailCar)
{
    auto f = std::make_unique<Fixture>(retailCar);
    auto& s = f->officer(0, 600, 100);
    auto& m = s.npc.melee;
    f->wanted();
    f->run(200, [&] { return f->playback->pedestrianAiState(0) == 8u; });
    require(f->playback->pedestrianAiState(0) == 8u,
            "OG-595: LevelObject::canSeeLevelObject: the car hides the player who sits in it from the officer.");
    require((m.flags356 & 0x2000u) && m.approachVehicle.lock() == f->playback->vehicle->physics &&
                f->playback->vehicleApproaches == 1 && f->playback->vehicleApproachHolds.empty(),
            "OG-595: NPC::goToVehicle did not send the officer to the car (+356 0x2000, +188).");
    f->run(900, [&] { return f->doorClip(0); });
    const auto door = f->car().seatFrame(true).door;
    require(f->doorClip(0) && m.clock.animation == 22 && f->car().npcDoor(true).state == CityVehiclePhysics::NpcDoor::open &&
                std::hypot(s.pose.position[0] - door[12], s.pose.position[1] - door[13]) < 200,
            "OG-595: Character::openVehicleDoor did not open the left door at the arrival (clip 22, +236 0x100000).");
    require(f->playback->controlsLocked() && f->car().vehicle().state().immobilized && f->playback->vehicle->driverShown &&
                f->playback->driverPulls.size() == 1 && f->playback->vehicle->occupied,
            "OG-595: openVehicleDoor did not lock the controls, hold the car and show the player.");
    f->run(400, [&] { return f->stopDrivings != 0; });
    require(f->stopDrivings == 1 && f->playback->playerThrowOuts == 1 && f->playback->driverPulls.empty() &&
                !f->playback->vehicle->driverShown && f->playback->controlsLocked(),
            "OG-595: Character::throwOutDriver did not end the door clip with stopDriving(14, true).");
    // 0x2f73d0: nobody punches a player whose +372 is set, so the clip ends and gives the controls back.
    const auto health = f->playback->playerHealth;
    f->run(400, [&] { return f->clipEnds != 0; });
    require(f->clipEnds == 1 && f->playback->playerHealth == health && f->playback->playerCombat.clock.animation == 164 &&
                !f->playback->controlsLocked() && !f->car().vehicle().state().immobilized,
            "OG-595: the thrown-out clip did not run to PlayerTest::switchAnim, the get-up 164 and the free car.");
    f->run(200, [&] { return f->playback->playerArrested; });
    require(f->playback->playerArrested, "OG-595: the officer did not arrest the player in the get-up.");
    require(!f->playback->vehicleDriverSlot(f->car().vehicle()) && !f->playback->vehicle->occupied,
            "OG-595: the car is not empty after the pull-out.");
}

// An unarmed attacker of a mission (a GuardController's fight NPC): NPC::Update's attack branch sends him to the seated
// player's car, he pulls the player out and punches them once they are up.
void fought(const CityActor& retailCar)
{
    auto f = std::make_unique<Fixture>(retailCar);
    auto& world = *f->world;
    auto& loco = world.actors.emplace_back(*f->cop);
    loco.name = "Loco_00";
    loco.payphoneOnly = true;
    loco.npcHealth = 100;
    loco.npcFaction = 2;
    loco.npcRecord = CityNpcRecord{0x244, {5, 0, 26, 1, 2, 0, 100, 1500, 500, 9000000, 0}};
    const auto at = f->playback->vehicle->position;
    f->playback->spawnFightOpponent(world, *f->terrain, {0, "Loco_00", {at[0] + 600, at[1] + 100, 0}, {0, 0, 0}, true}, true);
    auto& npc = f->playback->locoOpponents.at("Loco_00");
    const auto step = [&] {
        f->frame();
        f->playback->prepareCharacterBodies(world, *f->terrain); // the renderer's, each frame
        f->playback->updateFightNpcs(world, *f->terrain, 16);
    };
    const auto until = [&](int limit, auto done) {
        for (int i = 0; i < limit && !done(); ++i) step();
        return done();
    };
    require(until(300, [&] { return (npc.melee.flags356 & 0x2000u) != 0; }) &&
                npc.melee.approachVehicle.lock() == f->playback->vehicle->physics,
            "OG-595: the attacker stands still beside the seated player.");
    require(until(900, [&] { return f->stopDrivings != 0; }) && f->playback->vehicleDoorsOpened == 1 &&
                !f->playback->vehicle->occupied,
            "OG-595: the attacker did not pull the player out of the car.");
    const auto health = f->playback->playerHealth;
    require(until(400, [&] { return f->clipEnds != 0; }) && f->playback->playerHealth == health &&
                !f->playback->controlsLocked(),
            "OG-595: the player the attacker threw out does not get up with the controls.");
    require(until(900, [&] { return f->playback->playerHealth < health; }) && !f->playback->playerArrested,
            "OG-595: the attacker does not fight the player he pulled out.");
}

// The driver is another NPC (Character::throwOutDriver 0x2f4cf9's other branch, 0x2f4d78..0x2f4e0e): from the left door the
// driver is thrown out and the car stands empty; from the right door the driver is ejected and the puller is the car's
// driver (+696). Neither locks the player's controls.
void npcPulledOut(const CityActor& retailCar, bool left)
{
    auto f = std::make_unique<Fixture>(retailCar);
    auto& playback = *f->playback;
    for (const auto& [id, name] : cityCrewClipNames) f->cop->combatClips.emplace(id, meleeTestClip(id, name));
    f->level = 0;
    const auto at = playback.vehicle->position;
    auto other = std::make_unique<CityVehicleBody>();
    other->attach(f->world->actors[0], *f->terrain, {at[0], at[1] + 3000, 0}, 0, std::nullopt, false);
    auto& car = other->physics->vehicle();
    const auto door = other->physics->seatFrame(left).door;
    auto& driver = f->slots[1].emplace(Slot{CityPlayerPose{{at[0], at[1] + 3000, 0}, 0}, CityPedestrianNpc::spawned(*f->cop, 48)});
    driver.pose.groundTriangle = f->terrain->groundContact(driver.pose.position)->triangle;
    playback.spawnPedestrianBody(*f->world, *f->terrain, 1);
    playback.pedestrianInitInVehicle(*f->world, *f->terrain, 1, other->physics);
    auto& puller = f->officer(0, 0, 0);
    auto& m = puller.npc.melee;
    // 4 m out from the door, on its side.
    const float side = door[12] < at[0] ? -400.f : 400.f;
    puller.pose.position = {door[12] + side, door[13], 0};
    playback.pedestrianBodyUpdate(0)->place(puller.pose.position);
    m.target = "pedestrian:1";
    m.flags356 |= 0x40u;
    // NPC::goToVehicle picks the left door; the arrival takes the nearest one.
    f->run(300, [&] { return (m.flags356 & 0x2000u) != 0; });
    require((m.flags356 & 0x2000u) && m.approachVehicle.lock() == other->physics,
            "OG-595: an attacker does not go to the car of the NPC he attacks.");
    if (!left) {
        puller.pose.position = {door[12], door[13], 0};
        m.destination = puller.pose.position;
        m.entryDoor = RetailWorldNpcVehicle(car, other->physics->vehicleIdentity()).rightDoor();
    }
    f->run(900, [&] { return f->doorClip(0); });
    require(f->doorClip(0) && m.clock.animation == (left ? 22 : 23) && car.state().immobilized && !playback.controlsLocked() &&
                playback.driverPulls.empty() && !driver.npc.hidden,
            "OG-595: the door of an NPC's car: the clip, the held car, the shown driver and free controls.");
    f->run(400, [&] { return playback.driverThrowOuts != 0; });
    const int32_t thrown = driver.npc.melee.clock.animation;
    require(playback.driverThrowOuts == 1 && !playback.playerThrowOuts && !f->stopDrivings &&
                (left ? !car.driverObject() && (thrown == 30 || thrown == 32)
                      : playback.vehicleDriverSlot(car) == std::optional<size_t>(0)),
            "OG-595: throwOutDriver of an NPC driver: the driver's clip and Vehicle +696.");
    for (int i = 0; i < 400; ++i) f->frame();
    require(!playback.controlsLocked() && playback.vehicle->occupied && (!left || playback.driversHijacked == 1),
            "OG-595: the thrown-out NPC driver's Character::hijacked, or the player's own seat.");
}

enum class During { killed, hit, despawned, leaves, secondOfficer, punching };

// The pull-out never comes to its end: the player keeps the seat, the controls and a car that moves.
void interrupted(const CityActor& retailCar, During during)
{
    auto f = std::make_unique<Fixture>(retailCar);
    auto& s = f->officer(0, 600, 100);
    f->wanted();
    if (during == During::leaves) {
        // 0x2ffe34: the player gets out while the officer is on his way: +356 0x2000 goes, EvNPC 13.
        f->run(600, [&] { return (s.npc.melee.flags356 & 0x2000u) != 0; });
        require((s.npc.melee.flags356 & 0x2000u) != 0, "OG-595: no approach to interrupt.");
        f->npcEvents.clear();
        f->playback->vehicle->occupied = f->inVehicleFlag = false;
        f->playback->updatePedestrian(*f->world, *f->terrain, 0, 16);
        require(!(s.npc.melee.flags356 & 0x2000u) &&
                    std::find(f->npcEvents.begin(), f->npcEvents.end(), 13) != f->npcEvents.end() &&
                    !f->playback->vehicleDoorsOpened,
                "OG-595: NPC::Update 0x2ffe34 keeps the officer on his way to the car the player left.");
        return;
    }
    if (during == During::punching) {
        // The officer reaches the door in the middle of a punch: the door clip waits for the punch's end, and the player
        // stays locked in the held car until it has run.
        auto& m = s.npc.melee;
        f->run(600, [&] { return (m.flags356 & 0x2000u) != 0; });
        require((m.flags356 & 0x2000u) != 0, "OG-595: no approach for the punch.");
        s.pose.position = {m.destination[0], m.destination[1], s.pose.position[2]};
        f->playback->pedestrianSetAnimation(0, 17, 1.f, false, false, false);
        f->run(30, [&] { return m.clock.nextAnimation == 22; });
        require(m.clock.animation == 17 && m.clock.nextAnimation == 22 && (m.movementFlags & 0x100000u),
                "OG-595: openVehicleDoor's clip does not wait for the punch.");
        const auto held = [&] { return f->playback->controlsLocked() && f->car().vehicle().state().immobilized; };
        bool kept = true;
        f->run(600, [&] {
            kept = kept && (f->stopDrivings != 0 || held());
            return f->stopDrivings != 0;
        });
        require(kept && f->stopDrivings == 1 && !f->playback->driverPullsReleased,
                "OG-595: the player got the car back while the door clip waited for the punch's end.");
        return;
    }
    f->run(900, [&] { return f->doorClip(0); });
    require(f->doorClip(0), "OG-595: no door clip to interrupt.");
    if (during == During::secondOfficer) {
        f->officer(1, 500, -300);
        f->wanted();
        f->run(900, [&] { return f->stopDrivings != 0; });
        f->run(400, [&] { return f->clipEnds != 0; });
        require(f->stopDrivings == 1 && f->clipEnds == 1 && !f->playback->controlsLocked(),
                "OG-595: with a second officer the player is not pulled out once.");
        return;
    }
    if (during == During::killed) s.npc.health = 0;
    if (during == During::hit) f->playback->pedestrianSetAnimation(0, 94, 1.f, false, true, false);
    if (during == During::despawned) {
        f->playback->releasePedestrianBody(0);
        f->slots[0].reset();
    }
    for (int i = 0; i < 200; ++i) f->frame();
    if (during == During::hit) {
        // Clip 22 cannot be replaced (canAnimationBeInterrupted 0x2f148d): the pull-out goes on.
        require(f->stopDrivings == 1, "OG-595: a flinch stopped the door clip.");
        return;
    }
    require(!f->stopDrivings && f->playback->vehicle->occupied && f->playback->driverPulls.empty() &&
                f->playback->driverPullsReleased == 1,
            "OG-595: the pull-out of an officer who is gone does not end.");
    require(!f->playback->controlsLocked() && !f->car().vehicle().state().immobilized,
            "OG-595: the player stays locked in a held car after the officer is gone.");
}
} // namespace

void verifyPlayerPulledOut(const CityActor& retailCar)
{
    arrest(retailCar);
    fought(retailCar);
    npcPulledOut(retailCar, true);
    npcPulledOut(retailCar, false);
    for (const auto during : {During::killed, During::hit, During::despawned, During::leaves, During::secondOfficer,
                              During::punching})
        interrupted(retailCar, during);
    std::cout << "OG-595: an officer pulls the player out of the car (sight, the way, the door, stopDriving(14), the get-up, "
                 "the arrest), an attacker does and fights them, an NPC driver from both doors, and six interruptions.\n";
}
} // namespace city_collision
