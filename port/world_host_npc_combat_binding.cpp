#include "world_host_npc_combat_binding.h"

#include "Box2D.h"
#include "retail_actor_graph.h"
#include "retail_actor_physics.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_character_vehicle.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_factions.h"
#include "retail_game_object_list.h"
#include "retail_level_object.h"
#include "retail_level_object_kinds.h"
#include "retail_libgcc.h"
#include "retail_lock.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_vehicle.h"
#include "retail_weapon_manager.h"
#include "world_host_npc.h"
#include "world_host_npc_vehicle.h"
#include "world_host_spawn.h"
#include "world_host_vehicle_driver.h"

#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
// IEvent id (retail_ai.h): EvNPCDeath 17 {target +8} (NPC::die 0x2ff044..0x2ff04e).
constexpr std::int32_t evNpcDeath = 17;

[[noreturn]] void refuse(const std::string &what) { throw RetailCombatError(what); }

RetailLevelObject &requireObject(RetailCombatObject object, const char *caller) {
    if (!object)
        refuse(std::string(caller) + ": the LevelObject is NULL (the original dereferences it).");
    return *object;
}

RetailCharacter &requireCharacter(RetailCombatObject object, const char *caller) {
    auto *character = dynamic_cast<RetailCharacter *>(&requireObject(object, caller));
    if (!character)
        refuse(std::string(caller) + " on a LevelObject that is not a Character (the original reads Character "
                                     "fields of it).");
    return *character;
}

RetailNpc &requireNpc(RetailCombatObject object, const char *caller) {
    auto *npc = dynamic_cast<RetailNpc *>(&requireObject(object, caller));
    if (!npc)
        refuse(std::string(caller) + " on a LevelObject that is not an NPC (the original reads NPC fields of it).");
    return *npc;
}

std::int32_t requireFaction(RetailAttackableTargetWorld &world, RetailCombatObject object, const char *caller) {
    const auto faction = world.faction(object);
    if (!faction)
        refuse(std::string(caller) + ": NPC +424 was never written (NPC::Load writes it; the NPC ctor leaves it "
                                     "uninitialised).");
    return *faction;
}

} // namespace

// ================================================================== ported callees
// NPC::isHostileTo 0x2fe0e9 of `npc` (a category-5 object) toward `other` (OG-181 retailNpcIsHostileTo).
bool retailWorldNpcIsHostileTo(RetailAttackableTargetWorld &world, RetailCombatObject npc, RetailCombatObject other) {
    const RetailNpcHostility self{world.flags356(npc), world.target260(npc), world.faction(npc)};
    RetailNpcHostilityTarget target{other, 0, std::nullopt};
    if (other) {
        target.category = world.category(other);
        if (target.category == 5)
            target.faction424 = world.faction(other);
    }
    return retailNpcIsHostileTo(self, target, world.player(), world.factions());
}

std::int32_t retailGetDistanceFromAttackableTarget(RetailAttackableTargetWorld &world, RetailCombatObject character,
                                                   std::int32_t range, RetailCombatObject target, bool flag) {
    if (target == character) // 0x315f54
        return -1;
    if (!target)
        refuse("GameObjectManager::getDistanceFromAttackableTarget 0x315f5c reads the objectType of a NULL "
               "LevelObject (original NULL dereference).");
    if (world.category(target) != 8 && !(world.flags4(target) & 4u)) // 0x315f64 / 0x315f6a
        return -1;
    if (world.isDead(target)) // 0x315f74 vt+0x54
        return -1;
    const RetailCombatObject npc = world.category(target) == 5 ? target : nullptr; // 0x315f84
    const bool player = character == world.player(); // Character::isPlayer 0x2f1999 (0x315f90)
    bool distance = false;
    if (player) {
        // 0x315f98..0x315fb0, 0x3160bc: a non-hostile NPC whose faction is not an enemy is skipped.
        if (flag && npc && !retailWorldNpcIsHostileTo(world, npc, character) &&
            !world.factions().isFactionEnemy(requireFaction(world, npc, "GameObjectManager 0x3160c2")))
            return -1;
        if (!world.isVisibleOnScreen(target)) // 0x315fb4
            return -1;
        distance = true;
    } else if (!npc) {
        // 0x316084..0x3160a2: a category-8 target is skipped for a Character of a friendly faction.
        distance = world.category(target) != 8 ||
                   !world.factions().isFactionFriendly(requireFaction(world, character, "GameObjectManager 0x316096"));
    } else {
        bool healthTest = false;
        if (retailWorldNpcIsHostileTo(world, npc, character)) { // 0x316056
            healthTest = requireFaction(world, character, "GameObjectManager 0x3160ac") == 2; // 0x3160a8
            distance = !healthTest;
        } else {
            const std::int32_t mine = requireFaction(world, character, "GameObjectManager 0x316064");
            const std::int32_t theirs = requireFaction(world, npc, "GameObjectManager 0x316066");
            if (theirs == 2) // 0x316068 / 0x3160b6
                distance = mine == 1;
            else if (theirs == 1) // 0x31606c / 0x316070
                healthTest = mine == 2;
        }
        if (healthTest) // 0x316074: vt+0x50 getHealth > 25
            distance = world.health(npc) > 25;
    }
    if (!distance)
        return -1;
    // 0x315fbc..0x316026: GetPosition (vt+0x30) of the target, then of the Character; float differences,
    // squares and sums, then (int)(float)sqrt((double)sum).
    const RetailCombatPoint to = world.position(target);
    const RetailCombatPoint from = world.position(character);
    const float dx = to[0] - from[0];
    const float dy = to[1] - from[1];
    const float dz = to[2] - from[2];
    const float xx = dx * dx;
    const float yy = dy * dy;
    const float xy = xx + yy;
    const float zz = dz * dz;
    const float sum = xy + zz;
    // 0x316022 __aeabi_d2f, 0x316026 __aeabi_f2iz: an infinite sum saturates, a NaN gives 0.
    const std::int32_t d = retailF2iz(static_cast<float>(std::sqrt(static_cast<double>(sum))));
    if (character == world.player() && d > range) // 0x31602e isPlayer, 0x316036
        return -1;
    return d;
}

