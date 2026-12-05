#pragma once

// Canonical LevelObject kinds Item, Checkpoint, Shop and Path (OG-155), with
// their common base Transformation (Transformation.cpp), which OG-156 also
// creates itself, and SceneCamera (SceneCamera.cpp, OG-156). Each class is ONE
// object derived from RetailLevelObject; the verified components are composed,
// not duplicated: RetailCheckpoint (Checkpoint::Update / show / hide / enable,
// OG-119), retailShopUpdate / retailShopTrigger (OG-130), RetailNpcPath
// (Path::Load conversion, getSize / getWaypoint), RetailMiniMap tracking and
// retailDisplayOnMinimap (MINIMAP.md), and RetailScenePoolManager (manage /
// grab / drop). Every unported callee is a required RetailLevelObjectKindsHost
// method named after its original call, with no default. See LEVEL_OBJECT.md,
// "Derived kinds (OG-155)".
//
// This header includes neither retail_menu.h nor retail_minimap.h. Shop::Update /
// Shop::trigger live in retail_level_object_kinds_shop.cpp (retail_menu.h) and the
// rest in retail_level_object_kinds.cpp (retail_minimap.h). The menu's map state is
// RetailMenuMapState, distinct from the minimap's RetailMapState.

#include "retail_camera.h"
#include "retail_game_object_manager.h"
#include "retail_mission_lifecycle.h"
#include "retail_npc_path.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class RetailItem;
class RetailMiniMap;
class RetailCheckpointObject;
class RetailShopObject;
class RetailWeaponState;

// Item::s_placedItems (irr::core::array<Item*>; static init in Item.cpp's
// global constructor, freed by its __tcf). Only Item::place 0x2fc5d1 fills it
// (push_back at 0x2fc638) and only Item::removeAllPlacedItems 0x2fc425 empties
// it (OG-258).
//
// The original holds raw Item*. Neither ~Item (D2 0x2fc3c5: only
// ~Transformation) nor Item::lock 0x2fc67d (flags 0x100: s_gom vt+0xc
// RemoveAndDestroy 0x315f05, reached from Item::pickup 0x2fcff9) nor any
// other destruction (GameObjectManager list clears) removes the Item from the
// array, so a placed Item destroyed that way stays as a dangling pointer and
// the next removeAllPlacedItems passes freed memory to RemoveAndDestroy (it
// reads +0x24 / +0x20 and deletes the object again: use-after-free, double
// delete). Natively each entry keeps the Item pointer plus the Item's
// shared-ownership identity (weak_from_this of its one manager owner, as
// RetailObjectViews and the Lock lease hold it), so a destroyed entry is
// detected without touching the freed object; no address can alias a
// destroyed entry. The order, the count and the push_back semantics are the
// original array's. The retail metatypes Item::place creates (16, 6, 69, 114,
// 9, 1, 129, 156, 124, 131) all carry catalogue flags 0x209 (no 0x100), so in
// retail data only a script flag store (+4 |= 0x100) or a list clear reaches it.
class RetailPlacedItems {
  public:
    // irr::core::array::push_back (Item::place 0x2fc638). An Item without a
    // manager owner (expired weak_from_this) throws.
    void pushBack(RetailItem &);
    std::size_t size() const { return entries.size(); } // array.used
    bool empty() const { return entries.empty(); }
    // data[i]: the Item, or NULL when it was destroyed after placement (the
    // original's dangling pointer). Throws out of range.
    RetailItem *at(std::size_t index) const;
    RetailItem *back() const { return at(size() - 1); }
    // True when data[i] was destroyed after placement (it dangles in the original).
    bool destroyed(std::size_t index) const;
    // Item::removeAllPlacedItems 0x2fc42e..0x2fc47c: operator delete(data);
    // data = 0; used = allocated = 0; is_sorted = true.
    void reset();

  private:
    struct Entry {
        RetailItem *item;
        std::weak_ptr<const RetailLevelObject> alive;
    };
    std::vector<Entry> entries;
};

