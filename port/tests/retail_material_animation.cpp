// OG-132 material color tracks: native decode/sampling against original execution (SKY.md).
// `--dump <file>` writes the inputs and native results the original-execution oracle replays;
// `--assets <dir>` adds every retail material color track (all 359 BRES files are scanned).
#include "retail_animation.h"
#include "bres_animation.h"
#include "filesystem.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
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

// The BRES load address the oracle uses; only relocated base words depend on it.
constexpr std::uint32_t oracleLoadAddress = 0x0a000000u;

void putMaterial(Words& w, const RetailMaterialState& m)
{
    for (auto v : {m.vertexColorControl, m.flags, m.ambient, m.emissive, m.specular, m.diffuse, m.dirtyFlags})
        w.push_back(v);
}

// Sample times: every millisecond from 40 before the first key to 40 after the last, then
// the int32 extremes. Each sample: interpolated apply on the running material (its value and
// material words) and the key-only apply value on a scratch material.
Words sampleTimes(const CityColorAnimationTrack& track)
{
    Words times;
    for (int64_t t = int64_t(track.keys.front().timeMs) - 40; t <= int64_t(track.keys.back().timeMs) + 40; ++t)
        times.push_back(static_cast<std::uint32_t>(static_cast<std::int32_t>(t)));
    for (std::int32_t t : {std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max(), -1})
        times.push_back(static_cast<std::uint32_t>(t));
    return times;
}

// CAnimationTrack::applyValue(time, material, interpolate) as RetailColladaAnimator::applyAt does it: the sample goes to the
// material's current colour. The animator itself on a scene's material: tests/retail_collada_animator.cpp.
RetailColorTrackSample apply(RetailMaterialState& material, const CityColorAnimationTrack& track, std::int32_t time,
                             std::uint32_t baseWord)
{
    const auto sample = sampleRetailColorTrack(track, time, true, baseWord);
    material.setColor(sample.color, 0);
    return sample;
}

Words run(const CityColorAnimationTrack& track, const Words& times, bool vertexColors, std::uint32_t baseWord)
{
    Words out;
    RetailMaterialState material;
    if (!vertexColors) material.setFlag(4, false);
    for (auto bits : times) {
        std::int32_t time;
        std::memcpy(&time, &bits, 4);
        const auto sample = apply(material, track, time, baseWord);
        out.push_back(sample.color);
        putMaterial(out, material);
        out.push_back(sampleRetailColorTrack(track, time, false, baseWord).color);
    }
    return out;
}

