#include "world_host_rocket.h"

#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_character.h"
#include "retail_height.h"
#include "retail_mesh_collision.h"
#include "retail_player_object.h"
#include "retail_weapon_manager.h"
#include "world_host_sound.h"
#include "world_host_weapon.h"

#include <string>
#include <utility>

namespace {
[[noreturn]] void refuse(const std::string &what) { throw RetailWeaponEffectError(what); }

RetailActorScene &scene(RetailRocketObject &rocket, const char *call) {
    auto *s = rocket.sceneNode();
    if (!s)
        refuse(std::string(call) + " of the Rocket's NULL scene node (+16) (original NULL dereference).");
    return *s;
}

// The PhysicsBodyData +4 node read of the live contact filter: FindAMesh's node, whose
// getTransformedBoundingBox (vt+0x34) the filter calls. The node is an authored node of the Rocket's
// own scene, which outlives the Rocket's body (~Rocket destroys the body before ~LevelObject drops it).
class RocketMeshReads final : public RetailPhysicsNodeReads {
  public:
    RocketMeshReads(const RetailPhysicsOwnerState &owner, RetailActorSceneNode &mesh) : owner(owner), mesh(mesh) {}
    const RetailPhysicsOwnerState &ownerIdentity() const override { return owner; }
    RetailPhysicsZBounds transformedBoundingBoxCm() const override {
        const auto &box = mesh.transformedBoundingBox();
        return {box[0][2], box[1][2]};
    }
    // OG-352: LevelObject::CastRay 0x3179d5 detailed over the same FindAMesh node.
    bool castRayDetailedMesh(const RetailHeightPoint &start, const RetailHeightPoint &end) const override {
        return retailActorNodeCastRayMesh(mesh, start, end);
    }

  private:
    const RetailPhysicsOwnerState &owner;
    RetailActorSceneNode &mesh;
};
} // namespace

std::uint32_t retailCharacterOnRocketLaunched(std::uint32_t flags) {
    // 0x2f1d7a: ldr [r0, #0xec]; ands 0xefffffff; orrs 0x80 << 22; str.
    return (flags & 0xefffffffu) | 0x20000000u;
}

// ---------------------------------------------------------------- PhysicAttributes(1, NULL)
RetailWorldRocketPhysics::RetailWorldRocketPhysics(RetailWorldRocketHost &h, RetailRocketObject &r,
                                                   RetailHeightTerrain &terrain, b2World &world)
    : host(h), rocket(r), controller(std::make_unique<RetailHeightController>(terrain, world, 1, nullptr, nullptr)) {
    host.owners[&identity] = &rocket;
}

RetailWorldRocketPhysics::~RetailWorldRocketPhysics() { host.owners.erase(&identity); }

// ---------------------------------------------------------------- RetailRocketObjectHost
RetailWorldRocketHost::RetailWorldRocketHost(const RetailWorldRocketOwners &owners) : o(owners) {}

RetailWorldRocketHost::~RetailWorldRocketHost() = default;

RetailRocketObject *RetailWorldRocketHost::rocketOfOwner(const RetailPhysicsOwnerState &owner) const {
    const auto found = owners.find(&owner);
    return found == owners.end() ? nullptr : found->second;
}

RetailWorldRocketPhysics &RetailWorldRocketHost::physics(RetailRocketObject &rocket, const char *call) {
    auto *attributes = rocket.physics();
    if (!attributes)
        refuse(std::string(call) + " of the Rocket's NULL PhysicAttributes (+24) (original NULL dereference).");
    auto *own = dynamic_cast<RetailWorldRocketPhysics *>(attributes);
    if (!own || &own->rocket != &rocket || &own->host != this)
        refuse(std::string(call) + ": the Rocket's PhysicAttributes is not this host's new PhysicAttributes(1, NULL).");
    return *own;
}

