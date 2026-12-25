#include "retail_particles.h"
#include "bres_animation.h"
#include "bres_scene.h"
#include "retail_animation.h"

#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {
using Vec = std::array<float, 3>;

uint32_t word(const CityScene& scene, uint64_t offset)
{
    if (offset + 4 > scene.bytes.size()) throw std::runtime_error("Truncated retail particle emitter in " + scene.path);
    uint32_t value;
    std::memcpy(&value, scene.bytes.data() + offset, 4);
    return value;
}

float scalar(const CityScene& scene, uint64_t offset)
{
    const auto bits = word(scene, offset);
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}

// irr::core::vector3d<float>::normalize 0x20a2d1.
void normalize(Vec& v)
{
    const float length = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (length == 0) return;
    const float inverse = 1.f / std::sqrt(length);
    v[0] = v[0] * inverse;
    v[1] = v[1] * inverse;
    v[2] = v[2] * inverse;
}

// vector3d::rotateXYBy 0x254f81 / rotateYZBy 0x274e01 / rotateXZBy 0x254ec1 about the origin:
// the angle is converted with the double DEGTORAD64 product, then cos/sin are rounded to float.
void rotate(Vec& v, double degrees, size_t a, size_t b)
{
    const double radians = degrees * 0.017453292519943295;
    const float cs = static_cast<float>(std::cos(radians));
    const float sn = static_cast<float>(std::sin(radians));
    const float x = v[a] - 0.f, y = v[b] - 0.f;
    v[a] = (x * cs - sn * y) + 0.f;
    v[b] = (sn * x + cs * y) + 0.f;
}

bool equalsZero(const Vec& v, float tolerance)
{
    for (const auto value : v)
        if (!(value + tolerance >= 0.f && value - tolerance <= 0.f)) return false;
    return true;
}
}

RetailParticleSettings retailParticleSettings(const CityScene& scene, size_t emitterIndex)
{
    const auto root = scene.rootOffset;
    if (emitterIndex >= word(scene, root + 92)) throw std::runtime_error("Missing retail particle emitter in " + scene.path);
    const uint64_t row = word(scene, root + 96) + uint64_t(emitterIndex) * 144;
    RetailParticleSettings s;
    s.emitterType = word(scene, row + 8);
    const auto dimensions = word(scene, row + 12);
    // initParticleSystem: box -> RadiusLength/Width/Height = d[0..2]; sphere -> RadiusLength = d[0];
    // cylinder -> RadiusLength = d[0], Height = d[1].
    if (s.emitterType == 0) {
        s.radiusLength = scalar(scene, dimensions);
        s.width = scalar(scene, dimensions + 4);
        s.height = scalar(scene, dimensions + 8);
    } else if (s.emitterType == 1) {
        s.radiusLength = scalar(scene, dimensions);
    } else if (s.emitterType == 2) {
        s.radiusLength = scalar(scene, dimensions);
        s.height = scalar(scene, dimensions + 4);
    }
    s.maxParticles = word(scene, row + 0x18);
    s.birthRate = scalar(scene, row + 0x20);
    s.life = scalar(scene, row + 0x28);
    s.lifeVariation = scalar(scene, row + 0x2c);
    s.targetSize = scalar(scene, row + 0x30);
    s.sizeVariation = scalar(scene, row + 0x34);
    s.sizeGrowthTime = scalar(scene, row + 0x38);
    s.sizeFadeTime = scalar(scene, row + 0x3c);
    s.speed = scalar(scene, row + 0x40);
    s.speedVariation = scalar(scene, row + 0x44);
    const auto motionType = word(scene, row + 0x48);
    const auto motion = word(scene, row + 0x4c);
    if (motionType == 0) {
        s.direction = {0, 0, 0};
    } else if (motionType == 1) {
        s.direction = {scalar(scene, motion), scalar(scene, motion + 4), scalar(scene, motion + 8)};
        s.directionVariation = scalar(scene, motion + 12);
    } else if (motionType == 2) {
        s.directionVariation = scalar(scene, motion + 4);
    }
    s.animKeyMapping = word(scene, row + 0x64);
    s.animOffset = scalar(scene, row + 0x5c);
    s.animOffsetVariation = scalar(scene, row + 0x60);
    s.animLength = scalar(scene, row + 0x68);
    s.animLengthVariation = scalar(scene, row + 0x6c);
    s.animScale = scalar(scene, row + 0x70);
    s.animScaleVariation = scalar(scene, row + 0x74);
    return s;
}

