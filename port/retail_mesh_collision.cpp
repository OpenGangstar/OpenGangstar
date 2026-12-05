#include "retail_mesh_collision.h"

#include "retail_actor_deformation.h"
#include "retail_actor_scene.h"
#include "retail_raycast.h"

#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using Point = RetailHeightPoint;
using Triangle = std::array<Point, 3>;

// CMatrix4<float>::transformVect(vect) (inlined in 0x319119): x' = ((x*M0 + y*M4) + z*M8) + M12.
Point transformVect(const RetailSceneMatrix &m, const Point &v) {
    return {((v[0] * m[0] + v[1] * m[4]) + v[2] * m[8]) + m[12],
            ((v[0] * m[1] + v[1] * m[5]) + v[2] * m[9]) + m[13],
            ((v[0] * m[2] + v[1] * m[6]) + v[2] * m[10]) + m[14]};
}

// irr::core::min_ / max_ as 0x319119 evaluates them (__aeabi_fcmplt(a, b)).
float minimum(float a, float b) { return a < b ? a : b; }
float maximum(float a, float b) { return a < b ? b : a; }

float distanceSquared(const Point &a, const Point &b) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return (x * x + y * y) + z * z;
}

[[noreturn]] void overread(const char *what) {
    throw std::out_of_range(std::string("MeshCollision::isRayCollideMesh 0x319119: ") + what +
                            " (the original reads past the array unchecked).");
}

const std::uint8_t *vertexBytes(const RetailMeshCollisionPositions &p, std::uint16_t index, std::size_t width) {
    const std::size_t at = std::size_t(index) * p.stride;
    if (at > p.size || width > p.size - at)
        overread("a triangle index past the vertex positions");
    return p.data + at;
}

Point floatPosition(const RetailMeshCollisionPositions &p, std::uint16_t index) {
    Point out;
    std::memcpy(out.data(), vertexBytes(p, index, sizeof(out)), sizeof(out));
    return out;
}

Point shortPosition(const RetailMeshCollisionPositions &p, std::uint16_t index) {
    // SAccessorEx<vector3d, short>::get: (float)s * scale + bias per axis (__aeabi_i2f, fmul, fadd).
    const auto *bytes = vertexBytes(p, index, 3 * sizeof(std::int16_t));
    Point out;
    for (int axis = 0; axis < 3; ++axis) {
        std::int16_t value;
        std::memcpy(&value, bytes + axis * sizeof(value), sizeof(value));
        out[axis] = static_cast<float>(value) * p.scale[axis] + p.bias[axis];
    }
    return out;
}

// ---------------------------------------------------------------- native mesh views
// The decoded CColladaMeshBuffer of an ordinary CColladaMesh (city_assets.cpp decodeMesh): its
// S3DVertexComponentArrays position component is type 6 (the loader rejects any other) over the
// shared vertex stream, its indices the SMeshBuffer's 16-bit list.
class SourceBuffer final : public RetailMeshCollisionBuffer {
  public:
    SourceBuffer(const CityMesh &mesh, const CityMeshBuffer &buffer) : mesh(mesh), source(buffer) {}
    const std::uint16_t *indices() const override { return source.indices.data(); }
    std::uint32_t indexCount() const override { return static_cast<std::uint32_t>(source.indices.size()); }
    std::uint32_t vertexType() const override { return 3; }
    RetailHeightPoint position(std::uint16_t) const override {
        throw std::logic_error("MeshCollision::isRayCollideMesh 0x319119: CColladaMeshBuffer is vertex type 3; "
                               "it has no getPosition vt+0x4c read.");
    }
    RetailMeshCollisionPositions positions() const override {
        RetailMeshCollisionPositions out;
        out.type = 6;
        out.data = reinterpret_cast<const std::uint8_t *>(mesh.positions.data());
        out.stride = sizeof(mesh.positions[0]);
        out.size = mesh.positions.size() * sizeof(mesh.positions[0]);
        return out;
    }

  private:
    const CityMesh &mesh;
    const CityMeshBuffer &source;
};

class SourceMesh final : public RetailMeshCollisionMesh {
  public:
    explicit SourceMesh(const CityMesh &mesh) {
        buffers.reserve(mesh.buffers.size());
        for (const auto &buffer : mesh.buffers)
            buffers.emplace_back(mesh, buffer);
    }
    std::uint32_t bufferCount() const override { return static_cast<std::uint32_t>(buffers.size()); }
    const RetailMeshCollisionBuffer &buffer(std::uint32_t index) const override { return buffers.at(index); }

