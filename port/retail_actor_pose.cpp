#include "retail_actor_pose.h"
#include "retail_timeline.h"

#include <stdexcept>

std::shared_ptr<RetailActorPose> RetailActorPose::create(std::shared_ptr<const CityAnimationLibrary> source)
{
    return std::shared_ptr<RetailActorPose>(new RetailActorPose(std::move(source)));
}
// The shared CSceneNodeAnimator ctor validates the library and runs every
// addAnimationTrack; Character attaches its timeline afterwards.
RetailActorPose::RetailActorPose(std::shared_ptr<const CityAnimationLibrary> source)
    : RetailColladaAnimator(std::move(source), nullptr)
{
    if (!periodMs()) throw std::runtime_error("Detached actor animator has zero modulo period.");
}
bool RetailActorPose::boundTo(const RetailActorScene& scene) const
{
    const auto live = owner.lock();
    return live.get() == &scene && boundRoot() == &scene.root();
}
void RetailActorPose::bind(std::shared_ptr<RetailActorScene> scene)
{
    if (!scene) throw std::invalid_argument("Actor pose binding requires a genuine live scene owner.");
    if (boundRoot() && owner.expired())
        throw std::logic_error("Create a fresh actor pose after its scene context expires.");
    owner = scene;
    onBind(scene->root());
}
void RetailActorPose::validateBind(RetailActorSceneNode& node)
{
    const auto live = owner.lock();
    if (!live || &live->root() != &node)
        throw std::logic_error("Bind actor pose through its genuine shared root context.");
}
void RetailActorPose::prepareForceBind()
{
    const auto live = owner.lock();
    if (!live || rootNode() != &live->root()) throw std::logic_error("Actor pose scene lifetime expired.");
    rootMotion = rootNode()->findUid("Bip01-node");
    if (!rootMotion) throw std::runtime_error("Actor pose requires the genuine live Bip01-node.");
}
void RetailActorPose::animateNode(RetailActorSceneNode&, uint32_t time)
{
    // Original0x2af0a1 forwards the supplied time to virtual applyAnimationValues.
    // Character binds manually; this class never adds an ordinary list entry.
    apply(time);
}
void RetailActorPose::apply(uint32_t absoluteMs)
{
    const auto live = owner.lock();
    if (!live || rootNode() != &live->root()) throw std::logic_error("Actor pose scene lifetime expired.");
    applyAt(detachedTime(absoluteMs));
}
std::array<float, 3> RetailActorPose::evaluate(int32_t, int32_t absoluteMs)
{
    const auto live = owner.lock();
    if (!live || rootNode() != &live->root() || !rootMotion)
        throw std::logic_error("Cannot evaluate an expired/unbound actor pose.");
    apply(static_cast<uint32_t>(absoluteMs));
    return rootMotion->position();
}
