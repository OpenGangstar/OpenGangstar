#pragma once

// OG-207 (HOST_INVENTORY.md cluster K19): the production NPC combat hosts, the world the NPC combat
// code (retail_npc.cpp, OG-143: NPC::equipWeapon 0x2fe269 / attachWeaponToHand 0x2fd4bd,
// acquireTarget 0x2fd839, _arrest 0x2fd6c1, die 0x2ff01d, attackTarget 0x2ff5d1) and the canonical
// RetailNpcCombatBinding call. They hold no game state of their own: every owner is the world's,
// resolved per call (as the original reads its singletons).
//
// RetailWorldNpcCombat (RetailNpcCombatHost, 13 rows; its inherited RetailCharacterCombatHost rows
// forward to the K18 RetailWorldCharacterCombat through RetailWorldCharacterCombatForward):
//   attackableTarget      GameObjectManager::getAttackableTarget 0x3160d9 with
//                         getDistanceFromAttackableTarget 0x315f39 (ported here:
//                         retailGetAttackableTarget) over the session's GameObjectManager list 0
//   handRemoveAll         ISceneNode::removeAll 0x273b4d (vt+0x74) on the NPC's l/r_h_weapon-node
//   handAddChild          ISceneNode::addChild 0x273479 (vt+0x6c): the hand gets the Weapon scene
//                         (LevelObject +16, or the K14 constructSecondary scene) through
//                         RetailActorGraph's nested scene edge (OG-244)
//                         A hand / Weapon identity is a raw ISceneNode of the global hierarchy (the
//                         NPC's findNodeByUID node), a scene an edge of that hierarchy holds (its
//                         root is the ISceneNode), or a K14 construction (RetailWorldWeaponHost::
//                         constructedScene); any other identity throws.
//   unarmedRange          WeaponManager::getWeaponInList 0x3314d5(0, -1)->getRange 0x330365
//   objectHealth          vt+0x50 getHealth: Character 0x2f1475 (+220), Vehicle 0x307b69 (+920), every
//                         other LevelObject LevelObject::getHealth 0x2f74f1 (`return 0`)
//   objectVehicle         vt+0xbc getVehicle (Character 0x2f1459 / PlayerTest 0x301231) as the K20
//                         Vehicle LevelObject (RetailSpawnSeatVehicles)
//   objectMovementFlags   Character +236 (movementState().movementFlags)
//   vehicleDriver         Vehicle::getDriver (inline +696: RetailVehicle::driverObject)
//   raiseNpcDeath         EventManager::raise 0x35494d(EvNPCDeath(17, npc)) (0x2ff044..0x2ff050)
//   dropItem              Item::drop 0x2fc851: the metatype remap (retailItemDropMetatype),
//                         CreateGameObjectFromMetatype, AddGameObjectOfType, vt+0x40 SetPosition, a
//                         non-zero amount at Item +104, +4 |= 0x101, GameObjectManager::Add(item, 1),
//                         Item::unlock and vt+0x18 OnSpawn
//   playerUnknown417      NPC::_arrest 0x2fd6ca: GetPlayer() byte +417 (RetailPlayerObject::unknown417)
//   setPlayerUnknown424   0x2fd6d6 / 0x2fd6e8: GetPlayer() byte +424 (RetailPlayerObject::unknown424)
//   playerClearTarget     PlayerTest::_SetTarget 0x301261(0, true) (RetailPlayerObject::setPlayerTarget)
// and setNodeVisible (the inherited K18 row) for the hand / Weapon nodes attachWeaponToHand
// 0x2fd4e4 / 0x2fd4ee shows (ISceneNode::setVisible vt+0x50); every other node stays the K18 row's.
//
// RetailWorldNpcCombatBindings (RetailNpcCombatBindingHost, 9 rows):
//   combatWeapon          the Weapon object behind a RetailWeapon (the K17 RetailWorldNpcHost
//                         createWeapon / WeaponManager list resolution): RetailWeaponObject::combat
//   combatVehicleOf       K20 RetailWorldNpcVehicles::vehicleOf (NPC::goToVehicle's Vehicle)
//   seatVehicle           Character +188 (direct read: Character::getVehicle 0x2f1459 body) as the
//                         K20 RetailWorldNpcVehicles::combatSeat
//   positionInVehicle     (OG-326) Character::positionInVehicle 0x2f4a79 on the NPC: the K20 seat of +188, the
//                         shared retailCharacterSeatRotation / retailCharacterSeatPosition (retail_character.h)
//                         and the 0x2f4b8a tail b2Body::SetXForm(+0xb4, (x / 100, y / 100), 0)
//   hijacked / exitVehicle / getInVehicle / closeVehicleDoorFromInside / throwOutDriver
//                         (OG-350) Character 0x2f64b9 / 0x2f6001 / 0x2f390d / 0x2f1921 / 0x2f4cf9: the ported
//                         retail_character_vehicle.h bodies over this NPC (RetailWorldNpcCombatBindings::Transition:
//                         its RetailNpc words, its K20 +188 seat's RetailVehicle, the K18 / K17 / K20 / K07 owners)
//   enterVehicle / getOutOfVehicle (not RetailNpcCombatBindingHost rows: the K20 RetailNpcSeatPart rows the
//                         session's NpcSeatPart forwards) Character::enterVehicle 0x2f50c9 / getOutOfVehicle 0x2f4ead
//                         over the same Transition. Character::show 0x2f4659 is RetailCharacter::show (OG-349).
//
// Ported here (no native owner before OG-207):
//   GameObjectManager::getDistanceFromAttackableTarget 0x315f39   retailGetDistanceFromAttackableTarget
//   GameObjectManager::getAttackableTarget 0x3160d9               retailGetAttackableTarget
// Their callee LevelObject::isVisibleOnScreen 0x31696d (reached only when the Character asking is the Player) is
// retailLevelObjectIsVisibleOnScreen (OG-350): a NULL getSkinMesh (vt+0x5c) answers false. OG-363: vt+0x5c is
// the NPC's Character +172 (RetailNpc::skinMeshNode), the Player's Character +172 (RetailPlayerObject::
// skinMeshNode; PlayerTest's Character vtable holds Character::getSkinMesh 0x2f1485) and a Vehicle's +324
// (Vehicle::getSkinMesh 0x307b19, RetailVehiclePooledScene::skin); CameraManager::getCamera ->getViewFrustum
// (vt+0x150) is RetailWorldNpcCombatOwners::viewFrustum (the session's RetailWorldSession::viewFrustum).

