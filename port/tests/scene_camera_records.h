#pragma once

#include "game_assets.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>

// SceneCamera records (type 7) of the retail level data, read without the readers of the game: name ->
// position and look-at words.
struct SceneCameraWords {
    std::array<int32_t, 3> eye{}, target{};
};
inline std::map<std::string, SceneCameraWords> sceneCameraRecords(const CityAssets& city)
{
    std::map<std::string, SceneCameraWords> out;
    for (const auto& district : city.districts) {
        const auto& bytes = district.objects;
        size_t at = 0;
        const auto word = [&](size_t offset) {
            if (offset + 4 > bytes.size()) throw std::runtime_error("SceneCamera record past the level data's end");
            uint32_t bits = 0; // big-endian words
            for (size_t i = 0; i < 4; ++i) bits = bits << 8 | uint8_t(bytes[offset + i]);
            int32_t value = 0;
            std::memcpy(&value, &bits, 4);
            return value;
        };
        const auto count = word(at);
        at += 4;
        for (int32_t i = 0; i < count; ++i) {
            const auto size = size_t(word(at));
            size_t p = at + 4;
            at = p + size;
            if (word(p) != 7) continue;
            p += 4;
            const auto text = [&] {
                const auto length = size_t(word(p));
                if (p + 4 + length > bytes.size()) throw std::runtime_error("SceneCamera string past the level data's end");
                std::string value(reinterpret_cast<const char*>(bytes.data()) + p + 4, length);
                while (!value.empty() && value.back() == '\0') value.pop_back();
                p += 4 + length;
                return value;
            };
            const auto name = text();
            p += 16;
            text();
            text();
            p += 4;
            SceneCameraWords camera;
            for (auto& v : camera.eye) v = word(p), p += 4;
            p += 25 + 12; // rotation, scale, boolean; far, FOV and near, which SceneCamera::Load does not use
            for (auto& v : camera.target) v = word(p), p += 4;
            out.emplace(name, camera);
        }
    }
    return out;
}