RetailCharacter *RetailWorldRocketHost::rocketOwner() {
    // Rocket(int) 0x32fd91: GetPlayer() ? GetPlayer() + 4 : NULL (the PlayerTest's Character base).
    auto *player = o.player();
    return player ? static_cast<RetailCharacter *>(player) : nullptr;
}

std::unique_ptr<RetailLevelObjectPhysics> RetailWorldRocketHost::createPhysicAttributes(RetailRocketObject &rocket) {
    auto *terrain = o.terrain();
    if (!terrain)
        refuse("new PhysicAttributes(1, NULL) 0x31b29d before LoadArrays (step 6): PhysicAttributes has no arrays.");
    return std::make_unique<RetailWorldRocketPhysics>(*this, rocket, *terrain, o.world);
}

const void *RetailWorldRocketHost::weaponNodeFromUID(RetailWeapon &weapon, const char *uid) {
    // Rocket::Load 0x32fb86: weapon (+0x38) +0x10, the Weapon's LevelObject scene. The weapon is the
    // owner's getWeapon (vt+0xd8): PlayerTest::getWeapon 0x301745, the WeaponManager's current weapon.
    auto *player = o.player();
    if (!player)
        refuse("Rocket::Load getSceneNodeFromUID: no Player (step 9) owns the weapon.");
    auto *state = player->currentWeapon();
    if (!state || !state->loaded() || &state->weapon() != &weapon)
        refuse("Rocket::Load getSceneNodeFromUID: the weapon is not the Player's current WeaponManager weapon.");
    return o.weaponScenes.sceneNodeFromUid(state->self().sceneNode(), uid ? uid : "");
}

void RetailWorldRocketHost::attachToWeaponNode(RetailRocketObject &rocket, const void *node) {
    auto &self = scene(rocket, "ISceneNode::addChild 0x273479");
    auto &attributes = physics(rocket, "Rocket::Load");
    // 0x32fb96: node vt+0x6c addChild(sceneNode): the nested scene edge under the weapon's node.
    o.weaponScenes.addChild(const_cast<void *>(node), &self);
    // 0x32fb9e..0x32fbae: ++references of the scene (an extra grab the original never drops).
    auto reference = RetailActorGraph::edgeReference(self.root());
    if (!reference)
        refuse("Rocket::Load grab: the Rocket scene holds no addChild edge after addChild.");
    attributes.grab = std::make_unique<RetailActorGraphReference>(std::move(reference));
    // 0x32fbb0: sceneNode vt+0x50 setVisible(true).
    self.root().setVisible(true);
}

void RetailWorldRocketHost::copyPhysicInfo(RetailRocketObject &rocket, const RetailHeightController &owner) {
    auto &attributes = physics(rocket, "PhysicAttributes::SetPhysicInfo 0x31eb15").attributes();
    if (&attributes.terrainContext() != &owner.terrainContext() || &attributes.physicsWorld() != &owner.physicsWorld())
        refuse("PhysicAttributes::SetPhysicInfo 0x31eb15: the owner's PhysicAttributes is of another world.");
    attributes.setPhysicInfo(owner.state(0), 0);
}

void RetailWorldRocketHost::setPhysicInfoFromOwner(RetailRocketObject &rocket, RetailCharacter &owner) {
    // 0x32fbb8 / 0x33003c: SetPhysicInfo(*(owner +24)->+8, 0): the owner's PhysicInfo[0].
    auto *attributes = owner.characterPhysics();
    if (!attributes)
        refuse("PhysicAttributes::SetPhysicInfo 0x31eb15: the owner's NULL PhysicAttributes (+24) (original NULL "
               "dereference).");
    copyPhysicInfo(rocket, attributes->actor().heightController());
}

