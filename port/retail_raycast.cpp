#include "retail_raycast.h"

#include "retail_scene.h"

#include <cmath>
#include <stdexcept>
#include <string>

namespace {
using Point = RetailHeightPoint;
using Triangle = std::array<Point, 3>;

Point subtract(const Point &a, const Point &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float lengthSquared(const Point &v) { return (v[0] * v[0] + v[1] * v[1]) + v[2] * v[2]; }

// ---------------------------------------------------------------- irr::core::triangle3d<float>
// getNormal 0x228c09: a = B - A, c = C - A; (c.z * -a.y + a.z * c.y, c.x * -a.z + a.x * c.z,
// c.y * -a.x + a.y * c.x) (the products and sums in the original order).
Point triangleNormal(const Triangle &t) {
    const Point a = subtract(t[1], t[0]), c = subtract(t[2], t[0]);
    return {c[2] * (-a[1]) + a[2] * c[1], c[0] * (-a[2]) + a[0] * c[2], c[1] * (-a[0]) + a[1] * c[0]};
}

// isOnSameSide(p1, p2, a, b) 0x280145: (b - a) x (p1 - a) . (b - a) x (p2 - a) >= 0.
bool onSameSide(const Point &p1, const Point &p2, const Point &a, const Point &b) {
    const Point bm = subtract(b, a), q = subtract(p1, a), r = subtract(p2, a);
    const float nbx = -bm[0], nby = -bm[1], nbz = -bm[2];
    const float c1x = q[2] * nby + bm[2] * q[1];
    const float c1y = q[0] * nbz + bm[0] * q[2];
    const float c1z = q[1] * nbx + bm[1] * q[0];
    const float c2x = nby * r[2] + bm[2] * r[1];
    const float c2y = nbz * r[0] + bm[0] * r[2];
    const float c2z = nbx * r[1] + bm[1] * r[0];
    return (c1x * c2x + c1y * c2y) + c1z * c2z >= 0.f;
}

// isPointInside 0x2802d1.
bool pointInside(const Triangle &t, const Point &p) {
    return onSameSide(p, t[0], t[1], t[2]) && onSameSide(p, t[1], t[0], t[2]) && onSameSide(p, t[2], t[0], t[1]);
}

// getIntersectionOfPlaneWithLine 0x280411 (ROUNDING_ERROR_f32 1e-6f on |t2|).
bool planeWithLine(const Triangle &t, const Point &linePoint, const Point &lineVect, Point &out) {
    const Point n = retailSceneNormalizeVector(triangleNormal(t));
    const float t2 = (n[0] * lineVect[0] + n[1] * lineVect[1]) + n[2] * lineVect[2];
    if (std::fabs(t2) <= 0.000001f)
        return false;
    const float pointDot = (n[0] * linePoint[0] + n[1] * linePoint[1]) + n[2] * linePoint[2];
    const float d = (n[0] * t[0][0] + n[1] * t[0][1]) + n[2] * t[0][2];
    const float factor = -(pointDot - d) / t2;
    out = {linePoint[0] + lineVect[0] * factor, linePoint[1] + lineVect[1] * factor,
           linePoint[2] + lineVect[2] * factor};
    return true;
}

// vector3d<float>::isBetweenPoints(begin, end) 0x3198a9.
bool betweenPoints(const Point &p, const Point &begin, const Point &end) {
    const float f = lengthSquared(subtract(end, begin));
    return f >= lengthSquared(subtract(p, begin)) && f >= lengthSquared(subtract(p, end));
}

// ---------------------------------------------------------------- the height map walk
bool rejected(std::uint16_t word, std::uint16_t generation) {
    const auto classification = word & 3;
    return classification == 1 || classification == 2 || (word & 0xfffc) == generation;
}

[[noreturn]] void walkFault(const char *what) {
    throw std::out_of_range(std::string("PhysicAttributes::IntersectSegmentWithHeightMap 0x31b9a9: ") + what);
}

// The scalar tests of 0x31b9a9. `straddle` reads the walk level's entry vertices (the original's
// stack copies); the end-point edge tests read the PhysicInfo's current vertices (the original
// refreshes their stack slots from every overlap triangle it loads).
float straddle(const Point &start, const Point &end, const Point &p) {
    return (end[0] - start[0]) * (p[1] - start[1]) - (end[1] - start[1]) * (p[0] - start[0]);
}
float beyond(const Point &end, const Point &a, const Point &b) {
    return (end[1] - a[1]) * (b[0] - a[0]) - (end[0] - a[0]) * (b[1] - a[1]);
}

// The native PhysicsBodyData +4 node (a live node or the numerical snapshot).
bool hasNode(const RetailPhysicsBodyData &data) { return bool(data.liveNode) || bool(data.nodeBounds); }

// The node's vt+0x34 transformed bounding box Z (MinEdge.Z +8, MaxEdge.Z +0x14).
RetailPhysicsZBounds nodeBox(const RetailPhysicsBodyData &data) {
    if (data.liveNode)
        return data.liveNode->transformedBoundingBoxCm();
    return *data.nodeBounds;
}

const RetailPhysicsBodyData &requireData(const RetailPhysicsBodyData *data, const char *caller) {
    if (!data)
        throw std::logic_error(std::string(caller) +
                               ": a TestSegment hit on a body without PhysicsBodyData (the original reads its "
                               "+4 node through the NULL user data).");
    return *data;
}
} // namespace

bool retailTriangleIntersectionWithLimitedLine(const Triangle &triangle, const Point &start, const Point &end,
                                               Point &out) {
    // 0x319c61: getIntersectionWithLine(start, end - start, out) 0x28057d (plane, then isPointInside)
    // && out.isBetweenPoints(start, end).
    const Point vect = subtract(end, start);
    if (!planeWithLine(triangle, start, vect, out) || !pointInside(triangle, out))
        return false;
    return betweenPoints(out, start, end);
}

bool retailTriangleIntersectionWithLine(const Triangle &triangle, const Point &linePoint, const Point &lineVect,
                                        Point &out) {
    // 0x28057d: getIntersectionOfPlaneWithLine 0x280411 && isPointInside 0x2802d1.
    return planeWithLine(triangle, linePoint, lineVect, out) && pointInside(triangle, out);
}

float RetailHeightRaycast::intersect(RetailHeightController &controller, const Point &start, const Point &end,
                                     Point &point, Point &normal) {
    // 0x31da29: the plane through the segment, its normal (-dy * 0 + dz * -dx, dy * -dz + dx * 0,
    // -dx * -dx + dy * dy) normalized (vector3d::normalize 0x20a2d1), D = -(start . N).
    const float dx = end[0] - start[0], dy = end[1] - start[1], dz = end[2] - start[2];
    const float ndx = -dx, ndy = -dy, ndz = -dz;
    const Point planeNormal =
        retailSceneNormalizeVector({ndy * 0.f + dz * ndx, dy * ndz + dx * 0.f, ndx * ndx + dy * dy});
    const float planeD = -((start[0] * planeNormal[0] + start[1] * planeNormal[1]) + start[2] * planeNormal[2]);

    // The local PhysicInfo (PhysicInfo() 0x319dd1) takes slot 0's +0x00 buffer, +0x04 node, +0x08
    // index offset and +0x0c..+0x2c vertices (and +0x4c..+0x50, which the walk does not read).
    const auto &slot = controller.state(0);
    if (!slot.selectedNode)
        return 1.f;
    auto &terrain = controller.terrainContext();
    terrain.currentUsed = static_cast<std::uint16_t>(terrain.currentUsed + 4); // s_currentUsed += 4
    struct {
        CityNavigation::TriangleRef triangle;
        const RetailHeightSceneNode *node;
        Triangle vertices;
    } info{slot.triangle, slot.selectedNode, slot.vertices};

    const auto visit = [&](CityNavigation::TriangleRef ref) -> std::uint16_t & {
        if (ref.buffer >= terrain.visits.size() || ref.indexOffset / 3 >= terrain.visits[ref.buffer].size())
            walkFault("the lane-7 word of a triangle outside the navigation.");
        return terrain.visits[ref.buffer][ref.indexOffset / 3];
    };
    const auto lanes = [&](CityNavigation::TriangleRef ref) -> const CityNavigation::Buffer & {
        if (ref.buffer >= terrain.navigation.buffers.size() ||
            ref.indexOffset / 3 >= terrain.navigation.buffers[ref.buffer].overlaps.size())
            walkFault("the neighbour lanes of a triangle outside the navigation.");
        return terrain.navigation.buffers[ref.buffer];
    };
    const auto load = [&](const CityMesh &mesh, const Point &translation) {
        // mesh->getMeshBuffer(buffer)->getIndices() / vt+0x50 position of each corner + the level
        // entry node's absolute translation (RetailHeightTerrain::vertices, as loadGeometry).
        RetailHeightState geometry;
        geometry.triangle = info.triangle;
        terrain.loadGeometry(geometry, false, mesh, translation);
        info.vertices = geometry.vertices;
    };

    for (;;) {
        // Level entry: the node's absolute position (vt+0xb8), the entry vertices, the lane-7 mark.
        const Point translation = info.node->absoluteTranslationCm;
        const Triangle v = info.vertices;
        auto &mark = visit(info.triangle);
        mark = static_cast<std::uint16_t>((mark & 3) | terrain.currentUsed);

        // plane3d::classifyPointRelation: a vertex in front (distance > 1e-6) tests the triangle.
        const auto front = [&](const Point &p) {
            return ((p[0] * planeNormal[0] + p[1] * planeNormal[1]) + p[2] * planeNormal[2]) + planeD > 0.000001f;
        };
        if ((front(v[0]) || front(v[1]) || front(v[2])) &&
            retailTriangleIntersectionWithLimitedLine(v, start, end, point)) {
            const Point a = subtract(v[1], v[0]), b = subtract(v[2], v[1]);
            normal = retailSceneNormalizeVector(
                {a[2] * (-b[1]) + a[1] * b[2], a[0] * (-b[2]) + a[2] * b[0], a[1] * (-b[0]) + a[0] * b[1]});
            const float travelled = static_cast<float>(std::sqrt(static_cast<double>(lengthSquared(subtract(point, start)))));
            const float length = static_cast<float>(std::sqrt(static_cast<double>(lengthSquared(subtract(end, start)))));
            return travelled / length;
        }

        // Follow edge `edge` (lanes edge / edge + 3): the neighbour when it exists and is not
        // rejected (lane-7 class 1 / 2 or this generation), else the overlap list of the current
        // triangle, whose entries are written to the PhysicInfo before their own rejection test.
        const auto follow = [&](std::size_t edge) {
            const auto t = static_cast<std::size_t>(info.triangle.indexOffset / 3);
            const auto &source = lanes(info.triangle);
            const auto offset = source.neighbors[edge].at(t), buffer = source.neighbors[edge + 3].at(t);
            if (offset != UINT16_MAX && !rejected(visit({buffer, offset}), terrain.currentUsed)) {
                info.triangle = {buffer, offset};
                info.node = terrain.globalNode; // s_heightmap
                RetailHeightState geometry;    // the +0x30 normal / +0x3c marker the walk never reads
                geometry.triangle = info.triangle;
                terrain.loadGeometry(geometry, true, *terrain.globalNode->mesh, translation);
                info.vertices = geometry.vertices;
                return true;
            }
            for (const auto ref : source.overlaps.at(t)) {
                info.triangle = ref;
                if (rejected(visit(ref), terrain.currentUsed))
                    continue;
                if (!info.node->mesh)
                    walkFault("an overlap triangle of a node without a mesh.");
                load(*info.node->mesh, translation);
                const auto &c = info.vertices;
                if (retailHeightSegmentsIntersect(start, end, c[0], c[1]) ||
                    retailHeightSegmentsIntersect(start, end, c[1], c[2]) ||
                    retailHeightSegmentsIntersect(start, end, c[2], c[0]))
                    return true;
                if (beyond(end, c[0], c[1]) >= 0.f && beyond(end, c[1], c[2]) >= 0.f && beyond(end, c[2], c[0]) >= 0.f)
                    return true;
            }
            return false;
        };
        const float s0 = straddle(start, end, v[0]), s1 = straddle(start, end, v[1]);
        if (beyond(end, info.vertices[0], info.vertices[1]) < 0.f && s0 * s1 < 0.f && follow(0))
            continue;
        const float s2 = straddle(start, end, v[2]);
        if (beyond(end, info.vertices[1], info.vertices[2]) < 0.f && s1 * s2 < 0.f && follow(1))
            continue;
        if (beyond(end, info.vertices[2], info.vertices[0]) < 0.f && s2 * s0 < 0.f && follow(2))
            continue;
        return 1.f;
    }
}

float retailIntersectSegmentWithHeightMap(RetailHeightController &controller, const Point &start, const Point &end,
                                          Point &point, Point &normal) {
    return RetailHeightRaycast::intersect(controller, start, end, point, normal);
}

// ---------------------------------------------------------------- LevelObject rays
namespace {
// `owner == object` of the original LevelObject* compare: a NULL owner names only NULL.
bool names(RetailRaycastHost &host, const RetailPhysicsOwnerState *owner, RetailRayObject object) {
    if (!owner)
        return object == nullptr;
    return object && host.ownerIdentity(object) == owner;
}
} // namespace

bool retailLevelObjectCanSeeLevelObject(RetailRaycastHost &host, RetailRayObject self, RetailRayObject other,
                                        Point &point) {
    auto &world = host.world();
    b2Shape *shapes[100] = {};
    const Point selfPosition = host.position(self), otherPosition = host.position(other);
    b2AABB bounds;
    if (selfPosition[0] > otherPosition[0]) {
        bounds.lowerBound.x = otherPosition[0] / 100.f;
        bounds.upperBound.x = selfPosition[0] / 100.f;
    } else {
        bounds.lowerBound.x = selfPosition[0] / 100.f;
        bounds.upperBound.x = otherPosition[0] / 100.f;
    }
    if (selfPosition[1] > otherPosition[1]) {
        bounds.lowerBound.y = otherPosition[1] / 100.f;
        bounds.upperBound.y = selfPosition[1] / 100.f;
    } else {
        bounds.lowerBound.y = selfPosition[1] / 100.f;
        bounds.upperBound.y = otherPosition[1] / 100.f;
    }
    if (bounds.lowerBound.x == bounds.upperBound.x)
        bounds.upperBound.x += 0.01f;
    if (bounds.lowerBound.y == bounds.upperBound.y)
        bounds.upperBound.y += 0.01f;
    world.Query(bounds, shapes, 100);

    float fraction = 1.f;
    b2Vec2 normal;
    b2Segment segment;
    segment.p1.Set(selfPosition[0] / 100.f, selfPosition[1] / 100.f);
    segment.p2.Set(otherPosition[0] / 100.f, otherPosition[1] / 100.f);
    const auto pedestrianOrPlayer = [&](RetailRayObject object) {
        return host.category(object) == 5 || host.player() == object;
    };
    for (auto *shape : shapes) {
        if (!shape)
            break;
        const auto &filter = shape->GetFilterData();
        if ((!filter.categoryBits &&
             (filter.groupIndex != host.physicAttributes(self).groupIndex() || !filter.maskBits)) ||
            shape->IsSensor())
            continue;
        const auto *data = static_cast<const RetailPhysicsBodyData *>(shape->GetBody()->GetUserData());
        if (host.category(other) == 3) {
            // 0x317758: the driver compare reads PhysicsBodyData::owner without a NULL test.
            if (!data)
                throw std::logic_error("LevelObject::canSeeLevelObject 0x317381: a Vehicle's driver compare reads "
                                       "the owner of a body without PhysicsBodyData.");
            if (names(host, data->owner, host.vehicleDriver(other)))
                continue;
        }
        if (data && (names(host, data->owner, self) || names(host, data->owner, other)))
            continue;
        if (!shape->TestSegment(shape->GetBody()->GetXForm(), &fraction, &normal, segment, 1.f))
            continue;
        const auto &hit = requireData(data, "LevelObject::canSeeLevelObject 0x317381");
        if (hasNode(hit) || hit.heightsCm[0] == hit.heightsCm[1])
            break;
        float height = selfPosition[2] + (otherPosition[2] - selfPosition[2]) * fraction;
        if (pedestrianOrPlayer(self))
            height += 75.f;
        if (height < hit.heightsCm[0] || height > hit.heightsCm[1])
            fraction = 1.f;
        else
            break;
    }

    Point start = selfPosition, end = otherPosition, heightNormal{0.f, 0.f, 0.f};
    if (host.category(self) == 3)
        start[2] += 100.f;
    else if (pedestrianOrPlayer(self))
        start[2] += 75.f;
    if (host.category(other) == 3)
        end[2] += 100.f;
    else if (pedestrianOrPlayer(other))
        end[2] += 75.f;
    const float heightFraction =
        retailIntersectSegmentWithHeightMap(host.physicAttributes(self), start, end, point, heightNormal);
    if (heightFraction > fraction)
        point = {start[0] + fraction * (end[0] - start[0]), start[1] + fraction * (end[1] - start[1]),
                 start[2] + fraction * (end[2] - start[2])};
    return heightFraction == 1.f && fraction == 1.f;
}

bool retailLevelObjectCastRay(RetailRaycastHost &host, RetailRayObject self, const Point &start, const Point &direction,
                              Point &point, Point &normal, RetailRayObject &object, bool detailed) {
    auto &world = host.world();
    b2Shape *shapes[100] = {};
    b2AABB bounds;
    if (direction[0] < -5.f) {
        bounds.lowerBound.x = (direction[0] + start[0]) / 100.f;
        bounds.upperBound.x = start[0] / 100.f;
    } else if (direction[0] > 5.f) {
        bounds.lowerBound.x = start[0] / 100.f;
        bounds.upperBound.x = (start[0] + direction[0]) / 100.f;
    } else {
        bounds.lowerBound.x = (start[0] - 5.f) / 100.f;
        bounds.upperBound.x = (5.f + start[0]) / 100.f;
    }
    if (direction[1] < -5.f) {
        bounds.lowerBound.y = (direction[1] + start[1]) / 100.f;
        bounds.upperBound.y = start[1] / 100.f;
    } else if (direction[1] > 5.f) {
        bounds.lowerBound.y = start[1] / 100.f;
        bounds.upperBound.y = (start[1] + direction[1]) / 100.f;
    } else {
        bounds.lowerBound.y = (start[1] - 5.f) / 100.f;
        bounds.upperBound.y = (5.f + start[1]) / 100.f;
    }
    world.Query(bounds, shapes, 100);

    float fraction = 1.f, best = 1.f;
    b2Segment segment;
    segment.p1.Set(start[0] / 100.f, start[1] / 100.f);
    segment.p2.Set((start[0] + direction[0]) / 100.f, (start[1] + direction[1]) / 100.f);
    // The Player (GetPlayer() + 4) or the Player's Vehicle casting.
    bool playerSide = host.player() == self;
    if (!playerSide) {
        const auto vehicle = host.playerVehicle();
        playerSide = vehicle && vehicle == self;
    }
    b2Vec2 hitNormal{0.f, 0.f}, bestNormal{0.f, 0.f};
    for (auto *shape : shapes) {
        if (!shape)
            break;
        const auto *data = static_cast<const RetailPhysicsBodyData *>(shape->GetBody()->GetUserData());
        bool lockTarget = false;
        if (data) {
            if (names(host, data->owner, self))
                continue;
            lockTarget = names(host, data->owner, host.lockTarget());
        }
        if (playerSide && !lockTarget) {
            const auto &filter = shape->GetFilterData();
            if (!filter.categoryBits &&
                (filter.groupIndex != host.physicAttributes(self).groupIndex() || !filter.maskBits))
                continue;
        }
        if (shape->IsSensor())
            continue;
        if (!shape->TestSegment(shape->GetBody()->GetXForm(), &fraction, &hitNormal, segment, 1.f))
            continue;
        const auto &hit = requireData(data, "LevelObject::CastRay 0x3179d5");
        if (!hasNode(hit)) {
            if (hit.heightsCm[0] != hit.heightsCm[1]) {
                const float z = fraction * direction[2] + start[2];
                if (hit.heightsCm[0] > z || hit.heightsCm[1] < z)
                    continue;
            }
        } else {
            const auto ownerCategory = [&] {
                if (!hit.owner)
                    throw std::logic_error("LevelObject::CastRay 0x3179d5: a body with a node and no owner (the "
                                           "original reads s_type of the NULL owner).");
                return host.category(host.ownerObject(*hit.owner));
            };
            if (detailed && ownerCategory() != 5) {
                // 0x317c6e..0x317f4a: line3d(start, start + direction), the node's getType vt+0xd4
                // mesh selection and MeshCollision(mesh, node).isRayCollideMesh 0x319119. A hit the
                // mesh test accepts skips the node box test.
                if (!hit.liveNode)
                    throw std::logic_error("LevelObject::CastRay 0x3179d5 detailed: a snapshot node box (the "
                                           "numerical fixture adapter) has no scene node for the getType "
                                           "vt+0xd4 mesh selection / MeshCollision::isRayCollideMesh 0x319119.");
                const Point end{start[0] + direction[0], start[1] + direction[1], start[2] + direction[2]};
                if (!hit.liveNode->castRayDetailedMesh(start, end))
                    continue;
            } else if (!(playerSide && lockTarget)) {
                const auto box = nodeBox(hit);
                float z = fraction * direction[2] + start[2];
                if (ownerCategory() == 5 && direction[2] < 0.f)
                    z = z + retailSceneNormalizeVector(direction)[2] * 50.f;
                if (z < box.lowerCm || z > box.upperCm)
                    continue;
            }
        }
        if (best > fraction) {
            bestNormal = hitNormal;
            object = hit.owner ? host.ownerObject(*hit.owner) : nullptr;
            best = fraction;
        }
    }

    const Point end{start[0] + direction[0], start[1] + direction[1], start[2] + direction[2]};
    const float heightFraction =
        retailIntersectSegmentWithHeightMap(host.physicAttributes(self), start, end, point, normal);
    if (best < heightFraction) {
        point = {best * direction[0] + start[0], best * direction[1] + start[1], best * direction[2] + start[2]};
        normal = {bestNormal.x, bestNormal.y, 0.f};
    } else {
        object = nullptr;
    }
    return heightFraction == 1.f && best == 1.f;
}
