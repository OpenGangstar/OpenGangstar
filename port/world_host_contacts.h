#pragma once

// OG-200 (HOST_INVENTORY.md cluster K23): the production RetailContactHost, the game bindings of
// ContactListener::Add 0x320351 / Persist 0x31d7a1 / Remove 0x31a5ed (retail_contacts.cpp ports the
// listener policy). The original reads Box2DUserInfo::+0 (the LevelObject*) of each body's user data
// and then its own fields; natively the body user data is RetailPhysicsBodyData whose `owner` is the
// object's Box2D owner identity, and this host answers every listener call from the object that
// owns that identity (no second copy of any field):
//
//   owner identity                             object
//   RetailVehicle::ownerIdentity()             Vehicle  (s_type 3)
//   RetailNpc::physicsIdentity()               NPC      (s_type 5)
//   the session's playerPhysicsOwner           PlayerTest (s_type 8; GetPlayer()+4 in the original)
//   RetailPhysicsBodyData::owner of the body   Rocket   (s_type 12; Rocket +52 body's user data)
//
// Role records (the listener writes through them):
//   npc        RetailNpc::contactState(): +296 / +356 are its own fields, +428 / +440 re-read per call
//   vehicle    RetailVehicle::contactState(): +784 / +792 / +344 / +696 / +924 are its own fields
//   rocket     a per-Rocket view re-read per call: launcher = Rocket +60's identity, exploded92 = +92
//   character  RetailWorldContactParts: Character +196 (RetailNpc::lastHitVehicle for an NPC, the
//              RetailCharacter +196 word for the Player) and PlayerTest +372, re-read per call; the
//              listener's +196 store (Add 0x320baa) reaches its owner in hitByCar (OG-274)
//
// Every other method calls the native body of the original callee (see world_host_contacts.cpp).
// Vehicle::playHorn 0x312fb9 is ported here: it is reached only from the listener.
//
// OG-274: RetailWorldContactCharacters is the production RetailWorldContactParts and the K09
// RetailVehicleLastHitCharacters (Vehicle::notifyHitNPCofDespawn 0x30a311); setCurrentJumpShape is
// the ContactFilter's PhysicAttributes::SetCurrentJumpShape 0x31ccf1 for an owner the K45 Vehicle
// attributes do not answer.

#include "retail_contacts.h"
#include "world_host_vehicle_physics.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#include "retail_object_views.h"

class RetailCharacter;
class RetailControlManager;
class RetailEventManager;
class RetailGameObjectManagerLists;
class RetailLevelObject;
class RetailNpc;
class RetailPlayerObject;
class RetailPlayerObjectHost;
class RetailRandom48;
class RetailRocketObject;
class RetailSpawnPointSystem;
class RetailSpawnSeatVehicles;
class RetailVehicle;
class RetailWorldAiSeats;
class RetailWorldSound;
class b2Shape;

// The other clusters' part of the listener's Character record. Character +196 (lastHitVehicle) is the
// NPC's K20 RetailNpcVehicle view (RetailNpc::lastHitVehicle) and, for the Player, the RetailCharacter
// +196 word (RetailCharacter::lastHitVehicleWord); PlayerTest +372 is read with it (Add 0x320764).
class RetailWorldContactParts {
  public:
    virtual ~RetailWorldContactParts() = default;
    // The record of `character`, re-read from its owners at each call (the listener reads it right
    // after): lastHitVehicle = Character +196's Vehicle identity (RetailVehicle::ownerIdentity),
    // playerWord372 = PlayerTest +372.
    virtual RetailContactCharacterState &character(RetailCharacter &) = 0;
    // Add 0x320baa `str r10, [r9, #0xc4]`: the listener's store of the record's lastHitVehicle.
    // RetailWorldContactHost::hitByCar hands it to the Character's +196 owner before Character::hitByCar
    // 0x2f6299 (the store's next call). `vehicle` is the Vehicle the stored identity names (NULL: NULL).
    virtual void storeLastHitVehicle(RetailCharacter &, RetailVehicle *vehicle) = 0;
};

// ---------------------------------------------------------------- OG-274: the production parts
struct RetailWorldContactCharacterOwners {
    std::function<RetailGameObjectManagerLists *()> manager; // GameObjectManager::s_gom (step 2; NULL before)
    std::function<RetailPlayerObject *()> player;            // PlayerTest::GetPlayer 0x300dc9
    RetailWorldAiSeats &npcVehicles;                          // K20: an NPC's +196 RetailNpcVehicle view
};

