#include "world_host_vehicle_physics.h"

#include "retail_actor_deformation.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_collada_animator.h"
#include "retail_character.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_scene.h"
#include "retail_scene_pool.h"
#include "retail_timeline.h"
#include "retail_trail.h"

#include <stdexcept>
#include <string>
#include <typeinfo>

// GS3DStuff::SetVisibility 0x2dc039: the node first, then getChildren() in list order (recursive).
void retailGs3dSetVisibility(RetailActorSceneNode &node, bool visible) {
    if (node.materialCount() != 0) // vt+0x98 ISceneNode::getMaterialCount
        node.setVisible(visible);   // vt+0x50 ISceneNode::setVisible
    for (auto *child : node.children())
        retailGs3dSetVisibility(*child, visible);
}

namespace {
// A grabbed light pool root (+832 + 4 * index, RetailVehiclePooledScene::lights); every caller
// dereferences it (only _resetLights tests its pairs first).
RetailActorSceneNode &lightNode(RetailVehicle &vehicle, std::size_t index, const char *caller) {
    auto *scene = vehicle.pooledScene().lights.at(index);
    if (!scene)
        throw std::logic_error(std::string(caller) + ": the light node +" + std::to_string(832 + 4 * index) +
                               " is NULL (the original dereferences it).");
    return scene->root();
}

// (*node->getAnimators().begin())->getTimelineCtrl() (vt+0x44): NULL is no timeline.
RetailTimeline *firstTimeline(RetailActorSceneNode &node) { return retailFirstAnimatorTimeline(node); }

// GS3DStuff::SetMaterialFlag(512, false), (2, false) and SetMaterialType(13) of one node.
void lightMaterial(RetailActorSceneNode &node) {
    setRetailActorMaterialFlag(node, 0x200, false);
    setRetailActorMaterialFlag(node, 2, false);
    setRetailActorMaterialType(node, 13);
}

[[noreturn]] void unported(const std::string &what) { throw std::logic_error("K09 (OG-197 open): " + what); }
} // namespace

RetailWorldVehiclePhysics::RetailWorldVehiclePhysics(const RetailWorldVehiclePhysicsOwners &owners) : o(owners) {
    if (!o.events || !o.trails || !o.timer || !o.player)
        throw std::invalid_argument("RetailWorldVehiclePhysics needs the EventManager, TrailMgr, device timer and "
                                    "Player owners.");
}

// ---------------------------------------------------------------- K22 spawn callees
void RetailWorldVehiclePhysics::clean(RetailVehicle &vehicle) {
    // 0x310ddc: AIManager::getInstance() (GOT+0x2730), then removeAI(this) 0x340671.
    auto &manager = o.ai.manager();
    manager.removeAI(o.ai.vehicle(vehicle));
    vehicle.clean();
}

void RetailWorldVehiclePhysics::setSpeed(RetailVehicle &vehicle) { vehicle.setSpeed(physicInfo(vehicle)); }

RetailHeightController &RetailWorldVehiclePhysics::physicInfo(RetailLevelObject &object) {
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object)) {
        auto *attributes = vehicle->physicAttributesObject();
        if (!attributes)
            throw std::logic_error("Vehicle PhysicAttributes +24 is NULL (before CreateBody or after clean); "
                                   "the original dereferences it.");
        return o.attributes.heightController(*attributes);
    }
    if (auto *character = dynamic_cast<RetailCharacter *>(&object)) {
        auto *physics = dynamic_cast<RetailCharacterPhysics *>(character->physics());
        if (!physics)
            throw std::logic_error("Character PhysicAttributes +24 is NULL; the original dereferences it.");
        return physics->actor().heightController();
    }
    throw std::logic_error(std::string("PhysicAttributes of ") + typeid(object).name() +
                           " (only a Vehicle or a Character has one here).");
}

void RetailWorldVehiclePhysics::init(RetailLevelObject &object, std::uint16_t material, std::uint16_t triangle,
                                     const RetailSpawnVector &position) {
    physicInfo(object).init(material, triangle, position);
}

