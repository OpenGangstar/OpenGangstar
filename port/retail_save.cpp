#include "retail_save.h"
#include "IFileStream.h"
#include "filesystem.h"
#include "retail_deviation_log.h"
#include "retail_libgcc.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace {
constexpr size_t maxSaveBytes = 16 * 1024 * 1024;

class SaveReader {
public:
    explicit SaveReader(const SaveBytes& bytes) : bytes(bytes), limit(bytes.size()) {}

    size_t remaining() const { return limit - offset; }
    size_t position() const { return offset; }

    uint8_t byte()
    {
        if (!remaining()) fail();
        return bytes[offset++];
    }

    uint32_t word()
    {
        uint32_t value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) value |= uint32_t(byte()) << shift;
        return value;
    }

    int32_t integer()
    {
        const auto bits = word();
        int32_t value;
        std::memcpy(&value, &bits, sizeof value);
        return value;
    }

    float scalar()
    {
        const auto bits = word();
        float value;
        std::memcpy(&value, &bits, sizeof value);
        if (!std::isfinite(value)) fail();
        return value;
    }

    size_t startBlock()
    {
        const auto size = word();
        if (size > remaining()) fail();
        const auto previous = limit;
        limit = offset + size;
        return previous;
    }

    void finishBlock(size_t previous)
    {
        if (remaining()) fail();
        limit = previous;
    }

    std::string string()
    {
        const auto length = word();
        if (length != remaining()) fail();
        const auto* text = reinterpret_cast<const char*>(bytes.data() + offset);
        offset += length;
        return std::string(text, length);
    }

    void skipBlock() { offset = limit; }

    SaveBytes unknown()
    {
        SaveBytes payload(bytes.begin() + offset, bytes.begin() + limit);
        offset = limit;
        return payload;
    }

    [[noreturn]] void fail() const
    {
        throw std::runtime_error("Invalid retail save block at byte " + std::to_string(offset) + '.');
    }

private:
    const SaveBytes& bytes;
    size_t limit;
    size_t offset = 0;
};

enum class Layout { integer, pair, ammo, weapon, position, text, opaque };

Layout layout(int32_t id)
{
    switch (id) {
    case 2: return Layout::weapon;
    case 3: return Layout::ammo;
    case 4: return Layout::position;
    case 5: return Layout::text;
    case 8: case 15: case 17: return Layout::pair;
    default: return id >= -1 && id <= 19 ? Layout::integer : Layout::opaque;
    }
}

SaveValue decode(SaveReader& reader, Layout type)
{
    switch (type) {
    case Layout::integer: return reader.integer();
    case Layout::pair: return SavePair{reader.integer(), reader.integer()};
    case Layout::ammo: return SaveAmmo{reader.integer(), reader.integer(), reader.integer()};
    case Layout::weapon:
        return SaveWeapon{reader.integer(), reader.integer(), reader.integer(), reader.integer(), reader.byte()};
    case Layout::position: return SavePosition{reader.scalar(), reader.scalar(), reader.scalar()};
    case Layout::text: return reader.string();
    case Layout::opaque: return reader.unknown();
    }
    throw std::logic_error("Unknown save block layout.");
}

void putWord(SaveBytes& bytes, uint32_t value)
{
    for (unsigned shift = 0; shift < 32; shift += 8) bytes.push_back(static_cast<uint8_t>(value >> shift));
}

// The codec's checks before the shared block writer: the value must have the class the ID
// decodes to, positions must be finite and strings must fit.
void validate(const SaveBlock& block)
{
    switch (layout(block.id)) {
    case Layout::integer: (void)std::get<int32_t>(block.value); break;
    case Layout::pair: (void)std::get<SavePair>(block.value); break;
    case Layout::ammo: (void)std::get<SaveAmmo>(block.value); break;
    case Layout::weapon: (void)std::get<SaveWeapon>(block.value); break;
    case Layout::position:
        for (const auto value : std::get<SavePosition>(block.value))
            if (!std::isfinite(value)) throw std::runtime_error("Invalid save position.");
        break;
    case Layout::text:
        if (std::get<std::string>(block.value).size() > maxSaveBytes - 4)
            throw std::runtime_error("Save string is too large.");
        break;
    case Layout::opaque:
        if (std::get<SaveBytes>(block.value).size() > maxSaveBytes - 8)
            throw std::runtime_error("Retail save exceeds the supported size.");
        break;
    }
}
}

