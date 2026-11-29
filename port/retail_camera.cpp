#include "retail_camera.h"

#include "retail_height.h"
#include "retail_scene.h"
#include "retail_vehicle.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {
using V = RetailCameraVector;

float bitsToFloat(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

// 57.2957763671875f (0x42652ee0) and 0.017453292f (0x3c8efa35): the literal words.
const float degreesPerRadian = bitsToFloat(0x42652ee0);
const float radiansPerDegree = bitsToFloat(0x3c8efa35);
const float negativeRadiansPerDegree = bitsToFloat(0xbc8efa35);

// libgcc __aeabi_f2iz: truncation; NaN gives 0 and out-of-range values saturate.
int32_t f2iz(float value) {
    if (std::isnan(value))
        return 0;
    if (value >= 2147483648.f)
        return std::numeric_limits<int32_t>::max();
    if (value <= -2147483648.f)
        return std::numeric_limits<int32_t>::min();
    return static_cast<int32_t>(value);
}

// vector3d<float>::normalize0x20a2d1.
V normalize(const V& value) { return retailSceneNormalizeVector(value); }

// quaternion::fromAngleAxis0x27b345, quaternion::normalize0x1c8d11 and
// quaternion::operator*(vector3d)0x251d99.
std::array<float, 4> angleAxis(float angle, const V& axis) { return retailSceneAngleAxisQuaternion(angle, axis); }
std::array<float, 4> normalizeQuaternion(const std::array<float, 4>& q) { return retailSceneNormalizeQuaternion(q); }
V rotate(const std::array<float, 4>& q, const V& v) { return retailVehicleRotate(q, v); }

// vector3d<float>::rotateXYBy0x254f81 (double degrees, double DEGTORAD64, float cos/sin).
void rotateXYBy(V& v, double degrees, const V& center) {
    degrees *= 0.017453292519943295;
    const float cs = static_cast<float>(std::cos(degrees));
    const float sn = static_cast<float>(std::sin(degrees));
    const float x = v[0] - center[0];
    const float y = v[1] - center[1];
    const float rx = x * cs - sn * y;
    const float ry = sn * x + cs * y;
    v = {rx + center[0], ry + center[1], v[2]};
}

// (0,0,1).crossProduct(f) as compiled: the zero products stay.
V upCross(const V& f) {
    const float x = -f[1] + f[2] * 0.f;
    const float y = -f[2] * 0.f + f[0];
    const float z = -f[0] * 0.f + f[1] * 0.f;
    return {x, y, z};
}

// Follow/Vehicle getFacing: normalize((0,0,1) x (ownerPosition - position)).
V facing(RetailCameraHost& host, RetailCameraObject owner, const V& position) {
    V result{0.f, 0.f, 0.f};
    if (owner != retailCameraNull) {
        const V p = host.position(owner);
        result = normalize(upCross({p[0] - position[0], p[1] - position[1], p[2] - position[2]}));
    }
    return result;
}

void require(bool condition, const char* what) {
    if (!condition)
        throw std::logic_error(what);
}

// updateAngles0x33321d / 0x3350fd: ((h / 480) * 100) * 600 / 1000 and
// ((v / 320) * 100) * -600 / 1000.
void inputRates(int32_t horizontal, int32_t vertical, float& yawRate, float& pitchRate) {
    yawRate = ((static_cast<float>(horizontal) / 480.f) * 100.f) * 600.f / 1000.f;
    pitchRate = ((static_cast<float>(vertical) / 320.f) * 100.f) * -600.f / 1000.f;
}

// Follow/FreeLook updatePosition's yaw step (shared tail).
void yawStep(V& position, float angle, const V& pivot, float distance, const V& yawAxis) {
    const auto rotation = normalizeQuaternion(angleAxis(angle, yawAxis));
    const V direction = normalize({position[0] - pivot[0], position[1] - pivot[1], position[2] - pivot[2]});
    const V r = rotate(rotation, direction);
    position = {distance * r[0] + pivot[0], distance * r[1] + pivot[1], distance * r[2] + pivot[2]};
}

float squaredDistance(const V& a, const V& b) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return (x * x + y * y) + z * z;
}
} // namespace

float retailCameraInitialFov() { return bitsToFloat(retailCameraInitialFovBits); }

std::array<float, 4> retailCameraFpsRotatePlayer(const std::array<float, 4>& rotation, float angle) {
    return retailVehicleMultiply(rotation, retailSceneEulerQuaternion(0.f, 0.f, angle));
}

// ---------------------------------------------------------------------------
void RetailCameraTransition::begin(const V& from, const V& to, float time) {
    start = from;
    current = from;
    end = to;
    progress = 0.f;
    mode = 1;
    duration = time;
    interpolate = true;
}

