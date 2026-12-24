// OG-425: the CityRender player car over RetailVehicle (city_vehicle_physics.h, VEHICLE.md "OG-425").
#include "city_vehicle_physics.h"

#include "retail_actor_graph.h"
#include "retail_ai.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_audio.h"
#include "retail_collada_animator.h"
#include "retail_contacts.h"
#include "retail_events.h"
#include "retail_game_object_list.h"
#include "retail_height.h"
#include "retail_jump.h"
#include "retail_jump_surface.h"
#include "retail_level_object.h"
#include "retail_libgcc.h"
#include "retail_physic_material_types.h"
#include "retail_npc_path.h"
#include "retail_physics.h"
#include "retail_random48.h"
#include "retail_random_position.h"
#include "retail_randomizer.h"
#include "retail_raycast.h"
#include "retail_scene.h"
#include "retail_scene_pool.h"
#include "retail_steering.h"
#include "retail_timeline.h"
#include "retail_trail.h"
#include "retail_vehicle.h"
#include "retail_world.h"
#include "world_host_vehicle_attributes.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace {
// A callee of the Vehicle that the CityRender player car does not reach: the original object it would
// touch has no owner on the default path (VEHICLE.md OG-425 lists them). Reaching one is a port error.
[[noreturn]] void unreachable(const char *callee) {
    throw std::logic_error(std::string("OG-425: ") + callee +
                           " is not reached by a CityRender Vehicle (no default-path owner).");
}

struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &value) override {
        if (value)
            unreachable("Lock::setTarget of the player car (Lock::getInstance 0x2fd1cd)");
    }
    bool targets(const RetailTargetEntity &) override { return false; } // the CityRender lock never names the car
};

struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { unreachable("PlayerTest::GetPlayer +264 (the Character target)"); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {
        unreachable("LevelObject highlight removeChild (showHighlight)");
    }
};

struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        unreachable("GameObjectManager::CreateGameObjectFromMetatype");
    }
};

struct Clock final : RetailScenePoolTimer {
    std::uint32_t now = 0;
    std::uint32_t getRealTime() override { return now; }
};

// CCarFactory's construction of the car's own scene (Vehicle::Load 0x30ff41 Step 3, LevelObject::Load
// constructScene): the actor's decoded model and skins, which the default path already loaded.
// CCarFactory's node classes (CCarFactory::createNode 0x30a6a1) over one loaded resource of that model.
struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<RetailActorLoadedResource> resource;
    std::string model;
    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override {
        if (name != model)
            unreachable(("CColladaDatabase::constructScene(\"" + name + "\") of another resource").c_str());
        return std::make_shared<RetailActorScene>(resource, RetailActorNodeFactory::carFactory);
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        unreachable("CColladaDatabase::constructNode (a car record with a node name)");
    }
};

struct NoSoundCallbacks final : CarSoundCallbacks {
    // CarSounds::Init calls none; CarSounds::Update is reached only through updateCarSounds, which the default
    // path's engine owner (CityRender's V6 engine voice, vulkan.cpp updateV6Engine) replaces.
    bool isSoundPlaying(int, int) override { unreachable("CarSounds::s_SoundCallbacks isSoundPlaying"); }
    int play(int, bool, float, float) override { unreachable("CarSounds::s_SoundCallbacks play"); }
    void stop(int, int) override { unreachable("CarSounds::s_SoundCallbacks stop"); }
    void setPitch(int, int, float) override { unreachable("CarSounds::s_SoundCallbacks setPitch"); }
    void setVolume(int, int, float) override { unreachable("CarSounds::s_SoundCallbacks setVolume"); }
};

} // namespace

float cityVehicleYawDegrees(float bodyAngle) {
    // front = -R.col2 = (sin a, -cos a); CityRender heading (sin yaw, -cos yaw): yaw = a.
    return std::remainder(bodyAngle * 57.29577951308232f, 360.f);
}

// ---------------------------------------------------------------- the car
struct CityVehiclePhysics::Impl final : RetailVehicleHost {
    CityVehicleWorld &contacts;
    b2World &world;
    RetailHeightTerrain &terrain;
    RetailActorGraph graph;
    Clock clock;
    RetailScenePoolManager pools{graph, clock};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    Factory factory;
    NoSoundCallbacks soundCallbacks;
    RetailTrailManager trails;
    RetailWorldVehicleAttributes attributes;
    // PhysicAttributes::MATERIAL_TYPE_* as LoadArrays 0x319ed5 freads them from nav_mesh_arrays.bin (the heightmap's
    // CityNavigation::materialBuffers; retail: road 1, sidewalk 0, park 5, building 2, intersection 4, cliff 3,
    // water 6, death water 7). The Vehicle's water, cliff and death-water tests compare triangle buffers with them.
    RetailPhysicMaterialTypes materials;
    std::shared_ptr<RetailLevelObject> playerObject; // PlayerTest::GetPlayer's Character identity
    std::shared_ptr<RetailVehicle> car;
    // OG-441: the Path Race::addOpponent gives the car (Vehicle +300 setPathToFollow; ScriptManager owns the script's
    // Path objects in the original, this car owns its copy of the race's).
    std::unique_ptr<RetailNpcPath> racePath;
    // OG-435: the Vehicle's identity while it is registered in the world, also inside ~Vehicle (whose DestroyBody
    // reaches ContactListener::Remove for the sensor contacts after `car` is already reset).
    RetailVehicle *self = nullptr;
    CityVehiclePhysics *owner = nullptr; // OG-595: the object this Impl belongs to (CityVehicleWorld::physicsOf)
    bool driving = false;
    // OG-435: the follower adapter (CityVehiclePhysics::follow): a car a CityRender mover drives, whether the world's
    // last frame held it (hit, dead or blocked) or ended its hold (resync), and the pose and velocity follow last gave.
    bool followMover = false, hold = false, resync = false;
    std::optional<std::array<float, 3>> placedPosition;
    float placedYaw = 0;
    std::optional<CityNavigation::TriangleRef> placedGround;
    // The world frame's callees and statistics (the advancing car's advance arguments, CityVehicleWorld::Impl::step).
    const CityVehicleCallees *callees = nullptr;
    CityVehicleStatistics *statistics = nullptr;
    std::array<float, 2> deformationWords{};
    std::uint64_t sirenOffCalls = 0; // OG-524: UpdatePhysic's siren(off) tail of a kind-3 car
    std::uint64_t sirenOnCalls = 0;  // OG-531: UpdatePhysic's siren(on) tail (0x30f266)
    std::uint64_t sirenPlays = 0;    // OG-531: Vehicle::playSiren's SoundManager::playEx(241, loop) calls
    std::uint32_t collisionCount = 0;
    RetailVehiclePoint shadowPosition{};
    RetailSceneQuaternion shadowRotation{0, 0, 0, 1};
    // OG-509: the car's own dead timer and explode (CityVehiclePhysics::setOwnsExplosion), the node and scene words they
    // wrote, the "./anim_car_explode.bdae" animator Vehicle::loadExplosion 0x309045 constructed (NULL: none) and whether
    // explode added it to the scene (0x31312a; its timeline's end calls postExplosion 0x30a2ad).
    bool ownsExplosion = false;
    CityVehiclePhysics::Effects effects;
    std::shared_ptr<RetailColladaAnimator> explosion;
    bool explosionAttached = false;
    std::set<std::string> doorTargets; // OG-546: the nodes the two door animators' tracks name

    Impl(CityVehicleWorld &c, b2World &w, RetailHeightTerrain &t)
        : contacts(c), world(w), terrain(t),
          attributes(RetailWorldVehicleAttributesOwners{[this]() -> RetailHeightTerrain * { return &terrain; }, world}) {
        tables.setup();
        retailLoadGs3dTrailManager(trails);
    }

    RetailVehicle &vehicle() { return *car; }

