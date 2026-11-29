// OG-132 sky box and sun: native contracts and original-execution fixtures (SKY.md).
// `--dump <file>` writes the inputs and native results the original-execution oracle
// replays; `--assets <dir>` adds the retail sun anchor (santa_monica.bdae sun_dummy-node).
#include "retail_sky.h"
#include "filesystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}
std::uint32_t bits(float value)
{
    std::uint32_t out;
    std::memcpy(&out, &value, 4);
    return out;
}
std::uint64_t fnv(std::uint64_t hash, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i) {
        hash ^= (value >> (8 * i)) & 0xffu;
        hash *= 1099511628211ull;
    }
    return hash;
}
using Words = std::vector<std::uint32_t>;
std::uint64_t digest(const Words& w)
{
    auto h = fnv(14695981039346656037ull, static_cast<std::uint32_t>(w.size()));
    for (auto v : w) h = fnv(h, v);
    return h;
}
void writeWords(std::ostream& o, const Words& w)
{
    o << "[";
    for (size_t i = 0; i < w.size(); ++i) o << (i ? "," : "") << w[i];
    o << "]";
}
void put(Words& w, float v) { w.push_back(bits(v)); }
template<size_t N> void put(Words& w, const std::array<float, N>& values)
{
    for (float v : values) put(w, v);
}
void putMaterial(Words& w, const RetailBillboardMaterial& m)
{
    w.push_back(m.state.vertexColorControl);
    w.push_back(m.type);
    for (auto t : m.textures) w.push_back(static_cast<std::uint32_t>(t));
    for (auto v : {m.state.flags, m.state.ambient, m.state.emissive, m.state.specular, m.state.diffuse, m.state.dirtyFlags})
        w.push_back(v);
}
void putVertex(Words& w, const RetailBillboardVertex& v)
{
    put(w, v.position);
    put(w, v.normal);
    w.push_back(v.color);
    put(w, v.texture);
}

struct Lcg {
    std::uint64_t state = 0x132132132ull;
    std::uint32_t next()
    {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::uint32_t>(state >> 33);
    }
    float range(float low, float high) { return low + (high - low) * float(next() % 100000) / 100000.f; }
};

// State words in original object order: box, indices, vertices, band colors, sky material,
// texture fields, then the sun billboard (size, box, material, vertices, relative position,
// visibility, absolute matrix).
void putState(Words& w, const RetailSkyBox& sky, const RetailSkyTextureState& texture)
{
    for (const auto& corner : sky.boundingBox()) put(w, corner);
    for (auto index : sky.indices()) w.push_back(index);
    for (const auto& vertex : sky.vertices()) putVertex(w, vertex);
    for (auto color : sky.colors()) w.push_back(color);
    putMaterial(w, sky.material());
    w.push_back(texture.parameter38);
    w.push_back(texture.parameter39);
    w.push_back(texture.dirty);
    const auto& sun = sky.sun();
    put(w, sun.size());
    for (const auto& corner : sun.boundingBox()) put(w, corner);
    putMaterial(w, sun.material());
    for (const auto& vertex : sun.vertices()) putVertex(w, vertex);
    put(w, sky.sunPosition());
    w.push_back(sky.sunVisible() ? 1 : 0);
    put(w, sky.sunAbsolute());
}

struct SkyCase {
    RetailBillboardPoint anchor{};
    Words ops; // 1 setSkyColor(b), 2 setMaterialTexture(0, id), 3 render(45 words)
};

void addRender(SkyCase& c, bool cameraAndDriver, const RetailSceneMatrix& absolute, const RetailBillboardPoint& camera,
               const RetailBillboardPoint& target, const RetailBillboardPoint& up, const RetailSceneMatrix& cameraAbsolute,
               const RetailBillboardPoint& anchor)
{
    c.ops.push_back(3);
    c.ops.push_back(cameraAndDriver ? 1 : 0);
    put(c.ops, absolute);
    put(c.ops, camera);
    put(c.ops, target);
    put(c.ops, up);
    put(c.ops, cameraAbsolute);
    put(c.ops, anchor);
}

float fromBits(std::uint32_t value)
{
    float out;
    std::memcpy(&out, &value, 4);
    return out;
}

