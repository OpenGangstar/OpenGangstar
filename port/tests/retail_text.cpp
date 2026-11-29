// OG-128 original StringManager. Synthetic checks always run: the loadPackSheet
// text transform on authored inputs and formatAmount over 1428 values for every
// currentPack (-1..5) and flag pair. With `--assets <dir>` every retail string
// pack (6 languages x 12 sheets) and TextStyles.gmap is loaded and compared with
// digests of the original ARM code executed under unicorn
// (port/build/reviews/OG-128/og128_oracle.py). No retail text is embedded.
#include "retail_text.h"

#include "filesystem.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
int failures = 0;

void check(bool condition, const std::string& what)
{
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << what << '\n';
    }
}

uint64_t fnv(const void* data, size_t size, uint64_t hash = 0xcbf29ce484222325ull)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 0x100000001b3ull;
    }
    return hash;
}

uint64_t fnvString(const std::string& text, uint64_t hash)
{
    return fnv(text.c_str(), text.size() + 1, hash);   // bytes plus the terminator
}

// Mirrors og128_oracle.py amountValues().
std::vector<int32_t> amountValues()
{
    std::vector<int32_t> values{0, 1, -1, 2147483647, INT32_MIN, -2147483647};
    int64_t p = 1;
    for (int i = 0; i < 10; ++i, p *= 10)
        for (int d = -1; d <= 1; ++d) {
            values.push_back(static_cast<int32_t>(p + d));
            values.push_back(static_cast<int32_t>(-(p + d)));
        }
    for (int64_t k = 1; k < 10; ++k) {
        p = 1;
        for (int i = 0; i < 9; ++i, p *= 10) {
            values.push_back(static_cast<int32_t>(k * p));
            values.push_back(static_cast<int32_t>(k * p - 1));
        }
    }
    uint32_t x = 0x12345678u;
    for (int i = 0; i < 600; ++i) {
        x = x * 1664525u + 1013904223u;
        const uint32_t v = x >> (x & 31u);
        values.push_back(static_cast<int32_t>(v));
        values.push_back(static_cast<int32_t>(v & 0x7fffffffu));
    }
    return values;
}