float RetailWorldVehiclePhysics::height(RetailLevelObject &object, const RetailSpawnVector &position) {
    return physicInfo(object).height(position, 0, false); // GetHeight(p, 0, false) 0x31ff49
}

// ---------------------------------------------------------------- K09 RetailVehicleHost part
RetailActorSceneNode &RetailWorldVehiclePhysics::node(RetailVehicle &vehicle, RetailVehicleNode which,
                                                      const char *caller) {
    const auto &p = vehicle.pooledScene();
    const auto root = [](RetailActorScene *scene) { return scene ? &scene->root() : nullptr; };
    RetailActorSceneNode *result = nullptr;
    switch (which) {
    case RetailVehicleNode::scene: result = root(vehicle.sceneNode()); break;   // +16
    case RetailVehicleNode::shadow: result = p.shadow; break;                   // +672
    case RetailVehicleNode::interior: result = p.interior; break;               // +328
    case RetailVehicleNode::repairGlass: result = root(p.repairGlass); break;   // +816
    case RetailVehicleNode::repairLight: result = root(p.repairLight); break;   // +896
    case RetailVehicleNode::repairMaterial: result = p.repairMaterial; break;   // +416
    case RetailVehicleNode::skin: result = p.skin; break;                       // +324
    case RetailVehicleNode::siren: result = root(p.siren); break;               // +884
    }
    if (!result)
        throw std::logic_error(std::string(caller) + ": the vehicle node is NULL (the original dereferences it).");
    return *result;
}

RetailVehicle *RetailWorldVehiclePhysics::playerVehicle() {
    auto *player = o.player();
    if (!player)
        throw std::logic_error("PlayerTest::GetPlayer() is NULL: the original calls its vt+0x1c getVehicle.");
    const auto seat = player->getVehicle(); // PlayerTest::getVehicle 0x301231
    return seat ? &o.seats.vehicle(*seat) : nullptr;
}

bool RetailWorldVehiclePhysics::hasLightMounts(RetailVehicle &vehicle) {
    const auto &p = vehicle.pooledScene();
    return p.lightMountRear && p.lightMountFront;
}

std::array<RetailVehiclePoint, 2> RetailWorldVehiclePhysics::lightMountOffsets(RetailVehicle &vehicle) {
    const auto &p = vehicle.pooledScene();
    return {p.lightOffsetRear, p.lightOffsetFront};
}

void RetailWorldVehiclePhysics::toggleInterior(RetailVehicle &vehicle, bool visible) {
    node(vehicle, RetailVehicleNode::interior, "Vehicle::toggleInterior 0x307e2d").setVisible(visible); // vt+0x50
}

void RetailWorldVehiclePhysics::enableBackfaceCulling(RetailVehicle &vehicle, bool enabled) {
    auto *exterior = vehicle.pooledScene().exterior; // +692 car_body-node
    if (!exterior)
        throw std::logic_error("Vehicle::enableBackfaceCulling 0x308045: +692 is NULL (SetMaterialFlag dereferences it).");
    setRetailActorMaterialFlag(*exterior, 0x200, enabled); // GS3DStuff::SetMaterialFlag 0x2dc0ed(+692, 512, b)
}

void RetailWorldVehiclePhysics::setWheelsVisible(RetailVehicle &vehicle, bool visible) {
    // showWheels / hideWheels: SetVisibility(+676 + 4i, visible) for i = 0..3, no NULL tests.
    for (auto *wheel : vehicle.pooledScene().wheels) {
        if (!wheel)
            throw std::logic_error("Vehicle::showWheels / hideWheels: a wheel node is NULL (SetVisibility "
                                   "dereferences it).");
        retailGs3dSetVisibility(*wheel, visible);
    }
}

std::int32_t RetailWorldVehiclePhysics::lrand48() { return o.random.lrand48(); }

std::int32_t RetailWorldVehiclePhysics::carSoundMode(RetailVehicle &vehicle) { return vehicle.soundFeed().mode; }

std::uint32_t RetailWorldVehiclePhysics::realTime() { return o.timer().getRealTime(); }