#include "retail_npc.h"
#include "retail_visibility.h"
#include "world_host_npc_combat.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class RetailFactions;
class RetailActorScene;
class RetailActorSceneNode;
class RetailGameObjectManagerLists;
class RetailWeaponManager;
class RetailWeaponState;
class RetailWorldNpcVehicles;
class RetailNpcSeatPart;

// ------------------------------------------------------------------ ported callees
// The objects GameObjectManager::getAttackableTarget / getDistanceFromAttackableTarget read, as
// LevelObject identities (each read is the original's; offsets are evidence only).
class RetailAttackableTargetWorld {
  public:
    virtual ~RetailAttackableTargetWorld() = default;
    virtual RetailCombatObject firstObject() = 0;                 // GameObjectManager::GetFirst(0) 0x314ff5
    virtual RetailCombatObject nextObject(RetailCombatObject) = 0; // LevelObject +12
    virtual std::int32_t category(RetailCombatObject) = 0;        // LevelObject::s_type[+36]
    virtual std::uint32_t flags4(RetailCombatObject) = 0;         // LevelObject +4 (isEnabled 0x31683d: bit 0)
    virtual bool isDead(RetailCombatObject) = 0;                  // vt+0x54
    virtual std::int32_t health(RetailCombatObject) = 0;          // vt+0x50 getHealth
    virtual RetailCombatPoint position(RetailCombatObject) = 0;   // vt+0x30 GetPosition
    virtual std::optional<std::int32_t> faction(RetailCombatObject) = 0; // NPC +424 (unwritten: nullopt)
    virtual std::uint32_t flags356(RetailCombatObject npc) = 0;   // NPC +356
    virtual RetailCombatObject target260(RetailCombatObject npc) = 0; // Character +260
    virtual std::int32_t weaponRange(RetailCombatObject character) = 0; // vt+0xd8 getWeapon ->getRange 0x330365
    virtual std::int32_t weaponType(RetailCombatObject character) = 0;  // vt+0xd8 getWeapon ->getWeaponType 0x330355
    virtual RetailCombatObject player() = 0;                      // PlayerTest::GetPlayer 0x300dc9 +4 (NULL stays NULL)
    virtual const RetailFactions &factions() = 0;                 // Factions::s_factions
    virtual bool isVisibleOnScreen(RetailCombatObject) = 0;       // LevelObject::isVisibleOnScreen 0x31696d
};

