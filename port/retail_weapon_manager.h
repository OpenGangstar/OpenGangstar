#pragma once

// OG-153: the original Weapon game object (Weapon.cpp, Weapon(int) 0x330549 through
// Weapon::shoot 0x331021) and WeaponManager (WeaponManager.cpp 0x331129..0x331b11) of
// libsanangeles.so, with the PlayerTest weapon/cash accessors (richAsCroesus 0x300ddd,
// isRichAsCroesus 0x300de5, setCash 0x300ded, lockSwitchWeapon 0x300e6d, unlockSwitchWeapon
// 0x300e79, switchWeapon(bool) 0x3016b5, getWeapon 0x301745) and CHudManager::switchWeapon()
// 0x3238ad / switchWeapon(int) 0x323d19. The loaded scalars, clip and reserve ammunition stay
// the existing RetailWeapon / RetailWeaponAmmo stores. Scene, sound, HUD, achievement, rocket and
// object-manager calls are required interfaces naming their original addresses; none has a
// default. See WEAPON.md.

#include "retail_character.h"
#include "retail_game_object_manager.h"
#include "retail_level_object.h"
#include "retail_save.h"
#include "retail_weapon.h"
#include "retail_weapon_shop.h"

#include <array>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

// An original NULL dereference, out-of-bounds table access or division by zero, refused.
class RetailWeaponError : public std::logic_error {
  public:
    using std::logic_error::logic_error;
};

using RetailWeaponPoint = std::array<float, 3>;
using RetailWeaponNode = void *;     // ISceneNode identity (NULL allowed)
using RetailWeaponTimeline = void *; // ITimelineController identity (NULL allowed)

// Everything Weapon.cpp calls outside the Weapon and WeaponManager code.
class RetailWeaponHost {
  public:
    virtual ~RetailWeaponHost() = default;
    // Application::GetInstance()->GetDevice()->getTimer()->getRealTime() (device vt+0x38, timer vt+0x8).
    virtual std::uint32_t realTime() = 0;
    // SoundManager::playEx(id, 0, false, 1.0f, 0, true, 1.0f, 0) 0x352b69, SoundManager+0x8c set
    // true for the call and false after it.
    virtual void playSound(std::int32_t id) = 0;
    virtual void recordWeapon(std::int32_t type, bool locked) = 0; // AchievementManager::recordWeapon 0x345935
    virtual void toggleWeaponSelector(bool show) = 0;              // CHudManager::toggleWeaponSelector 0x3236e9
    virtual void launchRocket(RetailLevelObject *rocket, const RetailWeaponPoint &direction) = 0; // Rocket::launch 0x330015
    // GS3DStuff::GetBulletManager 0x2dacd9 ->PlayBulletTrace(start, target, flag, impact) 0x2f083d.
    virtual void playBulletTrace(const RetailWeaponPoint &start, const RetailWeaponPoint &target, bool flag,
                                 const RetailWeaponPoint &impact) = 0;
    // muzzle->getParent() 0x272a91 ->getAbsolutePosition() (vt+0xb8).
    virtual RetailWeaponPoint muzzleOrigin(RetailWeaponNode muzzle) = 0;
    virtual void setPhotoTaken() = 0; // CHudManager+0x74 (component 116) byte +0x38 = true (Weapon::photo)
    // ISceneNode.
    virtual void setVisible(RetailWeaponNode, bool) = 0;                          // vt+0x50
    virtual void addChild(RetailWeaponNode parent, RetailWeaponNode child) = 0;   // vt+0x6c
    virtual void removeAll(RetailWeaponNode) = 0;                                 // vt+0x74
    virtual void remove(RetailWeaponNode) = 0;                                    // vt+0x78
    virtual void updateAbsolutePosition(RetailWeaponNode, bool) = 0;              // vt+0xd0
    virtual void drop(RetailWeaponNode) = 0;                                      // IReferenceCounted::drop
    virtual RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view uid) = 0; // getSceneNodeFromUID 0x273021
    // getAnimators 0x272915: nullopt for an empty animator list, else the first animator's
    // getTimelineCtrl() (vt+0x44), which may be NULL.
    virtual std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode) = 0;
    virtual void setLoop(RetailWeaponTimeline, bool) = 0;       // vt+0x40
    virtual void jumpToStart(RetailWeaponTimeline) = 0;         // jumpTo(+0x10 startTime), vt+0xc
    virtual void jumpToEnd(RetailWeaponTimeline) = 0;           // jumpTo(+0x14 endTime), vt+0xc
    // +0x8 = WepaonAnimCallback 0x330301 (hides callbackData), +0xc = node.
    virtual void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode) = 0;
    // CColladaDatabase::constructScene(name, true, &DefaultFactory) 0x297e45 (the muzzle flash).
    virtual RetailWeaponNode constructFlash(const std::string &name) = 0;
    // CColladaDatabase::constructScene(name, CGameFactory::getInstance()) 0x297ddd (the second gun).
    virtual RetailWeaponNode constructSecondary(const std::string &name) = 0;
    virtual void setMaterialFlag(RetailWeaponNode, std::uint32_t flag, bool) = 0; // GS3DStuff::SetMaterialFlag 0x2dc0ed
    // device->getSceneManager() (vt+0x24) ->getRootSceneNode() (vt+0x94) ->addChild.
    virtual void addToRoot(RetailWeaponNode) = 0;
};

