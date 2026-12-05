#pragma once

// OG-352: the original MeshCollision family (MeshCollision.cpp) and the ray / mesh test that
// LevelObject::CastRay 0x3179d5 runs on a body node in its `detailed` mode:
//
//   MeshCollision::MeshCollision(const IMesh*, const ISceneNode*) 0x318eed   RetailMeshCollision ctor
//   MeshCollision::checkCollision(const triangle3d&, const line3d&) 0x318f01  checkCollision
//   MeshCollision::isRayCollideMesh(const line3d&) 0x319119                   isRayCollideMesh
//
// and the irr::core leaf the ray test calls through the GOT:
//   CMatrix4<float>::getInverse(CMatrix4&) 0x1c8fcd                           retailMatrixInverse
//
// The CastRay 0x3179d5 mesh selection over a native scene node (ISceneNode::getType vt+0xd4 and the
// node's getMesh) is retailActorNodeCastRayMesh below.
//
// Every float operation is single precision in the original order (the original's soft-float AEABI
// calls are correctly rounded IEEE operations); retail_mesh_collision_original.inc replays the
// original execution (port/build/reviews/OG-352/og352_oracle.py).

#include "retail_height.h"
#include "retail_scene.h"

#include <array>
#include <cstddef>
#include <cstdint>

class RetailActorSceneNode;

// CMatrix4<float>::getInverse 0x1c8fcd. `definitelyIdentity` is the matrix's +0x40 byte: set, `out`
// becomes a copy (all 0x41 bytes, the byte included) and the result is true. Otherwise the twelve
// 2x2 minors and the determinant in the original order; |det| <= 1e-6f (the sign bit cleared, then
// __aeabi_fcmple, so a NaN determinant continues) returns false with `out` untouched. Otherwise
// each unscaled cofactor times (1.0f / det), and out's byte becomes the source's (false).
bool retailMatrixInverse(const RetailSceneMatrix &m, bool definitelyIdentity, RetailSceneMatrix &out,
                         bool &outDefinitelyIdentity);

// irr::video::S3DVertexComponentArrays position component as its two getPositionAccessor
// overloads read it (+0 type, +4 stride, +8 pointer; +0x78..+0x80 scale, +0x84..+0x8c bias).
// `data` NULL is the original NULL array pointer; `size` bounds every native read.
struct RetailMeshCollisionPositions {
    std::uint32_t type = 6; // 6 float (accessor 0x1c7d20), 2 signed short (accessor 0x1c7e48)
    const std::uint8_t *data = nullptr;
    std::uint32_t stride = 12;
    std::size_t size = 0;
    std::array<float, 3> scale{1.f, 1.f, 1.f};
    std::array<float, 3> bias{0.f, 0.f, 0.f};
};

// One irr::scene::IMeshBuffer as isRayCollideMesh reads it, every read at its original call site.
class RetailMeshCollisionBuffer {
  public:
    virtual ~RetailMeshCollisionBuffer() = default;
    virtual const std::uint16_t *indices() const = 0;  // vt+0x34 getIndices
    virtual std::uint32_t indexCount() const = 0;      // vt+0x3c getIndexCount
    virtual std::uint32_t vertexType() const = 0;      // vt+0x18 getVertexType
    // vt+0x4c getPosition(index), read for a vertex type other than 3.
    virtual RetailHeightPoint position(std::uint16_t index) const = 0;
    // vt+0x1c getVertices() of vertex type 3 (S3DVertexComponentArrays), its position component.
    virtual RetailMeshCollisionPositions positions() const = 0;
};

// irr::scene::IMesh: vt+0 getMeshBufferCount, vt+4 getMeshBuffer(i).
class RetailMeshCollisionMesh {
  public:
    virtual ~RetailMeshCollisionMesh() = default;
    virtual std::uint32_t bufferCount() const = 0;
    virtual const RetailMeshCollisionBuffer &buffer(std::uint32_t) const = 0;
};

// The ISceneNode reads: vt+0x38 getAbsoluteTransformation (the matrix and its +0x40 byte).
class RetailMeshCollisionNode {
  public:
    virtual ~RetailMeshCollisionNode() = default;
    virtual const RetailSceneMatrix &absoluteTransformation() const = 0;
    virtual bool absoluteDefinitelyIdentity() const = 0;
};