void writeRetailBlock(SaveBytes& bytes, int32_t id, const SaveValue& value)
{
    const auto put = [&](int32_t word) { putWord(bytes, static_cast<uint32_t>(word)); };
    const auto header = [&](size_t payload) {
        put(id);
        putWord(bytes, static_cast<uint32_t>(payload));
    };
    std::visit([&](const auto& field) {
        using T = std::decay_t<decltype(field)>;
        if constexpr (std::is_same_v<T, int32_t>) {
            header(4);
            put(field);
        } else if constexpr (std::is_same_v<T, SavePair>) {
            header(8);
            put(field.first);
            put(field.second);
        } else if constexpr (std::is_same_v<T, SaveAmmo>) {
            header(12);
            put(field.type);
            put(field.context);
            put(field.count);
        } else if constexpr (std::is_same_v<T, SaveWeapon>) {
            header(17);
            put(field.id);
            put(field.clipSize);
            put(field.clip);
            put(field.context);
            bytes.push_back(field.locked);
        } else if constexpr (std::is_same_v<T, SavePosition>) {
            // DataStream::WriteFloat stores the bits as they are.
            header(12);
            for (const auto component : field) {
                uint32_t bits;
                std::memcpy(&bits, &component, sizeof bits);
                putWord(bytes, bits);
            }
        } else if constexpr (std::is_same_v<T, std::string>) {
            header(4 + field.size());
            putWord(bytes, static_cast<uint32_t>(field.size()));
            bytes.insert(bytes.end(), field.begin(), field.end());
        } else {
            header(field.size());
            bytes.insert(bytes.end(), field.begin(), field.end());
        }
    }, value);
}

RetailSavedState restoreRetailSavedState(const std::vector<SaveBlock>& blocks, int32_t resetContext)
{
    // SaveGame::LoadAndApply's dispatch into the save codec's state model.
    RetailSavedStateTarget target(resetContext);
    applyRetailSaveBlocks(blocks, target);
    return std::move(target.state);
}

std::vector<SaveBlock> decodeRetailSave(const SaveBytes& bytes)
{
    if (bytes.empty() || bytes.size() > maxSaveBytes)
        throw std::runtime_error("Invalid retail save size.");
    SaveReader reader(bytes);
    std::vector<SaveBlock> blocks;
    while (reader.remaining()) {
        const auto id = reader.integer();
        const auto previous = reader.startBlock();
        blocks.push_back({id, decode(reader, layout(id))});
        reader.finishBlock(previous);
    }
    return blocks;
}

std::vector<SaveBlock> sampleRetailSave(const RetailSavedState& state, int32_t version, int32_t resetContext)
{
    const auto activeContext = state.context.value_or(resetContext);
    if (resetContext < 0 || resetContext > 1 || activeContext < 0 || activeContext > 1)
        throw std::runtime_error("Invalid save player context.");
    std::vector<SaveBlock> blocks{{-1, version}};
    const auto add = [&](int32_t id, const auto& value) {
        if (value) blocks.push_back({id, *value});
    };
    const auto flag = [&](int32_t id, const std::optional<bool>& value) {
        if (value) blocks.push_back({id, int32_t(*value)});
    };
    for (const auto& script : state.completedScripts) {
        if (script.context == -1) blocks.push_back({0, script.script});
        else blocks.push_back({15, SavePair{script.script, script.context}});
    }
    add(1, state.cash);
    for (const auto& [key, weapon] : state.weapons) {
        if (key.first < 0 || key.first > 1 || key.first != weapon.context || key.second != weapon.id)
            throw std::runtime_error("Invalid save weapon key.");
    }
    for (const auto& [key, count] : state.ammo) {
        if (key.first < 0 || key.first > 1)
            throw std::runtime_error("Invalid save ammo context.");
    }
    auto context = resetContext;
    for (int32_t entry = 0; entry < 2; ++entry) {
        for (const auto& [key, count] : state.ammo)
            if (key.first == entry) blocks.push_back({3, SaveAmmo{key.second, entry, count}});
        for (const auto& [key, weapon] : state.weapons)
            if (key.first == entry) blocks.push_back({2, weapon});
        if (!state.armor[entry]) continue;
        // The retail reader applies armor to the active context, even when the pair names another.
        if (context != entry) {
            blocks.push_back({12, entry});
            context = entry;
        }
        blocks.push_back({17, SavePair{entry, *state.armor[entry]}});
    }
    add(4, state.position);
    flag(6, state.callContactTutorial);
    flag(7, state.wantedTutorial);
    for (const auto& stat : state.statUpdates) blocks.push_back({8, stat});
    flag(9, state.deathCutscene);
    flag(10, state.bustedCutscene);
    flag(11, state.failedMissionCutscene);
    if (state.context || context != activeContext) blocks.push_back({12, activeContext});
    add(13, state.weaponLimit);
    if (state.playerFlag383) blocks.push_back({14, int32_t{1}});
    for (const auto achievement : state.completedAchievements) blocks.push_back({16, achievement});
    flag(18, state.cameraTutorial);
    flag(19, state.sniperTutorial);
    return blocks;
}

static SaveBytes readSaveBytes(IFileStream& file)
{
    if (!file.size() || file.size() > maxSaveBytes) throw std::runtime_error("Invalid retail save size.");
    file.seek(0);
    SaveBytes bytes(static_cast<size_t>(file.size()));
    if (file.tell() != 0 || file.read(bytes.data(), bytes.size()) != bytes.size())
        throw std::runtime_error("Could not read retail save.");
    return bytes;
}

