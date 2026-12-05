#pragma once

// OG-271: the original segment / ray queries over the native height map (retail_height.h) and the
// world's Box2D bodies (RetailPhysicsBodyData, retail_physics.h):
//
//   PhysicAttributes::IntersectSegmentWithHeightMap(start, end, point&, normal&) 0x31da29 and its
//   PhysicInfo walk 0x31b9a9            retailIntersectSegmentWithHeightMap
//   LevelObject::canSeeLevelObject 0x317381   retailLevelObjectCanSeeLevelObject
//   LevelObject::CastRay 0x3179d5             retailLevelObjectCastRay
//
// and the irr::core leaves the walk calls (template instances in the original):
//   triangle3d<float>::getIntersectionWithLimitedLine 0x319c61 -> getIntersectionWithLine 0x28057d
//   -> getIntersectionOfPlaneWithLine 0x280411 (getNormal 0x228c09, vector3d::normalize 0x20a2d1)
//   and isPointInside 0x2802d1 (isOnSameSide 0x280145); vector3d::isBetweenPoints 0x3198a9.
//
// Every float operation is single precision in the original order (the original's soft-float
// AEABI calls are correctly rounded IEEE operations); the two lengths of 0x31da29 are double sqrt of
// the float sums, rounded back to float.

#include "retail_height.h"

#include <array>
#include <cstdint>

class b2World;

// ---------------------------------------------------------------- irr::core leaves
// triangle3d<float>::getIntersectionWithLimitedLine(line3d(start, end), out) 0x319c61. `out` is
// written by getIntersectionOfPlaneWithLine whenever the line is not parallel to the triangle's
// plane, also when the point then lies outside the triangle or the segment (the original keeps it).
bool retailTriangleIntersectionWithLimitedLine(const std::array<RetailHeightPoint, 3> &triangle,
                                               const RetailHeightPoint &start, const RetailHeightPoint &end,
                                               RetailHeightPoint &out);
// triangle3d<float>::getIntersectionWithLine(linePoint, lineVect, out) 0x28057d:
// getIntersectionOfPlaneWithLine (out written unless the line is parallel to the plane) &&
// isPointInside(out). MeshCollision::checkCollision 0x318f01 (retail_mesh_collision.h) calls it.
bool retailTriangleIntersectionWithLine(const std::array<RetailHeightPoint, 3> &triangle,
                                        const RetailHeightPoint &linePoint, const RetailHeightPoint &lineVect,
                                        RetailHeightPoint &out);

// ---------------------------------------------------------------- the height map
// PhysicAttributes::IntersectSegmentWithHeightMap 0x31da29 over the controller's PhysicInfo[0]
// (slot 0) in its shared terrain context. Returns 1.0f without any side effect when slot 0 has no
// selected node (+4 NULL). Otherwise s_currentUsed += 4 (u16 wrap) and the 0x31b9a9 walk runs on a
// local PhysicInfo copy of slot 0 (buffer, node, index offset, vertices): it marks each triangle it
// enters in lane 7 ((word & 3) | s_currentUsed), tests the triangle against the segment when one
// of its vertices is above the plane through the segment (normal (start->end) x ((start->end) x Z))
// and otherwise follows the edge the end point lies beyond (the neighbour of lanes 0..2 / 3..5, or
// the triangle's overlap list) until the segment ends inside a triangle (1.0f). On a hit, `point`
// is the intersection, `normal` the normalized (v1 - v0) x (v2 - v1) face normal, and the result
// |point - start| / |end - start|. `point` may also change on a miss (see the irr leaf above).
// The controller's slot state is not modified. The walk is the original's tail recursion as a loop.
class RetailHeightRaycast {
  public:
    static float intersect(RetailHeightController &, const RetailHeightPoint &start, const RetailHeightPoint &end,
                           RetailHeightPoint &point, RetailHeightPoint &normal);
};

float retailIntersectSegmentWithHeightMap(RetailHeightController &, const RetailHeightPoint &start,
                                          const RetailHeightPoint &end, RetailHeightPoint &point,
                                          RetailHeightPoint &normal);

// ---------------------------------------------------------------- LevelObject rays
// A LevelObject identity as the ray code reads it. It is never dereferenced here: every read of an
// object is the host's (the production host, world_host_ai.h RetailWorldLevelObjectSight, answers
// with the canonical RetailLevelObject). NULL is the original NULL LevelObject*.
using RetailRayObject = const void *;
struct RetailPhysicsOwnerState;