// The original 48-byte object: +0 node, +4 mesh, +8..+0x1c the segment's local box (lowerX, upperX,
// lowerY, upperY, lowerZ, upperZ), +0x20 squared length, +0x24 unit direction. The constructor
// zeroes only the direction; the box and length are read uninitialized until isRayCollideMesh
// writes them, so checkCollision before the first isRayCollideMesh throws here.
class RetailMeshCollision {
  public:
    using Point = RetailHeightPoint;
    using Triangle = std::array<Point, 3>;
    // MeshCollision::MeshCollision 0x318eed. Both are borrowed for the object's lifetime.
    RetailMeshCollision(const RetailMeshCollisionMesh &mesh, const RetailMeshCollisionNode &node);

    // MeshCollision::checkCollision 0x318f01: the triangle is rejected when all three of its points
    // lie beyond one face of the box (lower > p, then upper < p, per axis X, Y, Z); otherwise
    // triangle3d::getIntersectionWithLine(line.start, direction, out) 0x28057d (out starts at
    // (0, 0, 0)), then true when |out - line.start|^2 < length^2 and |out - line.end|^2 < length^2.
    bool checkCollision(const Triangle &triangle, const Point &lineStart, const Point &lineEnd) const;

    // MeshCollision::isRayCollideMesh 0x319119: the node's absolute transformation inverted into an
    // identity matrix (getInverse's false result keeps the identity), both segment ends transformed
    // (transformVect: x*M0 + y*M4 + z*M8 + M12 ...), the box (min_ / max_ as a < b ? a : b and
    // a < b ? b : a), the direction normalize(end - start) (0x20a2d1), the squared length
    // |start - end|^2. Then each buffer: indexCount, indices and vertexType; triangles
    // (i + 2, i + 1, i) for i = 0, 3, ... while i != ((count - 1) / 3 + 1) * 3 (none when count is
    // 0). Vertex type 3 reads the float position accessor (type 6), else the short one (type 2:
    // (float)s * scale + bias per axis), else skips the buffer; other vertex types read
    // getPosition. The first colliding triangle returns true.
    // A triangle reading past the index list or the vertex data (the original's unchecked loop of
    // a count that is not a multiple of 3, or a bad index) throws std::out_of_range.
    bool isRayCollideMesh(const Point &lineStart, const Point &lineEnd) const;

    // The +8..+0x2c state as the last isRayCollideMesh left it.
    const std::array<float, 6> &box() const { return bounds; }
    float lengthSquared() const { return length; }
    const Point &direction() const { return rayDirection; }

  private:
    const RetailMeshCollisionNode &node;
    const RetailMeshCollisionMesh &mesh;
    mutable bool prepared = false;
    mutable std::array<float, 6> bounds{};
    mutable float length = 0.f;
    mutable Point rayDirection{0.f, 0.f, 0.f};
};

// LevelObject::CastRay 0x3179d5's detailed path over a body node (the PhysicsBodyData +4 node):
// line3d(start, end = start + direction), node->getType() vt+0xd4 and the mesh it selects, then
// MeshCollision(mesh, node).isRayCollideMesh(line). True accepts the hit (a selection without a
// mesh accepts it too), false skips the body.
//   'daem' 0x6d656164 CColladaMeshSceneNode: getMesh vt+0x10c, the node's RetailActorSceneMesh (NULL
//     accepts). Its buffers are the decoded CColladaMeshBuffer data (vertex type 3, float positions:
//     the loader admits only type 6). A morph or skin resource on such a node has no native
//     current-buffer view and throws.
//   'daes' 0x73656164 CSkinnedMeshSceneNode: the +0x14c mesh's byte +0x25 (37, the skinning-enabled
//     flag) set accepts without a mesh; clear selects getMesh vt+0x10c (+0x14c, OG-360), whose
//     CMeshBufferProxy buffers are the skin's process in the scene's deformation composition
//     (RetailActorScene::deformation of the node's scene root; none throws): vertex type 3, float
//     positions = that process's current position stream (the source's after a disable without process
//     buffers; absent skips the buffer), indices = the source topology. A NULL +0x14c mesh is the
//     original NULL read and throws.
//   'mesh' 0x6873656d, 'bgsn' 0x6e736762, 'basn' 0x6e736162, 'daeM' 0x4d656164, 'amsh' 0x68736d61
//     (IAnimatedMeshSceneNode getFrameNr vt+0x134 / getMesh vt+0x154 -> getMesh(frame, 255, -1, -1)):
//     no native scene node of these classes exists; they throw naming the selection.
//   Any other type selects no mesh and accepts.
bool retailActorNodeCastRayMesh(const RetailActorSceneNode &node, const RetailHeightPoint &start,
                                const RetailHeightPoint &end);