// Class statics of the four kinds. One instance per application, borrowed by
// every object (the original .bss words); resetAchievementCounters is not ported.
struct RetailLevelObjectKindsGlobals {
    std::int32_t numHealthCrate = 0; // Item::s_numHealthCrate 0x4b7f70
    std::int32_t numArmorVest = 0;   // Item::s_numArmorVest 0x4b7f74
    std::int32_t numShopWeapon = 0;  // Shop::s_numShopWeapon 0x4b8194
    std::int32_t numShopRental = 0;  // Shop::s_numShopRental 0x4b8198
    bool tutoCallContact = false;    // Checkpoint::s_bTutoCallContact
    RetailPlacedItems placedItems;   // Item::s_placedItems (OG-258; was the K33 part's)
};

// OG-348: the callees of Item::isUsable 0x2fc495, Item::add 0x2fca3d, Item::addWeapon 0x2fc941,
// Item::addAmmo 0x2fc909 and Item::playPickupSound 0x2fcef9 (Item::pickup 0x2fcff9's steps), in
// the order those bodies reach them. Every Player read or store is PlayerTest::GetPlayer 0x300dc9
// (PlayerTest::s_player); WeaponManager calls are Application::GetInstance 0x2d528d +0x50 with
// context -1 (PlayerTest::AnyContext). A RetailWeaponState pointer is the original Weapon* the
// WeaponManager returns; Item.cpp only passes it back to these callees. No defaults.
class RetailItemPickupHost {
  public:
    virtual ~RetailItemPickupHost() = default;
    // ---- PlayerTest
    virtual std::int32_t playerGetHealth() = 0;    // PlayerTest +4 vt+0x50 (Character::getHealth)
    virtual std::int32_t playerGetMaxHealth() = 0; // PlayerTest +4 vt+0x4c (Character::getMaxHealth)
    virtual std::int32_t playerHealthWord() = 0;   // PlayerTest +0xe0 (Character health), a raw read
    virtual std::int32_t playerMaxHealthWord() = 0; // PlayerTest +0xdc (Character maximum health), raw
    virtual void setPlayerHealthWord(std::int32_t) = 0; // PlayerTest +0xe0 store
    virtual std::int32_t playerContextArmor() = 0; // PlayerTest +0x1fc[context +0x1ac]
    virtual void setPlayerContextArmor(std::int32_t) = 0; // the same word's store
    virtual void addCash(std::int32_t amount, std::int32_t durationMs) = 0; // PlayerTest::addCash 0x301389
    // ---- WantedLevelManager::getInstance 0x2dba05 (Item::isUsable / Item::add read +8 through
    // RetailLevelObjectKindsHost::wantedLevel)
    virtual void setWantedLevel(std::int32_t) = 0; // +8 store
    virtual void processWantedLevel() = 0;          // WantedLevelManager::_processWantedLevel 0x342e05
    // ---- AchievementManager::s_achievementManager
    virtual void recordDroppedCash(std::int32_t amount) = 0; // recordDroppedCash 0x345b85
    // recordArmor(const Item&) 0x345b1d / recordHealthPack(const Item&) 0x345b41 read only
    // Item::getId 0x2fc141 (+0x6c) of the Item: the id is passed.
    virtual void recordArmor(std::int32_t itemId) = 0;
    virtual void recordHealthPack(std::int32_t itemId) = 0;
    virtual void recordBadgesEscaped(std::int32_t count) = 0; // recordBadgesEscaped 0x345a59
    // ---- WeaponManager (Application +0x50) and Weapon
    virtual RetailWeaponState *getWeaponInList(std::int32_t id) = 0; // getWeaponInList(id, -1) 0x3314d5
    virtual bool weaponIsLocked(RetailWeaponState &) = 0;            // Weapon::isLocked 0x330379
    virtual void weaponUnlock(RetailWeaponState &) = 0;              // Weapon::unlock 0x330835
    virtual std::int32_t getWeaponLimitedTo() = 0;                   // getWeaponLimitedTo(-1) 0x3311d1
    virtual RetailWeaponState *getCurrentWeapon() = 0;               // getCurrentWeapon 0x3314b9
    virtual std::int32_t weaponType(RetailWeaponState &) = 0;        // Weapon::getWeaponType 0x330355
    virtual std::int32_t getAmmo(std::int32_t type) = 0;             // getAmmo(type, -1) 0x331409
    virtual void setAmmo(std::int32_t type, std::int32_t count) = 0; // setAmmo(type, count, -1) 0x33161d
    // Application::GetInstance +0x4c CHudManager::switchWeapon(int) 0x323d19.
    virtual void hudSwitchWeapon(std::int32_t type) = 0;
    // ---- SoundManager::getInstance: +0x8c = 1; playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL)
    // 0x352b69; +0x8c = 0.
    virtual void playSound(std::int32_t id) = 0;
};

