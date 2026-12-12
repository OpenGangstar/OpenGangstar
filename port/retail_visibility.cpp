#include "retail_visibility.h"
#include "retail_billboard.h"
#include "retail_scene_manager.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

// Every float operation below is a single binary32 operation in the original
// order (the ARM build calls __aeabi_f* helpers); this translation unit is
// compiled with /fp:strict. Double steps are the original __aeabi_d* steps.

namespace {
using Vec = RetailVisibilityVector;

float negate(float value) {
    // Original sign-bit XOR (adds r, #0x80000000), exact also for zero/NaN.
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    bits ^= 0x80000000u;
    std::memcpy(&value, &bits, sizeof bits);
    return value;
}

float absolute(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    bits &= 0x7fffffffu;
    std::memcpy(&value, &bits, sizeof bits);
    return value;
}

// irr::core::aabbox3d<float>::addInternalPoint: maxima first, then minima.
void addInternalPoint(RetailVisibilityBox& box, const Vec& p) {
    for (size_t axis = 0; axis < 3; ++axis)
        if (p[axis] > box.maximum[axis]) box.maximum[axis] = p[axis];
    for (size_t axis = 0; axis < 3; ++axis)
        if (p[axis] < box.minimum[axis]) box.minimum[axis] = p[axis];
}

struct Plane {
    Vec normal;
    float d;
};

// plane3d::getIntersectionWithPlane 0x255619.
bool intersectionWithPlane(const Plane& p, const Plane& o, Vec& linePoint, Vec& lineVect) {
    const auto& n = p.normal;
    const auto& m = o.normal;
    const float fn00 = static_cast<float>(std::sqrt(static_cast<double>((n[0] * n[0] + n[1] * n[1]) + n[2] * n[2])));
    const float fn01 = (m[0] * n[0] + m[1] * n[1]) + m[2] * n[2];
    const float fn11 = static_cast<float>(std::sqrt(static_cast<double>((m[0] * m[0] + m[1] * m[1]) + m[2] * m[2])));
    const double det = static_cast<double>(fn00 * fn11 - fn01 * fn01);
    if (std::fabs(det) < 1e-08)
        return false;
    const double invdet = 1.0 / det;
    const double fc0 = static_cast<double>(fn11 * negate(p.d) + fn01 * o.d) * invdet;
    const double fc1 = static_cast<double>(fn00 * negate(o.d) + fn01 * p.d) * invdet;
    // O x N, products of the original negated operands.
    lineVect = {negate(n[1]) * m[2] + n[2] * m[1], negate(n[2]) * m[0] + m[2] * n[0],
                m[1] * negate(n[0]) + m[0] * n[1]};
    const float f0 = static_cast<float>(fc0);
    const float f1 = static_cast<float>(fc1);
    linePoint = {f0 * n[0] + f1 * m[0], f0 * n[1] + f1 * m[1], f0 * n[2] + f1 * m[2]};
    return true;
}

// plane3d::getIntersectionWithLine 0x254db5.
bool intersectionWithLine(const Plane& p, const Vec& point, const Vec& vect, Vec& out) {
    const auto& n = p.normal;
    const float t2 = (n[0] * vect[0] + n[1] * vect[1]) + n[2] * vect[2];
    if (t2 == 0.f)
        return false;
    const float t = negate(((n[0] * point[0] + n[1] * point[1]) + n[2] * point[2]) + p.d) / t2;
    out = {point[0] + vect[0] * t, point[1] + vect[1] * t, point[2] + vect[2] * t};
    return true;
}

// plane3d::getIntersectionWithPlanes 0x2558a9 (zero-initialised line).
void intersectionWithPlanes(const Plane& p, const Plane& o1, const Plane& o2, Vec& out) {
    Vec linePoint{0, 0, 0}, lineVect{0, 0, 0};
    if (intersectionWithPlane(p, o1, linePoint, lineVect))
        intersectionWithLine(o2, linePoint, lineVect, out);
}
} // namespace

RetailSceneMatrix retailVisibilityPerspective(float fov, float aspect, float zNear, float zFar) {
    // CMatrix4::buildProjectionMatrixPerspectiveFov 0x2566a9.
    const double h = 1.0 / std::tan(static_cast<double>(fov) * 0.5);
    RetailSceneMatrix m{};
    m[0] = static_cast<float>(h / static_cast<double>(aspect));
    m[5] = static_cast<float>(h);
    const float range = zFar - zNear;
    m[10] = zFar / range;
    m[11] = 1.f;
    m[14] = (negate(zNear) * zFar) / range;
    m[15] = 0.f;
    return m;
}

RetailSceneMatrix retailVisibilityLookAt(const Vec& position, const Vec& target, const Vec& up) {
    // CMatrix4::buildCameraLookAtMatrix 0x2563f5: z = normalize(target-position),
    // x = normalize(z x up), y = x x z; translation is the negated dot products.
    const auto z = retailSceneNormalizeVector(
        {target[0] - position[0], target[1] - position[1], target[2] - position[2]});
    const auto x = retailSceneNormalizeVector({negate(up[1]) * z[2] + up[2] * z[1],
                                               negate(up[2]) * z[0] + z[2] * up[0],
                                               z[1] * negate(up[0]) + up[1] * z[0]});
    const Vec y{negate(z[1]) * x[2] + z[2] * x[1], negate(z[2]) * x[0] + x[2] * z[0],
                x[1] * negate(z[0]) + z[1] * x[0]};
    RetailSceneMatrix m{x[0], y[0], z[0], 0.f, x[1], y[1], z[1], 0.f, x[2], y[2], z[2], 0.f, 0, 0, 0, 1.f};
    m[12] = negate((x[0] * position[0] + x[1] * position[1]) + x[2] * position[2]);
    m[13] = negate((y[0] * position[0] + y[1] * position[1]) + y[2] * position[2]);
    m[14] = negate((z[0] * position[0] + z[1] * position[1]) + z[2] * position[2]);
    return m;
}

RetailSceneMatrix retailVisibilityRowProduct(const RetailSceneMatrix& a, const RetailSceneMatrix& b) {
    // CMatrix4::rowMatrixProduct 0x243e89, full 4x4, left-to-right sums.
    RetailSceneMatrix out{};
    for (size_t c = 0; c < 4; ++c)
        for (size_t r = 0; r < 4; ++r)
            out[c * 4 + r] = ((a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1]) + a[8 + r] * b[c * 4 + 2]) +
                             a[12 + r] * b[c * 4 + 3];
    return out;
}

RetailVisibilityFrustum retailVisibilityFrustumFrom(const Vec& cameraPosition, const RetailSceneMatrix& m) {
    // SViewFrustum::setFrom 0x256ca5 then recalculateBoundingBox 0x256a79.
    RetailVisibilityFrustum f;
    f.cameraPosition = cameraPosition;
    f.viewProjection = m;
    auto& p = f.planes;
    p[2] = {m[3] + m[0], m[7] + m[4], m[11] + m[8], m[15] + m[12]};  // left
    p[3] = {m[3] - m[0], m[7] - m[4], m[11] - m[8], m[15] - m[12]};  // right
    p[5] = {m[3] - m[1], m[7] - m[5], m[11] - m[9], m[15] - m[13]};  // top
    p[4] = {m[3] + m[1], m[7] + m[5], m[11] + m[9], m[15] + m[13]};  // bottom
    p[0] = {m[3] - m[2], m[7] - m[6], m[11] - m[10], m[15] - m[14]}; // far
    p[1] = {m[2], m[6], m[10], m[14]};                               // near
    for (auto& plane : p) {
        const float length = std::sqrt((plane[0] * plane[0] + plane[1] * plane[1]) + plane[2] * plane[2]);
        const float scale = negate(1.f / length);
        for (auto& value : plane)
            value = value * scale;
    }
    const auto plane = [&](size_t i) { return Plane{{p[i][0], p[i][1], p[i][2]}, p[i][3]}; };
    f.boundingBox = {cameraPosition, cameraPosition};
    for (const auto& [o1, o2] : {std::pair<size_t, size_t>{5, 2}, {5, 3}, {4, 2}, {4, 3}}) {
        Vec corner{0, 0, 0};
        intersectionWithPlanes(plane(0), plane(o1), plane(o2), corner);
        addInternalPoint(f.boundingBox, corner);
    }
    return f;
}

std::array<Vec, 2> retailVisibilityRayFromScreen(const RetailVisibilityFrustum& f, std::int32_t x, std::int32_t y,
                                                 std::int32_t width, std::int32_t height) {
    // CSceneCollisionManager::getRayFromScreenCoordinates 0x282681 (camera given, perspective).
    const auto plane = [&](size_t i) { return Plane{{f.planes[i][0], f.planes[i][1], f.planes[i][2]}, f.planes[i][3]}; };
    Vec farLeftUp{0, 0, 0}, farRightUp{0, 0, 0}, farLeftDown{0, 0, 0};
    intersectionWithPlanes(plane(0), plane(5), plane(2), farLeftUp);   // 0x282700: (far, top, left)
    intersectionWithPlanes(plane(0), plane(5), plane(3), farRightUp);  // 0x282712: (far, top, right)
    const Vec leftToRight{farRightUp[0] - farLeftUp[0], farRightUp[1] - farLeftUp[1], farRightUp[2] - farLeftUp[2]};
    intersectionWithPlanes(plane(0), plane(2), plane(4), farLeftDown); // 0x282742: (far, left, bottom)
    const Vec upToDown{farLeftDown[0] - farLeftUp[0], farLeftDown[1] - farLeftUp[1], farLeftDown[2] - farLeftUp[2]};
    const float dx = static_cast<float>(x) / static_cast<float>(width);  // 0x28278e
    const float dy = static_cast<float>(y) / static_cast<float>(height); // 0x2827ac
    std::array<Vec, 2> line{f.cameraPosition, Vec{}};                    // 0x2827c4: start = cameraPosition
    for (size_t axis = 0; axis < 3; ++axis)                               // 0x2827d4..0x28284e
        line[1][axis] = (leftToRight[axis] * dx + farLeftUp[axis]) + upToDown[axis] * dy;
    return line;
}

