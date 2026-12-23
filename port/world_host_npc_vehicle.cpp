// OG-208 (HOST_INVENTORY.md K20): the production NPC / Character / combat seat views of a Vehicle.
// See world_host_npc_vehicle.h.
#include "world_host_npc_vehicle.h"

#include "retail_actor_scene.h"
#include "retail_vehicle.h"

#include <string>

namespace {
[[noreturn]] void reject(const std::string &what) { throw RetailWorldNpcVehicleError(what); }

// ISceneNode vt+0xb8 getAbsolutePosition of a door dummy: the cached absolute translation.
RetailActorHeadingPoint absolutePosition(const RetailActorSceneNode &node) {
    const auto &m = node.absolute();
    return {m[12], m[13], m[14]};
}
} // namespace

// ---------------------------------------------------------------- Vehicle::getCollisionRect 0x30ae3d
std::array<RetailActorHeadingPoint, 4> retailVehicleCollisionCorners(b2Body &body) {
    // 0x30ae5a..0x30af10: for (shape = body->m_shapeList (+0x64); shape; shape = shape->m_next (+8))
    // the four word pairs at +0x58 (b2PolygonShape::m_vertices) through m_xf, times 100.0f (0x42c80000), into one
    // stack array. The loop tests neither the type nor the vertex count, stores all eight words for every shape and
    // carries nothing else from one shape to the next, so only the last shape's corners survive. Vehicle::CreateBody
    // 0x30fac9 creates the hull first and CreateShape 0x3f0a11 prepends, so that shape is the hull; the shapes before
    // it (OG-681: the sensor and the two b2CircleShape caps, whose +0x58 words are not vertices) are overwritten and
    // are not read here.
    b2Shape *last = body.GetShapeList();
    if (!last)
        reject("Vehicle::getCollisionRect 0x30ae3d of a body without shapes copies an unwritten stack array.");
    while (last->GetNext())
        last = last->GetNext();
    if (last->GetType() != e_polygonShape)
        reject("Vehicle::getCollisionRect 0x30ae3d reads b2PolygonShape +0x58 vertices of a last body shape that is "
               "not a polygon.");
    const auto &polygon = *static_cast<const b2PolygonShape *>(last);
    if (polygon.GetVertexCount() < 4)
        reject("Vehicle::getCollisionRect 0x30ae3d reads four vertices of a polygon with fewer (unwritten "
               "m_vertices slots).");
    std::array<RetailActorHeadingPoint, 4> corners{};
    const b2XForm &xf = body.GetXForm();
    const b2Vec2 *v = polygon.GetVertices();
    for (std::size_t i = 0; i < 4; ++i) {
        const float x = v[i].x * xf.R.col1.x + v[i].y * xf.R.col2.x;
        const float y = v[i].x * xf.R.col1.y + v[i].y * xf.R.col2.y + xf.position.y;
        corners[i] = {(x + xf.position.x) * 100.0f, y * 100.0f, 0.0f}; // 0x30af12..: z 0 (0x30b124)
    }
    return corners;
}

void retailVehicleCollisionMargin(std::array<RetailActorHeadingPoint, 4> &c, const RetailActorHeadingPoint &right,
                                  const RetailActorHeadingPoint &front, float margin) {
    // 0x30af72..0x30b10e: f = (margin * front) * 3.0f (0x40400000), r = right * margin.
    const RetailActorHeadingPoint f{margin * front[0] * 3.0f, margin * front[1] * 3.0f, margin * front[2] * 3.0f};
    const RetailActorHeadingPoint r{right[0] * margin, right[1] * margin, right[2] * margin};
    for (std::size_t k = 0; k < 3; ++k) {
        c[0][k] = c[0][k] + f[k];
        c[0][k] = c[0][k] + r[k];
        c[1][k] = c[1][k] + f[k];
        c[1][k] = c[1][k] - r[k];
        c[2][k] = c[2][k] - f[k];
        c[2][k] = c[2][k] - r[k];
        c[3][k] = c[3][k] - f[k];
        c[3][k] = c[3][k] + r[k];
    }
}

// ---------------------------------------------------------------- Vehicle::getNearestDoorDummy 0x30b22d
RetailLevelObject *retailSeatVehicleObject(RetailCharacterVehicle *seat, RetailSpawnSeatVehicles &seats) {
    return seat ? &seats.vehicle(*seat) : nullptr;
}

RetailLevelObject *retailCharacterVehicleObject(RetailCharacter &character, RetailSpawnSeatVehicles &seats) {
    return retailSeatVehicleObject(character.getVehicle().get(), seats); // vt+0xbc: Character +188
}

std::uint32_t retailCharacterMovementFlags(RetailCharacter &character) {
    return character.movementState().movementFlags; // Character +236
}

