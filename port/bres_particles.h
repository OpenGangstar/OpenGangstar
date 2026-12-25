#pragma once

// The particle emitters of a BRES scene.

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

enum class CityParticleParameter : uint32_t {
    birthRate = 28, targetSize = 29, sizeVariation = 30, speedVariation = 32, animationLength = 43
};

// timeMs is the signed source word (CAnimationTrack::applyValue 0x28dc6d compares and converts it as int32).
struct CityParticleKey { int32_t timeMs; float value; };

// OG-374: timeMs is the signed source word as well (the same CAnimationTrack::applyValue key array).
struct CityDiffuseColorKey { int32_t timeMs; std::array<float, 4> rgba; };

struct CityParticleEmitter {
    std::string name;
    uint32_t type, maxParticles;
    std::array<float, 3> dimensions{};
    float birthRate, life, lifeVariation, targetSize, sizeVariation, sizeGrowthTime, sizeFadeTime,
          speed, speedVariation;
    std::map<CityParticleParameter, std::vector<CityParticleKey>> tracks;
    std::array<float, 3> direction{};
    float directionVariation = 0;
    uint32_t animationMapping = 0;
    float animationOffset = 0, animationOffsetVariation = 0, animationLength = 1,
          animationScale = 1, animationScaleVariation = 0;
    float radius = 0, height = 0;
};
