#include "world_host_ai.h"
#include "world_host_npc_vehicle.h"

#include "retail_character.h"
#include "retail_game_object_manager.h"
#include "retail_height.h"
#include "retail_level_object.h"
#include "retail_lock.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_random_position.h"
#include "retail_rocket_object.h"
#include "retail_scene_pool.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"

#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
RetailLevelObject &requireObject(RetailAiObject object, const char *caller) {
    if (!object)
        throw RetailAiError(std::string(caller) + ": the LevelObject is NULL (the original dereferences it).");
    return *object;
}

std::size_t physicSlot(std::int32_t slot, const char *caller) {
    if (slot < 0)
        throw RetailAiError(std::string(caller) + ": PhysicAttributes::GetNextRandomPos slot " + std::to_string(slot) +
                            " indexes before PhysicInfo[0].");
    return static_cast<std::size_t>(slot);
}
} // namespace

// ---------------------------------------------------------------- ported callees
std::int32_t retailGameObjectManagerSpawnNpcMetatype(RetailRandomPositionSource &random, std::int32_t metatype,
                                                     std::int32_t variant, std::int32_t chance) {
    if (metatype != -1)
        return metatype; // 0x316220: metatype + 1 != 0 -> SpawnGameObject(metatype)
    if (variant == -1)
        variant = random.lrand48() % 2; // 0x3162dc: lrand48() & 0x80000001 with the sign fix
    if (chance == -1)
        chance = random.lrand48() % 100; // 0x3162ce: __aeabi_idivmod(lrand48(), 100) remainder
    const auto roll = static_cast<std::uint32_t>(random.lrand48() % 100); // 0x316238
    // Every roll test is an unsigned (bls / bhi) compare of roll - base; chance is a signed bgt 70.
    if (variant == 0) {
        if (chance > 70) { // 0x316296
            if (roll <= 24) return 56;
            if (roll - 25 <= 24) return 60;
            if (roll - 50 <= 9) return 63;
            if (roll - 60 <= 9) return 64;
            if (roll - 70 <= 9) return 57;
            if (roll - 80 <= 9) return 58;
            if (roll - 90 <= 9) return 59;
            return -1;
        }
        if (roll <= 69) return 107; // 0x31624a
        if (roll - 70 <= 29) return 166;
        return -1;
    }
    if (chance > 70) { // 0x316276
        if (roll <= 34) return 54;
        if (roll - 35 <= 34) return 55;
        if (roll - 70 <= 14) return 95;
        if (roll - 85 <= 14) return 96;
        return -1;
    }
    if (roll <= 49) return 108; // 0x31625e
    if (roll - 50 <= 24) return 167;
    if (roll - 75 <= 24) return 168;
    return -1;
}

RetailLevelObject &retailGameObjectManagerSpawnNpc(RetailGameObjectManager &gom, RetailRandomPositionSource &random,
                                                   std::int32_t metatype, std::int32_t variant, std::int32_t chance) {
    // SpawnGameObject 0x315a15 (OG-136 RetailGameObjectManager::spawnGameObject). A metatype left
    // at -1 is outside the catalogue there (the original indexes before the metatype table).
    return gom.spawnGameObject(retailGameObjectManagerSpawnNpcMetatype(random, metatype, variant, chance));
}

RetailNpc &retailGameObjectManagerSpawnNpcInVehicle(RetailGameObjectManager &gom, RetailRandomPositionSource &random,
                                                    RetailVehicle &vehicle, RetailWorldAiSeats &seats,
                                                    std::int32_t metatype, std::int32_t behavior) {
    // spawnNPC(metatype, behavior, -1) 0x316346: behavior is spawnNPC's variant.
    auto &object = retailGameObjectManagerSpawnNpc(gom, random, metatype, behavior, -1);
    auto *npc = dynamic_cast<RetailNpc *>(&object);
    if (!npc)
        throw RetailAiError("GameObjectManager::spawnNPCInVehicle: metatype " + std::to_string(metatype) +
                            " is not an NPC (the original casts the spawned LevelObject to NPC*).");
    npc->onSpawn(); // 0x316350: vt+0x18 OnSpawn
    auto seat = seats.npcVehicle(vehicle);
    if (!seat)
        throw RetailAiError("GameObjectManager::spawnNPCInVehicle: the Vehicle has no Character +188 seat view (K20).");
    npc->initInVehicle(std::move(seat)); // 0x316358: Character::initInVehicle 0x2f48b1
    // 0x316364..0x31636c: AddGameObjectOfType(LevelObject::s_type[npc +36]).
    gom.lists().addGameObjectOfType(npc->levelCategory());
    return *npc;
}

