#include "retail_spawn_point.h"

#include "retail_character.h"
#include "retail_vehicle.h"

#include <cmath>
#include <stdexcept>

namespace {
using Vec = RetailSpawnVector;

bool isCopMetatype(std::int32_t metatype) { return metatype == 48 || metatype == 161 || metatype == 38; }
bool isCop(RetailLevelObject &object) {
    // The original calls GetMetatype once per comparison (0x30679a, 0x3065c2).
    return object.metatype() == 48 || object.metatype() == 161 || object.metatype() == 38;
}
RetailLevelObject &levelObject(RetailGameObjectListEntity &entity) {
    auto *object = dynamic_cast<RetailLevelObject *>(&entity);
    if (!object)
        throw std::logic_error("GameObjectManager list entry is not a LevelObject.");
    return *object;
}
// center = (position + direction * distance) + offset, one float op at a time.
Vec project(const Vec &position, const Vec &direction, float distance, const Vec &offset) {
    Vec out;
    for (std::size_t i = 0; i < 3; ++i) {
        const float scaled = direction[i] * distance;
        const float moved = position[i] + scaled;
        out[i] = moved + offset[i];
    }
    return out;
}
Vec project(const Vec &position, const Vec &direction, float distance) {
    Vec out;
    for (std::size_t i = 0; i < 3; ++i) {
        const float scaled = direction[i] * distance;
        out[i] = position[i] + scaled;
    }
    return out;
}
} // namespace

// ---------------------------------------------------------------- Randomizer
std::int32_t RetailIrrlichtRandomizer::rand() {
    // seed = 40692 * (seed % 52774) - 3791 * (seed / 52774); negative + 0x7fffff07.
    // __aeabi_idivmod / __aeabi_idiv are C truncating division, as here.
    const std::int64_t remainder = seed % 52774, quotient = seed / 52774;
    std::int64_t next = 40692 * remainder - 3791 * quotient;
    if (next < 0)
        next += 2147483399;
    seed = static_cast<std::int32_t>(next);
    return seed;
}

// ---------------------------------------------------------------- SpawnPoint
RetailSpawnPoint::RetailSpawnPoint(RetailSpawnPointSystem &owner) : system(owner) {}

void RetailSpawnPoint::resetSpawnTime(std::int32_t minimum, std::int32_t maximum) {
    const std::int32_t range = maximum - minimum;
    if (range == 0)
        throw std::logic_error("SpawnPoint::resetSpawnTime with an empty range (original divides by zero).");
    const std::int32_t random = system.random.rand();
    // strh of minimum + rand % range.
    timer = static_cast<std::int16_t>(static_cast<std::uint16_t>(minimum + random % range));
}

void RetailSpawnPoint::setRotation(const Vec &degrees) {
    // quaternion(degrees * 0.017453292f) 0x3c8efa35, i.e. quaternion::set 0x2185c9.
    constexpr float radians = 0.017453292f;
    rotationValue = retailSceneEulerQuaternion(radians * degrees[0], radians * degrees[1], radians * degrees[2]);
}

void RetailSpawnPoint::load(const RetailSpawnPointRecord &data) {
    // position = (float)int words, then the (float)int rotation through SetRotation.
    positionValue = data.basic.position;
    setRotation(data.basic.rotation);
    material = static_cast<std::uint16_t>(data.unknown72);
    triangle = static_cast<std::uint16_t>(data.unknown88);
    if (material > 59999)
        triangle = material = 0;
    auto &s = system;
    if (!s.allocated) {
        // new u8[256], new u8*[256], new SpawnConstants*[256]; counts and
        // metatype pointers are zeroed, the constants pointers are not.
        s.allocated = true;
        s.counts.fill(0);
        for (auto &entry : s.metatypes)
            entry.clear();
        s.spawnConstant.fill(nullptr);
    }
    const RetailSpawnConstants *constants;
    switch (data.unknown84) {
    case 11: constants = &retailSpawnParkedCarConstants; break;
    case 16: constants = &retailSpawnPrisonerConstants; break;
    case 3: constants = &retailSpawnCarConstants; break;
    default: constants = &retailSpawnCivilianConstants; break;
    }
    // GameObjectManager::GetMetatypeFromName 0x315a41, stored as a byte.
    group = static_cast<std::uint8_t>(s.gom.world().metatypes.find(data.basic.name));
    if (!s.counts[group]) {
        const auto count = static_cast<std::uint8_t>(data.values.size()); // strb of the int count
        s.counts[group] = count;
        auto &values = s.metatypes[group];
        values.assign(count, 0);
        s.spawnConstant[group] = constants;
        for (std::size_t i = 0; i < count; ++i)
            values[i] = static_cast<std::uint8_t>(data.values[i]);
    }
    const auto &selected = s.constants(group);
    resetSpawnTime(selected.retryMin, selected.retryMax);
    // delete[] sceneName, name, nodeName, values: the record is the caller's.
    s.list.push_back(this); // add(this) 0x3063a1
}

