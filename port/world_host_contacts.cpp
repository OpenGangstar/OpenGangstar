#include "world_host_contacts.h"

#include "retail_ai.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_game_object_manager.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_rocket_object.h"
#include "retail_spawn_point.h"
#include "retail_vehicle.h"
#include "world_host_ai.h"
#include "world_host_npc.h"
#include "world_host_sound.h"
#include "world_host_spawn.h"

#include <array>
#include <stdexcept>
#include <string>

namespace {
RetailContactVector vector(const std::array<float, 3> &p) { return {p[0], p[1], p[2]}; }
std::array<float, 3> point(const RetailContactVector &v) { return {v.x, v.y, v.z}; }

[[noreturn]] void unanswered(const char *what) {
    throw std::logic_error(std::string(what) + ": the Box2DUserInfo owner names no object of that kind "
                                               "(ContactListener 0x320351 / 0x31d7a1 / 0x31a5ed).");
}

// Rocket +52's b2Body user data: the Box2DUserInfo whose owner the Rocket's shapes carry.
const RetailPhysicsOwnerState *rocketOwner(RetailRocketObject &rocket) {
    auto *body = rocket.rocket().body();
    if (!body)
        return nullptr;
    auto *data = static_cast<RetailPhysicsBodyData *>(body->GetUserData());
    return data ? data->owner : nullptr;
}
} // namespace

// ---------------------------------------------------------------- Vehicle::playHorn 0x312fb9
std::int32_t retailVehiclePlayHorn(RetailVehicle &vehicle, RetailRandom48 &random, RetailWorldSound &sound) {
    // 0x312fc4: r4 = lrand48() % 7 (__aeabi_idivmod).
    const std::int32_t column = random.lrand48() % 7;
    // 0x312fce: +972 == -1 -> lrand48() & 0x80000001 sign-fixed (% 2), stored to +972.
    std::int32_t behavior = vehicle.tuning().driverBehavior;
    if (behavior == -1) {
        behavior = random.lrand48() % 2;
        vehicle.setDriverRecord(vehicle.tuning().driverMetatype, behavior);
    }
    // The two .rodata rows the switch selects (0x312ff6.. / 0x313040..).
    static constexpr std::array<std::int32_t, 7> plain{0xe2, 0xef, 0xe6, 0xe8, 0xe5, 0xf4, 0xf3};
    static constexpr std::array<std::int32_t, 7> other{0xe2, 0xef, 0xe6, 0xe8, 0xec, 0xe3, 0xea};
    const std::int32_t id = (behavior == 0 ? plain : other)[static_cast<std::size_t>(column)];
    sound.playBracketed(id, false); // +0x8c = 1; playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL); +0x8c = 0
    vehicle.contactState().turnSoundPlaying = true; // strb 1, +792
    return id;
}

// ---------------------------------------------------------------- the K23 host
RetailWorldContactHost::RetailWorldContactHost(const RetailWorldContactOwners &owners) : o(owners) {
    if (!o.manager || !o.spawnPoints || !o.player || !o.playerHost || !o.controls || !o.events || !o.sound)
        throw std::invalid_argument("RetailWorldContactHost needs every ContactListener owner.");
}

RetailWorldContactHost::~RetailWorldContactHost() = default;

bool RetailWorldContactHost::classify(RetailLevelObject &object, const RetailPhysicsOwnerState &owner, Entry &out) {
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object); vehicle && &vehicle->ownerIdentity() == &owner) {
        out = {Kind::vehicle, &object, vehicle, object.weak_from_this()};
        return true;
    }
    if (auto *npc = dynamic_cast<RetailNpc *>(&object); npc && &npc->physicsIdentity() == &owner) {
        out = {Kind::npc, &object, npc, object.weak_from_this()};
        return true;
    }
    if (auto *rocket = dynamic_cast<RetailRocketObject *>(&object); rocket && rocketOwner(*rocket) == &owner) {
        out = {Kind::rocket, &object, rocket, object.weak_from_this()};
        return true;
    }
    return false;
}

// The GameObjectManager lists (0, 1, 2) and the SpawnPoint pool: every object whose body the
// listener can see is in one of them while it is linked.
bool RetailWorldContactHost::scan(const RetailPhysicsOwnerState &owner, Entry &out) const {
    if (auto *manager = o.manager())
        for (std::int32_t list = 0; list < 3; ++list)
            for (auto *entity = manager->first(list); entity; entity = entity->next())
                if (auto *object = dynamic_cast<RetailLevelObject *>(entity); object && classify(*object, owner, out))
                    return true;
    if (auto *spawn = o.spawnPoints())
        for (auto *object : spawn->spawnPool())
            if (object && classify(*object, owner, out))
                return true;
    return false;
}

