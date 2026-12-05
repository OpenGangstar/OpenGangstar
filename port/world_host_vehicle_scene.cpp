#include "world_host_vehicle_scene.h"

#include "retail_actor_animation_host.h"
#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_audio.h"
#include "retail_collada_animator.h"
#include "retail_events.h"
#include "retail_level_object.h"
#include "retail_player_object.h"
#include "retail_scene_pool.h"
#include "retail_timeline.h"
#include "world_host_boundary.h"

#include <exception>
#include <stdexcept>
#include <string>

namespace {
// The source whose SNode a node's collada::CSceneNode +0x16c word points into: the scene (or moved
// subtree) whose addChild edge the node carries (a pooled scene mounted by grabSceneNode, OG-248),
// otherwise its parent's (`inherited`). Authored nodes carry no edge: their scene's vectors own them.
const RetailActorSceneSource &snodeSource(const RetailActorSceneNode &node, const RetailActorSceneSource &inherited) {
    const auto edge = RetailActorGraph::edgeReference(node);
    if (const auto *scene = edge.actorScene())
        return scene->source();
    if (const auto *subtree = edge.detachedSubtree())
        return subtree->source();
    return inherited;
}

void resetSceneNodeTransform(const RetailActorSceneSource &inherited, RetailActorSceneNode &node, bool recursive) {
    // vt+0xf8. collada::CSceneNode::resetTransform 0x2aed95 is the slot of every class deriving
    // collada::CSceneNode: containers ('daen', ctor 0x2af000 stores its SNode argument at +0x16c),
    // CRootSceneNode ('daer', ctor 0x29d18e: CSceneNode(db, NULL), so +0x16c is NULL) and
    // CustomBillboardSceneNode ('daer', ctor 0x2f7bf1 stores its SNode argument at +0x1d0 (0x2f7c52), the +0x64
    // CSceneNode subobject's +0x16c, which is the ISceneNode* createNode returns; vtable 0x4aa228
    // +0x54 +0xf8). Every other class inherits ISceneNode::resetTransform 0x272ae1, `bx lr`.
    if (node.type() != retailActorContainerType && node.type() != retailActorRootType)
        return;
    const auto &source = snodeSource(node, inherited);
    // 0x2aed9c: +0x16c. Natively the authored source index of a container or a CustomBillboardSceneNode
    // (RetailActorScene construction); a scene root has none.
    if (const auto index = node.sourceIndex()) {
        const auto &authored = source.model.nodes.at(*index);
        node.setPosition(authored.translation); // vt+0xb4 setPosition(SNode +0xc)
        node.setRotation(authored.rotation);    // vt+0xac setRotation(SNode +0x18)
        node.setScale(authored.scale);          // vt+0xa4 setScale(SNode +0x28)
    }
    if (!recursive)
        return;
    // 0x2aedce: the children list (+0xf0) in order, each child vt+0xf8 resetTransform(true).
    const auto children = node.children();
    for (auto *child : children)
        resetSceneNodeTransform(source, *child, true);
}
} // namespace

// ---------------------------------------------------------------- ported helpers
void retailVehicleSceneResetTransform(const RetailActorScene &scene, RetailActorSceneNode &node, bool recursive) {
    resetSceneNodeTransform(scene.source(), node, recursive);
}

void retailVehicleExplosionAnimCallback(RetailTimeline &, void *vehicle) {
    if (!vehicle)
        throw std::invalid_argument("VehicleExplosionAnimCallback with NULL callbackData (the original calls through it).");
    static_cast<RetailVehicle *>(vehicle)->postExplosion(); // Vehicle::postExplosion 0x30a2ad
}

// ---------------------------------------------------------------- the part
RetailWorldVehicleScene::RetailWorldVehicleScene(const RetailWorldVehicleSceneOwners &owners) : o(owners) {
    if (!o.bindings || !o.sceneOwner || !o.gameFactory || !o.graph || !o.animation || !o.events || !o.player)
        throw std::invalid_argument("RetailWorldVehicleScene needs every session owner accessor.");
}

RetailActorSceneNode *RetailWorldVehicleScene::nodePointer(RetailVehicle &vehicle, RetailVehicleNode which) {
    const auto &p = vehicle.pooledScene();
    const auto root = [](RetailActorScene *scene) { return scene ? &scene->root() : nullptr; };
    switch (which) {
    case RetailVehicleNode::scene: return root(vehicle.sceneNode()); // +16
    case RetailVehicleNode::shadow: return p.shadow;                 // +672
    case RetailVehicleNode::interior: return p.interior;             // +328
    case RetailVehicleNode::repairGlass: return root(p.repairGlass); // +816
    case RetailVehicleNode::repairLight: return root(p.repairLight); // +896
    case RetailVehicleNode::repairMaterial: return p.repairMaterial; // +416
    case RetailVehicleNode::skin: return p.skin;                     // +324
    case RetailVehicleNode::siren: return root(p.siren);             // +884
    }
    throw std::invalid_argument("Unknown RetailVehicleNode.");
}

