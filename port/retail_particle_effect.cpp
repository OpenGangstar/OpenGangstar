#include "retail_particle_effect.h"

#include "retail_actor_material.h"
#include "retail_actor_resource.h"
#include "retail_collada_animator.h"
#include "retail_timeline.h"

#include <stdexcept>
#include <utility>

std::int32_t retailParticleEffectMiddle(std::int32_t startMs, std::int32_t endMs)
{
    return static_cast<std::int32_t>(static_cast<float>(startMs + endMs) * 0.5f);
}

RetailParticleEffect::RetailParticleEffect(std::shared_ptr<RetailActorLoadedResource> resource,
                                           RetailColladaAnimatorDatabase& animators, const std::string& name)
    : scene(std::make_unique<RetailActorScene>(std::move(resource), RetailActorNodeFactory::gameFactory))
{
    const auto systems = scene->particleSystems();
    if (systems.size() != 1 || systems.front()->materialCount() != 1)
        throw std::runtime_error("Particle effect " + name + " needs one particle node with one bound material.");
    node = systems.front();
    animator = animators.attachSceneAnimator(*scene, name); // constructScene(true) 0x297d8d
    if (!animator || !animator->timeline())
        throw std::runtime_error("Particle effect " + name + " has no scene animation.");
    animator->timeline()->setLoop(false);
    animator->timeline()->setCallback([](RetailTimeline&, void* done) { *static_cast<bool*>(done) = true; }, &ended);
    animator->timeline()->jumpTo(startMs());
}

std::int32_t RetailParticleEffect::startMs() const { return animator->timeline()->startTime(); }
std::int32_t RetailParticleEffect::endMs() const { return animator->timeline()->endTime(); }

void RetailParticleEffect::restart() { node->particleSystem()->system().init(); }

void RetailParticleEffect::jumpTo(std::int32_t timelineMs)
{
    ended = false;
    animator->timeline()->jumpTo(timelineMs);
}
void RetailParticleEffect::setScale(float scale) { animator->timeline()->setScale(scale); }
std::int32_t RetailParticleEffect::timelineMs() const { return animator->timeline()->timeMs(); }
bool RetailParticleEffect::completed() const { return ended; }

void RetailParticleEffect::step(const RetailSceneMatrix& parent, std::uint32_t clockMs)
{
    auto& root = scene->root();
    // setRelativeTransformation 0x274185 leaves no flag for updateAbsolutePosition 0x273141 (the original's nodes get theirs
    // from the parent they were added to); setPosition's 0x20 makes it take the matrix as it stands.
    root.setRelativeTransformation(parent);
    root.setPosition({parent[12], parent[13], parent[14]});
    root.onAnimate(clockMs);
}

const RetailParticleSystem& RetailParticleEffect::system() const { return node->particleSystem()->system(); }
const std::vector<RetailParticle>& RetailParticleEffect::particles() const { return system().particles(); }
const RetailParticleSettings& RetailParticleEffect::settings() const { return system().settings; }

std::uint32_t RetailParticleEffect::materialColor() const { return node->materialOwner(0)->current().state.diffuse; }

void RetailParticleEffect::renderData(const std::array<float, 16>& view, std::vector<RetailParticleVertex>& vertices,
                                      std::vector<std::uint16_t>& indices) const
{
    node->particleSystem()->system().renderData(view, materialColor(), vertices, indices);
}
