#pragma once

// The images that BRES scenes name: their load, their owners and the order the process first asked for them.

#include "texture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class FileSystemBase;
struct CityAssets;
struct CityScene;

// SImage+12 (20-byte BRES image record). Both original copies of the image loop,
// CResFileManager::updateExternalResources (0x2adb90) and postLoadProcess, compare
// the full word with zero: nonzero selects the animated CImageFileList branch, not
// a single texture. That frame-list track is not ported, so any nonzero word throws
// with the recovered layout. All 730 retail records hold zero.
void rejectCityImageFileList(uint32_t word12, uint32_t record, const std::string& bresPath);

// One BRES image-record texture load as the original performs it: open
// getFileDir(bres) + "/" + name, then name (openRetailBresImage), and decode.
// CTextureManager::getTexture (0x2b8664) leaves the texture null when neither file
// opens, or when the opened file does not decode ("Could not load texture",
// ELL_ERROR, 0x2b8758). Either null result moves on to the plain-name attempt.
// A null texture reaches CCommonGLDriver::setTexture (0x2c6df4), whose null branch
// (0x2c6ecc) calls glDisable for that unit. Loading continues in both failure
// cases; image then holds a neutral texel.
enum class CityBresTextureStatus { missing, loaded, decodeFailed };

struct CityBresTexture {
    CityBresTextureStatus status = CityBresTextureStatus::missing;
    Image image{1, 1, {0xffffffff}};
    std::array<std::string, 2> attempts;
    std::array<std::string, 2> errors; // Decoder message per attempt that opened but failed.
    std::string path;                  // Attempt that decoded; empty otherwise.
    bool compressedFile = false;       // That file starts with "DDS" (loadTextureFromFile 0x2b7d31's compressed path).
    bool stageEnabled() const { return status == CityBresTextureStatus::loaded; }
};

CityBresTexture loadCityBresTexture(FileSystemBase& assets, std::string_view bresPath,
                                    std::string_view imageName, bool keepBitmapAlpha);

// BRES paths whose decoded image table named imageName, in first-load order.
// Lets renderer texture loads use the owning BRES directory.
std::vector<std::string> cityImageOwners(const std::string& imageName);
// OG-535: the process's texture load order: the order CTextureManager::getTexture 0x2b8665 was first asked for each
// name, i.e. the order its ITextures were allocated in. Every decoded BRES (loadCityScene: CResFileManager::load
// 0x2aec78, whose updateExternalResources 0x2adb90 calls getTexture for the image table in record order) appends its
// image names; a video driver getTexture by path that loads appends its name through recordCityTextureLoad
// (RetailVideoDriverTextures). A name appears once (findTexture 0x2b852d answers a loaded name with the same
// ITexture). cityTextureLoads(from) returns the names from index `from` on; RetailTextureIdentities numbers them
// (world_host_boundary.h). Process-wide, as cityImageOwners.
void recordCityTextureLoad(const std::string& name);
std::vector<std::string> cityTextureLoads(std::size_t from);
// OG-583: the result of getTexture for a BRES image at the load that first named it. updateExternalResources 0x2adb90
// runs getTexture(getFileDir(bres) + "/" + name), then getTexture(name), when the BRES loads, and stores the result,
// NULL included (0x2adc6e); a NULL result added nothing (getTexture 0x2b8766 / 0x2b8758). Each decoded BRES
// (loadCityScene) records loadCityBresTexture's result for every image no earlier BRES named. true: loaded; false:
// NULL (no file opened, or nothing decoded); std::nullopt: no BRES load named it. The compile stream's table
// (retailBatchCompileTextureIdentity) and RetailTextureIdentities read it. Process-wide, as cityImageOwners.
std::optional<bool> cityBresTextureLoaded(const std::string& imageName);
// OG-582: OPENGANGSTAR_OG582_DECODE_ORDER_TEXTURE_LOADS=1 (DIAGNOSTIC ONLY, unset in every normal run) restores the
// port's decode order for the city's texture loads: each district's scene, then its low-detail scene, as decoded, then
// every library, each appending its image table when decoded (the OG-535 order; TEXTURES.md "OG-582").
bool cityOg582DecodeOrderTextureLoads();
// OG-582: reports a decoded city's texture loads to the load order (cityTextureLoads) in the original's order
// (TEXTURES.md "OG-582").
// loadCityAssets calls it once the city is decoded; the decode itself reports nothing, unless
// cityOg582DecodeOrderTextureLoads. For each district in cityparts order (GS3DStuff::load step 3, 0x2dfb15):
// - loadCityPart 0x2df1f5 constructs WorldDescriptor+8 only, so the low-detail scene is never loaded and its images are
//   never asked for; a district with no scene is skipped (constructScene gives NULL, 0x2df22e);
// - the scene's image table, in record order (updateExternalResources 0x2adb90);
// - constructNode 0x29692d, depth first: each kind 3 instance's geometry library, then each of its materials'
//   libraries (constructGeometry 0x2966f9, getMaterial 0x2966b5), each image table at that library's first load;
// - driver getTexture of props_alpha.tga and props_alpha_01.tga (0x2df236 on): a name not yet asked for joins only
//   when `driverLoads` reports it opens and decodes (CTextureManager::getTexture 0x2b8665).
// A library missing from city.geometryLibraries, or a library that references another BRES (AddXRef 0x2deebd would
// load it), throws.
void recordCityAssetsTextureLoads(const CityAssets& city, const std::function<bool(const std::string&)>& driverLoads);

// loadBres' callers report a decoded scene's image table here.
void registerCityImageOwners(FileSystemBase& assets, const CityScene& scene);
extern thread_local bool cityTextureLoadsDeferred; // set by loadCityAssets while it decodes the city
