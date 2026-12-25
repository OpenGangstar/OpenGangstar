#include "navigation_loader.h"
#include "asset_reader.h"

#include <stdexcept>
#include <string>

CityNavigation loadNavigation(FileSystemBase& assets, const CityMesh& heightMesh)
{
    const std::string path = "nav_mesh_arrays.bin";
    const auto bytes = readAsset(assets, path, 64 * 1024 * 1024);
    size_t offset = 0;
    const auto read = [&](unsigned size) {
        if (size > bytes.size() - offset) throw std::runtime_error("Truncated retail navigation arrays.");
        uint32_t value = 0;
        for (unsigned i = 0; i < size; ++i) value |= uint32_t(bytes[offset++]) << (8 * i);
        return value;
    };
    const auto count = read(4);
    if (count != heightMesh.buffers.size())
        throw std::runtime_error("Retail navigation buffer count does not match the heightmap.");
    CityNavigation navigation;
    navigation.buffers.resize(count);
    for (size_t i = 0; i < count; ++i) {
        const auto indices = read(2);
        if (indices != heightMesh.buffers[i].indices.size())
            throw std::runtime_error("Retail navigation index count does not match the heightmap.");
        navigation.buffers[i].roadFlags.resize(indices / 3);
    }
    // PhysicAttributes::LoadArrays reads eight neighbor arrays per buffer,
    // followed by a separate pass over the byte-per-triangle flags.
    for (auto& buffer : navigation.buffers) {
        for (auto& lane : buffer.neighbors) {
            lane.resize(buffer.roadFlags.size());
            for (auto& value : lane) value = static_cast<uint16_t>(read(2));
        }
    }
    for (auto& buffer : navigation.buffers)
        for (auto& flags : buffer.roadFlags) flags = static_cast<uint8_t>(read(1));
    for (auto& buffer : navigation.materialBuffers) {
        buffer = read(4);
        if (buffer >= count) throw std::runtime_error("Invalid retail navigation material buffer.");
    }
    const auto readCliffMap = [&](std::vector<uint16_t>& map) {
        map.resize(read(2));
        for (auto& value : map) value = static_cast<uint16_t>(read(2));
    };
    readCliffMap(navigation.cliffVertexKeys);
    readCliffMap(navigation.cliffTriangles);
    if (navigation.cliffVertexKeys.size() != heightMesh.positions.size() * 2)
        throw std::runtime_error("Retail cliff keys do not match the heightmap vertices.");
    const auto cliffBuffer = navigation.materialBuffers[static_cast<size_t>(CityNavigation::Material::cliff)];
    for (size_t key = 0; key < navigation.cliffVertexKeys.size(); key += 2) {
        const size_t start = navigation.cliffVertexKeys[key], length = navigation.cliffVertexKeys[key + 1];
        if (start + length > navigation.cliffTriangles.size())
            throw std::runtime_error("Invalid retail cliff face range.");
    }
    for (const auto index : navigation.cliffTriangles) {
        if (index != UINT16_MAX && (index % 3 || index >= heightMesh.buffers[cliffBuffer].indices.size()))
            throw std::runtime_error("Invalid retail cliff face offset.");
    }
    for (auto& buffer : navigation.buffers) {
        buffer.overlaps.resize(buffer.roadFlags.size());
        for (auto& overlaps : buffer.overlaps) {
            const auto words = read(2);
            if ((words & 1) || words > (bytes.size() - offset) / 2)
                throw std::runtime_error("Invalid retail navigation overlap count.");
            overlaps.reserve(words / 2);
            for (uint32_t word = 0; word < words; word += 2) {
                const auto targetBuffer = read(2), indexOffset = read(2);
                if (targetBuffer >= count || indexOffset % 3 ||
                    indexOffset >= heightMesh.buffers[targetBuffer].indices.size())
                    throw std::runtime_error("Invalid retail navigation overlap target.");
                overlaps.push_back({static_cast<uint16_t>(targetBuffer), static_cast<uint16_t>(indexOffset)});
            }
        }
    }
    if (offset != bytes.size()) throw std::runtime_error("Unexpected data after retail navigation arrays.");
    for (size_t buffer = 0; buffer < navigation.buffers.size(); ++buffer) {
        for (size_t triangle = 0; triangle < navigation.buffers[buffer].roadFlags.size(); ++triangle) {
            const CityNavigation::TriangleRef source{static_cast<uint16_t>(buffer),
                                                     static_cast<uint16_t>(triangle * 3)};
            for (size_t edge = 0; edge < 3; ++edge) navigation.neighbor(source, edge);
        }
    }
    return navigation;
}

CityNavigation loadCityNavigation(FileSystemBase& assets, const CityMesh& heightMesh)
{
    return loadNavigation(assets, heightMesh);
}

std::optional<CityNavigation::TriangleRef> CityNavigation::neighbor(TriangleRef source, size_t edge) const
{
    if (edge >= 3 || source.buffer >= buffers.size() || source.indexOffset % 3)
        return std::nullopt;
    const auto& buffer = buffers[source.buffer];
    const size_t triangle = source.indexOffset / 3;
    if (triangle >= buffer.roadFlags.size()) return std::nullopt;
    const auto offset = buffer.neighbors[edge][triangle];
    if (offset == UINT16_MAX) return std::nullopt;
    const auto target = buffer.neighbors[edge + 3][triangle];
    if (target >= buffers.size() || offset % 3 || offset / 3 >= buffers[target].roadFlags.size())
        throw std::runtime_error("Invalid retail navigation neighbor target.");
    return TriangleRef{target, offset};
}
