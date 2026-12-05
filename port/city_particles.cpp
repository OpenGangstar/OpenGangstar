#include "city_particles.h"
#include "city_assets.h"
#include "retail_animation.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

std::string cityParticleTexture(const CityScene& scene)
{
    if (scene.materials.size() == 1 && !scene.materials.begin()->second.texture.empty())
        return scene.materials.begin()->second.texture;
    // The retail explosion effect animates diffuse color and lists one image separately.
    if (scene.images.size() == 1) return scene.images.front();
    return {};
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

float cityParticleParameter(const CityParticleEmitter& emitter, CityParticleParameter parameter,
                            int32_t time, float authored)
{
    const auto found = emitter.tracks.find(parameter);
    if (found == emitter.tracks.end() || found->second.empty()) return authored;
    const auto& keys = found->second;
    // applyValue 0x28dc6d: the key alone at an exact or last key, otherwise CFloat interpolation with
    // the int32-wrapped time differences and the bracket amount clamped. The key times are int32: the
    // signed `cmp` / `blt` at 0x28dca4 / 0x28dca6 and `subs`, `__aeabi_i2f` at 0x28dce4 / 0x28dce8 and
    // 0x28dcf4 / 0x28dcf6.
    // OG-374: the search is the original's own loop over the raw key array (0x28dc88..0x28dcac), not
    // std::upper_bound: last = count - 1 (`subs r0`), lo = 1, hi = last; while lo <= hi, mid = (lo + hi) >> 1
    // (`asrs`), time < key[mid] (signed `blt`) gives hi = mid - 1, else lo = mid + 1; the key is hi. A
    // single key (last <= 0, `ble` 0x28dc8c) takes key last. The original never validates the order, so
    // the loader accepts any array (equal and decreasing times included) and this loop picks the
    // original's bracket for each of them.
    const int32_t last = int32_t(keys.size()) - 1;
    int32_t hi = last;
    for (int32_t lo = 1; lo <= hi;) {
        const int32_t mid = (lo + hi) >> 1;
        if (time < keys[size_t(mid)].timeMs) hi = mid - 1;
        else lo = mid + 1;
    }
    const size_t index = size_t(hi);
    const auto& first = keys[index];
    if (time == first.timeMs || hi == last) return first.value;
    const auto& second = keys[index + 1];
    const auto difference = [](int32_t a, int32_t b) {
        const uint32_t bits = uint32_t(a) - uint32_t(b);
        int32_t value;
        std::memcpy(&value, &bits, 4);
        return value;
    };
    // __aeabi_fdiv 0x28dcfe, then the two `__aeabi_fcmplt` clamps at 0x28dd0c / 0x28dd1a: amount < 0
    // gives 0, then !(amount < 1) gives 1. Equal adjacent times divide by zero: the dividend is never 0
    // there (time == key[hi] took the exact branch above), so the quotient is +-inf and the clamps
    // give 1 or 0; a NaN would also give 1, as here (std::clamp would keep it).
    float amount = float(difference(time, first.timeMs)) / float(difference(second.timeMs, first.timeMs));
    if (amount < 0.f) amount = 0.f;
    if (!(amount < 1.f)) amount = 1.f;
    return first.value + (second.value - first.value) * amount;
}

float cityParticleBirthRate(const CityParticleEmitter& emitter, int32_t timeMs)
{
    return cityParticleParameter(emitter, CityParticleParameter::birthRate, timeMs, emitter.birthRate);
}

std::vector<CityParticle> cityParticles(const RetailParticleSystem& system)
{
    std::vector<CityParticle> out;
    out.reserve(system.particles().size());
    for (const auto& p : system.particles())
        out.push_back({p.position, p.velocity, p.age, p.life, p.targetSize, p.size,
                       static_cast<int32_t>(system.colorTimeMs(p)), p.color});
    return out;
}