// NPC::isHostileTo(LevelObject*) 0x2fe0e9 of the category-5 `npc` toward `other` (OG-181
// retailNpcIsHostileTo over the world's reads: NPC +356 flags, Character +260 target, +424 faction;
// `other`'s s_type, and its +424 faction when it is category 5). Shared by
// getDistanceFromAttackableTarget (here) and the OG-276 PlayerTest attack code
// (world_host_player_attack.cpp: getAttackableTarget 0x3033a2, 0x310a18 / 0x310d28).
bool retailWorldNpcIsHostileTo(RetailAttackableTargetWorld &, RetailCombatObject npc, RetailCombatObject other);
// GameObjectManager::getDistanceFromAttackableTarget(Character*, int range, LevelObject*, bool) 0x315f39:
//   target == character, or (s_type != 8 and !(+4 & 4)), or isDead          -> -1
//   npc = s_type[target] == 5 ? target : NULL
//   character is the Player (Character::isPlayer 0x2f1999):
//     flag && npc && !npc->isHostileTo(character) && !Factions::isFactionEnemy(npc +424) -> -1
//     !target->isVisibleOnScreen()                                          -> -1
//   otherwise, npc NULL: s_type[target] == 8 && Factions::isFactionFriendly(character +424) -> -1
//              npc set:  npc->isHostileTo(character): character +424 == 2 -> health test
//                        else npc +424 == 2: character +424 must be 1; npc +424 == 1: character
//                        +424 must be 2, then the health test; any other npc faction -> -1
//              health test: npc->getHealth() (vt+0x50) <= 25 -> -1
//   d = (int)(float)sqrt((double)((dx * dx + dy * dy) + dz * dz)), d = target - character position;
//   the Player with d > range -> -1; else d.
std::int32_t retailGetDistanceFromAttackableTarget(RetailAttackableTargetWorld &, RetailCombatObject character,
                                                   std::int32_t range, RetailCombatObject target, bool flag);
// GameObjectManager::getAttackableTarget(Character*) 0x3160d9: the nearest list-0 object of s_type 5
// (enabled, or +4 bit 7) at a distance >= 0 (range and !(weaponType == 9) per candidate; the first
// of equal distances wins); then, for a category-5 Character of faction 2, the Player (range, true)
// when strictly nearer or nothing was found.
RetailCombatObject retailGetAttackableTarget(RetailAttackableTargetWorld &, RetailCombatObject character);
// Item::drop 0x2fc860..0x2fc8f4: 0 -> 1, 8 / 41 -> 9, 42 / 155 -> 156, 123 -> 124, 128 -> 129, 130 -> 131;
// any other metatype stays.
std::int32_t retailItemDropMetatype(std::int32_t metatype);
// OG-490: Item::drop(int, vector3d, int) 0x2fc851 over one GameObjectManager's lists: CreateGameObjectFromMetatype
// 0x315969 of retailItemDropMetatype(metatype) (an object that is no Item throws RetailCombatError), AddGameObjectOfType
// (s_type[+36]), vt+0x40 Item::SetPosition, +104 = amount when non-zero, +4 |= 0x101, GameObjectManager::Add(item, 1),
// Item::unlock, vt+0x18 LevelObject::OnSpawn. The session's RetailWorldNpcCombat::dropItem and CityRender's item world
// (city_items.h) both run it. Returns the new Item.
class RetailItem;
RetailItem &retailItemDrop(RetailGameObjectManagerLists &, std::int32_t metatype, const std::array<float, 3> &position,
                           std::int32_t amount);
