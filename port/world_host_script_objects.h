#pragma once

// OG-220 (HOST_INVENTORY.md cluster K33, wave D): the K33 part of the RetailScriptHost facade, the Script VM
// (retail_script_vm.h) callees on level objects, the GameObjectManager, Items, Shops, Paths and the Lock.
// K33 is the facade owner of RetailScriptHost; the facade links only once the K34..K38 parts exist, so this
// file holds the K33 part as a plain class whose methods are the 31 K33 RetailScriptHost overrides (same
// names and signatures), each the original call over its native owner. The production RetailScriptHost is
// still the hook-based RetailMissionScriptHost (retail_mission.cpp, bound through the RetailMissionHooks /
// RetailTravelHooks std::functions of vulkan.cpp): it is the consolidation target this part replaces.
//
// RetailScriptObject is the original LevelObject*: the address of the RetailLevelObject base of a native
// level object (RetailWorldScriptGame::handle). Zero is NULL; every method that dereferences it throws on
// NULL (the original NULL dereference). A virtual LevelObject call is dispatched on the native dynamic type
// exactly as the original vtable slot resolves for that class (vtables LevelObject 0x4abc58, Transformation
// 0x4ab150, Checkpoint 0x4aa178, Shop 0x4ab090, Item 0x4aac78, Path 0x4aae88, SceneCamera +28 0x4acd34,
// Character 0x4aa030, NPC 0x4aad80, PlayerTest +4 0x4aaf64, Vehicle 0x4ab1f8, Weapon 0x4acba0, Rocket
// 0x4acaf8). Each method and its native owner:
//
//   gameObjects            GameObjectManager::GetFirst(s_gom, 0) 0x314ff5, then LevelObject +0xc next:
//                          RetailGameObjectManagerLists::first(0) / next() of GS3DStuff::s_gom
//   isEnabled              LevelObject::isEnabled 0x31683d (+4 & 1): RetailLevelObject::enabled
//   enable / disable       vt+0x74 / vt+0x78: the native overrides (Character 0x2f19d9 / 0x2f19b9, NPC
//                          0x2fda85 / 0x2fec29, Checkpoint::enable 0x2f7569, LevelObject 0x316f55 / 0x316e81).
//                          Vehicle::disable 0x310fa9 (OG-308) / Vehicle::enable 0x30bb65 (OG-329) are the
//                          RetailVehicle overrides (OG-336): disable over the RetailVehicleDisableHost bound at
//                          creation (RetailWorldSessionVehicleDisable below in the session).
//   isDead                 vt+0x54: RetailLevelObject::isDead (LevelObject 0x2f74f5, Character 0x2f1f1d,
//                          Vehicle 0x307b71)
//   showHighlight          LevelObject::showHighlight 0x316d09: RetailLevelObject::showHighlight, both paths
//                          (OG-282: icon >= 0 reads the K03 host's LevelObject::s_highlights tables)
//   isPhotographed         vt+0x68: NPC 0x2fd46d (+356 bit 17, RetailNpc::flags356Value), Vehicle 0x307b45
//                          (+344 bit 15, RetailVehicle::vehicleFlags), else LevelObject 0x2f1441 (false)
//   metatype               LevelObject::GetMetatype 0x316a51: RetailLevelObject::metatype
//   stop                   vt+0x70: PlayerTest::Stop 0x301a3d (RetailPlayerObject::stop), NPC::Stop 0x2fd821
//                          (RetailNpc::stop), Character::Stop 0x2f1d3d (characterStop), Vehicle::Stop 0x309ead
//                          (RetailVehicle::stop), else LevelObject::Stop 0x316839 (an empty body)
//   position / front       vt+0x30 / vt+0x3c: RetailLevelObject::getPosition / getFront (their native
//                          overrides: Transformation 0x30783d / 0x30794d, NPC::GetPosition 0x2fd70d)
//   rotation               vt+0x34: Transformation::GetRotation 0x307805 (RetailTransformation::getRotation),
//                          else LevelObject::GetRotation 0x316899 (sceneNode vt+0xa8: the scene root rotation)
//   setPosition / setRotation  vt+0x40 / vt+0x48: RetailLevelObject::setPosition / setRotation (overrides)
//   materialId / triangleId  vt+0x28 / vt+0x2c: Transformation 0x3077e1 / 0x3077e9 (+0x50 / +0x52); else
//                          LevelObject 0x316831 / 0x317825: PhysicAttributes (+24) +8 PhysicInfo[0] +0x00 / +0x08,
//                          the selected triangle (buffer, index offset) of the Character's
//                          RetailCharacterPhysics or the Vehicle's RetailWorldVehiclePhysicAttributes
//   objectFlags            LevelObject +4: RetailLevelObject::flags
//   setObjectFlags         LevelObject +4 store: RetailLevelObject::storeFlags
//   setAnimation           vt+0x8c: Character::setAnimation(const char*) 0x2f14f9 (setAnimationByName), else
//                          LevelObject::setAnimation 0x2f7505 (`return 0`)
//   setNextAnimation       vt+0x94: Character 0x2f1f45: unless +0xec & 0x800, s_timelineController vt+0x18
//                          getClipIndex(name) then vt+0x98; else LevelObject 0x2f7509 (empty)
//   setNextAnimationIndex  vt+0x98: Character 0x2f1f35: unless +0xec & 0x800, +0xf4 = id; else 0x2f750d (empty)
//   setAnimationSpeedMultiplier  vt+0x88: Character 0x2f14f1 (+0x98 = speed: the animation clock's
//                          speedMultiplier); else LevelObject 0x2f7501 (empty)
//   pathSize               Path::getSize 0x300b11 (+0x70): RetailPath::getSize
//   shopLock / shopTrigger / shopTriggered  Shop::lock 0x306341 / trigger 0x305e29 / triggered 0x305ccd
//                          (+0x68): RetailShopObject::lock / trigger / triggered
//   shopUnlock             Shop::unlock 0x3060dd: |GetPosition - camera position|^2 > 1e8 stores +4 |= 1 and
//                          moves the Shop to list 1 (s_gom Remove, Add(1)), else vt+0x74 enable; then
//                          MiniMap::registerForMapTracking(this, false) 0x329679 when there is a MiniMap
//   lockTarget             Lock::getInstance 0x2fd1cd ->target (+4): the session's RetailLockInstance
//   placeItem              Item::place 0x2fc5d1: a type outside 0..9 returns; else CreateGameObjectFromMetatype,
//                          AddGameObjectOfType(s_type), vt+0x40 SetPosition, +4 |= 1, Add(1), Item::unlock and
//                          s_placedItems.push_back
//   removeAllPlacedItems   Item::removeAllPlacedItems 0x2fc425 over Item::s_placedItems
//                          (RetailLevelObjectKindsGlobals::placedItems; only Item::place fills it). An entry
//                          whose Item was destroyed after placement (Item::lock 0x2fc67d with flags 0x100 from
//                          Item::pickup 0x2fcff9, or a list clear) dangles in the original, whose RemoveAndDestroy
//                          0x315f05 then reads the freed +0x24 / +0x20 and deletes it again: the native loop
//                          RemoveAndDestroys the live entries before it in order, then throws at it (the
//                          original's use-after-free fault), leaving the array unreset as the original never
//                          reaches the reset (OG-258)
//   lrand48                libc lrand48: the application's RetailRandom48 stream

