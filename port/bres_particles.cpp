#include "bres_particles.h"
#include "bres_reader.h"

#include <algorithm>
#include <utility>

void readParticleEmitters(const BresReader& bres, CityScene& scene, bool standaloneDiffuse)
{
    const auto root = scene.rootOffset;
    bres.checkSpan(root, 1, 100);
    const auto count = bres.word(root + 92);
    if (!count && !standaloneDiffuse) return;
    const auto table = bres.word(root + 96);
    // CColladaDatabase::getEmitter indexes this table in 144-byte records.
    bres.checkSpan(table, count, 144);
    for (uint32_t i = 0; i < count; ++i) {
        const auto row = table + i * 144;
        CityParticleEmitter emitter{
            bres.string(bres.word(row)), bres.word(row + 8), bres.word(row + 24), {},
            bres.scalar(row + 32), bres.scalar(row + 40), bres.scalar(row + 44),
            bres.scalar(row + 48), bres.scalar(row + 52), bres.scalar(row + 56),
            bres.scalar(row + 60), bres.scalar(row + 64), bres.scalar(row + 68), {}
        };
        if (emitter.name.empty()) bres.fail();
        if (emitter.type <= 2) {
            const auto dimensions = bres.word(row + 12);
            if (!dimensions) bres.fail();
            if (emitter.type == 0) {
                bres.checkSpan(dimensions, 1, 12);
                emitter.dimensions = {bres.scalar(dimensions), bres.scalar(dimensions + 4),
                                      bres.scalar(dimensions + 8)};
            } else {
                bres.checkSpan(dimensions, 1, emitter.type == 1 ? 4 : 8);
                emitter.radius = bres.scalar(dimensions);
                if (emitter.type == 2) emitter.height = bres.scalar(dimensions + 4);
            }
        }
        // initParticleSystem assigns Direction and DirectionVariation from the motion block.
        const auto motionType = bres.word(row + 72);
        const auto motion = bres.word(row + 76);
        if (motionType == 1) {
            if (!motion) bres.fail();
            bres.checkSpan(motion, 1, 16);
            emitter.direction = {bres.scalar(motion), bres.scalar(motion + 4), bres.scalar(motion + 8)};
            emitter.directionVariation = bres.scalar(motion + 12);
        } else if (motionType == 2) {
            if (!motion) bres.fail();
            bres.checkSpan(motion, 1, 8);
            emitter.directionVariation = bres.scalar(motion + 4);
        }
        emitter.animationOffset = bres.scalar(row + 92);
        emitter.animationOffsetVariation = bres.scalar(row + 96);
        emitter.animationMapping = bres.word(row + 100);
        emitter.animationLength = bres.scalar(row + 104);
        emitter.animationScale = bres.scalar(row + 112);
        emitter.animationScaleVariation = bres.scalar(row + 116);
        scene.particleEmitters.push_back(std::move(emitter));
    }

    const auto animationCount = bres.word(root + 16);
    const auto animations = bres.word(root + 20);
    bres.checkSpan(animations, animationCount, 36);
    for (uint32_t i = 0; i < animationCount; ++i) {
        const auto row = animations + i * 36;
        const auto channelCount = bres.word(row + 20);
        const auto channels = bres.word(row + 24);
        bres.checkSpan(channels, channelCount, 16);
        for (uint32_t j = 0; j < channelCount; ++j) {
            const auto channel = channels + j * 16;
            const auto target = bres.string(bres.word(channel + 4));
            const auto emitter = std::find_if(scene.particleEmitters.begin(), scene.particleEmitters.end(),
                [&](const CityParticleEmitter& entry) { return entry.name == target; });
            const auto property = bres.word(channel + 8);
            const auto parameter = static_cast<CityParticleParameter>(property);
            const bool diffuse = (property == 21 || property == 25) &&
                bres.string(bres.word(row)) == "__irrlicht_Diffuse_color";
            if (!diffuse && emitter == scene.particleEmitters.end()) continue;
            if (!diffuse) switch (parameter) {
            case CityParticleParameter::birthRate:
            case CityParticleParameter::targetSize:
            case CityParticleParameter::sizeVariation:
            case CityParticleParameter::speedVariation:
            case CityParticleParameter::animationLength:
                break;
            default: continue;
            }
            const auto sampler = bres.word(row + 16);
            const auto sourceCount = bres.word(row + 4);
            const auto sources = bres.word(row + 8);
            if (bres.word(row + 12) != 1) bres.fail();
            bres.checkSpan(sampler, 1, 20);
            bres.checkSpan(sources, sourceCount, 12);
            const auto input = bres.word(sampler + 4);
            const auto output = bres.word(sampler + 8);
            if (input >= sourceCount || output >= sourceCount) bres.fail();
            const auto time = sources + input * 12;
            const auto value = sources + output * 12;
            const auto keyCount = bres.word(time + 4);
            const auto times = bres.word(time + 8);
            const auto values = bres.word(value + 8);
            if (diffuse) {
                const uint32_t bytesPerKey = property == 21 ? 4 : 1;
                if (!keyCount || bres.word(time) != 4 || bres.word(value) != 1 ||
                    bres.word(value + 4) != uint64_t(keyCount) * bytesPerKey ||
                    !scene.diffuseColors.empty()) bres.fail();
                bres.checkSpan(times, keyCount, 4);
                bres.checkSpan(values, keyCount, bytesPerKey);
                for (uint32_t k = 0; k < keyCount; ++k) {
                    // OG-374: these are CAnimationTrack key times too, read as int32 by applyValue 0x28dc6d
                    // (the signed `blt` at 0x28dca6) like CityParticleKey: any word loads, one at or above
                    // 2^31 being a negative time. The original does no order validation, so none is done here.
                    const auto ms = signedBresWord(bres, times + k * 4);
                    const auto at = values + k * bytesPerKey;
                    std::array<float, 4> rgba{1, 1, 1, bres.byte(at + bytesPerKey - 1) / 255.f};
                    if (bytesPerKey == 4)
                        for (uint32_t c = 0; c < 3; ++c) rgba[c] = bres.byte(at + 2 - c) / 255.f;
                    scene.diffuseColors.push_back({ms, rgba});
                }
                continue;
            }
            if (!keyCount || bres.word(time) != 4 || bres.word(value) != 6 ||
                bres.word(value + 4) != keyCount) bres.fail();
            bres.checkSpan(times, keyCount, 4);
            bres.checkSpan(values, keyCount, 4);
            auto [track, inserted] = emitter->tracks.try_emplace(parameter);
            if (!inserted) bres.fail();
            auto& keys = track->second;
            keys.reserve(keyCount);
            for (uint32_t k = 0; k < keyCount; ++k) {
                // OG-371: CAnimationTrack::applyValue 0x28dc6d reads the key time words as int32 (the
                // signed `blt` at 0x28dca6, `__aeabi_i2f` of the differences at 0x28dce8 / 0x28dcf6): a
                // word at or above 2^31 is a negative time, not one past INT32_MAX.
                // OG-374: the original does no validation of the key order (applyValue binary-searches the
                // raw array); cityParticleParameter runs the original's own search, so equal or decreasing
                // times load and sample as they do there.
                const auto ms = signedBresWord(bres, times + k * 4);
                keys.push_back({ms, bres.scalar(values + k * 4)});
            }
        }
    }
}
