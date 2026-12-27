#include "bres_texture.h"
#include "game_assets.h"

#include "FileSystemBase.h"
#include "IFileStream.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <utility>

namespace {
std::mutex cityImageOwnerMutex;
std::map<std::string, std::vector<std::string>> cityImageOwnerTable;
// OG-535: every texture name in the order the process first asked CTextureManager::getTexture for it (cityTextureLoads).
std::vector<std::string> cityTextureLoadOrder;
std::set<std::string> cityTextureLoadNames;
// OG-583: getTexture's result for each BRES image at the load that first named it (cityBresTextureLoaded).
std::map<std::string, bool> cityBresTextureResults;
} // namespace

// OG-582: set while loadCityAssets decodes the city. Its BRES loads join the load order afterwards, in the original's
// order (recordCityAssetsTextureLoads), not in the port's decode order.
thread_local bool cityTextureLoadsDeferred = false;

namespace {
void appendCityTextureLoad(const std::string& name)
{
    if (cityTextureLoadNames.insert(name).second) cityTextureLoadOrder.push_back(name);
}
} // namespace

void registerCityImageOwners(FileSystemBase& assets, const CityScene& scene)
{
    // OG-583: updateExternalResources 0x2adb90 runs getTexture for each image record when the BRES loads (0x2adce0,
    // then 0x2add2c); a NULL result is stored and nothing is added (getTexture 0x2b8766 / 0x2b8758). The first BRES to
    // name an image decides its result, as the renderer and RetailTextureIdentities load it from its first owner.
    // Decoded outside the lock; the first result recorded stays.
    std::vector<std::pair<std::string, bool>> results;
    for (const auto& image : scene.images) {
        if (image.empty()) continue;
        {
            const std::lock_guard lock(cityImageOwnerMutex);
            if (cityBresTextureResults.count(image)) continue;
        }
        if (std::any_of(results.begin(), results.end(), [&](const auto& r) { return r.first == image; })) continue;
        results.emplace_back(image, loadCityBresTexture(assets, scene.path, image, true).stageEnabled());
    }
    const std::lock_guard lock(cityImageOwnerMutex);
    for (const auto& [image, loaded] : results) cityBresTextureResults.emplace(image, loaded);
    for (const auto& image : scene.images) {
        if (image.empty()) continue;
        auto& owners = cityImageOwnerTable[image];
        if (std::find(owners.begin(), owners.end(), scene.path) == owners.end()) owners.push_back(scene.path);
        // OG-535: CResFileManager::updateExternalResources 0x2adb90 asks getTexture for each image record, in record
        // order, when the BRES loads. OG-582: loadCityAssets reports its BRES loads afterwards, in the original's order.
        if (!cityTextureLoadsDeferred) appendCityTextureLoad(image);
    }
}

void rejectCityImageFileList(uint32_t word12, uint32_t record, const std::string& bresPath)
{
    if (!word12) return;
    throw std::runtime_error("Unsupported original animated CImageFileList image record " +
        std::to_string(record) + " (SImage+12 = " + std::to_string(word12) + ") in " + bresPath +
        ". CResFileManager::updateExternalResources (cmp #0 at 0x2adc30) and its postLoadProcess"
        " copy (0x2ae25a) treat any nonzero SImage+12 as a frame list: SImage+16 -> list, *(list+0xc)"
        " -> frame count (+4), resolved textures (+0x14) and names (+0x20), each name opened with"
        " the BRES-directory then plain-name rule. CColladaDatabase::constructAnimation (0x297a30)"
        " plays it through CImageFileList (0x28e87c), a stepped (getBlendedValue 0x28e84c is empty)"
        " ITexture* track whose getValue (0x28e948) wraps time by the last key and selects the"
        " last key not after it. The native renderer has no per-frame texture track.");
}

CityBresTexture loadCityBresTexture(FileSystemBase& assets, std::string_view bresPath,
                                    std::string_view imageName, bool keepBitmapAlpha)
{
    CityBresTexture result;
    auto opened = openRetailBresImage(assets, bresPath, imageName);
    result.attempts = opened.attempts;
    for (auto attempt = opened.attempt; opened.file;) {
        try {
            std::array<std::uint8_t, 3> magic{};
            result.compressedFile = opened.file->read(magic.data(), magic.size()) == magic.size() &&
                                    magic == std::array<std::uint8_t, 3>{'D', 'D', 'S'};
            opened.file->seek(0);
            result.image = readTexture(*opened.file, keepBitmapAlpha);
            result.status = CityBresTextureStatus::loaded;
            result.path = result.attempts[attempt];
            return result;
        } catch (const std::exception& error) {
            result.status = CityBresTextureStatus::decodeFailed;
            result.compressedFile = false;
            result.errors[attempt] = error.what();
        }
        // getTexture returns null for a decode failure as for a missing file, so
        // updateExternalResources still makes the plain-name call (0x2add2a).
        if (++attempt == result.attempts.size()) break;
        opened.file.reset(assets.openResource(result.attempts[attempt].c_str()));
    }
    result.image = Image{1, 1, {0xffffffff}};
    return result;
}

std::vector<std::string> cityImageOwners(const std::string& imageName)
{
    const std::lock_guard lock(cityImageOwnerMutex);
    const auto found = cityImageOwnerTable.find(imageName);
    return found == cityImageOwnerTable.end() ? std::vector<std::string>{} : found->second;
}