RetailActorSceneNode &RetailWorldVehicleScene::node(RetailVehicle &vehicle, RetailVehicleNode which, const char *caller) {
    auto *result = nodePointer(vehicle, which);
    if (!result)
        throw std::logic_error(std::string(caller) + ": the vehicle node is NULL (the original dereferences it).");
    return *result;
}

const RetailLevelObject *RetailWorldVehicleScene::player() {
    // GetPlayer() as the Character (the +4 SavePositionInterface adjustment of _cleanupSounds 0x3090fe
    // keeps NULL NULL).
    const RetailPlayerObject *test = o.player();
    return test ? static_cast<const RetailLevelObject *>(test) : nullptr;
}

std::shared_ptr<RetailActorSceneAnimator> RetailWorldVehicleScene::constructAnimator(const std::string &resource) {
    return o.bindings().constructAnimator(resource);
}

const void *RetailWorldVehicleScene::animatorTimeline(RetailActorSceneAnimator &animator) {
    return o.bindings().animatorTimeline(animator);
}

const void *RetailWorldVehicleScene::texture(const std::string &name) {
    // device->getVideoDriver() vt+0x54 getTexture(name) = CTextureManager::getTexture 0x2b8665.
    return o.textures.texture(o.textures.getTexture(name.c_str()));
}

void *RetailWorldVehicleScene::rootRecord(RetailActorScene &scene) { return o.bindings().rootRecord(scene); }

std::unique_ptr<RetailActorAnimationSceneHost> RetailWorldVehicleScene::sceneOperations(RetailVehicle &,
                                                                                       RetailActorScene &scene) {
    auto owner = o.sceneOwner(scene);
    if (!owner)
        throw std::logic_error("Vehicle::setupSceneNode on a scene the CCarFactory did not construct (no retained "
                               "construction owner).");
    return std::make_unique<RetailActorAnimationHost>(std::move(owner), o.graph(), o.animation());
}

RetailScenePoolFactory &RetailWorldVehicleScene::gameFactory() { return o.gameFactory(); }

CarSoundCallbacks &RetailWorldVehicleScene::carSoundCallbacks() { return o.sound.carSoundCallbacks(); }

bool RetailWorldVehicleScene::hasNode(RetailVehicle &vehicle, RetailVehicleNode which) {
    return nodePointer(vehicle, which) != nullptr;
}

void RetailWorldVehicleScene::setVisible(RetailVehicle &vehicle, RetailVehicleNode which, bool visible) {
    node(vehicle, which, "ISceneNode::setVisible").setVisible(visible); // vt+0x50
}

// GS3DStuff::SetMaterialType 0x2dc0a5 (OG-234): the node's own materials (setMaterialType 0x2729b9) and
// its notifyMaterialChanged when it has any, then every child (setRetailActorMaterialType).
void RetailWorldVehicleScene::setMaterialType(RetailVehicle &vehicle, RetailVehicleNode which, std::int32_t type) {
    setRetailActorMaterialType(node(vehicle, which, "GS3DStuff::SetMaterialType 0x2dc0a5"),
                               static_cast<std::uint32_t>(type));
}

void RetailWorldVehicleScene::setMaterialFlag(RetailVehicle &vehicle, RetailVehicleNode which, std::int32_t flag,
                                              bool value) {
    setRetailActorMaterialFlag(node(vehicle, which, "GS3DStuff::SetMaterialFlag 0x2dc0ed"),
                               static_cast<std::uint32_t>(flag), value);
}

void RetailWorldVehicleScene::setAlpha(RetailVehicle &vehicle, RetailVehicleNode which, std::uint8_t alpha,
                                       std::int32_t color) {
    setRetailActorAlpha(node(vehicle, which, "GS3DStuff::SetAlpha 0x2df34d"), alpha, static_cast<std::uint32_t>(color));
}

void RetailWorldVehicleScene::setColor(RetailVehicle &vehicle, RetailVehicleNode which, std::uint32_t argb,
                                       std::int32_t color) {
    setRetailActorColor(node(vehicle, which, "GS3DStuff::SetColor 0x2ded05"), argb, static_cast<std::uint32_t>(color));
}

void RetailWorldVehicleScene::setMaterialFiltering(RetailVehicle &vehicle, RetailVehicleNode which, bool bilinear,
                                                   bool trilinear) {
    o.filtering.setMaterialFiltering(node(vehicle, which, "GS3DStuff::SetMaterialFiltering 0x2dc4a9"), bilinear,
                                     trilinear);
}

