#include "retail_performance_profile.h"

#include "metatype_loader.h"
#include "retail_world_load.h"

#include <stdexcept>
#include <string>

namespace {
// DataStream::Skip(int) 0x34e809: Stream::Seek(count, 1) from the current position.
void skip(CityDataStream &stream, std::int32_t count) {
    stream.seek(static_cast<std::int64_t>(stream.tell()) + count);
}
} // namespace

void retailLoadPerformanceProfile(FileSystemBase &files, const char *path, RetailPerformanceProfileState &state) {
    if (!path)
        throw std::invalid_argument("GS3DStuff::loadPerformanceProfile: NULL path");
    // ResStream(path, 1) + DataStream(stream, BigEndian).
    CityDataStream stream(path, retailReadResource(files, path));
    stream.readInt(); // the record count: read, not compared with s_perfConfig
    for (std::int32_t i = 0; i < state.perfConfig; ++i)
        skip(stream, stream.readInt()); // each earlier record: Skip(its size)
    stream.readInt();                   // the selected record's size: read, unused
    // Structs::PhonePerformanceProfile::Read 0x2db525 into s_phonePerformanceProfile.
    RetailPhonePerformanceProfile profile;
    profile.unknown0 = stream.readInt();
    profile.unknown4 = stream.readInt();
    std::string suffix = stream.readString();
    // `ldrb r6, [suffix]; if (r6 == 0) { delete[] suffix; suffix = 0; }`
    if (!suffix.empty())
        profile.textureNameSuffix = std::move(suffix);
    // Stream::Close, BufferStream::Close, ~DataStream, ~ResStream: the native stream is a value.
    state.profile = std::move(profile);
    state.loaded = true;
}

void retailSetPerformanceType(FileSystemBase &files, const char *type, RetailPerformanceProfileState &state) {
    if (!type)
        throw std::invalid_argument("GS3DStuff::setPerformanceType: NULL type (the original strcmp of it)");
    CityDataStream stream(retailPerformanceSelectorPath,
                          retailReadResource(files, retailPerformanceSelectorPath));
    const std::int32_t groups = stream.readInt();
    state.perfConfig = 0;
    for (std::int32_t group = 0; group < groups; ++group) {
        const std::int32_t names = stream.readInt();
        for (std::int32_t i = 0; i < names; ++i) {
            if (stream.readString() == type) { // strcmp(type, name) == 0
                state.perfConfig = group;
                return; // delete[] name; Close; the remaining names stay unread
            }
        }
    }
}