class RetailWeaponState;

// GameObjectManager::s_gom as Weapon.cpp and WeaponManager.cpp reach it.
class RetailWeaponObjects {
  public:
    virtual ~RetailWeaponObjects() = default;
    // CreateGameObjectFromMetatype 0x315969 of a weapon metatype, static_cast to Weapon. NULL stays NULL.
    virtual RetailWeaponState *createWeapon(std::int32_t metatype) = 0;
    // CreateGameObjectFromMetatype(126): the Rocket a projectile weapon holds.
    virtual RetailLevelObject *createRocket() = 0;
    // AddGameObjectOfType(LevelObject::s_type[object->getObjectType()]) 0x314eed. A NULL object is
    // the original NULL dereference.
    virtual void addGameObjectOfType(RetailLevelObject *object) = 0;
    // `delete weapon` (WeaponManager::clean 0x3311e9): the virtual ~Weapon.
    virtual void destroyWeapon(RetailWeaponState &) = 0;
};

// The LevelObject base of a Weapon as Weapon.cpp reads it.
class RetailWeaponSelf {
  public:
    virtual ~RetailWeaponSelf() = default;
    virtual RetailWeaponNode sceneNode() = 0;     // LevelObject+16
    virtual std::uint32_t flags4() = 0;           // LevelObject+4
    virtual RetailLevelObject *levelObject() = 0; // this Weapon as LevelObject
};

// The Weapon fields beyond LevelObject (+0x34..+0x79), with every Weapon.cpp function. The scalar
// record and the clip are the sole RetailWeapon store, created by Load.
class RetailWeaponState final : public RetailWeaponReloadSound {
  public:
    struct Nodes {
        RetailWeaponNode muzzle = nullptr;                   // +0x64
        std::optional<RetailWeaponTimeline> timeline;        // +0x68 (never written: nullopt)
        RetailWeaponNode second = nullptr;                   // +0x6c second gun scene
        RetailWeaponNode secondMuzzle = nullptr;             // +0x70
        std::optional<RetailWeaponTimeline> secondTimeline;  // +0x74 (never written: nullopt)
    };

    // Weapon(int) 0x330549: lastShot, projectile, muzzle, second gun and its muzzle 0, locked.
    RetailWeaponState(RetailWeaponSelf &, RetailWeaponHost &, RetailWeaponObjects &);
    RetailWeaponState(const RetailWeaponState &) = delete;
    RetailWeaponState &operator=(const RetailWeaponState &) = delete;

