#include "retail_world_load.h"

#include "IFileStream.h"

#include "retail_actor_graph.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace {
// GS3DStuff.cpp loading constants (.rodata.gs_load_*), cityparts in GS3DStuff.cpp.
constexpr char cityPartsFile[] = "./cityparts.array";
constexpr char loadingProfile[] = "./PhonePerformanceProfiles.gmap";
constexpr char loadingHeightmap[] = "./santa_monica_heightmap.bdae";
constexpr char loadingNavigation[] = "./nav_mesh_arrays.bin";
constexpr char loadingBackground[] = "./backgroundTex.tga";
constexpr char loadingGlow[] = "./add-glow.tga";
constexpr char loadingMissions[] = "./Missions.gmap";
constexpr char loadingScripts[] = "./allscripts.gmap";
constexpr char loadingHighlights[] = "./Highlights.array";
constexpr char loadingBloodPuddle[] = "./blood_puddle.bdae";
constexpr char loadingBloodParticle[] = "./p_blood_00.bdae";

b2AABB initWorldBounds() { // PhysicAttributes::InitWorld0x31a951
    b2AABB bounds;
    bounds.lowerBound.x = -2000.0f;
    bounds.lowerBound.y = -2000.0f;
    bounds.upperBound.x = 2000.0f;
    bounds.upperBound.y = 2000.0f;
    return bounds;
}
} // namespace

// ---- GS3DStuff::CleanNode 0x2dc2cd (OG-170) ----------------------------------------------------
void retailCleanNode(RetailActorSceneNode &node) {
    // The child list is walked through each child's saved next link (0x2dc2e0: r4 = child->next
    // before the recursive call); a copy of the pointers keeps that order when a child removes
    // itself.
    const std::vector<RetailActorSceneNode *> children = node.children();
    for (auto *child : children)
        retailCleanNode(*child);
    if (!std::strstr(node.name().c_str(), "_PIVOT")) // strstr(getName(), pivotNodeMarker)
        return;
    if (!node.children().empty())
        return;
    // ISceneNode::remove(): `if (Parent) Parent->removeChild(this)`.
    auto *parent = node.parent();
    if (!parent)
        return;
    auto *graph = node.sceneManager();
    if (graph && parent == &graph->root()) {
        graph->removeChild(&node);
        return;
    }
    throw std::logic_error("GS3DStuff::CleanNode: ISceneNode::remove of the \"_PIVOT\" node '" + node.name() +
                           "' inside an actor scene has no native owner.");
}

void retailCleanNode(RetailActorScene *scene) {
    if (!scene)
        return;
    retailCleanNode(scene->root());
}

std::vector<unsigned char> retailReadResource(FileSystemBase &files, const std::string &path) {
    const std::unique_ptr<IFileStream> file(files.openResource(path.c_str()));
    if (!file)
        throw std::runtime_error("Missing retail resource " + path);
    const auto size = file->size();
    if (!size)
        throw std::runtime_error("Empty retail resource " + path);
    std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
    if (file->read(bytes.data(), bytes.size()) != bytes.size())
        throw std::runtime_error("Could not read retail resource " + path);
    return bytes;
}

RetailWorldDescriptor readRetailWorldDescriptor(const std::string &path, std::vector<unsigned char> bytes) {
    CityDataStream stream(path, std::move(bytes)); // DataStream(resource, BigEndian)
    RetailWorldDescriptor d;
    d.flags = stream.readInt();
    d.objectsPath = stream.readString();
    d.scenePath = stream.readString();
    d.unknown12 = stream.readString();
    d.unknown16 = stream.readInt();
    d.unknown20 = stream.readString();
    return d;
}

std::vector<std::string> readRetailCityDesc(std::vector<unsigned char> bytes) {
    CityDataStream stream(cityPartsFile, std::move(bytes));
    const auto count = stream.readInt();
    if (count < 0)
        throw std::runtime_error("Negative city part count (original new char*[count]).");
    std::vector<std::string> parts;
    parts.reserve(static_cast<std::size_t>(count));
    for (std::int32_t i = 0; i < count; ++i)
        parts.push_back(stream.readString());
    return parts; // stream.Close(); resource.Close(): no end-of-stream check.
}

// ------------------------------------------------------------------ physics
RetailPhysicAttributesWorld::RetailPhysicAttributesWorld() : physics(initWorldBounds(), b2Vec2(0.0f, 0.0f), true) {}

void RetailPhysicAttributesWorld::initWorld(b2ContactListener &listener, b2ContactFilter &filter) {
    if (ground)
        throw std::logic_error("PhysicAttributes::InitWorld ran twice (the original leaks the first world).");
    // Box2D 2.0.1's own world ground body is the only body allowed so far.
    if (physics.GetBodyCount() != 1)
        throw std::runtime_error("A body was created before PhysicAttributes::InitWorld (original NULL s_world).");
    physics.SetPositionCorrection(true);
    physics.SetContinuousPhysics(false);
    physics.SetContactListener(&listener);
    physics.SetContactFilter(&filter);
    b2BodyDef definition;
    ground = physics.CreateBody(&definition);
    if (!ground)
        throw std::runtime_error("PhysicAttributes::InitWorld ground body was not created.");
}

