// city_collision_test (OG-448 split): the retail-data checks of the asset mode (scripts, opening, payphone, retry).
#include "city_collision_fixture.h"
#include "retail_collada_animator.h" // OG-546: the door animators
#include "retail_vehicle.h" // OG-419: the parked car's chassis

#include <tuple> // OG-496

namespace city_collision {
// OG-458: GSFailure::draw2d's text 4 for a death (0x305a) and an arrest (0x305d) beside 0x304d, which presentCity
// draws by RetailGSFailure::captionText.
void verifyFailureTitles(const CityOpening::VehicleProtection& protection)
{
    require(protection.deathTitle == "YOU BEEN MURKED" && !protection.arrestTitle.empty() &&
            protection.arrestTitle != protection.deathTitle && protection.arrestTitle != protection.failureTitle,
            "Opening failure did not load GSFailure's death and arrest titles (0x305a, 0x305d).");
}

// OG-646: the retail Transformations MoveTo (24) of the Player turns or moves to, against the records' other readers: the
// script object index (names, positions) and the respawn targets (rotation, GetMatID / GetTriID).
void verifyRetailScriptTransformations(const CityAssets& city)
{
    const auto transformations = loadRetailScriptTransformations(city);
    const auto index = buildRetailScriptObjectIndex(city, city.metatypes);
    size_t expected = 0;
    for (const auto& [name, record] : index.objects) {
        const bool transformation = record.tag == 6 || record.tag == 10 || record.tag == 13;
        expected += transformation;
        const auto found = transformations.find(name);
        require(transformation == (found != transformations.end()),
                ("OG-646: the Transformations are not the index's: " + name).c_str());
        if (transformation)
            require(found->second.position == record.position && found->second.playerTeleport &&
                        found->second.actor == name,
                    ("OG-646: a Transformation is not its name's first record: " + name).c_str());
    }
    require(expected == transformations.size() && expected > 100, "OG-646: the retail city's Transformations.");
    const auto respawns = loadCityRespawnTargets(city);
    const auto& prison = transformations.at("Respawn_Prison01");
    const auto& authored = respawns.back();
    require(authored.actor == "Respawn_Prison01" && prison.rotationDegrees == authored.rotationDegrees &&
                prison.targetMaterial == authored.targetMaterial && prison.targetTriangle == authored.targetTriangle,
            "OG-646: a Transformation's rotation or GetMatID / GetTriID.");
    std::cout << "OG-646: " << expected << " retail Transformations load for MoveTo of the Player\n";
}

// OG-468: PlayerTest::Respawn's teleport candidates in the retail data: GameObjectManager list 2's metatype-125
// objects in load order (cityparts districts in index order, records in file order).
void verifyRetailRespawnTargets(const CityAssets& city)
{
    require(city.metatypes.find("Respawn") == 125, "metatypes.gmap does not give Respawn metatype 125.");
    const auto targets = loadCityRespawnTargets(city);
    struct Expected {
        const char* name;
        std::array<float, 3> position;
        float yaw;
    };
    const std::array<Expected, 8> expected{{
        {"Respawn_00", {-46599, -30971, 682}, 0},  {"Respawn_01", {-25132, -26798, -10}, 40},
        {"Respawn_00", {860, -17404, 116}, 80},    {"Respawn_01", {16004, -39990, 110}, -90},
        {"Respawn_00", {54641, 7874, 67}, 180},    {"Respawn_01", {39531, -21234, -1392}, 0},
        {"Respawn_00", {-28374, -1378, 1358}, 166}, {"Respawn_Prison01", {187409, 8958, 9}, -90},
    }};
    require(targets.size() == expected.size(), "The retail city does not have eight list-2 Respawn objects.");
    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& target = targets[i];
        require(target.actor == expected[i].name && target.position == expected[i].position &&
                    target.rotationDegrees == std::array<float, 3>{0, 0, expected[i].yaw} && target.playerTeleport,
                "A retail Respawn object is out of list order or has the wrong pose.");
        // Each sits on the ground: Marker +72 / +76 name a heightmap triangle (cityTransformationTriangle).
        require(target.targetMaterial < 60000, "A retail Respawn object has no heightmap reference.");
    }
    // The prison marker is nearest to the prison; a point between two markers takes the strictly nearer one.
    require(cityNearestRespawnTarget(targets, {187000, 9000, 0}) == size_t{7}, "Respawn did not pick the prison.");
    require(cityNearestRespawnTarget(targets, {0, -17000, 0}) == size_t{2}, "Respawn did not pick suburbs Respawn_00.");
    std::cout << "OG-468: PlayerTest::Respawn's eight list-2 metatype-125 targets load in GameObjectManager order\n";

    // OG-471: a synthetic district (heap fixture, the retail metatypes.gmap catalogue) with metatype-125 records outside
    // list 2, which the retail data has none of: getObjectList(2) (0x304ace) never walks a list-1 object or a SpawnPoint
    // (GameObjectManager::Load links none), and a list-2 object of another metatype fails `cmp #0x7d` (0x304af2).
    const auto synthetic = std::make_unique<CityAssets>();
    synthetic->metatypes = city.metatypes;
    std::vector<unsigned char> bytes;
    const auto word = [](std::vector<unsigned char>& out, int32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<unsigned char>(static_cast<uint32_t>(value) >> shift));
    };
    const auto text = [&](std::vector<unsigned char>& out, const std::string& value) {
        word(out, static_cast<int32_t>(value.size()));
        out.insert(out.end(), value.begin(), value.end());
    };
    // A type-10 marker record: GameObjectBasic (name, objectFields, model, node, pool, position, rotation, scale), then
    // Structs::Marker +72 / +76.
    const auto marker = [&](int32_t type, const std::string& name, int32_t list, std::array<int32_t, 3> position) {
        std::vector<unsigned char> record;
        word(record, type);
        text(record, name);
        for (const auto field : std::array<int32_t, 4>{3, list, 400, -1}) word(record, field);
        text(record, "");
        text(record, "");
        word(record, 0);
        for (const auto coordinate : position) word(record, coordinate);
        for (int i = 0; i < 3; ++i) word(record, 0);
        for (int i = 0; i < 3; ++i) word(record, 100);
        word(record, 0);
        word(record, 0);
        word(bytes, static_cast<int32_t>(record.size()));
        bytes.insert(bytes.end(), record.begin(), record.end());
    };
    word(bytes, 4);
    marker(10, "Respawn_List1", 1, {100, 0, 0});     // metatype 125 in list 1: nearest, never a candidate
    marker(9, "Respawn_SpawnPoint", 2, {50, 0, 0});  // a SpawnPoint: GameObjectManager::Load returns NULL
    marker(10, "Respawn_List2", 2, {9000, 0, 0});    // the one candidate
    marker(10, "Checkpoint_List2", 2, {10, 0, 0});   // list 2, another metatype
    require(city.metatypes.find("Checkpoint_List2") != 125, "The synthetic district's non-Respawn name is metatype 125.");
    synthetic->districts.emplace_back();
    synthetic->districts.back().objectsPath = "og471/synthetic_objects.gmap";
    synthetic->districts.back().objects = std::move(bytes);
    const auto listTwo = loadCityRespawnTargets(*synthetic);
    require(listTwo.size() == 1 && listTwo[0].actor == "Respawn_List2" &&
                listTwo[0].position == std::array<float, 3>{9000, 0, 0},
            "PlayerTest::Respawn's teleport took a metatype-125 object outside GameObjectManager list 2, a SpawnPoint, or "
            "a list-2 object of another metatype.");
    require(cityNearestRespawnTarget(listTwo, {0, 0, 0}) == size_t{0}, "Respawn did not pick the list-2 object.");
    std::cout << "OG-471: a synthetic district's list-1 Respawn, SpawnPoint and other-metatype records are no teleport "
                 "target\n";
}