void RetailWorldRocketHost::reparentToRootKeepingTransform(RetailRocketObject &rocket) {
    auto &self = scene(rocket, "ISceneNode::getAbsoluteTransformation (vt+0x38)");
    // 0x33006a..0x33007c: matrix4(getAbsoluteTransformation(), EM4CONST_COPY) 0x1ceb29: the cached
    // absolute matrix as it stands (no update).
    const RetailSceneMatrix absolute = self.root().absolute();
    // 0x33007e..0x330098: Application device getSceneManager (vt+0x24) ->getRootSceneNode (vt+0x94)
    // ->addChild(sceneNode) (vt+0x6c): grab, remove() from rocket_dummy_gun-node, append at the root.
    o.weaponScenes.addToRoot(&self);
    // 0x33009a..0x3300a2: sceneNode vt+0x44 setRelativeTransformation(copy) 0x274185.
    self.root().setRelativeTransformation(absolute);
}

void RetailWorldRocketHost::setRotation(RetailRocketObject &rocket, const RetailActorHeadingQuaternion &q) {
    scene(rocket, "ISceneNode::setRotation (vt+0xac)").root().setRotation(q);
}

void RetailWorldRocketHost::updateAbsolutePosition(RetailRocketObject &rocket, bool recursive) {
    scene(rocket, "ISceneNode::updateAbsolutePosition (vt+0xd0)").root().updateAbsolutePosition(recursive);
}

void RetailWorldRocketHost::setVisible(RetailRocketObject &rocket, bool visible) {
    scene(rocket, "ISceneNode::setVisible (vt+0x50)").root().setVisible(visible);
}

std::int32_t RetailWorldRocketHost::physicsIndex(RetailRocketObject &rocket) {
    // 0x3301fa: ldr [+24]; ldr [+0] (the s_PoolID entry); the group index is that + 1.
    return physics(rocket, "PhysicAttributes::getIndex").attributes().groupIndex() - 1;
}

void RetailWorldRocketHost::setIsOnGround(RetailRocketObject &rocket, std::int32_t slot, bool value) {
    auto &attributes = physics(rocket, "PhysicAttributes::SetIsOnGround 0x319889").attributes();
    if (slot != 0)
        refuse("PhysicAttributes::SetIsOnGround 0x319889: slot " + std::to_string(slot) +
               " of a one-slot PhysicAttributes(1, NULL).");
    attributes.setGroundState(0, value);
}

float RetailWorldRocketHost::groundHeight(RetailRocketObject &rocket, const RetailEffectPoint &position) {
    // Rocket::Update 0x32fde9: GetHeight(GetPosition(), 0, false).
    return physics(rocket, "PhysicAttributes::GetHeight 0x31ff49").attributes().height(position, 0, false);
}

RetailPhysicsBodyData *RetailWorldRocketHost::rocketBodyData(RetailRocketObject &rocket) {
    auto &self = scene(rocket, "GS3DStuff::FindAMesh 0x2dc175");
    auto &attributes = physics(rocket, "Rocket::launch PhysicsBodyData");
    if (attributes.record)
        refuse("Rocket::launch of a launched Rocket: the original leaks its first body and PhysicsBodyData "
               "(unported).");
    // PhysicsBodyData +0 is the Rocket: its identity carries LevelObject::s_type[objectType] (+36), the
    // category the contact filter and listener read.
    attributes.identity.levelCategory = o.tables.category[rocket.cachedMetatype()];
    auto *mesh = self.root().findMesh(); // GS3DStuff::FindAMesh 0x2dc175
    auto data = std::make_unique<RetailPhysicsBodyData>(
        RetailPhysicsBodyData{&attributes.identity, std::nullopt, {0.f, 0.f, 0.f, 0.f}, false});
    if (mesh)
        data->liveNode = std::make_shared<RocketMeshReads>(attributes.identity, *mesh);
    attributes.record = std::move(data);
    return attributes.record.get();
}

void RetailWorldRocketHost::ownerRocketLaunched(RetailCharacter &owner) {
    auto &flags = owner.movementState().movementFlags; // Character +236
    flags = retailCharacterOnRocketLaunched(flags);
}

void RetailWorldRocketHost::playSound(RetailRocketObject &, std::int32_t id) { o.sound.rocketObjectPlaySound(id); }