void RetailWorldVehiclePhysics::vehicleDeactivated(RetailVehicle &vehicle) {
    // EvVehicleDeactivated {vtable 0x4ab2b8 + 8, id 0x15, vehicle} on the stack, then its D1.
    o.events().raise(RetailAiEvent(21, 0, &vehicle));
}

void RetailWorldVehiclePhysics::startCarSounds(RetailVehicle &vehicle) { vehicle.soundFeed().startDriving(); }

void RetailWorldVehiclePhysics::setNodeRotation(RetailVehicle &vehicle, RetailVehicleNode which,
                                                const RetailSceneQuaternion &rotation) {
    node(vehicle, which, "ISceneNode::setRotation 0x272a05").setRotation(rotation); // vt+0xac
}

RetailTrailManager &RetailWorldVehiclePhysics::trailManager() {
    auto *trails = o.trails();
    if (!trails)
        throw std::logic_error("GS3DStuff::GetTrailMgr 0x2daced before GS3DStuff::load created s_TrailMgr (NULL).");
    return *trails;
}

// ---------------------------------------------------------------- OG-197 continuation
void RetailWorldVehiclePhysics::resetLights(RetailVehicle &vehicle) {
    const auto &lights = vehicle.pooledScene().lights;
    for (std::size_t pair : {std::size_t{0}, std::size_t{2}}) {
        if (!lights[pair] || !lights[pair + 1]) // 0x308066 / 0x308070, 0x3080c8 / 0x3080d2
            continue;
        auto &a = lights[pair]->root(), &b = lights[pair + 1]->root();
        setRetailActorMaterialFlag(a, 0x200, false);
        setRetailActorMaterialFlag(b, 0x200, false);
        setRetailActorMaterialFlag(a, 2, false);
        setRetailActorMaterialFlag(b, 2, false);
        setRetailActorMaterialType(a, 13);
        setRetailActorMaterialType(b, 13);
        a.setVisible(false); // vt+0x50
        b.setVisible(false);
    }
}

float RetailWorldVehiclePhysics::rearDamage(RetailVehicle &vehicle) {
    if (!vehicle.hasDamageMorph())
        throw std::logic_error("UpdatePhysic 0x30e948: repairVisualState (+908) is NULL (the original dereferences it).");
    return vehicle.damageWeight(1); // +908 +0x3c entry +0x14
}

void RetailWorldVehiclePhysics::setLightMounts(RetailVehicle &vehicle, const RetailVehiclePoint &rear,
                                               const RetailVehiclePoint &front) {
    const auto &p = vehicle.pooledScene();
    if (!p.lightMountRear || !p.lightMountFront)
        throw std::logic_error("UpdatePhysic 0x30e9b6: a light mount (+848 / +852) is NULL (the original "
                               "dereferences it).");
    p.lightMountRear->setPosition(rear);   // 0x30e9be vt+0xb4
    p.lightMountFront->setPosition(front); // 0x30ea02 vt+0xb4
}

void RetailWorldVehiclePhysics::selectLights(RetailVehicle &vehicle, std::int32_t direction) {
    if (direction != 3 && direction != 1)
        throw std::invalid_argument("UpdatePhysic selects the lights only for +132 == 3 or 1.");
    const char *caller = direction == 3 ? "UpdatePhysic 0x30f904" : "UpdatePhysic 0x30f99c";
    const bool reverse = direction == 3;
    lightNode(vehicle, 0, caller).setVisible(!reverse);
    lightNode(vehicle, 1, caller).setVisible(!reverse);
    lightNode(vehicle, 2, caller).setVisible(reverse);
    lightNode(vehicle, 3, caller).setVisible(reverse);
    const std::size_t shown = reverse ? 2 : 0;
    auto *a = firstTimeline(lightNode(vehicle, shown, caller));
    auto *b = firstTimeline(lightNode(vehicle, shown + 1, caller));
    if (!a || !b)
        return;
    a->jumpTo(a->startTime()); // vt+0xc(+0x10)
    b->jumpTo(b->startTime());
    a->setScale(1.0f); // vt+0x48
    b->setScale(1.0f);
}