#include "retail_script_vm.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class RetailActorAnimationGlobals;
class RetailGameObjectManagerLists;
class RetailItem;
class RetailLevelObject;
class RetailLock;
class RetailMiniMap;
class RetailPlacedItems;
class RetailSpawnSeatVehicles;
class RetailVehicleDisableHost;
class RetailWorldAi;
class RetailWorldSession;
struct RetailLevelObjectKindsGlobals;

// The world owners of the K33 callees, read at every call (the originals are globals).
class RetailScriptObjectsOwners {
  public:
    virtual ~RetailScriptObjectsOwners() = default;
    // GS3DStuff::s_gom (GameObjectManager::Setup, world-load step 2): its three lists; NULL before.
    virtual RetailGameObjectManagerLists *gameObjectLists() = 0;
    // Character::s_timelineController (Character::setNextAnimation(const char*)'s getClipIndex).
    virtual RetailActorAnimationGlobals &animation() = 0;
    // CameraManager::getInstance 0x332539 ->getCamera 0x331dd5 vt+0xb0 getPosition (Shop::unlock).
    virtual std::array<float, 3> cameraPosition() = 0;
    // Application::GetInstance 0x2d528d +0x4c (CHudManager) +0x88: the MiniMap, or NULL.
    virtual RetailMiniMap *minimap() = 0;
    // Lock::getInstance 0x2fd1cd (s_lock, created on first use).
    virtual RetailLock &lock() = 0;
    // libc lrand48: the application's one stream.
    virtual std::int32_t lrand48() = 0;
    // The Item class statics (Item::s_placedItems).
    virtual RetailLevelObjectKindsGlobals &kindGlobals() = 0;
};

