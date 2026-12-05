#pragma once

// OG-196 (HOST_INVENTORY.md cluster K45): the Vehicle PhysicAttributes and the GS3DStuff vehicle
// step, the production part of the world hosts that owns
//
//   * RetailWorldVehiclePhysicAttributes, a Vehicle's `new PhysicAttributes(5, body)` (CreateBody
//     0x30fac9, Vehicle +24): the shared terrain owner RetailHeightController (5 PhysicInfo slots,
//     the supplied body) composed with the PhysicAttributes jump state RetailJumpController
//     (retail_jump.h) over the Vehicle's own Box2DUserInfo owner. Every RetailVehiclePhysicAttributes
//     method is a live read / write of those two objects; there is no second copy of the state;
//   * RetailWorldVehicleAttributes, the RetailVehicleHost::createPhysicAttributes answer, the K09
//     (RetailVehicleAttributeControllers) and K21 (RetailWorldAiVehicleAttributes) height-owner
//     lookup, and ContactFilter::ShouldCollide's PhysicAttributes::SetCurrentJumpShape 0x31ccf1 for
//     a Vehicle owner;
//   * RetailWorldEligibleVehicles, GS3DStuff::update's function-local `std::vector<Vehicle*>`
//     (.bss 0x4b6a80) as the RetailWorldVehicles of RetailWorldUpdate (retail_world.h): Vehicle
//     vt+0x6c Update(int) 0x313b01, UpdatePhysic(float) 0x30d6c9 and stepPhysic() 0x3116dd.
//
// See VEHICLE.md "OG-196".

#include "retail_height.h"
#include "retail_jump.h"
#include "retail_vehicle.h"
#include "retail_world.h"
#include "world_host_ai.h"
#include "world_host_vehicle_physics.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

class RetailWorldVehiclePhysicAttributes;

// The live Vehicle PhysicAttributes by their Vehicle's Box2DUserInfo owner identity (the record the
// ContactFilter hands SetCurrentJumpShape). Shared by the host and every attributes object it built,
// so either may go first.
struct RetailWorldVehicleAttributeOwners {
    std::unordered_map<const RetailPhysicsOwnerState *, RetailWorldVehiclePhysicAttributes *> live;
};

// PhysicAttributes(int count, b2Body *body) 0x31b29d of a Vehicle. Construction order: the jump
// state (+52..+116: zero quad and centre, byte112 disabled, the owner's live counter +116 zeroed)
// and then the terrain controller, which takes the first free s_PoolID entry (+0 index), keeps the
// supplied body (+4) and builds `count` PhysicInfo slots (+8 / +12). Native adaptation: s_PoolID is
// the shared RetailHeightTerrain context's pool (one per world), so construction needs that terrain.
class RetailWorldVehiclePhysicAttributes final : public RetailVehiclePhysicAttributes {
  public:
    RetailWorldVehiclePhysicAttributes(RetailHeightTerrain &, b2World &, std::size_t count, b2Body &,
                                       RetailPhysicsOwnerState &owner,
                                       std::shared_ptr<RetailWorldVehicleAttributeOwners> registry = nullptr);
    ~RetailWorldVehiclePhysicAttributes() override;
    RetailWorldVehiclePhysicAttributes(const RetailWorldVehiclePhysicAttributes &) = delete;
    RetailWorldVehiclePhysicAttributes &operator=(const RetailWorldVehiclePhysicAttributes &) = delete;

    // info[slot].unknown0 (PhysicInfo +0x00 ldrh): the selected triangle's mesh buffer, which is
    // its PhysicAttributes::MATERIAL_TYPE_* value.
    std::uint16_t materialType(std::size_t slot) override;
    bool hasHeightmap(std::size_t slot) override;          // info[slot] +0x04 node != NULL
    RetailVehiclePoint normal(std::size_t slot) override;  // info[slot] +0x30..+0x38 (vector48)
    // GetHeight 0x31ff49 (the ordinary core, then the jump composition) / GetHeightFrom 0x320041.
    float height(const RetailVehiclePoint &, std::size_t slot, bool detailed) override;
    float heightFrom(std::size_t source, const RetailVehiclePoint &, std::size_t target) override;
    bool isPositionOnJump(const RetailVehiclePoint &) override; // IsPositionOnJump 0x31a67d
    std::int32_t jumpFlags() override;                          // ldrb +0x71 (UpdatePhysic 0x30f588)
    void setIsOnGround(std::size_t slot, bool) override;        // SetIsOnGround 0x319889
    std::int32_t index() override;                              // getIndex: +0 (s_PoolID entry)
    bool infoFlag84(std::size_t slot) override;                 // info[slot] +0x54 ldrb
    void setInfoFlag84(std::size_t slot, bool) override;        // info[slot] +0x54 strb

