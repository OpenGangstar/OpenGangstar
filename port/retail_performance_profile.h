#pragma once

// OG-167: GS3DStuff's phone performance profile (WORLD_LOAD.md "Performance profile (OG-167)").
//
//   GS3DStuff::loadPerformanceProfile 0x2db549      world-load step 0, "./PhonePerformanceProfiles.gmap"
//   Structs::PhonePerformanceProfile::Read 0x2db525 the 12-byte record
//   GS3DStuff::setPerformanceType 0x2dbde5          "./PhonePerformanceSelector.array" -> s_perfConfig
//
// The Android binary never calls setPerformanceType (no direct call, no GOT or data word holds
// 0x2dbde5), so GS3DStuff::s_perfConfig keeps its .bss 0 and step 0 selects record 0 of the
// shipped PhonePerformanceProfiles.gmap. The PC port is the Android build: it keeps perfConfig 0.
// setPerformanceType is ported because it is the original selector (the iOS device-name table);
// nothing in the Android load path reaches it.

#include <cstdint>
#include <optional>
#include <string>

class FileSystemBase;

// Structs::PhonePerformanceProfile (GS3DStuff.h): +0, +4, +8 textureNameSuffix.
// GS3DStuff::load step 12 reads +4 (the fog distance base). GS3DStuff::getTextureNameSuffix
// 0x2dad31 returns +8 but has no caller in the Android binary; +0 has no reader.
struct RetailPhonePerformanceProfile {
    std::int32_t unknown0 = 0;                    // ReadInt
    std::int32_t unknown4 = 0;                    // ReadInt
    std::optional<std::string> textureNameSuffix; // ReadAndAllocateString; NULL when empty
};

// The GS3DStuff statics (.bss): s_perfConfig 0x4b69e0 and s_phonePerformanceProfile 0x4b69e4.
struct RetailPerformanceProfileState {
    std::int32_t perfConfig = 0;
    RetailPhonePerformanceProfile profile;
    bool loaded = false; // native: loadPerformanceProfile has run (the original keeps no flag)
};

// GS3DStuff::loadPerformanceProfile 0x2db549: ResStream(path, 1), DataStream(BigEndian);
// ReadInt (the record count, unused); s_perfConfig times { Skip(ReadInt()) }; ReadInt (the
// selected record's size, unused); Structs::PhonePerformanceProfile::Read; when the suffix's
// first byte is 0 it is delete[]d and the field set to NULL. A record outside the file throws
// (checked; the original performs a short read). A previous suffix is overwritten without
// delete[] in the original (one call per process): the native state is simply replaced.
void retailLoadPerformanceProfile(FileSystemBase &, const char *path, RetailPerformanceProfileState &);

// GS3DStuff::setPerformanceType 0x2dbde5: s_perfConfig = 0, then over
// "./PhonePerformanceSelector.array" (ReadInt group count; per group ReadInt name count and that
// many ReadAndAllocateString names) the first group holding a name equal (strcmp) to `type`
// sets s_perfConfig to that group index and ends the search. Unreachable on Android (above).
void retailSetPerformanceType(FileSystemBase &, const char *type, RetailPerformanceProfileState &);

constexpr char retailPerformanceSelectorPath[] = "./PhonePerformanceSelector.array";
