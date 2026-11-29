// OG-171: ScriptManager::resetGame 0x33ed95 and ScriptManager::loadGame 0x33ef25
// (retailScriptManagerResetGame / retailScriptManagerLoadGame) against original execution.
// retail_script_game_original.inc holds the token digests of the original ARM code run under
// unicorn over the same configurations (port/build/reviews/OG-171/og171_oracle.py, stacked on
// OG-127's og127_oracle.py). Under loadGame the real SaveGame::LoadAndApply runs on both sides
// (retailLoadAndApply natively), over the shipped Gangstar2.sav when --assets is given.
#include "retail_script_vm.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct ScriptGameOracle {
    int32_t load, reset, flag, id, loaded, file, context, maxHealth;
    const char *scripts, *objects, *extraScripts;
    int32_t tokens;
    uint64_t hash;
};
#include "retail_script_game_original.inc"

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error(message); }

uint64_t fnv(const std::vector<uint8_t>& bytes)
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto b : bytes) {
        hash ^= b;
        hash *= 0x100000001b3ull;
    }
    return hash;
}

std::vector<std::string> split(const std::string& text)
{
    std::vector<std::string> out;
    if (text.empty()) return out;
    std::stringstream in(text);
    std::string item;
    while (std::getline(in, item, ',')) out.push_back(item);
    return out;
}

using Tokens = std::vector<std::vector<int32_t>>;

// The original statics and objects of one configuration, recorded as the oracle's tokens.
struct Recorder {
    Tokens tokens;
    void t(std::vector<int32_t> token) { tokens.push_back(std::move(token)); }
    // OG-127: the last of consecutive stores to one global / armor word is reported.
    void store(int32_t code, int32_t slot, int32_t value)
    {
        if (!tokens.empty() && tokens.back().size() == 3 && tokens.back()[0] == code && tokens.back()[1] == slot)
            tokens.pop_back();
        t({code, slot, value});
    }
};

// The script table: retailResetGameScriptLoop, the loop RetailScriptVm::resetScripts runs.
struct ScriptTable {
    Recorder& r;
    std::vector<std::string> scripts; // "n" = findScript NULL, "e" = peekCommand(0) NULL
    std::vector<RetailScriptCommand> first;
    int32_t count() const { return static_cast<int32_t>(scripts.size()); }
    bool find(int32_t id)
    {
        r.t({3, id});
        if (id < 0) fail("negative findScript");
        return id < count() && scripts[static_cast<size_t>(id)] != "n";
    }
    void rewind(int32_t id) { r.t({72, id}); }
    void setState(int32_t id, RetailScriptVm::State state, int32_t context)
    {
        r.t({73, id, static_cast<int32_t>(state), context});
    }
    const RetailScriptCommand* peekCommand(int32_t id) const
    {
        const auto& s = scripts[static_cast<size_t>(id)];
        return s == "e" ? nullptr : &first[static_cast<size_t>(id)];
    }
};

class Manager final : public RetailScriptGameManager {
public:
    Manager(Recorder& r, ScriptTable& table) : r(r), table(table) {}
    void missionIdle() override { r.t({60}); }
    void setWantedLevel(int32_t level) override { r.t({69, level}); }
    void processWantedLevel() override { r.t({70}); }
    int32_t resetScripts(bool skip, int32_t id) override { return retailResetGameScriptLoop(table, skip, id); }
    bool findScript(int32_t id) override { return table.find(id); }
    void completeScript(int32_t id, int32_t context) override
    {
        table.setState(id, RetailScriptVm::State::running, context);
    }

private:
    Recorder& r;
    ScriptTable& table;
};