namespace {
// OG-459: poseRetailDoor runs in phases (scripts, spawns, opening, retry, payphone, vehicle), in the original order;
// the context carries what a phase builds and a later phase reads. Each phase is its own Debug frame (a single
// function was 114.7 KiB at 3c958fd). The draw data a later phase poses is on the heap, built in place.
struct RetailDoorContext {
    ResourceFileSystem& assets;
    const CityAssets& city;
    CitySpawnPool& retailPool;
    const CityDrawData& ambientGeometry;
    CityAnimationLibraries& libraries;
    const std::vector<CitySpawnMesh>& ambientMeshes;
    const CityOpening* opening = nullptr;
    std::unique_ptr<CityDrawData> markerDraw; // the opening phase's first prepareCityView
    std::unique_ptr<CityDrawData> geometry;   // its second
    const CityActor* actor = nullptr;         // the opening vehicle actor
    double followReadyMs = 0;
};

// Script VM checks: actor movement commands, startup, script 17's mission title, chapter starts, the shipped save.
void retailDoorScripts(ResourceFileSystem& assets)
{
    const auto inventory = auditCityScripts(assets);
    const auto program = loadCityScriptProgram(assets);
    RetailScriptExecution scripts(program);
    std::array<size_t, 4> movementCounts{};
    for (const auto& script : program) {
        for (const auto& command : script) {
            if (command.opcode != 25 && command.opcode != 26 && command.opcode != 34 && command.opcode != 35) continue;
            const auto cue = decodeCityScriptActorMovement(command);
            ++movementCounts.at(static_cast<size_t>(cue.action));
        }
    }
    // Action order walkTo, runTo, runPath (35, 36 commands), walkPath (34, 12 commands).
    require(movementCounts == std::array<size_t, 4>{264, 161, 36, 12},
            "Retail actor destination/path command coverage changed.");
    std::cout << "473 retail actor movement commands validated.\n";
    using ScriptState = RetailScriptState;
    scripts.reset(0, false);
    require(inventory.chapterStarts == std::vector<uint32_t>{94, 32, 45, 48, 52, 67} &&
            scripts.state(94) == ScriptState::active && scripts.state(17) == ScriptState::locked,
            "Retail chapter startup data or default new-game activation changed.");
    std::vector<uint32_t> startupDispatch;
    unsigned startupRefreshes = 0;
    using Phase = RetailCinematicPhase;
    auto startupPhase = Phase::gameplay;
    std::vector<CityScriptCamera> startupCameras;
    std::vector<uint8_t> startupOpacity;
    std::vector<int32_t> startupAnimations;
    std::vector<std::pair<CityAudioAction, uint32_t>> startupAudio;
    unsigned startupSaves = 0;
    RetailMissionHooks startupMission{nullptr, {}, {}, [&] { return startupPhase; },
        [&](Phase phase, bool) { startupPhase = phase; },
        [&](const CityScriptCamera& camera) { startupCameras.push_back(camera); },
        [&](uint8_t opacity) { startupOpacity.push_back(opacity); },
        [&](int32_t animation) { startupAnimations.push_back(animation); }};
    startupMission.missionState = [] { return 0; };
    startupMission.menuDepth = [] { return 0; };
    startupMission.controlsLocked = [] { return true; };
    startupMission.playerScriptedMovement = [] { return false; };
    RetailTravelHooks startupTravel;
    startupTravel.occupiedVehicle = [] { return std::string_view{}; };
    const auto tickStartup = [&] { scripts.tick(16, 0, [&](const CityScriptCommand& command, int32_t) {
        startupDispatch.push_back(command.opcode);
        return false;
    }, [&] { ++startupRefreshes; }, [&] { ++startupSaves; }, false, &startupTravel,
        [&](const CityAudioCue& cue) { startupAudio.emplace_back(cue.action, cue.soundId); },
        &startupMission); };
    tickStartup();
    require(startupDispatch.empty() && startupRefreshes == 1 && startupPhase == Phase::enteringStartup,
            "Retail startup did not request its cinematic transition.");
    startupPhase = Phase::startup;
    tickStartup();
    require(startupDispatch.empty() && startupRefreshes == 5 &&
            startupCameras.size() == 2 && startupCameras[0].scene == "SceneCamera_C2M0_08" &&
            startupCameras[0].transitionMs == 0 && startupCameras[1].scene == "SceneCamera_C2M0_07" &&
            startupCameras[1].transitionMs == 20000,
            "Retail startup did not dispatch its two scene cameras in authored order.");
    for (int frame = 0; frame < 2500 && scripts.state(94) == ScriptState::active; ++frame) {
        if (startupPhase == Phase::leavingStartup) startupPhase = Phase::gameplay;
        tickStartup();
    }
    require(startupDispatch.empty() && startupRefreshes == 15 && startupSaves == 1 &&
            scripts.state(94) == ScriptState::locked && scripts.state(17) == ScriptState::active &&
            startupAnimations == std::vector<int32_t>{1, -1} &&
            startupAudio == decltype(startupAudio){{CityAudioAction::playOnce, 4}, {CityAudioAction::stop, 4}} &&
            !startupOpacity.empty() && startupOpacity.front() == 255 && startupOpacity.back() == 255,
            "Retail startup failed to reach the scripted handoff with its fade, sound, and animation commands.");
    int32_t openingMissionState = 0;
    std::optional<uint32_t> openingMissionId;
    auto openingHost = startupMission;
    openingHost.controlsLocked = [] { return false; };
    openingHost.missionState = [&] { return openingMissionState; };
    openingHost.startMission = [&](uint32_t id, int32_t duration) {
        require(duration == -1, "Retail mission did not request its default title duration.");
        openingMissionId = id;
        openingMissionState = 1;
    };
    scripts.tick(16, 0, [](const CityScriptCommand&, int32_t) -> bool {
        throw std::runtime_error("Retail opening advanced past the mission title gate.");
    }, [] {}, [] {}, false, &startupTravel, {}, &openingHost);
    require(openingMissionId == 0 && openingMissionState == 1 && startupPhase == Phase::gameplay,
            "Script 17 did not start retail mission 0 and wait for its title.");
    for (const auto id : inventory.chapterStarts) {
        scripts.reset(0, false, id);
        require(scripts.state(id) == ScriptState::active, "Retail chapter startup could not be activated.");
    }
    if (const std::unique_ptr<IFileStream> save(assets.openResource(retailSaveFilename)); save) {
        // OG-183: ScriptManager::loadGame(false) 0x33ef25 over the shipped save (retailCheckpointLoadGame).
        SaveBytes bytes(static_cast<size_t>(save->size()));
        save->seek(0);
        require(save->read(bytes.data(), bytes.size()) == bytes.size(), "Could not read the shipped retail save.");
        require(retailCheckpointLoadGame(bytes, scripts).loaded, "SaveGame::LoadAndApply refused the shipped save.");
        require(scripts.state(17) == ScriptState::active && scripts.state(94) == ScriptState::locked,
                "Supplied retail save did not restore script 17 in place of new-game startup.");
    }
}

// The spawn pool: ambient idle clips, SpawnPoint car bindings, police slots, spawn group binding.
void retailDoorSpawns(RetailDoorContext& context)
{
    auto& assets = context.assets;
    const auto& city = context.city;
    auto& retailPool = context.retailPool;
    const auto& ambientGeometry = context.ambientGeometry;
    auto& libraries = context.libraries;
    const auto& ambientMeshes = context.ambientMeshes;
    require(ambientMeshes.size() == retailPool.capacity() && ambientGeometry.skins.empty(),
            "Ambient meshes did not retain their own skin ranges.");
    size_t animatedSlots = 0;
    for (size_t slot = 0; slot < ambientMeshes.size(); ++slot) {
        if (city.spawnMetatypes.at(retailPool.metatype(slot)).objectType != 5) continue;
        const auto& mesh = ambientMeshes[slot];
        require(mesh.actor->fightIdle && !mesh.skins.empty(), "Missing retail idle clip or ambient skin.");
        const double duration = mesh.actor->fightIdle->durationMs;
        require(duration > 0, "Retail ambient idle clip has no duration.");
        std::vector<CityVertex> first(mesh.source.size()), middle(mesh.source.size()), loop(mesh.source.size());
        poseCitySpawnMesh(mesh, {500, 500, 30}, {0, 0, 45}, 0, first.data());
        poseCitySpawnMesh(mesh, {500, 500, 30}, {0, 0, 45}, duration * 0.37, middle.data());
        poseCitySpawnMesh(mesh, {500, 500, 30}, {0, 0, 45}, duration, loop.data());
        const auto samePosition = [](const CityVertex& a, const CityVertex& b) { return a.position == b.position; };
        require(!std::equal(first.begin(), first.end(), middle.begin(), samePosition) &&
                std::equal(first.begin(), first.end(), loop.begin(), samePosition),
                "Retail ambient idle did not deform the mesh and loop at the clip boundary.");
        ++animatedSlots;
    }
    require(animatedSlots > 0, "The retail spawn pool has no animated character slots.");
    {
        // OG-524 review: CityPlayback::addPedestrianAi refuses an NPC +428 other than 0..3 and 6 (AIManager::addAI
        // 0x340455's GuardController 5 is not bound for pedestrians): no retail SpawnPoint NPC metatype has one.
        std::set<int32_t> categories;
        for (size_t slot = 0; slot < ambientMeshes.size(); ++slot)
            if (const auto& actor = ambientMeshes[slot].actor; actor && actor->npcRecord) {
                const auto category = actor->npcRecord->fields[0];
                require(category == 0 || category == 1 || category == 2 || category == 3 || category == 6,
                        "A retail SpawnPoint NPC metatype has an NPC +428 addPedestrianAi refuses.");
                // FatCop (48) is the one +428 3 (the police Warden 161 is +428 6: CivPassiveController).
                require((category == 3) == (retailPool.metatype(slot) == 48),
                        "A retail SpawnPoint NPC's +428 3 is not FatCop's (48).");
                categories.insert(category);
            }
        require(categories == std::set<int32_t>{0, 1, 2, 3, 6}, "The retail SpawnPoint NPC +428 values changed.");
    }
    {
        // OG-332: every SpawnPoint car metatype as the player's car: Vehicle::Load's Structs::Car fields over the
        // spawn model and the player's car clips (Vehicle::isLowVehicle over Car text +108).
        std::map<uint8_t, const CityActor*> spawnActors;
        size_t carMetatypes = 0;
        for (size_t slot = 0; slot < ambientMeshes.size(); ++slot)
            spawnActors.emplace(retailPool.metatype(slot), ambientMeshes[slot].actor.get());
        for (const auto& [id, actor] : spawnActors) carMetatypes += city.spawnMetatypes.at(id).objectType == 3;
        const auto playerModel = loadCityScene(assets, "./char_pthug.bdae");
        const auto cars = loadCitySpawnCars(assets, city, spawnActors, playerModel, libraries);
        require(carMetatypes > 0 && cars.size() == carMetatypes, "Not every SpawnPoint car metatype has a player car binding.");
        for (const auto& [id, car] : cars) {
            const auto record = readCityVehicleDefinition(city.metatypes.records.at(id));
            const auto& spawn = *spawnActors.at(id);
            require(car.actor.name == spawn.name && car.actor.scale == spawn.scale && !car.actor.fightIdle,
                    "A SpawnPoint car binding is not its spawn model.");
            require(car.actor.vehicleHealth == record.vehicleWords[(128 - 72) / 4] &&
                    car.actor.vehicleMaxHealth == record.vehicleWords[(156 - 72) / 4],
                    "A SpawnPoint car binding did not take Vehicle::Load's health words.");
            const bool low = retailVehicleEnterAnimIsLow(record.textFields.at(108));
            require(car.seated && car.seated->name == (low ? "car_seated_idle_low" : "car_seated_idle_hi") && car.clips,
                    "A SpawnPoint car binding has no seated clip for its enterAnim height.");
            for (size_t side = 0; side < 2; ++side) {
                const auto& clips = (*car.clips)[side];
                require(clips.open.durationMs > 0 && clips.enter.durationMs > 0 && clips.close.durationMs > 0 &&
                        clips.exit.durationMs > 0, "A SpawnPoint car binding has an empty player car clip.");
                require(record.textFields.at(side == 0 ? 132 : 172).empty() == car.actor.doorClips[side].empty(),
                        "A SpawnPoint car binding did not load its Car door library.");
            }
        }
        // OG-489 / OG-501: a SpawnPoint pedestrian's clips (cityPedestrianClipNames, with NPC::flee's run 39 / 44 / 188)
        // are the anim_ingame.bdae clips of their Character animation ids.
        size_t pedestrianActors = 0;
        for (const auto& [id, actor] : spawnActors) {
            if (!actor || !actor->npcRecord) continue;
            ++pedestrianActors;
            for (const auto& [clipId, name] : cityPedestrianClipNames) {
                const auto clip = actor->combatClips.find(clipId);
                require(clip != actor->combatClips.end() && clip->second.source &&
                            clip->second.source->index == uint32_t(clipId) && clip->second.name == name,
                        "A SpawnPoint pedestrian clip is not the anim_ingame.bdae clip of its Character animation id.");
            }
        }
        require(pedestrianActors > 0, "No SpawnPoint pedestrian actor carries its NPC record.");
        // OG-696: a pedestrian's own clip is drawn at his body, however far its root track travels (Character::
        // updateAnimation 0x2f367a..0x2f368a puts the root back on the scene node after every evaluation).
        size_t drawnClips = 0, travellingClips = 0;
        float farthest = 0;
        for (const auto& mesh : ambientMeshes) {
            if (!mesh.actor || !mesh.actor->npcRecord || mesh.skins.empty()) continue;
            std::vector<CityVertex> drawn(mesh.source.size());
            for (const auto& [clipId, name] : cityPedestrianClipNames) {
                const auto& clip = mesh.actor->combatClips.at(clipId);
                for (const auto& channel : clip.channels)
                    if (channel.transform == CityAnimationTransform::translation && channel.target == "Bip01-node") {
                        const auto a = sampleRetailAnimationChannel(channel, 0);
                        const auto b = sampleRetailAnimationChannel(channel, int32_t(clip.durationMs));
                        travellingClips += std::hypot(b[0] - a[0], b[1] - a[1]) > 150;
                    }
                for (const double part : {0., 0.5, 0.99}) {
                    poseCitySpawnMesh(mesh, {500, 500, 30}, {0, 0, 45}, 0, drawn.data(), false,
                                      {&clip, clip.durationMs * part});
                    double x = 0, y = 0;
                    for (const auto& vertex : drawn) {
                        x += vertex.position[0];
                        y += vertex.position[1];
                    }
                    farthest = std::max(farthest, float(std::hypot(x / drawn.size() - 500, y / drawn.size() - 500)));
                }
                ++drawnClips;
            }
        }
        std::cout << "OG-696: " << drawnClips << " pedestrian clips (" << travellingClips << " with a root travel over 1.5 m)"
                  << " drawn; the middle of the mesh is at most " << farthest << " cm from the body.\n";
        require(travellingClips > 0 && farthest < 100, "A pedestrian's clip is drawn away from his body.");
    }
    for (const auto metatype : {38, 48, 161}) {
        std::array<std::optional<size_t>, 3> police{};
        for (auto& slot : police) slot = retailPool.acquire(static_cast<uint8_t>(metatype));
        require(police[0] && police[1] && police[2] && !retailPool.acquire(static_cast<uint8_t>(metatype)),
                "An authored police metatype did not resolve to exactly three spawn slots.");
        for (const auto slot : police) require(retailPool.release(*slot), "Could not release a retail police slot.");
    }
    for (const auto& district : city.districts) {
        for (const auto& point : district.spawnPoints) {
            const auto& group = city.spawnGroups.at(point.group);
            require(group.objectType == point.objectType && group.metatypes.size() == point.values.size() &&
                    std::equal(group.metatypes.begin(), group.metatypes.end(), point.values.begin()),
                    "Retail spawn point did not bind to its authored group.");
            require(group.choose(0) == group.metatypes.front() &&
                    group.choose(static_cast<uint32_t>(group.metatypes.size() * 2 - 1)) == group.metatypes.back(),
                    "Retail spawn group modulo selection changed.");
        }
    }
}

// The loaded opening: locomotion, navigation, HUD, LOD, materials, markers, startup playback, factions, vehicle data.
void retailDoorOpening(RetailDoorContext& context)
{
    auto& assets = context.assets;
    const auto& city = context.city;
    auto& retailPool = context.retailPool;
    const auto& ambientMeshes = context.ambientMeshes;
    const auto& opening = *context.opening;
    require(opening.walk.name == "move_walk" && opening.run.name == "move_run" &&
                opening.walk.source && opening.walk.source->index == 202 &&
                opening.run.source && opening.run.source->index == 188 &&
                opening.runSpeed > opening.walkSpeed && opening.walkSpeed > 0,
            "Retail interactive running and cinematic walking do not retain their distinct original clips/speeds.");
    std::cout << "Player locomotion: run " << opening.runSpeed << " cm/s, cinematic walk "
              << opening.walkSpeed << " cm/s.\n";
    {
        // OG-439: the melee AI's Character animation ids are anim_ingame.bdae clip indices (41
        // civil_man_walk_to_idle is NPC::Stop's getSpecificAnimation(212) in context 1).
        const auto fighter = std::find_if(opening.actors.begin(), opening.actors.end(), [](const CityActor& actor) {
            return actor.payphoneOnly && actor.npcRecord && !actor.combatClips.empty();
        });
        require(fighter != opening.actors.end(), "No retail fight NPC carries the melee clips.");
        for (const auto& [id, name] : cityMeleeClipNames) {
            const auto clip = fighter->combatClips.find(id);
            require(clip != fighter->combatClips.end() && clip->second.source &&
                        clip->second.source->index == uint32_t(id) && clip->second.name == name,
                    "A melee clip is not the anim_ingame.bdae clip of its Character animation id.");
        }
    }
    require(opening.heightMap.meshes.size() == 1, "Retail opening heightmap mesh changed.");
    const auto& heightMesh = opening.heightMap.meshes.front();
    const auto& openingPoints = city.districts.at(opening.district).spawnPoints;
    require(!openingPoints.empty(), "Missing retail opening spawn points.");
    size_t linkedTriangles = 0, totalSpawns = 0;
    for (const auto& district : city.districts) {
        totalSpawns += district.spawnPoints.size();
        for (const auto& point : district.spawnPoints)
            linkedTriangles += point.terrainTriangle(heightMesh).has_value();
    }
    std::cout << linkedTriangles << '/' << totalSpawns << " world spawn terrain links resolved.\n";
    require(linkedTriangles == totalSpawns, "Retail spawn point had an invalid world terrain triangle.");
    size_t roadFlagCount = 0, movingPoints = 0;
    using Material = CityNavigation::Material;
    const auto& navigation = opening.navigation;
    require(navigation.materialBuffers.at(static_cast<size_t>(Material::road)) == 1 &&
            navigation.materialBuffers.at(static_cast<size_t>(Material::cliff)) == 3 &&
            navigation.cliffVertexKeys.size() == 14542 && navigation.cliffTriangles.size() == 15156,
            "Retail navigation material or cliff tables changed.");
    size_t cliffFaces = 0, cliffVertices = 0;
    for (size_t vertex = 0; vertex < heightMesh.positions.size(); ++vertex) {
        const auto faces = navigation.cliffFaces(static_cast<uint16_t>(vertex));
        cliffVertices += !faces.empty();
        cliffFaces += faces.size();
        for (const auto face : faces)
            require(face.vertices(heightMesh).has_value(), "A retail cliff face did not resolve.");
    }
    require(cliffVertices == 3850 && cliffFaces == 15156, "Retail cliff face links changed.");
    std::cout << cliffFaces << " cliff face links across " << cliffVertices << " heightmap vertices.\n";
    size_t overlapCount = 0;
    for (const auto& buffer : navigation.buffers)
        for (const auto& overlaps : buffer.overlaps) overlapCount += overlaps.size();
    require(overlapCount == 27472, "Retail navigation overlap table changed.");
    std::cout << overlapCount << " retail navigation overlap links resolved.\n";
    size_t edgeLinks = 0, boundaryEdges = 0, waypoints = 0;
    for (size_t buffer = 0; buffer < navigation.buffers.size(); ++buffer) {
        for (size_t triangle = 0; triangle < navigation.buffers[buffer].roadFlags.size(); ++triangle) {
            const CityNavigation::TriangleRef source{static_cast<uint16_t>(buffer),
                                                     static_cast<uint16_t>(triangle * 3)};
            for (size_t edge = 0; edge < 3; ++edge) {
                const auto target = navigation.neighbor(source, edge);
                edgeLinks += target.has_value();
                boundaryEdges += !target;
                if (target) waypoints += CityNavigation::edgeWaypoint(heightMesh, source, *target, {}).has_value();
            }
        }
    }
    require(edgeLinks && boundaryEdges && !navigation.neighbor({0, 1}, 0),
            "Retail navigation edge links or boundary sentinel changed.");
    std::cout << edgeLinks << " retail navigation edge links, " << boundaryEdges << " boundaries.\n";
    require(waypoints > 0 && waypoints <= edgeLinks, "Retail navigation edge waypoints were unavailable.");
    std::vector<CityNavigation::TriangleRef> movingTriangles;
    for (const auto& point : openingPoints)
        if (point.objectType == 3) movingTriangles.push_back({point.terrainBuffer, point.terrainIndexOffset});
    require(movingTriangles.size() > 1, "Missing retail moving spawn endpoints.");
    const auto spawnRoute = navigation.findRoute(heightMesh, movingTriangles.front(), movingTriangles.back());
    require(spawnRoute.size() > 2 && spawnRoute.front().indexOffset == movingTriangles.front().indexOffset &&
            spawnRoute.back().indexOffset == movingTriangles.back().indexOffset,
            "Could not find a route between retail moving spawn points.");
    for (size_t i = 1; i < spawnRoute.size(); ++i)
        require(CityNavigation::edgeWaypoint(heightMesh, spawnRoute[i - 1], spawnRoute[i], {}).has_value(),
                "Retail route included a transition without an edge waypoint.");
    require(navigation.findRoute(heightMesh, {0, 1}, movingTriangles.back()).empty(),
            "Route accepted an unaligned triangle offset.");
    std::cout << spawnRoute.size() << " triangles in retail spawn-point route.\n";
    std::cout << waypoints << '/' << edgeLinks << " retail edge links yielded shared-vertex waypoints.\n";
    std::set<unsigned> roadSpeeds;
    for (const auto& buffer : opening.navigation.buffers) roadFlagCount += buffer.roadFlags.size();
    for (const auto& district : city.districts) {
        for (const auto& point : district.spawnPoints) {
            if (point.objectType != 3) continue;
            const auto flags = opening.navigation.roadFlags(point);
            require(flags.has_value(), "Moving spawn point had no world road flag.");
            roadSpeeds.insert(*flags >> 6);
            ++movingPoints;
        }
    }
    require(movingPoints > 0 && roadFlagCount > movingPoints && !roadSpeeds.empty(),
            "Retail moving spawn road metadata was empty.");
    std::cout << roadFlagCount << " retail triangle flag bytes, " << movingPoints
              << " moving spawn points with road flags, " << roadSpeeds.size() << " speed codes.\n";
    const auto minimap = loadRetailMinimap(assets);
    const auto hud = loadRetailStatusHud(assets);
    // OG-162: the star blink is RetailHudWantedMeter (retail_wanted meterCases, WANTED.md).
    const auto& armor = hud.gauges[armorGauge];
    const auto& life = hud.gauges[lifeGauge];
    require(armor.layers[1].image.width == 171 && armor.layers[1].y == 17 &&
            armor.layers[2].x == 543 &&
            life.layers[1].image.width == 171 && life.layers[1].y == 8 &&
            std::any_of(armor.layers[1].image.bgra.begin(), armor.layers[1].image.bgra.end(),
                        [](uint32_t pixel) { return (pixel >> 24) != 0; }) &&
            std::any_of(life.layers[1].image.bgra.begin(), life.layers[1].image.bgra.end(),
                        [](uint32_t pixel) { return (pixel >> 24) != 0; }) &&
            retailGaugeFillLeft(171, 100, 200) == 86 && retailGaugeFillLeft(171, 200, 200) == 0 &&
            retailGaugeFillLeft(171, 0, 300) == 171, "Retail HUD gauge frames or integer fill clipping changed.");
    // OG-506: CarBar(sprite, 112, 113, 114): CityRender divides CarBar::update's fillLeft (in the background frame's
    // first-module width, Gauge's fillWidth) by the fill layer's width, so the two must agree; the frames sit in the
    // right-side bars (BAR_CAR* 371..558) like the life and armor bars.
    const auto& carBar = hud.gauges[carGauge];
    require(carBar.layers[0].image.width == carBar.layers[1].image.width && carBar.layers[1].image.width == 171 &&
                carBar.layers[0].x >= 371 && carBar.layers[2].x + int32_t(carBar.layers[2].image.width) <= 558 &&
                std::any_of(carBar.layers[1].image.bgra.begin(), carBar.layers[1].image.bgra.end(),
                            [](uint32_t pixel) { return (pixel >> 24) != 0; }),
            "Retail CarBar gauge frames 112..114 changed.");
    for (const auto& glyph : hud.cashGlyphs)
        require(std::any_of(glyph.bgra.begin(), glyph.bgra.end(), [](uint32_t pixel) { return pixel >> 24; }),
                "Retail cash glyph has no visible pixels.");
    require(formatRetailCash(0, RetailLanguage::english) == "$0" &&
            formatRetailCash(1234567, RetailLanguage::english) == "$1,234,567" &&
            formatRetailCash(9999, RetailLanguage::french) == "9999 $" &&
            formatRetailCash(10000, RetailLanguage::french) == "10 000 $" &&
            formatRetailCash(1234, RetailLanguage::german) == "1.234 $" &&
            formatRetailCash(1234, RetailLanguage::italian) == "1 234$" &&
            formatRetailCash(1234, RetailLanguage::japanese) == "1.234 $" &&
            formatRetailCash(12345, RetailLanguage::spanish) == "$12 345",
            "Retail cash currency placement or grouping changed.");
    RetailHealthBlink blink;
    blink.update(149, 499);
    require(!blink.hideFill, "Health fill blinked before 500 ms.");
    blink.update(149, 1);
    require(blink.hideFill, "Low health fill remained visible at 500 ms.");
    blink.update(149, 500);
    require(!blink.hideFill, "Low health fill did not return at 1000 ms.");
    blink.update(150, 500);
    require(!blink.hideFill, "Health fill blinked at the healthy threshold.");
    const auto benchLod = readCityLodGroup(loadCityScene(assets, "bench_wood_00.bdae"));
    require(benchLod.levels.size() == 3 && benchLod.select(1000.f * 1000) != benchLod.select(6000.f * 6000) &&
            !benchLod.select(7100.f * 7100), "Retail bench LOD thresholds did not decode.");
    const auto dealerSign = readCityLodGroup(loadCityScene(assets, "dale_deal_sign.bdae"));
    require(dealerSign.levels.size() == 3 && dealerSign.maximumSquared == 8000.f * 8000 &&
            dealerSign.select(8000.f * 8000).has_value() && !dealerSign.select(8001.f * 8001),
            "Retail dealer sign lost its adjacent LOD assignments.");
    require(opening.vehicleObjective && opening.vehicleObjective->icon == 46 &&
            minimap.checkpointAnimationId == 46 && opening.checkpoint,
            "WaitStolen highlight did not resolve to the retail minimap animation.");
    const auto factory = loadCityScene(assets, "s_factory_03.bdae");
    const auto factoryMesh = std::find_if(factory.meshes.begin(), factory.meshes.end(),
        [](const CityMesh& mesh) { return mesh.name == "s_factory_05-mesh"; });
    require(factoryMesh != factory.meshes.end() && !factoryMesh->colors.empty() &&
            factoryMesh->secondaryColors.size() == factoryMesh->positions.size() &&
            factoryMesh->colors.front() == std::array<float, 4>{1, 1, 1, 1} &&
            factoryMesh->secondaryColors.front() == std::array<float, 4>{68.f / 255, 56.f / 255, 56.f / 255, 1},
            "Factory mesh lost its distinct secondary BGRA vertex colors.");
    const auto suburbs = loadCityScene(assets, "suburbs_low.bdae");
    const auto suburbsMesh = std::find_if(suburbs.meshes.begin(), suburbs.meshes.end(),
        [](const CityMesh& mesh) { return mesh.name == "Object72-mesh"; });
    require(suburbsMesh != suburbs.meshes.end() && !suburbsMesh->auxiliaryTexCoords.empty() &&
            suburbsMesh->auxiliaryTexCoords.size() == suburbsMesh->positions.size() &&
            std::abs(suburbsMesh->auxiliaryTexCoords.front()[0] - 6216.0876f) < 0.002f &&
            std::abs(suburbsMesh->auxiliaryTexCoords.front()[1] - 2658.3771f) < 0.002f,
            "Suburbs mesh did not decode the distinct auxiliary texture coordinates.");
    const auto hospitalSign = loadCityScene(assets, "hospital_logo_00.bdae");
    const auto& hospitalMaterial = hospitalSign.materials.at("hospital_logo_00_mat");
    require(hospitalMaterial.mode == CityMaterialMode::alphaChannel && hospitalMaterial.texture == "props_alpha_02.tga" &&
            hospitalMaterial.additionalTextures.empty() && hospitalSign.images ==
                std::vector<std::string>{"props_alpha_02.tga", "props_alpha_01.tga"},
            "Hospital sampler selection confused an unused image-list entry with a bound texture.");
    require(loadCityScene(assets, "p_fire_00.bdae").materials.at("p_fire_00").mode == CityMaterialMode::additive &&
            loadCityScene(assets, "health_crate.bdae").materials.at("props_00").mode == CityMaterialMode::alphaChannel,
            "Retail fire additive precedence or health-crate opacity selection changed.");
    const auto parkingLight = loadCityScene(assets, "light_park_00.bdae");
    require(!parkingLight.meshes.empty() && parkingLight.meshes.front().colors.size() > 1 &&
            parkingLight.meshes.front().colors[1] == std::array<float, 4>{1, 1, 172.f / 255, 1},
            "Retail parking light lost literal primary RGBA color channels.");
    const auto& highlight = *opening.vehicleObjective;
    require(std::filesystem::path(highlight.model.path).filename() == "target_car.bdae" &&
            !highlight.model.nodes.empty() && highlight.animation.durationMs &&
            !highlight.animation.channels.empty(),
            "WaitStolen did not load the animated retail vehicle highlight.");
    CityPlayback approach;
    require(!approach.vehicleObjectivePosition(opening), "Vehicle marker was visible before the walking checkpoint.");
    approach.timeAfterCheckpointMs = opening.checkpoint->nextTutorial.startMs;
    require(approach.vehicleObjectivePosition(opening) == opening.actors.at(*opening.vehicleActor).position,
            "WaitStolen marker did not appear over the authored vehicle.");
    approach.vehicle = CityVehiclePose{{100, 200, 300}, 0};
    require(approach.vehicleObjectivePosition(opening) == approach.vehicle->position,
            "WaitStolen marker ignored the live vehicle position.");
    const auto staticOpeningOwner = std::make_unique<CityOpening>();
    auto& staticOpening = *staticOpeningOwner;
    staticOpening.district = opening.district;
    const auto staticCity = prepareCityView(city, staticOpening);
    require(staticCity.terrain.walls.size() > 100, "Retail external collision planes did not reach the world.");
    require(!staticCity.terrain.jumpRamps.empty(), "Retail jump surfaces did not reach the world.");
    std::cout << staticCity.terrain.jumpRamps.size() << " authored jump ramps.\n";
    std::cout << staticCity.terrain.walls.size() << " authored district collision-plane triangles.\n";
    size_t hospitalBindings = 0;
    for (const auto& district : city.districts)
        for (const auto& node : district.scene.nodes)
            for (const auto& instance : node.geometry) {
                if (std::filesystem::path(instance.sourcePath).filename() != "hospital_logo_00.bdae") continue;
                const auto& library = cityGeometryLibrary(city, district.scene, instance);
                const auto mesh = std::find_if(library.meshes.begin(), library.meshes.end(),
                    [&](const CityMesh& value) { return value.name == instance.meshName; });
                require(mesh != library.meshes.end(), "Placed hospital mesh is missing.");
                for (size_t buffer = 0; buffer < mesh->buffers.size(); ++buffer) {
                    const auto material = resolveCityMaterial(city, district.scene, library, instance, *mesh, buffer);
                    require(citySurfaceMaterialMode(material, true) == CityMaterialMode::alphaChannel &&
                            material.texture == "props_alpha_02.tga" && material.additionalTextures.empty(),
                            "Actual placed hospital material did not retain its indexed alpha-channel binding.");
                    ++hospitalBindings;
                }
            }
    require(hospitalBindings, "Retail fixture did not resolve a placed hospital instance.");
    context.markerDraw.reset(new CityDrawData(prepareCityView(city, opening)));
    auto& markerDraw = *context.markerDraw;
    size_t hospitalSurfaces = 0, shadowSurfaces = 0;
    for (const auto& surface : markerDraw.surfaces) {
        require(surface.node != nullptr, "A rendered mesh buffer lost its original node sorting metadata.");
        shadowSurfaces += surface.node->renderingLayer == 1;
        if (surface.texture == "props_alpha_02.tga" && surface.materialMode == CityMaterialMode::alphaChannel &&
            surface.additionalTextures.empty()) {
            require(surface.materialMode == CityMaterialMode::alphaChannel && surface.tintAndCutoff[3] == 0,
                    "Resolved placed hospital surfaces must use alpha-channel blending, not alpha-reference.");
            ++hospitalSurfaces;
        }
    }
    require(hospitalSurfaces && shadowSurfaces,
            "Retail fixtures did not cover placed hospital materials and layer-1 character/vehicle shadows.");
    const auto policeCar = retailPool.acquire(38);
    require(policeCar.has_value(), "Retail police car has no spawn geometry slot.");
    const auto& policeFootprint = ambientMeshes[*policeCar].footprint;
    require(policeFootprint.radius > 0, "Retail police car has no measured traffic footprint.");
    const auto& trafficTerrain = markerDraw.terrain;
    const auto& trafficSpawnPoints = city.districts[opening.district].spawnPoints;
    const auto movesOnRoad = [&](const CitySpawnPoint& point) {
        if (point.objectType != 3) return false;
        const auto ground = trafficTerrain.groundContact(point.position, std::nullopt, 300, 300);
        if (!ground) return false;
        CityPlayerPose pose{point.position, point.rotation[2]};
        pose.position[2] = ground->height;
        pose.groundTriangle = ground->triangle;
        CityAmbientDrive drive;
        for (int frame = 0; frame < 20; ++frame) drive.advance(trafficTerrain, pose, policeFootprint, 30, 33);
        return pose.groundTriangle && pose.groundTriangle != ground->triangle;
    };
    require(std::any_of(trafficSpawnPoints.begin(), trafficSpawnPoints.end(), movesOnRoad),
            "Ambient car could not cross an authored Santa Monica road edge.");
    require(retailPool.release(*policeCar), "Could not return the retail police car slot.");
    size_t propCutouts = 0;
    for (size_t surfaceIndex = 0; surfaceIndex < markerDraw.districtSurfaceCount; ++surfaceIndex) {
        const auto& surface = markerDraw.surfaces[surfaceIndex];
        const auto name = std::filesystem::path(surface.texture).filename();
        if (name != "props_alpha.tga" && name != "props_alpha_01.tga") continue;
        require(surface.materialMode == CityMaterialMode::alphaReference && surface.tintAndCutoff[3] == 0.5f,
                "Retail prop alpha-reference override was not applied after material resolution.");
        ++propCutouts;
    }
    require(propCutouts > 0, "No retail prop alpha-test surfaces were found.");
    std::cout << propCutouts << " retail prop alpha-test surfaces.\n";
    require(markerDraw.terrain.groundNavigation.size() == markerDraw.terrain.ground.size(),
            "Opening ground triangles lost their navigation references.");
    const auto cliffBuffer = navigation.materialBuffers.at(static_cast<size_t>(Material::cliff));
    const std::set<uint16_t> cliffOffsets(navigation.cliffTriangles.begin(), navigation.cliffTriangles.end());
    size_t authoredWalls = 0;
    for (size_t i = 0; i < markerDraw.terrain.groundNavigation.size(); ++i) {
        const auto reference = markerDraw.terrain.groundNavigation[i];
        if (reference.buffer != cliffBuffer || !cliffOffsets.count(reference.indexOffset)) continue;
        require(authoredWalls < markerDraw.terrain.walls.size() &&
                markerDraw.terrain.walls[authoredWalls] == markerDraw.terrain.ground[i],
                "Authored cliff face was omitted from live wall collision.");
        ++authoredWalls;
    }
    require(authoredWalls == cliffOffsets.size(), "Retail cliff collision wall count changed.");
    std::cout << authoredWalls << " authored cliff faces in wall collision.\n";
    size_t districtSurfaces = 0, renderedDistricts = 0;
    for (const auto& district : city.districts) {
        size_t surfaces = 0;
        for (const auto& node : district.scene.nodes) {
            if (node.name.find("Plane") != std::string::npos || node.name.find("Jump") != std::string::npos)
                continue;
            for (const auto& instance : node.geometry) {
                const auto& library = cityGeometryLibrary(city, district.scene, instance);
                const auto mesh = std::find_if(library.meshes.begin(), library.meshes.end(),
                    [&](const CityMesh& candidate) { return candidate.name == instance.meshName; });
                require(mesh != library.meshes.end(), "Missing retail district mesh.");
                surfaces += mesh->buffers.size();
            }
        }
        districtSurfaces += surfaces;
        renderedDistricts += surfaces != 0;
    }
    // OG-138: the original keeps LOD level 0 only (VISIBILITY.md); no alternate surfaces are built.
    require(renderedDistricts > 1 && markerDraw.districtSurfaceCount == districtSurfaces,
            "City draw data omitted high-detail districts.");
    require(std::all_of(markerDraw.surfaces.begin(),
                        markerDraw.surfaces.begin() + markerDraw.districtSurfaceCount,
                        [](const CitySurface& surface) { return surface.bounds.has_value(); }),
            "A district surface lost its frustum bounds.");
    const auto& markerMeshes = markerDraw.checkpointMeshes[2];
    require(opening.vehicleActor && markerDraw.vehicleObjectiveFirstSurface && !markerMeshes.empty(),
            "Retail vehicle marker was not added to the city draw data.");
    const auto& car = opening.actors.at(*opening.vehicleActor);
    require(car.model.morphControllers.size() == 1, "Retail Lincoln lost its body morph controller.");
    const auto& morph = car.model.morphControllers.front();
    require(morph.name == "car_body-mesh-morpher" && morph.source == "car_body-mesh" &&
            morph.method == 0 && morph.targets.size() == 2, "Retail Lincoln body morph header did not decode.");
    const auto base = std::find_if(car.model.meshes.begin(), car.model.meshes.end(),
        [&](const CityMesh& mesh) { return mesh.name == morph.source; });
    require(base != car.model.meshes.end(), "Retail Lincoln body morph lost the source mesh.");
    constexpr std::array targetNames{"car_body_damage_back-mesh", "car_body_damage_front-mesh"};
    for (size_t i = 0; i < targetNames.size(); ++i) {
        const auto& target = morph.targets.at(i);
        const auto& mesh = car.model.meshes.at(target.mesh);
        require(mesh.name == targetNames[i] && target.weight == 0 &&
                mesh.positions.size() == base->positions.size() && mesh.positions != base->positions,
                "Retail Lincoln damage target lost its geometry, default weight, or authored order.");
    }
    require(car.lights.has_value() &&
            car.model.nodes.at(car.lights->mountNodes[0]).name == "dummy_light_01-node" &&
            car.model.nodes.at(car.lights->mountNodes[1]).name == "dummy_light_02-node",
            "Retail Lincoln light mounts did not resolve.");
    for (const auto& effect : car.lights->effects) {
        // OG-160: sampled with the verified OG-132 color-track sampler (sampleCityDiffuseColor
        // was removed); the alpha byte is independent of the relocated base word.
        const auto lightTracks = readCityColorAnimationTracks(effect);
        const auto alpha = [&](int32_t ms) {
            return sampleRetailColorTrack(lightTracks.front(), ms, true, lightTracks.front().baseWord).color >> 24;
        };
        require(effect.diffuseColors.size() == 6 && effect.diffuseColors.back().timeMs == 166 &&
                lightTracks.size() == 1 && lightTracks.front().property == 25 &&
                alpha(0) == 0 && alpha(166) == 255 && alpha(49) > 0 && alpha(49) < 255,
                "Retail light opacity keys did not decode and interpolate.");
        size_t surfaces = 0;
        for (const auto& node : effect.nodes) for (const auto& geometry : node.geometry) {
            const auto& library = cityGeometryLibrary(city, effect, geometry);
            const auto mesh = std::find_if(library.meshes.begin(), library.meshes.end(),
                [&](const CityMesh& candidate) { return candidate.name == geometry.meshName; });
            require(mesh != library.meshes.end() && !mesh->positions.empty() &&
                    mesh->texCoords.size() == mesh->positions.size(), "Retail light mesh lost its UVs.");
            for (size_t i = 0; i < mesh->buffers.size(); ++i) {
                const auto material = resolveCityMaterial(city, effect, library, geometry, *mesh, i);
                require(material.texture == "gloweffects.tga" && material.state.diffuse == 0x00ffffff &&
                        material.state.usesVertexColors(!mesh->colors.empty()),
                        "Retail light must select its authored primary stream and ignore current-color alpha zero.");
                ++surfaces;
            }
        }
        require(surfaces > 0, "Retail Lincoln light effect has no drawable surfaces.");
    }
    const std::unique_ptr<IFileStream> lightAtlas(assets.openResource("gloweffects.tga"));
    require(lightAtlas != nullptr, "Retail light atlas could not be opened.");
    const auto lightImage = readTexture(*lightAtlas, true);
    require(!lightImage.bgra.empty(), "Retail light atlas could not be decoded.");
    auto& posedCar = *approach.vehicle;
    posedCar.position = car.position;
    posedCar.yaw = authoredPoseYaw(car.rotationDegrees[2]);
    const auto lightFrames = cityVehicleLightFrames(car, posedCar);
    require(lightFrames && (*lightFrames)[0].origin != (*lightFrames)[1].origin,
            "Retail Lincoln lights shared a mount position.");
    auto turnedCar = posedCar;
    turnedCar.position = {130, -70, 35};
    turnedCar.yaw += 90;
    const auto turnedLights = cityVehicleLightFrames(car, turnedCar);
    for (size_t light = 0; light < lightFrames->size(); ++light) {
        const auto& start = lightFrames->at(light);
        const auto& turned = turnedLights->at(light);
        require(std::abs(turned.origin[0] - (turnedCar.position[0] - (start.origin[1] - posedCar.position[1]))) < 0.01f &&
                std::abs(turned.origin[1] - (turnedCar.position[1] + (start.origin[0] - posedCar.position[0]))) < 0.01f &&
                std::abs(turned.origin[2] - (turnedCar.position[2] + (start.origin[2] - posedCar.position[2]))) < 0.01f,
                "Retail Lincoln light mount did not follow the vehicle pose.");
        for (size_t axis = 0; axis < start.axes.size(); ++axis)
            require(std::abs(turned.axes[axis][0] + start.axes[axis][1]) < 0.001f &&
                    std::abs(turned.axes[axis][1] - start.axes[axis][0]) < 0.001f &&
                    std::abs(turned.axes[axis][2] - start.axes[axis][2]) < 0.001f,
                    "Retail Lincoln light mount basis did not rotate with the vehicle.");
    }
    const auto firstVertex = markerMeshes.front().firstVertex;
    const auto poseMarker = [&](double time) {
        poseCityVehicleObjective(opening, &posedCar, markerMeshes, time, markerDraw.vertices.data());
        return markerDraw.vertices.at(firstVertex).position;
    };
    const auto initial = poseMarker(0);
    const auto initialNormal = markerDraw.vertices.at(firstVertex).normal;
    require(initialNormal != std::array<float, 3>{}, "Retail marker lost its authored normal.");
    posedCar.yaw += 90;
    poseMarker(0);
    const auto turnedNormal = markerDraw.vertices.at(firstVertex).normal;
    require(std::abs(turnedNormal[0] + initialNormal[1]) < 0.001f &&
            std::abs(turnedNormal[1] - initialNormal[0]) < 0.001f &&
            std::abs(turnedNormal[2] - initialNormal[2]) < 0.001f,
            "Retail marker normal did not rotate with the vehicle.");
    posedCar.yaw = authoredPoseYaw(car.rotationDegrees[2]);
    posedCar.position[0] += 100;
    require(std::abs(poseMarker(0)[0] - initial[0] - 100) < 0.1f,
            "Retail vehicle marker vertices did not follow the car.");
    posedCar.position = car.position;
    require(poseMarker(highlight.animation.durationMs) == initial &&
            poseMarker(highlight.animation.durationMs / 2.0) != initial,
            "Retail vehicle marker did not animate and loop.");
    approach.enteredVehicle = true;
    require(!approach.vehicleObjectivePosition(opening), "Vehicle marker stayed visible after entry.");
    require(opening.dialogue.size() >= 3 && opening.dialogue[0].portrait == 0 &&
            opening.dialogue[1].portrait == 1 && opening.dialogue[2].portrait == 0,
            "Opening captions lost their retail speaker portrait IDs.");
    const auto pthug = rasterRetailDialoguePortrait(assets, 0, 480, 320);
    const auto juan = rasterRetailDialoguePortrait(assets, 1, 480, 320);
    const auto hasPixels = [](const Image& image) {
        return std::any_of(image.bgra.begin(), image.bgra.end(), [](uint32_t pixel) { return pixel >> 24; });
    };
    require(hasPixels(pthug) && hasPixels(juan) && pthug.bgra != juan.bgra,
            "Retail speaker slots did not rasterize distinct portraits.");
    CityStartupPlayback startup(loadCityScriptProgram(assets), opening.startupScript);
    bool reachedHandoff = false, visible = false, showedBars = false;
    std::vector<std::pair<CityAudioAction, uint32_t>> playbackCues;
    std::vector<int32_t> startupStates; // OG-502: the ScriptManager::setState calls, in order
    for (int frame = 0; frame < 2500 && !reachedHandoff; ++frame) {
        reachedHandoff = startup.advance(opening, 16, [&](const CityAudioCue& cue) {
            playbackCues.emplace_back(cue.action, cue.soundId);
        });
        for (const auto state : startup.takeStateChanges()) startupStates.push_back(state);
        visible |= startup.brightness() == 1;
        showedBars |= startup.showsBars();
    }
    // OG-502: script 94's CinematicStart (17: setState(4)), the bar switch's 4 -> 5 at the next update, its CinematicEnd
    // (18: setState(6)) and the bar switch's 6 -> 0 at the next update, before the script locks.
    std::string reported;
    for (const auto state : startupStates) reported += ' ' + std::to_string(state);
    require(startupStates == std::vector<int32_t>{4, 5, 6, 0} && startup.takeStateChanges().empty(),
            ("The startup did not report ScriptManager::setState 4, 5, 6, 0 (reported" + reported + ").").c_str());
    require(reachedHandoff && visible && startup.brightness() == 0 && startup.camera() &&
            startup.camera()->durationMs == 20000 &&
            playbackCues == decltype(playbackCues){{CityAudioAction::playOnce, 4}, {CityAudioAction::stop, 4}} &&
            std::none_of(opening.audio.begin(), opening.audio.end(), [&](const CityAudioCue& cue) {
                return cue.timeMs < opening.handoffMs;
            }), "Windows startup playback did not deliver the interpreter's camera, fades, and sound.");
    require(opening.missionTitle && startup.beginMission(opening.nextScript) == opening.missionTitle->id &&
            opening.missionTitle->id == 0 && opening.missionTitle->text == "NOBODY WALKS IN L.A." &&
            opening.missionTitle->animation == 0,
            "Live mission title did not use the retail script and catalog.");
    require(showedBars && !startup.showsBars(), "Startup animation command did not show and clear the bars.");
    const auto bars = rasterRetailSpriteFrame(assets, "cinematics_hud.bsprite", "BARS", 480, 320);
    const auto barsUp = rasterRetailSpriteAnimation(assets, "cinematics_hud.bsprite", "BARS_UP", 480, 320);
    const auto barsDown = rasterRetailSpriteAnimation(assets, "cinematics_hud.bsprite", "BARS_DOWN", 480, 320);
    require(barsUp.size() == 1 && barsDown.size() == 1 &&
            barsUp.front().image.bgra == bars.bgra && barsDown.front().image.bgra == bars.bgra &&
            std::any_of(bars.bgra.begin(), bars.bgra.end(), [](uint32_t pixel) { return pixel >> 24; }),
            "Startup bars texture does not match the retail animation frames.");
    const auto vmCameraCommands = startup.takeCameraCommands();
    require(vmCameraCommands.size() >= 2 && vmCameraCommands.front().scene &&
                opening.namedCameras.count(*vmCameraCommands.front().scene) && vmCameraCommands.front().transitionMs == 0 &&
                vmCameraCommands.back().scene && vmCameraCommands.back().transitionMs == 20000,
            "The startup Script VM's CamSet commands did not reach the host CameraManager.");
    CityStartupPlayback skipped(loadCityScriptProgram(assets), opening.startupScript);
    std::vector<CityAudioCue> skippedAudio;
    const auto collectAudio = [&](const CityAudioCue& cue) { skippedAudio.push_back(cue); };
    require(!skipped.advance(opening, 16, collectAudio, true),
            "Escape skipped before the startup cinematic entered.");
    const auto skippedEntry = skipped.takeStateChanges();
    require(skipped.advance(opening, 16, collectAudio, true) && skipped.brightness() == 0 &&
            !skipped.showsBars() && skipped.camera() && skipped.camera()->durationMs == 0 &&
            skippedAudio.size() == 1 && skippedAudio.front().soundId == 4 &&
            skippedAudio.front().action == CityAudioAction::stop,
            "Escape did not apply retail skip rules and hand off immediately.");
    // OG-502: the skipped CinematicEnd stores 6 and then 0 (the collapsed bar switch).
    const auto skippedStates = skipped.takeStateChanges();
    std::string skippedReported;
    for (const auto state : skippedEntry) skippedReported += ' ' + std::to_string(state);
    skippedReported += " |";
    for (const auto state : skippedStates) skippedReported += ' ' + std::to_string(state);
    require(skippedEntry == std::vector<int32_t>{4} && skippedStates == std::vector<int32_t>{5, 6, 0},
            ("The skipped startup did not report ScriptManager::setState 4, then 5, 6, 0 (reported" + skippedReported +
             ").").c_str());
    require(opening.vehicleActor.has_value(), "Opening vehicle is missing.");
    require(opening.vehicleCharacterClips.has_value(), "Player vehicle clips are missing.");
    require(opening.vehicleSeated && opening.vehicleSeated->name == "car_seated_idle_low",
            "Retail Lincoln did not select the low seated clip.");
    context.geometry.reset(new CityDrawData(prepareCityView(city, opening)));
    auto& geometry = *context.geometry;
    {
        // OG-181: the production-bound ActorAttack 29 on the Player. Every retail fight actor carries
        // its type-5 record's NPC +424 word (offset 88); a spawned opponent keeps it, AttackAsGood/Bad
        // rewrite it, and ActorAttack makes that faction an enemy in Factions::s_factions.
        // The independent decode: GameObjectManager::Load's frames over each district's level objects,
        // Structs::NPC::Read 0x3153a5 (GameObjectBasic, then the 11 words +72..+112) and NPC::Load's
        // +424 = word +88 (unknown72[4]) of every type-5 record, through the canonical CityDataStream.
        std::map<std::string, int32_t, std::less<>> recordFactions;
        for (const auto& district : city.districts) {
            CityDataStream stream(district.objectsPath, district.objects);
            const auto count = stream.readInt();
            for (int32_t i = 0; i < count; ++i) {
                const auto size = stream.readInt();
                const auto end = static_cast<int64_t>(stream.tell()) + size;
                if (stream.peek4() == 5) {
                    const auto basic = stream.readGameObjectBasic();
                    std::array<int32_t, 11> words{};
                    for (auto& word : words) word = stream.readInt();
                    recordFactions.emplace(basic.name, words[4]);
                }
                stream.seek(end);
            }
        }
        size_t fighters = 0;
        for (const auto& actor : opening.actors)
            if (actor.npcHealth) {
                const auto record = recordFactions.find(actor.name);
                require(record != recordFactions.end() && actor.npcFaction == record->second,
                        "A retail NPC actor's faction is not its record's NPC::Load +424 word.");
                ++fighters;
            }
        const auto fighter = std::find_if(opening.actors.begin(), opening.actors.end(),
                                          [](const CityActor& actor) { return actor.payphoneOnly && actor.npcHealth; });
        require(fighters > 0 && fighter != opening.actors.end(), "No retail fight actor to spawn.");
        CityPlayback playback;
        playback.spawnFightOpponent(opening, geometry.terrain,
                                    CityCinematicPlacement{0, fighter->name, fighter->position, fighter->rotationDegrees, true},
                                    true);
        const auto parsed = *fighter->npcFaction;
        require(playback.locoOpponents.at(fighter->name).faction == parsed && playback.npcFaction(opening, fighter->name) == parsed,
                "A spawned fight opponent did not keep its parsed NPC +424 word.");
        RetailFactions factions;
        factions.init();
        RetailTravelHooks travel;
        travel.factions = &factions;
        travel.npcFaction = [&](std::string_view name) { return *playback.npcFaction(opening, name); };
        RetailMissionHooks mission;
        mission.actorAttack = [](const CityActorAttack&) {};
        const auto attack = [&] {
            RetailScriptExecution scripts({{{29, scriptArgs({scriptText(fighter->name), scriptText("Player")})}}});
            scripts.unlock(0, 0, 0);
            scripts.execute(0, 16, 0, noDispatch, [] {}, [] {}, false, &travel, {}, &mission);
        };
        attack();
        require(factions.isFactionEnemy(parsed), "Production ActorAttack did not make the parsed faction an enemy.");
        auto expected = std::array<std::int32_t, 6>{0, 1, 2, 0, 0, 0};
        expected[static_cast<size_t>(parsed)] = RetailFactions::enemy;
        require(factions.relations() == expected, "Production ActorAttack wrote another faction.");
        playback.locoOpponents.at(fighter->name).faction = 1; // AttackAsGood's +424 store
        attack();
        expected[1] = RetailFactions::enemy;
        require(factions.relations() == expected, "ActorAttack did not read the opponent's rewritten +424 word.");
        std::cout << "Factions: " << fighters << " retail NPC actors carry +424; " << fighter->name << " faction "
                  << parsed << ".\n";
    }
    size_t animatedMarkers = 0;
    const auto verifyMarker = [&](const CityCheckpoint& marker, const std::vector<CityCheckpointMesh>& meshes) {
        if (!marker.animation) return;
        ++animatedMarkers;
        require(!meshes.empty(), "Animated checkpoint has no uploaded geometry.");
        const auto duration = marker.animation->durationMs;
        poseCityCheckpoint(marker, meshes, 0, geometry.vertices.data());
        const auto start = geometry.vertices;
        poseCityCheckpoint(marker, meshes, duration / 3.0, geometry.vertices.data());
        size_t moved = 0;
        for (const auto& mesh : meshes) {
            for (size_t i = mesh.firstVertex; i < mesh.firstVertex + mesh.positions.size(); ++i) {
                const auto& a = start[i].position;
                const auto& b = geometry.vertices[i].position;
                moved += std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) > 0.1;
            }
        }
        require(moved > 0, "Checkpoint clip did not move any geometry.");
        poseCityCheckpoint(marker, meshes, duration, geometry.vertices.data());
        for (const auto& mesh : meshes)
            for (size_t i = mesh.firstVertex; i < mesh.firstVertex + mesh.positions.size(); ++i)
                require(start[i].position == geometry.vertices[i].position, "Checkpoint clip did not loop.");
        std::cout << marker.name << " animated " << moved << " vertices.\n";
    };
    if (opening.checkpoint) verifyMarker(*opening.checkpoint, geometry.checkpointMeshes[0]);
    if (opening.payphone) verifyMarker(opening.payphone->destination, geometry.checkpointMeshes[1]);
    require(animatedMarkers > 0, "No opening checkpoint used a retail animation.");
    const auto& footprint = geometry.terrain.vehicleFootprint;
    const auto width = footprint.radius * 2;
    const auto length = footprint.longitudinalCenters.back() - footprint.longitudinalCenters.front() + width;
    require(width > 160 && width < 250 && length > 400 && length < 640,
            "Vehicle footprint was outside the expected Lincoln proportions.");
    require(width != 188 || length != 488, "Vehicle footprint fell back to the synthetic defaults.");
    const auto& actor = opening.actors[*opening.vehicleActor];
    context.actor = &actor;
    require(actor.suspension && actor.suspension->wheelMass == 425 && actor.suspension->springRate == 35000 &&
            actor.suspension->damping == 5 && actor.suspension->upperTravel == 15 &&
            std::abs(actor.suspension->lowerTravel - 130.f * 1000 / 3600) < 0.001f,
            "Lincoln suspension settings did not decode from the retail vehicle fields.");
    require(actor.gearProfile == 1, "Lincoln did not select its authored gear profile.");
    require(actor.drive && actor.drive->massKg == 1700 && actor.drive->forwardForce == 5000 &&
            actor.drive->reverseForce == 25000 && actor.drive->topSpeedKmh == 130,
            "Lincoln drivetrain settings did not decode.");
    // OG-425: the Lincoln's drive (acceleration, gears, braking, top speed, steering) runs through its retail Vehicle
    // record: city_vehicle_steering_test checks it.
    require(actor.v6EngineSpeedRange == 130, "Lincoln did not select its retail V6 engine sound profile.");
    CityVehiclePose engine{{}, 0};
    require(engine.v6EngineRpm(1, 130) == 1000, "Lincoln V6 idle RPM is incorrect.");
    engine.speed = 1000;
    require(engine.v6EngineRpm(1, 130) == 1830, "Lincoln V6 did not map first-gear speed to retail RPM.");
    require(actor.vehicleCamera && actor.vehicleCamera->setback == 820 &&
            actor.vehicleCamera->eyeHeight == 290 && actor.vehicleCamera->targetHeight == 250 &&
            actor.vehicleCamera->targetForward == 0 && actor.vehicleCamera->minimumSetback == 600,
            "Lincoln camera settings did not decode from the retail vehicle fields.");
    CityPlayback cameraPlayback;
    cameraPlayback.vehicle = CityVehiclePose{{100, 200, 300}, 90};
    cameraPlayback.vehicle->occupied = true;
    const auto followReadyMs = double(*opening.followCameraMs) + opening.followCameraBlendMs;
    context.followReadyMs = followReadyMs;
    require(opening.followCameraBlendMs == 0, "Retail opening CamDefault was expected to switch immediately.");
    CityCameraWorld vehicleCamera;
    const CityCameraScene vehicleScene{opening, geometry.terrain, cameraPlayback};
    cityCameraLoad(vehicleCamera, vehicleScene, false);
    cityCameraDefault(vehicleCamera, vehicleScene, 0);
    cityCameraUpdate(vehicleCamera, vehicleScene, 100);
    const auto matrix = cityCameraMatrix(vehicleCamera.manager.node, 1.5f);
    const auto project = [&](size_t row, float x, float y, float z) {
        return matrix[row][0] * x + matrix[row][1] * y + matrix[row][2] * z + matrix[row][3];
    };
    require(std::abs(project(3, -720, 200, 590)) < 0.001f &&
            std::abs(project(1, -720, 200, 590)) < 0.001f &&
            std::abs(project(0, 100, 200, 550)) < 0.001f &&
            std::abs(project(1, 100, 200, 550)) < 0.001f,
            "Vehicle camera eye or center did not follow the retail offsets at 90 degrees.");
    require(actor.collisionDamageScale == 19660.f / 65536,
            "Lincoln impact multiplier did not decode from the retail record.");
    std::cout << "Retail vehicle footprint " << width << " x " << length << " cm.\n";
}