const Vec &RetailSpawnPoint::innerSpawnCenter() const {
    const auto type = system.constants(group).type;
    if (type == 3)
        return system.center.innerCar;
    if (type == 11)
        return system.center.innerParkedCar;
    return system.center.innerCivilian;
}

const Vec &RetailSpawnPoint::outerSpawnCenter() const {
    const auto type = system.constants(group).type;
    if (type == 3)
        return system.center.outerCar;
    if (type == 11)
        return system.center.outerParkedCar;
    return system.center.outerCivilian;
}

bool RetailSpawnPoint::hasCloseNeighbors() const {
    const auto &tables = system.gom.world().tables;
    for (auto *entry = system.gom.lists().first(0); entry; entry = entry->next()) {
        auto &object = levelObject(*entry);
        if (tables.category[object.cachedMetatype()] == 6) // s_type[byte 36]
            continue;
        if (!(object.flags() & 1))
            continue;
        const auto location = object.getPosition(); // vt+0x30
        const float dx = location[0] - positionValue[0];
        const float dy = location[1] - positionValue[1];
        const float xx = dx * dx, yy = dy * dy;
        const float planar = xx + yy;
        if (planar + 0.0f < 1000000.0f) // Z is zeroed: + 0*0
            return true;
    }
    return false;
}

bool RetailSpawnPoint::canSpawn() const {
    auto &s = system;
    const auto &first = s.constants(group);
    const auto &lists = s.gom.lists();
    if (lists.typeCount(first.type) >= first.unknown4)
        return false;
    if (lists.typeCount(3) + lists.typeCount(11) + lists.typeCount(5) + lists.typeCount(16) > 5)
        return false;
    const Vec origin = positionValue;
    if (std::fabs(innerSpawnCenter()[2] - origin[2]) >= 300.0f)
        return false;
    const auto &inner = innerSpawnCenter();
    const float ix = inner[0] - origin[0], iy = inner[1] - origin[1], iz = inner[2] - origin[2];
    const float ixx = ix * ix, iyy = iy * iy;
    const float innerPlanar = ixx + iyy;
    const float izz = iz * iz;
    const float innerDistance = innerPlanar + izz;
    const auto &outer = outerSpawnCenter();
    const float ox = outer[0] - origin[0], oy = outer[1] - origin[1];
    const auto &constants = s.constants(group);
    if (!(innerDistance >= static_cast<float>(constants.unknown24)))
        return false;
    const float oz = outer[2] - origin[2];
    const float oxx = ox * ox, oyy = oy * oy;
    const float outerPlanar = oxx + oyy;
    const float ozz = oz * oz;
    const float outerDistance = outerPlanar + ozz;
    if (!(outerDistance <= static_cast<float>(constants.unknown32)))
        return false;
    if (constants.type != 11 && constants.type != 3)
        return true;
    if (hasCloseNeighbors())
        return false;
    if (s.constants(group).type != 3)
        return true;
    // PhysicAttributes::s_neighborsWrongWay[materialId][(u16)(triangleId / 3)].
    const auto &buffers = s.navigation.buffers;
    if (material >= buffers.size() || triangle / 3u >= buffers[material].roadFlags.size())
        throw std::out_of_range("SpawnPoint road flags outside s_neighborsWrongWay (original reads unchecked).");
    const std::uint32_t lanes = (buffers[material].roadFlags[triangle / 3u] >> 6) & 3u;
    float distance = 20.0f;
    if (lanes)
        distance = static_cast<float>(static_cast<std::int32_t>(lanes)) * 20.0f;
    RetailSpawnPointActor *target = s.host.playerVehicle();
    target = target ? s.host.playerVehicle() : &s.host.player();
    const auto facing = retailSceneNormalizeVector(retailVehicleRotate(rotationValue, {0.0f, -1.0f, 0.0f}));
    const float dx = distance * facing[0];
    const float dy = distance * facing[1];
    const float fz = facing[2];
    const auto front = retailSceneNormalizeVector(target->getFront());
    const float speed = target->getSpeed();
    const float vx = speed * front[0];
    const float vy = speed * front[1];
    const float frontZ = front[2];
    const float rx = dx - vx;
    const float ry = dy - vy;
    const auto where = target->getPosition();
    const float px = positionValue[0] - where[0];
    const float py = positionValue[1] - where[1];
    const float a = rx * px, b = ry * py;
    const float planar = a + b;
    const float dz = fz * distance, vz = speed * frontZ;
    const float rz = dz - vz;
    const float pz = positionValue[2] - where[2];
    const float c = rz * pz;
    const float alignment = planar + c;
    return alignment <= 0.0f;
}

