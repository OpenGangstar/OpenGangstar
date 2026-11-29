#include "city_particles.h"
#include "city_assets.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
float sample(const CityParticleEmitter& emitter, CityParticleParameter parameter, float ms, float fallback)
{
    const auto track = emitter.tracks.find(parameter);
    if (track == emitter.tracks.end() || track->second.empty()) return fallback;
    const auto& keys = track->second;
    const auto next = std::upper_bound(keys.begin(), keys.end(), ms,
        [](float time, const CityParticleKey& key) { return time < key.timeMs; });
    if (next == keys.begin()) return next->value;
    const auto& previous = *(next - 1);
    if (next == keys.end()) return previous.value;
    const auto fraction = (ms - previous.timeMs) / (next->timeMs - previous.timeMs);
    return previous.value + fraction * (next->value - previous.value);
}

uint8_t channel(float value) { return static_cast<uint8_t>(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f); }
}

std::string cityParticleTexture(const CityScene& scene)
{
    if (scene.materials.size() == 1 && !scene.materials.begin()->second.texture.empty())
        return scene.materials.begin()->second.texture;
    // The retail explosion effect animates diffuse color and lists one image separately.
    if (scene.images.size() == 1) return scene.images.front();
    return {};
}

std::array<float, 4> sampleCityDiffuseColor(const CityScene& scene, float ms)
{
    const auto& keys = scene.diffuseColors;
    if (keys.empty()) return {1, 1, 1, 1};
    const auto next = std::upper_bound(keys.begin(), keys.end(), ms,
        [](float time, const CityDiffuseColorKey& key) { return time < key.timeMs; });
    if (next == keys.begin()) return next->rgba;
    const auto& previous = *(next - 1);
    if (next == keys.end()) return previous.rgba;
    const auto fraction = (ms - previous.timeMs) / (next->timeMs - previous.timeMs);
    auto rgba = previous.rgba;
    for (size_t c = 0; c < rgba.size(); ++c) rgba[c] += fraction * (next->rgba[c] - rgba[c]);
    return rgba;
}

std::array<float, 4> cityParticleColor(const CityScene& scene, const CityParticle& particle, float)
{
    // The original evaluates the DiffuseColorTrack at the applyPColor time (PARTICLES.md).
    if (scene.diffuseColors.empty() || scene.particleEmitters.empty()) return {1, 1, 1, 1};
    return sampleCityDiffuseColor(scene, static_cast<float>(particle.colorTimeMs));
}

std::array<float, 16> cityParticleWorld(const CityParticleFrame& frame)
{
    std::array<float, 16> m{};
    for (size_t axis = 0; axis < 3; ++axis)
        for (size_t c = 0; c < 3; ++c) m[4 * axis + c] = frame.axes[axis][c];
    for (size_t c = 0; c < 3; ++c) m[12 + c] = frame.origin[c];
    m[15] = 1;
    return m;
}

RetailParticleSystem cityParticleSystem(const CityScene& scene)
{
    RetailParticleSystem system(retailParticleSettings(scene, 0));
    if (!scene.diffuseColors.empty()) {
        const auto* source = &scene;
        system.diffuseColorTrack = [source](int32_t timeMs, int32_t, uint32_t) {
            const auto rgba = sampleCityDiffuseColor(*source, static_cast<float>(timeMs));
            return uint32_t(channel(rgba[0])) | uint32_t(channel(rgba[1])) << 8 |
                   uint32_t(channel(rgba[2])) << 16 | uint32_t(channel(rgba[3])) << 24;
        };
    }
    return system;
}

float cityParticleBirthRate(const CityParticleEmitter& emitter, float animationMs)
{
    return sample(emitter, CityParticleParameter::birthRate, animationMs, emitter.birthRate);
}

std::vector<CityParticle> cityParticles(const RetailParticleSystem& system)
{
    std::vector<CityParticle> out;
    out.reserve(system.particles().size());
    for (const auto& p : system.particles())
        out.push_back({p.position, p.velocity, p.age, p.life, p.targetSize, p.size,
                       static_cast<int32_t>(system.colorTimeMs(p))});
    return out;
}
