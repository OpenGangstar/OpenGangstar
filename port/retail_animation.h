#pragma once

#include "bres_animation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

enum class RetailAnimationInterpolation { step, linear };

// OG-376 / OG-379: the original's own key search over a raw key array, shared by CAnimationTrack::applyValue
// (int, void*, bool) 0x28dc6d (0x28dc88..0x28dcac), (int, void*, int&, bool) 0x28da89 (0x28daac..0x28dad0)
// and the weighted (int, void*, int&, float, bool) 0x28d89d (0x28d8c4..0x28d8e8), and by
// CAnimationTrackEx::getValue 0x28d998 and 0x28db78: last = count - 1 (`subs r0`); a single key
// (last <= 0, `ble`) takes key last; else lo = 1, hi = last, and while lo <= hi, mid = (lo + hi) >> 1
// (`asrs`), time < key[mid] (signed `cmp` / `blt`) gives hi = mid - 1, else lo = mid + 1; the key is hi.
// key[0] is never compared. No order is validated, so equal and decreasing times select whatever this
// loop selects there. The caller guarantees a nonempty, int32-indexable array (count 0 reads key[-1] in
// the original). `Time` is int32 for every original path; the port's own renderer sampler (city_view)
// passes fractional milliseconds through the same loop.
template<class Keys, class Time> std::size_t retailAnimationKeyIndex(const Keys& keys, Time time)
{
    const std::int32_t last = std::int32_t(keys.size()) - 1;
    std::int32_t hi = last;
    for (std::int32_t lo = 1; lo <= hi;) {
        const std::int32_t mid = (lo + hi) >> 1;
        if (time < keys[std::size_t(mid)].timeMs) hi = mid - 1;
        else lo = mid + 1;
    }
    return std::size_t(hi);
}

// The int32 key time differences of applyValue (`subs`, then `__aeabi_i2f`, 0x28dce4 / 0x28dce8 and
// 0x28dcf4 / 0x28dcf6 in 0x28dc6d): two's complement wrapping, as on ARM.
inline std::int32_t retailAnimationTimeDifference(std::int32_t a, std::int32_t b)
{
    const std::uint32_t bits = std::uint32_t(a) - std::uint32_t(b);
    std::int32_t value;
    std::memcpy(&value, &bits, 4);
    return value;
}

template<class Key> struct RetailAnimationKeyBracket {
    const Key& first;
    const Key* second; // null: the first key applies alone
    float amount;
};

// applyValue after the search: an exact key, the last key, or no interpolation applies the key alone;
// otherwise the amount is i2f(t - k) / i2f(k1 - k) (__aeabi_fdiv 0x28dcfe in 0x28dc6d), then the two
// `__aeabi_fcmplt` clamps (0x28dd0c / 0x28dd1a): amount < 0 gives 0, then !(amount < 1) gives 1. Equal
// adjacent times divide by zero; the dividend is never 0 there (time == key[index] took the exact branch),
// so the quotient is +-inf and the clamps give 1 or 0. A NaN would also give 1 (std::clamp would keep it).
template<class Keys>
auto retailAnimationBracket(const Keys& keys, std::int32_t time, bool interpolate)
{
    using Key = typename Keys::value_type;
    const auto index = retailAnimationKeyIndex(keys, time);
    const auto& first = keys[index];
    if (time == first.timeMs || index + 1 == keys.size() || !interpolate)
        return RetailAnimationKeyBracket<Key>{first, nullptr, 0};
    const auto& second = keys[index + 1];
    float amount = float(retailAnimationTimeDifference(time, first.timeMs)) /
                   float(retailAnimationTimeDifference(second.timeMs, first.timeMs));
    if (amount < 0.f) amount = 0.f;
    if (!(amount < 1.f)) amount = 1.f;
    return RetailAnimationKeyBracket<Key>{first, &second, amount};
}