void RetailCameraTransition::update(float elapsed) {
    switch (mode) {
    case 1:
        if (duration > 0.f)
            progress = progress + elapsed / duration;
        if (progress > 1.f || duration == 0.f)
            progress = 1.f;
        break;
    case 2:
        if (duration > 0.f)
            progress = progress + elapsed / duration;
        if (progress > 1.f || duration == 0.f)
            progress = 0.f;
        break;
    case 3:
        if (interpolate) {
            if (duration > 0.f)
                progress = progress + elapsed / duration;
            if (progress > 1.f || duration == 0.f) {
                interpolate = false;
                progress = 1.f;
            }
        } else {
            if (duration > 0.f)
                progress = progress - elapsed / duration;
            if (progress < 0.f || duration == 0.f) {
                interpolate = true;
                progress = 0.f;
            }
        }
        break;
    default:
        return;
    }
    const float p = progress;
    current = {start[0] + (end[0] - start[0]) * p, start[1] + (end[1] - start[1]) * p,
               start[2] + (end[2] - start[2]) * p};
}

// ---------------------------------------------------------------------------
// FollowCamera +0x24 (OG-173)
RetailFollowCameraPhysics::RetailFollowCameraPhysics(RetailHeightTerrain& terrain, b2World& world)
    : attributes(std::make_unique<RetailHeightController>(terrain, world, 1, nullptr, nullptr)) {}
RetailFollowCameraPhysics::~RetailFollowCameraPhysics() = default;
float RetailFollowCameraPhysics::ownerHeight(const RetailHeightState& ownerInfo, const V& position) {
    attributes->setPhysicInfo(ownerInfo, 0);
    return attributes->height(position, 0, false);
}
void RetailFollowCameraPhysics::setIsOnGround(bool value) { attributes->setGroundState(0, value); }
const RetailHeightState& RetailFollowCameraPhysics::info() const { return attributes->state(0); }
int RetailFollowCameraPhysics::groupIndex() const { return attributes->groupIndex(); }
bool RetailFollowCameraPhysics::inContext(const RetailHeightController& owner) const {
    return &attributes->terrainContext() == &owner.terrainContext() &&
           &attributes->physicsWorld() == &owner.physicsWorld();
}

// ---------------------------------------------------------------------------
// FollowCamera
void RetailFollowCamera::init(RetailCameraHost& host, RetailCameraObject object, int32_t mode) {
    owner = object;
    if (owner != retailCameraNull) {
        lookAt = host.position(owner);
        previousHeight = host.position(owner)[2];
        // physics is always allocated by the constructor.
        previousHeight = host.followPhysicsHeight(owner, host.position(owner));
        lookAt[2] = previousHeight + 180.f;
        if (mode == 0) {
            const V p = host.position(owner), f = host.front(owner);
            position = {p[0] - 450.f * f[0], p[1] - 450.f * f[1], p[2] - 450.f * f[2]};
        } else if (mode == 1) {
            const V p = host.position(owner), f = host.front(owner);
            position = {p[0] - -f[0] * 450.f, p[1] - -f[1] * 450.f, p[2] - -f[2] * 450.f};
        }
        position[2] = host.position(owner)[2] + 150.f;
        host.setCameraOffset(owner, upCross(getFacing(host)));
    }
    resynchronize = false;
    if (physics)
        physics->setIsOnGround(false);  // physics->SetIsOnGround(0, false) 0x33388c
    else
        groundTailPending = true;
}

void RetailFollowCamera::goBehind(RetailCameraHost& host, RetailCameraObject object) {
    if (object == retailCameraNull)
        return;
    require(owner != retailCameraNull, "FollowCamera::goBehind0x3339bd without an owner (original NULL dereference)");
    lookAt = host.position(owner);
    lookAt[2] = host.position(owner)[2] + 180.f;
    const V o = host.position(object), p = host.position(owner);
    const V d = normalize({o[0] - p[0], o[1] - p[1], o[2] - p[2]});
    const V q = host.position(owner);
    position = {q[0] - 450.f * d[0], q[1] - 450.f * d[1], q[2] - 450.f * d[2]};
    position[2] = host.position(owner)[2] + 150.f;
}

void RetailFollowCamera::updateAngles(int32_t horizontal, int32_t vertical) {
    inputRates(horizontal, vertical, yawRate, pitchRate);
}

V RetailFollowCamera::getFacing(RetailCameraHost& host) const { return facing(host, owner, position); }

void RetailFollowCamera::updatePosition(float elapsed, const V& pivot, float distance, const V& yawAxis,
                                        const V& pitchAxis, float maximumPitch, float minimumPitch) {
    V direction = normalize({position[0] - pivot[0], position[1] - pivot[1], position[2] - pivot[2]});
    const float previousPitch =
        std::acos((direction[0] * yawAxis[0] + direction[1] * yawAxis[1]) + direction[2] * yawAxis[2]);
    const float pitchStep = elapsed * pitchRate;
    const float pitch = pitchStep * degreesPerRadian + previousPitch * degreesPerRadian;
    if ((pitch >= minimumPitch || pitchStep > 0.f) && (pitch <= maximumPitch || pitchStep < 0.f)) {
        const auto rotation = normalizeQuaternion(angleAxis(pitchStep, pitchAxis));
        pitchRate = 0.f;
        const V r = rotate(rotation, direction);
        position = {distance * r[0] + pivot[0], distance * r[1] + pivot[1], distance * r[2] + pivot[2]};
    }
    const float yaw = elapsed * yawRate;
    yawRate = 0.f;
    yawStep(position, yaw, pivot, distance, yawAxis);
}

