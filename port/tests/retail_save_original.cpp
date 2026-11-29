// OG-127: the original SaveGame/Persistence/Preferences port against original execution.
// retail_save_oracle.inc holds digests of the original ARM code run under unicorn over the same
// scripted states (port/build/reviews/OG-127/tools/og127_cases.py); the generator below mirrors
// that script draw for draw.
#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_save.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleSample { int32_t seed, written, length; uint64_t hash; };
struct OracleLoad { int32_t seed, kind, outcome, result, tokens; uint64_t hash; };
struct OracleSeek { int32_t seed, target, outcome, result, position; };
struct OracleFixture { int32_t index, outcome, result, tokens; uint64_t hash; };
struct OraclePreferenceLoad { int32_t seed, kind, outcome, result, tokens; uint64_t hash; int32_t orientation; };
struct OraclePreferenceFixture { int32_t index, outcome, result, tokens; uint64_t hash; int32_t orientation; };
#include "retail_save_oracle.inc"

enum Outcome { finished = 0, nonterminating = 1, negativeStat = 2, hugeString = 3 };

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error(message); }

uint64_t fnv(const uint8_t* data, size_t size, uint64_t hash = 0xcbf29ce484222325ull)
{
    for (size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 0x100000001b3ull;
    }
    return hash;
}

uint32_t bits(float value)
{
    uint32_t word;
    std::memcpy(&word, &value, sizeof word);
    return word;
}

float fromBits(uint32_t word)
{
    float value;
    std::memcpy(&value, &word, sizeof value);
    return value;
}

class Lcg {
public:
    explicit Lcg(uint32_t seed) : x(seed) {}
    uint32_t next() { return x = x * 1664525u + 1013904223u; }
    int32_t below(uint32_t n) { return static_cast<int32_t>((next() >> 16) % n); }
    int32_t wide()
    {
        const auto v = next();
        if (v & 0x40000000u) {
            int32_t value;
            std::memcpy(&value, &v, sizeof value);
            return value;
        }
        return static_cast<int32_t>((v >> 8) % 1000);
    }

private:
    uint32_t x;
};

struct ScriptedScript { bool exists, parent; int32_t state, context; };
struct ScriptedState {
    bool loaded = true;
    std::vector<ScriptedScript> scripts;
    int32_t cash = 0;
    std::array<std::array<int32_t, 7>, 2> ammo{};
    std::array<std::array<RetailSaveWeaponState, 10>, 2> weapons{};
    std::array<int32_t, 2> armor{};
    std::array<uint32_t, 3> position{};
    std::map<int32_t, bool> flags;
    std::vector<int32_t> stats;
    int32_t context = 0, weaponLimit = 0;
    uint8_t flag383 = 0;
    std::vector<uint32_t> achievements;
};

ScriptedState generateState(uint32_t seed)
{
    Lcg r(seed);
    ScriptedState st;
    st.loaded = r.below(10) != 0;
    const auto scripts = r.below(48);
    for (int32_t i = 0; i < scripts; ++i) {
        ScriptedScript script;
        script.exists = r.below(5) != 0;
        script.parent = r.below(4) == 0;
        script.state = r.below(4);
        script.context = r.below(3) - 1;
        st.scripts.push_back(script);
    }
    st.cash = r.wide();
    for (auto& row : st.ammo)
        for (auto& value : row) value = r.wide();
    for (auto& row : st.weapons)
        for (auto& weapon : row) {
            weapon.locked = r.below(2) != 0;
            weapon.clip = r.wide();
            weapon.clipSize = r.wide();
        }
    st.armor = {r.wide(), r.wide()};
    for (auto& word : st.position) word = r.next();
    for (const auto flag : retailSaveFlags) st.flags[static_cast<int32_t>(flag)] = r.below(2) != 0;
    const auto stats = r.below(64);
    for (int32_t i = 0; i < stats; ++i) st.stats.push_back(r.wide());
    st.context = r.below(2);
    st.weaponLimit = r.wide();
    st.flag383 = static_cast<uint8_t>(r.below(2));
    const auto achievements = r.below(64);
    for (int32_t i = 0; i < achievements; ++i) {
        const auto word = r.next() & ~2u;
        st.achievements.push_back(word | (static_cast<uint32_t>(r.below(2)) << 1));
    }
    return st;
}

