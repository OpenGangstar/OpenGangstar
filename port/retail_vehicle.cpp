#include "retail_vehicle.h"

#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_character.h"
#include "retail_character_target.h"
#include "retail_collada_animator.h"
#include "retail_deformation.h"
#include "retail_game_object_manager.h"
#include "retail_player.h"
#include "retail_height.h"
#include "retail_mesh_collision.h"
#include "retail_scene.h"
#include "retail_steering.h"
#include "retail_timeline.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>

// Original Vehicle physics core (Vehicle.cpp, matched retail functions). Every
// expression keeps the original binary32 operation order; double precision is
// used only where the original converts (Load weight, chase limit, Euler and
// distance). Box2D calls go to the pinned native 2.0.1 world.

namespace {
using Point = RetailVehiclePoint;

// irr::core::clamp(value, low, high) == min_(max_(value, low), high), with the
// original `a < b` selections (NaN selects the high bound).
float clampOriginal(float value, float low, float high) {
    const float raised = value < low ? low : value;
    return raised < high ? raised : high;
}
float dotOriginal(const Point &a, const Point &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Point addOriginal(const Point &a, const Point &b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Point subOriginal(const Point &a, const Point &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Point scaleOriginal(const Point &a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }

} // namespace

// quaternion::operator*(quaternion)0x24eb35 (this = q, argument = o).
RetailSceneQuaternion retailVehicleMultiply(const RetailSceneQuaternion &q, const RetailSceneQuaternion &o) {
    RetailSceneQuaternion r;
    r[3] = o[3] * q[3] - o[0] * q[0] - o[1] * q[1] - o[2] * q[2];
    r[0] = o[3] * q[0] + q[3] * o[0] + o[1] * q[2] - q[1] * o[2];
    r[1] = o[3] * q[1] + q[3] * o[1] + q[0] * o[2] - o[0] * q[2];
    r[2] = o[3] * q[2] + q[3] * o[2] + o[0] * q[1] - q[0] * o[1];
    return r;
}

// quaternion::operator*(vector3d)0x251d99, transcribed from the retail
// instruction stream (negated components are sign flips, products in this order).
Point retailVehicleRotate(const RetailSceneQuaternion &q, const Point &v) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float c = -y;
    const float s1 = c * v[2] + z * v[1];
    const float s2 = -z * v[0] + x * v[2];
    const float s3 = v[1] * -x + y * v[0];
    const float t1 = c * s3 + z * s2;
    const float t2 = s1 * -z + x * s3;
    const float t3 = s2 * -x + y * s1;
    const float w2 = w + w;
    return {(t1 + t1) + (v[0] + s1 * w2), (t2 + t2) + (v[1] + s2 * w2), (t3 + t3) + (v[2] + s3 * w2)};
}

// quaternion::getMatrix0x24ec71 followed by CMatrix4::getRotationDegrees0x244dd1:
// the composition quaternion::toEulerDegree0x24f841 executes.
Point retailVehicleToEulerDegree(const RetailSceneQuaternion &q) {
    const float x2 = q[0] + q[0], xx = q[0] * x2;
    const float y2 = q[1] + q[1], z2 = q[2] + q[2], zz = q[2] * z2;
    const float xy = x2 * q[1], xz = x2 * q[2], xw = x2 * q[3];
    const float yz = y2 * q[2], yw = y2 * q[3], zw = z2 * q[3], yy = q[1] * y2;
    RetailSceneMatrix m{};
    m[0] = (1.0f - yy) - zz;
    m[1] = xy + zw;
    m[2] = xz - yw;
    m[4] = xy - zw;
    m[5] = (1.0f - xx) - zz;
    m[6] = yz + xw;
    m[8] = xz + yw;
    m[9] = yz - xw;
    m[10] = (1.0f - yy) - xx;
    m[15] = 1.0f;
    constexpr double toDegrees = 57.29577951308232;
    double y = -std::asin(static_cast<double>(m[2]));
    const double c = std::cos(y);
    y = y * toDegrees;
    double x, z;
    float xf;
    if (std::fabs(c) > 0.00000001) {
        const float inverse = static_cast<float>(1.0 / c);
        x = std::atan2(static_cast<double>(m[6] * inverse), static_cast<double>(m[10] * inverse)) * toDegrees;
        z = std::atan2(static_cast<double>(m[1] * inverse), static_cast<double>(m[0] * inverse)) * toDegrees;
        xf = x < 0.0 ? static_cast<float>(x + 360.0) : static_cast<float>(x);
    } else {
        xf = 0.0f;
        z = std::atan2(static_cast<double>(-m[4]), static_cast<double>(m[5])) * toDegrees;
    }
    if (y < 0.0)
        y = y + 360.0;
    if (z < 0.0)
        z = z + 360.0;
    return {xf, static_cast<float>(y), static_cast<float>(z)};
}

namespace {
b2Vec2 bodyWorldPoint(const b2Body &body, const b2Vec2 &v) {
    const b2XForm &t = body.GetXForm();
    const b2Vec2 rotated(t.R.col1.x * v.x + t.R.col2.x * v.y, t.R.col1.y * v.x + t.R.col2.y * v.y);
    return b2Vec2(t.position.x + rotated.x, t.position.y + rotated.y);
}

std::int32_t word(const CityVehicleDefinition &car, std::uint32_t offset) {
    return car.vehicleWords.at((offset - 72) / 4);
}
// Structs::Vehicle::Read: float(stream.ReadInt()) * (1.0f / 65536.0f).
float fixed(const CityVehicleDefinition &car, std::uint32_t offset) {
    return static_cast<float>(word(car, offset)) * (1.0f / 65536.0f);
}
// String slots of the record (Structs::Car text fields).
std::string text(const CityVehicleDefinition &car, std::uint32_t offset) {
    const auto found = car.textFields.find(offset);
    return found == car.textFields.end() ? std::string() : found->second;
}
} // namespace

// Box2DUserInfo live reads. CreateBody 0x30fdf8..0x30fe12 news the 0x1c-byte record with +0 this and
// +4 the +324 skin node as it reads then (`ldr r3, [r7, #0x144]; str r3, [r0, #0x4]`), so the node read
// is that captured CustomSkinnedMeshSceneNode, not a later +324: the ContactFilter's
// getTransformedBoundingBox (vt+0x34) and LevelObject::CastRay 0x3179d5's detailed mesh test (OG-360).
class RetailVehicle::CollisionReads final : public RetailPhysicsOwnerReads, public RetailPhysicsNodeReads {
  public:
    CollisionReads(RetailVehicle &v, RetailActorSceneNode &skin) : vehicle(v), skin(skin) {}
    const RetailPhysicsOwnerState &ownerIdentity() const override { return vehicle.ownerState; }
    float getPositionZCm() const override { return vehicle.getPosition()[2]; }
    float storedRootHeightCm() const override {
        throw std::logic_error("A vehicle owner has no stored Character root height.");
    }
    RetailPhysicsZBounds transformedBoundingBoxCm() const override {
        const auto &box = skin.transformedBoundingBox();
        return {box[0][2], box[1][2]};
    }
    // OG-360: CastRay 0x3179d5 detailed over Box2DUserInfo +4. The skin's getType vt+0xd4 is
    // CSkinnedMeshSceneNode::getType 0x2b255d ('daes'): its +0x14c CColladaSkinnedMesh byte +0x25 set
    // accepts; clear selects CColladaMeshSceneNode::getMesh 0x2a2679 (+0x14c) and MeshCollision runs over
    // the skin's CMeshBufferProxy buffers (retailActorNodeCastRayMesh).
    bool castRayDetailedMesh(const RetailHeightPoint &start, const RetailHeightPoint &end) const override {
        return retailActorNodeCastRayMesh(skin, start, end);
    }

  private:
    RetailVehicle &vehicle;
    RetailActorSceneNode &skin;
};

RetailVehicle::RetailVehicle(RetailLevelObjectWorld &world, b2World &physics, RetailVehicleHost &h)
    : RetailLevelObject(world), physicsWorld(physics), host(h) {
    // Vehicle(int)0x30a955: init748 = new vector3d<float>[4] (zero), init1008 = 1000.
}

void RetailVehicle::beginDestruction() {
    if (destructionBegun)
        throw std::logic_error("RetailVehicle::beginDestruction ran twice (one Vehicle D2 0x311499).");
    destructionBegun = true;
    // ~Vehicle0x311499 order (deleting D0 0x311251: this D2 body, then operator delete). Then ~LevelObject (D2)
    // runs with the PhysicAttributes slot already empty, as the original nulls +24.
    // OG-252 review: setDoorAnim 0x30a52d leaves this Vehicle as the door timelines' callback
    // userdata (+0xc). ~Vehicle does not clear it, so a pooled door timeline completing after this
    // object is gone (the next grabbing vehicle's first update) would call doorTransitionCallback
    // 0x313955 on freed memory (original use-after-free). Checked adaptation: while the door
    // animators are still bound (they are this vehicle's), unhook their callbacks.
    for (auto *word : {pooled.leftDoorAnimator, pooled.rightDoorAnimator})
        if (auto *collada = dynamic_cast<RetailColladaAnimator *>(static_cast<RetailActorSceneAnimator *>(word)))
            if (auto *timeline = collada->timeline().get())
                timeline->setCallback(nullptr, nullptr);
    cleanupSounds();
    stopSiren();
    if (flags344 & 0x10000u) {
        showHighlight(-1);
        host.displayOnMinimap(*this, false, true);
    }
    if (host.player()) {
        if (host.playerVehicleIs(*this)) // 0x3114e0
            host.playerLeaveDestroyedVehicle();
        if (host.playerMoveTargetIs(*this)) // 0x3114f0; +368 is read after the block above, as at 0x3114e6
            host.playerStopMovingTo();
    }
}

RetailVehicle::~RetailVehicle() {
    if (!destructionBegun) {
        // No owner began it. The Player's block needs a whole Vehicle: when the Player's words name this one, their
        // lookup reports the expired reference, and that ends the process here with its reason.
        try {
            beginDestruction();
        } catch (const std::exception &e) {
            retailTeardownAbort("Vehicle D2 0x311499 without RetailVehicle::beginDestruction", e.what());
        }
    }
    if (collisionBody) {
        // DestroyWheels0x309e69, then delete Box2DUserInfo (body->data = 0) and
        // DestroyBody(main). Joints die with their bodies inside Box2D.
        if (leftCollisionBody) {
            physicsWorld.DestroyBody(leftCollisionBody);
            leftCollisionBody = nullptr;
        }
        if (rightCollisionBody) {
            physicsWorld.DestroyBody(rightCollisionBody);
            rightCollisionBody = nullptr;
        }
        wheelJoint = rearWheelJoint = nullptr;
        collisionBody->SetUserData(nullptr);
        bodyData.reset();
        physicsWorld.DestroyBody(collisionBody);
        collisionBody = nullptr;
    }
    // LevelObject +24 PhysicAttributes: ~Vehicle deletes it before its own tail (0x311532), earlier than
    // ~LevelObject (whose step 6 then finds it NULL).
    releasePhysics(); // delete unknown24 (~PhysicAttributes0x321325)
    host.vehicleDestroyed(*this);
    host.destroyCarSounds(*this);
    carSounds.reset(); // delete carSounds: the native CarSounds Init owner (OG-157)
    // delete[] enter/exit/closeDoor anims and init748/768/772: native members.
    host.dropExplosionAnimator(*this);
    explosionAnimator.reset(); // explosionAnimator->drop(): loadExplosion's construction reference
    if (!hasSceneNodePool() && host.hasNode(*this, RetailVehicleNode::shadow))
        host.removeShadow(*this);
    // 0x311636..0x311650: GS3DStuff::GetTrailMgr()->FreeTrail(t) on every present wheel trail. OG-384: a Vehicle
    // that dies after GS3DStuff::tearDown deleted s_TrailMgr (0x2df4ee..0x2df508) with a live trail reaches
    // FreeTrail 0x349054's `ldr r0, [r0, #0xc]` on NULL; the original never has one (Clear 0x2df432 and
    // ClearAllSpawnInstances 0x2df4d4 delete every Vehicle before that). Natively the NULL trail manager throws,
    // which is reported here rather than lost to a bare std::terminate out of this destructor.
    try {
        freeTireTrails();
    } catch (const std::exception &e) {
        retailTeardownAbort("Vehicle D2 0x311499 GS3DStuff::GetTrailMgr()->FreeTrail 0x349051", e.what());
    }
}

// The stopDriving0x309189 / ~Vehicle0x311499 loop: for every present
// wheelTrails[i], GS3DStuff::GetTrailMgr()->FreeTrail(t) and wheelTrails[i] = 0
// (the released trail keeps fading in the manager).
void RetailVehicle::freeTireTrails() {
    for (auto &trail : wheelTrails)
        if (trail) {
            host.trailManager().freeTrail(trail);
            trail = nullptr;
        }
}

RetailVehiclePhysicAttributes &RetailVehicle::attributes() {
    if (!physics())
        throw std::logic_error("Vehicle physics requires its PhysicAttributes (CreateBody).");
    return *physicAttributesObject();
}

const RetailSceneMatrix &RetailVehicle::absolute() {
    auto *scene = sceneNode();
    if (!scene)
        throw std::logic_error("Vehicle physics requires its scene node.");
    return scene->root().absolute();
}

bool RetailVehicle::hasSceneNodePool() {
    return world().tables.poolId[cachedMetatype()] != RetailLevelObjectTables::noPool;
}

bool RetailVehicle::driverIsPlayer() {
    // Original compares with GetPlayer() and then dereferences it: a host
    // without a Player is outside the original domain.
    const RetailLevelObject *player = host.player();
    if (!player)
        throw std::logic_error("Vehicle player comparison requires the Player.");
    return driver == player;
}

void RetailVehicle::applyControls(const RetailVehicleControls &c) {
    driveForce = c.driveForce;
    coasting = c.coasting;
    speed = c.speed;
    unknown776 = c.aiSpeed;
    turnLeft = c.turnLeft;
    turnAmount = c.turnAmount;
    unknown132 = c.direction;
    flags344 = (flags344 & ~RetailVehicleControls::flagMask) | (c.flags & RetailVehicleControls::flagMask);
    unknown511 = static_cast<std::uint8_t>((unknown511 & ~1u) | (c.stopDrag ? 1u : 0u));
}

void RetailVehicle::bindSceneNodes(RetailActorSceneNode *skin, const std::array<RetailActorSceneNode *, 4> &wheels,
                                   RetailActorSceneNode *body) {
    pooled.skin = skin;     // +324
    pooled.wheels = wheels; // +676..+688
    pooled.exterior = body; // +692
}

void RetailVehicle::load(const CityMetatypeRecord &record, RetailLevelObjectFactory &carFactory) {
    load(readCityVehicleDefinition(record), record.type, carFactory);
}

void RetailVehicle::load(const CityVehicleDefinition &car, std::int32_t objectType,
                         RetailLevelObjectFactory &carFactory) {
    CityGameObjectBasic basic{};
    basic.objectType = objectType;
    basic.name = car.name;
    basic.model = car.model;
    basic.node = car.node;
    basic.objectFields = car.objectFields;
    basic.poolSize = car.poolSize;
    basic.position = car.position;
    basic.rotation = car.rotation;
    basic.scale = car.scale;
    RetailLevelObject::load(std::move(basic), carFactory);
    tune.vehicleIndex = word(car, 80);
    tune.value928 = car.objectFields[2];
    unknown240 = tune.kind = word(car, 72);
    tune.gearProfile = word(car, 124);
    tune.forwardForce = static_cast<float>(word(car, 104));
    tune.brakeForce = static_cast<float>(word(car, 168));
    tune.reverseForce = static_cast<float>(word(car, 76));
    tune.mass = static_cast<std::uint32_t>(word(car, 148));
    tune.weight = static_cast<float>(tune.mass * 9.80665);
    tune.coastDrag = static_cast<float>(word(car, 88));
    tune.steeringLimit = static_cast<float>(word(car, 212));
    tune.skidThreshold = fixed(car, 204);
    tune.maxSpeed = static_cast<float>(word(car, 160)) * 1000.0f / 3600.0f;
    tune.defaultRadioStation = word(car, 96);
    radioWords.defaultStation = tune.defaultRadioStation; // +0x128, the word onCameraEnter plays first (OG-193)
    tune.sensorWidth = static_cast<std::uint32_t>(word(car, 224));
    tune.sensorLength = static_cast<std::uint32_t>(word(car, 136));
    tune.springRate = fixed(car, 192);
    tune.damping = fixed(car, 180);
    tune.upperTravel = fixed(car, 184);
    tune.lowerTravel = fixed(car, 188);
    tune.tireWidth = static_cast<std::uint32_t>(word(car, 220));
    tune.tireLength = static_cast<std::uint32_t>(word(car, 216));
    tune.repairPrice = word(car, 92);
    tune.steerSpeedFactor = fixed(car, 196);
    tune.steerScale = fixed(car, 200);
    tune.damageFactor = fixed(car, 208);
    tune.maxHealth = word(car, 156);
    tune.health = word(car, 128);
    tune.camera = {word(car, 164), word(car, 152), word(car, 100), word(car, 144), word(car, 140)};
    tune.entryAnimationScale = fixed(car, 112);
    tune.doorAnimationScale = fixed(car, 120);
    tune.leftDoorAnimation = text(car, 132);  // init768
    tune.rightDoorAnimation = text(car, 172); // init772
    // OG-252: 0x310072..0x310088 `ldr [car, #0x6c / #0x74 / #0x54]; str [this, #284 / #288 / #292]`.
    enterAnimText = text(car, 108);
    exitAnimText = text(car, 116);
    closeDoorAnimText = text(car, 84);
    if (!hasSceneNodePool()) {
        auto *scene = sceneNode();
        if (!scene)
            throw std::runtime_error("Unpooled vehicle Load requires its constructed scene.");
        auto &root = scene->root();
        setRetailActorColor(root, 0xff666666u, 3);
        setRetailActorColor(root, 0xffe5e5e5u, 2);
        euler = retailVehicleToEulerDegree(root.rotation());
        // The scene block 0x31016a..0x310394 (loadUnpooledScene) writes +324, +676..+688 and +692.
        host.loadScene(*this, *scene, car);
        if (enabled())
            createBody();
        host.finishLoadScene(*this, *scene);
    }
    loadExplosion("./anim_car_explode.bdae");
    // carSounds = new CarSounds0x34f2a9; carSoundParameters = new
    // CarSoundParameters0x34f151 (empty ctor); carSoundMode = 0; parameters
    // load = 0; soundMaximumSpeed = float(record +160); soundLoadCountdown = 0;
    // then Init4CylNa/V6na/V6Turbo/V8Z06Sounds by record +176.
    carSounds = std::make_unique<RetailCarSounds>(host.carSoundCallbacks());
    sounds.mode = 0;
    sounds.parameters.load = 0;
    sounds.soundMaximumSpeed = static_cast<float>(word(car, 160));
    sounds.loadCountdown = 0;
    initSounds(word(car, 176));
    switch (metatype()) {
    case 5:
        tune.driverMetatype = 104;
        tune.driverBehavior = 0;
        break;
    case 38:
        tune.driverMetatype = 48;
        tune.driverBehavior = 0;
        break;
    }
}

// Vehicle::WarmUp0x30a1c9 (OG-136).
void RetailVehicle::warmUp() {
    RetailLevelObject::warmUp();
    if (hasSceneNodePool())
        world().pools.manage(world().tables.poolId[cachedMetatype()], this, 19);
}

// loadExplosion0x309045: explosionAnimator = constructAnimator(name,
// DefaultFactory); when non-NULL, explosionTimeline = its getTimelineCtrl.
void RetailVehicle::loadExplosion(const char *name) {
    explosionAnimator = host.constructAnimator(name);
    if (explosionAnimator)
        explosionTimeline = host.animatorTimeline(*explosionAnimator);
}

// Vehicle::Init4CylNaSounds0x308bb1 / InitV6naSounds0x308999 /
// InitV6TurboSounds0x308701 / InitV8Z06Sounds0x30840d (types 0..3; any other
// type calls none). Each writes previousSoundLoad = 0, soundMinimumRpm = 1000,
// soundMaximumRpm, soundRpmRange = max - min, previousSoundRpm = min and
// previousSoundGear = float(gear), then carSounds->Init(settings) with the
// producer's settings (retailEngineSoundSettings, the executed OG-129 values)
// and deletes the settings.
void RetailVehicle::initSounds(std::int32_t type) {
    if (type < 0 || type > 3)
        return;
    const auto settings = retailEngineSoundSettings(static_cast<RetailEngineSound>(type), vehicleState.gear);
    sounds.previousLoad = 0;
    sounds.soundMinimumRpm = 1000;
    soundMaximumRpm = settings.maximumRpm;
    sounds.soundRpmRange = *soundMaximumRpm - sounds.soundMinimumRpm;
    sounds.previousRpm = sounds.soundMinimumRpm;
    sounds.previousGear = static_cast<float>(vehicleState.gear);
    carSounds->init(settings);
}

namespace {
// An identity returned by the scene operations is the actual node of this
// pooled scene (RetailActorAnimationHost::findNodeByUID).
RetailActorSceneNode &nodeOf(RetailActorScene &scene, const void *identity) {
    for (const auto &node : scene.nodes())
        if (node.get() == identity)
            return *node;
    throw std::logic_error("Scene operation identity is not a node of the pooled scene.");
}
void *parameterId(int id) { return reinterpret_cast<void *>(static_cast<std::intptr_t>(id)); }
} // namespace

// Vehicle::setupSceneNode0x309a4d (OG-157), reached by SceneNodeManager::manage
// for every unmanaged node of the vehicle's pool (count 19 from WarmUp).
void RetailVehicle::setupSceneNode(int poolID, RetailActorScene &scene, int count, void **parameters) {
    RetailLevelObject::setupSceneNode(poolID, scene, count, parameters); // 0x316845 (empty)
    // The original stores 19 words whatever the count (checked native domain).
    if (!parameters || count < 19)
        throw std::logic_error("Vehicle::setupSceneNode stores 19 parameter words.");
    const auto ops = host.sceneOperations(*this, scene);
    if (!ops)
        throw std::logic_error("Vehicle::setupSceneNode requires the pooled scene's operations.");
    const void *node = ops->actorInstance();
    ops->setColor(node, 0xff666666u, 3); // SColor(255,102,102,102), Color3
    ops->setColor(node, 0xffe5e5e5u, 2); // SColor(255,229,229,229), Color2
    parameters[0] = host.rootRecord(scene);
    const auto door = [&](const std::string &resource) {
        auto animator = host.constructAnimator(resource);
        // addAnimator(NULL) is a no-op and the following drop dereferences it.
        if (!animator)
            throw std::runtime_error("Vehicle::setupSceneNode door animator is NULL (original NULL drop).");
        scene.root().addAnimator(animator); // ISceneNode vt+0x7c
        void *identity = animator.get();
        animator.reset(); // IReferenceCounted::drop: the root's animator list retains it.
        return identity;
    };
    parameters[1] = door(tune.leftDoorAnimation);
    parameters[2] = door(tune.rightDoorAnimation);
    const auto uid = [&](const char *name) { return const_cast<void *>(ops->findNodeByUID(name)); };
    parameters[3] = uid(retailVehicleDoorNodeUid(true));  // 0x309b28 (OG-606: Load's 0x3101de string)
    parameters[4] = uid(retailVehicleDoorNodeUid(false)); // 0x309b36 (Load's 0x3101ee string)
    parameters[5] = uid("car_body-mesh-morpher-skin");
    parameters[6] = uid("interior-node");
    parameters[7] = const_cast<void *>(host.texture("./car_texture.tga"));
    parameters[8] = const_cast<void *>(host.texture("./car_texture_damage.tga"));
    parameters[9] = uid("car_body-mesh-morpher-skin");
    const void *shadowId = ops->findNodeByUID("shadow-node");
    if (!shadowId) // shadow->getChildren() at 0x309b96 dereferences it.
        throw std::runtime_error("Vehicle::setupSceneNode without shadow-node (original NULL dereference).");
    auto &shadow = nodeOf(scene, shadowId);
    ops->setFirstChildRenderingLayer(shadowId, 1); // first child vt+0xec setRenderingLayer(1)
    ops->setColor(shadowId, 0xff000000u, 3);
    ops->setColor(shadowId, 0xffffffffu, 0);
    ops->setColor(shadowId, 0xffffffffu, 1);
    ops->setColor(shadowId, 0xffffffffu, 2);
    ops->setMaterialFlag(shadowId, 0x400, false);
    ops->setMaterialFlag(shadowId, 0x200, false);
    ops->setMaterialFlag(shadowId, 4, true);
    // device->getSceneManager()->getRootSceneNode()->addChild(shadow): the
    // actual shadow subtree moves under the borrowed global root.
    world().graph.registerShadow(scene, shadow);
    parameters[10] = &shadow;
    parameters[11] = uid("wheel_front_left-node");
    parameters[12] = uid("wheel_front_right-node");
    parameters[13] = uid("wheel_back_left-node");
    parameters[14] = uid("wheel_back_right-node");
    parameters[15] = uid("car_body-node");
    parameters[16] = uid("dummy_p_smoke_00-node");
    if (parameters[16]) {
        parameters[17] = parameterId(world().pools.findOrCreatePool("./p_smoke_00.bdae", 5, &host.gameFactory()));
        parameters[18] = parameterId(world().pools.findOrCreatePool("./p_fire_00.bdae", 5, &host.gameFactory()));
    }
}

// Vehicle::grabSceneNode0x310499 (OG-161). LevelObject::grabSceneNode(19,
// &params) first; the original then dereferences params (NULL when the base
// returned the existing scene or there is no pool), which rejects here.
RetailActorScene *RetailVehicle::grabSceneNode(std::int32_t, void ***) {
    using Node = RetailVehicleNode;
    void **params = nullptr;
    auto *result = RetailLevelObject::grabSceneNode(19, &params);
    // Application::GetInstance() (result unused).
    if (!params)
        throw std::runtime_error("Vehicle::grabSceneNode without pool parameters (original NULL dereference).");
    const auto node = [&](int k) { return static_cast<RetailActorSceneNode *>(params[k]); };
    pooled.repairVisualState = params[0];
    damageMorph = static_cast<RetailDeformationMesh *>(params[0]); // the same +908 field
    pooled.leftDoorAnimator = params[1];
    pooled.rightDoorAnimator = params[2];
    pooled.leftDoor = node(3);
    pooled.rightDoor = node(4);
    pooled.skin = node(5);
    pooled.interior = node(6);
    pooled.repairTexture = params[7];
    pooled.damageTexture = params[8];
    pooled.repairMaterial = node(9);
    pooled.shadow = node(10);
    pooled.wheels = {node(11), node(12), node(13), node(14)};
    pooled.exterior = node(15);
    if (params[16]) {
        auto &pools = world().pools;
        pooled.smokePool = static_cast<int>(reinterpret_cast<std::intptr_t>(params[17]));
        pooled.firePool = static_cast<int>(reinterpret_cast<std::intptr_t>(params[18]));
        pooled.lightPool0 = pools.findOrCreatePool("car_light_00.bdae", 8, &host.gameFactory());
        pooled.lightPool1 = pools.findOrCreatePool("car_light_01.bdae", 8, &host.gameFactory());
        pooled.sirenPool = pools.findOrCreatePool("cop_lights.bdae", 8, &host.gameFactory());
        pooled.repairGlass = pools.grab(pooled.smokePool, nullptr, 0, nullptr);
        pooled.repairLight = pools.grab(pooled.firePool, nullptr, 0, nullptr);
        pooled.lights[0] = pools.grab(pooled.lightPool0, nullptr, 0, nullptr);
        pooled.lights[1] = pools.grab(pooled.lightPool0, nullptr, 0, nullptr);
        pooled.lights[2] = pools.grab(pooled.lightPool1, nullptr, 0, nullptr);
        pooled.lights[3] = pools.grab(pooled.lightPool1, nullptr, 0, nullptr);
        pooled.siren = pools.grab(pooled.sirenPool, nullptr, 0, nullptr);
        host.setMaterialFlag(*this, Node::repairGlass, 2, false); // GS3DStuff::SetMaterialFlag
        host.setMaterialType(*this, Node::repairGlass, 25);       // GS3DStuff::SetMaterialType
        host.setMaterialType(*this, Node::repairLight, 13);
        host.resetLights(*this);                                  // _resetLights0x30805d
        host.setMaterialFlag(*this, Node::siren, 2, false);
        host.setVisible(*this, Node::repairGlass, false);
        host.setVisible(*this, Node::repairLight, false);
        host.setVisible(*this, Node::siren, false);
        // (*getAnimators().begin())->getTimelineCtrl(); setLoop(false) when non-NULL.
        if (host.timeline(*this, Node::repairGlass))
            host.setTimelineLoop(*this, Node::repairGlass, false);
        if (host.timeline(*this, Node::repairLight))
            host.setTimelineLoop(*this, Node::repairLight, false);
        pooled.smokeDummy = node(16);
        auto &root = sceneNode()->root(); // sceneNode->getSceneNodeFromUID
        pooled.lightMountRear = root.findUid("dummy_light_01-node");
        pooled.lightMountFront = root.findUid("dummy_light_02-node");
        pooled.sirenMount = root.findUid("cop_lights-node");
        if (pooled.lightMountRear)
            pooled.lightOffsetRear = pooled.lightMountRear->position();
        if (pooled.lightMountFront)
            pooled.lightOffsetFront = pooled.lightMountFront->position();
        // ISceneNode::addChild ignores a NULL child.
        const auto attach = [&](RetailActorSceneNode &mount, RetailActorScene *child) {
            if (child)
                host.addPooledChild(*this, mount, *child);
        };
        attach(*pooled.smokeDummy, pooled.repairGlass);
        attach(*pooled.smokeDummy, pooled.repairLight);
        if (pooled.lightMountRear && pooled.lightMountFront) {
            attach(*pooled.lightMountRear, pooled.lights[0]);
            attach(*pooled.lightMountFront, pooled.lights[1]);
            attach(*pooled.lightMountRear, pooled.lights[2]);
            attach(*pooled.lightMountFront, pooled.lights[3]);
        }
        if (pooled.sirenMount)
            attach(*pooled.sirenMount, pooled.siren);
    }
    if (flags() & 1u)
        createBody();
    host.enableSkinning(*this, false);
    host.enableBackfaceCulling(*this, true);
    host.toggleInterior(*this, false);
    return result;
}

// Vehicle::dropSceneNode0x309f0d (OG-161).
void RetailVehicle::dropSceneNode() {
    if (pooled.shadow)
        host.setVisible(*this, RetailVehicleNode::shadow, false);
    RetailLevelObject::dropSceneNode(); // non-virtual base call
    const auto smokePool = pooled.smokePool, firePool = pooled.firePool;
    const auto lightPool0 = pooled.lightPool0, lightPool1 = pooled.lightPool1, sirenPool = pooled.sirenPool;
    const auto glass = pooled.repairGlass, light = pooled.repairLight, siren = pooled.siren;
    const auto lights = pooled.lights;
    const auto offsets = std::array<RetailVehiclePoint, 2>{pooled.lightOffsetRear, pooled.lightOffsetFront};
    // The word clears (+908 .. +888), keeping the pool ids and light offsets.
    pooled = RetailVehiclePooledScene{};
    pooled.lightOffsetRear = offsets[0];
    pooled.lightOffsetFront = offsets[1];
    pooled.smokePool = smokePool;
    pooled.firePool = firePool;
    pooled.lightPool0 = lightPool0;
    pooled.lightPool1 = lightPool1;
    pooled.sirenPool = sirenPool;
    pooled.repairGlass = glass;
    pooled.repairLight = light;
    pooled.lights = lights;
    pooled.siren = siren;
    damageMorph = nullptr;
    auto &pools = world().pools;
    pools.drop(smokePool, glass);
    pools.drop(firePool, light);
    pools.drop(lightPool0, lights[0]);
    pools.drop(lightPool0, lights[1]);
    pools.drop(lightPool1, lights[2]);
    pools.drop(lightPool1, lights[3]);
    pools.drop(sirenPool, siren);
    pooled.repairGlass = pooled.repairLight = pooled.siren = nullptr;
    pooled.lights = {};
}

void RetailVehicle::setPosition(const std::array<float, 3> &position) {
    RetailLevelObject::setPosition(position);
    if (collisionBody) {
        collisionBody->SetXForm(b2Vec2(position[0] / 100.0f, position[1] / 100.0f), collisionBody->GetAngle());
        resetBodyPosition();
        for (b2Shape *shape = collisionBody->GetShapeList(); shape; shape = shape->GetNext())
            physicsWorld.Refilter(shape);
    }
}

void RetailVehicle::setRotation(const RetailSceneQuaternion &rotation) {
    RetailLevelObject::setRotation(rotation);
    euler = retailVehicleToEulerDegree(rotation);
}

void RetailVehicle::resetPreviousPos() {
    const auto &m = absolute();
    const float offsetZ = bodyOffset[0] * m[2] + bodyOffset[1] * m[6] + bodyOffset[2] * m[10];
    if (!collisionBody) // 0x309d7c: `ldr r6, [r5, #0x278]` then [r6 + 4] with no NULL test
        throw std::logic_error("Vehicle::resetPreviousPos 0x309d2d without a body (+632 NULL before CreateBody; the "
                               "original dereferences it).");
    const b2Vec2 &p = collisionBody->GetXForm().position;
    const float x = 100.0f * p.x, y = 100.0f * p.y;
    const float height = (wheelPosition[0][2] + wheelPosition[1][2] + wheelPosition[2][2] + wheelPosition[3][2]) * 0.25f;
    previousPos = {x, y, height - offsetZ};
}

void RetailVehicle::resetBodyPosition() {
    if (!enabled())
        return;
    const Point rotation = retailVehicleToEulerDegree(sceneNode()->root().rotation());
    const auto position = getPosition();
    collisionBody->SetXForm(b2Vec2(position[0] / 100.0f, position[1] / 100.0f), rotation[2] * -0.017453292f);
    resetPreviousPos();
    if (pooled.wheels[0]) {
        const auto front = pooled.wheels[0]->position();
        wheelOffset[0] = {front[0], front[1], 0.0f};
        wheelOffset[1] = {-front[0], wheelOffset[0][1], 0.0f};
        const auto rear = pooled.wheels[2]->position();
        wheelOffset[2] = {rear[0], rear[1], 0.0f};
        wheelOffset[3] = {-rear[0], wheelOffset[2][1], 0.0f};
        bodyOffset = scaleOriginal(
            addOriginal(addOriginal(addOriginal(wheelOffset[0], wheelOffset[1]), wheelOffset[2]), wheelOffset[3]), 0.25f);
        if (leftCollisionBody && rightCollisionBody) {
            leftCollisionBody->SetXForm(
                bodyWorldPoint(*collisionBody, b2Vec2((wheelOffset[0][0] + wheelOffset[1][0]) * 0.5f / 100.0f,
                                                      (wheelOffset[0][1] + wheelOffset[1][1]) * 0.5f / 100.0f)),
                rotation[2] * -0.017453292f);
            rightCollisionBody->SetXForm(
                bodyWorldPoint(*collisionBody, b2Vec2((wheelOffset[2][0] + wheelOffset[3][0]) * 0.5f / 100.0f,
                                                      (wheelOffset[2][1] + wheelOffset[3][1]) * 0.5f / 100.0f)),
                rotation[2] * -0.017453292f);
        }
    }
    init1008 = 1000.0f;
}

void RetailVehicle::stop() {
    if (!enabled())
        return;
    // LevelObject::Stop0x316839 is empty.
    flags344 &= ~7u;
    motion.velocity = {0.0f, 0.0f, 0.0f};
    for (b2Body *b : {collisionBody, leftCollisionBody, rightCollisionBody}) {
        b->SetLinearVelocity(b2Vec2(0.0f, 0.0f));
        b->SetAngularVelocity(0.0f);
    }
    adjustEnginePitch(0);
}

// Vehicle::clean0x310dcd from 0x310de6 (OG-197); the caller ran removeAI0x340671.
void RetailVehicle::clean() {
    if (!collisionBody)
        return;
    // DestroyWheels0x309e69: +636 then +640, each DestroyBody and NULL when set.
    if (leftCollisionBody) {
        physicsWorld.DestroyBody(leftCollisionBody);
        leftCollisionBody = nullptr;
    }
    if (rightCollisionBody) {
        physicsWorld.DestroyBody(rightCollisionBody);
        rightCollisionBody = nullptr;
    }
    wheelJoint = rearWheelJoint = nullptr; // Joints die with their bodies inside Box2D.
    // delete body->userData; userData = NULL (only when set), then s_world->DestroyBody(body).
    if (collisionBody->GetUserData()) {
        collisionBody->SetUserData(nullptr);
        bodyData.reset();
    }
    physicsWorld.DestroyBody(collisionBody);
    collisionBody = nullptr;
    host.setVisible(*this, RetailVehicleNode::shadow, false); // +672 vt+0x50, no NULL test
    releasePhysics(); // ~PhysicAttributes0x321325 + delete, +24 = NULL (when set)
    host.vehicleDeactivated(*this); // EventManager::raise(EvVehicleDeactivated(this)) 0x310e50
}

// OG-441: Vehicle::playHorn 0x312fb9's draws and sound choice (retail_vehicle.h).
std::int32_t retailVehicleHornSound(RetailVehicle &vehicle, const std::function<std::int32_t()> &lrand48) {
    // 0x312fc4: r5 = lrand48() % 7 (__aeabi_idivmod).
    const std::int32_t column = lrand48() % 7;
    // 0x312fce: +972 == -1 -> lrand48() & 0x80000001 sign-fixed (% 2), stored to +972.
    std::int32_t behavior = vehicle.tuning().driverBehavior;
    if (behavior == -1) {
        behavior = lrand48() % 2;
        vehicle.setDriverRecord(vehicle.tuning().driverMetatype, behavior);
    }
    // The two .rodata rows the switch selects (0x312ff6.. / 0x313040..).
    static constexpr std::array<std::int32_t, 7> plain{0xe2, 0xef, 0xe6, 0xe8, 0xe5, 0xf4, 0xf3};
    static constexpr std::array<std::int32_t, 7> other{0xe2, 0xef, 0xe6, 0xe8, 0xec, 0xe3, 0xea};
    return (behavior == 0 ? plain : other)[static_cast<std::size_t>(column)];
}

// Vehicle::setSpeed0x30bccd (OG-197).
void RetailVehicle::setSpeed(RetailHeightController &physicInfo) {
    if (!physics())
        throw std::logic_error("Vehicle::setSpeed reads PhysicAttributes +24 (NULL in the original crashes).");
    std::uint32_t lanes = physicInfo.wrongWay(0) >> 6;
    if (!lanes)
        lanes = 1;
    const auto front = getFront(); // vt+0x3c LevelObject::GetFront0x31782d
    if (unknown240 == 6) {
        speed = 0.0f;
        value780 = unknown776;
    } else {
        const float value = static_cast<float>(static_cast<std::int32_t>(lanes)) * tune.maxSpeed / 5.0f;
        unknown776 = value;
        speed = value;
        value780 = value;
    }
    const float vx = speed * front[0], vy = speed * front[1];
    for (b2Body *b : {collisionBody, leftCollisionBody, rightCollisionBody}) {
        if (!b)
            throw std::logic_error("Vehicle::setSpeed writes bodies +632 / +636 / +640 (NULL in the original crashes).");
        b->SetLinearVelocity(b2Vec2(vx, vy)); // +0x40 / +0x44
    }
    const b2Vec2 velocity = collisionBody->GetLinearVelocity();
    motion.velocity[0] = velocity.x; // +116
    motion.velocity[1] = velocity.y; // +120
    physicInfo.setLaneOrdinalFromPosition(0, getPosition()); // vt+0x30 GetPosition0x31684d
}

void RetailVehicle::createBody() {
    if (!pooled.skin)
        throw std::logic_error("Vehicle CreateBody requires its skinned mesh node.");
    // Box2DUserInfo owner identity: the live LevelObject::s_type classification
    // the ContactListener / ContactFilter / canGoToPoint read (3 for a Car).
    const std::int32_t levelCategory = world().tables.category[cachedMetatype()];
    b2BodyDef definition; // VehicleBodyDefView: the 2.0.1 defaults, both dampings zero.
    definition.linearDamping = 0.0f;
    definition.angularDamping = 0.0f;
    collisionBody = physicsWorld.CreateBody(&definition);
    if (!collisionBody)
        throw std::runtime_error("Box2D refused the vehicle body.");
    auto created = host.createPhysicAttributes(*this, 5, *collisionBody);
    if (!created)
        throw std::logic_error("Vehicle CreateBody requires its PhysicAttributes.");
    if (physics())
        throw std::logic_error("Vehicle already owns PhysicAttributes.");
    RetailVehiclePhysicAttributes &physic = *created;
    adoptPhysics(std::move(created));
    for (std::size_t slot = 1; slot <= 4; ++slot)
        physic.setIsOnGround(slot, true);

    const auto &box = pooled.skin->boundingBox();
    const float halfWidth = box[1][0] / 100.0f;
    const float front = halfWidth + box[0][1] / 100.0f;
    const float rear = box[1][1] / 100.0f - halfWidth;
    b2PolygonDef hull;
    hull.vertexCount = 4;
    hull.vertices[0].Set(-halfWidth, front);
    hull.vertices[1].Set(halfWidth, front);
    hull.vertices[2].Set(halfWidth, rear);
    hull.vertices[3].Set(-halfWidth, rear);
    hull.density = 1.0f;
    hull.filter.categoryBits = 8;
    hull.filter.maskBits = 0xffff;
    hull.filter.groupIndex = static_cast<int16>(physic.index() + 1);
    b2CircleDef frontCap;
    frontCap.density = 1.0f;
    frontCap.filter = hull.filter;
    frontCap.radius = halfWidth;
    frontCap.localPosition.Set(0.0f, rear);
    b2CircleDef rearCap;
    rearCap.density = 1.0f;
    rearCap.filter = hull.filter;
    rearCap.localPosition.Set(0.0f, front);
    rearCap.radius = halfWidth;
    b2PolygonDef sensor;
    sensor.SetAsBox(static_cast<float>(tune.sensorWidth) * 0.5f / 100.0f, 2.5f,
                    b2Vec2(0.0f, (static_cast<float>(tune.sensorLength) + 500.0f) * -0.5f / 100.0f), 0.0f);
    sensor.isSensor = true;
    sensor.density = 1.0f;
    for (b2ShapeDef *shape : std::initializer_list<b2ShapeDef *>{&hull, &frontCap, &rearCap, &sensor})
        if (!collisionBody->CreateShape(shape))
            throw std::runtime_error("Box2D refused a vehicle shape.");

    const auto position = getPosition();
    collisionBody->SetXForm(b2Vec2(position[0] / 100.0f, position[1] / 100.0f), -0.017453292519943295f * rotationZ);
    collisionBody->SetMassFromShapes();
    b2MassData mass;
    mass.I = collisionBody->GetInertia();
    mass.center = collisionBody->GetLocalCenter();
    mass.mass = static_cast<float>(tune.mass) / 3.0f;
    collisionBody->SetMass(&mass);

    ownerState = RetailPhysicsOwnerState{levelCategory, 0.0f, 0.0f, 0};
    bodyData = std::make_unique<RetailPhysicsBodyData>();
    bodyData->owner = &ownerState;
    bodyData->heightsCm = {0.0f, 0.0f, 0.0f, 0.0f};
    bodyData->jumpSurface = false;
    auto reads = std::make_shared<CollisionReads>(*this, *pooled.skin); // Box2DUserInfo +4 = +324 (non-NULL above)
    bodyData->liveOwner = reads;
    bodyData->liveNode = reads;
    collisionBody->SetUserData(bodyData.get());
    createWheels();
    for (auto &s : spring) {
        s.mass = static_cast<float>(tune.mass) * 0.25f;
        s.offset = 0.0f;
    }
}

void RetailVehicle::createWheels() {
    if (!pooled.wheels[0])
        return;
    if (!pooled.wheels[2])
        throw std::logic_error("Vehicle CreateWheels requires its rear wheel node.");
    const auto front = pooled.wheels[0]->position();
    wheelOffset[0] = {front[0], front[1], 0.0f};
    wheelOffset[1] = {-front[0], front[1], 0.0f};
    const auto rear = pooled.wheels[2]->position();
    wheelOffset[2] = {rear[0], rear[1], 0.0f};
    wheelOffset[3] = {-rear[0], rear[1], 0.0f};
    bodyOffset = scaleOriginal(
        addOriginal(addOriginal(addOriginal(wheelOffset[0], wheelOffset[1]), wheelOffset[2]), wheelOffset[3]), 0.25f);

    b2BodyDef frontDef;
    frontDef.linearDamping = 0.0f;
    frontDef.angularDamping = 0.0f;
    leftCollisionBody = physicsWorld.CreateBody(&frontDef);
    if (!leftCollisionBody)
        throw std::runtime_error("Box2D refused the vehicle front wheel body.");
    leftCollisionBody->SetXForm(
        bodyWorldPoint(*collisionBody, b2Vec2((wheelOffset[0][0] + wheelOffset[1][0]) * 0.5f / 100.0f,
                                              (wheelOffset[0][1] + wheelOffset[1][1]) * 0.5f / 100.0f)),
        -0.017453292f * rotationZ);
    leftCollisionBody->SetUserData(bodyData.get());
    b2BodyDef rearDef;
    rearDef.linearDamping = 0.0f;
    rearDef.angularDamping = 0.0f;
    rightCollisionBody = physicsWorld.CreateBody(&rearDef);
    if (!rightCollisionBody)
        throw std::runtime_error("Box2D refused the vehicle rear wheel body.");
    rightCollisionBody->SetXForm(
        bodyWorldPoint(*collisionBody, b2Vec2((wheelOffset[2][0] + wheelOffset[3][0]) * 0.5f / 100.0f,
                                              (wheelOffset[2][1] + wheelOffset[3][1]) * 0.5f / 100.0f)),
        -0.017453292f * rotationZ);
    rightCollisionBody->SetUserData(bodyData.get());

    for (b2Body *wheel : {leftCollisionBody, rightCollisionBody}) {
        b2PolygonDef shape;
        shape.SetAsBox(static_cast<float>(tune.tireWidth) * 0.5f / 100.0f, static_cast<float>(tune.tireLength) / 100.0f);
        shape.density = 1.0f;
        shape.filter.categoryBits = 0;
        shape.filter.maskBits = 0;
        shape.filter.groupIndex = 0;
        if (!wheel->CreateShape(&shape))
            throw std::runtime_error("Box2D refused a vehicle wheel shape.");
    }
    leftCollisionBody->SetMassFromShapes();
    rightCollisionBody->SetMassFromShapes();
    b2MassData mass;
    mass.I = leftCollisionBody->GetInertia();
    mass.center = leftCollisionBody->GetLocalCenter();
    mass.mass = static_cast<float>(tune.mass) / 3.0f;
    leftCollisionBody->SetMass(&mass);
    rightCollisionBody->SetMass(&mass); // Original reuses the front wheel's mass data.

    b2RevoluteJointDef revolute;
    revolute.Initialize(collisionBody, leftCollisionBody, leftCollisionBody->GetWorldCenter());
    revolute.enableMotor = false;
    revolute.maxMotorTorque = 100.0f;
    wheelJoint = physicsWorld.CreateJoint(&revolute);
    b2PrismaticJointDef prismatic;
    prismatic.Initialize(collisionBody, rightCollisionBody, rightCollisionBody->GetWorldCenter(), b2Vec2(1.0f, 0.0f));
    prismatic.enableLimit = true;
    prismatic.upperTranslation = 0.0f;
    prismatic.lowerTranslation = 0.0f;
    rearWheelJoint = physicsWorld.CreateJoint(&prismatic);
    // removeWheelCollisions0x30a605: mask nonzero shapes are saved and masked.
    for (b2Body *wheel : {leftCollisionBody, rightCollisionBody})
        for (b2Shape *shape = wheel->GetShapeList(); shape; shape = shape->GetNext())
            if (shape->GetFilterData().maskBits) {
                collisionFilter = shape->GetFilterData();
                b2FilterData filter = collisionFilter;
                filter.maskBits = 0;
                shape->SetFilterData(filter);
            }
}

void RetailVehicle::updatePhysic(float elapsed) {
    auto &s = suspensionNow;
    auto &p = suspensionPrev;
    auto &w = wheelVerticalVelocity;
    {
        const bool a = p[0] < 0.0f, b = p[1] < 0.0f;
        const bool rolled = (a && p[3] < 0 && p[1] > 0 && p[2] > 0) || (b && p[2] < 0 && p[0] > 0 && p[3] > 0) ||
                            (a && p[2] < 0 && p[3] > 0 && p[1] > 0) || (b && p[3] < 0 && p[2] > 0 && p[0] > 0) ||
                            !(speed > 0.01f);
        if (!rolled || init1008 > 0) {
            init1008 += elapsed * -1000.0f;
            if (init1008 < 0)
                init1008 = 0;
            for (std::size_t i = 0; i < 4; ++i) {
                const auto &m = absolute();
                const auto &o = wheelOffset[i];
                wheelPosition[i] = {o[0] * m[0] + o[1] * m[4] + o[2] * m[8] + m[12],
                                    o[0] * m[1] + o[1] * m[5] + o[2] * m[9] + m[13],
                                    o[0] * m[2] + o[1] * m[6] + o[2] * m[10] + m[14]};
            }
        }
    }
    if (!rightCollisionBody || !leftCollisionBody)
        return;
    b2Body &left = *leftCollisionBody, &right = *rightCollisionBody;
    auto &physic = attributes();
    const float leftNormalY = left.GetXForm().R.col1.y, leftNormalX = left.GetXForm().R.col1.x;
    const float rightNormalY = right.GetXForm().R.col1.y, rightNormalX = right.GetXForm().R.col1.x;
    b2Vec2 leftImpulse, rightImpulse;
    const float massF = static_cast<float>(tune.mass);
    if (flags344 & 0x800) {
        const b2Vec2 lv = left.GetLinearVelocity();
        const float l = -(leftNormalX * lv.x + leftNormalY * lv.y) * massF / 3.0f;
        leftImpulse.Set(l * leftNormalX, l * leftNormalY);
        const b2Vec2 rv = right.GetLinearVelocity();
        const float r = massF * -(rightNormalX * rv.x + rightNormalY * rv.y) / 3.0f;
        rightImpulse.Set(r * rightNormalX, r * rightNormalY);
    } else {
        const b2Vec2 lv = left.GetLinearVelocity(), rv = right.GetLinearVelocity();
        const float lf = clampOriginal(0.1f, 0.01f, 1.0f);
        const float l = -(lv.x * leftNormalX + lv.y * leftNormalY) * lf * massF / 3.0f;
        leftImpulse.Set(l * leftNormalX, l * leftNormalY);
        const float rf = clampOriginal(0.15f, 0.01f, 1.0f);
        const float r = -(rv.x * rightNormalX + rv.y * rightNormalY) * rf * massF / 3.0f;
        rightImpulse.Set(r * rightNormalX, r * rightNormalY);
        const float thr = tune.skidThreshold;
        const std::uint32_t fl = flags344;
        const float inv = 1000.0f / massF;
        const float stopLimit = thr * 15000.0f;
        const float skidLimit = thr * 20000.0f;
        const float sm0 = (rightImpulse.x * rightImpulse.x + rightImpulse.y * rightImpulse.y) * inv;
        const float skidMeasure = inv * sm0;
        if (skidAmount > 0) {
            skidAmount += elapsed;
            if (skidAmount > 1)
                skidAmount = 1;
            const float friction = massF * (thr * 0.3f) / 1000.0f;
            const float f4 = friction * 0.25f;
            const float remaining = 1.0f - skidAmount;
            const float ls = remaining + friction * skidAmount;
            leftImpulse.x *= ls;
            leftImpulse.y *= ls;
            const float rs = remaining + f4 * skidAmount;
            rightImpulse.x *= rs;
            rightImpulse.y *= rs;
            if (stopLimit > skidMeasure) {
                skidAmount = 0;
                if (driverIsPlayer())
                    host.driftFinished();
            }
        } else if (skidLimit < skidMeasure) {
            skidAmount = (flags344 & 2) ? 1.0f : 0.5f;
        } else if (skidMeasure > thr * 5000.0f && (fl & 2)) {
            skidAmount = 1.0f;
        }
    }
    b2Vec2 drag(0.0f, 0.0f);
    if (coasting && speed > 0.05f)
        drag = right.GetLinearVelocity();
    const float dragLength = std::sqrt(drag.x * drag.x + drag.y * drag.y);
    if (dragLength != 0) {
        const float scale = tune.coastDrag / dragLength;
        drag.x *= scale;
        drag.y *= scale;
    }
    const float directionX = -right.GetXForm().R.col2.x, directionY = -right.GetXForm().R.col2.y;
    const float gain = driveForce + driveForce;
    b2Vec2 drive(directionX * gain, directionY * gain);
    const float gravityStep = elapsed * -1960.0f;
    // The averaged ground normal (and its weight projection) is computed by the
    // original but never read afterwards; its four live normal reads remain.
    {
        const Point n1 = physic.normal(1), n2 = physic.normal(2), n3 = physic.normal(3), n4 = physic.normal(4);
        (void)retailSceneNormalizeVector(scaleOriginal(addOriginal(addOriginal(addOriginal(n1, n2), n3), n4), 0.25f));
    }
    const auto waterDrag = [&](float &maximum) {
        if (physic.materialType(0) == materialTypes->water()) {
            if (speed > 5) {
                drag = right.GetLinearVelocity();
                const float square = drag.x * drag.x + drag.y * drag.y;
                if (std::sqrt(square) > 0) {
                    const float factor = 5.0f * tune.coastDrag / std::sqrt(square);
                    drag.x *= factor;
                    drag.y *= factor;
                }
            }
            maximum = clampOriginal(maximum, 0.0f, 5.0f);
        }
    };
    if (!(unknown511 & 1) && !(flags344 & 0x20) && (contact[3] || contact[2] || contact[1] || contact[0])) {
        const float healthRatio = static_cast<float>(health) / static_cast<float>(maxHealth);
        float maximum;
        if (flags344 & 0x800) {
            if (healthRatio > 0.5f)
                maximum = unknown776;
            else {
                maximum = (healthRatio < 0.15f ? 0.15f : healthRatio) * unknown776;
                maximum = maximum + maximum;
            }
            if (flags344 & 0x10000000) {
                if (RetailVehicle *chased = host.playerVehicle()) {
                    maximum = static_cast<float>(static_cast<double>(maximum) *
                                                 (static_cast<double>(turnAmount) * -0.7 + 1.0));
                    const Point diff = subOriginal(chased->getPosition(), getPosition());
                    const float range = dotOriginal(diff, getFront()) / 4500.0f;
                    maximum += maximum * clampOriginal(range, -1.0f, 1.0f) * 0.6700000166893005f;
                }
            }
            waterDrag(maximum);
            if (!(speed < maximum) && !(driveForce < 0))
                drive.Set(0, 0);
        } else {
            if (healthRatio > 0.5f)
                maximum = tune.maxSpeed;
            else {
                maximum = (healthRatio < 0.15f ? 0.15f : healthRatio) * tune.maxSpeed;
                maximum = maximum + maximum;
            }
            waterDrag(maximum);
            if (!(speed < maximum))
                drive.Set(0, 0);
        }
        right.ApplyForce(b2Vec2(drive.x - drag.x, drive.y - drag.y), right.GetXForm().position);
        right.ApplyImpulse(rightImpulse, right.GetXForm().position);
        left.ApplyImpulse(leftImpulse, left.GetXForm().position);
    }
    if (unknown511 & 1) {
        int contacts = contact[0];
        contacts += contact[1];
        contacts += contact[2];
        contacts += contact[3];
        const float v = elapsed * (static_cast<float>(contacts) * 0.25f) * -1.5f + 1.0f;
        const float factor = v < 1.0f ? (v < 0.0f ? 0.0f : v) : 1.0f;
        for (b2Body *b : {&left, &right}) {
            const b2Vec2 lv = b->GetLinearVelocity();
            b->SetLinearVelocity(b2Vec2(factor * lv.x, factor * lv.y));
            b->SetAngularVelocity(b->GetAngularVelocity() * factor);
        }
        const b2Vec2 lv = left.GetLinearVelocity();
        const float length = lv.x * lv.x + lv.y * lv.y + left.GetAngularVelocity();
        if (length < 0.001f) {
            stop();
            unknown511 = 0;
        }
    }
    // Cliff impulses; slots 3 and 4 write the rear body from the FRONT body's
    // velocity, as the original does.
    for (std::size_t slot = 1; slot <= 4; ++slot) {
        if (physic.materialType(slot) != materialTypes->cliff() || !contact[slot - 1])
            continue;
        const Point n = physic.normal(slot);
        const b2Vec2 u = left.GetLinearVelocity();
        b2Body &target = slot <= 2 ? left : right;
        target.SetLinearVelocity(b2Vec2(u.x + n[0], u.y + n[1]));
    }
    if (!(unknown511 & 1)) {
        float steer = turnAmount;
        if (!(flags344 & 0x800)) {
            if (steer == 0)
                steer = 0;
            else if (steer != 1)
                steer = std::pow(steer, 1.6180340051651f);
        }
        const float sign = turnLeft ? 1.0f : -1.0f;
        const b2XForm &xf = collisionBody->GetXForm();
        const float mx = (wheelOffset[0][0] + wheelOffset[1][0]) * 0.5f / 100.0f;
        const float my = (wheelOffset[0][1] + wheelOffset[1][1]) * 0.5f / 100.0f;
        const float vx0 = mx * xf.R.col1.x + my * xf.R.col2.x;
        const float py0 = mx * xf.R.col1.y + my * xf.R.col2.y + xf.position.y;
        const float px0 = vx0 + xf.position.x;
        const b2Vec2 pivot(px0, py0);
        const float angle = std::atan2(xf.R.col1.y, xf.R.col1.x);
        const float turn = (tune.steeringLimit * 0.01745329238474369f) * steer * sign *
                           (1.0f - speed / tune.maxSpeed * tune.steerSpeedFactor) * tune.steerScale;
        left.SetXForm(pivot, angle - turn);
    }
    const Point delta = subOriginal(motion.velocity, motion.previousVelocity);
    float vertical = dotOriginal(delta, getFront());
    vertical = vertical * getFront()[2] * 100.0f * elapsed;
    const Point front3 = getFront();
    const float pvDot = motion.velocity[0] * front3[0] + motion.velocity[1] * front3[1] + motion.velocity[2] * front3[2];
    const float projected = pvDot * getFront()[2] * 100.0f;
    vertical = gravityStep + vertical;
    for (auto &value : w)
        value += vertical;
    if (s[0] < 0 && s[3] < 0 && s[1] > 0 && s[2] > 0)
        w = {0, 0, 0, 0};
    if (s[1] < 0 && s[2] < 0 && s[0] > 0 && s[3] > 0)
        w = {0, 0, 0, 0};
    if (s[0] < 0 && s[2] < 0 && s[3] > 0 && s[1] > 0) {
        w[1] = 0;
        w[3] = 0;
    }
    if (s[1] < 0 && s[3] < 0 && s[2] > 0 && s[0] > 0) {
        w[0] = 0;
        w[2] = 0;
    }
    const bool jump = physic.isPositionOnJump(getPosition());
    if (!init388 && jump && host.playerVehicle() == this)
        host.recordOnJump(physic.jumpFlags());
    init388 = jump;
    init652 = physic.height(getPosition(), 0, false);
    for (std::size_t i = 0; i < 4; ++i)
        wheelGroundHeights[i] = contact[i] && physic.hasHeightmap(i + 1)
                                    ? physic.height(wheelPosition[i], i + 1, false)
                                    : physic.heightFrom(0, wheelPosition[i], i + 1);
    for (std::size_t i = 0; i < 4; ++i)
        s[i] = (wheelGroundHeights[i] - wheelPosition[i][2]) * physic.normal(i + 1)[2];
    contact = {false, false, false, false};
    for (auto &value : s)
        value = clampOriginal(value, -tune.lowerTravel, tune.upperTravel);
    if (init652 < getPosition()[2] + static_cast<float>(tune.tireLength) || unknown505)
        for (std::size_t i = 0; i < 4; ++i)
            wheelPosition[i][2] += elapsed * w[i];
    for (std::size_t i : {0u, 2u, 1u, 3u})
        if (wheelPosition[i][2] < wheelGroundHeights[i]) {
            wheelPosition[i][2] = wheelGroundHeights[i];
            w[i] = projected;
        }
    for (std::size_t i = 0; i < 4; ++i)
        if (wheelPosition[i][2] <= 1 + wheelGroundHeights[i])
            contact[i] = true;
    if (!contact[0] && !contact[1] && !contact[2] && !contact[3])
        unknown505 = true;
    else if (unknown505) {
        unknown505 = false;
        if (driverIsPlayer())
            host.jumpFinished();
    }
    for (auto &k : spring) {
        const float acceleration = (-(1000.0f * tune.springRate) * k.offset / k.mass - k.velocity * tune.damping) -
                                   9.800000190734863f;
        k.velocity += elapsed * acceleration;
        k.offset += elapsed * k.velocity;
    }
    spring[0].offset -= s[0] - p[0];
    spring[1].offset -= s[1] - p[1];
    spring[2].offset -= s[3] - p[3]; // Original rear pairing: 712/728 then 708/724.
    spring[3].offset -= s[2] - p[2];
    for (auto &k : spring)
        k.offset = clampOriginal(k.offset, -tune.lowerTravel, tune.upperTravel);
    p = s;
    // Light, trail and siren tail.
    if (flags344 & 2) {
        if (host.hasLightMounts(*this) && static_cast<double>(host.rearDamage(*this)) < 0.35) {
            const float nrx = -euler[0];
            const float ry = euler[1];
            const auto rotation = retailSceneEulerQuaternion(nrx, -ry, 0);
            const auto mounts = host.lightMountOffsets(*this);
            const Point rear = retailVehicleRotate(rotation, {mounts[0][0], mounts[0][1], mounts[0][2] + spring[3].offset});
            const Point frontMount =
                retailVehicleRotate(rotation, {mounts[1][0], mounts[1][1], mounts[1][2] + spring[2].offset});
            host.setLightMounts(*this, rear, frontMount);
            if (unknown132 == 3 || unknown132 == 1)
                host.selectLights(*this, unknown132);
        }
    }
    if (!(flags344 & 2) && host.hasLightMounts(*this))
        host.lightsOff(*this);
    if ((!(flags344 & 2) && skidAmount <= 0) || !contact[3] || !contact[2]) {
        // Trail+0x4c = true on every present wheel trail, wheels 0..3 in order.
        for (auto *trail : wheelTrails)
            if (trail)
                trail->stop();
    }
    if (unknown240 == 3)
        host.siren(*this, (flags344 & 0x8000000) != 0);
}

void RetailVehicle::stepPhysic() {
    const auto &m = absolute();
    const b2Vec2 &bp = collisionBody->GetXForm().position;
    const float x = 100.0f * bp.x;
    const float y = 100.0f * bp.y;
    const float height = (wheelPosition[0][2] + wheelPosition[1][2] + wheelPosition[2][2] + wheelPosition[3][2]) * 0.25f;
    const float offsetZ = bodyOffset[0] * m[2] + bodyOffset[1] * m[6] + bodyOffset[2] * m[10];
    const Point position{x, y, height - offsetZ};
    Point forward = subOriginal(scaleOriginal(addOriginal(wheelPosition[1], wheelPosition[0]), 0.5f),
                                scaleOriginal(addOriginal(wheelPosition[3], wheelPosition[2]), 0.5f));
    Point right = subOriginal(scaleOriginal(addOriginal(wheelPosition[1], wheelPosition[3]), 0.5f),
                              scaleOriginal(addOriginal(wheelPosition[0], wheelPosition[2]), 0.5f));
    forward = retailSceneNormalizeVector(forward);
    right = retailSceneNormalizeVector(right);
    // The original also normalizes forward x right here; the result is unused.
    if (std::fabs(forward[2]) > 0.95f) {
        contact = {false, false, false, false};
        init1008 = 1000.0f;
    }
    const Point flatForward = retailSceneNormalizeVector({forward[0], forward[1], 0.0f});
    const Point flatRight = retailSceneNormalizeVector({right[0], right[1], 0.0f});
    float forwardAngle = std::acos(clampOriginal(dotOriginal(flatForward, forward), -1.0f, 1.0f));
    float rightAngle = std::acos(clampOriginal(dotOriginal(flatRight, right), -1.0f, 1.0f));
    if (dotOriginal({0, 0, 1}, forward) < 0.0f)
        forwardAngle = -forwardAngle;
    if (dotOriginal({0, 0, 1}, right) < 0.0f)
        rightAngle = -rightAngle;
    const auto yaw = retailSceneAngleAxisQuaternion(rotationZ * 0.01745329238474369f, {0, 0, 1});
    const auto pitch = retailSceneAngleAxisQuaternion(forwardAngle, {1, 0, 0});
    const auto roll = retailSceneAngleAxisQuaternion(-rightAngle, {0, 1, 0});
    auto &root = sceneNode()->root();
    root.setRotation(retailVehicleMultiply(retailVehicleMultiply(yaw, pitch), roll));
    root.setPosition(position);
    root.updateAbsolutePosition(false);
    if (driverIsPlayer()) {
        const Point d = subOriginal(position, previousPos);
        const float distance = static_cast<float>(std::sqrt(static_cast<double>(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])));
        host.addDistanceDriven(distance);
        if (skidAmount > 0.0f)
            host.addCurrentDriftDistance(distance);
        if (unknown505)
            host.addCurrentJumpDistance(distance);
    }
    previousPos = position;
}

// ============================================================================
// OG-109: Vehicle::Update, controls derivation, collision/damage, explode,
// repair and the engine pitch/gear producer. Literal ports of the matched
// original functions; host calls are the unported callees at their original
// call points.

namespace {
// gameloft::vehicle::gear_profiles::profiles (built by the Vehicle.cpp static
// initializer 0x30b59d) point into retail .rodata 0x41fdb0..0x41feaf. The
// original indexes shiftSpeeds/gearPowers with gear-1/gear/gear-2 without
// bounds, reaching neighbouring rodata words (the top gear reads the next
// array's first word); those words are kept so the indexing stays literal.
constexpr std::uint32_t gearRodataBase = 0x41fdb0u;
constexpr std::uint32_t gearRodata[] = {
    0x00000004, 0x00000004, 0x00000019, 0x00000008, 0x00000004, 0x00000017, 0x0000000b, 0x0000000b,
    0x00000010, 0x00000008, 0x00000032, 0x0000005a, 0x00000082, 0x000000a0, 0x3fd9999a, 0x3fc00000,
    0x3f666666, 0x3f000000, 0x3e800000, 0x00000028, 0x00000050, 0x00000078, 0x00000096, 0x000000aa,
    0x0000002d, 0x0000004b, 0x00000064, 0x00000082, 0x3fb33333, 0x3f99999a, 0x3f666666, 0x3f19999a,
    0x3ecccccd, 0x00000019, 0x00000032, 0x00000050, 0x0000006e, 0x00000078, 0x00000028, 0x00000041,
    0x0000005a, 0x3f400000, 0x3f400000, 0x3fa00000, 0x3f400000, 0x3f400000, 0x00000019, 0x00000023,
    0x00000041, 0x00000055, 0x00000028, 0x0000004b, 0x0000006e, 0x00000082, 0x3fa66666, 0x3fa66666,
    0x3f800000, 0x3f4ccccd, 0x3ecccccd, 0x00000014, 0x0000003c, 0x0000005a, 0x00000082, 0x00000096};
struct GearProfile {
    std::uint32_t gearCount, shiftSpeeds, accelerationFactors; // count, rodata addresses
};
constexpr GearProfile gearProfiles[] = {
    {5, 0x41fdd8u, 0x41fde8u}, {5, 0x41fe10u, 0x41fe20u}, {4, 0x41fe48u, 0x41fe54u}, {5, 0x41fe78u, 0x41fe88u}};

const GearProfile &gearProfileAt(std::int32_t index) {
    if (index < 0 || index >= 4)
        throw std::out_of_range("Vehicle gear profile index outside gear_profiles::profiles.");
    return gearProfiles[index];
}
std::uint32_t gearWord(std::uint32_t array, std::uint32_t index) {
    // Original 32-bit address arithmetic: array + 4 * index (mod 2^32).
    const std::uint32_t address = array + 4u * index;
    const std::uint32_t offset = address - gearRodataBase;
    if (address < gearRodataBase || offset / 4u >= std::size(gearRodata))
        throw std::out_of_range("Vehicle gear profile read outside the captured retail rodata.");
    return gearRodata[offset / 4u];
}
float gearFloat(std::uint32_t array, std::uint32_t index) {
    const std::uint32_t word = gearWord(array, index);
    float value;
    std::memcpy(&value, &word, 4);
    return value;
}
// irr::core::clamp for int (min_(max_(v, lo), hi)).
std::int32_t clampInt(std::int32_t value, std::int32_t low, std::int32_t high) {
    const std::int32_t raised = value < low ? low : value;
    return raised < high ? raised : high;
}
// vector3d<float>::getLength: (f32)sqrt((f64)(X*X + Y*Y + Z*Z)).
float lengthOriginal(const Point &v) {
    return static_cast<float>(std::sqrt(static_cast<double>(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])));
}
// Vehicle::s_small/medium/hardImpactSounds (retail .rodata 0x41f7e4/0x41f7f0/0x41f7fc).
constexpr std::int32_t smallImpactSounds[3] = {117, 109, 108};
constexpr std::int32_t mediumImpactSounds[3] = {115, 118, 102};
constexpr std::int32_t hardImpactSounds[3] = {112, 105, 121};
constexpr std::uint32_t white = 0xffffffffu;
constexpr std::uint32_t burned = 0xff231919u; // SColor(255, 35, 25, 25)
} // namespace