void RetailFollowCamera::update(RetailCameraHost& host, float) {
    if (owner == retailCameraNull)
        return;
    const float heightDelta = position[2] - previousHeight;
    position[2] = host.position(owner)[2];
    const V p = host.position(owner);
    const float x = position[0] - p[0];
    const float y = position[1] - p[1];
    const float positionZ = position[2];
    (void)getFacing(host);   // computed, unused
    (void)host.right(owner); // PlayerTest::GetRight, unused
    const float z = positionZ - p[2];
    const int32_t distanceSquared = f2iz((x * x + y * y) + z * z);
    constexpr int32_t limit = 202500;  // int(450 * 450), both the maximum and the minimum
    if (distanceSquared != limit) {
        if (resynchronize) {
            host.setCameraOffset(owner, upCross(getFacing(host)));
            resynchronize = false;
        }
        const V q = host.position(owner);
        const V offset = host.cameraOffset(owner);
        V next{450.f * offset[0] + q[0], 450.f * offset[1] + q[1], offset[2] * 450.f + q[2]};
        next[2] = host.position(owner)[2] - host.heightAboveGround(owner);
        position = next;
    } else {
        resynchronize = true;
    }
    previousHeight = host.position(owner)[2] - host.heightAboveGround(owner);
    position[2] = heightDelta + previousHeight;
    lookAt = host.position(owner);
    lookAt[2] = (host.position(owner)[2] - host.heightAboveGround(owner)) + 180.f;
}

// ---------------------------------------------------------------------------
// LockCamera: init0x334a81 and update0x334c25 share the placement.
namespace {
void lockPlace(RetailCameraHost& host, RetailLockCamera& camera) {
    const RetailCameraObject target = host.playerTarget(camera.owner);
    if (target == retailCameraNull)
        return;
    const V t = host.position(target), o = host.position(camera.owner);
    const V d = normalize({t[0] - o[0], t[1] - o[1], t[2] - o[2]});
    const V q = host.position(camera.owner);
    V p{q[0] - 300.f * d[0], q[1] - 300.f * d[1], q[2] - 300.f * d[2]};
    const V r = host.right(camera.owner);
    p = {80.f * r[0] + p[0], 80.f * r[1] + p[1], r[2] * 80.f + p[2]};
    p[2] = host.position(camera.owner)[2] + 150.f;
    camera.position = p;
    camera.lookAt = host.position(target);
    camera.lookAt[2] = host.position(target)[2] + 120.f;
}
} // namespace

void RetailLockCamera::init(RetailCameraHost& host, RetailCameraObject object, int32_t) {
    owner = object;
    if (owner != retailCameraNull)
        lockPlace(host, *this);
}

void RetailLockCamera::update(RetailCameraHost& host, float) {
    if (owner != retailCameraNull)
        lockPlace(host, *this);
}

// ---------------------------------------------------------------------------
// VehicleCamera
void RetailVehicleCamera::init(RetailCameraHost& host, RetailCameraObject object, int32_t) {
    entered = false;
    vehicle = object;
    if (vehicle != retailCameraNull && host.hasSceneNode(vehicle)) {
        const RetailCameraVehicleSettings s = host.vehicleSettings(vehicle);
        distance = static_cast<float>(s.sideDistance);
        previousHeight = host.position(vehicle)[2];
        const V f = host.front(vehicle);
        const float ahead = static_cast<float>(s.lookAhead);
        lookOffset = {ahead * f[0], ahead * f[1], ahead * f[2]};
        lookOffset[2] = static_cast<float>(s.lookHeight);
        const V p = host.position(vehicle);
        lookAt = {p[0] + lookOffset[0], p[1] + lookOffset[1], p[2] + lookOffset[2]};
        const V b = host.front(vehicle);
        const float side = static_cast<float>(s.sideDistance);
        positionOffset = {-b[0] * side, -b[1] * side, -b[2] * side};
        positionOffset[2] = static_cast<float>(s.positionHeight);
        const V q = host.position(vehicle);
        position = {q[0] + positionOffset[0], q[1] + positionOffset[1], q[2] + positionOffset[2]};
    }
    previousSpeed = 0.f;
}

void RetailVehicleCamera::goToSide(RetailCameraHost& host, bool left) {
    if (vehicle == retailCameraNull)
        return;
    const RetailCameraVehicleSettings s = host.vehicleSettings(vehicle);
    const V f = host.front(vehicle);
    const float ahead = static_cast<float>(s.lookAhead);
    lookOffset = {ahead * f[0], ahead * f[1], ahead * f[2]};
    lookOffset[2] = static_cast<float>(s.lookHeight);
    const V p = host.position(vehicle);
    lookAt = {p[0] + lookOffset[0], p[1] + lookOffset[1], p[2] + lookOffset[2]};
    V r = host.right(vehicle);
    if (!left)
        r = {-r[0], -r[1], -r[2]};
    const float side = static_cast<float>(s.sideDistance);
    positionOffset = {side * r[0], side * r[1], side * r[2]};
    const V q = host.position(vehicle);
    position = {q[0] - positionOffset[0], q[1] - positionOffset[1], q[2] - positionOffset[2]};
}

