#include "retail_billboard.h"

#include "retail_actor_heading.h"
#include "retail_vehicle.h"

#include <cmath>
#include <cstring>

namespace {
using Point = RetailBillboardPoint;

// The original negates with a sign-bit XOR (adds 0x80000000), never 0 - x.
float negate(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    bits ^= 0x80000000u;
    std::memcpy(&value, &bits, sizeof bits);
    return value;
}

constexpr std::uint32_t meshTag = 0x6d656164;        // 'daem' CColladaMeshSceneNode
constexpr std::uint32_t skinnedMeshTag = 0x73656164; // 'daes' CSkinnedMeshSceneNode
} // namespace

RetailBillboardBox retailBillboardTransformedBox(const RetailSceneMatrix& absolute, const RetailBillboardBox& local) {
    return retailSceneTransformBoxEx(absolute, local);
}

void RetailBillboardMaterial::setType(std::uint32_t value) {
    if (type == value)
        return;
    type = value;
    state.dirtyFlags |= 1;
}

void RetailBillboardMaterial::setTexture(std::uint32_t layer, std::uint64_t texture) {
    if (layer > 3 || textures[layer] == texture)
        return;
    state.dirtyFlags |= 2;
    textures[layer] = texture; // grab(new) then drop(old): ownership stays with the host
}

// ---------------------------------------------------------------------------
void RetailCustomBillboard::setParent(std::uint64_t parent) {
    if (parent) {
        if (billboardParent != parent) {
            billboardParent = parent;
            activateAnimation();
            setVisible(true);
        }
    } else {
        billboardParent = 0;
        setVisible(false);
    }
}

void RetailCustomBillboard::setLength(std::uint32_t length, std::optional<std::uint32_t> clipLength) {
    animationLength = clipLength ? *clipLength : length;
}

RetailSceneQuaternion retailCustomBillboardRotation(const Point& camera, const Point& target) {
    // Literal OnAnimate 0x2f800d operand order: cross products are (-a)*b + c*d
    // with sign-bit negation, normalize is vector3d::normalize 0x20a2d1.
    const Point up{0.f, 0.f, 1.f};
    Point forward{target[0] - camera[0], target[1] - camera[1], 0.f};
    forward = retailSceneNormalizeVector(forward);
    const float fx = forward[0], fy = forward[1], fz = forward[2];
    Point right{negate(up[1]) * fz + up[2] * fy, negate(up[2]) * fx + fz * up[0], fy * negate(up[0]) + up[1] * fx};
    right = retailSceneNormalizeVector(right);
    const float rx = right[0], ry = right[1], rz = right[2];
    Point newUp{negate(fy) * rz + fz * ry, negate(fz) * rx + rz * fx, ry * negate(fx) + fy * rx};
    newUp = retailSceneNormalizeVector(newUp);
    std::array<float, 16> m{};
    m[0] = rx;
    m[1] = ry;
    m[2] = rz;
    m[4] = fx;
    m[5] = fy;
    m[6] = fz;
    m[8] = newUp[0];
    m[9] = newUp[1];
    m[10] = newUp[2];
    m[15] = 1.f;
    return retailActorQuaternionFromMatrix(m);
}

RetailCustomBillboard::AnimateResult RetailCustomBillboard::onAnimate(const AnimateInput& input) {
    AnimateResult result;
    if (visibleFlag) {
        result.ran = true;
        // getAbsolutePosition() is read first; its value is unused.
        result.rotation = retailCustomBillboardRotation(input.cameraPosition, input.cameraTarget);
        if (billboardParent) {
            Point position = input.parentPosition;
            position[2] = position[2] + static_cast<float>(parentOffsetZ);
            result.position = position;
            if (animationActive) {
                result.rootAnimateTime = animationTime;
                animationTime = (animationTime - previousTime) + input.time;
                if (animationTime > animationLength) {
                    animationTime = 0;
                    if (!animationLoops)
                        animationActive = false;
                }
            } else {
                result.rootAnimateTime = 0;
            }
        } else {
            result.rootAnimateTime = input.time;
        }
    }
    previousTime = input.time;
    return result;
}

void retailCustomBillboardSetChildrenMaterialType(RetailBillboardMaterialNode& node, std::uint32_t type) {
    for (auto& material : node.materials)
        material.setType(type);
    for (auto* child : node.children)
        retailCustomBillboardSetChildrenMaterialType(*child, type);
}

void retailCustomBillboardSetChildrenMaterialFlag(RetailBillboardMaterialNode& node, std::uint32_t flag, bool value) {
    for (auto& material : node.materials)
        material.state.setFlag(flag, value);
    for (auto* child : node.children)
        retailCustomBillboardSetChildrenMaterialFlag(*child, flag, value);
}