RetailParticleSystem::RetailParticleSystem(const RetailParticleSettings& value) : settings(value)
{
    init();
}

double RetailParticleSystem::rand()
{
    // PSRandom::Rand 0x209bc9: Schrage form of seed * 48271 mod (2^31 - 1).
    const int32_t seed = static_cast<int32_t>(random);
    int32_t next = 48271 * (seed % 44488) - 3399 * (seed / 44488);
    if (next < 0) next += 0x7fffffff;
    random = static_cast<uint32_t>(next);
    return static_cast<double>(next) / 2147483647.0;
}

void RetailParticleSystem::generateDomain()
{
    if (settings.emitterType != 0)
        throw std::runtime_error("Original sphere/cylinder particle domains are not reached by retail data.");
    // PDBox::PDBox(Width, Height, RadiusLength) 0x20a649.
    boxSize = {settings.width, settings.height, settings.radiusLength};
    for (size_t i = 0; i < 3; ++i) {
        boxMin[i] = -0.5f * boxSize[i];
        boxMax[i] = 0.5f * boxSize[i];
        boxExtent[i] = boxSize[i];
    }
}

void RetailParticleSystem::init()
{
    random = initialSeed;
    previousTime = 0;
    time = 0;
    remainder = 0;   // initGenerationModel 0x2a8ff5
    live.clear();
    live.reserve(settings.maxParticles);
    generateDomain(); // initPEmitterModel 0x2a7aad
}

float RetailParticleSystem::colorTimeMs(const RetailParticle& p) const
{
    // applyPColor 0x2a77bd.
    if (settings.animKeyMapping == 1) return ((p.age * p.animLength) / p.life * settings.animScale + p.animOffset) * 1000.f;
    return (p.animOffset + p.age) * 1000.f;
}