class ScriptedSource final : public RetailSaveSource {
public:
    explicit ScriptedSource(const ScriptedState& st) : st(st) {}
    bool gameLoaded() override { return st.loaded; }
    int32_t scriptCount() override { return static_cast<int32_t>(st.scripts.size()); }
    std::optional<int32_t> savedScript(int32_t id) override
    {
        const auto& script = st.scripts.at(id);
        if (!script.exists || script.parent || script.state == 0) return std::nullopt;
        return script.context;
    }
    int32_t cash() override { return st.cash; }
    int32_t ammo(int32_t type, int32_t context) override { return st.ammo.at(context).at(type); }
    RetailSaveWeaponState weapon(int32_t id, int32_t context) override { return st.weapons.at(context).at(id); }
    int32_t contextArmor(int32_t context) override { return st.armor.at(context); }
    SavePosition position() override
    {
        return {fromBits(st.position[0]), fromBits(st.position[1]), fromBits(st.position[2])};
    }
    bool flag(RetailSaveFlag flag) override { return st.flags.at(static_cast<int32_t>(flag)); }
    int32_t statCount() override { return static_cast<int32_t>(st.stats.size()); }
    int32_t stat(int32_t id) override { return st.stats.at(id); }
    int32_t achievementCount() override { return static_cast<int32_t>(st.achievements.size()); }
    bool achievementCompleted(int32_t id) override { return (st.achievements.at(id) >> 1) & 1; }
    int32_t context() override { return st.context; }
    int32_t weaponLimit() override { return st.weaponLimit; }
    uint8_t playerFlag383() override { return st.flag383; }

private:
    const ScriptedState& st;
};

bool scriptExists(int32_t id)
{
    return (((static_cast<uint32_t>(id) * 2654435761u) >> 16) & 3) != 0;
}

struct LoadConfig { bool loaded; int32_t statCount, pending; };

// Records LoadAndApply's callees as the oracle's tokens.
class RecordingTarget final : public RetailSaveTarget {
public:
    explicit RecordingTarget(LoadConfig config) : config(config) {}
    std::vector<std::vector<int32_t>> tokens;
    bool gameLoaded() override { return config.loaded; }
    void resetGame() override { t({1}); }
    void lockAllWeapons() override { t({2}); }
    bool findScript(int32_t id) override
    {
        t({3, id});
        return scriptExists(id);
    }
    void completeScript(int32_t id, int32_t context) override { t({4, id, context}); }
    void setCash(int32_t cash) override { t({5, cash}); }
    void restoreWeapon(int32_t id, int32_t context, int32_t clip, int32_t clipSize, bool unlock) override
    {
        t({6, id, context});
        t({7, clip});
        t({8, clipSize});
        if (unlock) t({9});
    }
    void setAmmo(int32_t type, int32_t count, int32_t context) override { t({10, type, count, context}); }
    void respawnAt(const SavePosition& p) override
    {
        t({11, int32_t(bits(p[0])), int32_t(bits(p[1])), int32_t(bits(p[2]))});
        t({12});
    }
    void setFlag(RetailSaveFlag flag, bool value) override
    {
        // The oracle reports the last of consecutive stores to one global.
        const auto block = static_cast<int32_t>(flag);
        if (!tokens.empty() && tokens.back().size() == 3 && tokens.back()[0] == 19 && tokens.back()[1] == block)
            tokens.pop_back();
        t({19, block, int32_t{value}});
    }
    int32_t statCount() override { return config.statCount; }
    void setStat(int32_t id, int32_t value) override { t({13, id, value}); }
    void completeAchievement(int32_t id) override { t({14, id}); }
    void switchContext(int32_t context) override { t({15, context}); }
    void limitToWeapon(int32_t id) override { t({16, id}); }
    void setPlayerFlag383() override { t({17, 1}); }
    void setActiveContextArmor(int32_t value) override
    {
        if (!tokens.empty() && tokens.back().size() == 3 && tokens.back()[0] == 18 && tokens.back()[1] == 0)
            tokens.pop_back();
        t({18, 0, value});   // the oracle's player context is 0
    }
    bool hasNewCompletedAchievements() override
    {
        t({20});
        return config.pending > 0;
    }
    void popCompletedAchievement() override
    {
        --config.pending;
        t({21});
    }

private:
    void t(std::vector<int32_t> token) { tokens.push_back(std::move(token)); }
    LoadConfig config;
};