std::vector<SaveBlock> readRetailSave(IFileStream& file)
{
    return decodeRetailSave(readSaveBytes(file));
}

namespace {
// Preferences::LoadAndApply's callees for a reader that wants some of the blocks.
struct IgnoredPreferences : RetailPreferencesTarget {
    void setSteeringMode(int32_t) override {}
    void setThrottleMode(int32_t) override {}
    void loadPack(uint32_t) override {}
    void switchPack(uint32_t) override {}
    void enableAsianFont(bool) override {}
    void preloadGlyphs(bool) override {}
    void setScriptFlag4e(bool) override {}
    void setSfxVolume(float) override {}
    void setMusicVolume(float) override {}
    void setOrientation(int32_t) override {}
};

RetailPreferencesLoad applyPreferences(IFileStream& file, RetailPreferencesTarget& target)
{
    if (!file.size()) return {false, "The file is empty."};
    SaveBytes bytes;
    try {
        bytes = readSaveBytes(file);
    } catch (const std::runtime_error&) {
        return {false, "The file is too large or cannot be read."};
    }
    try {
        if (!retailPreferencesLoadAndApply(bytes, target)) return {false, "The file ends inside a block."};
    } catch (const RetailSaveError& error) {
        return {false, error.what()};
    }
    // LoadAndApply ends well when fewer than a block header's 8 bytes are left. Every block it read is a 12-byte BlockInt,
    // so what is left over is a block cut short in its header.
    if (bytes.size() % 12) return {true, "The file ends inside a block header."};
    return {true, {}};
}
}

RetailPreferencesLoad loadRetailPreferences(const ResourceFileSystem& files, RetailPreferencesTarget& target)
{
    const std::unique_ptr<IFileStream> file(files.openSavedFile(retailPreferencesFilename));
    return file ? applyPreferences(*file, target) : RetailPreferencesLoad{};
}

RetailAudioPreferences readRetailAudioPreferences(IFileStream& file)
{
    struct Volumes final : IgnoredPreferences {
        RetailAudioPreferences read;
        // SoundManager::setSfxVolume 0x352bbd / setMusicVolume 0x352d29 clamp to 0..1.
        void setSfxVolume(float volume) override { read.effects = std::clamp(volume, 0.f, 1.f); }
        void setMusicVolume(float volume) override { read.music = std::clamp(volume, 0.f, 1.f); }
    } volumes;
    (void)applyPreferences(file, volumes);
    return volumes.read;
}

std::optional<RetailLanguage> readRetailLanguagePreference(IFileStream& file)
{
    struct Language final : IgnoredPreferences {
        std::optional<RetailLanguage> read;
        void switchPack(uint32_t pack) override
        {
            read = pack < retailLanguagePacks.size() ? std::optional{retailLanguagePacks[pack]} : std::nullopt;
        }
    } language;
    (void)applyPreferences(file, language);
    return language.read;
}

SaveBytes encodeRetailSave(const std::vector<SaveBlock>& blocks)
{
    if (blocks.empty()) throw std::runtime_error("A retail save must contain blocks.");
    SaveBytes bytes;
    for (const auto& block : blocks) {
        validate(block);
        writeRetailBlock(bytes, block.id, block.value);
        if (bytes.size() > maxSaveBytes) throw std::runtime_error("Retail save exceeds the supported size.");
    }
    return bytes;
}

void writeRetailSave(const ResourceFileSystem& files, const RetailSavedState& state,
                     int32_t version, int32_t resetContext)
{
    files.replaceSaveFile(retailSaveFilename, encodeRetailSave(sampleRetailSave(state, version, resetContext)));
}

SaveBytes encodeWindowsOpeningCheckpoint(const RetailSavedState& state)
{
    return encodeRetailSave(sampleRetailSave(state, windowsOpeningCheckpointVersion, 0));
}

void writeWindowsOpeningCheckpoint(const ResourceFileSystem& files, const RetailSavedState& state)
{
    files.replaceSaveFile(windowsCheckpointFilename, encodeWindowsOpeningCheckpoint(state));
}

std::optional<SaveBytes> readWindowsCheckpointBytes(const ResourceFileSystem& files)
{
    // OG-474: SaveGame::LoadAndApply 0x34425d's FileStream(name, 1): IsValid is the file's existence, and an
    // empty file is still a valid stream (its Size() <= 0 test returns false later, in retailLoadAndApply).
    const std::unique_ptr<IFileStream> file(files.openSavedFile(windowsCheckpointFilename));
    if (!file) return std::nullopt;
    if (file->size() > maxSaveBytes) throw std::runtime_error("Invalid retail save size.");
    SaveBytes bytes(static_cast<size_t>(file->size()));
    file->seek(0);
    if (!bytes.empty() && (file->tell() != 0 || file->read(bytes.data(), bytes.size()) != bytes.size()))
        throw std::runtime_error("Could not read retail save.");
    return bytes;
}