    // Weapon::Load 0x330665 after its LevelObject::Load: `sceneName` is Load's copy of the record
    // scene name, taken before LevelObject::Load.
    void load(const std::string &sceneName, const RetailWeaponRecord &record);
    // Load's scalar copy: type, clip = clipSize, range, cone, damage, frequencies, flags bit 0
    // (double) and bit 2 (two-handed), ammo type. Bits 1 and 3 are kept.
    void loadScalars(const CityWeaponMetatype &);
    // ~Weapon 0x3304f1 before ~LevelObject: remove both muzzle flashes, drop the second gun. The
    // host may throw, so the owner that deletes the Weapon calls it first (OG-665). It runs
    // once: a second call, also after one that threw, does nothing.
    void release();

    bool loaded() const { return scalars.has_value(); }
    RetailWeapon &weapon();
    const RetailWeapon &weapon() const;
    RetailWeaponSelf &self() { return owner; }

    std::int32_t weaponType() const { return weapon().weaponType(); }   // 0x330355
    std::int32_t ammoType() const { return weapon().ammoType(); }       // 0x330359
    std::int32_t clipSize() const { return weapon().clipSize(); }       // 0x33035d
    std::int32_t clip() const { return weapon().clip(); }               // 0x330361
    std::int32_t range() const { return weapon().range(); }             // 0x330365
    std::int32_t cone() const { return weapon().cone(); }               // 0x330369
    std::int32_t damage() const { return weapon().damage(); }           // 0x33036d
    std::int32_t shootFrequency() const { return weapon().shootFrequency(); }       // 0x330371
    std::int32_t dryShootFrequency() const { return weapon().dryShootFrequency(); } // 0x330375
    bool isLocked() const { return locked; }                            // 0x330379
    void setClipSize(std::int32_t value) { weapon().setClipSize(value); } // 0x330381
    void setClip(std::int32_t value) { weapon().setClip(value); }         // 0x330385
    bool isDouble() const { return (flagWord & 1) != 0; }              // 0x330389
    bool isTwoHanded() const { return (flagWord & 4) != 0; }           // 0x330391
    bool isGun() const;                                                 // 0x330399
    bool isProjectile() const { return weaponType() == 7; }             // 0x3303bd

    void show();                                        // 0x3303d1
    void hide();                                        // 0x330409
    void lock();                                        // 0x330465
    void unlock();                                      // 0x330835
    void reloadRocket();                                // 0x330581
    void drawMuzzleFlash(RetailWeaponNode, const std::optional<RetailWeaponTimeline> &); // 0x330311
    void playDrySound();                                // 0x330a05
    bool isReady(bool ignoreClip);                      // 0x330a49
    void playReloadSound();                             // 0x330acd
    void reload(bool unlimited, RetailWeaponAmmo &);    // 0x330bf9 (RetailWeapon::reload)
    void playShootSound();                              // 0x330c79
    void shootProjectileFromCar(const RetailWeaponPoint &direction); // 0x330e49
    void photo();                                       // 0x330ecd
    void snipe(bool flag, const RetailWeaponPoint &start, const RetailWeaponPoint &direction,
               RetailWeaponPoint &result);              // 0x330efd
    void shootFromCar(bool flag, const RetailWeaponPoint &start, const RetailWeaponPoint &direction,
                      RetailWeaponPoint &result);       // 0x330f49
    void shootProjectile(const RetailWeaponPoint &direction); // 0x330fc5
    void shoot(bool flag, const RetailWeaponPoint &direction, RetailWeaponPoint &result); // 0x331021

    // The sole stores of the remaining fields.
    std::uint32_t flags() const { return flagWord; }                  // +0x58
    // Writes the whole +0x58 word. Bits 0 and 2 must agree with the loaded definition.
    void setFlags(std::uint32_t);
    std::uint32_t lastShot() const { return lastShotTime; }           // +0x5c
    void setLastShot(std::uint32_t value) { lastShotTime = value; }
    RetailLevelObject *projectile() const { return rocket; }          // +0x60
    void setProjectile(RetailLevelObject *value) { rocket = value; }
    Nodes &nodes() { return flashNodes; }
    const Nodes &nodes() const { return flashNodes; }
    void setLocked(bool value) { locked = value; }                    // +0x79 (no achievement record)

    void playReloadSound(RetailWeapon &) override; // RetailWeaponReloadSound: Weapon::playReloadSound

