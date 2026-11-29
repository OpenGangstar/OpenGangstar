// OG-177: GameSWF blend modes (MATERIAL_RENDERERS.md, GAMESWF.md).
// The fixture is og177_oracle.py's execution of the original MaterialRenderer_GameSWF::onSetMaterial
// 0x3cbc95 (per MaterialTypeParam, with and without a texture) and render_handler_irrlicht::
// set_blend_mode 0x3cadd5. The pixel tests draw generated SWF movies through the patched fork and
// the menu raster and compare each pixel with the GL blend equation of the selected renderer.
// With --assets, the retail menu.swf and newmenu.swf are walked with the fork's loader stream
// (zlib inflater, open_tag / close_tag, matrix / cxform readers, nested DefineSprite tags) and
// every PlaceObject3 / DefineButton2 blend mode is reported.
#include "gameswf_ext.h"
#include "menu_raster.h"
#include "retail_material_renderer.h"

#include "base/tu_file.h"
#include "base/zlib_adapter.h"
#include "gameswf/gameswf.h"
#include "gameswf/gameswf_impl.h"
#include "gameswf/gameswf_player.h"
#include "gameswf/gameswf_root.h"
#include "gameswf/gameswf_stream.h"

#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// The game-side loaders the fork patches in cmake/GameSWF.cmake call: no exported bitmaps and no
// device font here (the scan reads tags only; the generated movies have neither).
namespace gameswf {
bitmap_info* load_opengangstar_bitmap(unsigned short) { return nullptr; }
}  // namespace gameswf
gameswf::font* load_opengangstar_font(gameswf::player*) { return nullptr; }