RetailCombatObject retailGetAttackableTarget(RetailAttackableTargetWorld &world, RetailCombatObject character) {
    if (!character)
        refuse("GameObjectManager::getAttackableTarget 0x3160d9 of a NULL Character (the original reads its "
               "Weapon and objectType).");
    RetailCombatObject best = nullptr;
    std::int32_t bestDistance = 0;
    for (RetailCombatObject object = world.firstObject(); object; object = world.nextObject(object)) { // +12
        if (world.category(object) != 5) // 0x31611e
            continue;
        const std::uint32_t flags = world.flags4(object);
        if (!(flags & 1u) && !(flags & 0x80u)) // isEnabled 0x31683d, then +4 bit 7 (0x31612e)
            continue;
        const std::int32_t range = world.weaponRange(character); // 0x316138 getWeapon, 0x31613c getRange
        const bool flag = world.weaponType(character) != 9;       // 0x316146 getWeapon, getWeaponType ^ 9
        const std::int32_t d = retailGetDistanceFromAttackableTarget(world, character, range, object, flag);
        if (d < 0) // 0x316166 adds #1 / ble
            continue;
        if (best && d >= bestDistance) // 0x316172 bge
            continue;
        bestDistance = d;
        best = object;
    }
    if (world.category(character) != 5) // 0x31618c
        return best;
    if (requireFaction(world, character, "GameObjectManager::getAttackableTarget 0x3161a4") != 2)
        return best;
    const std::int32_t range = world.weaponRange(character); // 0x3161b2 / 0x3161b4
    const std::int32_t d = retailGetDistanceFromAttackableTarget(world, character, range, world.player(), true);
    if (d < 0) // 0x3161d4
        return best;
    if (best && bestDistance <= d) // 0x3161e0 ble
        return best;
    return world.player(); // 0x3161e4 GetPlayer() (+4; NULL stays NULL)
}

// ================================================================== RetailWorldNpcCombat
RetailWorldNpcCombat::RetailWorldNpcCombat(RetailWorldCharacterCombat &host, const RetailWorldNpcCombatOwners &owners)
    : RetailWorldCharacterCombatForward(host), o(owners) {
    if (!o.objects || !o.weaponManager || !o.weaponScene || !o.viewFrustum)
        throw std::invalid_argument("RetailWorldNpcCombat needs every owner accessor (RetailWorldNpcCombatOwners).");
}

RetailPlayerObject &RetailWorldNpcCombat::requirePlayer(const char *caller) {
    auto *player = characterCombat.owners().player();
    if (!player)
        refuse(std::string(caller) + " reads PlayerTest::GetPlayer() 0x300dc9 before GS3DStuff::load step 9 "
                                     "created the Player (the original dereferences NULL).");
    return *player;
}

RetailCombatObject RetailWorldNpcCombat::attackableTarget(RetailCombatObject npc) {
    return retailGetAttackableTarget(targets, npc); // GameObjectManager::getAttackableTarget 0x3160d9
}

// ---------------------------------------------------------------- the hands (attachWeaponToHand 0x2fd4bd)

RetailActorSceneNode *RetailWorldNpcCombat::liveNode(void *identity) {
    if (!identity)
        return nullptr;
    if (const auto scene = o.weaponScene(identity))
        return &scene->root(); // a K14 construction (the scene's ISceneNode is its root)
    // The raw ISceneNode itself (the NPC's l/r_h_weapon-node, a findNodeByUID result), or the root of a scene
    // an edge holds (a LevelObject +16 identity): RetailActorGraph's one identity lookup.
    return RetailActorGraph::identify(characterCombat.owners().graph().root(), identity, true).node;
}

void RetailWorldNpcCombat::handRemoveAll(void *hand) {
    if (!hand)
        refuse("ISceneNode::removeAll 0x273b4d (vt+0x74) of a NULL hand (original NULL dereference).");
    auto &graph = characterCombat.owners().graph();
    auto *node = liveNode(hand);
    if (!node)
        refuse("ISceneNode::removeAll 0x273b4d: the hand is no live scene node of the world's hierarchy.");
    // Every child's Parent / SceneManager cleared and grab dropped in list order, the manager notified.
    graph.removeAll(*node);
}