void retailOrientation3DViewTransform(RetailSceneMatrix& m, std::int32_t orientation) {
    // CNullDriver::Orientation3DViewTransform 0x2c0d6d.
    const auto flip = [&](std::size_t i) { // ldr; adds r3, r3, #0x80000000; str
        std::uint32_t bits;
        std::memcpy(&bits, &m[i], sizeof bits);
        bits += 0x80000000u;
        std::memcpy(&m[i], &bits, sizeof bits);
    };
    if (orientation == 0) // 0x2c0d72
        return;
    if (orientation == 1 || orientation == 3) // 0x2c0da4: swap words 0/1, 4/5, 8/9, 12/13
        for (const std::size_t i : {0u, 4u, 8u, 12u})
            std::swap(m[i], m[i + 1]);
    if (static_cast<std::uint32_t>(orientation - 2) <= 1u) // 0x2c0d7c / 0x2c0dc2: 2, 3
        for (const std::size_t i : {1u, 5u, 9u, 13u})
            flip(i);
    if (static_cast<std::uint32_t>(orientation - 1) <= 1u) // 0x2c0d82: 1, 2
        for (const std::size_t i : {0u, 4u, 8u, 12u})
            flip(i);
}

void retailOrientation3DProjectionTransform(RetailSceneMatrix& m, std::int32_t orientation) {
    // CNullDriver::Orientation3DProjectionTransform 0x2bfe71: `cmp r2, #0; beq ret`, `cmp #1; beq`, `cmp #3; beq`,
    // otherwise return (0x2bfe76..0x2bfe84).
    if (orientation != 1 && orientation != 3)
        return;
    const float m5 = m[5]; // 0x2bfe86 ldr r5, [r7, #0x14]
    const float m0 = m[0]; // 0x2bfe8a ldr r6, [r7]
    float a = std::atan(1.f / m5);              // fdiv(1.0f, m5), atanf
    a = (a + a) * 0.5f;                         // fadd(a, a), fmul(, 0.5f)
    float b = std::atan((std::tan(a) * m0) / m5); // tanf, fmul(, m0), fdiv(, m5), atanf
    b = (b + b) * 0.5f;                         // fadd(b, b), fmul(, 0.5f)
    const float f = static_cast<float>(1.0 / std::tan(static_cast<double>(b))); // f2d, tan, ddiv(1.0, ), d2f
    m[5] = f;                                   // 0x2bfede str r0, [r7, #0x14]
    m[0] = f / (m5 / m0);                       // fdiv(m5, m0), fdiv(f, ); 0x2bfeee str r0, [r7]
}

RetailSceneMatrix retailCameraProjection(float fov, float aspect, float zNear, float zFar, std::int32_t orientation3D) {
    // recalculateProjectionMatrix 0x25696d (perspective branch), then 0x2569c6..0x2569f2: getVideoDriver,
    // vt+0x1ac(+0x284, vt+0x1a8()).
    auto projection = retailVisibilityPerspective(fov, aspect, zNear, zFar);
    retailOrientation3DProjectionTransform(projection, orientation3D);
    return projection;
}

RetailVisibilityFrustum retailVisibilityFrustum(const RetailVisibilityCamera& camera) {
    // recalculateProjectionMatrix 0x25696d (perspective branch) and OnRegisterSceneNode 0x256fbd, both under
    // orientation 0.
    return retailCameraOnRegisterSceneNode(
        camera.position, camera.target, camera.up,
        retailVisibilityPerspective(camera.fovRadians, camera.aspect, camera.nearValue, camera.farValue), 0);
}

RetailVisibilityFrustum retailCameraOnRegisterSceneNode(const Vec& pos, const Vec& target, const Vec& cameraUp,
                                                        const RetailSceneMatrix& projection,
                                                        std::int32_t orientation3D) {
    // OnRegisterSceneNode 0x256fbd.
    const auto direction =
        retailSceneNormalizeVector({target[0] - pos[0], target[1] - pos[1], target[2] - pos[2]});
    auto up = retailSceneNormalizeVector(cameraUp);
    const float dp = absolute((up[0] * direction[0] + direction[1] * up[1]) + direction[2] * up[2]);
    if (dp + 0.000001f >= 1.f && dp - 0.000001f <= 1.f)
        up[0] = up[0] + 0.5f;
    auto view = retailVisibilityLookAt(pos, target, up);
    // 0x2570ca..0x2570f6: getVideoDriver()->Orientation3DViewTransform(view, getOrientation3D()).
    retailOrientation3DViewTransform(view, orientation3D);
    // setTransformState(ETS_VIEW): projection * view.
    auto frustum = retailVisibilityFrustumFrom(pos, retailVisibilityRowProduct(projection, view));
    frustum.view = view;
    frustum.projection = projection;
    return frustum;
}

// ---------------------------------------------------------------------------
std::array<Vec, 8> retailVisibilityEdges(const RetailVisibilityBox& box) {
    // aabbox3d::getEdges 0x25c5b1.
    const Vec middle{(box.maximum[0] + box.minimum[0]) * 0.5f, (box.maximum[1] + box.minimum[1]) * 0.5f,
                     (box.maximum[2] + box.minimum[2]) * 0.5f};
    const Vec diag{middle[0] - box.maximum[0], middle[1] - box.maximum[1], middle[2] - box.maximum[2]};
    const float xp = middle[0] + diag[0], xm = middle[0] - diag[0];
    const float yp = middle[1] + diag[1], ym = middle[1] - diag[1];
    const float zp = middle[2] + diag[2], zm = middle[2] - diag[2];
    return {{{xp, yp, zp}, {xp, ym, zp}, {xp, yp, zm}, {xp, ym, zm},
             {xm, yp, zp}, {xm, ym, zp}, {xm, yp, zm}, {xm, ym, zm}}};
}

void retailVisibilityAddInternalBox(RetailVisibilityBox& box, const RetailVisibilityBox& other) {
    // aabbox3d::addInternalBox 0x20eaad: MaxEdge point, then MinEdge point.
    addInternalPoint(box, other.maximum);
    addInternalPoint(box, other.minimum);
}

bool retailVisibilityEquals(const Vec& a, const Vec& b, float tolerance) {
    // vector3d::equals 0x209da5.
    for (size_t axis = 0; axis < 3; ++axis)
        if (!(b[axis] <= a[axis] + tolerance) || !(b[axis] >= a[axis] - tolerance))
            return false;
    return true;
}

struct RetailVisibilityOctTree::Node {
    RetailVisibilityBox bounds;
    std::optional<std::vector<std::uint32_t>> roots;
    std::array<Node*, 8> children{};
    unsigned depth = 0;
};

RetailVisibilityOctTree::Node* RetailVisibilityOctTree::build(int parentDepth, std::vector<std::uint32_t> incoming,
                                                             unsigned limit, const RetailVisibilityBox& input) {
    // OctTreeAABBNode::OctTreeAABBNode 0x2df655.
    storage.push_back(std::make_unique<Node>());
    Node* node = storage.back().get();
    node->depth = static_cast<unsigned>(parentDepth + 1);
    deepest = std::max(deepest, node->depth);
    ++createdNodes;
    if (incoming.empty())
        return node; // default (-1,-1,-1)-(1,1,1) box, no roots, no children
    node->bounds = input;
    const auto& b = node->bounds;
    const Vec center{(b.minimum[0] + b.maximum[0]) * 0.5f, (b.minimum[1] + b.maximum[1]) * 0.5f,
                     (b.minimum[2] + b.maximum[2]) * 0.5f};
    const auto corners = retailVisibilityEdges(b);
    if (incoming.size() <= limit || retailVisibilityEquals(b.minimum, b.maximum, 0.000001f)) {
        node->roots = std::move(incoming);
        return node;
    }
    for (size_t i = 0; i < 8; ++i) {
        RetailVisibilityBox child{center, center};
        addInternalPoint(child, corners[i]);
        // A child equal to its parent recurses forever in the original (stack
        // exhaustion); it needs more than `limit` roots meeting where float
        // halving stops shrinking. Reported instead of reproduced.
        if (child == node->bounds) {
            std::string box;
            for (const auto v : {b.minimum[0], b.minimum[1], b.minimum[2], b.maximum[0], b.maximum[1], b.maximum[2]})
                box += " " + std::to_string(v);
            throw std::runtime_error("Original OctTreeAABBNode subdivision does not terminate for these roots at" +
                                     box + " depth " + std::to_string(node->depth));
        }
        std::vector<std::uint32_t> childRoots;
        for (const auto index : incoming) {
            const auto& box = rootList[index].bounds;
            if (child.minimum[0] <= box.maximum[0] && child.minimum[1] <= box.maximum[1] &&
                child.minimum[2] <= box.maximum[2] && child.maximum[0] >= box.minimum[0] &&
                child.maximum[1] >= box.minimum[1] && child.maximum[2] >= box.minimum[2])
                childRoots.push_back(index);
        }
        if (!childRoots.empty())
            node->children[i] = build(static_cast<int>(node->depth), std::move(childRoots), limit, child);
    }
    return node;
}

RetailVisibilityOctTree::RetailVisibilityOctTree(std::vector<RetailVisibilityRoot> roots, unsigned limit)
    : rootList(std::move(roots)) {
    std::int32_t highest = -1;
    for (const auto& root : rootList)
        highest = std::max(highest, root.collision);
    inQueryResults.assign(static_cast<size_t>(highest + 1), 0);
    if (rootList.empty())
        return; // original frees the array and keeps a NULL root
    // OctTreeAABB::OctTreeAABB 0x2df995: centre of the first root, then every box.
    const auto& first = rootList[0].bounds;
    const Vec center{(first.minimum[0] + first.maximum[0]) * 0.5f, (first.minimum[1] + first.maximum[1]) * 0.5f,
                     (first.minimum[2] + first.maximum[2]) * 0.5f};
    RetailVisibilityBox box{center, center};
    for (const auto& root : rootList)
        retailVisibilityAddInternalBox(box, root.bounds);
    std::vector<std::uint32_t> all(rootList.size());
    for (size_t i = 0; i < all.size(); ++i)
        all[i] = static_cast<std::uint32_t>(i);
    root = build(0, std::move(all), limit, box);
    // getPolysIter keeps ten stack frames; a deeper tree overruns the original stack.
    if (deepest > 11)
        throw std::runtime_error("Original OctTreeAABB query stack supports at most eleven levels.");
}

RetailVisibilityOctTree::~RetailVisibilityOctTree() = default;

const RetailVisibilityBox& RetailVisibilityOctTree::bounds() const {
    if (!root)
        throw std::logic_error("Empty original OctTreeAABB has no root node.");
    return root->bounds;
}