// ------------------------------------------------------------------ creators
RetailCanonicalGameObjectFactory::RetailCanonicalGameObjectFactory(const RetailCanonicalCreatorOwners &value)
    : owners(value) {}

RetailCanonicalGameObjectFactory::~RetailCanonicalGameObjectFactory() = default;

std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createVehicle(RetailLevelObjectWorld &world,
                                                                                   RetailVehicleRecord record) {
    CityMetatypeRecord image; // The Structs::Car bytes the GOM read, for the existing decoder.
    image.type = record.basic.objectType;
    image.encoded = std::move(record.encoded);
    const auto car = readCityVehicleDefinition(image);
    auto vehicle = std::make_shared<RetailVehicle>(world, owners.physics, owners.vehicleHost);
    vehicle->bindMaterialTypes(*owners.materialTypes);
    if (owners.vehicleDisable) // OG-336: vt+0x78 Vehicle::disable 0x310fa9's callees
        vehicle->bindDisableHost(*owners.vehicleDisable);
    vehicle->load(car, record.basic.objectType, owners.carFactory);
    return vehicle;
}

RetailNpcWorld &RetailCanonicalGameObjectFactory::npcWorld(RetailLevelObjectWorld &level) {
    if (!npcOwners) {
        const auto &n = owners.npc;
        characterWorld.reset(new RetailCharacterWorld{level, n.characterGlobals, n.characterHost, n.random, n.ammo,
                                                      n.reloadSound});
        npcOwners.reset(new RetailNpcWorld{*characterWorld, n.npcGlobals, n.npcHost});
        boundLevel = &level;
    } else if (boundLevel != &level) {
        throw std::logic_error("Canonical NPC creator serves exactly one GameObjectManager world.");
    }
    return *npcOwners;
}

std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createNpc(RetailLevelObjectWorld &world,
                                                                               RetailNpcRecord record) {
    auto npc = std::make_shared<RetailNpc>(npcWorld(world));
    npc->load(std::move(record), owners.gameFactory);
    return npc;
}

RetailLevelObjectKindsWorld &RetailCanonicalGameObjectFactory::kindsWorld(RetailLevelObjectWorld &level) {
    if (!kindOwners) {
        kindOwners.reset(new RetailLevelObjectKindsWorld{level, owners.gameFactory, owners.kindGlobals, owners.kindHost});
        kindsLevel = &level;
    } else if (kindsLevel != &level) {
        throw std::logic_error("Canonical Item/Checkpoint/Shop/Path/Transformation/SceneCamera creators serve exactly one "
                               "GameObjectManager world.");
    }
    return *kindOwners;
}

// OG-155: new Checkpoint(6) / Shop(13) / Path(14) / Item(15), then the kind's own Load.
std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createCheckpoint(RetailLevelObjectWorld &world,
                                                                                      RetailCheckpointRecord record) {
    auto object = std::make_shared<RetailCheckpointObject>(kindsWorld(world));
    object->load(std::move(record));
    return object;
}

std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createShop(RetailLevelObjectWorld &world,
                                                                                RetailCheckpointRecord record) {
    auto object = std::make_shared<RetailShopObject>(kindsWorld(world));
    object->load(std::move(record));
    return object;
}

std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createPath(RetailLevelObjectWorld &world,
                                                                                RetailPathRecord record) {
    auto object = std::make_shared<RetailPath>(kindsWorld(world));
    object->load(std::move(record));
    return object;
}

std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createItem(RetailLevelObjectWorld &world,
                                                                                RetailItemRecord record) {
    auto object = std::make_shared<RetailItem>(kindsWorld(world));
    object->load(std::move(record));
    return object;
}

// OG-156: the five remaining creators.
std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createWeapon(RetailLevelObjectWorld &world,
                                                                                  RetailWeaponRecord record) {
    if (!weaponObjects)
        throw std::logic_error("Canonical Weapon creator before bindWeaponObjects (the manager's s_gom view).");
    // Weapon::Load passes CGameFactory::getInstance to LevelObject::Load.
    return retailCreateWeaponObject(world, std::move(record), owners.gameFactory, owners.weaponHost, *weaponObjects);
}

std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createSceneCamera(RetailLevelObjectWorld &world,
                                                                                       RetailSceneCameraRecord record) {
    auto object = std::make_shared<RetailSceneCameraObject>(kindsWorld(world));
    object->load(std::move(record));
    return object; // the upcast LevelObject base (original complete + 28)
}