  private:
    std::vector<SourceBuffer> buffers;
};

// OG-360: one CMeshBufferProxy of a CColladaSkinnedMesh (+0x58[i] of prepareSkinBuffers 0x2b1659), its
// reads as the deformation composition's skin process holds them (RetailDeformationMesh::view):
//   getVertexType 0x2a20b5 returns 3; getVertices 0x2a202d is the proxy's own +0x10 component arrays,
//   whose position type is the source's (setReferences copies them) and whose position pointer /
//   stride are the current skinned output, or, after CColladaSkinnedMesh::setIsSkinningEnabled(false)
//   0x2b1111 on a mesh without process buffers (byte +0x24 clear), the source buffer's current ones
//   (an absent stream is the NULL pointer both accessors fail on, so the buffer is skipped);
//   getIndices 0x2a2075 / getIndexCount 0x2a2095 forward to the source buffer (+0xc): the topology.
class SkinProxyBuffer final : public RetailMeshCollisionBuffer {
  public:
    explicit SkinProxyBuffer(RetailDeformationView view) : current(std::move(view)) {}
    const std::uint16_t *indices() const override { return current.topology().indices.data(); }
    std::uint32_t indexCount() const override { return static_cast<std::uint32_t>(current.topology().indices.size()); }
    std::uint32_t vertexType() const override { return 3; }
    RetailHeightPoint position(std::uint16_t) const override {
        throw std::logic_error("MeshCollision::isRayCollideMesh 0x319119: CMeshBufferProxy is vertex type 3; it has "
                               "no getPosition vt+0x4c read.");
    }
    RetailMeshCollisionPositions positions() const override {
        RetailMeshCollisionPositions out;
        out.type = 6; // the loader admits only float positions (city_assets.cpp decodeMesh)
        if (!current.positionsPresent())
            return out; // NULL position pointer
        const auto &stream = current.streams().currentPositions;
        out.data = reinterpret_cast<const std::uint8_t *>(stream.data());
        out.stride = sizeof(stream[0]);
        out.size = stream.size() * sizeof(stream[0]);
        return out;
    }

  private:
    RetailDeformationView current;
};

// CColladaSkinnedMesh as an IMesh: getMeshBufferCount 0x2b0dfd (the +0x6c source mesh's count, the
// process's buffer count) and getMeshBuffer 0x2b0e0d (+0x58[i] proxy).
class SkinProxyMesh final : public RetailMeshCollisionMesh {
  public:
    explicit SkinProxyMesh(const RetailDeformationMesh &process) {
        buffers.reserve(process.bufferCount());
        for (std::size_t slot = 0; slot < process.bufferCount(); ++slot)
            buffers.emplace_back(process.view(slot));
    }
    std::uint32_t bufferCount() const override { return static_cast<std::uint32_t>(buffers.size()); }
    const RetailMeshCollisionBuffer &buffer(std::uint32_t index) const override { return buffers.at(index); }

  private:
    std::vector<SkinProxyBuffer> buffers;
};

class SceneNodeView final : public RetailMeshCollisionNode {
  public:
    explicit SceneNodeView(const RetailActorSceneNode &node) : node(node) {}
    const RetailSceneMatrix &absoluteTransformation() const override { return node.absolute(); }
    bool absoluteDefinitelyIdentity() const override { return node.absoluteIdentityHint(); }

  private:
    const RetailActorSceneNode &node;
};

std::string typeName(std::uint32_t type) {
    std::string name;
    for (int shift = 0; shift < 32; shift += 8)
        name += static_cast<char>((type >> shift) & 0xff);
    return name;
}

[[noreturn]] void unsupportedSelection(std::uint32_t type, const char *what) {
    throw std::logic_error("LevelObject::CastRay 0x3179d5 detailed: getType vt+0xd4 '" + typeName(type) + "' " + what);
}
} // namespace