void RetailWorldVehiclePhysics::lightsOff(RetailVehicle &vehicle) {
    const char *caller = "UpdatePhysic 0x30ea3a";
    for (std::size_t i = 0; i < 4; ++i)
        lightNode(vehicle, i, caller).setVisible(false);
    RetailTimeline *t[4];
    for (std::size_t i = 0; i < 4; ++i)
        t[i] = firstTimeline(lightNode(vehicle, i, caller));
    if (!t[0] || !t[1] || !t[2] || !t[3])
        return;
    t[0]->jumpTo(t[0]->startTime());
    t[1]->jumpTo(t[1]->startTime());
    t[0]->setScale(0.0f);
    t[1]->setScale(0.0f);
    t[2]->jumpTo(t[0]->startTime()); // 0x30eb00: [r7 + 0x10], the first pair's start
    t[3]->jumpTo(t[1]->startTime()); // 0x30eb08: [r4 + 0x10]
    t[2]->setScale(0.0f);
    t[3]->setScale(0.0f);
}

void RetailWorldVehiclePhysics::siren(RetailVehicle &vehicle, bool on) {
    auto *scene = vehicle.pooledScene().siren;
    if (!scene)
        throw std::logic_error("UpdatePhysic's siren tail: +884 is NULL (the original dereferences it).");
    auto &node = scene->root();
    if (on) {
        if (node.visible()) // vt+0x4c getVisibility: *(+300) != 0
            return;
        lightMaterial(node);
        node.setVisible(true);
        if (auto *t = firstTimeline(node)) {
            t->setLoop(true); // vt+0x40
            t->jumpTo(t->startTime());
            t->setScale(1.0f);
        }
        return;
    }
    node.setVisible(false);
    if (auto *t = firstTimeline(node)) {
        t->setLoop(false);
        t->jumpTo(t->startTime());
        t->setScale(0.0f);
    }
}

void RetailWorldVehiclePhysics::enableSkinning(RetailVehicle &vehicle, bool enabled) {
    auto *skin = vehicle.pooledScene().skin; // +324
    if (!skin)
        return; // 0x30917a
    auto *mesh = skin->mesh(); // +0x14c
    if (!mesh)
        throw std::logic_error("CSkinnedMeshSceneNode::setIsSkinningEnabled 0x2b2575: the +0x14c mesh is NULL.");
    if (!mesh->skin())
        throw std::logic_error("CSkinnedMeshSceneNode::setIsSkinningEnabled 0x2b2575: the +0x14c mesh is not a "
                               "CColladaSkinnedMesh (its vt+0x38 is not resolved).");
    auto *scene = vehicle.sceneNode();
    const auto composition = scene ? scene->deformation() : nullptr;
    if (!composition)
        throw std::logic_error("CColladaSkinnedMesh::setIsSkinningEnabled 0x2b1111: the vehicle scene has no live "
                               "deformation composition (the skin's process owner).");
    composition->process(*mesh).setSkinningEnabled(enabled);
}

RetailPlayerObject &RetailWorldVehiclePhysics::requirePlayer(const char *caller) {
    auto *player = o.player();
    if (!player)
        throw std::logic_error(std::string(caller) + ": PlayerTest::GetPlayer() is NULL.");
    return *player;
}

const RetailVehicle *RetailWorldVehiclePhysics::playerMoveTarget() {
    auto *object = o.aiWorld.playerUnknown368(); // PlayerTest +368
    if (!object)
        return nullptr;
    auto *vehicle = dynamic_cast<const RetailVehicle *>(object);
    if (!vehicle)
        throw std::logic_error("PlayerTest +368 names an object that is not a Vehicle.");
    return vehicle;
}

void RetailWorldVehiclePhysics::playerLeaveDestroyedVehicle() {
    auto &player = requirePlayer("~Vehicle 0x311690");
    player.stopDriving(7, true);                  // 0x311696 PlayerTest::stopDriving 0x304701
    player.setVehicle(nullptr);                   // vt+0x10 PlayerTest::setVehicle(0)
    player.scriptState().nearVehicle.reset();     // +312 = 0
    player.setLastUsedVehicle(std::nullopt);      // 0x301ebd
}

