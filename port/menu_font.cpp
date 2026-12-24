#include "menu_font.h"
#include "menu_raster.h"

#include "FileSystemBase.h"
#include "IFileStream.h"
#include "gameswf/gameswf_font.h"

#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <optional>

namespace {
constexpr char fontName[] = "GROBOLDpro";

// Every device font of the original is one retail face, whatever name, bold or italic the SWF font carries (OG-714).
// The get_fontfile callback 0x2e48e8 (MenuManager::setup hands it to RenderFX) answers "%sfont01.ttf", or "%sfont02.ttf"
// while MenuManager +0x198 (the Asian font) is set, and reads none of its other arguments; glyph_provider::get_char_image
// 0x3b3bfc then renders the character with that FreeType face (FT_Set_Pixel_Sizes, FT_Load_Char with FT_LOAD_RENDER) and
// synthesizes no bold or italic. So newmenu.swf's "GROBOLDpro" (font 187), "Arial" (font 20) and "Times New Roman" (font
// 234, the bold flag set, no glyphs: the About page) all show GROBOLDpro. font02.ttf holds every character of font01.ttf
// with the same EM, ascent and descent, so this provider loads it alone.
// Port choice: a character that font02.ttf lacks is drawn from Unifont (fontall.ttf, a retail file); the original draws
// the face's .notdef box there. Of the string tables only five characters of the Japanese ones need it.

HANDLE loadFont(FileSystemBase& assets, const char* path, unsigned limit)
{
    const std::unique_ptr<IFileStream> file(assets.openResource(path));
    if (!file || !file->size() || file->size() > limit) return nullptr;
    std::vector<unsigned char> bytes(static_cast<size_t>(file->size()));
    if (file->read(bytes.data(), bytes.size()) != bytes.size()) return nullptr;
    DWORD faces = 0;
    return AddFontMemResourceEx(bytes.data(), static_cast<DWORD>(bytes.size()), nullptr, &faces);
}

class MenuFont final : public gameswf::glyph_provider {
public:
    explicit MenuFont(FileSystemBase& assets) : assets(assets)
    {
        resource = loadFont(assets, "font02.ttf", 1024 * 1024);
        if (resource) dc = CreateCompatibleDC(nullptr);
    }

    ~MenuFont() override
    {
        if (dc) DeleteDC(dc);
        if (fallback) RemoveFontMemResourceEx(fallback);
        if (resource) RemoveFontMemResourceEx(resource);
    }

    bool ready() const { return dc != nullptr; }

    // face->units_per_EM (get_units_per_em 0x3b207a) and ascender - descender (get_height 0x3b25c0) of the FreeType
    // face, that is head.unitsPerEm and hhea's ascender - descender. GDI's own ascent and descent are the OS/2 win
    // values, which are larger.
    bool metrics(float* unitsPerEm, float* height)
    {
        if (!faceHeight) {
            const auto font = createFace(1024, L"GROBOLDpro");
            if (!font) return false;
            const auto previous = SelectObject(dc, font);
            const bool selected = previous && previous != HGDI_ERROR;
            constexpr DWORD head = 0x64616568, hhea = 0x61656868; // the table tags as GetFontData reads them
            unsigned char em[2]{}, line[4]{};
            const bool ok = selected && GetFontData(dc, head, 18, em, sizeof em) == sizeof em &&
                            GetFontData(dc, hhea, 4, line, sizeof line) == sizeof line;
            if (selected) SelectObject(dc, previous);
            DeleteObject(font);
            const auto word = [](const unsigned char* at) { return static_cast<int16_t>(at[0] << 8 | at[1]); };
            if (!ok || word(em) <= 0) return false;
            faceEm = word(em);
            faceHeight = static_cast<float>(word(line) - word(line + 2));
        }
        *unitsPerEm = faceEm;
        *height = *faceHeight;
        return true;
    }

    gameswf::bitmap_info* get_char_image(gameswf::character_def*, Uint16 code, const tu_string&, bool, bool, int size,
                                         gameswf::rect* bounds, float* advance) override
    {
        if (size <= 0 || size > 96) return nullptr;
        auto* glyph = rasterGlyph(code, size, bounds, advance, L"GROBOLDpro");
        if (glyph) return glyph;
        if (!triedFallback) {
            triedFallback = true;
            fallback = loadFont(assets, "fontall.ttf", 32 * 1024 * 1024);
        }
        return fallback ? rasterGlyph(code, size, bounds, advance, L"unifont") : nullptr;
    }

private:
    static HFONT createFace(int size, const wchar_t* family)
    {
        return CreateFontW(-size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS,
                           CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, family);
    }