void RetailVisibilityOctTree::calculatePolys(const RetailVisibilityBox& box, RetailVisibilityQuery& inOut) {
    // OctTreeAABB::calculatePolys 0x2dd5a9.
    for (const auto collision : inOut.collisions)
        if (collision >= 0)
            inQueryResults.at(static_cast<size_t>(collision)) = 0;
    inOut.collisions.clear();
    inOut.spawns.clear();
    inOut.sceneNodes.clear();
    if (!root)
        throw std::logic_error("Original calculatePolys dereferences a NULL OctTreeAABB root.");
    // OctTreeAABBNode::getPolysIter 0x2dd33d.
    struct Frame {
        const Node* node;
        int child;
        int mode;
    };
    std::array<Frame, 10> frames{};
    int depth = 0;
    const Node* node = root;
    int mode = 0;
    const auto next = [&]() {
        while (depth > 0) {
            Frame& frame = frames[static_cast<size_t>(--depth)];
            if (frame.child <= 6) {
                ++frame.child;
                mode = frame.mode;
                node = frame.node->children[static_cast<size_t>(frame.child)];
                ++depth;
                if (node)
                    return true;
            }
        }
        return false;
    };
    const auto& top = root->bounds; // containment uses the ROOT box (original r9)
    for (;;) {
        if (mode != 2) {
            const auto& b = node->bounds;
            if (!(b.minimum[0] <= box.maximum[0] && b.minimum[1] <= box.maximum[1] &&
                  b.minimum[2] <= box.maximum[2] && b.maximum[0] >= box.minimum[0] &&
                  b.maximum[1] >= box.minimum[1] && b.maximum[2] >= box.minimum[2])) {
                if (next())
                    continue;
                return;
            }
            mode = box.minimum[0] <= top.minimum[0] && box.minimum[1] <= top.minimum[1] &&
                           box.minimum[2] <= top.minimum[2] && box.maximum[0] >= top.maximum[0] &&
                           box.maximum[1] >= top.maximum[1] && box.maximum[2] >= top.maximum[2]
                       ? 2
                       : 1;
        }
        if (node->roots) {
            for (const auto index : *node->roots) {
                const auto& r = rootList[index];
                if (r.collision >= 0) {
                    auto& flag = inQueryResults[static_cast<size_t>(r.collision)];
                    if (flag)
                        continue;
                    inOut.collisions.push_back(r.collision);
                    if (r.sceneNode >= 0)
                        inOut.sceneNodes.push_back(r.sceneNode);
                    flag = 1;
                } else {
                    if (r.sceneNode >= 0)
                        inOut.sceneNodes.push_back(r.sceneNode);
                    if (r.spawn >= 0)
                        inOut.spawns.push_back(r.spawn);
                }
            }
            if (next())
                continue;
            return;
        }
        if (depth >= static_cast<int>(frames.size()))
            throw std::runtime_error("Original getPolysIter frame stack overrun.");
        frames[static_cast<size_t>(depth)].node = node;
        frames[static_cast<size_t>(depth)].mode = mode;
        const Node* parent = node;
        int child = 0;
        node = parent->children[0];
        while (!node) {
            ++child;
            if (child == 8)
                break;
            node = parent->children[static_cast<size_t>(child)];
        }
        if (node) {
            frames[static_cast<size_t>(depth++)].child = child;
        } else if (!next()) {
            return;
        }
        if (depth <= 0)
            return;
    }
}

std::vector<RetailVisibilityOctTree::NodeView> RetailVisibilityOctTree::flatten() const {
    std::vector<NodeView> out;
    std::function<void(const Node*)> visit = [&](const Node* node) {
        NodeView view{node->depth, node->bounds, node->roots.value_or(std::vector<std::uint32_t>{}),
                      node->roots.has_value(), 0};
        for (size_t i = 0; i < 8; ++i)
            if (node->children[i])
                view.childMask = static_cast<std::uint8_t>(view.childMask | (1u << i));
        out.push_back(std::move(view));
        for (const auto* child : node->children)
            if (child)
                visit(child);
    };
    if (root)
        visit(root);
    return out;
}

// ---------------------------------------------------------------------------
void retailVisibilityAddRenderables(RetailVisibilityHost& host, std::optional<std::uint32_t> node,
                                    std::vector<RetailVisibilityEntry>& list, std::uint32_t type) {
    // GS3DStuff::AddRenderables 0x2dc20d.
    if (!node)
        return;
    if (host.type(*node) == type)
        list.push_back(*node);
    if (type == retailVisibilityAnyType) {
        host.setVisible(*node, true);
        list.push_back(*node);
    }
    for (const auto child : host.children(*node))
        retailVisibilityAddRenderables(host, child, list, type);
}

RetailVisibilityPass::RetailVisibilityPass(RetailVisibilityOctTree& tree) : tree(tree) {}

bool RetailVisibilityPass::active(std::int32_t collision) const {
    return collision >= 0 && static_cast<size_t>(collision) < activeFlags.size() &&
           activeFlags[static_cast<size_t>(collision)];
}

const RetailVisibilityFrame& RetailVisibilityPass::update(RetailVisibilityHost& host, const RetailVisibilityBox& box,
                                                          std::uint32_t elapsedMs) {
    // GS3DStuff::updateVisibility 0x2dd7e1.
    current = {};
    auto& list = current.renderables;
    const auto setActive = [&](std::int32_t collision, bool value) {
        if (static_cast<size_t>(collision) >= activeFlags.size())
            activeFlags.resize(static_cast<size_t>(collision) + 1, 0);
        activeFlags[static_cast<size_t>(collision)] = value;
    };
    lastNodes = visible.collisions;
    lastSceneNodes.assign(visible.sceneNodes.begin(), visible.sceneNodes.end());
    tree.calculatePolys(box, visible);
    const auto contains = [](const auto& values, auto value) {
        return std::find(values.begin(), values.end(), value) != values.end();
    };
    for (const auto node : lastSceneNodes)
        if (host.visible(node) && !contains(visible.sceneNodes, static_cast<std::int32_t>(node))) {
            host.setVisible(node, false);
            current.hidden.push_back(node);
        }
    for (const auto node : visible.sceneNodes) {
        const auto id = static_cast<std::uint32_t>(node);
        if (!host.visible(id))
            host.setVisible(id, true);
        retailVisibilityAddRenderables(host, id, list, retailVisibilityAnyType);
    }
    for (const auto spawn : visible.spawns)
        host.updateSpawnPoint(spawn, elapsedMs);
    for (const auto collision : lastNodes)
        if (active(collision) && !contains(visible.collisions, collision)) {
            host.destroyCollisionBodies(collision);
            setActive(collision, false);
            current.destroyed.push_back(collision);
        }
    const auto scene = host.dynamicScene();
    const auto visibleNode = [&](const std::optional<std::uint32_t>& node) { return node && host.visible(*node); };
    if (visibleNode(scene.explosion))
        retailVisibilityAddRenderables(host, scene.explosion, list, retailVisibilityAnyType);
    if (visibleNode(scene.bloodSplash))
        retailVisibilityAddRenderables(host, scene.bloodSplash, list, retailVisibilityAnyType);
    for (const auto& object : scene.objects) {
        if (!visibleNode(object.sceneNode))
            continue;
        if (object.category == 15)
            retailVisibilityAddRenderables(host, object.itemBillboard, list, retailVisibilityMeshType);
        if (object.category == 5) {
            retailVisibilityAddRenderables(host, object.vehicleNode, list, retailVisibilityMeshType);
            retailVisibilityAddRenderables(host, object.sceneNode, list, retailVisibilitySkinType);
            retailVisibilityAddRenderables(host, object.sceneNode, list, retailVisibilityMeshType);
        } else if (object.category == 3) {
            retailVisibilityAddRenderables(host, object.sceneNode, list, retailVisibilitySkinType);
            retailVisibilityAddRenderables(host, object.sceneNode, list, retailVisibilityMeshType);
            retailVisibilityAddRenderables(host, object.characterNode, list, retailVisibilityMeshType);
            if (visibleNode(object.characterNode816))
                retailVisibilityAddRenderables(host, object.characterNode816, list, retailVisibilityAnyType);
            if (visibleNode(object.characterNode896))
                retailVisibilityAddRenderables(host, object.characterNode896, list, retailVisibilityAnyType);
            for (const auto& weapon : object.weaponNodes)
                if (visibleNode(weapon))
                    retailVisibilityAddRenderables(host, weapon, list, retailVisibilityAnyType);
        } else {
            retailVisibilityAddRenderables(host, object.sceneNode, list, retailVisibilityMeshType);
        }
        if (object.shadowNode)
            retailVisibilityAddRenderables(host, object.shadowNode, list, retailVisibilityMeshType);
    }
    list.push_back(scene.sunGlow);
    retailVisibilityAddRenderables(host, scene.skyBox, list, retailVisibilitySkyBoxType);
    if (!scene.bulletManager)
        throw std::logic_error("Original updateVisibility dereferences GS3DStuff::s_bulletManager.");
    retailVisibilityAddRenderables(host, scene.bulletManager, list, retailVisibilityUnknownType);
    retailVisibilityAddRenderables(host, scene.playerNode20, list, retailVisibilitySkinType);
    retailVisibilityAddRenderables(host, scene.playerNode20, list, retailVisibilityMeshType);
    retailVisibilityAddRenderables(host, scene.playerNode180, list, retailVisibilityMeshType);
    retailVisibilityAddRenderables(host, scene.lockBillboard, list, retailVisibilityMeshType);
    if (visibleNode(scene.explosionNode))
        retailVisibilityAddRenderables(host, scene.explosionNode, list, retailVisibilityMeshType);
    if (visibleNode(scene.bloodSplash))
        retailVisibilityAddRenderables(host, scene.bloodSplash, list, retailVisibilityMeshType);
    for (const auto& impact : scene.impacts)
        retailVisibilityAddRenderables(host, impact, list, retailVisibilityMeshType);
    for (const auto light : scene.lights)
        list.push_back(light);
    for (const auto collision : visible.collisions)
        if (!active(collision)) {
            host.createCollisionBodies(collision);
            setActive(collision, true);
            current.created.push_back(collision);
        }
    current.query = visible;
    return current;
}

// ---------------------------------------------------------------------------
int retailVisibilityCountRenderable(const std::vector<RetailVisibilityGraphNode>& graph, std::uint32_t index) {
    // OctTreeAABB::CountRenderableNodes 0x2db88d.
    const auto& node = graph.at(index);
    int count = node.type == retailVisibilityMeshType || node.type == retailVisibilitySkinType ||
                node.type == retailVisibilityLodType;
    if (node.type != retailVisibilityLodType)
        for (const auto child : node.children)
            count += retailVisibilityCountRenderable(graph, child);
    return count;
}