void RetailParticleSystem::update(float seconds)
{
    if (seconds - time < 0.f) init();
    previousTime = time;
    time = seconds;
    delta = time - previousTime;

    // PGenerationModel::generateParticles 0x2a8ee1.
    const float dt = time - previousTime;
    const float births = dt * settings.birthRate + remainder;
    const int32_t count = static_cast<int32_t>(births);
    remainder = births - static_cast<float>(count);
    size_t first = live.size();
    if (count > 0) {
        int64_t target = int64_t(count) + int64_t(live.size());
        if (target > int64_t(settings.maxParticles) && settings.maxParticles) target = settings.maxParticles;
        live.resize(static_cast<size_t>(target), RetailParticle{});
        first = std::min(first, live.size());
    }
    const auto begin = live.begin() + static_cast<std::ptrdiff_t>(first);

    // PColorModel::initPColor 0x2a8289 (only with a texture or diffuse track).
    if (diffuseColorTrack) {
        const float offsetRange = settings.animOffset * settings.animOffsetVariation;
        const float lengthRange = settings.animLength * settings.animLengthVariation;
        for (auto p = begin; p != live.end(); ++p) {
            float offset = 0.f, length = 0.f;
            if (offsetRange != 0.f) offset = static_cast<float>(rand()) * offsetRange + offsetRange * -0.5f;
            if (lengthRange != 0.f) length = static_cast<float>(rand()) * lengthRange + lengthRange * -0.5f;
            p->animOffset = offset + settings.animOffset;
            p->animLength = length + settings.animLength;
        }
    }
    // PSizeModel::initPSize 0x2a8109.
    {
        const float range = settings.targetSize * settings.sizeVariation;
        const float half = range * -0.5f;
        for (auto p = begin; p != live.end(); ++p) {
            const float variation = static_cast<float>(rand()) * range + half;
            if (settings.sizeGrowthTime > 0.f) {
                p->size = 0.f;
                p->targetSize = settings.targetSize + variation;
            } else {
                p->targetSize = p->size = variation + settings.targetSize;
            }
        }
    }
    // PEmitterModel::initPPosition 0x2a79a1: PDBox::transform 0x20c241 then PDBox::generate 0x209d31.
    if (worldMatrix) {
        const auto& m = *worldMatrix;
        Vec lo, hi;
        for (size_t i = 0; i < 3; ++i) { lo[i] = -0.5f * boxSize[i]; hi[i] = 0.5f * boxSize[i]; }
        const auto transform = [&](const Vec& p) {
            return Vec{((p[0] * m[0] + p[1] * m[4]) + p[2] * m[8]) + m[12],
                       ((p[0] * m[1] + p[1] * m[5]) + p[2] * m[9]) + m[13],
                       ((p[0] * m[2] + p[1] * m[6]) + p[2] * m[10]) + m[14]};
        };
        boxMin = transform(lo);
        boxMax = transform(hi);
        for (size_t i = 0; i < 3; ++i) boxExtent[i] = boxMax[i] - boxMin[i];
    }
    for (auto p = begin; p != live.end(); ++p) {
        // PSRandom::RandVec 0x209c21: three draws, each rounded to float.
        const auto x = static_cast<float>(rand());
        const auto y = static_cast<float>(rand());
        const auto z = static_cast<float>(rand());
        p->position = {x * boxExtent[0] + boxMin[0], y * boxExtent[1] + boxMin[1], z * boxExtent[2] + boxMin[2]};
    }
    // PMotionModel::initPMotion(SParticle*, SParticle*) 0x2aa3b5 (no world transform).
    {
        const float range = settings.speed * settings.speedVariation;
        const float half = range * -0.5f;
        for (auto p = begin; p != live.end(); ++p) {
            const float speedOffset = static_cast<float>(rand()) * range + half;
            Vec direction;
            if (equalsZero(settings.direction, 0.000001f)) {
                throw std::runtime_error("A zero particle Direction (random direction) is not reached by retail data.");
            } else if (settings.directionVariation > 0.f) {
                direction = settings.direction;
                const float spread = 180.f * settings.directionVariation;
                const float centre = spread * -0.5f;
                rotate(direction, static_cast<double>(static_cast<float>(rand()) * spread + centre), 0, 1);
                rotate(direction, static_cast<double>(static_cast<float>(rand()) * spread + centre), 1, 2);
                rotate(direction, static_cast<double>(static_cast<float>(rand()) * spread + centre), 0, 2);
            } else {
                direction = settings.direction;
            }
            normalize(direction);
            const float speed = speedOffset + settings.speed;
            p->velocity = {speed * direction[0], speed * direction[1], speed * direction[2]};
        }
    }
    // PLifeModel::initPLife 0x2a83a9.
    for (auto p = begin; p != live.end(); ++p) {
        const auto r = static_cast<float>(rand());
        p->age = 0.f;
        p->life = settings.life + (r * settings.lifeVariation + settings.lifeVariation * -0.5f);
    }

    // PColorModel::applyPColor 0x2a77bd.
    if (diffuseColorTrack) {
        for (auto& p : live) {
            const float ms = colorTimeMs(p);
            const auto hint = static_cast<int32_t>(ms / 33.f);
            p.color = diffuseColorTrack(static_cast<int32_t>(ms), hint, p.color);
        }
    }
    // PSizeModel::applyPSize 0x2a67b9.
    for (auto& p : live) {
        p.size = p.targetSize;
        const float growth = settings.sizeGrowthTime;
        if (growth > 0.f && growth > p.age) p.size = p.targetSize * (p.age / growth);
        const float fade = settings.sizeFadeTime;
        if (fade > 0.f) {
            const float remaining = p.life - p.age;
            if (fade > remaining) p.size = p.targetSize * (remaining / fade);
        }
    }
    // PMotionModel::applyPMotion 0x2a7d05.
    for (auto& p : live)
        for (size_t i = 0; i < 3; ++i) p.position[i] = p.position[i] + delta * p.velocity[i];
    // PLifeModel::applyPLife 0x2a9051: AgeNKillCheck ages, then remove_if keeps survivor order.
    size_t kept = 0;
    for (size_t i = 0; i < live.size(); ++i) {
        auto p = live[i];
        p.age = delta + p.age;
        if (p.age >= p.life || p.age < 0.f) continue;
        live[kept++] = p;
    }
    live.resize(kept);
}