using RetailAnimationQuaternion = std::array<float, 4>;
// Original quaternion normalization and slerp: no implicit normalization of
// authored keys, shortest-path sign change applies to FIRST, and only the
// near-linear slerp branch normalizes its result.
RetailAnimationQuaternion retailAnimationNormalizeQuaternion(RetailAnimationQuaternion);
RetailAnimationQuaternion retailAnimationSlerp(RetailAnimationQuaternion first,
    RetailAnimationQuaternion second, float amount);

struct RetailAnimationPoseTransform {
    std::array<float, 3> translation{};
    RetailAnimationQuaternion rotation{0, 0, 0, 1};
    std::array<float, 3> scale{1, 1, 1};
    // OG-538: the node's visible flag as a CVisibility track writes it (ISceneNode::setVisible).
    bool visible = true;
};
// Times are relative to the clip: the whole library track is sampled at channel.clipStartMs + relativeMs
// (OG-379; an int32 overflow of that sum is an explicit stop). A rotation's interpolation is original
// quaternion slerp.
// OG-386: `interpolation` is the animator's applyValue flag (CSceneNodeAnimator mode != 1, which
// applyAnimationValues 0x2af335 passes; linear for the constructor's mode 0). The track's own sampler
// selector (CityAnimationChannel::interpolationSelector) gates it as applyValue does: selector 0 applies
// the key alone whatever the flag.
// OG-538: a CVisibility channel applies key k alone whatever the flag (CVisibility::applyKeyBasedValue
// 0x296129 and its bracket variant 0x296141 both forward the selected key index only); a material colour
// channel carries no values (its byte keys live in CityAnimationLibraryTrack::color) and throws.
std::array<float, 4> sampleRetailAnimationChannel(const CityAnimationChannel&,
    int32_t relativeMs, RetailAnimationInterpolation = RetailAnimationInterpolation::linear);
// OG-386: the same sampler at an absolute track time: the time the original hands applyValue after its
// own mapping (CTimelineController+4, or Character's start + cursor % length). channel.clipStartMs is
// not read.
std::array<float, 4> sampleRetailAnimationChannelAt(const CityAnimationChannel&,
    int32_t absoluteMs, RetailAnimationInterpolation = RetailAnimationInterpolation::linear);
// OG-538: every node track class the animator binds: CPosition, CPositionX / Y / Z (lanes +0 / +4 / +8,
// getKeyBasedValue 0x2922d5 / 0x292319), the quaternion, CScale and CVisibility (pose.visible, key value
// >= 1 as RetailColladaAnimator::applyAt). A CFloat channel writes its IParticleContext parameter, not a
// node pose, and throws here, as does a material colour channel.
void applyRetailAnimationChannel(RetailAnimationPoseTransform&, const CityAnimationChannel&,
    int32_t relativeMs, RetailAnimationInterpolation = RetailAnimationInterpolation::linear);

// OG-538: the clip cut of a decoded library: the one reader the CityAssets clip loader
// (readClipIndexed, bres_animation.cpp) delegates to (OG-589). The original has no per-clip track filter:
// CColladaDatabase::constructAnimator() 0x297c51 adds every non-NULL constructAnimation(i) 0x297c3d /
// 0x297495 track of the library to the CSceneNodeAnimator (addAnimationTrack 0x2af67d, the loop at
// 0x297cc4..0x297cf6), and the clip (SLibraryAnimationClips) only bounds the timeline. So a clip channel
// is kept for every class of the library (readCityAnimationLibrary already drops the NULL classes and
// stops on an unported one), in library order, each the whole track plus the clip start (OG-379):
// - node tracks (CPosition, CPositionX / Y / Z, the quaternion, CScale, CVisibility) bind to the model
//   node the track target names (forceBind 0x2b3614's node search);
// - CFloat emitter tracks (properties 28..46) bind to the node holding the particle emitter the target
//   names (forceBind's IParticleContext parameter of that emitter);
// - material colour tracks (21..25) are not clip channels: their byte keys and base word stay in the
//   library track (CityAnimationLibraryTrack::color, read by RetailColladaAnimator and
//   readCityColorAnimationTracks), which CityAnimationChannel cannot hold.
// With a model, a track whose target the model lacks stays unbound (no channel); without one, every
// kept track is a channel with no node. A clip with no channel throws unless allowEmpty.
bool retailAnimationClipKeeps(CityAnimationTransform);
// OG-589: the model node a kept track's target selects, the one rule of the cut and of
// bindCityAnimationTracks: the node of that name (forceBind 0x2b3614's getSceneNodeFromUID), or for a CFloat
// track the node holding the emitter of that name (forceBind's getParticleSystem 0x2b31a5 lookup).
std::optional<size_t> retailAnimationTargetNode(const CityScene& model, CityAnimationTransform,
    const std::string& target);
