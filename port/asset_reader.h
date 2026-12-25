#pragma once

// A whole game file in memory and the original big-endian DataStream records in it.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

class FileSystemBase;

// The bytes of the file `path`; a missing, empty or larger file throws.
std::vector<unsigned char> readAsset(FileSystemBase& assets, const std::string& path, uint32_t limit);

class CityDataReader {
public:
    CityDataReader(const std::string& path, const std::vector<unsigned char>& bytes)
        : path(path), bytes(bytes), end(bytes.size()) {}

    uint32_t integer()
    {
        require(4);
        uint32_t result = 0;
        for (int i = 0; i < 4; ++i) result = (result << 8) | bytes[offset++];
        return result;
    }

    std::string string()
    {
        const auto length = integer();
        require(length);
        std::string value(reinterpret_cast<const char*>(bytes.data() + offset), length);
        offset += length;
        // Retail DataStream strings sometimes store their terminator in the length.
        if (!value.empty() && value.back() == '\0') value.pop_back();
        if (value.find('\0') != std::string::npos)
            throw std::runtime_error("Invalid string in " + path);
        return value;
    }

    void finish(size_t padding = 0) const
    {
        if (end - offset > padding ||
            std::any_of(bytes.begin() + offset, bytes.begin() + end, [](unsigned char byte) { return byte != 0; }))
            throw std::runtime_error("Unexpected data in " + path);
    }

    void skip(size_t count)
    {
        require(count);
        offset += count;
    }

    size_t position() const { return offset; }
    size_t remaining() const { return end - offset; }

    std::vector<uint8_t> remainingBytes() const
    {
        return {bytes.begin() + offset, bytes.begin() + end};
    }

    CityDataReader record()
    {
        const auto size = integer();
        CityDataReader bounded = *this;
        skip(size);
        bounded.end = offset;
        return bounded;
    }

    int32_t signedInteger()
    {
        const auto bits = integer();
        int32_t signedBits;
        std::memcpy(&signedBits, &bits, sizeof signedBits);
        return signedBits;
    }

private:
    void require(size_t count) const
    {
        if (count > end - offset) throw std::runtime_error("Truncated " + path);
    }

    const std::string& path;
    const std::vector<unsigned char>& bytes;
    size_t offset = 0;
    size_t end;
};

template<class Object>
void readBasicObject(CityDataReader& record, Object& object)
{
    object.name = record.string();
    for (auto& field : object.objectFields) field = record.signedInteger();
    object.model = record.string();
    object.node = record.string();
    object.poolSize = record.signedInteger();
    for (auto& coordinate : object.position) coordinate = record.signedInteger();
    for (auto& angle : object.rotation) angle = record.signedInteger();
    for (auto& factor : object.scale) factor = record.signedInteger() * 0.01f;
}
