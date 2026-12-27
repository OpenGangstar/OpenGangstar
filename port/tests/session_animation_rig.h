#pragma once

// The session's animation functions for the tests that hold a clip channel or a track (OG-746 step T).
//
// Play samples the animation library in one place, RetailColladaAnimator::applyAt over the bound nodes. A Character's
// animator is the derived RetailActorPose, which advanceRetailAnimation evaluates at the clock's absolute time
// (retailCharacterUpdateAnimation), and Character::setAnimation is selectRetailActorAnimation. A test that has only a
// CityAnimationChannel builds a library of that one track here and reads the value back from the node.

#include "retail_actor_animation.h"
#include "retail_actor_pose.h"
#include "retail_actor_scene.h"
#include "retail_animation.h"
#include "retail_collada_animator.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace session_animation {

// ---- Character::setAnimation 0x2f1d91 with a fixed clip interval and weapon.
struct FixedWeapon final : RetailActorAnimationWeaponHost {
    std::int32_t type;
    bool reloaded = false;
    explicit FixedWeapon(std::int32_t t) : type(t) {}
    std::int32_t weaponType() override { return type; }
    void reloadRocket() override { reloaded = true; }
};
struct FixedInterval final : RetailActorAnimationIntervals {
    std::array<std::int32_t, 2> interval;
    FixedInterval(std::int32_t start, std::int32_t end) : interval{start, end} {}
    std::array<std::int32_t, 2> clipInterval(std::int32_t) const override { return interval; }
};
struct Selected {
    RetailAnimationSelection selection;
    bool reloadRocket;
};
inline Selected select(RetailAnimationClock &clock, const RetailAnimationRequest &request, std::int32_t startMs,
                       std::int32_t endMs, std::uint32_t &flags, bool cinematic, std::int32_t weaponType = -1) {
    FixedWeapon weapon(weaponType);
    const auto selection =
        selectRetailActorAnimation(clock, flags, request, cinematic, weapon, FixedInterval(startMs, endMs));
    return {selection, weapon.reloaded};
}

// ---- The animator at any absolute time. A detached animator takes its time modulo the library's period, and an attached
// one takes the time of its timeline; both hand it to applyAt, which is called here with the time of the test.
class Animator final : public RetailColladaAnimator {
  public:
    explicit Animator(std::shared_ptr<const CityAnimationLibrary> library)
        : RetailColladaAnimator(std::move(library), nullptr) {}
    void at(std::int32_t absoluteMs, RetailAnimationInterpolation interpolation) {
        setMode(interpolation == RetailAnimationInterpolation::step ? 1 : 0);
        applyAt(absoluteMs);
    }
};

inline CityAnimationLibraryTrack trackOf(const CityAnimationChannel &channel, std::uint32_t index = 0) {
    CityAnimationLibraryTrack track{};
    track.sourceIndex = index;
    track.sourceUid = "channel" + std::to_string(index);
    track.target = channel.target;
    track.transform = channel.transform;
    track.interpolationSelector = channel.interpolationSelector;
    track.outputSourceIndex = 1;
    track.keys = channel.keys;
    return track;
}

// A scene root with one node per target name, every node at the identity.
inline std::shared_ptr<RetailActorScene> sceneOf(const std::vector<std::string> &targets) {
    auto source = std::make_shared<RetailActorSceneSource>();
    source->model.path = "./session-animation.bdae";
    std::set<std::string> added;
    for (const auto &target : targets) {
        if (!added.insert(target).second)
            continue;
        CityNode node{};
        node.name = target;
        node.jointName = target;
        node.parent = -1;
        node.rotation = {0, 0, 0, 1};
        node.scale = {1, 1, 1};
        source->model.nodes.push_back(node);
    }
    source->model.visualScenes.push_back({"visual", "visual", 0, source->model.nodes.size()});
    return std::make_shared<RetailActorScene>(source);
}