// Unported callees of the four kinds, in the order their callers reach them.
// No defaults: an unimplemented boundary must throw.
class RetailLevelObjectKindsHost {
  public:
    virtual ~RetailLevelObjectKindsHost() = default;
    // ---- shared
    // CameraManager::getInstance0x332539, getCamera0x331dd5, camera vt+0xb0 getPosition
    // (Checkpoint::Update 0x2f76f1, Item::Update 0x2fc749).
    virtual std::array<float, 3> cameraPosition() = 0;
    // Application::GetInstance0x2d528d, Application +0x4c (HudManager), HudManager +0x88:
    // the MiniMap, or null when there is none. Read fresh on every call.
    virtual RetailMiniMap *minimap() = 0;
    // ---- Checkpoint
    // Checkpoint::grabSceneNode 0x2f763d after Transformation::grabSceneNode:
    // ISceneNode::getAnimators0x272915; when there is one, the first animator's
    // setAnimationClip(0) (vt+0x30), then getTimelineCtrl (vt+0x44)->setLoop(true) (vt+0x40).
    virtual void loopCheckpointAnimation(RetailActorScene &) = 0;
    // Checkpoint::enable 0x2f7569 callees (RetailCheckpointHost).
    virtual bool tutorialsEnabled() = 0;                           // ScriptManager +0x4e
    virtual std::int32_t missionFailureCount() = 0;                // getMission0x33d08d, Mission::failureCount0x335ca5
    virtual bool inCinematic() = 0;                                // ScriptManager::isInCinematic0x33d04d
    virtual void setTutorialIds(std::int32_t title, std::int32_t text) = 0; // MenuManager::setTutorialIds0x2e3e8d
    virtual std::int32_t menuDepth() = 0;                          // MenuManager::getDepth0x2e465d
    virtual void menuPopAll() = 0;                                 // MenuManager::popAll(false)0x2e6461
    virtual void menuPushTutorial() = 0;                           // MenuManager::push("Tutorial", true)0x2e64bd
    // ---- Shop::Update 0x305f5d / Shop::trigger 0x305e29 player and vehicle callees (RetailShopHost).
    virtual bool playerClosestShopIs(const RetailShopObject &) = 0; // PlayerTest +0x140 == this
    virtual std::array<float, 3> playerPosition() = 0;                  // player +4 vt+0x30
    virtual void setClosestShop(RetailShopObject &) = 0;           // PlayerTest::setClosestShop(this)
    virtual std::uint32_t playerFlags() = 0;                       // PlayerTest +0xf0
    virtual bool playerDriving() = 0;                              // player +4 vt+0xbc
    virtual bool playerHasVehicle() = 0;                           // player vt+0x1c
    virtual std::array<float, 3> vehiclePosition() = 0;                 // vehicle GetPosition
    virtual std::int32_t vehicleHealth() = 0;                      // vehicle vt+0x50
    virtual std::int32_t vehicleMaxHealth() = 0;                   // vehicle vt+0x4c
    virtual std::int32_t vehicleRepairPrice() = 0;                 // vehicle +0xc0
    virtual bool richAsCroesus() = 0;                              // PlayerTest::isRichAsCroesus
    virtual std::int32_t playerCash() = 0;                         // PlayerTest +0x1a4
    virtual void setRepairCost(std::int32_t) = 0;                  // MenuManager::setRepairCost
    virtual void pushCarRentalMenu() = 0;                          // StateMachine::pushState<GSCarRentalMenu>
    virtual void pushWeaponShopMenu() = 0;                         // StateMachine::pushState<GSWeaponShopMenu>
    virtual void pushCarRepairMenu() = 0;                          // StateMachine::pushState<GSCarRepairMenu>
    virtual void recordShopCarRental(std::int32_t id) = 0;         // AchievementManager::recordShopCarRental
    virtual void recordShopWeapon(std::int32_t id) = 0;            // AchievementManager::recordShopWeapon
    virtual void scriptMessage(std::int32_t id) = 0;               // ScriptManager::message
    // ---- Item
    virtual std::int32_t wantedLevel() = 0; // WantedLevelManager::getInstance0x2dba05 +8
    // Item::setupSceneNode 0x2fc2e5 after the empty LevelObject::setupSceneNode:
    // getSceneNodeFromUID("collectible_glow_dummy-node"), else "badge_glow_dummy-node",
    // and SceneNodeManager::findOrCreatePool of "./collectible_glow.bdae" (minimum
    // s_nodePoolMinimumSize[type] * 2) or "./badge_glow.bdae" (minimum) with the
    // CGameBillboardFactory. It writes parameters[0] = the glow dummy node identity
    // and parameters[1] = the billboard pool id (an integer).
    virtual void setupItemSceneNode(RetailItem &, int poolID, RetailActorScene &, int count, void **parameters) = 0;
    // Item::animate(true, true, true)0x2fcb9d over the main scene's first animator timeline
    // (setLoop(loop), jumpTo(startTime)).
    virtual void animateItem(RetailItem &, RetailActorScene &main) = 0;
    // Item::grabSceneNode 0x2fcc2c..0x2fcca4: billboard setScale(glow->getScale()),
    // setPosition(main->getPosition() + glow->getPosition()), updateAbsolutePosition(false).
    virtual void placeItemBillboard(RetailItem &, RetailActorScene &billboard, const void *glowNode,
                                    RetailActorScene &main) = 0;
    // Item::show 0x2fc56d: the billboard's ISceneNode setVisible(true) (CSceneNode +0x64, vt+0x50).
    virtual void showItemBillboard(RetailItem &, RetailActorScene &billboard) = 0;
    // Item::pickup 0x2fcff9's Item.cpp steps (OG-348): their callees.
    virtual RetailItemPickupHost &itemPickup() = 0;
};