void RetailSpawnPoint::spawn() {
    auto &s = system;
    const std::int32_t random = s.random.rand();
    const auto count = s.counts[group];
    if (!count)
        throw std::logic_error("SpawnPoint::spawn with an empty metatype group (original divides by zero).");
    std::int32_t metatype = s.metatypes[group].at(static_cast<std::size_t>(random % count));
    const std::int32_t spawnedCops = s.cops;
    if (spawnedCops < s.host.wantedCopLimit()) {
        if (random & 1) {
            const auto type = s.constants(group).type;
            if (type == 5)
                metatype = s.host.playerWord428() == 0 ? 48 : 161;
            else if (type == 3)
                metatype = 38;
        }
    } else if (isCopMetatype(metatype)) {
        return;
    }
    RetailLevelObject *object = s.getSpawnObject(metatype);
    if (!object)
        return;
    s.gom.lists().addGameObjectOfType(s.constants(group).type);
    object->setSpawnType(s.constants(group).type); // vt+0x20
    object->onSpawn();                             // vt+0x18
    const RetailSceneQuaternion orientation = rotationValue;
    object->setRotation(orientation);              // vt+0x48
    Vec spawnPosition = positionValue;
    object->setPosition(spawnPosition);            // vt+0x40
    s.host.physicInit(*object, material, triangle, object->getPosition());
    spawnPosition[2] = s.host.physicHeight(*object, spawnPosition);
    object->setPosition(spawnPosition);
    const auto category = s.gom.world().tables.category[object->cachedMetatype()];
    if (category == 3) {
        s.host.vehicleNodeRotation(*object, orientation);
        s.host.vehicleNodePosition(*object, object->getPosition());
        if (s.constants(group).type != 11) {
            s.host.vehicleSetSpeed(*object);
            s.host.addVehicleAI(*object);
        }
    } else if (category == 5) {
        s.host.addNpcAI(*object);
    }
    object->metatype();
    s.host.releaseName(*object);
}

void RetailSpawnPoint::update(std::int32_t elapsed) {
    if (timer > 0) {
        timer = static_cast<std::int16_t>(
            static_cast<std::uint16_t>(static_cast<std::uint32_t>(static_cast<std::uint16_t>(timer)) -
                                       static_cast<std::uint32_t>(elapsed)));
        return;
    }
    if (!canSpawn()) {
        const auto &constants = system.constants(group);
        resetSpawnTime(constants.retryMin, constants.retryMax);
        return;
    }
    spawn();
    const auto &constants = system.constants(group);
    resetSpawnTime(constants.respawnMin, constants.respawnMax);
}

// ---------------------------------------------------------------- statics
RetailSpawnPointSystem::RetailSpawnPointSystem(RetailGameObjectManager &manager, RetailSpawnPointHost &spawnHost,
                                               RetailIrrlichtRandomizer &randomizer, const CityNavigation &roads)
    : gom(manager), host(spawnHost), random(randomizer), navigation(roads) {}

RetailSpawnPointSystem::~RetailSpawnPointSystem() = default;

RetailSpawnPoint &RetailSpawnPointSystem::create(const RetailSpawnPointRecord &record) {
    auto point = std::make_unique<RetailSpawnPoint>(*this);
    point->load(record);
    points.push_back(std::move(point));
    return *points.back();
}

const RetailSpawnConstants &RetailSpawnPointSystem::constants(std::uint8_t group) const {
    const auto *value = allocated ? spawnConstant[group] : nullptr;
    if (!value)
        throw std::logic_error("SpawnPoint group without s_metatypesSpawnCst (original reads uninitialized).");
    return *value;
}

