// Original BRES image path resolution and texture signature routing (OG-104).
#include "IFileStream.h"
#include "bres_texture.h"
#include "filesystem.h"
#include "texture.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {
class MemoryStream final : public IFileStream {
  public:
    explicit MemoryStream(const std::vector<unsigned char>& bytes) : bytes(bytes) {}
    unsigned long long size() const override { return bytes.size(); }
    bool canRead() const override { return true; }
    bool canWrite() const override { return false; }
    unsigned long long tell() const override { return position; }
    void seek(unsigned long long offset) override { position = std::min<size_t>(bytes.size(), size_t(offset)); }
    unsigned long long write(const unsigned char*, unsigned long long) override { return 0; }
    unsigned long long read(unsigned char* output, unsigned long long count) override {
        const size_t n = static_cast<size_t>(std::min<unsigned long long>(count, bytes.size() - position));
        std::copy_n(bytes.data() + position, n, output);
        position += n;
        return n;
    }
  private:
    const std::vector<unsigned char>& bytes;
    size_t position = 0;
};

void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

void word(std::vector<unsigned char>& bytes, size_t at, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) bytes.at(at + i) = static_cast<unsigned char>(value >> (8 * i));
}

std::string rejection(const std::vector<unsigned char>& bytes)
{
    MemoryStream stream(bytes);
    try {
        readTexture(stream);
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}

void checkFileDirectory()
{
    // CFileSystem::getFileDir 0x1d3950: last '/' or '\\', unsigned compare with size - 1.
    const std::array<std::pair<const char*, const char*>, 9> cases{{
        {"santa_monica.bdae", "."}, {"dir/a.bdae", "dir"}, {"a\\b\\c.bdae", "a\\b"},
        {"a/b\\c.bdae", "a/b"}, {"a\\b/c.bdae", "a\\b"}, {"dir/", "."}, {"", "."},
        {"/a.bdae", ""}, {"./a.bdae", "."}}};
    for (const auto& [path, expected] : cases)
        require(retailFileDirectory(path) == expected, std::string("getFileDir changed for '") + path + "'");
}

void checkOpenPath()
{
    // ekd_makestringfile255 0x2d2818 strips exactly one leading "./".
    require(retailOpenPath("./cliff.tga") == "cliff.tga", "Leading ./ was not removed.");
    require(retailOpenPath("././cliff.tga") == "./cliff.tga", "More than one ./ was removed.");
    require(retailOpenPath(".cliff.tga") == ".cliff.tga", "A leading dot without slash changed.");
    require(retailOpenPath("cliff.tga") == "cliff.tga", "A plain name changed.");
    require(retailOpenPath(".\\cliff.tga") == ".\\cliff.tga", "A backslash prefix was treated as ./.");
}

void checkBresImagePaths()
{
    // The retail _Debug_Log.txt shows each absent district image opened twice under
    // the same name, e.g. two 'cliff.tga' lines for santa_monica.bdae.
    const auto root = retailBresImageOpenPaths("santa_monica.bdae", "cliff.tga");
    require(root[0] == "cliff.tga" && root[1] == "cliff.tga", "Root BRES image attempts changed.");
    const auto nested = retailBresImageOpenPaths("models/firehydrant.bdae", "props_00.psd");
    require(nested[0] == "models/props_00.psd" && nested[1] == "props_00.psd",
            "Nested BRES image attempts changed.");
    const auto absolute = retailBresImageOpenPaths("/x.bdae", "t.tga");
    require(absolute[0] == "/t.tga" && absolute[1] == "t.tga", "Root-separator directory changed.");
}

// A fixture directory owned by this process. A fixed %TEMP% name was shared by every
// concurrent run (Release and Debug CTest, other worktrees), which deleted and rewrote
// each other's fixtures (OG-163). create_directory is exclusive, so a name that already
// exists is never reused; cleanup ignores errors so it cannot mask the test result.
struct ScratchDirectory {
    std::filesystem::path path;
    explicit ScratchDirectory(const char* name)
    {
        const auto base = std::filesystem::temp_directory_path();
        const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            auto candidate = base / (std::string(name) + '-' + std::to_string(GetCurrentProcessId()) + '-' + stamp +
                                     '-' + std::to_string(attempt));
            if (std::filesystem::create_directory(candidate)) {
                path = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error(std::string("Could not create a fixture directory for ") + name);
    }
    ~ScratchDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    ScratchDirectory(const ScratchDirectory&) = delete;
    ScratchDirectory& operator=(const ScratchDirectory&) = delete;
};

void writeFile(const std::filesystem::path& path, const std::string& contents)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << contents;
}

void checkOpenOrderIn(const std::filesystem::path& root)
{
    ResourceFileSystem assets(root);
    const auto read = [](IFileStream& file) {
        std::string text(static_cast<size_t>(file.size()), '\0');
        file.read(reinterpret_cast<unsigned char*>(text.data()), text.size());
        return text;
    };
    auto nested = openRetailBresImage(assets, "models/house.bdae", "shared.tga");
    require(nested.file && nested.attempt == 0 && read(*nested.file) == "nested",
            "The BRES directory attempt was not first.");
    auto fallback = openRetailBresImage(assets, "other/house.bdae", "shared.tga");
    require(fallback.file && fallback.attempt == 1 && read(*fallback.file) == "root",
            "The plain-name attempt was not second.");
    // firehydrant.bdae names props_00.psd. The original performs no extension
    // substitution, so the present props_00.tga is never opened for it.
    const auto absent = openRetailBresImage(assets, "firehydrant.bdae", "props_00.psd");
    require(!absent.file && absent.attempts[0] == "props_00.psd" && absent.attempts[1] == "props_00.psd",
            "An absent image was resolved through a substitute.");
}

void checkOpenOrder()
{
    const ScratchDirectory scratch("opengangstar_texture_resolution");
    const auto& root = scratch.path;
    writeFile(root / "props_00.tga", "root tga");
    writeFile(root / "shared.tga", "root");
    writeFile(root / "models" / "shared.tga", "nested");
    checkOpenOrderIn(root); // Opened streams close before the fixture is removed.
}

std::vector<unsigned char> ddsHeader(const char* magic, const char* fourcc)
{
    std::vector<unsigned char> bytes(128 + 8);
    std::memcpy(bytes.data(), magic, 4);
    word(bytes, 4, 124);
    word(bytes, 12, 4);
    word(bytes, 16, 4);
    word(bytes, 76, 32);
    word(bytes, 80, 4);
    std::memcpy(bytes.data() + 84, fourcc, 4);
    return bytes;
}

void checkSignatureRouting()
{
    // Original loadATCTexture (0x2ce4c4) accepts only ATCA, ATCI and "ATC ".
    for (const auto* fourcc : {"DXT1", "DXT5", "ETC1"}) {
        const auto message = rejection(ddsHeader("DDS ", fourcc));
        require(message.find("Expected ATC") != std::string::npos,
                std::string("Non-ATC DDS ") + fourcc + " was not rejected by the ATC path: " + message);
    }
    // loadTextureFromFile compares three bytes: "DDS" plus any fourth byte reaches
    // the ATC path, which rejects the malformed magic instead of falling to TGA.
    const auto shortMagic = rejection(ddsHeader("DDSx", "ATC "));
    require(shortMagic.find("compressed DDS") != std::string::npos,
            "A three-byte DDS signature did not select the DDS path: " + shortMagic);

    std::vector<unsigned char> btex(64);
    std::memcpy(btex.data(), "BTEX", 4);
    std::memcpy(btex.data() + 8, "PVR!", 4);
    const auto pvr = rejection(btex);
    require(pvr.find("BTEX") != std::string::npos, "BTEX was not rejected explicitly: " + pvr);

    // Quake 2 miptex_t, the header read by unregistered CImageLoaderWAL (0x2bf308).
    std::vector<unsigned char> wal(100 + 16 + 4 + 1 + 1, 7);
    std::fill_n(wal.begin(), 100, 0);
    std::memcpy(wal.data(), "e1u1/floor1_3", 13);
    word(wal, 32, 4);
    word(wal, 36, 4);
    word(wal, 40, 100);
    word(wal, 44, 116);
    word(wal, 48, 120);
    word(wal, 52, 121);
    require(!rejection(wal).empty(), "A WAL texture decoded although the original registers no WAL loader.");
}

std::string bytesText(const std::vector<unsigned char>& bytes)
{
    return std::string(bytes.begin(), bytes.end());
}

std::string tga1x1()
{
    // Uncompressed true-color, 32 bpp, top-left origin, one BGRA texel.
    std::vector<unsigned char> bytes(18 + 4);
    bytes[2] = 2;
    bytes[12] = 1;
    bytes[14] = 1;
    bytes[16] = 32;
    bytes[17] = 0x28;
    bytes[18] = 0x10; bytes[19] = 0x20; bytes[20] = 0x30; bytes[21] = 0x40;
    return bytesText(bytes);
}

void checkDecodeFailureIn(const std::filesystem::path& root)
{
    ResourceFileSystem assets(root);
    const auto neutral = [](const CityBresTexture& texture) {
        return texture.image.width == 1 && texture.image.height == 1 &&
               texture.image.bgra == std::vector<uint32_t>{0xffffffff} && texture.path.empty();
    };
    const auto good = loadCityBresTexture(assets, "models/house.bdae", "good.tga", true);
    require(good.status == CityBresTextureStatus::loaded && good.stageEnabled() && good.path == "models/good.tga" &&
            good.image.bgra == std::vector<uint32_t>{0x40302010} && good.errors[0].empty() && !good.compressedFile,
            "A decodable BRES-directory texture did not load.");
    // OG-758: the 3D scene needs to know a compressed file from the others.
    const auto compressed = loadCityBresTexture(assets, "models/house.bdae", "compressed.tga", true);
    require(compressed.stageEnabled() && compressed.compressedFile && compressed.image.mipLevels.empty(),
            "A DDS file under a .tga name was not reported as compressed.");

    // getTexture logs "Could not load texture" (0x2b8758) and returns null; the stage is
    // then disabled by setTexture(null) at 0x2c6ecc. Loading does not abort.
    const auto corrupt = loadCityBresTexture(assets, "models/house.bdae", "corrupt.tga", true);
    require(corrupt.status == CityBresTextureStatus::decodeFailed && !corrupt.stageEnabled() && neutral(corrupt) &&
            corrupt.errors[0].find("Expected ATC") != std::string::npos && corrupt.errors[1].empty() && !corrupt.compressedFile,
            "A corrupt texture was not reported as a decode failure with a disabled stage.");

    // A null texture from the BRES-directory attempt, decode failure included, still
    // reaches the plain-name driver->getTexture call (0x2add2a).
    const auto fallback = loadCityBresTexture(assets, "models/house.bdae", "fallback.tga", true);
    require(fallback.status == CityBresTextureStatus::loaded && fallback.path == "fallback.tga" &&
            !fallback.errors[0].empty() && fallback.errors[1].empty() && !fallback.compressedFile,
            "A decode failure did not fall through to the plain-name attempt.");

    // Root BRES: both attempts open the same corrupt file and both fail, one log each.
    const auto rootCorrupt = loadCityBresTexture(assets, "santa_monica.bdae", "root_corrupt.tga", true);
    require(rootCorrupt.status == CityBresTextureStatus::decodeFailed && neutral(rootCorrupt) &&
            rootCorrupt.attempts[0] == "root_corrupt.tga" && !rootCorrupt.errors[0].empty() &&
            !rootCorrupt.errors[1].empty(), "Root-level decode failure did not try both original attempts.");

    // A truncated TGA is the other decoder rejection path.
    const auto truncated = loadCityBresTexture(assets, "santa_monica.bdae", "truncated.tga", true);
    require(truncated.status == CityBresTextureStatus::decodeFailed && neutral(truncated),
            "A truncated texture was not reported as a decode failure.");

    // Missing behavior is unchanged: no decode attempt, no decoder message.
    const auto missing = loadCityBresTexture(assets, "firehydrant.bdae", "props_00.psd", true);
    require(missing.status == CityBresTextureStatus::missing && neutral(missing) &&
            missing.errors[0].empty() && missing.errors[1].empty(),
            "A missing texture was not reported as missing.");
}

void checkDecodeFailure()
{
    const ScratchDirectory scratch("opengangstar_texture_decode_failure");
    const auto& root = scratch.path;
    const auto corrupt = bytesText(ddsHeader("DDS ", "DXT1"));
    writeFile(root / "models" / "good.tga", tga1x1());
    writeFile(root / "models" / "compressed.tga", bytesText(ddsHeader("DDS ", "ATC ")));
    writeFile(root / "models" / "corrupt.tga", corrupt);
    writeFile(root / "models" / "fallback.tga", corrupt);
    writeFile(root / "fallback.tga", tga1x1());
    writeFile(root / "root_corrupt.tga", corrupt);
    writeFile(root / "truncated.tga", tga1x1().substr(0, 19));
    writeFile(root / "props_00.tga", tga1x1());
    checkDecodeFailureIn(root); // Opened streams close before the fixture is removed.
}

void checkImageFileListFlag()
{
    // Both original image loops (0x2adc30, 0x2ae25a) test SImage+12 with cmp #0, so
    // every nonzero word, not only 1, selects the animated CImageFileList branch.
    rejectCityImageFileList(0, 0, "zero.bdae");
    for (const uint32_t flag : {1u, 2u, 0x80000000u, 0xffffffffu}) {
        std::string message;
        try {
            rejectCityImageFileList(flag, 3, "anim.bdae");
        } catch (const std::runtime_error& error) {
            message = error.what();
        }
        require(message.find("CImageFileList") != std::string::npos &&
                message.find("SImage+12 = " + std::to_string(flag)) != std::string::npos &&
                message.find("anim.bdae") != std::string::npos && message.find("0x2adc30") != std::string::npos,
                "Nonzero SImage+12 " + std::to_string(flag) + " was not rejected with evidence: " + message);
    }
}
}

int main()
try {
    checkFileDirectory();
    checkOpenPath();
    checkBresImagePaths();
    checkOpenOrder();
    checkSignatureRouting();
    checkDecodeFailure();
    checkImageFileListFlag();
    std::cout << "Original texture path resolution, signature routing, decode-failure handling and "
                 "SImage+12 rejection preserved.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