// A whole library over a scene of its targets.
class Player {
  public:
    explicit Player(std::shared_ptr<const CityAnimationLibrary> source)
        : library(std::move(source)), animator(std::make_shared<Animator>(library)) {
        std::vector<std::string> targets;
        for (const auto &track : library->tracks)
            targets.push_back(track.target);
        scene = sceneOf(targets);
        animator->onBind(scene->root());
    }
    void at(std::int32_t absoluteMs, RetailAnimationInterpolation interpolation = RetailAnimationInterpolation::linear) {
        animator->at(absoluteMs, interpolation);
    }
    RetailActorSceneNode &node(std::size_t track) {
        auto *found = scene->root().findUid(library->tracks.at(track).target);
        if (!found || animator->target(track) != found)
            throw std::logic_error("The animator bound no node for track " + std::to_string(track) + ".");
        return *found;
    }
    // The lanes that the track wrote, from lane 0 on (as the key values stand in the library).
    std::array<float, 4> value(std::size_t track) {
        const auto &from = node(track);
        const auto &p = from.position();
        switch (library->tracks.at(track).transform) {
        case CityAnimationTransform::translation: return {p[0], p[1], p[2], 0};
        case CityAnimationTransform::translationX: return {p[0], 0, 0, 0};
        case CityAnimationTransform::translationY: return {p[1], 0, 0, 0};
        case CityAnimationTransform::translationZ: return {p[2], 0, 0, 0};
        case CityAnimationTransform::scale: return {from.scale()[0], from.scale()[1], from.scale()[2], 0};
        case CityAnimationTransform::rotation: return from.rotation();
        case CityAnimationTransform::visibility: return {from.locallyVisible() ? 1.f : 0.f, 0, 0, 0};
        case CityAnimationTransform::materialColor:
        case CityAnimationTransform::emitterParameter: break;
        }
        throw std::logic_error("Track " + std::to_string(track) + " writes no node.");
    }

  private:
    std::shared_ptr<const CityAnimationLibrary> library;
    std::shared_ptr<Animator> animator;
    std::shared_ptr<RetailActorScene> scene;
};

inline std::shared_ptr<CityAnimationLibrary> libraryOf(const CityAnimationChannel &channel) {
    auto library = std::make_shared<CityAnimationLibrary>();
    library->path = "./session-animation.bdae";
    library->tracks.push_back(trackOf(channel));
    return library;
}

// One channel at an absolute track time, and at a time relative to its clip.
inline std::array<float, 4> sampleAt(const CityAnimationChannel &channel, std::int32_t absoluteMs,
                                     RetailAnimationInterpolation interpolation = RetailAnimationInterpolation::linear) {
    Player player(libraryOf(channel));
    player.at(absoluteMs, interpolation);
    return player.value(0);
}
inline std::array<float, 4> sample(const CityAnimationChannel &channel, std::int32_t relativeMs,
                                   RetailAnimationInterpolation interpolation = RetailAnimationInterpolation::linear) {
    return sampleAt(channel, channel.clipStartMs + relativeMs, interpolation);
}
inline std::array<float, 3> sampleRoot(const CityAnimationChannel &channel, std::int32_t relativeMs,
                                       RetailAnimationInterpolation interpolation = RetailAnimationInterpolation::linear) {
    const auto value = sample(channel, relativeMs, interpolation);
    return {value[0], value[1], value[2]};
}
// One channel applied to a scene that has other values already.
inline void applyTo(RetailActorScene &scene, const CityAnimationChannel &channel, std::int32_t relativeMs,
                    RetailAnimationInterpolation interpolation = RetailAnimationInterpolation::linear) {
    auto animator = std::make_shared<Animator>(libraryOf(channel));
    animator->onBind(scene.root());
    if (!animator->target(0))
        throw std::logic_error("The animator bound no node for " + channel.target + ".");
    animator->at(channel.clipStartMs + relativeMs, interpolation);
    for (const auto &node : scene.nodes())
        node->removeBoundAnimator(*animator);
}

// ---- Character::updateAnimation 0x2f3489's step over the Character's own animator: the root track and, as in
// anim_ingame.bdae, a library whose period covers every clip (here through a second track of another node).
class RootPose {
  public:
    explicit RootPose(const CityAnimationChannel &root) {
        auto library = std::make_shared<CityAnimationLibrary>();
        library->path = "./session-animation.bdae";
        library->tracks.push_back(trackOf(root));
        library->tracks.back().target = "Bip01-node"; // the node that RetailActorPose reads as the root
        CityAnimationChannel whole{{}, CityAnimationTransform::scale, {{0, {1, 1, 1, 0}}, {0x40000000, {1, 1, 1, 0}}}, "period"};
        library->tracks.push_back(trackOf(whole, 1));
        scene = sceneOf({"Bip01-node", "period"});
        pose = RetailActorPose::create(std::move(library));
        pose->bind(scene);
    }
    RetailActorPose &evaluator() { return *pose; }

  private:
    std::shared_ptr<RetailActorScene> scene;
    std::shared_ptr<RetailActorPose> pose;
};
inline RetailAnimationStep advance(RetailAnimationClock &clock, float elapsedMs, const CityAnimationChannel *root,
                                   const std::array<float, 16> &absoluteMatrix, bool bodyPresent,
                                   std::optional<std::array<float, 2>> direction = {}) {
    std::optional<RootPose> pose;
    if (root)
        pose.emplace(*root);
    return advanceRetailAnimation(clock, elapsedMs, root, absoluteMatrix, bodyPresent, direction,
                                  RetailAnimationInterpolation::linear, pose ? &pose->evaluator() : nullptr);
}

} // namespace session_animation
