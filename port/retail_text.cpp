// Original StringManager (StringManager.cpp 0x34b2c5..0x34c085). This file owns the
// string tables: readRetailStrings is their only decoder, and loadPackSheet's text
// transform, id resolution and formatAmount follow it. The style records are
// decoded only by CityDataStream (city_assets.cpp); this file adds their framing.
#include "retail_text.h"

#include "city_assets.h"
#include "FileSystemBase.h"
#include "IFileStream.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <memory>
#include <stdexcept>

std::vector<std::string> readRetailStrings(FileSystemBase& assets, const std::string& path)
{
    const std::unique_ptr<IFileStream> file(assets.openResource(path.c_str()));
    if (!file) return {};
    if (file->size() < 2 || file->size() > 1024 * 1024)
        throw std::runtime_error("Invalid retail string table size for " + path);
    std::vector<unsigned char> bytes(static_cast<size_t>(file->size()));
    if (file->read(bytes.data(), bytes.size()) != bytes.size())
        throw std::runtime_error("Could not read retail string table " + path);

    size_t offset = 0;
    const auto readLength = [&] {
        if (bytes.size() - offset < 2) throw std::runtime_error("Truncated retail string table " + path);
        const unsigned length = bytes[offset] | (unsigned(bytes[offset + 1]) << 8);
        offset += 2;
        return length;
    };
    const unsigned count = readLength();
    std::vector<std::string> strings;
    strings.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        const auto length = readLength();
        if (length > bytes.size() - offset)
            throw std::runtime_error("Truncated retail string in " + path);
        const auto* text = reinterpret_cast<const char*>(bytes.data() + offset);
        if (length && (std::find(text, text + length, '\0') != text + length ||
            !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, length, nullptr, 0)))
            throw std::runtime_error("Invalid UTF-8 in retail string table " + path);
        strings.emplace_back(text, length);
        offset += length;
    }
    if (offset != bytes.size() || strings.empty())
        throw std::runtime_error("Invalid retail string table " + path);
    return strings;
}

unsigned retailLanguagePack(RetailLanguage language)
{
    const auto found = std::find(retailLanguagePacks.begin(), retailLanguagePacks.end(), language);
    if (found == retailLanguagePacks.end()) throw std::invalid_argument("Unknown retail language pack.");
    return static_cast<unsigned>(found - retailLanguagePacks.begin());
}

std::string retailStringSheetText(std::string_view raw)
{
    // StreamReader::readStringEx into a static 1024-byte source buffer, then
    // source[length] = 0; strchrs() sees it as a C string.
    if (raw.size() >= 1024) throw std::runtime_error("Retail string exceeds StringManager buffer");
    const auto text = raw.substr(0, std::min(raw.find('\0'), raw.size()));
    static constexpr std::string_view fontOpen = "<font color=\"#FFFF33\">";
    static constexpr std::string_view fontClose = "</font>";
    static constexpr std::string_view nbsp = "&nbsp;";
    std::string out;
    size_t last = 0;
    for (auto found = text.find_first_of("\\?!;|"); found != std::string_view::npos;
         found = text.find_first_of("\\?!;|", last)) {
        out.append(text.substr(last, found - last));
        switch (text[found]) {
        case '\\':
            if (++found == text.size())
                throw std::runtime_error("Retail string ends in a lone escape");
            if (text[found] == '0') out += fontOpen;
            else if (text[found] == '1') out += fontClose;
            else if (text[found] == '\\') out += '\\';
            break;
        case '?': case '!': case ';':
            if (!out.empty() && out.back() == ' ') {
                out.pop_back();
                out += nbsp;
            }
            out += text[found];
            break;
        case '|':
            out += retailAutoLineFeed;
            break;
        }
        last = found + 1;
    }
    out.append(text.substr(last));
    if (out.size() >= 1024) throw std::runtime_error("Retail string exceeds StringManager buffer");
    return out;
}

RetailStringManager::RetailStringManager(FileSystemBase& assets) : assets(assets) {}

bool RetailStringManager::isPackLoaded(unsigned index) const
{
    return isPackSheetLoaded(index, 0);
}

bool RetailStringManager::isPackSheetLoaded(unsigned index, unsigned sheet) const
{
    return index < sheets.size() && sheet < sheets[index].size() && sheets[index][sheet].has_value();
}

int RetailStringManager::getNumberOfLoadedPack() const
{
    int count = 0;
    for (unsigned index = 0; index < retailStringPackCount; ++index) count += isPackLoaded(index);
    return count;
}

bool RetailStringManager::switchPack(unsigned index)
{
    if (!isPackLoaded(index)) return false;
    pack = static_cast<int32_t>(index);
    return true;
}

int RetailStringManager::loadPack(unsigned index)
{
    if (!isPackLoaded(index)) loadPackSheet(index, 0);
    return 0;
}