std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createTransformation(RetailLevelObjectWorld &world,
                                                                                          RetailMarkerRecord record) {
    auto object = std::make_shared<RetailTransformation>(kindsWorld(world));
    object->load(std::move(record));
    return object;
}

RetailRocketObjectWorld &RetailCanonicalGameObjectFactory::rocketWorld(RetailLevelObjectWorld &level) {
    if (!rocketOwners) {
        rocketOwners.reset(new RetailRocketObjectWorld{level, owners.gameFactory, owners.physics, owners.explosion,
                                                       owners.explosionHost, owners.rocketHost});
        rocketLevel = &level;
    } else if (rocketLevel != &level) {
        throw std::logic_error("Canonical Rocket creator serves exactly one GameObjectManager world.");
    }
    return *rocketOwners;
}

std::shared_ptr<RetailLevelObject> RetailCanonicalGameObjectFactory::createRocket(RetailLevelObjectWorld &world,
                                                                                  RetailRocketRecord record) {
    auto object = std::make_shared<RetailRocketObject>(rocketWorld(world));
    object->load(std::move(record));
    return object;
}

void RetailCanonicalGameObjectFactory::createSpawnPoint(RetailLevelObjectWorld &, RetailSpawnPointRecord record) {
    if (!spawnSystem)
        throw std::logic_error("Canonical SpawnPoint creator before bindSpawnPoints (SPAWN_POINT.md).");
    spawnSystem->create(record); // new SpawnPoint(9) + Load; the system keeps it
}

void RetailCanonicalGameObjectFactory::bindSpawnPoints(RetailSpawnPointSystem &system) {
    if (spawnSystem && spawnSystem != &system)
        throw std::logic_error("Canonical SpawnPoint creator serves exactly one RetailSpawnPointSystem.");
    spawnSystem = &system;
}

void RetailCanonicalGameObjectFactory::bindWeaponObjects(RetailWeaponObjects &objects) {
    if (weaponObjects && weaponObjects != &objects)
        throw std::logic_error("Canonical Weapon creator serves exactly one s_gom view.");
    weaponObjects = &objects;
}

// ---------------------------------------------------------------- the driver
RetailWorldLoader::RetailWorldLoader(const RetailWorldLoadOwners &value) : owners(value) {}

// The manager (its objects borrow the catalogue) is released first, as GameObjectManager::Clear
// 0x314fa0 releases s_gom: list0, list2, list1 cleared while s_gom is still the manager (an object's
// D2 reaches it: NPC D2 0x2fdb79's RemoveAndDestroy of its Weapon), then `delete this; s_gom = 0`.
// A session runs that Clear earlier, at GS3DStuff::unload's position; then the lists are empty here.
RetailWorldLoader::~RetailWorldLoader() {
    if (gom) {
        try {
            gom->lists().clearLists();
        } catch (const std::exception &e) {
            retailTeardownAbort("GameObjectManager::Clear 0x314fa0 (world loader)", e.what());
        }
    }
    gom.reset();
}

RetailWorldDescriptor RetailWorldLoader::descriptor(std::size_t part) {
    if (partsReleased)
        throw std::logic_error("City parts were already deleted by GS3DStuff::load step 5.");
    if (part >= parts.size())
        throw std::out_of_range("City part index outside s_cityParts (original unchecked).");
    const auto &path = parts[part];
    return readRetailWorldDescriptor(path, retailReadResource(owners.files, path));
}

void RetailWorldLoader::addFromDescriptor(const RetailWorldDescriptor &d, bool spawnPointsOnly) {
    worldState.flags |= d.flags;
    worldState.unknown8 = 1;
    if (!gom)
        throw std::logic_error("World::AddFromDescriptor before GameObjectManager::Setup (original NULL s_gom).");
    auto bytes = retailReadResource(owners.files, d.objectsPath);
    if (!spawnPointsOnly)
        gom->load(d.objectsPath, std::move(bytes));
    else
        gom->loadSpawnPoints(d.objectsPath, std::move(bytes));
}

