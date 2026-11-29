#include "retail_vehicle.h"

#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_scene.h"

#include <cmath>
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
} // namespace

// Box2DUserInfo live reads: the vehicle's GetPosition and its skin node bounds.
class RetailVehicle::CollisionReads final : public RetailPhysicsOwnerReads, public RetailPhysicsNodeReads {
  public:
    explicit CollisionReads(RetailVehicle &v) : vehicle(v) {}
    const RetailPhysicsOwnerState &ownerIdentity() const override { return vehicle.ownerState; }
    float getPositionZCm() const override { return vehicle.getPosition()[2]; }
    float storedRootHeightCm() const override {
        throw std::logic_error("A vehicle owner has no stored Character root height.");
    }
    RetailPhysicsZBounds transformedBoundingBoxCm() const override {
        if (!vehicle.skinnedMesh)
            throw std::logic_error("Vehicle body node read requires its bound skin node.");
        const auto &box = vehicle.skinnedMesh->transformedBoundingBox();
        return {box[0][2], box[1][2]};
    }

  private:
    RetailVehicle &vehicle;
};

RetailVehicle::RetailVehicle(RetailLevelObjectWorld &world, b2World &physics, RetailVehicleHost &h)
    : RetailLevelObject(world), physicsWorld(physics), host(h) {
    // Vehicle(int)0x30a955: init748 = new vector3d<float>[4] (zero), init1008 = 1000.
}

RetailVehicle::~RetailVehicle() {
    // Native ownership: the bodies this vehicle created leave the shared world
    // before their user data dies (DestroyWheels0x309e69 order, then the body).
    if (leftCollisionBody)
        physicsWorld.DestroyBody(leftCollisionBody);
    if (rightCollisionBody)
        physicsWorld.DestroyBody(rightCollisionBody);
    if (collisionBody)
        physicsWorld.DestroyBody(collisionBody);
}

RetailVehiclePhysicAttributes &RetailVehicle::attributes() {
    auto *value = dynamic_cast<RetailVehiclePhysicAttributes *>(physics());
    if (!value)
        throw std::logic_error("Vehicle physics requires its PhysicAttributes (CreateBody).");
    return *value;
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

RetailVehiclePoint RetailVehicle::getFront() {
    const auto &m = absolute();
    return {-m[4], -m[5], -m[6]};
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

void RetailVehicle::setMotion(const RetailVehicleMotion &value) { motion = value; }

void RetailVehicle::bindSceneNodes(RetailActorSceneNode *skin, const std::array<RetailActorSceneNode *, 4> &wheels) {
    skinnedMesh = skin;
    wheelNodes = wheels;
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
    if (!hasSceneNodePool()) {
        auto *scene = sceneNode();
        if (!scene)
            throw std::runtime_error("Unpooled vehicle Load requires its constructed scene.");
        auto &root = scene->root();
        setRetailActorColor(root, 0xff666666u, 3);
        setRetailActorColor(root, 0xffe5e5e5u, 2);
        euler = retailVehicleToEulerDegree(root.rotation());
        host.loadScene(*this, *scene, car);
        // Original getSceneNodeFromUID lookups used by the physics core.
        bindSceneNodes(root.findUid("car_body-mesh-morpher-skin"),
                       {root.findUid("wheel_front_left-node"), root.findUid("wheel_front_right-node"),
                        root.findUid("wheel_back_left-node"), root.findUid("wheel_back_right-node")});
        if (enabled())
            createBody();
        host.finishLoadScene(*this, *scene);
    }
    host.loadExplosion(*this);
    host.initSounds(*this, word(car, 176), word(car, 160));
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
    if (wheelNodes[0]) {
        const auto front = wheelNodes[0]->position();
        wheelOffset[0] = {front[0], front[1], 0.0f};
        wheelOffset[1] = {-front[0], wheelOffset[0][1], 0.0f};
        const auto rear = wheelNodes[2]->position();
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
    host.adjustEnginePitch(*this, 0);
}

void RetailVehicle::createBody() {
    if (!skinnedMesh)
        throw std::logic_error("Vehicle CreateBody requires its skinned mesh node.");
    b2BodyDef definition; // VehicleBodyDefView: the 2.0.1 defaults, both dampings zero.
    definition.linearDamping = 0.0f;
    definition.angularDamping = 0.0f;
    collisionBody = physicsWorld.CreateBody(&definition);
    if (!collisionBody)
        throw std::runtime_error("Box2D refused the vehicle body.");
    auto created = host.createPhysicAttributes(5, *collisionBody);
    if (!created)
        throw std::logic_error("Vehicle CreateBody requires its PhysicAttributes.");
    RetailVehiclePhysicAttributes &physic = *created;
    adoptPhysics(std::move(created));
    for (std::size_t slot = 1; slot <= 4; ++slot)
        physic.setIsOnGround(slot, true);

    const auto &box = skinnedMesh->boundingBox();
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

    ownerState = RetailPhysicsOwnerState{getSpawnType(), 0.0f, 0.0f, 0};
    bodyData = std::make_unique<RetailPhysicsBodyData>();
    bodyData->owner = &ownerState;
    bodyData->heightsCm = {0.0f, 0.0f, 0.0f, 0.0f};
    bodyData->jumpSurface = false;
    auto reads = std::make_shared<CollisionReads>(*this);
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
    if (!wheelNodes[0])
        return;
    if (!wheelNodes[2])
        throw std::logic_error("Vehicle CreateWheels requires its rear wheel node.");
    const auto front = wheelNodes[0]->position();
    wheelOffset[0] = {front[0], front[1], 0.0f};
    wheelOffset[1] = {-front[0], front[1], 0.0f};
    const auto rear = wheelNodes[2]->position();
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
        if (physic.materialType(0) == RetailVehiclePhysicAttributes::materialWater) {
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
        if (physic.materialType(slot) != RetailVehiclePhysicAttributes::materialCliff || !contact[slot - 1])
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
    if ((!(flags344 & 2) && skidAmount <= 0) || !contact[3] || !contact[2])
        host.stopTrails(*this);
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