// The opening's vehicle protection: failure on the explosion, the GSFailure press, the rewind and the retry.
void retailDoorRetry(RetailDoorContext& context)
{
    const auto& opening = *context.opening;
    const auto& actor = *context.actor;
    const auto followReadyMs = context.followReadyMs;
    require(opening.vehicleProtection && opening.vehicleProtection->target == actor.name &&
            opening.vehicleProtection->startMs >= opening.handoffMs && actor.vehicleHealth == 500 &&
            actor.vehicleMaxHealth == 500 && actor.vehicleDamageEnabled,
            "Opening vehicle protection or retail health did not resolve.");
    CityPlayback protectedCar;
    PlaybackMission protectedMission(protectedCar, opening);
    protectedMission.play();
    protectedCar.elapsedMs = opening.vehicleProtection->startMs - 1;
    protectedCar.updateMission(opening, 16, protectedMission.mission);
    require(!protectedCar.protectionRegistered && protectedMission.mission.registeredConditions() == 0,
            "Vehicle protection was registered before its command.");
    ++protectedCar.elapsedMs;
    protectedCar.updateMission(opening, 16, protectedMission.mission);
    require(protectedCar.protectionRegistered && !protectedCar.missionFailure &&
                protectedMission.mission.registeredConditions() == 1 && protectedCar.missionConditions.size() == 1,
            "Vehicle protection did not register against the placed Lincoln.");
    protectedCar.vehicle = CityVehiclePose{actor.position, authoredPoseYaw(actor.rotationDegrees[2])};
    auto& protectedPose = *protectedCar.vehicle;
    protectedPose.health = *actor.vehicleHealth;
    protectedPose.maxHealth = actor.vehicleMaxHealth;
    using DamageEffect = CityVehiclePose::DamageEffect;
    protectedPose.health = 150;
    require(protectedPose.damageEffect() == DamageEffect::none, "Smoke activated at 30 percent health.");
    protectedPose.health = 149;
    require(protectedPose.damageEffect() == DamageEffect::smoke, "Smoke did not activate below 30 percent health.");
    protectedPose.health = *actor.vehicleHealth;
    protectedPose.damageEnabled = actor.vehicleDamageEnabled;
    protectedPose.applyDamage(1);
    require(protectedPose.health == 499, "Retail damage flag did not permit damage while unoccupied.");
    protectedPose.damageEnabled = false;
    protectedPose.applyDamage(500);
    require(protectedPose.health == 499, "Undriven vehicle ignored its damage enable flag.");
    protectedPose.occupied = true;
    protectedPose.speed = 600;
    protectedPose.steering = 25;
    protectedPose.applyDamage(499);
    protectedCar.elapsedMs = std::max(protectedCar.elapsedMs, followReadyMs);
    protectedCar.updateMission(opening, 4999, protectedMission.mission);
    protectedMission.update(16);
    require(protectedPose.health == 0 && protectedPose.damageEffect() == DamageEffect::fire &&
            !protectedPose.exploded && !protectedCar.missionFailure,
            "Protected vehicle failed before its explosion event.");
    protectedCar.updateMission(opening, 1, protectedMission.mission);
    require(protectedPose.exploded && !protectedCar.missionFailure,
            "The vehicle explosion failed the mission outside Mission::update.");
    protectedMission.update(16);
    require(protectedPose.exploded && protectedCar.missionFailure == opening.vehicleProtection->failureCause &&
                protectedMission.mission.getState() == 6 &&
                protectedMission.mission.failureCause() == opening.vehicleProtection->failureCause &&
                protectedMission.mission.failureCount() == 1 && protectedMission.mission.registeredConditions() == 0 &&
                protectedCar.missionConditions.size() == 0,
            "Protected vehicle explosion did not fail Mission::update with the retail failure cause.");
    require(protectedPose.speed == 0 && protectedPose.steering == 0 &&
            protectedPose.damageEffect() == DamageEffect::none,
            "Exploded vehicle did not stop.");
    require(protectedCar.cameraShakeTimer == 1000,
            "Vehicle explosion did not start the camera shake.");
    protectedCar.cameraShakeTimer = 983;
    protectedCar.updateMission(opening, 16, protectedMission.mission);
    protectedMission.update(16);
    require(protectedCar.cameraShakeTimer == 983,
            "An exploded vehicle restarted the camera shake.");
    require(protectedCar.missionFailureCount == 1, "Latched mission failure was counted more than once.");
    require(opening.vehicleProtection->failureTitle == "MISSION FAILED" &&
            opening.vehicleProtection->failureCause == -1,
            "Opening protection did not select its retail title and empty reason.");
    require(opening.vehicleProtection->failurePrompt == "Touch the screen to continue",
            "Opening failure selected the wrong retail input prompt.");
    verifyFailureTitles(*opening.vehicleProtection);
    // OG-456: GSFailure::update's gate is the 1000 ms +8 timer alone (the caption animation is not waited for).
    require(!protectedCar.acknowledgeFailure(999, true) && !protectedCar.acknowledgeFailure(1, false),
            "Opening failure accepted input before its 1000 ms timer or without a press.");
    // OG-462: the press pops GSFailure only; the next ScriptManager::update's rewind rebuilds the playback.
    require(!protectedCar.rewindFailedAttempt(opening, protectedMission.mission, protectedMission, false) &&
            protectedCar.acknowledgeFailure(0, true) && protectedCar.failureAcknowledged &&
            protectedCar.missionFailure && protectedCar.vehicle && !protectedCar.acknowledgeFailure(16, true),
            "Opening retry press rewound the attempt or was taken twice.");
    require(protectedCar.rewindFailedAttempt(opening, protectedMission.mission, protectedMission, false) &&
            !protectedCar.failureAcknowledged && protectedCar.elapsedMs == opening.handoffMs && !protectedCar.vehicle &&
            !protectedCar.protectionRegistered && !protectedCar.missionFailure,
            "Opening retry did not restore the authored script handoff.");
    // OG-443: the retry's playback rebuild keeps the CHudManager binding, and ~MissionConditionProtectCar
    // 0x3378dc left the spy background (useSpyBGInSpyGauge 0x323811).
    auto& protectedGauge = protectedMission.spyGauge.gauge;
    require(protectedCar.missionConditions.spyGaugeHud() == &protectedMission.spyGauge &&
                protectedGauge.fillFrame == protectedGauge.spyFrame,
            "Opening retry lost the CHudManager spy gauge binding.");
    protectedMission.retry();
    protectedCar.elapsedMs = opening.vehicleProtection->startMs;
    protectedCar.updateMission(opening, 16, protectedMission.mission);
    require(protectedCar.protectionRegistered && !protectedCar.missionFailure &&
                protectedMission.mission.registeredConditions() == 1,
            "Opening retry reused the failed car's state.");
    // MissionConditionProtectCar ctor 0x337718: CHudManager::useDriveBadBGInSpyGauge 0x323820 on the same HUD.
    require(protectedGauge.fillFrame == protectedGauge.driveBadFrame,
            "The retried ProtectCar did not select the DriveBad spy gauge background.");
    require(protectedCar.missionFailureCount == 1, "Opening retry lost the mission failure count.");
    protectedCar.vehicle = CityVehiclePose{actor.position, authoredPoseYaw(actor.rotationDegrees[2])};
    protectedCar.updateMission(opening, 5000, protectedMission.mission);
    protectedMission.update(16);
    require(protectedCar.missionFailureCount == 2 && protectedMission.mission.failureCount() == 2,
            "Second mission failure did not increment the failure count.");
}