const std::map<std::string, std::uint64_t> originalFixtures{
#include "retail_material_animation_fixtures.inc"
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

struct Lcg {
    std::uint64_t state = 0x132c010aull;
    std::uint32_t next()
    {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::uint32_t>(state >> 33);
    }
};

void dumpTrack(std::ostream& o, const CityColorAnimationTrack& t)
{
    o << "{\"property\":" << t.property << ",\"selector\":" << t.interpolationSelector << ",\"base\":" << t.baseWord
      << ",\"times\":";
    Words times, values;
    for (const auto& k : t.keys) {
        times.push_back(static_cast<std::uint32_t>(k.timeMs));
        for (int c = 0; c < (t.property == 21 ? 4 : 1); ++c) values.push_back(k.value[c]);
    }
    writeWords(o, times);
    o << ",\"values\":";
    writeWords(o, values);
    o << "}";
}

void synthetic(std::ostream* dump, size_t& checked)
{
    Lcg random;
    std::vector<CityColorAnimationTrack> tracks;
    for (std::uint32_t property = 21; property <= 25; ++property)
        for (int variant = 0; variant < 4; ++variant) {
            CityColorAnimationTrack t{0, "synthetic", "fx", property, variant == 3 ? 0u : 1u, random.next(), false, {}};
            std::int32_t time = variant == 1 ? -200 : 0;
            const int keys = variant == 2 ? 1 : 3 + int(random.next() % 6);
            for (int k = 0; k < keys; ++k) {
                CityColorAnimationKey key{time, {}};
                for (auto& b : key.value) b = static_cast<std::uint8_t>(random.next());
                if (k == 1) key.value = t.keys.back().value;                       // repeated value
                t.keys.push_back(key);
                time += (variant == 1 && k == 2) ? 0 : 7 + int(random.next() % 90); // equal adjacent times
            }
            tracks.push_back(std::move(t));
        }
    Words all;
    if (dump) *dump << "\"synthetic\":{\"tracks\":[";
    for (size_t i = 0; i < tracks.size(); ++i) {
        const auto times = sampleTimes(tracks[i]);
        for (bool vertexColors : {true, false}) {
            const auto words = run(tracks[i], times, vertexColors, tracks[i].baseWord);
            all.insert(all.end(), words.begin(), words.end());
        }
        if (dump) {
            if (i) *dump << ",";
            dumpTrack(*dump, tracks[i]);
        }
    }
    if (dump) {
        *dump << "],\"out\":";
        writeWords(*dump, all);
        *dump << "},";
    }
    checkFixture("syntheticColor", all, checked);
}

// OG-376: the original never validates the key order. Unsorted, equal and wrapping key arrays,
// sampled over explicit times: per time the interpolated apply (color + material words), the key-only
// value, and the key the int& overload applyValue 0x28da89 stores (with its color on a fresh material).
void unsorted(std::ostream* dump, size_t& checked)
{
    constexpr auto lo = std::numeric_limits<std::int32_t>::min(), hi = std::numeric_limits<std::int32_t>::max();
    const std::vector<std::vector<std::int32_t>> domains{
        {50, 10, 30, 30, 0, 80},      // decreasing and equal
        {0, 20, 20, 20, 40},          // a run of equal times
        {100, 90, 80, 70},            // strictly decreasing
        {hi, lo, 0, -5},              // wrapping differences
        {0, 0},                       // two equal keys
        {30, 30, 30, 10, 60, 5, 5},   // equal head, decreasing tail
    };
    Words times;
    for (std::int32_t t = -60; t <= 160; ++t) times.push_back(static_cast<std::uint32_t>(t));
    for (std::int32_t t : {lo, lo + 1, hi - 1, hi}) times.push_back(static_cast<std::uint32_t>(t));
    Lcg random;
    random.state = 0x0376u;
    std::vector<CityColorAnimationTrack> tracks;
    for (std::uint32_t property = 21; property <= 25; ++property)
        for (const auto& domain : domains)
            for (std::uint32_t selector : {1u, 0u}) {
                CityColorAnimationTrack t{0, "unsorted", "fx", property, selector, random.next(), false, {}};
                for (auto time : domain) {
                    CityColorAnimationKey key{time, {}};
                    for (auto& b : key.value) b = static_cast<std::uint8_t>(random.next());
                    t.keys.push_back(key);
                }
                tracks.push_back(std::move(t));
            }
    Words all;
    if (dump) *dump << "\"unsorted\":{\"times\":";
    if (dump) writeWords(*dump, times);
    if (dump) *dump << ",\"tracks\":[";
    for (size_t i = 0; i < tracks.size(); ++i) {
        for (bool vertexColors : {true, false}) {
            const auto words = run(tracks[i], times, vertexColors, tracks[i].baseWord);
            all.insert(all.end(), words.begin(), words.end());
        }
        for (auto bits : times) {
            std::int32_t time;
            std::memcpy(&time, &bits, 4);
            const auto sample = sampleRetailColorTrack(tracks[i], time, true, tracks[i].baseWord);
            all.push_back(static_cast<std::uint32_t>(sample.key));
            all.push_back(sample.color);
        }
        if (dump) {
            if (i) *dump << ",";
            dumpTrack(*dump, tracks[i]);
        }
    }
    if (dump) {
        *dump << "],\"out\":";
        writeWords(*dump, all);
        *dump << "},";
    }
    // Hand-checked against the search 0x28dc88..0x28dcac and the clamps 0x28dd0c / 0x28dd1a.
    CityColorAnimationTrack t{0, "u", "fx", 25, 1, 0, false, {{0, {10}}, {20, {20}}, {20, {30}}, {40, {40}}}};
    auto s = sampleRetailColorTrack(t, 20, true, 0);
    require(!s.interpolated && s.key == 2 && s.color >> 24 == 30, "equal times: the later key exact");
    t.keys = {{0, {10}}, {0, {50}}};
    s = sampleRetailColorTrack(t, -5, true, 0);
    require(s.interpolated && s.key == 0 && s.amount == 0 && s.color >> 24 == 10,
            "equal times: bracket key 0 / key 1 is -5 / 0 = -inf, clamped to 0");
    t.keys = {{hi, {10}}, {hi, {50}}};
    s = sampleRetailColorTrack(t, -10, true, 0);
    require(s.interpolated && s.key == 0 && s.amount == 1 && s.color >> 24 == 50,
            "equal times: the wrapped dividend is positive, +inf clamped to 1");
    t.keys = {{100, {1}}, {90, {2}}, {80, {3}}, {70, {4}}};
    s = sampleRetailColorTrack(t, 95, true, 0);
    require(s.key == 3 && !s.interpolated && s.color >> 24 == 4,
            "decreasing: 95 is not below key 2 or key 3, so the search ends on the last key");
    s = sampleRetailColorTrack(t, 75, true, 0);
    require(s.key == 0 && s.interpolated && s.amount == 1 && s.color >> 24 == 2,
            "decreasing: 75 is below key 2 and key 1, bracket key 0 / key 1 is -25 / -10 = 2.5, clamped to 1");
    checkFixture("unsortedColor", all, checked);
}

void retail(const std::filesystem::path& assets, std::ostream* dump, size_t& checked)
{
    ResourceFileSystem files(assets);
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(assets))
        if (entry.path().extension() == ".bdae") paths.push_back(entry.path().filename());
    std::sort(paths.begin(), paths.end());
    Words all;
    size_t scenes = 0, trackCount = 0, samples = 0;
    std::map<std::uint32_t, size_t> properties;
    if (dump) *dump << "\"retail\":{\"files\":[";
    bool firstFile = true;
    for (const auto& path : paths) {
        const auto scene = loadCityScene(files, path.string());
        ++scenes;
        const auto tracks = readCityColorAnimationTracks(scene);
        if (tracks.empty()) continue;
        if (dump) {
            *dump << (firstFile ? "" : ",") << "{\"path\":\"" << path.string() << "\",\"tracks\":[";
            firstFile = false;
        }
        for (size_t i = 0; i < tracks.size(); ++i) {
            const auto& track = tracks[i];
            ++trackCount;
            ++properties[track.property];
            std::cout << path.string() << " #" << track.sourceIndex << " " << track.sourceUid << " -> " << track.target
                      << " property " << track.property << " keys " << track.keys.size() << " base "
                      << (track.baseRelocated ? "relocated " : "") << std::hex << track.baseWord << std::dec << "\n";
            for (const auto& [name, material] : scene.materials)
                std::cout << "  material " << name << " mode " << int(material.mode) << " word0 " << material.state.vertexColorControl
                          << " flags40 0x" << std::hex << material.state.flags << " current 0x" << material.state.diffuse << std::dec
                          << " stream selected when present " << material.state.usesVertexColors(true) << "\n";
            const auto times = sampleTimes(track);
            samples += times.size();
            const auto base = retailColorTrackBaseWord(track, oracleLoadAddress);
            for (bool vertexColors : {true, false}) {
                const auto words = run(track, times, vertexColors, base);
                all.insert(all.end(), words.begin(), words.end());
            }
            if (dump) *dump << (i ? "," : "") << "{\"source\":" << track.sourceIndex << ",\"times\":" << times.size() << "}";
        }
        if (dump) *dump << "]}";
    }
    if (dump) {
        *dump << "],\"out\":";
        writeWords(*dump, all);
        *dump << "},";
    }
    std::cout << scenes << " scenes, " << trackCount << " material color tracks (";
    for (const auto& [property, count] : properties) std::cout << " property " << property << ": " << count;
    std::cout << " ), " << samples << " sample times\n";
    require(scenes == 359 && trackCount == 7 && properties[21] == 2 && properties[25] == 5,
            "retail color track inventory");
    checkFixture("retailColor", all, checked);
}