// OG-425: gear_profiles::profiles read for the CityRender vehicle tests (the same captured rodata words).
std::uint32_t retailVehicleGearCount(std::int32_t profile) { return gearProfileAt(profile).gearCount; }
float retailVehicleGearAcceleration(std::int32_t profile, std::uint32_t index) {
    return gearFloat(gearProfileAt(profile).accelerationFactors, index);
}
std::uint32_t retailVehicleGearShiftKmh(std::int32_t profile, std::uint32_t index) {
    return gearWord(gearProfileAt(profile).shiftSpeeds, index);
}

RetailVehicleState RetailVehicle::state() const {
    RetailVehicleState s = vehicleState;
    s.driveForce = driveForce;
    s.coasting = coasting;
    s.speed = speed;
    s.direction = unknown132;
    s.health = health;
    s.maxHealth = maxHealth;
    s.deathTimer = deathTimer;
    return s;
}

void RetailVehicle::accelerate(float amount) {
    vehicleState.accelerationAmount = amount;
    flags344 = (flags344 | 1u) & ~2u;
}

void RetailVehicle::brake(float amount) {
    vehicleState.brakeAmount = amount;
    flags344 = (flags344 | 2u) & ~1u;
}

void RetailVehicle::turn(bool left, float amount) {
    turnLeft = left;
    turnAmount = amount;
    flags344 |= 4u;
}