void RetailVehicleCamera::updateAngles(int32_t horizontal, int32_t vertical) {
    inputRates(horizontal, vertical, yawRate, pitchRate);
}

void RetailVehicleCamera::enter(RetailCameraHost& host) {
    if (!entered) {
        host.vehicleCameraEnter(vehicle);
        entered = true;
    }
}

V RetailVehicleCamera::getFacing(RetailCameraHost& host) const { return facing(host, vehicle, position); }

void RetailVehicleCamera::updatePosition(float elapsed, const V& pivot, float distanceToPivot, const V& yawAxis) {
    // The direction, its acosf against yawAxis and the pitch axis are computed and
    // unused; acosf has no side effect.
    const float yaw = elapsed * yawRate;
    yawRate = 0.f;
    yawStep(position, yaw, pivot, distanceToPivot, yawAxis);
}

void RetailVehicleCamera::update(RetailCameraHost& host, float elapsed) {
    if (vehicle == retailCameraNull)
        return;
    const float oldZ = position[2];
    const float oldHeight = previousHeight;
    position[2] = host.position(vehicle)[2];
    const int32_t velocityDirection = host.velocityDirection(vehicle);
    const float speed = host.speed(vehicle);
    const float acceleration = speed - previousSpeed;
    const V f1 = getFacing(host);
    const V bx = host.basisX(vehicle);
    const float frontDot = (bx[0] * f1[0] + bx[1] * f1[1]) + bx[2] * f1[2];
    const V f2 = getFacing(host);
    const V by = host.basisY(vehicle);
    const float sideDot = (by[0] * f2[0] + by[1] * f2[1]) + by[2] * f2[2];
    const V p = host.position(vehicle);
    V direction = normalize({position[0] - p[0], position[1] - p[1], position[2] - p[2]});
    const RetailCameraVehicleSettings s = host.vehicleSettings(vehicle);
    const double front = frontDot;
    if (front < -0.9 && frontDot > -1.f)
        distance = distance + (static_cast<float>(s.sideDistance) * (acceleration / 1000.f)) * elapsed;
    else if (front > 0.9 && frontDot < 1.f)
        distance = distance + (static_cast<float>(s.minDistance) * (acceleration / -1000.f)) * elapsed;
    previousSpeed = speed;
    const float minimum = static_cast<float>(s.minDistance);
    if (distance < minimum)
        distance = minimum;
    const float maximum = static_cast<float>(s.sideDistance);
    if (maximum < distance)
        distance = maximum;
    if (frontDot < -0.5f && velocityDirection == 3) {
        const float sign = sideDot > 0.f ? 1.f : -1.f;
        const float angle = ((speed * 1.5f) * elapsed) * sign;
        rotateXYBy(direction, static_cast<double>(-angle), {0.f, 0.f, 0.f});
    } else if (frontDot > 0.5f && velocityDirection == 1) {
        const float sign = sideDot > 0.f ? 1.f : -1.f;
        const float angle = ((speed * 1.5f) * elapsed) * sign;
        rotateXYBy(direction, static_cast<double>(angle), {0.f, 0.f, 0.f});
    }
    const V f = host.front(vehicle);
    const float ahead = static_cast<float>(s.lookAhead);
    lookOffset = {ahead * f[0], ahead * f[1], ahead * f[2]};
    lookOffset[2] = static_cast<float>(s.lookHeight);
    const V q = host.position(vehicle);
    lookAt = {q[0] + lookOffset[0], q[1] + lookOffset[1], q[2] + lookOffset[2]};
    previousHeight = host.position(vehicle)[2];
    positionOffset = {distance * direction[0], distance * direction[1], distance * direction[2]};
    positionOffset[2] = static_cast<float>(s.positionHeight);
    const V r = host.position(vehicle);
    position = {r[0] + positionOffset[0], r[1] + positionOffset[1], r[2] + positionOffset[2]};
    position[2] = previousHeight + (oldZ - oldHeight);
}

// ---------------------------------------------------------------------------
// FPSCamera
namespace {
V fpsEye(RetailCameraHost& host, RetailCameraObject owner) {
    const V p = host.position(owner);
    const V z = host.sceneNodeZAxis(owner);
    return {z[0] * 75.f + p[0], z[1] * 75.f + p[1], z[2] * 75.f + p[2]};
}
int32_t pointDistance(const RetailCameraTouchPoint& first, const RetailCameraTouchPoint& last) {
    const float dy = static_cast<float>(first.y - last.y);
    const float dx = static_cast<float>(first.x - last.x);
    return f2iz(std::sqrt(dx * dx + dy * dy));
}
} // namespace

void RetailFpsCamera::init(RetailCameraHost& host, RetailCameraObject object, int32_t) {
    owner = object;
    if (owner != retailCameraNull) {
        position = fpsEye(host, owner);
        const V p = host.position(owner), f = host.front(owner);
        lookAt = {300.f * f[0] + p[0], 300.f * f[1] + p[1], f[2] * 300.f + p[2]};
    }
    entered = false;
}

