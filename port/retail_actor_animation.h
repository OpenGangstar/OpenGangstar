#pragma once

#include "retail_animation.h"

#include <map>
#include <memory>
#include <string_view>
#include <vector>

// Owns decoded clips in ORIGINAL indexed timeline order. Exact name lookup is
// first-match strcmp semantics; duplicate names never replace indexed entries.
// The authoritative city_assets decoder supplies the original signed intervals.
class RetailActorAnimationCatalog {
  public:
    explicit RetailActorAnimationCatalog(std::vector<CityAnimationClip>);
    const CityAnimationClip& at(std::int32_t animation) const;
    std::int32_t find(std::string_view exactName) const;
    const std::vector<CityAnimationClip>& clips() const { return entries; }
    // OG-743: the clips with their tracks bound to the nodes of `model`, one copy for all live bindings of that model.
    // A copy is about 0.5 MB, and the scene pools make a binding for each NPC and never drop it. The model outlives its
    // bindings (below), so a live copy's address names one model.
    std::shared_ptr<const std::vector<CityAnimationClip>> bound(const CityScene& model) const;
  private:
    std::vector<CityAnimationClip> entries;
    mutable std::map<const CityScene*, std::weak_ptr<const std::vector<CityAnimationClip>>> boundEntries;
};
// OG-389: Character's catalogue is cut from the one decoded library (RetailActorAnimationGlobals over
// CityAnimationLibraries::require(retailActorAnimationResource)); there is no separate catalogue loader.

// Required original scene operations, not a source CityNode masquerading as a
// live actor. Nonnull identities are genuine caller-owned runtime instances.
// The host/model, catalog, live clock/flags, nodes and mesh outlive the binding.
// These operations must implement the named original effects, not empty hooks.
// Original allocation/refcount/scene-manager ownership remains the host's.
class RetailActorAnimationSceneHost {
  public:
    virtual ~RetailActorAnimationSceneHost() = default;
    virtual const CityScene& sourceModel() const = 0;
    virtual const void* actorInstance() const = 0;
    virtual void constructAnimator(std::string_view resource) = 0;
    virtual bool hasSharedTimeline() const = 0;
    virtual void retainAnimatorTimeline(const std::array<std::int32_t, 7>& fistsCombatSequence) = 0;
    virtual void clearAnimatorTimeline() = 0;
    virtual void bindAnimatorToActor() = 0;
    virtual void releaseAnimatorReference() = 0;
    virtual const void* findNodeByUID(std::string_view exactUID) = 0;
    virtual void setFirstChildRenderingLayer(const void* node, std::int32_t layer) = 0;
    virtual void setColor(const void* node, std::uint32_t color, std::uint32_t type) = 0;
    virtual void setMaterialFlag(const void* node, std::uint32_t flag, bool value) = 0;
    virtual void registerShadow(const void* node) = 0;
    virtual const void* findMesh() = 0;
};

class RetailActorAnimationWeaponHost {
  public:
    virtual ~RetailActorAnimationWeaponHost() = default;
    virtual std::int32_t weaponType() = 0;
    // Called against the LIVE actor before accepted clock/flag commit. Mutated
    // cache, retained root height, speed multiplier and unrelated flags survive.
    virtual void reloadRocket() = 0;
};

// The interval source of an accepted Character::setAnimation0x2f1d91 commit:
// signed {getClipStart, getClipEnd} of the requested clip
// (CTimelineController vt+0x20 / +0x24; vt+0x28 getClipLength is end - start).
class RetailActorAnimationIntervals {
  public:
    virtual ~RetailActorAnimationIntervals() = default;
    virtual std::array<std::int32_t, 2> clipInterval(std::int32_t animation) const = 0;
};

// Character::setAnimation(int, float, bool, bool, bool)0x2f1d91 over the live
// clock/flags: the verified guards, the live rocket reload when leaving 67
// with weapon type 7, then the accepted commit with the interval read from
// `intervals` (the original reads Character::s_timelineController, never the
// object's own animator). Shared by the binding and by unbound Characters.
RetailAnimationSelection selectRetailActorAnimation(RetailAnimationClock&, std::uint32_t& movementFlags,
    const RetailAnimationRequest&, bool inCinematic, RetailActorAnimationWeaponHost&,
    const RetailActorAnimationIntervals&);

// The original Player passes Bip01-node; NPC callers may pass their proved UID.
// Binding does not clear the constructor's cached root, reset the clock, or
// select an initial animation. It preserves the host's setup side effects.
class RetailActorAnimationBinding {
  public:
    RetailActorAnimationBinding(const RetailActorAnimationCatalog&,
        RetailActorAnimationSceneHost&, RetailAnimationClock&, std::uint32_t& movementFlags,
        std::string_view rootUID = "Bip01-node");
    RetailActorAnimationBinding(const RetailActorAnimationBinding&) = delete;
    RetailActorAnimationBinding& operator=(const RetailActorAnimationBinding&) = delete;
    RetailAnimationSelection select(const RetailAnimationRequest&, bool inCinematic,
                                    RetailActorAnimationWeaponHost&);
    const CityAnimationClip& clip(std::int32_t animation) const;
    const CityAnimationChannel& rootChannel(std::int32_t animation) const;
    RetailAnimationStep advance(float elapsedMs, const std::array<float, 16>& absoluteActorMatrix,
        bool bodyPresent, std::optional<std::array<float, 2>> direction = {},
        RetailAnimationInterpolation = RetailAnimationInterpolation::linear,
        RetailAnimationPoseEvaluator* pose = nullptr);
    const void* actorInstance() const { return actor; }
    const void* rootInstance() const { return root; }
    const void* shadowInstance() const { return shadow; }
    const void* meshInstance() const { return mesh; }
    std::size_t rootSourceNode() const { return rootNode; }
    const CityScene& sourceModel() const { return model; }
    const RetailActorAnimationCatalog& clips() const { return catalog; }
    // OG-161: NPC::grabSceneNode0x2fd949 copies a pooled node's AnimationInfo
    // words into the grabbing NPC (+164), whose own clock and movement flags
    // then drive the bound animator. The scene operations are not repeated.
    void rebind(RetailAnimationClock& liveClock, std::uint32_t& movementFlags) {
        clock = &liveClock;
        flags = &movementFlags;
    }
    const RetailAnimationClock& boundClock() const { return *clock; }
    const std::uint32_t& boundFlags() const { return *flags; }

  private:
    const RetailActorAnimationCatalog& catalog;
    const CityScene& model;
    RetailAnimationClock* clock;
    std::uint32_t* flags;
    std::shared_ptr<const std::vector<CityAnimationClip>> boundClips;
    const void* actor = nullptr;
    const void* root = nullptr;
    const void* shadow = nullptr;
    const void* mesh = nullptr;
    std::size_t rootNode = 0;
};
