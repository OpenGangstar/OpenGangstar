#pragma once

// The object records of the game: the metatype catalogue (metatypes.gmap), the cars and the original DataStream.

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class FileSystemBase;

struct CityVehicleDefinition {
    std::string name, model, node;
    std::array<int32_t, 4> objectFields;
    int32_t poolSize;
    std::array<float, 3> position, rotation, scale;
    std::optional<uint32_t> radioStation;
    // The recovered record uses 32-bit fields at offsets 72 through 224.
    // String slots live in textFields, keyed by their recovered offsets.
    std::array<int32_t, 39> vehicleWords;
    std::map<uint32_t, std::string> textFields;
};

struct CitySpawnMetatype {
    int32_t objectType;
    std::string name, model, node;
    std::array<int32_t, 4> objectFields;
    int32_t poolSize;
    std::array<float, 3> position, rotation, scale;
};

struct CityWeaponMetatype {
    std::string name;
    int32_t ammoType, clipSize, cone, damage, dryShootFrequency;
    std::string muzzle;
    bool doubleWeapon, twoHanded;
    int32_t range, shootFrequency, weaponType;
    // OG-422: the record's GameObjectBasic scene (Weapon::Load's sceneName; the gun the hand node carries).
    std::string model;
    // OG-431: the whole GameObjectBasic (Structs::Weapon::Read 0x315485's first part), which Weapon::Load 0x330665's
    // LevelObject::Load applies to the gun scene CityRender draws (position, rotation, scale, flags).
    CitySpawnMetatype object{};
};

// Original indexed metatypeData/metatypeSizes backing. Keep every encoded
// record, including unimplemented object kinds and invalid type -1 slots.
// name omits an optional final NUL; sourceNameLength keeps its original count.
struct CityMetatypeRecord {
    int32_t type = -1;
    std::string name;
    uint32_t sourceNameLength = 0;
    std::vector<unsigned char> encoded;
};

struct CityMetatypeCatalog {
    std::vector<CityMetatypeRecord> records;
    // Original longest case-insensitive byte prefix; first equal-length match
    // survives. A serialized NUL participates in the original comparison.
    // Embedded-NUL queries and inconsistent manually built metadata reject;
    // names are bytes with ASCII-only folding, not locale/Unicode identifiers.
    int32_t find(std::string_view name) const;
};

// Empty standalone catalogs are valid. Uses the existing bounded DataStream
// reader, retains every payload and ignores outer trailing data like original.
CityMetatypeCatalog loadCityMetatypeCatalog(FileSystemBase&);

// Original Structs::GameObjectBasic::Read0x3150f1 field set: type, name,
// objectFields {flags, list, unknown16, highlight}, sceneName(model), nodeName,
// poolSize, position, rotation (degrees) and scale (percent * 0.01f).
using CityGameObjectBasic = CitySpawnMetatype;

// Decodes that common prefix of one retained catalogue payload through the same
// bounded reader and readBasicObject used by spawn binding; the typed tail is
// left unread. Invalid type -1 slots reject.
CityGameObjectBasic readCityGameObjectBasic(const CityMetatypeRecord&);
// Tag-3 Structs::Car (Structs::Vehicle::Read0x315165) through the same bounded
// reader as loadCityVehicleMetatypes; the complete payload must be consumed.
CityVehicleDefinition readCityVehicleDefinition(const CityMetatypeRecord&);

// Original big-endian DataStream over ONE whole BufferStream/ResStream image
// (a level object file or one catalogue payload), using the same bounded reader
// and readBasicObject as every city decoder. Reads are not bounded by a record
// frame, exactly like the original stream. Reading or seeking past the image
// throws (checked) where the original performs a short read.
class CityDataStream {
public:
    CityDataStream(std::string path, std::vector<unsigned char> bytes);
    int32_t readInt();          // DataStream::ReadInt0x34e961
    std::string readString();   // ReadAndAllocateString0x34e9a5 (city string rules)
    bool readBoolean();         // ReadBoolean0x34e94d: one byte, nonzero = true
    int32_t peek4() const;      // Peek4 0x34e9ed
    size_t tell() const { return offset; }    // Tell 0x34e7f9
    void seek(int64_t absolute);                // Seek(position, 0) 0x34e7e9
    size_t size() const { return bytes.size(); }
    const std::string& name() const { return path; }
    // Structs::GameObjectBasic::Read0x3150f1 including the header type. Any
    // signed type is accepted (the original basic fallback reads every tag).
    CityGameObjectBasic readGameObjectBasic();
private:
    std::string path;
    std::vector<unsigned char> bytes;
    size_t offset = 0;
};

std::vector<CityVehicleDefinition> loadCityVehicleMetatypes(FileSystemBase& assets);

// The car records of one object file or of metatypes.gmap (`path` names it in errors).
std::vector<CityVehicleDefinition> readVehicleRecords(const std::string& path, const std::vector<unsigned char>& bytes);
