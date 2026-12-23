#include "retail_animation.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {
int32_t integerCursor(float value)
{
    // Avoid native C++ float-to-int undefined behavior outside the evidenced
    // finite int32 clock domain; do not silently cap or wrap animation time.
    if (!std::isfinite(value) || double(value) < std::numeric_limits<int32_t>::min() ||
        double(value) > std::numeric_limits<int32_t>::max())
        throw std::runtime_error("Animation cursor exceeds the supported int32 timeline.");
    return static_cast<int32_t>(value);
}

int32_t clipLength(const RetailAnimationClock& clock)
{
    const int64_t length = int64_t(clock.endMs) - clock.startMs;
    if (length <= 0 || length > std::numeric_limits<int32_t>::max())
        throw std::runtime_error("Invalid original animation clip interval.");
    return static_cast<int32_t>(length);
}

size_t components(CityAnimationTransform transform)
{
    switch (transform) {
    case CityAnimationTransform::translationX:
    case CityAnimationTransform::translationY:
    case CityAnimationTransform::translationZ:
    case CityAnimationTransform::visibility:
    case CityAnimationTransform::emitterParameter: return 1; // CFloat: one float lane
    case CityAnimationTransform::materialColor: return 0;    // byte keys live in the color track
    case CityAnimationTransform::translation:
    case CityAnimationTransform::scale: return 3;
    case CityAnimationTransform::rotation: return 4;
    }
    throw std::runtime_error("Unsupported original animation channel transform.");
}

void validateChannel(const CityAnimationChannel& channel, RetailAnimationInterpolation interpolation)
{
    if (channel.keys.empty()) throw std::runtime_error("An original animation channel requires keys.");
    // retailAnimationKeyIndex runs the original's int32 search (count - 1, (lo + hi) >> 1), as the library
    // and color tracks already require.
    if (channel.keys.size() > size_t(std::numeric_limits<int32_t>::max()))
        throw std::runtime_error("An original animation channel requires int32-indexable keys.");
    if (interpolation != RetailAnimationInterpolation::step && interpolation != RetailAnimationInterpolation::linear)
        throw std::runtime_error("Unsupported original interpolation selector.");
    // OG-379: no order check. The channel is the whole library track (readClipIndexed), which the original
    // CAnimationTrack::applyValue searches (0x28dc6d / 0x28da89 / 0x28d89d) without validating the order;
    // equal and decreasing times sample as there (OG-376).
    const auto count = components(channel.transform);
    for (size_t i = 0; i < channel.keys.size(); ++i) {
        const auto& key = channel.keys[i];
        // Kept: the BRES loader already rejects nonfinite words (BresReader::scalar), and the native float
        // arithmetic would not reproduce libgcc soft-float NaN results bit for bit.
        for (size_t axis = 0; axis < count; ++axis)
            if (!std::isfinite(key.value[axis])) throw std::runtime_error("Nonfinite animation key value.");
    }
}

// OG-379: a clip-relative time maps onto the whole track at the clip start plus that time: the time the
// original hands applyValue is absolute (CTimelineController+4 at 0x2af364, or Character's clip start plus
// its cursor modulo the clip length). An int32 overflow is an explicit stop, as advanceRetailAnimation's.
int32_t channelTime(const CityAnimationChannel& channel, int32_t relativeMs)
{
    const int64_t time = int64_t(channel.clipStartMs) + relativeMs;
    if (time < std::numeric_limits<int32_t>::min() || time > std::numeric_limits<int32_t>::max())
        throw std::runtime_error("Animation sample exceeds the original timeline.");
    return static_cast<int32_t>(time);
}

// OG-386: applyValue's interpolate test is the animator's flag (applyAnimationValues 0x2af335 passes
// mode != 1, 0x2af368..0x2af374) AND the track's sampler word 0 (0x28d91e: `ldr r3, [r12]; cmp r3, #0`;
// the same test in 0x28da89 / 0x28dc6d). The caller's interpolation is the animator flag; the selector is
// the channel's own.
auto bracketAt(const CityAnimationChannel& channel, int32_t absoluteMs,
               RetailAnimationInterpolation interpolation)
{
    validateChannel(channel, interpolation);
    return retailAnimationBracket(channel.keys, absoluteMs,
                                  interpolation == RetailAnimationInterpolation::linear &&
                                      channel.interpolationSelector != 0);
}

