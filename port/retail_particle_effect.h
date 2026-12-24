#pragma once

// OG-675: one retail particle scene (p_smoke_00 / p_fire_00 / p_explosion_00 / p_blood_00 .bdae) as the original runs it,
// for a renderer that does not draw it through a RetailActorGraph. There is no second particle implementation: this owns
// the retail session's own objects, a RetailActorScene (collada::CParticleSystemSceneNode under its SNode container) with
// the constructScene(true) animator tail (RetailColladaAnimator), and only holds that animator's timeline where the caller
// says. See PARTICLES.md "OG-675".

#include "retail_actor_scene.h"
#include "retail_particles.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class RetailActorLoadedResource;
class RetailColladaAnimator;
class RetailColladaAnimatorDatabase;

// Vehicle::Update 0x313c92..0x313d1e (RetailVehicle::timelineMiddle): jumpTo((int)((float)(start + end) * 0.5f)). A
// damaged car's smoke and a dead car's fire are put there in every frame, so their clips never run.
std::int32_t retailParticleEffectMiddle(std::int32_t startMs, std::int32_t endMs);

class RetailParticleEffect {
public:
    // `name`: the .bdae name `animators` keys its library by. Throws unless the scene has exactly one particle node with
    // one bound material and an animator.
    RetailParticleEffect(std::shared_ptr<RetailActorLoadedResource> resource, RetailColladaAnimatorDatabase& animators,
                         const std::string& name);
    RetailParticleEffect(const RetailParticleEffect&) = delete;
    RetailParticleEffect& operator=(const RetailParticleEffect&) = delete;

    // The scene's clip range (the ITimelineController's +0x10 / +0x14).
    std::int32_t startMs() const;
    std::int32_t endMs() const;
    // IParticleSystem::init 0x2a62e1: the original seed and no particles.
    void restart();
    // The ITimelineController calls the original makes on the scene's animator. After a jumpTo 0x2b292d the next step
    // plays that very time (it clears the "has a previous time" byte +0x39).
    void jumpTo(std::int32_t timelineMs);
    void setScale(float scale);
    std::int32_t timelineMs() const;
    bool completed() const; // the one-shot reached its end (its callback ran)
    // One ISceneNode::OnAnimate of the scene root under `parent` (an AbsoluteTransformation) at `clockMs`, the scene
    // manager's time: the timeline runs on and the animator writes every track there (the node tracks, all the emitter
    // parameters, the material colour), then CParticleSystemSceneNode::OnAnimate 0x2a7189 updates the particles.
    void step(const RetailSceneMatrix& parent, std::uint32_t clockMs);

    const std::vector<RetailParticle>& particles() const;
    // The emitter parameters as the animator left them.
    const RetailParticleSettings& settings() const;
    // The particle system itself, for the city's vertex layout (poseCityParticles).
    const RetailParticleSystem& system() const;
    // The emitter node's AbsoluteTransformation.
    const RetailSceneMatrix& absolute() const { return node->absolute(); }
    // SMaterial +0x54 of the bound material, the word getRenderData 0x2aa7a1 reads. An alpha track (p_fire_00) writes
    // *(SAnimation +0x20) with byte 3 replaced: (4, 0, 0, A).
    std::uint32_t materialColor() const;
    // PRenderDataBillboardModel::getRenderData over the driver's ETS_VIEW matrix, as
    // collada::CParticleSystemSceneNode::render 0x2ab179 calls it.
    void renderData(const std::array<float, 16>& view, std::vector<RetailParticleVertex>& vertices,
                    std::vector<std::uint16_t>& indices) const;

private:
    std::unique_ptr<RetailActorScene> scene;
    std::shared_ptr<RetailColladaAnimator> animator;
    RetailActorSceneNode* node = nullptr;
    bool ended = false;
};