void RetailVehicle::setScriptedControls(float throttle, float steer, float steerExtra) {
    vehicleState.scriptedControls = {throttle, steer, steerExtra};
}

std::int32_t RetailVehicle::getVelDirec() {
    if (enabled()) {
        const b2Vec2 v = collisionBody->GetLinearVelocity();
        const Point velocity{v.x, v.y, 0.0f};
        const Point front = getFront();
        if (lengthOriginal(velocity) > 0.00001f) {
            const float alignment = (front[0] * velocity[0] + front[1] * velocity[1]) + front[2] * velocity[2];
            if (alignment == 0.0f)
                return 2;
            if (alignment > 0.0f)
                return 1;
            return 3;
        }
    }
    return 0;
}

void RetailVehicle::shiftGears(std::uint32_t speedKmh) {
    auto &gear = vehicleState.gear;
    if (getVelDirec() == 3) {
        gear = 0xffffffffu;
        return;
    }
    if (gear == 0xffffffffu)
        gear = 1;
    const std::uint32_t current = gear;
    const GearProfile &profile = gearProfileAt(tune.gearProfile);
    if (current < profile.gearCount && speedKmh >= gearWord(profile.shiftSpeeds, current - 1))
        gear = current + 1;
    else if (current > 1 && speedKmh < gearWord(profile.shiftSpeeds, current - 2))
        gear = current - 1;
}