// LoadAndApply's world callees, with retail_save_original.cpp's token codes.
class SaveWorld final : public RetailSaveTarget {
public:
    SaveWorld(Recorder& r, bool loaded, int32_t context) : r(r), loaded(loaded), context(context) {}
    bool gameLoaded() override { return loaded; }
    void resetGame() override { fail("resetGame reached the world target"); }
    void lockAllWeapons() override { r.t({2}); }
    bool findScript(int32_t) override { fail("findScript reached the world target"); }
    void completeScript(int32_t, int32_t) override { fail("completeScript reached the world target"); }
    void setCash(int32_t cash) override { r.t({5, cash}); }
    void restoreWeapon(int32_t id, int32_t weaponContext, int32_t clip, int32_t clipSize, bool unlock) override
    {
        r.t({6, id, weaponContext});
        r.t({7, clip});
        r.t({8, clipSize});
        if (unlock) r.t({9});
    }
    void setAmmo(int32_t type, int32_t count, int32_t ammoContext) override { r.t({10, type, count, ammoContext}); }
    void respawnAt(const SavePosition& p) override
    {
        int32_t w[3];
        std::memcpy(w, p.data(), sizeof w);
        r.t({11, w[0], w[1], w[2]});
        r.t({12});
    }
    void setFlag(RetailSaveFlag flag, bool value) override { r.store(19, static_cast<int32_t>(flag), int32_t{value}); }
    int32_t statCount() override { return 64; }
    void setStat(int32_t id, int32_t value) override { r.t({13, id, value}); }
    void completeAchievement(int32_t id) override { r.t({14, id}); }
    // PlayerTest::switchContext is an endpoint in the oracle: +0x1ac keeps its configured value.
    void switchContext(int32_t value) override { r.t({15, value}); }
    void limitToWeapon(int32_t id) override { r.t({16, id}); }
    void setPlayerFlag383() override { r.t({17, 1}); }
    void setActiveContextArmor(int32_t value) override { r.store(18, context, value); }
    bool hasNewCompletedAchievements() override
    {
        r.t({20});
        return false;
    }
    void popCompletedAchievement() override { r.t({21}); }

private:
    Recorder& r;
    bool loaded;
    int32_t context;
};

class World final : public RetailScriptGameWorld {
public:
    World(Recorder& r, const ScriptGameOracle& c, std::optional<SaveBytes> file)
        : r(r), save(r, c.loaded != 0, c.context), context(c.context), maxHealth(c.maxHealth), file(std::move(file))
    {
        for (const auto& category : split(c.objects)) categories.push_back(std::stoi(category));
    }
    RetailScriptObject firstGameObject() override
    {
        r.t({61, 0});
        return categories.empty() ? 0 : 1;
    }
    RetailScriptObject nextGameObject(RetailScriptObject object) override
    {
        return object < categories.size() ? object + 1 : 0;
    }
    int32_t objectCategory(RetailScriptObject object) override { return categories.at(object - 1); }
    void displayOnMinimap(RetailScriptObject object, bool visible, bool flag) override
    {
        r.t({62, index(object), int32_t{visible}, int32_t{flag}});
    }
    void setSceneNodeVisible(RetailScriptObject object, bool visible) override
    {
        r.t({63, index(object), int32_t{visible}});
    }
    void shopLock(RetailScriptObject object) override { r.t({64, index(object)}); }
    int32_t playerMaxHealth() override
    {
        r.t({65});
        return maxHealth;
    }
    void setPlayerHealth(int32_t health) override { r.t({67, health}); }
    void setPlayerCash(int32_t cash) override { r.t({5, cash}); }
    void playerSwitchWeapon(bool unarmed) override { r.t({68, int32_t{unarmed}}); }
    void setPlayerActiveContextArmor(int32_t value) override { r.store(18, context, value); }
    void setFlag(RetailSaveFlag flag, bool value) override { r.store(19, static_cast<int32_t>(flag), int32_t{value}); }
    void lockAllWeapons() override { r.t({2}); }
    void resetNumMissionStat() override { r.t({71}); }
    void playerSetAnimation(const char* name, int32_t speed, bool a, bool b, bool c) override
    {
        std::vector<int32_t> token{66, static_cast<int32_t>(std::strlen(name))};
        for (const char* p = name; *p; ++p) token.push_back(static_cast<uint8_t>(*p));
        token.insert(token.end(), {speed, int32_t{a}, int32_t{b}, int32_t{c}});
        r.t(std::move(token));
    }
    // GetDefaultFilename (76), FileStream(name, 1) (90), LoadAndApply, FileStream::Close (91).
    bool loadAndApplySave(RetailSaveTarget& target) override
    {
        r.t({76});
        r.t({90, 1});
        if (!file) return false; // FileStream::IsValid false
        const bool result = retailLoadAndApply(*file, target);
        r.t({91});
        return result;
    }
    RetailSaveTarget& saveWorld() override { return save; }

private:
    static int32_t index(RetailScriptObject object) { return static_cast<int32_t>(object) - 1; }
    Recorder& r;
    SaveWorld save;
    int32_t context, maxHealth;
    std::vector<int32_t> categories;
    std::optional<SaveBytes> file;
};