void RetailWorldNpcCombat::handAddChild(void *hand, void *model) {
    if (!hand)
        refuse("ISceneNode::addChild 0x273479 (vt+0x6c) of a NULL hand (original NULL dereference).");
    auto &graph = characterCombat.owners().graph();
    auto *to = liveNode(hand);
    if (!to)
        refuse("ISceneNode::addChild 0x273479: the hand is no live scene node of the world's hierarchy.");
    if (!model)
        return; // 0x273480: a NULL child changes nothing
    auto *child = liveNode(model);
    if (!child)
        refuse("ISceneNode::addChild 0x273479: the Weapon scene is no live scene of the world's owners.");
    if (child == to)
        return; // 0x273484: the node itself changes nothing
    // The grab addChild takes: a K14 construction (constructSecondary), or the edge that holds the
    // Weapon LevelObject's scene (LevelObject::Load's root addChild, or a previous hand).
    RetailActorGraphReference reference;
    if (auto scene = o.weaponScene(model))
        reference = RetailActorGraph::reference(std::move(scene));
    else if (child->edgeGrabbed())
        reference = RetailActorGraph::edgeReference(*child);
    else
        refuse("ISceneNode::addChild 0x273479 of the authored scene node '" + child->uid() +
               "': its scene's vectors own it, so moving it to another parent is unported (SCENE_GRAPH.md).");
    graph.addChild(*to, reference); // OG-244 nested scene edge under the hand
}

void RetailWorldNpcCombat::setNodeVisible(void *node, bool value) {
    // attachWeaponToHand 0x2fd4e4 / 0x2fd4ee: ISceneNode::setVisible (vt+0x50) on the hand and the Weapon
    // scene. A node the world's hierarchy or the K14 owner does not hold is the K18 row's (the blood
    // splash scene, grabbed from its pool before it reaches the root).
    if (auto *live = liveNode(node)) {
        live->setVisible(value);
        return;
    }
    characterCombat.setNodeVisible(node, value);
}

// ---------------------------------------------------------------- objects
std::int32_t RetailWorldNpcCombat::unarmedRange() {
    auto *weapons = o.weaponManager();
    if (!weapons)
        refuse("NPC::attackTarget 0x2ffab6: Application +0x50 WeaponManager is NULL before load step 9 (original "
               "NULL dereference).");
    auto *unarmed = weapons->getWeaponInList(0, RetailWeaponAmmo::anyContext); // 0x3314d5(0, -1)
    if (!unarmed)
        refuse("NPC::attackTarget 0x2ffaba: WeaponManager::getWeaponInList(0, -1) is NULL (original NULL "
               "dereference in Weapon::getRange 0x330365).");
    return unarmed->range(); // Weapon::getRange 0x330365 (+0x40)
}

// vt+0x50 getHealth: retailLevelObjectHealth (retail_lock.h; Character 0x2f1475 (+220; NPC and PlayerTest keep
// it), Vehicle 0x307b69 (+920), every other LevelObject vtable LevelObject::getHealth 0x2f74f1 `movs r0, #0`).
std::int32_t RetailWorldNpcCombat::objectHealth(RetailCombatObject object) {
    return retailLevelObjectHealth(requireObject(object, "LevelObject vt+0x50 getHealth"));
}

RetailCombatObject RetailWorldNpcCombat::objectVehicle(RetailCombatObject object) {
    // vt+0xbc: Character::getVehicle 0x2f1459 (+188) / PlayerTest::getVehicle 0x301231, the K20 Vehicle.
    return retailCharacterVehicleObject(requireCharacter(object, "Character vt+0xbc getVehicle"),
                                        characterCombat.owners().seats);
}

std::uint32_t RetailWorldNpcCombat::objectMovementFlags(RetailCombatObject object) {
    return retailCharacterMovementFlags(requireCharacter(object, "Character +236"));
}

RetailCombatObject RetailWorldNpcCombat::vehicleDriver(RetailCombatObject vehicle) {
    auto *target = dynamic_cast<RetailVehicle *>(&requireObject(vehicle, "Vehicle::getDriver (+696)"));
    if (!target)
        refuse("Vehicle::getDriver (+696) of a category-3 LevelObject that is not a Vehicle.");
    return const_cast<RetailLevelObject *>(target->driverObject());
}

void RetailWorldNpcCombat::raiseNpcDeath(RetailCombatObject npc) {
    // NPC::die 0x2ff044..0x2ff050: EvNPCDeath on the stack (vtable +0, id 17 +4, npc +8), raised.
    characterCombat.owners().events().raise(RetailAiEvent(evNpcDeath, 0, npc));
}

std::int32_t retailItemDropMetatype(std::int32_t metatype) {
    // Item::drop 0x2fc860..0x2fc8f4: the dropped metatype's pickup metatype; any other stays.
    switch (metatype) {
    case 0:
        return 1;
    case 8:
    case 41:
        return 9;
    case 42:
    case 155:
        return 156;
    case 123:
        return 124;
    case 128:
        return 129;
    case 130:
        return 131;
    default:
        return metatype;
    }
}

RetailItem &retailItemDrop(RetailGameObjectManagerLists &lists, std::int32_t metatype,
                           const std::array<float, 3> &position, std::int32_t amount) {
    const std::int32_t pickup = retailItemDropMetatype(metatype);
    // 0x2fc896: GameObjectManager::CreateGameObjectFromMetatype 0x315969 (static_cast<Item*>).
    auto *created = lists.createFromMetatype(pickup);
    auto *item = dynamic_cast<RetailItem *>(created);
    if (!item)
        refuse("Item::drop 0x2fc851 (metatype " + std::to_string(metatype) + "): metatype " + std::to_string(pickup) +
               " did not create an Item (the original static_cast<Item*> of another kind or NULL).");
    lists.addGameObjectOfType(item->levelCategory());  // 0x2fc8a2..0x2fc8aa: AddGameObjectOfType(s_type[+36])
    item->setPosition({position[0], position[1], position[2]}); // 0x2fc8b6: vt+0x40 Item::SetPosition 0x2fc299
    if (amount != 0)                                             // 0x2fc8b8
        item->storeAmount(static_cast<std::int16_t>(amount));   // 0x2fc8be: strh +104
    item->storeFlags4(item->flags() | 0x101u);                   // 0x2fc8c0..0x2fc8c8: +4 |= 0x101
    lists.add(*item, 1);                                         // 0x2fc8ce: GameObjectManager::Add 0x31502d(item, 1)
    item->unlock();                                              // 0x2fc8d4: Item::unlock 0x2fc125
    item->onSpawn();                                             // 0x2fc8de: vt+0x18 LevelObject::OnSpawn 0x317819
    return *item;
}