// The payphone route: departure, script 18 and the Hummer route, the shop, the post-fight scene, the payphone
// cinematic and WaitEscape.
void retailDoorPayphone(RetailDoorContext& context)
{
    auto& assets = context.assets;
    const auto& city = context.city;
    const auto& opening = *context.opening;
    auto& markerDraw = *context.markerDraw;
    const auto& actor = *context.actor;
    require(opening.payphone && opening.payphone->clearConditionsOnDeparture,
            "Opening route lost its MissionClearConditions command.");
    const auto& payphoneTutorial = opening.payphone->destination.nextTutorial;
    require(payphoneTutorial.speaker == "Mini-Map" &&
            payphoneTutorial.text == "GO TO THE HOTSPOT INDICATED ON THE MINI-MAP",
            "Payphone checkpoint lost its retail tutorial title or objective after WaitEscape.");
    CityPlayback departing;
    PlaybackMission departingMission(departing, opening);
    departingMission.play();
    departing.elapsedMs = opening.vehicleProtection->startMs;
    departing.updateMission(opening, 0, departingMission.mission);
    require(departing.protectionRegistered, "Departure fixture did not activate protection.");
    departing.enteredVehicle = true;
    const auto& route = *opening.payphone;
    require(route.gameplayFadeMs == 250, "Payphone handoff lost its authored gameplay fade duration.");
    const auto& fists = city.weaponMetatypes.at(50);
    require(city.weaponMetatypes.size() >= 10 && fists.name == "Fists" && fists.weaponType == 0 &&
            fists.range == 150 && fists.damage == 12 && fists.cone == 25 &&
            route.handRangeCm == 150 && route.handDamage == 12,
            "Retail weapon metatype values did not reach the live fight setup.");
    require(decodeCityWaitForLock({108, route.lockCommandPayload}) == "Loco_00",
            "Payphone handoff lost its authored lock target.");
    require(decodeCityDeferredDisable({23, route.disableCommandPayload}) == "Loco_00",
            "Payphone fight lost its authored actor cleanup target.");
    const auto& postFight = route.postFight;
    require(postFight.nextCheckpoint && postFight.nextCheckpoint->marker.name == "CheckpointMission_LC" &&
            postFight.nextCheckpoint->marker.radius > 0 && postFight.nextCheckpoint->marker.animation &&
            postFight.nextCheckpoint->fadeMs == 350 && postFight.nextCheckpoint->title.id == 1 &&
            !postFight.nextCheckpoint->title.text.empty() &&
            decodeCityScriptCheckpoint({64, postFight.nextCheckpoint->payload}).object == "CheckpointMission_LC",
            "Script 18 did not resolve its authored checkpoint gate.");
    const auto& nextScene = postFight.nextCheckpoint->cinematic;
    require(postFight.nextCheckpoint->targetVehicle == "aHummer_00" &&
            !postFight.nextCheckpoint->vehicleObjective.empty(),
            "Script 18 lost its retail vehicle objective.");
    const auto& hummerRoute = *postFight.nextCheckpoint;
    const auto shopGate = decodeCityScriptCheckpoint({105, hummerRoute.weaponShopDriveWait});
    require(hummerRoute.weaponShopDriveCheckpoint && shopGate.object == "CheckpointDrive_C2M5weapon" &&
            shopGate.vehicle == "aHummer_00" && !hummerRoute.weaponShopObjective.empty() &&
            markerDraw.weaponShopDriveFirstSurface && !markerDraw.checkpointMeshes[5].empty(),
            "Weapon shop drive did not resolve its objective, Hummer gate, and animated marker.");
    const auto& shopScene = hummerRoute.weaponShopCinematic;
    const auto approachGate = decodeCityScriptCheckpoint({64, hummerRoute.weaponShopApproachWait});
    require(hummerRoute.weaponShopApproach && approachGate.object == "CheckpointArrow_ShopTuto" &&
            !approachGate.vehicle && hummerRoute.weaponShopEntrance == "CheckpointShopWeapon_santamonica00" &&
            !hummerRoute.weaponShopTutorial.text.empty() &&
            markerDraw.weaponShopApproachFirstSurface && !markerDraw.checkpointMeshes[6].empty(),
            "Weapon shop approach lost its retail gate, arrow, entrance name, or tutorial.");
    const auto enterShop = decodeCityScriptCheckpoint({64, hummerRoute.weaponShopEntranceWait});
    require(hummerRoute.weaponShopEntranceMarker && hummerRoute.weaponShopEntranceMarker->radius > 0 &&
            markerDraw.weaponShopEntranceFirstSurface && enterShop.object == hummerRoute.weaponShopEntrance &&
            decodeCityShopLock({77, hummerRoute.weaponShopUnlock}) == enterShop.object &&
            decodeCityScriptTutorial({47, hummerRoute.weaponShopTutorialCommand}).title == 0x3072,
            "Weapon shop unlock did not resolve the retail entrance checkpoint and tutorial.");
    const auto& entrance = *hummerRoute.weaponShopEntranceMarker;
    const CityScriptCommand returnToHummer{89, hummerRoute.returnToHummerWait};
    const CityScriptCommand returnToLc{105, hummerRoute.returnToLcWait};
    const auto returnGate = decodeCityScriptCheckpoint(returnToLc);
    require(hummerRoute.returnToLcCheckpoint && returnGate.object == "CheckpointDrive_LC" &&
            decodeCityWaitStolen(returnToHummer) == hummerRoute.targetVehicle &&
            returnGate.vehicle == hummerRoute.targetVehicle && markerDraw.returnToLcFirstSurface &&
            !markerDraw.checkpointMeshes[8].empty() && !hummerRoute.returnToHummerObjective.empty() &&
            !hummerRoute.returnToLcObjective.empty(), "Retail return to LC lost its Hummer gate or destination.");
    const auto& lcClosing = hummerRoute.lcClosingCinematic;
    require(hummerRoute.returnToLcFadeMs == 200 && hummerRoute.returnToLcWaitMs == 200 &&
            cityTrackBrightness(lcClosing.fades, 0) == 0, "Retail LC arrival fade or wait changed.");
    require(hummerRoute.lcUnlockedScript == 25, "Retail LC closing script link changed.");
    const auto postLcGate = decodeCityScriptCheckpoint({64, hummerRoute.postLcCheckpointWait});
    require(postLcGate.object == hummerRoute.marker.name && postLcGate.object == "CheckpointMission_LC" &&
            hummerRoute.postLcFadeMs == 350 && hummerRoute.postLcTitle && hummerRoute.postLcTitle->id == 8,
            "Script 25 lost its retail checkpoint, fade, or mission title.");
    const auto& postLcIntro = hummerRoute.postLcIntro;
    require(postLcIntro.cameras.size() >= 5 && postLcIntro.dialogue.size() == 3 &&
            postLcIntro.motions.size() == 3 && !hummerRoute.postLcDriveObjective.empty() &&
            cityTrackBrightness(postLcIntro.fades, 0) == 0,
            "Script 25 lost its introductory cameras, dialogue, movements, or first objective.");
    const auto drivePostLc = decodeCityScriptCheckpoint({105, hummerRoute.postLcDriveWait});
    const auto protectPostLc = decodeCityMissionCondition({70, hummerRoute.postLcVehicleProtection});
    require(decodeCityWaitStolen({89, hummerRoute.postLcVehicleWait}) == hummerRoute.targetVehicle &&
            protectPostLc && protectPostLc->target == hummerRoute.targetVehicle &&
            drivePostLc.object == "CheckpointDrive_C2M201" && drivePostLc.vehicle == hummerRoute.targetVehicle &&
            hummerRoute.postLcDriveCheckpoint && markerDraw.postLcDriveFirstSurface &&
            !markerDraw.checkpointMeshes[9].empty(), "Script 25 lost its playable drive gates.");
    const auto& ambush = hummerRoute.postLcAmbush;
    require(hummerRoute.postLcTitle && hummerRoute.postLcTitle->cashReward == 200 &&
            hummerRoute.locoUnlockedScript == 26 && hummerRoute.locoNextFadeMs == 400 &&
            hummerRoute.locoNextTitle && hummerRoute.locoNextTitle->id == 9 &&
            hummerRoute.locoNextIntro.cameras.size() == 4 && hummerRoute.locoNextIntro.dialogue.size() == 2 &&
            !hummerRoute.locoNextObjective.empty(), "Retail Loco reward or script 26 handoff changed.");
    require(hummerRoute.cooperNextTitle && hummerRoute.cooperNextTitle->id == 11 &&
            hummerRoute.cooperNextFadeMs == 400 && hummerRoute.cooperNextIntro.cameras.size() == 2 &&
            hummerRoute.cooperNextIntro.dialogue.size() == 1 && hummerRoute.cooperNextDriveCommands.size() == 3 &&
            hummerRoute.cooperNextDriveCheckpoint && hummerRoute.cooperNextDriveCheckpoint->name == "CheckpointDrive_C2M501" &&
            markerDraw.cooperNextDriveFirstSurface && !markerDraw.checkpointMeshes[13].empty(),
            "Retail script 27 lost its title, opening, or protected drive checkpoint.");
    const auto& basketball = hummerRoute.basketballArrival;
    require(hummerRoute.basketballCheckpoint && hummerRoute.basketballCheckpoint->name == "CheckpointDrive_bball" &&
            markerDraw.basketballFirstSurface && !markerDraw.checkpointMeshes[14].empty() &&
            basketball.cameras.size() == 3 && basketball.dialogue.size() == 2 && basketball.followCameraMs &&
            basketball.followCameraTransitionMs == 1000 && !hummerRoute.basketballFightObjective.empty(),
            "Retail basketball checkpoint, camera transition, or objective changed.");
    require(hummerRoute.basketballFightTargets == std::vector<std::string>{"LocoGuard_00", "LocoGuard_01", "LocoGuard_02"} &&
            hummerRoute.basketballFightCommands.size() == 8 && !hummerRoute.basketballTutorial.text.empty(),
            "Retail basketball fight tutorial or target sequence changed.");
    const auto& closing = hummerRoute.cooperNextClosing;
    require(hummerRoute.cooperNextTitle->cashReward == 400 && hummerRoute.brawlUnlockedScript == 28 &&
            closing.cameras.size() == 2 && closing.dialogue.size() == 2 && closing.followCameraMs &&
            closing.audio.back().action == CityAudioAction::stop,
            "Retail C2M501 closing cues, payout, or script 28 link changed.");
    require(hummerRoute.brawlNextFadeMs == 400 && hummerRoute.brawlNextTitle &&
            hummerRoute.brawlNextTitle->id == 12 && hummerRoute.brawlNextIntro.cameras.size() == 2 &&
            hummerRoute.brawlNextIntro.dialogue.size() == 1 && !hummerRoute.brawlNextObjective.empty(),
            "Retail script 28 entrance or objective changed.");
    const auto& arrival = hummerRoute.cooperNextArrival;
    require(hummerRoute.cooperNextArrivalFadeMs == 300 && arrival.cameras.size() == 4 &&
            arrival.dialogue.size() == 4 && arrival.motions.size() == 3 && arrival.followCameraMs &&
            arrival.deferredDisables.size() == 1 && arrival.deferredDisables.front().second == "aHummer_00" &&
            !hummerRoute.cooperNextFightObjective.empty(),
            "Retail C2M501 arrival lost its cinematics, walking cues, or objective.");
    const auto& cooperScene = hummerRoute.locoCooperIntro;
    require(cooperScene.cameras.size() == 1 && cooperScene.dialogue.size() == 2 &&
            cooperScene.vehicleDrives.size() == 1 && cooperScene.deferredDisables.size() == 1 &&
            cooperScene.deferredDisables.front().second == "LocoGuard_00" &&
            !hummerRoute.locoCooperObjective.empty() && markerDraw.cooperGeometry &&
            markerDraw.cooperGeometry->vehicleVertexCount > 0,
            "Retail Cooper cinematic data or independent geometry changed.");
    const CityTerrain cooperTerrain;
    require(hummerRoute.cooperDriverPlacement &&
            hummerRoute.cooperDriverPlacement->actor == "Loco_00" && hummerRoute.cooperUnlockedScript == 27 &&
            hummerRoute.cooperEscapeCommands.size() == 5 &&
            decodeCityWaitEscape({101, hummerRoute.cooperEscapeCommands.front().second}).distanceCm == 20000 &&
            hummerRoute.locoNextTitle->cashReward == 300,
            "Retail Cooper driver, escape threshold, or reward changed.");
    const auto& cooperDrive = cooperScene.vehicleDrives.front();
    const auto cooperParked = cityStagedVehiclePose(cooperScene, cooperDrive.actor, cooperTerrain, cooperDrive.startMs - 1.);
    const auto cooperMoving = cityStagedVehiclePose(cooperScene, cooperDrive.actor, cooperTerrain, cooperDrive.startMs + 500.);
    require(cooperDrive.actor == "aCooper_00" && std::abs(cooperDrive.speedCmPerMs - 60.f / 36) < 0.001f &&
            !cityStagedVehiclePose(cooperScene, cooperDrive.actor, cooperTerrain, 0) && cooperParked && cooperMoving &&
            cooperMoving->position != cooperParked->position && cooperMoving->wheelTravel > 0,
            "Retail Cooper did not spawn and drive at its authored timing.");
    const auto& fightIntro = hummerRoute.postLcFightIntro;
    require(fightIntro.cameras.size() == 1 && fightIntro.dialogue.size() == 3 &&
            fightIntro.fades.size() == 4 && fightIntro.fades.front().durationMs == 350 &&
            !fightIntro.fades.front().fadeIn && fightIntro.followCameraMs &&
            !hummerRoute.postLcFightObjective.empty(),
            "Script 25 lost the retail Loco fight introduction or localized objective.");
    require(fightIntro.dialogue[0].durationMs == 900 && fightIntro.dialogue[1].durationMs == 250 &&
            fightIntro.dialogue[2].durationMs == 0 && fightIntro.dialogue[0].text == fightIntro.dialogue[2].text,
            "Script 25 lost the split timing of the Loco fight dialogue.");
    const auto& phone = hummerRoute.postLcPhone;
    const auto& phoneAnimations = phone.actorAnimations.at("Player");
    require(phone.cameras.size() == 3 && phone.dialogue.size() == 4 && phone.followCameraMs &&
            phone.fades.front().durationMs == 500 && !phone.fades.front().fadeIn &&
            phone.fades.back().durationMs == 500 && phone.fades.back().fadeIn &&
            phoneAnimations.size() == 4 && phoneAnimations.front().first.name == "cut_cellphoneTalk_answer" &&
            phoneAnimations[2].first.name == "cut_cellphoneTalk_hangup" &&
            phoneAnimations.back().first.name == "move_idle",
            "Script 25 lost authored phone cameras, dialogue, fades, or animation.");
    const auto& tail = hummerRoute.postLcTail;
    const auto& confrontation = hummerRoute.postLcConfrontation;
    require(!tail.fades.empty() && !tail.fades.back().fadeIn && tail.fades.back().durationMs == 250 &&
            tail.fades.back().startMs + tail.fades.back().durationMs == tail.durationMs,
            "Script 25 lost the tailing fade before clearing conditions.");
    require(confrontation.cameras.size() == 4 && confrontation.dialogue.size() == 2 &&
            confrontation.motions.size() == 4 && confrontation.actorAnimations.size() == 6 &&
            confrontation.followCameraMs && !hummerRoute.postLcConfrontationObjective.empty(),
            "Script 25 lost authored confrontation cues or its next objective.");
    constexpr std::array walkNames{"CheckpointWalk_C2M203", "CheckpointWalk_C2M202", "CheckpointWalk_C2M204"};
    for (size_t i = 0; i < walkNames.size(); ++i) {
        const auto& checkpoint = hummerRoute.postLcWalkCheckpoints[i];
        const auto wait = decodeCityScriptCheckpoint({64, hummerRoute.postLcWalkWaits[i]});
        require(checkpoint && checkpoint->name == walkNames[i] && wait.object == checkpoint->name &&
                checkpoint->animation && markerDraw.postLcWalkFirstSurfaces[i] &&
                !markerDraw.checkpointMeshes[10 + i].empty(), "Script 25 lost a retail animated walking checkpoint.");
    }
    require(hummerRoute.postLcArrivalFadeMs == 300 && !ambush.cameras.empty() &&
            ambush.dialogue.size() == 3 && !ambush.placements.empty() &&
            !hummerRoute.postLcAmbushObjective.empty(),
            "Script 25 lost its arrival fade, Loco cinematic or objective.");
    require(ambush.vehicleDrives.size() == 1, "Script 25 lost its Hummer drive command.");
    const auto& drive = ambush.vehicleDrives.front();
    require(drive.startMs == 4876 && drive.actor == hummerRoute.targetVehicle &&
            drive.destination == std::array<float, 3>{-29778, -24907, 134} &&
            std::abs(drive.speedCmPerMs - 50.f / 36) < 0.001f,
            "Script 25 Hummer drive timing, speed, or marker changed.");
    const CityVehiclePose hummer{hummerRoute.postLcDriveCheckpoint->position, 0};
    const CityTerrain noGround;
    const auto moving = cityCinematicVehiclePose(ambush, drive.actor, hummer, noGround, drive.startMs + 1000.);
    const auto arrived = cityCinematicVehiclePose(ambush, drive.actor, hummer, noGround, drive.startMs + 10000.);
    require(!cityCinematicVehiclePose(ambush, drive.actor, hummer, noGround, drive.startMs - 1.) &&
            moving && moving->position != hummer.position && moving->position != drive.destination &&
            std::abs(moving->wheelTravel - 50000. / 36) < 0.01 &&
            arrived && arrived->position == drive.destination,
            "The cinematic Hummer must roll toward the authored destination without overshooting.");
    require(ambush.motions.size() == 2, "Script 25 lost authored Loco path commands.");
    for (const auto& motion : ambush.motions) {
        const auto& travel = motion.travel;
        require(travel.waypoints.size() == 4 && travel.durationMs > 0 &&
                cityCinematicTravelPosition(travel, travel.startMs) == travel.from &&
                cityCinematicTravelPosition(travel, travel.startMs + travel.durationMs + 1.) == travel.to,
                "Retail Loco path lost its vertices or endpoints.");
    }
    const CityCinematicWalk corner{100, 300, "Walker", {0, 0, 10}, {100, 200, 20},
                                   {{100, 0, 10}, {100, 200, 20}}};
    require(cityCinematicTravelPosition(corner, 200) == std::array<float, 3>{100, 0, 10} &&
            cityCinematicTravelPosition(corner, 300) == std::array<float, 3>{100, 100, 15},
            "Cinematic waypoints must be sampled by segment length.");
    require(lcClosing.cameras.size() >= 4 && lcClosing.dialogue.size() == 3,
            "Retail LC camera or dialogue cues changed.");
    require(lcClosing.motions.size() == 3 && lcClosing.actorAnimations.at("LC_00").size() == 4,
            "Retail LC movement or gestures changed.");
    CityPlayback shopVisitor;
    const auto& missionEnd = opening.payphone->postFight;
    require(opening.missionTitle && opening.missionTitle->cashReward == 250 &&
            opening.missionTitle->completionText == "FIND L.C." &&
            missionEnd.missionOverMs == missionEnd.durationMs,
            "Opening mission lost its retail reward or completion cue.");
    const auto rewardFrames = rasterRetailSpriteAnimation(assets, "huds.bsprite", "MISSION_END", 480, 320, true);
    require(rewardFrames.size() == 6 && rewardFrames.front().duration == 1 &&
            rewardFrames.front().image.bgra != rewardFrames.back().image.bgra,
            "Opening mission reward lost its retail animation frames.");
    const auto rewardCash = rasterRetailMissionCash(assets, 250, RetailLanguage::english, 480, 320);
    size_t visibleCashPixels = 0;
    for (size_t i = 0; i < rewardCash.bgra.size(); ++i) {
        if (!(rewardCash.bgra[i] >> 24)) continue;
        const auto x = i % rewardCash.width;
        const auto y = i / rewardCash.width;
        require(x >= 8 && x < 60 && y >= 152 && y < 172, "Retail reward cash left its authored bounds.");
        ++visibleCashPixels;
    }
    require(visibleCashPixels > 0 &&
            rewardCash.bgra != rasterRetailMissionCash(assets, 250, RetailLanguage::french, 480, 320).bgra,
            "Retail reward cash did not render its localized glyph layout.");
    const auto objectiveIn = rasterRetailSpriteAnimation(assets, "huds.bsprite", "OBJECTIVE", 480, 320, true);
    const auto objectiveOut = rasterRetailSpriteAnimation(assets, "huds.bsprite", "OBJECTIVE_END", 480, 320, true);
    require(objectiveIn.size() == 6 && objectiveOut.size() == 3 &&
            objectiveIn.back().duration == 2 &&
            objectiveIn.back().image.bgra == objectiveOut.front().image.bgra &&
            objectiveIn.front().image.bgra == objectiveOut.back().image.bgra &&
            objectiveIn.front().image.bgra != objectiveIn.back().image.bgra,
            "Retail mission objective opening and closing artwork changed.");
    require(shopVisitor.creditOpeningMission(0, opening.missionTitle->cashReward) &&
            !shopVisitor.creditOpeningMission(0, opening.missionTitle->cashReward) && shopVisitor.playerCash == 250,
            "Opening mission reward was omitted or paid twice.");
    require(hummerRoute.title.id == 1 && hummerRoute.title.cashReward == 100 &&
            hummerRoute.title.completionText == "FETCH LITTLE T.", "LC completion reward data changed.");
    require(shopVisitor.creditOpeningMission(1, hummerRoute.title.cashReward) &&
            !shopVisitor.creditOpeningMission(1, hummerRoute.title.cashReward) && shopVisitor.playerCash == 350,
            "LC completion lost its once-only reward.");
    require(std::any_of(lcClosing.placements.begin(), lcClosing.placements.end(), [&](const auto& placement) {
                return placement.actor == hummerRoute.targetVehicle && !placement.visible;
            }), "LC completion lost its Hummer cleanup.");
    shopVisitor.playerCash = 250;
    require(!shopVisitor.canEnterShop(entrance), "Shop opened before the player spawned.");
    shopVisitor.player = CityPlayerPose{entrance.position, 0};
    require(shopVisitor.canEnterShop(entrance), "Player on foot could not enter the shop.");
    shopVisitor.vehicle.emplace();
    shopVisitor.vehicle->occupied = true;
    require(!shopVisitor.canEnterShop(entrance), "Shop opened while driving.");
    shopVisitor.vehicle.reset();
    shopVisitor.player->position[0] += 2 * entrance.radius;
    require(!shopVisitor.canEnterShop(entrance), "Shop opened from outside the marker.");
    const auto& shopInventory = hummerRoute.weaponShopInventory;
    require(shopInventory.size() == 8, "Weapon shop inventory lost retail rows.");
    const std::array<uint32_t, 8> shopPrices{100, 200, 250, 750, 1000, 1500, 2500, 5000};
    for (size_t i = 0; i < shopInventory.size(); ++i) {
        require(shopInventory[i].price == shopPrices[i] && !shopInventory[i].label.empty(),
                "Weapon shop item lost its retail price or localized label.");
    }
    shopVisitor.playerHealth = 35;
    const auto healthPrice = shopInventory.front().price;
    require(shopVisitor.buyShopService(CityShopService::health, healthPrice) &&
            shopVisitor.playerHealth == CityPlayback::playerMaxHealth &&
            shopVisitor.playerCash == 150, "Retail health purchase did not restore health and charge $100.");
    shopVisitor.playerCash = 99;
    shopVisitor.playerHealth = 35;
    require(!shopVisitor.buyShopService(CityShopService::health, healthPrice) && shopVisitor.playerCash == 99 &&
            shopVisitor.playerHealth == 35, "An unaffordable purchase changed player state.");
    const auto vestPrice = shopInventory[1].price;
    shopVisitor.playerCash = 250;
    require(shopVisitor.buyShopService(CityShopService::vest, vestPrice) && shopVisitor.playerArmor == 200 &&
            shopVisitor.playerCash == 50 && shopVisitor.playerHealth == 35, "Vest purchase did not equip armor.");
    shopVisitor.damagePlayer(180);
    require(shopVisitor.playerArmor == 20 && shopVisitor.playerHealth == 35, "Armor did not absorb the hit.");
    shopVisitor.damagePlayer(5, true);
    require(shopVisitor.playerArmor == 20 && shopVisitor.playerHealth == 30, "Bypass hit did not reach health.");
    shopVisitor.damagePlayer(35);
    require(shopVisitor.playerArmor == 0 && shopVisitor.playerHealth == 15, "Damage beyond armor was lost.");
    require(shopScene.cameras.size() == 2 && shopScene.cameras.front().startMs == 1000 &&
            shopScene.dialogue.size() == 1 && shopScene.dialogue.front().startMs == 2500 &&
            shopScene.followCameraMs == 3000 && shopScene.durationMs == 3250 &&
            shopScene.placements.front().actor == "aHummer_00" && shopScene.placements.front().timeMs == 1000 &&
            shopScene.actorAnimations.count("Matadore_00") == 1,
            "Weapon shop cinematic lost its retail staging, dialogue, or camera handoff.");
    require(shopScene.motions.size() == 3, "Weapon shop cinematic lost one of its three walks.");
    for (const std::string_view actor : {"Player", "Juan_00", "Matadore_00"}) {
        const auto* motion = cityCinematicMotion(shopScene, actor, 1000);
        require(motion && motion->clip.name == "move_walk" && motion->travel.durationMs > 0 &&
                !cityCinematicMotion(shopScene, actor, 999) &&
                cityCinematicTravelPosition(motion->travel, 1000) == motion->travel.from &&
                cityCinematicTravelPosition(motion->travel, 1000. + motion->travel.durationMs) == motion->travel.to,
                "Weapon shop walk did not bind its actor and authored travel endpoints.");
    }
    {
        // OG-556: postLcIntro (script 25: 15 at 0, 16 at 7850) skipped in State2 at 1000 ms. Its LC_00 / Player / Juan_00
        // ActorWalkTo (3550 / 4550 / 5550 ms) run past the 16 when played; read while skipped they are
        // ScriptManager::moveObject: at the 16 and at the scene's end each actor stands on its marker's position and
        // rotation (the Player through teleportTo on that Transformation's GetMatID / GetTriID). Its CamSets after 1000 ms
        // (1550 / 6350 ms) are read in the skipped span (transition 0), the first ones (0 ms) are not.
        const auto& intro = hummerRoute.postLcIntro;
        require(intro.cinematicStart && intro.cinematicStart->timeMs == 0 && intro.cinematicEnd &&
                    intro.cinematicEnd->timeMs == 7850 && intro.motions.size() == 3,
                "OG-556 fixture: postLcIntro lost its 15 / 16 or its three walks.");
        const auto released = [](size_t) -> std::optional<double> { return 0.; };
        CityPayphonePlayback run;
        for (int frame = 0; frame < 2000 && (run.elapsedMs() < 1000 || run.activeDialogue()); ++frame)
            run.advance(intro, 16, run.activeDialogue().has_value(), {}, released);
        const auto skippedAt = run.elapsedMs();
        require(skippedAt >= 1000 && skippedAt < 1550, "OG-556 fixture: postLcIntro did not reach 1000 ms unskipped.");
        run.advance(intro, 16, false, {}, [](size_t) -> std::optional<double> { return std::nullopt; }, true);
        const auto& skips = run.skippedCommands();
        require(run.heldBlock() == 1u && run.elapsedMs() > 7849.99 && skips.spans.size() == 1 &&
                    skips.spans.front().first == skippedAt,
                "postLcIntro's skipped section did not run to its 16 and record its span.");
        for (const std::string_view actor : {"LC_00", "Player", "Juan_00"}) {
            const auto* motion = cityCinematicMotion(intro, actor, run.elapsedMs());
            require(motion && cityCinematicWalkSkipped(motion->travel, &skips) && motion->travel.targetTransformation &&
                        motion->travel.startMs + motion->travel.durationMs > intro.cinematicEnd->timeMs,
                    "A postLcIntro walk past its 16 was not read while skipped.");
            const auto& target = motion->travel.destinations.front();
            for (const double time : {run.elapsedMs(), double(intro.durationMs)}) {
                // An actor the scene disables after its 16 (LC_00) has no placement at the scene's end.
                if (cityCinematicMotion(intro, actor, time) != motion) continue;
                CityCinematicPlacement placement{0, std::string(actor), {}, {}, true};
                CityCinematicPlacement walked = placement;
                require(cityApplyCinematicMotion(placement, intro, time, &skips) &&
                            cityApplyCinematicMotion(walked, intro, time, nullptr) && placement.position == target &&
                            placement.rotationDegrees == motion->travel.targetRotationDegrees &&
                            std::hypot(walked.position[0] - target[0], walked.position[1] - target[1]) > 100.f,
                        "A skipped postLcIntro walk's actor was not on moveObject's target at the 16 / scene end.");
            }
            if (actor == "Player") {
                const auto teleport = citySkippedWalkTeleport(motion->travel);
                require(teleport.playerTeleport && teleport.position == target &&
                            teleport.rotationDegrees == motion->travel.targetRotationDegrees,
                        "postLcIntro's skipped Player walk was not teleportTo its marker.");
                std::cout << "  OG-556 postLcIntro skipped at " << skippedAt << " ms: Player on Marker ("
                          << target[0] << ", " << target[1] << ", " << target[2] << ") yaw "
                          << teleport.rotationDegrees[2] << ", material " << teleport.targetMaterial << " triangle "
                          << teleport.targetTriangle << "\n";
            }
        }
        size_t snapped = 0;
        for (const auto& move : intro.cameras) {
            require(skips.skipped(move.startMs) == (move.startMs > skippedAt && move.startMs < 7850),
                    "postLcIntro's skipped span did not cover exactly its CamSets read after the skip.");
            snapped += skips.skipped(move.startMs);
        }
        require(snapped >= 2, "postLcIntro's skip read fewer than its 1550 / 6350 ms CamSets.");
    }
    const auto& pierScene = hummerRoute.pierCinematic;
    // OG-496: script 18's LimitToWeapon (80) / release (81) commands, recorded by the timeline reader with their retail
    // command index: LimitToWeapon(0) at 5 (the Hummer scene), 119 (the weapon shop scene, 1000 ms) and 158 (the LC
    // closing scene), the shop scene's release at 139 (3000 ms), and the release (script 84 command 4) of the child
    // script the Hummer and LC closing scenes play; none after a scene's stop command in its command run.
    {
        std::vector<std::tuple<uint32_t, uint32_t, int32_t, bool>> limits;
        for (const auto* scene : {&nextScene, &pierScene, &shopScene, &hummerRoute.lcClosingCinematic})
            for (const auto& limit : scene->weaponLimits)
                limits.emplace_back(limit.script, limit.command, limit.weapon, limit.atEnd);
        std::sort(limits.begin(), limits.end());
        const std::vector<std::tuple<uint32_t, uint32_t, int32_t, bool>> expected{
            {18, 5, 0, false},  {18, 119, 0, false}, {18, 139, -1, false},
            {18, 158, 0, false}, {84, 4, -1, false}, {84, 4, -1, false}};
        std::string got;
        for (const auto& [script, command, weapon, atEnd] : limits)
            got += " " + std::to_string(script) + ":" + std::to_string(command) + ":" + std::to_string(weapon) +
                   (atEnd ? ":end" : "");
        require(limits == expected,
                ("OG-496: script 18's scenes did not record its LimitToWeapon / release commands:" + got).c_str());
        const auto times = [](const CityMissionCinematic& scene) {
            std::vector<std::pair<uint32_t, uint32_t>> result;
            for (const auto& limit : scene.weaponLimits) result.emplace_back(limit.command, limit.timeMs);
            return result;
        };
        using Times = std::vector<std::pair<uint32_t, uint32_t>>;
        require(times(nextScene) == Times{{5, 0}, {4, 13100}} && times(pierScene).empty() &&
                    times(shopScene) == Times{{119, 1000}, {139, 3000}} &&
                    times(hummerRoute.lcClosingCinematic) == Times{{158, 0}, {4, 6752}},
                "OG-496: script 18's LimitToWeapon / release lost their scenes or scene times.");
    }
    require(pierScene.cameras.size() == 4 && pierScene.cameras.front().startMs == 700 &&
            pierScene.dialogue.size() == 2 && pierScene.dialogue.front().startMs == 3200 &&
            pierScene.dialogue.back().startMs == 9800 && pierScene.followCameraMs == 10050 &&
            pierScene.durationMs == 10300 && pierScene.actorAnimations.at("Matadore_00").size() == 1,
            "Hummer pier cinematic lost its retail camera, dialogue, actor, or handoff timing.");
    require(pierScene.motions.size() == 1 && pierScene.motions.front().travel.actor == "Matadore_00" &&
            pierScene.motions.front().travel.startMs == 3600 && pierScene.motions.front().travel.durationMs > 0 &&
            pierScene.motions.front().travel.from != pierScene.motions.front().travel.to &&
            pierScene.motions.front().clip.name == "move_run",
            "Pier cinematic did not bind Matadore's authored run marker.");
    require(hummerRoute.vehicleCheckpoint &&
            hummerRoute.vehicleCheckpoint->name == "CheckpointDrive_C2M1_Pier_Park" &&
            decodeCityScriptCheckpoint({105, hummerRoute.vehicleCheckpointWait}).vehicle == "aHummer_00",
            "Script 18 lost its Hummer-only pier checkpoint.");
    require(markerDraw.hummerRouteFirstSurface && !markerDraw.checkpointMeshes[4].empty() &&
            hummerRoute.vehicleCheckpoint->animation,
            "Hummer pier checkpoint did not prepare animated world geometry.");
    RetailScriptExecution hummerScript(CityScriptProgram{{{89, hummerRoute.vehicleEntryWait},
        {57, hummerRoute.vehicleRouteDelay}, {112, hummerRoute.vehicleTutorialCommand},
        {70, hummerRoute.vehicleProtectionCommand},
        {105, hummerRoute.vehicleCheckpointWait}}});
    // OG-115: the VM reads the retail level records (category, metatype, checkpoint data).
    const auto scriptObjectIndex = buildRetailScriptObjectIndex(city, loadCityMetatypeCatalog(assets));
    const auto* pierRecord = scriptObjectIndex.find(hummerRoute.vehicleCheckpoint->name);
    require(pierRecord && pierRecord->checkpoint &&
            pierRecord->checkpoint->radius == static_cast<int32_t>(hummerRoute.vehicleCheckpoint->radius) &&
            pierRecord->position == hummerRoute.vehicleCheckpoint->position &&
            scriptObjectIndex.category[scriptObjectIndex.find("aHummer_00")->metatype] == 3,
            "Script object index disagrees with the decoded pier checkpoint or Hummer.");
    RetailTravelHooks travel;
    travel.objects = &scriptObjectIndex;
    RetailMissionTextState hummerText;
    RetailPlayerScriptState hummerPlayer;
    travel.missionText = &hummerText;
    travel.player = &hummerPlayer;
    travel.playerCarState = [&] { return std::optional<int32_t>(travel.occupiedVehicle().empty() ? 0 : 5); };
    std::string_view occupiedVehicle;
    std::array<float, 3> hummerPosition{0, 0, 0};
    bool pierMarker = false;
    bool tutorialShown = false, tutorialDismissed = false;
    RetailMissionHooks tutorialHost;
    RetailMissionConditions hummerProtection;
    TestSpyGauge hummerSpyGauge; // OG-264: the ProtectCar ctor reaches a CHudManager
    hummerProtection.bindSpyGauge(&hummerSpyGauge);
    tutorialHost.conditions = &hummerProtection;
    tutorialHost.tutorialsEnabled = [] { return true; };
    tutorialHost.wantedLevel = [] { return 0; };
    tutorialHost.blockingTutorial = [&](const CityScriptTutorial& cue) {
        require(hummerRoute.vehicleTutorial.speaker == "Radio Station" && cue.title == 0x3076 && cue.text == 0x3077,
                "Hummer tutorial lost its retail title or body ID.");
        tutorialShown = true;
        return tutorialDismissed;
    };
    travel.occupiedVehicle = [&] { return occupiedVehicle; };
    travel.trackVehicle = [](std::string_view, bool) {};
    travel.vehicleExploding = [](std::string_view) { return false; };
    travel.stopObject = [](std::string_view name) { require(name == "Player", "Pier checkpoint stopped another object."); };
    travel.objectPosition = [&](std::string_view name) -> std::optional<std::array<float, 3>> {
        if (name == "aHummer_00" || name == "Player") return hummerPosition;
        return std::nullopt;
    };
    travel.setActive = [&](std::string_view name, bool active) {
        require(name == hummerRoute.vehicleCheckpoint->name, "Hummer route marked the wrong checkpoint.");
        pierMarker = active;
    };
    const auto tickHummer = [&](int32_t ms) {
        hummerScript.execute(0, ms, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {}, false,
                             &travel, {}, &tutorialHost);
    };
    hummerScript.unlock(0, 0, 0);
    tickHummer(1000);
    require(!pierMarker, "Pier was marked before Hummer entry.");
    occupiedVehicle = "aHummer_00";
    tickHummer(500);
    // The first Wait call loads its counter; it then needs the authored delay plus one millisecond.
    const auto& delayBytes = hummerRoute.vehicleRouteDelay;
    require(delayBytes.size() == 4, "Hummer route delay is not one word.");
    const auto delay = static_cast<int32_t>(uint32_t(delayBytes[0]) << 24 | uint32_t(delayBytes[1]) << 16 |
                                            uint32_t(delayBytes[2]) << 8 | delayBytes[3]);
    tickHummer(delay);
    require(!tutorialShown && !pierMarker, "Pier was marked before the retail wait elapsed.");
    tickHummer(1);
    // GSBlockingTutorial's ctor pauses the ScriptManager, but the running Script::execute
    // finishes its tick: ProtectCar registers and the pier checkpoint activates (StateMachine::
    // _pushState runs the ctor immediately; ScriptManager::update tests `paused` only on entry).
    require(tutorialShown && pierMarker && hummerScript.vm().commandIndex(0) == 4,
            "Blocking tutorial did not let the current tick reach the pier checkpoint.");
    const auto verifyProtection = [&] {
        return hummerProtection.update(16, false, {}, [](std::string_view target) {
            require(target == "aHummer_00", "ProtectCar checked the wrong vehicle.");
            return RetailMissionTargetState{{}, true, true};
        }).failureCause;
    };
    require(verifyProtection() == -1, "Hummer destruction lost its authored failure code.");
    hummerPosition = hummerRoute.vehicleCheckpoint->position;
    tickHummer(1);
    require(pierMarker && hummerScript.state(0) == RetailScriptState::active,
            "Scripts ran while the blocking tutorial paused the ScriptManager.");
    // Dismissing resumes the scripts; arriving completes the checkpoint end to end.
    tutorialDismissed = true;
    tickHummer(1);
    require(!pierMarker && hummerScript.state(0) == RetailScriptState::locked && hummerText.currentMessage == -1,
            "Hummer arrival did not release the pier checkpoint.");
    require(nextScene.cameras.size() == 8 && nextScene.cameras.front().startMs == 0 &&
            nextScene.dialogue.size() == 11 && nextScene.dialogue.front().portrait == 2 &&
            nextScene.placements.size() == 8 && nextScene.placements.front().actor == "aHummer_00" &&
            nextScene.audio.size() == 3 && nextScene.audio.front().soundId == 2 &&
            nextScene.audio.back().action == CityAudioAction::stop && nextScene.nextScript == 84 &&
            nextScene.followCameraMs && nextScene.durationMs == *nextScene.followCameraMs + 250,
            "Script 18 opening cinematic lost its retail track or return-to-gameplay timing.");
    const auto& lcClips = nextScene.actorAnimations.at("LC_00");
    require(nextScene.actorAnimations.at("Player").size() == 3 &&
            nextScene.actorAnimations.at("Juan_00").size() == 4 && lcClips.size() == 7 &&
            lcClips.front().first.name == "cut_gesture_talk_angryhand" &&
            lcClips[5].first.name == "cut_gesture_pointright",
            "Script 18 opening cinematic lost a player, Juan, or LC animation.");
    for (const std::string_view name : {"LC_00", "aHummer_00"}) {
        const auto actor = std::find_if(opening.actors.begin(), opening.actors.end(), [&](const auto& entry) {
            return entry.payphoneOnly && entry.name == name;
        });
        require(actor != opening.actors.end() && !actor->model.meshes.empty() &&
                (name != "LC_00" || !actor->skins.empty()),
                "Script 18 opening cinematic lost the LC or Hummer model.");
        CitySurface surface{};
        surface.payphoneActor = actor - opening.actors.begin();
        CityPlayback resumed;
        require(!citySurfaceVisible(surface, opening, resumed, route.cinematicDurationMs),
                "LC mission actor appeared before the cinematic.");
        resumed.nextMissionVehicleActive = true;
        // OG-579: the car is drawn while its Vehicle is in the world (here beside the CityPlayback car), by its own actor.
        require(!citySurfaceVisible(surface, opening, resumed, route.cinematicDurationMs),
                "A mission car without a Vehicle was drawn.");
        const auto hummer = std::find_if(opening.actors.begin(), opening.actors.end(), [](const auto& entry) {
            return entry.payphoneOnly && entry.name == "aHummer_00";
        });
        require(hummer != opening.actors.end(), "Script 18 lost the Hummer's actor.");
        auto& left = resumed.leftCars["aHummer_00"];
        left.actor = size_t(hummer - opening.actors.begin());
        left.pose.position = hummer->position;
        require(citySurfaceVisible(surface, opening, resumed, route.cinematicDurationMs) == (name == "aHummer_00"),
                "LC mission did not retain only the objective vehicle after the cinematic.");
        if (name == "aHummer_00") {
            require(markerDraw.nextVehicleGeometry && markerDraw.nextVehicleFootprint &&
                    markerDraw.nextVehicleGeometry->vehicleVertexCount > 0 &&
                    markerDraw.nextVehicleGeometry->vehicleFirstVertex > markerDraw.vehicleFirstVertex &&
                    markerDraw.nextVehicleGeometry->wheels.size() == 4 &&
                    markerDraw.nextVehicleFootprint->radius > 0,
                    "Hummer geometry did not resolve its own wheels and collision footprint.");
            const auto& geometry = *markerDraw.nextVehicleGeometry;
            const auto begin = markerDraw.vertices.begin() + geometry.vehicleFirstVertex;
            const std::vector<CityVertex> source(begin, begin + geometry.vehicleVertexCount);
            auto posed = source;
            CityVehiclePose shifted{actor->position, authoredPoseYaw(actor->rotationDegrees[2])};
            shifted.position[0] += 100;
            poseCityVehicle(*actor, shifted, source, geometry.wheels, geometry.vehicleMorphs, posed.data());
            require(std::abs(posed.front().position[0] - source.front().position[0] - 100) < 0.05f,
                    "Hummer render geometry did not follow its vehicle pose.");
            require(actor->drive && actor->suspension && actor->vehicleHealth && actor->vehicleCamera &&
                    actor->gearProfile && actor->drive->massKg > 0 && !actor->doorClips[0].empty(),
                    "Hummer lost its authored vehicle tuning or left door clips.");
            const auto worldOwner = std::make_unique<CityOpening>();
            auto& world = *worldOwner;
            auto& hummer = world.actors.emplace_back(*actor);
            hummer.position = {0, 0, 0};
            hummer.rotationDegrees = {};
            world.vehicleActor = 0;
            world.checkpoint.emplace();
            CityPlayback driver;
            driver.timeAfterCheckpointMs = 0;
            driver.player = CityPlayerPose{{100, 0, 0}, 0};
            RetailRandom48 random48;
            driver.random48 = &random48;
            const auto terrain = cityVehicleFlatTerrain();
            driver.drive(world, terrain, {}, 0, true);
            require(driver.vehicle && driver.vehicle->occupied &&
                    driver.vehicle->health == *hummer.vehicleHealth,
                    "Hummer did not initialize or accept entry with its authored data.");
            for (unsigned frame = 0; frame < 120; ++frame)
                driver.drive(world, terrain, {0, 1}, 16, false);
            require(driver.vehicle->speed > 0 && driver.vehicle->position != hummer.position,
                    "Hummer did not drive using the decoded tuning.");
            driver.nextMissionVehicleActive = true;
            driver.nextMissionVehicleAcquired = true;
            PlaybackMission driverMission(driver, world);
            driverMission.play();
            require(retailMissionRegisterCondition(driverMission.mission, driver.missionConditions,
                                                   {70, hummerRoute.vehicleProtectionCommand}),
                    "The Hummer ProtectCar did not take a Mission slot.");
            driver.vehicle->health = 0;
            driver.vehicle->exploded = true;
            driver.updateMission(world, 16, driverMission.mission);
            driverMission.update(16);
            require(driver.missionFailure == -1 && driver.missionFailureCount == 1,
                    "Live Hummer state did not trigger ProtectCar.");
            require(driver.acknowledgeFailure(1000, true) &&
                    driver.rewindFailedAttempt(world, driverMission.mission, driverMission, false) &&
                    driver.nextMissionVehicleActive && !driver.nextMissionVehicleAcquired && !driver.vehicle &&
                    !driver.missionFailure && driver.missionFailureCount == 1,
                    "Retry did not retain the active Hummer mission and reset the route.");
        }
    }
    require(postFight.placements.size() == 6 && postFight.placements[0].actor == "Juan_00" &&
            postFight.placements[1].actor == "Player" && postFight.placements[0].timeMs == 1500 &&
            postFight.placements[1].timeMs == 1500 &&
            postFight.placements[0].position != postFight.placements[1].position,
            "Post-fight staging lost Juan or the player marker.");
    const auto& juanClips = postFight.actorAnimations.at("Juan_00");
    const auto& playerClips = postFight.actorAnimations.at("Player");
    require(juanClips.size() == 5 && juanClips.front().first.name == "cut_cellphonetalk_idle" &&
            juanClips[1].startMs == 4000 && juanClips[2].first.name == "cut_cellphonetalk_hangup" &&
            playerClips.size() == 4 && playerClips.front().first.name == "cut_gesture_annoyed_idle" &&
            playerClips.back().loop.name == "move_idle",
            "Post-fight Juan or player animation cues did not resolve.");
    require(postFight.cameras.size() == 2 && postFight.cameras[1].startMs == 1500 &&
            postFight.cameras[1].durationMs == 20000 && postFight.fades.size() == 4 &&
            postFight.fades[0].startMs == 1000 && !postFight.fades[0].fadeIn &&
            postFight.fades[1].startMs == 1500 && postFight.fades[1].fadeIn &&
            postFight.fades[2].startMs == 8225 && !postFight.fades[2].fadeIn &&
            postFight.fades[3].startMs == 8725 && postFight.fades[3].fadeIn && postFight.followCameraMs == 8725,
            "Post-fight scene lost its retail camera and fade timing.");
    require(postFight.dialogue.size() == 7 && postFight.dialogue.front().startMs == 3000 &&
            postFight.dialogue.back().startMs == 8225 && postFight.durationMs == 8975 &&
            postFight.dialogue.front().portrait == 1 && postFight.dialogue.back().portrait == 0 &&
            postFight.audio.size() == 2 && postFight.audio.front().timeMs == 1500 &&
            postFight.audio.front().soundId == 16 && postFight.audio.back().action == CityAudioAction::stop &&
            postFight.audio.back().timeMs == 8975 && postFight.nextScript == 84 && postFight.unlockedScript == 18,
            "Post-fight dialogue, audio, or subscript handoff changed.");
    CityPayphonePlayback postFightPlayback;
    unsigned postFightLoops = 0;
    for (size_t line = 0; line < postFight.dialogue.size(); ++line) {
        require(!postFightPlayback.advance(postFight, postFight.durationMs, false,
                    [&](const auto&) { ++postFightLoops; }) && postFightPlayback.activeDialogue() == line,
                "Post-fight playback skipped a blocking line.");
        require(!postFightPlayback.advance(postFight, 0, true, {}),
                "Post-fight playback skipped the return-to-gameplay subscript.");
    }
    require(postFightPlayback.advance(postFight, 750, false, [&](const auto&) { ++postFightLoops; }) &&
            postFightLoops == 2, "Post-fight audio loop start and stop did not dispatch once each.");
    const auto attack = decodeCityActorAttack({29, route.attackCommandPayload});
    require(attack.attacker == "Loco_00" && attack.target == "Player",
            "Payphone handoff lost its authored attacker or victim.");
    require(route.gameplayObjective == "GIVE THE PUNK A BEATIN'" &&
            route.gameplayTutorial.speaker == "Combat" &&
            route.gameplayTutorial.text.find("attack icon") != std::string::npos,
            "Payphone handoff lost its retail fight objective or tutorial.");
    require(route.walk && route.walk->actor == "Juan_00" && route.walk->from != route.walk->to &&
            route.walk->startMs == 10600 && route.walk->durationMs > 0,
            "Payphone scene lost Juan's retail WalkTo marker.");
    const auto walkMs = route.walk->durationMs;
    const auto* farPlayer = cityPayphonePlacement(route, "Player", 500);
    const auto* closePlayer = cityPayphonePlacement(route, "Player", 8800);
    require(!cityPayphonePlacement(route, "Player", 499) && farPlayer && closePlayer &&
            farPlayer->visible && closePlayer->visible && farPlayer->position != closePlayer->position &&
            cityPayphonePlacement(route, "Player", 8799) == farPlayer,
            "Payphone cinematic lost its two authored player placements.");
    const auto* closeJuan = cityPayphonePlacement(route, "Juan_00", 8800);
    const auto* hiddenJuan = cityPayphonePlacement(route, "Juan_00", route.cinematicDurationMs);
    require(route.cinematicPlacements.size() == 7 &&
            closeJuan && closeJuan->visible && hiddenJuan && !hiddenJuan->visible,
            "Payphone cinematic lost Juan's placement or disable cue.");
    const auto* phoneLoco = cityPayphonePlacement(route, "Loco_00", route.cinematicDurationMs - 1);
    const auto* fightLoco = cityPayphonePlacement(route, "Loco_00", route.cinematicDurationMs);
    require(phoneLoco && fightLoco && fightLoco->visible && phoneLoco->position != fightLoco->position,
            "Payphone handoff did not move Loco to the fight marker.");
    for (const std::string_view name : {"Juan_00", "Loco_00"}) {
        const auto actor = std::find_if(opening.actors.begin(), opening.actors.end(), [&](const auto& entry) {
            return entry.payphoneOnly && entry.name == name;
        });
        require(actor != opening.actors.end() && !actor->skins.empty() && actor->animations.size() > 1,
                "Payphone NPC model or animation clips are missing.");
        if (name == "Loco_00")
            require(actor->animations.back().startMs == route.cinematicDurationMs &&
                    actor->animations.back().first.name == "idle_to_combat_hand" &&
                    actor->handPunches && (*actor->handPunches)[0].name == "combat_hand_rightpunch" &&
                    (*actor->handPunches)[1].name == "combat_hand_leftpunch" &&
                    actor->defeatAnimation && actor->defeatAnimation->first.name == "move_idle_to_dead" &&
                    actor->defeatAnimation->loop.name == "move_dead_idle",
                    "Loco lost his scripted combat stance, punch clips, or defeat clips.");
        CitySurface surface{};
        surface.payphoneActor = actor - opening.actors.begin();
        require(!citySurfaceVisible(surface, opening, departing) &&
                !citySurfaceVisible(surface, opening, departing, 499) &&
                citySurfaceVisible(surface, opening, departing, 500) &&
                citySurfaceVisible(surface, opening, departing, route.cinematicDurationMs) == (name == "Loco_00"),
                "Payphone NPC visibility did not match the authored cues.");
    }
    const auto& shots = route.cinematicCameras;
    require(shots.size() == 4 && shots[1].startMs == 500 && shots[1].durationMs == 6000 &&
            shots[3].startMs == 8800 && shots[3].durationMs == 15000 &&
            shots[1].first.eye == opening.namedCameras.at("SceneCamera_payphoneFar_00").eye &&
            shots[3].second.eye == opening.namedCameras.at("SceneCamera_payphoneClose02").eye,
            "Payphone cinematic lost its retail camera timing or endpoints.");
    const auto& fades = route.cinematicFades;
    require(fades.size() == 5 && fades.front().startMs == 0 && fades.front().durationMs == 500 &&
            !fades.front().fadeIn && fades[3].startMs == 8800 && fades[3].fadeIn &&
            fades.back().startMs == 15400 + walkMs && !fades.back().fadeIn,
            "Payphone cinematic lost its authored fade sequence.");
    const auto& lines = route.cinematicDialogue;
    require(lines.size() == 2 && lines[0].startMs == 14600 + walkMs && lines[0].portrait == 18 &&
            lines[1].startMs == 15400 + walkMs && lines[1].portrait == 1 &&
            lines[0].durationMs == 0 && lines[1].durationMs == 0 &&
            !lines[0].text.empty() && !lines[1].text.empty(),
            "Payphone cinematic lost its localized blocking dialogue cues.");
    const auto& audio = route.cinematicAudio;
    require(audio.size() == 2 && audio[0].timeMs == 500 && audio[1].timeMs == 15900 + walkMs &&
            audio[0].soundId == 42 && audio[1].soundId == 42 &&
            audio[0].action == CityAudioAction::playPriorityLoop && audio[1].action == CityAudioAction::stop,
            "Payphone cinematic lost its priority sound start or stop.");
    CityPayphonePlayback payphone;
    std::vector<CityAudioAction> played;
    const auto advancePayphone = [&](double delta, bool pressed = false) {
        return payphone.advance(route, delta, pressed, [&](const auto& cue) { played.push_back(cue.action); });
    };
    require(!advancePayphone(route.cinematicDurationMs) && payphone.elapsedMs() == lines[0].startMs &&
            payphone.activeDialogue() == 0 && played == std::vector{CityAudioAction::playPriorityLoop},
            "Payphone timeline passed its first dialogue or played the stop too early.");
    require(!advancePayphone(1000) && payphone.elapsedMs() == lines[0].startMs && payphone.activeDialogue() == 0,
            "Payphone timeline advanced during manual dialogue.");
    require(!advancePayphone(1000, true) && !payphone.activeDialogue() &&
            !advancePayphone(800) && payphone.activeDialogue() == 1,
            "Payphone timeline did not wait for a separate dismissal of its second line.");
    require(!advancePayphone(0, true) && advancePayphone(500) && route.cinematicDurationMs == 15900 + walkMs &&
            played == std::vector{CityAudioAction::playPriorityLoop, CityAudioAction::stop},
            "Payphone timeline did not complete with the authored audio stop.");
    auto outside = route.departure;
    outside[2] += route.departureRadius - 1;
    departing.player = CityPlayerPose{outside, 0};
    departing.advancePayphone(opening, route.departureDelayMs, departingMission.mission, departingMission);
    require(!departing.payphoneActive, "WaitEscape advanced below its authored distance.");
    departing.player->position[2] += 1;
    departing.advancePayphone(opening, 0, departingMission.mission, departingMission);
    departing.vehicle = CityVehiclePose{actor.position, authoredPoseYaw(actor.rotationDegrees[2])};
    departing.vehicle->exploded = true;
    departing.updateMission(opening, 0, departingMission.mission);
    departingMission.update(16);
    require(departing.payphoneActive && !departing.missionFailure &&
                departingMission.mission.registeredConditions() == 0 && departing.missionConditions.size() == 0,
            "Opening still failed on vehicle destruction after clearing conditions.");
    departing.player->position = route.destination.position;
    departing.player->position[2] += route.destination.radius;
    departing.advancePayphone(opening, 0, departingMission.mission, departingMission);
    require(!departing.payphoneReached, "Checkpoint accepted the exact radius boundary.");
    departing.player->position[2] -= 1;
    departing.advancePayphone(opening, 0, departingMission.mission, departingMission);
    require(departing.payphoneReached, "Checkpoint did not accept a position inside its radius.");
}