Words run(const SkyCase& c)
{
    Words out;
    RetailSkyTextureState texture;
    RetailSkyBox sky(1, texture, 2, c.anchor);
    putState(out, sky, texture);
    for (size_t i = 0; i < c.ops.size();) {
        const auto op = c.ops[i++];
        if (op == 1) sky.setSkyColor(c.ops[i++] != 0);
        else if (op == 2) sky.setMaterialTexture(0, c.ops[i++]);
        else if (op == 3) {
            RetailSkyBox::RenderInput in;
            in.cameraAndDriver = c.ops[i++] != 0;
            const auto read = [&](auto& values) { for (auto& v : values) v = fromBits(c.ops[i++]); };
            read(in.absolute);
            read(in.cameraPosition);
            read(in.cameraTarget);
            read(in.cameraUp);
            read(in.cameraAbsolute);
            read(in.anchorPosition);
            const auto result = sky.render(in);
            out.push_back(result.ran ? 1 : 0);
            if (result.ran) put(out, result.world);
        } else throw std::runtime_error("sky op");
        putState(out, sky, texture);
    }
    return out;
}

RetailSceneMatrix translation(const RetailBillboardPoint& p)
{
    auto m = retailSceneIdentity;
    for (size_t i = 0; i < 3; ++i) m[12 + i] = p[i];
    return m;
}

std::vector<SkyCase> corpus(Lcg& random, const std::vector<RetailBillboardPoint>& anchors)
{
    std::vector<SkyCase> cases;
    const auto point = [&](float scale) { return RetailBillboardPoint{random.range(-scale, scale), random.range(-scale, scale), random.range(-scale, scale)}; };
    const auto matrix = [&] {
        RetailSceneMatrix m{};
        for (size_t i = 0; i < 12; ++i) m[i] = random.range(-1.5f, 1.5f);
        for (size_t i = 12; i < 15; ++i) m[i] = random.range(-5000, 5000);
        m[15] = 1;
        return m;
    };
    for (size_t k = 0; k < anchors.size() + 10; ++k) {
        SkyCase c;
        c.anchor = k < anchors.size() ? anchors[k] : k == anchors.size() ? RetailBillboardPoint{0, 0, 0} : point(20000);
        const auto camera = point(8000);
        const auto target = RetailBillboardPoint{camera[0] + random.range(-900, 900), camera[1] + random.range(-900, 900),
                                                 camera[2] + random.range(-300, 300)};
        // Production: the GS3DStuff absolute matrix and a parentless camera at its position.
        addRender(c, true, retailSkyBoxRelative(), camera, target, {0, 0, 1}, translation(camera), c.anchor);
        c.ops.insert(c.ops.end(), {1, 1});
        addRender(c, true, retailSkyBoxRelative(), point(8000), point(8000), {0, 0, 1}, translation(camera), point(3000));
        c.ops.insert(c.ops.end(), {2, 0, 1, 0, 2, 1});
        addRender(c, k % 3 != 0, matrix(), point(8000), point(8000), point(1), matrix(), point(500));
        if (k % 2) c.ops.insert(c.ops.end(), {1, 1, 1, 0, 1, 0});
        addRender(c, true, retailSkyBoxRelative(), camera, camera, {0, 0, 1}, translation(camera), c.anchor); // zero view
        cases.push_back(std::move(c));
    }
    return cases;
}

const std::map<std::string, std::uint64_t> originalFixtures{
#include "retail_sky_fixtures.inc"
};
bool recording = false;

void checkFixture(const std::string& name, const Words& words, size_t& checked)
{
    if (recording) {
        std::cout << "native digest " << name << " " << std::hex << digest(words) << std::dec << " (" << words.size() << " words)\n";
        return;
    }
    const auto found = originalFixtures.find(name);
    require(found != originalFixtures.end(), "missing original fixture " + name);
    std::ostringstream text;
    text << std::hex << digest(words);
    require(found->second == digest(words), "original-execution fixture mismatch for " + name + " (native " + text.str() + ")");
    ++checked;
}