void retailVehicleSetDriver(RetailVehicle &vehicle, RetailCharacter *driver) {
    RetailPhysicsOwnerState *identity = nullptr;
    if (driver) {
        auto *physics = driver->characterPhysics();
        if (!physics)
            throw RetailAiError("Vehicle::setDriver: the driver Character has no PhysicAttributes, so it has no "
                                "native physics identity for the Vehicle's +696 contact record.");
        identity = &physics->actor().ownerState();
    }
    vehicle.setDriver(driver, identity); // 0x308e54: +696 = driver
    if (!driver || driver->isPlayer())   // 0x308e56 / 0x308e5a Character::isPlayer 0x2f1999
        return;
    const std::int32_t metatype = driver->metatype(); // 0x308e68 LevelObject::GetMetatype 0x316a51
    const auto behavior = driver->driverBehaviorValue(); // 0x308e76: Character +240
    if (!behavior)
        throw RetailAiError("Vehicle::setDriver reads Character +240 of a driver whose +240 was never written "
                            "(the Character ctor leaves it uninitialised).");
    vehicle.setDriverRecord(metatype, *behavior); // +968 (0x308e72), +972 (0x308e7c)
}

bool retailVehicleReleasePlayer(RetailVehicle &vehicle) {
    auto *driver = dynamic_cast<RetailCharacter *>(const_cast<RetailLevelObject *>(vehicle.driverObject()));
    if (!driver || !driver->isPlayer())
        return false;
    vehicle.stopDriving(); // Vehicle::stopDriving 0x309189
    return true;
}

// ---------------------------------------------------------------- the owner
RetailWorldAi::RetailWorldAi(const RetailWorldAiOwners &owners) : o(owners) {
    if (!o.events || !o.player || !o.wanted || !o.processWantedLevel || !o.inCinematic || !o.gom || !o.tables ||
        !o.terrain || !o.timer || !o.dependencies.playerHost)
        throw std::invalid_argument("RetailWorldAi needs every owner accessor (RetailWorldAiOwners).");
}

// AIManager D2 0x340639 (RetailAiManager::~RetailAiManager) frees the list nodes only; the views
// outlive it (members are destroyed in reverse order).
RetailWorldAi::~RetailWorldAi() = default;

RetailAiManager &RetailWorldAi::manager() {
    if (!aiManager) {
        // __cxa_guard_acquire 0x2dbb00, AIManager() 0x340129 (Application::GetInstance()->
        // GetEventManager(): attach 17, 18, 20, 21), __cxa_guard_release, __aeabi_atexit(D1).
        // OG-372: the manager keeps no EventManager. AIManager() 0x340129 and clean 0x3406a9 (0x34070c
        // Application::GetInstance, 0x340710 ldr +0x38) read Application +0x38 at each call, so the binding
        // resolves o.events per call: an AIManager built in one session reaches the current session's
        // EventManager in a later one (clean's four detaches), never the released one.
        events = std::make_unique<RetailAiEventManagerBinding>(o.events);
        aiManager = std::make_unique<RetailAiManager>(*events, worldHost);
    }
    return *aiManager;
}

void RetailWorldAi::clean() {
    manager().clean(); // getInstance()->clean(): builds the manager first when no call did yet
    // No controller references a view any more; the retired views (of dead objects) go now.
    npcViews.releaseRetired();
    vehicleViews.releaseRetired();
}