  private:
    void loadWeaponFlash(const std::string &name, RetailWeaponNode parent, RetailWeaponNode &node,
                         std::optional<RetailWeaponTimeline> &timeline); // 0x3305c9
    void sound(std::int32_t id) { host.playSound(id); }
    void stamp() { lastShotTime = host.realTime(); }
    RetailWeaponPoint origin(RetailWeaponNode muzzle);

    RetailWeaponSelf &owner;
    RetailWeaponHost &host;
    RetailWeaponObjects &objects;
    std::optional<RetailWeapon> scalars;
    // Weapon(int) leaves +0x58 unwritten (heap bytes); Load writes only bits 0 and 2. The port
    // starts the word at 0.
    std::uint32_t flagWord = 0;
    std::uint32_t lastShotTime = 0;
    RetailLevelObject *rocket = nullptr;
    Nodes flashNodes;
    bool locked = true;
    bool releaseBegun = false; // release ran (port state)
};

// The canonical Weapon game object: ONE LevelObject (GOM-owned) holding its Weapon state, and the
// combat view (RetailCombatWeaponBinding) over it. Its WarmUp is the inherited empty
// LevelObject::WarmUp 0x3167dd (Weapon vtable slot 0x14).
class RetailWeaponObject final : public RetailLevelObject {
  public:
    // new Weapon(4) 0x330549.
    RetailWeaponObject(RetailLevelObjectWorld &, RetailWeaponHost &, RetailWeaponObjects &);
    // ~Weapon 0x3304f1, then ~LevelObject. A Weapon whose state nobody released is released here,
    // where a failure ends the process with its reason (retailTeardownAbort).
    ~RetailWeaponObject() override;

    // Weapon::Load 0x330665: the scene name copy, LevelObject::Load, then the Weapon part. Load ends
    // with `delete[] LevelObject+28; LevelObject+28 = 0`: the object has no name afterwards.
    void load(RetailWeaponRecord record, RetailLevelObjectFactory &factory);
    RetailWeaponState &state() { return weaponState; }
    // The OG-143 combat view (RetailCombatWeapon) over this weapon. Valid after Load.
    RetailCombatWeaponBinding &combat();

    const char *name() const override;
    void setName(std::string_view) override;

  private:
    struct Self final : RetailWeaponSelf {
        explicit Self(RetailWeaponObject &o) : object(o) {}
        RetailWeaponNode sceneNode() override { return object.RetailLevelObject::sceneNode(); }
        std::uint32_t flags4() override { return object.flags(); }
        RetailLevelObject *levelObject() override { return &object; }
        RetailWeaponObject &object;
    };
    // The Weapon calls of the OG-143 combat code (RetailWeaponCombatHost).
    struct Combat final : RetailWeaponCombatHost {
        explicit Combat(RetailWeaponObject &o) : object(o) {}
        RetailWeaponState &own(RetailWeapon &);
        bool isReady(RetailWeapon &, bool npc) override;
        RetailCombatPoint position(RetailWeapon &) override;
        void shoot(RetailWeapon &, bool blocked, const RetailCombatPoint &, RetailCombatPoint &) override;
        void shootProjectile(RetailWeapon &, const RetailCombatPoint &) override;
        void reloadRocket(RetailWeapon &) override;
        void *sceneNode(RetailWeapon &) override;
        void *secondaryNode(RetailWeapon &) override;
        std::uint32_t flags4(RetailWeapon &) override;
        std::int32_t metatype(RetailWeapon &) override;
        RetailWeaponObject &object;
    };

    Self selfView{*this};
    Combat combatView{*this};
    RetailWeaponState weaponState;
    std::optional<RetailCombatWeaponBinding> binding;
    bool nameReleased = false;
};
// RetailGameObjectFactory::createWeapon body: new Weapon(4), then Weapon::Load.
std::shared_ptr<RetailLevelObject> retailCreateWeaponObject(RetailLevelObjectWorld &, RetailWeaponRecord,
                                                            RetailLevelObjectFactory &, RetailWeaponHost &,
                                                            RetailWeaponObjects &);