void RetailFpsCamera::enter(RetailCameraHost& host) {
    if (entered)
        return;
    host.fpsEnter(owner);
    entered = true;
    verticalAngle = 0.f;
}

void RetailFpsCamera::exit(RetailCameraHost& host, RetailCameraNode& node) {
    host.fpsExit(owner);
    entered = false;
    node.fov = static_cast<float>(50) * radiansPerDegree;  // CameraManager::setFOV(50)
}

void RetailFpsCamera::incVerticalAngle(float delta) {
    if ((delta > 0.f && verticalAngle < 30.f) || (delta < 0.f && verticalAngle > -55.f))
        verticalAngle = delta + verticalAngle;
}

void RetailFpsCamera::zoom(RetailCameraNode& node, int32_t degrees) {
    if (static_cast<uint32_t>(degrees - 6) <= 44u)
        node.fov = static_cast<float>(degrees) * radiansPerDegree;
}

void RetailFpsCamera::zoom(RetailCameraNode& node, const std::vector<RetailCameraTouchPoint>& points) {
    const int32_t distanceNow = pointDistance(points.front(), points.back());
    const int32_t difference = distanceNow - pinchDistance;
    const int32_t magnitude = difference < 0 ? -difference : difference;
    const float previous = zoomFov;
    if (distanceNow > pinchDistance) {
        zoomFov = previous - static_cast<float>(magnitude) * zoomRate;
        if (zoomFov < 6.f)
            zoomFov = 6.f;
    } else if (distanceNow < pinchDistance) {
        zoomFov = previous + static_cast<float>(magnitude) * zoomRate;
        if (zoomFov > 50.f)
            zoomFov = 50.f;
    }
    pinchDistance = distanceNow;
    if (zoomFov != previous)
        zoom(node, f2iz(zoomFov));
}

void RetailFpsCamera::scroll(RetailCameraHost& host, const RetailCameraNode& node,
                             const std::vector<RetailCameraTouchPoint>& points) {
    const int32_t x = points.front().x, y = points.front().y;
    const int32_t dx = previousX - x;
    const int32_t oldY = previousY;
    const int32_t fovA = f2iz(node.fov * degreesPerRadian);  // CameraManager::getFOV, twice
    const int32_t fovB = f2iz(node.fov * degreesPerRadian);
    host.rotatePlayer(((static_cast<float>(fovA) / 320.f) * static_cast<float>(dx)) * negativeRadiansPerDegree);
    const float vertical = (static_cast<float>(fovB) / 480.f) * static_cast<float>(oldY - y);
    incVerticalAngle(-vertical);
    previousX = x;
    previousY = y;
}

void RetailFpsCamera::updateTouchInputs(RetailCameraHost& host, RetailCameraNode& node) {
    if (host.menuConsumedCursors())
        return;
    const std::vector<RetailCameraTouchPoint> points = host.touchPoints();
    const int32_t count = static_cast<int32_t>(points.size());
    if (count != touchCount) {
        touchCount = count;
        if (count == 1) {
            previousX = points.front().x;
            previousY = points.front().y;
        } else if (count == 2) {
            pinchDistance = pointDistance(points.front(), points.back());
        }
    } else if (count == 1) {
        scroll(host, node, points);
    } else if (count == 2) {
        zoom(node, points);
    }
}

void RetailFpsCamera::update(RetailCameraHost& host, RetailCameraNode& node, float) {
    updateTouchInputs(host, node);
    if (owner == retailCameraNull)
        return;
    position = fpsEye(host, owner);
    const float angle = radiansPerDegree * verticalAngle;
    const V r = host.right(owner);
    const auto rotation = normalizeQuaternion(angleAxis(angle, r));
    const V p = host.position(owner), f = host.front(owner);
    const V d = rotate(rotation, f);
    lookAt = {300.f * d[0] + p[0], 300.f * d[1] + p[1], d[2] * 300.f + p[2]};
}

// ---------------------------------------------------------------------------
// FreeLookCamera
void RetailFreeLookCamera::updateHorizontalAngle(int32_t extent, int32_t delta, float elapsed) {
    horizontalAngle =
        horizontalAngle + (static_cast<float>(delta) * ((static_cast<float>(extent) / 480.f) * 100.f)) * elapsed;
}

void RetailFreeLookCamera::updateVerticalAngle(int32_t extent, int32_t delta, float elapsed) {
    verticalAngle = (static_cast<float>(delta) * ((static_cast<float>(extent) / 320.f) * 100.f)) * elapsed;
}

void RetailFreeLookCamera::setPosition(const V& value) {
    position = value;
    horizontalAngle = 0.f;
    verticalAngle = 0.f;
}