float RetailVehicle::adjustEnginePitch(std::uint32_t speedKmh) {
    auto &st = vehicleState;
    const GearProfile &profile = gearProfileAt(tune.gearProfile);
    float range;
    float result = 0.0f;
    if (st.gear == profile.gearCount) {
        const std::uint32_t lower = gearWord(profile.shiftSpeeds, st.gear - 2);
        const std::uint32_t span = lower - gearWord(profile.shiftSpeeds, st.gear - 3);
        range = static_cast<float>(span);
        if (!(speedKmh > lower + span))
            st.gearProgress = static_cast<float>(speedKmh - lower) / range;
    } else if (st.gear == 1 || st.gear == 0xffffffffu) {
        range = static_cast<float>(gearWord(profile.shiftSpeeds, 0));
        st.gearProgress = static_cast<float>(speedKmh) / range;
        result = 1.0f - st.gearProgress;
    } else {
        const std::uint32_t lower = gearWord(profile.shiftSpeeds, st.gear - 2);
        range = static_cast<float>(gearWord(profile.shiftSpeeds, st.gear - 1) - lower);
        st.gearProgress = static_cast<float>(speedKmh - lower) / range;
    }
    if (st.gearProgress > 1.0f)
        st.gearProgress = 1.0f;
    else if (st.gearProgress < 0.0f)
        st.gearProgress = 0.0f;
    st.enginePitchSpeed = static_cast<float>(speedKmh) - range * (1.0f - st.gearProgress) * st.enginePitchFalloff;
    if (st.enginePitchSpeed < 0.0f)
        st.enginePitchSpeed = 0.0f;
    return result;
}

void RetailVehicle::playDriveSfx(std::uint32_t speedKmh) {
    auto &st = vehicleState;
    if (!(flags344 & 0x10u))
        return;
    const bool grounded = contact[3] && contact[2] && contact[1] && contact[0];
    if (skidAmount > 0.0f && grounded && !host.isSoundPlaying(123)) {
        host.playSound(123, false, true);
    } else if (skidAmount > 0.0f && grounded && !st.airborneSound && !(skidAmount <= 0.0f)) {
        if ((flags344 & 2u) && unknown132 == 1 && !st.airborneSound && !host.isSoundPlaying(106))
            host.playSound(106, false, true);
        else if (!((flags344 & 2u) && unknown132 == 1 && !st.airborneSound) && host.isSoundPlaying(106))
            host.stopSound(106);
    } else {
        host.stopSound(123);
    }
    if (!contact[0] && !contact[1] && !contact[2] && !contact[3])
        st.airborneSound = 1;
    if (st.airborneSound && (contact[0] || contact[1] || contact[2] || contact[3])) {
        st.airborneSound = 0;
        const std::int32_t id = smallImpactSounds[host.lrand48() % 3];
        host.playSound(id, false, true);
    }
    std::int32_t state = 0;
    if (speedKmh > 1) {
        adjustEnginePitch(speedKmh);
        state = 1;
    }
    if (st.driveSfxState != state)
        st.driveSfxState = state;
}

void RetailVehicle::timelineMiddle(RetailVehicleNode node) {
    if (const auto t = host.timeline(*this, node)) {
        host.jumpTimeline(*this, node, static_cast<std::int32_t>(static_cast<float>(t->start + t->end) * 0.5f));
        host.setTimelineScale(*this, node, 1.0f);
    }
}

void RetailVehicle::timelineStart(RetailVehicleNode node) {
    if (const auto t = host.timeline(*this, node)) {
        host.jumpTimeline(*this, node, t->start);
        host.setTimelineScale(*this, node, 0.0f);
    }
}

float RetailVehicle::damageWeight(std::size_t target) const {
    if (!damageMorph)
        throw std::logic_error("Vehicle repairVisualState (+908) is NULL: the original dereferences it.");
    return damageMorph->morphRuntime()->controller().targets.at(target).weight;
}

void RetailVehicle::cleanupSounds() {
    // driver == (Character*)(SavePositionInterface*)GetPlayer(): a literal
    // identity compare, NULL included.
    if (driver == host.player()) {
        host.saveAndStopRadio(*this);
        host.stopSound(123);
        host.stopSound(106);
        host.stopCarSounds(*this);
        host.updateCarSounds(*this, vehicleState.enginePitchSpeed, vehicleState.gear);
    }
    if (vehicleState.skidSoundPlaying) {
        host.stopSound(119);
        vehicleState.skidSoundPlaying = false;
    }
}

void RetailVehicle::cleanupTargetDetection() {
    if (flags344 & (1u << 14)) {
        flags344 &= ~(1u << 14);
        host.raiseVehicleEvent(*this, 19);
    }
}

void RetailVehicle::tagForKill(bool tagged) {
    if (tagged) {
        flags344 |= 1u << 25;
        setFlags(flags() | 4u); // unknown4 |= 4
        host.displayOnMinimap(*this, true, true);
        showHighlight(0);
    } else {
        flags344 &= ~(1u << 25);
        host.displayOnMinimap(*this, false, true);
        showHighlight(-1);
    }
}