RetailAiNpcBinding &RetailWorldAi::npcView(RetailNpc &npc) {
    return npcViews.get(npc, [&] { return std::make_unique<RetailAiNpcBinding>(npc, npcBindingHost); }, "RetailAiNpc");
}

RetailAiVehicleBinding &RetailWorldAi::vehicleView(RetailVehicle &vehicle) {
    return vehicleViews.get(
        vehicle, [&] { return std::make_unique<RetailAiVehicleBinding>(vehicle, vehicleBindingHost); }, "RetailAiVehicle");
}

RetailAiNpc &RetailWorldAi::npc(RetailLevelObject &object) {
    auto *npc = dynamic_cast<RetailNpc *>(&object);
    if (!npc)
        throw RetailAiError("AIManager::addAI(NPC*) / removeAI(NPC*) on a LevelObject that is not an NPC.");
    return npcView(*npc);
}

RetailAiVehicle &RetailWorldAi::vehicle(RetailLevelObject &object) {
    auto *vehicle = dynamic_cast<RetailVehicle *>(&object);
    if (!vehicle)
        throw RetailAiError("AIManager::addAI(Vehicle*) / removeAI(Vehicle*) on a LevelObject that is not a Vehicle.");
    return vehicleView(*vehicle);
}

RetailPlayerObject *RetailWorldAi::player() const { return o.player(); }

RetailPlayerObject &RetailWorldAi::requirePlayer(const char *caller) const {
    auto *player = o.player();
    if (!player)
        throw RetailAiError(std::string(caller) + " reads PlayerTest::GetPlayer() 0x300dc9 before GS3DStuff::load "
                                                  "step 9 created the Player (the original dereferences NULL).");
    return *player;
}

RetailGameObjectManager &RetailWorldAi::requireGom(const char *caller) const {
    auto *gom = o.gom();
    if (!gom)
        throw RetailAiError(std::string(caller) + " reads GameObjectManager::s_gom before GS3DStuff::load step 2.");
    return *gom;
}

RetailRandomPosition &RetailWorldAi::randomPosition(const char *caller) {
    const auto *terrain = o.terrain();
    if (!terrain)
        throw RetailAiError(std::string(caller) + ": PhysicAttributes::GetNextRandomPos 0x31cf75 before "
                                                  "GS3DStuff::load step 6 (LoadArrays) built the terrain.");
    if (terrain != randomTerrain || !random) {
        random = std::make_unique<RetailRandomPosition>(*terrain, o.random);
        randomTerrain = terrain;
    }
    return *random;
}

RetailLevelObject *RetailWorldAi::vehicleObject(RetailCharacterVehicle *seat) {
    return retailSeatVehicleObject(seat, o.dependencies.seats); // OG-280b: the one NULL-seat mapping
}

// ---------------------------------------------------------------- RetailAiWorld
RetailAiObject RetailWorldAiWorld::player() { return ai.player(); } // GetPlayer() +4: the Character base

std::uint32_t RetailWorldAiWorld::playerFlags240() {
    return ai.requirePlayer("PlayerTest +240").movementState().movementFlags;
}

RetailAiObject RetailWorldAiWorld::playerVehicle() {
    const auto seat = ai.requirePlayer("PlayerTest::getVehicle 0x301231").getVehicle(); // vt+0x1c
    return ai.vehicleObject(seat.get());
}

RetailAiPoint RetailWorldAiWorld::objectPosition(RetailAiObject object) {
    return requireObject(object, "LevelObject vt+0x30 GetPosition").getPosition();
}

// OG-255: the PlayerTest +312 / +368 words hold the LevelObject itself (the Player's object words); the
// empty word is NULL, a word whose object died throws.
RetailAiObject RetailWorldAiWorld::playerUnknown312() {
    auto &player = ai.requirePlayer("PlayerTest +312");
    return player.objectWords().object(player.scriptState().nearVehicle, "PlayerTest +312");
}

RetailAiObject RetailWorldAiWorld::playerUnknown368() {
    auto &player = ai.requirePlayer("PlayerTest +368");
    return player.objectWords().object(player.scriptState().moveToTarget, "PlayerTest +368");
}