bool retailVehicleNearestDoorIsLeft(const RetailActorHeadingPoint &left, const RetailActorHeadingPoint &right,
                                    const RetailActorHeadingPoint &point) {
    const float z = 0.0f; // 0x30b23e: the by-value argument's Z = 0 (0x30b30c)
    const float zz = z * z;
    const float lx = point[0] - left[0], ly = point[1] - left[1];
    const float dl = (lx * lx + ly * ly) + zz;
    const float rx = point[0] - right[0], ry = point[1] - right[1];
    const float dr = zz + (rx * rx + ry * ry);
    return dl < dr; // 0x30b2ea __aeabi_fcmplt
}

// ---------------------------------------------------------------- RetailWorldNpcVehicle
RetailWorldNpcVehicle::RetailWorldNpcVehicle(RetailVehicle &vehicle, std::weak_ptr<RetailLevelObject> owner)
    : target(vehicle), identity(std::move(owner)) {}

RetailVehicle &RetailWorldNpcVehicle::vehicle() {
    if (identity.expired())
        reject("K20 seat view of a Vehicle that was destroyed (the original Character +188 would read freed memory).");
    return target;
}

void RetailWorldNpcVehicle::setDriver(RetailCharacter *driver) { retailVehicleSetDriver(vehicle(), driver); }

// Vehicle::isLowVehicle 0x308ef1 / getSeatedAnimation 0x308f1d over the Load enterAnim word (+284, OG-252).
bool RetailWorldNpcVehicle::isLowVehicle() { return vehicle().isLowVehicle(); }

std::int32_t RetailWorldNpcVehicle::seatedAnimation() { return vehicle().getSeatedAnimation(); }

RetailWorldNpcVehicle::Point RetailWorldNpcVehicle::getPosition() { return vehicle().getPosition(); }
RetailWorldNpcVehicle::Point RetailWorldNpcVehicle::getRight() { return vehicle().getRight(); }
RetailWorldNpcVehicle::Point RetailWorldNpcVehicle::getFront() { return vehicle().getFront(); }

RetailSceneMatrix RetailWorldNpcVehicle::absoluteTransformation() {
    // sceneNode (+16) vt+0x38 getAbsoluteTransformation, no NULL check in the original.
    auto *scene = vehicle().sceneNode();
    if (!scene)
        reject("Vehicle sceneNode (+16) vt+0x38 getAbsoluteTransformation without a scene (original NULL call).");
    return scene->root().absolute();
}

RetailWorldNpcVehicle::Point RetailWorldNpcVehicle::leftDoorAbsolutePosition() { return doorAbsolutePosition(leftDoor()); }
RetailWorldNpcVehicle::Point RetailWorldNpcVehicle::rightDoorAbsolutePosition() {
    return doorAbsolutePosition(rightDoor());
}

bool RetailWorldNpcVehicle::isEnabled() { return vehicle().enabled(); } // LevelObject +4 & 1
bool RetailWorldNpcVehicle::explosionFlag() { return vehicle().state().explosionFlag != 0; }
bool RetailWorldNpcVehicle::explosionFinished() { return vehicle().state().explosionFinished; }
float RetailWorldNpcVehicle::getSpeed() { return vehicle().getSpeedKmh(); } // (speed / 1000) * 3600

const void *RetailWorldNpcVehicle::leftDoor() { return vehicle().pooledScene().leftDoor; }
const void *RetailWorldNpcVehicle::rightDoor() { return vehicle().pooledScene().rightDoor; }

RetailWorldNpcVehicle::Point RetailWorldNpcVehicle::doorAbsolutePosition(const void *door) {
    auto &v = vehicle();
    if (!door)
        reject("Vehicle door dummy vt+0xb8 getAbsolutePosition of a NULL door (original NULL call).");
    const auto &pooled = v.pooledScene();
    if (door != pooled.leftDoor && door != pooled.rightDoor)
        reject("Vehicle door dummy identity is not this Vehicle's +316 / +320 node.");
    return absolutePosition(*static_cast<const RetailActorSceneNode *>(door));
}

const void *RetailWorldNpcVehicle::nearestDoorDummy(const Point &point) {
    auto &v = vehicle();
    const auto &pooled = v.pooledScene();
    if (!pooled.leftDoor || !pooled.rightDoor)
        reject("Vehicle::getNearestDoorDummy 0x30b22d calls vt+0xb8 of both door dummies (+316 / +320); one is NULL "
               "(original NULL call).");
    const auto left = absolutePosition(*pooled.leftDoor);
    const auto right = absolutePosition(*pooled.rightDoor);
    return retailVehicleNearestDoorIsLeft(left, right, point) ? static_cast<const void *>(pooled.leftDoor)
                                                               : static_cast<const void *>(pooled.rightDoor);
}