void RetailFreeLookCamera::updatePosition(float elapsed, const V& pivot, float distance, const V& yawAxis,
                                          const V& pitchAxis, float maximumPitch, float minimumPitch) {
    const V direction = normalize({position[0] - pivot[0], position[1] - pivot[1], position[2] - pivot[2]});
    const float previousPitch =
        std::acos((direction[0] * yawAxis[0] + direction[1] * yawAxis[1]) + direction[2] * yawAxis[2]);
    const float pitchStep = elapsed * verticalAngle;
    const float pitch = pitchStep * degreesPerRadian + previousPitch * degreesPerRadian;
    if (pitch >= minimumPitch && pitch <= maximumPitch) {
        const auto rotation = normalizeQuaternion(angleAxis(pitchStep, pitchAxis));
        verticalAngle = 0.f;
        const V r = rotate(rotation, direction);
        position = {distance * r[0] + pivot[0], distance * r[1] + pivot[1], distance * r[2] + pivot[2]};
    }
    const float yaw = elapsed * horizontalAngle;
    horizontalAngle = 0.f;
    yawStep(position, yaw, pivot, distance, yawAxis);
}

// ---------------------------------------------------------------------------
RetailSceneCamera RetailSceneCamera::load(const V& objectPosition, const std::array<int32_t, 3>& words) {
    RetailSceneCamera camera;
    camera.position = objectPosition;
    camera.lookAt = {static_cast<float>(words[0]), static_cast<float>(words[1]), static_cast<float>(words[2])};
    return camera;
}

// ---------------------------------------------------------------------------
// getClickedTarget and Irrlicht 1.4.2 aabbox3d::intersectsWithLine.
namespace {
bool boxIntersects(const std::array<V, 2>& box, const V& middle, const V& vector, float half) {
    const V& m = box[0];
    const V& M = box[1];
    const float e0 = (M[0] - m[0]) * 0.5f;
    const float e1 = (M[1] - m[1]) * 0.5f;
    const float t0 = (M[0] + m[0]) * 0.5f - middle[0];
    const float t1 = (M[1] + m[1]) * 0.5f - middle[1];
    const double h = half;
    const float a0 = std::fabs(vector[0]), a1 = std::fabs(vector[1]), a2 = std::fabs(vector[2]);
    if (static_cast<double>(std::fabs(t0)) > static_cast<double>(e0) + h * static_cast<double>(a0))
        return false;
    if (static_cast<double>(std::fabs(t1)) > static_cast<double>(e1) + h * static_cast<double>(a1))
        return false;
    const float e2 = (M[2] - m[2]) * 0.5f;
    const float t2 = (M[2] + m[2]) * 0.5f - middle[2];
    if (static_cast<double>(std::fabs(t2)) > static_cast<double>(e2) + h * static_cast<double>(a2))
        return false;
    if (e1 * a2 + e2 * a1 < std::fabs(t1 * vector[2] - t2 * vector[1]))
        return false;
    if (e0 * a2 + e2 * a0 < std::fabs(t2 * vector[0] - t0 * vector[2]))
        return false;
    return !(a1 * e0 + e1 * a0 < std::fabs(t0 * vector[1] - t1 * vector[0]));
}
} // namespace

bool retailCameraBoxIntersectsLine(const std::array<V, 2>& box, const std::array<V, 2>& line) {
    const V& s = line[0];
    const V& e = line[1];
    const V middle{(s[0] + e[0]) * 0.5f, (s[1] + e[1]) * 0.5f, (s[2] + e[2]) * 0.5f};
    V vector{e[0] - s[0], e[1] - s[1], e[2] - s[2]};
    const float lengthSquared = (vector[0] * vector[0] + vector[1] * vector[1]) + vector[2] * vector[2];
    if (lengthSquared != 0.f) {
        const float inverse = 1.f / std::sqrt(lengthSquared);
        vector = {inverse * vector[0], inverse * vector[1], inverse * vector[2]};
    }
    const float x = s[0] - e[0], y = s[1] - e[1], z = s[2] - e[2];
    const float half = static_cast<float>(std::sqrt(static_cast<double>((x * x + y * y) + z * z))) * 0.5f;
    return boxIntersects(box, middle, vector, half);
}

RetailCameraObject retailCameraClickedTarget(const std::vector<RetailCameraClickCandidate>& candidates,
                                             const std::array<V, 2>& ray, bool primary, uint32_t playerFlags240) {
    for (const RetailCameraClickCandidate& c : candidates) {
        if (primary && c.type != 5)
            continue;
        if (!c.enabled || !c.sceneNodeVisible || !c.visibleOnScreen || !c.clickable || c.dead || !c.hasMesh)
            continue;
        float padding = squaredDistance(c.position, ray[0]) / 40000.f;
        if (c.type == 5 && (playerFlags240 & 0xfe))
            padding = padding + padding;
        const std::array<V, 2>& box = c.type == 3 ? c.transformedBox : c.box;
        const V& m = box[0];
        const V& M = box[1];
        const V center{(M[0] + m[0]) * 0.5f, (M[1] + m[1]) * 0.5f, (M[2] + m[2]) * 0.5f};
        const V lower = normalize({m[0] - center[0], m[1] - center[1], m[2] - center[2]});
        const V minimum{padding * lower[0] + m[0], padding * lower[1] + m[1], padding * lower[2] + m[2]};
        const V upper = normalize({M[0] - center[0], M[1] - center[1], M[2] - center[2]});
        const V maximum{M[0] + padding * upper[0], M[1] + padding * upper[1], M[2] + padding * upper[2]};
        if (retailCameraBoxIntersectsLine({minimum, maximum}, ray))
            return c.object;
    }
    return retailCameraNull;
}