bool RetailWorldAiWorld::playerUnknown372() { return ai.requirePlayer("PlayerTest +372").carState().carState != 0; }

std::int32_t &RetailWorldAiWorld::wantedLevel() { return ai.owners().wanted().level; }

void RetailWorldAiWorld::processWantedLevel() { ai.owners().processWantedLevel(); }

std::int32_t RetailWorldAiWorld::lrand48() { return ai.owners().random.lrand48(); }

RetailAiNpc *RetailWorldAiWorld::spawnNpcInVehicle(RetailAiVehicle &vehicle, std::int32_t metatype, std::int32_t flag) {
    auto *object = dynamic_cast<RetailVehicle *>(vehicle.object());
    if (!object)
        throw RetailAiError("GameObjectManager::spawnNPCInVehicle: the AI vehicle is not a Vehicle.");
    auto &npc = retailGameObjectManagerSpawnNpcInVehicle(ai.requireGom("GameObjectManager::spawnNPCInVehicle"),
                                                         ai.owners().random, *object,
                                                         ai.owners().dependencies.npcVehicles, metatype, flag);
    return &ai.npcView(npc);
}

void RetailWorldAiWorld::gomRemove(RetailAiNpc &npc) {
    ai.requireGom("GameObjectManager::Remove").lists().remove(requireObject(npc.object(), "GameObjectManager::Remove"));
}

void RetailWorldAiWorld::gomAdd(RetailAiNpc &npc, std::int32_t selector) {
    ai.requireGom("GameObjectManager::Add").lists().add(requireObject(npc.object(), "GameObjectManager::Add"), selector);
}

void RetailWorldAiWorld::invalidAiType(std::int32_t type) {
    std::printf("AIManager was asked to addAI on an invalid AI Type: %i\n", static_cast<int>(type));
}

RetailAiNpc *RetailWorldAiWorld::npc(RetailAiObject object) {
    auto *npc = dynamic_cast<RetailNpc *>(object);
    return npc ? &ai.npcView(*npc) : nullptr;
}

RetailAiVehicle *RetailWorldAiWorld::vehicle(RetailAiObject object) {
    auto *vehicle = dynamic_cast<RetailVehicle *>(object);
    return vehicle ? &ai.vehicleView(*vehicle) : nullptr;
}

// ---------------------------------------------------------------- RetailAiVehicleBindingHost
RetailAiNpc *RetailWorldAiVehicleHost::driverNpc(RetailVehicle &vehicle) {
    const RetailLevelObject *driver = vehicle.driverObject(); // Vehicle +696
    if (!driver)
        return nullptr;
    auto *npc = dynamic_cast<RetailNpc *>(const_cast<RetailLevelObject *>(driver));
    if (!npc)
        throw RetailAiError("Vehicle +696 is a Character that is not an NPC (the Player drives); the vehicle "
                            "controllers read NPC fields of it.");
    return &ai.npcView(*npc);
}

void RetailWorldAiVehicleHost::setDriver(RetailVehicle &vehicle, RetailAiNpc *driver) {
    RetailCharacter *character = nullptr;
    if (driver) {
        character = dynamic_cast<RetailNpc *>(driver->object());
        if (!character)
            throw RetailAiError("Vehicle::setDriver: the AI driver is not an NPC.");
    }
    retailVehicleSetDriver(vehicle, character);
}

RetailAiPoint RetailWorldAiVehicleHost::nextRandomPos(RetailVehicle &vehicle, std::int32_t slot, std::int32_t mode,
                                                      const RetailAiPoint &from) {
    // getPhysicAttributes() (+24) -> GetNextRandomPos(slot, mode, position) 0x31cf75.
    auto *attributes = dynamic_cast<RetailVehiclePhysicAttributes *>(vehicle.physics());
    if (!attributes)
        throw RetailAiError("Vehicle GetNextRandomPos: the Vehicle's PhysicAttributes (+24) is NULL (CreateBody "
                            "did not run).");
    auto &height = ai.owners().dependencies.vehicleAttributes.heightController(*attributes);
    return ai.randomPosition("Vehicle GetNextRandomPos")
        .next(height, physicSlot(slot, "Vehicle GetNextRandomPos"), mode, from);
}