// The opening vehicle: failure artwork, smoke and particles, wheels and suspension, body morphs, doors, seated player.
void retailDoorVehicle(RetailDoorContext& context)
{
    auto& assets = context.assets;
    auto& libraries = context.libraries;
    const auto& opening = *context.opening;
    auto& geometry = *context.geometry;
    const auto& actor = *context.actor;
    const auto failure = rasterRetailSpriteAnimation(assets, "cinematics_hud.bsprite", "FAILED", 480, 320);
    require(failure.size() == 5 && failure.back().duration == 1 &&
            std::all_of(failure.begin(), failure.end() - 1, [](const auto& step) { return step.duration == 3; }),
            "Retail failure animation timing changed.");
    require(failure.back().image.bgra != failure[failure.size() - 2].image.bgra &&
            std::any_of(failure.back().image.bgra.begin(), failure.back().image.bgra.end(),
                        [](uint32_t pixel) { return pixel >> 24; }),
            "Retail failure artwork was not composed.");
    std::cout << "Opening ProtectCar command registered and gated failure on the explosion flag.\n";
    CityVehiclePose anchored{actor.position, authoredPoseYaw(actor.rotationDegrees[2])};
    const auto origin = cityVehicleSmokeFrame(actor, anchored);
    anchored.position[0] += 50;
    const auto movedOrigin = cityVehicleSmokeFrame(actor, anchored);
    require(origin && movedOrigin && std::abs(movedOrigin->origin[0] - origin->origin[0] - 50) < 0.01f,
            "Smoke anchor did not follow the retail Lincoln.");
    for (const auto& [path, emitter] : std::array<std::pair<const char*, const char*>, 3>{{
        {"p_smoke_00.bdae", "IrrPCloud01-emitter"},
        {"p_fire_00.bdae", "p_fire_00-emitter"},
        {"p_explosion_00.bdae", "dirt02-emitter"}
    }}) {
        const auto effect = loadCityScene(assets, path);
        require(effect.particleEmitters.size() == 1 && effect.particleEmitters.front().name == emitter,
                "Retail vehicle effect emitter did not decode.");
        require(cityParticleTexture(effect) == (std::string_view(path) == "p_smoke_00.bdae" ? "smoke.tga" : "fire.tga"),
                "Retail vehicle effect texture did not bind.");
        require(effect.materials.size() == 1 && cityParticleMaterialMode(effect.materials.begin()->second.mode) ==
                (std::string_view(path) == "p_smoke_00.bdae" ? CityMaterialMode::textureVertexAlpha : CityMaterialMode::additive),
                "Retail smoke, fire, or explosion selected the wrong prepared particle material mode.");
        const auto& definition = effect.particleEmitters.front();
        const auto node = std::find_if(effect.nodes.begin(), effect.nodes.end(), [&](const CityNode& entry) {
            return std::find(entry.particleEmitters.begin(), entry.particleEmitters.end(), definition.name) !=
                   entry.particleEmitters.end();
        });
        require(node != effect.nodes.end(), "Particle instance did not bind to a scene node.");
        const auto clip = readCityParticleClip(libraries, effect); // OG-393: the load's owner
        const auto nodeIndex = static_cast<size_t>(node - effect.nodes.begin());
        const auto& birthRate = definition.tracks.at(CityParticleParameter::birthRate);
        const bool fire = definition.name == "p_fire_00-emitter";
        const bool explosion = definition.name == "dirt02-emitter";
        require(effect.diffuseColors.size() == (fire ? 31 : explosion ? 34 : 101),
                "Particle material track did not retain its retail key count.");
        // OG-160: the bound DiffuseColorTrack is the original getValue (retail_particles_test
        // compares it with original execution); alpha-only tracks keep the copied base word 4.
        const auto colorSystem = cityParticleSystem(effect);
        require(static_cast<bool>(colorSystem.diffuseColorTrack), "Particle material track was not bound.");
        const auto lateColor = colorSystem.diffuseColorTrack(
            static_cast<int32_t>(effect.diffuseColors.back().timeMs * 0.95f), 0, 0);
        require((lateColor >> 24) < 255 && (lateColor >> 24) > 0, "Particle material opacity did not fade with age.");
        if (fire) require((colorSystem.diffuseColorTrack(0, 0, 0) & 0xffffff) == 4,
                          "Particle alpha track lost the original copied base word.");
        require(definition.direction == std::array<float, 3>{0, 0, fire ? 0.5f : 1.f} &&
                definition.directionVariation == (explosion ? 0.3f : fire ? 0.25f : 0.1f),
                "Retail particle direction or direction variation changed.");
        require(definition.type == 0 && definition.maxParticles > 0 && definition.targetSize >= 200 &&
                definition.dimensions[0] > 0 && birthRate.front().timeMs == 0 && birthRate.front().value == 0 &&
                birthRate.at(1).timeMs == 33 && birthRate.at(1).value > 0,
                "Retail vehicle emitter parameters or birth-rate track changed.");
        if (explosion) {
            const auto first = cityParticleFrame(effect, nodeIndex, clip, 0, {});
            const auto later = cityParticleFrame(effect, nodeIndex, clip, clip.durationMs, {});
            require(first.origin[2] != later.origin[2] && clip.durationMs == 1100,
                    "Retail explosion scene did not move its emitter along its Z track.");
            require(definition.tracks.size() == 5 && birthRate.at(1).value == 300 &&
                    birthRate.at(7).timeMs == 233 && birthRate.at(7).value == 0,
                    "Explosion emission did not match its retail burst.");
            auto burst = cityParticleSystem(effect);
            burst.settings.birthRate = cityParticleBirthRate(definition, 100);
            burst.update(0.1f);
            require(burst.particles().size() == 30, "Explosion track did not reach its retail particle limit.");
            require(std::any_of(burst.particles().begin(), burst.particles().end(), [](const RetailParticle& particle) {
                return std::abs(particle.velocity[0]) > 1 && std::abs(particle.velocity[1]) > 1;
            }), "Explosion emitted only along its authored axis.");
            require(std::all_of(burst.particles().begin(), burst.particles().end(), [](const RetailParticle& particle) {
                const auto& v = particle.velocity;
                const auto speed = std::hypot(v[0], v[1], v[2]);
                return v[2] > 0 && speed >= 225 && speed <= 375;
            }), "Explosion direction variance changed the authored speed range.");
            burst.settings.birthRate = 0;
            burst.update(1.3f);
            require(burst.particles().empty(), "Explosion burst persisted beyond its retail lifetime.");
        }
    }
    const auto first = geometry.vertices.begin() + geometry.vehicleFirstVertex;
    const std::vector<CityVertex> rest(first, first + geometry.vehicleVertexCount);
    require(geometry.wheels.size() == 4 &&
            std::count_if(geometry.wheels.begin(), geometry.wheels.end(),
                          [](const CityWheelRange& wheel) { return wheel.steers; }) == 2,
            "Lincoln wheel geometry did not bind to two front and two rear wheels.");
    CityVehiclePose wheelPose{actor.position, authoredPoseYaw(actor.rotationDegrees[2])};
    std::vector<CityVertex> posed(rest.size());
    {
        CityTerrain slope;
        const auto point = [&](float x, float y) {
            return std::array{actor.position[0] + x, actor.position[1] + y, actor.position[2] + 0.07f*x + 0.03f*y};
        };
        slope.ground = {{point(-500, -500), point(500, -500), point(500, 500)},
                        {point(-500, -500), point(500, 500), point(-500, 500)}};
        const auto offsets = cityVehicleWheelOffsets(actor, wheelPose, geometry.wheels, slope);
        const auto mounts = cityVehicleLightFrames(actor, wheelPose);
        const auto raisedMounts = cityVehicleLightFrames(actor, wheelPose, geometry.wheels, offsets);
        poseCityVehicle(actor, wheelPose, rest, geometry.wheels, geometry.vehicleMorphs, posed.data(), offsets);
        std::array<bool, 2> matched{};
        for (size_t i = 0; i < geometry.wheels.size(); ++i) {
            const auto& wheel = geometry.wheels[i];
            const auto height = 0.07f*(wheel.pivot[0] - actor.position[0]) + 0.03f*(wheel.pivot[1] - actor.position[1]);
            require(std::abs(offsets.at(i) - height) < 0.005f &&
                    std::abs(posed[wheel.firstVertex].position[2] - rest[wheel.firstVertex].position[2] - height) < 0.005f,
                    "Retail Lincoln wheel did not follow its sampled height.");
            if (wheel.steers) continue;
            const auto side = wheel.left ? 1u : 0u;
            require(!matched[side] && std::abs(raisedMounts->at(side).origin[2] - mounts->at(side).origin[2] - height) < 0.005f,
                    "Retail Lincoln light mount did not follow its own rear wheel.");
            matched[side] = true;
        }
        require(matched[0] && matched[1], "Retail Lincoln did not bind both rear wheel heights.");
        auto running = wheelPose;
        updateCityVehicleSuspension(actor, running, geometry.wheels, slope, 20);
        const auto suspended = cityVehicleWheelOffsets(actor, running, geometry.wheels, slope);
        require(std::hypot(running.chassisTilt[0], running.chassisTilt[1]) > 1,
                "The four wheel contacts did not tilt the Lincoln chassis.");
        const auto tiltedMounts = cityVehicleLightFrames(actor, running);
        require(tiltedMounts->front().axes != mounts->front().axes,
                "The light mount did not follow the Lincoln chassis rotation.");
        poseCityVehicle(actor, running, rest, geometry.wheels, geometry.vehicleMorphs, posed.data());
        const auto firstBodyVertex = geometry.vehicleMorphs.front().firstVertex;
        require(posed[firstBodyVertex].position != rest[firstBodyVertex].position &&
                posed[firstBodyVertex].normal != rest[firstBodyVertex].normal,
                "The Lincoln chassis rotation did not affect the body pose.");
        for (size_t i = 0; i < offsets.size(); ++i) {
            require(std::abs(running.suspension.at(i).speed + 0.196f) < 0.0001f &&
                    std::abs(suspended.at(i) + offsets[i] + 0.00392f) < 0.0001f,
                    "Retail suspension impulse or ground change was integrated incorrectly.");
        }
        updateCityVehicleSuspension(actor, running, geometry.wheels, slope, 20);
        for (size_t i = 0; i < offsets.size(); ++i) {
            const float speed = -0.196f + 0.02f * (-35000.f / 425 * suspended[i] + 5 * 0.196f - 9.8f);
            require(std::abs(running.suspension.at(i).speed - speed) < 0.0001f,
                    "Retail spring and damper did not carry velocity into the next tick.");
        }
        CityTerrain rampTerrain;
        rampTerrain.jumpRamps.push_back({slope.ground[0], slope.ground[1]});
        const auto flat = [&](float x, float y) {
            return std::array{actor.position[0] + x, actor.position[1] + y, actor.position[2] - 25};
        };
        rampTerrain.ground = {{flat(-500, -500), flat(500, -500), flat(500, 500)},
                              {flat(-500, -500), flat(500, 500), flat(-500, 500)}};
        const auto rampOffsets = cityVehicleWheelOffsets(actor, wheelPose, geometry.wheels, rampTerrain);
        require(rampOffsets == offsets, "Wheel contacts selected the ground below the jump ramp.");
        auto rampPose = wheelPose;
        updateCityVehicleSuspension(actor, rampPose, geometry.wheels, rampTerrain, 20);
        require(rampPose.chassisTilt == running.chassisTilt, "Ramp contact did not carry the authored slope into chassis tilt.");
        rampPose.airborne = true;
        updateCityVehicleSuspension(actor, rampPose, geometry.wheels, rampTerrain, 20);
        require(rampPose.chassisTilt == running.chassisTilt &&
                rampPose.suspension.front().lastGround == rampOffsets.front(),
                "Airborne suspension picked up a new terrain contact.");
        const auto previousTilt = running.chassisTilt;
        updateCityVehicleSuspension(actor, running, geometry.wheels, CityTerrain{}, 0);
        require(running.chassisTilt == previousTilt && running.suspension.front().lastGround == offsets.front(),
                "A missing wheel contact injected a false terrain sample.");
    }
    const auto checkWheelPose = [&](const CityVehiclePose& pose, bool frontOnly) {
        poseCityVehicle(actor, pose, rest, geometry.wheels, geometry.vehicleMorphs, posed.data());
        size_t moved = 0, expected = 0;
        for (const auto& wheel : geometry.wheels) {
            require(wheel.radius > 20 && wheel.radius < 60, "Unexpected retail tire radius.");
            size_t wheelMoved = 0;
            for (size_t i = wheel.firstVertex; i < wheel.firstVertex + wheel.vertexCount; ++i) {
                const auto& a = rest[i].position;
                const auto& b = posed[i].position;
                wheelMoved += std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) > 0.1;
            }
            const bool shouldMove = !frontOnly || wheel.steers;
            require((wheelMoved > 0) == shouldMove, "Wheel pose moved the wrong nodes.");
            expected += wheelMoved;
        }
        for (size_t i = 0; i < rest.size(); ++i) {
            const auto& a = rest[i].position;
            const auto& b = posed[i].position;
            moved += std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) > 0.1;
        }
        require(moved == expected, "Wheel pose deformed a non-wheel part.");
    };
    wheelPose.steering = 25;
    checkWheelPose(wheelPose, true);
    wheelPose.steering = 0;
    wheelPose.wheelTravel = 50;
    checkWheelPose(wheelPose, false);
    CityPlayback playback;
    playback.elapsedMs = actor.startMs;
    playback.vehicle = CityVehiclePose{actor.position, authoredPoseYaw(actor.rotationDegrees[2])};
    require(geometry.vehicleMorphs.size() == 1, "Retail Lincoln lost its body morph draw range.");
    const auto& bodyRange = geometry.vehicleMorphs.front();
    const auto& bodyMorph = actor.model.morphControllers.at(bodyRange.controller);
    require(std::any_of(geometry.skins.begin(), geometry.skins.end(), [&](const CitySkinRange& skin) {
        return skin.actor == *opening.vehicleActor &&
               skin.firstVertex == geometry.vehicleFirstVertex + bodyRange.firstVertex;
    }), "Retail Lincoln body morph did not bind to the animated body skin.");
    const auto checkBodyMorph = [&](size_t targetIndex, float weight, bool animateDoor) {
        auto& vehicle = *playback.vehicle;
        vehicle.doorAction.reset();
        if (animateDoor) vehicle.doorAction = CityVehiclePose::DoorAction{0, false, 400};
        const auto pose = [&] {
            poseCityVehicle(actor, vehicle, rest, geometry.wheels, geometry.vehicleMorphs,
                            geometry.vertices.data() + geometry.vehicleFirstVertex);
            poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
        };
        vehicle.rearDeformation = vehicle.frontDeformation = 0;
        pose();
        const auto first = geometry.vertices.begin() + geometry.vehicleFirstVertex + bodyRange.firstVertex;
        const auto& shape = actor.model.meshes.at(bodyMorph.targets.at(targetIndex).mesh);
        const std::vector<CityVertex> before(first, first + shape.positions.size());
        (targetIndex == 0 ? vehicle.rearDeformation : vehicle.frontDeformation) = weight;
        pose();
        size_t moved = 0, changedNormals = 0;
        for (size_t i = 0; i < shape.positions.size(); ++i) {
            const auto& vertex = first[i];
            const auto& local = shape.positions[i];
            moved += vertex.position != before[i].position;
            changedNormals += vertex.normal != before[i].normal;
            if (animateDoor) continue;
            for (size_t axis = 0; axis < 3; ++axis) {
                const auto& bind = bodyRange.bindTransform;
                const float full = bind[3][axis] + local[0]*bind[0][axis] + local[1]*bind[1][axis] + local[2]*bind[2][axis];
                const float expected = before[i].position[axis] * (1 - weight) + full * weight;
                require(std::abs(vertex.position[axis] - expected) < 0.005f,
                        "Vehicle damage did not interpolate toward the authored body shape.");
            }
        }
        require(moved > 0 && changedNormals > 0, "The damage morph did not reach the body positions and normals.");
        vehicle.doorAction.reset();
        vehicle.rearDeformation = vehicle.frontDeformation = 0;
        pose();
    };
    checkBodyMorph(0, 1.f, false);
    checkBodyMorph(1, 0.5f, false);
    checkBodyMorph(0, 1.f, true);
    const auto countInterior = [&](bool visible) {
        return std::count_if(geometry.surfaces.begin(), geometry.surfaces.end(), [&](const CitySurface& surface) {
            return !surface.payphoneActor && surface.vehicleInterior &&
                citySurfaceVisible(surface, opening, playback) == visible;
        });
    };
    const auto interior = countInterior(false);
    require(interior > 0 && countInterior(true) == 0, "Closed Lincoln exposed its interior surfaces.");
    const auto exterior = std::count_if(geometry.surfaces.begin(), geometry.surfaces.end(),
        [](const CitySurface& surface) { return !surface.payphoneActor && surface.vehicleExterior; });
    const auto countCulled = [&] {
        return std::count_if(geometry.surfaces.begin(), geometry.surfaces.end(),
            [&](const CitySurface& surface) { return !surface.payphoneActor && citySurfaceCullBackfaces(surface, playback); });
    };
    require(exterior > 0 && countCulled() == exterior, "Closed Lincoln exterior did not cull backfaces.");
    float roofArea = 0;
    for (const auto& surface : geometry.surfaces) {
        if (surface.payphoneActor || !surface.vehicleExterior) continue;
        for (size_t i = surface.firstIndex; i < surface.firstIndex + surface.indexCount; i += 3) {
            const auto& a = geometry.vertices[geometry.indices[i]].position;
            const auto& b = geometry.vertices[geometry.indices[i + 1]].position;
            const auto& c = geometry.vertices[geometry.indices[i + 2]].position;
            if (std::min({a[2], b[2], c[2]}) - actor.position[2] < 125) continue;
            roofArea += (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        }
    }
    require(roofArea > 0, "Lincoln roof winding would cull the outward faces.");

    for (const size_t side : {0u, 1u}) {
        for (const double sampleMs : {400.0, 700.0, 566.0}) {
            auto& vehicle = *playback.vehicle;
            const bool exiting = sampleMs == 566.0;
            vehicle.doorAction = CityVehiclePose::DoorAction{side, exiting, sampleMs};
            require(countInterior(true) == interior && countInterior(false) == 0,
                    "Door transition did not render the interior surfaces.");
            require(countCulled() == 0, "Door transition still culled the exterior backfaces.");
            poseCityVehicle(actor, vehicle, rest, geometry.wheels, geometry.vehicleMorphs,
                            geometry.vertices.data() + geometry.vehicleFirstVertex);
            poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
            size_t moved = 0, stationary = 0;
            for (size_t i = 0; i < rest.size(); ++i) {
                const auto& a = rest[i].position;
                const auto& b = geometry.vertices[geometry.vehicleFirstVertex + i].position;
                const auto distance = std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
                require(std::isfinite(distance) && distance < 250, "Door animation displaced a vertex outside the vehicle.");
                if (distance > 1) ++moved;
                else ++stationary;
            }
            require(moved && stationary, "Door animation did not move part of the vehicle.");
            const char* phase = exiting ? " exit" : sampleMs == 400.0 ? " opening" : " closing";
            std::cout << (side == 0 ? "Left" : "Right") << phase
                      << " displaced " << moved << " of " << rest.size() << " vehicle vertices.\n";
        }
    }
    const auto playerRange = std::find_if(geometry.skins.begin(), geometry.skins.end(),
        [&](const CitySkinRange& range) { return opening.actors[range.actor].name == "Player"; });
    require(playerRange != geometry.skins.end(), "Opening player skin is missing.");
    const auto& player = opening.actors[playerRange->actor];
    playback.elapsedMs = std::max(player.startMs, actor.startMs);
    playback.player = CityPlayerPose{actor.position, authoredPoseYaw(actor.rotationDegrees[2])};
    for (const size_t side : {0u, 1u}) {
        const auto& clips = (*opening.vehicleCharacterClips)[side];
        const auto& skin = player.skins[playerRange->skin];
        const auto samplePlayer = [&](bool exiting, double ms) {
            playback.vehicle->doorAction = CityVehiclePose::DoorAction{side, exiting, ms};
            poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
            const auto begin = geometry.vertices.begin() + playerRange->firstVertex;
            return std::vector<CityVertex>(begin, begin + skin.vertices.size());
        };
        const auto baseline = samplePlayer(false, 0);
        const auto sampleChangesPose = [&](bool exiting, double ms) {
            const auto posed = samplePlayer(exiting, ms);
            size_t moved = 0;
            for (size_t i = 0; i < posed.size(); ++i) {
                const auto& position = posed[i].position;
                const auto& rest = baseline[i].position;
                const auto distance = std::hypot(position[0] - rest[0], position[1] - rest[1], position[2] - rest[2]);
                require(std::isfinite(distance) && distance < 500, "Unbounded player vehicle pose.");
                moved += distance > 1;
            }
            require(moved > posed.size() / 2, "Player vehicle clip did not update the skin.");
        };
        sampleChangesPose(false, clips.open.durationMs / 2.0);
        sampleChangesPose(false, clips.open.durationMs + clips.enter.durationMs / 2.0);
        sampleChangesPose(false, clips.open.durationMs + clips.enter.durationMs + clips.close.durationMs / 2.0);
        sampleChangesPose(true, clips.exit.durationMs / 2.0);
        // OG-703: the entry clip's end is the close-door clip's start: the player neither turns nor moves between them.
        const auto entered = double(clips.open.durationMs) + clips.enter.durationMs;
        const auto before = samplePlayer(false, entered - 0.01), after = samplePlayer(false, entered + 0.01);
        float jump = 0;
        for (size_t i = 0; i < before.size(); ++i)
            jump = std::max(jump, std::hypot(before[i].position[0] - after[i].position[0], before[i].position[1] - after[i].position[1],
                                             before[i].position[2] - after[i].position[2]));
        std::cout << (side == 0 ? "Left" : "Right") << " entry to close-door clip: " << jump << " cm at most.\n";
        // The retail right clips themselves lean the other way there (Bip01 y / w signs): 30.6 cm; the left ones join at 0.9.
        require(jump < (side == 0 ? 5.f : 35.f), "OG-703: the player jumps between the entry and the close-door clip.");
        std::cout << (side == 0 ? "Left" : "Right") << " player door, entry, close, and exit poses passed.\n";
    }
    auto& vehicle = *playback.vehicle;
    vehicle.doorAction.reset();
    vehicle.occupied = true;
    require(countInterior(false) == interior, "Closed interior stayed visible while driving.");
    require(countCulled() == exterior, "Exterior culling did not resume while driving.");
    vehicle.seatedMs = 125;
    poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
    const auto start = geometry.vertices[playerRange->firstVertex].position;
    vehicle.position[0] += 120;
    vehicle.seatedMs += opening.vehicleSeated->durationMs;
    poseCityActors(opening, geometry.skins, playback, geometry.vertices.data());
    const auto end = geometry.vertices[playerRange->firstVertex].position;
    require(std::abs(end[0] - start[0] - 120) < 0.05f &&
            std::abs(end[1] - start[1]) < 0.05f && std::abs(end[2] - start[2]) < 0.05f,
            "Seated player did not follow the vehicle or loop its pose.");
    std::cout << "Seated player stays attached to the vehicle across an idle loop.\n";
    vehicle.occupied = false;
    const auto& gestures = opening.payphone->playerAnimations;
    require(gestures.size() == 1 && gestures.front().startMs == 2300 &&
            gestures.front().first.name == "cut_gesture_talk_angryhand" &&
            gestures.front().loop.name == "move_idle",
            "Payphone player gesture or idle transition did not resolve.");
    const auto sampleGesture = [&](double time) {
        poseCityActors(opening, geometry.skins, playback, geometry.vertices.data(), time);
        return geometry.vertices[playerRange->firstVertex].position;
    };
    const auto gestureStart = sampleGesture(gestures.front().startMs);
    const auto gestureMiddle = sampleGesture(gestures.front().startMs + gestures.front().first.durationMs / 2.);
    require(gestureStart != gestureMiddle, "Payphone gesture did not change the player skin pose.");
}