    RetailHeightController &heightController() { return height_; }
    RetailJumpController &jumpController() { return jump_; }
    b2Body &body() const { return supplied; }
    RetailPhysicsOwnerState &owner() const { return ownerState; }

  private:
    b2Body &supplied;
    RetailPhysicsOwnerState &ownerState;
    std::shared_ptr<RetailWorldVehicleAttributeOwners> registry;
    RetailJumpController jump_;
    RetailHeightController height_;
};

struct RetailWorldVehicleAttributesOwners {
    // PhysicAttributes::s_heightmap / s_PoolID: the session's terrain context (step 6
    // CreateNeighborTris / LoadArrays); NULL before it exists.
    std::function<RetailHeightTerrain *()> terrain;
    b2World &world; // PhysicAttributes::s_world
};

class RetailWorldVehicleAttributes final : public RetailVehicleAttributeControllers,
                                           public RetailWorldAiVehicleAttributes {
  public:
    explicit RetailWorldVehicleAttributes(const RetailWorldVehicleAttributesOwners &);
    RetailWorldVehicleAttributes(const RetailWorldVehicleAttributes &) = delete;
    RetailWorldVehicleAttributes &operator=(const RetailWorldVehicleAttributes &) = delete;

    // RetailVehicleHost::createPhysicAttributes: Vehicle::CreateBody 0x30fac9's
    // `new PhysicAttributes(count, body)` over this world's terrain, with the Vehicle's Box2DUserInfo
    // owner as its jump-state owner. Before the terrain exists this throws (native adaptation above).
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &, int count, b2Body &);
    // The terrain controller of a Vehicle +24 built here (K09 setSpeed / Init / GetHeight, K21
    // GetNextRandomPos). Attributes of any other origin throw.
    RetailHeightController &heightController(RetailVehiclePhysicAttributes &) override;
    // ContactFilter::ShouldCollide's jump-surface branch: owner->+24->SetCurrentJumpShape(shape)
    // 0x31ccf1 when `owner` is a live Vehicle's Box2DUserInfo owner built here (true); false for any
    // other owner, whose PhysicAttributes are not this host's.
    bool setCurrentJumpShape(RetailPhysicsOwnerState &owner, b2Shape &surface);
    std::size_t liveAttributes() const { return registry->live.size(); }

  private:
    RetailWorldVehicleAttributesOwners o;
    std::shared_ptr<RetailWorldVehicleAttributeOwners> registry;
};

// GS3DStuff::update 0x2e078d's eligible vehicle vector (the function-local static at .bss 0x4b6a80,
// guard 0x4b6a6c). The GameObjectManager pass that fills it (0x2e086e..0x2e0b8e: GetFirst(0),
// checkForDespawn 0x2dd0c1, then for an object with a scene node (+0x10) whose vt+0x48 answers true,
// a s_type[metatype] == 3 object is appended, any other gets vt+0x6c Update) is ported (OG-250:
// RetailGS3DStuff::update, retail_state_machine.cpp); the world session's GameStateHost calls the two
// vector operations here (OG-254: comment updated). Entries are the Vehicles' shared identities
// (the GameObjectManager owns them); an entry whose Vehicle died throws at its next use (the
// original's Vehicle* would dangle).
class RetailWorldEligibleVehicles final : public RetailWorldVehicles {
  public:
    void clear();                    // 0x2e084e..0x2e085a: `if (begin != end) end = begin` (r6 + r8)
    void append(RetailVehicle &);    // 0x2e0b5c..0x2e0b70: push_back (the s_type == 3 branch)
    std::size_t size() const override;
    // vt+0x6c LevelObject::Update(int) of entry `index` (Vehicle::Update 0x313b01), 0x2e08f0..0x2e08fa.
    void updateFrame(std::size_t index, std::int32_t elapsedMs) override;
    // Vehicle::UpdatePhysic(float) 0x30d6c9, 0x2e0936..0x2e093c.
    void updatePhysics(std::size_t index, float seconds) override;
    // Vehicle::stepPhysic() 0x3116dd, 0x2e0972..0x2e0976.
    void synchronizePhysics(std::size_t index) override;
    RetailVehicle &at(std::size_t index) const;

  private:
    struct Entry {
        RetailVehicle *vehicle;
        std::weak_ptr<RetailLevelObject> identity;
    };
    std::vector<Entry> entries;
};
