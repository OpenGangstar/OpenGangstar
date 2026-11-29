#pragma once

// Gameloft GameSWF extensions that the pinned GameSWF fork does not have (OG-131, GAMESWF.md).
//
// The algorithms are templates over a small tree adapter, so the same code runs over the fork's
// characters in production (gameswf_ext.cpp, reached through the patches in
// cmake/gameswf/gameloft_extensions.cmake) and over synthetic trees in tests/gameswf_ext.cpp.
// Every function names the original it ports from the retail libsanangeles.so.

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace gameswf_ext {

// gameswf::matrix in the original layout: m_[0][0], m_[0][1], m_[0][2], m_[1][0], m_[1][1], m_[1][2].
struct Matrix {
    float m00 = 1.0f, m01 = 0.0f, tx = 0.0f, m10 = 0.0f, m11 = 1.0f, ty = 0.0f;
};
struct Point {
    float x = 0.0f, y = 0.0f;
};

// infinite_to_fzero: the original clamps every matrix element to [-FLT_MAX, FLT_MAX] and maps
// anything else (inf, NaN) to 0.
inline float infiniteToZero(float v) {
    return (v >= -3.40282347e38f && v <= 3.40282347e38f) ? v : 0.0f;
}

// gameswf::matrix::transform 0x3debc8.
inline Point transform(const Matrix& m, Point p) {
    Point r;
    r.x = (m.m00 * p.x + m.m01 * p.y) + m.tx;
    r.y = (m.m10 * p.x + m.m11 * p.y) + m.ty;
    return r;
}

// gameswf::matrix::set_inverse 0x3df118.
inline Matrix inverse(const Matrix& m) {
    Matrix r;
    const float det = m.m11 * m.m00 - m.m01 * m.m10;
    if (det == 0.0f) {
        r.tx = infiniteToZero(-m.tx);
        r.ty = infiniteToZero(-m.ty);
        return r;
    }
    const float inv = 1.0f / det;
    r.m00 = infiniteToZero(m.m11 * inv);
    r.m11 = infiniteToZero(inv * m.m00);
    r.m01 = infiniteToZero(-m.m01 * inv);
    r.m10 = infiniteToZero(-m.m10 * inv);
    r.tx = infiniteToZero(-(r.m00 * m.tx + r.m01 * m.ty));
    r.ty = infiniteToZero(-(r.m10 * m.tx + r.m11 * m.ty));
    return r;
}

// gameswf::matrix::transform_by_inverse 0x3df49c.
inline Point transformByInverse(const Matrix& m, Point p) {
    return transform(inverse(m), p);
}

// gameswf::matrix::concatenate 0x3df4cc: a = a * b.
inline Matrix concatenate(const Matrix& a, const Matrix& b) {
    Matrix t;
    t.m00 = infiniteToZero(a.m00 * b.m00 + a.m01 * b.m10);
    t.m10 = infiniteToZero(a.m10 * b.m00 + a.m11 * b.m10);
    t.m01 = infiniteToZero(a.m00 * b.m01 + a.m01 * b.m11);
    t.m11 = infiniteToZero(a.m10 * b.m01 + a.m11 * b.m11);
    t.tx = infiniteToZero((a.m00 * b.tx + a.m01 * b.ty) + a.tx);
    t.ty = infiniteToZero((a.m10 * b.tx + a.m11 * b.ty) + a.ty);
    return t;
}

// ---------------------------------------------------------------------------------------------
// Mouse targets.
//
// A tree adapter T provides, for T::Node n:
//   bool isSprite(n);  const char* name(n);  bool visible(n);  Matrix matrix(n);
//   uint8_t mouseFlag(n)     character +0x133, set by sprite_instance::notify_set_member
//   uint8_t enabledByte(n)   sprite_instance +0x2a4 (m_enabled)
//   bool isEnabled(n)        vt+0x170 is_enabled (sprite: +0x2a4 and the parent chain)
//   int childCount(n); Node child(n, i)   the sprite display list (+0x144 / +0x148)
//   Node topmost(n, x, y)    vt+0x60 get_topmost_mouse_entity of any character
//   bool canHandle(n)        vt+0x158 can_handle_mouse_event of any character
//   Node null()
// ---------------------------------------------------------------------------------------------

// The +0x133 member names (gameswf::FN_NAMES 0x47d810, 8 entries), compared with strcasecmp by
// sprite_instance::notify_set_member 0x3d40f9 when the member name starts with "on".
bool isMouseEventMemberName(const char* name);

// CanHandleMouseEvent 0x3eca0d, called through sprite_can_handle_mouse_event_callback 0x3eca69.
template <class T>
bool canHandleMouseEvent(const T& t, typename T::Node n) {
    if (std::strstr(t.name(n), "btn")) {
        return t.isSprite(n) ? t.enabledByte(n) != 0 : true;
    }
    return t.mouseFlag(n) != 0;
}

// gameswf::sprite_instance::can_handle_mouse_event 0x3d29a5.
template <class T>
bool spriteCanHandleMouseEvent(const T& t, typename T::Node n) {
    if (!t.isEnabled(n)) return false;
    if (t.mouseFlag(n)) return true;
    return canHandleMouseEvent(t, n);
}

// gameswf::sprite_instance::get_topmost_mouse_entity 0x3d2b99.
template <class T>
typename T::Node spriteTopmostMouseEntity(T& t, typename T::Node self, float x, float y) {
    using Node = typename T::Node;
    if (!t.visible(self)) return t.null();
    const Point p = transformByInverse(t.matrix(self), Point{x, y});
    Node te = t.null();
    Node handler = t.null();
    bool hit = false;
    bool found = false;
    for (int i = t.childCount(self) - 1; i >= 0; --i) {
        const Node ch = t.child(self, i);
        if (ch == t.null() || !t.visible(ch)) continue;
        te = t.topmost(ch, p.x, p.y);
        if (te != t.null()) {
            if (t.canHandle(te)) {
                handler = te;
                found = true;
                break;
            }
            hit = true;
        }
        if (std::strcmp(t.name(ch), "hitzone") == 0) break;
    }
    if (!found && !hit) return te;
    if (t.canHandle(self)) return self;
    return handler != t.null() ? handler : te;
}

// ---------------------------------------------------------------------------------------------
// World matrix cache: character +0xe0 local matrix, +0xf8 dirty byte, +0xfc world matrix.
//
// A cache adapter W provides, for W::Node n: Node parent(n) (null() at the root), Matrix local(n),
// Matrix world(n), void setWorld(n, m), bool dirty(n), void setDirty(n, bool), bool isSprite(n),
// int childCount(n), Node child(n, i), void setLocal(n, m).
// ---------------------------------------------------------------------------------------------

template <class W>
Matrix worldMatrix(W& w, typename W::Node n);

// gameswf::character::update_world_matrix 0x3a9cf9 and the sprite override 0x3d2d8d.
template <class W>
void updateWorldMatrix(W& w, typename W::Node n) {
    const auto parent = w.parent(n);
    Matrix m;
    if (parent != w.null()) m = worldMatrix(w, parent);
    w.setWorld(n, concatenate(m, w.local(n)));
    w.setDirty(n, false);
    if (w.isSprite(n)) {
        const int count = w.childCount(n);
        for (int i = 0; i < count; ++i) {
            const auto ch = w.child(n, i);
            if (ch != w.null()) updateWorldMatrix(w, ch);
        }
    }
}

// gameswf::character::get_world_matrix 0x3a9cdd with get_world_matrix_root_change 0x3a9c9d: the
// dirty ancestor closest to the root recomputes its subtree, then the cached matrix is returned.
template <class W>
Matrix worldMatrix(W& w, typename W::Node n) {
    auto top = w.null();
    for (auto c = n; c != w.null(); c = w.parent(c)) {
        if (w.dirty(c)) top = c;
    }
    if (top != w.null()) updateWorldMatrix(w, top);
    return w.world(n);
}

// RenderFX::UpdateCursor 0x3ef511 writes the cursor sprite's +0xe0 matrix and sets +0xf8.
template <class W>
void setLocalMatrix(W& w, typename W::Node n, const Matrix& m) {
    w.setLocal(n, m);
    w.setDirty(n, true);
}

// ---------------------------------------------------------------------------------------------
// RenderFX::FindCharacters 0x3ed2ad / CollectCharacters 0x3ed1bd: the character search index.
// Flags: 1 visible only, 2 skip disabled sprites (+0x2a4), 4 named characters only.
// ---------------------------------------------------------------------------------------------

template <class T, class Out>
void collectCharacters(const T& t, typename T::Node ch, const char* name, int flags, Out& out) {
    const bool visible = (flags & 1) ? t.visible(ch) : true;
    if (t.isSprite(ch) && (flags & 2) && !t.enabledByte(ch)) return;
    if (!visible) return;
    const char* own = t.name(ch);
    if (!name || std::strstr(own, name)) {
        if (!(flags & 4) || own[0] != 0) out.push_back(ch);
    }
    if (t.isSprite(ch)) {
        const int count = t.childCount(ch);
        for (int i = 0; i < count; ++i) collectCharacters(t, t.child(ch, i), name, flags, out);
    }
}

template <class T>
std::vector<typename T::Node> findCharacters(const T& t, typename T::Node root, const char* name, int flags) {
    std::vector<typename T::Node> out;
    collectCharacters(t, root, name, flags, out);
    return out;
}

// ---------------------------------------------------------------------------------------------
// gameswf::html_reader (gameswf_text.cpp): parse_tag 0x3dafb9 and parse 0x3db1ad.
// ---------------------------------------------------------------------------------------------

// edit_text_character::text_attributes (16 bytes). The font is a smart_ptr<font>; <font face>,
// <b> and <i> each make a copy of the current font (font::copy_from) with a changed name (+0x30),
// italic byte (+0x48) or bold byte (+0x49). Here the copy is recorded as an index into
// HtmlRun::fonts.
struct HtmlFont {
    int base = -1;        // -1: the field's own font (edit_text_character +0x1bc); else a copied font
    std::string face;     // +0x30 name (inherited from the copied font)
    bool hasFace = false; // whether any copy on the chain set a face
    bool italic = false;  // +0x48
    bool bold = false;    // +0x49
};

struct HtmlAttributes {
    int font = -1;          // index into HtmlParse::fonts, -1 = field font
    int size = 0;           // twips (+4)
    uint8_t color[4] = {};  // r, g, b, a (+8)
    uint8_t underline = 0;  // +0xc
};

struct HtmlEvent {
    enum Kind { Text, Image } kind = Text;
    std::string text;       // Text: the run; Image: src
    HtmlAttributes attributes;
    int width = 0, height = 0;
};

struct HtmlParse {
    std::vector<HtmlFont> fonts;
    std::vector<HtmlEvent> events;
    int finalStackSize = 0;
};

// stringi_hash<tu_string> as filled by parse_tag: keys compare case-insensitively.
struct HtmlTag {
    std::vector<std::pair<std::string, std::string>> entries;
    void set(const std::string& key, const std::string& value);
    const std::string* get(const char* key) const;
};

// html_reader::parse_tag 0x3dafb9. Returns the original's result (false on a missing quote and
// for closing tags); entries set before a failure remain.
bool htmlParseTag(HtmlTag& tag, const char* text);

// html_reader::parse 0x3db1ad over edit_text_character::m_text (+0x180). The initial attributes
// come from the field: font +0x1bc, (int) text height +0x1b8, color +0x1b4. Every text run is an
// append_text(run, attributes, true) call; <img> is append_image(src, width, height).
HtmlParse htmlParse(const std::string& text, const uint8_t color[4], float textHeight);

// ---------------------------------------------------------------------------------------------
// edit_text_character layout (OG-150): format_text(bool) 0x3dbb9d, append_text 0x3da40d and
// align_line 0x3d87a1. Field and record names follow the original layout offsets.
//
// A layout adapter A provides A::Font (a font handle: the field font or an html font copy) and
// A::Glyph (gameswf::glyph), and for a Font f:
//   float unitsPerEm(f)   font::get_units_per_em 0x3b1ff1
//   float height(f)       font::get_height 0x3b253d
//   float kerning(f, last, code)   font::get_kerning_adjustment 0x3b109d
//   float descent(f), leading(f)   font +0x54, +0x58
//   bool defineFont3(f)   font +0x78
//   Glyph glyph()         a glyph as constructed (index -1, advance 512)
//   bool getGlyph(f, Glyph&, uint16_t code, int fontSize)   font::get_glyph 0x3b1e41
//   float& advance(Glyph&); void setCode(Glyph&, uint16_t); void setFontSize(Glyph&, int)
// ---------------------------------------------------------------------------------------------

struct LayoutRect {
    float xMin = 0.0f, xMax = 0.0f, yMin = 0.0f, yMax = 0.0f;
};

// The edit_text_character fields the layout reads and writes.
struct LayoutState {
    LayoutRect bounds;          // +0x170 m_text_bounding_box
    int cursor = 0;             // +0x194 m_cursor
    float xCursor = 0.0f;       // +0x198
    float yCursor = 0.0f;       // +0x19c
    float x = 0.0f, y = 0.0f;   // +0x1a0, +0x1a4: pen position relative to the first record
    int lastLineStart = 0;      // +0x1a8: first record of the current line
    int lastSpaceRecord = 0;    // +0x1ac: record of the last break opportunity
    int lastSpaceGlyph = -1;    // +0x1b0: glyph of the last break opportunity (-1 none)
};

// The field parameters: m_def rect (+0x24 x_min, +0x28 x_max), def +0x45 multiline, and the
// instance's alignment (+0x1c0), left margin, right margin, indent and leading (+0x1c4..+0x1d0).
struct LayoutField {
    float xMin = 0.0f, xMax = 0.0f;
    bool multiline = false;
    int align = 0;              // 0 left, 1 right, 2 centre, 3 justify (treated as left)
    float leftMargin = 0.0f, rightMargin = 0.0f, indent = 0.0f, leading = 0.0f;
};

// edit_text_character::text_attributes (16 bytes).
template <class Font>
struct LayoutAttributes {
    Font font{};
    int size = 0;               // twips
    uint8_t color[4] = {};
    uint8_t underline = 0;
};

// text_glyph_record (0x30 bytes): text_style +0x4 font, +0x8 colour, +0xc underline, +0x10 x,
// +0x14 y, +0x18 text height, +0x1c has x, +0x1d has y, +0x1e flag; +0x20 glyphs.
template <class A>
struct LayoutRecord {
    typename A::Font font{};
    uint8_t color[4] = {};
    uint8_t underline = 0;
    float x = 0.0f, y = 0.0f, height = 0.0f;
    uint8_t hasX = 0, hasY = 0, flag1e = 0;
    std::vector<typename A::Glyph> glyphs;
};

// gameswf::decode_next_unicode_character 0x39c3b9 (the tu-testbed UTF-8 decoder) for valid input.
uint32_t decodeNextUnicodeCharacter(const char** text);

namespace detail {
inline void expandToPoint(LayoutRect& r, float x, float y) {  // rect::expand_to_point 0x3e0015
    if (x < r.xMin) r.xMin = x;
    if (y < r.yMin) r.yMin = y;
    if (x > r.xMax) r.xMax = x;
    if (y > r.yMax) r.yMax = y;
}
}  // namespace detail

// align_line 0x3d87a1.
template <class A>
void alignLine(LayoutState& s, const LayoutField& f, std::vector<LayoutRecord<A>>& records, int align,
               int lastLineStartRecord, float x) {
    if (align == 0) return;
    const float extra = (((f.xMax - f.xMin) - f.rightMargin) - x) - 80.0f;
    const float shift = align == 2 ? extra * 0.5f : align == 1 ? extra : 0.0f;
    for (int i = lastLineStartRecord; i < static_cast<int>(records.size()); ++i) {
        if (records[static_cast<size_t>(i)].hasX) records[static_cast<size_t>(i)].x = records[static_cast<size_t>(i)].x + shift;
    }
    s.xCursor = s.xCursor + shift;
}

// append_text 0x3da40d: lays out one run with its attributes; html enables "&nbsp;".
template <class A>
void appendText(A& a, LayoutState& s, const LayoutField& f, std::vector<LayoutRecord<A>>& records,
                const std::string& text, const LayoutAttributes<typename A::Font>& at, bool html) {
    using Record = LayoutRecord<A>;
    const auto font = at.font;
    float scale = static_cast<float>(at.size) * (1.0f / 1024.0f);
    if (a.defineFont3(font)) scale = scale / 20.0f;
    const float unitsPerEm = a.unitsPerEm(font);
    float lineHeight = static_cast<float>(at.size) * (a.height(font) / unitsPerEm);
    if (lineHeight == 0.0f) lineHeight = static_cast<float>(at.size);

    const auto startRecord = [&](Record& rec, float x, float y) {
        rec.font = font;
        std::memcpy(rec.color, at.color, 4);
        rec.underline = at.underline;
        rec.x = x;
        rec.y = y;
        rec.height = static_cast<float>(at.size);
        rec.hasX = rec.hasY = 1;
    };

    Record rec;
    const float baseline = (static_cast<float>(at.size) + s.y) + (a.leading(font) - a.descent(font)) * scale;
    if (!records.empty()) {
        const Record& last = records.back();
        rec.font = last.font;
        std::memcpy(rec.color, last.color, 4);
        rec.underline = last.underline;
        rec.x = last.x;
        rec.y = last.y;
        rec.height = last.height;
        rec.hasX = last.hasX;
        rec.hasY = last.hasY;
        rec.flag1e = last.flag1e;
        if (baseline > last.y) {
            // A taller run lowers the baseline of the records already on this line.
            const float old = last.y;
            for (int i = static_cast<int>(records.size()) - 1; i >= 0 && records[static_cast<size_t>(i)].y == old; --i)
                records[static_cast<size_t>(i)].y = baseline;
            rec.y = baseline;
        }
    } else {
        rec.y = baseline;
    }
    float start = s.x;
    {
        float x0 = f.leftMargin + f.indent;
        if (!(x0 > 0.0f)) x0 = 0.0f;
        startRecord(rec, x0, rec.y);
        rec.flag1e = 1;
        start = x0 + s.x;
        rec.x = start;
    }
    const float startY = rec.y;
    const float lineLeading = scale * a.leading(font) + f.leading;
    s.xCursor = start;
    s.yCursor = startY;
    float x = start, y = startY;
    int characterIndex = 0;
    int lastCode = -1;

    const char* p = text.c_str();
    while (const uint32_t code = decodeNextUnicodeCharacter(&p)) {
        x = x + a.kerning(font, lastCode, static_cast<int>(code)) * scale;
        if (code == 13 || code == 10) {
            records.push_back(rec);
            alignLine(s, f, records, f.align, s.lastLineStart, x);
            float nx = f.leftMargin + f.indent;
            if (!(nx > 0.0f)) nx = 0.0f;
            y = y + (lineHeight + lineLeading);
            rec.glyphs.clear();
            startRecord(rec, nx, y);
            rec.flag1e = 1;
            s.lastSpaceGlyph = -1;
            s.lastSpaceRecord = static_cast<int>(records.size());
            s.lastLineStart = static_cast<int>(records.size());
            x = nx;
            lastCode = static_cast<int>(code);
            continue;
        }
        if (code == 8) {
            if (!rec.glyphs.empty()) {
                x = x - a.advance(rec.glyphs.back());
                a.advance(rec.glyphs.back()) = 0.0f;
            }
            lastCode = static_cast<int>(code);
            continue;
        }
        float factor = 1.0f;
        uint16_t glyphCode;
        if (code == 0x11 || code == 0x20) {
            // MenuManager::getCharAutoLineFeed (0x11) is a zero-width break opportunity.
            factor = code == 0x11 ? 0.0f : 1.0f;
            s.lastSpaceGlyph = static_cast<int>(rec.glyphs.size());
            s.lastSpaceRecord = static_cast<int>(records.size());
            glyphCode = 0x20;
        } else if (code == 0x26 && html && std::strncmp(p, "nbsp;", 5) == 0) {
            p += 5;
            glyphCode = 0x20;
        } else {
            glyphCode = static_cast<uint16_t>(code);
        }
        auto g = a.glyph();
        a.getGlyph(font, g, glyphCode, static_cast<int>(static_cast<float>(at.size) / 20.0f));
        a.advance(g) = a.advance(g) * (scale * factor);
        a.setCode(g, glyphCode);
        a.setFontSize(g, static_cast<int>(static_cast<float>(at.size) / 20.0f));
        rec.glyphs.push_back(g);
        x = x + a.advance(g);
        if (x >= ((f.xMax - f.xMin) - f.rightMargin) - 80.0f) {
            // Word wrap (regardless of the multiline and word-wrap flags).
            records.push_back(rec);
            float nx = f.leftMargin;
            y = y + (lineHeight + lineLeading);
            rec.glyphs.clear();
            startRecord(rec, nx, y);
            const int lastIndex = static_cast<int>(records.size()) - 1;
            Record& line = records[static_cast<size_t>(lastIndex)];
            float previousX;
            if (s.lastSpaceGlyph == -1) {
                if (!line.glyphs.empty()) {
                    rec.glyphs.push_back(line.glyphs.back());
                    const float moved = a.advance(line.glyphs.back());
                    nx = nx + moved;
                    previousX = x - moved;
                    line.glyphs.pop_back();
                } else {
                    previousX = x;
                }
            } else {
                const int spaceRecord = s.lastSpaceRecord;
                previousX = x - a.advance(records.at(static_cast<size_t>(spaceRecord)).glyphs.at(static_cast<size_t>(s.lastSpaceGlyph)));
                const int first = lastIndex == spaceRecord ? s.lastSpaceGlyph + 1 : 0;
                for (int j = first; j < static_cast<int>(line.glyphs.size()); ++j) {
                    rec.glyphs.push_back(line.glyphs[static_cast<size_t>(j)]);
                    const float moved = a.advance(line.glyphs[static_cast<size_t>(j)]);
                    nx = nx + moved;
                    previousX = previousX - moved;
                }
                line.glyphs.resize(static_cast<size_t>(lastIndex == spaceRecord ? s.lastSpaceGlyph : 0));
            }
            alignLine(s, f, records, f.align, s.lastLineStart, previousX);
            s.lastSpaceGlyph = -1;
            s.lastSpaceRecord = static_cast<int>(records.size());
            s.lastLineStart = static_cast<int>(records.size());
            x = nx;
        }
        if (characterIndex < s.cursor) {
            s.xCursor = x;
            s.yCursor = y;
        }
        ++characterIndex;
        detail::expandToPoint(s.bounds, x, scale * a.descent(font) + y);
        lastCode = static_cast<int>(code);
    }
    s.xCursor = s.xCursor + scale * a.leading(font);
    s.yCursor = s.yCursor - (static_cast<float>(at.size) + (a.leading(font) - a.descent(font)) * scale);
    records.push_back(rec);
    s.x = s.x + (x - start);
    s.y = s.y + (y - startY);
}

// format_text(bool) 0x3dbb9d. Plain text is one append_text run with the field attributes (font
// +0x1bc, (int) text height +0x1b8, colour +0x1b4); html text runs html_reader::parse, whose runs
// each go through append_text with html = true. fontOf maps an HtmlAttributes font index (-1 the
// field font) to a Font. <img> runs (append_image 0x3da141) are not laid out: no retail SWF or
// string table uses them.
template <class A, class FontOf>
void formatText(A& a, LayoutState& s, const LayoutField& f, std::vector<LayoutRecord<A>>& records,
                const std::string& text, typename A::Font fieldFont, bool hasFont, float textHeight,
                const uint8_t color[4], bool html, FontOf fontOf) {
    records.clear();
    s.x = s.y = 0.0f;
    s.lastLineStart = 0;
    s.lastSpaceRecord = 0;
    s.lastSpaceGlyph = -1;
    s.bounds = LayoutRect{};  // reset_bounding_box(0, 0) 0x3d8099
    if (!hasFont) return;
    if (!html) {
        LayoutAttributes<typename A::Font> at;
        at.font = fieldFont;
        at.size = static_cast<int>(textHeight);
        std::memcpy(at.color, color, 4);
        appendText(a, s, f, records, text, at, false);
    } else {
        const HtmlParse parse = htmlParse(text, color, textHeight);
        for (const HtmlEvent& event : parse.events) {
            if (event.kind != HtmlEvent::Text) continue;
            LayoutAttributes<typename A::Font> at;
            at.font = fontOf(parse, event.attributes.font);
            at.size = event.attributes.size;
            std::memcpy(at.color, event.attributes.color, 4);
            at.underline = event.attributes.underline;
            appendText(a, s, f, records, event.text, at, true);
        }
    }
    alignLine(s, f, records, f.align, s.lastLineStart, s.x);
    if (f.multiline || records.size() <= 1) return;
    // Single-line fields centre their records vertically on the first record.
    float lowest = 0.0f;
    for (const auto& rec : records) {
        if (rec.hasY && rec.y > lowest) lowest = rec.y;
    }
    const float shift = lowest * -0.5f + (-0.5f * records.front().height + records.front().y);
    for (auto& rec : records) {
        if (rec.hasY) rec.y = rec.y + shift;
    }
}

}  // namespace gameswf_ext