// OG-419: the retail level's overlapping parked spawns (OG-417 review: 7 of 182 parked SpawnPoints start inside the
// collision at their record heading; six are in the opening district, scheduler points 175 and 182..185 and 189). Each
// parked point spawns PorscheBlack (metatype 116, the car the cp28 Continue enters at SpawnParkedCar_30) as
// vulkan.cpp's spawn callback does: the ground under the point, the record yaw (SpawnPoint::SetRotation 0x306475 /
// spawn 0x3067d5), CityVehicleBody::attach (OnSpawn's CreateBody, SetRotation, SetPosition, PhysicAttributes::Init).
// The pairs Box2D creates at the spawn ask ContactFilter::ShouldCollide 0x31dc7d with the hull's skin box at the load
// pose (z 13..143 cm: the absolute the scene root walk has not moved yet), and Box2D 2.0.1 keeps a refused pair as
// m_nullContact (b2ContactManager::PairAdded 0x3f46d9) while the proxies overlap:
//  - 182..185 (SpawnParkedCar_28..31, the basketball court lot, z -57) overlap their own PhysicAttributes local cliffs
//    (RetailHeightController::updateEdges: category 0, the car's group, Z -57..-4 cm): refused, the cars stay inside;
//  - 175 (SpawnParkedCar_21, z 768) overlaps a Jump surface (Box2DUserInfo +24; its Z interval 761..899 cm, the lowest
//    and highest of its four words): refused (a Jump is never solid while it is entered either), the car stays inside;
//  - 189 (SpawnParkedCar_35, z 771) overlaps a Plane outside it (lower bound -999999): accepted, and
//    b2ContactSolver::SolvePositionConstraints 0x3f5519 pushes the car out to b2_linearSlop.
// OG-587: the seventh point, 2746, is district 7's SpawnParkedCar_35 (z 383). Every parked point of district 7 is swept
// too: 2746 is its only one inside the collision, and only Plane pairs (one Plane body, -999999..1890.8 cm; no Jump, no
// local cliff). The pair is accepted at the spawn whatever the car's load-pose box (the lower bound is -999999), and the
// solver pushes the car out, as at 189.
void retailDoorParkedSpawnDepenetration(RetailDoorContext& context)
{
    constexpr float slopCm = b2_linearSlop * 100.f;
    const auto& opening = *context.opening;
    const auto& terrain = context.markerDraw->terrain;
    // The SpawnPoint car as vulkan.cpp binds it (CityRender::spawnCars, OG-332): the spawn model of metatype 116 with
    // Vehicle::Load's Structs::Car record (loadCitySpawnCars).
    std::map<uint8_t, const CityActor*> spawnActors;
    for (size_t slot = 0; slot < context.ambientMeshes.size(); ++slot)
        if (context.retailPool.metatype(slot) == 116) spawnActors.emplace(116, context.ambientMeshes[slot].actor.get());
    require(spawnActors.size() == 1, "OG-419: the spawn pool has no metatype 116.");
    const auto cars = loadCitySpawnCars(context.assets, context.city, spawnActors,
                                        loadCityScene(context.assets, "./char_pthug.bdae"), context.libraries);
    require(cars.size() == 1 && cars.begin()->first == 116, "OG-419: metatype 116 has no SpawnPoint car binding.");
    const auto& actor = cars.begin()->second.actor;
    require(actor.name == "PorscheBlack" && actor.vehicleRecord.has_value(),
            ("OG-419: metatype 116 is " + actor.name + ", not PorscheBlack with its Structs::Car record.").c_str());
    auto random48 = std::make_unique<RetailRandom48>();
    RetailIrrlichtRandomizer randomizer;
    CityVehicleCallees callees;
    callees.random48 = random48.get();
    callees.randomizer = &randomizer;
    CityVehicleStatistics statistics;
    struct Expected {
        const char* name;
        uint16_t category;
        bool jump, pushed;
    };
    // OG-659: at their authored headings. With every yaw mirrored (before), points 189 and 2746, both named
    // SpawnParkedCar_35, stood in the Plane of a building, and 709 was clear. The list covers the whole level.
    const std::map<size_t, Expected> expected{{175, {"SpawnParkedCar_21", 1, true, false}},
                                              {182, {"SpawnParkedCar_28", 0, false, false}},
                                              {183, {"SpawnParkedCar_29", 0, false, false}},
                                              {184, {"SpawnParkedCar_30", 0, false, false}},
                                              {185, {"SpawnParkedCar_31", 0, false, false}},
                                              {709, {"SpawnParkedCarBH_26", 0, false, false}}};
    // The retail case of an accepted pair (OG-419, OG-587): a car turned to the mirrored heading at those two points is
    // inside the Plane, and Box2D pushes it out.
    const std::map<size_t, Expected> turned{{189, {"SpawnParkedCar_35", 1, false, true}},
                                            {2746, {"SpawnParkedCar_35", 1, false, true}}};
    require(opening.district == 2, "OG-419: the opening district is not 2.");
    std::set<size_t> inside, turnedInside;
    std::map<size_t, size_t> parkedPoints, grounded;
    size_t index = 0;
    for (size_t districtIndex = 0; districtIndex < context.city.districts.size(); ++districtIndex) {
        const auto& district = context.city.districts[districtIndex];
        for (const auto& point : district.spawnPoints) {
            const auto here = index++; // CitySpawnScheduler's point index (every district's points, in district order)
            if (point.objectType != 11) continue;
            ++parkedPoints[districtIndex];
            const auto pose = citySpawnPointPose(point, terrain);
            if (!pose) continue; // vulkan.cpp's spawn callback refuses a point without ground
            ++grounded[districtIndex];
            const auto& origin = pose->position;
            for (const bool mirrored : {false, true}) {
                const auto& table = mirrored ? turned : expected;
                if (mirrored && !table.count(here)) continue;
                const float yaw = mirrored ? -pose->yaw : pose->yaw;
                {
                    // The CollisionBodyDef bodies around the point exist before the spawn, as around the player (a first
                    // car's frame there: updateVisibility's half, no Box2D step; its Vehicle then goes).
                    CityVehicleBody before;
                    before.attach(actor, terrain, origin, yaw, pose->groundTriangle, false);
                    before.physics->advance(0, 0, 0, callees, statistics);
                }
                CityVehicleBody parked;
                parked.attach(actor, terrain, origin, yaw, pose->groundTriangle, false);
                auto& physics = *parked.physics;
                auto& chassis = *physics.vehicle().body();
                const auto spawnBox = cityHullFilterBox(chassis);
                auto f = physics.advance(0, 0, 0, callees, statistics); // no Box2D step
                std::vector<CityStaticOverlap> every;
                const auto initial = cityStaticOverlap(chassis, &every);
                const auto known = table.find(here);
                if (initial.separationCm == std::numeric_limits<float>::infinity()) {
                    require(known == table.end(), ("OG-419: " + point.name + " starts clear.").c_str());
                    continue;
                }
                (mirrored ? turnedInside : inside).insert(here);
                require(known != table.end() && point.name == known->second.name,
                        ("OG-419: " + point.name + " (point " + std::to_string(here) + ") starts inside a static body.")
                            .c_str());
                const auto start = f.position;
                const float startYaw = f.yawDegrees;
                // 300 frames of 16 ms (4.8 s).
                for (int frame = 0; frame < 300; ++frame) f = physics.advance(16, 0, 0, callees, statistics);
                const auto final = cityStaticOverlap(chassis);
                const float radians = startYaw * 0.017453292f;
                const std::array<float, 2> front{std::sin(radians), -std::cos(radians)};
                const float dx = f.position[0] - start[0], dy = f.position[1] - start[1];
                const float along = dx * front[0] + dy * front[1], across = dy * front[0] - dx * front[1];
                std::cout << "OG-419: point " << here << " " << point.name << " (authored yaw " << point.rotation[2]
                          << (mirrored ? ", turned to the mirrored heading" : "") << ", z "
                          << origin[2] << "): inside a "
                          << (initial.jump ? "Jump" : initial.category ? "Plane" : "local cliff")
                          << " at (" << initial.staticPositionM[0] << ", " << initial.staticPositionM[1] << ") m (filter Z "
                          << initial.filterCm.lowerCm << ".." << initial.filterCm.upperCm << " cm, hull filter box at the "
                          << "spawn " << spawnBox.lowerCm << ".." << spawnBox.upperCm << " cm) by " << -initial.separationCm
                          << " cm; after 300 frames " << final.separationCm << " cm, moved " << along
                          << " cm along its front, " << across << " across, yaw " << f.yawDegrees - startYaw << "\n";
                const auto& e = known->second;
                require(initial.category == e.category && initial.jump == e.jump &&
                            (e.category == 1 || initial.group == initial.chassisGroup) && initial.separationCm < -slopCm,
                        ("OG-419: " + point.name + " is not inside its expected static body.").c_str());
                // OG-587: every overlapping pair, not only the deepest, is of the expected kind (a point that is inside a
                // Plane and also a Jump or a local cliff would have a refused pair beside the accepted one).
                for (const auto& pair : every)
                    require(pair.category == e.category && pair.jump == e.jump,
                            ("OG-587: " + point.name + " also overlaps a static body of another kind.").c_str());
                std::cout << "OG-587: point " << here << " (district " << districtIndex << "): " << every.size()
                          << " overlapping shape pair(s), all " << (e.jump ? "Jump" : e.category ? "Plane" : "local cliff")
                          << "\n";
                // The vertical test the pair met at the spawn (the load pose's hull box against the body's Z words).
                const bool met = spawnBox.lowerCm < initial.filterCm.upperCm && spawnBox.upperCm > initial.filterCm.lowerCm;
                require(met == e.pushed, ("OG-419: " + point.name + "'s spawn filter boxes " +
                                          (met ? "meet" : "miss") + " the static body's.").c_str());
                // The solver aims each manifold point at -b2_linearSlop; this contact turns the car (two points, the wheel
                // joints) and creeps there: within 2 slop after the 300 frames.
                if (e.pushed)
                    require(final.separationCm >= -2.f * slopCm,
                            ("OG-419: Box2D did not push " + point.name + " out of its Plane (" +
                             std::to_string(final.separationCm) + " cm).").c_str());
                else
                    require(std::abs(final.separationCm - initial.separationCm) < 0.05f && std::hypot(dx, dy) < 0.1f,
                            ("OG-419: " + point.name + " moved out of a pair ShouldCollide refused.").c_str());
                parked = {};
            }
        }
    }
    require(inside.size() == expected.size() && turnedInside.size() == turned.size(),
            ("OG-419: " + std::to_string(inside.size()) + " of the level's parked points start inside a static body, "
             "expected " + std::to_string(expected.size()) + ".").c_str());
    size_t parkedCount = 0, groundedCount = 0;
    for (const auto& [d, count] : parkedPoints) parkedCount += count;
    for (const auto& [d, count] : grounded) groundedCount += count;
    require(parkedCount == 182, "OG-419: the level does not have 182 parked points.");
    std::cout << "OG-419: " << inside.size() << " of the level's " << parkedCount << " parked points (" << groundedCount
              << " with ground) start inside the collision, one in a Jump and the others in the car's own local cliff; the "
              << "ContactFilter refuses each spawn pair, so Box2D leaves them.\n";
}