// ---------------------------------------------------------------------------
// CameraManager
RetailCameraBase& RetailCameraManager::current() {
    switch (currentKind) {
    case RetailCameraKind::follow: return follow;
    case RetailCameraKind::lock: return lock;
    case RetailCameraKind::vehicle: return vehicle;
    case RetailCameraKind::scene: return activeScene;
    case RetailCameraKind::fps: return fps;
    }
    throw std::logic_error("camera kind");
}
const RetailCameraBase& RetailCameraManager::current() const {
    return const_cast<RetailCameraManager*>(this)->current();
}

void RetailCameraManager::currentInit(RetailCameraHost& host, int32_t flags) {
    switch (currentKind) {
    case RetailCameraKind::follow: follow.init(host, target, flags); break;
    case RetailCameraKind::lock: lock.init(host, target, flags); break;
    case RetailCameraKind::vehicle: vehicle.init(host, target, flags); break;
    case RetailCameraKind::scene: break;  // SceneCamera::init0x334ee5 is empty
    case RetailCameraKind::fps: fps.init(host, target, flags); break;
    }
}
void RetailCameraManager::currentUpdate(RetailCameraHost& host, float elapsed) {
    switch (currentKind) {
    case RetailCameraKind::follow: follow.update(host, elapsed); break;
    case RetailCameraKind::lock: lock.update(host, elapsed); break;
    case RetailCameraKind::vehicle: vehicle.update(host, elapsed); break;
    case RetailCameraKind::scene: break;  // SceneCamera::update0x334eed is empty
    case RetailCameraKind::fps: fps.update(host, node, elapsed); break;
    }
}
void RetailCameraManager::currentEnter(RetailCameraHost& host) {
    if (currentKind == RetailCameraKind::vehicle)
        vehicle.enter(host);
    else if (currentKind == RetailCameraKind::fps)
        fps.enter(host);  // the others use the empty Camera::enter0x331c69
}
void RetailCameraManager::currentExit(RetailCameraHost& host) {
    if (currentKind == RetailCameraKind::fps)
        fps.exit(host, node);  // the others use the empty Camera::exit0x331c6d
}

void RetailCameraManager::enterMode(RetailCameraHost& host, int32_t newMode, RetailCameraObject newTarget,
                                    float transition, int32_t flags) {
    dragging = false;
    released = false;
    mode = newMode;
    target = newTarget;
    touch = 0;
    const V from = current().position;
    const V fromLook = current().lookAt;
    currentExit(host);
    switch (mode) {
    case 0: currentKind = RetailCameraKind::follow; break;
    case 1: currentKind = RetailCameraKind::lock; break;
    case 2: currentKind = RetailCameraKind::vehicle; break;
    case 3:
        require(sceneCamera.has_value(), "CameraManager::enterMode0x3322bd mode 3 without a scene camera "
                                         "(original NULL dereference)");
        currentKind = RetailCameraKind::scene;
        activeScene = *sceneCamera;
        break;
    case 4: currentKind = RetailCameraKind::fps; break;
    default: break;
    }
    currentInit(host, flags);
    positionTransition.begin(from, current().position, transition);
    targetTransition.begin(fromLook, current().lookAt, transition);
}

void RetailCameraManager::bindFollowPhysics(std::shared_ptr<RetailFollowCameraPhysics> value) {
    require(value != nullptr, "CameraManager: FollowCamera +0x24 PhysicAttributes is required");
    require(follow.physics == nullptr, "CameraManager: FollowCamera +0x24 PhysicAttributes is already bound");
    follow.physics = std::move(value);
    // The ctor's FollowCamera(target 0) runs init(NULL): its owner NULL and resynchronize 0 are
    // the default-constructed follow words; its tail is this SetIsOnGround(0, false).
    follow.physics->setIsOnGround(false);
    if (follow.groundTailPending) {
        follow.physics->setIsOnGround(false);
        follow.groundTailPending = false;
    }
}

void RetailCameraManager::clean() {
    follow.physics.reset();      // ~FollowCamera: ~PhysicAttributes (the pool slot) first
    *this = RetailCameraManager(); // the next getInstance: CameraManager(50, 8000, fov, 0)
}

bool RetailCameraManager::updateTransition(RetailCameraHost& host, float elapsed) {
    if (!(positionTransition.progress >= 1.f && targetTransition.progress >= 1.f)) {
        positionTransition.update(elapsed);
        node.position = positionTransition.current;
        targetTransition.update(elapsed);
        node.target = targetTransition.current;
        return true;
    }
    currentEnter(host);
    return false;
}