void validateLibraryTrack(const CityAnimationLibraryTrack& track)
{
    if (track.keys.empty() || track.keys.size() > size_t(std::numeric_limits<int32_t>::max()))
        throw std::runtime_error("An original library track requires int32-indexable keys.");
    // OG-376: no order check. applyValue 0x28da89 / 0x28d89d (and addAnimationTrack 0x2af67d, which reads
    // key[0] and key[count - 1]) take the raw key array as it is; retailAnimationKeyIndex runs their search.
    // Nonfinite values stay an explicit stop: BresReader::scalar already rejects them at load, and the
    // native float arithmetic would not reproduce libgcc soft-float NaN results bit for bit.
    const auto count = components(track.transform);
    for (size_t i = 0; i < track.keys.size(); ++i) {
        for (size_t axis = 0; axis < count; ++axis)
            if (!std::isfinite(track.keys[i].value[axis]))
                throw std::runtime_error("Nonfinite original library key value.");
    }
}

template<class Bracket>
std::array<float, 4> sampleBracket(const Bracket& selected, CityAnimationTransform transform)
{
    auto value = selected.first.value;
    if (!selected.second) return value;
    if (transform == CityAnimationTransform::rotation)
        return retailAnimationSlerp(value, selected.second->value, selected.amount);
    for (size_t axis = 0; axis < components(transform); ++axis)
        value[axis] += (selected.second->value[axis] - value[axis]) * selected.amount;
    return value;
}

}

RetailAnimationQuaternion retailAnimationNormalizeQuaternion(RetailAnimationQuaternion q)
{
    const float length = ((q[0] * q[0] + q[1] * q[1]) + q[2] * q[2]) + q[3] * q[3];
    if (length != 1.f) {
        const float inverse = 1.f / std::sqrt(length);
        for (float& value : q) value *= inverse;
    }
    return q;
}

RetailAnimationQuaternion retailAnimationSlerp(RetailAnimationQuaternion first,
    RetailAnimationQuaternion second, float amount)
{
    for (size_t i = 0; i < first.size(); ++i)
        if (!std::isfinite(first[i]) || !std::isfinite(second[i]))
            throw std::runtime_error("Nonfinite original quaternion input.");
    if (!std::isfinite(amount)) throw std::runtime_error("Nonfinite quaternion interpolation amount.");
    float angle = ((second[0] * first[0] + second[1] * first[1]) + second[2] * first[2]) +
                  second[3] * first[3];
    if (angle < 0.f) {
        for (float& value : first) value = -value;
        angle = -angle;
    }
    float firstWeight, secondWeight;
    bool normalize = false;
    if (angle + 1.f > 0.05f) {
        if (1.f - angle >= 0.05f) {
            const float theta = std::acos(angle);
            const float inverse = 1.f / std::sin(theta);
            firstWeight = inverse * std::sin(theta * (1.f - amount));
            secondWeight = inverse * std::sin(theta * amount);
        } else {
            firstWeight = 1.f - amount;
            secondWeight = amount;
            normalize = true;
        }
    } else {
        // Literal original opposite branch, reachable for unordered intermediate
        // dot products as well. Do not manufacture an identity quaternion.
        second = {-first[1], first[0], -first[3], first[2]};
        firstWeight = std::sin((0.5f - amount) * 3.1415927410125732421875f);
        secondWeight = std::sin(amount * 3.1415927410125732421875f);
    }
    RetailAnimationQuaternion result;
    for (size_t i = 0; i < result.size(); ++i)
        result[i] = firstWeight * first[i] + secondWeight * second[i];
    return normalize ? retailAnimationNormalizeQuaternion(result) : result;
}