// Production RetailWeaponObjects over the canonical GameObjectManager. Weapon metatypes must
// produce RetailWeaponObject (the original static_cast); anything else throws.
class RetailWeaponGameObjects final : public RetailWeaponObjects {
  public:
    explicit RetailWeaponGameObjects(RetailGameObjectManager &manager) : gom(manager) {}
    RetailWeaponState *createWeapon(std::int32_t metatype) override;
    RetailLevelObject *createRocket() override;
    void addGameObjectOfType(RetailLevelObject *) override;
    // The part of the virtual ~Weapon that can fail (the preflight, RetailWeaponState::release) runs
    // first and throws to the caller; then the manager destroys the object.
    void destroyWeapon(RetailWeaponState &) override;

  private:
    RetailGameObjectManager &gom;
};

// ---- WeaponManager --------------------------------------------------------------------------

// MenuManager::s_WeaponShopData 0x47b074: RetailWeaponShopEntry / retailWeaponShopData (retail_weapon_shop.h, OG-483).

// The PlayerTest / Character reads WeaponManager.cpp makes (PlayerTest::GetPlayer 0x300dc9).
class RetailWeaponManagerHost {
  public:
    virtual ~RetailWeaponManagerHost() = default;
    virtual void toggleWeaponSelector(bool show) = 0;          // CHudManager::toggleWeaponSelector 0x3236e9
    virtual std::uint32_t playerFlags240() = 0;                // PlayerTest+0xf0 (Character flags240)
    virtual bool playerVehicle() = 0;                          // Character vt+0xbc getVehicle() != NULL
    virtual std::int32_t playerContextArmor(std::int32_t context) = 0; // PlayerTest+0x1fc[context]
    virtual RetailWeaponNode playerSceneNode() = 0;            // GetPlayer() Character+16 (swapWeapon)
    // The Character given to setPlayer 0x331141: its +16 scene node at the time of the call.
    virtual RetailWeaponNode characterSceneNode(const void *character) = 0;
};

// WeaponManager::createWeapon 0x33172d / init 0x3312cd: weapon type -> metatype (the one table; OG-422's
// CityPlayback NPC guns read it too).
inline constexpr std::array<std::int32_t, 10> retailWeaponTypeMetatypes{50, 8, 41, 0, 128, 155, 42, 123, 130, 11};

class RetailWeaponManager {
  public:
    using Weapons = std::array<RetailWeaponState *, 10>;
    // WeaponManager() 0x331285. `ammo` is the canonical reserve store (its rows and unlimited
    // policy, which must start cleared) and borrows the Player context word every
    // context = -1 lookup reads.
    RetailWeaponManager(RetailWeaponAmmo &ammo, RetailWeaponObjects &, RetailWeaponHost &scene, RetailWeaponManagerHost &);
    // ~WeaponManager 0x331265: clean. An owner that can report a failure calls clean() first; a
    // failure here ends the process with its reason (retailTeardownAbort).
    ~RetailWeaponManager();
    RetailWeaponManager(const RetailWeaponManager &) = delete;
    RetailWeaponManager &operator=(const RetailWeaponManager &) = delete;

