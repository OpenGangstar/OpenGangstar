#include "retail_rocket_object.h"

#include "retail_character.h"
#include "retail_game_object_manager.h"
#include "retail_weapon.h"

#include <stdexcept>
#include <utility>

// RetailRocketHost over one Rocket: the LevelObject parts are the object's own, the rest
// is the required RetailRocketObjectHost.
class RetailRocketObject::Bridge final : public RetailRocketHost {
  public:
    explicit Bridge(RetailRocketObject &o) : object(o) {}
    RetailEffectObject rocketObject() override { return &object; }
    RetailEffectPoint rocketPosition() override { return object.getPosition(); }          // LevelObject::GetPosition
    void rocketSetPosition(const RetailEffectPoint &p) override { object.setPosition(p); } // LevelObject::SetPosition
    RetailEffectPoint rocketRight() override { return object.getRight(); }                 // LevelObject::GetRight0x317855
    std::uint32_t &rocketFlags4() override { return object.flagsMirror; }
    void reparentToRootKeepingTransform() override { host().reparentToRootKeepingTransform(object); }
    void setRotation(const RetailActorHeadingQuaternion &q) override { host().setRotation(object, q); }
    void updateAbsolutePosition(bool value) override { host().updateAbsolutePosition(object, value); }
    void setVisible(bool value) override { host().setVisible(object, value); }
    void copyOwnerPhysicInfo() override { host().setPhysicInfoFromOwner(object, owner()); }
    std::int32_t physicsIndex() override { return host().physicsIndex(object); }
    void setIsOnGround(std::int32_t slot, bool value) override { host().setIsOnGround(object, slot, value); }
    float groundHeight(const RetailEffectPoint &p) override { return host().groundHeight(object, p); }
    RetailPhysicsBodyData *rocketBodyData() override { return host().rocketBodyData(object); }
    void gomAdd() override { object.world().gom.add(object, 0); } // GameObjectManager::Add(this, 0)
    void ownerRocketLaunched() override {
        // OG-665: ~Rocket after its owner. In the original a listed Rocket dies in GameObjectManager::Clear, before
        // `delete playerTest`, and the D2 of a Rocket in no list never runs. Natively the manager frees that one too (a
        // launch that failed before GameObjectManager::Add leaves it), after the Player. The call only sets a flag bit
        // in the owner's flags (+0xec), and that word is gone.
        if (object.state.destructionBegun() && object.ownerCharacter && object.ownerLife.expired())
            return;
        host().ownerRocketLaunched(owner());
    }
    void playSound(std::int32_t id) override { host().playSound(object, id); }

  private:
    RetailRocketObjectHost &host() { return object.rocketOwners.host; }
    RetailCharacter &owner() {
        if (!object.ownerCharacter)
            throw RetailWeaponEffectError("Rocket without an owner (original NULL +60 dereference).");
        if (object.ownerLife.expired())
            throw RetailWeaponEffectError("Rocket owner (+60) was destroyed (original dangling pointer).");
        return *object.ownerCharacter;
    }
    RetailRocketObject &object;
};

RetailRocketObject::RetailRocketObject(RetailRocketObjectWorld &world)
    : RetailLevelObject(world.level), rocketOwners(world), ownerCharacter(world.host.rocketOwner()),
      bridge(std::make_unique<Bridge>(*this)),
      state(world.physics, *bridge, world.explosion, world.explosionHost, RetailRocketValues{}) {
    if (!ownerCharacter)
        return;
    ownerLife = ownerCharacter->weak_from_this();
    if (ownerLife.expired())
        throw std::logic_error("RetailRocketObject: the owner's lifetime is not shared, so it cannot be followed.");
}

RetailRocketObject::~RetailRocketObject() = default;

// LevelObject+4 is observed through RetailRocketHost::rocketFlags4 as one word: the object's
// flags are copied in before a RetailRocket call and written back after it.
template <class F> void RetailRocketObject::synced(F &&f) {
    flagsMirror = flags();
    try {
        f();
    } catch (...) {
        setFlags(flagsMirror);
        throw;
    }
    setFlags(flagsMirror);
}

void RetailRocketObject::load(RetailRocketRecord record) {
    const auto values = RetailRocketValues::fromRecord(record);
    RetailLevelObject::load(std::move(record.basic), rocketOwners.gameFactory); // CGameFactory::getInstance
    releaseName();                                                             // delete[] +28; +28 = 0
    state.load(values);                                                        // +64..+84
    adoptPhysics(rocketOwners.host.createPhysicAttributes(*this));            // +24 = new PhysicAttributes(1, 0)
    if (!owner())
        throw RetailWeaponEffectError("Rocket::Load without an owner (original NULL +60 dereference).");
    heldWeapon = ownerCharacter->getWeapon(); // owner vt+0xd8
    if (!heldWeapon)
        throw RetailWeaponEffectError("Rocket::Load owner without a weapon (original NULL getWeaponType).");
    if (heldWeapon->weaponType() != 7) { // Weapon::getWeaponType0x330355
        heldWeapon = nullptr;
        return;
    }
    const void *node = rocketOwners.host.weaponNodeFromUID(*heldWeapon, "rocket_dummy_gun-node");
    if (!node)
        return;
    if (!sceneNode())
        throw RetailWeaponEffectError("Rocket::Load without a scene (original NULL +16 dereference).");
    rocketOwners.host.attachToWeaponNode(*this, node);
    rocketOwners.host.setPhysicInfoFromOwner(*this, *ownerCharacter);
}

void RetailRocketObject::update(std::int32_t elapsed) {
    synced([&] { state.update(elapsed); });
}

void RetailRocketObject::launch(RetailEffectPoint direction) {
    synced([&] { state.launch(direction); });
}

void RetailRocketObject::explode(bool drawEffect) {
    synced([&] { state.explode(drawEffect); });
}