// The object of a Box2D owner identity. A cached object whose shared identity is alive is the
// answer; otherwise the lists are searched. A body names its owner until the object's destructor
// destroys it (b2World::DestroyBody runs the listener's Remove from ~Vehicle / ~Rocket / NPC
// cleanPhysic), so an owner that no linked object answers any more (the object is being destroyed,
// or the lists are being cleared: their walks reject) is still its cached object.
RetailWorldContactHost::Entry RetailWorldContactHost::resolve(RetailPhysicsOwnerState &owner) {
    if (&owner == &o.playerOwner) {
        auto *player = o.player();
        if (!player)
            throw std::logic_error("ContactListener: the Player's Box2DUserInfo owner with no PlayerTest.");
        return {Kind::player, player, player, player->weak_from_this()};
    }
    const auto cached = cache.find(&owner);
    if (cached != cache.end() && !cached->second.identity.expired())
        return cached->second;
    Entry found{};
    bool answered = false;
    try {
        answered = scan(owner, found);
    } catch (const std::logic_error &) {
        if (cached == cache.end())
            throw; // a list walk rejected and nothing ever answered this owner
    }
    if (answered) {
        cache[&owner] = found;
        return found;
    }
    if (cached != cache.end())
        return cached->second;
    throw std::logic_error("ContactListener: a Box2DUserInfo owner that no GameObjectManager / SpawnPoint object "
                           "and not the Player answers.");
}

RetailLevelObject &RetailWorldContactHost::object(RetailPhysicsOwnerState &owner) { return *resolve(owner).object; }

RetailPlayerObject &RetailWorldContactHost::requirePlayer(const char *what) const {
    auto *player = o.player();
    if (!player)
        throw std::logic_error(std::string(what) + ": PlayerTest::GetPlayer 0x300dc9 is NULL (the original "
                                                   "dereferences it).");
    return *player;
}

RetailCharacter &RetailWorldContactHost::characterOf(RetailPhysicsOwnerState &owner, const char *what) {
    const auto entry = resolve(owner);
    if (entry.kind == Kind::player)
        return *static_cast<RetailPlayerObject *>(entry.typed);
    if (entry.kind == Kind::npc)
        return *static_cast<RetailNpc *>(entry.typed);
    unanswered(what);
}

RetailVehicle &RetailWorldContactHost::vehicleOf(RetailPhysicsOwnerState &owner, const char *what) {
    const auto entry = resolve(owner);
    if (entry.kind != Kind::vehicle)
        unanswered(what);
    return *static_cast<RetailVehicle *>(entry.typed);
}

// ---- role records
RetailContactNpcState &RetailWorldContactHost::npc(RetailPhysicsOwnerState &owner) {
    const auto entry = resolve(owner);
    if (entry.kind != Kind::npc)
        unanswered("ContactListener NPC record (+296 / +356 / +428 / +440)");
    return static_cast<RetailNpc *>(entry.typed)->contactState();
}

RetailContactVehicleState &RetailWorldContactHost::vehicle(RetailPhysicsOwnerState &owner) {
    return vehicleOf(owner, "ContactListener Vehicle record (+784 / +792 / +344 / +696 / +924)").contactState();
}

RetailContactRocketState &RetailWorldContactHost::rocket(RetailPhysicsOwnerState &owner) {
    const auto entry = resolve(owner);
    if (entry.kind != Kind::rocket)
        unanswered("ContactListener Rocket record (+60 / +92)");
    auto &rocketObject = *static_cast<RetailRocketObject *>(entry.typed);
    auto &view = rockets.get(
        rocketObject, [] { return std::make_unique<RetailContactRocketState>(RetailContactRocketState{nullptr, false}); },
        "ContactListener Rocket");
    // Add 0x320612..: Rocket +60 (the launcher Character, GetPlayer()+4 for the Player) compared with
    // the other body's object, then +92 (exploded).
    view.launcher = nullptr;
    if (auto *launcher = rocketObject.owner()) {
        if (launcher == o.player())
            view.launcher = &o.playerOwner;
        else if (auto *npcLauncher = dynamic_cast<RetailNpc *>(launcher))
            view.launcher = &npcLauncher->physicsIdentity();
        else
            throw std::logic_error("Rocket +60 is a Character with no Box2D owner identity.");
    }
    view.exploded92 = rocketObject.rocket().explodedPending();
    return view;
}