    gameswf::bitmap_info* rasterGlyph(Uint16 code, int size, gameswf::rect* bounds, float* advance,
                                      const wchar_t* family)
    {
        const auto face = createFace(size, family);
        if (!face) return nullptr;
        const auto previous = SelectObject(dc, face);
        if (!previous || previous == HGDI_ERROR) {
            DeleteObject(face);
            return nullptr;
        }

        GLYPHMETRICS metrics{};
        const MAT2 identity{{0, 1}, {}, {}, {0, 1}};
        const wchar_t text = code;
        WORD index = 0xffff;
        const auto mapped = GetGlyphIndicesW(dc, &text, 1, &index, GGI_MARK_NONEXISTING_GLYPHS);
        const auto format = GGO_GRAY8_BITMAP | GGO_GLYPH_INDEX;
        const DWORD bytes = mapped != GDI_ERROR && index != 0xffff
            ? GetGlyphOutlineW(dc, index, format, &metrics, 0, nullptr, &identity) : GDI_ERROR;
        std::vector<unsigned char> gray;
        bool valid = bytes != GDI_ERROR;
        if (valid && bytes != 0) {
            gray.resize(bytes);
            valid = GetGlyphOutlineW(dc, index, format, &metrics, bytes, gray.data(),
                                     &identity) == bytes;
        }
        SelectObject(dc, previous);
        DeleteObject(face);
        if (!valid) return nullptr;

        const auto width = std::max(1u, metrics.gmBlackBoxX);
        const auto height = std::max(1u, metrics.gmBlackBoxY);
        Image image{width, height, std::vector<uint32_t>(size_t(width) * height)};
        const size_t pitch = (size_t(metrics.gmBlackBoxX) + 3) & ~size_t(3);
        if (!gray.empty()) {
            for (size_t y = 0; y < height; ++y) {
                for (size_t x = 0; x < width; ++x) {
                    const uint32_t alpha = gray[y * pitch + x] * 255u / 64u;
                    image.bgra[y * width + x] = alpha << 24 | 0xffffffu;
                }
            }
        }
        // GameSWF stores the baseline offset and sampled extent as texture coordinates.
        if (bounds) {
            bounds->m_x_min = -float(metrics.gmptGlyphOrigin.x) / width;
            bounds->m_y_min = float(metrics.gmptGlyphOrigin.y) / height;
            bounds->m_x_max = bounds->m_y_max = 1;
        }
        if (advance) *advance = float(metrics.gmCellIncX) * 1024 / size;
        return makeMenuBitmap(std::move(image));
    }

    FileSystemBase& assets;
    HANDLE resource = nullptr;
    HANDLE fallback = nullptr;
    HDC dc = nullptr;
    bool triedFallback = false;
    float faceEm = 0;
    std::optional<float> faceHeight;
};

MenuFont* installed = nullptr;
}

void installMenuFont(FileSystemBase& assets)
{
    auto provider = std::make_unique<MenuFont>(assets);
    if (provider->ready()) {
        installed = provider.get();
        gameswf::set_glyph_provider(provider.release());
    }
}

bool retailMenuFontMetrics(const char*, bool, bool, float* unitsPerEm, float* height)
{
    return installed && gameswf::get_glyph_provider() == installed && installed->metrics(unitsPerEm, height);
}

RetailCaptionFont::RetailCaptionFont(FileSystemBase& assets, RetailLanguage language)
    : face(language == RetailLanguage::japanese ? L"unifont" : L"GROBOLDpro"),
      resource(language == RetailLanguage::japanese
          ? loadFont(assets, "fontall.ttf", 32 * 1024 * 1024)
          : loadFont(assets, "font02.ttf", 1024 * 1024))
{
}

RetailCaptionFont::~RetailCaptionFont()
{
    if (resource) RemoveFontMemResourceEx(resource);
}

gameswf::font* load_opengangstar_font(gameswf::player* owner)
{
    if (!gameswf::get_glyph_provider()) return nullptr;
    auto* face = new gameswf::font(owner);
    face->set_name(fontName);
    return face;
}