// Genuine owners borrowed by every object of the four kinds; all outlive them.
struct RetailLevelObjectKindsWorld {
    RetailLevelObjectWorld &level;
    RetailLevelObjectFactory &gameFactory; // CGameFactory::getInstance0x2db9a9
    RetailLevelObjectKindsGlobals &globals;
    RetailLevelObjectKindsHost &host;
};

// Transformation (Transformation.cpp; 84 bytes): the stored transform the kinds
// use instead of the scene's. OG-156: createTransformation creates it directly
// (new Transformation(10), then load).
class RetailTransformation : public RetailLevelObject {
  public:
    // Transformation(int)0x3079ed: LevelObject ctor, then position (0,0,0) and the identity
    // rotation (0,0,0,1). +0x50 materialID / +0x52 triangleID are NOT written (unset).
    explicit RetailTransformation(RetailLevelObjectKindsWorld &);
    // ~Transformation D2 0x30792d: only the LevelObject D2.
    ~RetailTransformation() override = default;

    // Transformation::Load(const Structs::Marker&, factory)0x30785d: LevelObject::Load with
    // CGameFactory::getInstance (the incoming factory is ignored), then the u16 stores of
    // unknown72 / unknown76; a materialID above 59999 clears both.
    void load(RetailMarkerRecord);

