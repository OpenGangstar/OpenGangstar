#include "retail_trail.h"

#include <cmath>
#include <cstring>
#include <stdexcept>

namespace {
using Vec = std::array<float, 3>;

// vector3d<float>::normalize 0x20a2d1 (Trail::BuildPoint reaches it through the GOT).
void normalize(Vec& v)
{
    const float length = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (length == 0) return;
    const float inverse = 1.f / std::sqrt(length);
    for (auto& c : v) c = c * inverse;
}

uint32_t bits(float value) { uint32_t b; std::memcpy(&b, &value, 4); return b; }

// Trail.cpp static table at 0x435a48: per texture row, the two V coordinates.
constexpr std::array<std::array<float, 2>, 3> textureRows{{{0.f, 1.f}, {0.25f, 0.5f}, {0.5f, 0.75f}}};

void setAlpha(uint32_t& color, uint8_t alpha) { color = (color & 0x00ffffffu) | (uint32_t(alpha) << 24); }
}

void RetailTrail::init(int32_t pointCount, int32_t row, int32_t lifeFrames, float segmentWidth, float minDistance)
{
    if (pointCount < 2) throw std::runtime_error("Trail needs at least two points.");
    if (row < 0 || row >= static_cast<int32_t>(textureRows.size()))
        throw std::runtime_error("Trail texture row outside the original table.");
    textureRow = row;
    minDistanceSquared = minDistance * minDistance;
    width = segmentWidth;
    maxLife = lifeFrames;
    count = pointCount;
    points.assign(static_cast<size_t>(count), RetailTrailPoint{});
    stopped = false;
    // CreateMeshSceneNode: 2N vertices; 6(N-1) indices {2k-2, 2k-1, 2k, 2k+1, 2k, 2k-1}.
    mesh.assign(static_cast<size_t>(count) * 2, RetailTrailVertex{});
    pattern.clear();
    for (int32_t k = 1; k < count; ++k) {
        const auto b = static_cast<uint16_t>(2 * (k - 1));
        const auto e = static_cast<uint16_t>(2 * k);
        for (const auto index : {b, uint16_t(b + 1), e, uint16_t(b + 3), e, uint16_t(b + 1)}) pattern.push_back(index);
    }
    usedIndices = 0;
    shown = false;
    active = 0;
}

void RetailTrail::setColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    color = uint32_t(r) | uint32_t(g) << 8 | uint32_t(b) << 16 | uint32_t(a) << 24;
}

void RetailTrail::buildPoint(int32_t index, bool hidden)
{
    // Trail::BuildPoint 0x348735.
    const auto i = static_cast<size_t>(index);
    Vec direction;
    if (index == 0) {
        for (size_t c = 0; c < 3; ++c) direction[c] = points[0].position[c] - points[1].position[c];
    } else {
        for (size_t c = 0; c < 3; ++c) direction[c] = points[i - 1].position[c] - points[i].position[c];
    }
    normalize(direction);
    const auto& n = points[i].normal;
    Vec side{-direction[1] * n[2] + direction[2] * n[1],
             -direction[2] * n[0] + n[2] * direction[0],
             n[1] * -direction[0] + direction[1] * n[0]};
    normalize(side);
    const float half = 0.5f * width;
    const float ox = half * side[0], oy = half * side[1], oz = half * side[2];
    const auto& p = points[i].position;
    const float ax = p[0] - ox, ay = p[1] - oy, pz = p[2];
    const float bx = ox + p[0], by = oy + p[1];
    float distance = 0.f;
    if (active != index) {
        const auto& next = points[i + 1].position;
        const float dx = p[0] - next[0], dy = p[1] - next[1], dz = p[2] - next[2];
        distance = std::sqrt(dx * dx + dy * dy + dz * dz) + 0.f;
    }
    float u0 = 0.f, u1 = 0.f;
    if (index == 0) {
        u0 = distance + mesh[2].uv[0];
        u1 = distance + mesh[3].uv[0];
    }
    auto& a = mesh[2 * i];
    auto& b = mesh[2 * i + 1];
    a.position = {ax, ay, pz - oz};
    a.color = color;
    b.position = {bx, by, oz + pz};
    b.color = color;
    if (hidden) {
        a.uv = {0.f, 0.f};
        b.uv = {0.f, 0.f};
        setAlpha(b.color, 0);
        setAlpha(a.color, 0);
        return;
    }
    const auto& rowV = textureRows[static_cast<size_t>(textureRow)];
    a.uv = {u0, 1.f - rowV[1]};
    b.uv = {u1, 1.f - rowV[0]};
}

void RetailTrail::addPoint(const Vec& position, const Vec& normal, bool hidden)
{
    // Trail::AddPoint 0x348a61.
    lastAdded = position;
    for (int32_t k = count - 1; k > 0; --k) {
        const auto j = static_cast<size_t>(k);
        points[j] = points[j - 1];
        mesh[2 * j] = mesh[2 * j - 2];
        mesh[2 * j + 1] = mesh[2 * j - 1];
    }
    points[0].life = maxLife;
    points[0].position = position;
    points[0].normal = normal;
    if (++active > count) active = count;
    if (active == 2) buildPoint(1, hidden);
    if (active > 1) buildPoint(0, hidden);
}