std::array<float, 4> sampleRetailAnimationChannel(const CityAnimationChannel& channel,
    int32_t relativeMs, RetailAnimationInterpolation interpolation)
{
    return sampleRetailAnimationChannelAt(channel, channelTime(channel, relativeMs), interpolation);
}

std::array<float, 4> sampleRetailAnimationChannelAt(const CityAnimationChannel& channel,
    int32_t absoluteMs, RetailAnimationInterpolation interpolation)
{
    // OG-538: a material colour channel's keys carry only the times (readCityAnimationLibrary); the values
    // are the library track's byte keys, which sampleRetailColorTrack reads.
    if (channel.transform == CityAnimationTransform::materialColor)
        throw std::logic_error("A material colour channel carries no key values (CityAnimationLibraryTrack::color).");
    if (channel.transform == CityAnimationTransform::visibility) {
        // OG-538: CVisibility::applyKeyBasedValue 0x296129 / 0x296141: key k alone, never a blend.
        validateChannel(channel, interpolation);
        return channel.keys[retailAnimationKeyIndex(channel.keys, absoluteMs)].value;
    }
    return sampleBracket(bracketAt(channel, absoluteMs, interpolation), channel.transform);
}

int32_t selectRetailAnimationLibraryKey(const CityAnimationLibraryTrack& track, int32_t time)
{
    validateLibraryTrack(track);
    return static_cast<int32_t>(retailAnimationKeyIndex(track.keys, time));
}

std::array<float, 4> sampleRetailAnimationLibraryTrack(const CityAnimationLibraryTrack& track,
    int32_t time, RetailAnimationInterpolation interpolation, int32_t* selectedIndex)
{
    validateLibraryTrack(track);
    if (interpolation != RetailAnimationInterpolation::step && interpolation != RetailAnimationInterpolation::linear)
        throw std::runtime_error("Unsupported original interpolation selector.");
    if (selectedIndex) *selectedIndex = static_cast<int32_t>(retailAnimationKeyIndex(track.keys, time));
    return sampleBracket(retailAnimationBracket(track.keys, time, interpolation == RetailAnimationInterpolation::linear),
                         track.transform);
}

RetailColorTrackSample sampleRetailColorTrack(const CityColorAnimationTrack& track, int32_t time,
    bool interpolate, uint32_t baseWord)
{
    if (track.keys.empty() || track.keys.size() > size_t(std::numeric_limits<int32_t>::max()))
        throw std::runtime_error("An original color track requires int32-indexable keys.");
    // OG-376: no order check; applyValue 0x28dc6d / 0x28da89 search the raw key array (retailAnimationKeyIndex) and
    // equal adjacent times give the +-inf bracket amount the two clamps turn into 0 or 1.
    if (track.property < 21 || track.property > 25)
        throw std::runtime_error("Unsupported original color track property.");
    // applyValue 0x28dc6d: sampler selector 0 or a false argument applies the key alone.
    const auto selected = retailAnimationBracket(track.keys, time, interpolate && track.interpolationSelector != 0);
    RetailColorTrackSample result;
    result.key = static_cast<int32_t>(&selected.first - track.keys.data());
    result.interpolated = selected.second != nullptr;
    result.amount = selected.amount;
    std::array<uint8_t, 4> bytes;
    std::memcpy(bytes.data(), &baseWord, 4);
    const auto& first = selected.first.value;
    if (track.property == 21) {
        bytes = first;
        if (selected.second) {
            // SColor::getInterpolated 0x228a19, byte order 3, 0, 1, 2 (each independent).
            const auto& second = selected.second->value;
            for (size_t c = 0; c < 4; ++c) {
                const float a = float(first[c]);
                const float v = a + selected.amount * (float(second[c]) - a);
                bytes[c] = static_cast<uint8_t>(v < 0.f ? 0.f : v < 255.f ? v : 255.f);
            }
        }
    } else {
        // CColor{Red,Green,Blue,Alpha}SetComponent write SColor bytes 0, 1, 2, 3 (byte0 is
        // the red byte the GL color array reads).
        auto value = first[0];
        if (selected.second) {
            const int difference = int(selected.second->value[0]) - int(first[0]);
            value = static_cast<uint8_t>(static_cast<uint32_t>(float(first[0]) + selected.amount * float(difference)));
        }
        bytes[track.property - 22] = value;
    }
    std::memcpy(&result.color, bytes.data(), 4);
    return result;
}