void RetailWorldNpcCombat::dropItem(std::int32_t metatype, const RetailCombatPoint &position, std::int32_t amount) {
    // Item::drop(int, vector3d, int) 0x2fc851 (NPC::die 0x2ff10c: the Weapon's metatype with 0; 0x2ff136: 16
    // with the cash amount).
    auto *lists = o.objects();
    if (!lists)
        refuse("Item::drop 0x2fc896: GameObjectManager::s_gom is NULL before load step 2 (original NULL "
               "dereference).");
    retailItemDrop(*lists, metatype, {position[0], position[1], position[2]}, amount);
}

// ---------------------------------------------------------------- the Player (NPC::_arrest 0x2fd6c1)
bool RetailWorldNpcCombat::playerUnknown417() {
    return requirePlayer("NPC::_arrest 0x2fd6ca (+417)").unknown417; // ldrb [GetPlayer(), #0x1a1]
}

void RetailWorldNpcCombat::setPlayerUnknown424(bool value) {
    requirePlayer("NPC::_arrest 0x2fd6d6 (+424)").unknown424 = value; // strb [GetPlayer(), #0x1a8]
}

void RetailWorldNpcCombat::playerClearTarget() {
    requirePlayer("PlayerTest::_SetTarget 0x301261").setPlayerTarget(nullptr, true); // 0x2fd6de (0, true)
}

// ---------------------------------------------------------------- the getAttackableTarget world
RetailCombatObject RetailWorldNpcCombat::Targets::firstObject() {
    auto *lists = host.o.objects();
    if (!lists)
        refuse("GameObjectManager::GetFirst 0x314ff5: GameObjectManager::s_gom is NULL before load step 2.");
    auto *entity = lists->first(0);
    if (!entity)
        return nullptr;
    auto *object = dynamic_cast<RetailLevelObject *>(entity);
    if (!object)
        refuse("GameObjectManager list 0 holds an entity that is not a LevelObject.");
    return object;
}

RetailCombatObject RetailWorldNpcCombat::Targets::nextObject(RetailCombatObject current) {
    auto *entity = requireObject(current, "LevelObject +12 next").next();
    if (!entity)
        return nullptr;
    auto *object = dynamic_cast<RetailLevelObject *>(entity);
    if (!object)
        refuse("GameObjectManager list 0 holds an entity that is not a LevelObject.");
    return object;
}

std::int32_t RetailWorldNpcCombat::Targets::category(RetailCombatObject object) {
    return host.characterCombat.objectCategory(object); // K18: LevelObject::s_type[+36]
}

std::uint32_t RetailWorldNpcCombat::Targets::flags4(RetailCombatObject object) {
    return host.characterCombat.objectFlags4(object); // K18: LevelObject +4
}

bool RetailWorldNpcCombat::Targets::isDead(RetailCombatObject object) {
    return host.characterCombat.objectIsDead(object); // K18: vt+0x54
}

std::int32_t RetailWorldNpcCombat::Targets::health(RetailCombatObject object) { return host.objectHealth(object); }

RetailCombatPoint RetailWorldNpcCombat::Targets::position(RetailCombatObject object) {
    return host.characterCombat.objectPosition(object); // K18: vt+0x30
}

std::optional<std::int32_t> RetailWorldNpcCombat::Targets::faction(RetailCombatObject object) {
    return requireNpc(object, "NPC +424").faction424();
}

std::uint32_t RetailWorldNpcCombat::Targets::flags356(RetailCombatObject object) {
    return requireNpc(object, "NPC +356").flags356Value();
}

RetailCombatObject RetailWorldNpcCombat::Targets::target260(RetailCombatObject object) {
    const auto entity = requireNpc(object, "Character +260").target().entity();
    if (!entity)
        return nullptr;
    auto *target = dynamic_cast<RetailLevelObject *>(entity.get());
    if (!target)
        refuse("Character +260 holds a target that is not a LevelObject.");
    return target;
}

namespace {
RetailWeapon &characterWeapon(RetailCombatObject object, const char *caller) {
    auto *weapon = requireCharacter(object, caller).getWeapon(); // vt+0xd8
    if (!weapon)
        refuse(std::string(caller) + ": the Character's Weapon is NULL (original NULL dereference).");
    return *weapon;
}
} // namespace

std::int32_t RetailWorldNpcCombat::Targets::weaponRange(RetailCombatObject object) {
    return characterWeapon(object, "GameObjectManager::getAttackableTarget getWeapon()->getRange 0x330365").range();
}

std::int32_t RetailWorldNpcCombat::Targets::weaponType(RetailCombatObject object) {
    return characterWeapon(object, "GameObjectManager::getAttackableTarget getWeapon()->getWeaponType 0x330355")
        .weaponType();
}

RetailCombatObject RetailWorldNpcCombat::Targets::player() { return host.characterCombat.playerObject(); }

const RetailFactions &RetailWorldNpcCombat::Targets::factions() { return host.characterCombat.factions(); }