void RetailCameraManager::update(RetailCameraHost& host, float dt) {
    float elapsed = dt * bitsToFloat(0x3a83126f);  // 0.001f
    if (updateTransition(host, elapsed))
        return;
    currentUpdate(host, elapsed);
    host.setListener(current().position, current().lookAt, {0.f, 0.f, 1.f});
    if (mode == 3)
        return;
    if ((dragging || released) && (mode == 0 || mode == 2)) {
        const V up{0.f, 0.f, 1.f};
        const V& look = current().lookAt;
        const V& eye = current().position;
        V side = normalize({look[0] - eye[0], look[1] - eye[1], 0.f});
        rotateXYBy(side, 90.0, {0.f, 0.f, 0.f});
        side = normalize(side);
        if (!dragging && released)
            elapsed = 0.f;
        if (currentKind == RetailCameraKind::follow) {
            const V pivot = host.position(target);
            const V p = host.position(target);
            const float distance = static_cast<float>(std::sqrt(static_cast<double>(squaredDistance(follow.position, p))));
            follow.updatePosition(elapsed, pivot, distance, up, side, 80.f, 45.f);
        }
        if (currentKind == RetailCameraKind::vehicle) {
            const V pivot = host.position(target);
            const V p = host.position(target);
            const float distance = static_cast<float>(std::sqrt(static_cast<double>(squaredDistance(vehicle.position, p))));
            vehicle.updatePosition(elapsed, pivot, distance, up);
        }
    }
    float shakeX = 0.f, shakeY = 0.f, shakeZ = 0.f;
    float timer = host.cameraShakeTimer();
    if (timer > 0.f) {
        timer = timer + elapsed * -1000.f;
        host.setCameraShakeTimer(timer);
        if (timer < 0.f) {
            timer = 0.f;
            host.setCameraShakeTimer(timer);
        }
        const float amount = 100.f * timer / 1000.f;
        const int32_t x = host.lrand48();
        const int32_t y = host.lrand48();
        const int32_t z = host.lrand48();
        shakeX = amount * (static_cast<float>(x % 100) / 100.f);
        shakeY = amount * (static_cast<float>(y % 100) / 100.f);
        shakeZ = amount * (static_cast<float>(z % 100) / 100.f);
    }
    const V& eye = current().position;
    node.position = {eye[0] + shakeX, eye[1] + shakeY, eye[2] + shakeZ};
    if (dragging || released) {
        if (currentKind == RetailCameraKind::follow)
            host.setCameraOffset(target, upCross(follow.getFacing(host)));
        released = false;
    }
    const V& look = current().lookAt;
    node.target = {look[0] + shakeX, look[1] + shakeY, look[2] + shakeZ};
}

void RetailCameraManager::goToSide(RetailCameraHost& host, bool left) {
    const V from = vehicle.position, fromLook = vehicle.lookAt;
    vehicle.goToSide(host, left);
    positionTransition.begin(from, vehicle.position, 0.3f);
    targetTransition.begin(fromLook, vehicle.lookAt, 0.3f);
}

void RetailCameraManager::goBehind(RetailCameraHost& host, RetailCameraObject object) {
    const V from = follow.position, fromLook = follow.lookAt;
    follow.goBehind(host, object);
    positionTransition.begin(from, follow.position, 0.3f);
    targetTransition.begin(fromLook, follow.lookAt, 0.3f);
}

void RetailCameraManager::updateUpVector(float angle) {
    const V& look = lookAt();
    const V& eye = position();
    const V direction = normalize({look[0] - eye[0], look[1] - eye[1], look[2] - eye[2]});
    node.up = rotate(angleAxis(angle, direction), {0.f, 0.f, 1.f});
}

void RetailCameraManager::setFov(int32_t degrees) { node.fov = static_cast<float>(degrees) * radiansPerDegree; }

int32_t RetailCameraManager::fov() const { return f2iz(node.fov * degreesPerRadian); }

void RetailCameraManager::processTouch(const RetailCameraTouchInput& input) {
    if (!touchScreenInputs || mode == 4 || input.menuConsumedCursors || input.inCinematic)
        return;
    if (!touch)
        touch = input.realTime;
    if (input.id != -1) {
        const int32_t horizontal = input.displacementX;
        const int32_t vertical = input.displacementY;
        if (!dragging) {
            dragging = true;
            dragX = 0;
            dragY = 0;
        }
        dragX += horizontal < 0 ? -horizontal : horizontal;
        dragY += vertical < 0 ? -vertical : vertical;
        if (currentKind == RetailCameraKind::follow)
            follow.updateAngles(2 * horizontal, vertical);
        if (currentKind == RetailCameraKind::vehicle)
            vehicle.updateAngles(horizontal, vertical);
    }
    if (input.touchPoint)
        touchPoint = {input.touchPoint->x, input.touchPoint->y};
    used = true;
}

RetailCameraReleaseAction RetailCameraManager::processTouchRelease(const RetailCameraReleaseInput& input) {
    if (!touchScreenInputs || input.menuConsumedCursors || input.inCinematic)
        return RetailCameraReleaseAction::ignored;
    RetailCameraReleaseAction action = RetailCameraReleaseAction::none;
    if (touch) {
        if (input.realTime - touch > 499u || dragX > 9 || dragY > 9) {
            released = true;
            dragging = false;
            action = RetailCameraReleaseAction::drag;
        } else {
            dragging = false;
            const uint32_t now = input.realTime;
            action = now - lastTapTime <= 499u ? RetailCameraReleaseAction::doubleTap : RetailCameraReleaseAction::tap;
            lastTapTime = now;
        }
        touch = 0;
    }
    used = false;
    return action;
}
