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

std::string cityParticleTexture(const CityScene& scene);
std::array<float, 4> sampleCityDiffuseColor(const CityScene& scene, float timeMs);

struct CityParticle {
    std::array<float, 3> position, velocity;
    float age, lifetime, targetSize, size;
    int32_t colorTimeMs; // applyPColor time, truncated as the original passes it to the track
};

std::array<float, 4> cityParticleColor(const CityScene& scene, const CityParticle& particle, float emitterTimeMs);

struct CityParticleFrame {
    std::array<float, 3> origin{};
    std::array<std::array<float, 3>, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
};

// The node AbsoluteTransformation as an Irrlicht CMatrix4 (M[4 * axis + component], origin at 12..14).
std::array<float, 16> cityParticleWorld(const CityParticleFrame& frame);
// The retail system for the scene's first emitter. When the scene carries the
// "__irrlicht_Diffuse_color" track, the DiffuseColorTrack hook is bound (prepareMaterial binds it
// in the original), which also enables the color model's per-particle initialisation.
RetailParticleSystem cityParticleSystem(const CityScene& scene);
// The emitter's animated BirthRate (property 28) at animationMs, or the authored value.
float cityParticleBirthRate(const CityParticleEmitter& emitter, float animationMs);
std::vector<CityParticle> cityParticles(const RetailParticleSystem& system);
