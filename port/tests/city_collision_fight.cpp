// city_collision_test (OG-448 split): the NPC melee and armed fight AI.
#include "city_collision_fixture.h"
#include "city_blood_splash.h"
#include "retail_ai.h"
#include "retail_character.h"
#include "retail_height.h"
#include "retail_jump.h"
#include "retail_physics.h"

namespace city_collision {
// OG-477: updateLocoFight split into the fight NPCs' NPC::Update (updateFightNpcs, the list-0 walk) and PlayerTest::Update's
// reaction (updatePlayerFight): each touches only its own side, and the clock advances once, in updateFightNpcs.
void verifyFightUpdateSplit()
{
    auto terrain = std::make_unique<CityTerrain>(flatTerrain());
    auto random = std::make_unique<RetailRandom48>();
    auto opening = std::make_unique<CityOpening>(meleeTestOpening(0));
    auto playback = std::make_unique<CityPlayback>();
    playback->random48 = random.get();
    playback->player = CityPlayerPose{{0, -400, 0}, 0};
    playback->payphoneAttack = CityActorAttack{"Loco_00", "Player"};
    playback->payphoneEnabled["Loco_00"] = playback->nextListZeroAdd(); // OG-482: script 17's Enable
    // Run the attacker in until the player takes a punched reaction.
    int frames = 0;
    for (; frames < 400 && playback->playerCombat.clock.animation == -1; ++frames)
        playback->updateLocoFight(*opening, *terrain, 16);
    require(playback->playerCombat.clock.animation != -1, "No punched reaction to split the fight frame on.");
    // updateFightNpcs: the NPC and the clock move, the player's reaction clock does not.
    const auto reaction = playback->playerCombat.clock;
    const auto npcCursor = playback->payphoneMelee.clock.cursor;
    const auto npcAnimation = playback->payphoneMelee.clock.animation;
    const auto clock = playback->meleeRealTimeMs;
    playback->updateFightNpcs(*opening, *terrain, 16);
    require(playback->meleeRealTimeMs == clock + 16, "updateFightNpcs did not advance the melee clock by the frame.");
    require(playback->playerCombat.clock.cursor == reaction.cursor &&
                playback->playerCombat.clock.animation == reaction.animation,
            "updateFightNpcs advanced the player's reaction (PlayerTest::Update's part).");
    require(playback->payphoneMelee.clock.cursor != npcCursor || playback->payphoneMelee.clock.animation != npcAnimation,
            "updateFightNpcs did not update the payphone attacker.");
    // updatePlayerFight: the reaction moves, the NPC and the clock do not.
    const auto npc = playback->payphoneMelee.clock;
    const auto draws = random->state();
    playback->updatePlayerFight(*opening, *terrain, 16);
    require(playback->meleeRealTimeMs == clock + 16, "updatePlayerFight advanced the melee clock.");
    require(playback->payphoneMelee.clock.cursor == npc.cursor && playback->payphoneMelee.clock.animation == npc.animation &&
                random->state() == draws,
            "updatePlayerFight updated the fight NPC or drew its lrand48.");
    require(playback->playerCombat.clock.cursor != reaction.cursor ||
                playback->playerCombat.clock.animation != reaction.animation,
            "updatePlayerFight did not advance the player's reaction.");
    // Without an ActorAttack or a player nothing runs and the clock stays.
    auto idle = std::make_unique<CityPlayback>();
    idle->updateFightNpcs(*opening, *terrain, 16);
    require(idle->meleeRealTimeMs == 0, "updateFightNpcs advanced the clock without a player.");
}

// OG-480: updateFightNpcs split per NPC for the list-0 walk in Add order. spawnFightOpponent (Enable: LevelObject::enable
// 0x316faa -> GameObjectList::Add 0x314b0c) stamps the next list-0 sequence; fightNpcObjects lists the payphone attacker
// (OG-482: at its Enable's place) and the enabled fight opponents (actor order, each with its stamp; a disabled one is out of list 0);
// the per-NPC updates after advanceMeleeClock are frame for frame updateFightNpcs.
void verifyFightNpcListZero()
{
    const auto terrain = std::make_unique<CityTerrain>(armedTestTerrain());
    auto factions = std::make_unique<RetailFactions>();
    factions->init();
    auto opening = std::make_unique<CityOpening>(armedTestOpening(180));
    for (const auto* name : {"Juan_00", "Loco_01", "Loco_02"}) {
        auto& actor = opening->actors.emplace_back(opening->actors.front());
        actor.name = name;
        actor.npcRecord->fields[4] = std::string_view(name) == "Juan_00" ? 1 : 2;
        actor.npcFaction = actor.npcRecord->fields[4];
    }
    opening->actors.front().npcRecord->fields[4] = 2;
    opening->actors.front().npcFaction = 2;
    struct Side { std::unique_ptr<RetailRandom48> random; std::unique_ptr<CityPlayback> playback; };
    const auto make = [&] {
        Side side{std::make_unique<RetailRandom48>(), std::make_unique<CityPlayback>()};
        auto& playback = *side.playback;
        playback.random48 = side.random.get();
        playback.factions = factions.get();
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
        playback.player = CityPlayerPose{{0, 1500, 0}, 0};
        playback.listZeroAdds = 40; // SpawnPoint objects added before
        // Enabled out of actor order: Loco_01, Juan_00, Loco_00, Loco_02 (then disabled).
        playback.spawnFightOpponent(*opening, *terrain, {0, "Loco_01", {0, 300, 0}, {0, 0, 0}, true}, false);
        playback.spawnFightOpponent(*opening, *terrain, {0, "Juan_00", {0, -300, 0}, {0, 0, 180}, true}, false);
        playback.spawnFightOpponent(*opening, *terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
        playback.spawnFightOpponent(*opening, *terrain, {0, "Loco_02", {300, 0, 0}, {0, 0, 0}, true}, false);
        playback.locoOpponents.at("Loco_02").disabled = true;
        playback.factionsAttack(*opening, *terrain);
        return side;
    };
    auto whole = make(), split = make();
    const auto& opponents = whole.playback->locoOpponents;
    require(opponents.at("Loco_01").listZeroAdded == 41 && opponents.at("Juan_00").listZeroAdded == 42 &&
                opponents.at("Loco_00").listZeroAdded == 43 && opponents.at("Loco_02").listZeroAdded == 44 &&
                whole.playback->listZeroAdds == 44,
            "spawnFightOpponent did not append the NPC to list 0 (the next Add sequence).");
    auto objects = std::make_unique<std::vector<CityListZeroObject>>();
    split.playback->fightNpcObjects(*opening, *objects);
    using Kind = CityListZeroObject::Kind;
    const auto listed = [&](size_t i, const char* name, std::uint64_t added) {
        const auto& object = (*objects)[i];
        return object.kind == Kind::fightOpponent && opening->actors.at(object.index).name == name && object.added == added &&
               (i == 0 || (*objects)[i - 1].index < object.index);
    };
    require(objects->size() == 3 && listed(0, "Loco_00", 43) && listed(1, "Juan_00", 42) && listed(2, "Loco_01", 41),
            "fightNpcObjects is not the enabled fight opponents in actor order with their Add sequence.");
    for (int frame = 0; frame < 300; ++frame) {
        whole.playback->updateFightNpcs(*opening, *terrain, 16);
        split.playback->advanceMeleeClock(16);
        objects->clear();
        split.playback->fightNpcObjects(*opening, *objects);
        for (const auto& npc : *objects) split.playback->updateFightNpc(*opening, *terrain, 16, npc);
        bool same = whole.random->state() == split.random->state() &&
                    whole.playback->meleeRealTimeMs == split.playback->meleeRealTimeMs &&
                    whole.playback->playerHealth == split.playback->playerHealth;
        for (const auto& [name, opponent] : whole.playback->locoOpponents) {
            const auto& other = split.playback->locoOpponents.at(name);
            same = same && opponent.health == other.health && opponent.pose.position == other.pose.position &&
                   opponent.melee.clock.animation == other.melee.clock.animation;
        }
        if (!same) std::cerr << "frame " << frame << '\n';
        require(same, "The per-NPC updateFightNpc after advanceMeleeClock differs from updateFightNpcs.");
    }
    require(whole.random->state() != RetailRandom48().state(), "The fight drew no lrand48 to compare the split on.");
    // The payphone attacker: in list 0 once ActorAttack(attacker, Player) issued.
    auto payphone = std::make_unique<CityOpening>(meleeTestOpening(0));
    auto attacker = std::make_unique<CityPlayback>();
    attacker->player = CityPlayerPose{{0, -400, 0}, 0};
    objects->clear();
    attacker->fightNpcObjects(*payphone, *objects);
    require(objects->empty(), "fightNpcObjects listed the payphone attacker before its ActorAttack.");
    // OG-482: listed at its Enable's place (script 17's, payphoneEnabled), after the SpawnPoint objects added before;
    // an attack with no Enable stops.
    attacker->payphoneAttack = CityActorAttack{"Loco_00", "Player"};
    bool threw = false;
    try { attacker->fightNpcObjects(*payphone, *objects); } catch (const std::logic_error&) { threw = true; }
    require(threw && objects->empty(), "fightNpcObjects listed the payphone attacker with no Enable.");
    attacker->listZeroAdds = 40; // SpawnPoint objects added before the Enable
    attacker->payphoneEnabled["Loco_00"] = attacker->nextListZeroAdd();
    attacker->fightNpcObjects(*payphone, *objects);
    require(objects->size() == 1 && objects->front().kind == Kind::payphoneAttacker && objects->front().added == 41,
            "fightNpcObjects did not list the payphone attacker at its Enable's list-0 place.");
    threw = false;
    try { attacker->updateFightNpc(*payphone, *terrain, 16, {0, Kind::spawnSlot, 0}); } catch (const std::logic_error&) { threw = true; }
    require(threw, "updateFightNpc took a SpawnPoint slot.");
}

// OG-418: GS3DStuff::checkForDespawn 0x2dd0c1 of the fight NPCs (CityPlayback::checkFightNpcForDespawn, over the ported
// retailGs3dCheckForDespawn). +4 is the record word as LevelObject::enable / Character::init leave it (&= ~0x410, |= 3)
// with Release's 0x400 (disablePending / payphoneDisablePending): only a Released NPC (or a record with 0x80) passes the
// +4 & 0x490 test; it goes at 9000000 cm^2 from s_outterCenterCiv, at once with +4 0x800, and an alive cop (+428 3) with
// +356 0x200 stays within 15000 cm of the player. The despawn is LevelObject::disable (disableFightNpc).
void verifyFightNpcDespawn()
{
    using Kind = CityListZeroObject::Kind;
    using Result = CityPlayback::FightNpcDespawn;
    auto terrain = std::make_unique<CityTerrain>(flatTerrain());
    auto opening = std::make_unique<CityOpening>(meleeTestOpening(0));
    const auto camera = std::make_unique<CityCameraPose>(CityCameraPose{{0, 0, 0}, {0, 100, 0}});
    const auto playerPose = std::make_unique<CityPlayerPose>(CityPlayerPose{{0, -400, 0}, 0});
    const auto centers = std::make_unique<CitySpawnCenters>(CitySpawnCenters::capture(*camera, *playerPose, nullptr));
    const auto center = centers->outerCenter(5);
    require(center == std::array<float, 3>{0, 1700, 0}, "The fixture's s_outterCenterCiv moved.");
    require(cityScriptCharacterFlags4(0x244, false) == 0x247 && cityScriptCharacterFlags4(0x654, true) == 0x647 &&
                cityScriptCharacterFlags4(0x2c4, false) == 0x2c7,
            "cityScriptCharacterFlags4 is not LevelObject::enable's &= ~0x400 | 3 after Character::init's &= ~0x10, with "
            "Release's 0x400.");
    const std::array<float, 3> nearBody{0, 1700 + 2999, 0}, farBody{0, 1700 + 3000, 0};

    // A fight opponent (Loco_00) at its list-0 place.
    const auto opponent = [&](uint32_t record) {
        opening->actors.front().npcRecord->flags4 = record;
        auto playback = std::make_unique<CityPlayback>();
        playback->player = *playerPose;
        playback->spawnFightOpponent(*opening, *terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
        return playback;
    };
    const CityListZeroObject loco{1, Kind::fightOpponent, 0};
    {
        // Script-owned (no Release): kept at any distance, dead or alive.
        auto playback = opponent(0x244);
        auto& entry = playback->locoOpponents.at("Loco_00");
        entry.pose.position = {0, 90000, 0};
        entry.health = 0;
        require(playback->checkFightNpcForDespawn(*opening, *centers, loco) == Result::kept && !entry.disabled,
                "A fallen fight NPC the script did not Release was despawned (+4 & 0x490 is 0).");
        // Released and dead: kept inside 3000 cm of s_outterCenterCiv, despawned at it.
        entry.disablePending = true;
        entry.pose.position = nearBody;
        require(playback->checkFightNpcForDespawn(*opening, *centers, loco) == Result::kept && !entry.disabled &&
                    entry.disablePending,
                "A Released fallen fight NPC inside 3000 cm of s_outterCenterCiv was despawned.");
        entry.pose.position = farBody;
        require(playback->checkFightNpcForDespawn(*opening, *centers, loco) == Result::despawned && entry.disabled &&
                    !entry.disablePending,
                "A Released fallen fight NPC at 3000 cm of s_outterCenterCiv was not despawned (LevelObject::disable).");
        std::vector<CityListZeroObject> listed;
        playback->fightNpcObjects(*opening, listed);
        require(listed.empty(), "A despawned fight NPC stayed in list 0.");
        // Disabled: no longer in list 0, nothing more (even with a later Release's 0x400).
        entry.pose.position = {0, 90000, 0};
        entry.disablePending = true;
        require(playback->checkFightNpcForDespawn(*opening, *centers, loco) == Result::kept && entry.disabled,
                "A disabled fight NPC was checked again.");
        // The distance is from s_outterCenterCiv, not from the player: a body 3000 cm behind the camera centre goes too.
        auto behind = opponent(0x244);
        auto& back = behind->locoOpponents.at("Loco_00");
        back.disablePending = true;
        back.health = 0;
        back.pose.position = {0, 1700 - 3000, 0};
        require(behind->checkFightNpcForDespawn(*opening, *centers, loco) == Result::despawned,
                "The fight NPC's distance is not measured from s_outterCenterCiv.");
    }
    {
        // Released and alive: the distance applies too (0x2dd1d6..0x2dd25a without the cop keep).
        auto playback = opponent(0x244);
        auto& entry = playback->locoOpponents.at("Loco_00");
        entry.disablePending = true;
        entry.pose.position = farBody;
        require(entry.health > 0 && playback->checkFightNpcForDespawn(*opening, *centers, loco) == Result::despawned,
                "A Released live fight NPC beyond 3000 cm was kept.");
        // The cop keep: +428 3 with +356 0x200 within 15000 cm of the player (the seated player: his car).
        auto cop = opponent(0x244);
        opening->actors.front().npcRecord->fields[0] = 3; // after the Enable (no AIManager controller here)
        auto& chaser = cop->locoOpponents.at("Loco_00");
        chaser.disablePending = true;
        chaser.melee.flags356 |= 0x200u;
        chaser.pose.position = {0, -400 + 14999, 0};
        require(cop->checkFightNpcForDespawn(*opening, *centers, loco) == Result::kept,
                "A chasing cop within 15000 cm of the player was despawned.");
        auto& car = cop->vehicle.emplace();
        car.position = {0, -400 - 2000, 0};
        car.occupied = true;
        require(cop->checkFightNpcForDespawn(*opening, *centers, loco) == Result::despawned,
                "The cop keep did not read the seated player's car position.");
        cop->vehicle.reset();
        chaser.disabled = false;
        chaser.disablePending = true;
        chaser.health = 0;
        require(cop->checkFightNpcForDespawn(*opening, *centers, loco) == Result::despawned,
                "A dead cop kept the chase keep (isDead goes straight to the distance test, 0x2dd19c).");
        chaser.disabled = false;
        chaser.disablePending = true;
        chaser.health = 100;
        chaser.melee.flags356 &= ~0x200u;
        require(cop->checkFightNpcForDespawn(*opening, *centers, loco) == Result::despawned,
                "A cop without +356 0x200 kept the chase keep.");
        opening->actors.front().npcRecord->fields[0] = 6;
    }
    {
        // +4 0x800 despawns at once (0x2dd10e); a record 0x80 passes the +4 test without Release.
        auto immediate = opponent(0xa44);
        auto& entry = immediate->locoOpponents.at("Loco_00");
        entry.disablePending = true;
        entry.pose.position = nearBody;
        require(immediate->checkFightNpcForDespawn(*opening, *centers, loco) == Result::despawned,
                "+4 0x800 did not despawn at once.");
        auto spawned = opponent(0x2c4);
        spawned->locoOpponents.at("Loco_00").pose.position = farBody;
        require(spawned->checkFightNpcForDespawn(*opening, *centers, loco) == Result::despawned,
                "A record +4 0x80 did not pass checkForDespawn's +4 test.");
        auto kept = opponent(0x254); // 0x10: Character::init clears it
        kept->locoOpponents.at("Loco_00").pose.position = farBody;
        require(kept->checkFightNpcForDespawn(*opening, *centers, loco) == Result::kept,
                "A record +4 0x10 survived Character::init into checkForDespawn's +4 test.");
        opening->actors.front().npcRecord->flags4 = 0x244;
    }
    {
        // The payphone attacker: the same test over payphonePursuer / payphoneOpponentHealth / payphoneDisablePending.
        auto playback = std::make_unique<CityPlayback>();
        playback->player = *playerPose;
        playback->payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        playback->payphoneEnabled["Loco_00"] = playback->nextListZeroAdd();
        const CityListZeroObject attacker{1, Kind::payphoneAttacker, 0};
        playback->payphoneOpponentHealth = 0;
        playback->payphoneDisablePending = true;
        require(playback->checkFightNpcForDespawn(*opening, *centers, attacker) == Result::noPosition &&
                    !playback->payphoneOpponentDisabled,
                "A Released payphone attacker with no pose was despawned or not reported.");
        playback->payphonePursuer = CityPlayerPose{nearBody, 0};
        require(playback->checkFightNpcForDespawn(*opening, *centers, attacker) == Result::kept,
                "A Released fallen payphone attacker inside 3000 cm was despawned.");
        playback->payphonePursuer->position = farBody;
        require(playback->checkFightNpcForDespawn(*opening, *centers, attacker) == Result::despawned &&
                    playback->payphoneOpponentDisabled && !playback->payphoneDisablePending,
                "A Released fallen payphone attacker at 3000 cm was not disabled.");
        std::vector<CityListZeroObject> listed;
        playback->fightNpcObjects(*opening, listed);
        require(listed.empty(), "A disabled payphone attacker stayed in list 0.");
        // The cop keep over the attacker's words: alive and chasing within 15000 cm stays, dead goes.
        opening->actors.front().npcRecord->fields[0] = 3;
        playback->payphoneOpponentDisabled = false;
        playback->payphoneDisablePending = true;
        playback->payphoneMelee.flags356 |= 0x200u;
        playback->payphoneOpponentHealth = 100;
        require(playback->checkFightNpcForDespawn(*opening, *centers, attacker) == Result::kept,
                "A chasing payphone attacker (+428 3, +356 0x200) within 15000 cm was despawned.");
        playback->payphoneOpponentHealth = 0;
        require(playback->checkFightNpcForDespawn(*opening, *centers, attacker) == Result::despawned,
                "A dead payphone attacker kept the chase keep.");
        playback->payphoneDisablePending = true;
        playback->payphoneOpponentHealth = 100;
        playback->payphoneMelee.flags356 &= ~0x200u;
        playback->payphoneOpponentDisabled = false;
        require(playback->checkFightNpcForDespawn(*opening, *centers, attacker) == Result::despawned,
                "A payphone attacker without +356 0x200 kept the chase keep.");
        opening->actors.front().npcRecord->fields[0] = 6;
        playback->payphoneOpponentHealth = 0;
        // Not Released: kept.
        playback->payphoneOpponentDisabled = false;
        require(playback->checkFightNpcForDespawn(*opening, *centers, attacker) == Result::kept,
                "A payphone attacker the script did not Release was despawned.");
    }
    bool threw = false;
    try {
        auto playback = opponent(0x244);
        playback->checkFightNpcForDespawn(*opening, *centers, {0, Kind::spawnSlot, 0});
    } catch (const std::logic_error&) { threw = true; }
    require(threw, "checkFightNpcForDespawn took a SpawnPoint slot.");
    std::cout << "OG-418: fight NPC checkForDespawn (Release's +4 0x400, s_outterCenterCiv distance, +4 0x800, the cop "
                 "keep, LevelObject::disable).\n";
}

// OG-482: NPC::Update 0x2ffe84 in a cinematic (CityPlayback::inCinematic): an NPC without a controller (no AIManager::addAI
// controller: +428 not 5) whose +428 is not 3 and whose +356 has the attack's 0x40 clears that 0x40 (0x300492) and raises
// EvNPC 0xd; outside a cinematic, with +428 3 or with a controller it attacks on. NPC::_detect's +356 0x800000 follows the
// cinematic (it was false in every frame before).
void verifyCinematicNpcUpdate()
{
    const auto terrain = std::make_unique<CityTerrain>(flatTerrain());
    // The payphone attacker (no controller; meleeTestRecord's +428 is 6) after its ActorAttack(Loco_00, Player).
    const auto attacker = [&](bool cinematic, int32_t category) {
        auto opening = std::make_unique<CityOpening>(meleeTestOpening(0));
        opening->actors.front().npcRecord->fields[0] = category;
        auto random = std::make_unique<RetailRandom48>();
        auto playback = std::make_unique<CityPlayback>();
        playback->random48 = random.get();
        playback->player = CityPlayerPose{{0, -400, 0}, 0};
        playback->payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        playback->payphoneEnabled["Loco_00"] = playback->nextListZeroAdd(); // OG-482: script 17's Enable
        playback->updateLocoFight(*opening, *terrain, 16);
        require((playback->payphoneMelee.flags356 & 0x40u) && !playback->fightAiState("Loco_00"),
                "The payphone attacker's ActorAttack did not set +356 0x40, or it has a controller.");
        playback->inCinematic = cinematic;
        playback->updateLocoFight(*opening, *terrain, 16);
        return playback->payphoneMelee.flags356;
    };
    require(!(attacker(true, 6) & 0x40u), "A controller-less attacking NPC kept attacking in a cinematic (0x2ffe84).");
    require(attacker(false, 6) & 0x40u, "The attacking NPC stopped attacking outside a cinematic.");
    require(attacker(true, 3) & 0x40u, "An NPC whose +428 is 3 stopped attacking in a cinematic (0x300478 skips it).");
    // A GuardController NPC (+428 5: AIManager::addAI at its Enable) attacking: no EvNPC 0xd; _detect's 0x800000.
    auto factions = std::make_unique<RetailFactions>();
    factions->init();
    const auto armedTerrain = std::make_unique<CityTerrain>(armedTestTerrain());
    const auto guard = [&](bool cinematic) {
        auto opening = std::make_unique<CityOpening>(armedTestOpening(180));
        opening->actors.front().npcRecord->fields[0] = 5;
        auto random = std::make_unique<RetailRandom48>();
        auto playback = std::make_unique<CityPlayback>();
        playback->random48 = random.get();
        playback->factions = factions.get();
        playback->cameraPosition = std::array<float, 3>{0, 500, 300};
        playback->cameraLookAt = std::array<float, 3>{0, 0, 100};
        playback->player = CityPlayerPose{{0, 1500, 0}, 0};
        playback->spawnFightOpponent(*opening, *armedTerrain, {0, "Loco_00", {0, 300, 0}, {0, 0, 0}, true}, true);
        playback->updateLocoFight(*opening, *armedTerrain, 16);
        require(playback->fightAiState("Loco_00") && (playback->locoOpponents.at("Loco_00").melee.flags356 & 0x40u),
                "The +428 5 fight NPC has no controller or did not attack.");
        playback->inCinematic = cinematic;
        playback->updateLocoFight(*opening, *armedTerrain, 16);
        return playback->locoOpponents.at("Loco_00").melee.flags356;
    };
    const auto guarded = guard(true), outside = guard(false);
    require(guarded & 0x40u, "An NPC with a controller stopped attacking in a cinematic (0x2ffe8c tests +0x1c).");
    require((guarded & 0x800000u) && !(outside & 0x800000u),
            "NPC::_detect's +356 0x800000 does not follow the cinematic.");
}

void verifyMeleeAi()
{
    auto terrain = flatTerrain();
    RetailRandom48 random;
    [&] {
        // Pursuit and the punch contact (the payphone attacker, ActorAttack(Loco_00, Player)).
        auto opening = meleeTestOpening(0); // facing (0, -1): the player
        CityPlayback playback;
        playback.random48 = &random;
        playback.player = CityPlayerPose{{0, -400, 0}, 0};
        playback.updateLocoFight(opening, terrain, 16);
        require(!playback.payphonePursuer, "Pursuit began before ActorAttack.");
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        playback.payphoneEnabled["Loco_00"] = playback.nextListZeroAdd(); // OG-482: script 17's Enable
        const auto& melee = playback.payphoneMelee;
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.payphonePursuer && (melee.flags356 & 0x40u) && melee.target == std::optional<std::string>("Player"),
                "ActorAttack did not issue NPC::attackTarget(Player).");
        require(melee.clock.animation == 39 && melee.clock.rootMotion && melee.clock.loop,
                "Out of range, the NPC did not run (context 1: civil_man_run, 39).");
        int frames = 0;
        for (; frames < 200 && melee.clock.animation != 89; ++frames) {
            playback.updateLocoFight(opening, terrain, 16);
            require(playback.playerHealth == 300, "The NPC hit the player while out of range.");
        }
        const auto distance = std::abs(playback.payphonePursuer->position[1] - playback.player->position[1]);
        require(melee.clock.animation == 89 && distance <= 150 && distance > 150 - 6.5f,
                "The NPC did not stop in Fists range at combat idle (89).");
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == 288 && melee.clock.animation == 94 && melee.clock.cursor == 0,
                "The first punch did not hit in the frame NPC::attackTarget() threw it (rightpunch 94).");
        require(playback.playerCombat.clock.animation == 84 && melee.punchIndex == 2,
                "The player did not take Character::punched's rightpunch reaction (84), or nextPunch did not run.");
        require(melee.attackDelay >= 500 && melee.attackDelay < 1500 && melee.attackTime == int32_t(playback.meleeRealTimeMs),
                "The attack delay is not lrand48 % (max - min) + min from the attack's time.");
        // The cadence: a hit only from combat idle once the delay has passed; the fourth hit is the uppercut (95),
        // a knockdown (86) the punches cannot hit, then 164 the NPC waits for.
        std::vector<int32_t> hits{94};
        bool sawKnockdown = false, sawGetUp = false;
        for (int step = 0; step < 900; ++step) {
            const auto before = melee;
            const auto healthBefore = playback.playerHealth;
            const auto reactionBefore = playback.playerCombat.clock.animation;
            const auto reactionCursor = playback.playerCombat.clock.cursor;
            playback.updateLocoFight(opening, terrain, 16);
            if (melee.attackTime != before.attackTime)
                require(melee.attackDelay >= 500 && melee.attackDelay < 1500, "An attack delay left [500, 1500).");
            if (playback.playerHealth < healthBefore) {
                require(healthBefore - playback.playerHealth == 12, "A punch did not deal the Fists damage.");
                require(before.clock.animation == 89 &&
                            playback.meleeRealTimeMs > uint32_t(before.attackTime + before.attackDelay),
                        "A punch hit before the attack delay passed or outside combat idle.");
                // The player's reaction updates first: a 164 that ends this frame leaves the player hittable.
                require(reactionBefore != 86 && (reactionBefore != 164 || reactionCursor + 16 >= 700),
                        "A punch hit the knocked-down player.");
                hits.push_back(melee.clock.animation);
            }
            if (playback.playerCombat.clock.animation == 86) {
                sawKnockdown = true;
                require(playback.playerReactionLocked(), "The knockdown did not lock the player.");
            }
            if (playback.playerCombat.clock.animation == 164) sawGetUp = true;
            if (sawGetUp && playback.playerCombat.clock.animation == -1 && hits.size() >= 5) break;
        }
        require(hits.size() >= 5 && hits[1] == 92 && hits[2] == 93 && hits[3] == 95 && hits[4] == 94,
                "The punches did not cycle 94, 92, 93, 95 (s_fistsCombatSequence) on each hit.");
        require(sawKnockdown && sawGetUp, "The uppercut did not knock the player down (86) and up (164).");
        // Out of reach the NPC runs again instead of punching.
        playback.player->position[1] -= 300;
        const auto health = playback.playerHealth;
        for (int step = 0; step < 3; ++step) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == health && (melee.clock.animation == 39 || melee.clock.animation == 94 ||
                                                    melee.clock.animation == 92 || melee.clock.animation == 93 ||
                                                    melee.clock.animation == 95),
                "The NPC punched a player out of reach.");
    }();
    [&] {
        // OG-668: Character::showBloodSplash 0x2f30d5. Character::punch 0x2f710d shows it at the victim's position (the
        // scene node, Character +156 above the ground) raised by half the attacker's own +156 (0x2f7376..0x2f73a6);
        // Character::kick 0x2f6fb9 at the victim's position (0x2f70c6). One scene, grabbed once, restarted by each hit.
        auto opening = armedTestOpening(0);
        opening.actors[0].npcRecord = meleeTestRecord(0x244, 0);
        opening.actors[0].model.nodes[0].translation = {0, 0, 90};
        opening.actors[1].model.nodes[0].translation = {0, 0, 80};
        CityPlayback playback;
        playback.random48 = &random;
        playback.player = CityPlayerPose{{0, -100, 0}, 0};
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        playback.payphoneEnabled["Loco_00"] = playback.nextListZeroAdd(); // OG-482: script 17's Enable
        for (int frame = 0; frame < 40 && playback.playerHealth == 300; ++frame) {
            require(!playback.bloodSplash && !playback.bloodSplashRecord == (frame == 0), "OG-668: a splash without a hit.");
            playback.updateLocoFight(opening, terrain, 16);
        }
        const auto splash = std::dynamic_pointer_cast<CityBloodSplashRecord>(playback.bloodSplashRecord);
        const std::array<float, 3> chest{playback.player->position[0], playback.player->position[1], 80 + 45};
        require(playback.playerHealth == 288 && splash && splash->absolutePosition == chest && splash->position == chest &&
                    playback.bloodSplash == chest,
                "OG-668: the punch's blood splash is not at the victim's position + half the attacker's +156.");
        require(splash->grabs == 1 && splash->restarts == 1 && splash->visible && splash->inRoot &&
                    splash->materialFlags == std::map<std::uint32_t, bool>{{2, false}, {16, true}, {128, false}},
                "OG-668: Character::showBloodSplash's calls on the splash scene are not the original's.");
        for (int frame = 0; frame < 400 && playback.playerHealth == 288; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == 276 && splash->grabs == 1 && splash->restarts == 2 &&
                    playback.bloodSplashRecord == splash,
                "OG-668: the second punch did not restart the one splash scene.");
        // The player's kick of a Character on the ground (-1: Character::isDown).
        CityPlayback fighter;
        fighter.random48 = &random;
        fighter.player = CityPlayerPose{{0, 0, 0}, 0};
        fighter.payphonePursuer = CityPlayerPose{{0, 80, 0}, 0};
        fighter.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        fighter.payphoneEnabled["Loco_00"] = fighter.nextListZeroAdd();
        fighter.payphoneMelee.flags4 = 0x244;
        fighter.payphoneOpponentHealth = 100;
        for (int frame = 0; frame < 60 && !fighter.bloodSplash; ++frame)
            fighter.punchPayphoneOpponent(opening, terrain, 16, frame % 30 == 0, true);
        require(fighter.bloodSplash == std::array<float, 3>{0, 80, 90} && fighter.payphoneOpponentHealth < 100,
                "OG-668: the kick's blood splash is not at the victim's position.");
    }();
    [&] {
        // Facing: an NPC in range facing away turns turnStep (10) degrees a frame before its first punch.
        auto opening = meleeTestOpening(180); // facing (0, 1), away from the player
        CityPlayback playback;
        playback.random48 = &random;
        playback.player = CityPlayerPose{{0, -100, 0}, 0};
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        playback.payphoneEnabled["Loco_00"] = playback.nextListZeroAdd(); // OG-482: script 17's Enable
        int frames = 0;
        for (; frames < 40 && playback.playerHealth == 300; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == 288 && frames >= 15 && frames <= 22,
                "The NPC did not turn to face the player (isFacingTarget, 10 degrees a frame) before punching.");
    }();
    [&] {
        // OG-415 review: the run root motion stops short of a solid wall (crossesWall), as the old pursuit did.
        auto opening = meleeTestOpening(0);
        auto walled = flatTerrain();
        walled.walls = {{{{-100, -40, 0}, {100, -40, 0}, {100, -40, 200}}},
                        {{{-100, -40, 0}, {100, -40, 200}, {-100, -40, 200}}}};
        CityPlayback playback;
        playback.random48 = &random;
        playback.player = CityPlayerPose{{0, -400, 0}, 0};
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        playback.payphoneEnabled["Loco_00"] = playback.nextListZeroAdd(); // OG-482: script 17's Enable
        for (int step = 0; step < 40; ++step) playback.updateLocoFight(opening, walled, 16);
        require(playback.payphonePursuer && playback.payphonePursuer->position[1] > -40 &&
                    playback.payphoneMelee.clock.animation == 39 && playback.playerHealth == 300,
                "The NPC's run crossed a solid wall.");
    }();
    [&] {
        // The player's punch: Character::punched on the NPC with +4 bit 2 (OG-453: the first press goes to the idle,
        // so Character::punch selects 144 idle_to_combat_hand_rightpunch -> flinch 83).
        // OG-423: PlayerTest::attack 0x305a1d -> Character::punch 0x2f710d calls Character::punched in the same
        // call, so the flinch and the damage land in the frame of the press; the clip's later frames add nothing.
        // OG-447: without bit 2 Character::punch's filter (0x2f71cc) reaches no punched: no flinch, no damage.
        auto opening = meleeTestOpening(0);
        for (const uint32_t flags4 : {0x244u, 0x240u}) {
            opening.actors.front().npcRecord = meleeTestRecord(flags4);
            CityPlayback fighter;
            fighter.random48 = &random;
            fighter.player = CityPlayerPose{{0, 0, 0}, 0};
            fighter.payphonePursuer = CityPlayerPose{{0, 80, 0}, 0};
            fighter.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
            fighter.payphoneEnabled["Loco_00"] = fighter.nextListZeroAdd(); // OG-482: script 17's Enable
            fighter.payphoneMelee.flags4 = flags4;
            // OG-453: standing (civil_man_idle 36): at -1 Character::isDown holds, and PlayerTest::attack kicks.
            fighter.payphoneMelee.clock.animation = 36;
            fighter.payphoneMelee.clock.loop = true;
            fighter.payphoneOpponentHealth = 20;
            fighter.punchPayphoneOpponent(opening, terrain, 0, true, true);
            require(fighter.payphoneOpponentHealth == (flags4 & 4 ? 8 : 20) &&
                        fighter.payphoneMelee.clock.animation == (flags4 & 4 ? 83 : 36),
                    "The player's punch did not apply Character::punched in the frame of the press, or reached an "
                    "NPC without +4 bit 2 (Character::punch's filter).");
            fighter.punchPayphoneOpponent(opening, terrain, 50, false, true);
            fighter.punchPayphoneOpponent(opening, terrain, 50, false, true);
            require(fighter.payphoneOpponentHealth == (flags4 & 4 ? 8 : 20),
                    "The player's punch landed a second contact during its clip.");
            fighter.playerCombat.clock.animation = 86; // knocked down: no new punch
            fighter.playerCombat.clock.loop = false;
            fighter.punchPayphoneOpponent(opening, terrain, 50, false, true);
            fighter.punchPayphoneOpponent(opening, terrain, 0, true, true);
            require(!fighter.playerPunching(), "The knocked-down player started a punch.");
        }
    }();
    [&] {
        // NPC against NPC (opcode 46's scripted fights): the uppercut knocks the victim down (86, then -1) and
        // NPC::Update selects 164 once +448 passes 2999 ms.
        auto opening = meleeTestOpening(0);
        auto& friendActor = opening.actors.emplace_back(opening.actors.front());
        friendActor.name = "Juan_00";
        CityPlayback playback;
        playback.random48 = &random;
        playback.player = CityPlayerPose{{20000, 0, 0}, 0};
        playback.spawnFightOpponent(opening, terrain, {0, "Loco_00", {0, 0, 0}, {0, 0, 0}, true}, false);
        playback.spawnFightOpponent(opening, terrain, {0, "Juan_00", {0, -120, 0}, {0, 0, 180}, true}, false);
        auto& loco = playback.locoOpponents.at("Loco_00");
        auto& juan = playback.locoOpponents.at("Juan_00");
        loco.side = CityFightOpponent::Side::hostile;
        juan.side = CityFightOpponent::Side::friendly;
        loco.scriptedMelee = juan.scriptedMelee = true;
        loco.faction = 2; // AttackAsBad / AttackAsGood's +424 stores
        juan.faction = 1;
        loco.health = juan.health = 1000;
        RetailFactions factions;
        factions.init();
        playback.factions = &factions;
        // OG-423: opcode 46 issues NPC::attackTarget(NULL) (getAttackableTarget picks the other faction).
        playback.factionsAttack(opening, terrain);
        require(loco.melee.target == std::optional<std::string>("Juan_00") &&
                    juan.melee.target == std::optional<std::string>("Loco_00"),
                "Opcode 46 did not aim each faction at the other.");
        int frames = 0;
        for (; frames < 2000 && juan.melee.clock.animation != 86; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(juan.melee.clock.animation == 86, "The scripted NPC fight did not reach an uppercut knockdown.");
        for (frames = 0; frames < 200 && juan.melee.clock.animation == 86; ++frames)
            playback.updateLocoFight(opening, terrain, 16);
        require(juan.melee.clock.animation == -1 || juan.melee.clock.animation == 162, "The knockdown did not end down.");
        int down = 0;
        while (down < 400 && juan.melee.clock.animation != 164) {
            playback.updateLocoFight(opening, terrain, 16);
            ++down;
        }
        require(juan.melee.clock.animation == 164 && down == 188,
                "The downed NPC did not get up (164) on the frame +448 passed 2999 ms.");
    }();
    std::cout << "Melee AI pursues, faces, punches on its own frame after the attack delay, cycles the fists, knocks "
                 "down and gets up.\n";
}

void verifyArmedNpc()
{
    const auto terrain = armedTestTerrain();
    RetailRandom48 random;
    const auto armed = [&](CityPlayback& playback) {
        playback.random48 = &random;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
        playback.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        playback.payphoneEnabled["Loco_00"] = playback.nextListZeroAdd(); // OG-482: script 17's Enable
    };
    [&] {
        // The range switch: out of Fists range the NPC equips its +392 Beretta (equipWeapon, goToCombatIdle 50);
        // at 150 cm or less it goes back to Fists (equipWeapon(true), 89); out of range again, the gun again.
        auto opening = armedTestOpening(0);
        CityPlayback playback;
        armed(playback);
        playback.player = CityPlayerPose{{0, -1000, 0}, 0};
        playback.updateLocoFight(opening, terrain, 16);
        const auto& melee = playback.payphoneMelee;
        // NPC::attackTarget(obj) 0x2fe339's equipWeapon(false, false) creates the record's Beretta at once; the
        // first NPC::attackTarget() goes to its gun combat idle (50) without attacking.
        require(melee.weapon.type == 1 && melee.weapon.metatype == 8 && melee.weapon.clip == 12 && melee.weapon.lastShot == 0,
                "NPC::attackTarget(obj) did not equip the record weapon (WeaponManager::createWeapon(1)).");
        require(melee.clock.animation == 50 && melee.attackTime == 0 && (melee.movementFlags & 0x4000000u),
                "The armed NPC did not go to its gun combat idle (50).");
        playback.player->position = {0, -100, 0};
        playback.updateLocoFight(opening, terrain, 16);
        // equipWeapon(true) and goToCombatIdle (89), then (the attack delay is still 0: NPC::attackTarget(obj)
        // equipped the gun at once, so no attack ran at 1000 cm) the first punch (94).
        require(melee.weapon.type == 0 && melee.clock.animation == 94 && melee.attackCount == 1,
                "At 150 cm or less the armed NPC did not switch to Fists (equipWeapon(true), combat idle 89).");
        // The punch ends in combat idle (switchCombatAnimation clears its 0x10000000); out of Fists range again the
        // NPC equips a new gun.
        for (int frame = 0; frame < 60 && melee.clock.animation != 89; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(melee.clock.animation == 89 && melee.weapon.type == 0, "The punch did not end in Fists combat idle.");
        playback.player->position = {0, -1000, 0};
        playback.updateLocoFight(opening, terrain, 16);
        require(melee.weapon.type == 1 && melee.weapon.clip == 12 && melee.clock.animation == 50,
                "Out of Fists range again, no new gun.");
        // NPCWeapon(Loco_00, 0) (NPC +392 = 0): the NPC stays on Fists and runs to the player.
        playback.setNpcWeapon(opening, terrain, "Loco_00", 0);
        require(melee.weapon.type == 0 && playback.npcWeaponTypes.at("Loco_00") == 0,
                "NPCWeapon(0) did not replace the gun by Fists.");
        for (int frame = 0; frame < 60 && melee.clock.animation != 39; ++frame) {
            playback.updateLocoFight(opening, terrain, 16);
            require(melee.weapon.type == 0, "The +392 0 NPC equipped a gun.");
        }
        require(melee.clock.animation == 39, "The +392 0 NPC did not run to the player once its punch ended.");
        // OG-433: NPCWeapon(Loco_00, 1) on the Fists NPC. NPC::SetWeapon 0x2fda11 sets +392 and keeps the Fists (it
        // replaces only a gun); opcode 82's NPC::equipWeapon(0, 0) at 0x33a642 then creates the +392 Beretta
        // (createWeapon(+392) at 0x2fe302: alive, +356 bit 18 clear).
        playback.setNpcWeapon(opening, terrain, "Loco_00", 1);
        require(melee.weapon.type == 1 && melee.weapon.metatype == 8 && melee.weapon.clip == 12 &&
                    playback.npcWeaponTypes.at("Loco_00") == 1,
                "OG-433: NPCWeapon(1) on a Fists NPC did not equip the Beretta (opcode 82's equipWeapon(0, 0)).");
    }();
    [&] {
        // The cadence, the hit test and the damage: in the 800..1200 band the NPC turns, then fires one shot per
        // attack delay (lrand48 % 1000 + 1500 ms) at the end of its 53 clip (200 ms); each hit deals the Beretta's 40,
        // the armour first (PlayerTest::applyDamage), plays 129 and the HUD hit warning; each shot plays 270 and
        // starts a bullet trace from the gun's flash dummy.
        auto opening = armedTestOpening(0);
        CityPlayback playback;
        armed(playback);
        playback.player = CityPlayerPose{{0, -1000, 0}, 0};
        playback.playerHealth = 10000; // every hit counted (no death)
        playback.playerArmor = 30;
        const auto& melee = playback.payphoneMelee;
        std::vector<uint32_t> shotTimes;
        int hits = 0, misses = 0;
        bool armourHit = false, traceExpired = false;
        for (int frame = 0; frame < 3000 && shotTimes.size() < 12; ++frame) {
            const auto shots = playback.npcShots;
            const auto health = playback.playerHealth, armor = playback.playerArmor;
            const auto before = melee;
            playback.meleeSounds.clear();
            playback.hitWarning.reset();
            playback.hitWarnings.clear();
            playback.updateLocoFight(opening, terrain, 16);
            require(playback.payphonePursuer && playback.payphonePursuer->position[1] == 0,
                    "The armed NPC moved while in its firing band.");
            if (playback.npcShots == shots) {
                require(playback.playerHealth == health && playback.playerArmor == armor, "Damage without a shot.");
                if (cityBulletTraces(playback).empty() && !shotTimes.empty())
                    traceExpired = true;
                continue;
            }
            require(playback.npcShots == shots + 1 && before.clock.animation == 53 && melee.clock.animation == 50,
                    "A shot did not fire at the end of the 53 clip (switchCombatAnimation shootThen(50)).");
            require(std::count(playback.meleeSounds.begin(), playback.meleeSounds.end(), 270) == 1,
                    "A Beretta shot did not play sound 270 (Weapon::playShootSound).");
            require(melee.weapon.clip == before.weapon.clip - 1 && melee.weapon.lastShot == playback.meleeRealTimeMs,
                    "Weapon::shoot did not take a round and stamp the shot time.");
            const auto traces = cityBulletTraces(playback);
            require(!traces.empty(), "A shot left no bullet trace.");
            if (shotTimes.empty()) // OG-438 review: a detachedCopy starts without the playback's BulletTraceManager
                require(cityBulletTraces(playback.detachedCopy()).empty(), "detachedCopy shared the bullet traces.");
            const auto trace = traces.back();
            require(trace.start[2] == 126.5f, "The bullet trace does not start at the gun's flash_dummy_gun-node.");
            require(playback.muzzleFlash && (*playback.muzzleFlash)[2] == 126.5f,
                    "Weapon::drawMuzzleFlash did not show the flash at the gun's muzzle.");
            // OG-431: the flash's setVisible(true) time CityRender's flash scene restarts on, and the armed body
            // poseCityActors reports: the gun hangs from r_h_weapon-node, whose flash_dummy_gun-node is the trace start.
            require(melee.weapon.muzzleShownMs[0] == std::optional<uint32_t>(playback.meleeRealTimeMs) &&
                        !melee.weapon.muzzleShownMs[1],
                    "OG-431: Weapon::drawMuzzleFlash's setVisible(true) did not record the flash time.");
            if (shotTimes.empty()) {
                std::vector<CityArmedHand> hands;
                std::vector<CityVertex> vertices(16);
                // The skin's (empty) source mesh, which poseSkinnedMesh looks up by name. OG-448: the copy on the heap.
                const auto drawnOwner = std::make_unique<CityOpening>(opening);
                auto& drawn = *drawnOwner;
                drawn.actors.front().model.meshes.emplace_back();
                poseCityActors(drawn, {CitySkinRange{0, 0, 0}}, playback, vertices.data(), 0.0, std::nullopt, nullptr,
                               nullptr, &hands);
                require(hands.size() == 1 && hands[0].name == "Loco_00" && hands[0].metatype == 8 &&
                            hands[0].muzzleShownMs == melee.weapon.muzzleShownMs,
                        "OG-431: poseCityActors did not report the armed payphone attacker.");
                RetailSceneMatrix dummy = retailSceneIdentity;
                dummy[12] = 25;
                dummy[14] = 6.5f;
                const auto muzzle = retailSceneMultiply(hands[0].rightHand, dummy);
                require(std::abs(hands[0].rightHand[14] - 120) < 1e-3f && std::abs(hands[0].leftHand[14] - 120) < 1e-3f &&
                            std::abs(muzzle[12] - trace.start[0]) < 1e-3f && std::abs(muzzle[13] - trace.start[1]) < 1e-3f &&
                            std::abs(muzzle[14] - trace.start[2]) < 1e-3f,
                        "OG-431: the reported hand weapon node is not the one the bullet trace starts under.");
            }
            if (!shotTimes.empty())
                require(playback.meleeRealTimeMs - shotTimes.back() >= 1500 &&
                            playback.meleeRealTimeMs - shotTimes.back() <= 2500 + 32,
                        "Shots are not one per attack delay (lrand48 % 1000 + 1500 ms).");
            shotTimes.push_back(playback.meleeRealTimeMs);
            const auto lost = (health - playback.playerHealth) + (armor - playback.playerArmor);
            if (lost) {
                ++hits;
                require(lost == 40, "A hit did not deal the Beretta's 40.");
                if (armor > 0) {
                    armourHit = true;
                    require(playback.playerArmor == std::max(0, armor - 40) &&
                                playback.playerHealth == health - std::max(0, 40 - armor),
                            "A hit did not take the armour first (PlayerTest::applyDamage).");
                }
                require(std::count(playback.meleeSounds.begin(), playback.meleeSounds.end(), 129) == 1 &&
                            playback.hitWarning && *playback.hitWarning >= 0 && *playback.hitWarning <= 3,
                        "A hit did not play 129 (Character::shooted) and raise the HUD hit warning.");
                require(playback.hitWarnings == std::vector<int32_t>{*playback.hitWarning},
                        "OG-431: a hit did not queue its hit warning side for CityRender's CHudManager.");
                require(!trace.showImpact, "A hit's bullet trace shows an impact (Weapon::shoot(true)).");
            } else {
                ++misses;
                require(!playback.hitWarning && playback.hitWarnings.empty(), "A miss raised the hit warning.");
            }
        }
        require(shotTimes.size() == 12 && hits >= 3 && misses >= 1 && armourHit && traceExpired,
                "The armed NPC did not fire twelve shots, some hitting (40, armour first), some missing, traces "
                "expiring (BulletTraceManager::OnAnimate).");
        require(melee.weapon.clip == 0, "Twelve shots did not empty the clip (NPC isReady ignores the clip).");
        std::cout << "Armed NPC: " << hits << " of " << shotTimes.size() << " shots hit at 1000 cm.\n";
    }();
    [&] {
        // The NPC shot by another NPC (Character::shooted on a fight opponent): an NPC between the shooter and the
        // player takes the shot (CastRay's nearest body) unless it is of the shooter's faction.
        auto opening = armedTestOpening(0);
        auto& other = opening.actors.emplace_back(opening.actors.front());
        other.name = "Juan_00";
        other.npcRecord = meleeTestRecord(0x244, 0);
        other.npcRecord->fields[4] = 1;
        CityPlayback playback;
        armed(playback);
        playback.player = CityPlayerPose{{0, -1000, 0}, 0};
        playback.spawnFightOpponent(opening, terrain, {0, "Juan_00", {0, -900, 0}, {0, 0, 0}, true}, false);
        auto& juan = playback.locoOpponents.at("Juan_00");
        juan.health = 100000;
        juan.taggedForKill = true;
        for (int frame = 0; frame < 3000 && playback.npcShots < 6; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(playback.npcShots == 6 && juan.health < 100000 && playback.playerHealth == 300,
                "Shots through a fight NPC did not hit that NPC first (CastRay's nearest accepted body).");
        require(juan.melee.clock.animation == 84 || juan.melee.clock.animation == 85 || juan.melee.lastAnimation == 84 ||
                    juan.melee.lastAnimation == 85,
                "The shot NPC did not take Character::shooted's 84 / 85 reaction.");
    }();
    [&] {
        // OG-433: the same shots at an NPC without LevelObject +4 bit 2 (record +4 0x240, not tagged for kill).
        // Character::shoot 0x2f55d1 blocks a CastRay hit that is not the player, not its car and has no +4 bit 2
        // (0x2f5b3c: ldr [hit, #4]; lsls #29; bpl): the shot stops at the NPC with its blood splash and trace, and
        // Character::shooted never runs (no 84 / 85, no damage, no NPC::notifyAttacked). So NPC::applyDamage
        // 0x2fed91's own +4 test is unreachable from this path (the sniper reaches it: city_items playerSniper).
        auto opening = armedTestOpening(0);
        auto& other = opening.actors.emplace_back(opening.actors.front());
        other.name = "Juan_00";
        other.npcRecord = meleeTestRecord(0x240, 0);
        other.npcRecord->fields[4] = 1;
        CityPlayback playback;
        armed(playback);
        playback.player = CityPlayerPose{{0, -1000, 0}, 0};
        playback.spawnFightOpponent(opening, terrain, {0, "Juan_00", {0, -900, 0}, {0, 0, 0}, true}, false);
        auto& juan = playback.locoOpponents.at("Juan_00");
        juan.health = 100000;
        require(!(juan.melee.flags4 & 4u) && !juan.taggedForKill && !juan.melee.target,
                "OG-433: the Juan_00 fixture has +4 bit 2, a kill tag or a target.");
        // A shot whose ray stops at Juan shows Character::showBloodSplash (the player is never hit here).
        bool reacted = false;
        int stopped = 0;
        for (int frame = 0; frame < 12000 && stopped < 3; ++frame) {
            const auto shots = playback.npcShots;
            playback.bloodSplash.reset();
            playback.updateLocoFight(opening, terrain, 16);
            reacted = reacted || juan.melee.clock.animation == 84 || juan.melee.clock.animation == 85 ||
                      juan.melee.lastAnimation == 84 || juan.melee.lastAnimation == 85;
            if (playback.npcShots != shots && playback.bloodSplash) ++stopped;
        }
        require(stopped == 3 && playback.playerHealth == 300,
                "OG-433: shots through an NPC without +4 bit 2 did not stop at it (Character::shoot 0x2f5b3c).");
        require(!reacted && juan.health == 100000 && !juan.melee.target,
                "OG-433: Character::shoot reached Character::shooted on an NPC without +4 bit 2.");
    }();
    [&] {
        // OG-489: a SpawnPoint pedestrian between the armed NPC and the player takes the shots (CastRay's nearest
        // body: its persistent body's owner). Character::shooted (applyDamage 40, NPC::notifyAttacked: SetTarget the
        // shooter, EvNPC 9; the 84 / 85 flinch), then at 0 health its next NPC::Update's Character::Update die(true)
        // (175, +236 0x2000; NPC::die's EvNPC 14 and cash drop), the dead release at the 175 end, the fade and the
        // despawn. The shots then reach the player.
        auto opening = armedTestOpening(0);
        auto pedestrianActor = std::make_unique<CityActor>(opening.actors.front());
        pedestrianActor->name = "PedMan";
        pedestrianActor->payphoneOnly = false;
        pedestrianActor->npcRecord = CityNpcRecord{0x244, {0, 1, 26, 1, 0, 0, 100, 1500, 500, 4000000, 0}};
        for (const auto& [id, name] : cityPedestrianClipNames) pedestrianActor->combatClips.emplace(id, meleeTestClip(id, name));
        opening.payphone->weaponMetatypes[50].object.objectFields[0] = 0x3;
        CityPlayback playback;
        CityItemDropRecorder drops; // OG-490: NPC::die's Item::drop and the puddle
        playback.itemDrops = &drops;
        armed(playback);
        playback.player = CityPlayerPose{{0, -1000, 0}, 0};
        playback.playerHealth = 10000;
        std::optional<CityPlayerPose> pose = CityPlayerPose{{0, -900, 0}, 0};
        pose->groundTriangle = terrain.groundContact(pose->position)->triangle;
        std::optional<CityPedestrianNpc> npc = CityPedestrianNpc::spawned(*pedestrianActor, 107);
        playback.pedestrian = [&](size_t slot) -> CityPlayback::PedestrianSlot {
            if (slot != 0 || !pose) return {};
            return {&*pose, &*npc};
        };
        std::vector<std::pair<int32_t, bool>> deaths;
        playback.recordNpcDeath = [&](int32_t category, bool cop) { deaths.emplace_back(category, cop); };
        std::vector<int32_t> evNpc;
        playback.aiManager()->wanted = [&](const RetailAiEvent& event) {
            if (event.eventId() == 16 && playback.pedestrianNpcCategory(event.subject()) == std::optional<int32_t>(0))
                evNpc.push_back(event.value());
        };
        playback.spawnPedestrianBody(opening, terrain, 0);
        require(npc->physic && playback.pedestrianBodyCount() == 1, "The shot fixture's pedestrian has no body.");
        bool flinched = false, died = false, despawned = false, targeted = false;
        int32_t playerHitAfter = 0;
        for (int frame = 0; frame < 4000 && !despawned; ++frame) {
            playback.updateLocoFight(opening, terrain, 16);
            if (!pose) {
                if (playback.playerHealth < 10000) playerHitAfter = playback.playerHealth;
                if (playerHitAfter) break;
                continue;
            }
            if (npc->melee.clock.animation == 84 || npc->melee.clock.animation == 85) flinched = true;
            if (npc->melee.target == std::optional<std::string>("Loco_00") && !npc->melee.vehicleTarget) targeted = true;
            const auto update = playback.updatePedestrian(opening, terrain, 0, 16);
            if (npc->melee.clock.animation == 175) {
                if (!died)
                    require(npc->health <= 0 && (npc->melee.movementFlags & 0x2000u) && playback.pedestrianDeaths == 1 &&
                                deaths == std::vector<std::pair<int32_t, bool>>{{0, false}} &&
                                drops.drops.size() == 1 && drops.drops[0].amount == 26,
                            "The shot pedestrian's NPC::Update did not die(true) (175, 0x2000, recordDeath, cash).");
                died = true;
            }
            if (update.despawn) {
                playback.releasePedestrianBody(0);
                pose.reset();
                npc.reset();
                despawned = true;
                playback.playerHealth = 10000;
            }
        }
        require(playback.pedestrianShotHits == 3 && flinched && died && despawned && targeted && playback.pedestrianBodyReleases == 1 &&
                    playback.pedestrianFades == 1,
                "The shot pedestrian did not take three Beretta hits, flinch, target its shooter (NPC::notifyAttacked's "
                "SetTarget), die, lose its body, fade and despawn.");
        require(std::count(evNpc.begin(), evNpc.end(), 9) == 3 && std::count(evNpc.begin(), evNpc.end(), 14) == 1,
                "The shot pedestrian's EvNPC 9 (notifyAttacked, each hit) and 14 (NPC::die).");
        (void)playerHitAfter;
    }();
    std::cout << "Armed NPC equips its gun out of Fists range, fists up close, fires per attack delay, hits through "
                 "CastRay, damages armour first.\n";
}

// OG-438 / OG-444: verifyFightAi's script 27 ally and EvNPC 26 range cases, in their own frame (verifyFightAi's
// Debug frame no longer fits the default 1 MB stack with them).
void verifyFightAllyAndSearchRange()
{
    const auto terrain = armedTestTerrain();
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    const auto prepare = [&](CityPlayback& playback, std::array<float, 3> player) {
        playback.random48 = &random;
        playback.factions = &factions;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
        playback.player = CityPlayerPose{player, 0};
    };
    const auto record = [](int32_t category, uint32_t flags4, int32_t faction, int32_t weapon) {
        auto value = meleeTestRecord(flags4, weapon);
        value.fields[0] = category;
        value.fields[4] = faction;
        return value;
    };
    const auto addActor = [](CityOpening& opening, const std::string& name, const CityNpcRecord& value) {
        auto& actor = opening.actors.emplace_back(opening.actors.front());
        actor.name = name;
        actor.npcRecord = value;
        actor.npcFaction = value.fields[4];
    };
    const auto spawn = [&](CityPlayback& playback, const CityOpening& opening, const std::string& name,
                           std::array<float, 3> position, float yaw) -> CityFightOpponent& {
        playback.spawnFightOpponent(opening, terrain, {0, name, position, {0, 0, yaw}, true}, false);
        return playback.locoOpponents.at(name);
    };
    [&] {
        // OG-438: script 27's ally (Juan_00 / LC_00: faction 1, +4 0x240, Fists). After opcode 46 the Loco goes for
        // the player and the ally for the Loco. The ally's punches hurt the Loco (+4 0x244), whose
        // NPC::notifyAttacked (SetTarget(source)) turns it on the ally; the Loco's punches never reach the ally
        // (Character::punch 0x2f710d: a non-player target needs +4 bit 2, 0x2f71cc, then category 5 or 3), so
        // he neither flinches nor loses health. The ally keeps punching below 25 health (the
        // health test is for a faction 2 attacker: 0x31607e, NPC::attackCurrentTarget), and once the Loco is dead finds
        // no other target: goToIdle, 0x40 cleared.
        auto opening = armedTestOpening(180);
        opening.actors.front().npcRecord = record(6, 0x244, 2, 0);
        addActor(opening, "Juan_00", record(6, 0x240, 1, 0));
        CityPlayback playback;
        prepare(playback, {0, 600, 0});
        playback.playerHealth = 100000;
        auto& loco = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        auto& juan = spawn(playback, opening, "Juan_00", {0, -300, 0}, 180);
        playback.factionsAttack(opening, terrain);
        require(loco.melee.target == std::optional<std::string>("Player") &&
                    juan.melee.target == std::optional<std::string>("Loco_00") && juan.melee.weapon.type == 0,
                "Opcode 46 did not aim the Loco at the player and the ally (Fists) at the Loco.");
        int frames = 0;
        for (; frames < 3000 && loco.health == 100; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(loco.health < 100 && loco.melee.target == std::optional<std::string>("Juan_00"),
                "The ally's punch did not hurt the Loco and turn it on the ally (NPC::notifyAttacked).");
        bool flinched = false;
        for (frames = 0; frames < 6000 && loco.health > 0; ++frames) {
            playback.updateLocoFight(opening, terrain, 16);
            const auto a = juan.melee.clock.animation;
            flinched |= a == 84 || a == 85 || a == 86 || a == 162;
            require(juan.health == 100, "The Loco's punch hurt the ally (+4 0x240).");
            if (loco.health > 0 && loco.health <= 25)
                require(juan.melee.target == std::optional<std::string>("Loco_00") && (juan.melee.flags356 & 0x40u),
                        "The faction 1 ally stopped attacking a Loco at or below 25 health.");
        }
        require(loco.health == 0 && !flinched, "The ally did not finish the Loco, or the Loco's punch reached him.");
        for (frames = 0; frames < 10; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(!juan.melee.target && !(juan.melee.flags356 & 0x40u),
                "The ally did not give up the fight once no faction 2 NPC was left (acquireTarget found none).");
    }();
    [&] {
        // OG-444: EvNPC 26's range is twice the weapon's (0x3003a0..0x3003b8: getRange << 1, i2f, then
        // Character::isTargetInRange). An armed guard outside its search radius whose target is inside its cone,
        // beyond the Beretta's 2000 cm but within 4000 cm, takes no EvNPC 26 (no wait, not state 2). NPC::_detect then
        // loses the target (beyond its 2000 cm radius: EvNPC 19, state 10).
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 1);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        playback.playerHealth = 10000;
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) && guard.melee.weapon.type == 1,
                "The guard did not detect the player with its Beretta.");
        guard.pose.position = {1500, 1500, 0}; // 2121 cm from its search origin
        guard.pose.yaw = 0;                    // its front is -Y
        playback.player->position = {1500, 1500 - 3000, 0}; // straight ahead, 3000 cm: range < d < 2 * range
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(10) && !(guard.melee.flags356 & 8u) &&
                    guard.melee.waitDuration != 5,
                "EvNPC 26 was raised for a target in the cone within twice the weapon range.");
    }();
    std::cout << "Opcode 46's faction 1 ally fights a Loco unhurt and keeps on below 25 health; no EvNPC 26 within "
                 "twice the weapon range.\n";
}

// OG-423: opcode 46 0x33ac02 (NPC::attackTarget(NULL) on every faction 1 / 2 NPC, the target from the ported
// getAttackableTarget), the GuardController 0x3420cc that Enable's AIManager::addAI gives a +428 5 NPC (state 3,
// NPC::_detect's EvNPC 18 / 19, NPC::notifyAttacked's EvNPC 9), and no once-hit trigger.
void verifyFightAi()
{
    const auto terrain = armedTestTerrain();
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    const auto prepare = [&](CityPlayback& playback, std::array<float, 3> player) {
        playback.random48 = &random;
        playback.factions = &factions;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, 0, 100};
        playback.player = CityPlayerPose{player, 0};
    };
    // A record: +428 category, LevelObject +4, +424 faction, +392 weapon.
    const auto record = [](int32_t category, uint32_t flags4, int32_t faction, int32_t weapon) {
        auto value = meleeTestRecord(flags4, weapon);
        value.fields[0] = category;
        value.fields[4] = faction;
        return value;
    };
    const auto addActor = [](CityOpening& opening, const std::string& name, const CityNpcRecord& value) {
        auto& actor = opening.actors.emplace_back(opening.actors.front());
        actor.name = name;
        actor.npcRecord = value;
        actor.npcFaction = value.fields[4];
    };
    const auto spawn = [&](CityPlayback& playback, const CityOpening& opening, const std::string& name,
                           std::array<float, 3> position, float yaw) -> CityFightOpponent& {
        playback.spawnFightOpponent(opening, terrain, {0, name, position, {0, 0, yaw}, true}, false);
        return playback.locoOpponents.at(name);
    };
    const auto attackIssued = [](const CityFightOpponent& opponent) {
        return opponent.attacking && opponent.melee.attackIssued && (opponent.melee.flags356 & 0x40u);
    };
    const auto idle = [](const CityFightOpponent& opponent) {
        return !opponent.attacking && !opponent.melee.attackIssued && !(opponent.melee.flags356 & 0x40u) &&
               !opponent.melee.target;
    };
    for (const uint32_t juanFlags4 : {0x244u, 0x240u}) [&] {
        // Opcode 46's targets: the faction 2 and 1 NPCs only (not 5 or 0), a disabled one skipped. Each takes the
        // getAttackableTarget choice: the faction 2 Loco the nearer attackable faction 1 NPC (Juan with +4 bit 2),
        // else the Player; the faction 1 Juan the nearest attackable faction 2 NPC (never the Player).
        auto opening = armedTestOpening(180);
        opening.actors.front().npcRecord = record(6, 0x244, 2, 0);
        addActor(opening, "Juan_00", record(6, juanFlags4, 1, 0));
        addActor(opening, "YakuzaA_00", record(6, 0x244, 5, 0));
        addActor(opening, "GirlA_00", record(6, 0x244, 0, 0));
        addActor(opening, "Loco_01", record(6, 0x244, 2, 0));
        CityPlayback playback;
        prepare(playback, {0, 1500, 0});
        auto& loco = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        auto& juan = spawn(playback, opening, "Juan_00", {0, -300, 0}, 180);
        auto& yakuza = spawn(playback, opening, "YakuzaA_00", {300, 0, 0}, 0);
        auto& girl = spawn(playback, opening, "GirlA_00", {-300, 0, 0}, 0);
        auto& released = spawn(playback, opening, "Loco_01", {0, 300, 0}, 0);
        released.disabled = true;
        require(!playback.fightAiState("Loco_00") && !playback.fightAi,
                "A +428 6 fight NPC got an AIManager controller (Enable adds none for 6).");
        require(idle(loco) && idle(juan), "A fight NPC attacked before opcode 46.");
        playback.factionsAttack(opening, terrain);
        require(attackIssued(loco) && attackIssued(juan),
                "Opcode 46 did not issue NPC::attackTarget(NULL) on the faction 2 and 1 NPCs.");
        require(idle(yakuza) && idle(girl) && idle(released),
                "Opcode 46 reached an NPC of faction 5 or 0, or a disabled NPC.");
        const auto locoTarget = juanFlags4 & 4u ? std::optional<std::string>("Juan_00") : std::optional<std::string>("Player");
        require(loco.melee.target == locoTarget,
                "Opcode 46's faction 2 NPC did not take getAttackableTarget's choice (the attackable Juan, else the "
                "Player).");
        require(juan.melee.target == std::optional<std::string>("Loco_00"),
                "Opcode 46's faction 1 NPC did not take the nearest attackable faction 2 NPC.");
    }();
    [&] {
        // Attack before any hit: after opcode 46 the faction 2 Loco closes and punches the player, unhit. Without
        // it a player's punch (NPC::notifyAttacked: SetTarget(Player), EvNPC 9 with no consumer for a +428 6 NPC)
        // does not start an attack.
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(6, 0x244, 2, 0);
        CityPlayback playback;
        prepare(playback, {0, -400, 0});
        auto& loco = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        for (int frame = 0; frame < 120; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth == 300 && idle(loco), "A fight NPC attacked with no attack trigger.");
        playback.player->position = {0, -80, 0};
        // OG-447: the punch press takes the lock (PlayerTest::getAttackableTarget: the Loco on screen).
        playback.viewFrustum = std::make_shared<const RetailVisibilityFrustum>(
            retailVisibilityFrustum({{0, -500, 300}, {0, 0, 90}}));
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(loco.health == 88 && loco.melee.target == std::optional<std::string>("Player"),
                "The player's punch did not damage the NPC and give it the Player as target (notifyAttacked).");
        require(!loco.attacking && !(loco.melee.flags356 & 0x40u), "A hit started an attack (the once-hit trigger).");
        for (int frame = 0; frame < 300; ++frame) {
            playback.punchLocoOpponent(opening, terrain, 16, false, false);
            playback.updateLocoFight(opening, terrain, 16);
        }
        require(playback.playerHealth == 300 && !(loco.melee.flags356 & 0x40u), "The hit NPC attacked the player.");
        playback.player->position = {0, -400, 0};
        playback.factionsAttack(opening, terrain);
        int frames = 0;
        for (; frames < 400 && playback.playerHealth == 300; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(playback.playerHealth < 300, "After opcode 46 the NPC did not close and punch the player.");
    }();
    [&] {
        // The GuardController of a +428 5 NPC: state 3 at its Enable (clearOnAlert, goToIdle, SetTarget(Player),
        // +356 |= 0x80), no attack while the player is outside the search radius (2000 cm); NPC::_detect raises
        // EvNPC 18 once the player is in sight in front (state 8: NPC::attackTarget(target)), EvNPC 19 once it is
        // lost (state 10: 0x40 cleared, runToLocation), 18 again in state 10 (state 8).
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 0);
        CityPlayback playback;
        prepare(playback, {1900, 1900, 0});
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(3) && (guard.melee.flags356 & 0x80u) &&
                    guard.melee.target == std::optional<std::string>("Player") && !(guard.melee.flags356 & 0x40u) &&
                    !guard.attacking && guard.melee.clock.animation != -1,
                "Enable did not give the +428 5 NPC a GuardController in state 3 (0x80, the Player, idle).");
        for (int frame = 0; frame < 30; ++frame) playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(3) && !(guard.melee.flags356 & 0x40u) &&
                    playback.playerHealth == 300,
                "The guard attacked a player outside its search radius.");
        playback.player->position = {0, -1000, 0};
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) && attackIssued(guard) &&
                    (guard.melee.flags356 & 0x200u),
                "NPC::_detect did not raise EvNPC 18 for the player in sight (GuardController state 8).");
        playback.player->position = {1900, 1900, 0};
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(10) && !(guard.melee.flags356 & 0x240u),
                "NPC::_detect did not raise EvNPC 19 for the lost player (GuardController state 10).");
        playback.player->position = {guard.pose.position[0], guard.pose.position[1] + 300, guard.pose.position[2]};
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) && (guard.melee.flags356 & 0x40u),
                "EvNPC 18 in state 10 did not return the guard to state 8.");
    }();
    [&] {
        // EvNPC 9 (NPC::notifyAttacked) in state 3: a faction 1 NPC's punch makes the guard attack it (state 8,
        // NPC::attackTarget of the new target) while the player stays out of sight.
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 0);
        addActor(opening, "Juan_00", record(6, 0x240, 1, 0));
        CityPlayback playback;
        prepare(playback, {1900, 1900, 0});
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 180);
        auto& juan = spawn(playback, opening, "Juan_00", {0, -100, 0}, 0);
        juan.rangedTarget = "Loco_00"; // ActorAttack(Juan_00, Loco_00): Juan attacks the guard
        int frames = 0;
        for (; frames < 400 && guard.health == 100; ++frames) {
            require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(3) && !(guard.melee.flags356 & 0x40u),
                    "The unhit guard left state 3 with the player out of sight.");
            playback.updateLocoFight(opening, terrain, 16);
        }
        // The guard updates before Juan (actor order): the hit frame's state 8 is EvNPC 9's, not NPC::_detect's.
        require(guard.health < 100 && playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) &&
                    guard.melee.target == std::optional<std::string>("Juan_00") && (guard.melee.flags356 & 0x40u),
                "EvNPC 9 did not take the hit guard to state 8 against its attacker.");
    }();
    [&] {
        // The armed guard shoots during the approach: state 8 from NPC::_detect at 1000 cm draws the record
        // Beretta (NPC::attackTarget(obj)'s equipWeapon) and fires before the player has hit it.
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 1);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        playback.playerHealth = 10000;
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        int frames = 0;
        for (; frames < 600 && playback.npcShots == 0; ++frames) playback.updateLocoFight(opening, terrain, 16);
        require(playback.npcShots > 0 && guard.health == 100 && guard.melee.weapon.type == 1 &&
                    playback.fightAiState("Loco_00") == std::optional<uint32_t>(8),
                "The armed guard did not shoot the approaching player before any hit.");
    }();
    int waitFrames = 0;
    [&] {
        // OG-439: the guard gives up. The player runs beyond the search radius (2000 cm): NPC::_detect's EvNPC 19
        // (state 10: runToLocation to where the player was); NPC::Update's movement branch steers the run and, within
        // the setDestination limit (100 cm), NPC::Stop and EvNPC 1 (state 2: wait(5)); the wait branch raises EvNPC 5
        // once +352 / 1000 exceeds 5 (6000 ms; state 1: runToLocation(+360), +356 |= 0x80000); the arrival's EvNPC 1
        // returns the guard to state 3 (goToIdle, SetTarget(Player), 0x80) at its search origin; a player in sight
        // again is re-acquired (EvNPC 18, state 8).
        const auto wide = armedTestTerrain(8000);
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 0);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        const auto state = [&] { return playback.fightAiState("Loco_00"); };
        const auto distanceTo = [&](std::array<float, 3> point) {
            return std::hypot(guard.pose.position[0] - point[0], guard.pose.position[1] - point[1]);
        };
        playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(8) && attackIssued(guard), "The guard did not detect the player.");
        playback.player->position = {0, -2600, 0};
        playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(10) && !(guard.melee.flags356 & 0x40u) &&
                    (guard.melee.flags356 & 2u) && guard.melee.destination[1] == -2600 &&
                    guard.melee.destinationLimitSquared == 10000,
                "The guard did not run after the player it lost (state 10, runToLocation, limit 100 cm).");
        playback.player->position = {0, -7000, 0}; // the player keeps running
        int runFrames = 0;
        for (; runFrames < 1000 && state() == std::optional<uint32_t>(10); ++runFrames)
            playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(2) && distanceTo({0, -2600, 0}) < 100 &&
                    (guard.melee.flags356 & 0x4008u) == 0x4008u && !(guard.melee.flags356 & 0x43u) &&
                    guard.melee.waitDuration == 5 && guard.melee.waitElapsed == 0 &&
                    guard.melee.clock.animation == 36 && (guard.melee.movementFlags & 0xffu) == 1 &&
                    playback.playerHealth == 300,
                "The guard's run did not end in NPC::Stop (mode byte 1) and EvNPC 1 (state 2: wait(5), idle 36).");
        for (; waitFrames < 1000 && state() == std::optional<uint32_t>(2); ++waitFrames)
            playback.updateLocoFight(opening, wide, 16);
        require(waitFrames == 375 && state() == std::optional<uint32_t>(1) && !(guard.melee.flags356 & 8u) &&
                    (guard.melee.flags356 & 0x80002u) == 0x80002u && guard.melee.destination[0] == 0 &&
                    guard.melee.destination[1] == 0 && guard.melee.clock.animation == 39,
                "The wait did not raise EvNPC 5 after 6000 ms (state 1: runToLocation(+360), 0x80000).");
        int homeFrames = 0;
        for (; homeFrames < 1000 && state() == std::optional<uint32_t>(1); ++homeFrames)
            playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(3) && distanceTo({0, 0, 0}) < 100 &&
                    (guard.melee.flags356 & 0x80u) && !(guard.melee.flags356 & 0x43u) &&
                    guard.melee.target == std::optional<std::string>("Player") && guard.melee.clock.animation == 36,
                "The guard did not return to its search origin and state 3 (idle, the Player, 0x80).");
        for (int frame = 0; frame < 120; ++frame) playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(3) && distanceTo({0, 0, 0}) < 100,
                "The idle guard left state 3 or its post with the player out of sight.");
        playback.player->position = {guard.pose.position[0], guard.pose.position[1] - 400, 0};
        playback.updateLocoFight(opening, wide, 16);
        require(state() == std::optional<uint32_t>(8) && attackIssued(guard),
                "The guard back at its post did not re-acquire the player (EvNPC 18, state 8).");
        std::cout << "Guard give-up: " << runFrames << " run frames, " << waitFrames << " wait frames, " << homeFrames
                  << " frames back to the post.\n";
    }();
    for (const int32_t weapon : {1, 0}) [&] {
        // OG-439: EvNPC 26 (NPC::Update step 3): an armed guard in state 8 farther than 2000 cm from its search origin
        // whose target is not in Character::isTargetInRange(2 * range, cone) goes to state 2 (wait(5): 8 set; 0x40
        // stays, so the attack branch keeps precedence). Not inside the radius, and not with Fists (type 0).
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, weapon);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        playback.playerHealth = 10000;
        auto& guard = spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8) && guard.melee.weapon.type == weapon,
                "The guard did not detect the player with its record weapon.");
        guard.pose.yaw = 0;
        playback.player->position = {0, 800, 0}; // behind the guard (its front is -Y), in its search radius
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8),
                "EvNPC 26 was raised inside the search radius.");
        guard.pose.position = {1500, 1500, 0};
        guard.pose.yaw = 0;
        guard.melee.flags356 |= 0x15u; // movement / path / freeze bits NPC::wait clears (0x17)
        playback.player->position = {1500, 1900, 0};
        playback.updateLocoFight(opening, terrain, 16);
        if (weapon != 0)
            require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(2) && (guard.melee.flags356 & 0x48u) == 0x48u &&
                        !(guard.melee.flags356 & 0x17u) && guard.melee.waitDuration == 5,
                    "The armed guard outside its search radius without the target in range did not take EvNPC 26 to "
                    "state 2.");
        else
            require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8),
                    "EvNPC 26 was raised for a guard with Fists (weapon type 0).");
    }();
    [&] {
        // OG-439: the opponents' clear drops their AIManager (NPC::clean's removeAI): no stale controller, and a new
        // spawn gets a fresh GuardController in state 3.
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(5, 0x244, 2, 0);
        CityPlayback playback;
        prepare(playback, {0, -1000, 0});
        spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        playback.updateLocoFight(opening, terrain, 16);
        require(playback.fightAiState("Loco_00") == std::optional<uint32_t>(8), "The guard did not detect the player.");
        playback.clearFightOpponents();
        require(playback.locoOpponents.empty() && !playback.fightAi && !playback.fightAiState("Loco_00"),
                "Clearing the fight opponents kept their AIManager controllers.");
        playback.player->position = {1900, 1900, 0};
        spawn(playback, opening, "Loco_00", {0, 0, 0}, 0);
        require(playback.fightAi && playback.fightAiState("Loco_00") == std::optional<uint32_t>(3),
                "A guard spawned after the clear did not get a fresh GuardController in state 3.");
        // OG-463: NPC::disable 0x2fec29's AIManager::removeAI (0x2fec50): a disabled guard's controller leaves the
        // session's one AIManager before the next AI event (an EvPlayer here) could reach it.
        {
            auto held = std::make_unique<CityPlayback>();
            auto& copy = *held;
            prepare(copy, {1900, 1900, 0});
            auto& guard = spawn(copy, opening, "Loco_00", {0, 0, 0}, 0);
            require(copy.fightAiState("Loco_00") == std::optional<uint32_t>(3), "The second guard has no controller.");
            guard.disabled = true;
            copy.raisePlayerEvent(opening, terrain, 4);
            require(!copy.fightAiState("Loco_00") && copy.aiManager()->manager().npcControllers().empty(),
                    "A disabled guard kept its AIManager controller.");
        }
        // OG-444: a test step's copy (detachedCopy) never shares the AIManager: one holding a controller cannot be
        // copied (refused), and a copy of one without controllers gets its own.
        bool refused = false;
        try {
            (void)playback.detachedCopy();
        } catch (const std::logic_error&) {
            refused = true;
        }
        require(refused, "detachedCopy shared or copied an AIManager that holds a GuardController.");
        opening.actors.front().npcRecord = record(6, 0x244, 2, 0);
        spawn(playback, opening, "Loco_00", {0, 0, 0}, 0); // the respawn drops the controller (removeAI), adds none
        require(playback.fightAi && !playback.fightAiState("Loco_00"), "The +428 6 respawn kept its controller.");
        // OG-438 review: nor the renderer's impact-scene consumer (a sentinel: detachedCopy never dereferences it).
        playback.bulletTraceView = reinterpret_cast<RetailBulletTraceHost*>(&playback);
        CityItemDropRecorder itemWorld; // OG-490 review: nor the renderer's item world
        playback.itemDrops = &itemWorld;
        auto copy = playback.detachedCopy();
        playback.bulletTraceView = nullptr;
        playback.itemDrops = nullptr;
        require(copy.fightAi && copy.fightAi != playback.fightAi && copy.locoOpponents.count("Loco_00"),
                "detachedCopy shared the playback's AIManager.");
        require(!copy.bulletTraceView && !copy.bulletTraces, "detachedCopy shared the bullet traces or their view.");
        require(!copy.itemDrops, "detachedCopy shared the renderer's item world (CityPlayback::itemDrops).");
    }();
    std::cout << "Opcode 46 aims the faction 1 / 2 NPCs (getAttackableTarget) at once; a GuardController detects, "
                 "loses and re-detects the player, answers a hit, gives up after " << waitFrames
              << " wait frames and returns to its post; no hit starts an attack.\n";
}

} // namespace city_collision

