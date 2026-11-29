#pragma once

// City-side bindings of the retail particle system (retail_particles.h, OG-152). The simulation
// itself is the original irr::ps port; this file only adapts it to the city renderer.

#include "retail_particles.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct CityParticleEmitter;
struct CityScene;
enum class CityParticleParameter : uint32_t;

std::string cityParticleTexture(const CityScene& scene);

struct CityParticle {
    std::array<float, 3> position, velocity;
    float age, lifetime, targetSize, size;
    int32_t colorTimeMs; // applyPColor time, truncated as the original passes it to the track
    uint32_t color;      // SParticle SColor word (+0x18) written by the DiffuseColorTrack
};

struct CityParticleFrame {
    std::array<float, 3> origin{};
    std::array<std::array<float, 3>, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
};

// The node AbsoluteTransformation as an Irrlicht CMatrix4 (M[4 * axis + component], origin at 12..14).
std::array<float, 16> cityParticleWorld(const CityParticleFrame& frame);
// The retail system for the scene's first emitter. When the scene carries the
// "__irrlicht_Diffuse_color" track, the DiffuseColorTrack hook is bound (prepareMaterial binds it
// in the original), which also enables the color model's per-particle initialisation. The hook
// is the original CAnimationTrackEx::getValue(SAnimation const&, int, void*, int&, bool) 0x28e5f9
// that applyPColor 0x2a77bd calls through track vt+0x3c (OG-160): the OG-132 color-track sampler
// at the passed integer ms with interpolation on; the frame hint is an output only.
RetailParticleSystem cityParticleSystem(const CityScene& scene);
// An emitter parameter animation (CFloat track, constructAnimation 0x297495) as the original
// CAnimationTrack::applyValue(int, void*, bool) 0x28dc6d writes it at integer timeMs, or
// `authored` when the emitter has no track for the parameter (OG-160).
float cityParticleParameter(const CityParticleEmitter& emitter, CityParticleParameter parameter,
                            int32_t timeMs, float authored);
// The emitter's animated BirthRate (property 28) at timeMs, or the authored value.
float cityParticleBirthRate(const CityParticleEmitter& emitter, int32_t timeMs);
std::vector<CityParticle> cityParticles(const RetailParticleSystem& system);