RetailVisibilityRootBuild retailVisibilityBuildRoots(const std::vector<RetailVisibilityGraphNode>& graph,
                                                     std::uint32_t cityRoot,
                                                     const std::vector<Vec>& spawnPositions) {
    RetailVisibilityRootBuild out;
    // OctTreeAABB::BuildRootNodes 0x2dbbc9. The child list is read before the
    // billboard reparent, and the walk captures `next` before recursing.
    std::function<void(std::uint32_t)> visit = [&](std::uint32_t index) {
        const auto& node = graph.at(index);
        if (node.billboardProperty) {
            out.roots.push_back({static_cast<std::int32_t>(index), node.collision, -1, node.transformedBounds});
            out.hiddenNodes.push_back(index);
            out.billboardNodes.push_back(index);
            return;
        }
        if (node.type == retailVisibilityMeshType || node.type == retailVisibilitySkinType ||
            node.type == retailVisibilityLodType) {
            out.roots.push_back({-1, node.collision, -1, node.transformedBounds});
            out.hiddenNodes.push_back(index);
        }
        for (const auto child : node.children)
            visit(child);
    };
    visit(cityRoot);
    // OctTreeAABB::BuildSpawnPointNodes 0x2db7a5.
    for (size_t i = 0; i < spawnPositions.size(); ++i)
        out.roots.push_back({-1, -1, static_cast<std::int32_t>(i), {spawnPositions[i], spawnPositions[i]}});
    return out;
}

int retailBionicAtoi(const std::string& value) {
    // libsanangeles imports atoi (atoi@plt 0x1c4880). Bionic's is (int)strtol(s, NULL, 10) with a
    // 32-bit long: leading isspace, optional sign, decimal digits, saturating at LONG_MIN/LONG_MAX.
    // The getProperty copy leaves value[length] uninitialised; it is taken as a non-digit.
    size_t i = 0;
    while (i < value.size() && (value[i] == ' ' || (value[i] >= '\t' && value[i] <= '\r')))
        ++i;
    bool negative = false;
    if (i < value.size() && (value[i] == '-' || value[i] == '+'))
        negative = value[i++] == '-';
    const long long limit = negative ? 2147483648LL : 2147483647LL;
    long long result = 0;
    while (i < value.size() && value[i] >= '0' && value[i] <= '9')
        result = std::min(result * 10 + (value[i++] - '0'), limit);
    return static_cast<int>(negative ? -result : result);
}

std::optional<std::string> retailVisibilityProperty(const std::string& text, const char* name) {
    const auto found = text.find(name);
    if (found == std::string::npos)
        return std::nullopt;
    auto end = text.find(';', found);
    if (end == std::string::npos) {
        end = text.find('\n', found);
        if (end == std::string::npos)
            end = text.size();
    }
    const auto equals = text.find('=', found);
    if (equals == std::string::npos || equals + 1 > end)
        throw std::runtime_error("Original getProperty would copy a negative length for " + std::string(name));
    return text.substr(equals + 1, end - equals - 1);
}

namespace {

constexpr std::uint32_t rootType = retailVisibilityRootType;           // 'daer' CRootSceneNode
constexpr std::uint32_t containerType = retailVisibilityContainerType; // 'daen' CSceneNode (colladaSceneNode)
constexpr std::uint32_t lightType = retailVisibilityLightType;         // 'lght'
constexpr std::uint32_t emptyType = retailVisibilityEmptyType;         // 'emty' CEmptySceneNode (city)
constexpr std::uint32_t billboardType = retailVisibilityBillboardType; // native tag: CGameFactory CustomBillboardSceneNode


class CityGraph {
  public:
    struct Lod {
        struct Level {
            float distanceSquared;
            int node;
        };
        std::vector<Level> levels;
    };
    struct Node {
        std::uint32_t type = 0;
        int parent = -1;
        std::vector<int> children;
        RetailSceneMatrix relative = retailSceneIdentity;
        const CityMesh* mesh = nullptr;
        const CityScene* meshScene = nullptr;        // OG-137: scene that constructed `mesh`
        const CityGeometryRef* geometry = nullptr;   // OG-137: its instance_geometry binding
        const CityNode* source = nullptr; // SNode (container/billboard)
        const CityLight* light = nullptr; // OG-396: a 'lght' node's SLight row (getLight 0x296879)
        std::string uid;
        bool visible = true;
        int collision = -1;
        bool generatedChild = false;
        std::optional<Lod> lod;
        RetailVisibilityWorld::NodeOrigin origin; // OG-144 oracle provenance
        // OG-279b: the node's ISceneNode AbsoluteTransformation (+0x24), its cached
        // getTransformedBoundingBox (+0xd4) and the flags +0x128 bits that decide whether
        // updateAbsolutePosition 0x273141 recomputes them (see `update`). Every field records only
        // what is definitely known: a node built by constructScene starts with its construction-time
        // matrix / box and flags not reconstructed (nullopt / false), which `update` resolves once
        // the original definitely recomputes the node (or both outcomes agree).
        struct Transform {
            std::optional<RetailSceneMatrix> stored;
            std::uint32_t dirty = 0;  // 0x08 / 0x10 / 0x20 (setScale / setRotation / setPosition) and
                                      // 0x80 (setParent 0x273414) definitely set since the last recompute
            bool changed = false;     // 0x40 definitely set (set by a recompute; only OnAnimate clears it)
            // OG-330 (every store to +0x128 in libsanangeles.so): OnAnimate 0x273335's `bics #0x40` (0x273392) is the only
            // executed clear. setIsAnimated (vt+0x58, 0x2728a5) clears its mask argument only with false, and
            // its callers (forceBind 0x2b3b16 / 0x2b3b56 / 0x2b3b96, BindChannel 0x285278..0x2852ba) pass
            // 1 / 2 / 4 with true; SetNodeFlags 0x272ab5 has no caller (no bl, no data reference);
            // cloneMembers 0x273a0d only copies into a new clone; the ctors store 0x38; the other stores OR
            // bits in or clear 0x38 / 0x80 / 0x100 / 0x200.
            bool boxDirty = false;    // 0x200 definitely set (set by a recompute; cleared by 0x272b05)
            std::optional<std::array<std::array<float, 3>, 2>> box; // +0xd4 cache while 0x200 is clear
        } transform;
        // OG-373: the live scene-node state RetailCityScene's OnAnimate walk reads and writes.
        bool rootParent = false;     // a child of the scene manager's root (the city node, step-4 lights /
                                     // billboard roots); `parent` stays -1 for them
        bool relativeKnown = true;   // false after setRelativeTransformation of an unknown matrix
        std::uint32_t options = 0;   // ISceneNode +0x124 (SetOption 0x27283d)
        std::optional<float> lodTime;          // LODSceneNode +0x160
        std::optional<std::uint32_t> rootTime; // CRootSceneNode +0x1dc
    };
    // OG-373: the scene manager root as the parent of the `rootParent` nodes (its stored absolute matrix and
    // whether its flags have 0x40), set by RetailCityScene before every operation that updates one.
    RetailSceneMatrix rootAbsolute = retailSceneIdentity;
    bool rootChanged = false;
    bool rootIdentity = false; // the root absolute's definitelyIdentity byte (mult34 copies the relative)
    int constructs = 0;
    const CityScene* constructing = nullptr;
    int constructIndex = 0;
    bool constructingGame = false;
    std::vector<Node> nodes;
    int collisions = 0, removedMarkers = 0, hiddenMarkers = 0, lodGroups = 0, replaced = 0;
    // OG-279b: the transform node of every Plane getTransformedBoundingBox CreateStaticBodies made (0x2de536),
    // with the box that call returned (OG-330: compared with the final box in retailVisibilityCityWorld).
    struct CachedBox {
        int node = -1;
        std::optional<std::array<std::array<float, 3>, 2>> box;
    };
    std::vector<CachedBox> cachedBoxes;

