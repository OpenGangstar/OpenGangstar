#pragma once

// The checked words of a BRES file (the game's .bdae scenes), and the readers of its parts, each in its own source
// file.

#include "bres_scene.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

class BresReader {
public:
    explicit BresReader(const CityScene& scene) : path(scene.path), bytes(scene.bytes) {}

    void checkSpan(uint32_t offset, uint32_t count, uint32_t stride) const
    {
        if (offset > bytes.size() || count > (bytes.size() - offset) / stride) fail();
    }

    unsigned char byte(uint32_t offset) const
    {
        checkSpan(offset, 1, 1);
        return bytes[offset];
    }

    uint16_t half(uint32_t offset) const
    {
        checkSpan(offset, 1, 2);
        return uint16_t(bytes[offset] | unsigned(bytes[offset + 1]) << 8);
    }

    uint32_t word(uint32_t offset) const
    {
        checkSpan(offset, 1, 4);
        if (offset % 4) fail();
        return uint32_t(bytes[offset]) | uint32_t(bytes[offset + 1]) << 8 |
               uint32_t(bytes[offset + 2]) << 16 | uint32_t(bytes[offset + 3]) << 24;
    }

    float scalar(uint32_t offset) const
    {
        const auto bits = word(offset);
        float value;
        std::memcpy(&value, &bits, sizeof value);
        if (!std::isfinite(value)) fail();
        return value;
    }

    std::string string(uint32_t offset) const
    {
        checkSpan(offset, 1, 1);
        const auto* start = reinterpret_cast<const char*>(bytes.data() + offset);
        const auto* end = static_cast<const char*>(std::memchr(start, 0, bytes.size() - offset));
        if (!end) fail();
        return std::string(start, end);
    }

    [[noreturn]] void fail() const { throw std::runtime_error("Invalid BRES scene " + path); }

private:
    const std::string& path;
    const std::vector<unsigned char>& bytes;
};

int32_t signedBresWord(const BresReader& bres, uint32_t offset);
std::string readFragment(const BresReader& bres, uint32_t offset); // a URL without its '#'

CityMesh readMesh(const BresReader& bres, uint32_t geometry);                                              // bres_mesh.cpp
std::vector<CitySkin> readActorSkins(const CityScene& model);                                              // bres_mesh.cpp
void readMaterials(const BresReader& bres, CityScene& scene);                                              // bres_material.cpp
void readParticleEmitters(const BresReader& bres, CityScene& scene, bool standaloneDiffuse = false);       // bres_particles.cpp
// The file with its meshes, images and materials (bres_scene.cpp); loadScene adds the nodes, the skins and the emitters.
CityScene loadBres(FileSystemBase& assets, const std::string& path);
CityScene loadScene(FileSystemBase& assets, const std::string& path, bool includeNodes = true, bool includeControllers = false);