namespace city_collision {
// OG-485: the Characters' persistent bodies (CityCharacterBody, CityPlayback::characterBodies) and Character::hitByCar
// 0x2f6299's damage (retailCharacterHitByCar). Fixtures on the heap.
void verifyCharacterBodies()
{
    // The flat ground's heightmap (as armedTestTerrain) for the bodies' own PhysicAttributes.
    auto mesh = std::make_unique<CityMesh>();
    for (const auto& corner : std::vector<std::array<float, 3>>{{-2000, -2000, 0}, {2000, -2000, 0}, {2000, 2000, 0}, {-2000, 2000, 0}})
        mesh->positions.push_back(corner);
    mesh->buffers = {{"", {}}, {"", {}}, {"", {0, 1, 2, 0, 2, 3}}};
    auto arrays = std::make_unique<CityNavigation>();
    arrays->buffers.resize(3);
    for (auto& buffer : arrays->buffers) {
        const auto count = &buffer == &arrays->buffers[2] ? 2u : 0u;
        buffer.roadFlags.assign(count, 0);
        for (size_t lane = 0; lane < buffer.neighbors.size(); ++lane)
            buffer.neighbors[lane].assign(count, lane < 6 ? UINT16_MAX : 0);
        buffer.overlaps.resize(count);
    }
    arrays->cliffVertexKeys.assign(mesh->positions.size() * 2, 0);
    {
        b2AABB bounds;
        bounds.lowerBound.Set(-1000, -1000);
        bounds.upperBound.Set(1000, 1000);
        auto vehicles = std::make_unique<CityVehicleWorld>(); // after the world: destroyed first
        auto world = std::make_unique<b2World>(bounds, b2Vec2(0, 0), true);
        world->SetContactListener(&vehicles->listener());
        world->SetContactFilter(&vehicles->filter());
        auto height = std::make_unique<RetailHeightTerrain>(*mesh, *arrays);
        // PlayerTest(b2World*) 0x303701: category 2, mask 0xffff, no PhysicAttributes yet (group 0), SetMass 0.01.
        auto player = std::make_unique<CityCharacterBody>(*vehicles, *world, *height, true, std::array<float, 3>{40, 300, 0},
                                                          nullptr);
        require(player->player() && player->alive() && player->categoryBits() == 2 && player->groupIndex() == 0 &&
                    player->mass() == 0.01f && player->owner().levelCategory == 8 && vehicles->characterBodies() == 1,
                "PlayerTest's body: category 2, group 0, mass 0.01 (SetMass 0x3039a0), owner category 8.");
        const auto start = player->positionCm();
        require(std::abs(start[0] - 40) < 1e-3f && std::abs(start[1] - 300) < 1e-3f, "PlayerTest's body is not at the pose.");
        bool threw = false;
        try {
            CityCharacterBody second(*vehicles, *world, *height, true, {0, 0, 0}, nullptr);
        } catch (const std::logic_error&) {
            threw = true;
        }
        require(threw && vehicles->characterBodies() == 1, "A second PlayerTest body in one world must throw.");
        // Character::initPhysic 0x2f4465: category 4, group = its own PhysicAttributes' index + 1, SetMassFromShapes
        // (density 1 x pi 0.5^2), owner category 5.
        auto npc = std::make_unique<CityCharacterBody>(*vehicles, *world, *height, false, std::array<float, 3>{-300, -300, 0},
                                                       nullptr);
        require(!npc->player() && npc->categoryBits() == 4 && npc->groupIndex() >= 1 &&
                    std::abs(npc->mass() - 0.785398f) < 1e-5f && npc->owner().levelCategory == 5 &&
                    vehicles->characterBodies() == 2,
                "An NPC's body: category 4, group index + 1, SetMassFromShapes, owner category 5.");
        // The world frame integrates the root velocities: 60 ms is 3 fixed 1/60 s steps; the player's velocity is zeroed
        // after the loop (0x2e09c4 / 0x2e09c6), an NPC's is not.
        CityVehicleCallees callees;
        CityVehicleStatistics statistics;
        player->setRootVelocity(2, 0);
        npc->setRootVelocity(0, 1);
        vehicles->stepCharacters(60, callees, statistics, {0, 0, 0});
        const auto moved = player->positionCm(), npcMoved = npc->positionCm();
        require(vehicles->frames() == 1 && std::abs(moved[0] - 50) < 0.01f && std::abs(moved[1] - 300) < 0.01f &&
                    player->linearVelocity() == std::array<float, 2>{0, 0},
                "The player's body did not integrate 3 steps of 2 m/s (10 cm) and lose its velocity.");
        require(std::abs(npcMoved[0] + 300) < 0.01f && std::abs(npcMoved[1] + 295) < 0.01f &&
                    npc->linearVelocity() == std::array<float, 2>{0, 1},
                "The NPC's body did not integrate 3 steps of 1 m/s (5 cm) and keep its velocity.");
        // allowSleep (the PlayerTest def's +0x28 = 1): idle, the player's body sleeps; a plain velocity store does not
        // wake it, Character::updateAnimation's root store does (the inlined WakeUp at 0x2f37cc).
        npc->setLinearVelocity(0, 0);
        for (int frame = 0; frame < 40; ++frame) vehicles->stepCharacters(50, callees, statistics, {0, 0, 0});
        const auto asleep = player->positionCm();
        player->setLinearVelocity(2, 0);
        vehicles->stepCharacters(50, callees, statistics, {0, 0, 0});
        require(player->positionCm() == asleep, "A velocity store moved the sleeping player's body.");
        player->setRootVelocity(2, 0);
        vehicles->stepCharacters(50, callees, statistics, {0, 0, 0});
        require(player->positionCm()[0] > asleep[0] + 9, "The root velocity did not wake the player's body.");
        // Character::SetPosition (place), removeCollisions / resetCollisions (the filter kept for the restore).
        player->place({100, 200, 0});
        require(std::abs(player->positionCm()[0] - 100) < 1e-3f && std::abs(player->positionCm()[1] - 200) < 1e-3f,
                "Character::SetPosition did not place the body.");
        // removeCollisions: the player's circle overlapping the NPC's is not pushed; resetCollisions: it is again.
        // (ContactListener::Add reads the player's +372 for any pair with the player's body: a bound Character.)
        struct Idle final : CityCharacterBody::CharacterBodyHost {
            std::array<float, 3> front() override { return {0, -1, 0}; }
            std::array<float, 3> right() override { return {1, 0, 0}; }
            bool dying() override { return false; }
            bool dead() override { return false; }
            std::int32_t health() override { return 100; }
            void hitByCar(std::int32_t, float, RetailVehicle&) override { throw std::logic_error("no car here"); }
            void setTarget(RetailVehicle&) override { throw std::logic_error("no car here"); }
            void lockPlayerControls() override { throw std::logic_error("no car here"); }
            void killedByPlayerVehicle() override { throw std::logic_error("no car here"); }
            std::uint32_t playerCarState372() override { return 0; }
            std::int32_t npcCategory428() override { return 5; }
            bool npcHasPathToFollow() override { return false; }
            std::uint32_t npcFlags356() override { return 0; }
            std::array<float, 3> position() override { return {0, 0, 0}; }
            std::array<float, 3> destination() override { return {0, 0, 0}; }
            void setDestination(const std::array<float, 3>&, std::int32_t) override {}
            void runToLocation(const std::array<float, 3>&) override {}
        };
        auto idle = std::make_unique<Idle>();
        player->bind(idle.get());
        npc->bind(idle.get());
        const auto npcAt = npc->positionCm();
        RetailJumpController jump(vehicles->playerPhysicsOwner());
        {
            // OG-644: a Jump surface across both Characters' way, 1 m deep, rising 0..100 cm along +Y (its col2).
            RetailPhysicsBodyData ramp{nullptr, std::nullopt, {0, 0, 100, 100}, true, 5};
            b2BodyDef definition;
            definition.position.Set(0, 10);
            definition.userData = &ramp;
            b2PolygonDef box;
            box.SetAsBox(8, 0.5f);
            auto* surface = world->CreateBody(&definition);
            auto* shape = surface->CreateShape(&box);
            const auto rejects = [](auto call) {
                try {
                    call();
                } catch (const std::logic_error&) {
                    return true;
                }
                return false;
            };
            // Before bindJump no height query reads the ramp: the dispatch stops instead of storing it unseen.
            for (auto* who : {player.get(), npc.get()})
                require(rejects([&] { vehicles->filter().ShouldCollide(shape, who->collisionBody()->GetShapeList()); }) ==
                            (who->linearVelocity()[1] > 0),
                        "A resting Character entered a Jump surface.");
            npc->setLinearVelocity(0, 3);
            require(rejects([&] { vehicles->filter().ShouldCollide(shape, npc->collisionBody()->GetShapeList()); }),
                    "A Character without a bound jump state took a Jump surface.");
            require(rejects([&] { player->bindJump(nullptr); }) && rejects([&] { npc->bindJump(&jump); }),
                    "A body took another owner's jump state.");
            player->bindJump(&jump);
            npc->bindJump(nullptr);
            for (auto* who : {player.get(), npc.get()}) {
                const float x = who == npc.get() ? -300.f : 300.f;
                who->place({x, 850, 0});
                require(who->composeHeight({x, 1000, 0}, 0) == 0, "A Character short of the ramp stands on it.");
                for (int frame = 0; frame < 60; ++frame) {
                    who->setRootVelocity(0, 3);
                    vehicles->stepCharacters(1000. / 60, callees, statistics, {0, 0, 0});
                }
                require(std::abs(who->positionCm()[0] - x) < 0.01f && who->positionCm()[1] > 1100,
                        "The ramp stopped a Character walking up it.");
                require(std::abs(who->composeHeight({x, 975, 0}, 0) - 25) < 0.01f && who->owner().currentJumpState == 1 &&
                            who->composeHeight({x, 975, 0}, 40) == 40 && who->composeHeight({x, 1100, 0}, 3) == 3,
                        "GetHeight over the ramp: the higher of the ramp and the ground.");
                require(who->composeHeight({x, 2600, 0}, 3) == 3 && who->owner().currentJumpState == 0 &&
                            who->composeHeight({x, 975, 0}, 0) == 0,
                        "1500 cm away the ramp is not dropped.");
                who->setLinearVelocity(0, 0);
            }
            world->DestroyBody(surface);
            player->place({100, 200, 0});
            npc->place({npcAt[0], npcAt[1], 0});
        }
        player->removeCollisions();
        require(player->collisionsRemoved() && player->categoryBits() == 2, "removeCollisions lost the saved filter.");
        player->place({npcAt[0] + 60, npcAt[1], 0});
        vehicles->stepCharacters(60, callees, statistics, {0, 0, 0});
        require(std::abs(player->positionCm()[0] - (npcAt[0] + 60)) < 0.01f, "A body without collisions was pushed.");
        player->resetCollisions();
        require(!player->collisionsRemoved(), "resetCollisions did not restore the filter.");
        for (int frame = 0; frame < 5; ++frame) vehicles->stepCharacters(60, callees, statistics, {0, 0, 0});
        require(player->positionCm()[0] > npcAt[0] + 61, "resetCollisions' filter did not collide with the NPC again.");
        player->setGroupIndex(3);
        require(player->groupIndex() == 3, "The player's PhysicAttributes group did not reach the shape.");
        player->bind(nullptr);
        npc.reset();
        require(vehicles->characterBodies() == 1, "Character::cleanPhysic did not remove the NPC's body.");
        player.reset();
    }
    // Character::hitByCar 0x2f6299's damage, clip and tails.
    struct Victim final : RetailHitByCarVictim {
        bool isPlayerValue = true, seated = false;
        int32_t max = 300, hp = 300, rand = 0;
        std::vector<std::string> calls;
        std::uint32_t movementFlags() override { return seated ? 0x10000u : 0u; }
        bool isPlayer() override { return isPlayerValue; }
        int32_t maxHealth() override { return max; }
        void applyDamage(int32_t amount, bool bypass) override
        {
            hp -= amount;
            calls.push_back("damage(" + std::to_string(amount) + "," + std::to_string(bypass) + ")");
        }
        int32_t health() override { return hp; }
        void setAnimation(int32_t id, float speed) override
        {
            calls.push_back("anim(" + std::to_string(id) + "," + std::to_string(static_cast<int>(speed)) + ")");
        }
        void die() override { calls.push_back("die"); }
        void setNpcHitByCar() override { calls.push_back("npcHit"); }
        void setPlayerHitByCar() override { calls.push_back("playerHit"); }
        void playSound(int32_t id) override { calls.push_back("sound(" + std::to_string(id) + ")"); }
        int32_t lrand48() override { return rand; }
    };
    const auto run = [](Victim victim, int32_t direction, float speed) {
        auto v = std::make_unique<Victim>(std::move(victim));
        retailCharacterHitByCar(*v, direction, speed);
        return v->calls;
    };
    using Calls = std::vector<std::string>;
    // The player: max / 3 x 0.29999998 under 50 km/h (300 -> 29, the float truncation), max / 3 at 50 or more; the
    // armour bypassed; clip speed 1 or 2; lrand48 % 100 < 50 plays 151, else 129.
    require(run(Victim{}, 0, 30.f) == Calls{"damage(29,1)", "anim(19,1)", "playerHit", "sound(151)"},
            "Player hit under 50 km/h.");
    Victim fast;
    fast.rand = 150;
    require(run(fast, 2, 50.f) == Calls{"damage(100,1)", "anim(18,2)", "playerHit", "sound(129)"}, "Player hit at 50 km/h.");
    require(run(Victim{}, 3, 30.f)[1] == "anim(17,1)" && run(Victim{}, 6, 30.f)[1] == "anim(20,1)" &&
                run(Victim{}, 5, 30.f)[1] == "anim(21,1)" && run(Victim{}, 8, 30.f)[1] == "playerHit",
            "Character::hitByCar's direction clips (17..21, none for 8).");
    Victim seatedVictim;
    seatedVictim.seated = true;
    require(run(seatedVictim, 0, 99.f).empty(), "A seated Character (+236 0x10000) took a car hit.");
    // An NPC: max x 0.29999998 under 50, max at 50 or more; die once its health is gone, then NPC::setHitByCar(true).
    Victim npcVictim;
    npcVictim.isPlayerValue = false;
    npcVictim.max = 100;
    npcVictim.hp = 100;
    require(run(npcVictim, 1, 20.f) == Calls{"damage(29,1)", "anim(19,1)", "npcHit"}, "NPC hit under 50 km/h.");
    require(run(npcVictim, 1, 80.f) == Calls{"damage(100,1)", "anim(19,2)", "die", "npcHit"}, "NPC killed by a car.");

    // CityPlayback: bodies only once the renderer enables them; the walk feeds PlayerTest's body, the world frame moves
    // the pose; a detached copy has none; a dead fight NPC's body is released and not made again.
    auto terrain = std::make_unique<CityTerrain>(armedTestTerrain());
    auto opening = std::make_unique<CityOpening>(meleeTestOpening(0));
    opening->runSpeed = 300;
    auto playback = std::make_unique<CityPlayback>();
    playback->player = CityPlayerPose{{0, -400, 0}, 0};
    playback->walk(*opening, *terrain, {0, 1}, 16, {0, 1, 0});
    require(playback->characterBodyCount() == 0 && playback->player->position[1] > -400,
            "Without the renderer's bodies the walk must move the pose (pre-OG-485).");
    playback->player = CityPlayerPose{{0, -400, 0}, 0};
    playback->prepareCharacterBodies(*opening, *terrain);
    require(playback->characterBodyCount() == 1, "The renderer's prepare made no PlayerTest body.");
    playback->walk(*opening, *terrain, {0, 1}, 16, {0, 1, 0});
    require(playback->player->position[1] == -400 && playback->player->walking,
            "With a body the walk moved the pose itself instead of the body's velocity.");
    for (int frame = 0; frame < 10; ++frame) {
        if (frame) playback->walk(*opening, *terrain, {0, 1}, 16, {0, 1, 0});
        const auto before = playback->characterWorldFrames(*terrain);
        require(playback->stepCharacterWorld(*opening, *terrain, 16, before), "No Character-only world frame.");
    }
    // 160 ms: 9 fixed steps of 3 m/s (5 cm each).
    require(playback->characterWorldSteps == 10 && std::abs(playback->player->position[1] + 355) < 0.05f &&
                std::abs(playback->player->position[0]) < 0.01f,
            "PlayerTest::UpdateSceneNode did not read the integrated body (45 cm in 9 steps).");
    require(playback->detachedCopy().characterBodyCount() == 0, "A detached copy kept the bodies.");
    playback->payphoneAttack = CityActorAttack{"Loco_00", "Player"};
    playback->payphonePursuer = CityPlayerPose{{300, 300, 0}, 0};
    playback->payphoneOpponentHealth = 100;
    playback->prepareCharacterBodies(*opening, *terrain);
    require(playback->characterBodyCount() == 2, "The payphone attacker's Enable made no body.");
    playback->payphoneOpponentHealth = 0;
    playback->prepareCharacterBodies(*opening, *terrain);
    playback->payphoneOpponentHealth = 100;
    playback->prepareCharacterBodies(*opening, *terrain);
    require(playback->characterBodyCount() == 1, "A dead NPC's body was not released, or was made again.");
    playback.reset();
    std::cout << "OG-485: Character bodies (PlayerTest and initPhysic parameters, integration, sleep and the root "
                 "velocity's wake, SetPosition, collisions) and Character::hitByCar's damage.\n";
}
} // namespace city_collision
