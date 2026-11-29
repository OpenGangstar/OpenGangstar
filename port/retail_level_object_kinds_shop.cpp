// Shop::Update 0x305f5d and Shop::trigger 0x305e29 over the OG-130 functions
// (retail_menu.h), kept in their own translation unit next to the other kinds.
#include "retail_level_object_kinds.h"

#include "retail_menu.h"

#include <stdexcept>

class RetailShopBridge final : public RetailShopHost {
  public:
    explicit RetailShopBridge(RetailShopObject &o) : object(o), host(o.kinds().host) {
        const auto meta = o.metatype();
        // Checked: shopId is written only by Load of metatypes 31 / 33, and only they read it.
        if (!o.shopId && (meta == retailShopCarRentalMetatype || meta == retailShopWeaponMetatype))
            throw std::logic_error("Shop id read before Shop::Load wrote it (original uninitialized +0x64).");
        state.flags = o.flags();
        state.radius = o.radius();
        state.id = o.shopId.value_or(0);
        state.triggered = o.triggerActive;
    }
    RetailShop state;
    void finish() { object.triggerActive = state.triggered; }

    void checkpointUpdate(int32_t elapsed) override {
        object.RetailCheckpointObject::update(elapsed);
        state.flags = object.flags();
    }
    int32_t metatype() override { return object.metatype(); }
    RetailMapVector shopPosition() override { return vector(object.getPosition()); }
    bool playerClosestShopIsThis() override { return host.playerClosestShopIs(object); }
    RetailMapVector playerPosition() override { return vector(host.playerPosition()); }
    void setClosestShop() override { host.setClosestShop(object); }
    uint32_t playerFlags() override { return host.playerFlags(); }
    bool playerDriving() override { return host.playerDriving(); }
    bool playerHasVehicle() override { return host.playerHasVehicle(); }
    RetailMapVector vehiclePosition() override { return vector(host.vehiclePosition()); }
    int32_t vehicleHealth() override { return host.vehicleHealth(); }
    int32_t vehicleMaxHealth() override { return host.vehicleMaxHealth(); }
    int32_t vehicleRepairPrice() override { return host.vehicleRepairPrice(); }
    bool richAsCroesus() override { return host.richAsCroesus(); }
    int32_t playerCash() override { return host.playerCash(); }
    void setRepairCost(int32_t cost) override { host.setRepairCost(cost); }
    void pushCarRentalMenu() override { host.pushCarRentalMenu(); }
    void pushWeaponShopMenu() override { host.pushWeaponShopMenu(); }
    void pushCarRepairMenu() override { host.pushCarRepairMenu(); }
    void recordShopCarRental(int32_t id) override { host.recordShopCarRental(id); }
    void recordShopWeapon(int32_t id) override { host.recordShopWeapon(id); }
    void scriptMessage(int32_t id) override { host.scriptMessage(id); }

  private:
    static RetailMapVector vector(const std::array<float, 3> &p) { return {p[0], p[1], p[2]}; }
    RetailShopObject &object;
    RetailLevelObjectKindsHost &host;
};

void RetailShopObject::update(std::int32_t elapsed) {
    RetailShopBridge bridge(*this);
    retailShopUpdate(bridge.state, bridge, elapsed);
    bridge.finish();
}

void RetailShopObject::trigger(bool value) {
    RetailShopBridge bridge(*this);
    retailShopTrigger(bridge.state, bridge, value);
    bridge.finish();
}