// OG-659: diagonal retail records against the heightmap's own material borders (kerbs, parking and building edges; the
// OG-646 review's geo.py): each stands along or square to the nearest one with the original front, and not with the
// mirrored one.
void retailDoorAuthoredYaws(RetailDoorContext& context)
{
    const auto& terrain = context.markerDraw->terrain;
    const auto& materials = context.opening->navigation.materialBuffers;
    const auto transformations = loadRetailScriptTransformations(context.city);
    struct Record {
        const char* name;
        std::array<float, 3> position;
        float yaw;
        int square; // 180: the border runs along the car; 90: along or across
    };
    const std::array<Record, 9> records{{{"SpawnParkedCar_00", {-18280, 6883, 1345}, -155, 90},
                                         {"SpawnParkedCar_02", {-17186, 4835, 1345}, 122, 90},
                                         {"SpawnParkedCarBH_12", {-63939, 23704, 2799}, -150, 90},
                                         {"SpawnCarBH_05", {-45060, 6604, 1363}, -219, 180},
                                         {"SpawnCarBH_12", {-65616, 23825, 2925}, -143, 180},
                                         {"SpawnCarBH_146", {-56355, -4130, 1104}, -135, 180},
                                         {"Marker_Limo_C4M1", {-67763, 18561, 2918}, -162, 90},
                                         {"Marker_C4M8_J01", {-26407, 23480, 1693}, -54, 90},
                                         {"CheckpointDrive_C4M1_02", {20857, 31882, 382}, 105, 90}}};
    const auto materialOf = [&](size_t triangle) {
        int material = -1;
        for (size_t k = 0; k < materials.size(); ++k)
            if (materials[k] == terrain.groundNavigation[triangle].buffer) material = static_cast<int>(k);
        return material;
    };
    for (const auto& record : records) {
        std::optional<float> yaw;
        for (const auto& district : context.city.districts)
            for (const auto& point : district.spawnPoints)
                if (point.name == record.name && point.position == record.position) {
                    require(point.rotation == std::array<float, 3>{0, 0, record.yaw}, "OG-659: a SpawnPoint's record yaw.");
                    const auto pose = citySpawnPointPose(point, terrain);
                    require(pose.has_value(), "OG-659: a retail SpawnPoint has no ground.");
                    yaw = pose->yaw;
                }
        if (const auto found = transformations.find(std::string_view(record.name)); found != transformations.end()) {
            const auto& target = found->second;
            require(target.position == record.position && target.rotationDegrees == std::array<float, 3>{0, 0, record.yaw},
                    "OG-659: a Transformation's record.");
            CityPlayback playback;
            playback.setTeleportedPlayerRotation(cityTeleportTarget(target).rotation);
            yaw = playback.player->yaw;
        }
        require(yaw.has_value(), (std::string("OG-659: no retail record ") + record.name).c_str());
        // The heightmap edges around the record: between two materials (road and intersection are one), or the mesh's own.
        using Corner = std::pair<long, long>;
        std::map<std::pair<Corner, Corner>, std::vector<int>> edges;
        for (size_t i = 0; i < terrain.ground.size(); ++i) {
            const auto& triangle = terrain.ground[i];
            const auto [lowX, highX] = std::minmax({triangle[0][0], triangle[1][0], triangle[2][0]});
            const auto [lowY, highY] = std::minmax({triangle[0][1], triangle[1][1], triangle[2][1]});
            if (lowX > record.position[0] + 1000 || highX < record.position[0] - 1000 ||
                lowY > record.position[1] + 1000 || highY < record.position[1] - 1000) continue;
            auto material = materialOf(i);
            if (material == 5) continue; // cliff
            if (material == 4) material = 0;
            for (size_t k = 0; k < 3; ++k) {
                const auto corner = [&](size_t at) {
                    return Corner{std::lround(triangle[at][0]), std::lround(triangle[at][1])};
                };
                edges[std::minmax(corner(k), corner((k + 1) % 3))].push_back(material);
            }
        }
        float nearest = std::numeric_limits<float>::infinity(), direction = 0;
        for (const auto& [edge, sides] : edges) {
            const float dx = float(edge.second.first - edge.first.first), dy = float(edge.second.second - edge.first.second);
            const bool border = sides.size() == 1 ||
                std::any_of(sides.begin(), sides.end(), [&](int side) { return side != sides.front(); });
            if (!border || std::hypot(dx, dy) < 250) continue;
            const float px = record.position[0] - edge.first.first, py = record.position[1] - edge.first.second;
            const float along = std::clamp((px * dx + py * dy) / (dx * dx + dy * dy), 0.f, 1.f);
            const float distance = std::hypot(px - along * dx, py - along * dy);
            if (distance < nearest) nearest = distance, direction = std::atan2(dy, dx) * 57.29577951f;
        }
        const auto off = [&](float poseYaw) {
            const float heading = std::atan2(-std::cos(poseYaw * 0.017453292f), std::sin(poseYaw * 0.017453292f)) * 57.29577951f;
            return std::abs(std::remainder(heading - direction, float(record.square)));
        };
        std::cout << "OG-659: " << record.name << " (authored yaw " << record.yaw << "): the nearest border, " << nearest
                  << " cm away, runs at " << direction << " degrees; the pose is " << off(*yaw) << " degrees off it, the "
                  << "mirrored one " << off(-*yaw) << "\n";
        require(nearest < 500 && off(*yaw) < 3 && off(-*yaw) > 15,
                (std::string("OG-659: ") + record.name + " does not stand square to its kerb or building edge.").c_str());
    }
}

