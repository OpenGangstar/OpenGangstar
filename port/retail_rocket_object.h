#pragma once

// The canonical Rocket LevelObject (OG-156): Rocket.cpp's Rocket(int)0x32fd91 and
// Rocket::Load(const Structs::Rocket&)0x32fb19 over ONE RetailLevelObject that owns the
// OG-143 RetailRocket (launch / Update / explode / ~Rocket). The LevelObject parts the
// rocket reads (GetPosition, SetPosition, GetRight, flags4, GameObjectManager::Add) are the
// object's own; every unported callee is a required RetailRocketObjectHost method named
// after its original call, with no default. See WORLD_LOAD.md, "Canonical creators".

#include "retail_level_object.h"
#include "retail_weapon_effects.h"

#include <cstdint>
#include <memory>

struct RetailRocketRecord;
class RetailCharacter;
class RetailRocketObject;
class RetailWeapon;

class RetailRocketObjectHost {
  public:
    virtual ~RetailRocketObjectHost() = default;
    // Rocket(int): PlayerTest::GetPlayer0x300dc9; the owner is player+4 (its Character
    // base), or NULL when there is no Player.
    virtual RetailCharacter *rocketOwner() = 0;
    // Rocket::Load: `new PhysicAttributes(1, NULL)`0x31b29d, stored at +24.
    virtual std::unique_ptr<RetailLevelObjectPhysics> createPhysicAttributes(RetailRocketObject &) = 0;
    // ISceneNode::getSceneNodeFromUID0x273021(weapon scene (+16), "rocket_dummy_gun-node").
    virtual const void *weaponNodeFromUID(RetailWeapon &, const char *uid) = 0;
    // With that node: node vt+0x6c addChild(rocket scene), the scene's grab(), then the rocket
    // scene vt+0x50 setVisible(true).
    virtual void attachToWeaponNode(RetailRocketObject &, const void *node) = 0;
    // PhysicAttributes::SetPhysicInfo0x31eb15(+24, owner +24 ->+8 PhysicInfo, 0) (Load and launch).
    virtual void setPhysicInfoFromOwner(RetailRocketObject &, RetailCharacter &owner) = 0;
    // The RetailRocketHost scene / physics / sound callees (retail_weapon_effects.h).
    virtual void reparentToRootKeepingTransform(RetailRocketObject &) = 0;
    virtual void setRotation(RetailRocketObject &, const RetailActorHeadingQuaternion &) = 0; // scene setRotation
    virtual void updateAbsolutePosition(RetailRocketObject &, bool) = 0;
    virtual void setVisible(RetailRocketObject &, bool) = 0;
    virtual std::int32_t physicsIndex(RetailRocketObject &) = 0;                 // PhysicAttributes::getIndex
    virtual void setIsOnGround(RetailRocketObject &, std::int32_t slot, bool) = 0; // PhysicAttributes::SetIsOnGround
    virtual float groundHeight(RetailRocketObject &, const RetailEffectPoint &) = 0; // GetHeight0x31ff49(p, 0, false)
    virtual RetailPhysicsBodyData *rocketBodyData(RetailRocketObject &) = 0;     // new PhysicsBodyData(this, FindAMesh)
    virtual void ownerRocketLaunched(RetailCharacter &owner) = 0;               // Character::onRocketLaunched
    virtual void playSound(RetailRocketObject &, std::int32_t id) = 0;          // SoundManager playEx
};

// Genuine owners borrowed by every Rocket; all outlive it.
struct RetailRocketObjectWorld {
    RetailLevelObjectWorld &level;
    RetailLevelObjectFactory &gameFactory; // CGameFactory::getInstance0x2db9a9
    b2World &physics;                      // PhysicAttributes::s_world
    RetailExplosionGlobals &explosion;     // Explosion::s_explosion / s_cameraShakeTimer
    RetailExplosionHost &explosionHost;
    RetailRocketObjectHost &host;
};

class RetailRocketObject final : public RetailLevelObject {
  public:
    // Rocket(int)0x32fd91: LevelObject ctor, body (+52) / weapon (+56) NULL, owner (+60) =
    // GetPlayer() ? GetPlayer()+4 : NULL, +88 = 0, +92 / +93 false, +96..+116 zero, then
    // Explosion::loadExplosion (the RetailRocket ctor).
    explicit RetailRocketObject(RetailRocketObjectWorld &);
    // ~Rocket D2 0x32fd15 (~RetailRocket), then ~LevelObject.
    ~RetailRocketObject() override;

    // Rocket::Load0x32fb19: LevelObject::Load with CGameFactory::getInstance; delete[] name;
    // name = 0; the six value words (RetailRocketValues::fromRecord); +24 = new
    // PhysicAttributes(1, NULL); weapon = owner vt+0xd8 getWeapon (a NULL owner or weapon is
    // the original NULL dereference and throws); a weapon whose getWeaponType is not 7 is
    // dropped (+56 = NULL); otherwise, when its scene has "rocket_dummy_gun-node", the rocket
    // scene is attached there and SetPhysicInfo copies the owner's PhysicInfo.
    void load(RetailRocketRecord);

    void update(std::int32_t elapsed) override; // vt+0x6c Rocket::Update0x32fde9
    void launch(RetailEffectPoint direction);   // Rocket::launch0x330015
    void explode(bool drawEffect);              // Rocket::explode0x32fbd5

    RetailRocket &rocket() { return state; }
    const RetailRocket &rocket() const { return state; }
    // +60. NULL when there was no Player, and (OG-665) once the owner is gone.
    RetailCharacter *owner() const { return ownerLife.expired() ? nullptr : ownerCharacter; }
    RetailWeapon *weapon() const { return heldWeapon; }       // +56

  private:
    class Bridge;
    template <class F> void synced(F &&);
    RetailRocketObjectWorld &rocketOwners;
    RetailCharacter *ownerCharacter;      // +60 (initialised before the RetailRocket: ctor order)
    std::weak_ptr<RetailLevelObject> ownerLife; // OG-665: whether +60 still names a live Character
    RetailWeapon *heldWeapon = nullptr;   // +56
    std::unique_ptr<Bridge> bridge;       // RetailRocketHost over this object
    std::uint32_t flagsMirror = 0;        // LevelObject+4 while a RetailRocket call runs
    RetailRocket state;
};