CityAnimationClip cutRetailAnimationClip(const CityAnimationLibrary&, const CityScene* model, uint32_t index,
    const std::string& name, bool allowEmpty);
// Full signed source-domain counterpart, sharing the existing search/typed
// interpolation. Equal times select the rightmost key. Original ARM time
// differences wrap in int32 before float conversion. Scratch is an output.
// OG-376: the search is CAnimationTrack::applyValue's own loop (0x28da89 / 0x28d89d / 0x28dc6d) and
// the bracket amount its two clamps; no key order is validated (equal and decreasing times sample
// as in the original, an equal-time bracket giving amount 0 or 1).
int32_t selectRetailAnimationLibraryKey(const CityAnimationLibraryTrack&, int32_t timeMs);
std::array<float, 4> sampleRetailAnimationLibraryTrack(const CityAnimationLibraryTrack&,
    int32_t timeMs, RetailAnimationInterpolation, int32_t* selectedIndex = nullptr);

// OG-132 material color tracks (CColorCommonVirtual, constructAnimation 0x297495 properties
// 21..25). The original CAnimationTrack::applyValue(int, void*, bool) 0x28dc6d binary search and
// bracket amount are the shared library-track ones above. Whole-color tracks interpolate with
// SColor::getInterpolated 0x228a19 (amount clamped to [0,1], per byte float
// a + t*(b - a) clamped to [0,255], truncated); component tracks write the truncated
// float(a0) + t*float(a1 - a0) byte (0x298fc5) into a copy of `baseWord`, the word at
// *(SAnimation+0x20) (CityColorAnimationTrack). The result is applied to the material with
// the current-color mutation (CColorMaterialDiffuseApplyValueEx = SMaterial current color84,
// RetailMaterialState::setColor selector 0).
struct RetailColorTrackSample {
    std::uint32_t color = 0;      // SColor word written to the material
    std::int32_t key = 0;         // selected first key
    bool interpolated = false;    // applyKeyBasedValue(k0, k1, t) rather than (k)
    float amount = 0;
};
RetailColorTrackSample sampleRetailColorTrack(const CityColorAnimationTrack&, std::int32_t timeMs,
    bool interpolate, std::uint32_t baseWord);
// The runtime base word: the stored word, plus the BRES load address when it is relocated.
std::uint32_t retailColorTrackBaseWord(const CityColorAnimationTrack&, std::uint32_t loadAddress);
// CAnimationTrack::applyValue(time, material, interpolate) on a material.
RetailColorTrackSample applyRetailColorTrack(RetailMaterialState&, const CityColorAnimationTrack&,
    std::int32_t timeMs, bool interpolate, std::uint32_t baseWord);

// Genuine live-pose operations, supplied by an owning actor runtime. evaluate
// applies the whole bound animator at the selected time and reads its live root.
// The caller applies body/wake intents before the final visualRootTranslation
// setter, as in the existing controller. No clock or body is owned here.
class RetailAnimationPoseEvaluator {
  public:
    virtual ~RetailAnimationPoseEvaluator() = default;
    virtual std::array<float, 3> evaluate(int32_t relativeMs, int32_t absoluteMs) = 0;
};