    RetailActorScene *grabSceneNode(std::int32_t id, void ***params) override; // 0x3078b1
    void dropSceneNode() override;                                            // 0x3078a5
    RetailActorHeadingPoint getPosition() override;                           // 0x30783d: stored position
    const RetailSceneQuaternion &getRotation() const { return rotation; }    // 0x307805
    // GetRight0x307809 / GetFront0x30794d (OG-156): the stored rotation times the constant
    // vector (-1, +0, +0) / (+0, -1, +0) through quaternion::operator*(vector3d)0x251d99
    // (retailVehicleRotate). Unlike LevelObject::GetRight0x317855 / GetFront0x31782d, the
    // scene is not read.
    RetailActorHeadingPoint getRight() override;
    RetailActorHeadingPoint getFront() override;
    void setPosition(const std::array<float, 3> &) override;         // 0x30784d
    void setRotationEuler(const std::array<float, 3> &deg) override; // 0x307981: quaternion::set(deg * 0.017453292f)
    void setRotation(const RetailSceneQuaternion &) override;        // 0x3077f1
    std::optional<std::uint16_t> materialID() const { return matID; } // GetMatID (vt+0x28)
    std::optional<std::uint16_t> triangleID() const { return triID; } // GetTriID (vt+0x2c)

  protected:
    RetailLevelObjectKindsWorld &kinds() const { return kindOwners; }
    // The Transformation part of Load alone (Path::Load calls LevelObject::Load instead).
    void loadLevelObject(CityGameObjectBasic);

  private:
    RetailLevelObjectKindsWorld &kindOwners;
    std::array<float, 3> position{};                 // +0x34
    RetailSceneQuaternion rotation{0.f, 0.f, 0.f, 1.f}; // +0x40
    std::optional<std::uint16_t> matID, triID;       // +0x50 / +0x52
};

// Checkpoint (Checkpoint.cpp; Transformation + 0x14 bytes).
class RetailCheckpointObject : public RetailTransformation {
  public:
    // Checkpoint(int)0x2f76bd: +0x58 = -1, +0x5c = -1, radius = 0, +0x60 = false.
    explicit RetailCheckpointObject(RetailLevelObjectKindsWorld &);
    ~RetailCheckpointObject() override = default; // D2 0x2f769d: only ~Transformation.

    // Checkpoint::Load0x2f7601: Transformation::Load (CGameFactory), then retailCheckpointLoad.
    void load(RetailCheckpointRecord);

    RetailActorScene *grabSceneNode(std::int32_t id, void ***params) override; // 0x2f763d
    void setPosition(const std::array<float, 3> &) override;                  // 0x2f7539
    void update(std::int32_t elapsed) override;                               // 0x2f76f1 (RetailCheckpoint)
    void enable() override;                                                   // 0x2f7569 (RetailCheckpoint)
    virtual void show();                                                      // vt+0xa0 0x2f7809
    virtual void hide();                                                      // vt+0xa4 0x2f77b9

    std::int32_t radius() const { return fields.radius; } // +0x54
    const RetailScriptCheckpointFields &checkpointFields() const { return fields; }

  protected:
    void setRadius(std::int32_t value) { fields.radius = value; }

  private:
    friend class RetailCheckpointBridge;
    RetailScriptCheckpointFields fields{0, -1, -1, false};
};

// Shop (Shop.cpp; Checkpoint + 8 bytes).
class RetailShopObject final : public RetailCheckpointObject {
  public:
    // Shop(int)0x305d55: Checkpoint ctor, triggerActive (+0x68) = false. shopId (+0x64) is not written.
    explicit RetailShopObject(RetailLevelObjectKindsWorld &);
    // Shop D2 0x305df1: MiniMap::deregisterForMapTracking(this) when there is a MiniMap, then
    // the Checkpoint D2.
    ~RetailShopObject() override;

    // Shop::Load(const Structs::CheckpointShop&)0x305d81: Checkpoint::Load; radius = unknown88;
    // vt+0x90 setAnimation(0, 1, true, false, false) (LevelObject::setAnimation 0x2f1445, an empty
    // body: no effect); MiniMap::registerForMapTracking(this, false)0x329679 when there is a MiniMap;
    // metatype 31 takes s_numShopRental++, metatype 33 s_numShopWeapon++.
    void load(RetailCheckpointRecord);
    void update(std::int32_t elapsed) override; // 0x305f5d (retailShopUpdate)
    void trigger(bool);                         // 0x305e29 (retailShopTrigger)
    // Shop::lock 0x306341 (OG-192; ScriptManager::resetGame's category-13 call):
    // MiniMap::deregisterForMapTracking(this) when there is a MiniMap, then vt+0x78 disable
    // (LevelObject::disable 0x316e81, Shop vtable 0x4ab110).
    void lock();