bool retailMatrixInverse(const RetailSceneMatrix &m, bool definitelyIdentity, RetailSceneMatrix &out,
                         bool &outDefinitelyIdentity) {
    if (definitelyIdentity) {
        // 0x1c9508: memcpy(out, this, 0x41).
        out = m;
        outDefinitelyIdentity = true;
        return true;
    }
    // The twelve 2x2 minors in the original order.
    const float a = m[10] * m[15] - m[11] * m[14];
    const float b = m[15] * m[6] - m[14] * m[7];
    const float c = m[11] * m[6] - m[10] * m[7];
    const float d = m[15] * m[2] - m[14] * m[3];
    const float e = m[11] * m[2] - m[10] * m[3];
    const float f = m[7] * m[2] - m[6] * m[3];
    const float g = m[8] * m[13] - m[9] * m[12];
    const float h = m[13] * m[4] - m[12] * m[5];
    const float i = m[9] * m[4] - m[8] * m[5];
    const float j = m[13] * m[0] - m[12] * m[1];
    const float k = m[9] * m[0] - m[8] * m[1];
    const float l = m[5] * m[0] - m[4] * m[1];
    const float det = ((((a * l - b * k) + c * j) + d * i) - e * h) + f * g;
    // 0x1c91d6: (det & 0x7fffffff) <= 1e-6f (0x358637bd).
    if (std::fabs(det) <= 0.000001f)
        return false;
    const float cofactors[16] = {
        (a * m[5] - b * m[9]) + c * m[13],   (d * m[9] - a * m[1]) - e * m[13],
        (b * m[1] - d * m[5]) + f * m[13],   (e * m[5] - c * m[1]) - f * m[9],
        (b * m[8] - a * m[4]) - c * m[12],   (a * m[0] - d * m[8]) + e * m[12],
        (d * m[4] - b * m[0]) - f * m[12],   (c * m[0] - e * m[4]) + f * m[8],
        (g * m[7] - h * m[11]) + i * m[15],  (j * m[11] - g * m[3]) - k * m[15],
        (h * m[3] - j * m[7]) + l * m[15],   (k * m[7] - i * m[3]) - l * m[11],
        (h * m[10] - g * m[6]) - i * m[14],  (g * m[2] - j * m[10]) + k * m[14],
        (j * m[6] - h * m[2]) - l * m[14],   (i * m[2] - k * m[6]) + l * m[10],
    };
    const float reciprocal = 1.f / det;
    for (int index = 0; index < 16; ++index)
        out[index] = cofactors[index] * reciprocal;
    outDefinitelyIdentity = definitelyIdentity;
    return true;
}

RetailMeshCollision::RetailMeshCollision(const RetailMeshCollisionMesh &mesh, const RetailMeshCollisionNode &node)
    : node(node), mesh(mesh) {}

bool RetailMeshCollision::checkCollision(const Triangle &t, const Point &lineStart, const Point &lineEnd) const {
    if (!prepared)
        throw std::logic_error("MeshCollision::checkCollision 0x318f01 before isRayCollideMesh 0x319119 reads the "
                               "constructor's uninitialized +8..+0x20 box and length.");
    for (int axis = 0; axis < 3; ++axis) {
        const float lower = bounds[axis * 2], upper = bounds[axis * 2 + 1];
        if (lower > t[0][axis] && lower > t[1][axis] && lower > t[2][axis])
            return false;
        if (upper < t[0][axis] && upper < t[1][axis] && upper < t[2][axis])
            return false;
    }
    Point intersection{0.f, 0.f, 0.f};
    if (!retailTriangleIntersectionWithLine(t, lineStart, rayDirection, intersection))
        return false;
    return distanceSquared(intersection, lineStart) < length && distanceSquared(intersection, lineEnd) < length;
}