// Character +196 / PlayerTest +372 over their native owners:
//   NPC     +196 RetailNpc::lastHitVehicle / setLastHitVehicle (the K20 RetailWorldNpcVehicle of the
//           Vehicle, RetailWorldAiSeats::npcVehicle); the record's playerWord372 is never read for a
//           category-5 actor (Add 0x320764 tests it only for s_type 8) and stays 0
//   Player  +196 RetailCharacter::lastHitVehicleWord; +372 RetailPlayer::carState (PlayerTest +0x174)
// Any other Character throws naming Add 0x320351.
//
// Vehicle::notifyHitNPCofDespawn 0x30a311 (K09, RetailVehicle::notifyHitNPCofDespawn walks the words):
// npcLastHitVehicles() answers one word per GameObjectManager::GetFirst(0) object whose s_type is 5
// (0x30a334..0x30a340), loaded with that NPC's +196 identity; playerLastHitVehicle() (the function's
// next call, 0x30a354) first hands every NPC word the walk cleared to RetailNpc::setLastHitVehicle(NULL)
// (the walk only clears), then answers GetPlayer() +0xc8 (a NULL Player throws: 0x30a35a dereferences).
class RetailWorldContactCharacters final : public RetailWorldContactParts, public RetailVehicleLastHitCharacters {
  public:
    explicit RetailWorldContactCharacters(const RetailWorldContactCharacterOwners &);
    RetailWorldContactCharacters(const RetailWorldContactCharacters &) = delete;
    RetailWorldContactCharacters &operator=(const RetailWorldContactCharacters &) = delete;
    ~RetailWorldContactCharacters() override;

    RetailContactCharacterState &character(RetailCharacter &) override;
    void storeLastHitVehicle(RetailCharacter &, RetailVehicle *vehicle) override;
    std::vector<RetailPhysicsOwnerState **> npcLastHitVehicles() override;
    RetailPhysicsOwnerState *&playerLastHitVehicle() override;

  private:
    struct Walked {
        RetailNpc *npc;
        RetailPhysicsOwnerState *before;
        RetailPhysicsOwnerState *word;
    };
    RetailWorldContactCharacterOwners o;
    RetailObjectViews<RetailContactCharacterState> records;
    std::vector<Walked> walked; // the open notifyHitNPCofDespawn walk (npcLastHitVehicles)
    bool walkOpen = false;
};

// Character +196 of an NPC as a Box2D owner identity: RetailNpc::lastHitVehicle's Vehicle
// (RetailNpcVehicle::levelObject) ownerIdentity, NULL when unset. A view that is not a Vehicle throws.
RetailPhysicsOwnerState *retailNpcLastHitVehicleIdentity(RetailNpc &);

// What the K23 host reads, resolved at each call (most exist only after GS3DStuff::load steps 2 / 9).
struct RetailWorldContactOwners {
    std::function<RetailGameObjectManagerLists *()> manager; // GameObjectManager lists (step 2; NULL before)
    std::function<RetailSpawnPointSystem *()> spawnPoints;   // SpawnPoint::s_spawnPool (NULL before step 2)
    std::function<RetailPlayerObject *()> player;            // PlayerTest::GetPlayer 0x300dc9
    RetailPhysicsOwnerState &playerOwner;                     // the Player's Box2D owner identity
    std::function<RetailPlayerObjectHost *()> playerHost;    // PlayerTest::onObjectKilled 0x304c05 (K04)
    std::function<RetailControlManager &()> controls;        // Application +0x48 CControlManager
    std::function<RetailEventManager &()> events;            // Application +0x38 EventManager
    std::function<RetailWorldSound &()> sound;               // SoundManager (K12)
    RetailRandom48 &random;                                  // lrand48
    RetailSpawnSeatVehicles &seats;                          // K20: the Vehicle of the Player's seat
    RetailWorldContactParts &parts;
};

class RetailWorldContactHost final : public RetailContactHost {
  public:
    explicit RetailWorldContactHost(const RetailWorldContactOwners &);
    RetailWorldContactHost(const RetailWorldContactHost &) = delete;
    RetailWorldContactHost &operator=(const RetailWorldContactHost &) = delete;
    ~RetailWorldContactHost() override;