// ---------------------------------------------------------------- RetailAiNpcBindingHost
std::shared_ptr<RetailNpcVehicle> RetailWorldAiNpcHost::npcVehicle(RetailAiObject object) {
    if (!object)
        return nullptr;
    auto *vehicle = dynamic_cast<RetailVehicle *>(object);
    if (!vehicle)
        throw RetailAiError("NPC::goToVehicle: the AI object is not a Vehicle.");
    return ai.owners().dependencies.npcVehicles.npcVehicle(*vehicle);
}

RetailNpcCombatContext RetailWorldAiNpcHost::combat(RetailNpc &npc) {
    return ai.owners().dependencies.characters.combat(npc);
}

bool RetailWorldAiNpcHost::canSeeLevelObject(RetailNpc &npc, RetailAiObject other, RetailAiPoint &point) {
    return ai.owners().dependencies.sight.canSeeLevelObject(
        npc, requireObject(other, "LevelObject::canSeeLevelObject 0x317381"), point);
}

RetailAiPoint RetailWorldAiNpcHost::nextRandomPos(RetailNpc &npc, std::int32_t slot, std::int32_t mode,
                                                  const RetailAiPoint &from) {
    // getPhysicAttributes() (+24) -> GetNextRandomPos(slot, mode, position) 0x31cf75 over the
    // Character's PhysicAttributes (its one-slot RetailActorPhysics height controller).
    auto *physics = npc.characterPhysics();
    if (!physics)
        throw RetailAiError("NPC GetNextRandomPos: the NPC's PhysicAttributes (+24) is NULL.");
    return ai.randomPosition("NPC GetNextRandomPos")
        .next(physics->actor().heightController(), physicSlot(slot, "NPC GetNextRandomPos"), mode, from);
}

bool RetailWorldAiNpcHost::sceneVisible(RetailNpc &npc) {
    // sceneNode (+16) && sceneNode vt+0x48 ISceneNode::isVisible 0x272881 (the +0x12c word).
    auto *scene = npc.sceneNode();
    return scene && scene->root().visible();
}

void RetailWorldAiNpcHost::show(RetailNpc &npc) { ai.owners().dependencies.characters.show(npc); }

void RetailWorldAiNpcHost::getOutOfVehicle(RetailNpc &npc, bool a, bool b) {
    ai.owners().dependencies.characters.getOutOfVehicle(npc, a, b);
}

void RetailWorldAiNpcHost::raiseNpcEvent(std::int32_t state, RetailNpc &npc) {
    // Application::GetInstance()->GetEventManager()->raise(EvNPC(state, npc)) 0x35494d.
    ai.owners().events().raise(RetailAiEvent(16, state, &npc));
}

// ---------------------------------------------------------------- RetailAiCombatSfxHost
std::uint32_t RetailWorldAiCombatSfx::realTime() { return ai.owners().timer().getRealTime(); }

std::int32_t RetailWorldAiCombatSfx::sfxRand48() { return ai.owners().random.lrand48(); }

void RetailWorldAiCombatSfx::playSound(std::int32_t id) { ai.owners().dependencies.sound.playCombatSfx(id); }

std::vector<RetailAiCombatNpc *> RetailWorldAiCombatSfx::category5Objects() {
    // GameObjectManager::GetFirst(0) 0x314ff5, then LevelObject +12 (next) until NULL; the objects
    // whose LevelObject::s_type[+36] is 5 (0x2fe6c8..0x2fe6d2).
    auto &lists = ai.requireGom("NPC::triggerCombatSFX GameObjectManager::GetFirst").lists();
    const auto &tables = ai.owners().tables();
    std::vector<RetailAiCombatNpc *> objects;
    for (auto *entity = lists.first(0); entity; entity = entity->next()) {
        auto *object = dynamic_cast<RetailLevelObject *>(entity);
        if (!object)
            throw RetailAiError("GameObjectManager list 0 holds an entity that is not a LevelObject.");
        if (tables.category[object->cachedMetatype()] != 5)
            continue;
        auto *npc = dynamic_cast<RetailNpc *>(object);
        if (!npc)
            throw RetailAiError("NPC::triggerCombatSFX: a category-5 object is not an NPC.");
        objects.push_back(&ai.npcView(*npc));
    }
    return objects;
}