void synthetic()
{
    // Inputs authored for this test; outputs produced by the original
    // loadPackSheet 0x34b78d under the OG-128 oracle.
    const struct { const char* raw; const char* text; } cases[] = {
        {"a \\0b\\1 c", "a <font color=\"#FFFF33\">b</font> c"},
        {"x\\\\y", "x\\y"},
        {"x\\ny", "xy"},
        {"Hi !", "Hi&nbsp;!"},
        {"Hi  ?", "Hi &nbsp;?"},
        {"a;b", "a;b"},
        {"a|b", "a\x11" "b"},
        {" ?", "&nbsp;?"},
        {"?", "?"},
        {"\\2z", "z"},
        {"a ! b ?", "a&nbsp;! b&nbsp;?"},
        {"", ""},
        {"end\\\\", "end\\"},
        {"\xe6\x97\xa5\xe6\x9c\xac !", "\xe6\x97\xa5\xe6\x9c\xac&nbsp;!"},
        {"\\0 !", "<font color=\"#FFFF33\">&nbsp;!"},
        {"p\\0 ?\\1|q", "p<font color=\"#FFFF33\">&nbsp;?</font>\x11q"},
        {"w ;", "w&nbsp;;"},
        {"a\\\\0b", "a\\0b"},
    };
    for (const auto& c : cases)
        check(retailStringSheetText(c.raw) == c.text, std::string("transform ") + c.raw);
    bool threw = false;
    try { retailStringSheetText("lone\\"); } catch (const std::runtime_error&) { threw = true; }
    check(threw, "trailing lone escape rejects");
    threw = false;
    try { retailStringSheetText(std::string(1024, 'a')); } catch (const std::runtime_error&) { threw = true; }
    check(threw, "1024-byte string rejects");
    check(retailStringSheetText(std::string("ab\0|", 4)) == "ab", "text ends at embedded NUL");

    const auto values = amountValues();
    check(values.size() == 1428, "amount value count");
    check(fnv(values.data(), values.size() * sizeof(int32_t)) == 0x5b92c9b1c8f2dc49ull, "amount value digest");
    const struct { int32_t pack; int html, currency; uint64_t digest; } amounts[] = {
        {-1, 0, 0, 0x0e60be1ed7cc42beull}, {-1, 0, 1, 0x0e60be1ed7cc42beull},
        {-1, 1, 0, 0x0e60be1ed7cc42beull}, {-1, 1, 1, 0x0e60be1ed7cc42beull},
        {0, 0, 0, 0xeeb100ea3f6459e2ull}, {0, 0, 1, 0xf1b4db02cdfe376cull},
        {0, 1, 0, 0xeeb100ea3f6459e2ull}, {0, 1, 1, 0xf1b4db02cdfe376cull},
        {1, 0, 0, 0x4169eaa42fb15840ull}, {1, 0, 1, 0x4625c5f6d797dfe0ull},
        {1, 1, 0, 0xfdc9ac8baa5974ceull}, {1, 1, 1, 0x23bb5fdd0fedc2b2ull},
        {2, 0, 0, 0xe62b79e6ca4a29ccull}, {2, 0, 1, 0xc1bd3a2420e06b6cull},
        {2, 1, 0, 0xe62b79e6ca4a29ccull}, {2, 1, 1, 0x4311cde02990de90ull},
        {3, 0, 0, 0x4169eaa42fb15840ull}, {3, 0, 1, 0x0018eba1f543492eull},
        {3, 1, 0, 0xfdc9ac8baa5974ceull}, {3, 1, 1, 0x1ac6fb07e1dbf4b4ull},
        {4, 0, 0, 0xb279aa48faa507c6ull}, {4, 0, 1, 0x6cf05870b3bf3c72ull},
        {4, 1, 0, 0xec0f7e87c7a04200ull}, {4, 1, 1, 0xe858af0c96234120ull},
        {5, 0, 0, 0xe62b79e6ca4a29ccull}, {5, 0, 1, 0xc1bd3a2420e06b6cull},
        {5, 1, 0, 0xe62b79e6ca4a29ccull}, {5, 1, 1, 0x4311cde02990de90ull},
    };
    for (const auto& a : amounts) {
        uint64_t hash = 0xcbf29ce484222325ull;
        for (const auto value : values)
            hash = fnvString(retailFormatAmount(a.pack, value, a.html != 0, a.currency != 0), hash);
        check(hash == a.digest, "formatAmount pack " + std::to_string(a.pack) + " html " +
              std::to_string(a.html) + " currency " + std::to_string(a.currency));
    }
    // Spot values from the same oracle run.
    check(retailFormatAmount(0, 2147483647, true, true) == "$2,147,483,647", "english grouping");
    check(retailFormatAmount(4, 2147483647, true, true) == "2&nbsp;147&nbsp;483&nbsp;647$", "italian html");
    check(retailFormatAmount(1, 9999, false, true) == "9999 $", "french below 10000");
    check(retailFormatAmount(1, 10000, false, true) == "10 000 $", "french grouping");
    check(retailFormatAmount(0, -1, true, true) == "$/", "negative digit arithmetic");
}