void RetailWorldVehicleScene::resetTransform(RetailVehicle &vehicle, RetailVehicleNode which) {
    // repair 0x30bb1e / 0x30bb2a: node vt+0xf8 resetTransform(true) on +16 and +324.
    auto &target = node(vehicle, which, "ISceneNode::resetTransform");
    auto *scene = vehicle.sceneNode();
    if (!scene)
        throw std::logic_error("ISceneNode::resetTransform on a vehicle without its scene (+16).");
    if (which != RetailVehicleNode::scene && which != RetailVehicleNode::skin)
        throw std::logic_error("ISceneNode::resetTransform: Vehicle::repair resets only +16 and +324.");
    retailVehicleSceneResetTransform(*scene, target, true);
}

// OG-246: (*node->getAnimators().begin())->getTimelineCtrl() (vt+0x44) with no size test (grabSceneNode
// 0x3106c4, Update 0x313b3a / 0x313c7e): retailFirstAnimatorTimeline, which throws for the empty list the
// original dereferences. The pooled p_smoke_00 / p_fire_00 / car_light / cop_lights roots carry their
// constructScene(true) 0x297e18 animator (RetailColladaSceneFactory, OG-246).
std::optional<RetailVehicleTimeline> RetailWorldVehicleScene::timeline(RetailVehicle &vehicle, RetailVehicleNode which) {
    const auto *t = retailFirstAnimatorTimeline(node(vehicle, which, "ISceneNode::getAnimators 0x272915"));
    if (!t)
        return std::nullopt;
    return RetailVehicleTimeline{t->startTime(), t->endTime()}; // +0x10 / +0x14
}

RetailTimeline &RetailWorldVehicleScene::firstTimeline(RetailVehicle &vehicle, RetailVehicleNode which,
                                                       const char *call) {
    auto *t = retailFirstAnimatorTimeline(node(vehicle, which, call));
    if (!t)
        throw std::logic_error(std::string(call) + " through a NULL getTimelineCtrl(): the original dereferences "
                                                   "it (its caller tests the timeline first).");
    return *t;
}

void RetailWorldVehicleScene::jumpTimeline(RetailVehicle &vehicle, RetailVehicleNode which, std::int32_t time) {
    firstTimeline(vehicle, which, "ITimelineController::jumpTo 0x2b2975").jumpTo(time); // vt+0xc
}

void RetailWorldVehicleScene::setTimelineScale(RetailVehicle &vehicle, RetailVehicleNode which, float scale) {
    firstTimeline(vehicle, which, "ITimelineController::setScale 0x2b282d").setScale(scale); // vt+0x48
}

void RetailWorldVehicleScene::setTimelineLoop(RetailVehicle &vehicle, RetailVehicleNode which, bool loop) {
    firstTimeline(vehicle, which, "ITimelineController::setLoop (vt+0x40)").setLoop(loop);
}

void RetailWorldVehicleScene::stopSound(std::int32_t id) { o.sound.stop(id, -1, 0); } // 0x309138..0x309140

void RetailWorldVehicleScene::saveAndStopRadio(RetailVehicle &vehicle) {
    // 0x309124: SoundManager::getInstance(); +196 = sound +0x34; getInstance(); stopRadio 0x353389.
    vehicle.radio().saveAndStopRadio(o.sound);
}

void RetailWorldVehicleScene::stopCarSounds(RetailVehicle &vehicle) { vehicle.soundFeed().stopDriving(); }

void RetailWorldVehicleScene::updateCarSounds(RetailVehicle &vehicle, float enginePitchSpeed, std::uint32_t gear) {
    auto *sounds = vehicle.carSoundsObject();
    if (!sounds)
        throw std::logic_error("Vehicle::UpdateCarSounds 0x30822d without its CarSounds (+428): the original calls "
                               "CarSounds::Update on it.");
    vehicle.soundFeed().update(enginePitchSpeed, gear, *sounds);
}

void RetailWorldVehicleScene::vehicleDestroyed(RetailVehicle &vehicle) {
    // EvVehicleDestroyed {vtable GOT+0xd40 + 8, id 0x14, vehicle} on the stack (0x311544..0x31155a), then its D1.
    o.events().raise(RetailAiEvent(20, 0, &vehicle));
}

void RetailWorldVehicleScene::displayOnMinimap(RetailVehicle &vehicle, bool visible, bool animate) {
    retailScriptManagerDisplayOnMinimap(o.minimap, vehicle, visible, animate);
}

void RetailWorldVehicleScene::destroyCarSounds(RetailVehicle &vehicle) {
    // 0x311566: `if (carSounds) delete carSounds` = CarSounds D2 0x3502a8 (StopAllSounds 0x34f3a5 first, then
    // its arrays, native members), then `if (carSoundParameters) delete` (D2 0x34f154 is `bx lr`; the
    // parameters are the vehicle's RetailVehicleSoundFeed member).
    if (auto sounds = vehicle.takeCarSounds())
        sounds->stopAllSounds();
}