    std::optional<std::int32_t> id() const { return shopId; }
    bool triggered() const { return triggerActive; }

  private:
    friend class RetailShopBridge;
    std::optional<std::int32_t> shopId;
    bool triggerActive = false;
};

// Item (Item.cpp; Transformation + 0x1c bytes).
class RetailItem final : public RetailTransformation {
  public:
    // Item(int)0x2fc3e5: billboard 0, itemType -1, +92 = 0, +96 = 0xffffffff, glow node 0,
    // +104 = 0, billboard pool -1, id -1.
    explicit RetailItem(RetailLevelObjectKindsWorld &);
    ~RetailItem() override = default; // D2 0x2fc3c5: only ~Transformation (the billboard is not returned).

    // Item::Load0x2fc6bd: Transformation::Load (CGameFactory); itemType = unknown80, +92 = unknown88,
    // +104 = (short)unknown84; itemType 3 with wanted level 0: lock() then +96 = +92 - 1, else
    // unlock(); delete[] name; name = 0; itemType 1 takes s_numArmorVest++, 2 s_numHealthCrate++.
    void load(RetailItemRecord);

    RetailActorScene *grabSceneNode(std::int32_t id, void ***params) override; // 0x2fcbdd
    void dropSceneNode() override;                                            // 0x2fc371
    void setupSceneNode(int poolID, RetailActorScene &, int count, void **parameters) override; // 0x2fc2e5
    void warmUp() override;                                                   // 0x2fc2b1
    void setPosition(const std::array<float, 3> &) override;                  // 0x2fc299
    void update(std::int32_t elapsed) override;                               // 0x2fc749

    void unlock();        // 0x2fc125: +96 = +92
    bool unlocked() const; // 0x2fc12d: +96 >= +92 (unsigned)
    void lock();          // 0x2fc67d
    void hide();          // 0x2fc519
    void show();          // 0x2fc56d

    // Item::pickup 0x2fcff9's steps (OG-348) over kinds().host.itemPickup(). An itemType outside
    // 0..9 (unsigned) is unusable and adds / plays nothing.
    // Item::isUsable 0x2fc495: 1 armor while the context armor is below 200; 2 health while
    // getHealth < getMaxHealth (virtual); 3 badge while the wanted level is non-zero; 0 and 4..9 always.
    bool isUsable();
    // Item::add 0x2fca3d with amount = (short)+104: 0 addCash(amount, 3000), recordDroppedCash; 1
    // context armor += amount, capped at 200, recordArmor; 2 health word += amount, capped at the
    // maximum-health word, recordHealthPack; 3 wanted level = clamp(level - amount, 0, 5),
    // _processWantedLevel, recordBadgesEscaped(amount); 4..9 addWeapon(1, 3, 4, 5, 7, 8) then
    // addAmmo(0..5, amount). Sums wrap as the original 32-bit adds.
    void add();
    // Item::addWeapon 0x2fc941: unlock a locked weapon (else, for type 1 / 5, the locked second
    // weapon 2 / 6) and, with no weapon limit (-1), switch the HUD to it when the current weapon's
    // type is below the type of `type`'s weapon or is 9. A NULL weapon from getWeaponInList(type) or
    // getCurrentWeapon throws (the original dereferences it).
    void addWeapon(std::int32_t type);
    void addAmmo(std::int32_t type, std::int32_t amount); // Item::addAmmo 0x2fc909: setAmmo(getAmmo + amount)
    // Item::playPickupSound 0x2fcef9: 0 sound 147, 1 150, 2 130, 3 156, 4..9 143.
    void playPickupSound();

    std::int32_t itemType() const { return type; }       // +88
    std::uint32_t unlockDelay() const { return unknown92; } // +92
    std::uint32_t unlockTimer() const { return unknown96; } // +96
    std::int16_t amount() const { return unknown104; }   // +104
    // Item::drop 0x2fc8bc..0x2fc8be: `strh amount, [item, #0x68]` (only for a non-zero amount).
    void storeAmount(std::int16_t value) { unknown104 = value; }
    std::int16_t billboardPool() const { return glowPool; } // +106
    std::int32_t id() const { return itemId; }           // +108
    RetailActorScene *billboard() const { return billboardNode; } // +84
    const void *glowNode() const { return attachedNode; } // +100