bool RetailMeshCollision::isRayCollideMesh(const Point &lineStart, const Point &lineEnd) const {
    RetailSceneMatrix inverse = retailSceneIdentity;
    bool inverseIdentity = true;
    retailMatrixInverse(node.absoluteTransformation(), node.absoluteDefinitelyIdentity(), inverse, inverseIdentity);
    const Point start = transformVect(inverse, lineStart), end = transformVect(inverse, lineEnd);
    for (int axis = 0; axis < 3; ++axis) {
        bounds[axis * 2] = minimum(start[axis], end[axis]);
        bounds[axis * 2 + 1] = maximum(start[axis], end[axis]);
    }
    rayDirection = retailSceneNormalizeVector({end[0] - start[0], end[1] - start[1], end[2] - start[2]});
    length = distanceSquared(start, end);
    prepared = true;

    const auto bufferCount = mesh.bufferCount();
    for (std::uint32_t b = 0; b < bufferCount; ++b) {
        const auto &buffer = mesh.buffer(b);
        const auto count = buffer.indexCount();
        const auto *indices = buffer.indices();
        const auto type = buffer.vertexType();
        RetailMeshCollisionPositions positions;
        enum { getPosition, floats, shorts } reader = getPosition;
        if (type == 3) {
            positions = buffer.positions();
            if (positions.data && positions.type == 6)
                reader = floats;
            else if (positions.data && positions.type == 2)
                reader = shorts;
            else
                continue; // both accessors fail (-1)
        }
        if (!count)
            continue;
        const std::uint32_t end3 = ((count - 1) / 3 + 1) * 3;
        for (std::uint32_t i = 0; i != end3; i += 3) {
            if (i + 2 >= count)
                overread("an index triple past the buffer's index count");
            const auto read = [&](std::uint16_t index) {
                switch (reader) {
                case floats:
                    return floatPosition(positions, index);
                case shorts:
                    return shortPosition(positions, index);
                default:
                    return buffer.position(index);
                }
            };
            // Points (i + 2, i + 1, i), read in that order.
            Triangle triangle;
            triangle[0] = read(indices[i + 2]);
            triangle[1] = read(indices[i + 1]);
            triangle[2] = read(indices[i]);
            if (checkCollision(triangle, start, end))
                return true;
        }
    }
    return false;
}

bool retailActorNodeCastRayMesh(const RetailActorSceneNode &node, const RetailHeightPoint &start,
                                const RetailHeightPoint &end) {
    const auto type = node.type();
    switch (type) {
    case 0x6d656164: { // 'daem' CColladaMeshSceneNode::getMesh vt+0x10c
        const auto *mesh = node.mesh();
        if (!mesh)
            return true;
        if (mesh->morphRuntime() || mesh->skin())
            unsupportedSelection(type, "selects a morph / skin resource whose current CColladaMeshBuffer streams "
                                       "have no native MeshCollision view.");
        const SourceMesh view(mesh->geometry());
        const SceneNodeView nodeView(node);
        return RetailMeshCollision(view, nodeView).isRayCollideMesh(start, end);
    }
    case 0x73656164: { // 'daes' CSkinnedMeshSceneNode
        const auto *skin = node.mesh();
        if (!skin)
            unsupportedSelection(type, "reads the NULL +0x14c skinned mesh's byte +0x25 (original NULL read).");
        if (skin->skinningEnabled())
            return true;
        // OG-360: 0x317ed6 getMesh vt+0x10c (CColladaMeshSceneNode::getMesh 0x2a2679, the +0x14c skin) and its
        // CMeshBufferProxy buffers, held by the skin's process in the node's scene deformation composition.
        const RetailActorScene *scene = nullptr;
        for (const auto *at = &node; at && !scene; at = at->parent())
            scene = at->rootScene();
        const auto composition = scene ? scene->deformation() : nullptr;
        if (!composition)
            unsupportedSelection(type, "with skinning disabled selects getMesh vt+0x10c, a CColladaSkinnedMesh whose "
                                       "node scene has no live deformation composition (the skin's CMeshBufferProxy "
                                       "owner).");
        const SkinProxyMesh view(composition->process(*skin));
        const SceneNodeView nodeView(node);
        return RetailMeshCollision(view, nodeView).isRayCollideMesh(start, end);
    }
    case 0x6873656d: // 'mesh'
    case 0x6e736762: // 'bgsn'
    case 0x6e736162: // 'basn'
        unsupportedSelection(type, "is an IMeshSceneNode::getMesh vt+0x10c class with no native scene node.");
    case 0x4d656164: // 'daeM'
        unsupportedSelection(type, "is a +0x14c byte +0x25 / getMesh vt+0x10c class with no native scene node.");
    case 0x68736d61: // 'amsh'
        unsupportedSelection(type, "is an IAnimatedMeshSceneNode (getFrameNr vt+0x134, getMesh vt+0x154, "
                                   "IAnimatedMesh::getMesh(frame, 255, -1, -1)) with no native scene node.");
    default:
        return true;
    }
}