std::pair<int32_t, uint64_t> digest(const std::vector<std::vector<int32_t>>& tokens)
{
    std::vector<uint8_t> bytes;
    int32_t count = 0;
    for (const auto& token : tokens)
        for (const auto value : token) {
            const auto word = static_cast<uint32_t>(value);
            for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<uint8_t>(word >> (8 * i)));
            ++count;
        }
    return {count, fnv(bytes.data(), bytes.size())};
}

Outcome classify(const RetailSaveError& error)
{
    const std::string text = error.what();
    if (text.find("does not terminate") != std::string::npos) return nonterminating;
    if (text.find("precedes s_stats") != std::string::npos) return negativeStat;
    if (text.find("string length") != std::string::npos) return hugeString;
    fail("Unexpected save error: " + text);
}

struct LoadRun { int32_t outcome, result; std::pair<int32_t, uint64_t> digest; };

// FileStream(name, 1) is token 90 and FileStream::Close token 91, as in the oracle.
LoadRun runLoad(const SaveBytes* file, LoadConfig config)
{
    RecordingTarget target(config);
    target.tokens.push_back({90, 1});
    if (!file) return {finished, 0, digest(target.tokens)};
    try {
        const bool result = retailLoadAndApply(*file, target);
        target.tokens.push_back({91});
        return {finished, int32_t{result}, digest(target.tokens)};
    } catch (const RetailSaveError& error) {
        return {classify(error), 0, digest(target.tokens)};
    }
}

std::vector<size_t> blockOffsets(const SaveBytes& data)
{
    std::vector<size_t> out;
    size_t p = 0;
    while (p + 8 <= data.size()) {
        int32_t size;
        std::memcpy(&size, data.data() + p + 4, 4);
        out.push_back(p);
        p += 8 + static_cast<size_t>(size);
    }
    return out;
}

void putInt(SaveBytes& data, size_t at, int32_t value) { std::memcpy(data.data() + at, &value, 4); }

// og127_cases.py mutate().
std::pair<SaveBytes, LoadConfig> mutate(const SaveBytes& data, uint32_t seed, int32_t kind)
{
    Lcg m(seed ^ 0x5a5a5a5au);
    LoadConfig config{kind != 5, 0, 0};
    config.statCount = m.below(70);
    config.pending = m.below(4);
    auto d = data;
    const auto heads = blockOffsets(data);
    if (kind == 1) {
        d.resize(1 + static_cast<size_t>(m.below(static_cast<uint32_t>(d.size() - 1))));
    } else if (kind == 2) {
        const auto k = heads[m.below(static_cast<uint32_t>(heads.size()))];
        putInt(d, k + 4, m.wide());
    } else if (kind == 3) {
        const auto count = m.below(7) + 1;
        for (int32_t i = 0; i < count; ++i) d.push_back(static_cast<uint8_t>(m.next() >> 24));
    } else if (kind == 4) {
        const auto k = heads[m.below(static_cast<uint32_t>(heads.size()))];
        putInt(d, k, m.below(29) - 3);
    }
    return {d, config};
}

SaveBytes hex(const char* text)
{
    SaveBytes out;
    for (size_t i = 0; text[i]; i += 2) out.push_back(static_cast<uint8_t>(std::stoi(std::string(text + i, 2), nullptr, 16)));
    return out;
}

struct HandCase { const char* bytes; bool valid, loaded; int32_t statCount, pending; };
const HandCase handCases[] = {
    {"", true, true, 10, 1},
    {"", false, true, 10, 0},
    {"05000000070000000300000061626305000000040000000000000001000000040000000700000014000000", true, true, 4, 0},
    {"0500000004000000ffffffff0100000004000000070000", true, true, 4, 0},
    {"0500000008000000f0ffff7f01020304", true, true, 4, 0},
    {"110000000800000000000000fa0000000c000000040000000100000011000000080000000100000"
     "0fbffffff0e000000040000000000000001020304ff", true, true, 4, 2},
    {"14000000040000000100000001000000040000000700000000", true, true, 4, 0},
    {"0800000008000000ffffffff09000000", true, true, 4, 0},
    {"ffffffff0400", true, true, 4, 0},
    {"ffffffff64000000000503000100000004000000eb030000", true, true, 4, 0},
    {"080000000800000003000000280000001000000004000000020000000800000008000000ff00000001000000", true, false, 4, 3},
};