    // ---- RetailVehicleHost
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &v, int count,
                                                                          b2Body &body) override {
        return attributes.createPhysicAttributes(v, count, body);
    }
    const RetailLevelObject *player() override { return playerObject.get(); }
    // PlayerTest::getVehicle 0x301231: the world's one driving car (OG-441: also for the other cars of the world, whose
    // UpdatePhysic race limit 0x10000000 reads the player's car; before OG-441 only the driving car asked).
    RetailVehicle *playerVehicle() override;
    // PlayerTest::driftFinished 0x301821 / jumpFinished 0x3017ed / addDistanceDriven 0x301855 /
    // addCurrentDriftDistance 0x300e2d / addCurrentJumpDistance 0x300e4d on the playback's words.
    CityVehicleStatistics &stats(const char *callee) {
        if (!statistics)
            throw std::logic_error(std::string(callee) + " outside CityVehiclePhysics::advance");
        return *statistics;
    }
    void driftFinished() override {
        auto &s = stats("PlayerTest::driftFinished 0x301821");
        const auto value = s.driftDistance / 100; // __aeabi_idiv(+476, 100)
        if (value > 0)
            s.drifts.push_back(value); // AchievementManager::recordDrift 0x345a31
        s.driftDistance = 0;
    }
    void jumpFinished() override {
        auto &s = stats("PlayerTest::jumpFinished 0x3017ed");
        const auto value = s.jumpDistance / 100;
        if (value > 0)
            s.longestJumpMeters = std::max(s.longestJumpMeters, value); // AchievementManager::recordJump 0x345871
        s.jumpDistance = 0;
    }
    void addDistanceDriven(float d) override {
        auto &s = stats("PlayerTest::addDistanceDriven 0x301855");
        s.distanceDriven = retailF2iz(static_cast<float>(s.distanceDriven) + d);
        if (s.distanceDriven > 99999) {
            s.distanceDriven = 0;
            ++s.kilometers; // AchievementManager::recordKmDriven 0x345ab5
        }
    }
    void addCurrentDriftDistance(float d) override {
        auto &s = stats("PlayerTest::addCurrentDriftDistance 0x300e2d");
        s.driftDistance = retailF2iz(static_cast<float>(s.driftDistance) + d);
    }
    void addCurrentJumpDistance(float d) override {
        auto &s = stats("PlayerTest::addCurrentJumpDistance 0x300e4d");
        s.jumpDistance = retailF2iz(static_cast<float>(s.jumpDistance) + d);
    }
    void recordOnJump(std::int32_t bit) override {
        // AchievementManager::recordOnJump 0x345905: updateMaskStat(41, bit), Thumb LSLS (shift >= 32: 0).
        const auto shift = static_cast<std::uint32_t>(bit) & 0xffu;
        stats("AchievementManager::recordOnJump 0x345905").jumpMask |= shift < 32 ? 1u << shift : 0u;
    }
    // Lights: the CityVehiclePose brake / reverse light words (CityVehiclePose::updateLights) are the default
    // path's light owner; the car has no sceneData848 / 852 light mounts.
    bool hasLightMounts(RetailVehicle &) override { return false; }
    float rearDamage(RetailVehicle &) override { unreachable("repairVisualState rear damage (no light mounts)"); }
    std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &) override {
        unreachable("Vehicle light mount offsets (no light mounts)");
    }
    void setLightMounts(RetailVehicle &, const RetailVehiclePoint &, const RetailVehiclePoint &) override {
        unreachable("Vehicle light mounts (no light mounts)");
    }
    void selectLights(RetailVehicle &, std::int32_t) override { unreachable("Vehicle selectLights (no light mounts)"); }
    void lightsOff(RetailVehicle &) override { unreachable("Vehicle lightsOff (no light mounts)"); }
    // UpdatePhysic's siren tail of a kind-3 car (+240 == 3, 0x30f1d8): +884 is the cop_lights.bdae pool node Vehicle::
    // grabSceneNode 0x310499 grabs (with the smoke and fire nodes, so every model with the smoke dummy has one; every
    // retail car model has it) and hangs under the model's cop_lights-node (retail car_cop.bdae has one). OG-531:
    // its words (Effects::siren), which the renderer draws.
    //  - off 0x30f1ee (flags344 bit 27 clear): vt+0x50 setVisible(false); the first animator's timeline setLoop(false),
    //    jumpTo(+0x10 start), setScale(0);
    //  - on 0x30f266 (bit 27: Vehicle::playSiren 0x312021): vt+0x4c getVisibility; only a hidden node (0x30f650):
    //    SetMaterialFlag(0x200, false), SetMaterialFlag(2, false), SetMaterialType(13), setVisible(true), timeline
    //    setLoop(true), jumpTo(start), setScale(1).
    // The world session's host is RetailWorldVehiclePhysics::siren (world_host_vehicle_physics.cpp).
    void siren(RetailVehicle &, bool on) override;
    void loadScene(RetailVehicle &v, RetailActorScene &scene, const CityVehicleDefinition &) override {
        // Vehicle::Load's loadUnpooledScene block (0x31016a..0x310394): +316 / +320 doors, +324 skin, +676..+688
        // wheels, +692 exterior. OG-610: the door statements run at their Load position, after the door animators
        // (0x31017e..0x3101d4, not built here) and before +324 (0x3101fe): getSceneNodeFromUID of the left / right
        // door dummy (0x3101de / 0x3101ee) stored at +316 / +320 (0x3101e8 / 0x3101f8), NULL for a missing dummy.
        // OG-546: the door animators (0x31017e..0x3101d4) are built here when the world has an animator database.
        // The other statements of the block this stand-in skips are WORLD_LOAD.md "OG-610" tracked gaps.
        loadDoorAnimators(v, scene);
        v.loadDoorNodes(scene);
        auto &root = scene.root();
        v.bindSceneNodes(root.findUid("car_body-mesh-morpher-skin"),
                         {root.findUid("wheel_front_left-node"), root.findUid("wheel_front_right-node"),
                          root.findUid("wheel_back_left-node"), root.findUid("wheel_back_right-node")},
                         root.findUid("car_body-node"));
        // OG-509: Vehicle::setupSceneNode 0x309a1d's parameters[16] (dummy_p_smoke_00-node) decides whether
        // Vehicle::grabSceneNode 0x310499 grabs the p_smoke_00 / p_fire_00 pool nodes (+816 repairGlass, +896
        // repairLight; CGameFactory pools of 5 that grow on demand, so a grab never fails) and gives them their first
        // words: SetMaterialFlag(glass, 2, false), SetMaterialType(glass, 25), SetMaterialType(light, 13), both
        // setVisible(false). The CityRender car loads unpooled (OG-425), so its words are those grabs' here.
        if (root.findUid("dummy_p_smoke_00-node")) {
            effects.hasEffectNodes = true;
            effects.glass.lighting = false;
            effects.glass.materialType = 25;
            effects.light.materialType = 13;
            // OG-531: the +884 cop_lights grab of the same block: SetMaterialFlag(siren, 2, false), setVisible(siren,
            // false) (its timeline's setLoop is not called there; the siren tail's off call stops it).
            effects.hasSirenNode = true;
            effects.siren.lighting = false;
        }
    }
    void finishLoadScene(RetailVehicle &, RetailActorScene &) override {
        // OG-546: enableSkinning(false) 0x31039a, enableBackfaceCulling(true) 0x3103a2, toggleInterior(false) 0x3103aa:
        // the words the renderer reads. The shadow addChild: the CityRender car draws its shadow with its actor.
        effects.skinning = false;
        effects.backfaceCulling = true;
        effects.interiorShown = false;
    }
    // OG-546: Vehicle::Load 0x31017e..0x3101d4: constructAnimator of the Car record's two door libraries (+768 / +772),
    // stored at +760 / +764, each added to the scene root, whose animator list retains it. Without an animator database
    // (CityVehicleWorld::setExplosionAnimators; the renderer always binds one) the car has none and Vehicle::openDoor
    // throws, as the original's NULL virtual call would stop.
    void loadDoorAnimators(RetailVehicle &v, RetailActorScene &scene);
    // OG-509: CColladaDatabase::constructAnimator 0x298068 through the world's animator database
    // (CityVehicleWorld::setExplosionAnimators; none: NULL, as for a missing resource). The CityPlayback car's explosion
    // stays CityRender's (CityVehiclePose::updateExplosion, updateCityMissionCarExplosion): its explode never runs here.
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &name) override;
    const void *animatorTimeline(RetailActorSceneAnimator &animator) override {
        return retailColladaAnimatorTimeline(animator);
    }
    const void *texture(const std::string &) override { unreachable("Vehicle::setupSceneNode (pooled scene)"); }
    void *rootRecord(RetailActorScene &) override { unreachable("Vehicle::setupSceneNode (pooled scene)"); }
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &, RetailActorScene &) override {
        unreachable("Vehicle::setupSceneNode (pooled scene)");
    }
    RetailScenePoolFactory &gameFactory() override { unreachable("CGameFactory smoke / fire pools"); }
    CarSoundCallbacks &carSoundCallbacks() override { return soundCallbacks; }
    // Nodes: the CityRender car is drawn from its actor; the Vehicle's repair material, shadow, interior and siren
    // nodes are not built here, so their presence tests answer false. OG-509: a car whose own explosion runs
    // (ownsExplosion) has its repairGlass / repairLight nodes when its model has the smoke dummy (loadScene): Vehicle::
    // Update's damage and dead branches and explode write their words (`effects`, which the renderer draws). The
    // CityPlayback car's damage effects stay with CityVehiclePose (damageEffect, updateExplosion: its death timer).
    bool hasNode(RetailVehicle &, RetailVehicleNode node) override {
        if (node == RetailVehicleNode::repairGlass || node == RetailVehicleNode::repairLight)
            return ownsExplosion && effects.hasEffectNodes;
        return false;
    }
    // OG-509: the words of the nodes a CityRender car has (the effect nodes only while they exist).
    CityVehiclePhysics::EffectNode &effectNode(RetailVehicleNode node, const char *callee) {
        if (node == RetailVehicleNode::repairGlass && effects.hasEffectNodes)
            return effects.glass;
        if (node == RetailVehicleNode::repairLight && effects.hasEffectNodes)
            return effects.light;
        unreachable(callee);
    }
    void setVisible(RetailVehicle &, RetailVehicleNode node, bool visible) override {
        if (node == RetailVehicleNode::shadow) return; // +672 vt+0x50: the shadow is CityRender's
        effectNode(node, "ISceneNode::setVisible of a Vehicle node").visible = visible;
    }
    void setMaterialType(RetailVehicle &, RetailVehicleNode node, std::int32_t type) override {
        if (node == RetailVehicleNode::scene) {
            effects.sceneMaterialType = type; // Vehicle::Update's fade (0x3149e6)
            // OG-511: GS3DStuff::SetMaterialType 0x2dc0a5 recurses through getChildren (0x2dc0b6..0x2dc0d2) and sets
            // every node with a material (vt+0x98 getMaterialCount): the pool nodes too, which Vehicle::grabSceneNode
            // added under the smoke dummy (+820 addChild, vt+0x6c, 0x3107c0 / 0x3107ce). The particle node's vt+0x98 is
            // collada::CParticleSystemSceneNode::getMaterialCount 0x2a7c05 (vtable 0x49da40, vptr +0x1c): the +0x18c
            // count of the materials prepareMaterial pushed (one, these scenes' bound material); render 0x2ab22c draws
            // with getMaterial(0) and nothing prepares it again, so the fade's type 25 is the fire node's drawn type.
            if (effects.hasEffectNodes) effects.glass.materialType = effects.light.materialType = type;
            return;
        }
        effectNode(node, "GS3DStuff::SetMaterialType").materialType = type;
    }
    void setMaterialFlag(RetailVehicle &, RetailVehicleNode node, std::int32_t flag, bool value) override {
        if (flag != 2) unreachable("GS3DStuff::SetMaterialFlag of a flag other than EMF_LIGHTING (2)");
        if (node == RetailVehicleNode::scene) {
            effects.sceneLighting = value; // explode's 0x3130ec
            // OG-511: GS3DStuff::SetMaterialFlag 0x2dc0ed recurses as SetMaterialType does (0x2dc102..0x2dc120): the
            // pool nodes take the flag too (the dead branch sets the fire node's again right after explode, 0x313c78).
            if (effects.hasEffectNodes) effects.glass.lighting = effects.light.lighting = value;
            return;
        }
        effectNode(node, "GS3DStuff::SetMaterialFlag").lighting = value;
    }
    void setAlpha(RetailVehicle &, RetailVehicleNode node, std::uint8_t alpha, std::int32_t material) override {
        if (node != RetailVehicleNode::scene || material != 0) unreachable("GS3DStuff::SetAlpha of a Vehicle node");
        effects.sceneAlpha = alpha; // Vehicle::Update's fade (0x313b56)
    }
    void setColor(RetailVehicle &, RetailVehicleNode node, std::uint32_t color, std::int32_t material) override {
        if (material != 0) unreachable("GS3DStuff::SetColor of a material other than 0");
        if (node == RetailVehicleNode::scene) effects.sceneColor = color;            // explode 0x3130ea
        else if (node == RetailVehicleNode::interior) effects.interiorColor = color; // explode 0x3130fa
        else unreachable("GS3DStuff::SetColor of a Vehicle node");
    }
    void setMaterialFiltering(RetailVehicle &, RetailVehicleNode, bool, bool) override { unreachable("GS3DStuff::SetMaterialFiltering"); }
    void setBodyTexture(RetailVehicle &, bool) override { unreachable("Vehicle body texture"); }
    void resetTransform(RetailVehicle &, RetailVehicleNode) override { unreachable("ISceneNode::resetTransform"); }
    // OG-509: the p_smoke_00 / p_fire_00 pool roots' first animator timeline ((*getAnimators().begin())->
    // getTimelineCtrl(), dereferenced unconditionally: 0x313c7e..0x313c8a), from the world's animator database
    // (CityVehicleWorld::setExplosionAnimators); none bound: NULL, the jump and scale are skipped as for a NULL controller.
    std::optional<RetailVehicleTimeline> timeline(RetailVehicle &, RetailVehicleNode node) override;
    void jumpTimeline(RetailVehicle &, RetailVehicleNode node, std::int32_t timeMs) override {
        auto &effect = effectNode(node, "ITimelineController::jumpTo");
        effect.timelineMs = timeMs;
        ++effect.jumps;
    }
    void setTimelineScale(RetailVehicle &, RetailVehicleNode node, float scale) override {
        effectNode(node, "ITimelineController::setScale").timelineScale = scale;
    }
    // OG-509: explode's and repair's scene toggles (with the explosion timeline +956), OG-546: and the doors' (openDoor /
    // onDoorClosed): their words, which the renderer reads for a SpawnPoint car (VEHICLE.md "OG-546").
    void enableSkinning(RetailVehicle &, bool value) override { effects.skinning = value; }
    void toggleInterior(RetailVehicle &, bool value) override { effects.interiorShown = value; }
    void enableBackfaceCulling(RetailVehicle &, bool value) override { effects.backfaceCulling = value; }
    // explode 0x31312a..0x313160: sceneNode->addAnimator(+952), setClip(0), setLoop(false), jumpTo(start), the
    // VehicleExplosionAnimCallback 0x30a2d1 (postExplosion at the timeline's end). The scene's OnAnimate is the world
    // frame's (CityVehicleWorld::Impl::step: applyAnimationValues with the world clock).
    void startExplosionAnimation(RetailVehicle &) override;
    void removeExplosionAnimation(RetailVehicle &v) override { // repair 0x30ba04: sceneNode->removeAnimator(+952)
        if (explosion && explosionAttached) {
            explosion->timeline()->setCallback(nullptr, nullptr);
            if (auto *scene = v.sceneNode()) scene->root().removeAnimator(*explosion);
        }
        explosionAttached = false;
        effects.explosionAnimation = false;
    }
    void resetLights(RetailVehicle &) override { unreachable("Vehicle::_resetLights 0x30805d"); }
    void setWheelsVisible(RetailVehicle &, bool visible) override {
        effects.wheelsHidden = !visible; // OG-509: Vehicle::hideWheels 0x3090b0 (postExplosion) / showWheels
    }
    void setDoorSoundSuppression(RetailVehicle &, std::int32_t) override { unreachable("Vehicle door sound suppression"); }
    // OG-546: the doors are the Vehicle's own (+1002..+1005 and the animators +760 / +764). Only a level car the player
    // uses keeps CityPlayback::drive's door animation (CityVehiclePose::doorAction), which leaves these words alone.
    bool isDoorOpened(RetailVehicle &v, bool left) override { return v.isDoorOpened(left); }
    bool doorInTransition(RetailVehicle &v, bool left) override { return v.doorInTransition(left); }
    void closeDoor(RetailVehicle &v, bool left) override { v.closeDoor(left); }
    // SoundManager (playEx / isSoundPlaying / stop) and the application lrand48 stream.
    bool isSoundPlaying(std::int32_t id) override {
        auto *audio = callees ? callees->audio : nullptr;
        return audio && audio->isSoundPlaying(id);
    }
    std::int32_t playSound(std::int32_t id, bool loop, bool) override {
        if (id == 119) ++effects.fireSounds; // OG-509: Vehicle::Update's dead branch (0x313ccc)
        if (id == 241) ++sirenPlays;         // OG-531: Vehicle::playSiren 0x312021
        if (auto *audio = callees ? callees->audio : nullptr) {
            audio->setUnknown140(true);
            audio->play(static_cast<unsigned>(id), loop);
            audio->setUnknown140(false);
        }
        // OG-531: SoundManager::playEx 0x352b69 returns 1 whether or not flag 2 let it play (RetailWorldSound::
        // playBracketed): playSiren stores it in +0x180 and sets flags344 bit 27 for it (>= 0).
        return 1;
    }
    void stopSound(std::int32_t id) override {
        if (auto *audio = callees ? callees->audio : nullptr)
            audio->stop(static_cast<unsigned>(id));
    }
    std::int32_t lrand48() override {
        auto *random = callees ? callees->random48 : nullptr;
        if (!random)
            throw std::logic_error("OG-425: libc lrand48 reached by a CityRender Vehicle without the application stream.");
        return static_cast<std::int32_t>(random->lrand48());
    }
    // The radio: CityRender's RadioPlayback stops at the exit (vulkan.cpp, the occupied change).
    void saveAndStopRadio(RetailVehicle &) override {}
    // CarSounds: carSoundMode stays 0 (CarSounds::Update is not driven); the engine voice is CityRender's
    // V6 engine (vulkan.cpp updateV6Engine over CityVehiclePose::v6EngineRpm), which follows the seat.
    std::int32_t carSoundMode(RetailVehicle &) override { return 0; }
    void stopCarSounds(RetailVehicle &) override {}
    void updateCarSounds(RetailVehicle &, float, std::uint32_t) override {} // cleanupSounds' fade-out: the V6 engine stops with the seat
    void startCarSounds(RetailVehicle &) override {}
    // device->getTimer()->getRealTime(): the integer milliseconds of the world's accumulated frame time.
    std::uint32_t realTime() override;
    // Vehicle::Update's death water (the car on MATERIAL_TYPE_DEATH_WATER with all four wheels down: the city's
    // 79 death-water triangles border its water and cliff ones, so the default path can reach it) and the
    // explosion's effects: PlayerTest::GetPlayer()->health = 0 for the player's car, the playback's player health.
    void killPlayer() override {
        if (!callees || !callees->killPlayer)
            unreachable("PlayerTest::GetPlayer()->health = 0 outside CityVehiclePhysics::advance");
        callees->killPlayer();
    }
    // ~Vehicle 0x311499, Update's death water and explode: EventManager::raise(EvVehicleDestroyed(this)), whose receiver
    // is AIManager::onEvent 0x340741 (case 20: removeAI of the controller driving this car). OG-441: the world's
    // AIManager (CityVehicleWorld's vehicle controllers).
    void vehicleDestroyed(RetailVehicle &v) override;
    // OG-441: EventManager::raise(EvNPCVehicle(type, this)) 0x35494d from _processAIFlags / cleanupTargetDetection, to
    // the world's vehicle controllers (VehicleController::onEvent 0x342585 case 19), synchronously.
    void raiseVehicleEvent(RetailVehicle &v, std::int32_t type) override;
    void displayOnMinimap(RetailVehicle &, bool, bool) override { unreachable("ScriptManager::displayOnMinimap 0x33e975"); }
    void taggedKilled() override { unreachable("ScriptManager::taggedKilled 0x33cfed"); }
    void recordVehicleSpeed(std::int32_t kph) override {
        auto &s = stats("AchievementManager::recordVehicleSpeed 0x3458c5");
        if (kph > 0)
            s.highestSpeedKmh = std::max(s.highestSpeedKmh, static_cast<unsigned>(kph));
    }
    void recordDamage(std::int32_t damage) override {
        auto &s = stats("AchievementManager::recordDamage 0x345881");
        s.peakDamage = std::max(s.peakDamage, damage);
    }
    // AchievementManager::recordDestroyedVehicle 0x345ae5 (incrementStat(12, 1); the Vehicle is unread).
    void recordDestroyedVehicle(RetailVehicle &) override {
        ++stats("AchievementManager::recordDestroyedVehicle 0x345ae5").destroyedVehicles;
    }
    // ScriptManager +0x14 (OG-541 review: the mission cinematics' skip; false outside a world frame).
    bool blockingCommandsSkipped() override { return callees && callees->blockingCommandsSkipped; }
    // OG-509: an exploding car's Explosion::drawExplosion 0x32f6dd / applyExplosionDamage 0x32f769 (and the latter's
    // owner check before explode's first callee) through the world frame's callees; only a car whose own explode runs
    // reaches them.
    const CityVehicleCallees &explosionCallees(const char *callee) {
        if (!ownsExplosion) unreachable(callee);
        if (!callees)
            throw std::logic_error(std::string("OG-509: ") + callee + " outside a CityRender Vehicle world frame.");
        return *callees;
    }
    void drawExplosion(const RetailVehiclePoint &position, const RetailVehiclePoint &size) override {
        const auto &c = explosionCallees("Explosion::drawExplosion 0x32f6dd");
        if (!c.drawExplosion)
            throw std::logic_error("OG-509: Explosion::drawExplosion 0x32f6dd without the renderer's explosion node.");
        c.drawExplosion(position, size);
    }
    bool explosionDamageOwned(RetailVehicle &v, float radius) override {
        const auto &c = explosionCallees("Explosion::applyExplosionDamage 0x32f769");
        if (!c.explosionPreflight)
            throw std::logic_error("OG-509: Explosion::applyExplosionDamage 0x32f769 without the renderer's victims.");
        c.explosionPreflight(v, v.getPosition(), radius); // the position 0x313244 reads for the call
        return true;
    }
    void applyExplosionDamage(RetailVehicle &v, const RetailVehiclePoint &position, float radius,
                              std::int32_t damage) override {
        const auto &c = explosionCallees("Explosion::applyExplosionDamage 0x32f769");
        if (!c.applyExplosionDamage)
            throw std::logic_error("OG-509: Explosion::applyExplosionDamage 0x32f769 without the renderer's victims.");
        c.applyExplosionDamage(v, position, radius, damage);
    }
    std::vector<RetailCharacterLastHitVehicle *> characterLastHitVehicles() override { unreachable("Character +196 lastHitVehicle"); }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override { unreachable("PlayerTest +196 lastHitVehicle"); }
    // PlayerTest +368 (moveToTarget): the CityRender PlayerTest (RetailPlayer, vulkan.cpp) names the playback car
    // by its object word, never this Vehicle identity.
    const RetailVehicle *playerMoveTarget() override { return nullptr; }
    // ~Vehicle of the driven car (the playback dropping the pose while seated): the seat is CityVehiclePose::
    // occupied, which goes with the dropped pose.
    void playerLeaveDestroyedVehicle() override {}
    void playerStopMovingTo() override { unreachable("PlayerTest::initMoveTo(0)"); }
    void destroyCarSounds(RetailVehicle &) override {} // ~Vehicle: delete carSounds (the RetailCarSounds it owns)
    void dropExplosionAnimator(RetailVehicle &) override {} // ~Vehicle: the NULL explosion animator
    void removeShadow(RetailVehicle &) override { unreachable("root removeChild(shadow)"); }
    // OG-686: Vehicle::startDriving 0x311180 of a car an AI drives (+344 0x800): the player took it. AIManager::onEvent
    // case 21 removes its controller (the raise below, where the world's AI half is complete).
    void vehicleDeactivated(RetailVehicle &) override;
    void setNodePosition(RetailVehicle &, RetailVehicleNode node, const RetailVehiclePoint &p) override {
        if (node != RetailVehicleNode::shadow)
            unreachable("ISceneNode::setPosition of a Vehicle node other than the shadow");
        shadowPosition = p; // Vehicle::step's shadow pose (the CityRender shadow follows CityVehiclePose)
    }
    void setNodeRotation(RetailVehicle &, RetailVehicleNode node, const RetailSceneQuaternion &q) override {
        if (node != RetailVehicleNode::shadow)
            unreachable("ISceneNode::setRotation of a Vehicle node other than the shadow");
        shadowRotation = q;
    }
    // OG-531: Vehicle::stopSiren 0x308171's SoundManager::stop(241, +0x180, 1000) 0x353375 (flag 2, nativeStopSoundBig;
    // channel and fade are not read on Android) and _processAIFlags' setSourcePos(241, +0x180, position) 0x35294d (the
    // CSound slot's vt+0x18, an Android `bx lr`), as RetailWorldSound's.
    void stopSoundChannel(std::int32_t id, std::int32_t, std::int32_t) override {
        if (auto *audio = callees ? callees->audio : nullptr)
            audio->stop(static_cast<unsigned>(id));
    }
    void setSoundSourcePosition(std::int32_t id, std::int32_t channel, const RetailVehiclePoint &position) override {
        if (auto *audio = callees ? callees->audio : nullptr)
            audio->setSourcePos(id, channel, position);
    }
    // OG-531: LevelObject::canSeeLevelObject 0x317381 of _processAIFlags' pursuit (flags344 0x2000: CopVehicleController::
    // pursue) toward the AI target (+140: the AIManager's player LevelObject or the player's car), over this world's
    // bodies (CityVehicleWorld::Impl::sight).
    bool canSeeLevelObject(RetailVehicle &v, RetailLevelObject &target, RetailVehiclePoint &point) override;
    // OG-441: the AI target's vt+0x58 GetSpeed: Vehicle::GetSpeed 0x307ba5 for the player's car, the LevelObject base
    // 0x2f1431 (0.0f, the slot Character keeps) for the player on foot.
    float objectSpeed(RetailLevelObject &target) override { return target.getSpeed(); }
    std::int32_t randomizerRand() override {
        auto *randomizer = callees ? callees->randomizer : nullptr;
        if (!randomizer)
            throw std::logic_error("OG-441: irr::os::Randomizer::rand 0x1e07ed reached by a CityRender Vehicle without "
                                   "the application Randomizer.");
        return randomizer->rand();
    }
    // OG-531: PlayerTest +312 / +372 (Vehicle::isDrivenByPlayer, playSiren's guard) through the session's AIManager
    // (CityAiManager::Player::object312 / carState372). +368 stays playerMoveTarget's (above).
    const RetailLevelObject *playerUnknown312() override;
    bool playerUnknown372() override;
    RetailTrailManager &trailManager() override { return trails; }
    void setTimelineLoop(RetailVehicle &, RetailVehicleNode, bool) override { unreachable("ITimelineController::setLoop"); }
    void addPooledChild(RetailVehicle &, RetailActorSceneNode &, RetailActorScene &) override {
        unreachable("ISceneNode::addChild of a pooled light");
    }

    // ContactListener::Add's Vehicle::collision (vt dispatch with the projected contact velocity, m/s).
    void collide(const RetailVehiclePoint &impact, std::int32_t category) {
        ++collisionCount;
        auto &v = vehicle();
        const auto before = v.state().health;
        v.collision(impact, category);
        // The repairVisualState branch (0x3134c0..0x3134f8) as CityVehiclePose's front / rear deformation: the
        // CityRender car's morph weights. Taken only when Vehicle::collision applied a hit (impactSpeed > 10
        // and a type other than 5 / 8).
        const float impactSpeed = std::sqrt(impact[0] * impact[0] + impact[1] * impact[1] + impact[2] * impact[2]) /
                                  1000.0f * 3600.0f;
        if (!(impactSpeed > 10.0f) || category == 5 || category == 8)
            return;
        (void)before;
        const float amount = v.tuning().damageFactor * (impactSpeed / 100.0f);
        const auto front = v.getFront();
        const float inverse = 1.0f / impactSpeed;
        const float frontDot =
            impact[0] * inverse * front[0] + impact[1] * inverse * front[1] + impact[2] * inverse * front[2];
        auto &value = deformationWords[frontDot >= 0.0f ? 0 : 1];
        value = std::min(1.0f, amount + value);
    }
};