// Vehicle::disable 0x310fa9 (OG-308).
void RetailVehicle::disableVehicle(RetailVehicleDisableHost &d) {
    if (!enabled()) // LevelObject::isEnabled 0x31683d
        return;
    if (flags344 & (1u << 25)) // 0x310fbe: +344 lsl 6 (bit 25)
        tagForKill(false);
    // PlayerTest::GetPlayer 0x300dc9: the original dereferences it (vt+0x1c) without a NULL test.
    if (!host.player())
        throw std::logic_error("Vehicle::disable 0x310fc8: PlayerTest::GetPlayer() is NULL (the original calls its "
                               "vt+0x1c getVehicle).");
    if (host.playerVehicle() == this) { // vt+0x1c PlayerTest::getVehicle 0x301231
        d.minimapFollowPlayer();         // Application +0x4c +0x88: when non-NULL, +0x44 = GetPlayer() + 4
        if ((d.playerFlags240() & 0x400u) && d.playerHasVehicle()) { // +0xf0 lsl 21 (bit 10), +4 vt+0xbc
            d.playerStopDriving(7, true);
            d.playerSetAnimation(0xa5, 1.0f, false, false, false); // +4 vt+0xa0
            d.hudWalking();
            d.exitCar(true);
        } else {
            d.cameraEnterMode(0, 0.3f, 0); // 0x3e99999a
        }
        d.playerClearVehicle(); // vt+0x10 setVehicle(NULL)
    }
    RetailCharacterLastHitVehicle &lastHit = host.playerLastHitVehicle(); // PlayerTest +0xc8 (Character +196)
    if (lastHit.lastHitVehicleIdentity() == &ownerState)
        lastHit.clearLastHitVehicle();
    auto &playerTarget = world().targets.player(); // PlayerTest +0x108 (Character +260)
    if (playerTarget.refersTo(*this)) {
        playerTarget.setRaw(nullptr); // +4 vt+0xdc: Character::SetTarget 0x2f147d (the raw store)
        d.playerSetTarget(true);      // PlayerTest::_SetTarget(NULL, true) 0x301261
    }
    if (host.playerMoveTarget() == this) // PlayerTest +0x170
        d.playerClearMoveTarget();
    if (host.playerUnknown312() == this) // PlayerTest +0x138
        d.playerClearNearVehicle();
    stopSiren(); // through the GOT (Vehicle::stopSiren 0x308171 is weak)
    cleanupSounds();
    cleanupTargetDetection();
    repair();
    stop();            // vt+0x70 Vehicle::Stop 0x309ead
    d.removeAI(*this); // vt+0x80 Vehicle::clean 0x310dcd: AIManager::removeAI(this) first
    clean();
    cleanTargets(d);   // vt+0xa0
    target140 = nullptr; // +0x8c
    host.vehicleDeactivated(*this); // EventManager::raise(EvVehicleDeactivated(this)) 0x311054
    forgetRent();
    flags344 = 0x800000u;           // 0x311058: the whole +344 word
    RetailLevelObject::disable();   // LevelObject::disable 0x316e81
}

// OG-692, a deviation: 0x311058 and 0x310f24 overwrite the rent bit and leave the car among the MiniMap's tracked
// objects, so the original's next MiniMap::draw2d 0x32a0f9 reads the scene that disable gave back (GetPosition 0x31684d
// of a NULL +0x10). The port ends the rent the way ~Vehicle 0x311499 and startDriving do.
void RetailVehicle::forgetRent() {
    if (!(flags344 & 0x10000u) || !(flags() & 0x20u)) // rented, and tracked by the MiniMap
        return;
    showHighlight(-1);
    host.displayOnMinimap(*this, false, true);
}

// Vehicle::disable 0x310fa9 as the vt+0x78 slot (OG-336): over the host bound at creation.
void RetailVehicle::disable() {
    if (!disableHost)
        throw std::logic_error("Vehicle::disable 0x310fa9 (vt+0x78): this Vehicle was created without a bound "
                               "RetailVehicleDisableHost (its PlayerTest / CHudManager / CControlManager / "
                               "CameraManager / AIManager callees).");
    disableVehicle(*disableHost);
}

// Vehicle::enable 0x30bb65 (OG-329; the vt+0x74 override, OG-336).
void RetailVehicle::enable() {
    const bool wasEnabled = enabled(); // 0x30bb6a LevelObject::isEnabled 0x31683d
    RetailLevelObject::enable();       // 0x30bb72 LevelObject::enable 0x316f55
    flags344 &= 0xefffffffu;           // 0x30bb7a..0x30bb80: +344 &= ~(1 << 28)
    if (!wasEnabled) {
        init();                                                  // 0x30bb8c vt+0x7c Vehicle::init 0x30fedd
        host.setVisible(*this, RetailVehicleNode::shadow, true); // 0x30bb9a +672 vt+0x50 (no NULL test)
        setFlags(flags() | 4u);                                  // 0x30bb9c..0x30bba2: +4 |= 4
    }
    repair();           // 0x30bba6 Vehicle::repair 0x30b9a5
    beenStolen = false; // 0x30bbb2: strb 0, +504
}

// Vehicle::OnSpawn 0x30bbbd (OG-339).
void RetailVehicle::onSpawn() {
    if (hasSceneNodePool() && !sceneNode()) // 0x30bbc8..0x30bbd6: s_nodePoolID[+0x24] != 0xff, +0x10 == NULL
        grabSceneNode(0, nullptr);           // 0x30bc38 vt+0x00
    beenStolen = false;                      // 0x30bbe2: strb 0, +504
    flags344 |= 1u << 23;                    // 0x30bbe4..0x30bbec
    setFlags(flags() | 2u);                  // 0x30bbee..0x30bbf6: +4 |= 2
    RetailLevelObject::onSpawn();            // 0x30bbf8 LevelObject::OnSpawn 0x317819
    init();                                  // 0x30bc02 vt+0x7c Vehicle::init 0x30fedd
    if (!sceneNode())                        // 0x30bc04: +0x10 vt+0x50 with no NULL test
        throw std::logic_error("Vehicle::OnSpawn 0x30bc04: sceneNode (+0x10) is NULL (the original calls its vt+0x50 "
                               "setVisible without a test).");
    sceneNode()->root().setVisible(true);
    resetBodyPosition();                                     // 0x30bc10 Vehicle::ResetBodyPosition 0x30b68d
    host.setVisible(*this, RetailVehicleNode::shadow, true); // 0x30bc18 +672 vt+0x50 (no NULL test)
    setFlags(flags() | 4u);                                  // 0x30bc22..0x30bc2a: +4 |= 4
    host.resetLights(*this);                                 // 0x30bc2c Vehicle::_resetLights 0x30805d
    flags344 &= ~2u;                                         // 0x30bc30..0x30bc34
}

// Vehicle::OnDespawn 0x310e75 as the vt+0x1c slot: over the host bound at creation (OG-336's disableHost).
void RetailVehicle::onDespawn() {
    if (!disableHost)
        throw std::logic_error("Vehicle::OnDespawn 0x310e75 (vt+0x1c): this Vehicle was created without a bound "
                               "RetailVehicleDisableHost (its AIManager / PlayerTest callees).");
    despawnVehicle(*disableHost);
}

// Vehicle::OnDespawn 0x310e75 (OG-339).
void RetailVehicle::despawnVehicle(RetailVehicleDisableHost &d) {
    RetailLevelObject::onDespawn();   // 0x310e7a LevelObject::OnDespawn 0x31780d
    vehicleState.fadeTimer = -5000;   // 0x310e7e..0x310e84: +960 = 0xffffec78
    setFlags(flags() & ~0x800u);      // 0x310e86..0x310e90: +4 &= 0xfffff7ff
    stopSiren();                      // 0x310e9a through the GOT (Vehicle::stopSiren 0x308171 is weak)
    cleanupTargetDetection();         // 0x310e9e
    repair();                         // 0x310ea4
    stop();                           // 0x310eae vt+0x70 Vehicle::Stop 0x309ead
    d.removeAI(*this);                // 0x310eb8 vt+0x80 Vehicle::clean 0x310dcd: AIManager::removeAI(this) first
    clean();
    cleanTargets(d);                  // 0x310ec2 vt+0xa0
    target140 = nullptr;              // 0x310ec6 +0x8c
    // 0x310ec8 PlayerTest::GetPlayer 0x300dc9: +0xc8 is read with no NULL test.
    if (!host.player())
        throw std::logic_error("Vehicle::OnDespawn 0x310ece: PlayerTest::GetPlayer() is NULL (the original reads its "
                               "+0xc8).");
    RetailCharacterLastHitVehicle &lastHit = host.playerLastHitVehicle(); // p +0xc8 (Character +196)
    if (lastHit.lastHitVehicleIdentity() == &ownerState)
        lastHit.clearLastHitVehicle(); // 0x310f54
    auto &playerTarget = world().targets.player(); // p +0x108 (Character +260)
    if (playerTarget.refersTo(*this)) {
        playerTarget.setRaw(nullptr); // 0x310f72 p+4 vt+0xdc: Character::SetTarget 0x2f147d (the raw store)
        d.playerSetTarget(true);      // 0x310f7a PlayerTest::_SetTarget(NULL, true) 0x301261
    }
    if (host.playerVehicle() == this) // 0x310ee6 p vt+0x1c PlayerTest::getVehicle 0x301231
        d.playerClearVehicle();       // 0x310f88 p vt+0x10 setVehicle(NULL)
    if (host.playerMoveTarget() == this) // p +0x170
        d.playerClearMoveTarget();
    if (host.playerUnknown312() == this) // p +0x138
        d.playerClearNearVehicle();
    host.vehicleDeactivated(*this); // 0x310f18 EventManager::raise(EvVehicleDeactivated(this))
    forgetRent();
    flags344 = 0x800000u;           // 0x310f24: the whole +344 word
    if (hasSceneNodePool()) {       // 0x310f2a..0x310f32: s_nodePoolID[+0x24] != 0xff
        dropSceneNode();            // 0x310f3a vt+0x04 Vehicle::dropSceneNode 0x309f0d
    } else {
        if (!sceneNode()) // 0x310f48: +0x10 vt+0x50 with no NULL test
            throw std::logic_error("Vehicle::OnDespawn 0x310f48: sceneNode (+0x10) is NULL (the original calls its "
                                   "vt+0x50 setVisible without a test).");
        sceneNode()->root().setVisible(false);
    }
}

// Vehicle::init 0x30fedd (OG-329; vt+0x7c, reached only from Vehicle::enable).
void RetailVehicle::init() {
    if (!collisionBody) // 0x30fee2: +632 == NULL
        createBody();   // 0x30ff2a CreateBody 0x30fac9
    contact = {};       // 0x30fef0..0x30fefe: +506 / +507 / +508 / +509
    unknown511 = 0;     // 0x30ff02
    contactRecord.sensorContactCount = 0;      // 0x30ff08 +784
    contactRecord.turnSoundPlaying = false;    // 0x30ff0e +792
    vehicleState.skidSoundPlaying = false;     // 0x30ff12 +793
    deathTimer = 0;                            // 0x30ff18 +924
    speed = 0.0f;                              // 0x30ff20 +976
    unknown776 = 0.0f;                         // 0x30ff26 +776
}

// Vehicle::cleanTargets 0x30a491 (OG-308).
void RetailVehicle::cleanTargets(RetailVehicleDisableHost &d) {
    auto &tables = world().tables; // LevelObject::s_type
    for (auto *entry = world().gom.first(0); entry; entry = entry->next()) { // s_gom GetFirst(0), +0xc
        auto *object = dynamic_cast<RetailLevelObject *>(entry);
        if (!object)
            throw std::logic_error("Vehicle::cleanTargets 0x30a491: GameObjectManager list 0 holds an object that is "
                                   "not a LevelObject.");
        const std::int32_t category = tables.category[object->cachedMetatype()]; // s_type[+0x24 byte]
        if (category == 5) {
            auto *character = dynamic_cast<RetailCharacter *>(object);
            if (!character)
                throw std::logic_error("Vehicle::cleanTargets 0x30a491: a category-5 object is not a native "
                                       "Character (+0x104 / +0xc4 / vt+0xbc have no owner).");
            // OG-613: the one shared category-5 body, over the native Character's words.
            struct Native final : RetailVehicleCleanTargetsCharacter {
                RetailCharacter &c;
                RetailVehicleDisableHost &host;
                Native(RetailCharacter &character, RetailVehicleDisableHost &h) : c(character), host(h) {}
                bool targets(const RetailVehicle &v) override { return c.target().refersTo(v); } // +0x104
                void setTargetNull() override { c.setTarget(nullptr); }                          // vt+0xdc
                RetailCharacterLastHitVehicle &lastHitVehicle() override { return c; }          // +0xc4
                RetailVehicle *vehicle() override { return host.characterVehicle(c); }           // vt+0xbc
                void setVehicleNull() override { c.setVehicle(nullptr); }                        // vt+0xb8
            } native{*character, d};
            retailVehicleCleanCharacterTargets(*this, native);
        } else if (category == 3) {
            auto *vehicle = dynamic_cast<RetailVehicle *>(object);
            if (!vehicle)
                throw std::logic_error("Vehicle::cleanTargets 0x30a491: a category-3 object is not a native Vehicle "
                                       "(+0x8c has no owner).");
            retailVehicleCleanVehicleTarget(*this, *vehicle);
        }
    }
}

// OG-613: Vehicle::cleanTargets 0x30a491's category-5 body (0x30a4c8..0x30a4f2).
void retailVehicleCleanCharacterTargets(RetailVehicle &vehicle, RetailVehicleCleanTargetsCharacter &character) {
    if (character.targets(vehicle)) // 0x30a4c8..0x30a4d0: +0x104 == this
        character.setTargetNull();  // 0x30a512..0x30a51c: vt+0xdc SetTarget(NULL)
    auto &lastHit = character.lastHitVehicle();
    if (lastHit.lastHitVehicleIdentity() == &vehicle.ownerIdentity()) // 0x30a4d2..0x30a4d8: +0xc4 == this
        lastHit.clearLastHitVehicle();                                // 0x30a50c: str 0
    if (character.vehicle() == &vehicle) // 0x30a4da..0x30a4e6: vt+0xbc getVehicle == this
        character.setVehicleNull();      // 0x30a4e8..0x30a4f2: vt+0xb8 setVehicle(NULL)
}

// OG-613: Vehicle::cleanTargets 0x30a491's category-3 body (0x30a4fe..0x30a508).
void retailVehicleCleanVehicleTarget(const RetailVehicle &vehicle, RetailVehicle &other) {
    if (other.aiTarget() == &vehicle) // +0x8c == this
        other.setAiTarget(nullptr);
}

void RetailVehicle::startDriving() {
    setFlags(flags() & ~4u); // unknown4 &= ~4
    if (flags344 & 0x10000u) {
        showHighlight(-1);
        host.displayOnMinimap(*this, false, true);
    }
    if (flags344 & 0x800u) {
        host.vehicleDeactivated(*this);
        flags344 &= ~0x800u;
    }
    flags344 |= 0x10u;
    unknown511 = 0;
    skidAmount = 0.0f;
    host.trailManager().setSegmentWidth(static_cast<float>(tune.tireWidth)); // TrailMgr::SetSegmentWidth
    host.startCarSounds(*this);
}

void RetailVehicle::stopDriving() {
    cleanupSounds();
    if (driver == host.player())
        freeTireTrails();
    setDriver(nullptr, nullptr); // setDriver(0): +696, which the contact record holds as an identity too
    flags344 &= ~0x10u;
    setFlags(flags() | 4u); // unknown4 |= 4
}

void RetailVehicle::immobilize() {
    if (!host.blockingCommandsSkipped()) {
        if (!collisionBody || !leftCollisionBody || !rightCollisionBody) // OG-252: public now
            throw std::logic_error("Vehicle::immobilize 0x30a231 dereferences the three bodies (+632 / +636 / "
                                   "+640); one is NULL (original NULL dereference).");
        b2MassData none;
        none.mass = 0.0f;
        none.center.Set(0.0f, 0.0f);
        none.I = 0.0f;
        collisionBody->SetMassFromShapes();
        collisionBody->SetMass(&none);
        leftCollisionBody->SetMassFromShapes();
        rightCollisionBody->SetMassFromShapes();
        leftCollisionBody->SetMass(&none);
        rightCollisionBody->SetMass(&none);
        vehicleState.immobilized = true;
    }
    stop();
}

// Vehicle::mobilize 0x30a3e5 (OG-252). 0x30a402..0x30a434: body (+632) SetMassFromShapes, then
// SetMass({float(mass +168) / 3.0f, center = body +0x1c / +0x20 (GetLocalCenter), I = body +0x7c
// (GetInertia)}); 0x30a438..0x30a46e: front (+636) and rear (+640) SetMassFromShapes, the same record
// built from the front wheel, SetMass on both; 0x30a474 strb +1006 = 0 (the skipped flag); 0x30a476
// vt+0x70 Stop on both paths. The bodies have no NULL test (an absent body throws).
void RetailVehicle::mobilize() {
    if (!host.blockingCommandsSkipped()) {
        if (!collisionBody || !leftCollisionBody || !rightCollisionBody)
            throw std::logic_error("Vehicle::mobilize 0x30a3e5 dereferences the three bodies (+632 / +636 / +640); "
                                   "one is NULL (original NULL dereference).");
        collisionBody->SetMassFromShapes();
        b2MassData body;
        body.I = collisionBody->GetInertia();
        body.center = collisionBody->GetLocalCenter();
        body.mass = static_cast<float>(tune.mass) / 3.0f;
        collisionBody->SetMass(&body);
        leftCollisionBody->SetMassFromShapes();
        rightCollisionBody->SetMassFromShapes();
        b2MassData wheel;
        wheel.I = leftCollisionBody->GetInertia();
        wheel.center = leftCollisionBody->GetLocalCenter();
        wheel.mass = static_cast<float>(tune.mass) / 3.0f;
        leftCollisionBody->SetMass(&wheel);
        rightCollisionBody->SetMass(&wheel);
        vehicleState.immobilized = false;
    }
    stop();
}

// isLowVehicle 0x308ef1 / getSeatedAnimation 0x308f1d (OG-252).
bool RetailVehicle::isLowVehicle() const {
    if (!enterAnimText)
        throw std::logic_error("Vehicle::isLowVehicle 0x308ef1 strcmp reads enterAnim (+284), which Vehicle(int) "
                               "leaves unwritten before Vehicle::Load 0x310078 stores it.");
    return retailVehicleEnterAnimIsLow(*enterAnimText); // the one strcmp owner (retail_player.h, OG-269)
}

std::int32_t RetailVehicle::getSeatedAnimation() const { return isLowVehicle() ? 25 : 24; }

// NPC::UpdateCarPosIfUnderWheel 0x2fe785 (0x2fe81e..0x2fe824): Vehicle +656 + 4 * wheel = height.
void RetailVehicle::setWheelGroundHeight(std::size_t wheel, float height) {
    if (wheel >= wheelGroundHeights.size())
        throw std::out_of_range("Vehicle wheel ground height (+656 + 4 * wheel) beyond the four wheels.");
    wheelGroundHeights[wheel] = height;
}

// ---- OG-252: the door words and setDoorAnim.
RetailColladaAnimator &RetailVehicle::doorAnimator(bool left, const char *caller) const {
    auto *animator = static_cast<RetailActorSceneAnimator *>(left ? pooled.leftDoorAnimator : pooled.rightDoorAnimator);
    if (!animator)
        throw std::logic_error(std::string(caller) + ": the door animator (" + (left ? "+760" : "+764") +
                               ") is NULL (original NULL virtual call).");
    auto *collada = dynamic_cast<RetailColladaAnimator *>(animator);
    if (!collada)
        throw std::invalid_argument(std::string(caller) + ": the door animator is not a CSceneNodeAnimator "
                                                          "construction (constructAnimator 0x298069).");
    return *collada;
}