uint32_t retailColorTrackBaseWord(const CityColorAnimationTrack& track, uint32_t loadAddress)
{
    return track.baseRelocated ? track.baseWord + loadAddress : track.baseWord;
}

RetailColorTrackSample applyRetailColorTrack(RetailMaterialState& material, const CityColorAnimationTrack& track,
    int32_t time, bool interpolate, uint32_t baseWord)
{
    const auto sample = sampleRetailColorTrack(track, time, interpolate, baseWord);
    material.setColor(sample.color, 0);
    return sample;
}

void applyRetailAnimationChannel(RetailAnimationPoseTransform& pose, const CityAnimationChannel& channel,
    int32_t relativeMs, RetailAnimationInterpolation interpolation)
{
    const auto value = sampleRetailAnimationChannel(channel, relativeMs, interpolation);
    switch (channel.transform) {
    case CityAnimationTransform::translation: pose.translation = {value[0], value[1], value[2]}; break;
    case CityAnimationTransform::translationZ: pose.translation[2] = value[0]; break;
    case CityAnimationTransform::rotation: pose.rotation = value; break;
    case CityAnimationTransform::scale: pose.scale = {value[0], value[1], value[2]}; break;
    // OG-538: CPositionX / CPositionY write lane +0 / +4 (getKeyBasedValue 0x2922d5 / 0x292319).
    case CityAnimationTransform::translationX: pose.translation[0] = value[0]; break;
    case CityAnimationTransform::translationY: pose.translation[1] = value[0]; break;
    // OG-538: CVisibility: the node is visible while key k's value is >= 1 (RetailColladaAnimator::applyAt).
    case CityAnimationTransform::visibility: pose.visible = value[0] >= 1.0f; break;
    case CityAnimationTransform::emitterParameter:
        throw std::logic_error("A CFloat channel writes its IParticleContext parameter (forceBind 0x2b3614), not a "
                               "node pose.");
    case CityAnimationTransform::materialColor:
        throw std::logic_error("A material colour channel writes its material, not a node pose.");
    }
}

bool retailAnimationClipKeeps(CityAnimationTransform transform)
{
    switch (transform) {
    case CityAnimationTransform::translation:
    case CityAnimationTransform::translationX:
    case CityAnimationTransform::translationY:
    case CityAnimationTransform::translationZ:
    case CityAnimationTransform::rotation:
    case CityAnimationTransform::scale:
    case CityAnimationTransform::visibility:
    case CityAnimationTransform::emitterParameter: return true;
    // The colour keys are bytes plus a base word in CityAnimationLibraryTrack::color; a clip channel holds
    // float keys only, so the library track stays the colour track's one carrier.
    case CityAnimationTransform::materialColor: return false;
    }
    throw std::logic_error("Unsupported original animation track class.");
}

std::optional<size_t> retailAnimationTargetNode(const CityScene& model, CityAnimationTransform transform,
    const std::string& target)
{
    const auto& nodes = model.nodes;
    const auto node = std::find_if(nodes.begin(), nodes.end(), [&](const CityNode& entry) {
        if (transform != CityAnimationTransform::emitterParameter) return entry.name == target;
        const auto& emitters = entry.particleEmitters;
        return std::find(emitters.begin(), emitters.end(), target) != emitters.end();
    });
    if (node == nodes.end()) return std::nullopt;
    return static_cast<size_t>(node - nodes.begin());
}