// ---------------------------------------------------------------- OG-485: a Character's body
struct CityCharacterBody::Impl {
    CityVehicleWorld::Impl *world = nullptr; // NULL once the world went (~CityVehicleWorld destroyed the body)
    b2World *physics = nullptr;
    CityCharacterBody *self = nullptr;
    bool player = false;
    // The NPC's Box2DUserInfo owner (LevelObject::s_type category 5); the player's is the world's playerIdentity.
    RetailPhysicsOwnerState ownerState{5, 0, 0, 0};
    RetailPhysicsOwnerState *owner = &ownerState;
    // initPhysic's `new PhysicAttributes(1, body)` of an NPC without one (0x2f45ea): its pool index + 1 is the group.
    // OG-644: with its jump state (declared first: ownAttributes borrows it).
    std::unique_ptr<RetailJumpController> ownJump;
    std::unique_ptr<RetailHeightController> ownAttributes;
    RetailJumpController *jump = nullptr; // CityCharacterBody::bindJump
    // The live Box2DUserInfo reads ContactFilter::ShouldCollide makes (GetPosition().Z, the stored root height, the
    // FindAMesh node's transformed box), as the owner last set them (setVertical).
    struct Reads final : RetailPhysicsOwnerReads, RetailPhysicsNodeReads {
        const RetailPhysicsOwnerState *identity = nullptr;
        float z = 0, root = 0;
        RetailPhysicsZBounds box{0, 0};
        const RetailPhysicsOwnerState &ownerIdentity() const override { return *identity; }
        float getPositionZCm() const override { return z; }
        float storedRootHeightCm() const override { return root; }
        RetailPhysicsZBounds transformedBoundingBoxCm() const override { return box; }
    };
    std::shared_ptr<Reads> reads = std::make_shared<Reads>();
    std::unique_ptr<RetailPhysicsBodyData> data;
    b2Body *body = nullptr;
    b2FilterData filter{}; // the shape's filter as created (resetCollisions restores it)
    bool removed = false;
    CharacterBodyHost *host = nullptr;
    // ContactListener::Add's Character record: +196 lastHitVehicle, PlayerTest +372.
    RetailContactCharacterState contact{nullptr, 0};
    // The NPC record of Add / Persist's retarget: +428, the path, +356 refreshed at each read; the accumulated normal
    // (NPC +0x?? the Persist sum) kept between contacts.
    RetailContactNpcState npc{0, false, 0, {0, 0, 0}};

    CharacterBodyHost &requireHost(const char *callee) const {
        if (!host)
            throw std::logic_error(std::string("OG-485: ") + callee + " reached a Character body with no bound Character.");
        return *host;
    }
    b2Body &requireBody(const char *callee) const {
        if (!body)
            throw std::logic_error(std::string("OG-485: ") + callee + " on a Character body whose world went.");
        return *body;
    }
    void destroy() {
        // Character::cleanPhysic 0x2f2fe1 deletes the user data (0x2f2ffa) before DestroyBody (0x2f300c); natively the
        // body goes first so ContactListener::Remove still sees its record.
        if (body && physics)
            physics->DestroyBody(body);
        body = nullptr;
        data.reset();
    }
};

// ---------------------------------------------------------------- the world part
struct CityVehicleWorld::Impl final : RetailContactHost {
    RetailContactListener contactListener{*this};
    RetailContactFilter contactFilter{[this]() -> const RetailPhysicsOwnerState * { return playerOwner(); },
                                      [this](RetailPhysicsOwnerState &owner, b2Shape &shape) {
                                          jumpShape(owner, shape);
                                      }};
    // OG-435: every Vehicle of this world in registration order (GS3DStuff::update's eligible vector follows the
    // GameObjectManager list; CityRender has no such list, so the order is the order the cars were created).
    std::vector<CityVehiclePhysics::Impl *> cars;
    b2World *physicsWorld = nullptr; // PhysicAttributes::s_world of the cars
    RetailWorldStepState stepState;
    std::unique_ptr<RetailWorldUpdate> update;
    double clockMs = 0;
    std::uint32_t lastMs = 0;
    std::uint64_t frames = 0; // OG-441: world frames stepped (CityVehiclePhysics::worldFrames)
    std::function<void(RetailVehicle &)> vehicleReleased; // OG-472: CityVehicleWorld::setVehicleReleased
    // OG-509: CityVehicleWorld::setExplosionAnimators, and the p_smoke_00 / p_fire_00 pool roots' first animator
    // timelines (their constructAnimator's CTimelineController range; none: the database has no animation of them).
    RetailColladaAnimatorDatabase *explosionAnimators = nullptr;
    std::optional<RetailVehicleTimeline> smokeTimeline, fireTimeline;
    // OG-531: the cop_lights.bdae pool root's first animator timeline range (Vehicle +884, the siren tail's timeline).
    std::optional<RetailVehicleTimeline> copLightsTimeline;
    // OG-485: PlayerTest::GetPlayer()'s one Box2DUserInfo owner (LevelObject::s_type category 8): the player's body
    // (CityCharacterBody) and every car's setDriver identity while the player drives it.
    RetailPhysicsOwnerState playerIdentity{8, 0, 0, 0};
    // OG-489: Character +196 of a car that left the world (~CityVehiclePhysics): the original's pooled Vehicle stays in
    // memory, disabled by its despawn (LevelObject::OnDespawn: +4 &= ~1), while CityRender destroys it.
    RetailPhysicsOwnerState goneVehicle{3, 0, 0, 0};
    // OG-485: the Characters' bodies of this world in registration order.
    std::vector<CityCharacterBody::Impl *> characters;
    CityCharacterBody::Impl *characterOf(const RetailPhysicsOwnerState &owner) const {
        for (auto *c : characters)
            if (c->owner == &owner)
                return c;
        return nullptr;
    }
    CityCharacterBody::Impl &ownedCharacter(const RetailPhysicsOwnerState &owner, const char *callee) const {
        auto *c = characterOf(owner);
        if (!c)
            unreachable(callee);
        return *c;
    }
    CityCharacterBody::Impl *playerCharacter() const {
        for (auto *c : characters)
            if (c->player)
                return c;
        return nullptr;
    }
    // GS3DStuff::update's fixed loop exists once a car or a Character registered (RetailWorldUpdate over s_world).
    void ensureUpdate(b2World &world) {
        if (physicsWorld && physicsWorld != &world)
            throw std::logic_error("OG-485: the bodies of a CityVehicleWorld share one PhysicAttributes::s_world.");
        if (!update) {
            physicsWorld = &world;
            update = std::make_unique<RetailWorldUpdate>(world, stepState);
        }
    }
    b2World *staticWorld = nullptr;
    RetailJumpSurfaceSequence sequence; // GS3DStuff's function-local jump ID (one per heightmap context)
    // One CollisionBodyDef: an AddXRef'd scene instance's Plane definitions and Jump catalog, the bodies of
    // its active state and the cm box of its bodies' polygons (the activation test). OG-425 review: the box holds
    // the polygon vertices in world space, not only the body positions: a Plane's vertices lie up to 98 m from its
    // body (the retail city's largest), more than the 90 m activation half-extent.
    struct Owner {
        std::vector<std::unique_ptr<RetailJumpSurfaceDefinition>> planes;
        std::vector<b2Body *> bodies;
        std::unique_ptr<RetailJumpSurfaceCatalog> jumps;
        std::array<float, 2> minimum{1e30f, 1e30f}, maximum{-1e30f, -1e30f};
        bool active = false;
        void include(const b2Vec2 &p) {
            minimum = {std::min(minimum[0], p.x * 100.f), std::min(minimum[1], p.y * 100.f)};
            maximum = {std::max(maximum[0], p.x * 100.f), std::max(maximum[1], p.y * 100.f)};
        }
        void include(const RetailJumpSurfaceDefinition &definition) {
            const b2XForm pose(definition.body.position, b2Mat22(definition.body.angle));
            include(definition.body.position);
            for (int32 k = 0; k < definition.polygon.vertexCount; ++k)
                include(b2Mul(pose, definition.polygon.vertices[k]));
        }
    };
    std::vector<Owner> owners;
    std::map<std::string, std::size_t> ownerIndex;

    void deactivate(Owner &owner) {
        for (auto *body : owner.bodies)
            staticWorld->DestroyBody(body);
        owner.bodies.clear();
        if (owner.jumps)
            owner.jumps->deactivate();
        owner.active = false;
    }
    void activate(Owner &owner) {
        // GS3DStuff::updateVisibility 0x2ddd3c / 0x2ddd48: CreateBody, then CreateShape (no SetMassFromShapes).
        for (const auto &plane : owner.planes) {
            auto *body = staticWorld->CreateBody(&plane->body);
            if (!body)
                throw std::runtime_error("b2World::CreateBody returned NULL for Plane " + plane->identity);
            owner.bodies.push_back(body);
            if (!body->CreateShape(&plane->polygon))
                throw std::runtime_error("b2Body::CreateShape failed for Plane " + plane->identity);
        }
        if (owner.jumps)
            owner.jumps->activate(*staticWorld);
        owner.active = true;
    }
    // OG-441: the vehicle half of the AIManager singleton (AIManager +12's controllers, their EventManager receivers
    // and the RetailAiWorld they read), created at the first AI call; and the player's LevelObject an on-foot pursuit
    // targets (VehicleChasePlayer). VEHICLE.md "OG-441".
    // OG-463: the half is now this world's side of the session's one AIManager (CityAiManager): `boundAi` is the
    // manager (CityVehicleWorld::bindAi, or one of its own at the first AI call without a bind), `ai` the views of this
    // world's cars and the callees their controllers reach. The player's LevelObject moved to the manager.
    struct Ai;
    std::unique_ptr<Ai> ai;
    std::shared_ptr<CityAiManager> boundAi;
    struct DrivingPlayer;
    std::unique_ptr<DrivingPlayer> drivingPlayer; // the Player of a manager this world created for itself
    Ai &vehicleAi();
    CityAiManager &aiManager();
    // The lrand48 stream an AI call outside a world frame draws from (CityVehiclePhysics::spawnTraffic's addAI).
    RetailRandom48 *scopedRandom48 = nullptr;
    RetailRandom48 &random48(const char *callee);
    RetailRandom48 *currentRandom48();
    ~Impl();
    void jumpShape(RetailPhysicsOwnerState &owner, b2Shape &shape) {
        // ContactFilter::ShouldCollide's owner->+24->SetCurrentJumpShape 0x31ccf1 of the Vehicle that owns `owner`.
        for (auto *c : cars)
            if (c->attributes.setCurrentJumpShape(owner, shape))
                return;
        // OG-485, OG-644: a Character's owner +24 is its PhysicAttributes (initPhysic's or PlayerTest's), whose jump state
        // CityCharacterBody::bindJump named.
        if (auto *c = characterOf(owner)) {
            if (!c->jump)
                unreachable("ContactFilter SetCurrentJumpShape 0x31ccf1 of a CityRender Character whose height query "
                            "composes no jump state (CityCharacterBody::bindJump)");
            c->jump->setCurrentShape(shape);
            return;
        }
        unreachable("ContactFilter SetCurrentJumpShape of an owner that is no CityRender Vehicle");
    }
    CityVehiclePhysics::Impl *find(const RetailPhysicsOwnerState &owner) const {
        for (auto *c : cars)
            if (c->self && &owner == &c->self->ownerIdentity())
                return c;
        return nullptr;
    }
    CityVehiclePhysics::Impl &ownedCar(RetailPhysicsOwnerState &owner, const char *callee) {
        auto *c = find(owner);
        if (!c)
            unreachable(callee);
        return *c;
    }
    RetailVehicle &owned(RetailPhysicsOwnerState &owner, const char *callee) { return *ownedCar(owner, callee).self; }
    // The CityPlayback car while the player drives it (PlayerTest::getVehicle); at most one car of the world drives.
    CityVehiclePhysics::Impl *drivingCar() const {
        for (auto *c : cars)
            if (c->driving && c->car)
                return c;
        return nullptr;
    }
    // OG-484: PlayerTest::getVehicle 0x301231 as a read in the world frame sees it: the driving car, or NULL while the
    // frame's callees say getVehicle is NULL (a cinematic during the player's exit: CityVehicleCallees::
    // playerVehicleHidden). Outside a world frame (no callees bound) the driving car.
    CityVehiclePhysics::Impl *playerVehicleCar() const {
        auto *c = drivingCar();
        return c && c->callees && c->callees->playerVehicleHidden ? nullptr : c;
    }
    // OG-485: `advancing` NULL: a frame no car advances (stepCharacters), whose static bodies centre on `center`.
    void step(CityVehiclePhysics::Impl *advancing, const std::array<float, 3> &center, double deltaMs,
              const CityVehicleCallees &callees, CityVehicleStatistics &statistics, const std::function<void()> &input);
    void updateActiveBodies(const std::array<float, 3> &center, float halfExtentCm);
    bool touchesUnfollowedVehicle(CityVehiclePhysics::Impl &car) const;
    // OG-485: the NPC record of Add / Persist's retarget (retargetNpc 0x320c06.., Persist 0x320d..): NPC +428, the
    // path (+300 getPathToFollow), +356 as the Character's host reads them now; the accumulated normal is the body's.
    RetailContactNpcState &npc(RetailPhysicsOwnerState &o) override {
        auto &c = ownedCharacter(o, "ContactListener NPC record of an owner that is no CityRender NPC");
        if (c.player)
            unreachable("ContactListener NPC record of the player");
        auto &host = c.requireHost("ContactListener NPC record");
        c.npc.state428 = host.npcCategory428();
        c.npc.hasPathToFollow = host.npcHasPathToFollow();
        c.npc.flags356 = host.npcFlags356();
        return c.npc;
    }
    RetailContactVehicleState &vehicle(RetailPhysicsOwnerState &o) override {
        return owned(o, "ContactListener vehicle record of an owner that is no CityRender Vehicle").contactState();
    }
    RetailContactRocketState &rocket(RetailPhysicsOwnerState &) override { unreachable("ContactListener rocket record"); }
    // OG-485: the Character record (+196 lastHitVehicle, PlayerTest +372) of a Character's body.
    RetailContactCharacterState &character(RetailPhysicsOwnerState &o) override {
        auto &c = ownedCharacter(o, "ContactListener character record of an owner that is no CityRender Character");
        if (c.player)
            c.contact.playerWord372 = c.requireHost("ContactListener PlayerTest +372").playerCarState372();
        return c.contact;
    }
    // PlayerTest::GetPlayer's identity: one PlayerTest, the owner of the player's body (OG-485) and every car's driver
    // identity while the player drives it.
    RetailPhysicsOwnerState *playerOwner() override { return &playerIdentity; }
    RetailPhysicsOwnerState *playerVehicle() override {
        auto *c = playerVehicleCar(); // OG-484: ContactListener's GetPlayer()->getVehicle()
        return c ? &c->car->ownerIdentity() : nullptr;
    }
    // OG-485: the Character reads of characterVehicle and the retarget, through the body's bound Character.
    CityCharacterBody::CharacterBodyHost &characterHost(RetailPhysicsOwnerState &o, const char *callee) {
        return ownedCharacter(o, callee).requireHost(callee);
    }
    static RetailContactVector vector(const std::array<float, 3> &v) { return {v[0], v[1], v[2]}; }
    static std::array<float, 3> array(const RetailContactVector &v) { return {v.x, v.y, v.z}; }
    RetailContactVector position(RetailPhysicsOwnerState &o) override {
        return vector(characterHost(o, "ContactListener GetPosition of an owner that is no CityRender Character").position());
    }
    RetailContactVector front(RetailPhysicsOwnerState &o) override {
        return vector(characterHost(o, "ContactListener GetFront of an owner that is no CityRender Character").front());
    }
    RetailContactVector right(RetailPhysicsOwnerState &o) override {
        return vector(characterHost(o, "ContactListener GetRight of an owner that is no CityRender Character").right());
    }
    // characterVehicle's vt+0x58 GetSpeed of the car (Vehicle::GetSpeed 0x307ba5, km/h).
    float speed(RetailPhysicsOwnerState &o) override { return owned(o, "ContactListener GetSpeed of a Vehicle").getSpeed(); }
    bool dead(RetailPhysicsOwnerState &o) override {
        if (auto *c = characterOf(o))
            return c->requireHost("ContactListener isDead").dead();
        return owned(o, "ContactListener isDead").isDead();
    }
    bool dying(RetailPhysicsOwnerState &o) override {
        return characterHost(o, "ContactListener isDying of an owner that is no CityRender Character").dying();
    }
    std::int32_t health(RetailPhysicsOwnerState &o) override {
        return characterHost(o, "ContactListener getHealth of an owner that is no CityRender Character").health();
    }
    std::int32_t metatype(RetailPhysicsOwnerState &o) override { return owned(o, "ContactListener GetMetatype").metatype(); }
    RetailContactVector destination(RetailPhysicsOwnerState &o) override {
        return vector(characterHost(o, "ContactListener destination of an owner that is no CityRender NPC").destination());
    }
    void setDestination(RetailPhysicsOwnerState &o, RetailContactVector value, int limitCm) override {
        characterHost(o, "ContactListener Character::setDestination of an owner that is no CityRender NPC")
            .setDestination(array(value), limitCm);
    }
    void runToLocationBase(RetailPhysicsOwnerState &o, RetailContactVector value) override {
        characterHost(o, "ContactListener Character::runToLocation of an owner that is no CityRender NPC")
            .runToLocation(array(value));
    }
    void setTarget(RetailPhysicsOwnerState &o, RetailPhysicsOwnerState &vehicleOwner) override {
        characterHost(o, "ContactListener SetTarget of an owner that is no CityRender NPC")
            .setTarget(owned(vehicleOwner, "ContactListener SetTarget of a Vehicle"));
    }
    void hitByCar(RetailPhysicsOwnerState &o, int direction, float amount, RetailPhysicsOwnerState &vehicleOwner) override {
        characterHost(o, "ContactListener Character::hitByCar of an owner that is no CityRender Character")
            .hitByCar(direction, amount, owned(vehicleOwner, "ContactListener Character::hitByCar of a Vehicle"));
    }
    void lockPlayerControls() override {
        auto *c = playerCharacter();
        if (!c)
            unreachable("ContactListener CControlManager::lock without the player's body");
        c->requireHost("ContactListener CControlManager::lock").lockPlayerControls();
    }
    void playerOnObjectKilled(RetailPhysicsOwnerState &o) override {
        characterHost(o, "ContactListener PlayerTest::onObjectKilled of an owner that is no CityRender NPC")
            .killedByPlayerVehicle();
    }
    // OG-441: ContactListener::Add's sensor branch (0x3206f8 / 0x320752): an AI car's (flags344 0x800) sensor touched
    // the player or the player's car: Vehicle::playHorn 0x312fb9 (retailVehiclePlayHorn) with the frame's lrand48
    // stream and SoundManager.
    void playHorn(RetailPhysicsOwnerState &o) override;
    void explode(RetailPhysicsOwnerState &, bool) override { unreachable("ContactListener explode"); }
    void collision(RetailPhysicsOwnerState &o, RetailContactVector impact, int category) override {
        ownedCar(o, "ContactListener Vehicle::collision of an owner that is no CityRender Vehicle")
            .collide({impact.x, impact.y, impact.z}, category);
    }
    // Add 0x32096e..0x3209c2: a metatype-38 car (GetMetatype 0x316a51, cmp #0x26) touched the player's car:
    // EventManager::raise(EvPlayer {22, +8 = 4}). CityRender's EvPlayer receiver is the WantedLevelManager.
    void raisePlayerEvent4() override {
        const CityVehicleCallees *frame = nullptr;
        for (auto *c : cars)
            if (c->callees)
                frame = c->callees;
        if (!frame || !frame->raisePlayerEvent)
            unreachable("ContactListener EventManager::raise(EvPlayer 22, 4) outside a world frame with its receiver");
        frame->raisePlayerEvent(4);
    }
};