// ISceneNodeAnimator::getAnimationClipIndex 0x288239 / setAnimationClip 0x288219 dereference the
// timeline (+8) without a NULL test.
RetailTimeline &RetailVehicle::doorTimeline(bool left, const char *caller) const {
    auto *timeline = doorAnimator(left, caller).timeline().get();
    if (!timeline)
        throw std::logic_error(std::string(caller) + ": the door animator's timeline (+8) is NULL "
                                                     "(ISceneNodeAnimator 0x288239 / 0x288219 dereference it).");
    return *timeline;
}

void RetailVehicle::setDoorAnim(const char *name, bool left) {
    auto &timeline = doorTimeline(left, "Vehicle::setDoorAnim 0x30a52d");
    clipIndex964 = timeline.clipIndex(name); // 0x30a542 vt+0x38, 0x30a54a str +964
    timeline.setClip(clipIndex964);          // 0x30a552 vt+0x30
    // 0x30a55a vt+0x44 getTimelineCtrl (the same, non-NULL timeline): setScale(+312), +0xc / +8.
    timeline.setScale(tune.doorAnimationScale);
    timeline.setCallback(&RetailVehicle::doorTransitionCallback, this);
}

bool RetailVehicle::isDoorAnim(const char *name, bool left) const {
    auto &timeline = doorTimeline(left, "Vehicle::isDoorAnim 0x307e95");
    const auto clip = timeline.clipIndex(name);  // vt+0x38
    return clip == timeline.currentClipIndex(); // vt+0x44, then CTimelineController vt+0x38
}

void RetailVehicle::onDoorClosed() {
    if (isDoorClosed(false) && isDoorClosed(true)) {
        host.toggleInterior(*this, false);
        host.enableSkinning(*this, false);
        host.enableBackfaceCulling(*this, true);
    }
    if (doorSoundSuppressionWord) {
        --doorSoundSuppressionWord;
        return;
    }
    host.playSound(113, false, true); // 0x313940 playEx(113, 0, false, 1, 0, true, 1, 0), +0x8c bracket
}

void RetailVehicle::doorTransitionCallback(RetailTimeline &timeline, void *data) {
    auto &vehicle = *static_cast<RetailVehicle *>(data);
    if (!vehicle.pooled.leftDoorAnimator || !vehicle.pooled.rightDoorAnimator)
        return;
    // 0x313976 / 0x313984: both vt+0x44 reads (no NULL test needed: only compared).
    const auto *leftTimeline =
        vehicle.doorAnimator(true, "doorTransitionCallback 0x313955").timeline().get();
    vehicle.doorAnimator(false, "doorTransitionCallback 0x313955");
    const bool left = leftTimeline == &timeline;
    if (vehicle.isDoorAnim("car_close_door", left) || vehicle.isDoorAnim("car_exit_car", left)) {
        vehicle.doorClosed[left ? 0 : 1] = true;      // +1002 / +1003
        vehicle.doorTransition[left ? 0 : 1] = false; // +1004 / +1005
        vehicle.onDoorClosed();
    }
}

void RetailVehicle::openDoorWithClip(const char *clip, bool left) {
    doorClosed[left ? 0 : 1] = false;
    host.toggleInterior(*this, true);
    host.enableSkinning(*this, true);
    host.enableBackfaceCulling(*this, false);
    setDoorAnim(clip, left);
    host.playSound(122, false, true); // playEx(122, 0, false, 1, 0, true, 1, 0), +0x8c bracket
}

void RetailVehicle::openDoor(bool left) { openDoorWithClip("car_open_door", left); }
void RetailVehicle::openDoorFromInside(bool left) { openDoorWithClip("car_exit_car", left); }

void RetailVehicle::closeDoor(bool left) {
    doorTransition[left ? 0 : 1] = true; // 0x30a5a0 / 0x30a5b4
    setDoorAnim("car_close_door", left);
}

// ---- OG-273: the non-pooled Vehicle::Load 0x30ff41 scene block / tail and ~Vehicle's shadow.
void RetailVehicle::loadUnpooledScene(RetailActorScene &scene) {
    if (sceneNode() != &scene)
        throw std::logic_error("Vehicle::Load 0x30ff41's scene block runs on the vehicle's own scene (+16).");
    auto &root = scene.root();
    // 0x310164..0x310178: ((+16 - 0x64) +0x28) +8 -> +908 (the CarFactory morph, as grabSceneNode's word 0).
    pooled.repairVisualState = host.rootRecord(scene);
    damageMorph = static_cast<RetailDeformationMesh *>(pooled.repairVisualState);
    // 0x31017e..0x31019e: both constructAnimator(+768 / +772, DefaultFactory GOT+0x4940) first, stored at
    // +760 / +764; then 0x3101a0..0x3101d4 +16 vt+0x7c addAnimator and IReferenceCounted::drop of each.
    auto left = host.constructAnimator(tune.leftDoorAnimation);
    auto right = host.constructAnimator(tune.rightDoorAnimation);
    pooled.leftDoorAnimator = left.get();
    pooled.rightDoorAnimator = right.get();
    for (auto *animator : {&left, &right}) {
        // addAnimator(NULL) is a no-op and the following drop dereferences it.
        if (!*animator)
            throw std::runtime_error("Vehicle::Load 0x3101aa: a NULL door animator (original NULL drop).");
        root.addAnimator(*animator); // the root's animator list retains it
        animator->reset();            // drop: the construction reference
    }
    // 0x3101d6..0x310216: the door dummies (OG-606: loadDoorNodes, +316 / +320), the skin and the interior.
    loadDoorNodes(scene);
    pooled.skin = root.findUid("car_body-mesh-morpher-skin");       // +324
    pooled.interior = root.findUid("interior-node");                // +328
    // 0x310218..0x31023e: getVideoDriver() vt+0x54 getTexture.
    pooled.repairTexture = host.texture("./car_texture.tga");          // +408
    pooled.damageTexture = host.texture("./car_texture_damage.tga");   // +412
    pooled.repairMaterial = root.findUid("car_body-mesh-morpher-skin"); // +416
    // 0x310250..0x3102e0: the shadow node, its first child's rendering layer, colors and flags.
    auto *shadow = root.findUid("shadow-node"); // +672
    if (!shadow || shadow->children().empty())
        throw std::runtime_error("Vehicle::Load 0x31025a: shadow-node->getChildren() of a NULL or childless node "
                                 "(original NULL dereference).");
    pooled.shadow = shadow;
    shadow->children().front()->setRenderingLayer(1); // vt+0xec
    setRetailActorColor(*shadow, 0xff000000u, 3);
    setRetailActorColor(*shadow, 0xffffffffu, 0);
    setRetailActorColor(*shadow, 0xffffffffu, 1);
    setRetailActorColor(*shadow, 0xffffffffu, 2);
    setRetailActorMaterialFlag(*shadow, 0x400, false);
    setRetailActorMaterialFlag(*shadow, 0x200, false);
    setRetailActorMaterialFlag(*shadow, 4, true);
    // 0x3102e4..0x31038e: +676..+688 and +692.
    pooled.wheels = {root.findUid("wheel_front_left-node"), root.findUid("wheel_front_right-node"),
                     root.findUid("wheel_back_left-node"), root.findUid("wheel_back_right-node")};
    pooled.exterior = root.findUid("car_body-node");
}

void RetailVehicle::loadDoorNodes(RetailActorScene &scene) {
    if (sceneNode() != &scene)
        throw std::logic_error("Vehicle::Load 0x3101d8: the door lookups run on the vehicle's own scene (+16).");
    if (hasSceneNodePool())
        throw std::logic_error("Vehicle::Load 0x3101d6: the door lookups belong to the non-pooled block "
                               "(s_nodePoolID == 0xff); a pooled vehicle's +316 / +320 are grabSceneNode's pool words 3 / 4.");
    auto &root = scene.root();
    pooled.leftDoor = root.findUid(retailVehicleDoorNodeUid(true));   // 0x3101de, str +316 at 0x3101e8
    pooled.rightDoor = root.findUid(retailVehicleDoorNodeUid(false)); // 0x3101ee, str +320 at 0x3101f8
}

void RetailVehicle::finishUnpooledScene(RetailActorScene &scene) {
    if (sceneNode() != &scene)
        throw std::logic_error("Vehicle::Load 0x30ff41's scene tail runs on the vehicle's own scene (+16).");
    host.enableSkinning(*this, false);       // 0x31039a
    host.enableBackfaceCulling(*this, true); // 0x3103a2
    host.toggleInterior(*this, false);       // 0x3103aa
    // 0x3103ae..0x3103c6: device vt+0x24 getSceneManager, vt+0x94 getRootSceneNode, vt+0x6c addChild(+672).
    if (!pooled.shadow) // ISceneNode::addChild(NULL) changes nothing
        return;
    world().graph.registerShadow(scene, *pooled.shadow);
}

void RetailVehicle::removeUnpooledShadow() {
    // 0x311612..0x311628: getRootSceneNode() vt+0x70 removeChild(+672) (a non-child changes nothing).
    world().graph.removeChild(pooled.shadow);
    pooled.shadow = nullptr; // 0x31162c
}

bool RetailVehicle::isDoorClear(bool left, b2Body *ignore) const {
    // 0x30a74a: PhysicAttributes::s_world (GOT+0x3aa0 -> 0x4b8ad8); 0x30a75a: memset(shapes, 0, 0x50).
    std::array<b2Shape *, 20> shapes{};
    auto *door = left ? pooled.leftDoor : pooled.rightDoor; // 0x30a768 +316 / 0x30a896 +320
    if (!door)
        throw std::logic_error(std::string("Vehicle::isDoorClear 0x30a731: the door dummy +") +
                               (left ? "316" : "320") + " is NULL (vt+0xb8 getAbsolutePosition dereferences it).");
    // ISceneNode::getAbsolutePosition 0x273b3c: AbsoluteTransformation +0x54 / +0x58.
    const auto &absolute = door->absolute();
    const float x = absolute[12] / 100.0f; // 0x30a77a __aeabi_fdiv(x, 100.0f)
    const float lowerX = x - 0.5f;         // 0x30a782
    const float y = absolute[13] / 100.0f; // 0x30a78e
    const float lowerY = y - 0.5f;         // 0x30a796
    const float upperX = x + 0.5f;         // 0x30a7a2
    const float upperY = y + 0.5f;         // 0x30a7ae
    b2AABB box;                            // sp+0x7c
    box.lowerBound.Set(lowerX, lowerY);
    box.upperBound.Set(upperX, upperY);
    b2Segment rising, falling; // sp+0x6c and sp+0x5c
    rising.p1.Set(lowerX, lowerY);
    rising.p2.Set(upperX, upperY);
    falling.p1.Set(upperX, lowerY);
    falling.p2.Set(lowerX, upperY);
    float lambda = 1.0f; // sp+0xac (0x30a7b8)
    b2Vec2 normal(0.0f, 0.0f);
    physicsWorld.Query(box, shapes.data(), 20); // 0x30a7dc (the count is not read)
    for (b2Shape *shape : shapes) {
        if (!shape) // 0x30a7fc
            break;
        const b2FilterData &filter = shape->GetFilterData();
        if (filter.categoryBits == 0) { // 0x30a800..0x30a804
            // 0x30a7e2..0x30a7ee: ldrsh +0x26 vs ([+24] word 0) + 1; 0x30a864: ldrh +0x24.
            if (!physics())
                throw std::logic_error("Vehicle::isDoorClear 0x30a7e6: PhysicAttributes (+24) is NULL (the original "
                                       "dereferences it).");
            if (filter.groupIndex != physicAttributesObject()->index() + 1 || filter.maskBits == 0)
                continue;
        }
        if (shape->IsSensor()) // 0x30a806..0x30a80c
            continue;
        b2Body *owner = shape->GetBody();
        if ((ignore && owner == ignore) || owner == collisionBody) // 0x30a80e..0x30a822, 0x30a884..0x30a88e
            continue;
        // 0x30a824..0x30a85e: vt+4 TestSegment(body +4 xf, &lambda, &normal, segment, 1.0f).
        if (shape->TestSegment(owner->GetXForm(), &lambda, &normal, rising, 1.0f))
            return false;
        if (shape->TestSegment(owner->GetXForm(), &lambda, &normal, falling, 1.0f))
            return false;
    }
    return true;
}

void RetailVehicle::postExplosion() {
    RetailVehicleExplosionStage::postExplosion(vehicleState, *this); // OG-356: the shared body
}

// Vehicle::hideWheels 0x3090b0.
void RetailVehicle::hideWheels() {
    host.setWheelsVisible(*this, false);
}

void RetailVehicle::applyDamage(std::int32_t amount) {
    if (!(flags() & 4u) && host.player() != driver)
        return;
    health -= amount;
}

void RetailVehicle::update(std::int32_t elapsed) {
    auto &st = vehicleState;
    using Node = RetailVehicleNode;
    bool finished = st.explosionFinished;
    if (finished && !name()) {
        st.fadeTimer += elapsed;
        std::int32_t alpha = static_cast<std::int32_t>(255.0f + -255.0f * (static_cast<float>(st.fadeTimer) / 3000.0f));
        alpha = clampInt(alpha, 0, 255);
        if (alpha < 255) {
            if (host.hasNode(*this, Node::shadow)) {
                host.setMaterialType(*this, Node::shadow, 25);
                host.setAlpha(*this, Node::shadow, static_cast<std::uint8_t>(alpha), 0);
            }
            host.setMaterialType(*this, Node::scene, 25);
            host.setAlpha(*this, Node::scene, static_cast<std::uint8_t>(alpha), 0);
        }
        if (!alpha) {
            setFlags(flags() | 0x800u); // unknown4 |= 0x800
            return;
        }
        finished = st.explosionFinished;
    }
    if (!finished) {
        auto &physic = attributes();
        const auto materialDeathWater = materialTypes->deathWater(); // MATERIAL_TYPE_DEATH_WATER
        if (physic.materialType(0) != materialDeathWater && physic.materialType(1) != materialDeathWater &&
            physic.materialType(2) != materialDeathWater && physic.materialType(3) != materialDeathWater &&
            physic.materialType(4) != materialDeathWater) {
            if (host.hasNode(*this, Node::repairLight) && isDead()) {
                deathTimer += elapsed;
                if (deathTimer > 4999) {
                    deathTimer = 0;
                    auto &lock = world().targets.lock();
                    if (lock.targets(*this))
                        lock.setTarget(nullptr);
                    explode();
                }
                host.setVisible(*this, Node::repairLight, true);
                host.setMaterialFlag(*this, Node::repairLight, 2, true);
                timelineMiddle(Node::repairLight);
                if (!st.skidSoundPlaying && !st.explosionFlag) {
                    if (host.playSound(119, true, false) >= 0)
                        st.skidSoundPlaying = true;
                }
                host.setVisible(*this, Node::repairGlass, true);
                timelineMiddle(Node::repairGlass);
            } else {
                const float ratio = static_cast<float>(health) / static_cast<float>(maxHealth);
                if (host.hasNode(*this, Node::repairGlass) && static_cast<double>(ratio) < 0.3 && ratio > 0.0f) {
                    host.setMaterialFlag(*this, Node::repairGlass, 2, false);
                    host.setVisible(*this, Node::repairGlass, true);
                    timelineMiddle(Node::repairGlass);
                } else {
                    timelineStart(Node::repairGlass);
                    timelineStart(Node::repairLight);
                    if (st.skidSoundPlaying) {
                        host.stopSound(119);
                        st.skidSoundPlaying = false;
                    }
                }
            }
            if (host.hasNode(*this, Node::repairMaterial) && !st.damageTexture &&
                static_cast<double>(static_cast<float>(health) / static_cast<float>(maxHealth)) < 0.3) {
                host.setBodyTexture(*this, true);
                st.damageTexture = true;
            }
        } else if (contact[0] && contact[1] && contact[2] && contact[3]) {
            health = 0;
            st.explosionFinished = true;
            if (host.playerVehicle() == this)
                host.killPlayer();
            stopDriving();
            stop();
            host.vehicleDestroyed(*this);
            stopSiren();
            cleanupTargetDetection();
            st.explosionFlag = 1;
            host.recordDestroyedVehicle(*this);
        }
    } else {
        if (flags344 & 0x2000000u) {
            tagForKill(false);
            host.taggedKilled();
        }
        timelineStart(Node::repairGlass);
        timelineStart(Node::repairLight);
        if (st.skidSoundPlaying) {
            host.stopSound(119);
            st.skidSoundPlaying = false;
        }
        return;
    }
    checkDestination();
    (void)getPosition(); // The original GetPosition result is unused.
    unknown132 = getVelDirec();
    const std::uint32_t time = host.realTime();
    const Point &velocity = motion.velocity;
    if (flags344 & 0x20000u) {
        if (st.impactSpeed < lengthOriginal(velocity) / 1000.0f * 3600.0f)
            flags344 &= ~0x20000u;
    }
    if (!(flags344 & 0x800u) && skidAmount <= 0) {
        if ((unknown132 != 1 && unknown132 != 2) && st.previousDirection == 1 &&
            (contact[3] || contact[2] || contact[1] || contact[0]) && !(flags344 & 0x20000u)) {
            stop();
            flags344 |= 96u;
            st.stopTime = static_cast<std::int32_t>(time);
        }
        if ((flags344 & 32u) && time - static_cast<std::uint32_t>(st.stopTime) > 199u)
            flags344 &= ~96u;
    }
    processAIFlags();
    st.waitElapsed += elapsed;
    const auto controls = st.scriptedControls;
    if (controls[0] > 0)
        accelerate(controls[0]);
    else if (controls[0] < 0)
        brake(-controls[0]);
    if (controls[1] > 0)
        turn(true, controls[1]);
    else if (controls[1] < 0)
        turn(false, -controls[1]);
    if (controls[2] > 0)
        turn(true, controls[2]);
    else if (controls[2] < 0)
        turn(false, -controls[2]);
    const float elapsedFloat = static_cast<float>(elapsed);
    coasting = false;
    driveForce = 0;
    if (flags344 & 1u) {
        if (unknown132 == 3) {
            driveForce = tune.reverseForce * st.accelerationAmount;
        } else {
            const GearProfile &profile = gearProfileAt(tune.gearProfile);
            const float base = tune.forwardForce;
            const float low = base * gearFloat(profile.accelerationFactors, st.gear - 1);
            const float high = gearFloat(profile.accelerationFactors, st.gear) * tune.forwardForce;
            float fraction;
            if (st.gear == 1)
                fraction = (speed / 1000.0f * 3600.0f) / static_cast<float>(gearWord(profile.shiftSpeeds, st.gear - 1));
            else
                fraction = ((speed / 1000.0f * 3600.0f) -
                            static_cast<float>(gearWord(profile.shiftSpeeds, st.gear - 2))) /
                           static_cast<float>(gearWord(profile.shiftSpeeds, st.gear - 1) -
                                              gearWord(profile.shiftSpeeds, st.gear - 2));
            fraction = clampOriginal(fraction, 0.0f, 1.0f);
            driveForce = ((high - low) * fraction + low) * st.accelerationAmount;
        }
        st.brakeTimer += elapsedFloat / -100.0f;
        if (st.brakeTimer < 0)
            st.brakeTimer = 0;
        collisionBody->WakeUp();
    } else if (flags344 & 2u) {
        if (st.brakeTimer < 80)
            st.brakeTimer = 80;
        if (unknown132 == 1) {
            driveForce = -tune.reverseForce * st.brakeAmount;
        } else if (!(flags344 & 0x800u)) {
            if (!(flags344 & 0x40u)) {
                driveForce = -tune.brakeForce * st.brakeAmount;
                collisionBody->WakeUp();
            }
        } else {
            if (!(unknown511 & 1))
                stop();
            flags344 |= 2u;
        }
    } else if (flags344 & 8u) {
        driveForce = -tune.brakeForce * st.brakeAmount;
    } else {
        coasting = true;
    }
    const float magnitude = lengthOriginal(velocity);
    if (!(flags344 & 4u)) {
        const float scale = magnitude * 100.0f / 200.0f;
        const Point &b = motion.basisY;
        const Point force{-b[0] * scale * elapsedFloat, -b[1] * scale * elapsedFloat, -b[2] * scale * elapsedFloat};
        st.heading = retailSceneNormalizeVector(addOriginal(st.heading, force));
    }
    speed = magnitude;
    const float kph = magnitude / 1000.0f * 3600.0f;
    if (host.playerVehicle() == this)
        host.recordVehicleSpeed(static_cast<std::int32_t>(kph));
    if (!(unknown511 & 1) && leftCollisionBody && rightCollisionBody) {
        if (speed < 0.1f && coasting) {
            for (b2Body *b : {rightCollisionBody, leftCollisionBody, collisionBody}) {
                b->SetLinearVelocity(b2Vec2(0.0f, 0.0f));
                b->SetAngularVelocity(0.0f);
            }
        }
    }
    if (leftCollisionBody && rightCollisionBody) {
        const Point &previous = motion.previousVelocity;
        const float square = velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2];
        st.energy += square;
        st.energyDelta += square - (previous[0] * previous[0] + previous[1] * previous[1] + previous[2] * previous[2]);
        const b2Vec2 rv = rightCollisionBody->GetLinearVelocity();
        for (std::size_t i : {2u, 3u}) {
            Point angles = scaleOriginal(retailVehicleToEulerDegree(pooled.wheels[i]->rotation()), 0.01745329238474369f);
            const float spin = ((unknown132 == 3 ? 1.0f : -1.0f) * std::sqrt(rv.x * rv.x + rv.y * rv.y) / 25.0f) *
                               elapsedFloat / 16.66666603088379f;
            angles = {angles[0] + spin, angles[1] + 0.0f, angles[2] + 0.0f};
            pooled.wheels[i]->setRotation(retailSceneEulerQuaternion(angles[0], angles[1], angles[2]));
        }
        const b2Vec2 lv = leftCollisionBody->GetLinearVelocity();
        st.wheelSpin += ((unknown132 != 3 ? -1.0f : 1.0f) * std::sqrt(lv.x * lv.x + lv.y * lv.y) / 25.0f) *
                        elapsedFloat / 16.66666603088379f;
        const auto steering = retailSceneAngleAxisQuaternion(
            -static_cast<b2RevoluteJoint *>(wheelJoint)->GetJointAngle(), {0.0f, 0.0f, 1.0f});
        const auto wheel = retailSceneAngleAxisQuaternion(st.wheelSpin, {1.0f, 0.0f, 0.0f});
        pooled.wheels[0]->setRotation(retailVehicleMultiply(steering, wheel));
        pooled.wheels[1]->setRotation(retailVehicleMultiply(steering, wheel));
    }
    st.previousDirection = unknown132;
    const auto displayed = static_cast<std::uint32_t>(kph);
    shiftGears(displayed);
    playDriveSfx(displayed);
    if (kph > 10) {
        if (host.isDoorOpened(*this, true) && !host.doorInTransition(*this, true))
            host.closeDoor(*this, true);
        if (host.isDoorOpened(*this, false) && !host.doorInTransition(*this, false))
            host.closeDoor(*this, false);
    }
    if (host.carSoundMode(*this))
        host.updateCarSounds(*this, st.enginePitchSpeed, st.gear);
}