// OG-644: CityRender's Characters on the retail Jump ramps of the opening's terrain: the player's run (CityPlayback::walk,
// the world frame, PlayerTest::Update's floor) and a SpawnPoint pedestrian's body, over the ContactFilter of the world their
// bodies live in. Heights are checked against the ramp marker's own triangles (CityTerrain::jumpRamps).
void retailDoorJumpRamps(RetailDoorContext& context)
{
    const auto& opening = *context.opening;
    const auto& terrain = context.markerDraw->terrain;
    const CityActor* actor = nullptr;
    for (const auto& mesh : context.ambientMeshes)
        if (!actor && mesh.actor && mesh.actor->npcRecord) actor = mesh.actor.get();
    require(actor, "OG-644: no SpawnPoint pedestrian actor.");
    const auto heightOn = [](const std::array<CityTriangle, 2>& ramp, float x, float y) -> std::optional<float> {
        for (const auto& [a, b, c] : ramp) {
            const float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
            const float u = ((x - a[0]) * (c[1] - a[1]) - (y - a[1]) * (c[0] - a[0])) / area;
            const float v = ((b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0])) / area;
            if (u >= 0 && v >= 0 && u + v <= 1) return a[2] + u * (b[2] - a[2]) + v * (c[2] - a[2]);
        }
        return std::nullopt;
    };
    std::size_t climbed = 0, walked = 0, blocked = 0;
    float top = 0;
    for (const auto& ramp : terrain.jumpRamps) {
        // The direction up the ramp in XY and its extent along it.
        std::array<float, 3> centre{};
        for (const auto& triangle : ramp)
            for (const auto& p : triangle)
                for (size_t k = 0; k < 3; ++k) centre[k] += p[k] / 6.f;
        const auto& [a, b, c] = ramp[0];
        const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const float slope = std::hypot(nx, ny);
        const std::array<float, 2> up{-nx * (nz > 0 ? 1.f : -1.f) / slope, -ny * (nz > 0 ? 1.f : -1.f) / slope};
        float half = 0, low = centre[2];
        std::array<float, 2> least{centre[0], centre[1]}, most = least;
        for (const auto& triangle : ramp)
            for (const auto& p : triangle) {
                half = std::max(half, (p[0] - centre[0]) * up[0] + (p[1] - centre[1]) * up[1]);
                low = std::min(low, p[2]);
                for (size_t k = 0; k < 2; ++k) least[k] = std::min(least[k], p[k]), most[k] = std::max(most[k], p[k]);
            }
        // Clear of the marker's broad-phase box (a pair made at rest has no velocity along the ramp).
        float run = 120;
        std::array<float, 3> from{};
        for (;; run += 10) {
            from = {centre[0] - up[0] * (half + run), centre[1] - up[1] * (half + run), low};
            if (from[0] < least[0] - 70 || from[0] > most[0] + 70 || from[1] < least[1] - 70 || from[1] > most[1] + 70) break;
        }
        const auto ground = terrain.groundContact(from, std::nullopt, 100, 100);
        require(ground.has_value(), "OG-644: no CityRender ground before a ramp.");
        from[2] = ground->height;
        std::cout << "OG-644: CityRender ramp at (" << centre[0] << ", " << centre[1] << ", " << centre[2] << ") cm";
        for (const bool isPlayer : {true, false}) {
            auto playback = std::make_unique<CityPlayback>();
            auto random48 = std::make_unique<RetailRandom48>();
            playback->random48 = random48.get();
            playback->playerAnimationBeforeWorldStep = playback->playerMoveOnClock = isPlayer;
            const std::array<float, 3> away{from[0] - up[0] * 400, from[1] - up[1] * 400, from[2]};
            playback->player = CityPlayerPose{isPlayer ? from : away, 0};
            playback->player->groundTriangle = ground->triangle;
            CityPlayerPose pose{from, 0};
            pose.groundTriangle = ground->triangle;
            auto npc = std::make_unique<CityPedestrianNpc>(CityPedestrianNpc::spawned(*actor, 107));
            playback->pedestrian = [&](size_t slot) -> CityPlayback::PedestrianSlot {
                return slot ? CityPlayback::PedestrianSlot{} : CityPlayback::PedestrianSlot{&pose, npc.get()};
            };
            if (isPlayer) {
                const auto& reference = terrain.groundNavigation.at(ground->triangle);
                playback->initTeleportedPlayerPhysics(terrain, reference.buffer, reference.indexOffset, from);
                playback->prepareCharacterBodies(opening, terrain);
            } else {
                playback->spawnPedestrianBody(opening, terrain, 0);
            }
            auto& moving = isPlayer ? *playback->player : pose;
            bool entered = false, left = false;
            std::size_t over = 0;
            float raised = 0, stuck = 0;
            for (int frame = 0; frame < 600 && !left && stuck < 60; ++frame) {
                const auto before = moving.position;
                const auto frames = playback->characterWorldFrames(terrain);
                if (isPlayer) {
                    CityPlayerMove move;
                    move.unknown336 = 0.016f;
                    playback->walk(opening, terrain, {0, 1}, 16, {up[0], up[1], 0}, move);
                    playback->updatePlayerAnimation(opening, terrain, 16);
                } else {
                    playback->pedestrianBodyUpdate(0)->setRootVelocity(3 * up[0], 3 * up[1]);
                }
                require(playback->stepCharacterWorld(opening, terrain, 16, frames), "OG-644: no Character world frame.");
                if (isPlayer) playback->updatePlayerFloor(terrain);
                else playback->pedestrianBodyUpdate(0);
                const auto& at = moving.position;
                stuck = std::hypot(at[0] - before[0], at[1] - before[1]) < 0.1f ? stuck + 1 : 0;
                const auto on = heightOn(ramp, at[0], at[1]);
                const auto under = terrain.groundContact({at[0], at[1], moving.groundZ()}, moving.groundTriangle);
                require(under.has_value(), "OG-644: a Character on a ramp lost the ordinary ground.");
                if (on) {
                    entered = true;
                    ++over;
                    require(std::abs(at[2] - std::max(*on, under->height)) < 1.f,
                            ("OG-644: a CityRender Character on the ramp is at " + std::to_string(at[2]) + ", the ramp at " +
                             std::to_string(*on) + ", the ground at " + std::to_string(under->height)).c_str());
                    raised = std::max(raised, at[2] - under->height);
                } else {
                    require(std::abs(at[2] - under->height) < 1.f && !moving.ramp,
                            "OG-644: a CityRender Character beside the ramp is not on the ground.");
                    left = entered;
                }
            }
            std::cout << (isPlayer ? "; player " : "; pedestrian ") << over << " frames over it, up to " << raised
                      << " cm above the ground" << (left ? "" : ", stopped by CityRender's collision");
            top = std::max(top, raised);
            blocked += !left;
            if (left) ++(isPlayer ? climbed : walked);
            if (!isPlayer) playback->releasePedestrianBody(0);
        }
        std::cout << "\n";
    }
    require(!terrain.jumpRamps.empty() && climbed && walked && top > 80,
            "OG-644: no CityRender Character crossed a retail ramp.");
    std::cout << "OG-644: " << terrain.jumpRamps.size() << " retail Jump ramps of the opening's terrain: " << climbed
              << " crossed by the player, " << walked << " by a pedestrian, " << blocked << " runs stopped; up to " << top
              << " cm above the ground\n";
}

// OG-546: every SpawnPoint car model: its door libraries (Vehicle::Load's animators), the interior-node and the drawn
// mesh of each door through open, held and closed, over the car's own Vehicle.
void retailSpawnCarDoors(RetailDoorContext& context)
{
    std::map<uint8_t, size_t> slots;
    std::map<uint8_t, const CityActor*> spawnActors;
    for (size_t slot = 0; slot < context.ambientMeshes.size(); ++slot) {
        slots.emplace(context.retailPool.metatype(slot), slot);
        spawnActors.emplace(context.retailPool.metatype(slot), context.ambientMeshes[slot].actor.get());
    }
    const auto cars = loadCitySpawnCars(context.assets, context.city, spawnActors,
                                        loadCityScene(context.assets, "./char_pthug.bdae"), context.libraries);
    RetailColladaAnimatorDatabase animators(context.assets);
    auto random48 = std::make_unique<RetailRandom48>();
    RetailIrrlichtRandomizer randomizer;
    CityVehicleCallees callees;
    callees.random48 = random48.get();
    callees.randomizer = &randomizer;
    CityVehicleStatistics statistics;
    std::cout << "OG-546: SpawnPoint car doors (left / right displaced vertices, interior and body surfaces):\n";
    for (const auto& [id, car] : cars) {
        const auto& mesh = context.ambientMeshes.at(slots.at(id));
        const auto terrain = std::make_unique<CityTerrain>(cityVehicleFlatTerrain(15000));
        cityBindExplosionAnimators(*terrain, &animators);
        CityVehicleBody body;
        body.attach(car.actor, *terrain, {0, 0, 0}, 0, std::nullopt, false);
        auto& physics = *body.physics;
        auto& v = physics.vehicle();
        size_t interior = 0, exterior = 0;
        for (size_t i = mesh.firstSurface; i < mesh.firstSurface + mesh.surfaceCount; ++i) {
            const auto& surface = context.ambientGeometry.surfaces.at(i);
            require(!(surface.vehicleInterior && surface.vehicleExterior), "OG-546: a surface in the interior and the body.");
            interior += surface.vehicleInterior;
            exterior += surface.vehicleExterior;
        }
        const auto check = [&](bool good, const char* what) { require(good, (car.actor.name + ": " + what).c_str()); };
        check(interior > 0 && exterior > 0 && !mesh.skins.empty(), "no interior-node, car_body-node or body skin.");
        check(physics.hasDoorAnimators() && !citySpawnCarScene(mesh, physics), "a loaded car is not shut.");
        const auto posed = [&] {
            std::vector<CityVertex> out(mesh.source.size());
            const auto scene = citySpawnCarScene(mesh, physics);
            poseCitySpawnMesh(mesh, {0, 0, 0}, {0, 0, 0}, 0, out.data(), false, {}, scene ? &*scene : nullptr);
            return out;
        };
        const auto shut = posed();
        // The interior (hidden while the car is shut) re-skins too: only the other vertices are the doors.
        const auto interiorRange = *std::find_if(mesh.nodeRanges.begin(), mesh.nodeRanges.end(), [&](const auto& range) {
            return mesh.actor->model.nodes.at(range.node).name == "interior-node";
        });
        // Vertices displaced, and the sum of their x: a left door's vertices are on the other side of the car from a right's.
        const auto displaced = [&](const std::vector<CityVertex>& now) {
            std::pair<size_t, double> result{0, 0};
            for (size_t i = 0; i < now.size(); ++i) {
                const auto &a = now[i].position, &b = shut[i].position;
                if (i >= interiorRange.firstVertex && i < interiorRange.firstVertex + interiorRange.vertexCount) continue;
                const auto distance = std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
                check(std::isfinite(distance) && distance < 400, "a door displaces a vertex off the car.");
                if (distance <= 1) continue;
                ++result.first;
                result.second += b[0];
            }
            return result;
        };
        std::array<std::pair<size_t, double>, 2> open;
        for (const bool left : {true, false}) {
            v.openDoor(left);
            check(citySpawnCarScene(mesh, physics).has_value(), "an open door has no scene.");
            for (int i = 0; i < 60; ++i) physics.advance(20, 0, 0, callees, statistics);
            open[left ? 0 : 1] = displaced(posed());
            check(citySpawnCarDoorsShown(&physics, false), "the interior is hidden behind an open door.");
            v.closeDoor(left);
            for (int i = 0; i < 300 && !v.isDoorClosed(left); ++i) physics.advance(20, 0, 0, callees, statistics);
            check(v.isDoorClosed(left) && !citySpawnCarScene(mesh, physics) && displaced(posed()).first == 0 &&
                        !citySpawnCarDoorsShown(&physics, false),
                    "a closed door does not draw the authored car.");
        }
        std::cout << "  " << int(id) << " " << car.actor.name << ' ' << v.tuning().leftDoorAnimation << " / "
                  << v.tuning().rightDoorAnimation << ": " << open[0].first << " / " << open[1].first << " of "
                  << shut.size() << ", " << interior << " + " << exterior << " of " << mesh.surfaceCount << " surfaces\n";
        check(open[0].first && open[1].first && open[0].first < shut.size() / 2 && open[1].first < shut.size() / 2 &&
                    open[0].second * open[1].second < 0,
                "the two doors do not move two sides of the car.");
    }
}
} // namespace

// OG-691: a driven car's wheels stay at its body. `rest` is the car's drawn mesh at `actor`'s placement: each wheel turns
// about its own axle (the pivot is the centre of its mesh across the axle), so no roll or steering moves it away.
void verifyWheelsAtBody(const CityActor& actor, const CityVehicleGeometry& geometry, const std::vector<CityVertex>& rest)
{
    using Point = std::array<float, 3>;
    const auto box = [](auto first, auto last) {
        std::pair<Point, Point> bounds{first->position, first->position};
        for (; first != last; ++first)
            for (size_t axis = 0; axis < 3; ++axis) {
                bounds.first[axis] = std::min(bounds.first[axis], first->position[axis]);
                bounds.second[axis] = std::max(bounds.second[axis], first->position[axis]);
            }
        return bounds;
    };
    const auto label = actor.name + " (" + actor.model.path + ")";
    size_t steers = 0, left = 0;
    for (const auto& wheel : geometry.wheels) steers += wheel.steers, left += wheel.left;
    require(geometry.wheels.size() == 4 && steers == 2 && left == 2, ("OG-691: " + label + " has not its four wheels.").c_str());
    CityVehiclePose pose{actor.position, authoredPoseYaw(actor.rotationDegrees[2])};
    std::vector<CityVertex> posed(rest.size());
    float worst = 0;
    for (const float steering : {0.f, 30.f, -30.f})
        for (int step = 0; step < 16; ++step) {
            pose.steering = steering;
            pose.wheelTravel = float(step) * geometry.wheels.front().radius * 6.2831853f / 16;
            poseCityVehicle(actor, pose, rest, geometry.wheels, geometry.vehicleMorphs, posed.data());
            for (const auto& wheel : geometry.wheels) {
                const auto still = box(rest.begin() + wheel.firstVertex, rest.begin() + wheel.firstVertex + wheel.vertexCount);
                const auto turned = box(posed.begin() + wheel.firstVertex, posed.begin() + wheel.firstVertex + wheel.vertexCount);
                Point moved{};
                for (size_t axis = 0; axis < 3; ++axis)
                    moved[axis] = (turned.first[axis] + turned.second[axis] - still.first[axis] - still.second[axis]) / 2;
                worst = std::max(worst, std::hypot(moved[0], moved[1], moved[2]));
            }
        }
    std::cout << "OG-691 " << label << ": wheel centres move " << worst << " cm at most.\n";
    require(worst < 1,
            ("OG-691: a wheel of " + label + " leaves the car by " + std::to_string(worst) + " cm as it turns.").c_str());
}

// OG-691: every car the missions can put in the world: each Vehicle metatype's model, and each car actor of the opening
// and the missions at its own placement.
void retailVehicleWheels(RetailDoorContext& context)
{
    std::set<std::string> models;
    for (const auto& vehicle : loadCityVehicleMetatypes(context.assets)) models.insert(vehicle.model);
    require(models.size() == 21, "OG-691: the vehicle model count changed.");
    const auto city = std::make_unique<CityAssets>();
    for (const auto& path : models) {
        const auto actor = std::make_unique<CityActor>();
        actor->name = "metatype";
        actor->scale = {1, 1, 1};
        actor->model = loadCityScene(context.assets, path);
        actor->skins = loadCityActorSkins(actor->model);
        const auto draw = std::make_unique<CityDrawData>(prepareCityActorModel(*city, *actor, true));
        verifyWheelsAtBody(*actor, *draw, draw->vertices);
    }
    size_t cars = 0;
    for (const auto& actor : context.opening->actors) {
        if (!actor.vehicleHealth) continue;
        const auto draw = std::make_unique<CityDrawData>(prepareCityActorModel(*city, actor, true));
        verifyWheelsAtBody(actor, *draw, draw->vertices);
        ++cars;
    }
    require(cars >= 8, ("OG-691: only " + std::to_string(cars) + " cars of the missions were found.").c_str());
    std::cout << "OG-691: the wheels of " << models.size() << " car models and " << cars << " mission cars stay at the car.\n";
}

void poseRetailDoor(const std::filesystem::path& root)
{
    ResourceFileSystem assets(root);
    retailDoorScripts(assets);
    const auto city = loadCityAssets(assets);
    require(!city.spawnGroups.empty(), "Retail spawn group table was empty.");
    verifyRetailRespawnTargets(city);
    verifyRetailScriptTransformations(city); // OG-646
    CitySpawnPool retailPool(city.spawnGroups);
    CityDrawData ambientGeometry;
    CityAnimationLibraries libraries(assets); // OG-389: the load's one owner, as the renderer's load passes it
    const auto ambientMeshes = appendCitySpawnMeshes(ambientGeometry, city, retailPool, assets, libraries);
    RetailDoorContext context{assets, city, retailPool, ambientGeometry, libraries, ambientMeshes};
    retailDoorSpawns(context);
    // OG-448: on the heap (city_collision_fixture.h); a CityOpening is about 77 KiB of Debug stack.
    const auto openingOwner =
        heapOpening([&] { return loadCityOpening(assets, city, RetailLanguage::english, libraries); });
    const auto& opening = *openingOwner;
    context.opening = &opening;
    retailDoorOpening(context);
    retailDoorRetry(context);
    retailDoorPayphone(context);
    retailDoorVehicle(context);
    retailDoorParkedSpawnDepenetration(context); // OG-419
    retailSpawnCarDoors(context); // OG-546
    retailVehicleWheels(context); // OG-691
    // OG-622's stick clips, which the application loads (vulkan.cpp cityLoadPlayerJumpOutClips).
    for (auto& actor : openingOwner->actors)
        if (actor.name == "Player") {
            const auto& library = *libraries.require(retailActorAnimationResource);
            for (const auto& [id, name] : std::initializer_list<std::pair<int32_t, const char*>>{{179, "move_idle_to_run"}, {198, "move_run_to_idle"}}) {
                auto clip = cutRetailAnimationClip(library, &actor.model, static_cast<uint32_t>(id), name, false);
                std::vector<CityAnimationChannel> kept;
                for (auto& c : clip.channels)
                    if (c.transform == CityAnimationTransform::translation || c.transform == CityAnimationTransform::translationZ ||
                        c.transform == CityAnimationTransform::rotation || c.transform == CityAnimationTransform::scale) kept.push_back(c);
                clip.channels = kept;
                actor.combatClips.insert_or_assign(id, std::move(clip));
            }
        }
    retailDoorJumpRamps(context); // OG-644
    retailDoorAuthoredYaws(context); // OG-659
}

} // namespace city_collision