// Native state, independent of the original ARM object layout. Times are integer
// milliseconds in the original timeline; cursor/rate deliberately remain float.
struct RetailAnimationClock {
    int32_t animation = -1;
    int32_t startMs = 0, endMs = 0;
    float cursor = 0, rate = 0;
    int32_t speedMultiplier = 1;
    bool loop = false, rootMotion = false, directionalMotion = false;
    int32_t nextAnimation = -1; // Character +0xf4; sole owner (RetailCharacter::nextAnimationWord binds it)
    std::array<float, 3> cachedRoot{};
    float rootHeight = 0;
};

struct RetailAnimationRequest {
    int32_t animation;
    float speed;
    bool loop, rootMotion, directionalMotion;
};

enum class RetailAnimationSelection { rejected, repeated, cleared, deferred, accepted };
struct RetailAnimationSelectionResult {
    RetailAnimationSelection selection;
    // Character calls Weapon::reloadRocket on this accepted transition. The
    // controller must consume this intent; this clock does not own a weapon.
    bool reloadRocket = false;
};

bool retailAnimationCanBeInterrupted(int32_t animation);
// Original guards only. Clear/defer apply their original state mutations;
// accepted leaves clock/flags untouched and does no interval/rate validation.
// A host must perform required live reload before accepted-transition commit.
RetailAnimationSelection guardRetailAnimationSelection(RetailAnimationClock&,
    const RetailAnimationRequest&, uint32_t& movementFlags, bool inCinematic);
RetailAnimationSelectionResult selectRetailAnimation(RetailAnimationClock& clock,
    const RetailAnimationRequest& request, int32_t startMs, int32_t endMs,
    uint32_t& movementFlags, bool inCinematic, int32_t weaponType = -1);
// Accepted branch only, after the host has evaluated guards and performed any
// required live reload callback. Does not rerun guards or reload. Reads the
// CURRENT speed multiplier/cache/flags so callback effects survive the commit.
void commitAcceptedRetailAnimation(RetailAnimationClock& clock,
    const RetailAnimationRequest& request, int32_t startMs, int32_t endMs,
    uint32_t& movementFlags);
bool retailAnimationLastFrame(const RetailAnimationClock& clock, float advance);

// The original Character root is a local translation, not a sampled skeleton.
// OG-379: the channel is the whole library track plus the clip start (readClipIndexed); any key order
// samples as in the original (OG-376), and a clip edge between two keys interpolates across it.
std::array<float, 3> sampleRetailAnimationRoot(const CityAnimationChannel& channel,
    int32_t relativeMs, RetailAnimationInterpolation interpolation);
// OG-386: at an absolute time (advanceRetailAnimation samples at the clock's start + relative).
std::array<float, 3> sampleRetailAnimationRootAt(const CityAnimationChannel& channel,
    int32_t absoluteMs, RetailAnimationInterpolation interpolation);

struct RetailAnimationStep {
    bool lastFrame = true;
    bool evaluated = false;
    int32_t relativeMs = 0, absoluteMs = 0;
    std::array<float, 3> sampledRoot{};
    // Original 0.001f scaling is applied to each sampled segment before summing.
    std::array<float, 3> scaledDisplacement{};
    std::array<float, 3> visualRootTranslation{};
    std::optional<std::array<float, 2>> bodyVelocity;
    bool wakeBody = false;
};

// absoluteMatrix is Irrlicht's column-major actor absolute matrix. Its
// translation is deliberately excluded from displacement transformation.
// No bodyVelocity means preserve existing body velocity, not assign zero.
// OG-386: the root is sampled at the clock's absolute time (clock.startMs + relative); the clock is the
// one source of the clip start, root->clipStartMs is not read.
RetailAnimationStep advanceRetailAnimation(RetailAnimationClock& clock, float elapsedMs,
    const CityAnimationChannel* root, const std::array<float, 16>& absoluteMatrix,
    bool bodyPresent, std::optional<std::array<float, 2>> direction = {},
    RetailAnimationInterpolation interpolation = RetailAnimationInterpolation::linear,
    RetailAnimationPoseEvaluator* pose = nullptr);