void RetailVehicle::collision(const RetailVehiclePoint &impact, std::int32_t type) {
    auto &st = vehicleState;
    flags344 |= 0x20000u;
    unknown511 = 0;
    if (type == -1) {
        if (flags344 & 0x80000u) {
            flags344 &= ~0x80000u;
        } else {
            st.impactFront = getFront();
            flags344 |= 0x80000u;
        }
    }
    const float impactSpeed = lengthOriginal(impact) / 1000.0f * 3600.0f;
    st.impactSpeed = impactSpeed;
    if (!(impactSpeed > 10.0f))
        return;
    const float amount = tune.damageFactor * (impactSpeed / 100.0f);
    const Point front = getFront();
    const float inverse = 1.0f / impactSpeed;
    const float frontDot = impact[0] * inverse * front[0] + impact[1] * inverse * front[1] + impact[2] * inverse * front[2];
    std::int32_t damage;
    if (type == 5 || type == 8) {
        damage = static_cast<std::int32_t>(amount * 0.0f);
    } else {
        if (damageMorph) {
            // Path 0x3134c0: front (entry +12, native target 0) or rear
            // (entry +20, native target 1).
            const std::size_t target = frontDot >= 0.0f ? 0 : 1;
            const float value = damageWeight(target);
            float changed = amount + value;
            if (changed > 1.0f)
                changed = 1.0f;
            if (changed != value)
                damageMorph->storeCarDamageWeight(target, changed);
        }
        damage = static_cast<std::int32_t>(amount * 90.0f);
    }
    health -= damage;
    if (host.playerVehicle() == this || (flags344 & 0x1000u) || unknown240 == 6)
        host.recordDamage(damage);
    else
        unknown511 |= 1;
    if (type != 5 && type != 8 && contact[0] && contact[1] && contact[2] && contact[3]) {
        const Point right = getRight(); // LevelObject::GetRight0x317855
        const Point unit{impact[0] * inverse, impact[1] * inverse, impact[2] * inverse};
        const float rightDot = dotOriginal(unit, right);
        auto &w = wheelVerticalVelocity;
        w[0] += clampOriginal((rightDot - frontDot) * impactSpeed * 30.0f, 0.0f, 700.0f);
        w[1] = w[1] + clampOriginal((-frontDot - rightDot) * impactSpeed * 30.0f, 0.0f, 700.0f);
        w[2] += clampOriginal((frontDot + rightDot) * impactSpeed * 30.0f, 0.0f, 700.0f);
        w[3] += clampOriginal((frontDot - rightDot) * impactSpeed * 30.0f, 0.0f, 700.0f);
        contact = {false, false, false, false};
    }
    if (!(getSpeedKmh() > 10.0f))
        return;
    // Sound path 0x31385c.
    std::int32_t sound;
    if (type == 5 || type == 8) {
        unknown511 |= 2;
        sound = smallImpactSounds[host.lrand48() % 3];
    } else if (impactSpeed > 60.0f) {
        sound = hardImpactSounds[host.lrand48() % 3];
    } else if (impactSpeed > 30.0f) {
        sound = mediumImpactSounds[host.lrand48() % 3];
    } else {
        sound = smallImpactSounds[host.lrand48() % 3];
    }
    if (host.playerVehicle() == this || type == 8)
        host.playSound(sound, false, true);
}

// OG-356: Vehicle::explode 0x3130a1 is retailExplodeStageVehicle (retail_vehicle_explosion.cpp), the one
// driver it shares with the CityRender path's mission car: the +900 gate (0x3130b2), then call() below for
// each callee in the original order. A RetailVehicle owns every callee, so the driver never stops here.
void RetailVehicle::explode() {
    const char *vehicleName = name();
    retailExplodeStageVehicle(vehicleName ? vehicleName : "", *this);
}

bool RetailVehicle::owns(RetailStageExplodeCallee callee) {
    if (callee != RetailStageExplodeCallee::applyExplosionDamage)
        return true;
    return host.explosionDamageOwned(*this, 700.0f);
}

void RetailVehicle::call(RetailStageExplodeCallee callee) {
    auto &st = vehicleState;
    using Node = RetailVehicleNode;
    switch (callee) {
    case RetailStageExplodeCallee::stage: // 0x3130c6 strb +900 = 1 (the gate, 0x3130b2, is exploding())
        st.exploding = true;
        return;
    case RetailStageExplodeCallee::highlight344: // 0x3130ce lsls #0xf; bpl -> 0x31332a
        if (flags344 & 0x10000u) {
            showHighlight(-1);
            host.displayOnMinimap(*this, false, true);
        }
        return;
    case RetailStageExplodeCallee::effects: // 0x3130d4..0x313240
        host.setMaterialFlag(*this, Node::scene, 2, false);
        host.setColor(*this, Node::scene, burned, 0);
        host.setColor(*this, Node::interior, burned, 0);
        if (explosionTimeline) {
            host.enableSkinning(*this, true);
            host.toggleInterior(*this, true);
            host.enableBackfaceCulling(*this, false);
            host.startExplosionAnimation(*this);
        }
        if (damageMorph) {
            for (std::size_t target : {0u, 1u}) {
                const float previous = damageWeight(target);
                float weight = previous + 1.0f;
                if (weight > 1.0f)
                    weight = 1.0f;
                if (weight != previous)
                    damageMorph->storeCarDamageWeight(target, weight);
            }
        }
        if (host.hasNode(*this, Node::repairMaterial) && !st.damageTexture &&
            static_cast<float>(health) / static_cast<float>(maxHealth) < 0.5f) {
            host.setBodyTexture(*this, true);
            st.damageTexture = true;
        }
        health = 0;
        if (host.playerVehicle() == this)
            host.killPlayer();
        host.playSound(110, false, true);
        host.drawExplosion(getPosition(), {50.0f, 50.0f, 50.0f});
        return;
    case RetailStageExplodeCallee::applyExplosionDamage: // 0x31325a
        host.applyExplosionDamage(*this, getPosition(), 700.0f, 800);
        return;
    case RetailStageExplodeCallee::stopDriving: // 0x313260, 0x31326c vt+0x70
        stopDriving();
        stop();
        return;
    case RetailStageExplodeCallee::raiseVehicleDestroyed: // 0x31328e
        host.vehicleDestroyed(*this);
        return;
    case RetailStageExplodeCallee::stopSiren: // 0x3132a4
        stopSiren();
        return;
    case RetailStageExplodeCallee::cleanupTargetDetection: // 0x3132a8
        cleanupTargetDetection();
        return;
    case RetailStageExplodeCallee::exploded: // 0x3132b2 strb +421
        st.explosionFlag = 1;
        return;
    case RetailStageExplodeCallee::hideHighlight: // 0x3132b6
        showHighlight(-1);
        return;
    case RetailStageExplodeCallee::recordDestroyedVehicle: // 0x3132c2
        host.recordDestroyedVehicle(*this);
        return;
    }
}

void RetailVehicle::repair() {
    auto &st = vehicleState;
    using Node = RetailVehicleNode;
    st.fadeTimer = -5000;
    if (host.hasNode(*this, Node::shadow))
        host.setAlpha(*this, Node::shadow, 255, 0);
    if (sceneNode()) {
        host.setAlpha(*this, Node::scene, 255, 0);
        host.setMaterialType(*this, Node::scene, 0);
    }
    if (explosionTimeline) {
        host.enableSkinning(*this, false);
        host.toggleInterior(*this, false);
        host.enableBackfaceCulling(*this, true);
        host.removeExplosionAnimation(*this);
    }
    st.exploding = false;
    st.explosionFinished = false;
    st.explosionFlag = 0;
    // repairVisualState is dereferenced unconditionally here (0x30ba30).
    if (!damageMorph)
        throw std::logic_error("Vehicle repair requires its CCarMorphingMesh repairVisualState.");
    for (std::size_t target : {0u, 1u})
        if (damageWeight(target) != 0.0f)
            damageMorph->storeCarDamageWeight(target, 0.0f);
    health = maxHealth;
    host.setBodyTexture(*this, false);
    host.setMaterialFiltering(*this, Node::repairMaterial, false, true);
    st.damageTexture = false;
    host.setMaterialFlag(*this, Node::scene, 2, true);
    host.setColor(*this, Node::scene, white, 0);
    host.setColor(*this, Node::interior, white, 0);
    host.setMaterialFlag(*this, Node::repairGlass, 2, false);
    host.setMaterialType(*this, Node::repairGlass, 25);
    host.setMaterialType(*this, Node::repairLight, 13);
    host.resetLights(*this);
    host.setWheelsVisible(*this, true);
    host.setDoorSoundSuppression(*this, 2);
    host.closeDoor(*this, true);
    host.closeDoor(*this, false);
    host.resetTransform(*this, Node::scene);
    host.resetTransform(*this, Node::skin);
    resetBodyPosition();
}

void RetailVehicle::notifyHitNPCofDespawn() {
    for (RetailCharacterLastHitVehicle *npc : host.characterLastHitVehicles()) // GetFirst(0), s_type 5
        if (npc->lastHitVehicleIdentity() == &ownerState)                       // 0x30a344 ldr +0xc4; cmp
            npc->clearLastHitVehicle();                                         // 0x30a34c str 0, +0xc4
    RetailCharacterLastHitVehicle &player = host.playerLastHitVehicle();       // 0x30a354 GetPlayer
    if (player.lastHitVehicleIdentity() == &ownerState)                         // 0x30a35a ldr +0xc8
        player.clearLastHitVehicle();                                           // 0x30a366 str 0
}

// ============================================================================
// OG-142: Vehicle::step, CheckDestination, _processAIFlags and the AI
// commands. Literal ports of the matched original functions; the remaining
// unported callees are host calls at their original call points.

namespace {
// vector3d<float>::rotateXYBy0x254f81: double degrees times the double
// DEGTORAD64 (0x3f91df46a2529d39), float cos/sin results, float products.
void rotateXYBy(Point &v, double degrees, const Point &center) {
    degrees *= 0.017453292519943295;
    const float cs = static_cast<float>(std::cos(degrees));
    const float sn = static_cast<float>(std::sin(degrees));
    const float x = v[0] - center[0];
    const float y = v[1] - center[1];
    const float rx = x * cs - sn * y;
    const float ry = sn * x + cs * y;
    v = {rx + center[0], ry + center[1], v[2]};
}
// quaternion::operator=(CMatrix4<float>)0x1c8db1, then quaternion::normalize.
RetailSceneQuaternion quaternionFromMatrix(const RetailSceneMatrix &m) {
    RetailSceneQuaternion q;
    const float diagonal = (m[0] + m[5]) + m[10];
    if (diagonal > 0.0f) {
        float scale = std::sqrt(diagonal + 1.0f);
        q[3] = scale * 0.5f;
        scale = 0.5f / scale;
        q[0] = (m[9] - m[6]) * scale;
        q[1] = (m[2] - m[8]) * scale;
        q[2] = (m[4] - m[1]) * scale;
    } else if (m[0] > m[5] && m[0] > m[10]) {
        float scale = std::sqrt(((m[0] + 1.0f) - m[5]) - m[10]);
        q[0] = scale * 0.5f;
        scale = 0.5f / scale;
        q[1] = (m[1] + m[4]) * scale;
        q[2] = (m[8] + m[2]) * scale;
        q[3] = (m[9] - m[6]) * scale;
    } else if (m[5] > m[10]) {
        float scale = std::sqrt(((m[5] + 1.0f) - m[0]) - m[10]);
        q[1] = scale * 0.5f;
        scale = 0.5f / scale;
        q[0] = (m[1] + m[4]) * scale;
        q[2] = (m[6] + m[9]) * scale;
        q[3] = (m[2] - m[8]) * scale;
    } else {
        float scale = std::sqrt(((m[10] + 1.0f) - m[0]) - m[5]);
        q[2] = scale * 0.5f;
        scale = 0.5f / scale;
        q[0] = (m[2] + m[8]) * scale;
        q[1] = (m[6] + m[9]) * scale;
        q[3] = (m[4] - m[1]) * scale;
    }
    return retailSceneNormalizeQuaternion(q);
}
Point negateOriginal(const Point &a) { return {-a[0], -a[1], -a[2]}; }
// The cross product step writes out (normal of its forward/side pair).
Point stepNormal(const Point &f, const Point &s) {
    return {-f[1] * s[2] + f[2] * s[1], -f[2] * s[0] + s[2] * f[0], s[1] * -f[0] + f[1] * s[0]};
}
} // namespace

RetailVehicleAiState RetailVehicle::aiState() const {
    RetailVehicleAiState s;
    s.destination = destination;
    s.adjustedDestination = adjustedDestination;
    s.destinationReachable = destinationReachable;
    s.driveToLocationFlag = driveToLocationFlag;
    s.waitElapsed = vehicleState.waitElapsed;
    s.waitDuration = waitDuration;
    s.sirenChannel = sirenChannel;
    s.currentWaypoint = currentWaypoint;
    s.pathToFollow = path;
    s.aiTarget = target140;
    s.unknown780 = value780;
    s.sensorContactCount = contactRecord.sensorContactCount;
    return s;
}

void RetailVehicle::setYaw(float radians) {
    motion.basisY = {0.0f, -1.0f, 0.0f};
    motion.basisX = {-1.0f, 0.0f, 0.0f};
    const double degrees = static_cast<double>(radians * -57.2957763671875f);
    rotateXYBy(motion.basisY, degrees, {0.0f, 0.0f, 0.0f});
    rotateXYBy(motion.basisX, degrees, {0.0f, 0.0f, 0.0f});
}

void RetailVehicle::updateCarTireTrails(std::uint8_t alpha) {
    const bool braking = skidAmount > 0.0f || ((flags344 & 2u) && unknown132 == 1);
    const bool active2 = contact[3] && braking;
    const bool active3 = contact[2] && braking;
    // The rear trails use the crossed wheel positions (2 <- wheel 3, 3 <- wheel 2).
    // Per active wheel: AllocTrail when absent (skip the wheel when that is
    // NULL), the inlined SetColor (bytes +0x40..+0x42 = 0, +0x43 = alpha), then
    // Trail::Update0x348ba5(position, (0, 0, 1), false).
    const auto draw = [&](std::size_t wheel, const RetailVehiclePoint &position) {
        auto *&trail = wheelTrails[wheel];
        if (!trail)
            trail = host.trailManager().allocTrail();
        if (!trail)
            return;
        trail->setColor(0, 0, 0, alpha);
        trail->update(position, {0.0f, 0.0f, 1.0f}, false);
    };
    if (active2)
        draw(2, wheelPosition[3]);
    if (active3)
        draw(3, wheelPosition[2]);
}

