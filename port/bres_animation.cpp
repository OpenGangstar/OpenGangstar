#include "bres_animation.h"
#include "bres_reader.h"
#include "retail_animation.h"

#include "FileSystemBase.h"
#include "IFileStream.h"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace {
// Shared record decoder for both the existing clipped consumers and the
// original plain animator's complete library. Unknown properties remain explicit
// so legacy consumers can retain their original skip behavior.
struct AnimationChannelView {
    std::string target;
    std::optional<CityAnimationTransform> transform;
    uint32_t components = 0;
};

AnimationChannelView readAnimationChannel(const BresReader& bres, uint32_t animation)
{
    if (bres.word(animation + 12) != 1 || bres.word(animation + 20) != 1 ||
        bres.word(animation + 28) != 0) bres.fail();
    const auto channel = bres.word(animation + 24);
    bres.checkSpan(channel, 1, 16);
    AnimationChannelView result{bres.string(bres.word(channel + 4)), {}, 0};
    switch (bres.word(channel + 8)) {
    case 1: result.transform = CityAnimationTransform::translation; result.components = 3; break;
    case 4: result.transform = CityAnimationTransform::translationZ; result.components = 1; break;
    case 5: result.transform = CityAnimationTransform::rotation; result.components = 4; break;
    case 10: result.transform = CityAnimationTransform::scale; result.components = 3; break;
    }
    return result;
}

struct AnimationSampleView {
    uint32_t selector, input, output, count, times, values;
};

// Value sources are float32 (type 6) for transforms and bytes (type 1) for color tracks.
AnimationSampleView readAnimationSamples(const BresReader& bres, uint32_t animation, uint32_t components,
                                         uint32_t valueType = 6, uint32_t valueSize = 4)
{
    const auto sampler = bres.word(animation + 16);
    bres.checkSpan(sampler, 1, 20);
    const auto sourceCount = bres.word(animation + 4), sources = bres.word(animation + 8);
    bres.checkSpan(sources, sourceCount, 12);
    const auto input = bres.word(sampler + 4), output = bres.word(sampler + 8);
    if (input >= sourceCount || output >= sourceCount) bres.fail();
    const auto time = sources + input * 12, value = sources + output * 12;
    if (bres.word(time) != 4 || bres.word(value) != valueType) bres.fail();
    const auto count = bres.word(time + 4), times = bres.word(time + 8), values = bres.word(value + 8);
    bres.checkSpan(times, count, 4);
    bres.checkSpan(values, count, components * valueSize);
    if (bres.word(value + 4) != uint64_t(count) * components) bres.fail();
    return {bres.word(sampler), input, output, count, times, values};
}
} // namespace

// OG-589: the clip cut is cutRetailAnimationClip (retail_animation.cpp, OG-379 / OG-386 / OG-538).
CityAnimationClip readClipIndexed(const CityAnimationLibrary& library, const CityScene* model, uint32_t index,
                                  const std::string& name, bool allowEmpty)
{
    return cutRetailAnimationClip(library, model, index, name, allowEmpty);
}

CityAnimationClip readClip(const CityAnimationLibrary& library, const CityScene* model, const std::string& name,
                           bool allowEmpty)
{
    for (uint32_t i = 0; i < library.clips.size(); ++i) {
        // Preserve the existing script crackingHands case-insensitive lookup and requested name.
        if (_stricmp(library.clips[i].name.c_str(), name.c_str()) == 0)
            return readClipIndexed(library, model, i, name, allowEmpty);
    }
    throw std::runtime_error("Missing or empty retail animation clip " + name);
}

// OG-393: the effect scene's library is the load's one decode of its resource name (constructScene's
// CResFileManager::load 0x2aec78); readParticleEmitters' post-processing touches only the scene's own
// emitter / material records, never the BRES bytes the library is decoded from. The caller's scene
// supplies the node binding.
CityAnimationClip readCityParticleClip(CityAnimationLibraries& libraries, const CityScene& scene)
{
    return cityParticleClip(*libraries.require(scene.path), scene);
}