// OG-363: LevelObject vt+0x5c getSkinMesh on a native object: an NPC's Character +172 (RetailNpc::skinMeshNode),
// the Player's Character +172 (RetailPlayerObject::skinMeshNode), a Vehicle's +324 (RetailVehiclePooledScene::
// skin), NULL for any other LevelObject kind (LevelObject::getSkinMesh 0x2f74f9). A RetailCharacter that is
// neither an NPC nor the Player throws (no native +172 owner).
RetailActorSceneNode *retailWorldSkinMesh(RetailLevelObject &);

// ------------------------------------------------------------------ RetailNpcCombatHost
struct RetailWorldNpcCombatOwners {
    // GameObjectManager::s_gom's lists (NULL before load step 2).
    std::function<RetailGameObjectManagerLists *()> objects;
    std::function<RetailWeaponManager *()> weaponManager; // Application +0x50 WeaponManager (step 9)
    // K14 RetailWorldWeaponHost::constructedScene: the Weapon scene a constructSecondary built for an
    // identity while it lives (NULL otherwise).
    std::function<std::shared_ptr<RetailActorScene>(void *)> weaponScene;
    // OG-363: CameraManager::getInstance 0x332539 ->getCamera 0x331dd5 ->getViewFrustum (vt+0x150): the SViewFrustum
    // LevelObject::isVisibleOnScreen 0x31696d intersects (the session's RetailWorldSession::viewFrustum).
    std::function<RetailVisibilityFrustum()> viewFrustum;
};

class RetailWorldNpcCombat final : public RetailWorldCharacterCombatForward<RetailNpcCombatHost> {
  public:
    RetailWorldNpcCombat(RetailWorldCharacterCombat &, const RetailWorldNpcCombatOwners &);
    RetailWorldNpcCombat(const RetailWorldNpcCombat &) = delete;
    RetailWorldNpcCombat &operator=(const RetailWorldNpcCombat &) = delete;

    RetailCombatObject attackableTarget(RetailCombatObject npc) override;
    void handRemoveAll(void *hand) override;
    void handAddChild(void *hand, void *model) override;
    std::int32_t unarmedRange() override;
    std::int32_t objectHealth(RetailCombatObject) override;
    RetailCombatObject objectVehicle(RetailCombatObject) override;
    std::uint32_t objectMovementFlags(RetailCombatObject) override;
    RetailCombatObject vehicleDriver(RetailCombatObject vehicle) override;
    void raiseNpcDeath(RetailCombatObject npc) override;
    void dropItem(std::int32_t metatype, const RetailCombatPoint &, std::int32_t amount) override;
    bool playerUnknown417() override;
    void setPlayerUnknown424(bool) override;
    void playerClearTarget() override;
    // The inherited K18 row, for the hand / Weapon scene nodes of attachWeaponToHand.
    void setNodeVisible(void *node, bool) override;

    // The production GameObjectManager::getAttackableTarget world.
    RetailAttackableTargetWorld &attackableWorld() { return targets; }

  private:
    class Targets final : public RetailAttackableTargetWorld {
      public:
        explicit Targets(RetailWorldNpcCombat &h) : host(h) {}
        RetailCombatObject firstObject() override;
        RetailCombatObject nextObject(RetailCombatObject) override;
        std::int32_t category(RetailCombatObject) override;
        std::uint32_t flags4(RetailCombatObject) override;
        bool isDead(RetailCombatObject) override;
        std::int32_t health(RetailCombatObject) override;
        RetailCombatPoint position(RetailCombatObject) override;
        std::optional<std::int32_t> faction(RetailCombatObject) override;
        std::uint32_t flags356(RetailCombatObject) override;
        RetailCombatObject target260(RetailCombatObject) override;
        std::int32_t weaponRange(RetailCombatObject) override;
        std::int32_t weaponType(RetailCombatObject) override;
        RetailCombatObject player() override;
        const RetailFactions &factions() override;
        bool isVisibleOnScreen(RetailCombatObject) override;