    int add(std::uint32_t type, int parent) {
        nodes.push_back({});
        nodes.back().type = type;
        if (constructing) {
            auto& o = nodes.back().origin;
            o.scenePath = constructing->path;
            o.construct = constructs - 1;
            o.index = constructIndex++;
            o.gameFactory = constructingGame;
        }
        const int index = static_cast<int>(nodes.size() - 1);
        if (parent >= 0)
            addChild(parent, index);
        return index;
    }
    void detach(int child) {
        const int parent = nodes[child].parent;
        if (parent < 0)
            return;
        auto& list = nodes[parent].children;
        list.erase(std::find(list.begin(), list.end(), child));
        nodes[child].parent = -1;
    }
    void addChild(int parent, int child) {
        detach(child);
        nodes[child].parent = parent;
        nodes[parent].children.push_back(child);
        // ISceneNode::addChild 0x273479 -> setParent 0x273414: flags |= 0x80. constructScene's own
        // linking is not reconstructed (its nodes' flags start unknown), so only later links count.
        if (!constructing)
            nodes[child].transform.dirty |= 0x80;
    }
    // OG-279b: ISceneNode::updateAbsolutePosition(false) 0x273141. With a parent it recomputes
    // AbsoluteTransformation = parent->getAbsoluteTransformation() (the parent's STORED +0x24) x
    // getRelativeTransformation() when the parent's flags have 0x40 or its own have any 0xbf bit;
    // parentless, AbsoluteTransformation = getRelativeTransformation() when its own have any 0xbf bit.
    // A recompute clears 0x38 (getRelativeTransformation 0x2738b1) and 0x80 and sets 0x240. When the
    // model cannot tell whether it recomputes (unknown flags), the value stays known only if both
    // outcomes agree. Every node class of the city graph uses this ISceneNode implementation
    // (vt+0xd0 resolved for CColladaMeshSceneNode, collada::CSceneNode, CRootSceneNode,
    // CustomBillboardSceneNode, CEmptySceneNode and LODSceneNode).
    // OG-373: a `rootParent` node's parent is the scene manager's root (rootAbsolute / rootChanged).
    void update(int node) {
        auto& t = nodes[node].transform;
        const int parent = nodes[node].parent;
        const bool root = nodes[node].rootParent;
        const bool recompute = t.dirty != 0 || (parent >= 0 && nodes[parent].transform.changed) ||
                               (root && rootChanged);
        std::optional<RetailSceneMatrix> value;
        if (!nodes[node].relativeKnown)
            value.reset();
        else if (root)
            value = rootIdentity ? nodes[node].relative : retailSceneMultiply(rootAbsolute, nodes[node].relative);
        else if (parent < 0)
            value = nodes[node].relative;
        else if (nodes[parent].transform.stored)
            value = retailSceneMultiply(*nodes[parent].transform.stored, nodes[node].relative);
        if (recompute) {
            t.stored = value;
            t.dirty = 0;
            t.changed = true;
            t.boxDirty = true;
            return;
        }
        // Maybe recomputed: 0x40 / 0x200 are set only if it did, so their definite state is unchanged.
        if (t.stored && !(value && *value == *t.stored))
            t.stored.reset();
        if (!t.boxDirty && t.box && !(t.stored && nodes[node].mesh && nodes[node].mesh->rawBoundsCm &&
                                      retailSceneTransformBoxEx(*t.stored, *nodes[node].mesh->rawBoundsCm) == *t.box))
            t.box.reset();
    }
    // ISceneNode::getTransformedBoundingBox 0x272b05 of a CColladaMeshSceneNode (vt+0x34): when 0x200 is
    // set, transformBoxEx(AbsoluteTransformation, getBoundingBox()) into +0xd4 and clear 0x200.
    std::optional<std::array<std::array<float, 3>, 2>> transformedBox(int node) {
        auto& t = nodes[node].transform;
        if (!meshType(node) || !nodes[node].mesh || !nodes[node].mesh->rawBoundsCm)
            throw std::runtime_error("CreateStaticBodies Plane transform node " + nodes[node].uid +
                                     " has no genuine SMesh box for getTransformedBoundingBox.");
        if (t.boxDirty) {
            t.box.reset();
            if (t.stored)
                t.box = retailSceneTransformBoxEx(*t.stored, *nodes[node].mesh->rawBoundsCm);
            t.boxDirty = false;
        }
        return t.box;
    }
    // CCustomSceneManager::CleanParents 0x2d7efd.
    // CCustomSceneManager::CleanParents 0x2d7efd: from `node` up through every ancestor (getParent before the
    // test), each childless one is removed (vt+0x78). OG-373: a root child (the city node) climbs to the root too:
    // emptied, it leaves the root's Children list (the root, never childless here, ends the climb).
    void cleanParents(int node) {
        while (node >= 0) {
            const int parent = nodes[node].parent;
            if (nodes[node].children.empty()) {
                if (nodes[node].rootParent)
                    nodes[node].rootParent = false;
                else
                    detach(node);
            }
            node = parent;
        }
    }
    int nextSibling(int parent, int child) const {
        const auto& list = nodes[parent].children;
        const auto it = std::find(list.begin(), list.end(), child);
        return it == list.end() || it + 1 == list.end() ? -1 : *(it + 1);
    }
    // Original `for (child = begin; child != end;) { current = child; child = child->next; f(current); }`.
    template <class F> void eachChild(int node, F&& f) {
        if (nodes[node].children.empty())
            return;
        int current = nodes[node].children.front();
        while (current >= 0) {
            const int next = nextSibling(node, current);
            f(current);
            current = next;
        }
    }
    bool meshType(int node) const {
        return nodes[node].type == retailVisibilityMeshType || nodes[node].type == retailVisibilitySkinType;
    }
    std::string properties(int node) const {
        // getUserProperty: SNode properties; generated/root nodes have none.
        return nodes[node].source ? nodes[node].source->userProperties : std::string{};
    }
    bool billboard(int node) const {
        const auto value = retailVisibilityProperty(properties(node), "billboard");
        return value && retailBionicAtoi(*value) == 1;
    }

    // CColladaDatabase::constructScene with DefaultFactory or CGameFactory.
    int construct(const CityScene& scene, bool gameFactory) {
        if (scene.hasSceneAnimations)
            throw std::runtime_error("Unsupported animated city scene " + scene.path);
        ++constructs;
        constructing = &scene;
        constructIndex = 0;
        constructingGame = gameFactory;
        struct Done { const CityScene*& c; ~Done() { c = nullptr; } } done{constructing};
        const int root = add(rootType, -1);
        size_t covered = 0;
        for (const auto& visual : scene.visualScenes) {
            if (visual.firstNode != covered || visual.nodeCount > scene.nodes.size() - covered)
                throw std::runtime_error("Invalid visual-scene ranges in " + scene.path);
            const size_t end = covered + visual.nodeCount;
            const int visualNode = add(containerType, root);
            std::vector<std::vector<size_t>> children(visual.nodeCount);
            std::vector<size_t> tops;
            for (size_t i = covered; i < end; ++i) {
                const auto parent = scene.nodes[i].parent;
                if (parent == -1)
                    tops.push_back(i);
                else if (parent < 0 || size_t(parent) < covered || size_t(parent) >= i)
                    throw std::runtime_error("Invalid city scene hierarchy in " + scene.path);
                else
                    children[size_t(parent) - covered].push_back(i);
            }
            std::function<void(size_t, int)> build = [&](size_t index, int parent) {
                const auto& authored = scene.nodes[index];
                if (authored.factorySelector)
                    throw std::runtime_error("Unsupported SNode factory selector in " + scene.path);
                const int container = add(containerType, parent);
                nodes[container].source = &authored;
                nodes[container].uid = authored.name;
                nodes[container].relative = retailSceneRelative(authored);
                nodes[container].origin.translation = authored.translation;
                nodes[container].origin.rotation = authored.rotation;
                nodes[container].origin.scale = authored.scale;
                if (gameFactory && billboard(container))
                    nodes[container].type = billboardType; // CGameFactory::createNode 0x2dbf59
                std::vector<bool> bound(authored.geometry.size());
                int external = 0;
                for (const auto& instance : authored.instances) {
                    if (instance.kind == 3 && instance.geometry) {
                        const auto& ref = authored.geometry.at(*instance.geometry);
                        bound.at(*instance.geometry) = true;
                        if (!ref.sourcePath.empty()) {
                            if (gameFactory)
                                throw std::runtime_error("Unsupported nested external reference in " + scene.path);
                            ++external; // replaced by AddXRef; the container is removed
                            continue;
                        }
                        const auto mesh = std::find_if(scene.meshes.begin(), scene.meshes.end(),
                                                       [&](const CityMesh& m) { return m.name == ref.meshName; });
                        if (mesh == scene.meshes.end())
                            throw std::runtime_error("Missing city mesh " + ref.meshName);
                        const int child = add(retailSceneMeshRuntimeType(scene.path), container);
                        nodes[child].mesh = &*mesh;
                        nodes[child].meshScene = &scene;
                        nodes[child].geometry = &ref;
                        nodes[child].uid = mesh->name;
                        nodes[child].generatedChild = true;
                    } else if (instance.kind == 3) {
                        if (!instance.localSpline || !instance.sourcePath.empty())
                            throw std::runtime_error("Missing city geometry instance binding in " + scene.path);
                    } else if (instance.kind == 4) {
                        // OG-396: getLight's row (util::find<SLight> 0x296845); RetailCityScene::lightState is the
                        // node its ctor 0x2a00f1 builds from it.
                        if (const auto* light = scene.findLight(instance.target))
                            nodes[add(lightType, container)].light = light;
                    } else if (instance.kind == 1 || instance.kind == 2 ||
                               (instance.kind >= 9 && instance.kind <= 11)) {
                        throw std::runtime_error("Unsupported city instance kind " + std::to_string(instance.kind));
                    }
                }
                if (external > 1)
                    throw std::runtime_error("AddXRef dereferences a removed node for two references in " +
                                             scene.path);
                for (const auto child : children[index - covered])
                    build(child, container);
            };
            for (const auto top : tops)
                build(top, visualNode);
            covered = end;
        }
        if (covered != scene.nodes.size())
            throw std::runtime_error("Missing visual-scene grouping in " + scene.path);
        return root;
    }