RetailContactCharacterState &RetailWorldContactHost::character(RetailPhysicsOwnerState &owner) {
    auto &record = o.parts.character(characterOf(owner, "ContactListener Character record (+196 / PlayerTest +372)"));
    characterRecords[&owner] = &record;
    return record;
}

// ---- the Player
RetailPhysicsOwnerState *RetailWorldContactHost::playerOwner() { return o.player() ? &o.playerOwner : nullptr; }

RetailPhysicsOwnerState *RetailWorldContactHost::playerVehicle() {
    auto seat = requirePlayer("ContactListener GetPlayer()->getVehicle()").getVehicle(); // vt+0x1c 0x301231
    if (!seat)
        return nullptr;
    return &o.seats.vehicle(*seat).ownerIdentity();
}

// ---- LevelObject / Character reads
RetailContactVector RetailWorldContactHost::position(RetailPhysicsOwnerState &owner) {
    return vector(object(owner).getPosition());
}
RetailContactVector RetailWorldContactHost::front(RetailPhysicsOwnerState &owner) { return vector(object(owner).getFront()); }
RetailContactVector RetailWorldContactHost::right(RetailPhysicsOwnerState &owner) { return vector(object(owner).getRight()); }
float RetailWorldContactHost::speed(RetailPhysicsOwnerState &owner) { return retailLevelObjectGetSpeed(object(owner)); }
bool RetailWorldContactHost::dead(RetailPhysicsOwnerState &owner) { return object(owner).isDead(); }
bool RetailWorldContactHost::dying(RetailPhysicsOwnerState &owner) {
    return characterOf(owner, "Character::isDying 0x2f15a1").isDying();
}
std::int32_t RetailWorldContactHost::health(RetailPhysicsOwnerState &owner) {
    return characterOf(owner, "Character vt+0x50 getHealth").getHealth();
}
std::int32_t RetailWorldContactHost::metatype(RetailPhysicsOwnerState &owner) { return object(owner).metatype(); }
RetailContactVector RetailWorldContactHost::destination(RetailPhysicsOwnerState &owner) {
    return vector(characterOf(owner, "Character destination +0x5c").movementState().destinationCm);
}

// ---- Character operations
void RetailWorldContactHost::setDestination(RetailPhysicsOwnerState &owner, RetailContactVector value, int limitCm) {
    characterOf(owner, "Character::setDestination 0x2f2105").setDestination(point(value), limitCm);
}
void RetailWorldContactHost::runToLocationBase(RetailPhysicsOwnerState &owner, RetailContactVector value) {
    characterOf(owner, "Character::runToLocation 0x2f3fa5").characterRunToLocation(point(value));
}
void RetailWorldContactHost::setTarget(RetailPhysicsOwnerState &owner, RetailPhysicsOwnerState &vehicleOwner) {
    auto &character = characterOf(owner, "Character vt+0xdc SetTarget");
    auto &target = vehicleOf(vehicleOwner, "Character vt+0xdc SetTarget (the Vehicle)");
    character.setTarget(target.shared_from_this());
}
void RetailWorldContactHost::hitByCar(RetailPhysicsOwnerState &owner, int direction, float amount,
                                      RetailPhysicsOwnerState &vehicleOwner) {
    auto &character = characterOf(owner, "Character::hitByCar 0x2f6299");
    // Add 0x320baa: the listener stored the record's lastHitVehicle right before this call; the store
    // reaches the Character's +196 owner first (Character::hitByCar runs after it in the original).
    const auto record = characterRecords.find(&owner);
    if (record == characterRecords.end())
        throw std::logic_error("Character::hitByCar 0x2f6299 without the ContactListener Character record whose "
                               "+196 store (Add 0x320baa) precedes it.");
    auto *stored = record->second->lastHitVehicle;
    o.parts.storeLastHitVehicle(character,
                                stored ? &vehicleOf(*stored, "ContactListener::Add 0x320baa Character +196 store") : nullptr);
    character.hitByCar(direction, amount, &vehicleOf(vehicleOwner, "Character::hitByCar 0x2f6299 (the Vehicle)"));
}
void RetailWorldContactHost::lockPlayerControls() { o.controls().lock(); }
void RetailWorldContactHost::playerOnObjectKilled(RetailPhysicsOwnerState &owner) {
    requirePlayer("PlayerTest::onObjectKilled 0x304c05");
    auto *host = o.playerHost();
    if (!host)
        throw std::logic_error("PlayerTest::onObjectKilled 0x304c05 before the step-9 Player host exists.");
    host->onObjectKilled(&object(owner));
}