SaveBytes readFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) fail("Could not open " + path.u8string());
    return SaveBytes(std::istreambuf_iterator<char>(in), {});
}

void verifySampleAndLoad(int& checks)
{
    std::map<int32_t, SaveBytes> sampled;
    for (const auto& row : sampleCases) {
        const auto st = generateState(static_cast<uint32_t>(row.seed));
        ScriptedSource source(st);
        const auto file = retailSampleAndSave(source);
        if (int32_t{file.has_value()} != row.written) fail("SampleAndSave wrote when the original did not, seed " + std::to_string(row.seed));
        const auto& bytes = file ? *file : SaveBytes{};
        if (static_cast<int32_t>(bytes.size()) != row.length || fnv(bytes.data(), bytes.size()) != row.hash)
            fail("SampleAndSave bytes differ from the original, seed " + std::to_string(row.seed));
        if (file) sampled[row.seed] = bytes;
        ++checks;
    }
    for (const auto& row : loadCases) {
        const auto& data = sampled.at(row.seed);
        const auto [file, config] = mutate(data, static_cast<uint32_t>(row.seed), row.kind);
        const auto run = runLoad(&file, config);
        if (run.outcome != row.outcome || run.result != row.result || run.digest.first != row.tokens ||
            run.digest.second != row.hash)
            fail("LoadAndApply differs from the original, seed " + std::to_string(row.seed) + " kind " +
                 std::to_string(row.kind) + " outcome " + std::to_string(run.outcome) + " tokens " +
                 std::to_string(run.digest.first) + "/" + std::to_string(row.tokens));
        ++checks;
    }
    for (const auto& row : seekCases) {
        const auto& data = sampled.at(row.seed);
        const auto kind = row.seed % 6;
        const auto mutated = mutate(data, static_cast<uint32_t>(row.seed), kind).first;
        const auto& file = kind == 0 || kind == 1 || kind == 3 || kind == 5 ? mutated : data;
        RetailPersistenceReader reader(file);
        const bool found = reader.seekBlock(row.target);
        if (row.outcome != finished || int32_t{found} != row.result || static_cast<int32_t>(reader.tell()) != row.position)
            fail("SeekBlock differs from the original, seed " + std::to_string(row.seed));
        ++checks;
    }
}

void verifyFixtures(const std::filesystem::path& assets, int& checks)
{
    std::vector<std::pair<std::optional<SaveBytes>, LoadConfig>> cases;
    for (const auto& hand : handCases)
        cases.push_back({hand.valid ? std::optional{hex(hand.bytes)} : std::nullopt,
                         {hand.loaded, hand.statCount, hand.pending}});
    if (!assets.empty()) {
        const auto sav = readFile(assets / retailSaveFilename);
        cases.push_back({sav, {true, 50, 2}});
        cases.push_back({sav, {false, 50, 0}});
    }
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto& row = fixtureCases[i];
        const auto run = runLoad(cases[i].first ? &*cases[i].first : nullptr, cases[i].second);
        if (run.outcome != row.outcome || run.result != row.result || run.digest.first != row.tokens ||
            run.digest.second != row.hash)
            fail("LoadAndApply fixture " + std::to_string(i) + " differs from the original.");
        ++checks;
    }
}

// A complete model of the state SaveGame reads and writes, for load-then-sample round trips.
class ModelGame final : public RetailSaveSource, public RetailSaveTarget {
public:
    explicit ModelGame(int32_t stats, int32_t achievementsCount) : stats(stats), achievements(achievementsCount) {}
    std::map<int32_t, int32_t> scripts;
    int32_t cashValue = 0, contextValue = 0, limit = 0;
    std::array<std::array<int32_t, 7>, 2> ammoValues{};
    std::array<std::array<RetailSaveWeaponState, 10>, 2> weapons{};
    std::array<int32_t, 2> armor{};
    SavePosition where{};
    std::map<RetailSaveFlag, bool> flags;
    std::vector<int32_t> stats;
    std::vector<bool> achievements;
    uint8_t flag383 = 0;