void corpusFixture(const std::string& name, const std::vector<SkyCase>& cases, std::ostream* dump, size_t& checked)
{
    Words all;
    for (const auto& c : cases) {
        const auto words = run(c);
        all.insert(all.end(), words.begin(), words.end());
    }
    if (dump) {
        *dump << "\"" << name << "\":{\"cases\":[";
        for (size_t i = 0; i < cases.size(); ++i) {
            Words anchor;
            put(anchor, cases[i].anchor);
            *dump << (i ? "," : "") << "{\"anchor\":";
            writeWords(*dump, anchor);
            *dump << ",\"ops\":";
            writeWords(*dump, cases[i].ops);
            *dump << "}";
        }
        *dump << "],\"out\":";
        writeWords(*dump, all);
        *dump << "},";
    }
    checkFixture(name, all, checked);
}

void contracts()
{
    RetailSkyTextureState texture;
    RetailSkyBox sky(7, texture, 0, {0, 0, 1});
    require(texture.parameter38 == 1 && texture.parameter39 == 1 && texture.dirty == 12, "sky texture fields");
    require(sky.material().type == 28 && sky.material().textures[0] == 7, "sky material type/texture");
    require(sky.colors()[0] == 0x96ffeb32u && sky.colors()[3] == 0xffe1b88cu, "ctor band colors");
    require(sky.vertices()[8].position[1] == 261.25f && sky.vertices()[16].position[1] == 1306.25f, "ctor band heights");
    std::uint16_t highest = 0;
    for (auto index : sky.indices()) highest = std::max(highest, index);
    require(highest == 43, "the 84 indices reference vertices 0..43 only");
    require(sky.sunPosition() == RetailBillboardPoint{0, 0, 1000}, "sun direction * 1000");
    sky.setSkyColor(true);
    require(sky.colors()[0] == 0xff37525fu && sky.vertices()[8].position[1] == 783.75f &&
            sky.vertices()[16].position[1] == 2090.f, "setSkyColor(true)");
    sky.setSkyColor(false);
    require(sky.colors()[3] == 0xffffffffu && sky.colors()[1] == 0xfffff2a0u, "setSkyColor(false)");
    const auto glow = retailCreateSunGlow(3, {0, 2, 0});
    require(glow.billboard.size()[0] == 2048 && glow.billboard.material().type == 13 && glow.position[1] == 1000 &&
            glow.renderingLayer == -1 && glow.visible, "sun glow configuration");
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    try {
        std::filesystem::path assets, dumpPath;
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
            if (std::wstring(argv[i]) == L"--dump") dumpPath = argv[i + 1];
        }
        std::ofstream dumpFile;
        std::ostream* dump = nullptr;
        if (!dumpPath.empty()) {
            dumpFile.open(dumpPath);
            dump = &dumpFile;
            recording = true;
            dumpFile << "{";
        }
        contracts();
        size_t checked = 0;
        Lcg random;
        corpusFixture("sky", corpus(random, {{0.3f, -0.5f, 0.8f}, {-1200, 3400, 2500}}), dump, checked);
        {
            Words relative;
            put(relative, retailSkyBoxRelative());
            if (dump) { *dump << "\"skyRelative\":"; writeWords(*dump, relative); *dump << ","; }
            checkFixture("skyRelative", relative, checked);
        }
        if (!assets.empty()) {
            ResourceFileSystem files(assets);
            const auto scene = loadCityScene(files, "santa_monica.bdae");
            const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                                           [](const CityNode& n) { return n.name == retailSunNodeUid; });
            require(node != scene.nodes.end(), "santa_monica.bdae has no sun_dummy-node");
            std::cout << "sun_dummy-node position " << node->translation[0] << ' ' << node->translation[1] << ' '
                      << node->translation[2] << "\n";
            const auto lite = loadCityScene(files, "santa_monica_lite.bdae");
            const auto liteNode = std::find_if(lite.nodes.begin(), lite.nodes.end(),
                                               [](const CityNode& n) { return n.name == retailSunNodeUid; });
            require(liteNode != lite.nodes.end() && liteNode->translation == node->translation,
                    "santa_monica_lite.bdae sun_dummy-node differs");
            Lcg retailRandom{0x5a5a5a5aull};
            corpusFixture("retailSky", corpus(retailRandom, {node->translation}), dump, checked);
        }
        if (dump) dumpFile << "\"end\":0}\n";
        std::cout << "Original sky fixtures checked " << checked << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