    // LODSceneNode::addLOD 0x2d2c99; distance compared against stored SQUARED values.
    void addLOD(int lod, int node, float distance) {
        auto& levels = nodes[lod].lod->levels;
        size_t index = 0;
        for (; index != levels.size(); ++index)
            if (distance < levels[index].distanceSquared)
                break;
        levels.insert(levels.begin() + static_cast<std::ptrdiff_t>(index), {distance * distance, node});
        const int parent = nodes[node].parent;
        addChild(lod, node);
        if (parent >= 0)
            cleanParents(parent);
        nodes[node].visible = false;
    }
    int newLod() {
        const int lod = add(retailVisibilityLodType, -1);
        nodes[lod].lod.emplace();
        // OG-279b: parseSceneNodeForLOD 0x2dc676 constructs it parentless with position (0, 0, 0),
        // rotation (0, 0, 0, 1) and scale (1, 1, 1) (literals 0x2dc6d0 / 0x2dc6d4); LODSceneNode's ctor
        // 0x2d2f50 makes no other transform call. The ISceneNode ctor 0x274215 (flags = 0x38, then
        // updateAbsolutePosition at 0x274376) stores getRelativeTransformation() of that TRS and leaves
        // 0x240 set. Nothing updates, attaches or animates it before AddXRef drops it.
        CityNode trs{};
        trs.translation = {0, 0, 0};
        trs.rotation = {0, 0, 0, 1};
        trs.scale = {1, 1, 1};
        auto& t = nodes[lod].transform;
        t.stored = retailSceneRelative(trs);
        t.changed = true;
        t.boxDirty = true;
        ++lodGroups;
        return lod;
    }
    // GS3DStuff::parseSceneNodeForLOD 0x2dc591.
    int parseLOD(int node, int lod) {
        const auto props = properties(node);
        if (const auto value = retailVisibilityProperty(props, "lod")) {
            if (lod < 0)
                lod = newLod();
            addLOD(lod, node, static_cast<float>(retailBionicAtoi(*value) * 100));
        }
        if (retailVisibilityProperty(props, "lodmax")) {
            if (lod < 0) {
                lod = newLod();
                addLOD(lod, node, 0.f);
            }
            // setMaxDistance: no effect once the LOD node is dropped in AddXRef.
        }
        eachChild(node, [&](int child) { lod = parseLOD(child, lod); });
        return lod;
    }
    // GS3DStuff::FindAMesh 0x2dc175: updateAbsolutePosition(false) (vt+0xd0, 0x2dc180) on every node it
    // visits, in preorder, before its type / UID test.
    int findAMesh(int node) {
        update(node);
        if (meshType(node) && nodes[node].uid.find("Plane") == std::string::npos &&
            nodes[node].uid.find("Jump") == std::string::npos)
            return node;
        for (const auto child : nodes[node].children) {
            const int mesh = findAMesh(child);
            if (mesh >= 0)
                return mesh;
        }
        return -1;
    }
    std::vector<RetailVisibilityWorld::StaticBodyMarker> staticBodies;
    int staleStaticBodyTransforms = 0;
    // GS3DStuff::CreateStaticBodies 0x2ddf79: the scene-graph effects, and (OG-279) the values its body
    // branch reads, for the session's CollisionBodyDef definitions (world_host_gs3d.h).
    void createStaticBodies(int node, int owner, int transform, int detachedRoot) {
        update(node); // vt+0xd0 updateAbsolutePosition(false) on entry
        const bool jump = nodes[node].uid.find("Jump") != std::string::npos;
        if (meshType(node) && (nodes[node].uid.find("Plane") != std::string::npos || jump)) {
            nodes[node].visible = false;
            ++hiddenMarkers;
            // getMesh()->getMeshBuffer(0)->getVertexCount() (0x2de03c..): CColladaMeshBuffer::getVertexCount
            // 0x2a1679 returns its SMesh's +4 vertex count when SMesh+0 is non-zero (city_assets requires
            // SMesh+0 == 1: one interleaved stream every buffer shares), i.e. `positions.size()` for buffer 0.
            if (!nodes[node].mesh || nodes[node].mesh->buffers.empty())
                throw std::runtime_error("CreateStaticBodies marker " + nodes[node].uid + " has no mesh buffer 0.");
            if (nodes[node].mesh->positions.size() != 4)
                return;
            if (transform < 0)
                throw std::runtime_error("Original CreateStaticBodies dereferences a NULL transform node.");
            RetailVisibilityWorld::StaticBodyMarker marker;
            marker.lod = nodes[detachedRoot].lod.has_value();
            const auto current = nodes[node].transform.stored;
            update(transform); // the transform node's vt+0xd0 (0x2de0ec)
            const auto placement = nodes[transform].transform.stored;
            std::optional<std::array<std::array<float, 3>, 2>> box;
            if (!jump) {
                box = transformedBox(transform); // vt+0x34 (0x2de536)
                cachedBoxes.push_back({transform, box});
            }
            // OG-279b: false only if a value rests on constructScene's construction-time history.
            marker.freshPlacement = current && placement && (jump || box);
            if (!marker.freshPlacement)
                ++staleStaticBodyTransforms;
            marker.jump = jump;
            marker.uid = nodes[node].uid;
            marker.mesh = nodes[node].mesh;
            if (current)
                marker.current = *current;
            if (placement)
                marker.placement = *placement;
            if (box)
                marker.placementBox = *box;
            if (owner < 0)
                throw std::runtime_error("Original CreateStaticBodies dereferences a NULL owner node.");
            if (nodes[owner].collision < 0)
                nodes[owner].collision = collisions++;
            marker.collision = nodes[owner].collision;
            staticBodies.push_back(std::move(marker));
            const int parent = nodes[node].parent;
            detach(node);
            ++removedMarkers;
            if (parent >= 0)
                cleanParents(parent);
            return;
        }
        eachChild(node, [&](int child) { createStaticBodies(child, owner, transform, detachedRoot); });
    }
    // GS3DStuff::AddXRef 0x2deebd.
    void addXRef(const CityAssets& city, int node) {
        update(node); // OG-279b: vt+0xd0 updateAbsolutePosition(false) on entry (0x2deef4)
        if (nodes[node].type == containerType) {
            bool wasReplaced = false;
            if (const auto* source = nodes[node].source) {
                for (const auto& instance : source->instances) {
                    if (instance.kind != 3 || instance.sourcePath.empty())
                        continue;
                    const auto library = city.geometryLibraries.find(instance.sourcePath);
                    if (library == city.geometryLibraries.end())
                        throw std::runtime_error("Missing external city library " + instance.sourcePath);
                    const int xref = construct(library->second, true);
                    const int lod = parseLOD(xref, -1);
                    CityNode placement = *source;
                    nodes[xref].relative = retailSceneRelative(placement, true);
                    nodes[xref].transform.dirty |= 0x30; // vt+0xb4 setPosition / vt+0xac setRotation (0x2df028 / 0x2df040)
                    nodes[xref].origin.placed = true;
                    nodes[xref].origin.translation = placement.translation;
                    nodes[xref].origin.rotation = placement.rotation;
                    nodes[xref].origin.scale = {1, 1, 1};
                    const int parent = nodes[node].parent;
                    if (parent < 0)
                        throw std::runtime_error("Original AddXRef dereferences a NULL parent.");
                    if (lod >= 0) {
                        const auto& levels = nodes[lod].lod->levels;
                        for (const auto& level : levels) {
                            if (!nodes[level.node].source)
                                throw std::runtime_error("LOD level without an SNode in " + instance.sourcePath);
                            CityNode moved = *nodes[level.node].source;
                            moved.translation = source->translation;
                            moved.rotation = source->rotation;
                            nodes[level.node].relative = retailSceneRelative(moved);
                            // setLODNodesPosition 0x2d2be9 / setLODNodesRotation 0x2d2bad: each level's
                            // vt+0xb4 setPosition / vt+0xac setRotation.
                            nodes[level.node].transform.dirty |= 0x30;
                            nodes[level.node].origin.placed = true;
                            nodes[level.node].origin.translation = moved.translation;
                            nodes[level.node].origin.rotation = moved.rotation;
                            nodes[level.node].origin.scale = moved.scale;
                        }
                        const int level0 = levels.at(0).node;
                        nodes[level0].visible = true;
                        const int mesh = findAMesh(level0);
                        if (billboard(level0)) {
                            createStaticBodies(xref, level0, mesh, lod);
                            nodes[level0].visible = false;
                        } else {
                            createStaticBodies(xref, mesh, mesh, lod);
                        }
                        const int old = nodes[level0].parent;
                        addChild(parent, level0);
                        if (old >= 0)
                            cleanParents(old);
                    } else {
                        const int mesh = findAMesh(xref);
                        createStaticBodies(xref, mesh, mesh, xref);
                        addChild(parent, xref);
                    }
                    detach(node);
                    cleanParents(parent);
                    wasReplaced = true;
                    ++replaced;
                }
            }
            if (nodes[node].parent >= 0 && nodes[node].children.empty()) {
                const int parent = nodes[node].parent;
                detach(node);
                cleanParents(parent);
                return;
            }
            if (wasReplaced)
                return;
        }
        eachChild(node, [&](int child) { addXRef(city, child); });
    }
};
} // namespace

// ---------------------------------------------------------------------------
// OG-373: RetailCityScene, the reconstruction kept live (retail_visibility.h).
struct RetailCityScene::Impl {
    const CityAssets& city;
    CityGraph g;
    int cityNode = -1;
    std::size_t parts = 0;
    bool built = false;
    std::vector<int> order;    // exported index -> internal identity (buildWorld)
    std::vector<int> exported; // internal identity -> exported index (-1: not exported)
    std::vector<int> lights;   // internal identities, step-4 getSceneNodesFromType order
    // OG-396: each light's collada::CLightSceneNode words (lightState), in `lights` order. The ctor's state depends
    // only on the node's SLight row (its construction-time +0x24 is the recomposed identity relative), so it is built
    // when load step 4 lists the lights; nothing touches a light's words between constructScene and then.
    std::vector<RetailLightSceneNodeState> lightStates;
    std::vector<int> billboards; // internal identities, BuildRootNodes order
    std::vector<std::uint32_t> billboardExported;
    std::vector<std::unique_ptr<RetailCustomBillboard>> billboardState; // NULL: DefaultFactory root
    std::vector<std::uint32_t> walk;
    // The original's per-call context of the billboard subtree walk.
    const RetailVisibilityHost* visibility = nullptr;

    explicit Impl(const CityAssets& c) : city(c) {}

    void setRoot(const RetailCityScene::RootParent& root) {
        g.rootAbsolute = root.absolute;
        g.rootChanged = root.changed;
        g.rootIdentity = root.identity;
    }
    std::uint32_t identity(int node) const {
        return static_cast<std::uint32_t>(built && exported[static_cast<std::size_t>(node)] >= 0
                                              ? exported[static_cast<std::size_t>(node)]
                                              : node);
    }
    // ISceneNode +0x12c of a node the walk reaches. Before load step 4 the model's own flag, except that a
    // CustomBillboardSceneNode is hidden from its ctor (0x2f7bf1 ends in setParent(NULL) 0x2f79e5, which hides
    // it; nothing shows one before BuildRootNodes: AddXRef's LOD branch shows level 0 and hides it again for a
    // billboard). The model's `visible` keeps the AddXRef / LOD / CreateStaticBodies flags only (the OG-144
    // oracle input, NodeOrigin::visible). After load step 4 a billboard subtree's flags are updateVisibility's.
    bool visible(int node, bool billboardSubtree) const {
        if (billboardSubtree) {
            if (!visibility)
                throw std::logic_error("RetailCityScene: a billboard subtree walk without the updateVisibility host.");
            const auto id = exported.at(static_cast<std::size_t>(node));
            if (id < 0)
                throw std::logic_error("RetailCityScene: a billboard subtree node outside the exported city graph.");
            return visibility->visible(static_cast<std::uint32_t>(id));
        }
        return g.nodes[node].visible && g.nodes[node].type != billboardType;
    }
    bool meshNode(int node) const { return g.nodes[node].mesh != nullptr; }
    // ISceneNode::OnAnimate 0x273335: +0x12c, GetOption(1) 0x27285d, the animators (+0xfc: none in the city),
    // updateAbsolutePosition(false) (vt+0xd0, 0x273141), every child's vt+0x14 in Children order (the original
    // reads `next` after the call: a child's own OnAnimate does not change its parent's list here), then
    // flags &= ~0x40 (0x273392).
    void base(int node, std::uint32_t time, bool billboardSubtree) {
        if (!visible(node, billboardSubtree) || (g.nodes[node].options & 1u))
            return;
        g.update(node);
        const auto children = g.nodes[node].children;
        for (const auto child : children)
            animate(child, time, billboardSubtree);
        g.nodes[node].transform.changed = false;
    }
    // The node's own OnAnimate (vt+0x14) by its class.
    void animate(int node, std::uint32_t time, bool billboardSubtree) {
        walk.push_back(identity(node));
        const auto type = g.nodes[node].type;
        if (meshNode(node)) {
            // CColladaMeshSceneNode::OnAnimate 0x2a2749 (both 'daem' and the database-path filtered 'emty' mesh
            // nodes: getType is not the class): +0x12c clear returns; otherwise ISceneNode::OnAnimate, then the
            // mesh's vt+0x28 (the plain city CColladaMesh: IColladaMesh::onAnimate 0x2b2e0d, `bx lr`).
            if (type == retailVisibilitySkinType)
                throw std::logic_error("CSkinnedMeshSceneNode::OnAnimate 0x2b25cd on a city node: no skinned city mesh "
                                       "is reconstructed.");
            if (!visible(node, billboardSubtree))
                return;
            base(node, time, billboardSubtree);
            return;
        }
        switch (type) {
        case retailVisibilityLodType:
            // LODSceneNode::OnAnimate 0x2d29a9: +0x160 = __aeabi_ui2f(time); no visibility test, no base call.
            g.nodes[node].lodTime = static_cast<float>(time);
            return;
        case rootType:
            // CRootSceneNode::OnAnimate 0x29c541: +0x1d8 is 1 (ctor 0x29d1ba; no other store reaches a city root),
            // so the +0x64 ISceneNode's OnAnimate runs; then +0x1dc = time.
            base(node, time, billboardSubtree);
            g.nodes[node].rootTime = time;
            return;
        case billboardType:
            if (!visible(node, billboardSubtree)) {
                // CustomBillboardSceneNode::OnAnimate 0x2f800d, hidden (vt+0x48 false): +0x208 = time only.
                const auto found = std::find(billboards.begin(), billboards.end(), node);
                if (found != billboards.end() && billboardState[static_cast<std::size_t>(found - billboards.begin())])
                    animateCustomBillboard(static_cast<std::size_t>(found - billboards.begin()), time, nullptr);
                else
                    hiddenBillboardTimes[node] = time;
                return;
            }
            throw std::logic_error("CustomBillboardSceneNode::OnAnimate 0x2f800d on a visible billboard below the city "
                                   "node: the ctor hides every one before BuildRootNodes moves it to the root.");
        case lightType:   // irr::collada::CLightSceneNode keeps ISceneNode::OnAnimate 0x273335
        case containerType: // irr::collada::CSceneNode 0x4a06a8
        case emptyType:     // CEmptySceneNode 0x48aa80 (the city node)
            base(node, time, billboardSubtree);
            return;
        default:
            throw std::logic_error("OnAnimate of a city node of unknown class (getType " + std::to_string(type) + ").");
        }
    }
    // +0x208 of CustomBillboardSceneNodes the walk met hidden before load step 4 (no RetailCustomBillboard yet).
    std::map<int, std::uint32_t> hiddenBillboardTimes;