    bool gameLoaded() override { return true; }
    int32_t scriptCount() override { return 64; }
    std::optional<int32_t> savedScript(int32_t id) override
    {
        const auto script = scripts.find(id);
        return script == scripts.end() ? std::nullopt : std::optional{script->second};
    }
    int32_t cash() override { return cashValue; }
    int32_t ammo(int32_t type, int32_t context) override { return ammoValues.at(context).at(type); }
    RetailSaveWeaponState weapon(int32_t id, int32_t context) override { return weapons.at(context).at(id); }
    int32_t contextArmor(int32_t context) override { return armor.at(context); }
    SavePosition position() override { return where; }
    bool flag(RetailSaveFlag which) override { return flags[which]; }
    int32_t statCount() override { return static_cast<int32_t>(stats.size()); }
    int32_t stat(int32_t id) override { return stats.at(id); }
    int32_t achievementCount() override { return static_cast<int32_t>(achievements.size()); }
    bool achievementCompleted(int32_t id) override { return achievements.at(id); }
    int32_t context() override { return contextValue; }
    int32_t weaponLimit() override { return limit; }
    uint8_t playerFlag383() override { return flag383; }

    void resetGame() override {}
    void lockAllWeapons() override
    {
        for (auto& row : weapons)
            for (auto& weapon : row) weapon.locked = true;
    }
    bool findScript(int32_t id) override { return id >= 0 && id < 64; }
    void completeScript(int32_t id, int32_t context) override { scripts[id] = context; }
    void setCash(int32_t value) override { cashValue = value; }
    void restoreWeapon(int32_t id, int32_t context, int32_t clip, int32_t clipSize, bool unlock) override
    {
        auto& weapon = weapons.at(context).at(id);
        weapon.clip = clip;
        weapon.clipSize = clipSize;
        if (unlock) weapon.locked = false;
    }
    void setAmmo(int32_t type, int32_t count, int32_t context) override { ammoValues.at(context).at(type) = count; }
    void respawnAt(const SavePosition& position) override { where = position; }
    void setFlag(RetailSaveFlag which, bool value) override { flags[which] = value; }
    void setStat(int32_t id, int32_t value) override { stats.at(id) = value; }
    void completeAchievement(int32_t id) override { achievements.at(id) = true; }
    void switchContext(int32_t context) override { contextValue = context; }
    void limitToWeapon(int32_t id) override { limit = id; }
    void setPlayerFlag383() override { flag383 = 1; }
    void setActiveContextArmor(int32_t value) override { armor.at(contextValue) = value; }
    bool hasNewCompletedAchievements() override { return false; }
    void popCompletedAchievement() override {}
};

void verifyRetailRoundTrip(const std::filesystem::path& assets, int& checks)
{
    // The shipped save is SampleAndSave output: load it into a full model, sample it again.
    const auto sav = readFile(assets / retailSaveFilename);
    ModelGame game(50, 64);
    if (!retailLoadAndApply(sav, game)) fail("The retail save did not load.");
    const auto again = retailSampleAndSave(game);
    if (!again || *again != sav) fail("Load then SampleAndSave changed the retail save bytes.");
    if (encodeRetailSave(decodeRetailSave(sav)) != sav) fail("The retail save codec round trip failed.");
    ++checks;

    // Through the save directory: SampleAndSave writes Gangstar2.sav there, never into the data.
    namespace fs = std::filesystem;
    const auto scratch = fs::temp_directory_path() /
        ("OpenGangstar-og127-" + std::to_string(GetCurrentProcessId()) + '-' +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ignored; fs::remove_all(path, ignored); }
    } cleanup{scratch};
    fs::create_directories(scratch / "data");
    {
        std::ofstream(scratch / "data" / retailSaveFilename, std::ios::binary) << "data";
    }
    ResourceFileSystem files(scratch / "data", scratch / "saves");
    RetailSaveGame binding(files, game);
    if (!binding.sampleAndSave()) fail("The mission binding did not save.");
    ModelGame loaded(50, 64);
    if (!loadAndApplyRetailGame(files, loaded)) fail("The saved game did not load back.");
    if (readFile(scratch / "saves" / retailSaveFilename) != sav || readFile(scratch / "data" / retailSaveFilename) != SaveBytes{'d', 'a', 't', 'a'})
        fail("The mission binding wrote the wrong file.");
    if (retailSampleAndSave(loaded) != sav) fail("The saved game did not reload to the same state.");
    ++checks;

    // The Windows checkpoint state model restores the shipped save through the same dispatch.
    const auto state = restoreRetailSavedState(decodeRetailSave(sav), 0);
    if (state.cash != 381 || state.completedScripts.size() != 1 || state.completedScripts[0].script != 17 ||
        state.completedScripts[0].context != 0 || state.statUpdates.size() != 50 ||
        state.completedAchievements != std::vector<int32_t>{15, 18} || !state.playerFlag383 ||
        state.weaponLimit != -1 || state.weapons.size() != 20 || state.ammo.size() != 14)
        fail("restoreRetailSavedState lost retail save fields.");
    ++checks;
}