bool RetailTrail::update(const Vec& position, const Vec& normal, bool force)
{
    // Trail::Update(vector3d&, vector3d&, bool) 0x348ba5.
    if (active <= 1) {
        addPoint(position, normal, false);
        return true;
    }
    const float dx = position[0] - lastAdded[0];
    if (!force) {
        const float dy = position[1] - lastAdded[1];
        if (!((dx * dx + dy * dy) + 0.f > minDistanceSquared)) {
            points[0].life = maxLife;
            points[0].position = position;
            points[0].normal = normal;
            buildPoint(0, false);
            return false;
        }
    }
    if (stopped) {
        const auto last = lastAdded;
        addPoint(last, normal, true);
        addPoint(position, normal, true);
        addPoint(position, normal, false);
        stopped = false;
        return true;
    }
    addPoint(position, normal, false);
    return true;
}

void RetailTrail::update()
{
    // Trail::Update() 0x3485f1: frame-counted life, then alpha = life / maxLife * 192.
    active = 0;
    for (int32_t i = 0; i < count; ++i) {
        auto& life = points[static_cast<size_t>(i)].life;
        life = life - 1 >= 0 ? life - 1 : 0;
        if (life <= 0) break;
        ++active;
    }
    const int32_t used = active * 6 - 6;
    if (used <= 0) {
        shown = false;
        return;
    }
    usedIndices = static_cast<uint32_t>(used);
    for (int32_t i = 0; i < count; ++i) {
        const float ratio = static_cast<float>(points[static_cast<size_t>(i)].life) / static_cast<float>(maxLife);
        const auto alpha = static_cast<uint8_t>(static_cast<uint32_t>(ratio * 192.f));
        setAlpha(mesh[2 * static_cast<size_t>(i)].color, alpha);
        setAlpha(mesh[2 * static_cast<size_t>(i) + 1].color, alpha);
    }
    shown = true;
}

void RetailTrail::modifyLife(float factor)
{
    active = 0;
    for (int32_t i = 0; i < count; ++i) {
        auto& life = points[static_cast<size_t>(i)].life;
        if (life == 0) break;
        life = static_cast<int32_t>(static_cast<float>(life) * factor);
        ++active;
    }
}

void RetailTrail::cleanUp()
{
    maxLife = 600;
    width = 25;
    count = 0;
    active = 0;
    points.clear();
    mesh.clear();
    pattern.clear();
    usedIndices = 0;
    stopped = false;
}

std::vector<uint32_t> RetailTrail::stateWords() const
{
    std::vector<uint32_t> w{uint32_t(maxLife), bits(width), uint32_t(textureRow), uint32_t(count), uint32_t(active),
                            bits(lastAdded[0]), bits(lastAdded[1]), bits(lastAdded[2]), bits(minDistanceSquared),
                            color, stopped ? 1u : 0u, shown ? 1u : 0u, usedIndices};
    for (const auto& p : points) {
        for (const auto c : p.position) w.push_back(bits(c));
        for (const auto c : p.normal) w.push_back(bits(c));
        w.push_back(uint32_t(p.life));
    }
    for (const auto& v : mesh) {
        for (const auto c : v.position) w.push_back(bits(c));
        w.push_back(v.color);
        w.push_back(bits(v.uv[0]));
        w.push_back(bits(v.uv[1]));
    }
    return w;
}

void RetailTrailManager::init(int32_t trails, int32_t pointCount, int32_t row, int32_t lifeFrames, float width,
                              float minDistance)
{
    inUse.assign(static_cast<size_t>(trails), 0);
    pool.clear();
    for (int32_t i = 0; i < trails; ++i) {
        pool.push_back(std::make_unique<RetailTrail>());
        pool.back()->init(pointCount, row, lifeFrames, width, minDistance);
    }
}

RetailTrail* RetailTrailManager::allocTrail()
{
    // First idle trail whose head point has expired.
    for (size_t i = 0; i < pool.size(); ++i) {
        if (pool[i] && !inUse[i] && pool[i]->headLife() <= 0) {
            inUse[i] = 1;
            return pool[i].get();
        }
    }
    return nullptr;
}

void RetailTrailManager::freeTrail(RetailTrail* trail)
{
    // The trail keeps fading; only the slot is released.
    for (size_t i = 0; i < pool.size(); ++i)
        if (pool[i].get() == trail) { inUse[i] = 0; return; }
}

void RetailTrailManager::update()
{
    for (auto& trail : pool)
        if (trail) trail->update();
}

void RetailTrailManager::setSegmentWidth(float width)
{
    for (auto& trail : pool)
        if (trail) trail->setSegmentWidth(width);
}

void RetailTrailManager::cleanUp()
{
    for (auto& trail : pool)
        if (trail) trail->cleanUp();
    pool.clear();
    inUse.clear();
}

uint32_t RetailTrailManager::index(const RetailTrail* trail) const
{
    for (size_t i = 0; i < pool.size(); ++i)
        if (pool[i].get() == trail) return static_cast<uint32_t>(i);
    return 0xffffffffu;
}

void retailLoadGs3dTrailManager(RetailTrailManager& manager)
{
    manager.init(4, 60, 0, 600, 25.0f, 0.15f);
}