std::optional<RetailSavedState> readWindowsOpeningCheckpoint(const ResourceFileSystem& files)
{
    const auto file = readWindowsCheckpointBytes(files);
    if (!file) return std::nullopt;
    const auto state = restoreRetailSavedState(decodeRetailSave(*file), 0);
    requireWindowsCheckpointState(state);
    return state;
}

void requireWindowsCheckpointState(const RetailSavedState& state)
{
    // OG-474: SaveGame::LoadAndApply 0x34425d reads the version block (-1) and never compares it, and
    // ScriptManager::resetGame 0x33ed95 leaves cash 0 and the active armor 0 for a save without blocks 1 / 17
    // (RetailSavedState's unset value). The rest has no CityRender owner.
    const auto refuse = [](const char* reason) {
        throw std::runtime_error(std::string("Unsupported Windows opening checkpoint: ") + reason + '.');
    };
    if (state.context.value_or(0) != 0)
        refuse("block 12 switches PlayerTest +0x1ac to context 1, and the CityRender player has context 0 alone");
    if (!state.position)
        refuse("no block 4, so the player keeps the world load's PlayerTest position, which the CityRender start "
               "does not have");
    if (!std::all_of(state.position->begin(), state.position->end(), [](float value) { return std::isfinite(value); }))
        refuse("the block 4 position is not finite");
    if (state.cash.value_or(0) < 0) refuse("the block 1 cash is negative");
    if (state.armor[0].value_or(0) < 0) refuse("the block 17 armor is negative");
}

std::optional<int32_t> windowsCheckpointHandoff(const std::vector<SaveScriptCompletion>& running)
{
    // saveOpeningCheckpoint (vulkan.cpp) writes the next mission script, and at scripts 33 / 36 the
    // still-running Script 43 after it, each as block 0 (context -1). The pair is matched in that writer
    // order, so {43, 37} is refused (fails closed) although the running set itself has no order.
    if (std::any_of(running.begin(), running.end(), [](const auto& script) { return script.context != -1; }))
        return std::nullopt;
    if (running.size() == 2) {
        if (running[1].script != windowsPostScript33ParallelScript) return std::nullopt;
        const auto script = running[0].script;
        if (script == windowsPostScript33CheckpointScript || script == windowsPostScript36CheckpointScript)
            return script;
        return std::nullopt;
    }
    if (running.size() != 1) return std::nullopt;
    static constexpr std::array<int32_t, 12> single{
        windowsOpeningCheckpointScript, windowsPostLcCheckpointScript, windowsPostLocoCheckpointScript,
        windowsPostCooperCheckpointScript, windowsPostBrawlCheckpointScript,
        windowsPostBasketballCheckpointScript, windowsPostDeliveryCheckpointScript,
        windowsPostCooperDeliveryCheckpointScript, windowsPostVanCheckpointScript,
        windowsPostScript19CheckpointScript, windowsPostScript20CheckpointScript,
        windowsPostScript32CheckpointScript};
    const auto script = running.front().script;
    if (std::find(single.begin(), single.end(), script) == single.end()) return std::nullopt;
    return script;
}

int32_t requireWindowsCheckpointHandoff(const RetailSavedState& state)
{
    if (const auto handoff = windowsCheckpointHandoff(state.completedScripts)) return *handoff;
    std::string scripts;
    for (const auto& script : state.completedScripts)
        scripts += (scripts.empty() ? "" : ", ") + std::to_string(script.script) +
                   (script.context == -1 ? "" : " (context " + std::to_string(script.context) + ")");
    throw RetailSaveError("unbound host: ScriptManager::update 0x0033f511 / Script::execute 0x0033cf55: "
                          "SaveGame::LoadAndApply 0x0034425d restored running script(s) [" + scripts +
                          "], which no production Script VM site runs (production stages only the Windows "
                          "checkpoint handoffs 18, 19, 20, 25..33, 36 + 43 and 37 + 43; the ScriptManager "
                          "that runs every script is the world session's, which production does not compose)");
}

void storeWindowsCheckpointFlags(RetailSavedState& state, const WindowsCheckpointFlags& flags)
{
    // SampleAndSave 0x344821: `ldrb` of each static, then a BlockInt (0 or 1) through Persistence::WriteBlock.
    state.wantedTutorial = flags.wantedTutorial;               // 0x344af4..0x344b08
    state.deathCutscene = flags.deathCutscene;                 // 0x344b5c..0x344b78
    state.bustedCutscene = flags.bustedCutscene;               // 0x344b7c..0x344b8e
    state.failedMissionCutscene = flags.failedMissionCutscene; // 0x344b92..0x344ba4
    state.cameraTutorial = flags.cameraTutorial;               // 0x344c9c..0x344cb4
    state.sniperTutorial = flags.sniperTutorial;               // 0x344cb8..0x344ccc
}