std::array<RetailWorldNpcVehicle::Point, 4> RetailWorldNpcVehicle::collisionRect(float margin) {
    auto &v = vehicle();
    std::array<Point, 4> corners{}; // the caller pre-zeroes (0x2fde70)
    if (!v.enabled())
        return corners;
    if (!v.body())
        reject("Vehicle::getCollisionRect 0x30ae3d reads the body (+632) shape list without a body (original NULL "
               "dereference).");
    corners = retailVehicleCollisionCorners(*v.body());
    const auto right = v.getRight(); // 0x30af5c LevelObject::GetRight
    const auto front = v.getFront(); // 0x30af6e LevelObject::GetFront
    retailVehicleCollisionMargin(corners, right, front, margin);
    return corners;
}

RetailWorldNpcVehicle::Point RetailWorldNpcVehicle::wheelPosition(std::size_t wheel) {
    auto &v = vehicle();
    if (wheel >= 4)
        reject("Vehicle wheel position (+512 + 12 * wheel) beyond the four wheels.");
    return v.wheelPositions()[wheel];
}

// NPC::UpdateCarPosIfUnderWheel 0x2fe785's Vehicle +656 + 4 * wheel store (0x2fe824), the OG-252 setter.
void RetailWorldNpcVehicle::setWheelGroundHeight(std::size_t wheel, float z) {
    auto &v = vehicle();
    if (wheel >= 4)
        reject("Vehicle wheel ground height (+656 + 4 * wheel) beyond the four wheels.");
    v.setWheelGroundHeight(wheel, z);
}

RetailLevelObject &RetailWorldNpcVehicle::levelObject() { return vehicle(); }

bool RetailWorldNpcVehicle::immobilized() { return vehicle().state().immobilized; }

void RetailWorldNpcVehicle::mobilize() { vehicle().mobilize(); } // Vehicle::mobilize 0x30a3e5 (OG-252)

RetailCombatObject RetailWorldNpcVehicle::driver() {
    // Vehicle +696 holds the Character; the combat code compares its LevelObject identity.
    return const_cast<RetailLevelObject *>(vehicle().driverObject());
}

bool RetailWorldNpcVehicle::named() { return vehicle().name() != nullptr; } // LevelObject +28

// Character::switchMoveAnimation 0x2f69c2..0x2f69c8 (`ldr r3, [r0, #4]; orrs #0x80; str`): Vehicle +4 |= 0x80, the
// faithful LevelObject +4 store RetailLevelObject::storeFlags4 (no setFlags side effects).
void RetailWorldNpcVehicle::setFlags4Bit80() {
    auto &v = vehicle();
    v.storeFlags4(v.flags() | 0x80u);
}

void RetailWorldNpcVehicle::setAiTarget(RetailCombatObject value) { vehicle().setAiTarget(value); }
RetailCombatObject RetailWorldNpcVehicle::aiTarget() { return vehicle().aiTarget(); }
std::uint32_t &RetailWorldNpcVehicle::flags344() { return vehicle().aiFlags(); }

void RetailWorldNpcVehicle::copy188To776() {
    auto &v = vehicle();
    v.setAiSpeed(v.unknown188()); // +776 = +188 (the maxSpeed word Load stores)
}

RetailCombatObject RetailWorldNpcVehicle::object() { return &vehicle(); }

// ---------------------------------------------------------------- RetailWorldNpcVehicles
std::shared_ptr<RetailWorldNpcVehicle> RetailWorldNpcVehicles::seat(RetailVehicle &vehicle) {
    auto &holder = views.get(
        vehicle,
        [&] {
            auto made = std::make_unique<Holder>();
            made->view = std::make_shared<RetailWorldNpcVehicle>(vehicle, vehicle.weak_from_this());
            return made;
        },
        "K20 Vehicle seat");
    return holder.view;
}

std::shared_ptr<RetailNpcVehicle> RetailWorldNpcVehicles::npcVehicle(RetailVehicle &vehicle) { return seat(vehicle); }

RetailWorldNpcVehicle &RetailWorldNpcVehicles::own(RetailCharacterVehicle &seatView) {
    auto *view = dynamic_cast<RetailWorldNpcVehicle *>(&seatView);
    if (!view)
        reject("Character +188 seat that is not a K20 Vehicle seat view.");
    auto *holder = views.find(view->vehicle());
    if (!holder || holder->view.get() != view)
        reject("Character +188 seat view that this K20 owner does not hold.");
    return *view;
}

RetailVehicle &RetailWorldNpcVehicles::vehicle(RetailCharacterVehicle &seatView) { return own(seatView).vehicle(); }

RetailCombatSeatVehicle &RetailWorldNpcVehicles::combatSeat(RetailCharacterVehicle &seatView) { return own(seatView); }

std::shared_ptr<RetailNpcVehicle> RetailWorldNpcVehicles::vehicleOf(RetailCombatObject object) {
    if (!object)
        return nullptr;
    auto *vehicle = dynamic_cast<RetailVehicle *>(object);
    if (!vehicle)
        reject("NPC::goToVehicle's LevelObject identity is not a Vehicle.");
    return seat(*vehicle);
}