void contracts()
{
    // A two-key alpha track from car_light_00.bdae's shape: base word bytes survive, the alpha
    // byte truncates float(a0) + t * float(a1 - a0).
    CityColorAnimationTrack t{0, "u", "fx", 25, 1, 0x11223344u, false, {{0, {0}}, {33, {0x1a}}}};
    auto s = sampleRetailColorTrack(t, 16, true, t.baseWord);
    require(s.interpolated && s.color == ((0x11223344u & 0x00ffffffu) | (12u << 24)), "alpha component truncation");
    s = sampleRetailColorTrack(t, 33, true, t.baseWord);
    require(!s.interpolated && s.key == 1 && s.color >> 24 == 0x1a, "exact key");
    s = sampleRetailColorTrack(t, -5, true, t.baseWord);
    require(s.interpolated && s.amount == 0 && s.color >> 24 == 0, "before the first key clamps to 0");
    t.property = 21;
    t.keys = {{0, {0, 10, 20, 255}}, {10, {255, 20, 10, 0}}};
    s = sampleRetailColorTrack(t, 5, true, 0);
    require(s.color == (0x7fu | 15u << 8 | 15u << 16 | 127u << 24), "SColor::getInterpolated bytes");
    RetailMaterialState m;
    apply(m, t, 10, 0);
    require(m.diffuse == 0x000a14ffu && (m.dirtyFlags & 8), "current-color application");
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
        synthetic(dump, checked);
        unsorted(dump, checked);
        if (!assets.empty()) retail(assets, dump, checked);
        if (dump) dumpFile << "\"end\":0}\n";
        std::cout << "Original material animation fixtures checked " << checked << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