void verifyModelRoundTrips(int& checks)
{
    // SampleAndSave then LoadAndApply into a fresh model reproduces the sampled bytes, except
    // what the original itself loses: both armor pairs land in the current context (block 12
    // comes after them) and block 14 sets the flag whatever its value.
    for (const auto& row : sampleCases) {
        if (!row.written) continue;
        auto st = generateState(static_cast<uint32_t>(row.seed));
        ScriptedSource source(st);
        const auto file = *retailSampleAndSave(source);
        ModelGame game(static_cast<int32_t>(st.stats.size()), static_cast<int32_t>(st.achievements.size()));
        if (!retailLoadAndApply(file, game)) fail("A sampled save did not load.");
        auto expected = st;
        const auto armor = std::min(st.armor[1], 200);
        expected.armor = {armor, 0};
        expected.flag383 = 1;
        ScriptedSource reference(expected);
        const auto restored = *retailSampleAndSave(game);
        const auto wanted = *retailSampleAndSave(reference);
        if (restored != wanted) fail("SampleAndSave/LoadAndApply round trip lost state, seed " + std::to_string(row.seed));
        ++checks;
    }
}

class PreferenceSource final : public RetailPreferencesSource {
public:
    int32_t steering, throttle, pack, orientationValue;
    uint8_t skip;
    float sfx, music;
    int32_t steeringMode() override { return steering; }
    int32_t throttleMode() override { return throttle; }
    int32_t languagePack() override { return pack; }
    uint8_t scriptFlag4e() override { return skip; }
    float effectsVolume() override { return sfx; }
    float musicVolume() override { return music; }
    int32_t orientation() override { return orientationValue; }
};

PreferenceSource generatePreferences(uint32_t seed)
{
    Lcg r(seed);
    const auto volume = [&] { return static_cast<float>(r.below(200001) / 1000.0 - 100.0); };
    PreferenceSource p;
    p.steering = r.wide();
    p.throttle = r.wide();
    p.pack = r.wide();
    p.skip = static_cast<uint8_t>(r.below(256));
    p.sfx = volume();
    p.music = volume();
    p.orientationValue = r.wide();
    return p;
}

class PreferenceRecorder final : public RetailPreferencesTarget {
public:
    std::vector<std::vector<int32_t>> tokens{{90, 1}};
    uint8_t flag = 0x5a;
    void setSteeringMode(int32_t mode) override { tokens.push_back({44, mode}); }
    void setThrottleMode(int32_t mode) override { tokens.push_back({43, mode}); }
    void loadPack(uint32_t pack) override { tokens.push_back({45, static_cast<int32_t>(pack)}); }
    void switchPack(uint32_t pack) override { tokens.push_back({46, static_cast<int32_t>(pack)}); }
    void enableAsianFont(bool enabled) override { tokens.push_back({47, int32_t{enabled}}); }
    void preloadGlyphs(bool all) override { tokens.push_back({48, int32_t{all}}); }
    void setScriptFlag4e(bool value) override { flag = value; }
    void setSfxVolume(float volume) override { tokens.push_back({42, static_cast<int32_t>(bits(volume))}); }
    void setMusicVolume(float volume) override { tokens.push_back({41, static_cast<int32_t>(bits(volume))}); }
    void setOrientation(int32_t value) override { tokens.push_back({40, value}); }
};

LoadRun runPreferences(const SaveBytes* file)
{
    PreferenceRecorder target;
    if (!file) {
        target.tokens.push_back({49, target.flag});
        return {finished, 0, digest(target.tokens)};
    }
    try {
        const bool result = retailPreferencesLoadAndApply(*file, target);
        target.tokens.push_back({91});
        target.tokens.push_back({49, target.flag});
        return {finished, int32_t{result}, digest(target.tokens)};
    } catch (const RetailSaveError& error) {
        return {classify(error), 0, digest(target.tokens)};
    }
}