bool RetailWorldNpcCombat::Targets::isVisibleOnScreen(RetailCombatObject object) {
    // OG-350: LevelObject::isVisibleOnScreen 0x31696d is retailLevelObjectIsVisibleOnScreen. OG-363: vt+0x5c
    // getSkinMesh is retailWorldSkinMesh below; a non-NULL node reads CameraManager::getCamera 0x331dd5
    // ->getViewFrustum (vt+0x150), the K19 owner's viewFrustum (RetailWorldSession::viewFrustum), before the
    // node's getTransformedBoundingBox, as the original (0x31697e..0x316998).
    auto &target = requireObject(object, "LevelObject::isVisibleOnScreen 0x31696d");
    std::optional<RetailVisibilityFrustum> frustum;
    return retailLevelObjectIsVisibleOnScreen(retailWorldSkinMesh(target), [&]() -> const RetailVisibilityFrustum & {
        return frustum.emplace(host.o.viewFrustum());
    });
}

RetailActorSceneNode *retailWorldSkinMesh(RetailLevelObject &object) {
    // LevelObject vt+0x5c getSkinMesh. The retail vtables hold three bodies (llvm-objdump of the _ZTV slots):
    //   LevelObject::getSkinMesh 0x2f74f9  `movs r0, #0`                  (every other LevelObject kind)
    //   Character::getSkinMesh   0x2f1485  `ldr r0, [r0, #0xac]` (+172)   (NPC _ZTV3NPC; PlayerTest's Character
    //                                                                       vtable 0x4aaf64 +0x5c)
    //   Vehicle::getSkinMesh     0x307b19  `ldr r0, [r0, #0x144]` (+324)
    if (auto *npc = dynamic_cast<RetailNpc *>(&object))
        return npc->skinMeshNode(); // NPC::grabSceneNode / dropSceneNode's +172
    if (auto *player = dynamic_cast<RetailPlayerObject *>(&object))
        return player->skinMeshNode(); // switchContext's AnimationInfo copy (+164..+176)
    if (dynamic_cast<RetailCharacter *>(&object))
        refuse("Character::getSkinMesh 0x2f1485 (LevelObject vt+0x5c): a Character that is neither an NPC nor the "
               "Player has no native +172 owner.");
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object))
        return vehicle->pooledScene().skin; // Vehicle::Load / setupSceneNode's +324 (dropSceneNode clears it)
    return nullptr; // LevelObject::getSkinMesh 0x2f74f9
}

// ================================================================== RetailWorldNpcCombatBindings
RetailWorldNpcCombatBindings::RetailWorldNpcCombatBindings(const RetailWorldNpcCombatBindingOwners &owners)
    : o(owners) {
    if (!o.weapon)
        throw std::invalid_argument("RetailWorldNpcCombatBindings needs the K17 Weapon owner accessor.");
}

RetailCombatWeapon &RetailWorldNpcCombatBindings::combatWeapon(RetailWeapon &weapon) {
    auto *object = dynamic_cast<RetailWeaponObject *>(o.weapon(weapon).self().levelObject());
    if (!object)
        refuse("The Weapon behind an NPC's RetailWeapon is not a native Weapon object (RetailWeaponObject).");
    return object->combat();
}

std::shared_ptr<RetailNpcVehicle> RetailWorldNpcCombatBindings::combatVehicleOf(RetailCombatObject object) {
    return o.vehicles.vehicleOf(object); // K20 (NULL stays NULL; a non-Vehicle identity rejects)
}

RetailCombatSeatVehicle &RetailWorldNpcCombatBindings::seatVehicle(RetailNpc &npc) {
    // Character +188 read directly (the Character::getVehicle 0x2f1459 body; NPC keeps that slot).
    const auto seat = npc.RetailCharacter::getVehicle();
    if (!seat)
        refuse("Character::switchMoveAnimation's seat completion dereferences Character +188, which is NULL.");
    return o.vehicles.combatSeat(*seat);
}