// ---------------------------------------------------------------- OG-441: the vehicle AI
namespace {
// The player's Character as the AI reaches it (Vehicle +140 of an on-foot pursuit, GetPlayer() + 4): a LevelObject whose
// scene node (+16) is a scene of the player's model, placed at the CityRender player pose (GetPosition 0x31684d reads the
// node's cached absolute translation; _processAIFlags 0x312081 drops a target without a scene node).
struct CityPlayerLevelObject final : RetailLevelObject {
    using RetailLevelObject::RetailLevelObject;
    void adoptScene(std::shared_ptr<RetailActorScene> scene) { storeSceneNode(std::move(scene)); }
};
} // namespace

// ---------------------------------------------------------------- OG-463: the session's one AIManager
struct CityAiManager::Impl final : RetailAiWorld {
    // GetPlayer() + 4: one LevelObject for the session (OG-441's PlayerTarget, now the manager's, so the NPC and the
    // vehicle controllers compare their targets with the same object).
    RetailActorGraph graph;
    Clock clock;
    RetailScenePoolManager pools{graph, clock};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    std::shared_ptr<CityPlayerLevelObject> playerLevelObject;
    bool playerScene = false;

    // The WantedLevelManager as the EventManager's first receiver of 22, 16 and 19 (its ctor's attaches).
    struct WantedForwarder final : RetailEventReceiver {
        CityAiManager &owner;
        explicit WantedForwarder(CityAiManager &o) : owner(o) {}
        void onEvent(const RetailEvent &event, RetailEventManager &) override {
            if (!owner.wanted)
                return; // no WantedLevelManager in this session (unit tests)
            const auto *e = dynamic_cast<const RetailAiEvent *>(&event);
            if (!e)
                throw std::logic_error("OG-463: WantedLevelManager::onEvent 0x343141 got an event without the AI layout.");
            owner.wanted(*e);
        }
    };

    // OG-499: the native stand-in cops' CopController / CopVehicleController EvPlayer(22, 2) case (CityAiManager::
    // nativeCops): each unit within 30 m of the player raises the wanted level to 1 (the attackTarget / setAiSpeed of
    // that case is the stand-in's pursuit, which follows the level).
    struct NativeCops final : RetailEventReceiver {
        Impl &impl;
        explicit NativeCops(Impl &i) : impl(i) {}
        void onEvent(const RetailEvent &event, RetailEventManager &) override {
            const auto *e = dynamic_cast<const RetailAiEvent *>(&event);
            if (!e)
                throw std::logic_error("OG-499: a cop's onEvent got an event without the AI layout.");
            if (e->eventId() != 22 || e->value() != 2)
                return;
            auto &owner = impl.owner;
            if (!owner.wanted)
                return; // no WantedLevelManager in this session (unit tests), as the forwarder
            if (!owner.nativeCops)
                throw std::logic_error("OG-499: EvPlayer(22, 2) without the session's native cops (CityAiManager::"
                                       "nativeCops): CopController::onEvent 0x341381 is not bound.");
            for (const auto &unit : owner.nativeCops())
                if (retailCopHearsPlayerShot(impl, unit))
                    retailAiRaiseWantedLevel(impl, 1);
        }
    };

    // EventManager::attach 0x354861 / detach 0x35488d only queue; refresh 0x3548d9 (raise's first call) applies
    // the detaches and then the attaches. A controller attached and gone again before the next raise stays in its
    // group (detach first finds nothing, then the attach adds the deleted receiver). The original deletes the
    // controller in removeAI 0x340671 / 0x3407e5, so it has the same queue. Its Application EventManager is raised
    // from 88 call sites (NPC::Update, Vehicle::_processAIFlags, CControlManager::update, ...); the port raises only
    // the AI events. So in the original a controller's queued attach is applied long before the controller goes.
    // OG-463 deviation: a detach first applies what is queued (refresh, a no-op inside a raise). This changes a
    // raise's receivers only for a receiver attached and detached with no raise between. Queue order is kept, so the
    // WantedLevelManager forwarder stays first. See VEHICLE.md "Deviations and open items" (OG-463).
    struct Binding final : RetailAiEvents {
        RetailEventManager events;
        void attach(std::int32_t id, RetailEventReceiver &r) override { events.attach(id, &r); }
        void detach(std::int32_t id, RetailEventReceiver &r) override {
            events.refresh();
            events.detach(id, &r);
        }
        void raise(const RetailAiEvent &e) override { events.raise(e); }
        RetailEventManager &manager() override { return events; }
    };

    CityAiManager &owner;
    Binding binding;
    WantedForwarder forwarder{owner};
    NativeCops nativeCops{*this};
    Side *npcSide = nullptr;
    Side *pedestrianSide = nullptr; // OG-501
    Side *vehicleSide = nullptr;
    Player *installed = nullptr;
    // OG-531: CityAiManager::foreignObject (no side knows it; it is never a controller's subject or target).
    std::shared_ptr<CityPlayerLevelObject> foreign;
    // OG-531: the held crew of CopVehicleController's EvNPCVehicle 23 case (CityAiManager::crewHeld).
    struct HeldCrew final : RetailAiNpc {
        std::uint64_t exits = 0;
        [[noreturn]] static void heldCrewCall(const char *member) {
            throw std::logic_error(std::string("OG-531: ") + member + " of the held cop crew (GameObjectManager::"
                                   "spawnNPCInVehicle 0x316331 has no CityRender NPC; WANTED.md \"OG-531\").");
        }
        // Character::getOutOfVehicle(true, false) 0x2f4ead: counted (the crew stays held: no Character to walk out).
        void getOutOfVehicle(bool, bool) override { ++exits; }
        RetailAiObject object() override { heldCrewCall("LevelObject"); }
        std::uint32_t &flags356() override { heldCrewCall("NPC +356"); }
        std::int32_t category428() override { heldCrewCall("NPC +428"); }
        std::uint32_t flags4() override { heldCrewCall("LevelObject +4"); }
        std::uint32_t &movementFlags() override { heldCrewCall("Character +236"); }
        RetailAiObject target() override { heldCrewCall("Character +260"); }
        RetailAiPoint searchOrigin() override { heldCrewCall("NPC +360"); }
        std::array<float, 4> rotation372() override { heldCrewCall("NPC +372"); }
        void goToNextPoint(bool) override { heldCrewCall("NPC::goToNextPoint"); }
        void wait(std::int32_t) override { heldCrewCall("NPC::wait"); }
        void goToLocation(const RetailAiPoint &) override { heldCrewCall("NPC::goToLocation"); }
        void runToLocation(const RetailAiPoint &) override { heldCrewCall("NPC::runToLocation"); }
        void setTarget(RetailAiObject) override { heldCrewCall("NPC::SetTarget"); }
        void attackTarget(RetailAiObject) override { heldCrewCall("NPC::attackTarget"); }
        void goToVehicle(RetailAiObject, bool, bool, bool, bool) override { heldCrewCall("NPC::goToVehicle"); }
        void clearOnAlert() override { heldCrewCall("NPC::clearOnAlert"); }
        void freeze() override { heldCrewCall("NPC::freeze"); }
        void flee(const RetailAiPoint &) override { heldCrewCall("NPC::flee"); }
        void goToIdle() override { heldCrewCall("Character::goToIdle"); }
        bool canSeeLevelObject(RetailAiObject, RetailAiPoint &) override { heldCrewCall("LevelObject::canSeeLevelObject"); }
        void setRotation(const std::array<float, 4> &) override { heldCrewCall("LevelObject::SetRotation"); }
        std::int32_t weaponType() override { heldCrewCall("Weapon::getWeaponType"); }
        RetailAiPoint position() override { heldCrewCall("NPC::GetPosition"); }
        RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint &) override {
            heldCrewCall("PhysicAttributes::GetNextRandomPos");
        }
        bool isEnabled() override { heldCrewCall("LevelObject::isEnabled"); }
        void enable() override { heldCrewCall("NPC::Enable"); }
        void disable() override { heldCrewCall("NPC::Disable"); }
        bool sceneVisible() override { heldCrewCall("ISceneNode::isVisible"); }
        void show() override { heldCrewCall("Character::show"); }
    } heldCrew;
    // Declared last: AIManager() 0x340129 attaches 17, 18, 20 and 21 after the WantedLevelManager's attaches.
    std::unique_ptr<RetailAiManager> manager;

    explicit Impl(CityAiManager &o) : owner(o) {
        tables.setup();
        playerLevelObject = std::make_shared<CityPlayerLevelObject>(level);
        foreign = std::make_shared<CityPlayerLevelObject>(level);
        binding.attach(22, forwarder);
        binding.attach(16, forwarder);
        binding.attach(19, forwarder);
        binding.attach(22, nativeCops); // OG-499: after the WantedLevelManager, before AIManager()'s attaches
        manager = std::make_unique<RetailAiManager>(binding, *this);
    }
    ~Impl() {
        manager->clean(); // AIManager::clean 0x3406a9 (the controllers detach and go) before the EventManager goes
        manager.reset();
        binding.detach(22, forwarder);
        binding.detach(16, forwarder);
        binding.detach(19, forwarder);
        binding.detach(22, nativeCops);
    }

    Player &needPlayer() {
        if (installed)
            return *installed;
        if (owner.fallback)
            return *owner.fallback;
        throw std::logic_error("OG-463: an AIManager controller read PlayerTest outside a CityPlayback AI scope.");
    }

    // ---- RetailAiWorld
    RetailAiObject player() override { return needPlayer().exists() ? playerObjectAt() : nullptr; }
    RetailAiObject playerObjectAt() { return playerLevelObject.get(); }
    std::uint32_t playerFlags240() override { return needPlayer().seated() ? 0x400u : 0u; }
    RetailAiObject playerVehicle() override { return needPlayer().vehicle(); }
    RetailAiPoint objectPosition(RetailAiObject object) override {
        if (!object)
            throw std::logic_error("OG-463: GetPosition (vt+0x30) of a NULL AI object.");
        if (object == playerLevelObject.get() || object == playerVehicle()) {
            // The player (or his car) as the NPC side places them (the CityPlayback pose: MeleeNpc's player, the
            // car's pose while he is seated); without an NPC side, the LevelObject's own GetPosition.
            if (npcSide)
                if (auto position = npcSide->playerPosition())
                    if (object == playerLevelObject.get() || needPlayer().seated())
                        return *position;
            // OG-499: without an NPC side (no fight), the installed Player's pose (the CityPlayback player).
            if (object == playerLevelObject.get())
                if (auto position = needPlayer().position())
                    return *position;
            return object->getPosition();
        }
        if (vehicleSide && vehicleSide->vehicle(object))
            return object->getPosition();
        for (auto *side : {npcSide, pedestrianSide})
            if (side)
                if (auto position = side->objectPosition(object))
                    return *position;
        throw std::logic_error("OG-463: GetPosition of an AI object no side of the AIManager knows.");
    }
    // OG-531: PlayerTest +312 / +368 / +372 (CopVehicleController::onEvent 0x341a3d's EvNPCVehicle 23 guard) through the
    // installed Player.
    RetailAiObject playerUnknown312() override { return needPlayer().object312(); }
    RetailAiObject playerUnknown368() override { return needPlayer().object368(); }
    bool playerUnknown372() override { return needPlayer().carState372(); }
    // OG-499: the session's WantedLevelManager (CityAiManager::wantedLevel / processWantedLevel).
    std::int32_t &wantedLevel() override {
        if (!owner.wantedLevel)
            unreachable("WantedLevelManager +8 (CopController / CopVehicleController)");
        return owner.wantedLevel();
    }
    void processWantedLevel() override {
        if (!owner.processWantedLevel)
            unreachable("WantedLevelManager::_processWantedLevel 0x342e05");
        owner.processWantedLevel();
    }
    std::int32_t lrand48() override {
        for (auto *side : {npcSide, pedestrianSide, vehicleSide})
            if (side)
                if (auto *random = side->random48())
                    return static_cast<std::int32_t>(random->lrand48());
        if (owner.applicationRandom48)
            if (auto *random = owner.applicationRandom48())
                return static_cast<std::int32_t>(random->lrand48());
        throw std::logic_error("OG-463: an AIManager controller drew lrand48 without the application lrand48 stream.");
    }
    // OG-531: GameObjectManager::spawnNPCInVehicle 0x316331 of CopVehicleController::onEvent's EvNPCVehicle 23 case
    // (metatype 48 FatCop, -1). CityAiManager::crewHeld: the held crew (getOutOfVehicle counted, nothing else of it
    // reachable). Only that case and metatype reach it.
    // OG-537: the renderer's crew NPC (CityAiManager::spawnCrew) when it has one for the car.
    RetailAiNpc *spawnNpcInVehicle(RetailAiVehicle &vehicle, std::int32_t metatype, std::int32_t slot) override {
        if (metatype != 48 || slot != -1)
            unreachable("GameObjectManager::spawnNPCInVehicle 0x316331 of a metatype other than the FatCop crew");
        if (owner.spawnCrew) {
            auto *bound = dynamic_cast<RetailAiVehicleBinding *>(&vehicle);
            if (!bound)
                throw std::logic_error("OG-537: spawnNPCInVehicle of a car the vehicle side does not bind.");
            if (auto *crew = owner.spawnCrew(bound->vehicleObject()))
                return crew;
        }
        return &heldCrew;
    }
    void gomRemove(RetailAiNpc &) override { unreachable("GameObjectManager Remove (VehicleController state 11)"); }
    void gomAdd(RetailAiNpc &, std::int32_t) override { unreachable("GameObjectManager::Add 0x31502d"); }
    void invalidAiType(std::int32_t type) override {
        throw std::logic_error("AIManager was asked to addAI on an invalid AI Type: " + std::to_string(type));
    }
    RetailAiNpc *npc(RetailAiObject object) override {
        for (auto *side : {npcSide, pedestrianSide})
            if (side)
                if (auto *found = side->npc(object))
                    return found;
        return vehicleSide ? vehicleSide->npc(object) : nullptr;
    }
    RetailAiVehicle *vehicle(RetailAiObject object) override {
        if (vehicleSide)
            if (auto *found = vehicleSide->vehicle(object))
                return found;
        return npcSide ? npcSide->vehicle(object) : nullptr;
    }
};

