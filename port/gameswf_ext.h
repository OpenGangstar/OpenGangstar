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
}  // namespace gameswf

// sprite_can_handle_mouse_event_callback 0x3eca69 (a global function in the original as well).
bool sprite_can_handle_mouse_event_callback(gameswf::character* ch);