// Character::positionInVehicle 0x2f4a79 on an NPC (OG-326; checked against the original under unicorn,
// tests/world_host_npc_combat_binding_seat.inc): the K07 Player body with the 0x2f4b8a tail. Character +188 is the
// K20 seat; its Vehicle sceneNode (+0x10) vt+0x38 absolute transformation (always read); the right side only: the
// NPC sceneNode (+0x10) vt+0xac setRotation(retailCharacterSeatRotation) before Vehicle::isLowVehicle 0x308ef1; the
// door dummy +0x13c (left) / +0x140 (right) vt+0xb8, GetRight vt+0x38, GetFront vt+0x3c;
// retailCharacterSeatPosition; Character::isPlayer 0x2f1998 is false for an NPC, so b2Body::SetXForm 0x3f0cd9 of the
// Character +0xb4 body with (x / 100, y / 100) (`__aeabi_fdiv` 0x42c80000) and angle 0 (literal 0x2f4cd4). Each
// NULL the original dereferences throws.
void RetailWorldNpcCombatBindings::positionInVehicle(RetailNpc &npc, bool left) {
    constexpr const char *where = "Character::positionInVehicle 0x2f4a79";
    const auto seat = npc.RetailCharacter::getVehicle(); // 0x2f4a84: Character +188
    if (!seat)
        refuse(std::string(where) + ": Character +188 is NULL (the original dereferences it).");
    auto *doors = dynamic_cast<RetailNpcVehicle *>(seat.get());
    if (!doors)
        refuse(std::string(where) + ": Character +188 is not a K20 Vehicle seat (no door dummies +0x13c / +0x140).");
    const auto transform = seat->absoluteTransformation(); // 0x2f4a8c..0x2f4aa8 (CMatrix4 copy)
    if (!left) {                                           // 0x2f4c70..0x2f4cb4
        auto *scene = npc.sceneNode();
        if (!scene)
            refuse(std::string(where) + ": the NPC sceneNode (+0x10) is NULL at vt+0xac setRotation.");
        scene->root().setRotation(retailCharacterSeatRotation(transform));
    }
    const bool low = seat->isLowVehicle(); // 0x2f4ab6
    const auto door = doors->doorAbsolutePosition(left ? doors->leftDoor() : doors->rightDoor()); // vt+0xb8
    const auto right = seat->getRight(); // vt+0x38
    const auto front = seat->getFront(); // vt+0x3c
    const auto position = retailCharacterSeatPosition(left, low, door, right, front);
    if (npc.isPlayer()) // 0x2f4b80 (an NPC is never PlayerTest::GetPlayer() + 4)
        refuse(std::string(where) + ": the K19 NPC binding reached the Player (the K07 part owns its body).");
    auto *physics = npc.characterPhysics();
    b2Body *body = physics ? physics->actor().body() : nullptr; // 0x2f4b90: Character +0xb4
    if (!body)
        refuse(std::string(where) + ": the NPC body (+0xb4) is NULL at b2Body::SetXForm 0x3f0cd9.");
    // 0x2f4b8c..0x2f4baa: y / 100 first, then x / 100 (two independent divisions); angle 0.
    body->SetXForm(b2Vec2(position[0] / 100.0f, position[1] / 100.0f), 0.0f);
}

// ================================================================== OG-350: the Character vehicle transitions
// The ported retail_character_vehicle.h bodies over this NPC. Every row resolves its genuine owner per call:
//   the NPC words      movementState().movementFlags (+236), exitPendingWord (+256), exitMarkWord (+289),
//                      driverBehaviorValue (+240), npcCategory428 (+428), target() (+260)
//   NPC self calls     removeCollisions 0x2f2b69, resetCollisions 0x2f3091, getSpecificAnimation 0x2f1a31,
//                      vt+0xa0 setAnimation, vt+0x48 setRotation, vt+0xb8 setVehicle, vt+0xdc setTarget (NPC
//                      0x3009d1), the scene node (+16) absolute transformation / rotation, the +0xb4 body
//   Character +188     the K20 seat view (npc.RetailCharacter::getVehicle, the Character::getVehicle 0x2f1459
//                      body) and its RetailVehicle (RetailWorldNpcVehicles::vehicle): door words / openDoor /
//                      openDoorFromInside / closeDoor / immobilize / mobilize / immobilized / flags344 / +696 driver
//                      / Vehicle::setDriver 0x308e49 (retailVehicleSetDriver) / isLowVehicle / the Load scales
//                      +308 / +312 / LevelObject::showHighlight(-1) / vt+0x70 Stop / the pooled door dummies
//   K18                CControlManager lock / unlock, lrand48, s_type, AIManager::addAI(NPC*)
//   K17                AIManager::removeAI, NPC::attackTarget, GetPlayer, EvNPC, the bracketed playEx
//   K20 part           PhysicAttributes::SetPhysicInfo (RetailNpcSeatPart::copyVehiclePhysicInfo)
//   K07                Character::positionInVehicle on the Player; on an NPC it is this binding's OG-326 body
//   show               Character::show 0x2f4659: RetailCharacter::show (OG-349)
class RetailWorldNpcCombatBindings::Transition final : public RetailCharacterVehicleTransition {
  public:
    Transition(RetailWorldNpcCombatBindings &b, RetailNpc &n) : bindings(b), npc(n) {}