// Fork-facing entry points (defined in gameswf_ext.cpp, called from the patched fork).
namespace gameswf {
struct character;
struct sprite_instance;

// RenderFX::FindCharacters 0x3ed2ad over the fork's characters.
void gameloft_find_characters(character* root, const char* name, int flags, std::vector<character*>& out);
// CanHandleMouseEvent 0x3eca0d over a fork character.
bool gameloft_can_handle_mouse_event(character* ch);
// RenderFX::UpdateCursor's direct +0xe0 / +0xf8 write.
void gameloft_set_cursor_matrix(character* ch, const gameswf_ext::Matrix& m);
// RenderFX::SetEnabled's +0x2a4 write and read, without the label animations.
void gameloft_set_enabled_byte(sprite_instance* sprite, bool enabled);
bool gameloft_enabled_byte(const sprite_instance* sprite);

// OG-177 blend modes. character::get_blend_mode 0x3a9de5: walks from the character up the parent
// chain (+0x84) and returns the last nonzero +0x118 (the PlaceObject3 / effect blend byte, the
// raw SWF id) it meets, so the outermost ancestor with a blend mode wins; 0 for null.
int gameloft_get_blend_mode(const character* ch);
// The render handler's blend-mode slot: render_handler_irrlicht::set_blend_mode(blend_mode::id)
// 0x3cadd5 (vt+0x30). The fork's render_handler has no such slot; a handler that implements it
// derives from this interface as well.
struct gameloft_blend_mode_handler {
    virtual void gameloft_set_blend_mode(int mode) = 0;

protected:
    ~gameloft_blend_mode_handler() = default;
};
// sprite_instance::display 0x3d2f2a..0x3d2f3c: get_render_handler()->set_blend_mode(
// get_blend_mode()) before the display list. It runs for sprites only: shapes, texts and buttons
// draw under whatever the last displayed sprite selected. A render handler without the slot is
// not called (the fork's handlers other than the menu raster have no blend state).
void gameloft_sprite_display_blend_mode(sprite_instance* sprite);

struct edit_text_character;
// edit_text_character::format_text(bool) 0x3dbb9d over the fork's records (gameswf_ext::formatText).
void gameloft_format_text(edit_text_character* edit, bool html);
// font::get_units_per_em 0x3b1ff1 / get_height 0x3b253d come from the platform glyph provider. The
// host answers for the fonts it provides (name, bold, italic); false keeps the no-provider values.
using gameloft_font_metrics_provider = bool (*)(const char* name, bool bold, bool italic, float* unitsPerEm,
                                               float* height);
void gameloft_set_font_metrics_provider(gameloft_font_metrics_provider provider);
}  // namespace gameswf

// sprite_can_handle_mouse_event_callback 0x3eca69 (a global function in the original as well).
bool sprite_can_handle_mouse_event_callback(gameswf::character* ch);