void RetailVehicle::step() {
    if (!enabled())
        return;
    if (!(flags344 & 0x800u))
        updateCarTireTrails(192);
    const float previousZ = motion.velocity[2];
    flags344 &= ~15u;
    turnLeft = false;
    turnAmount = 0.0f;
    motion.previousVelocity = {motion.velocity[0], motion.velocity[1], previousZ};
    const b2Vec2 velocity = collisionBody->GetLinearVelocity();
    motion.velocity[0] = velocity.x;
    motion.velocity[1] = velocity.y;
    rotationZ = collisionBody->GetAngle() * -57.2957763671875f;
    setYaw(rotationZ * 0.01745329238474369f);
    const Point delta = subOriginal(motion.velocity, motion.previousVelocity);
    const float m = static_cast<float>(tune.mass);
    const float weight = m * 1600.0f * 9.800000190734863f;
    const float damping = dotOriginal(delta, motion.basisY) * m * 5000.0f;
    const float front = (weight - damping) * 0.5f;
    const float rear = (weight + damping) * 0.5f;
    const float lateral = dotOriginal(delta, motion.basisX) * m * 5000.0f / (m * 9.800000190734863f * 2560000.0f);
    const float left = lateral + 0.0003124999930150807f;
    const float stiffness = tune.lowerTravel + tune.upperTravel;
    const float right = 0.0003124999930150807f - lateral;
    const float n1 = right * front / -9.800000190734863f + spring[1].mass;
    const float d1 = stiffness * n1 / m / 3.0f;
    const float n2 = rear * right / -9.800000190734863f + spring[2].mass;
    const float d2 = stiffness * n2 / m / 3.0f;
    const float n3 = rear * left / -9.800000190734863f + spring[3].mass;
    const float d3 = stiffness * n3 / m / 3.0f;
    const float n0 = left * front / -9.800000190734863f + spring[0].mass;
    spring[0].offset += n0 * stiffness / m / 3.0f;
    spring[1].offset += d1;
    spring[2].offset += d2;
    spring[3].offset += d3;
    for (auto &k : spring)
        k.offset = clampOriginal(k.offset, -tune.lowerTravel, tune.upperTravel);
    const auto &wp = wheelPosition;
    // Column 2 of the scene's cached absolute matrix (getAbsoluteTransformation).
    const auto up = [this] {
        const auto &a = absolute();
        return Point{a[8], a[9], a[10]};
    };
    // ((up * s + wheel) + wheel) + up * s, then * 0.5, as the vector operators chain.
    const auto pair = [&](std::size_t a, const Point &first, const Point &second, std::size_t b) {
        return scaleOriginal(
            addOriginal(addOriginal(addOriginal(scaleOriginal(up(), spring[a].offset), first), second),
                        scaleOriginal(up(), spring[b].offset)),
            0.5f);
    };
    Point forward = subOriginal(pair(0, wp[0], wp[1], 1), pair(2, wp[3], wp[2], 3));
    forward = retailSceneNormalizeVector(forward);
    Point side = subOriginal(pair(1, wp[1], wp[3], 2), pair(0, wp[0], wp[2], 3));
    side = retailSceneNormalizeVector(side);
    Point flatForward = subOriginal(scaleOriginal(addOriginal(wp[1], wp[0]), 0.5f),
                                    scaleOriginal(addOriginal(wp[3], wp[2]), 0.5f));
    Point flatSide = subOriginal(scaleOriginal(addOriginal(wp[1], wp[3]), 0.5f),
                                 scaleOriginal(addOriginal(wp[0], wp[2]), 0.5f));
    flatForward = retailSceneNormalizeVector(flatForward);
    flatSide = retailSceneNormalizeVector(flatSide);
    Point normal = retailSceneNormalizeVector(stepNormal(flatForward, flatSide));
    euler[0] = -std::acos(clampOriginal(dotOriginal(forward, flatForward), -1.0f, 1.0f));
    euler[1] = std::acos(clampOriginal(dotOriginal(side, flatSide), -1.0f, 1.0f));
    if (dotOriginal(normal, forward) < 0.0f)
        euler[0] = -euler[0];
    if (dotOriginal(normal, side) < 0.0f)
        euler[1] = -euler[1];
    if (!pooled.exterior)
        throw std::logic_error("Vehicle step requires its exterior node (car_body-node).");
    if (!isDead()) {
        pooled.exterior->setPosition(
            {0.0f, 0.0f, (((spring[0].offset + spring[1].offset) + spring[2].offset) + spring[3].offset) * 0.25f});
        pooled.exterior->setRotation(retailSceneEulerQuaternion(-euler[0], -euler[1], 0.0f));
    } else {
        pooled.exterior->setPosition({0.0f, 0.0f, 0.0f});
        pooled.exterior->setRotation(retailSceneEulerQuaternion(0.0f, 0.0f, 0.0f));
    }
    for (std::size_t i = 0; i < 4; ++i)
        pooled.wheels[i]->setPosition(
            addOriginal(wheelOffset[i], {0.0f, 0.0f, suspensionNow[i] + static_cast<float>(tune.tireLength)}));
    Point objectPosition = getPosition();
    objectPosition[2] = init652 + 3.0f;
    host.setNodePosition(*this, RetailVehicleNode::shadow, objectPosition);
    // The original also builds a ground quaternion (rotationFromTo of the slot-0
    // normal, or a half turn) and a yaw quaternion here; neither is used.
    auto &physic = attributes();
    const Point normal0 = physic.normal(0);
    if (dotOriginal(normal0, {0.0f, 0.0f, 1.0f}) > -1.0f)
        (void)retailSceneRotationFromTo(physic.normal(0), {0.0f, 0.0f, 1.0f});
    const Point ground1{wp[1][0], wp[1][1], wheelGroundHeights[1]};
    const Point ground0{wp[0][0], wp[0][1], wheelGroundHeights[0]};
    const Point ground3{wp[3][0], wp[3][1], wheelGroundHeights[3]};
    const Point ground2{wp[2][0], wp[2][1], wheelGroundHeights[2]};
    flatForward = addOriginal(scaleOriginal(negateOriginal(addOriginal(ground1, ground0)), 0.5f),
                              scaleOriginal(addOriginal(ground3, ground2), 0.5f));
    flatSide = addOriginal(scaleOriginal(negateOriginal(addOriginal(ground1, ground3)), 0.5f),
                           scaleOriginal(addOriginal(ground0, ground2), 0.5f));
    flatForward = retailSceneNormalizeVector(flatForward);
    flatSide = retailSceneNormalizeVector(flatSide);
    normal = retailSceneNormalizeVector(stepNormal(flatForward, flatSide));
    RetailSceneMatrix orientation{};
    orientation[0] = flatSide[0];
    orientation[1] = flatSide[1];
    orientation[2] = flatSide[2];
    orientation[4] = flatForward[0];
    orientation[5] = flatForward[1];
    orientation[6] = flatForward[2];
    orientation[8] = normal[0];
    orientation[9] = normal[1];
    orientation[10] = normal[2];
    orientation[15] = 1.0f;
    host.setNodeRotation(*this, RetailVehicleNode::shadow, quaternionFromMatrix(orientation));
    wheelGroundHeights = {0.0f, 0.0f, 0.0f, 0.0f};
}

namespace {
// Both LevelObject::canGoToPoint overloads (0x317fb5 / 0x318be5) read the vehicle's GetPosition, its
// Box2DUserInfo owner identity and its PhysicAttributes index.
RetailSteeringActor steeringActor(RetailPhysicsOwnerState &owner, const RetailVehiclePoint &position,
                                  std::int32_t physicsIndex) {
    owner.positionZCm = position[2];
    return RetailSteeringActor{owner, b2Vec2(position[0], position[1]), physicsIndex};
}
} // namespace

bool RetailVehicle::canGoToPoint(const RetailVehiclePoint &point) {
    const Point position = getPosition();
    const auto actor = steeringActor(ownerState, position, attributes().index());
    return retailCanGoToPoint(physicsWorld, actor, {point[0], point[1], point[2]});
}

void RetailVehicle::checkDestination() {
    // LevelObject::canGoToPoint0x317fb5; both outputs start at zero (vector3d default construction).
    const Point position = getPosition();
    const auto actor = steeringActor(ownerState, position, attributes().index());
    RetailSteeringPoint hit{0.0f, 0.0f, 0.0f}, adjusted{0.0f, 0.0f, 0.0f};
    if (retailCanGoToPoint(physicsWorld, actor, {destination[0], destination[1], destination[2]}, hit, adjusted)) {
        destinationReachable = true;
        adjustedDestination = destination;
    } else {
        destinationReachable = false;
        adjustedDestination = {adjusted.x, adjusted.y, adjusted.z};
    }
}

void RetailVehicle::wait(std::int32_t seconds) {
    waitDuration = seconds * 1000;
    vehicleState.waitElapsed = 0;
    flags344 = (flags344 & ~0x680u) | 0x900u;
}

void RetailVehicle::freeze() { flags344 = (flags344 & ~0x700u) | 0x880u; }

void RetailVehicle::flee(const Point &point) {
    destination = point;
    flags344 = (flags344 & ~0x580u) | 0xa00u;
}

void RetailVehicle::driveToLocation(const Point &point, bool flag) {
    destination = point;
    driveToLocationFlag = flag;
    flags344 = (flags344 & ~0x380u) | 0xc00u;
}

void RetailVehicle::clearOnAlert() {
    stopSiren();
    cleanupTargetDetection();
    target140 = nullptr;
    flags344 &= ~0x47000u;
}

void RetailVehicle::playSiren() {
    const std::int32_t channel = host.playSound(241, true, false);
    sirenChannel = channel;
    if (channel >= 0)
        flags344 |= 1u << 27;
}

void RetailVehicle::stopSiren() {
    if (flags344 & (1u << 27)) {
        host.stopSoundChannel(241, sirenChannel, 1000);
        flags344 &= ~(1u << 27);
    }
}

void RetailVehicle::loopPathToFollow(bool loop) {
    if (loop)
        flags344 |= 0x04000000u;
    else
        flags344 &= ~0x04000000u;
}

void RetailVehicle::setPathToFollow(const RetailNpcPath *value) {
    currentWaypoint = 0;
    path = value;
    loopPathToFollow(false);
}

bool RetailVehicle::isDrivenByPlayer() {
    const RetailLevelObject *car = host.playerUnknown312();
    if (!car)
        car = host.playerMoveTarget();
    if (car != this)
        return false;
    return host.playerUnknown372();
}

void RetailVehicle::pursuitDestination() {
    if (flags344 & 0x100000u) {
        const Point target = target140->getPosition();
        const Point front = getFront();
        float resultX, productY;
        if ((host.randomizerRand() & 1) == 0) {
            resultX = target[0] + front[1] * 200.0f;
            productY = front[0] * 200.0f;
        } else {
            resultX = target[0] + front[1] * -200.0f;
            productY = front[0] * -200.0f;
        }
        destination = {resultX, productY + target[1], target[2]};
    } else if (flags344 & 0x200000u) {
        const Point target = target140->getPosition();
        destination = addOriginal(target, scaleOriginal(getFront(), 300.0f));
    } else {
        destination = target140->getPosition();
    }
}

void RetailVehicle::processAIFlags() {
    if (!(flags344 & 0x800u))
        return;
    // Every raise dispatches synchronously to the AI controllers, which may
    // change flags344, the AI target or the destination: all reads are live.
    if (flags344 & 0x08000000u)
        host.setSoundSourcePosition(241, sirenChannel, getPosition());
    if (flags344 & 0x80u) {
        if (unknown132 == 1) {
            brake(1.0f);
        } else {
            stop();
            host.raiseVehicleEvent(*this, 23);
        }
        return;
    }
    if ((flags344 & 0x2000u) && target140) {
        const Point offset = subOriginal(target140->getPosition(), getPosition());
        const float distanceSQ = dotOriginal(offset, offset);
        Point visible{0.0f, 0.0f, 0.0f};
        if (distanceSQ < 9000000.0f && host.canSeeLevelObject(*this, *target140, visible)) {
            if (!(flags344 & 0x4000u)) {
                flags344 |= 0x4000u;
                host.raiseVehicleEvent(*this, 18);
                // OG-726, a deliberate deviation (AI.md "OG-726"): the event can call the pursuit off. WantedLevelManager::
                // onEvent 0x343141 sets the level to 0 for the player context 1, and CopVehicleController::onEvent answers
                // EvWantedEscaped with clearOnAlert, which stops the siren and stores +140 = NULL. The original goes on
                // with the siren and reads the target's vtable (0x31296c, 0x312aca, 0x312aec) without a test.
                if (target140 && unknown240 == 3 && !(flags344 & 0x08000000u) && !isDrivenByPlayer())
                    playSiren();
            }
            if (target140) {
                pursuitDestination();
                if (distanceSQ < 2250000.0f && !(flags344 & 0x40000u) && host.objectSpeed(*target140) < 10.0f) {
                    flags344 |= 0x40000u;
                    host.raiseVehicleEvent(*this, 24);
                } else if (flags344 & 0x40000u) {
                    flags344 &= ~0x40000u;
                    host.raiseVehicleEvent(*this, 25);
                }
            }
        } else if (flags344 & 0x4000u) {
            cleanupTargetDetection();
            if (flags344 & 0x40000u) {
                flags344 &= ~0x40000u;
                host.raiseVehicleEvent(*this, 25);
            }
        }
    }
    Point direction{0.0f, 0.0f, 0.0f};
    if (target140 && !target140->sceneNode())
        target140 = nullptr;
    auto &st = vehicleState;
    if ((((flags344 & 0x5000u) == 0x5000u) || (flags344 & 0x400000u)) && target140) {
        if (flags344 & 0x400000u)
            pursuitDestination();
        if (flags344 & 0x80000u) {
            flags344 |= 8u;
            st.brakeAmount = 1.0f;
        } else {
            accelerate(1.0f);
        }
        direction = subOriginal(destination, getPosition());
        (void)lengthOriginal(direction);
        if (dotOriginal(direction, direction) < 2250000.0f && host.objectSpeed(*target140) < 30.0f)
            host.raiseVehicleEvent(*this, 24);
    } else if (flags344 & 0x100u) {
        stop();
        if (static_cast<std::uint32_t>(st.waitElapsed) >= static_cast<std::uint32_t>(waitDuration)) {
            flags344 &= ~0x100u;
            host.raiseVehicleEvent(*this, 5);
        }
    } else {
        direction = subOriginal(destination, getPosition());
        const float distance = lengthOriginal(direction);
        const auto cruise = [&] {
            if (flags344 & 0x400u)
                accelerate(0.5f);
            else if (flags344 & 0x200u)
                accelerate(1.0f);
        };
        if (attributes().infoFlag84(0) && unknown240 == 0) {
            if (speed > 0.0f) {
                if (distance < 500.0f) {
                    host.raiseVehicleEvent(*this, 1);
                    path = nullptr;
                    brake(1.0f);
                } else if (distance < 1000.0f) {
                    brake((distance - 600.0f) / -400.0f + 1.0f);
                } else {
                    cruise();
                }
            } else {
                cruise();
                if (distance < 500.0f) {
                    host.raiseVehicleEvent(*this, 1);
                    path = nullptr;
                    brake(1.0f);
                }
                attributes().setInfoFlag84(0, false);
            }
        } else if (!(flags344 & 0x80000u)) {
            if (flags344 & 0x1000u)
                accelerate(1.0f);
            else
                cruise();
            if (distance < 500.0f) {
                host.raiseVehicleEvent(*this, 1);
                if (driveToLocationFlag) {
                    path = nullptr;
                    brake(1.0f);
                }
            }
        }
        if (contactRecord.sensorContactCount && !(flags344 & 0x1000u) && !(flags344 & 0x10000000u)) {
            brake(1.0f);
        } else if (flags344 & 0x80000u) {
            flags344 |= 8u;
            st.brakeAmount = 1.0f;
        }
    }
    Point steering = direction;
    rotateXYBy(steering, 90.0, {0.0f, 0.0f, 0.0f});
    const float side = dotOriginal(steering, getFront());
    const Point adjusted = adjustedDestination;
    const Point displacement = subOriginal(adjusted, getPosition());
    const float cosine = dotOriginal(displacement, negateOriginal(getFront())) /
                         (lengthOriginal(displacement) * -lengthOriginal(getFront()));
    float angle = std::acos(clampOriginal(cosine, -1.0f, 1.0f));
    if (static_cast<double>(dotOriginal(displacement, displacement)) < 0.1)
        angle = 0.0f;
    if (flags344 & 0x80000u) {
        if (side > 0.0f)
            turn(false, 1.0f);
        else
            turn(true, 1.0f);
        const Point f = getFront();
        const auto &impact = st.impactFront;
        if (((impact[0] * f[0] + impact[1] * f[1]) + impact[2] * f[2]) < 0.0f || angle < 0.2f)
            flags344 &= ~0x80000u;
    } else if (!(flags344 & 2u)) {
        const float amount = angle > 1.5707963705062866f ? 1.0f : angle / 1.5707963705062866f;
        if (side < 0.0f)
            turn(false, amount);
        else
            turn(true, amount);
    }
}

// ---------------------------------------------------------------- OG-294 explosion stage
bool RetailVehicleExplosionStage::begin(RetailVehicleState &st) {
    if (st.exploding) // 0x3130b2 ldrb [r0, #900]; 0x3130be bne -> return
        return false;
    st.exploding = true; // 0x3130c6 strb 1
    return true;
}

void RetailVehicleExplosionStage::finish(RetailVehicleState &st) {
    st.exploding = false;        // 0x30a2b4 strb 0, [r0, #900]
    st.explosionFinished = true; // 0x30a2bc strb 1, [r0, #901]
}

RetailVehicleExplosionStage::RetailVehicleExplosionStage(std::shared_ptr<RetailColladaAnimator> animator, Host &owner)
    : explosionAnimator(std::move(animator)), host(owner) {
    // loadExplosion 0x309045: +956 = the animator's getTimelineCtrl; the CSceneNodeAnimator always has one.
    if (explosionAnimator && !explosionAnimator->timeline())
        throw std::logic_error("Vehicle::loadExplosion 0x309045: the explosion animator has no timeline (+956).");
}

RetailVehicleExplosionStage::~RetailVehicleExplosionStage() {
    // ~Vehicle 0x3115e6 drops the construction reference; the stage's callback must not outlive it.
    if (explosionAnimator)
        explosionAnimator->timeline()->setCallback(nullptr, nullptr);
}

bool RetailVehicleExplosionStage::explode() {
    if (!begin(bytes))
        return false;
    if (!explosionAnimator)
        return true; // 0x31310e / 0x313110: explosionTimeline (+956) NULL, no animation, so no postExplosion
    // startExplosionAnimation: 0x31312a addAnimator(+952), 0x313138 setClip(0), 0x313142 setLoop(false),
    // 0x31314c jumpTo(timeline +0x10), 0x31315e / 0x313160 callbackData = this, callback.
    attached = true;
    startTimeline(*explosionAnimator->timeline(), &RetailVehicleExplosionStage::callback, this);
    return true;
}

void RetailVehicleExplosionStage::startTimeline(RetailTimeline &timeline, void (*callback)(RetailTimeline &, void *),
                                                void *callbackData) {
    timeline.setClip(0);                          // 0x313138 vt+0x10
    timeline.setLoop(false);                      // 0x313142 vt+0x40
    timeline.jumpTo(timeline.startTime());        // 0x31314c vt+0xc(+0x10)
    timeline.setCallback(callback, callbackData); // 0x31315e / 0x313160: +0xc callbackData, +8 callback
}

void RetailVehicleExplosionStage::animate(std::uint32_t timeMs) {
    if (attached)
        explosionAnimator->applyAnimationValues(timeMs); // animateNode 0x2af0a1 -> 0x2af335 -> updateTime 0x2b3300
}

void RetailVehicleExplosionStage::callback(RetailTimeline &, void *stage) {
    if (!stage)
        throw std::invalid_argument("VehicleExplosionAnimCallback 0x30a2d1 with NULL callbackData.");
    auto &owner = *static_cast<RetailVehicleExplosionStage *>(stage);
    postExplosion(owner.bytes, owner.host);
}

void RetailVehicleExplosionStage::postExplosion(RetailVehicleState &st, Host &vehicle) {
    finish(st);           // 0x30a2ae..0x30a2bc: +900 = 0, +901 = 1
    vehicle.immobilize(); // 0x30a2be bl Vehicle::immobilize
    vehicle.hideWheels(); // 0x30a2c4 bl Vehicle::hideWheels
}
