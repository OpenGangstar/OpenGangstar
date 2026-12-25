#pragma once

// OG-152: the original irr::ps particle system behind irr::collada::CParticleSystemSceneNode
// (see PARTICLES.md). Every operation follows the retail Thumb code instruction order in
// single precision; the evidence is tests/retail_particles.cpp over original execution.

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

struct CityScene;

// CParticleSystemSceneNode::initParticleSystem 0x2acb41 parameter set (IParticleContext names).
struct RetailParticleSettings {
    uint32_t emitterType = 0;                    // "EmitterType": 0 box, 1 sphere, 2 cylinder
    uint32_t maxParticles = 1;                   // "MaxParticles" (PGenerationModel default 1)
    float birthRate = 1;                         // "BirthRate" (default 1)
    float life = 0, lifeVariation = 0;           // PLifeModel
    float targetSize = 0, sizeVariation = 0, sizeGrowthTime = 0, sizeFadeTime = 0; // PSizeModel
    float speed = 0, speedVariation = 0;         // PMotionModel
    std::array<float, 3> direction{};            // "Direction"
    float directionVariation = 0;                // "DirectionVariation"
    uint32_t animKeyMapping = 0;                 // PColorModel "AnimKeyMappingType"
    float animOffset = 0, animOffsetVariation = 0, animLength = 0, animLengthVariation = 0;
    float animScale = 0, animScaleVariation = 0; // "AnimScaleMultiplier"(+Variation)
    float radiusLength = 0, width = 0, height = 0; // PEmitterModel domain parameters
};

// SEmitter (CColladaDatabase::getEmitter, 144-byte records at SCollada+96) as read by
// initParticleSystem; scene.bytes is the unrelocated BRES image.
RetailParticleSettings retailParticleSettings(const CityScene& scene, size_t emitterIndex);

// irr::ps::SParticle (80 bytes). Field names follow the models that own them.
struct RetailParticle {
    std::array<float, 3> position{}, velocity{};
    uint32_t color = 0xffffffff;
    std::array<float, 6> textureTransform{1, 0, 0, 0, 1, 0}; // PColorModel UV matrix rows
    float animOffset = 0, animLength = 0, age = 0, life = 0, size = 0, targetSize = 0;
};

// PRenderDataBillboardModel::getRenderData 0x2aa7a1 output vertex (CPSQuadMeshBuffer layout).
struct RetailParticleVertex {
    std::array<float, 3> position, normal;
    std::array<float, 2> uv;
    uint32_t color;
};

class RetailParticleSystem {
public:
    explicit RetailParticleSystem(const RetailParticleSettings& settings);

    RetailParticleSettings settings;   // animated parameters may be changed between updates
    // getWorldMatrixPtr: the node AbsoluteTransformation (Irrlicht CMatrix4 element order).
    // Null keeps the emission domain untransformed.
    const std::array<float, 16>* worldMatrix = nullptr;
    // "DiffuseColorTrack": the SAnimation track evaluation applyPColor calls as
    // track->vt+0x3c(animation, timeMs, &color, &frameHint, 1). Unset = no track (the color
    // model then leaves AnimOffset/AnimLength per particle at the generation default 0).
    std::function<uint32_t(int32_t timeMs, int32_t frameHint, uint32_t color)> diffuseColorTrack;

    void init();                 // IParticleSystem::init 0x2a62e1
    void update(float seconds);  // IParticleSystem::update 0x2a638d (absolute time, s)
    // collada::CParticleSystemSceneNode::OnAnimate 0x2a7189 (scene-manager time in ms).
    void onAnimate(uint32_t timeMs) { update(static_cast<float>(timeMs) / 1000.f); }
    const std::vector<RetailParticle>& particles() const { return live; }
    uint32_t seed() const { return random; }

    // getRenderData over a view matrix; materialColor is the node SMaterial+0x54 SColor word.
    void renderData(const std::array<float, 16>& view, uint32_t materialColor,
                    std::vector<RetailParticleVertex>& vertices, std::vector<uint16_t>& indices) const;
    // The retail color/UV animation time in ms (applyPColor) for a live particle.
    float colorTimeMs(const RetailParticle&) const;

private:
    double rand();
    void generateDomain();
    std::vector<RetailParticle> live;
    uint32_t random = 123456789, initialSeed = 123456789; // PSRandom (IParticleSystem+4/+8)
    float time = 0, previousTime = 0, delta = 0, remainder = 0;
    // PDBox state: originals, corners and size.
    std::array<float, 3> boxSize{}, boxMin{}, boxMax{}, boxExtent{};
};

// The retail system for the scene's first emitter. When the scene carries the
// "__irrlicht_Diffuse_color" track, the DiffuseColorTrack hook is bound (prepareMaterial binds it
// in the original), which also enables the color model's per-particle initialisation. The hook
// is the original CAnimationTrackEx::getValue(SAnimation const&, int, void*, int&, bool) 0x28e5f9
// that applyPColor 0x2a77bd calls through track vt+0x3c (OG-160): the OG-132 color-track sampler
// at the passed integer ms with interpolation on; the frame hint is an output only.
RetailParticleSystem cityParticleSystem(const CityScene& scene);
