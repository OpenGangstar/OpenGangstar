// OG-695: RetroEffect 0x32aa98 / 0x32abe8 (retail_retro_effect.h).
//   retail_retro_effect         the constructor's material, the widget calls, the lrand48 draws and the quad against
//                               original execution (retail_retro_effect_original.inc, port/build/reviews/OG-695/arm/
//                               og695_oracle.py), then the pixels of the additive quad
//   retail_retro_effect_assets  the constructor over the retail ./effect.tga and the pixels it adds
#include "retail_retro_effect.h"

#include "IFileStream.h"
#include "bres_texture.h"
#include "filesystem.h"
#include "retail_hud.h"
#include "retail_random48.h"
#include "retail_sprite_globals.h"
#include "retail_video_rect.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Row {
    const char *scene;
    const char *line;
};
const Row originalRows[] = {
#include "retail_retro_effect_original.inc"
};

int checks = 0;
void require(bool value, const std::string &message)
{
    if (!value) throw std::runtime_error(message);
    ++checks;
}

template <class F> std::string rejection(F &&f)
{
    try {
        f();
    } catch (const std::logic_error &e) {
        return e.what();
    }
    return {};
}

class MemoryStream final : public IFileStream {
  public:
    explicit MemoryStream(std::vector<unsigned char> b) : data(std::move(b)) {}
    unsigned long long size() const override { return data.size(); }
    bool canRead() const override { return true; }
    bool canWrite() const override { return false; }
    unsigned long long read(unsigned char *out, unsigned long long n) override
    {
        const auto count = std::min<unsigned long long>(n, data.size() - at);
        std::memcpy(out, data.data() + at, static_cast<std::size_t>(count));
        at += static_cast<std::size_t>(count);
        return count;
    }
    unsigned long long write(const unsigned char *, unsigned long long) override { return 0; }
    void seek(unsigned long long p) override
    {
        at = static_cast<std::size_t>(std::min<unsigned long long>(p, data.size()));
    }
    unsigned long long tell() const override { return at; }

  private:
    std::vector<unsigned char> data;
    std::size_t at = 0;
};

// One texture file: an uncompressed 32-bit TGA of size x size, top-left origin.
struct OneTexture final : FileSystemBase {
    std::string name;
    std::vector<unsigned char> bytes;
    std::vector<std::string> opened;
    OneTexture(std::string file, int size, const std::vector<std::uint32_t> &bgra) : name(std::move(file)), bytes(18, 0)
    {
        bytes[2] = 2;
        bytes[12] = static_cast<unsigned char>(size), bytes[13] = static_cast<unsigned char>(size >> 8);
        bytes[14] = bytes[12], bytes[15] = bytes[13];
        bytes[16] = 32, bytes[17] = 0x28;
        for (int i = 0; i < size * size; ++i)
            for (int shift = 0; shift < 32; shift += 8)
                bytes.push_back(static_cast<unsigned char>(bgra[static_cast<std::size_t>(i) % bgra.size()] >> shift));
    }
    const char *getRootPath() const override { return ""; }
    const char *getResourcesPath() const override { return ""; }
    const char *getSaveFilesPath() const override { return ""; }
    void closeFile(IFileStream *&file) override
    {
        delete file;
        file = nullptr;
    }
    IFileStream *openFile(const char *) override { throw std::logic_error("FileSystemBase::openFile"); }
    IFileStream *openSavefile(const char *) override { throw std::logic_error("FileSystemBase::openSavefile"); }
    IFileStream *openResource(const char *file) override
    {
        opened.push_back(file);
        return file == name ? new MemoryStream(bytes) : nullptr;
    }
};