    void clean();                                               // 0x3311e9
    void init();                                                // 0x3312cd
    void addWeapon(RetailWeaponState *);                        // 0x3315c5
    std::int32_t unlockWeapon(std::int32_t id);                 // 0x331665
    RetailWeaponState *createWeapon(std::int32_t type);         // 0x33172d (static)
    // 0x331a09 over MenuManager::s_WeaponShopData[0..count).
    std::int32_t getKeepWeaponsWhenBustedCost(const RetailWeaponShopEntry *shop = retailWeaponShopData.data(),
                                              std::size_t count = retailWeaponShopData.size());
    void unlimitedAmmo(bool enabled) { ammo.setUnlimited(enabled); }  // 0x331129
    bool areAmmoUnlimited() const { return ammo.unlimited(); }        // 0x331131
    RetailWeaponNode getLHWeaponNode() const { return leftNode; }     // 0x331139
    RetailWeaponNode getRHWeaponNode() const { return rightNode; }    // 0x33113d
    void setPlayer(const void *character) { player = character; }     // 0x331141
    void setLHWeapon(RetailWeaponState *value) { leftNode = setWeapon(value, true); }   // 0x3318c5
    void setRHWeapon(RetailWeaponState *value) { rightNode = setWeapon(value, false); } // 0x3318d5
    RetailWeaponNode setWeapon(RetailWeaponState *, bool left); // 0x331821
    RetailWeaponState *getCurrentWeapon() const;                // 0x3314b9
    std::int32_t getAmmo(std::int32_t type, std::int32_t context = RetailWeaponAmmo::anyContext) const; // 0x331409
    RetailWeaponState *getWeaponInList(std::int32_t id, std::int32_t context = RetailWeaponAmmo::anyContext) const; // 0x3314d5
    std::int32_t getWeaponLimitedTo(std::int32_t context) const; // 0x3311d1 (the argument is unused)
    void limitToWeapon(std::int32_t id, std::int32_t context);   // 0x331495
    void lockAllWeapons();                                       // 0x3319a1
    void unlockAllWeapons();                                     // 0x331451
    void swapWeapon();                                           // 0x3318e5
    void swapWeapon(std::int32_t id);                            // 0x33197d
    bool isWeaponUsableFromVehicle(std::int32_t type) const;     // 0x331145
    bool isWeaponUsable(std::int32_t type);                      // 0x33119d
    RetailWeaponState *nextWeapon(std::int32_t count);           // 0x3314fd
    void setAmmo(std::int32_t type, std::int32_t count, std::int32_t context = RetailWeaponAmmo::anyContext); // 0x33161d

    // The sole stores (WeaponManager +4..+0x38).
    bool hasWeaponList(std::int32_t context) const { return listed.at(checked(context)); }
    bool hasAmmunition(std::int32_t context) const { return ammunition.at(checked(context)); }
    const Weapons &weapons(std::int32_t context) const { return lists.at(checked(context)); }
    std::int32_t current(std::int32_t context) const { return currentIndex.at(checked(context)); }
    std::int32_t previous(std::int32_t context) const { return previousIndex.at(checked(context)); } // +28
    std::int32_t limitedTo(std::int32_t context) const { return limit.at(checked(context)); }
    const void *playerCharacter() const { return player; }
    // OG-685: the listed Weapon (either context) whose LevelObject +16 is `node`, NULL for none.
    RetailWeaponState *weaponOfScene(RetailWeaponNode node) const;
    void setCurrent(std::int32_t context, std::int32_t id) { currentIndex.at(checked(context)) = id; }
    void setPrevious(std::int32_t context, std::int32_t id) { previousIndex.at(checked(context)) = id; }
    RetailWeaponAmmo &ammunitionStore() { return ammo; }

  private:
    static std::size_t checked(std::int32_t context);
    std::size_t playerContext() const;
    std::size_t resolve(std::int32_t context) const;
    RetailWeaponState &at(std::size_t context, std::int32_t id) const;
    Weapons &row(std::size_t context);
    const Weapons &row(std::size_t context) const;

    RetailWeaponAmmo &ammo;
    RetailWeaponObjects &objects;
    RetailWeaponHost &scene;
    RetailWeaponManagerHost &host;
    std::array<Weapons, 2> lists{};
    std::array<bool, 2> listed{};     // weapons[context] != NULL
    std::array<bool, 2> ammunition{}; // ammunition[context] != NULL
    std::array<std::int32_t, 2> currentIndex{0, 0};
    std::array<std::int32_t, 2> previousIndex{-1, -1};
    std::array<std::int32_t, 2> limit{-1, -1};
    const void *player = nullptr; // +36 (uninitialized by the constructor; set by setPlayer)
    RetailWeaponNode rightNode = nullptr, leftNode = nullptr;
};

// ---- CHudManager::switchWeapon --------------------------------------------------------------

class RetailWeaponHud {
  public:
    virtual ~RetailWeaponHud() = default;
    virtual void setWeaponAnim(std::int32_t type) = 0;       // AnimatedButton::setWeaponAnim 0x326fa1 (+0xb8)
    virtual void setAmmoWeapon(RetailWeaponState *) = 0;     // Ammo::setWeapon 0x325ed5 (+0x9c)
};
void retailHudSwitchWeapon(RetailWeaponManager &, RetailWeaponHud &);                // 0x3238ad
void retailHudSwitchWeapon(RetailWeaponManager &, RetailWeaponHud &, std::int32_t id); // 0x323d19

