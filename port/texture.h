#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class FileSystemBase;
class IFileStream;

enum class TextureBaseFormat { rgb, rgba };

struct Image {
    uint32_t width;
    uint32_t height;
    // Top-down pixels in BGRA byte order.
    std::vector<uint32_t> bgra;
    std::vector<Image> mipLevels;
    // Original upload base format under default driver options 0x12. BGRA storage is separate.
    TextureBaseFormat baseFormat = TextureBaseFormat::rgba;
};

// Decode BMP (BI_RGB 1/4/8/16/24/32-bit or RLE4/RLE8), PNG, IJG 6b JPEG (RGB/grayscale),
// original PCX (8-bit indexed or literal 24-bit), TGA, PSD, or retail ATC DDS mip levels.
// keepBitmapAlpha preserves the existing 32-bit BMP alpha-byte option. New
// indexed BMP variants use retail opaque palettes; 16-bit pixels retain A1R5G5B5 alpha.
// Like original CTextureManager::loadTextureFromFile (0x2b7d30), a three-byte "DDS"
// prefix selects the ATC path; a "BTEX" (original loadPVRTexture) stream is rejected
// explicitly. WAL is never decoded: the original driver does not register that loader.
Image readTexture(IFileStream& file, bool keepBitmapAlpha = false);

// Original CFileSystem::getFileDir (0x1d3950): text before the last '/' or '\\',
// or "." when there is none or it is the final character.
std::string retailFileDirectory(std::string_view path);

// Original ekd_makestringfile255 (0x2d2818), applied by CFileSystem::open before
// fopen: removes one leading "./".
std::string retailOpenPath(std::string_view path);

// Paths that reach fopen, in order, when original CResFileManager loads a BRES image
// record (updateExternalResources 0x2adb90 and its postLoadProcess copy):
// getFileDir(bres) + "/" + name, then name. Both are exact strings; the original adds
// no extension, case or directory substitution and its embedded-buffer fallback
// (IReadFile::getExternalBuffer, 0x1d3d6c) always returns null.
std::array<std::string, 2> retailBresImageOpenPaths(std::string_view bresPath, std::string_view imageName);

struct RetailImageOpen {
    std::unique_ptr<IFileStream> file;
    // Index into attempts of the opened path; meaningful only when file is set.
    size_t attempt = 0;
    std::array<std::string, 2> attempts;
};

// Opens a BRES image record using retailBresImageOpenPaths. A null file means the
// original leaves the image texture null, so its material stage is disabled.
RetailImageOpen openRetailBresImage(FileSystemBase& assets, std::string_view bresPath, std::string_view imageName);
