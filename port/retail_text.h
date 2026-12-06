#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class FileSystemBase;

enum class RetailLanguage { english, french, german, italian, japanese, spanish };

// StringManager::LANGUAGES order: the index into this array is the original pack id.
inline constexpr std::array retailLanguagePacks{
    RetailLanguage::english, RetailLanguage::french, RetailLanguage::german,
    RetailLanguage::spanish, RetailLanguage::italian, RetailLanguage::japanese
};

std::optional<RetailLanguage> retailLanguage(std::string_view name);
const char* retailLanguageName(RetailLanguage language);
// The one retail string-table decoder (retail_text.cpp): u16 LE count, then count
// u16 LE length-prefixed byte strings. Returns the raw (unprocessed) strings, or
// none when the file is absent. Production reads them only through
// RetailStringManager, whose loadPackSheet is the only text transform applied.
std::vector<std::string> readRetailStrings(FileSystemBase& assets, const std::string& path);

// ---- Original StringManager (StringManager.cpp, 0x34b2c5..0x34c085). See TEXT.md.

// StringManager::SHEETS: sheet index s of string id ((id >> 12) & 15) loads
// "<SHEETS[s]>.<LANGUAGES[pack]>". Retail ships no mtf_info.* files.
inline constexpr std::array<const char*, 12> retailStringSheets{
    "ch6y", "menu", "mtf_info", "global", "ch2", "init",
    "ch3", "ch4", "ch5", "ch6m", "ch7", "about"
};
inline constexpr unsigned retailStringPackCount = 6;
inline constexpr char retailAutoLineFeed = 17;   // MenuManager::getCharAutoLineFeed 0x2e3f2d

unsigned retailLanguagePack(RetailLanguage language);   // index into retailLanguagePacks

// The per-string transform of loadPackSheet 0x34b78d: "\0" -> <font color="#FFFF33">,
// "\1" -> </font>, "\\" -> "\", any other "\x" pair is dropped; a space directly
// before '?', '!' or ';' becomes "&nbsp;"; '|' -> retailAutoLineFeed. Text after an
// embedded NUL is ignored (C string). Throws for a trailing lone '\' (the original
// then reads past the string into its static buffer) and for strings of 1024 or
// more bytes (the original's static 1024-byte buffers overflow); retail has neither.
std::string retailStringSheetText(std::string_view raw);

// Structs::TextStyle::Read 0x34b649: 40-byte record, field names from the
// decompiled header (only fontName/fontSize are named there). See TEXT.md.
struct RetailTextStyle {
    int32_t unknown0 = 0;      // ReadInt (ARGB-shaped in retail data)
    std::string fontName;      // ReadAndAllocateString
    int32_t fontSize = 0;      // ReadInt
    bool unknown12 = false;    // ReadBoolean
    int32_t unknown16 = 0, unknown20 = 0, unknown24 = 0, unknown28 = 0, unknown32 = 0;
    bool unknown36 = false, unknown37 = false;
};
inline constexpr const char* retailTextStylesPath = "./TextStyles.gmap";   // Application::init

// formatAmount 0x34b3c5 for a given StringManager::currentPack (-1 before any switchPack).
std::string retailFormatAmount(int32_t currentPack, int amount, bool html, bool currency);

class RetailStringManager {
public:
    explicit RetailStringManager(FileSystemBase& assets);   // ctor 0x34b745: currentPack -1

    bool isPackLoaded(unsigned pack) const;                     // 0x34b2c5 (sheet 0 loaded)
    bool isPackSheetLoaded(unsigned pack, unsigned sheet) const;// 0x34b2d9
    int getNumberOfLoadedPack() const;                          // 0x34b2f1
    bool switchPack(unsigned pack);                             // 0x34b315
    int loadPack(unsigned pack);                                // 0x34bb9d (always 0)
    // 0x34b78d: false when the file is absent (the sheet stays unloaded).
    bool loadPackSheet(unsigned pack, unsigned sheet);
    void unloadPack(unsigned pack);                             // 0x34b619
    void unloadPackSheet(unsigned pack, unsigned sheet);        // 0x34b5a5
    // 0x34bb5d: sheet (id >> 12) & 15, index id & 0xfff, lazily loading the sheet
    // of the current pack. nullptr only for index == count (the sheet's NULL
    // terminator). OG-394: a sheet >= 12 is the next pack's sheet - 12 word, read
    // only when that sheet is loaded; every other out-of-bounds read (no current
    // pack, absent file, index > count, id -1 in retail) throws std::logic_error
    // naming the original's read (retail_text.cpp, TEXT.md).
    const char* getString(int id) const;
    // 0x34b3c5. Group separator and currency placement follow currentPack.
    std::string formatAmount(int amount, bool html, bool currency) const;
    // 0x34bd51: appends every framed TextStyle record of a big-endian DataStream.
    void loadStyles(const char* name);

    int32_t currentPack() const { return pack; }
    const std::vector<std::string>* sheet(unsigned pack, unsigned sheet) const;
    const std::vector<RetailTextStyle>& styles() const { return textStyles; }

private:
    FileSystemBase& assets;
    int32_t pack = -1;
    mutable std::array<std::array<std::optional<std::vector<std::string>>, 12>, 6> sheets;
    std::vector<RetailTextStyle> textStyles;
};