  private:
    void lockThenRearm();
    RetailActorScene *billboardNode = nullptr; // +84
    std::int32_t type = -1;                    // +88
    std::uint32_t unknown92 = 0;               // +92
    std::uint32_t unknown96 = 0xffffffffu;     // +96
    const void *attachedNode = nullptr;        // +100
    std::int16_t unknown104 = 0;               // +104
    std::int16_t glowPool = -1;                // +106
    std::int32_t itemId = -1;                  // +108
};

// Path (Path.cpp; Transformation + 0x24 bytes).
class RetailPath final : public RetailTransformation {
  public:
    // Path(int)0x300c8d: Transformation ctor, pathPosition (0,0,0), pathRotation identity.
    // waypointCount (+0x70) and waypoints (+0x74) are NOT written until Load.
    explicit RetailPath(RetailLevelObjectKindsWorld &);
    // Path D2 0x300b99: delete[] waypoints, then ~Transformation (the member is released first).
    ~RetailPath() override = default;

    // Path::Load0x300bc5: LevelObject::Load with CGameFactory (not Transformation::Load), then the
    // RetailNpcPath conversion of count / 3 signed XYZ triples, then delete[] of the record array.
    void load(RetailPathRecord);

    std::int32_t getSize() const;                                     // Path::getSize
    bool getWaypoint(std::int32_t, RetailNpcPathPoint &) const;       // Path::getWaypoint
    const RetailNpcPath *waypoints() const { return points ? &*points : nullptr; }
    const std::array<float, 3> &pathPosition() const { return pathPos; }
    const RetailSceneQuaternion &pathRotation() const { return pathRot; }

  private:
    std::array<float, 3> pathPos{};                    // +0x54
    RetailSceneQuaternion pathRot{0.f, 0.f, 0.f, 1.f}; // +0x60
    std::optional<RetailNpcPath> points;               // +0x70 / +0x74
};

// SceneCamera (SceneCamera.cpp; 0x7c bytes, OG-156): Camera at +0 (vtable, +4 position,
// +0x10 lookAt), Transformation(7) at +28 (the LevelObject base the GOM receives, the
// original `complete + 28`), and three words at +0x70 that the ctor zeroes and nothing in
// SceneCamera.cpp writes again. The Camera part is the first base, as in the original;
// the shared_ptr<RetailLevelObject> the factory returns is the upcast Transformation base.
struct RetailSceneCameraPart {
    RetailSceneCamera camera; // Camera() 0x331cd1: position and lookAt zero.
};
class RetailSceneCameraObject final : public RetailSceneCameraPart, public RetailTransformation {
  public:
    // SceneCamera(int)0x334fa1: Camera(), Transformation(7) on +28, +0x70..+0x78 = 0, then
    // SceneCamera::init(NULL, 0)0x334ee5 (an empty body).
    explicit RetailSceneCameraObject(RetailLevelObjectKindsWorld &);
    // ~SceneCamera D2 0x334f71: only ~Transformation (and the empty Camera part).
    ~RetailSceneCameraObject() override = default;

    // SceneCamera::Load(const Structs::SceneCamera&)0x334fe9: LevelObject::Load (NOT
    // Transformation::Load: materialID / triangleID stay unset) on the +28 base with
    // CGameFactory::getInstance, then the Camera part is RetailSceneCamera::load(vt+0x30
    // GetPosition = the stored Transformation position, the record's +0x58..+0x60 words).
    // The record's +0x48 byte and +0x4c..+0x54 floats are not read.
    void load(RetailSceneCameraRecord);

    const RetailSceneCamera &sceneCamera() const { return camera; }
    const std::array<float, 3> &unknown112() const { return unknown112Value; } // +0x70

  private:
    std::array<float, 3> unknown112Value{}; // +0x70 / +0x74 / +0x78
};

// MiniMap object identity of a LevelObject (the original LevelObject*): its native address.
std::uint64_t retailMinimapObjectId(const RetailLevelObject &);