void recordCityTextureLoad(const std::string& name)
{
    if (name.empty()) throw std::invalid_argument("CTextureManager::getTexture of an empty name.");
    const std::lock_guard lock(cityImageOwnerMutex);
    appendCityTextureLoad(name);
}

std::optional<bool> cityBresTextureLoaded(const std::string& imageName)
{
    const std::lock_guard lock(cityImageOwnerMutex);
    const auto found = cityBresTextureResults.find(imageName);
    if (found == cityBresTextureResults.end()) return std::nullopt;
    return found->second;
}

std::vector<std::string> cityTextureLoads(std::size_t from)
{
    const std::lock_guard lock(cityImageOwnerMutex);
    if (from >= cityTextureLoadOrder.size()) return {};
    return {cityTextureLoadOrder.begin() + static_cast<std::ptrdiff_t>(from), cityTextureLoadOrder.end()};
}

bool cityOg582DecodeOrderTextureLoads()
{
    static const bool on = [] {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, "OPENGANGSTAR_OG582_DECODE_ORDER_TEXTURE_LOADS") != 0 || !value) return false;
        const bool set = std::string(value) == "1";
        std::free(value);
        return set;
    }();
    return on;
}

void recordCityAssetsTextureLoads(const CityAssets& city, const std::function<bool(const std::string&)>& driverLoads)
{
    // CResFileManager::get 0x2aea69 finds a file already loaded and returns it; only a new CResFile runs
    // postLoadProcess 0x2ae0a8, whose updateExternalResources 0x2adb90 (0x2ae0fe) asks getTexture for its image table.
    std::set<std::string> loaded;
    const auto load = [&](const CityScene& scene) {
        if (!loaded.insert(scene.path).second) return;
        const std::lock_guard lock(cityImageOwnerMutex);
        for (const auto& image : scene.images)
            if (!image.empty()) appendCityTextureLoad(image);
    };
    const auto library = [&](const std::string& path) -> const CityScene& {
        const auto found = city.geometryLibraries.find(path);
        if (found == city.geometryLibraries.end())
            throw std::runtime_error("OG-582: the city library " + path + " was not decoded.");
        return found->second;
    };
    const auto external = [](const CityScene& scene) {
        for (const auto& node : scene.nodes)
            for (const auto& instance : node.instances) {
                if (instance.kind != 3 || !instance.geometry) continue;
                const auto& geometry = node.geometry[*instance.geometry];
                if (!geometry.sourcePath.empty()) return true;
                for (const auto& material : geometry.materials)
                    if (!material.sourcePath.empty()) return true;
            }
        return false;
    };
    for (const auto& district : city.districts) {
        // GS3DStuff::load step 3 (0x2dfb15) runs loadCityVisual 0x2df2e5 for each part in cityparts order.
        // loadCityPart 0x2df1f5 constructs only WorldDescriptor+8 (0x2df222); the low-detail scene (+12) is never
        // constructed, so its images are never asked for. A part with no scene gives a NULL node and returns
        // (0x2df22e) before its getTexture calls.
        const auto& scene = district.scene;
        if (scene.path.empty()) continue;
        load(scene);
        // constructNode 0x29692d builds the nodes depth first (the node's instances, then its children: 0x296a0c).
        // Instance kind 3 (jump table 0x40ea90) is constructGeometry 0x2966f9: a library path loads that BRES through
        // CResFileManager::get(CResFile*, const char*, bool) 0x2aec91 (0x2965aa), then each material with a library
        // path loads its BRES through getMaterial(const char*, const char*) 0x2966b5. Lights (kind 4) resolve locally.
        for (const auto& node : scene.nodes)
            for (const auto& instance : node.instances) {
                if (instance.kind != 3 || !instance.geometry) continue;
                const auto& geometry = node.geometry[*instance.geometry];
                if (!geometry.sourcePath.empty()) load(library(geometry.sourcePath));
                for (const auto& material : geometry.materials)
                    if (!material.sourcePath.empty()) load(library(material.sourcePath));
            }
        // Then driver vt+0x54 getTexture("props_alpha.tga") and ("props_alpha_01.tga") (0x2df236 and on). findTexture
        // 0x2b852d answers a name already asked for; a new one is added only when it loads.
        for (const std::string name : {"props_alpha.tga", "props_alpha_01.tga"}) {
            bool known;
            {
                const std::lock_guard lock(cityImageOwnerMutex);
                known = cityTextureLoadNames.count(name) != 0;
            }
            if (known || !driverLoads(name)) continue;
            const std::lock_guard lock(cityImageOwnerMutex);
            appendCityTextureLoad(name);
        }
        // AddXRef 0x2deebd then constructs each library scene again (CResFileManager finds it loaded). Its own
        // library references would load at that point; the port decodes none, so it refuses such data.
        for (const auto& node : scene.nodes)
            for (const auto& instance : node.instances)
                if (instance.kind == 3 && instance.geometry &&
                    !node.geometry[*instance.geometry].sourcePath.empty() &&
                    external(library(node.geometry[*instance.geometry].sourcePath)))
                    throw std::runtime_error("OG-582: the city library " + node.geometry[*instance.geometry].sourcePath +
                                             " references another BRES.");
    }
}