WindowsCheckpointFlags windowsCheckpointFlags(const RetailSavedState& state)
{
    // resetGame(true, -1)'s cleared static when the block is absent; RetailSavedStateTarget::setFlag stored value > 0.
    return {state.wantedTutorial.value_or(false), state.deathCutscene.value_or(false),
            state.bustedCutscene.value_or(false), state.failedMissionCutscene.value_or(false),
            state.cameraTutorial.value_or(false), state.sniperTutorial.value_or(false)};
}

// ---------------------------------------------------------------------------------------------
// Persistence.cpp

std::optional<RetailBlockType> retailSaveBlockType(int32_t id)
{
    // The LoadAndApply jump table (-1..19); every other ID takes its default case.
    switch (id) {
    case 2: return RetailBlockType::weapon;
    case 3: return RetailBlockType::ammo;
    case 4: return RetailBlockType::position;
    case 5: return RetailBlockType::text;
    case 8: case 15: case 17: return RetailBlockType::pair;
    default: return id >= -1 && id <= 19 ? std::optional{RetailBlockType::integer} : std::nullopt;
    }
}

size_t RetailPersistenceReader::take(size_t count)
{
    // FileStream::Read: fread, which stops at the end of the file.
    const auto available = offset < bytes.size() ? bytes.size() - offset : 0;
    const auto taken = std::min(count, available);
    offset += taken;
    return taken;
}

uint32_t RetailPersistenceReader::readWord()
{
    // DataStream::ReadInt 0x34e961: a zeroed word, Read(4), little-endian file.
    uint32_t value = 0;
    const auto start = offset;
    const auto taken = take(4);
    for (size_t i = 0; i < taken; ++i) value |= uint32_t(bytes[start + i]) << (8 * i);
    return value;
}

namespace {
int32_t signedWord(uint32_t bits)
{
    int32_t value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}
}

bool RetailPersistenceReader::peekBlock(int32_t& id, int32_t& payloadSize)
{
    const auto start = offset;
    id = signedWord(readWord());
    payloadSize = signedWord(readWord());
    const auto consumed = offset - start;
    offset = start;
    return consumed == 8;
}

bool RetailPersistenceReader::readBlock(RetailBlockType type, SaveValue& value, int32_t& id)
{
    const auto start = offset;
    const auto integer = [&] { return signedWord(readWord()); };
    id = integer();
    integer();   // Block::payloadSize: read, never checked
    int32_t size = 8;
    switch (type) {
    case RetailBlockType::integer:
        value = integer();
        size = 12;
        break;
    case RetailBlockType::pair: {
        const auto first = integer();
        value = SavePair{first, integer()};
        size = 16;
        break;
    }
    case RetailBlockType::ammo: {
        SaveAmmo ammo;
        ammo.type = integer();
        ammo.context = integer();
        ammo.count = integer();
        value = ammo;
        size = 20;
        break;
    }
    case RetailBlockType::position: {
        SavePosition position;
        for (auto& component : position) {
            // DataStream::ReadFloat keeps the bits (a short read leaves an unused value).
            const auto bits = readWord();
            std::memcpy(&component, &bits, sizeof bits);
        }
        value = position;
        size = 20;
        break;
    }
    case RetailBlockType::weapon: {
        SaveWeapon weapon;
        weapon.id = integer();
        weapon.clipSize = integer();
        weapon.clip = integer();
        weapon.context = integer();
        const auto at = offset;
        weapon.locked = take(1) ? bytes[at] : 0;   // Stream::Read (a short read is never applied)
        value = weapon;
        size = 25;
        break;
    }
    case RetailBlockType::text: {
        // BlockString::Read 0x3434b1: length, then new char[length + 1] and Read(length) when
        // length > 0; nothing more for a negative length.
        const auto length = integer();
        std::string text;
        if (length >= stringLimit)
            throw RetailSaveError("Unsupported retail save string length " + std::to_string(length) + '.');
        if (length > 0) {
            const auto at = offset;
            const auto taken = take(static_cast<size_t>(length));
            text.assign(reinterpret_cast<const char*>(bytes.data() + at), taken);
        }
        value = std::move(text);
        size = static_cast<int32_t>(uint32_t(12) + static_cast<uint32_t>(length));
        break;
    }
    }
    return static_cast<int64_t>(offset - start) == size;
}