CityAnimationClip cityParticleClip(const CityAnimationLibrary& library, const CityScene& scene)
{
    auto clip = readClip(library, &scene, "AUTO_SceneAnims_Range", true);
    // OG-589: the CVisibility tracks are left out here. cop_lights.bdae is the only effect scene that has some (the OG-538
    // census); the former city game added them itself. The program does not call this function: the session plays every scene
    // through RetailColladaAnimator, which binds those tracks too.
    clip.channels.erase(std::remove_if(clip.channels.begin(), clip.channels.end(),
                                       [](const CityAnimationChannel& channel) {
                                           return channel.transform == CityAnimationTransform::visibility;
                                       }),
                        clip.channels.end());
    return clip;
}

namespace {
CityColorAnimationTrack readColorAnimationTrack(const BresReader& bres, uint32_t index, uint32_t animation);
} // namespace

CityAnimationLibrary readCityAnimationLibrary(const CityScene& scene)
{
    const BresReader bres(scene);
    const auto root = scene.rootOffset;
    bres.checkSpan(root, 1, 60);
    CityAnimationLibrary library{scene.path, bres.word(root + 12), {}};
    // constructAnimator() const 0x297c51: SImage records with +12 == 1 become
    // CImageFileList tracks; the events track (+24) goes to setEventsTrack 0x294049.
    const auto imageCount = bres.word(root + 52), images = bres.word(root + 56);
    bres.checkSpan(images, imageCount, 20);
    for (uint32_t i = 0; i < imageCount; ++i)
        if (bres.word(images + i * 20 + 12) == 1)
            throw std::runtime_error("Unsupported animated CImageFileList track (SImage " + std::to_string(i) +
                                     ") in " + scene.path);
    if (bres.word(root + 24))
        throw std::runtime_error("Unsupported non-NULL SEventsTrack (setEventsTrack 0x294049) in " + scene.path);
    const auto count = bres.word(root + 16), animations = bres.word(root + 20);
    library.animationCount = count;
    bres.checkSpan(animations, count, 36);
    library.tracks.reserve(count);
    // constructAnimation 0x297495 cases returning NULL (0x2974a8).
    const auto nullClass = [](uint32_t property) {
        if (property > 261) return true;
        switch (property) {
        case 0: case 6: case 7: case 8: case 17: case 18: case 19: case 27: return true;
        default: return property >= 62 && property <= 256;
        }
    };
    for (uint32_t i = 0; i < count; ++i) {
        const auto animation = animations + i * 36;
        // The class is chosen from SAnimation+0x18 -> SChannel+8 before anything else.
        const auto channelRecord = bres.word(animation + 24);
        bres.checkSpan(channelRecord, 1, 16);
        const auto property = bres.word(channelRecord + 8);
        if (nullClass(property)) continue;
        // OG-246: constructAnimation cases 21..25 (0x2975b8 / 0x297a66 / 0x297a38 / 0x297b7a / 0x297b4c): the
        // CColorCommonVirtual material-diffuse classes (whole SColor 21, red / green / blue / alpha components).
        if (property >= 21 && property <= 25) {
            auto color = readColorAnimationTrack(bres, i, animation);
            CityAnimationLibraryTrack track{i, color.sourceUid, color.target, CityAnimationTransform::materialColor,
                color.interpolationSelector, bres.word(bres.word(animation + 16) + 4),
                bres.word(bres.word(animation + 16) + 8), {}, property, {}};
            std::vector<CityAnimationKey> times;
            times.reserve(color.keys.size());
            for (const auto& key : color.keys) times.push_back({key.timeMs, {}});
            track.keys = CityAnimationKeys(std::move(times));
            if (color.baseRelocated && !library.image)
                library.image = std::make_shared<const std::vector<unsigned char>>(scene.bytes);
            track.color = std::move(color);
            library.tracks.push_back(std::move(track));
            continue;
        }
        auto channel = readAnimationChannel(bres, animation);
        // OG-246: constructAnimation 0x2978e2, the CFloat class (vtable 0x4996b8) of the IParticleContext
        // parameters 28..32, 34..38 and 40..46 (33 / 39 take the 0x2978b4 class). One float lane.
        if ((property >= 28 && property <= 46) && property != 33 && property != 39) {
            channel.transform = CityAnimationTransform::emitterParameter;
            channel.components = 1;
        }
        if (property == 20) {
            channel.transform = CityAnimationTransform::visibility; // CVisibility, one float lane
            channel.components = 1;
        }
        // OG-191: constructAnimation cases 2 / 3 (0x297540 / 0x2974b8): CPositionX / CPositionY, one
        // float lane. Their getKeyBasedValue (0x2922d5 / 0x292319) and CPositionXEx / CPositionYEx
        // interpolation (0x28f54d / 0x28f5b9: v0 + t * (v1 - v0)) differ from CPositionZ only in the
        // vector3d lane they write (+0 / +4 instead of +8); every other vtable slot is shared.
        if (property == 2 || property == 3) {
            channel.transform = property == 2 ? CityAnimationTransform::translationX : CityAnimationTransform::translationY;
            channel.components = 1;
        }
        if (!channel.transform)
            throw std::runtime_error("Unported constructAnimation 0x297495 track class for SChannel property " +
                                     std::to_string(property) + " (SAnimation " + std::to_string(i) + ") in " +
                                     scene.path);
        const auto samples = readAnimationSamples(bres, animation, channel.components);
        // OG-379 / OG-386: the original binds the whole track (addAnimationTrack 0x2af67d reads key[0] and
        // key[count - 1]; an empty array would read key[-1]), so an empty one is an explicit stop. Clips
        // cut from this library (readClipIndexed) inherit it.
        if (!samples.count)
            throw std::runtime_error("Empty animation track (SAnimation " + std::to_string(i) + ") in " + scene.path +
                                     ": the original binds it whole and reads key[-1] (addAnimationTrack "
                                     "0x2af67d, applyValue 0x28da89), which is not reproduced.");
        CityAnimationLibraryTrack track{i, bres.string(bres.word(animation)), channel.target,
            *channel.transform, samples.selector, samples.input, samples.output, {}, property, {}};
        // OG-386: decoded once here; every clip channel cut from this library shares this array.
        std::vector<CityAnimationKey> keys;
        keys.reserve(samples.count);
        for (uint32_t keyIndex = 0; keyIndex < samples.count; ++keyIndex) {
            CityAnimationLibraryKey key{signedBresWord(bres, samples.times + keyIndex * 4), {}};
            // Preserve all keys and their order. OG-376: the original never validates the order:
            // CAnimationTrack::applyValue 0x28da89 / 0x28d89d run their own search over the raw array
            // (keyIndex in retail_animation.cpp) and addAnimationTrack 0x2af67d reads key[0] and
            // key[count - 1], so equal and decreasing times load and evaluate as they do there.
            for (uint32_t c = 0; c < channel.components; ++c)
                key.value[c] = bres.scalar(samples.values + (keyIndex * channel.components + c) * 4);
            keys.push_back(key);
        }
        track.keys = CityAnimationKeys(std::move(keys));
        library.tracks.push_back(std::move(track));
    }
    // SLibraryAnimationClips: 12-byte records {name, start, end}.
    const auto clipCount = bres.word(root + 28), clipTable = bres.word(root + 32);
    bres.checkSpan(clipTable, clipCount, 12);
    library.clips.reserve(clipCount);
    for (uint32_t i = 0; i < clipCount; ++i) {
        const auto record = clipTable + i * 12;
        const auto start = signedBresWord(bres, record + 4), end = signedBresWord(bres, record + 8);
        library.clips.push_back(CityAnimationClip{bres.string(bres.word(record)),
            static_cast<uint32_t>(int64_t(end) - start), {}, CityAnimationSource{i, start, end}});
    }
    return library;
}