    // CustomBillboardSceneNode::OnAnimate 0x2f800d on billboard root `i` (RetailCustomBillboard::onAnimate).
    // Visible: setRotation(camera-facing) (vt+0xac: TRS rotation, flags |= 0x10), no parent (the ctor's
    // setParent(NULL); nothing sets one on a city billboard), then CRootSceneNode::OnAnimate(time).
    void animateCustomBillboard(std::size_t i, std::uint32_t time,
                                const std::function<RetailCityScene::BillboardCamera()>* camera) {
        auto& state = *billboardState[i];
        const int node = billboards[i];
        const bool shown = built && camera ? visible(node, true) : false;
        state.setVisible(shown);
        RetailCustomBillboard::AnimateInput input;
        input.time = time;
        if (shown) {
            const auto view = (*camera)();
            input.cameraPosition = view.position;
            input.cameraTarget = view.target;
        }
        const auto result = state.onAnimate(input);
        if (!result.ran)
            return;
        if (result.position)
            throw std::logic_error("CustomBillboardSceneNode::OnAnimate 0x2f800d: a city billboard with a parent.");
        auto& n = g.nodes[node];
        n.origin.rotation = result.rotation;
        CityNode trs{};
        trs.translation = n.origin.translation;
        trs.rotation = n.origin.rotation;
        trs.scale = n.origin.scale;
        n.relative = retailSceneRelative(trs); // getRelativeTransformation 0x2738b1 (mask 0x10: recomposed)
        n.relativeKnown = true;
        n.transform.dirty |= 0x10;
        base(node, result.rootAnimateTime, true); // CRootSceneNode::OnAnimate 0x29c541 (+0x1d8 == 1)
        n.rootTime = result.rootAnimateTime;
    }

    RetailCityScene::NodeState state(int node) const {
        RetailCityScene::NodeState s;
        const auto& n = g.nodes[static_cast<std::size_t>(node)];
        s.type = n.type;
        s.visible = n.visible && n.type != billboardType;
        s.options = n.options;
        s.absolute = n.transform.stored;
        s.changed = n.transform.changed;
        s.lodTime = n.lodTime;
        s.rootTime = n.rootTime;
        s.attached = n.parent >= 0 || n.rootParent;
        return s;
    }
    // collectAllNodes 0x219535's listing below `node`: not 'emty' / 'dmmy' / 'daen' / 'smgr' (a database-path
    // filtered mesh is 'emty'; a CustomBillboardSceneNode is 'daer').
    bool lists(int node) const {
        const auto type = g.nodes[node].type;
        if (type != emptyType && type != containerType)
            return true;
        for (const auto child : g.nodes[node].children)
            if (lists(child))
                return true;
        return false;
    }
};

RetailCityScene::RetailCityScene(const CityAssets& city) : impl(std::make_unique<Impl>(city)) {}
RetailCityScene::~RetailCityScene() = default;

bool RetailCityScene::loadPart(std::size_t part) {
    auto& s = *impl;
    if (s.built)
        throw std::logic_error("GS3DStuff::loadCityPart after load step 4 built the city.");
    if (part != s.parts || part >= s.city.districts.size())
        throw std::logic_error("GS3DStuff::loadCityPart out of cityparts.array order.");
    ++s.parts;
    const auto& district = s.city.districts[part];
    if (district.scene.path.empty())
        return false; // constructScene returns NULL and loadCityPart returns
    auto& g = s.g;
    const int root = g.construct(district.scene, false);
    g.addXRef(s.city, root);
    bool created = false;
    if (s.cityNode < 0) {
        s.cityNode = g.add(emptyType, -1); // addEmptySceneNode(NULL, -1) 0x2df2c8
        // CEmptySceneNode(int) 0x2588dd: the ISceneNode ctor 0x274215 (TRS 0 / identity / 1, flags 0x38) ends in
        // updateAbsolutePosition 0x274376, parentless: +0x24 = the recomposed identity relative, flags 0x240; then
        // addEmptySceneNode 0x2187c5's root addChild (vt+0x6c): setParent 0x273415, flags |= 0x80.
        auto& city = g.nodes[static_cast<std::size_t>(s.cityNode)];
        city.rootParent = true;
        city.transform.stored = retailSceneIdentity;
        city.transform.dirty = 0x80;
        city.transform.changed = true;
        city.transform.boxDirty = true;
        created = true;
    }
    g.addChild(s.cityNode, root); // city->addChild(part) 0x2df2a0
    return created;
}

bool RetailCityScene::hasCityNode() const { return impl->cityNode >= 0; }