std::pair<int32_t, uint64_t> digest(const Tokens& tokens)
{
    std::vector<uint8_t> bytes;
    int32_t count = 0;
    for (const auto& token : tokens)
        for (const auto value : token) {
            const auto word = static_cast<uint32_t>(value);
            for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<uint8_t>(word >> (8 * i)));
            ++count;
        }
    return {count, fnv(bytes)};
}

SaveBytes readFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) fail("Cannot open " + path.string());
    return SaveBytes(std::istreambuf_iterator<char>(in), {});
}

// Whether a case reads the save file (loadGame(false) with a file).
bool readsSave(const ScriptGameOracle& c) { return c.load && !c.reset && c.file == 2; }

Tokens run(const ScriptGameOracle& c, const SaveBytes* shipped)
{
    Recorder r;
    ScriptTable table{r, split(c.scripts), {}};
    for (const auto& s : table.scripts) {
        RetailScriptCommand command;
        if (s != "n" && s != "e") command.opcode = std::stoi(s);
        table.first.push_back(command);
    }
    std::optional<SaveBytes> file;
    if (c.file == 1) file.emplace();
    if (c.file == 2) {
        file = shipped ? *shipped : SaveBytes{};
        for (const auto& id : split(c.extraScripts)) {
            const int32_t block[3] = {0, 4, std::stoi(id)};
            const auto* p = reinterpret_cast<const uint8_t*>(block);
            file->insert(file->end(), p, p + sizeof block);
        }
    }
    Manager manager(r, table);
    World world(r, c, std::move(file));
    int32_t unknown92 = 0x1234; // the oracle's ScriptManager +0x5c before the call
    if (c.load)
        retailScriptManagerLoadGame(manager, world, unknown92, c.reset != 0);
    else
        retailScriptManagerResetGame(manager, world, unknown92, c.flag != 0, c.id);
    r.t({75, unknown92});
    return r.tokens;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    try {
        std::optional<SaveBytes> shipped;
        for (int i = 1; i < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets" && i + 1 < argc)
                shipped = readFile(std::filesystem::path(argv[++i]) / "Gangstar2.sav");
        int checked = 0, skipped = 0;
        for (size_t i = 0; i < std::size(scriptGameOracle); ++i) {
            const auto& c = scriptGameOracle[i];
            if (readsSave(c) && !shipped) {
                ++skipped;
                continue;
            }
            const auto [count, hash] = digest(run(c, shipped ? &*shipped : nullptr));
            if (count != c.tokens || hash != c.hash)
                fail("Case " + std::to_string(i) + " differs from the original: " + std::to_string(count) +
                     " tokens vs " + std::to_string(c.tokens));
            ++checked;
        }
        std::cout << "retail_script_game: " << checked << " cases match the original"
                  << (skipped ? " (" + std::to_string(skipped) + " need --assets)" : std::string()) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