CityAnimationLibrary loadCityAnimationLibrary(FileSystemBase& assets, const std::string& path)
{
    return readCityAnimationLibrary(loadBres(assets, path));
}

std::shared_ptr<const CityAnimationLibrary> CityAnimationLibraries::library(const std::string& name)
{
    if (name.find('\0') != std::string::npos)
        throw std::invalid_argument("Embedded NUL in a Collada animator resource name.");
    auto found = loaded.find(name);
    if (found == loaded.end()) {
        // CResFileManager::load 0x2aec78 returns NULL for a resource it cannot open.
        if (!std::unique_ptr<IFileStream>(files.openResource(name.c_str())))
            return nullptr;
        found = loaded.emplace(name, std::make_shared<const CityAnimationLibrary>(loadCityAnimationLibrary(files, name)))
                    .first;
    }
    return found->second;
}

const std::shared_ptr<const CityAnimationLibrary>& CityAnimationLibraries::require(const std::string& name)
{
    if (!library(name)) throw std::runtime_error("Missing city asset " + name); // readAsset's missing-file stop
    return loaded.find(name)->second;
}

namespace {
// One material color SAnimation (properties 21..25) at source index `index`.
CityColorAnimationTrack readColorAnimationTrack(const BresReader& bres, uint32_t index, uint32_t animation)
{
    const auto channel = bres.word(animation + 24);
    bres.checkSpan(channel, 1, 16);
    const auto property = bres.word(channel + 8);
    if (property < 21 || property > 25) bres.fail();
    // One sampler/channel and no nested records, as for the transform tracks.
    if (bres.word(animation + 12) != 1 || bres.word(animation + 20) != 1 || bres.word(animation + 28) != 0)
        bres.fail();
    const uint32_t bytesPerKey = property == 21 ? 4 : 1;
    const auto samples = readAnimationSamples(bres, animation, bytesPerKey, 1, 1);
    if (!samples.count) bres.fail();
    // constructAnimation keeps the SAnimation; the color key code dereferences +0x20.
    const auto base = bres.word(animation + 32);
    if (!base) bres.fail();
    const auto relocations = bres.word(16);
    bool relocated = false;
    for (uint32_t i = 0; i < relocations && !relocated; ++i)
        relocated = bres.word(32 + i * 4) == base;
    CityColorAnimationTrack track{index, bres.string(bres.word(animation)), bres.string(bres.word(channel + 4)), property,
                                  samples.selector, bres.word(base), relocated, {}};
    for (uint32_t k = 0; k < samples.count; ++k) {
        // OG-376: no order validation, as in the original: CAnimationTrack::applyValue 0x28dc6d / 0x28da89
        // search the raw int32 key array (sampleRetailColorTrack runs the same loop and clamps).
        CityColorAnimationKey key{signedBresWord(bres, samples.times + k * 4), {}};
        for (uint32_t c = 0; c < bytesPerKey; ++c) key.value[c] = bres.byte(samples.values + k * bytesPerKey + c);
        track.keys.push_back(key);
    }
    return track;
}
} // namespace