CityAiManager::CityAiManager() : state(std::make_unique<Impl>(*this)) {}
CityAiManager::~CityAiManager() = default;
RetailAiManager &CityAiManager::manager() { return *state->manager; }
RetailEventManager &CityAiManager::eventManager() { return state->binding.events; }
const RetailAiManager &CityAiManager::manager() const { return *state->manager; }
void CityAiManager::raise(const RetailAiEvent &event) { state->binding.raise(event); }
std::int32_t CityAiManager::npcCategory(RetailLevelObject *object) {
    for (auto *side : {state->npcSide, state->pedestrianSide})
        if (side)
            if (const auto category = side->npcCategory(object))
                return *category;
    throw std::logic_error("OG-463: EvNPC from an NPC the AIManager's NPC side does not know (NPC +428).");
}
void CityAiManager::setNpcSide(Side *side) {
    if (side && state->npcSide && state->npcSide != side)
        throw std::logic_error("OG-463: a second NPC side for one AIManager.");
    state->npcSide = side;
}
void CityAiManager::setPedestrianSide(Side *side) {
    if (side && state->pedestrianSide && state->pedestrianSide != side)
        throw std::logic_error("OG-501: a second pedestrian side for one AIManager.");
    state->pedestrianSide = side;
}
void CityAiManager::setVehicleSide(Side *side) {
    if (side && state->vehicleSide && state->vehicleSide != side)
        throw std::logic_error("OG-463: a second CityVehicleWorld for one AIManager.");
    state->vehicleSide = side;
}
CityAiManager::Side *CityAiManager::vehicleSide() const { return state->vehicleSide; }
CityAiManager::PlayerScope::PlayerScope(CityAiManager &a, Player &player) : ai(a), saved(a.state->installed) {
    ai.state->installed = &player;
}
CityAiManager::PlayerScope::~PlayerScope() { ai.state->installed = saved; }
RetailLevelObject *CityAiManager::playerObject() { return state->playerLevelObject.get(); }
RetailLevelObject *CityAiManager::foreignObject() { return state->foreign.get(); }
std::uint64_t CityAiManager::crewHeld() const { return state->heldCrew.exits; }
RetailLevelObject *CityAiManager::Player::object312() { unreachable("PlayerTest +312 (no CityRender player word)"); }
RetailLevelObject *CityAiManager::Player::object368() { unreachable("PlayerTest +368 (no CityRender player word)"); }
bool CityAiManager::Player::carState372() { unreachable("PlayerTest +372 (no CityRender car state)"); }
RetailLevelObject *CityAiManager::playerVehicleObject() { return state->playerVehicle(); }
void CityAiManager::adoptPlayerScene(const CityActor &player) {
    if (state->playerScene)
        return;
    // The AI reads only the scene root's absolute translation (GetPosition) and its presence (_processAIFlags'
    // sceneNode test); CityRender draws the player itself, so the scene is the root node of the player's model
    // path alone (no visual scene, skins or animators).
    auto source = std::make_shared<RetailActorSceneSource>();
    source->model.path = player.model.path.empty() ? player.name : player.model.path;
    state->playerLevelObject->adoptScene(std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(std::move(source)),
                                                                 RetailActorNodeFactory::gameFactory));
    state->playerScene = true;
}
bool CityAiManager::playerHasScene() const { return state->playerScene; }
void CityAiManager::placePlayer(const std::array<float, 3> &position) {
    if (state->playerScene)
        state->playerLevelObject->setPosition(position); // LevelObject::SetPosition (vt+0x40): the node, updateAbsolutePosition
}

// PlayerTest of a manager a CityVehicleWorld created for itself (no CityPlayback): the world's driving car is the
// seat and getVehicle (OG-441's answers), the player exists.
struct CityVehicleWorld::Impl::DrivingPlayer final : CityAiManager::Player {
    Impl &world;
    explicit DrivingPlayer(Impl &w) : world(w) {}
    bool exists() override { return true; }
    bool seated() override { return world.drivingCar() != nullptr; }
    RetailVehicle *vehicle() override {
        auto *c = world.playerVehicleCar(); // OG-484: getVehicle's cinematic NULL
        return c ? c->car.get() : nullptr;
    }
};

// This world's side of the AIManager: one RetailAiVehicleBinding per car whose controller is in the manager's vehicle
// list, and the callees the controllers reach.
struct CityVehicleWorld::Impl::Ai final : CityAiManager::Side, RetailAiVehicleBindingHost, RetailRandomPositionSource {
    Impl &world;
    std::shared_ptr<CityAiManager> owner;
    RetailAiManager &manager;
    std::map<const RetailVehicle *, std::unique_ptr<RetailAiVehicleBinding>> views;
    std::unique_ptr<RetailRandomPosition> randomPosition;
    const RetailHeightTerrain *randomTerrain = nullptr;

    Ai(Impl &w, std::shared_ptr<CityAiManager> m) : world(w), owner(std::move(m)), manager(owner->manager()) {
        owner->setVehicleSide(this);
    }
    // AIManager::removeAI 0x340671 of every car of this world (each Vehicle::clean's first statement), then the side
    // leaves the manager.
    ~Ai() {
        for (auto &[vehicle, binding] : views)
            manager.removeAI(*binding);
        views.clear();
        owner->setVehicleSide(nullptr);
    }
    Ai(const Ai &) = delete;
    Ai &operator=(const Ai &) = delete;

    RetailAiVehicleBinding &view(CityVehiclePhysics::Impl &car) {
        auto &slot = views[car.car.get()];
        if (!slot)
            slot = std::make_unique<RetailAiVehicleBinding>(*car.car, *this);
        return *slot;
    }
    RetailAiVehicleBinding *existing(const RetailVehicle *vehicle) {
        const auto found = views.find(vehicle);
        return found == views.end() ? nullptr : found->second.get();
    }
    CityVehiclePhysics::Impl &carOf(RetailVehicle &vehicle, const char *callee) {
        for (auto *c : world.cars)
            if (c->car.get() == &vehicle)
                return *c;
        unreachable(callee);
    }
    const RetailVehicleController *controllerOf(const RetailVehicle *vehicle) const {
        for (const auto &controller : manager.vehicleControllers()) {
            auto *bound = dynamic_cast<RetailAiVehicleBinding *>(&controller->controlled());
            if (bound && &bound->vehicleObject() == vehicle)
                return controller.get();
        }
        return nullptr;
    }
    std::optional<std::uint32_t> state(const RetailVehicle *vehicle) const {
        const auto *controller = controllerOf(vehicle);
        return controller ? std::optional<std::uint32_t>(controller->stateValue()) : std::nullopt;
    }
    std::size_t controllers() const {
        std::size_t count = 0;
        for (const auto &[vehicle, binding] : views)
            count += controllerOf(vehicle) ? 1 : 0;
        return count;
    }

    // ---- CityAiManager::Side
    RetailAiVehicle *vehicle(RetailAiObject object) override {
        for (auto &[vehicle, binding] : views)
            if (object && binding->object() == object)
                return binding.get();
        return nullptr;
    }
    RetailRandom48 *random48() override { return world.currentRandom48(); }
    // ---- RetailRandomPositionSource: GetNextRandomPos 0x31cf75's lrand48 (the application stream).
    std::int32_t lrand48() override {
        return static_cast<std::int32_t>(world.random48("libc lrand48 (vehicle AI)").lrand48());
    }

    // ---- RetailAiVehicleBindingHost
    // Vehicle +696 as the controllers' NPC: CityRender seats no NPC Character object in the cars the AI drives (the
    // race rival and the traffic have no drawn driver; the Cooper's driver is CityRender's occupant flag), so
    // VehicleController::switchState(11) finds none and only stores the state, as the original does for +696 NULL.
    // OG-686: a traffic car has one from the opened door to the pull-out; its tables (civVehicle, copVehicle) have no row
    // into state 11, and the police deployment (EvNPCVehicle 23) leaves a spawned NPC (+4 0x80) alone.
    RetailAiNpc *driverNpc(RetailVehicle &) override { return nullptr; }
    void setDriver(RetailVehicle &, RetailAiNpc *) override { unreachable("Vehicle::setDriver 0x308e49 (vehicle AI)"); }
    RetailAiPoint nextRandomPos(RetailVehicle &vehicle, std::int32_t slot, std::int32_t mode,
                                const RetailAiPoint &from) override {
        // getPhysicAttributes() (+24) -> GetNextRandomPos(slot, mode, position) 0x31cf75 on the car's PhysicInfo.
        auto &car = carOf(vehicle, "PhysicAttributes::GetNextRandomPos of a Vehicle outside the world");
        auto *attributes = vehicle.physicAttributesObject();
        if (!attributes)
            throw std::logic_error("Vehicle GetNextRandomPos: the Vehicle's PhysicAttributes (+24) is NULL.");
        if (slot < 0)
            throw std::logic_error("Vehicle GetNextRandomPos: negative PhysicInfo slot.");
        if (randomTerrain != &car.terrain || !randomPosition) {
            randomPosition = std::make_unique<RetailRandomPosition>(car.terrain, *this);
            randomTerrain = &car.terrain;
        }
        return randomPosition->next(car.attributes.heightController(*attributes), static_cast<std::size_t>(slot), mode,
                                    from);
    }
};

CityVehicleWorld::Impl::~Impl() {
    // OG-485: a Character body outliving its world loses its b2Body (the world's owner destroys it first).
    for (auto *c : characters) {
        c->destroy();
        c->world = nullptr;
    }
    characters.clear();
    ai.reset(); // AIManager::removeAI of this world's cars before the static bodies go
    if (boundAi && boundAi->fallback == drivingPlayer.get())
        boundAi->fallback = nullptr;
    if (staticWorld)
        for (auto &owner : owners)
            if (owner.active)
                deactivate(owner);
}

CityAiManager &CityVehicleWorld::Impl::aiManager() {
    if (!boundAi) {
        // No CityPlayback bound this world: AIManager::getInstance 0x2dbae9's first call (AIManager() 0x340129) for
        // this world alone, whose PlayerTest is the world's driving car.
        boundAi = std::make_shared<CityAiManager>();
        drivingPlayer = std::make_unique<DrivingPlayer>(*this);
        boundAi->fallback = drivingPlayer.get();
    }
    return *boundAi;
}

CityVehicleWorld::Impl::Ai &CityVehicleWorld::Impl::vehicleAi() {
    if (!ai) {
        aiManager();
        ai = std::make_unique<Ai>(*this, boundAi);
    }
    return *ai;
}

RetailRandom48 *CityVehicleWorld::Impl::currentRandom48() {
    if (scopedRandom48)
        return scopedRandom48;
    for (auto *c : cars)
        if (c->callees && c->callees->random48)
            return c->callees->random48;
    // OG-531: a controller call outside a world frame and a spawn (the WantedLevelManager's EvWantedLevelChanged /
    // EvWantedEscaped raise reaching a police car's CopVehicleController: pursue's lrand48, switchState(1)'s
    // GetNextRandomPos): the session's application stream (CityAiManager::applicationRandom48).
    if (boundAi && boundAi->applicationRandom48)
        return boundAi->applicationRandom48();
    return nullptr;
}

RetailRandom48 &CityVehicleWorld::Impl::random48(const char *callee) {
    if (auto *random = currentRandom48())
        return *random;
    throw std::logic_error(std::string("OG-441: ") + callee + " reached outside a world frame without the application "
                                                              "lrand48 stream.");
}

void CityVehicleWorld::Impl::playHorn(RetailPhysicsOwnerState &o) {
    auto &car = ownedCar(o, "ContactListener Vehicle::playHorn of an owner that is no CityRender Vehicle");
    auto &v = *car.self;
    auto &random = random48("Vehicle::playHorn 0x312fb9 lrand48");
    const auto id = retailVehicleHornSound(v, [&random] { return static_cast<std::int32_t>(random.lrand48()); });
    car.playSound(id, false, true); // +0x8c = 1; playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL); +0x8c = 0
    v.contactState().turnSoundPlaying = true; // 0x31301e strb 1, +792
}

RetailVehicle *CityVehiclePhysics::Impl::playerVehicle() {
    auto *c = contacts.impl().playerVehicleCar(); // OG-484: NULL in a cinematic during the exit (0x301231)
    return c ? c->car.get() : nullptr;
}

// OG-509: Vehicle::loadExplosion 0x309045's CColladaDatabase::constructAnimator 0x298068.
std::shared_ptr<RetailActorSceneAnimator> CityVehiclePhysics::Impl::constructAnimator(const std::string &name) {
    auto *database = contacts.impl().explosionAnimators;
    if (!database)
        return nullptr;
    explosion = database->constructAnimator(name);
    return explosion;
}

void CityVehiclePhysics::Impl::loadDoorAnimators(RetailVehicle &v, RetailActorScene &scene) {
    auto *database = contacts.impl().explosionAnimators;
    if (!database)
        return;
    std::array<std::shared_ptr<RetailColladaAnimator>, 2> doors;
    const std::array<const std::string *, 2> names{&v.tuning().leftDoorAnimation, &v.tuning().rightDoorAnimation};
    for (std::size_t side = 0; side < doors.size(); ++side) {
        doors[side] = database->constructAnimator(*names[side]);
        if (!doors[side])
            throw std::runtime_error("Vehicle::Load 0x3101aa: no door animator in \"" + *names[side] +
                                     "\" (original NULL drop).");
    }
    v.bindDoorAnimators(doors[0].get(), doors[1].get());
    for (auto &door : doors) {
        scene.root().addAnimator(door);
        for (const auto &track : door->source().tracks)
            doorTargets.insert(track.target);
    }
}

std::optional<RetailVehicleTimeline> CityVehiclePhysics::Impl::timeline(RetailVehicle &, RetailVehicleNode node) {
    auto &effect = effectNode(node, "(*getAnimators().begin())->getTimelineCtrl() of a Vehicle node");
    auto &part = contacts.impl();
    const auto &range = node == RetailVehicleNode::repairGlass ? part.smokeTimeline : part.fireTimeline;
    if (range) { // OG-511: the range the renderer runs the node's timeline in
        effect.timelineStartMs = range->start;
        effect.timelineEndMs = range->end;
    }
    return range;
}

void CityVehiclePhysics::Impl::siren(RetailVehicle &, bool on) {
    if (!effects.hasSirenNode)
        throw std::logic_error("OG-531: UpdatePhysic's siren tail of a car without +884 (no smoke dummy: the "
                               "original dereferences NULL).");
    auto &node = effects.siren;
    const auto timeline = contacts.impl().copLightsTimeline; // the pool root's first animator (none: NULL)
    if (on) {
        ++sirenOnCalls;
        if (node.visible)
            return;
        effects.sirenBackfaceCulling = false; // SetMaterialFlag(0x200 EMF_BACK_FACE_CULLING, false)
        node.lighting = false;                // SetMaterialFlag(2 EMF_LIGHTING, false)
        node.materialType = 13;               // SetMaterialType(13)
        node.visible = true;
        if (timeline) {
            effects.sirenLooping = true;
            node.timelineStartMs = timeline->start;
            node.timelineEndMs = timeline->end;
            node.timelineMs = timeline->start;
            ++node.jumps;
            node.timelineScale = 1.0f;
        }
        return;
    }
    ++sirenOffCalls;
    node.visible = false;
    if (timeline) {
        effects.sirenLooping = false;
        node.timelineStartMs = timeline->start;
        node.timelineEndMs = timeline->end;
        node.timelineMs = timeline->start;
        ++node.jumps;
        node.timelineScale = 0.0f;
    }
}
const RetailLevelObject *CityVehiclePhysics::Impl::playerUnknown312() {
    return contacts.impl().vehicleAi().manager.context().world.playerUnknown312();
}

bool CityVehiclePhysics::Impl::playerUnknown372() {
    return contacts.impl().vehicleAi().manager.context().world.playerUnknown372();
}

// OG-531: LevelObject::canSeeLevelObject 0x317381 (retailLevelObjectCanSeeLevelObject) of this car toward its AI target
// over PhysicAttributes::s_world (the world's static bodies, cars and Characters). The objects the test can name: this
// car (its own PhysicAttributes), the world's other cars (category 3, their Box2DUserInfo owner; Vehicle::getDriver: the
// player for the car he drives, else NULL: CityRender's traffic cars carry no driver NPC) and the AIManager's player
// LevelObject (PlayerTest, category 8: the world's player identity). Any other object stops.
bool CityVehiclePhysics::Impl::canSeeLevelObject(RetailVehicle &v, RetailLevelObject &target, RetailVehiclePoint &point) {
    auto &w = contacts.impl();
    auto &ai = w.vehicleAi().manager.context().world;
    struct Host final : RetailRaycastHost {
        CityVehiclePhysics::Impl &self;
        RetailVehicle &own;
        CityVehicleWorld::Impl &w;
        RetailAiWorld &ai;
        Host(CityVehiclePhysics::Impl &s, RetailVehicle &v, CityVehicleWorld::Impl &world, RetailAiWorld &a)
            : self(s), own(v), w(world), ai(a) {}
        RetailVehicle *car(RetailRayObject object) const {
            for (auto *c : w.cars)
                if (c->self && static_cast<const void *>(static_cast<const RetailLevelObject *>(c->self)) == object)
                    return c->self;
            return nullptr;
        }
        bool isPlayer(RetailRayObject object) {
            return object && object == static_cast<const void *>(ai.player());
        }
        [[noreturn]] static void unboundRaycastCall(const char *callee) {
            throw std::logic_error(std::string("OG-531: LevelObject::canSeeLevelObject 0x317381 ") + callee +
                                   " of an object that is no CityRender car or player.");
        }
        b2World &world() override { return self.world; }
        RetailHeightPoint position(RetailRayObject object) override {
            if (auto *c = car(object))
                return c->getPosition();
            if (isPlayer(object))
                return const_cast<RetailLevelObject *>(static_cast<const RetailLevelObject *>(object))->getPosition();
            unboundRaycastCall("GetPosition");
        }
        std::int32_t category(RetailRayObject object) override {
            if (car(object))
                return 3;
            if (isPlayer(object))
                return 8;
            unboundRaycastCall("LevelObject::s_type");
        }
        RetailHeightController &physicAttributes(RetailRayObject object) override {
            if (object != static_cast<const void *>(static_cast<const RetailLevelObject *>(&own)))
                unboundRaycastCall("PhysicAttributes (not the seeing car)");
            auto *attributes = own.physicAttributesObject();
            if (!attributes)
                throw std::logic_error("OG-531: canSeeLevelObject reads PhysicAttributes +24 (NULL in the original crashes).");
            return self.attributes.heightController(*attributes);
        }
        const RetailPhysicsOwnerState *ownerIdentity(RetailRayObject object) override {
            if (!object)
                return nullptr;
            if (auto *c = car(object))
                return &c->ownerIdentity();
            if (isPlayer(object))
                return &w.playerIdentity;
            unboundRaycastCall("Box2DUserInfo owner");
        }
        RetailRayObject ownerObject(const RetailPhysicsOwnerState &) override { unboundRaycastCall("owner object"); }
        RetailRayObject vehicleDriver(RetailRayObject object) override {
            // Vehicle::getDriver (+696): the player for the car he drives (PlayerTest::getVehicle with the seat bit).
            if (!car(object))
                unboundRaycastCall("Vehicle::getDriver");
            if ((ai.playerFlags240() & 0x400u) && static_cast<const void *>(ai.playerVehicle()) == object)
                return ai.player();
            return nullptr;
        }
        RetailRayObject player() override { return ai.player(); }
        RetailRayObject playerVehicle() override { return ai.playerVehicle(); }
        RetailRayObject lockTarget() override { unboundRaycastCall("Lock target"); }
    } host{*this, v, w, ai};
    return retailLevelObjectCanSeeLevelObject(host, static_cast<const RetailLevelObject *>(&v),
                                              static_cast<const RetailLevelObject *>(&target), point);
}