    // ---- the NPC
    Object self() override { return &npc; }
    std::uint32_t &flags240() override { return npc.movementState().movementFlags; }
    void setExitPending(bool value) override { npc.setExitPending(value); }
    bool exitMark() override { return npc.exitMarkWord(); }
    void setExitMark() override { npc.exitMarkWord() = true; }
    void removeCollisions() override { npc.removeCollisions(); }
    void resetCollisions() override { npc.resetCollisions(); }
    void copyVehiclePhysicInfo() override {
        constexpr const char *where = "PhysicAttributes::SetPhysicInfo 0x31eb15";
        auto &seat = requireSeat(where);
        auto *physics = npc.characterPhysics();
        if (!physics)
            refuse(std::string(where) + ": the NPC PhysicAttributes (+24) is NULL (original NULL dereference).");
        owner(bindings.o.seatPart, "K20 RetailNpcSeatPart (SetPhysicInfo)").copyVehiclePhysicInfo(npc, seat, *physics);
    }
    RetailSceneMatrix sceneAbsolute() override {
        return requireScene("sceneNode (+16) vt+0x38 getAbsoluteTransformation").root().absolute();
    }
    void sceneSetRotation(const Quaternion &q) override {
        requireScene("Character::positionAtDoor 0x2f38aa sceneNode (+16) vt+0xac setRotation").root().setRotation(q);
    }
    Quaternion getRotation() override {
        return requireScene("LevelObject::GetRotation (vt+0x34) sceneNode (+16) getRotation").root().rotation();
    }
    void setRotation(const Quaternion &q) override { npc.setRotation(q); } // LevelObject::SetRotation (NULL-safe)
    void setBodyXForm(float x, float y, float angle) override {
        auto *physics = npc.characterPhysics();
        b2Body *body = physics ? physics->actor().body() : nullptr; // Character +0xb4
        if (!body)
            refuse("Character::positionAtDoor 0x2f38d4: the NPC body (+0xb4) is NULL at b2Body::SetXForm 0x3f0cd9.");
        body->SetXForm(b2Vec2(x, y), angle);
    }
    void setTargetToVehicle() override {
        auto &vehicle = requireVehicle("Character::hijacked 0x2f6560 vt+0xdc SetTarget(+188)");
        npc.setTarget(vehicle.shared_from_this());
    }
    void clearVehicle() override { npc.setVehicle(nullptr); }
    std::int32_t specificAnimation(std::int32_t id) override { return npc.getSpecificAnimation(id); }
    std::int32_t driverBehavior() override {
        const auto value = npc.driverBehaviorValue();
        if (!value)
            refuse("Character::hijacked 0x2f659a reads Character +240, which was never written (the Character "
                   "ctor leaves it uninitialised).");
        return *value;
    }
    std::int32_t category(Object object) override {
        return combat().objectCategory(&requireObject(object, "Character::exitVehicle LevelObject::s_type[+36]"));
    }
    std::int32_t category428() override { return npc.npcCategory428(); }
    Object target260() override {
        const auto entity = npc.target().entity();
        if (!entity)
            return nullptr;
        auto *target = dynamic_cast<RetailLevelObject *>(entity.get());
        if (!target)
            refuse("Character +260 holds a target that is not a LevelObject.");
        return target;
    }
    Object vehicleDriverOf(Object object) override {
        auto *vehicle = dynamic_cast<RetailVehicle *>(&requireObject(object, "Character::exitVehicle Vehicle +696"));
        if (!vehicle)
            refuse("Character::exitVehicle 0x2f6184 reads Vehicle +696 of a category-3 target that is not a Vehicle.");
        return retailVehicleSeatedDriver(*vehicle); // OG-710
    }
    void removeAi() override { owner(bindings.o.npcHost, "K17 RetailNpcHost (AIManager::removeAI)").removeAI(npc); }
    void addAi(std::int32_t state) override { combat().addNpcAi(&npc, state); } // AIManager::addAI(NPC*) 0x340455
    void attackTarget(Object object) override {
        std::shared_ptr<RetailTargetEntity> target;
        if (object)
            target = object->shared_from_this();
        owner(bindings.o.npcHost, "K17 RetailNpcHost (NPC::attackTarget)").attackTarget(npc, target);
    }
    void raiseNpcEvent(std::int32_t state) override { characterHost().raiseNpcEvent(state, npc); }

    // ---- Characters
    bool setAnimation(Object who, std::int32_t id, float speed, bool loop, bool root, bool dir) override {
        return requireCharacter(who, "Character vt+0xa0 setAnimation").setAnimation(id, speed, loop, root, dir);
    }
    bool isPlayer(Object who) override { return player() == who; } // Character::isPlayer 0x2f1999 (NULL compares)
    Object player() override { return characterHost().player(); }  // GetPlayer() + 4 (NULL stays NULL)
    void show(Object who) override {
        requireCharacter(who, "Character::show 0x2f4659").show(); // OG-349 RetailCharacter::show
    }
    void positionInVehicle(Object who, bool left) override {
        auto &character = requireCharacter(who, "Character::positionInVehicle 0x2f4a79");
        if (auto *other = dynamic_cast<RetailNpc *>(&character))
            return bindings.positionInVehicle(*other, left); // the OG-326 NPC body
        if (!isPlayer(who))
            refuse("Character::positionInVehicle 0x2f4a79 of a Character that is neither an NPC nor the Player.");
        if (!bindings.o.playerPositionInVehicle)
            refuse("Character::positionInVehicle 0x2f4a79 on the Player: the K07 RetailWorldPlayerScript owner "
                   "(RetailWorldNpcCombatBindingOwners::playerPositionInVehicle) is unbound.");
        bindings.o.playerPositionInVehicle(left);
    }
    void stopDriving(Object who, std::int32_t state, bool left) override {
        auto *player = dynamic_cast<RetailPlayerObject *>(&requireCharacter(who, "PlayerTest::stopDriving 0x304701"));
        if (!player)
            refuse("PlayerTest::stopDriving 0x304701 of a driver that is not the native PlayerTest.");
        player->stopDriving(state, left);
    }

    // ---- the world
    void lockControls() override { combat().owners().controls().lock(); }     // 0x32d1bd
    void unlockControls() override { combat().owners().controls().unlock(); } // 0x32d445
    std::int32_t lrand48() override { return combat().owners().random.lrand48(); }
    void playSound(std::int32_t id) override { characterHost().playSound(id); } // +0x8c bracketed playEx