// ---- Vehicle / Rocket operations
void RetailWorldContactHost::playHorn(RetailPhysicsOwnerState &owner) {
    retailVehiclePlayHorn(vehicleOf(owner, "Vehicle::playHorn 0x312fb9"), o.random, o.sound());
}
void RetailWorldContactHost::explode(RetailPhysicsOwnerState &owner, bool drawEffect) {
    const auto entry = resolve(owner);
    if (entry.kind != Kind::rocket)
        unanswered("Rocket::explode 0x32fbd5");
    static_cast<RetailRocketObject *>(entry.typed)->explode(drawEffect);
}
void RetailWorldContactHost::collision(RetailPhysicsOwnerState &owner, RetailContactVector impact, int otherCategory) {
    vehicleOf(owner, "Vehicle::collision 0x313385").collision(point(impact), otherCategory);
}
void RetailWorldContactHost::raisePlayerEvent4() {
    // Add 0x32099e..0x3209cc: Application::GetInstance()->+0x38 EventManager::raise of the stack EvPlayer
    // {type 22, +8 = 4}, then its destructor.
    o.events().raise(RetailAiEvent(22, 4, nullptr));
}

// ---- ContactFilter::ShouldCollide's jump-surface branch (OG-274)
void RetailWorldContactHost::setCurrentJumpShape(RetailPhysicsOwnerState &owner, b2Shape &) {
    // ContactFilter::ShouldCollide 0x31dc7d: owner->+24 (the PhysicAttributes) ->SetCurrentJumpShape(shape)
    // 0x31ccf1, whose body (the PhysicAttributes jump state) RetailJumpController::setCurrentShape ports.
    switch (resolve(owner).kind) {
    case Kind::player:
    case Kind::npc:
        throw std::logic_error(
            "PhysicAttributes::SetCurrentJumpShape 0x31ccf1 on a Character's PhysicAttributes (+24): "
            "RetailCharacterPhysics builds its RetailActorPhysics height controller without the PhysicAttributes "
            "jump state (no RetailJumpController; Character::initPhysic's PhysicAttributes carries one), so the "
            "jump surface has no native store.");
    case Kind::rocket:
        throw std::logic_error(
            "PhysicAttributes::SetCurrentJumpShape 0x31ccf1 on a Rocket's PhysicAttributes (+24, Rocket(int)'s "
            "new PhysicAttributes(1, 0)): RetailRocketObject has no PhysicAttributes jump state "
            "(RetailJumpController).");
    case Kind::vehicle:
        break;
    }
    throw std::logic_error("PhysicAttributes::SetCurrentJumpShape 0x31ccf1 on a Vehicle whose PhysicAttributes (+24) "
                           "the K45 RetailWorldVehicleAttributes did not build (RetailVehicleHost::"
                           "createPhysicAttributes).");
}

// ---------------------------------------------------------------- OG-274: Character +196 / PlayerTest +372
RetailPhysicsOwnerState *retailNpcLastHitVehicleIdentity(RetailNpc &npc) {
    const auto view = npc.lastHitVehicle(); // Character +196
    if (!view)
        return nullptr;
    auto *vehicle = dynamic_cast<RetailVehicle *>(&view->levelObject());
    if (!vehicle)
        throw std::logic_error("NPC Character +196 names a RetailNpcVehicle whose LevelObject is not a Vehicle.");
    return &vehicle->ownerIdentity();
}

RetailWorldContactCharacters::RetailWorldContactCharacters(const RetailWorldContactCharacterOwners &owners)
    : o(owners) {
    if (!o.manager || !o.player)
        throw std::invalid_argument("RetailWorldContactCharacters needs the GameObjectManager and Player owners.");
}

RetailWorldContactCharacters::~RetailWorldContactCharacters() = default;

