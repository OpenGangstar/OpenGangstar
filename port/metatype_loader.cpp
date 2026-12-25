#include "metatype_loader.h"
#include "asset_reader.h"

#include <stdexcept>
#include <utility>

namespace {
// Structs::Vehicle::Read0x315165 after the type tag: GameObjectBasic, then the
// typed tail. One reader shared by the record map and indexed catalogue paths.
CityVehicleDefinition readVehicleBody(CityDataReader& record)
{
    CityVehicleDefinition vehicle{};
    readBasicObject(record, vehicle);

    for (uint32_t offset = 72; offset <= 224; offset += 4) {
        switch (offset) {
        case 84: case 108: case 116: case 132: case 172:
            vehicle.textFields.emplace(offset, record.string());
            break;
        default:
            vehicle.vehicleWords[(offset - 72) / 4] = record.signedInteger();
            break;
        }
    }
    // Vehicle::Load takes its default radio station from offset 96.
    const auto station = vehicle.vehicleWords[(96 - 72) / 4];
    if (station != -1) vehicle.radioStation = static_cast<uint32_t>(station);
    record.finish();
    return vehicle;
}
} // namespace

std::vector<CityVehicleDefinition> readVehicleRecords(const std::string& path,
                                                     const std::vector<unsigned char>& bytes)
{
    CityDataReader map(path, bytes);
    const auto count = map.integer();
    std::vector<CityVehicleDefinition> vehicles;
    for (uint32_t i = 0; i < count; ++i) {
        auto record = map.record();
        if (record.integer() != 3) continue;
        vehicles.push_back(readVehicleBody(record));
    }
    return vehicles;
}

CityMetatypeCatalog loadCityMetatypeCatalog(FileSystemBase& assets)
{
    const std::string path = "metatypes.gmap";
    const auto bytes = readAsset(assets, path, 64 * 1024 * 1024);
    CityDataReader map(path, bytes);
    const auto count = map.integer();
    if (count > 256) throw std::runtime_error("Retail metatype catalog exceeds its 8-bit index domain.");
    CityMetatypeCatalog result;
    result.records.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        auto record = map.record();
        CityMetatypeRecord decoded;
        decoded.encoded = record.remainingBytes(); // Include type/name and all opaque object fields.
        decoded.type = record.signedInteger();
        if (decoded.type != -1) {
            const auto before = record.position();
            decoded.name = record.string();
            decoded.sourceNameLength = static_cast<uint32_t>(record.position() - before - 4);
        }
        result.records.push_back(std::move(decoded));
    }
    // Original stores each bounded payload and does not require outer EOF.
    return result;
}

CityGameObjectBasic readCityGameObjectBasic(const CityMetatypeRecord& source)
{
    CityDataReader record("metatypes.gmap", source.encoded);
    CityGameObjectBasic basic{};
    basic.objectType = record.signedInteger();
    if (basic.objectType == -1) throw std::runtime_error("Invalid retail metatype slot has no GameObjectBasic.");
    readBasicObject(record, basic);
    return basic;
}

CityDataStream::CityDataStream(std::string path, std::vector<unsigned char> bytes)
    : path(std::move(path)), bytes(std::move(bytes)) {}

int32_t CityDataStream::readInt()
{
    CityDataReader reader(path, bytes);
    reader.skip(offset);
    const auto value = reader.signedInteger();
    offset = reader.position();
    return value;
}

std::string CityDataStream::readString()
{
    CityDataReader reader(path, bytes);
    reader.skip(offset);
    auto value = reader.string();
    offset = reader.position();
    return value;
}

bool CityDataStream::readBoolean()
{
    if (offset >= bytes.size()) throw std::runtime_error("Truncated " + path);
    return bytes[offset++] != 0;
}

int32_t CityDataStream::peek4() const
{
    CityDataReader reader(path, bytes);
    reader.skip(offset);
    return reader.signedInteger();
}

void CityDataStream::seek(int64_t absolute)
{
    if (absolute < 0 || static_cast<uint64_t>(absolute) > bytes.size())
        throw std::runtime_error("Seek outside " + path);
    offset = static_cast<size_t>(absolute);
}

CityGameObjectBasic CityDataStream::readGameObjectBasic()
{
    CityDataReader record(path, bytes);
    record.skip(offset);
    CityGameObjectBasic basic{};
    basic.objectType = record.signedInteger();
    readBasicObject(record, basic);
    offset = record.position();
    return basic;
}

CityVehicleDefinition readCityVehicleDefinition(const CityMetatypeRecord& source)
{
    CityDataReader record("metatypes.gmap", source.encoded);
    if (record.signedInteger() != 3) throw std::runtime_error("Retail metatype slot is not a Structs::Car record.");
    return readVehicleBody(record);
}

int32_t CityMetatypeCatalog::find(std::string_view query) const
{
    if (records.size() > 256 || query.find('\0') != std::string_view::npos)
        throw std::runtime_error("Invalid native metatype catalog/query domain.");
    const auto fold = [](unsigned char value) {
        return value >= 'A' && value <= 'Z' ? static_cast<unsigned char>(value + ('a' - 'A')) : value;
    };
    uint32_t longest = 0;
    int32_t found = -1;
    for (size_t i = 0; i < records.size(); ++i) {
        const auto& record = records[i];
        if (record.type == -1) continue;
        const auto length = record.sourceNameLength;
        if (record.name.find('\0') != std::string::npos ||
            (length != record.name.size() && length != record.name.size() + 1))
            throw std::runtime_error("Inconsistent native metatype name length.");
        if (length <= longest || record.name.size() > query.size()) continue;
        if (length > record.name.size() && query.size() != record.name.size()) continue;
        bool matches = true;
        for (size_t letter = 0; letter < record.name.size(); ++letter)
            if (fold(static_cast<unsigned char>(record.name[letter])) != fold(static_cast<unsigned char>(query[letter]))) {
                matches = false;
                break;
            }
        if (matches) {
            longest = length;
            found = static_cast<int32_t>(i);
        }
    }
    return found;
}

std::vector<CityVehicleDefinition> loadCityVehicleMetatypes(FileSystemBase& assets)
{
    const std::string path = "metatypes.gmap";
    return readVehicleRecords(path, readAsset(assets, path, 64 * 1024 * 1024));
}