// ---- PlayerTest weapon/cash state -----------------------------------------------------------

struct RetailPlayerWeaponState {
    bool richAsCroesus = false;        // +0x1a0
    std::int32_t cash = 0;             // +0x1a4
    bool weaponSwitchLocked = false;   // +0x1f8
};
class RetailPlayerWeaponHost {
  public:
    virtual ~RetailPlayerWeaponHost() = default;
    virtual void hudSwitchWeapon() = 0;                 // CHudManager::switchWeapon 0x3238ad
    virtual void hudSwitchWeapon(std::int32_t id) = 0;  // CHudManager::switchWeapon(int) 0x323d19
    virtual void characterSwitchWeapon() = 0;           // Character::switchWeapon 0x2f28ed
    virtual RetailLevelObject *target() = 0;            // PlayerTest+0x108
    virtual std::int32_t category(RetailLevelObject *) = 0; // LevelObject::s_type[+36]
    virtual void notifyTargeted(RetailLevelObject *npc) = 0; // NPC::notifyTargeted(true, Player Character) 0x2fedad
};
inline void retailPlayerRichAsCroesus(RetailPlayerWeaponState &p, bool value) { p.richAsCroesus = value; } // 0x300ddd
inline bool retailPlayerIsRichAsCroesus(const RetailPlayerWeaponState &p) { return p.richAsCroesus; }   // 0x300de5
inline void retailPlayerSetCash(RetailPlayerWeaponState &p, std::int32_t value) {                     // 0x300ded
    if (!p.richAsCroesus || p.cash < value)
        p.cash = value;
}
inline void retailPlayerLockSwitchWeapon(RetailPlayerWeaponState &p) { p.weaponSwitchLocked = true; }    // 0x300e6d
inline void retailPlayerUnlockSwitchWeapon(RetailPlayerWeaponState &p) { p.weaponSwitchLocked = false; } // 0x300e79
// PlayerTest::switchWeapon(bool) 0x3016b5; getWeapon (vt+0x20) is PlayerTest::getWeapon 0x301745.
void retailPlayerSwitchWeapon(RetailPlayerWeaponState &, RetailPlayerWeaponHost &, RetailWeaponManager &, bool unarmed);

// ---- SaveGame weapon blocks (2 weapon, 3 ammo, 13 weapon limit) -----------------------------

// The SaveGame::SampleAndSave 0x344821 weapon reads over the native manager. The other sources stay
// the deriving class's.
class RetailWeaponSaveSource : public RetailSaveSource {
  public:
    explicit RetailWeaponSaveSource(RetailWeaponManager &manager) : weaponManager(manager) {}
    std::int32_t ammo(std::int32_t type, std::int32_t context) final;    // getAmmo(type, context)
    RetailSaveWeaponState weapon(std::int32_t id, std::int32_t context) final; // getWeaponInList: isLocked, getClip, getClipSize
    std::int32_t weaponLimit() final;                                     // getWeaponLimitedTo(-1)

  private:
    RetailWeaponManager &weaponManager;
};

// The SaveGame::LoadAndApply 0x34425d weapon calls over the native manager.
class RetailWeaponSaveTarget : public RetailSaveTarget {
  public:
    explicit RetailWeaponSaveTarget(RetailWeaponManager &manager) : weaponManager(manager) {}
    void lockAllWeapons() final;
    // getWeaponInList(id, context), setClip, setClipSize, then unlock when the block is unlocked.
    void restoreWeapon(std::int32_t id, std::int32_t context, std::int32_t clip, std::int32_t clipSize, bool unlock) final;
    void setAmmo(std::int32_t type, std::int32_t count, std::int32_t context) final;
    void limitToWeapon(std::int32_t id) final; // limitToWeapon(id, -1)

  private:
    RetailWeaponManager &weaponManager;
};