// OG-386: a clip is cut from the decoded library (readCityAnimationLibrary), never decoded again. Each
// channel is the library track's own key array (CityAnimationLibraryTrack::keys, shared) plus the clip
// start, so the library and every clip cut from it hold one decoded copy, owned by the arrays' shared
// pointers; nothing is keyed by the identity of a byte buffer.
CityAnimationClip cutRetailAnimationClip(const CityAnimationLibrary& library, const CityScene* model, uint32_t index,
    const std::string& name, bool allowEmpty)
{
    if (index >= library.clips.size() || !library.clips[index].source)
        throw std::runtime_error("Missing retail animation clip " + name + " in " + library.path);
    const auto source = *library.clips[index].source;
    if (source.endMs <= source.startMs) throw std::runtime_error("Missing or empty retail animation clip " + name);
    CityAnimationClip result{name, static_cast<uint32_t>(int64_t(source.endMs) - source.startMs), {}, source};
    for (const auto& track : library.tracks) {
        if (!retailAnimationClipKeeps(track.transform)) continue;
        std::optional<size_t> nodeIndex;
        if (model) {
            nodeIndex = retailAnimationTargetNode(*model, track.transform, track.target);
            if (!nodeIndex) continue;
        }
        // OG-379: the channel is the whole library track plus the clip start, not a trimmed, rebased copy
        // of the keys inside [begin, end]. CSceneNodeAnimator::applyAnimationValues 0x2af335 applies every
        // bound track at the absolute time the timeline holds (CTimelineController+4, read at 0x2af364;
        // without a timeline the time modulo the library period, 0x2af422, RetailColladaAnimator::
        // detachedTime), and each CAnimationTrack::applyValue searches the whole raw key array
        // (retailAnimationKeyIndex). So:
        // - no key order is validated (OG-376), decreasing times included;
        // - a channel with no key inside the clip still applies (its held or interpolated value);
        // - a clip edge between two keys interpolates across the boundary, as the original does, rather
        //   than holding the nearest in-range key (sparse retail channels).
        // An empty track never reaches here: readCityAnimationLibrary stops on it (the original's key[-1]).
        result.channels.push_back(CityAnimationChannel{nodeIndex, track.transform, track.keys, track.target,
                                                       source.startMs, track.interpolationSelector});
    }
    if (result.channels.empty() && !allowEmpty)
        throw std::runtime_error("No matching animation tracks for " + name);
    return result;
}

bool retailAnimationCanBeInterrupted(int32_t animation)
{
    return !(animation >= 1 && animation <= 23) && animation != 86 && animation != 164 && animation != 175;
}

RetailAnimationSelection guardRetailAnimationSelection(RetailAnimationClock& clock,
    const RetailAnimationRequest& request, uint32_t& movementFlags, bool inCinematic)
{
    using Selection = RetailAnimationSelection;
    if (movementFlags & 0x800u) return Selection::rejected;
    if (request.animation == -1) {
        clock.animation = -1;
        clock.startMs = clock.endMs = 0;
        clock.cursor = clock.rate = 0;
        clock.loop = clock.rootMotion = clock.directionalMotion = false;
        return Selection::cleared;
    }
    if (request.animation == clock.animation) return Selection::repeated;
    // Character::setAnimation compares the STORED frame count (+0x88, getClipLength at the
    // accept): end - start, 0 for a clock no accept wrote (PlayerTest's ctor stores animation
    // 999999 over the cleared interval; OG-158), never an interval error.
    if (!clock.loop && clock.animation != -1 && clock.cursor < float(int64_t(clock.endMs) - clock.startMs) &&
        !retailAnimationCanBeInterrupted(clock.animation) && !inCinematic) {
        if (retailAnimationCanBeInterrupted(request.animation)) return Selection::rejected;
        // The original base setNextAnimation ignores the other request fields.
        clock.nextAnimation = request.animation;
        return Selection::deferred;
    }
    return Selection::accepted;
}

RetailAnimationSelectionResult selectRetailAnimation(RetailAnimationClock& clock,
    const RetailAnimationRequest& request, int32_t startMs, int32_t endMs,
    uint32_t& movementFlags, bool inCinematic, int32_t weaponType)
{
    const auto selection = guardRetailAnimationSelection(clock, request, movementFlags, inCinematic);
    if (selection != RetailAnimationSelection::accepted) return {selection};
    const bool reload = clock.animation == 67 && weaponType == 7;
    commitAcceptedRetailAnimation(clock, request, startMs, endMs, movementFlags);
    return {RetailAnimationSelection::accepted, reload};
}