void RetailWorldVehiclePhysics::playerStopMovingTo() {
    auto &player = requirePlayer("~Vehicle 0x311674");
    player.scriptState().moveToTarget.reset();    // initMoveTo(0) 0x300dc1: +368 = 0
    player.stopMoving(false);                     // 0x3019c9
    player.movementState().movementFlags &= ~0x1000u; // flags240 &= 0xffffefff
}

// ---- OG-252: the door rows are RetailVehicle's own words and bodies.
// repair 0x30b9a5's doorSoundSuppression (+904) = 2.
void RetailWorldVehiclePhysics::setDoorSoundSuppression(RetailVehicle &vehicle, std::int32_t value) {
    vehicle.setDoorSoundSuppression(value);
}

// Vehicle::isDoorOpened 0x307e59: !+1002 (left) / !+1003 (right).
bool RetailWorldVehiclePhysics::isDoorOpened(RetailVehicle &vehicle, bool left) { return vehicle.isDoorOpened(left); }

// leftDoorTransition +1004 / rightDoorTransition +1005.
bool RetailWorldVehiclePhysics::doorInTransition(RetailVehicle &vehicle, bool left) {
    return vehicle.doorInTransition(left);
}

// Vehicle::closeDoor 0x30a58d (+1004 / +1005 = 1, setDoorAnim 0x30a52d("car_close_door")).
void RetailWorldVehiclePhysics::closeDoor(RetailVehicle &vehicle, bool left) { vehicle.closeDoor(left); }

// ---- OG-273
// Vehicle::repair 0x30ba7a..0x30ba94 / Update 0x314848..0x314862 / explode: +416 vt+0x94 getMaterial(0),
// then SMaterial::setTexture(0, +408 / +412) 0x21d7e5 (GOT+0x108c).
void RetailWorldVehiclePhysics::setBodyTexture(RetailVehicle &vehicle, bool damaged) {
    auto &material = node(vehicle, RetailVehicleNode::repairMaterial, "Vehicle repairMaterialNode (+416) getMaterial");
    if (material.type() != retailSceneMeshType && material.type() != retailSceneSkinnedMeshType)
        throw std::logic_error("Vehicle +416 getMaterial (vt+0x94): only CColladaMeshSceneNode::getMaterial 0x2a29dc "
                               "(mesh and skin nodes) is ported; ISceneNode::getMaterial 0x272920 returns NULL.");
    if (material.materialCount() == 0)
        throw std::logic_error("CColladaMeshSceneNode::getMaterial 0x2a29dc(0) on a node without materials (the "
                               "original reads +0x160[0] past the array).");
    const auto &p = vehicle.pooledScene();
    material.materialOwner(0)->setTexture(0, damaged ? p.damageTexture : p.repairTexture);
}

// Vehicle::Load 0x31016a..0x310394 / 0x310396..0x3103c6, ~Vehicle 0x311608..0x31162c (RetailVehicle's bodies).
void RetailWorldVehiclePhysics::loadScene(RetailVehicle &vehicle, RetailActorScene &scene,
                                          const CityVehicleDefinition &) {
    vehicle.loadUnpooledScene(scene);
}

void RetailWorldVehiclePhysics::finishLoadScene(RetailVehicle &vehicle, RetailActorScene &scene) {
    vehicle.finishUnpooledScene(scene);
}

void RetailWorldVehiclePhysics::removeShadow(RetailVehicle &vehicle) { vehicle.removeUnpooledShadow(); }

std::vector<RetailPhysicsOwnerState **> RetailWorldVehiclePhysics::characterLastHitVehicles() {
    unported("Vehicle::notifyHitNPCofDespawn 0x30a311: Character +196 lastHitVehicle is the K23 ContactListener "
             "record (RetailContactHost::character), which has no production owner yet.");
}

RetailPhysicsOwnerState *&RetailWorldVehiclePhysics::playerLastHitVehicle() {
    unported("Vehicle::notifyHitNPCofDespawn 0x30a311: the Player Character +196 lastHitVehicle is the K23 "
             "ContactListener record (RetailContactHost::character), which has no production owner yet.");
}