void retail(const std::filesystem::path& root)
{
    struct Sheet { unsigned pack, sheet, count; size_t bytes; uint64_t digest; };
    static const Sheet sheets[] = {
        {0, 0, 131, 9270, 0xc130487cd14b5c85ull}, {0, 1, 131, 3284, 0xabce22ded064fab9ull},
        {0, 2, 0, 0, 0}, {0, 3, 250, 6162, 0x96fcf933ee9d495cull},
        {0, 4, 241, 13239, 0x735915bc218adeacull}, {0, 5, 4, 68, 0x1aacca97f2d14bd7ull},
        {0, 6, 187, 9910, 0x2ac5e19c8006fabeull}, {0, 7, 156, 8024, 0x3b247e44c847afd0ull},
        {0, 8, 106, 7370, 0xe249ebad4af3ba69ull}, {0, 9, 114, 6808, 0xc6aaec34bf5d214dull},
        {0, 10, 176, 11981, 0x7b54e0691c51841eull}, {0, 11, 282, 4666, 0x0a7dd24448948d36ull},
        {1, 0, 131, 9250, 0xcb0acbe2dae7d389ull}, {1, 1, 131, 3566, 0x2f1e859ac692785aull},
        {1, 2, 0, 0, 0}, {1, 3, 250, 6940, 0x6cf07b21cec4dbeaull},
        {1, 4, 241, 14922, 0x04e26fb8de7bbb6full}, {1, 5, 4, 73, 0x60daf3d907493cc7ull},
        {1, 6, 187, 10512, 0x4d78f315ae5596aeull}, {1, 7, 156, 9176, 0x0d5232e1ef797b70ull},
        {1, 8, 106, 7730, 0xd42c2d798e030b45ull}, {1, 9, 114, 6731, 0xc0ee832c030d718bull},
        {1, 10, 176, 12667, 0x910eab943c794342ull}, {1, 11, 282, 4796, 0x4ad1fb7a3adb24baull},
        {2, 0, 131, 9970, 0x09d189583f28be93ull}, {2, 1, 131, 3723, 0xc7d39abe3bc00986ull},
        {2, 2, 0, 0, 0}, {2, 3, 250, 6889, 0xc826da2b38bed6f9ull},
        {2, 4, 241, 15382, 0x710a2802b8a666dfull}, {2, 5, 4, 67, 0x7a66fa4d196bb4acull},
        {2, 6, 187, 11423, 0xd3fc32391c2141ddull}, {2, 7, 156, 9595, 0xabdd971b9ba29582ull},
        {2, 8, 106, 8078, 0x3acf0a3f35818f0bull}, {2, 9, 114, 7493, 0x7a1202f8144a1b46ull},
        {2, 10, 176, 13623, 0xe3f7289254b990a1ull}, {2, 11, 282, 4738, 0x29e58af07f2ad6daull},
        {3, 0, 131, 10375, 0x3053d6dca820b0cdull}, {3, 1, 131, 3608, 0x45663c4566528f75ull},
        {3, 2, 0, 0, 0}, {3, 3, 250, 6966, 0x264d748eab64e878ull},
        {3, 4, 241, 15046, 0x9e7149807e76c1e0ull}, {3, 5, 4, 72, 0x738d65c20de3a476ull},
        {3, 6, 187, 10876, 0x55414d9a34b4deadull}, {3, 7, 156, 9039, 0x8754a8f70b0ee23aull},
        {3, 8, 106, 7936, 0x152bdf2631f5119cull}, {3, 9, 114, 7520, 0xebfd51c774ae8504ull},
        {3, 10, 176, 12920, 0x14f73445ebaaca4full}, {3, 11, 282, 4912, 0x8ddc167a0e7900efull},
        {4, 0, 131, 9388, 0x753625c4912ad46aull}, {4, 1, 131, 3550, 0x1ad393359b49e24dull},
        {4, 2, 0, 0, 0}, {4, 3, 250, 6618, 0x6ae4aa8ec84ef950ull},
        {4, 4, 241, 13675, 0x3ce5ef589cbcc383ull}, {4, 5, 4, 78, 0x242a586ee6e318aaull},
        {4, 6, 187, 9398, 0xad05ddfca5c462ecull}, {4, 7, 156, 8113, 0xa3a667b787c52500ull},
        {4, 8, 106, 7614, 0x88fd34b1ba85636cull}, {4, 9, 114, 6522, 0xbccc3ba7a594df63ull},
        {4, 10, 176, 11564, 0x608197bb2a490cdbull}, {4, 11, 282, 4830, 0xb8849b88517a93dbull},
        {5, 0, 131, 14968, 0x62fc0ada2b364c9full}, {5, 1, 131, 4729, 0x08316f4da698cf76ull},
        {5, 2, 0, 0, 0}, {5, 3, 250, 8566, 0xc84724b3ee841782ull},
        {5, 4, 241, 20983, 0x894dd9918979e00aull}, {5, 5, 4, 92, 0xe9b0696633ddf725ull},
        {5, 6, 187, 16197, 0xf4e4a95ba24ac34eull}, {5, 7, 156, 13233, 0xf7c9306bc1eee6c3ull},
        {5, 8, 106, 11426, 0x24558a1452ca6ac3ull}, {5, 9, 114, 10035, 0x2c20e2c5bad6d12full},
        {5, 10, 176, 19720, 0x268a37c6afe252f5ull}, {5, 11, 282, 5550, 0x415072959b198dc4ull},
    };
    ResourceFileSystem files(root);
    uint64_t total = 0xcbf29ce484222325ull;
    size_t strings = 0, loaded = 0;
    for (unsigned pack = 0; pack < retailStringPackCount; ++pack) {
        RetailStringManager manager(files);
        check(!manager.switchPack(pack), "switchPack refuses an unloaded pack");
        for (unsigned sheet = 0; sheet < retailStringSheets.size(); ++sheet) {
            const auto& expected = sheets[pack * 12 + sheet];
            const auto name = std::to_string(pack) + "/" + std::to_string(sheet);
            const bool ok = manager.loadPackSheet(pack, sheet);
            check(ok == (expected.count != 0), "loadPackSheet result " + name);
            if (!ok) {
                check(!manager.isPackSheetLoaded(pack, sheet), "absent sheet stays unloaded " + name);
                continue;
            }
            const auto& table = *manager.sheet(pack, sheet);
            uint64_t hash = 0xcbf29ce484222325ull;
            size_t bytes = 0;
            for (const auto& text : table) {
                hash = fnvString(text, hash);
                bytes += text.size();
            }
            check(table.size() == expected.count, "string count " + name);
            check(bytes == expected.bytes, "string bytes " + name);
            check(hash == expected.digest, "string digest " + name);
            struct { uint32_t pack, sheet; uint64_t hash; } key{pack, sheet, hash};
            total = fnv(&key, sizeof(key), total);
            strings += table.size();
            ++loaded;
        }
        check(manager.switchPack(pack) && manager.currentPack() == static_cast<int32_t>(pack), "switchPack");
        for (unsigned sheet = 0; sheet < retailStringSheets.size(); ++sheet) {
            const auto* table = manager.sheet(pack, sheet);
            const int base = static_cast<int>(sheet << 12);
            if (!table) {
                check(manager.getString(base) == nullptr, "getString on absent sheet");
                continue;
            }
            for (size_t i = 0; i < table->size(); ++i)
                check(manager.getString(base | static_cast<int>(i)) == (*table)[i].c_str(), "getString id");
            check(manager.getString(0x7fff0000 | base) == (*table)[0].c_str(), "getString masks high id bits");
            check(manager.getString(base | static_cast<int>(table->size())) == nullptr, "getString past count");
        }
        check(manager.getString(12 << 12) == nullptr, "getString sheet 12");
        check(manager.getNumberOfLoadedPack() == 1, "one pack loaded");
        manager.unloadPack(pack);
        check(!manager.isPackLoaded(pack) && !manager.isPackSheetLoaded(pack, 3), "unloadPack");
    }
    check(loaded == 66 && strings == 10668, "retail sheet and string totals");
    check(total == 0x0473be17c66ad363ull, "all-pack digest");

    RetailStringManager lazy(files);
    check(lazy.loadPack(0) == 0 && lazy.switchPack(0), "loadPack loads sheet 0");
    check(!lazy.isPackSheetLoaded(0, 3), "loadPack loads only sheet 0");
    const char* first = lazy.getString(0x3000);
    check(lazy.isPackSheetLoaded(0, 3) && first == lazy.sheet(0, 3)->front().c_str(), "getString loads lazily");

    RetailStringManager styled(files);
    styled.loadStyles(retailTextStylesPath);
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto& s : styled.styles()) {
        unsigned char record[31];
        size_t at = 0;
        const auto put = [&](const void* p, size_t n) { std::memcpy(record + at, p, n); at += n; };
        const uint8_t b12 = s.unknown12, b36 = s.unknown36, b37 = s.unknown37;
        put(&s.unknown0, 4); put(&s.fontSize, 4); put(&b12, 1);
        put(&s.unknown16, 4); put(&s.unknown20, 4); put(&s.unknown24, 4); put(&s.unknown28, 4); put(&s.unknown32, 4);
        put(&b36, 1); put(&b37, 1);
        hash = fnv(record, sizeof(record), hash);
        hash = fnvString(s.fontName, hash);
    }
    check(styled.styles().size() == 14, "text style count");
    check(hash == 0x9184520d61f50e1full, "text style digest");
    std::cout << "retail: " << loaded << " sheets, " << strings << " strings, "
              << styled.styles().size() << " styles\n";
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        synthetic();
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") retail(argv[i + 1]);
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
    if (failures) return 1;
    std::cout << "retail_text: ok\n";
    return 0;
}