void CityVehiclePhysics::Impl::startExplosionAnimation(RetailVehicle &v) {
    if (!explosion || !explosion->timeline())
        throw std::logic_error("OG-509: Vehicle::explode's explosion animation without the +952 animator.");
    auto *scene = v.sceneNode();
    if (!scene)
        throw std::logic_error("OG-509: Vehicle::explode's addAnimator on a Vehicle without its scene node (+16).");
    scene->root().addAnimator(explosion); // 0x31312a vt+0x7c
    RetailVehicleExplosionStage::startTimeline(
        *explosion->timeline(),
        [](RetailTimeline &, void *data) {
            // VehicleExplosionAnimCallback 0x30a2d1: postExplosion 0x30a2ad of the callback's Vehicle.
            if (!data) throw std::invalid_argument("VehicleExplosionAnimCallback 0x30a2d1 with NULL callbackData.");
            static_cast<CityVehiclePhysics::Impl *>(data)->car->postExplosion();
        },
        this);
    explosionAttached = true;
    effects.explosionAnimation = true;
}

void CityVehiclePhysics::Impl::vehicleDestroyed(RetailVehicle &v) {
    if (auto &part = contacts.impl(); part.ai)
        part.ai->owner->raise(RetailAiEvent(20, 0, &v)); // EvVehicleDestroyed(this): AIManager::onEvent case 20
}

void CityVehiclePhysics::Impl::vehicleDeactivated(RetailVehicle &v) {
    if (auto &part = contacts.impl(); part.ai)
        part.ai->owner->raise(RetailAiEvent(21, 0, &v)); // EvVehicleDeactivated(this): AIManager::onEvent case 21
}

void CityVehiclePhysics::Impl::raiseVehicleEvent(RetailVehicle &v, std::int32_t type) {
    contacts.impl().vehicleAi().owner->raise(RetailAiEvent(19, type, &v)); // EvNPCVehicle(type, this)
}

std::size_t CityVehicleWorld::aiControllers() const {
    return state->ai ? state->ai->controllers() : 0;
}

void CityVehicleWorld::raisePlayerEvent(std::int32_t value) {
    state->aiManager().raise(RetailAiEvent(22, value, nullptr)); // EvPlayer {22, +8 = state}
}

void CityVehicleWorld::setPlayerPosition(const std::array<float, 3> &position) {
    state->aiManager().placePlayer(position);
}

void CityVehicleWorld::bindAi(std::shared_ptr<CityAiManager> manager) {
    auto &s = *state;
    if (!manager)
        throw std::invalid_argument("OG-463: CityVehicleWorld::bindAi without an AIManager.");
    if (s.boundAi == manager)
        return;
    if (s.ai && s.ai->controllers())
        throw std::logic_error("OG-463: CityVehicleWorld::bindAi while this world's cars hold controllers in another "
                               "AIManager.");
    s.ai.reset();
    if (s.boundAi && s.boundAi->fallback == s.drivingPlayer.get())
        s.boundAi->fallback = nullptr;
    s.drivingPlayer.reset();
    s.boundAi = std::move(manager);
}

CityAiManager &CityVehicleWorld::aiManager() { return state->aiManager(); }
void CityVehicleWorld::setVehicleReleased(std::function<void(RetailVehicle &)> released) {
    state->vehicleReleased = std::move(released);
}
void CityVehicleWorld::setExplosionAnimators(RetailColladaAnimatorDatabase *database) {
    auto &s = *state;
    s.explosionAnimators = database;
    s.smokeTimeline.reset();
    s.fireTimeline.reset();
    s.copLightsTimeline.reset();
    if (!database)
        return;
    // The pool roots' constructScene(true) animator (VEHICLE.md OG-246): its timeline range.
    const auto range = [database](const char *name) -> std::optional<RetailVehicleTimeline> {
        const auto animator = database->constructAnimator(name);
        if (!animator || !animator->timeline())
            return std::nullopt;
        return RetailVehicleTimeline{animator->timeline()->startTime(), animator->timeline()->endTime()};
    };
    s.smokeTimeline = range("./p_smoke_00.bdae");
    s.fireTimeline = range("./p_fire_00.bdae");
    // OG-531: SceneNodeManager::findOrCreatePool("cop_lights.bdae", 8) (Vehicle::grabSceneNode 0x310499) ->
    // constructScene(name, factory)'s CResFileManager::load of that name.
    s.copLightsTimeline = range("cop_lights.bdae");
}

CityVehicleWorld::CityVehicleWorld() : state(std::make_unique<Impl>()) {}
CityVehicleWorld::~CityVehicleWorld() = default;
b2ContactListener &CityVehicleWorld::listener() { return state->contactListener; }
b2ContactFilter &CityVehicleWorld::filter() { return state->contactFilter; }
std::size_t CityVehicleWorld::vehicles() const { return state->cars.size(); }
std::vector<RetailVehicle *> CityVehicleWorld::vehicleList() const {
    std::vector<RetailVehicle *> out;
    for (auto *c : state->cars)
        if (c->self) out.push_back(c->self);
    return out;
}
RetailVehicle *CityVehicleWorld::vehicleOf(const RetailLevelObject *object) const {
    for (auto *c : state->cars)
        if (object && c->self && static_cast<const RetailLevelObject *>(c->self) == object)
            return c->self;
    return nullptr;
}
std::shared_ptr<CityVehiclePhysics> CityVehicleWorld::physicsOf(const RetailVehicle &car) const {
    for (auto *c : state->cars)
        if (c->self == &car)
            return c->owner->shared_from_this();
    return nullptr;
}
RetailVehicle *CityVehicleWorld::vehicleOfOwner(const RetailPhysicsOwnerState &owner) const {
    auto *c = state->find(owner);
    return c ? c->self : nullptr;
}
std::uint64_t CityVehicleWorld::frames() const { return state->frames; }
std::size_t CityVehicleWorld::characterBodies() const { return state->characters.size(); }
RetailPhysicsOwnerState &CityVehicleWorld::playerPhysicsOwner() { return state->playerIdentity; }

void CityVehicleWorld::stepCharacters(double deltaMs, const CityVehicleCallees &callees,
                                      CityVehicleStatistics &statistics, const std::array<float, 3> &center) {
    auto &s = *state;
    if (s.cars.empty() && s.characters.empty())
        throw std::logic_error("OG-485: CityVehicleWorld::stepCharacters without a registered Vehicle or Character.");
    s.step(nullptr, center, deltaMs, callees, statistics, [] {});
}

// ---------------------------------------------------------------- OG-485: CityCharacterBody
CityCharacterBody::CityCharacterBody(CityVehicleWorld &world, b2World &b2, RetailHeightTerrain &terrain, bool player,
                                     const std::array<float, 3> &positionCm, const RetailHeightController *attributes)
    : state(std::make_unique<Impl>()) {
    auto &s = *state;
    auto &w = world.impl();
    if (player && w.playerCharacter())
        throw std::logic_error("OG-485: a second body for PlayerTest::GetPlayer() (one PlayerTest per world).");
    if (!std::isfinite(positionCm[0]) || !std::isfinite(positionCm[1]))
        throw std::invalid_argument("OG-485: a Character body needs a finite position.");
    w.ensureUpdate(b2);
    s.world = &w;
    s.physics = &b2;
    s.self = this;
    s.player = player;
    s.owner = player ? &w.playerIdentity : &s.ownerState;
    std::int16_t group = 0;
    if (attributes) {
        group = static_cast<std::int16_t>(attributes->groupIndex());
    } else if (!player) {
        // initPhysic 0x2f45ea: new PhysicAttributes(1, NULL) when +0x18 is NULL; group = its index + 1 (0x2f4580..).
        s.ownJump = std::make_unique<RetailJumpController>(s.ownerState);
        s.ownAttributes = std::make_unique<RetailHeightController>(terrain, b2, 1, nullptr, s.ownJump.get());
        group = static_cast<std::int16_t>(s.ownAttributes->groupIndex());
    }
    // (the player without a PhysicAttributes: group 0 until setGroupIndex. CityRender passes its playerPhysicAttributes
    // here, made before the body as PlayerTest(b2World*) 0x3038ba..0x3038c8 does (OG-615); only unit tests pass NULL.)
    b2BodyDef definition;
    if (player) {
        // PlayerTest(b2World*) 0x303701: the def at (0, 0) (CityRender places the body at the pose at once) and
        // allowSleep = r9 = 1 (its default).
        definition.position.Set(positionCm[0] / 100.0f, positionCm[1] / 100.0f);
    } else {
        // initPhysic: GetPosition() / 100 (0x2f44e4 / 0x2f44fc), allowSleep 0 (+0x28 strb r6 = 0, 0x2f4502).
        definition.position.Set(positionCm[0] / 100.0f, positionCm[1] / 100.0f);
        definition.allowSleep = false;
    }
    const b2AABB box{{definition.position.x - 0.5f, definition.position.y - 0.5f},
                     {definition.position.x + 0.5f, definition.position.y + 0.5f}};
    if (!b2.InRange(box))
        throw std::runtime_error("OG-485: a Character body's circle outside the world's proxy range.");
    auto *body = b2.CreateBody(&definition);
    if (!body)
        throw std::runtime_error("OG-485: b2World::CreateBody gave no Character body.");
    try {
        b2CircleDef circle;
        circle.localPosition.Set(0.0f, 0.0f);
        circle.radius = 0.5f;          // 0x3f000000
        circle.density = 1.0f;         // 0x3f800000
        circle.friction = 0.3f;        // 0x3e99999a
        circle.restitution = 0.0f;
        circle.isSensor = false;
        circle.filter.categoryBits = player ? 2 : 4; // 0x303956 / 0x2f45e6 player, 0x2f4572 others
        circle.filter.maskBits = 0xffff;
        circle.filter.groupIndex = group;
        s.filter = circle.filter; // Character +0x32 / +0x34 / +0x36 (0x2f4596..0x2f45a4)
        if (!body->CreateShape(&circle))
            throw std::runtime_error("OG-485: b2Body::CreateShape gave no Character circle.");
        body->SetMassFromShapes();
        if (player) {
            // PlayerTest 0x3039a0: SetMass({0.01, the shape centre, the shape inertia}).
            b2MassData mass;
            mass.mass = 0.01f; // 0x3c23d70a
            mass.center = body->GetLocalCenter();
            mass.I = body->GetInertia();
            body->SetMass(&mass);
        }
        s.reads->identity = s.owner;
        s.data = std::make_unique<RetailPhysicsBodyData>(RetailPhysicsBodyData{s.owner, std::nullopt, {0, 0, 0, 0}, false});
        s.data->liveOwner = s.reads;
        s.data->liveNode = s.reads;
        body->SetUserData(s.data.get());
        s.body = body;
    } catch (...) {
        b2.DestroyBody(body);
        throw;
    }
    w.characters.push_back(&s);
}

CityCharacterBody::~CityCharacterBody() {
    auto &s = *state;
    if (s.world) {
        auto &list = s.world->characters;
        list.erase(std::remove(list.begin(), list.end(), &s), list.end());
    }
    s.destroy();
    s.ownAttributes.reset();
}

bool CityCharacterBody::player() const { return state->player; }
bool CityCharacterBody::alive() const { return state->body != nullptr; }
void CityCharacterBody::bind(CharacterBodyHost *host) { state->host = host; }
CityCharacterBody::CharacterBodyHost *CityCharacterBody::host() const { return state->host; }

void CityCharacterBody::place(const std::array<float, 3> &positionCm) {
    auto &s = *state;
    auto &body = s.requireBody("Character::SetPosition");
    // Character::SetPosition 0x2f2c61: SetXForm(position / 100, GetAngle()) then Refilter of every shape.
    body.SetXForm(b2Vec2(positionCm[0] / 100.0f, positionCm[1] / 100.0f), body.GetAngle());
    for (auto *shape = body.GetShapeList(); shape; shape = shape->GetNext())
        s.physics->Refilter(shape);
}

void CityCharacterBody::walk(const std::array<float, 3> &positionCm) {
    auto &body = state->requireBody("the walk of a SpyTarget");
    body.SetXForm(b2Vec2(positionCm[0] / 100.0f, positionCm[1] / 100.0f), body.GetAngle());
}

void CityCharacterBody::setLinearVelocity(float x, float y) {
    state->requireBody("b2Body::SetLinearVelocity").SetLinearVelocity(b2Vec2(x, y));
}

void CityCharacterBody::zeroNpcVelocity() {
    auto &body = state->requireBody("NPC::Update's velocity reset");
    body.SetAngularVelocity(0.0f); // +0x48 (0x2ffef4)
    body.SetLinearVelocity(b2Vec2(0.0f, 0.0f)); // +0x44, +0x40 (0x2ffefa / 0x2ffefc)
}

std::array<float, 2> CityCharacterBody::linearVelocity() const {
    const auto v = state->requireBody("b2Body::GetLinearVelocity").GetLinearVelocity();
    return {v.x, v.y};
}

void CityCharacterBody::setRootVelocity(float x, float y) {
    auto &body = state->requireBody("Character::updateAnimation");
    if (x != 0.0f || y != 0.0f)
        body.WakeUp();
    body.SetLinearVelocity(b2Vec2(x, y));
}

void CityCharacterBody::wakeUp() { state->requireBody("b2Body::WakeUp").WakeUp(); }

float CityCharacterBody::angularVelocity() const {
    return state->requireBody("b2Body::GetAngularVelocity").GetAngularVelocity();
}

void CityCharacterBody::setAngularVelocity(float radiansPerSecond) {
    state->requireBody("b2Body::SetAngularVelocity").SetAngularVelocity(radiansPerSecond);
}

std::array<float, 2> CityCharacterBody::positionCm() const {
    // Character::updatePosition 0x2f42cd: body +4 x 100, +8 x 100 (0x2f42f6..0x2f4304).
    const auto &p = state->requireBody("Character::updatePosition").GetPosition();
    return {p.x * 100.0f, p.y * 100.0f};
}

void CityCharacterBody::removeCollisions() {
    auto &s = *state;
    auto &body = s.requireBody("Character::removeCollisions");
    // Character::removeCollisions 0x2f2b69: each shape whose mask is set gets a zero filter, then Refilter.
    for (auto *shape = body.GetShapeList(); shape; shape = shape->GetNext()) {
        auto filter = shape->GetFilterData();
        if (filter.maskBits) {
            filter.categoryBits = 0;
            filter.maskBits = 0;
            filter.groupIndex = 0;
            shape->SetFilterData(filter);
            s.physics->Refilter(shape);
        }
    }
    s.removed = true;
}

void CityCharacterBody::resetCollisions() {
    auto &s = *state;
    auto &body = s.requireBody("Character::resetCollisions");
    // Character::resetCollisions 0x2f3091: the filter saved at initPhysic (+0x32..+0x36), then Refilter.
    for (auto *shape = body.GetShapeList(); shape; shape = shape->GetNext()) {
        shape->SetFilterData(s.filter);
        s.physics->Refilter(shape);
    }
    s.removed = false;
}

bool CityCharacterBody::collisionsRemoved() const { return state->removed; }

void CityCharacterBody::setGroupIndex(std::int16_t group) {
    auto &s = *state;
    auto &body = s.requireBody("Character body group");
    if (s.filter.groupIndex == group)
        return;
    s.filter.groupIndex = group;
    if (s.removed)
        return; // resetCollisions restores it
    for (auto *shape = body.GetShapeList(); shape; shape = shape->GetNext()) {
        shape->SetFilterData(s.filter);
        s.physics->Refilter(shape);
    }
}

void CityCharacterBody::setVertical(float positionZCm, float rootHeightCm, float boxLowerCm, float boxUpperCm) {
    auto &r = *state->reads;
    r.z = positionZCm;
    r.root = rootHeightCm;
    r.box = {boxLowerCm, boxUpperCm};
}

float CityCharacterBody::mass() const { return state->requireBody("b2Body::GetMass").GetMass(); }
std::int16_t CityCharacterBody::groupIndex() const { return state->filter.groupIndex; }
std::uint16_t CityCharacterBody::categoryBits() const { return state->filter.categoryBits; }
const RetailPhysicsOwnerState &CityCharacterBody::owner() const { return *state->owner; }
b2Body *CityCharacterBody::collisionBody() const { return state->body; }

void CityCharacterBody::bindJump(RetailJumpController *jump) {
    auto &s = *state;
    if (!jump)
        jump = s.ownJump.get();
    if (!jump)
        throw std::logic_error("OG-644: the Character's PhysicAttributes are another owner's; bindJump needs their "
                               "jump state.");
    if (&jump->ownerState() != s.owner)
        throw std::logic_error("OG-644: a jump state of another Box2DUserInfo owner bound to a Character's body.");
    s.jump = jump;
}

float CityCharacterBody::composeHeight(const std::array<float, 3> &pointCm, float ordinaryCm) {
    auto *jump = state->jump;
    return jump ? jump->selectSuccessfulTerrainHeight(pointCm, ordinaryCm, 0) : ordinaryCm;
}