void retailCustomBillboardSetColor(RetailBillboardMaterialNode& node, std::uint32_t color) {
    if (node.type == meshTag || node.type == skinnedMeshTag) {
        if (!node.materials.empty())
            node.materials.front().state.setColor(color, 0);
        return;
    }
    for (auto* child : node.children)
        retailCustomBillboardSetColor(*child, color);
}

// ---------------------------------------------------------------------------
RetailIrrBillboard::RetailIrrBillboard(const std::array<float, 2>& size, std::uint32_t top, std::uint32_t bottom) {
    const std::array<std::array<float, 2>, 4> coordinates{{{1.f, 1.f}, {1.f, 0.f}, {0.f, 0.f}, {0.f, 1.f}}};
    for (size_t i = 0; i < 4; ++i)
        billboardVertices[i].texture = coordinates[i];
    setColor(top, bottom);
    setSize(size);
}

void RetailIrrBillboard::setSize(const std::array<float, 2>& size) {
    billboardSize = size;
    if (billboardSize[0] == 0.f)
        billboardSize[0] = 1.f;
    if (billboardSize[1] == 0.f)
        billboardSize[1] = 1.f;
    const float average = (size[0] + size[1]) / 6.f;
    const float low = negate(average);
    box = {{{low, low, low}, {average, average, average}}};
}

void RetailIrrBillboard::setColor(std::uint32_t overall) {
    for (auto& vertex : billboardVertices)
        vertex.color = overall;
}

void RetailIrrBillboard::setColor(std::uint32_t top, std::uint32_t bottom) {
    billboardVertices[0].color = bottom;
    billboardVertices[1].color = top;
    billboardVertices[2].color = top;
    billboardVertices[3].color = bottom;
}

std::pair<std::uint32_t, std::uint32_t> RetailIrrBillboard::color() const {
    return {billboardVertices[1].color, billboardVertices[0].color};
}

RetailIrrBillboard::RenderResult RetailIrrBillboard::render(const RenderInput& in, bool cameraAndDriver) {
    RenderResult result;
    if (!cameraAndDriver)
        return result;
    result.ran = true;
    const float px = in.position[0], py = in.position[1], pz = in.position[2];
    const float ux = in.cameraUp[0], uy = in.cameraUp[1], uz = in.cameraUp[2];
    Point view{in.cameraTarget[0] - in.cameraPosition[0], in.cameraTarget[1] - in.cameraPosition[1],
               in.cameraTarget[2] - in.cameraPosition[2]};
    view = retailSceneNormalizeVector(view);
    float vx = view[0], vy = view[1], vz = view[2];
    // horizontal = view x up, literal operand order.
    Point horizontal{negate(uy) * vz + uz * vy, negate(uz) * vx + ux * vz, vy * negate(ux) + uy * vx};
    const float squared = (horizontal[0] * horizontal[0] + horizontal[1] * horizontal[1]) +
                          horizontal[2] * horizontal[2];
    if (static_cast<float>(std::sqrt(static_cast<double>(squared))) == 0.f)
        horizontal = {uy, ux, uz};
    horizontal = retailSceneNormalizeVector(horizontal);
    const float halfWidth = 0.5f * billboardSize[0];
    for (auto& component : horizontal)
        component = halfWidth * component;
    const float hx = horizontal[0], hy = horizontal[1], hz = horizontal[2];
    // vertical = view x horizontal, literal operand order.
    Point vertical{negate(hy) * vz + hz * vy, negate(hz) * vx + vz * hx, vy * negate(hx) + hy * vx};
    vertical = retailSceneNormalizeVector(vertical);
    const float halfHeight = 0.5f * billboardSize[1];
    for (auto& component : vertical)
        component = halfHeight * component;
    const float wx = vertical[0], wy = vertical[1], wz = vertical[2];
    const Point normal{vx * -1.f, vy * -1.f, vz * -1.f};
    for (auto& vertex : billboardVertices)
        vertex.normal = normal;
    const float ax = px + hx, ay = py + hy, az = pz + hz;
    const float bx = px - hx, by = py - hy, bz = pz - hz;
    billboardVertices[0].position = {ax + wx, ay + wy, az + wz};
    billboardVertices[1].position = {ax - wx, ay - wy, az - wz};
    billboardVertices[2].position = {bx - wx, by - wy, bz - wz};
    billboardVertices[3].position = {bx + wx, by + wy, bz + wz};
    for (auto& vertex : billboardVertices) {
        const Point offset{vertex.position[0] - px, vertex.position[1] - py, vertex.position[2] - pz};
        const auto rotated = retailVehicleRotate(in.rotation, offset);
        vertex.position = {px + rotated[0], py + rotated[1], pz + rotated[2]};
    }
    result.drawn = in.draw;
    return result;
}
