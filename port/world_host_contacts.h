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
//   character  the K05 / K20 owner of Character +196 and PlayerTest +372 (RetailWorldContactParts)
//
// Every other method calls the native body of the original callee (see world_host_contacts.cpp).
// Vehicle::playHorn 0x312fb9 is ported here: it is reached only from the listener.

#include "retail_contacts.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>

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
class RetailWorldSound;

// The other clusters' part of the listener's records. Character +196 (lastHitVehicle, written by
// Add 0x320baa) is the NPC's K20 RetailNpcVehicle view (RetailNpc::lastHitVehicle) and, for the
// Player, a Character field no native owner holds yet (RetailCharacterHost::playerClearHitByCar,
// K17); PlayerTest +372 is read with it (Add 0x320764). The record must be the live Character
// state of `character`; a binding without one throws naming Add 0x320351.
class RetailWorldContactParts {
  public:
    virtual ~RetailWorldContactParts() = default;
    virtual RetailContactCharacterState &character(RetailCharacter &) = 0;
};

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
    RetailObjectViews<RetailContactRocketState> rockets;
};

// Vehicle::playHorn 0x312fb9 over a native Vehicle: r = lrand48() % 7; +972 (driverBehavior) when -1
// becomes lrand48() % 2; the sound of row (+972 != 0) column r is played bracketed (SoundManager
// +0x8c, playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL)); +792 = 1. Returns the sound id.
std::int32_t retailVehiclePlayHorn(RetailVehicle &, RetailRandom48 &, RetailWorldSound &);
