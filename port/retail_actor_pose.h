#pragma once

#include "retail_actor_scene.h"
#include "retail_animation.h"
#include "retail_collada_animator.h"

class RetailTimeline;

// Original plain animator, manually evaluated by Character after timeline detach. Nodes
// retain this animator; the animator keeps only a weak scene owner. Create via
// create(), then bind a genuine shared scene. There is no ownership cycle.
//
// OG-169: the CSceneNodeAnimator body (tracks, length, onBind/forceBind/
// forceUnbind, apply loop, timeline attachment) is the shared RetailColladaAnimator.
// This class adds only Character's composition: the weak genuine scene owner and
// its lifetime checks, the Bip01-node root-motion target and evaluate(). Character
// attaches its own timeline (RetailActorAnimationHost), so construction attaches
// none; apply() is the detached path (time % length) Character uses after
// clearing that timeline.
class RetailActorPose final : public RetailColladaAnimator,
                             public RetailAnimationPoseEvaluator {
public:
    static std::shared_ptr<RetailActorPose> create(std::shared_ptr<const CityAnimationLibrary>);
    RetailActorPose(const RetailActorPose&) = delete;
    RetailActorPose& operator=(const RetailActorPose&) = delete;
    void bind(std::shared_ptr<RetailActorScene>);
    void animateNode(RetailActorSceneNode&, uint32_t) override;
    void apply(uint32_t absoluteMs);
    std::array<float, 3> evaluate(int32_t relativeMs, int32_t absoluteMs) override;
    bool boundTo(const RetailActorScene&) const;

private:
    explicit RetailActorPose(std::shared_ptr<const CityAnimationLibrary>);
    void validateBind(RetailActorSceneNode&) override;
    void prepareForceBind() override;
    std::weak_ptr<RetailActorScene> owner;
    RetailActorSceneNode* rootMotion = nullptr;
};