std::int32_t RetailWorldLoader::load(std::int32_t step, std::int32_t &percent) {
    if (step < 0 || step > 13)
        throw std::out_of_range("GS3DStuff::load step outside 0..13.");
    auto &host = owners.host;
    percent += loadingPercents[static_cast<std::size_t>(step)];
    switch (step) {
    case 0:
        host.loadPerformanceProfile(loadingProfile);
        owners.pools.setup(); // SceneNodeManager::getInstance()->setup()
        host.addMaterialRenderer();
        return 1;
    case 1:
        host.setDriverOption(128, true);
        lastTimeValue = host.realTime();
        host.setTargetFrameRate(100);
        return 2;
    case 2: {
        // GameObjectManager::Setup0x315edd: s_gom = new GameObjectManager, whose
        // ctor0x315e5d runs LoadMetatypes0x315b4d ("./metatypes.gmap").
        if (gom)
            throw std::logic_error("GameObjectManager::Setup ran twice (the original leaks the first manager).");
        metatypes.emplace(loadCityMetatypeCatalog(owners.files));
        gom = std::make_unique<RetailGameObjectManager>(
            RetailGameObjectManagerOwners{owners.tables, *metatypes, owners.pools, owners.graph, owners.targets,
                                          owners.highlights, owners.gameFactory, owners.creators});
        owners.tables.setup(); // LevelObject::setup0x3167e1
        parts = readRetailCityDesc(retailReadResource(owners.files, cityPartsFile));
        partsReleased = false;
        curCityPart = 0;
        curCityStep = 0;
        return 3;
    }
    case 3: {
        const auto d = descriptor(static_cast<std::size_t>(curCityPart));
        if (curCityStep == 0)
            host.loadCityVisual(d);
        else
            addFromDescriptor(d, true); // loadCityGameObjects(descriptor, true)
        ++curCityPart;
        const auto count = static_cast<std::int32_t>(parts.size());
        if (curCityPart >= count) {
            curCityPart = 0;
            ++curCityStep;
        }
        if (curCityPart < count && curCityStep <= 1)
            return 3;
        return 4;
    }
    case 4:
        host.buildCity();
        return 5;
    case 5:
        for (std::size_t i = 0; i < parts.size(); ++i)
            addFromDescriptor(descriptor(i), false); // loadCityGameObjects(descriptor, false)
        parts.clear();
        partsReleased = true;
        host.createAllSpawnInstances(*gom);
        host.setCameraFarValue(9000.0f);
        return 6;
    case 6:
        host.createNeighborTris(loadingHeightmap);
        host.loadArrays(loadingNavigation);
        owners.physics.initWorld(host.contactListener(), host.contactFilter());
        host.allocateVisibilityArrays();
        return 7;
    case 7:
        host.createSkyBox(loadingBackground);
        return 8;
    case 8:
        host.createSunGlow(loadingGlow);
        return 9;
    case 9: {
        const auto type = host.createPlayer(owners.physics.world());
        player = type;
        gom->lists().addGameObjectOfType(owners.tables.category[type]);
        host.initWeaponManager();
        host.setWeaponManagerPlayer();
        if (host.hasMinimap())
            host.followPlayerOnMinimap();
        host.switchPlayerContext0();
        return 10;
    }
    case 10:
        for (std::int32_t list = 0; list < 3; ++list) {
            for (auto *entry = gom->lists().first(list); entry; entry = entry->next()) {
                auto &object = dynamic_cast<RetailLevelObject &>(*entry);
                switch (owners.tables.category[object.cachedMetatype()]) {
                case 5: {
                    auto *character = dynamic_cast<RetailCharacter *>(&object);
                    if (!character)
                        throw std::logic_error("Category 5 object without a Character init (vtable 0x7c).");
                    character->init();
                    break;
                }
                case 15:
                    if (host.itemValue88(object) == 3 && host.hasMinimap())
                        host.registerForMapTracking(object, false);
                    break;
                case 4:
                    host.addWeapon(object);
                    break;
                }
                host.cleanNode(object.sceneNode());
            }
        }
        return 11;
    case 11: {
        loaded = true; // GSLoading::setGameLoaded(true)
        host.setScriptDebug(false);
        host.loadMissions(loadingMissions);
        const bool continuing = host.mainMenuGameContinue();
        host.loadScript(loadingScripts, continuing);
        host.loadHighlights(loadingHighlights);
        host.loadBloodObjects(loadingBloodPuddle, loadingBloodParticle);
        host.setScriptPlayer();
        host.cameraEnterPlayerMode();
        return 12;
    }
    case 12:
        host.createBulletManager();
        host.createTrailManager();
        host.setFog();
        host.setOrientation();
        host.wantedLevelManager();
        return 13;
    default: { // 13
        host.allocSoundBuffers();
        host.setCameraTouchScreenInputs(!host.inCinematic());
        host.setDrawAll(true);
        host.initControls();
        if (host.controlsLocked())
            host.unlockControls();
        const auto list = host.playlist();
        if (list > -2) {
            host.initIPod();
            host.useIPodRadio();
            host.setPlaylist(list);
        }
        return 14;
    }
    }
}

bool RetailLoadingState::update(RetailWorldLoader &loader, RetailLoadingHost &host) {
    if (unknown4 <= 13) {
        char text[16];
        std::snprintf(text, sizeof text, "%i%%", unknown8);
        host.setLoadingText(text);
        unknown4 = loader.load(unknown4, unknown8);
        host.clearTouchScreen();
    } else {
        ++unknown4;
    }
    if (unknown4 == 17) {
        host.enterGame();
        return true;
    }
    return false;
}