void RetailParticleSystem::renderData(const std::array<float, 16>& m, uint32_t materialColor,
                                      std::vector<RetailParticleVertex>& vertices,
                                      std::vector<uint16_t>& indices) const
{
    // PRenderDataBillboardModel::getRenderData 0x2aa7a1 (4 vertices, 6 indices per particle).
    const Vec a{m[0] * 0.5f, m[4] * 0.5f, m[8] * 0.5f};
    const Vec b{m[1] * 0.5f, m[5] * 0.5f, m[9] * 0.5f};
    const Vec normal{m[2], m[6], m[10]};
    const std::array<Vec, 4> corners{{
        {b[0] - a[0], b[1] - a[1], b[2] - a[2]},
        {-a[0] - b[0], -a[1] - b[1], -a[2] - b[2]},
        {a[0] - b[0], a[1] - b[1], a[2] - b[2]},
        {a[0] + b[0], a[1] + b[1], a[2] + b[2]}}};
    // CPSQuadMeshBuffer corner texture coordinates.
    constexpr std::array<std::array<float, 2>, 4> uv{{{0, 0}, {0, 1}, {1, 1}, {1, 0}}};
    constexpr std::array<uint16_t, 6> pattern{0, 1, 2, 0, 2, 3};
    vertices.clear();
    indices.clear();
    uint16_t base = 0;
    for (const auto& p : live) {
        const uint32_t color = p.animOffset == 0.f && p.animLength == 0.f ? materialColor : p.color;
        for (size_t k = 0; k < 4; ++k) {
            RetailParticleVertex v;
            const auto& c = corners[k];
            v.position = {p.size * c[0] + p.position[0], p.size * c[1] + p.position[1], p.size * c[2] + p.position[2]};
            v.normal = normal;
            const auto& t = p.textureTransform;
            v.uv = {(t[0] * uv[k][0] + t[1] * uv[k][1]) + t[2], (t[3] * uv[k][0] + t[4] * uv[k][1]) + t[5]};
            v.color = color;
            vertices.push_back(v);
        }
        for (const auto index : pattern) indices.push_back(static_cast<uint16_t>(index + base));
        base = static_cast<uint16_t>(base + 4);
    }
}

RetailParticleSystem cityParticleSystem(const CityScene& scene)
{
    RetailParticleSystem system(retailParticleSettings(scene, 0));
    // prepareMaterial 0x2ac8f5 looks the material's diffuse color animation up by name
    // (getAnimation 0x2973a9); the retail particle scenes carry at most one.
    std::vector<CityColorAnimationTrack> diffuse;
    for (auto& track : readCityColorAnimationTracks(scene))
        if (track.sourceUid == "__irrlicht_Diffuse_color") diffuse.push_back(std::move(track));
    if (diffuse.size() > 1) throw std::runtime_error("Particle scene has more than one diffuse color track.");
    if (!diffuse.empty()) {
        // getValue copies the word at *(SAnimation+0x20) before writing the key bytes. A relocated
        // word is a runtime heap address, which is not reproducible here (OG-132).
        if (diffuse.front().baseRelocated)
            throw std::runtime_error("Particle color track base word is a runtime address.");
        system.diffuseColorTrack = [track = std::move(diffuse.front())](int32_t timeMs, int32_t, uint32_t) {
            return sampleRetailColorTrack(track, timeMs, true, track.baseWord).color;
        };
    }
    return system;
}