bool RetailStringManager::loadPackSheet(unsigned index, unsigned sheet)
{
    if (index >= retailStringPackCount || sheet >= retailStringSheets.size())
        throw std::out_of_range("Invalid StringManager pack sheet");
    // sprintf("%s.%s", SHEETS[sheet], LANGUAGES[pack]); a missing file returns 0.
    const auto path = std::string(retailStringSheets[sheet]) + '.' +
        retailLanguageName(retailLanguagePacks[index]);
    auto strings = readRetailStrings(assets, path);
    if (strings.empty()) return false;
    for (auto& text : strings) text = retailStringSheetText(text);
    // A previously loaded table is replaced (the original leaks it).
    sheets[index][sheet] = std::move(strings);
    return true;
}

void RetailStringManager::unloadPack(unsigned index)
{
    if (!isPackLoaded(index)) return;
    for (unsigned sheet = 0; sheet < retailStringSheets.size(); ++sheet) unloadPackSheet(index, sheet);
}

void RetailStringManager::unloadPackSheet(unsigned index, unsigned sheet)
{
    if (isPackSheetLoaded(index, sheet)) sheets[index][sheet].reset();
}

const std::vector<std::string>* RetailStringManager::sheet(unsigned index, unsigned sheet) const
{
    return isPackSheetLoaded(index, sheet) ? &*sheets[index][sheet] : nullptr;
}

const char* RetailStringManager::getString(int id) const
{
    const unsigned sheet = (static_cast<unsigned>(id) >> 12) & 15u;
    if (pack < 0 || static_cast<unsigned>(pack) >= retailStringPackCount || sheet >= retailStringSheets.size())
        return nullptr;
    const auto index = static_cast<unsigned>(pack);
    if (!isPackSheetLoaded(index, sheet))
        const_cast<RetailStringManager*>(this)->loadPackSheet(index, sheet);
    const auto* strings = this->sheet(index, sheet);
    const auto entry = static_cast<unsigned>(id) & 0xfffu;
    return strings && entry < strings->size() ? (*strings)[entry].c_str() : nullptr;
}

std::string RetailStringManager::formatAmount(int amount, bool html, bool currency) const
{
    return retailFormatAmount(pack, amount, html, currency);
}

std::string retailFormatAmount(int32_t pack, int amount, bool html, bool currency)
{
    // Digits are emitted least significant first with reversed group
    // separators, then strRev() turns the buffer around. Negative amounts keep
    // the original's truncating division, so digits fall below '0'.
    static constexpr std::string_view reversedNbsp = ";psbn&";
    std::string out;
    int remaining = amount;
    if (!amount) out += '0';
    else {
        int digits = 0;
        while (remaining) {
            const int quotient = remaining / 10;
            out += static_cast<char>(remaining - quotient * 10 + '0');
            remaining = quotient;
            if (++digits != 3) continue;
            if (remaining) switch (pack) {
            case 4:
                if (html) out += reversedNbsp; else out += ' ';
                break;
            case 2: case 5:
                out += '.';
                break;
            case 1: case 3:
                if (amount > 9999) {
                    if (html) out += reversedNbsp; else out += ' ';
                }
                break;
            case 0:
                out += ',';
                break;
            }
            digits = 0;
        }
    }
    if (currency && (pack == 0 || pack == 3)) out += '$';
    std::reverse(out.begin(), out.end());
    if (currency) switch (pack) {
    case 1: case 2: case 5:
        out += html ? "&nbsp;$" : " $";
        break;
    case 4:
        out += '$';
        break;
    }
    return out;
}

void RetailStringManager::loadStyles(const char* name)
{
    // ResStream(name, 1) over FileStream::Load, DataStream(BigEndian).
    const std::unique_ptr<IFileStream> file(assets.openResource(name));
    if (!file) throw std::runtime_error(std::string("Missing text styles ") + name);
    if (file->size() > 1024 * 1024) throw std::runtime_error(std::string("Invalid text styles size ") + name);
    std::vector<unsigned char> bytes(static_cast<size_t>(file->size()));
    if (file->read(bytes.data(), bytes.size()) != bytes.size())
        throw std::runtime_error(std::string("Could not read text styles ") + name);
    CityDataStream data(name, std::move(bytes));
    const int32_t count = data.readInt();
    for (int32_t i = 0; i < count; ++i) {
        const int32_t size = data.readInt();
        const auto end = static_cast<int64_t>(data.tell()) + size;
        RetailTextStyle style;   // TextStyle::Read 0x34b649
        style.unknown0 = data.readInt();
        style.fontName = data.readString();
        style.fontSize = data.readInt();
        style.unknown12 = data.readBoolean();
        style.unknown16 = data.readInt();
        style.unknown20 = data.readInt();
        style.unknown24 = data.readInt();
        style.unknown28 = data.readInt();
        style.unknown32 = data.readInt();
        style.unknown36 = data.readBoolean();
        style.unknown37 = data.readBoolean();
        if (static_cast<int64_t>(data.tell()) != end) data.seek(end);
        textStyles.push_back(std::move(style));
    }
}
