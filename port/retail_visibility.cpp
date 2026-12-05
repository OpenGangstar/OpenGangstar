#include "retail_visibility.h"
#include "retail_billboard.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <stdexcept>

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

RetailVisibilityFrustum retailVisibilityFrustum(const RetailVisibilityCamera& camera) {
    // recalculateProjectionMatrix 0x25696d (perspective branch).
    const auto projection =
        retailVisibilityPerspective(camera.fovRadians, camera.aspect, camera.nearValue, camera.farValue);
    // OnRegisterSceneNode 0x256fbd.
    const auto& pos = camera.position;
    const auto direction = retailSceneNormalizeVector(
        {camera.target[0] - pos[0], camera.target[1] - pos[1], camera.target[2] - pos[2]});
    auto up = retailSceneNormalizeVector(camera.up);
    const float dp = absolute((up[0] * direction[0] + direction[1] * up[1]) + direction[2] * up[2]);
    if (dp + 0.000001f >= 1.f && dp - 0.000001f <= 1.f)
        up[0] = up[0] + 0.5f;
    const auto view = retailVisibilityLookAt(pos, camera.target, up);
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

constexpr std::uint32_t rootType = 0x72656164;      // 'daer' CRootSceneNode
constexpr std::uint32_t containerType = 0x6e656164; // 'daen' CSceneNode (colladaSceneNode)
constexpr std::uint32_t lightType = 0x7468676c;     // 'lght'
constexpr std::uint32_t emptyType = 0x79746d65;     // 'emty' CEmptySceneNode (city)
constexpr std::uint32_t billboardType = 0x6c6c6962; // native tag: CGameFactory CustomBillboardSceneNode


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
    };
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
    void update(int node) {
        auto& t = nodes[node].transform;
        const int parent = nodes[node].parent;
        const bool recompute = t.dirty != 0 || (parent >= 0 && nodes[parent].transform.changed);
        std::optional<RetailSceneMatrix> value;
        if (parent < 0)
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
    void cleanParents(int node) {
        while (node >= 0) {
            const int parent = nodes[node].parent;
            if (nodes[node].children.empty())
                detach(node);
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
                        if (std::find(scene.lightUids.begin(), scene.lightUids.end(), instance.target) !=
                            scene.lightUids.end())
                            add(lightType, container);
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

RetailVisibilityWorld retailVisibilityCityWorld(const CityAssets& city) {
    CityGraph g;
    RetailVisibilityWorld world;
    // load step 3: loadCityVisual for every part, then spawn points of every part.
    int cityNode = -1;
    for (const auto& district : city.districts) {
        if (district.scene.path.empty())
            continue; // constructScene returns NULL and loadCityPart returns
        const int root = g.construct(district.scene, false);
        g.addXRef(city, root);
        if (cityNode < 0)
            cityNode = g.add(emptyType, -1); // addEmptySceneNode(0, -1)
        g.addChild(cityNode, root);
    }
    if (cityNode < 0)
        throw std::runtime_error("No retail city part constructed a scene.");
    for (const auto& district : city.districts)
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
        if (parent >= 0)
            g.cleanParents(parent);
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
    world.staticBodies = std::move(g.staticBodies); // OG-279
    world.assumptions.staleStaticBodyTransforms = g.staleStaticBodyTransforms;
    world.lodGroups = g.lodGroups;
    world.replacedXRefs = g.replaced;
    world.roots = retailVisibilityBuildRoots(world.graph, world.cityRoot, world.spawnPositions);
    return world;
}