// ---------------------------------------------------------------- RetailAiDetectHost
bool RetailWorldAiDetect::inCinematic() { return ai.owners().inCinematic(); }

bool RetailWorldAiDetect::objectHasSceneNode(RetailAiObject object) {
    return requireObject(object, "LevelObject +16").sceneNode() != nullptr;
}

std::int32_t RetailWorldAiDetect::objectCategory(RetailAiObject object) {
    // LevelObject::s_type[objectType (+36)]: the table read, not the virtual getSpawnType.
    return ai.owners().tables().category[requireObject(object, "LevelObject::s_type").cachedMetatype()];
}

std::uint32_t RetailWorldAiDetect::objectMovementFlags(RetailAiObject object) {
    auto *character = dynamic_cast<RetailCharacter *>(&requireObject(object, "Character +236"));
    if (!character)
        throw RetailAiError("NPC::_detect reads Character +236 of a LevelObject that is not a Character.");
    return retailCharacterMovementFlags(*character);
}

RetailAiObject RetailWorldAiDetect::objectVehicle(RetailAiObject object) {
    auto *character = dynamic_cast<RetailCharacter *>(&requireObject(object, "Character::getVehicle"));
    if (!character)
        throw RetailAiError("NPC::_detect calls vt+0xbc getVehicle of a LevelObject that is not a Character.");
    // vt+0xbc (Character::getVehicle 0x2f1459 / PlayerTest 0x301231): the K20 Vehicle behind the seat.
    return ai.vehicleObject(character->getVehicle().get());
}

RetailAiPoint RetailWorldAiDetect::objectPosition(RetailAiObject object) {
    return requireObject(object, "LevelObject vt+0x30 GetPosition").getPosition();
}

RetailAiObject RetailWorldAiDetect::detectPlayer() { return ai.player(); }

std::uint32_t RetailWorldAiDetect::detectPlayerFlags240() {
    return ai.requirePlayer("PlayerTest +240").movementState().movementFlags;
}

// ---------------------------------------------------------------- OG-271: LevelObject sight / rays
bool RetailWorldAiSight::castRay(RetailLevelObject &, const RetailAiPoint &, const RetailAiPoint &, RetailAiPoint &,
                                 RetailAiPoint &, RetailLevelObject *&, bool) {
    throw RetailAiError("LevelObject::CastRay 0x3179d5: this RetailWorldAiSight is not the world's Box2D / height-map "
                        "owner (RetailWorldLevelObjectSight).");
}

namespace {
RetailRayObject ray(RetailLevelObject *object) { return object; }
RetailLevelObject &level(RetailRayObject object) {
    if (!object)
        throw RetailAiError("LevelObject ray: a NULL LevelObject read (the original dereferences it).");
    return *static_cast<RetailLevelObject *>(const_cast<void *>(object));
}
} // namespace

RetailWorldLevelObjectSight::RetailWorldLevelObjectSight(const RetailWorldSightOwners &owners) : o(owners) {
    if (!o.world || !o.tables || !o.player || !o.lock || !o.ownerObject)
        throw std::invalid_argument("RetailWorldLevelObjectSight needs every LevelObject ray owner.");
}

bool RetailWorldLevelObjectSight::canSeeLevelObject(RetailLevelObject &self, RetailLevelObject &other,
                                                    RetailAiPoint &point) {
    return retailLevelObjectCanSeeLevelObject(*this, ray(&self), ray(&other), point);
}