void RetailWorldVehicleScene::dropExplosionAnimator(RetailVehicle &vehicle) {
    // 0x3115e6: explosionAnimator (+952) vbase IReferenceCounted::drop (no NULL test: a vehicle whose
    // loadExplosion found no animator drops NULL).
    auto animator = vehicle.takeExplosionAnimator();
    if (!animator) {
        // A vehicle released while an exception unwinds (a failed Load) does not raise a second one from
        // its destructor: the first exception is the report.
        if (std::uncaught_exceptions())
            return;
        throw std::logic_error("~Vehicle 0x3115ea: explosionAnimator is NULL (the original drops through it).");
    }
    // Native lifetime: a scene that still lists the animator (an explosion in progress) must not call
    // back into this vehicle once it is gone; the original leaves the dangling callbackData.
    if (auto *collada = dynamic_cast<RetailColladaAnimator *>(animator.get()))
        if (const auto &timeline = collada->timeline())
            if (timeline.get() == vehicle.explosionTimelineObject())
                timeline->setCallback(nullptr, nullptr);
    animator.reset();
}

void RetailWorldVehicleScene::setNodePosition(RetailVehicle &vehicle, RetailVehicleNode which,
                                              const RetailVehiclePoint &position) {
    node(vehicle, which, "ISceneNode::setPosition 0x2736b9").setPosition(position); // vt+0xb4
}

// Vehicle::grabSceneNode 0x310499, 0x3107b4..0x310828: mount->addChild(pooled scene) (ISceneNode vt+0x6c,
// ISceneNode::addChild 0x273479) for smokeDummy <- repairGlass (+816) / repairLight (+896), the rear /
// front light mounts <- lights[0..3] (only when both mounts are non-NULL) and the siren mount (+888) <-
// siren (+884). OG-244: this is RetailActorGraph's nested scene edge on any parent node (grab, child
// remove() from its current parent, append, setParent, the parent's manager notified, visibility
// re-inherited; a child that is the mount itself changes nothing). The grab is the pooled scene's
// current edge: SceneNodeManager's Node constructor 0x321659 put the scene under the global root (a
// re-grabbed scene may still sit under a previous vehicle's mount, which addChild's remove() leaves).
void RetailWorldVehicleScene::addPooledChild(RetailVehicle &, RetailActorSceneNode &mount, RetailActorScene &child) {
    auto &graph = o.graph();
    if (!RetailActorGraph::edgeReference(child.root()))
        throw std::logic_error("Vehicle::grabSceneNode 0x3107c0 mount->addChild (ISceneNode::addChild 0x273479): the "
                               "pooled scene root has no parent edge to grab (not a SceneNodeManager pool scene).");
    graph.addChild(mount, graph.retain(child.root()));
}

// ---------------------------------------------------------------- K09 explosion animation
RetailTimeline &RetailWorldVehicleScene::explosionTimeline(RetailVehicle &vehicle, const char *caller) {
    const auto &animator = vehicle.explosionAnimatorObject();
    auto *collada = dynamic_cast<RetailColladaAnimator *>(animator.get());
    if (!collada || !collada->timeline() || collada->timeline().get() != vehicle.explosionTimelineObject())
        throw std::logic_error(std::string(caller) +
                               ": explosionTimeline (+956) is not the getTimelineCtrl of explosionAnimator (+952).");
    return *collada->timeline();
}

void RetailWorldVehicleScene::startExplosionAnimation(RetailVehicle &vehicle) {
    auto &timeline = explosionTimeline(vehicle, "Vehicle::explode");
    // 0x31312a: sceneNode (+16) vt+0x7c addAnimator(+952).
    node(vehicle, RetailVehicleNode::scene, "Vehicle::explode addAnimator").addAnimator(vehicle.explosionAnimatorObject());
    // 0x313138 setClip(0), 0x313142 setLoop(false), 0x31314c jumpTo(+0x10); 0x31315e / 0x313160:
    // callbackData (+0xc) = this, callback (+8) = VehicleExplosionAnimCallback.
    RetailVehicleExplosionStage::startTimeline(timeline, &retailVehicleExplosionAnimCallback, &vehicle);
}

void RetailWorldVehicleScene::removeExplosionAnimation(RetailVehicle &vehicle) {
    const auto &animator = vehicle.explosionAnimatorObject();
    if (!animator)
        throw std::logic_error("Vehicle::repair 0x30ba12: removeAnimator(NULL) of an absent explosionAnimator.");
    // 0x30ba0a: sceneNode (+16) vt+0x80 removeAnimator(+952).
    node(vehicle, RetailVehicleNode::scene, "Vehicle::repair removeAnimator").removeAnimator(*animator);
}