RetailVisibilityWorld RetailCityScene::buildWorld(const RootParent& rootParent) {
    auto& s = *impl;
    if (s.built)
        throw std::logic_error("GS3DStuff::load step 4 ran twice (RetailCityScene::buildWorld).");
    if (s.cityNode < 0)
        throw std::runtime_error("No retail city part constructed a scene.");
    s.setRoot(rootParent);
    auto& g = s.g;
    const int cityNode = s.cityNode;
    RetailVisibilityWorld world;
    for (const auto& district : s.city.districts)
        for (const auto& spawn : district.spawnPoints)
            world.spawnPositions.push_back(spawn.position);
    // Absolute transforms (updateAbsolutePosition in preorder) for the final graph.
    std::vector<RetailSceneMatrix> absolute(g.nodes.size(), retailSceneIdentity);
    std::function<void(int)> place = [&](int node) {
        for (const auto child : g.nodes[node].children) {
            absolute[child] = retailSceneMultiply(absolute[node], g.nodes[child].relative);
            place(child);
        }
    };
    place(cityNode);
    // load step 4: lights to the scene root (getSceneNodesFromType preorder).
    std::vector<int> lights;
    std::function<void(int)> findLights = [&](int node) {
        if (g.nodes[node].type == lightType)
            lights.push_back(node);
        for (const auto child : g.nodes[node].children)
            findLights(child);
    };
    findLights(cityNode);
    for (const auto light : lights) {
        const int parent = g.nodes[light].parent;
        g.detach(light);
        // OG-373: root addChild 0x2dfd50 (setParent: flags |= 0x80), then, after CleanParents,
        // setRelativeTransformation(getAbsoluteTransformation()) 0x2dfd6e: the relative matrix is the light's
        // stored +0x24 (unknown when the model does not know it) and flags &= ~0x38.
        auto& n = g.nodes[light];
        n.rootParent = true;
        n.transform.dirty = (n.transform.dirty | 0x80) & ~0x38u;
        if (parent >= 0)
            g.cleanParents(parent);
        n.relativeKnown = n.transform.stored.has_value();
        if (n.transform.stored)
            n.relative = *n.transform.stored;
    }
    {
        // OG-279b staleBoundsRisk: the boxes CreateStaticBodies' Plane branch cached (getTransformedBoundingBox
        // 0x272b05 clears 0x200) while the transform node was detached (xref / LOD root parentless) reach
        // BuildRootNodes only if no recompute set 0x200 again before it reads the node's box. Counted: such
        // reads where 0x200 is not definitely set and the cache is unknown or differs from the final box.
        // OctTreeAABB::BuildRootNodes 0x2dbbc9 (load step 4): updateAbsolutePosition(false) on entry, return
        // at a billboard root, else read a mesh node's getTransformedBoundingBox, then the children. The
        // model assumes no other transform / box call on these nodes between load steps 3 and 4.
        std::vector<std::uint8_t> cached(g.nodes.size());
        for (const auto& entry : g.cachedBoxes) {
            cached[entry.node] = 1;
            // OG-330: how many of those cached boxes the final graph made wrong (unknown or different from
            // the box of the node's final AbsoluteTransformation); staleBoundsRisk counts the ones BuildRootNodes
            // could still read, so a 0 risk over a non-zero count shows the check is not vacuous.
            if (!entry.box ||
                *entry.box != retailSceneTransformBoxEx(absolute[entry.node], *g.nodes[entry.node].mesh->rawBoundsCm))
                ++world.assumptions.planeBoxCachesChangedByFinalGraph;
        }
        std::function<void(int)> build = [&](int node) {
            g.update(node);
            if (g.billboard(node))
                return;
            if (cached[node]) {
                const auto& t = g.nodes[node].transform;
                if (!t.boxDirty &&
                    (!t.box || *t.box != retailSceneTransformBoxEx(absolute[node], *g.nodes[node].mesh->rawBoundsCm)))
                    ++world.assumptions.staleBoundsRisk;
            }
            g.eachChild(node, build);
        };
        build(cityNode);
    }
    // Export the reachable graph in preorder.
    std::vector<int> exported(g.nodes.size(), -1);
    std::vector<int> order;
    std::function<void(int)> collect = [&](int node) {
        exported[node] = static_cast<int>(order.size());
        order.push_back(node);
        for (const auto child : g.nodes[node].children)
            collect(child);
    };
    collect(cityNode);
    world.graph.resize(order.size());
    world.uids.resize(order.size());
    world.meshBindings.resize(order.size());
    world.origins.resize(order.size());
    for (size_t i = 0; i < order.size(); ++i) {
        const auto& source = g.nodes[order[i]];
        auto& node = world.graph[i];
        node.type = source.type;
        for (const auto child : source.children)
            node.children.push_back(static_cast<std::uint32_t>(exported[child]));
        node.billboardProperty = g.billboard(order[i]);
        node.collision = source.collision;
        world.uids[i] = source.uid;
        world.origins[i] = source.origin;
        world.origins[i].visible = source.visible;
        world.origins[i].relative = source.relative;
        if (source.mesh)
            world.meshBindings[i] = {source.mesh, source.meshScene, source.geometry, absolute[order[i]]};
        const bool root = node.billboardProperty || node.type == retailVisibilityMeshType ||
                          node.type == retailVisibilitySkinType || node.type == retailVisibilityLodType;
        if (!root)
            continue;
        // OG-139: CustomBillboardSceneNode and collada::CSceneNode both resolve
        // getBoundingBox to CEmptySceneNode 0x2587c5 (executed, BILLBOARD.md).
        std::array<std::array<float, 3>, 2> local = retailEmptySceneNodeBox;
        if (g.meshType(order[i])) {
            if (!source.mesh || !source.mesh->rawBoundsCm)
                throw std::runtime_error("Missing genuine SMesh box for city mesh " + source.uid);
            local = *source.mesh->rawBoundsCm;
        } else if (source.type != billboardType && source.type != containerType) {
            throw std::runtime_error("Unsupported city visibility root node class.");
        }
        if (node.billboardProperty)
            world.billboardRoots.push_back(
                {static_cast<std::uint32_t>(i), source.type == billboardType, absolute[order[i]]});
        const auto box = retailSceneTransformBoxEx(absolute[order[i]], local);
        node.transformedBounds = {box[0], box[1]};
    }
    world.cityRoot = 0;
    for (const auto light : lights)
        world.lights.push_back(static_cast<std::uint32_t>(light)); // internal identities (moved off the city)
    world.collisionOwners = g.collisions;
    world.removedMarkers = g.removedMarkers;
    world.hiddenMarkers = g.hiddenMarkers;
    world.staticBodies = g.staticBodies; // OG-279
    world.assumptions.staleStaticBodyTransforms = g.staleStaticBodyTransforms;
    world.lodGroups = g.lodGroups;
    world.replacedXRefs = g.replaced;
    world.roots = retailVisibilityBuildRoots(world.graph, world.cityRoot, world.spawnPositions);

    // OG-373: BuildRootNodes' scene-graph effects on the live nodes, in its preorder (the export above keeps
    // the pre-move graph). Mesh / skin / LOD roots: setVisible(false) 0x2dbca0, then SetOption(1,
    // getAnimators().size == 0) 0x2dbcd8 (no city node has an animator: option 1 set). Billboard roots:
    // setVisible(false) 0x2dbd64, then the root's addChild 0x2dbda8 (setParent: flags |= 0x80) and
    // CleanParents(old parent) 0x2dbdb0.
    s.order = order;
    s.exported = exported;
    s.lights = lights;
    for (const auto light : lights) {
        const auto* row = g.nodes[static_cast<std::size_t>(light)].light;
        if (!row)
            throw std::logic_error("collada::CColladaFactory::createLight 0x29d375: a city 'lght' node without its SLight "
                                   "row (getLight 0x296879).");
        s.lightStates.push_back(retailColladaLightSceneNode(*row)); // collada::CLightSceneNode ctor 0x2a00f1
    }
    std::size_t nextBillboard = 0;
    for (const auto hidden : world.roots.hiddenNodes) {
        const int node = order.at(hidden);
        auto& n = g.nodes[static_cast<std::size_t>(node)];
        n.visible = false;
        if (nextBillboard < world.roots.billboardNodes.size() && world.roots.billboardNodes[nextBillboard] == hidden) {
            ++nextBillboard;
            const int parent = n.parent;
            g.detach(node);
            n.rootParent = true;
            n.transform.dirty |= 0x80;
            if (parent >= 0)
                g.cleanParents(parent);
            s.billboards.push_back(node);
            s.billboardExported.push_back(hidden);
            if (n.type == billboardType) {
                auto state = std::make_unique<RetailCustomBillboard>();
                // The +0x208 time the walk stored while the node was below the city (hidden from the ctor).
                if (const auto found = s.hiddenBillboardTimes.find(node); found != s.hiddenBillboardTimes.end()) {
                    RetailCustomBillboard::AnimateInput input;
                    input.time = found->second;
                    state->onAnimate(input);
                }
                s.billboardState.push_back(std::move(state));
            } else {
                s.billboardState.push_back(nullptr);
            }
        } else {
            n.options |= 1u; // SetOption(1, true)
        }
    }
    if (nextBillboard != world.roots.billboardNodes.size())
        throw std::logic_error("BuildRootNodes: billboard roots out of the hidden-node order.");
    s.hiddenBillboardTimes.clear();
    // GS3DStuff::SetVisibility(city, true) 0x2dc038: every node of the city subtree (preorder, the billboard roots
    // already moved away) whose getMaterialCount (vt+0x98) is not 0 is setVisible(true): the mesh nodes with
    // buffers (CColladaMeshSceneNode); containers, roots, LOD nodes and the city node keep ISceneNode's 0.
    std::function<void(int)> show = [&](int node) {
        auto& n = g.nodes[static_cast<std::size_t>(node)];
        if (n.mesh && !n.mesh->buffers.empty())
            n.visible = true;
        for (const auto child : n.children)
            show(child);
    };
    show(cityNode);
    s.built = true;
    return world;
}

void RetailCityScene::detachCompiled(const std::vector<std::uint32_t>& registeredNodes) {
    auto& s = *impl;
    if (!s.built)
        throw std::logic_error("CCustomSceneManager::compileBatch before load step 4 built the city.");
    for (const auto node : registeredNodes)
        s.g.cleanParents(s.order.at(node)); // CleanParents 0x2d7efd of the released node
}

std::size_t RetailCityScene::lightCount() const { return impl->lights.size(); }
std::size_t RetailCityScene::billboardRootCount() const { return impl->billboards.size(); }
std::uint32_t RetailCityScene::billboardRootNode(std::size_t i) const { return impl->billboardExported.at(i); }

bool RetailCityScene::lightListsNodes(std::size_t i) const {
    return impl->lists(impl->lights.at(i)); // 'lght' is listed
}

bool RetailCityScene::billboardListsNodes(std::size_t i) const { return impl->lists(impl->billboards.at(i)); }

void RetailCityScene::animateCity(std::uint32_t timeMs, const RootParent& root) {
    auto& s = *impl;
    if (s.cityNode < 0)
        throw std::logic_error("ISceneNode::OnAnimate on the city node before loadCityPart created it.");
    s.setRoot(root);
    s.walk.clear();
    s.visibility = nullptr;
    s.animate(s.cityNode, timeMs, false); // CEmptySceneNode: ISceneNode::OnAnimate 0x273335
}

void RetailCityScene::animateLight(std::size_t i, std::uint32_t timeMs, const RootParent& root) {
    auto& s = *impl;
    s.setRoot(root);
    s.walk.clear();
    s.visibility = nullptr;
    s.animate(s.lights.at(i), timeMs, false); // collada::CLightSceneNode: ISceneNode::OnAnimate 0x273335
}

void RetailCityScene::animateBillboardRoot(std::size_t i, std::uint32_t timeMs, const RootParent& root,
                                           const RetailVisibilityHost& visibility,
                                           const std::function<BillboardCamera()>& camera) {
    auto& s = *impl;
    const int node = s.billboards.at(i);
    s.setRoot(root);
    s.walk.clear();
    s.visibility = &visibility;
    struct Reset {
        const RetailVisibilityHost*& v;
        ~Reset() { v = nullptr; }
    } reset{s.visibility};
    s.walk.push_back(s.identity(node));
    if (s.billboardState[i]) {
        s.animateCustomBillboard(i, timeMs, &camera); // CustomBillboardSceneNode::OnAnimate 0x2f800d
        return;
    }
    s.base(node, timeMs, true); // a DefaultFactory collada::CSceneNode root: ISceneNode::OnAnimate 0x273335
}

RetailCityScene::NodeState RetailCityScene::exportedNode(std::uint32_t node) const {
    if (!impl->built)
        throw std::logic_error("RetailCityScene: exported nodes before load step 4.");
    return impl->state(impl->order.at(node));
}

RetailCityScene::NodeState RetailCityScene::lightNode(std::size_t i) const { return impl->state(impl->lights.at(i)); }

RetailLightSceneNodeState& RetailCityScene::lightState(std::size_t i) { return impl->lightStates.at(i); }

const RetailLightSceneNodeState& RetailCityScene::lightState(std::size_t i) const { return impl->lightStates.at(i); }

const RetailCustomBillboard* RetailCityScene::customBillboard(std::size_t i) const {
    return impl->billboardState.at(i).get();
}

RetailCityScene::NodeState RetailCityScene::cityNode() const {
    if (impl->cityNode < 0)
        throw std::logic_error("RetailCityScene: no city node.");
    return impl->state(impl->cityNode);
}

const std::vector<std::uint32_t>& RetailCityScene::lastWalk() const { return impl->walk; }

RetailVisibilityWorld retailVisibilityCityWorld(const CityAssets& city) {
    // load step 3: loadCityVisual for every part; load step 4: the city build.
    RetailCityScene scene(city);
    for (std::size_t part = 0; part < city.districts.size(); ++part)
        scene.loadPart(part);
    return scene.buildWorld();
}
