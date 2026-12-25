#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class FileSystemBase;
class IFileStream;

enum class TextureBaseFormat { rgb, rgba };

// OG-752: which pixels an Image holds, for the copy that a graphics device keeps of them (session_ui_renderer.h). Every new
// or copied Image has a number of its own and a move hands it on, so a number never comes back with other pixels. Writing
// into bgra does not change it: an Image that has been drawn is not written into.
class ImageIdentity {
public:
    ImageIdentity() : number(next()) {}
    ImageIdentity(const ImageIdentity&) : number(next()) {}
    ImageIdentity(ImageIdentity&& other) noexcept : number(std::exchange(other.number, next())) {}
    ImageIdentity& operator=(const ImageIdentity&)
    {
        number = next();
        return *this;
    }
    ImageIdentity& operator=(ImageIdentity&& other) noexcept
    {
        number = std::exchange(other.number, next());
        return *this;
    }
    uint64_t value() const { return number; }

private:
    static uint64_t next() noexcept
    {
        static std::atomic<uint64_t> last{0};
        return ++last;
    }
    uint64_t number;
};

struct Image {
    uint32_t width;
    uint32_t height;
    // Top-down pixels in BGRA byte order.
    std::vector<uint32_t> bgra;
    std::vector<Image> mipLevels;
    // Original upload base format under default driver options 0x12. BGRA storage is separate.
    TextureBaseFormat baseFormat = TextureBaseFormat::rgba;
    ImageIdentity identity{};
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