RetailContactCharacterState &RetailWorldContactCharacters::character(RetailCharacter &character) {
    auto &record = records.get(
        character, [] { return std::make_unique<RetailContactCharacterState>(RetailContactCharacterState{nullptr, 0}); },
        "ContactListener Character");
    if (auto *npc = dynamic_cast<RetailNpc *>(&character)) {
        record.lastHitVehicle = retailNpcLastHitVehicleIdentity(*npc);
        return record; // playerWord372: never read for s_type 5 (Add 0x320764)
    }
    auto *player = o.player();
    if (player && player == &character) {
        record.lastHitVehicle = player->lastHitVehicleWord();                          // GetPlayer() +0xc8
        record.playerWord372 = static_cast<std::uint32_t>(player->carState().carState); // +0x174 (0x32076e)
        return record;
    }
    throw std::logic_error("ContactListener::Add 0x320351 Character record of a Character that is neither an NPC "
                           "nor PlayerTest::GetPlayer 0x300dc9.");
}

void RetailWorldContactCharacters::storeLastHitVehicle(RetailCharacter &character, RetailVehicle *vehicle) {
    if (auto *npc = dynamic_cast<RetailNpc *>(&character)) {
        // The K20 view of the Vehicle (RetailWorldNpcVehicle, the one per Vehicle NPC::Update reads).
        npc->setLastHitVehicle(vehicle ? o.npcVehicles.npcVehicle(*vehicle) : nullptr);
        return;
    }
    auto *player = o.player();
    if (player && player == &character) {
        player->lastHitVehicleWord() = vehicle ? &vehicle->ownerIdentity() : nullptr;
        return;
    }
    throw std::logic_error("ContactListener::Add 0x320baa Character +196 store on a Character that is neither an "
                           "NPC nor PlayerTest::GetPlayer 0x300dc9.");
}

std::vector<RetailPhysicsOwnerState **> RetailWorldContactCharacters::npcLastHitVehicles() {
    if (walkOpen)
        throw std::logic_error("Vehicle::notifyHitNPCofDespawn 0x30a311: a GetFirst(0) walk opened before the "
                               "previous one's GetPlayer() +0xc8 read (0x30a354) closed it.");
    auto *manager = o.manager();
    if (!manager)
        throw std::logic_error("Vehicle::notifyHitNPCofDespawn 0x30a311: GameObjectManager::s_gom is NULL (0x30a320 "
                               "dereferences it).");
    walked.clear();
    for (auto *entity = manager->first(0); entity; entity = entity->next()) { // GetFirst(0) 0x314ff5, +12 next
        auto *object = dynamic_cast<RetailLevelObject *>(entity);
        if (!object)
            throw std::logic_error("GameObjectManager list 0 holds an entity that is not a LevelObject.");
        if (object->levelCategory() != 5) // s_type[+36] (0x30a334..0x30a33e)
            continue;
        auto *npc = dynamic_cast<RetailNpc *>(object);
        if (!npc)
            throw std::logic_error("Vehicle::notifyHitNPCofDespawn 0x30a311: an s_type 5 LevelObject that is not an "
                                   "NPC (its Character +196 has no native owner).");
        auto *identity = retailNpcLastHitVehicleIdentity(*npc);
        walked.push_back({npc, identity, identity});
    }
    walkOpen = true;
    std::vector<RetailPhysicsOwnerState **> words;
    words.reserve(walked.size());
    for (auto &entry : walked)
        words.push_back(&entry.word);
    return words;
}

RetailPhysicsOwnerState *&RetailWorldContactCharacters::playerLastHitVehicle() {
    if (walkOpen) {
        walkOpen = false;
        for (const auto &entry : walked) {
            if (entry.word == entry.before)
                continue;
            if (entry.word) // 0x30a34a..0x30a34c stores only 0
                throw std::logic_error("Vehicle::notifyHitNPCofDespawn 0x30a311: an NPC Character +196 word was "
                                       "changed to a non-NULL value (the walk only clears it).");
            entry.npc->setLastHitVehicle(nullptr);
        }
        walked.clear();
    }
    auto *player = o.player(); // PlayerTest::GetPlayer 0x300dc9 (0x30a354)
    if (!player)
        throw std::logic_error("Vehicle::notifyHitNPCofDespawn 0x30a311: PlayerTest::GetPlayer 0x300dc9 is NULL "
                               "(0x30a35a reads its +0xc8).");
    return player->lastHitVehicleWord();
}