bool RetailPersistenceReader::seekBlock(int32_t id)
{
    std::set<size_t> visited;
    int32_t found, payloadSize;
    while (peekBlock(found, payloadSize)) {
        if (found == id) return true;
        // Seek(Block::Size() + payloadSize, SEEK_CUR).
        const auto step = static_cast<int32_t>(uint32_t(8) + static_cast<uint32_t>(payloadSize));
        const auto next = static_cast<int64_t>(offset) + step;
        if (next < 0) throw RetailSaveError("Persistence::SeekBlock seeks before the start of the file.");
        if (!visited.insert(offset).second)
            throw RetailSaveError("Persistence::SeekBlock does not terminate on this file.");
        offset = static_cast<size_t>(next);
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// SaveGame.cpp

std::optional<SaveBytes> retailSampleAndSave(RetailSaveSource& source)
{
    if (!source.gameLoaded()) return std::nullopt;
    SaveBytes file;
    const auto put = [&](int32_t id, const SaveValue& value) { writeRetailBlock(file, id, value); };
    const auto flag = [&](RetailSaveFlag which) {
        put(static_cast<int32_t>(which), int32_t{source.flag(which)});
    };
    put(-1, int32_t{windowsOpeningCheckpointVersion});   // 0x30500
    // Root scripts that have left state 0, with their context.
    for (int32_t id = 0; id < source.scriptCount(); ++id)
        if (const auto context = source.savedScript(id)) put(15, SavePair{id, *context});
    put(1, source.cash());
    for (int32_t context = 0; context < 2; ++context) {
        for (int32_t type = 0; type < 7; ++type) put(3, SaveAmmo{type, context, source.ammo(type, context)});
        for (int32_t id = 0; id < 10; ++id) {
            const auto weapon = source.weapon(id, context);
            put(2, SaveWeapon{id, weapon.clipSize, weapon.clip, context, uint8_t{weapon.locked}});
        }
        put(17, SavePair{context, source.contextArmor(context)});
    }
    put(4, source.position());
    // GameObjectManager lists 0 and 1 go through SaveGame::SampleObject, which writes nothing.
    flag(RetailSaveFlag::callContactTutorial);
    flag(RetailSaveFlag::wantedTutorial);
    const auto stats = source.statCount();
    for (int32_t id = 0; id < stats; ++id) put(8, SavePair{id, source.stat(id)});
    flag(RetailSaveFlag::deathCutscene);
    flag(RetailSaveFlag::bustedCutscene);
    flag(RetailSaveFlag::failedMissionCutscene);
    put(12, source.context());
    put(13, source.weaponLimit());
    put(14, int32_t{source.playerFlag383()});
    const auto achievements = source.achievementCount();
    for (int32_t id = 0; id < achievements; ++id)
        if (source.achievementCompleted(id)) put(16, id);
    flag(RetailSaveFlag::cameraTutorial);
    flag(RetailSaveFlag::sniperTutorial);
    return file;
}

namespace {
void applyLoadedBlock(int32_t id, const SaveValue& value, RetailSaveTarget& target)
{
    const auto integer = [&] { return std::get<int32_t>(value); };
    const auto loaded = [&] { return target.gameLoaded(); };
    switch (id) {
    case -1: case 5: break;   // version and BlockString: read, not applied
    case 0:
        if (loaded() && target.findScript(integer())) target.completeScript(integer(), -1);
        break;
    case 1:
        if (loaded()) target.setCash(integer());
        break;
    case 2:
        if (loaded()) {
            const auto weapon = std::get<SaveWeapon>(value);
            target.restoreWeapon(weapon.id, weapon.context, weapon.clip, weapon.clipSize, !weapon.locked);
        }
        break;
    case 3:
        if (loaded()) {
            const auto ammo = std::get<SaveAmmo>(value);
            target.setAmmo(ammo.type, ammo.count, ammo.context);
        }
        break;
    case 4:
        if (loaded()) target.respawnAt(std::get<SavePosition>(value));
        break;
    case 6: case 7: case 9: case 10: case 11: case 18: case 19:
        if (loaded()) target.setFlag(static_cast<RetailSaveFlag>(id), integer() > 0);
        break;
    case 8: {
        // Applied in the menus too. The bound is a signed compare against s_statCount.
        const auto stat = std::get<SavePair>(value);
        if (stat.first >= target.statCount()) break;
        if (stat.first < 0)
            throw RetailSaveError("Retail save stat ID " + std::to_string(stat.first) + " precedes s_stats.");
        target.setStat(stat.first, stat.second);
        break;
    }
    case 12:
        if (loaded()) target.switchContext(integer());
        break;
    case 13:
        if (loaded()) target.limitToWeapon(integer());
        break;
    case 14:
        if (loaded()) target.setPlayerFlag383();   // whatever value was saved
        break;
    case 15:
        if (loaded()) {
            const auto script = std::get<SavePair>(value);
            if (target.findScript(script.first)) target.completeScript(script.first, script.second);
        }
        break;
    case 16:
        target.completeAchievement(integer());   // applied in the menus too
        break;
    case 17:
        // The pair's context is ignored: the value goes to the player's current context.
        if (loaded()) target.setActiveContextArmor(std::min<int32_t>(std::get<SavePair>(value).second, 200));
        break;
    }
}

void dropCompletedAchievementNotifications(RetailSaveTarget& target)
{
    while (target.hasNewCompletedAchievements()) target.popCompletedAchievement();
}
}

bool retailLoadAndApply(const SaveBytes& file, RetailSaveTarget& target)
{
    if (file.empty()) return false;
    if (target.gameLoaded()) {
        target.resetGame();
        target.lockAllWeapons();
    }
    RetailPersistenceReader reader(file);
    bool result = true;
    int32_t id, payloadSize;
    while (result && reader.peekBlock(id, payloadSize)) {
        const auto type = retailSaveBlockType(id);
        if (!type)
            throw RetailSaveError("SaveGame::LoadAndApply does not terminate on block ID " + std::to_string(id) + '.');
        SaveValue value;
        int32_t readId;
        result = reader.readBlock(*type, value, readId);
        if (result) applyLoadedBlock(id, value, target);
    }
    dropCompletedAchievementNotifications(target);
    return result;
}

bool applyRetailSaveBlocks(const std::vector<SaveBlock>& blocks, RetailSaveTarget& target)
{
    if (target.gameLoaded()) {
        target.resetGame();
        target.lockAllWeapons();
    }
    for (const auto& block : blocks)
        if (retailSaveBlockType(block.id)) applyLoadedBlock(block.id, block.value, target);
    dropCompletedAchievementNotifications(target);
    return true;
}

namespace {
// OG-765: SaveGame::SampleAndSave 0x344866 and Preferences::SampleAndSave 0x343902 return false when FileStream::IsValid
// 0x34eb7c says that the file could not be opened, and no caller in play reads that result: the game goes on. A disk
// that is full or a file that another program holds must therefore not end the frame. The old file stays as it was
// (replaceSaveFile writes a temporary file first).
bool writeSaveFile(const ResourceFileSystem& files, const char* filename, const SaveBytes& bytes, const char* place)
{
    try {
        files.replaceSaveFile(filename, bytes);
        return true;
    } catch (const std::runtime_error& error) {
        retailReportDeviation(place, std::string("The file ") + filename + " was not saved: " + error.what());
        return false;
    }
}
}

bool sampleAndSaveRetailGame(const ResourceFileSystem& files, RetailSaveSource& source, const char* filename)
{
    const auto file = retailSampleAndSave(source);
    if (!file) return false;
    return writeSaveFile(files, filename, *file, "SaveGame::SampleAndSave 0x344820");
}

bool loadAndApplyRetailGame(const ResourceFileSystem& files, RetailSaveTarget& target, const char* filename)
{
    const std::unique_ptr<IFileStream> stream(files.openSavedFile(filename));
    if (!stream) return false;
    SaveBytes file(static_cast<size_t>(stream->size()));
    if (file.size() > maxSaveBytes) throw RetailSaveError("Retail save exceeds the supported size.");
    stream->seek(0);
    if (!file.empty() && stream->read(file.data(), file.size()) != file.size())
        throw RetailSaveError("Could not read the retail save.");
    return retailLoadAndApply(file, target);
}

RetailSavedStateTarget::RetailSavedStateTarget(int32_t resetContext)
    : resetContext(resetContext), context(resetContext)
{
    if (resetContext < 0 || resetContext > 1) throw std::runtime_error("Invalid save player context.");
}

void RetailSavedStateTarget::resetGame()
{
    ++resets;
    state = RetailSavedState{};
    context = resetContext;
}

void RetailSavedStateTarget::lockAllWeapons()
{
    for (auto& [key, weapon] : state.weapons)
        if (key.first == context && key.second >= 1 && key.second <= 9) weapon.locked = 1; // 0x3319be..0x3319da
    for (auto& [key, count] : state.ammo)
        if (key.first == context) count = 0; // 0x3319dc..0x3319f6
}

void RetailSavedStateTarget::completeScript(int32_t id, int32_t scriptContext)
{
    auto& running = state.completedScripts;
    const auto script = std::find_if(running.begin(), running.end(), [&](const auto& entry) {
        return entry.script == id;
    });
    if (script != running.end()) script->context = scriptContext;
    else running.push_back({id, scriptContext});
}

void RetailSavedStateTarget::restoreWeapon(int32_t id, int32_t weaponContext, int32_t clip, int32_t clipSize,
                                           bool unlock)
{
    // lockAllWeapons ran first, so a weapon unlocked by an earlier block stays unlocked.
    const auto key = std::make_pair(weaponContext, id);
    const auto previous = state.weapons.find(key);
    const bool locked = !unlock && (previous == state.weapons.end() || previous->second.locked);
    state.weapons.insert_or_assign(key, SaveWeapon{id, clipSize, clip, weaponContext, uint8_t{locked}});
}

void RetailSavedStateTarget::setFlag(RetailSaveFlag flag, bool value)
{
    switch (flag) {
    case RetailSaveFlag::callContactTutorial: state.callContactTutorial = value; break;
    case RetailSaveFlag::wantedTutorial: state.wantedTutorial = value; break;
    case RetailSaveFlag::deathCutscene: state.deathCutscene = value; break;
    case RetailSaveFlag::bustedCutscene: state.bustedCutscene = value; break;
    case RetailSaveFlag::failedMissionCutscene: state.failedMissionCutscene = value; break;
    case RetailSaveFlag::cameraTutorial: state.cameraTutorial = value; break;
    case RetailSaveFlag::sniperTutorial: state.sniperTutorial = value; break;
    }
}

int32_t RetailSavedStateTarget::statCount()
{
    // No catalog: every non-negative stat ID is recorded.
    return std::numeric_limits<int32_t>::max();
}

void RetailSavedStateTarget::switchContext(int32_t value)
{
    if (value < 0 || value > 1) throw std::runtime_error("Invalid save player context.");
    context = value;
    state.context = value;
}

// ---------------------------------------------------------------------------------------------
// Preferences.cpp

SaveBytes retailPreferencesSampleAndSave(RetailPreferencesSource& source)
{
    const auto percent = [](float volume) {
        // (int)(100.0f * volume): __aeabi_fmul then __aeabi_f2iz 0x3439b6 / 0x3439d4 (retail_libgcc.h).
        return retailF2iz(100.0f * volume);
    };
    SaveBytes file;
    writeRetailBlock(file, -1, int32_t{windowsOpeningCheckpointVersion});
    writeRetailBlock(file, 0, source.steeringMode());
    writeRetailBlock(file, 1, source.throttleMode());
    writeRetailBlock(file, 2, source.languagePack());
    writeRetailBlock(file, 3, int32_t{source.scriptFlag4e()});
    writeRetailBlock(file, 4, percent(source.effectsVolume()));
    writeRetailBlock(file, 5, percent(source.musicVolume()));
    writeRetailBlock(file, 6, source.orientation());
    return file;
}

void sampleAndSaveRetailPreferences(const ResourceFileSystem& files, RetailPreferencesSource& source,
                                    const char* filename)
{
    // The original opens FileStream(filename, write) 0x3438fa first and writes each block as it samples it; the port
    // samples the same blocks into memory and replaces the file atomically (the sampleAndSaveRetailGame policy), so an
    // unbound owner's throw leaves the saved preferences as they were.
    const auto file = retailPreferencesSampleAndSave(source);
    (void)writeSaveFile(files, filename, file, "Preferences::SampleAndSave 0x3438e4");
}

bool retailPreferencesLoadAndApply(const SaveBytes& file, RetailPreferencesTarget& target)
{
    if (file.empty()) return false;
    RetailPersistenceReader reader(file);
    const auto read = [&](int32_t& value) {
        SaveValue block;
        int32_t id;
        const bool ok = reader.readBlock(RetailBlockType::integer, block, id);
        value = std::get<int32_t>(block);
        return ok;
    };
    // (float)((double)(float)percent * 0.01)
    const auto volume = [](int32_t percent) {
        return static_cast<float>(static_cast<double>(static_cast<float>(percent)) * 0.01);
    };
    const auto languagePack = [&](int32_t value) {
        const auto pack = static_cast<uint32_t>(value);
        target.loadPack(pack);
        target.switchPack(pack);
        target.enableAsianFont(value == 5);
        target.preloadGlyphs(true);
    };
    bool result = true;
    int32_t id, payloadSize, value;
    while (result && reader.peekBlock(id, payloadSize)) {
        switch (id) {
        case -1: result = read(value); break;
        case 0:
            if ((result = read(value))) target.setSteeringMode(value);
            break;
        case 1:
            if (read(value)) target.setThrottleMode(value);
            // The throttle case falls into the language case, whatever its read returned.
            [[fallthrough]];
        case 2:
            if ((result = read(value))) languagePack(value);
            break;
        case 3:
            if ((result = read(value))) target.setScriptFlag4e(value != 0);
            break;
        case 4:
            if ((result = read(value))) target.setSfxVolume(volume(value));
            break;
        case 5:
            if ((result = read(value))) target.setMusicVolume(volume(value));
            break;
        case 6:
            if ((result = read(value))) target.setOrientation(value);
            break;
        default:
            throw RetailSaveError("Preferences::LoadAndApply does not terminate on block ID " + std::to_string(id) + '.');
        }
    }
    return result;
}

int32_t retailPreferencesOrientation(const SaveBytes& file)
{
    if (file.empty()) return -1;
    RetailPersistenceReader reader(file);
    // Eight BlockInt reads whatever they return; the ID and value of a short read are zero-filled.
    for (int i = 0; i < 8; ++i) {
        SaveValue block;
        int32_t id;
        reader.readBlock(RetailBlockType::integer, block, id);
        if (id == 6) return std::get<int32_t>(block);
    }
    return -1;
}