    RetailContactNpcState &npc(RetailPhysicsOwnerState &) override;
    RetailContactVehicleState &vehicle(RetailPhysicsOwnerState &) override;
    RetailContactRocketState &rocket(RetailPhysicsOwnerState &) override;
    RetailContactCharacterState &character(RetailPhysicsOwnerState &) override;
    RetailPhysicsOwnerState *playerOwner() override;   // GetPlayer() ? GetPlayer()+4 : NULL
    RetailPhysicsOwnerState *playerVehicle() override; // GetPlayer() vt+0x1c getVehicle 0x301231
    RetailContactVector position(RetailPhysicsOwnerState &) override; // vt+0x30 GetPosition
    RetailContactVector front(RetailPhysicsOwnerState &) override;    // vt+0x3c GetFront
    RetailContactVector right(RetailPhysicsOwnerState &) override;    // vt+0x38 GetRight
    float speed(RetailPhysicsOwnerState &) override;                  // vt+0x58 GetSpeed
    bool dead(RetailPhysicsOwnerState &) override;                    // vt+0x54 isDead
    bool dying(RetailPhysicsOwnerState &) override;                   // Character::isDying 0x2f15a1
    std::int32_t health(RetailPhysicsOwnerState &) override;          // Character vt+0x50 getHealth
    std::int32_t metatype(RetailPhysicsOwnerState &) override;        // LevelObject::GetMetatype 0x316a51
    RetailContactVector destination(RetailPhysicsOwnerState &) override; // Character +0x5c..+0x64
    void setDestination(RetailPhysicsOwnerState &, RetailContactVector, int limitCm) override; // 0x2f2105
    void runToLocationBase(RetailPhysicsOwnerState &, RetailContactVector) override; // 0x2f3fa5
    void setTarget(RetailPhysicsOwnerState &, RetailPhysicsOwnerState &vehicle) override; // vt+0xdc
    void hitByCar(RetailPhysicsOwnerState &, int direction, float amount,
                  RetailPhysicsOwnerState &vehicle) override;        // Character::hitByCar 0x2f6299
    void lockPlayerControls() override;                               // CControlManager::lock 0x32d1bd
    void playerOnObjectKilled(RetailPhysicsOwnerState &) override;    // PlayerTest::onObjectKilled 0x304c05
    void playHorn(RetailPhysicsOwnerState &) override;                // Vehicle::playHorn 0x312fb9
    void explode(RetailPhysicsOwnerState &, bool drawEffect) override; // Rocket::explode 0x32fbd5
    void collision(RetailPhysicsOwnerState &, RetailContactVector, int otherCategory) override; // 0x313385
    void raisePlayerEvent4() override; // EventManager::raise 0x35494d (EvPlayer 22, 4)

    // ContactFilter::ShouldCollide's jump-surface branch, owner->+24->SetCurrentJumpShape 0x31ccf1, for
    // an owner the K45 RetailWorldVehicleAttributes does not answer (the session asks K45 first). Only a
    // Vehicle's PhysicAttributes has a native RetailJumpController; every other owner throws naming it.
    void setCurrentJumpShape(RetailPhysicsOwnerState &owner, b2Shape &surface);

    // The object answering `owner` (also during its own destruction, see resolve()).
    RetailLevelObject &object(RetailPhysicsOwnerState &owner);
    std::size_t cachedOwners() const { return cache.size(); }

  private:
    enum class Kind { player, npc, vehicle, rocket };
    struct Entry {
        Kind kind;
        RetailLevelObject *object;
        void *typed; // the RetailPlayerObject / RetailNpc / RetailVehicle / RetailRocketObject
        std::weak_ptr<RetailLevelObject> identity;
    };
    Entry resolve(RetailPhysicsOwnerState &owner);
    bool scan(const RetailPhysicsOwnerState &owner, Entry &out) const;
    static bool classify(RetailLevelObject &object, const RetailPhysicsOwnerState &owner, Entry &out);
    RetailCharacter &characterOf(RetailPhysicsOwnerState &owner, const char *what);
    RetailVehicle &vehicleOf(RetailPhysicsOwnerState &owner, const char *what);
    RetailPlayerObject &requirePlayer(const char *what) const;

    RetailWorldContactOwners o;
    std::unordered_map<const RetailPhysicsOwnerState *, Entry> cache;
    // The Character record character() last returned per owner (hitByCar hands its +196 store on).
    std::unordered_map<const RetailPhysicsOwnerState *, RetailContactCharacterState *> characterRecords;
    RetailObjectViews<RetailContactRocketState> rockets;
};

// Vehicle::playHorn 0x312fb9 over a native Vehicle: r = lrand48() % 7; +972 (driverBehavior) when -1
// becomes lrand48() % 2; the sound of row (+972 != 0) column r is played bracketed (SoundManager
// +0x8c, playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL)); +792 = 1. Returns the sound id.
std::int32_t retailVehiclePlayHorn(RetailVehicle &, RetailRandom48 &, RetailWorldSound &);