// The owners canSeeLevelObject / CastRay read. Every read is live at its original call site.
class RetailRaycastHost {
  public:
    virtual ~RetailRaycastHost() = default;
    virtual b2World &world() = 0;                                 // PhysicAttributes::s_world
    virtual RetailHeightPoint position(RetailRayObject) = 0;      // vt+0x30 GetPosition
    virtual std::int32_t category(RetailRayObject) = 0;           // LevelObject::s_type[byte +0x24]
    // +0x18 PhysicAttributes: getIndex() + 1 is its controller's collision group; info[0] its slot 0.
    virtual RetailHeightController &physicAttributes(RetailRayObject) = 0;
    // The PhysicsBodyData::owner identity naming this object on its bodies (NULL: none can).
    virtual const RetailPhysicsOwnerState *ownerIdentity(RetailRayObject) = 0;
    // The LevelObject a non-NULL PhysicsBodyData::owner is.
    virtual RetailRayObject ownerObject(const RetailPhysicsOwnerState &) = 0;
    virtual RetailRayObject vehicleDriver(RetailRayObject vehicle) = 0; // Vehicle +0x2b8 (+696) getDriver
    virtual RetailRayObject player() = 0;        // PlayerTest::GetPlayer 0x300dc9 (+4), NULL without one
    // GetPlayer()->vt+0x1c PlayerTest::getVehicle 0x301231 (GetPlayer() is dereferenced: no Player throws).
    virtual RetailRayObject playerVehicle() = 0;
    virtual RetailRayObject lockTarget() = 0;    // Lock::getInstance 0x2fd1cd ->+4 target
};

// LevelObject::canSeeLevelObject(other, point&) 0x317381: b2World::Query of the XY box between the
// two positions (/100, a zero extent widened by 0.01), then for each shape (at most 100, NULL ends)
// the collision-group / sensor filter, the other Vehicle's driver and both objects' own bodies
// skipped, TestSegment(self -> other, 1.0): a hit on a body with a node or equal heights stops; a
// heightless hit stops when the segment height there (+75 for a pedestrian / the Player) lies in
// the body's [lower, upper], else the fraction is reset to 1. Then IntersectSegmentWithHeightMap
// from self to other (+100 for a Vehicle, +75 for a pedestrian / the Player) on self's
// PhysicAttributes; a body hit before the height-map hit sets `point` on the segment. True when
// neither hit (both fractions exactly 1).
bool retailLevelObjectCanSeeLevelObject(RetailRaycastHost &, RetailRayObject self, RetailRayObject other,
                                        RetailHeightPoint &point);

// LevelObject::CastRay(start, direction, point&, normal&, object&, detailed) 0x3179d5: Query of the
// box of start .. start + direction (/100, an axis within +-5 widened to start +-5), then for each
// shape: own bodies skipped; for the Player (or its Vehicle) the collision-group filter unless the
// body is the Lock target's; sensors skipped; TestSegment(1.0); a heightless body accepts when its
// heights are equal or the hit height is within them, a body with a node when the Player hits the
// Lock target or the hit height (+50 * normalized direction z for a pedestrian aimed down) is within
// the node's transformed box Z. The nearest accepted hit keeps its normal and owner (`object`).
// Then IntersectSegmentWithHeightMap(start, start + direction, point, normal) on self's
// PhysicAttributes: a nearer body hit replaces point (start + direction * fraction) and normal
// (body normal, z 0); otherwise `object` is NULL. True when neither hit.
// `detailed` with a body node of a non-pedestrian owner replaces the node box test by the node's
// mesh test (OG-352): RetailPhysicsNodeReads::castRayDetailedMesh(start, start + direction), the
// ISceneNode::getType vt+0xd4 mesh selection and MeshCollision 0x318eed / isRayCollideMesh 0x319119
// (retail_mesh_collision.h); false skips the body. A snapshot node (nodeBounds, the numerical
// fixture adapter) has no scene node to select a mesh from and throws.
bool retailLevelObjectCastRay(RetailRaycastHost &, RetailRayObject self, const RetailHeightPoint &start,
                              const RetailHeightPoint &direction, RetailHeightPoint &point,
                              RetailHeightPoint &normal, RetailRayObject &object, bool detailed);