bool RetailWorldLevelObjectSight::castRay(RetailLevelObject &self, const RetailAiPoint &start,
                                          const RetailAiPoint &direction, RetailAiPoint &point, RetailAiPoint &normal,
                                          RetailLevelObject *&object, bool detailed) {
    RetailRayObject hit = ray(object);
    const bool clear = retailLevelObjectCastRay(*this, ray(&self), start, direction, point, normal, hit, detailed);
    object = hit ? &level(hit) : nullptr;
    return clear;
}

b2World &RetailWorldLevelObjectSight::world() { return o.world(); }

RetailHeightPoint RetailWorldLevelObjectSight::position(RetailRayObject object) {
    return level(object).getPosition(); // vt+0x30 GetPosition
}

std::int32_t RetailWorldLevelObjectSight::category(RetailRayObject object) {
    return o.tables().category[level(object).cachedMetatype()]; // s_type[byte +0x24]
}

RetailHeightController &RetailWorldLevelObjectSight::physicAttributes(RetailRayObject object) {
    auto &target = level(object);
    if (auto *character = dynamic_cast<RetailCharacter *>(&target)) {
        auto *physics = character->characterPhysics();
        if (!physics)
            throw RetailAiError("LevelObject +24 PhysicAttributes of a Character is NULL (the original dereferences "
                                "it).");
        return physics->actor().heightController();
    }
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&target)) {
        auto *attributes = dynamic_cast<RetailVehiclePhysicAttributes *>(vehicle->physics());
        if (!attributes)
            throw RetailAiError("LevelObject +24 PhysicAttributes of a Vehicle is NULL (CreateBody did not run).");
        return o.vehicleAttributes.heightController(*attributes);
    }
    throw RetailAiError("LevelObject +24 PhysicAttributes: the ray reads it of a LevelObject that is neither a "
                        "Character nor a Vehicle (no native height owner).");
}

const RetailPhysicsOwnerState *RetailWorldLevelObjectSight::ownerIdentity(RetailRayObject object) {
    auto &target = level(object);
    if (auto *character = dynamic_cast<RetailCharacter *>(&target)) {
        auto *physics = character->characterPhysics();
        return physics ? &physics->actor().ownerState() : nullptr;
    }
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&target))
        return &vehicle->ownerIdentity();
    if (auto *rocket = dynamic_cast<RetailRocketObject *>(&target)) {
        auto *body = rocket->rocket().body();
        auto *data = body ? static_cast<RetailPhysicsBodyData *>(body->GetUserData()) : nullptr;
        return data ? data->owner : nullptr;
    }
    return nullptr;
}

RetailRayObject RetailWorldLevelObjectSight::ownerObject(const RetailPhysicsOwnerState &owner) {
    return ray(&o.ownerObject(const_cast<RetailPhysicsOwnerState &>(owner)));
}

RetailRayObject RetailWorldLevelObjectSight::vehicleDriver(RetailRayObject object) {
    auto *vehicle = dynamic_cast<RetailVehicle *>(&level(object));
    if (!vehicle)
        throw RetailAiError("LevelObject::canSeeLevelObject 0x317381: an s_type 3 LevelObject that is not a Vehicle "
                            "(its +0x2b8 driver is read).");
    return ray(const_cast<RetailLevelObject *>(vehicle->driverObject())); // Vehicle +696
}

RetailRayObject RetailWorldLevelObjectSight::player() { return ray(o.player()); } // GetPlayer() + 4

RetailRayObject RetailWorldLevelObjectSight::playerVehicle() {
    auto *player = o.player();
    if (!player)
        throw RetailAiError("LevelObject::CastRay 0x3179d5: PlayerTest::GetPlayer 0x300dc9 is NULL (the original "
                            "calls its vt+0x1c getVehicle).");
    const auto seat = player->getVehicle(); // PlayerTest::getVehicle 0x301231
    if (!seat)
        return nullptr;
    return ray(&o.seats.vehicle(*seat));
}

RetailRayObject RetailWorldLevelObjectSight::lockTarget() {
    return ray(o.lock().getInstance().target()); // Lock::getInstance 0x2fd1cd ->+4
}