bool CityCharacterBody::checkDestination(const std::array<float, 3> &positionCm, const std::array<float, 3> &destinationCm,
                                         std::array<float, 3> &adjustedCm) {
    auto &s = *state;
    s.requireBody("Character::CheckDestination"); // the world went: no PhysicAttributes::s_world to query
    // LevelObject::canGoToPoint 0x31821a..0x31821e: the PhysicAttributes word +0x18 ->[0] (its pool index), read for a
    // category-0 shape's group test. CityCharacterBody's group is that index + 1 (initPhysic 0x2f4580..0x2f45a4; the
    // player's setGroupIndex). Port-side guard: retail initPhysic always gives the Character PhysicAttributes
    // (0x2f45ea..0x2f45fa allocates one when +0x18 is NULL), so group 0 is a body whose index the port has not bound
    // yet; a NULL +0x18 would fault at 0x31821c on the first category-0 shape. Refuse instead of inventing an index.
    if (s.filter.groupIndex == 0)
        throw std::logic_error("OG-612: Character::CheckDestination with no PhysicAttributes index bound (group 0).");
    // canGoToPoint's GetPosition (vt+0x30): XY and the owner's Z, as RetailVehicle's steering actor stores it.
    s.owner->positionZCm = positionCm[2];
    const RetailSteeringActor actor{*s.owner, b2Vec2(positionCm[0], positionCm[1]), s.filter.groupIndex - 1};
    const auto result =
        retailCheckDestination(*s.physics, actor, {destinationCm[0], destinationCm[1], destinationCm[2]});
    adjustedCm = {result.adjustedCm.x, result.adjustedCm.y, result.adjustedCm.z};
    return result.reachable;
}
bool CityCharacterBody::hitByVehicle() const { return state->contact.lastHitVehicle != nullptr; }
void CityCharacterBody::clearHitByVehicle() { state->contact.lastHitVehicle = nullptr; }
RetailVehicle* CityCharacterBody::lastHitVehicle() const
{
    if (!state->contact.lastHitVehicle || !state->world) return nullptr;
    if (state->contact.lastHitVehicle == &state->world->goneVehicle) return nullptr; // the gone (disabled) car
    auto* car = state->world->find(*state->contact.lastHitVehicle);
    if (!car || !car->self)
        throw std::logic_error("OG-489: Character +196 names an owner that is no Vehicle of this world.");
    return car->self;
}

std::uint32_t CityVehiclePhysics::Impl::realTime() { return contacts.impl().lastMs; }

// OG-435: whether two solid (non-sensor) shapes touch: Box2D 2.0.1's narrow phase (b2Contact::Evaluate's
// b2Collide* functions) at the bodies' current transforms.
static bool cityShapesTouch(b2Shape &first, b2Shape &second) {
    if (first.IsSensor() || second.IsSensor())
        return false;
    b2Manifold manifold{};
    const auto &xf1 = first.GetBody()->GetXForm();
    const auto &xf2 = second.GetBody()->GetXForm();
    const auto polygon = [](b2Shape &s) { return static_cast<const b2PolygonShape *>(&s); };
    const auto circle = [](b2Shape &s) { return static_cast<const b2CircleShape *>(&s); };
    const bool p1 = first.GetType() == e_polygonShape, p2 = second.GetType() == e_polygonShape;
    const bool c1 = first.GetType() == e_circleShape, c2 = second.GetType() == e_circleShape;
    if (p1 && p2)
        b2CollidePolygons(&manifold, polygon(first), xf1, polygon(second), xf2);
    else if (p1 && c2)
        b2CollidePolygonAndCircle(&manifold, polygon(first), xf1, circle(second), xf2);
    else if (c1 && p2)
        b2CollidePolygonAndCircle(&manifold, polygon(second), xf2, circle(first), xf1);
    else if (c1 && c2)
        b2CollideCircles(&manifold, circle(first), xf1, circle(second), xf2);
    return manifold.pointCount > 0;
}

// OG-435: whether a following car's chassis touches a Vehicle of this world that is not itself a following car (the
// player's car, a parked or held car). The candidates are b2World::Query's shapes around the chassis.
bool CityVehicleWorld::Impl::touchesUnfollowedVehicle(CityVehiclePhysics::Impl &car) const {
    auto *body = car.car->body();
    for (auto *shape = body->GetShapeList(); shape; shape = shape->GetNext()) {
        if (shape->IsSensor())
            continue;
        b2AABB box;
        shape->ComputeAABB(&box, body->GetXForm());
        std::array<b2Shape *, 64> found{};
        const auto count = physicsWorld->Query(box, found.data(), static_cast<int32>(found.size()));
        for (int32 i = 0; i < count; ++i) {
            auto *other = found[static_cast<std::size_t>(i)];
            auto *data = static_cast<const RetailPhysicsBodyData *>(other->GetBody()->GetUserData());
            auto *owner = data && data->owner ? find(*data->owner) : nullptr;
            if (!owner || owner == &car || (owner->followMover && !owner->hold))
                continue;
            if (other->GetBody() != owner->car->body())
                continue; // the hull: wheel bodies carry the empty filter (CreateBody 0x30fac9) and touch nothing
            if (cityShapesTouch(*shape, *other))
                return true;
        }
    }
    return false;
}

// OG-435: one frame of GS3DStuff::update 0x2e078d's physics over every Vehicle of the world: updateVisibility's
// static bodies around the advancing car (OG-425 deviation), RetailWorldUpdate::advance (each Vehicle's Update, then
// the fixed loop's UpdatePhysic of each, b2World::Step and stepPhysic of each), then each Vehicle's step and the trail
// manager. Every car reaches the frame's callees (the application lrand48 stream, SoundManager, the EvPlayer
// receiver) and statistics (the AchievementManager calls), as the original's singletons.
void CityVehicleWorld::Impl::step(CityVehiclePhysics::Impl *advancing, const std::array<float, 3> &center,
                                  double deltaMs, const CityVehicleCallees &callees, CityVehicleStatistics &statistics,
                                  const std::function<void()> &input) {
    if (!update)
        throw std::logic_error("OG-435: a CityRender Vehicle world frame without a registered Vehicle or Character.");
    // The integer device milliseconds of the playback clock (RetailWorldUpdate's elapsed is their difference).
    clockMs += std::max(0.0, deltaMs);
    ++frames;
    const auto now = static_cast<std::uint32_t>(std::floor(clockMs));
    const auto elapsed = now - lastMs;
    lastMs = now;
    struct Reset {
        std::vector<CityVehiclePhysics::Impl *> &cars;
        ~Reset() {
            for (auto *c : cars) {
                c->callees = nullptr;
                c->statistics = nullptr;
            }
        }
    } reset{cars};
    for (auto *c : cars) {
        c->clock.now = now;
        c->callees = &callees;
        c->statistics = &statistics;
    }
    input(); // the advancing car's drive input (CDrivingControlHandler events precede GS3DStuff::update)
    struct Vehicles final : RetailWorldVehicles {
        const std::vector<CityVehiclePhysics::Impl *> &cars;
        explicit Vehicles(const std::vector<CityVehiclePhysics::Impl *> &x) : cars(x) {}
        std::size_t size() const override { return cars.size(); }
        void updateFrame(std::size_t i, std::int32_t ms) override { cars.at(i)->car->update(ms); }
        void updatePhysics(std::size_t i, float seconds) override { cars.at(i)->car->updatePhysic(seconds); }
        void synchronizePhysics(std::size_t i) override { cars.at(i)->car->stepPhysic(); }
    } vehicles{cars};
    // GS3DStuff::update's updateVisibility (the CollisionBodyDef bodies around the car; GS3DStuff::load's far plane
    // 9000 cm, see CityVehicleWorld::updateActive) before the fixed physics loop.
    constexpr float collisionVisibilityCm = 9000;
    std::array<float, 3> here = center;
    if (advancing) {
        const auto position = advancing->car->getPosition();
        here = {position[0], position[1], position[2]};
    }
    if (staticWorld)
        updateActiveBodies(here, collisionVisibilityCm);
    else if (advancing)
        throw std::logic_error("CityVehicleWorld::updateActive before createStaticBodies.");
    // OG-485: a pose another owner placed reaches each Character's body before the fixed loop (Character::SetPosition).
    for (auto *c : std::vector<CityCharacterBody::Impl *>(characters))
        if (c->host)
            c->host->beforePhysics(*c->self);
    update->advance(elapsed, vehicles);
    // OG-485: after the fixed loop GS3DStuff::update zeroes GetPlayer()->+0xb8's linear velocity (0x2e09b8..0x2e09c6:
    // +0x44 then +0x40) and, unless the player sits in a car getVehicle answers (+240 & 0x400, 0x2e09ce..0x2e09e2),
    // calls PlayerTest::UpdateSceneNode 0x2e0ad2 (Character::updatePosition: the body's position), before the
    // Vehicle::step loop. An NPC reads its body in its own NPC::Update (NPC::UpdateSceneNode), not here.
    for (auto *c : std::vector<CityCharacterBody::Impl *>(characters)) {
        if (c->player && c->body)
            c->body->SetLinearVelocity(b2Vec2(0.0f, 0.0f));
        if (c->host)
            c->host->afterPhysics(*c->self);
    }
    for (auto *c : cars) {
        c->car->step();   // GS3DStuff::update calls step after the fixed physics loop
        c->trails.update(); // GS3DStuff::update's s_TrailMgr->Update()
    }
    // OG-464: Application::_Draw's CCustomSceneManager::update 0x2d7179 root walk after GS3DStuff::update: each car's
    // scene root (a collada CRootSceneNode, +0x1d8 == 1: ISceneNode::OnAnimate 0x273335) runs its animators,
    // updateAbsolutePosition and its children's OnAnimate, so the CustomSkinnedMeshSceneNode's absolute matrix
    // follows the car. The ContactFilter's vertical test reads that node's getTransformedBoundingBox (0x307fc5:
    // the local box by the cached absolute, no update of its own) at the next frame's pair creation.
    for (auto *c : cars)
        c->graph.animateRoot(now);
    // The follower adapter's hold (CityVehiclePhysics::follow).
    for (auto *c : cars) {
        if (!c->followMover)
            continue;
        auto &v = *c->car;
        const bool held = (v.stopFlags() & 1u) != 0 || v.isDead() || touchesUnfollowedVehicle(*c);
        if (c->hold && !held)
            c->resync = true;
        if (held)
            c->placedPosition.reset(); // the mover's velocity restarts from the Vehicle's pose after the hold
        c->hold = held;
    }
}

std::size_t CityVehicleWorld::staticBodies() const {
    std::size_t count = 0;
    for (const auto &owner : state->owners)
        count += owner.bodies.size() + (owner.jumps ? owner.jumps->bodies().size() : 0);
    return count;
}

void CityVehicleWorld::createStaticBodies(b2World &world, const std::vector<CityStaticBodySource> &sources) {
    auto &s = *state;
    if (s.staticWorld) {
        if (s.staticWorld != &world)
            throw std::logic_error("GS3DStuff::CreateStaticBodies' bodies belong to one PhysicAttributes::s_world.");
        return;
    }
    s.staticWorld = &world;
    for (const auto &source : sources) {
        auto [found, inserted] = s.ownerIndex.try_emplace(source.ownerIdentity, s.owners.size());
        if (inserted)
            s.owners.emplace_back();
        auto &owner = s.owners[found->second];
        if (source.jump) {
            if (!owner.jumps)
                owner.jumps = std::make_unique<RetailJumpSurfaceCatalog>(s.sequence);
            RetailJumpSurfaceSource jump;
            jump.identity = source.identity;
            jump.ownerIdentity = source.ownerIdentity;
            jump.uid = source.uid;
            jump.verticesCm.assign(source.verticesCm.begin(), source.verticesCm.end());
            jump.currentAbsolute = source.current;
            jump.placementAbsolute = source.placement;
            if (!owner.jumps->append(jump))
                throw std::logic_error("RetailJumpSurfaceCatalog rejected the CreateStaticBodies Jump marker " +
                                       source.identity);
            owner.include(owner.jumps->definition(owner.jumps->size() - 1));
        } else {
            RetailStaticPlaneSource plane;
            plane.identity = source.identity;
            plane.verticesCm = source.verticesCm;
            plane.indices345 = source.indices345;
            plane.currentAbsolute = source.current;
            plane.placementBox = source.placementBox;
            owner.planes.push_back(retailStaticPlaneDefinition(plane));
            owner.include(*owner.planes.back());
        }
    }
}

void CityVehicleWorld::updateActive(const std::array<float, 3> &center, float halfExtentCm) {
    state->updateActiveBodies(center, halfExtentCm);
}

void CityVehicleWorld::Impl::updateActiveBodies(const std::array<float, 3> &center, float halfExtentCm) {
    auto &s = *this;
    if (!s.staticWorld)
        throw std::logic_error("CityVehicleWorld::updateActive before createStaticBodies.");
    // Deactivate first, so the broad phase never holds both sets.
    const auto inside = [&](const Impl::Owner &owner) {
        return owner.maximum[0] >= center[0] - halfExtentCm && owner.minimum[0] <= center[0] + halfExtentCm &&
               owner.maximum[1] >= center[1] - halfExtentCm && owner.minimum[1] <= center[1] + halfExtentCm;
    };
    for (auto &owner : s.owners)
        if (owner.active && !inside(owner))
            s.deactivate(owner);
    for (auto &owner : s.owners)
        if (!owner.active && inside(owner)) {
            const auto needed = owner.planes.size() + (owner.jumps ? owner.jumps->size() : 0);
            if (s.staticWorld->GetProxyCount() + static_cast<int32>(needed) >= b2_maxProxies)
                throw std::runtime_error("OG-425: the CollisionBodyDefs around the player car exceed the Box2D broad-phase "
                                         "capacity (" + std::to_string(b2_maxProxies) + " proxies).");
            s.activate(owner);
        }
}

// ---------------------------------------------------------------- CityVehiclePhysics
namespace {
RetailSceneQuaternion yawRotation(float yawDegrees) {
    // Vehicle::resetBodyPosition 0x309dd1: body angle = rotation Z (toEulerDegree) * -0.017453292: the scene
    // rotation Z of a CityRender heading yaw is -yaw.
    return retailSceneEulerQuaternion(0.0f, 0.0f, -yawDegrees * 0.017453292f);
}
} // namespace

CityVehiclePhysics::CityVehiclePhysics(const CityActor &actor, const CityVehicleDefinition &record,
                                       RetailHeightTerrain &terrain, const CityNavigation &navigation, b2World &world,
                                       CityVehicleWorld &contacts,
                                       const std::array<float, 3> &position, float yawDegrees,
                                       std::optional<CityNavigation::TriangleRef> ground, std::int32_t health)
    : state(std::make_unique<Impl>(contacts, world, terrain)) {
    auto &s = *state;
    auto &part = contacts.impl();
    if (part.physicsWorld && part.physicsWorld != &world)
        throw std::logic_error("OG-435: the Vehicles of a CityVehicleWorld share one PhysicAttributes::s_world.");
    auto source = std::make_shared<RetailActorSceneSource>();
    source->model = actor.model;
    source->skins = actor.skins;
    s.factory.resource = RetailActorLoadedResource::create(std::move(source));
    s.factory.model = record.model;
    // GetMetatypeFromName over a catalog that names the car.
    if (!actor.vehicleMetatype)
        throw std::runtime_error("OG-425: the car " + record.name + " has no metatype (GetMetatypeFromName).");
    const auto metatype = *actor.vehicleMetatype;
    s.metatypes.records.resize(static_cast<std::size_t>(metatype) + 1);
    auto &entry = s.metatypes.records[static_cast<std::size_t>(metatype)];
    entry.type = 3;
    entry.name = record.name;
    entry.sourceNameLength = static_cast<std::uint32_t>(record.name.size());
    s.playerObject = std::make_shared<RetailLevelObject>(s.level);
    s.car = std::make_shared<RetailVehicle>(s.level, world, s);
    for (std::size_t i = 0; i < s.materials.value.size(); ++i)
        s.materials.value[i] = static_cast<std::int32_t>(navigation.materialBuffers[i]);
    s.car->bindMaterialTypes(s.materials);
    {
        // Deviation (VEHICLE.md OG-425): the car loads unpooled (its own scene) even when its record's flags
        // ask for the GameObjectManager scene pool (+4 & 0x200): the default path has no pooled scenes.
        // The record's +4 & 1 (LevelObject::isEnabled) is the Load-time state; CityRender holds a car pose only for a
        // car its scripts have enabled (Enable 0x33b490 / OnSpawn), so the car loads enabled and Load's CreateBody
        // 0x30fac9 runs (Vehicle::enable's other effects, repair and the shadow, belong to CityRender's pose).
        auto unpooled = record;
        unpooled.objectFields[0] &= ~0x200;
        // OG-464: enabled as LevelObject::enable 0x316f55 leaves it, +4 |= 3 (0x316f78), so Load's step 5
        // (setVisible((+4 & 3) == 3)) shows the scene root as enable's vt+0x50 setVisible(true) (0x316f96) does: the
        // root walk then keeps the car's node absolutes (the ContactFilter's hull box) at the car.
        unpooled.objectFields[0] |= 3;
        s.car->load(unpooled, 3, s.factory);
        if (!s.car->body())
            throw std::runtime_error("OG-425: the car's Vehicle::Load created no body (disabled record).");
        s.car->setHealth(health);
        teleport(position, yawDegrees, ground);
    }
    // OG-435: the Vehicle joins the world's eligible vector (GS3DStuff::update steps it with every other car).
    s.self = s.car.get();
    s.owner = this;
    part.ensureUpdate(world);
    part.cars.push_back(&s);
}

CityVehiclePhysics::~CityVehiclePhysics() {
    auto &s = *state;
    // OG-472: before anything of the Vehicle goes (the observer reads its last state).
    if (auto &released = s.contacts.impl().vehicleReleased; released && s.car)
        released(*s.car);
    removeAi(); // Vehicle::clean 0x310dcd's first statement: AIManager::removeAI(this) 0x340671
    // OG-489: a Character's +196 naming this car keeps naming it (the gone car: CityCharacterBody::lastHitVehicle).
    if (s.car)
        for (auto *c : s.contacts.impl().characters)
            if (c->contact.lastHitVehicle == &s.car->ownerIdentity())
                c->contact.lastHitVehicle = &s.contacts.impl().goneVehicle;
    s.car.reset(); // ~Vehicle: DestroyBody reaches ContactListener::Remove, which still resolves `self`
    auto &cars = s.contacts.impl().cars;
    cars.erase(std::remove(cars.begin(), cars.end(), &s), cars.end());
    s.self = nullptr;
}

RetailVehicle &CityVehiclePhysics::vehicle() { return *state->car; }
std::weak_ptr<RetailVehicle> CityVehiclePhysics::vehicleIdentity() const { return state->car; }