void commitAcceptedRetailAnimation(RetailAnimationClock& clock,
    const RetailAnimationRequest& request, int32_t startMs, int32_t endMs,
    uint32_t& movementFlags)
{
    if (request.animation < 0 || !std::isfinite(request.speed) || request.speed < 0 || clock.speedMultiplier < 0)
        throw std::runtime_error("Unsupported negative or nonfinite animation request.");
    RetailAnimationClock accepted = clock;
    accepted.startMs = startMs;
    accepted.endMs = endMs;
    clipLength(accepted);
    accepted.rate = float(clock.speedMultiplier) * request.speed;
    if (!std::isfinite(accepted.rate)) throw std::runtime_error("Animation rate overflow.");
    accepted.animation = request.animation;
    accepted.nextAnimation = -1;
    accepted.cursor = 0;
    accepted.loop = request.loop;
    accepted.rootMotion = request.rootMotion;
    accepted.directionalMotion = request.directionalMotion;
    clock = accepted; // Root cache and retained height are intentionally unchanged.
    if (request.animation == 164) movementFlags |= 0x80000000u;
}

bool retailAnimationLastFrame(const RetailAnimationClock& clock, float advance)
{
    const auto next = integerCursor(clock.cursor + advance);
    if (!clock.loop && int64_t(next) >= int64_t(clock.endMs) - clock.startMs) return true;
    if (clock.animation == -1) return false;
    const auto length = clipLength(clock);
    return integerCursor(clock.cursor) % length > next % length;
}

std::array<float, 3> sampleRetailAnimationRoot(const CityAnimationChannel& channel,
    int32_t relativeMs, RetailAnimationInterpolation interpolation)
{
    return sampleRetailAnimationRootAt(channel, channelTime(channel, relativeMs), interpolation);
}

std::array<float, 3> sampleRetailAnimationRootAt(const CityAnimationChannel& channel,
    int32_t absoluteMs, RetailAnimationInterpolation interpolation)
{
    if (channel.transform != CityAnimationTransform::translation)
        throw std::runtime_error("An original local-translation root channel is required.");
    const auto value = sampleRetailAnimationChannelAt(channel, absoluteMs, interpolation);
    return {value[0], value[1], value[2]};
}