namespace {

const char* const original =
#include "menu_raster_oracle.inc"
    ;

int failures = 0;

void expect(bool condition, const std::string& message)
{
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

// ------------------------------------------------------------------ oracle fixture

uint32_t glEnum(const std::string& name)
{
    static const std::map<std::string, uint32_t> names{{"ZERO", 0}, {"ONE", 1}, {"SRC_COLOR", 0x300},
        {"ONE_MINUS_SRC_COLOR", 0x301}, {"SRC_ALPHA", 0x302}, {"ONE_MINUS_SRC_ALPHA", 0x303}, {"DST_COLOR", 0x306}};
    const auto found = names.find(name);
    if (found == names.end()) throw std::runtime_error("Unknown GL enum in the oracle fixture: " + name);
    return found->second;
}

void oracle()
{
    static constexpr const char* combine =
        "TEXTURE_ENV_MODE=COMBINE,COMBINE_ALPHA=REPLACE,SRC0_ALPHA=PREVIOUS,OPERAND0_ALPHA=SRC_ALPHA,"
        "COMBINE_RGB=MODULATE,SRC0_RGB=PREVIOUS,SRC1_RGB=PREVIOUS,OPERAND0_RGB=SRC_ALPHA,OPERAND1_RGB=SRC_COLOR";
    std::istringstream lines(original);
    std::string line;
    int onSet = 0, setBlend = 0;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        std::string kind;
        in >> kind;
        if (kind == "param") {
            float param = 0;
            int textured = 0;
            std::string textureWord, src, dst, blend, texture2d, unit0, unit1;
            in >> param >> textureWord >> textured >> src >> dst >> blend >> texture2d >> unit0 >> unit1;
            const auto state = retailGameSwfMaterialState(retailGameSwfMaterialTypeParam(param));
            const std::string where = "onSetMaterial 0x3cbc95 " + line;
            expect(blend == "blend=1", where + ": GL_BLEND enabled");
            if (src == "invalid") {
                expect(!state.blendFactors, where + ": the default case leaves the factors unchanged");
            } else {
                expect(state.blendFactors && state.blendSrc == glEnum(src) && state.blendDst == glEnum(dst),
                       where + ": blend factors");
            }
            expect(state.stage1Combine == (unit1.find(combine) != std::string::npos), where + ": GL_TEXTURE1 combiner");
            // Unit 1 samples (and so combines) only with the material texture bound.
            expect(texture2d == (textured ? "texture2d=1,1" : "texture2d=0,0"), where + ": unit 1 enabled iff textured");
            ++onSet;
        } else if (kind == "mode") {
            uint32_t mode = 0, start = 0, type = 0;
            float param = 0;
            std::string w1, w2, w3;
            in >> mode >> w1 >> start >> w2 >> type >> w3 >> param;
            RetailGameSwfMaterial material{start, 0.f};
            retailGameSwfSetBlendMode(material, mode, 27);
            expect(material.type == type && material.typeParam == param, "set_blend_mode 0x3cadd5 " + line);
            ++setBlend;
        }
    }
    expect(onSet == 34 && setBlend == 48, "oracle fixture covers 34 onSetMaterial and 48 set_blend_mode cases");
}

// ------------------------------------------------------------------ generated SWF movies

class Bits {
public:
    void u(uint32_t value, int count)
    {
        for (int i = count - 1; i >= 0; --i) {
            current = static_cast<uint8_t>((current << 1) | ((value >> i) & 1));
            if (++used == 8) flush();
        }
    }
    void s(int32_t value, int count) { u(static_cast<uint32_t>(value) & ((1u << count) - 1), count); }
    std::vector<uint8_t> done()
    {
        if (used) {
            current = static_cast<uint8_t>(current << (8 - used));
            flush();
        }
        return bytes;
    }

private:
    void flush()
    {
        bytes.push_back(current);
        current = 0;
        used = 0;
    }
    std::vector<uint8_t> bytes;
    uint8_t current = 0;
    int used = 0;
};

int signedBits(int32_t v)
{
    int n = 1;
    while (v < -(1 << (n - 1)) || v >= (1 << (n - 1))) ++n;
    return n;
}

struct Writer {
    std::vector<uint8_t> out;
    void u8(uint32_t v) { out.push_back(static_cast<uint8_t>(v)); }
    void u16(uint32_t v) { u8(v & 255); u8(v >> 8); }
    void u32(uint32_t v) { u16(v & 0xffff); u16(v >> 16); }
    void bytes(const std::vector<uint8_t>& b) { out.insert(out.end(), b.begin(), b.end()); }
    void rect(int32_t x0, int32_t x1, int32_t y0, int32_t y1)
    {
        const int n = std::max({signedBits(x0), signedBits(x1), signedBits(y0), signedBits(y1)});
        Bits b;
        b.u(static_cast<uint32_t>(n), 5);
        b.s(x0, n); b.s(x1, n); b.s(y0, n); b.s(y1, n);
        bytes(b.done());
    }
    // Scale (16.16) and translation (twips).
    void matrix(int32_t scale, int32_t tx = 0, int32_t ty = 0)
    {
        Bits b;
        if (scale != 0x10000) {
            const int n = signedBits(scale);
            b.u(1, 1); b.u(static_cast<uint32_t>(n), 5); b.s(scale, n); b.s(scale, n);
        } else {
            b.u(0, 1);
        }
        b.u(0, 1);
        const int n = std::max(signedBits(tx), signedBits(ty));
        b.u(static_cast<uint32_t>(n), 5); b.s(tx, n); b.s(ty, n);
        bytes(b.done());
    }
    // CXFORMWITHALPHA with add terms only.
    void cxformAdd(int32_t r, int32_t g, int32_t b_, int32_t a)
    {
        const int n = std::max({signedBits(r), signedBits(g), signedBits(b_), signedBits(a)});
        Bits b;
        b.u(1, 1); b.u(0, 1); b.u(static_cast<uint32_t>(n), 4);
        b.s(r, n); b.s(g, n); b.s(b_, n); b.s(a, n);
        bytes(b.done());
    }
};

void tag(Writer& w, uint32_t code, const std::vector<uint8_t>& body)
{
    w.u16((code << 6) | 63);
    w.u32(static_cast<uint32_t>(body.size()));
    w.bytes(body);
}

constexpr int stage = 20;          // pixels
constexpr int twips = stage * 20;

struct Fill {
    bool bitmap = false;
    uint8_t r = 0, g = 0, b = 0, a = 255; // solid colour or the bitmap's single opaque pixel
};

// DefineShape3: a rectangle x0..x1 (twips) over the whole height with one fill style.
std::vector<uint8_t> shape(uint16_t id, const Fill& fill, int32_t x0, int32_t x1, uint16_t bitmapId)
{
    Writer w;
    w.u16(id);
    w.rect(x0, x1, 0, twips);
    w.u8(1);
    if (fill.bitmap) {
        w.u8(0x41); // clipped bitmap
        w.u16(bitmapId);
        w.matrix(20 << 16, x0, 0);
    } else {
        w.u8(0x00);
        w.u8(fill.r); w.u8(fill.g); w.u8(fill.b); w.u8(fill.a);
    }
    w.u8(0); // line styles
    Bits b;
    b.u(1, 4); b.u(0, 4);
    // Style change: fill style 1 (right side of the clockwise outline), move to (x0, 0).
    b.u(0, 1); b.u(0, 1); b.u(0, 1); b.u(1, 1); b.u(0, 1); b.u(1, 1);
    const int mn = std::max(signedBits(x0), 1);
    b.u(static_cast<uint32_t>(mn), 5); b.s(x0, mn); b.s(0, mn);
    b.u(1, 1);
    const auto edge = [&](int32_t dx, int32_t dy) {
        const int n = std::max({signedBits(dx), signedBits(dy), 2});
        b.u(1, 1); b.u(1, 1); b.u(static_cast<uint32_t>(n - 2), 4); b.u(1, 1); b.s(dx, n); b.s(dy, n);
    };
    edge(x1 - x0, 0); edge(0, twips); edge(x0 - x1, 0); edge(0, -twips);
    b.u(0, 6);
    w.bytes(b.done());
    return w.out;
}

std::vector<uint8_t> bitmap(uint16_t id, const Fill& fill)
{
    const uint8_t argb[4] = {255, fill.r, fill.g, fill.b};
    uLongf size = compressBound(4);
    std::vector<uint8_t> packed(size);
    if (compress(packed.data(), &size, argb, 4) != Z_OK) throw std::runtime_error("zlib compress");
    packed.resize(size);
    Writer w;
    w.u16(id); w.u8(5); w.u16(1); w.u16(1);
    w.bytes(packed);
    return w.out;
}

// One display-list entry: PlaceObject3 with a character, an optional blend mode and clip depth,
// and an optional add-only colour transform.
struct Place {
    uint16_t character, depth;
    int blend = -1;
    uint16_t clipDepth = 0;
    int alphaAdd = 0;
};

std::vector<uint8_t> place(const Place& p)
{
    Writer w;
    uint8_t flags1 = 0x02 | 0x04;
    if (p.alphaAdd) flags1 |= 0x08;
    if (p.clipDepth) flags1 |= 0x40;
    w.u8(flags1);
    w.u8(p.blend >= 0 ? 0x02 : 0x00);
    w.u16(p.depth);
    w.u16(p.character);
    w.matrix(0x10000);
    if (p.alphaAdd) w.cxformAdd(0, 0, 0, p.alphaAdd);
    if (p.clipDepth) w.u16(p.clipDepth);
    if (p.blend >= 0) w.u8(static_cast<uint32_t>(p.blend));
    return w.out;
}

std::vector<uint8_t> sprite(uint16_t id, const std::vector<Place>& children)
{
    Writer w;
    w.u16(id); w.u16(1);
    for (const auto& child : children) tag(w, 70, place(child));
    tag(w, 1, {});
    tag(w, 0, {});
    return w.out;
}

struct Movie {
    std::vector<std::vector<uint8_t>> definitions; // complete tags
    std::vector<Place> root;
};

void addShape(Movie& m, uint16_t id, const Fill& fill, int32_t x0 = 0, int32_t x1 = twips)
{
    Writer w;
    if (fill.bitmap) {
        tag(w, 36, bitmap(static_cast<uint16_t>(id + 100), fill));
    }
    tag(w, 32, shape(id, fill, x0, x1, static_cast<uint16_t>(id + 100)));
    m.definitions.push_back(w.out);
}

void addSprite(Movie& m, uint16_t id, const std::vector<Place>& children)
{
    Writer w;
    tag(w, 39, sprite(id, children));
    m.definitions.push_back(w.out);
}

std::vector<uint8_t> swf(const Movie& m)
{
    Writer body;
    body.rect(0, twips, 0, twips);
    body.u16(30 << 8);
    body.u16(1);
    for (const auto& d : m.definitions) body.bytes(d);
    for (const auto& p : m.root) tag(body, 70, place(p));
    tag(body, 1, {});
    tag(body, 0, {});
    Writer file;
    file.u8('F'); file.u8('W'); file.u8('S'); file.u8(8);
    file.u32(static_cast<uint32_t>(8 + body.out.size()));
    file.bytes(body.out);
    return file.out;
}

std::map<std::string, std::vector<uint8_t>> files;

// The fork keeps global state per player: one player serves every load of the process.
gameswf::player& player()
{
    static gameswf::player instance;
    return instance;
}

tu_file* openFile(const char* path)
{
    const auto found = files.find(path);
    if (found == files.end()) return nullptr;
    return new tu_file(tu_file::memory_buffer, static_cast<int>(found->second.size()), found->second.data());
}

constexpr uint32_t background = 0xff806040u;

struct Drawn {
    Image frame;
    bool threw = false;
};

Drawn draw(MenuRaster& raster, const Movie& m, bool overlay = false)
{
    static int serial = 0;
    const std::string name = "og177_" + std::to_string(serial++) + ".swf";
    files[name] = swf(m);
    gameswf::gc_ptr<gameswf::root> root = player().load_file(name.c_str());
    if (!root.get_ptr()) throw std::runtime_error("The fork did not load the generated " + name);
    root->set_display_viewport(0, 0, stage, stage);
    root->advance(1.f / 30);
    Drawn result;
    try {
        if (overlay) {
            result.frame = raster.drawOverlay(*root.get_ptr(), stage, stage);
        } else {
            const Image bg{stage, stage, std::vector<uint32_t>(stage * stage, background)};
            result.frame = raster.draw(*root.get_ptr(), bg);
        }
    } catch (const std::runtime_error&) {
        result.threw = true;
    }
    return result;
}

uint32_t channel(uint32_t pixel, unsigned shift) { return (pixel >> shift) & 255; }

// The GL blend equations of the original renderers over one 8-bit channel. `textured`: the
// GL_TEXTURE1 combiner premultiplies the source colour by its alpha (GameSWF modes only).
uint32_t expected(int mode, uint32_t c, uint32_t a, uint32_t d, bool textured)
{
    const uint32_t s = (mode == 3 || mode == 4 || mode == 13) && textured ? (c * a + 127) / 255 : c;
    switch (mode) {
    case 3: return std::min<uint32_t>(255, (s * d + d * (255 - a) + 127) / 255);  // DST_COLOR, 1-SRC_ALPHA
    case 4: return std::min<uint32_t>(255, (s * 255 + d * (255 - s) + 127) / 255); // ONE, 1-SRC_COLOR
    case 13: return std::min<uint32_t>(255, (s * d + d * 255 + 127) / 255);        // DST_COLOR, ONE
    default: return (s * a + d * (255 - a) + 127) / 255;                           // type 25
    }
}

bool pixelIs(const Image& frame, int x, int y, int mode, const Fill& fill, uint32_t a, bool textured)
{
    const uint32_t p = frame.bgra[static_cast<size_t>(y) * frame.width + x];
    return channel(p, 16) == expected(mode, fill.r, a, channel(background, 16), textured) &&
           channel(p, 8) == expected(mode, fill.g, a, channel(background, 8), textured) &&
           channel(p, 0) == expected(mode, fill.b, a, channel(background, 0), textured);
}

std::string hexPixel(const Image& frame, int x, int y)
{
    if (frame.bgra.empty()) return "no frame";
    std::ostringstream text;
    text << std::hex << frame.bgra[static_cast<size_t>(y) * frame.width + x];
    return text.str();
}

void pixels()
{
    MenuRaster raster;
    gameswf::register_file_opener_callback(openFile);
    gameswf::set_use_cache_files(false);
    const Fill solid{false, 200, 100, 50, 128};
    const Fill texture{true, 200, 100, 50, 255};
    std::map<int, uint32_t> results;

    // Every SWF blend id on a sprite: 3 multiply, 4 screen, 13 overlay select the GameSWF renderer;
    // the others draw through type 25.
    for (int mode = 0; mode <= 15; ++mode) {
        for (const bool textured : {false, true}) {
            Movie m;
            addShape(m, 1, textured ? texture : solid);
            // A bitmap pixel is opaque; the add-only colour transform gives the draw alpha 128.
            addSprite(m, 2, {{1, 1, -1, 0, textured ? -127 : 0}});
            m.root = {{2, 1, mode}};
            const auto drawn = draw(raster, m);
            const bool ok = !drawn.threw && pixelIs(drawn.frame, 10, 10, mode, textured ? texture : solid, 128, textured);
            expect(ok, "sprite blend mode " + std::to_string(mode) + (textured ? " textured" : " solid") + ": " +
                           (drawn.threw ? "threw" : hexPixel(drawn.frame, 10, 10)));
            if (!drawn.threw) results[mode * 2 + textured] = drawn.frame.bgra[10 * stage + 10];
        }
    }
    // The equations differ: every GameSWF mode and the textured combiner change the pixel.
    expect(results[0] != background && results[6] != results[0] && results[8] != results[0] &&
               results[26] != results[0] && results[7] != results[6] && results[27] != results[26],
           "the modes and the GL_TEXTURE1 combiner draw distinct pixels");

    // get_blend_mode: the outermost ancestor's mode wins (3 over the inner 4; 13 over the inner 0).
    {
        Movie m;
        addShape(m, 1, solid);
        addSprite(m, 2, {{1, 1}});
        addSprite(m, 3, {{2, 1, 4}});
        m.root = {{3, 1, 3}};
        const auto drawn = draw(raster, m);
        expect(!drawn.threw && pixelIs(drawn.frame, 10, 10, 3, solid, 128, false), "outer multiply over inner screen");
    }
    // Shapes take the mode the last displayed sprite selected: a root shape after a multiply
    // sprite draws multiplied; a sibling sprite without a mode in between selects type 25 again.
    {
        Movie m;
        addShape(m, 1, solid, 0, twips / 2);
        addShape(m, 4, solid, twips / 2, twips);
        addSprite(m, 2, {{1, 1}});
        m.root = {{2, 1, 3}, {4, 2}};
        const auto drawn = draw(raster, m);
        expect(!drawn.threw && pixelIs(drawn.frame, 5, 10, 3, solid, 128, false) &&
                   pixelIs(drawn.frame, 15, 10, 3, solid, 128, false),
               "a root shape after a multiply sprite keeps multiply: " + hexPixel(drawn.frame, 15, 10));
        Movie n = m;
        addShape(n, 6, Fill{false, 0, 0, 0, 0}, 0, twips / 2);
        addSprite(n, 5, {{6, 1}});
        n.root = {{2, 1, 3}, {5, 2}, {4, 3}};
        const auto reset = draw(raster, n);
        expect(!reset.threw && pixelIs(reset.frame, 15, 10, 0, solid, 128, false),
               "a sprite without a mode selects type 25 for the shapes after it: " + hexPixel(reset.frame, 15, 10));
    }
    // A mask inside a multiply sprite: begin_submit_mask selects SOLID, end_submit_mask type 25,
    // so the masked shape draws normal; the outermost disable_mask keeps type 25.
    {
        Movie m;
        addShape(m, 1, solid);
        addShape(m, 7, Fill{false, 255, 255, 255, 255});
        addSprite(m, 2, {{7, 1, -1, 2}, {1, 2}});
        m.root = {{2, 1, 3}};
        const auto drawn = draw(raster, m);
        expect(!drawn.threw && pixelIs(drawn.frame, 10, 10, 0, solid, 128, false),
               "a mask in a multiply sprite returns its content to type 25: " + hexPixel(drawn.frame, 10, 10));
    }
    // The in-game text layer composes as straight alpha over the city later; a GameSWF mode there
    // is not representable and is refused, the normal mode is drawn.
    {
        Movie m;
        addShape(m, 1, solid);
        addSprite(m, 2, {{1, 1}});
        m.root = {{2, 1, 3}};
        expect(draw(raster, m, true).threw, "a GameSWF mode on the overlay layer is refused");
        m.root = {{2, 1, 0}};
        const auto drawn = draw(raster, m, true);
        const uint32_t p = drawn.threw ? 0 : drawn.frame.bgra[10 * stage + 10];
        expect(!drawn.threw && p == 0x80c86432u, "the normal mode draws the overlay layer");
    }
}

// ------------------------------------------------------------------ retail scan

struct ScanCounts {
    int place3 = 0, place3Blend = 0, button2 = 0, buttonRecords = 0, buttonBlend = 0;
    std::map<int, int> modes;
} scan;

void skipFilters(gameswf::stream* in)
{
    const int count = in->read_u8();
    for (int i = 0; i < count; ++i) {
        const int id = in->read_u8();
        int bytes = 0;
        switch (id) {
        case 0: bytes = 23; break;
        case 1: bytes = 9; break;
        case 2: bytes = 15; break;
        case 3: bytes = 27; break;
        case 4:
        case 7: bytes = in->read_u8() * 5 + 19; break;
        case 5: {
            const int x = in->read_u8(), y = in->read_u8();
            bytes = 8 + x * y * 4 + 5;
            break;
        }
        case 6: bytes = 80; break;
        default: throw std::runtime_error("Unknown SWF filter id " + std::to_string(id));
        }
        for (int b = 0; b < bytes; ++b) in->read_u8();
    }
}

// The PlaceObject3 (70) fields before the blend byte, as place_object_2::read reads them.
void scanPlaceObject3(gameswf::stream* in)
{
    in->align();
    const int flags1 = in->read_u8(), flags2 = in->read_u8();
    in->read_u16();
    if (flags2 & 0x08) { tu_string name; in->read_string(&name); }
    if (flags1 & 0x02) in->read_u16();
    if (flags1 & 0x04) { gameswf::matrix mat; mat.read(in); }
    if (flags1 & 0x08) { gameswf::cxform cx; cx.read_rgba(in); }
    if (flags1 & 0x10) in->read_u16();
    if (flags1 & 0x20) { tu_string name; in->read_string(&name); }
    if (flags1 & 0x40) in->read_u16();
    if (flags2 & 0x01) skipFilters(in);
    ++scan.place3;
    if (flags2 & 0x02) {
        ++scan.place3Blend;
        ++scan.modes[in->read_u8()];
    }
}

// DefineButton2 (34) records.
void scanButton2(gameswf::stream* in)
{
    ++scan.button2;
    in->read_u16();
    in->read_u8();
    in->read_u16();
    for (;;) {
        const int flags = in->read_u8();
        if (!flags) break;
        ++scan.buttonRecords;
        in->read_u16();
        in->read_u16();
        gameswf::matrix mat;
        mat.read(in);
        gameswf::cxform cx;
        cx.read_rgba(in);
        if (flags & 0x10) skipFilters(in);
        if (flags & 0x20) {
            ++scan.buttonBlend;
            ++scan.modes[in->read_u8()];
        }
    }
}

// The fork's tag walk (movie_def_impl::read_tags, sprite_definition::read): open_tag / close_tag,
// with DefineSprite (39) bodies walked as nested tag lists. (Re-registering the fork's tag
// loaders is not possible: register_tag_loader asserts a tag is registered once.)
void scanTags(gameswf::stream* in, int end, bool sprite)
{
    while (in->get_position() < end) {
        const int tag = in->open_tag();
        if (tag == 70) {
            scanPlaceObject3(in);
        } else if (tag == 34) {
            scanButton2(in);
        } else if (tag == 39) {
            in->read_u16();
            in->read_u16();
            scanTags(in, in->get_tag_end_position(), true);
        }
        in->close_tag();
        if (tag == 0 && sprite) return;
    }
}

void retail(const std::string& dir)
{
    for (const char* name : {"menu.swf", "newmenu.swf"}) {
        std::ifstream file(dir + "/" + name, std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        expect(bytes.size() > 8, std::string("retail ") + name + " read");
        if (bytes.size() <= 8) continue;
        // movie_def_impl::read: the 8-byte header, then a zlib inflater over the rest for "CWS".
        tu_file raw(tu_file::memory_buffer, static_cast<int>(bytes.size()), bytes.data());
        const uint32_t header = raw.read_le32(), length = raw.read_le32();
        const bool compressed = (header & 255) == 'C';
        tu_file* body = compressed ? zlib_adapter::make_inflater(&raw) : &raw;
        scan = {};
        {
            gameswf::stream in(body);
            gameswf::rect frame;
            frame.read(&in);
            in.read_u16();
            in.read_u16();
            scanTags(&in, static_cast<int>(compressed ? length - 8 : length), false);
        }
        if (compressed) delete body;
        expect(scan.place3 > 0, std::string(name) + " has PlaceObject3 tags");
        std::cout << name << ": PlaceObject3 " << scan.place3 << " (blend mode set: " << scan.place3Blend
                  << "), DefineButton2 " << scan.button2 << " (records " << scan.buttonRecords
                  << ", blend mode set: " << scan.buttonBlend << ")";
        for (const auto& [mode, count] : scan.modes) std::cout << " mode " << mode << " x" << count;
        std::cout << '\n';
        bool normal = true;
        for (const auto& [mode, count] : scan.modes) normal = normal && (mode == 3 || mode == 4 || mode == 13 ? false : true);
        expect(normal, std::string(name) + " uses no blend mode that selects MaterialRenderer_GameSWF");
    }
}

} // namespace

int main(int argc, char** argv)
{
    try {
        oracle();
        pixels();
        if (argc > 2 && std::string_view(argv[1]) == "--assets") retail(argv[2]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    if (failures) {
        std::cerr << failures << " menu raster check(s) failed\n";
        return 1;
    }
    std::cout << "menu raster blend tests passed\n";
    return 0;
}