void verifyPreferences(const std::filesystem::path& assets, int& checks)
{
    std::map<int32_t, SaveBytes> sampled;
    for (const auto& row : preferenceSampleCases) {
        auto source = generatePreferences(static_cast<uint32_t>(row.seed));
        const auto file = retailPreferencesSampleAndSave(source);
        if (row.written != 1 || static_cast<int32_t>(file.size()) != row.length || fnv(file.data(), file.size()) != row.hash)
            fail("Preferences::SampleAndSave differs from the original, seed " + std::to_string(row.seed));
        sampled[row.seed] = file;
        ++checks;
    }
    for (const auto& row : preferenceLoadCases) {
        const auto file = mutate(sampled.at(row.seed), static_cast<uint32_t>(row.seed), row.kind).first;
        const auto run = runPreferences(&file);
        if (run.outcome != row.outcome || run.result != row.result || run.digest.first != row.tokens ||
            run.digest.second != row.hash || retailPreferencesOrientation(file) != row.orientation)
            fail("Preferences::LoadAndApply differs from the original, seed " + std::to_string(row.seed));
        ++checks;
    }
    std::vector<std::optional<SaveBytes>> files;
    if (!assets.empty()) files.push_back(readFile(assets / retailPreferencesFilename));
    else files.push_back(std::nullopt);
    files.push_back(SaveBytes{});
    files.push_back(std::nullopt);
    files.push_back(hex("06000000040000000c000000"));
    files.push_back(hex("0100000004000000020000000600"));
    files.push_back(hex("07000000040000000100000000000000"));
    for (size_t i = 0; i < files.size(); ++i) {
        if (i == 0 && assets.empty()) continue;
        const auto& row = preferenceFixtureCases[i];
        const auto* file = files[i] ? &*files[i] : nullptr;
        const auto run = runPreferences(file);
        const auto orientation = file ? retailPreferencesOrientation(*file) : -1;
        if (run.outcome != row.outcome || run.result != row.result || run.digest.first != row.tokens ||
            run.digest.second != row.hash || orientation != row.orientation)
            fail("Preferences fixture " + std::to_string(i) + " differs from the original.");
        ++checks;
    }
}

void verifyReaderEdges(int& checks)
{
    // Persistence::ReadBlock ignores the payload size field; PeekBlock needs all 8 header bytes.
    const auto file = hex("0100000063000000070000000100000004000000");
    RetailPersistenceReader reader(file);
    SaveValue value;
    int32_t id, size;
    if (!reader.peekBlock(id, size) || id != 1 || size != 99 || reader.tell() != 0 ||
        !reader.readBlock(RetailBlockType::integer, value, id) || std::get<int32_t>(value) != 7 ||
        reader.readBlock(RetailBlockType::integer, value, id) || reader.tell() != file.size() ||
        reader.peekBlock(id, size))
        fail("Persistence reader edge semantics changed.");
    // A payload size that seeks back to the same header never terminates in the original.
    const auto loop = hex("02000000f8ffffff");
    RetailPersistenceReader looping(loop);
    bool rejected = false;
    try {
        looping.seekBlock(9);
    } catch (const RetailSaveError&) {
        rejected = true;
    }
    if (!rejected) fail("A non-terminating SeekBlock was accepted.");
    ++checks;
}
}

int wmain(int argc, wchar_t** argv)
try {
    std::filesystem::path assets;
    for (int i = 1; i < argc; ++i) {
        if (std::wstring(argv[i]) == L"--assets" && i + 1 < argc) assets = argv[++i];
        else {
            std::cerr << "Usage: retail_save_original_test [--assets <retail data>]\n";
            return 2;
        }
    }
    int checks = 0;
    verifyReaderEdges(checks);
    verifySampleAndLoad(checks);
    verifyFixtures(assets, checks);
    verifyModelRoundTrips(checks);
    verifyPreferences(assets, checks);
    if (!assets.empty()) verifyRetailRoundTrip(assets, checks);
    std::cout << checks << " original save checks passed (" << std::size(sampleCases) << " SampleAndSave, "
              << std::size(loadCases) << " LoadAndApply, " << std::size(seekCases) << " SeekBlock, "
              << std::size(preferenceSampleCases) + std::size(preferenceLoadCases)
              << " Preferences oracle cases).\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