RetailAnimationStep advanceRetailAnimation(RetailAnimationClock& clock, float elapsedMs,
    const CityAnimationChannel* root, const std::array<float, 16>& absoluteMatrix,
    bool bodyPresent, std::optional<std::array<float, 2>> direction,
    RetailAnimationInterpolation interpolation, RetailAnimationPoseEvaluator* pose)
{
    RetailAnimationStep result;
    if (!root || clock.animation == -1) return result;
    if (!std::isfinite(elapsedMs) || elapsedMs < 0 || !std::isfinite(clock.rate) || clock.rate < 0 || clock.cursor < 0)
        throw std::runtime_error("Unsupported negative or nonfinite animation clock.");
    const auto length = clipLength(clock);
    // OG-379: no clip-coverage check: the root channel is the whole library track (readClipIndexed), which
    // the original samples at any time; validateChannel below still requires keys.
    // OG-386: the clip start has one source here, the clock (Character +0x80, written by the accepted
    // setAnimation from the timeline's getClipStart). Every sample is at the clock's absolute time
    // start + (cursor % length) (0x2f34e8..0x2f34fe); the channel's own clipStartMs is not read, so a clock
    // and a channel cannot disagree on where the clip starts.
    const float advance = elapsedMs * clock.rate;
    const bool writeVelocity = advance > 0 && clock.rootMotion && bodyPresent;
    const float denominator = writeVelocity ? elapsedMs * 0.0001f : 0;
    if (writeVelocity && (denominator == 0 || !std::isfinite(denominator)))
        throw std::runtime_error("Unsupported animation velocity denominator.");
    if (advance > 0 && clock.rootMotion && bodyPresent && clock.directionalMotion && !direction)
        throw std::runtime_error("Directional root motion requires the original stored direction.");
    result.lastFrame = retailAnimationLastFrame(clock, advance);
    const float cursor = clock.cursor + advance;
    const auto integer = integerCursor(cursor);
    if (root->transform != CityAnimationTransform::translation)
        throw std::runtime_error("An original local-translation root channel is required.");
    validateChannel(*root, interpolation);
    // Original0x2f34ce advances the live clock before animator callbacks.
    if (pose) clock.cursor = cursor;
    const auto evaluate = [&](int32_t relative) {
        const int64_t absolute = int64_t(clock.startMs) + relative;
        if (absolute < std::numeric_limits<int32_t>::min() || absolute > std::numeric_limits<int32_t>::max())
            throw std::runtime_error("Animation sample exceeds the original timeline.");
        result.relativeMs = relative;
        result.absoluteMs = static_cast<int32_t>(absolute);
        // With the bound animator (pose: RetailActorPose, Character's detached CSceneNodeAnimator) the time
        // goes through RetailColladaAnimator::detachedTime (time % period, 0x2af422) and applyAt; every
        // production caller passes it (retailCharacterUpdateAnimation). Without one there is no animator,
        // hence no period: the root track is sampled at the absolute time as handed.
        result.sampledRoot = pose ? pose->evaluate(relative, result.absoluteMs) :
                                   sampleRetailAnimationRootAt(*root, result.absoluteMs, interpolation);
        result.evaluated = true;
    };
    const auto scaledDifference = [&] {
        std::array<float, 3> difference;
        for (size_t axis = 0; axis < clock.cachedRoot.size(); ++axis)
            difference[axis] = (result.sampledRoot[axis] - clock.cachedRoot[axis]) * 0.001f;
        return difference;
    };
    const auto accumulate = [&] {
        const auto difference = scaledDifference();
        for (size_t axis = 0; axis < difference.size(); ++axis)
            result.scaledDisplacement[axis] += difference[axis];
    };
    if (result.lastFrame) {
        evaluate(length - 1);
        // Original tail stores its first scaled difference directly. Adding it
        // to the ordinary path's initial +0 would discard a negative zero.
        result.scaledDisplacement = scaledDifference();
        if (clock.loop) {
            evaluate(0);
            clock.cachedRoot = result.sampledRoot;
            evaluate(integer % length);
            accumulate();
        }
    } else {
        evaluate(integer % length);
        accumulate();
    }
    if (writeVelocity) {
        std::array<float, 2> velocity{};
        if (clock.directionalMotion) {
            const auto& d = result.scaledDisplacement;
            const float magnitude = static_cast<float>(std::sqrt(double(d[0]*d[0] + d[1]*d[1] + d[2]*d[2])));
            const float inverse = 1.f / denominator;
            for (size_t axis = 0; axis < velocity.size(); ++axis)
                velocity[axis] = magnitude * direction->at(axis) * inverse;
        } else {
            const auto& d = result.scaledDisplacement;
            const float inverse = 1.f / denominator;
            result.wakeBody = d[0] * inverse != 0 || d[1] * inverse != 0;
            for (size_t axis = 0; axis < velocity.size(); ++axis)
                velocity[axis] = (d[0]*absoluteMatrix[axis] + d[1]*absoluteMatrix[4 + axis] +
                                  d[2]*absoluteMatrix[8 + axis]) / denominator;
        }
        result.bodyVelocity = velocity;
        if (clock.directionalMotion) result.wakeBody = velocity[0] != 0 || velocity[1] != 0;
    }
    clock.cursor = cursor;
    clock.cachedRoot = result.sampledRoot;
    clock.rootHeight = result.sampledRoot[2];
    // Original updateAnimation sets the animated root's local XYZ to zero even
    // when root-motion velocity is disabled. The caller must apply this result.
    return result;
}