// OG-308 / OG-336: the production RetailVehicleDisableHost (the callees of Vehicle::disable 0x310fa9 /
// Vehicle::cleanTargets 0x30a491 outside the Vehicle) over the world session, its K21 RetailWorldAi and K20
// seats. The session owns one and binds it into every Vehicle its canonical creators make
// (RetailCanonicalCreatorOwners::vehicleDisable), so every vt+0x78 caller reaches Vehicle::disable.
std::unique_ptr<RetailVehicleDisableHost> makeRetailWorldSessionVehicleDisable(RetailWorldSession &session,
                                                                               RetailWorldAi &ai,
                                                                               RetailSpawnSeatVehicles &seats);

// The production owners over the world session (K01): s_gom is the loader's manager, the timeline the
// session's RetailActorAnimationGlobals, the camera position and MiniMap the K27 RetailWorldKindsHost's
// (the same CameraManager / CHudManager reads), the Lock the session's RetailLockInstance, lrand48 the
// application's RetailRandom48 (RetailWorldSession::random) and Item::s_placedItems the session's
// RetailLevelObjectKindsGlobals (RetailWorldSession::kindGlobals).
class RetailWorldSessionScriptObjectsOwners final : public RetailScriptObjectsOwners {
  public:
    explicit RetailWorldSessionScriptObjectsOwners(RetailWorldSession &session) : s(session) {}
    RetailGameObjectManagerLists *gameObjectLists() override;
    RetailActorAnimationGlobals &animation() override;
    std::array<float, 3> cameraPosition() override;
    RetailMiniMap *minimap() override;
    RetailLock &lock() override;
    std::int32_t lrand48() override;
    RetailLevelObjectKindsGlobals &kindGlobals() override;

  private:
    RetailWorldSession &s;
};

class RetailWorldScriptObjects {
  public:
    explicit RetailWorldScriptObjects(RetailScriptObjectsOwners &owners) : o(owners) {}
    RetailWorldScriptObjects(const RetailWorldScriptObjects &) = delete;
    RetailWorldScriptObjects &operator=(const RetailWorldScriptObjects &) = delete;

    // ---- object lookup
    std::vector<RetailScriptObject> gameObjects();
    // ---- LevelObject
    bool isEnabled(RetailScriptObject object);
    void enable(RetailScriptObject object);
    void disable(RetailScriptObject object);
    bool isDead(RetailScriptObject object);
    void showHighlight(RetailScriptObject object, std::int32_t id);
    bool isPhotographed(RetailScriptObject object);
    std::int32_t metatype(RetailScriptObject object);
    void stop(RetailScriptObject object);
    RetailScriptVec3 position(RetailScriptObject object);
    RetailScriptQuaternion rotation(RetailScriptObject object);
    void setPosition(RetailScriptObject object, const RetailScriptVec3 &value);
    void setRotation(RetailScriptObject object, const RetailScriptQuaternion &value);
    RetailScriptVec3 front(RetailScriptObject object);
    std::uint16_t materialId(RetailScriptObject object);
    std::uint16_t triangleId(RetailScriptObject object);
    std::uint32_t objectFlags(RetailScriptObject object);
    void setObjectFlags(RetailScriptObject object, std::uint32_t flags);
    void setAnimation(RetailScriptObject object, const std::string &name, std::int32_t speed, bool a, bool b, bool c);
    void setNextAnimation(RetailScriptObject object, const std::string &name, std::int32_t speed, bool a, bool b,
                          bool c);
    void setNextAnimationIndex(RetailScriptObject object, std::int32_t id, std::int32_t speed, bool a, bool b, bool c);
    void setAnimationSpeedMultiplier(RetailScriptObject object, std::int32_t speed);
    // ---- Path / Shop / Lock
    std::int32_t pathSize(RetailScriptObject path);
    void shopLock(RetailScriptObject shop);
    void shopUnlock(RetailScriptObject shop);
    void shopTrigger(RetailScriptObject shop, bool value);
    bool shopTriggered(RetailScriptObject shop);
    RetailScriptObject lockTarget();
    // ---- Items / libc
    void placeItem(std::int32_t item, const RetailScriptVec3 &position);
    void removeAllPlacedItems();
    std::uint32_t lrand48();

    // Item::s_placedItems (filled by placeItem, emptied by removeAllPlacedItems): the owners'
    // RetailLevelObjectKindsGlobals::placedItems.
    RetailPlacedItems &placedItems();


  private:
    RetailGameObjectManagerLists &lists(const char *callee);

    RetailScriptObjectsOwners &o;
};