      private:
        RetailWorldNpcCombat &host;
    };
    RetailPlayerObject &requirePlayer(const char *caller);
    RetailActorSceneNode *liveNode(void *identity);
    RetailWorldNpcCombatOwners o;
    Targets targets{*this};
};

// ------------------------------------------------------------------ RetailNpcCombatBindingHost
struct RetailWorldNpcCombatBindingOwners {
    // K17 RetailWorldNpcHost: the Weapon object state behind a RetailWeapon its createWeapon
    // (WeaponManager::createWeapon 0x33172d) or the WeaponManager lists produced.
    std::function<RetailWeaponState &(RetailWeapon &)> weapon;
    RetailWorldNpcVehicles &vehicles; // K20: the Vehicle seat views
    // ---- OG-350: the owners of the Character vehicle transitions (retail_character_vehicle.h) on an NPC. Each
    // is resolved per call; an unbound accessor is the original callee without a native owner and throws.
    // K18: CControlManager lock / unlock (owners().controls), lrand48 (owners().random), s_type
    // (objectCategory) and AIManager::addAI(NPC*) 0x340455 (addNpcAi).
    std::function<RetailWorldCharacterCombat &()> combat;
    // K17 RetailWorldNpcHost as RetailNpcHost: AIManager::removeAI 0x3407e5 and NPC::attackTarget(LevelObject*)
    // 0x2fe339; as RetailCharacterHost: PlayerTest::GetPlayer 0x300dc9 + 4, EventManager::raise(EvNPC) and the
    // bracketed SoundManager::playEx 0x352b69.
    std::function<RetailNpcHost &()> npcHost;
    std::function<RetailCharacterHost &()> characterHost;
    // K20 RetailNpcSeatPart::copyVehiclePhysicInfo: PhysicAttributes::SetPhysicInfo 0x31eb15(+188 Vehicle +24 ->
    // +8, 0) on the NPC's PhysicAttributes.
    std::function<RetailNpcSeatPart &()> seatPart;
    // K07 RetailWorldPlayerScript::positionInVehicle: Character::positionInVehicle 0x2f4a79 on the Player (the
    // driver Character::openVehicleDoor 0x2f5040 positions when an NPC opens the Player's car).
    std::function<void(bool left)> playerPositionInVehicle;
    // Character::show 0x2f4659 needs no owner: it is RetailCharacter::show (OG-349).
};

class RetailWorldNpcCombatBindings final : public RetailNpcCombatBindingHost {
  public:
    explicit RetailWorldNpcCombatBindings(const RetailWorldNpcCombatBindingOwners &);

    RetailCombatWeapon &combatWeapon(RetailWeapon &) override;
    std::shared_ptr<RetailNpcVehicle> combatVehicleOf(RetailCombatObject) override;
    RetailCombatSeatVehicle &seatVehicle(RetailNpc &) override;
    void hijacked(RetailNpc &) override;                           // 0x2f64b9 (OG-350)
    void positionInVehicle(RetailNpc &, bool left) override;       // 0x2f4a79 (OG-326)
    void exitVehicle(RetailNpc &, bool left) override;             // 0x2f6001 (OG-350)
    void getInVehicle(RetailNpc &, bool left) override;            // 0x2f390d (OG-350)
    void closeVehicleDoorFromInside(RetailNpc &, bool) override;   // 0x2f1921 (OG-350)
    void throwOutDriver(RetailNpc &, bool left) override;          // 0x2f4cf9 (OG-350)
    // OG-350: the K20 RetailNpcSeatPart rows (world_session.cpp NpcSeatPart forwards here).
    void enterVehicle(RetailNpc &, bool left, bool getIn, bool waitForDoor); // Character::enterVehicle 0x2f50c9
    void getOutOfVehicle(RetailNpc &, bool left, bool markExit);             // Character::getOutOfVehicle 0x2f4ead

  private:
    class Transition;
    RetailWorldNpcCombatBindingOwners o;
};