    // ---- Character +188
    bool hasVehicle() override { return npc.RetailCharacter::getVehicle() != nullptr; }
    Object vehicleObject() override { return &requireVehicle("Character +188"); }
    bool isDoorClosed(bool left) override { return requireVehicle("Vehicle::isDoorClosed 0x307e79").isDoorClosed(left); }
    bool isDoorOpened(bool left) override { return requireVehicle("Vehicle::isDoorOpened 0x307e59").isDoorOpened(left); }
    void openDoor(bool left) override { requireVehicle("Vehicle::openDoor 0x313a7d").openDoor(left); }
    void openDoorFromInside(bool left) override {
        requireVehicle("Vehicle::openDoorFromInside 0x3139f9").openDoorFromInside(left);
    }
    void closeDoor(bool left) override { requireVehicle("Vehicle::closeDoor 0x30a58d").closeDoor(left); }
    void immobilize() override { requireVehicle("Vehicle::immobilize 0x30a231").immobilize(); }
    void mobilize() override { requireVehicle("Vehicle::mobilize 0x30a3e5").mobilize(); }
    bool immobilized() override { return seatView("Vehicle +1006").immobilized(); }
    std::uint32_t &flags344() override { return seatView("Vehicle +344").flags344(); }
    // OG-710: `self` as the raw word (0x2f4f4a, 0x2f6030 compare it), any other driver only while he sits in the car
    // (getInVehicle 0x2f3954, throwOutDriver 0x2f4d16 and openVehicleDoor 0x2f5038 use him as the man in the seat).
    Object driver() override {
        const auto word = seatView("Vehicle +696").driver();
        return word == self() ? word : retailVehicleSeatedDriver(requireVehicle("Vehicle +696"));
    }
    void setDriver(Object who) override {
        RetailCharacter *character = who ? &requireCharacter(who, "Vehicle::setDriver 0x308e49") : nullptr;
        retailVehicleSetDriver(requireVehicle("Vehicle::setDriver 0x308e49"), character);
    }
    bool isLowVehicle() override { return requireVehicle("Vehicle::isLowVehicle 0x308ef1").isLowVehicle(); }
    float entryAnimationScale() override { return requireVehicle("Vehicle +308").tuning().entryAnimationScale; }
    float doorAnimationScale() override { return requireVehicle("Vehicle +312").tuning().doorAnimationScale; }
    void hideHighlight() override { requireVehicle("LevelObject::showHighlight 0x316d09").showHighlight(-1); }
    void stop() override { requireVehicle("Vehicle vt+0x70 Stop 0x309ead").stop(); }
    RetailSceneMatrix doorAbsolute(bool left) override {
        auto &vehicle = requireVehicle("Character::positionAtDoor 0x2f3850 door dummy vt+0x38");
        // The same pooled +316 / +320 dummies RetailWorldNpcVehicle::leftDoor / rightDoor (K20) return; the whole
        // absolute matrix is needed here (RetailCharacterVehicle's door rows give the translation only).
        const RetailActorSceneNode *door = left ? vehicle.pooledScene().leftDoor : vehicle.pooledScene().rightDoor;
        if (!door)
            refuse("Character::positionAtDoor 0x2f3850: the Vehicle door dummy (+316 / +320) is NULL (original "
                   "NULL call of vt+0x38).");
        return door->absolute();
    }

  private:
    template <class F> static auto &owner(const F &accessor, const char *what) {
        if (!accessor)
            refuse(std::string(what) + ": the owner accessor is unbound.");
        return accessor();
    }
    RetailWorldCharacterCombat &combat() { return owner(bindings.o.combat, "K18 RetailWorldCharacterCombat"); }
    RetailCharacterHost &characterHost() { return owner(bindings.o.characterHost, "K17 RetailCharacterHost"); }
    RetailCharacterVehicle &requireSeat(const char *where) {
        const auto seat = npc.RetailCharacter::getVehicle(); // Character +188 (direct read)
        if (!seat)
            refuse(std::string(where) + ": Character +188 is NULL (the original dereferences it).");
        return *seat;
    }
    RetailVehicle &requireVehicle(const char *where) { return bindings.o.vehicles.vehicle(requireSeat(where)); }
    RetailCombatSeatVehicle &seatView(const char *where) { return bindings.o.vehicles.combatSeat(requireSeat(where)); }
    RetailActorScene &requireScene(const char *where) {
        auto *scene = npc.sceneNode();
        if (!scene)
            refuse(std::string(where) + ": the NPC sceneNode (+16) is NULL (original NULL dereference).");
        return *scene;
    }

    RetailWorldNpcCombatBindings &bindings;
    RetailNpc &npc;
};

void RetailWorldNpcCombatBindings::hijacked(RetailNpc &npc) {
    Transition t(*this, npc);
    retailCharacterHijacked(t); // 0x2f64b9
}

void RetailWorldNpcCombatBindings::exitVehicle(RetailNpc &npc, bool left) {
    Transition t(*this, npc);
    retailCharacterExitVehicle(t, left); // 0x2f6001
}

void RetailWorldNpcCombatBindings::getInVehicle(RetailNpc &npc, bool left) {
    Transition t(*this, npc);
    retailCharacterGetInVehicle(t, left); // 0x2f390d
}

void RetailWorldNpcCombatBindings::closeVehicleDoorFromInside(RetailNpc &npc, bool left) {
    Transition t(*this, npc);
    retailCharacterCloseVehicleDoorFromInside(t, left); // 0x2f1921
}

void RetailWorldNpcCombatBindings::throwOutDriver(RetailNpc &npc, bool left) {
    Transition t(*this, npc);
    retailCharacterThrowOutDriver(t, left); // 0x2f4cf9
}

void RetailWorldNpcCombatBindings::enterVehicle(RetailNpc &npc, bool left, bool getIn, bool waitForDoor) {
    Transition t(*this, npc);
    retailCharacterEnterVehicle(t, left, getIn, waitForDoor); // 0x2f50c9
}

void RetailWorldNpcCombatBindings::getOutOfVehicle(RetailNpc &npc, bool left, bool markExit) {
    Transition t(*this, npc);
    retailCharacterGetOutOfVehicle(t, left, markExit); // 0x2f4ead
}