std::uint8_t RetailSpawnPointSystem::metatypesCount(std::uint8_t group) const { return allocated ? counts[group] : 0; }
const std::vector<std::uint8_t> &RetailSpawnPointSystem::spawnMetatypes(std::uint8_t group) const {
    return metatypes[group];
}
const RetailSpawnConstants *RetailSpawnPointSystem::spawnConstants(std::uint8_t group) const {
    return allocated ? spawnConstant[group] : nullptr;
}

void RetailSpawnPointSystem::createAllSpawnInstances() {
    std::array<std::int32_t, poolSize> needed{};
    for (auto *point : list) {
        const auto group = point->spawnGroup();
        const auto count = counts[group];
        for (std::size_t i = 0; i < count; ++i) {
            const auto metatype = metatypes[group][i];
            const std::int32_t copies = isCopMetatype(metatype) ? 3 : 1;
            if (needed[metatype] < copies)
                needed[metatype] = copies;
        }
    }
    needed[161] = 3;
    std::size_t slot = 0;
    for (std::int32_t metatype = 0; metatype < static_cast<std::int32_t>(poolSize); ++metatype) {
        for (std::int32_t i = 0; i < needed[static_cast<std::size_t>(metatype)]; ++i) {
            if (slot >= poolSize)
                throw std::length_error("CreateAllSpawnInstances overflows s_spawnPool (original writes past it).");
            RetailLevelObject &object = gom.createGameObjectFromMetatype(metatype);
            pool[slot] = &object;
            object.metatype();
            host.releaseName(object);
            if (auto *character = dynamic_cast<RetailCharacter *>(&object))
                character->clean(); // vt+0x80
            else
                host.clean(object);
            ++slot;
        }
    }
    list.clear(); // The list nodes are deleted; the SpawnPoints are not.
}

void RetailSpawnPointSystem::clearAllSpawnInstances() {
    for (auto &slot : pool) {
        if (slot) {
            gom.preflightDestroy(*slot);
            gom.destroy(*slot); // delete *slot (virtual D0)
        }
        slot = nullptr;
    }
    // s_spawnMetatypes entries and arrays, s_metatypesCount, s_metatypesSpawnCst.
    allocated = false;
    counts.fill(0);
    for (auto &entry : metatypes)
        entry.clear();
    spawnConstant.fill(nullptr);
}

void RetailSpawnPointSystem::updateSpawnCenters() {
    const Vec position = host.cameraPosition();
    const Vec target = host.cameraTarget();
    Vec direction{target[0] - position[0], target[1] - position[1], target[2] - position[2]};
    direction = retailSceneNormalizeVector(direction);
    Vec offset{0.0f, 0.0f, 0.0f};
    if (auto *vehicle = host.playerVehicle(); vehicle && vehicle->getSpeed() >= 100.0f)
        offset = {direction[0] * 1000.0f, direction[1] * 1000.0f, direction[2] * 1000.0f};
    center.innerCar = project(position, direction, 3039.0f, offset);
    center.outerCar = project(position, direction, 3900.0f, offset);
    center.innerParkedCar = project(position, direction, 1500.0f, offset);
    center.outerParkedCar = project(position, direction, 3000.0f, offset);
    center.innerCivilian = project(position, direction, 1000.0f);
    center.outerCivilian = project(position, direction, 1700.0f);
    auto *current = host.playerVehicle();
    const float height = current ? current->getPosition()[2] : host.player().getPosition()[2];
    for (auto *value : {&center.innerCar, &center.outerCar, &center.innerParkedCar, &center.outerParkedCar,
                        &center.innerCivilian, &center.outerCivilian})
        (*value)[2] = height;
}

RetailLevelObject *RetailSpawnPointSystem::getSpawnObject(std::int32_t metatype) {
    for (auto &slot : pool) {
        if (slot && slot->metatype() == metatype) {
            RetailLevelObject *object = slot;
            slot = nullptr;
            if (isCop(*object))
                ++cops; // byte
            gom.lists().add(*object, object->listSelector()); // GOM::Add(object, +40)
            return object;
        }
    }
    return nullptr;
}

void RetailSpawnPointSystem::releaseSpawnObject(RetailLevelObject &object) {
    gom.lists().removeGameObjectOfType(object.getSpawnType()); // vt+0x24
    for (auto &slot : pool) {
        if (!slot) {
            slot = &object;
            if (isCop(object) && cops)
                --cops;
            return;
        }
    }
}