std::vector<CityColorAnimationTrack> readCityColorAnimationTracks(const CityScene& scene)
{
    const BresReader bres(scene);
    const auto root = scene.rootOffset;
    bres.checkSpan(root, 1, 36);
    const auto count = bres.word(root + 16), animations = bres.word(root + 20);
    bres.checkSpan(animations, count, 36);
    std::vector<CityColorAnimationTrack> tracks;
    for (uint32_t i = 0; i < count; ++i) {
        const auto animation = animations + i * 36;
        const auto channel = bres.word(animation + 24);
        bres.checkSpan(channel, 1, 16);
        const auto property = bres.word(channel + 8);
        if (property < 21 || property > 25) continue;
        tracks.push_back(readColorAnimationTrack(bres, i, animation));
    }
    return tracks;
}

std::vector<CityAnimationClip> cityAnimationCatalog(const CityAnimationLibrary& library)
{
    std::vector<CityAnimationClip> clips;
    clips.reserve(library.clips.size());
    for (uint32_t i = 0; i < library.clips.size(); ++i)
        clips.push_back(readClipIndexed(library, nullptr, i, library.clips[i].name, true));
    return clips;
}

std::vector<CityAnimationClip> loadCityAnimationCatalog(FileSystemBase& assets, const std::string& path)
{
    return cityAnimationCatalog(loadCityAnimationLibrary(assets, path));
}

std::vector<CityAnimationClip> loadCityDoorClips(CityAnimationLibraries& libraries, const std::string& path)
{
    // OG-393: Vehicle::Load's constructAnimator(name) 0x298068 reaches the one resource of that name.
    const auto& library = *libraries.require(path);
    if (library.clips.empty()) throw std::runtime_error("Retail door clip library without clips: " + path);
    std::vector<CityAnimationClip> result;
    result.reserve(library.clips.size());
    std::set<std::string> names;
    for (uint32_t i = 0; i < library.clips.size(); ++i) {
        const auto& name = library.clips[i].name;
        if (!names.insert(name).second)
            throw std::runtime_error("Duplicate retail door clip name " + name + " in " + path);
        result.push_back(readClipIndexed(library, nullptr, i, name, false));
    }
    return result;
}

void bindCityAnimationTracks(std::vector<CityAnimationClip>& clips, const CityScene& model)
{
    for (auto& clip : clips) {
        for (auto& channel : clip.channels) {
            // OG-589: the clip cut's own rule (a CFloat channel binds to the node holding its emitter).
            channel.node = retailAnimationTargetNode(model, channel.transform, channel.target);
        }
    }
}