std::string word(std::uint32_t value)
{
    char text[9];
    std::snprintf(text, sizeof text, "%08x", value);
    return text;
}
std::uint32_t bits(float value)
{
    std::uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
std::string describe(const RetailDriver2DMaterial &m, std::uint64_t effect)
{
    std::ostringstream o;
    o << "type " << m.type << " flags " << std::hex << m.flags << std::dec << " texture "
      << (m.texture && m.texture == effect ? std::string("effect") : std::to_string(m.texture));
    return o.str();
}

// Records draw2d's calls as og695_oracle.py prints the original's.
struct Recorder final : RetailRetroEffectHost {
    std::vector<std::string> rows;
    std::vector<std::int32_t> draws;
    std::size_t drawn = 0;
    std::int32_t count = 30;
    bool visible = false, present = true;
    std::uint64_t effect = 0;
    std::int32_t widgetCount() override { return count; }
    bool widgetPresent(std::int32_t index) override { return index == 29 && present; }
    bool widgetVisible(std::int32_t index) override
    {
        require(index == 29, "draw2d reads widget 29");
        return visible;
    }
    void widgetShow(std::int32_t index) override
    {
        require(index == 29, "draw2d shows widget 29");
        rows.push_back("widget Show");
    }
    void widgetHide(std::int32_t index, bool animate) override
    {
        require(index == 29, "draw2d hides widget 29");
        rows.push_back("widget Hide " + std::to_string(animate));
    }
    std::int32_t lrand48() override
    {
        require(drawn < draws.size(), "draw2d draws lrand48 no more often than the original");
        rows.push_back("lrand48 " + std::to_string(draws[drawn]));
        return draws[drawn++];
    }
    void drawImage(const RetailDriver2DMaterial &material, const std::array<std::int32_t, 2> &p,
                   const std::array<std::int32_t, 4> &source, std::uint32_t color) override
    {
        rows.push_back("draw " + describe(material, effect));
        const std::array<std::int32_t, 4> dest{p[0], p[1], p[0] + source[2] - source[0], p[1] + source[3] - source[1]};
        for (const auto &v : retailDriver2DQuad(dest, source, 256, 256, false, {color, color, color, color}))
            rows.push_back("vertex " + word(bits(v.x)) + ' ' + word(bits(v.y)) + ' ' + word(bits(v.z)) + ' ' +
                           word(bits(v.u)) + ' ' + word(bits(v.v)) + ' ' + word(v.color));
    }
};

void original()
{
    OneTexture files("effect.tga", 256, {0xffffffffu});
    std::size_t scenes = 0;
    for (std::size_t at = 0; at < std::size(originalRows); ++scenes) {
        const std::string scene = originalRows[at].scene;
        files.opened.clear();
        std::vector<std::string> expected, materials;
        for (; at < std::size(originalRows) && scene == originalRows[at].scene; ++at) {
            const std::string line = originalRows[at].line;
            if (line.rfind("setCurrentMaterial ", 0) == 0) materials.push_back(line.substr(19));
            else if (line != "getViewPort") expected.push_back(line); // its result is unused and it changes nothing
        }
        int visible = 0, widget = 0, count = 0;
        std::istringstream in(scene);
        std::string text;
        in >> text >> visible >> text >> widget >> text >> count >> text;
        Recorder host;
        for (std::int32_t value; in >> value;) host.draws.push_back(value);
        host.visible = widget != 0;
        host.count = count;

        RetailRetroEffect effect(files);
        RetailHudElement element(0, true); // HudElement(NULL, 0, true)
        host.effect = effect.material().texture;
        require(files.opened == std::vector<std::string>{"effect.tga"}, "the constructor opens ./effect.tga once");
        host.rows = {std::string("getTexture ") + RetailRetroEffect::texturePath,
                     "constructed flags " + std::to_string(element.flags) + ' ' + describe(effect.material(), host.effect)};
        if (visible) element.show();
        effect.draw2d(element, host);
        require(host.drawn == host.draws.size(), scene + ": as many lrand48 draws as the original");
        for (std::size_t i = 0; i < std::max(host.rows.size(), expected.size()); ++i) {
            const auto mine = i < host.rows.size() ? host.rows[i] : "-", theirs = i < expected.size() ? expected[i] : "-";
            require(mine == theirs, scene + ": '" + mine + "' where the original has '" + theirs + "'");
        }
        if (visible) { // the two set2DMaterial calls
            auto own = effect.material();
            RetailDriver2DMaterial plain;
            own.normalise2D();
            plain.normalise2D();
            require(materials == std::vector<std::string>{describe(own, host.effect), describe(plain, host.effect)},
                    scene + ": the materials set2DMaterial stores");
        }
    }
    require(scenes == 8, "eight original scenes");

    // A file that does not open or decode is a NULL texture, and the visible path then refuses to draw.
    {
        OneTexture none("other.tga", 2, {0xffffffffu}), bad("effect.tga", 2, {0xffffffffu});
        bad.bytes.resize(20);
        for (auto *broken : {&none, &bad}) {
            RetailRetroEffect empty(*broken);
            require(!empty.texture() && empty.material().texture == 0 && empty.material().type == 13,
                    "a missing or broken ./effect.tga is NULL");
        }
    }
    // The film's file is not in the load order that numbers the session's texture words (HUD.md "OG-535").
    {
        RetailRetroEffect one(files);
        const auto loads = cityTextureLoads(0); // each name once, for the whole process
        require(one.texture() && std::find(loads.begin(), loads.end(), "effect.tga") == loads.end(),
                "./effect.tga takes no session texture identity");
    }

    // A MenuManager without the widget: both branches read it.
    RetailRetroEffect effect(files);
    RetailHudElement element(0, true);
    for (const bool shown : {false, true}) {
        if (shown) element.show();
        Recorder few, none;
        few.count = 29;
        none.present = false;
        for (auto *host : {&few, &none})
            require(rejection([&] { effect.draw2d(element, *host); }).find("widget 29 is NULL") != std::string::npos &&
                        host->rows.empty(),
                    "a NULL widget 29 is refused before anything is drawn");
    }
}

// The 2D material setters outside draw2d's own path.
void setters()
{
    RetailDriver2DMaterial m;
    m.flags = 0x1387;
    m.normalise2D();
    require(m.type == 0x1a && m.flags == 0x1005, "set2DMaterial: an alpha channel material becomes type 0x1a");
    m.set2DTexture(0, false);
    require(m.type == 0 && m.flags == 5, "set2DTexture(NULL, false) leaves SOLID");
    m.set2DUseVertexAlpha(true);
    require(m.type == 0x1a && m.flags == 0x805, "set2DUseVertexAlpha(true) selects type 0x1a");
    m.set2DTexture(3, false);
    require(m.type == 0x1a && m.texture == 3, "the vertex alpha keeps type 0x1a under a new texture");
    RetailDriver2DMaterial add;
    add.type = 13, add.flags = 0x1005, add.texture = 3;
    add.set2DTexture(4, true);
    require(add.type == 0x1a, "another texture ends the additive material");
}

struct Pass {
    const std::int32_t ortho = 0;
    RetailVideoDriver2D driver{ortho};
    Image frame;
    Pass(std::uint32_t width, std::uint32_t height, std::uint32_t pixel)
        : frame{width, height, std::vector<std::uint32_t>(std::size_t(width) * height, pixel)}
    {
        driver.beginScene2D(frame);
    }
    std::uint32_t at(std::uint32_t x, std::uint32_t y) const { return frame.bgra[std::size_t(y) * frame.width + x]; }
};
const std::array<std::int32_t, 4> whole{0, 0, 854, 480};

void pixels()
{
    // One colour: destination + source * alpha, each channel, clamped.
    const Image flat{2, 2, std::vector<std::uint32_t>(4, 0x80ff4020u)};
    for (const std::uint32_t before : {0xff000000u, 0xff204060u, 0xffc0f0ffu}) {
        Pass pass(569, 320, before);
        retailRetroEffectAddImage(flat, {-2, -2}, whole, 0xffffffffu, pass.driver, 0, pass.frame);
        std::uint32_t expected = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            const double source = double((0x80ff4020u >> shift) & 255u) * 128 / 255;
            expected |= std::min<std::uint32_t>(255, ((before >> shift) & 255u) + std::uint32_t(std::lround(source)))
                        << shift;
        }
        require(std::all_of(pass.frame.bgra.begin(), pass.frame.bgra.end(), [&](auto p) { return p == expected; }),
                "every pixel of the device screen gets " + word(expected));
    }
    // A transparent texel adds nothing, whatever its colour: an alpha blend would not either, but opaque black would
    // darken under one and adds nothing here.
    for (const std::uint32_t texel : {0x00ffffffu, 0xff000000u}) {
        Pass pass(569, 320, 0xff123456u);
        retailRetroEffectAddImage(Image{2, 2, std::vector<std::uint32_t>(4, texel)}, {0, 0}, whole, 0xffffffffu, pass.driver,
                                  0, pass.frame);
        require(pass.at(300, 200) == 0xff123456u, "texel " + word(texel) + " leaves the picture");
    }
    // The jitter: (1, 1) leaves the first column and row, 0 and below cover them.
    const Image white{2, 2, std::vector<std::uint32_t>(4, 0xffffffffu)};
    for (std::int32_t jitter = -2; jitter <= 1; ++jitter) {
        Pass pass(569, 320, 0xff000000u);
        retailRetroEffectAddImage(white, {jitter, jitter}, whole, 0xffffffffu, pass.driver, 0, pass.frame);
        const auto edge = jitter == 1 ? 0xff000000u : 0xffffffffu;
        require(pass.at(0, 160) == edge && pass.at(280, 0) == edge && pass.at(1, 1) == 0xffffffffu &&
                    pass.at(568, 319) == 0xffffffffu,
                "the edges at jitter " + std::to_string(jitter));
    }
    // The quad keeps 854 x 480 units: a wider or higher screen is not filled, and one texel stays one unit.
    {
        Pass pass(1280, 720, 0xff000000u);
        retailRetroEffectAddImage(white, {0, 0}, whole, 0xffffffffu, pass.driver, 0, pass.frame);
        require(pass.at(850, 476) == 0xffffffffu && pass.at(858, 100) == 0xff000000u && pass.at(100, 484) == 0xff000000u,
                "the quad ends at 854 x 480 on a 1280 x 720 screen");
    }
    {
        // Columns of 8 texels in a 16 texel texture repeat every 16 units.
        Image stripes{16, 16, std::vector<std::uint32_t>(256)};
        for (std::size_t i = 0; i < 256; ++i) stripes.bgra[i] = i % 16 < 8 ? 0xffffffffu : 0xff000000u;
        Pass pass(569, 320, 0xff000000u);
        retailRetroEffectAddImage(stripes, {0, 0}, whole, 0xffffffffu, pass.driver, 0, pass.frame);
        require(pass.at(4, 9) == 0xffffffffu && pass.at(12, 9) == 0xff000000u && pass.at(4 + 16 * 20, 9) == 0xffffffffu &&
                    pass.at(12 + 16 * 20, 9) == 0xff000000u,
                "the texture repeats one texel a unit");
        // OG-740: on the surface of 854 x 480 a unit of the 569 x 320 screen is 1.5 pixels, so the columns are 12 wide.
        Image surface{854, 480, std::vector<std::uint32_t>(854u * 480u, 0xff000000u)};
        RetailVideoDriver2D scaled(pass.ortho);
        scaled.beginScene2D(surface, {569, 320});
        retailRetroEffectAddImage(stripes, {0, 0}, whole, 0xffffffffu, scaled, 0, surface);
        scaled.endScene2D();
        const auto column = [&](std::size_t x) { return surface.bgra[13 * 854 + x]; };
        require(column(6) == 0xffffffffu && column(18) == 0xff000000u && column(30) == 0xffffffffu &&
                    column(6 + 24 * 20) == 0xffffffffu && column(18 + 24 * 20) == 0xff000000u,
                "OG-740: the film is laid out in units of the screen, not of the surface");
    }
    // The driver's world matrix is the one the draw before left (the MiniMap's last paint).
    {
        Pass pass(569, 320, 0xff000000u);
        auto moved = RetailSpriteGlobals::identity;
        moved[12] = 100;
        pass.driver.setWorldTransform(moved);
        retailRetroEffectAddImage(white, {0, 0}, whole, 0xffffffffu, pass.driver, 0, pass.frame);
        require(pass.at(95, 100) == 0xff000000u && pass.at(105, 100) == 0xffffffffu, "the current world matrix applies");
        pass.driver.endScene2D();
        require(!rejection([&] { retailRetroEffectAddImage(white, {0, 0}, whole, 0xffffffffu, pass.driver, 0, pass.frame); })
                     .empty(),
                "a draw outside beginScene2D / endScene2D throws");
    }
}

void retail(const std::filesystem::path &assets)
{
    ResourceFileSystem files(assets);
    RetailRetroEffect effect(files);
    const auto *texture = effect.texture();
    require(texture && texture->width == 256 && texture->height == 256, "./effect.tga is 256 x 256");
    Pass pass(569, 320, 0xff000000u);
    retailRetroEffectAddImage(*texture, {0, 0}, whole, 0xffffffffu, pass.driver, 0, pass.frame);
    const auto lit = std::count_if(pass.frame.bgra.begin(), pass.frame.bgra.end(), [](auto p) { return p != 0xff000000u; });
    double sum = 0;
    for (const auto p : pass.frame.bgra) sum += double(p & 255u) + double((p >> 8) & 255u) + double((p >> 16) & 255u);
    std::cout << "effect.tga adds light to " << lit << " of " << pass.frame.bgra.size() << " pixels, mean "
              << sum / (3.0 * double(pass.frame.bgra.size())) << "\n";
    require(lit > 0, "the retail film adds light");
}
} // namespace

int wmain(int argc, wchar_t **argv)
{
    try {
        original();
        setters();
        pixels();
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") retail(argv[i + 1]);
        std::cout << "RetroEffect checks passed (" << checks << ").\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
