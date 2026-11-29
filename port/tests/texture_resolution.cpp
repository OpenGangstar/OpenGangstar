// Original BRES image path resolution and texture signature routing (OG-104).
#include "IFileStream.h"
#include "filesystem.h"
#include "texture.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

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
    const auto root = std::filesystem::temp_directory_path() / "opengangstar_texture_resolution";
    std::filesystem::remove_all(root);
    writeFile(root / "props_00.tga", "root tga");
    writeFile(root / "shared.tga", "root");
    writeFile(root / "models" / "shared.tga", "nested");
    checkOpenOrderIn(root); // Opened streams close before the fixture is removed.
    std::filesystem::remove_all(root);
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
}

int main()
try {
    checkFileDirectory();
    checkOpenPath();
    checkBresImagePaths();
    checkOpenOrder();
    checkSignatureRouting();
    std::cout << "Original texture path resolution and signature routing preserved.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