bool CityVehiclePhysics::inWorldFrame() const { return state->callees != nullptr; }
bool CityVehiclePhysics::hasDoorAnimators() const {
    const auto &scene = state->car->pooledScene();
    return scene.leftDoorAnimator && scene.rightDoorAnimator;
}
std::optional<CityVehiclePhysics::DoorClip> CityVehiclePhysics::movedDoor(bool left) const {
    const auto &v = *state->car;
    if (v.isDoorClosed(left))
        return std::nullopt;
    const auto &scene = v.pooledScene();
    auto *animator = static_cast<RetailActorSceneAnimator *>(left ? scene.leftDoorAnimator : scene.rightDoorAnimator);
    const auto *timeline = static_cast<const RetailTimeline *>(retailColladaAnimatorTimeline(*animator));
    return DoorClip{timeline->clipName(timeline->currentClipIndex()),
                    static_cast<std::uint32_t>(timeline->timeMs() - timeline->currentClipStart())};
}

void CityVehiclePhysics::setOwnsExplosion(bool value) { state->ownsExplosion = value; }
bool CityVehiclePhysics::ownsExplosion() const { return state->ownsExplosion; }
void CityVehiclePhysics::releaseName() { state->car->releaseName(); }
const CityVehiclePhysics::Effects &CityVehiclePhysics::effects() const { return state->effects; }

std::optional<CityVehiclePhysics::SceneNodeWords> CityVehiclePhysics::explosionSceneNode(const std::string &uid) const {
    auto &s = *state;
    // OG-546: with a door open (skinning on) the nodes the door animators move; the others keep their authored place.
    if (!s.car || !(s.effects.explosionAnimation || (s.effects.skinning && s.doorTargets.count(uid))))
        return std::nullopt;
    auto *scene = s.car->sceneNode();
    if (!scene)
        throw std::logic_error("OG-511: a Vehicle whose explosion animation runs without its scene node (+16).");
    auto *node = scene->root().findUid(uid);
    if (!node)
        return std::nullopt;
    return SceneNodeWords{node->relative(), node->locallyVisible()};
}
CityVehiclePhysics::SeatFrame CityVehiclePhysics::seatFrame(bool left) const {
    auto &v = *state->car;
    auto *scene = v.sceneNode();
    if (!scene)
        throw std::logic_error("OG-537: Character::initInVehicle / positionInVehicle read a Vehicle without its scene "
                               "node (+16; original NULL dereference).");
    // Vehicle::Load 0x31016a's +316 / +320 = getSceneNodeFromUID(retailVehicleDoorNodeUid(left)) of the unpooled
    // scene (0x3101de / 0x3101ee). OG-610: CityRender's loadScene stores them through RetailVehicle::loadDoorNodes, so
    // the seat reads the word itself, as Character::positionInVehicle does.
    const auto *door = left ? v.pooledScene().leftDoor : v.pooledScene().rightDoor;
    if (!door)
        throw std::logic_error(std::string("OG-537: the Vehicle's door dummy +") + (left ? "316" : "320") +
                               " is NULL (Character::positionInVehicle's getAbsolutePosition dereferences it).");
    SeatFrame frame;
    frame.absolute = scene->root().absolute(); // the cached words of the world's last animateRoot (OnAnimate)
    frame.door = door->absolute();
    frame.position = v.getPosition();
    frame.right = v.getRight();
    frame.front = v.getFront();
    frame.low = v.isLowVehicle();
    return frame;
}
std::uint32_t CityVehiclePhysics::flags4() const { return state->car->flags(); }
const RetailVehicle &CityVehiclePhysics::vehicle() const { return *state->car; }
std::array<float, 2> CityVehiclePhysics::deformation() const { return state->deformationWords; }
void CityVehiclePhysics::setDeformation(const std::array<float, 2> &value) { state->deformationWords = value; }
std::uint32_t CityVehiclePhysics::collisions() const { return state->collisionCount; }

std::optional<CityNavigation::TriangleRef> CityVehiclePhysics::groundTriangle() const {
    auto *attributes = state->car->physicAttributesObject();
    if (!attributes)
        return std::nullopt;
    const auto triangle = state->attributes.heightController(*attributes).state(0).triangle;
    if (triangle.buffer == UINT16_MAX)
        return std::nullopt;
    return triangle;
}

void CityVehiclePhysics::teleport(const std::array<float, 3> &position, float yawDegrees,
                                  std::optional<CityNavigation::TriangleRef> ground) {
    auto &v = vehicle();
    v.setRotation(yawRotation(yawDegrees));
    v.setPosition(position); // Vehicle::SetPosition 0x30bc4d: the scene position, then resetBodyPosition
    v.stop();
    for (auto *body : {v.body(), v.frontWheelBody(), v.rearWheelBody()})
        if (body)
            body->WakeUp();
    if (ground) {
        // PhysicAttributes::Init 0x3200f9(material, triangle, position) on PhysicInfo[0].
        auto *attributes = v.physicAttributesObject();
        if (!attributes)
            throw std::logic_error("Vehicle PhysicAttributes +24 is NULL at PhysicAttributes::Init.");
        state->attributes.heightController(*attributes).init(ground->buffer, ground->indexOffset, position);
    }
}

void CityVehiclePhysics::place(const std::array<float, 3> &position, float yawDegrees) {
    auto &v = vehicle();
    v.setRotation(yawRotation(yawDegrees)); // vt+0x48 Vehicle::SetRotation 0x30b649
    v.setPosition(position);                // vt+0x40 Vehicle::SetPosition 0x30bc4d
}

float CityVehiclePhysics::height(const std::array<float, 3> &point) {
    auto *attributes = vehicle().physicAttributesObject();
    if (!attributes)
        throw std::logic_error("Vehicle PhysicAttributes +24 is NULL at PhysicAttributes::GetHeight 0x31ff49.");
    return attributes->height(point, 0, false);
}

void CityVehiclePhysics::stop() { vehicle().stop(); }
void CityVehiclePhysics::setHealth(std::int32_t value) { vehicle().setHealth(value); }

void CityVehiclePhysics::setDriving(bool value) {
    if (value == isDriving)
        return;
    auto &s = *state;
    auto &v = vehicle();
    if (value) {
        // Vehicle::setDriver 0x308e49 (the Player): OG-485, the world's one PlayerTest identity (the owner of the
        // player's body).
        v.setDriver(s.playerObject.get(), &s.contacts.impl().playerIdentity);
        s.driving = true;
        v.startDriving();
    } else {
        v.stopDriving();
        s.driving = false;
    }
    isDriving = value;
}

CityVehicleFrame CityVehiclePhysics::advance(double deltaMs, float throttle, float steer,
                                             const CityVehicleCallees &callees, CityVehicleStatistics &statistics) {
    auto &s = *state;
    auto &v = vehicle();
    s.contacts.impl().step(&s, {}, deltaMs, callees, statistics, [&] {
        if (!isDriving)
            return;
        // CDrivingControlHandler::onEvent (0x32db4a..): the throttle event's positive is accelerate(amount), its
        // negative brake(amount); the steering event is turn(positive, amount), positive = screen right (OG-421).
        if (throttle > 0)
            v.accelerate(throttle);
        else if (throttle < 0)
            v.brake(-throttle);
        if (steer != 0)
            v.turn(steer > 0, std::abs(steer));
    });
    return frame();
}

CityVehicleFrame CityVehiclePhysics::frame() const {
    const auto &s = *state;
    const auto &v = *s.car;
    CityVehicleFrame frame;
    const auto position = const_cast<RetailVehicle &>(v).getPosition();
    frame.position = {position[0], position[1], position[2]};
    frame.yawDegrees = cityVehicleYawDegrees(v.body()->GetAngle());
    const auto st = v.state();
    frame.speed = st.speed * 100.0f * (st.direction == 3 ? -1.0f : 1.0f);
    // b2RevoluteJoint::GetJointAngle is the bodies' unwrapped angle difference: UpdatePhysic's SetXForm writes
    // atan2(...) - turn (in (-pi, pi]) to the steered body while the chassis keeps SetRotation's angle, so the
    // two can differ by a whole turn; the wheel angle is the difference within (-180, 180].
    frame.steeringDegrees = static_cast<float>(
        std::remainder(static_cast<double>(static_cast<b2RevoluteJoint *>(v.steeringJoint())->GetJointAngle()),
                       6.283185307179586) * 57.29577951308232);
    frame.gear = st.direction == 3 ? -1 : static_cast<std::int32_t>(st.gear);
    frame.health = st.health;
    frame.airborne = v.airborne();
    frame.physicsSteps = s.contacts.impl().stepState.completedSteps;
    frame.explosionFinished = st.explosionFinished;
    frame.deformation = s.deformationWords;
    return frame;
}

void CityVehiclePhysics::setFollowing(bool value) {
    auto &s = *state;
    if (s.followMover == value)
        return;
    s.followMover = value;
    s.hold = s.resync = false;
    s.placedPosition.reset();
    s.placedGround.reset();
}
bool CityVehiclePhysics::following() const { return state->followMover; }
std::size_t CityVehiclePhysics::worldVehicles() const { return state->contacts.vehicles(); }
bool CityVehiclePhysics::held() const { return state->followMover && state->hold; }
bool CityVehiclePhysics::resynchronize() {
    const bool value = state->resync;
    state->resync = false;
    return value;
}

// ---------------------------------------------------------------- OG-441: the vehicle AI's entry points
namespace {
// Path::Load 0x300bc5's LevelObject::Load of the Path record (name, flags): CityRender read the record itself
// (city_assets' type-14 objects); the Path keeps only its converted coordinates.
struct CityPathRecordLoaded final : RetailNpcPathLoadHost {
    void loadLevelObject(const RetailNpcPathSource &) override {} // the record's LevelObject part was read by city_assets
};
} // namespace

void CityVehiclePhysics::raceOpponent(const std::vector<std::array<float, 3>> &waypoints, float speedKmh) {
    auto &s = *state;
    auto &v = vehicle();
    auto &ai = s.contacts.impl().vehicleAi();
    // The script's Path (Path::Load: a scalar count, then signed integer XYZ triples converted to float).
    RetailNpcPathSource source;
    for (const auto &point : waypoints)
        for (const float coordinate : point) {
            const auto value = static_cast<std::int32_t>(coordinate);
            if (static_cast<float>(value) != coordinate)
                throw std::invalid_argument("OG-441: a race path waypoint is not Path::Load's integer coordinate.");
            source.scalarCoordinates.push_back(value);
        }
    CityPathRecordLoaded loaded;
    auto path = std::make_unique<RetailNpcPath>(std::move(source), loaded);
    // Race::addOpponent 0x3387f9 (after its NULL test and the opponents[] store).
    v.setAiSpeed(speedKmh * 1000.0f / 3600.0f); // +776 = speed * 1000.0f / 3600.0f
    v.setPathToFollow(path.get());              // 0x307f69
    s.racePath = std::move(path);
    auto &view = ai.view(s);
    ai.manager.removeAI(view);  // AIManager::getInstance()->removeAI(vehicle) 0x340671
    ai.manager.addAI(view, 1);  // addAI(vehicle, gameloft::ai::RaceDriving) 0x340305 (movs r2, #1 at 0x338842)
    auto *attributes = v.physicAttributesObject();
    if (!attributes)
        throw std::logic_error("Vehicle::setSpeed reads PhysicAttributes +24 (NULL in the original crashes).");
    v.setSpeed(s.attributes.heightController(*attributes)); // Vehicle::setSpeed 0x30bccd
    v.aiFlags() |= 0x10000000u;                             // +344 |= 0x10000000 (the race limit)
}

bool CityVehiclePhysics::racePathFinished() const {
    // Race::evaluate 0x338891: path = getPathToFollow(); path && path->getSize() == getCurrentWaypoint().
    const auto &v = vehicle();
    const auto *path = v.pathToFollow();
    return path && path->getSize() == v.getCurrentWaypoint();
}

void CityVehiclePhysics::chasePlayer(RetailRandom48 &random, const CityActor &player,
                                     const std::array<float, 3> &playerPosition) {
    auto &s = *state;
    auto &world = s.contacts.impl();
    auto &v = vehicle();
    auto &ai = world.vehicleAi();
    auto &manager = *ai.owner;
    manager.adoptPlayerScene(player); // GetPlayer() + 4 with its scene node (OG-463: the AIManager's one player)
    manager.placePlayer(playerPosition);
    // VehicleChasePlayer 0x33afda after the driver's enable / initInVehicle / NPC +320.
    auto &view = ai.view(s);
    ai.manager.removeAI(view); // AIManager::removeAI(car) 0x340671
    ai.manager.addAI(view, 8); // AIManager::addAI(car, 8) 0x340305
    auto &players = ai.manager.context().world;
    RetailAiObject target =
        (players.playerFlags240() & 0x400u) && players.playerVehicle() ? players.playerVehicle() : players.player();
    v.setAiTarget(target); // +140
    const std::uint32_t saved = v.aiFlags() | 0x400800u;
    v.aiFlags() = saved;
    const std::uint32_t side = !(random.lrand48() & 1) ? 0x200000u : 0x100000u;
    v.aiFlags() = saved | side;
    if (target) {
        v.setAiSpeed(v.unknown188()); // +776 = +188
        v.aiFlags() |= 0x1000u;
    }
}

void CityVehiclePhysics::placePlayer(const std::array<float, 3> &position) {
    state->contacts.impl().aiManager().placePlayer(position);
}

void CityVehiclePhysics::adoptPlayerScene(const CityActor &player, const std::array<float, 3> &position) {
    auto &manager = state->contacts.impl().aiManager();
    manager.adoptPlayerScene(player);
    manager.placePlayer(position);
}

void CityVehiclePhysics::spawnTraffic(RetailRandom48 &random) {
    auto &s = *state;
    auto &world = s.contacts.impl();
    auto &v = vehicle();
    auto &ai = world.vehicleAi();
    struct Scope {
        RetailRandom48 *&slot;
        RetailRandom48 *saved;
        ~Scope() { slot = saved; }
    } scope{world.scopedRandom48, world.scopedRandom48};
    world.scopedRandom48 = &random;
    auto *attributes = v.physicAttributesObject();
    if (!attributes)
        throw std::logic_error("Vehicle::setSpeed reads PhysicAttributes +24 (NULL in the original crashes).");
    v.setSpeed(s.attributes.heightController(*attributes)); // SpawnPoint::spawn's Vehicle::setSpeed 0x30bccd
    ai.manager.addAI(ai.view(s), 0);                        // AIManager::addAI(vehicle, 0) 0x340305
}

void CityVehiclePhysics::removeAi() {
    auto &s = *state;
    auto &world = s.contacts.impl();
    if (!world.ai || !s.car)
        return;
    if (auto *view = world.ai->existing(s.car.get())) {
        world.ai->manager.removeAI(*view);
        world.ai->views.erase(s.car.get());
    }
}

std::size_t CityVehiclePhysics::worldAiControllers() const { return state->contacts.aiControllers(); }
std::uint64_t CityVehiclePhysics::worldFrames() const { return state->contacts.impl().frames; }
std::uint64_t CityVehiclePhysics::sirenOffCalls() const { return state->sirenOffCalls; }
std::uint64_t CityVehiclePhysics::sirenOnCalls() const { return state->sirenOnCalls; }
std::uint64_t CityVehiclePhysics::sirenPlays() const { return state->sirenPlays; }

std::optional<std::uint32_t> CityVehiclePhysics::aiState() const {
    const auto &s = *state;
    const auto &world = s.contacts.impl();
    return world.ai ? world.ai->state(s.car.get()) : std::nullopt;
}

bool CityVehiclePhysics::follow(const std::array<float, 3> &position, float yawDegrees, double deltaMs,
                                std::optional<CityNavigation::TriangleRef> ground) {
    auto &s = *state;
    if (!s.followMover)
        throw std::logic_error("OG-435: CityVehiclePhysics::follow of a car that follows no mover.");
    if (s.hold) {
        // Held: the world steps the Vehicle alone; the caller takes its pose (frame()).
        s.placedPosition.reset();
        return false;
    }
    auto &v = vehicle();
    // The mover's velocity over the frame (cm -> m, degrees -> radians), from the pose follow placed last.
    b2Vec2 velocity(0.0f, 0.0f);
    float spin = 0.0f;
    const float seconds = static_cast<float>(std::clamp(deltaMs, 0.0, 250.0) / 1000.0);
    if (s.placedPosition && seconds > 0) {
        velocity.Set((position[0] - (*s.placedPosition)[0]) / 100.0f / seconds,
                     (position[1] - (*s.placedPosition)[1]) / 100.0f / seconds);
        spin = std::remainder(yawDegrees - s.placedYaw, 360.0f) * 0.017453292f / seconds;
    }
    // SetRotation / Vehicle::SetPosition 0x30bc4d (resetBodyPosition places the wheel bodies), as teleport, but no
    // Stop: Vehicle::Update keeps reading the motion of the last stepPhysic, so its +976 speed (GetSpeed, the
    // collision sound's lrand48 gate 0x313544) is the car's.
    v.setRotation(yawRotation(yawDegrees));
    v.setPosition(position);
    if (ground && (!s.placedGround || s.placedGround->buffer != ground->buffer ||
                   s.placedGround->indexOffset != ground->indexOffset)) {
        auto *attributes = v.physicAttributesObject();
        if (!attributes)
            throw std::logic_error("Vehicle PhysicAttributes +24 is NULL at PhysicAttributes::Init.");
        s.attributes.heightController(*attributes).init(ground->buffer, ground->indexOffset, position);
    }
    // The AI's drive state with no force (VehicleController keeps its car accelerating; here the mover supplies the
    // motion): Vehicle::Update then does not treat the follower as coasting, whose speed < 0.1 rest (0x314080..0x3140b6)
    // would zero the bodies' velocity before the step (Update reads the last stepPhysic's motion).
    v.accelerate(0.0f);
    // A rigid motion of the three bodies: v + w x r for each body's centre.
    const b2Vec2 centre = v.body()->GetWorldCenter();
    for (auto *body : {v.body(), v.frontWheelBody(), v.rearWheelBody()}) {
        if (!body)
            continue;
        const b2Vec2 r = body->GetWorldCenter() - centre;
        body->SetLinearVelocity(velocity + b2Cross(spin, r));
        body->SetAngularVelocity(spin);
        body->WakeUp();
    }
    s.placedPosition = position;
    s.placedYaw = yawDegrees;
    s.placedGround = ground;
    return true;
}
