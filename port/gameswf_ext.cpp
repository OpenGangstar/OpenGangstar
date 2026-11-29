// Gameloft GameSWF extensions over the pinned fork (OG-131). See gameswf_ext.h and GAMESWF.md.

#include "gameswf_ext.h"

#include "gameswf/gameswf_character.h"
#include "gameswf/gameswf_movie_def.h"
#include "gameswf/gameswf_render.h"
#include "gameswf/gameswf_sprite.h"
#include "gameswf/gameswf_text.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

namespace gameswf_ext {

bool isMouseEventMemberName(const char* name) {
    // gameswf::FN_NAMES 0x47d810.
    static const char* const names[] = {"onKeyPress", "onRelease", "onDragOver", "onDragOut", "onPress",
                                        "onReleaseOutside", "onRollout", "onRollover"};
    if (std::strncmp(name, "on", 2) != 0) return false;
    for (const char* candidate : names) {
        if (strcasecmp(name, candidate) == 0) return true;
    }
    return false;
}

void HtmlTag::set(const std::string& key, const std::string& value) {
    for (auto& entry : entries) {
        if (strcasecmp(entry.first.c_str(), key.c_str()) == 0) {
            entry.second = value;
            return;
        }
    }
    entries.emplace_back(key, value);
}

const std::string* HtmlTag::get(const char* key) const {
    for (const auto& entry : entries) {
        if (strcasecmp(entry.first.c_str(), key) == 0) return &entry.second;
    }
    return nullptr;
}

bool htmlParseTag(HtmlTag& tag, const char* text) {
    if (text[0] == '/') return false;
    const char* end = std::strchr(text, ' ');
    if (!end) end = std::strchr(text, '/');
    if (!end) end = text + std::strlen(text);
    tag.set("name", std::string(text, end - text));

    const char* eq = std::strchr(text, '=');
    while (eq) {
        // The key starts after the last space before '='.
        const char* keyStart = eq;
        do {
            --keyStart;
        } while (*keyStart != ' ');
        const char* dq = std::strchr(eq, '"');
        const char* sq = std::strchr(eq, '\'');
        const char* quote;
        if (dq) {
            quote = (sq && dq > sq) ? sq : dq;
        } else {
            if (!sq) return false;
            quote = sq;
        }
        const char* close = std::strchr(quote + 1, *quote);
        if (!close) return false;
        tag.set(std::string(keyStart + 1, eq - keyStart - 1), std::string(quote + 1, close - quote - 1));
        eq = std::strchr(close, '=');
    }
    return true;
}

namespace {

// ARM LSL by register: the shift uses the low byte, and shifts of 32 or more give 0.
uint32_t armShiftLeft(uint32_t value, uint32_t shift) {
    shift &= 0xff;
    return shift >= 32 ? 0u : value << shift;
}

int truncate20(int value) {
    return static_cast<int>(static_cast<float>(value) * 20.0f);
}

void splitColor(uint32_t value, HtmlAttributes& attributes) {
    attributes.color[0] = static_cast<uint8_t>(value >> 16);
    attributes.color[1] = static_cast<uint8_t>(value >> 8);
    attributes.color[2] = static_cast<uint8_t>(value);
    attributes.color[3] = 0xff;
}

}  // namespace

HtmlParse htmlParse(const std::string& text, const uint8_t color[4], float textHeight) {
    HtmlParse result;
    const int length = static_cast<int>(text.size());
    if (length == 0) return result;

    std::vector<HtmlAttributes> stack;
    HtmlAttributes initial;
    initial.size = static_cast<int>(textHeight);
    std::memcpy(initial.color, color, 4);
    stack.push_back(initial);

    auto copyFont = [&](int source) {
        HtmlFont font;
        if (source >= 0) font = result.fonts[source];
        font.base = source;
        result.fonts.push_back(font);
        return static_cast<int>(result.fonts.size()) - 1;
    };
    auto append = [&](std::string run) {
        HtmlEvent event;
        event.text = std::move(run);
        event.attributes = stack.back();
        result.events.push_back(std::move(event));
    };

    const char* base = text.c_str();
    int paragraphs = 0;
    int i = 0;
    while (i < length) {
        const char* p = base + i;
        if (*p != '<') {
            const char* lt = std::strchr(p, '<');
            if (!lt) {
                append(std::string(p, length - i));
                break;
            }
            append(std::string(p, lt - p));
            i = static_cast<int>(lt - base);
            continue;
        }
        const char* gt = std::strchr(p, '>');
        if (!gt) break;
        if (length <= i + 1) break;
        const char* q = p + 1;
        if (*q == '/') {
            if (stack.size() > 1) stack.pop_back();
            i = static_cast<int>(gt - base) + 1;
            continue;
        }
        // The original copies the tag into a zeroed 512-byte stack buffer.
        const std::string content(q, gt - p - 1);
        HtmlTag tag;
        htmlParseTag(tag, content.c_str());
        HtmlAttributes next = stack.back();
        if (const std::string* name = tag.get("name")) {
            if (strcasecmp(name->c_str(), "p") == 0) {
                if (paragraphs > 0) append("\n");
                ++paragraphs;
            } else if (strcasecmp(name->c_str(), "font") == 0) {
                if (const std::string* face = tag.get("face")) {
                    next.font = copyFont(next.font);
                    result.fonts[next.font].face = *face;
                    result.fonts[next.font].hasFace = true;
                }
                const std::string* colorText = tag.get("color");
                if (colorText && !colorText->empty()) {
                    const std::string& s = *colorText;
                    if (s[0] == '#') {
                        uint32_t value = 0xff000000u;
                        const int n = static_cast<int>(s.size());
                        if (n - 1 > 0) {
                            uint32_t shift = 0;
                            for (int k = n - 1; k != 0; --k, shift += 4) {
                                const unsigned char c = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(s[k])));
                                if (static_cast<uint8_t>(c - '0') <= 9) {
                                    value |= armShiftLeft(static_cast<uint32_t>(c - '0'), shift);
                                } else if (static_cast<uint8_t>(c - 'a') <= 5) {
                                    value |= armShiftLeft(static_cast<uint32_t>(c - 0x57), shift);
                                }
                            }
                        } else {
                            value = 0;
                        }
                        splitColor(value, next);
                    } else {
                        splitColor(static_cast<uint32_t>(std::atoi(s.c_str())) | 0xff000000u, next);
                    }
                }
                if (const std::string* sizeText = tag.get("size")) {
                    std::string s = *sizeText;
                    const int top = stack.back().size;
                    if (std::strchr(s.c_str(), '%')) {
                        s.erase(s.size() - 1, 1);
                        next.size = static_cast<int>(static_cast<uint32_t>(std::atoi(s.c_str())) * static_cast<uint32_t>(top)) / 100;
                    } else if (std::strchr(s.c_str(), '+') == s.c_str()) {
                        next.size = truncate20(std::atoi(s.c_str() + 1)) + top;
                    } else if (std::strchr(s.c_str(), '-') == s.c_str()) {
                        next.size = top - truncate20(std::atoi(s.c_str() + 1));
                    } else if (std::atoi(s.c_str()) > 0) {
                        next.size = truncate20(std::atoi(s.c_str()));
                    }
                }
                stack.push_back(next);
            } else if (strcasecmp(name->c_str(), "b") == 0) {
                next.font = copyFont(next.font);
                result.fonts[next.font].bold = true;
                stack.push_back(next);
            } else if (strcasecmp(name->c_str(), "i") == 0) {
                next.font = copyFont(next.font);
                result.fonts[next.font].italic = true;
                stack.push_back(next);
            } else if (strcasecmp(name->c_str(), "u") == 0) {
                next.underline = 1;
                stack.push_back(next);
            } else if (strcasecmp(name->c_str(), "img") == 0) {
                const std::string* src = tag.get("src");
                const std::string* width = tag.get("width");
                const std::string* height = tag.get("height");
                HtmlEvent event;
                event.kind = HtmlEvent::Image;
                event.text = src ? *src : std::string();
                event.width = std::atoi(width ? width->c_str() : "");
                event.height = std::atoi(height ? height->c_str() : "");
                event.attributes = stack.back();
                result.events.push_back(std::move(event));
            }
        }
        i = static_cast<int>(gt - base) + 1;
    }
    result.finalStackSize = static_cast<int>(stack.size());
    return result;
}

uint32_t decodeNextUnicodeCharacter(const char** text) {
    const auto next = [&](uint32_t& uc, int shift) {
        const unsigned char c = static_cast<unsigned char>(**text);
        if (c == 0) return false;
        if ((c & 0xc0) != 0x80) {
            uc = 0xfffd;
            return false;
        }
        ++*text;
        uc |= static_cast<uint32_t>(c & 0x3f) << shift;
        return true;
    };
    const unsigned char c = static_cast<unsigned char>(**text);
    if (c == 0) return 0;
    ++*text;
    if ((c & 0x80) == 0) return c;
    uint32_t uc = 0;
    if ((c & 0xe0) == 0xc0) {
        uc = static_cast<uint32_t>(c & 0x1f) << 6;
        if (!next(uc, 0)) return uc == 0xfffd ? uc : 0;
        return uc < 0x80 ? 0xfffd : uc;
    }
    if ((c & 0xf0) == 0xe0) {
        uc = static_cast<uint32_t>(c & 0x0f) << 12;
        if (!next(uc, 6) || !next(uc, 0)) return uc == 0xfffd ? uc : 0;
        return uc < 0x800 ? 0xfffd : uc;
    }
    if ((c & 0xf8) == 0xf0) {
        uc = static_cast<uint32_t>(c & 0x07) << 18;
        if (!next(uc, 12) || !next(uc, 6) || !next(uc, 0)) return uc == 0xfffd ? uc : 0;
        return uc < 0x10000 ? 0xfffd : uc;
    }
    return 0xfffd;
}

}  // namespace gameswf_ext

// -----------------------------------------------------------------------------------------------
// Adapters over the fork.
// -----------------------------------------------------------------------------------------------

namespace gameswf {

namespace {

gameswf_ext::Matrix toExt(const matrix& m) {
    gameswf_ext::Matrix r;
    r.m00 = m.m_[0][0]; r.m01 = m.m_[0][1]; r.tx = m.m_[0][2];
    r.m10 = m.m_[1][0]; r.m11 = m.m_[1][1]; r.ty = m.m_[1][2];
    return r;
}

matrix toFork(const gameswf_ext::Matrix& m) {
    matrix r;
    r.m_[0][0] = m.m00; r.m_[0][1] = m.m01; r.m_[0][2] = m.tx;
    r.m_[1][0] = m.m10; r.m_[1][1] = m.m11; r.m_[1][2] = m.ty;
    return r;
}

sprite_instance* asSprite(character* ch) {
    return ch && ch->is(AS_SPRITE) ? static_cast<sprite_instance*>(ch) : nullptr;
}

struct ForkTree {
    using Node = character*;
    Node null() const { return nullptr; }
    bool isSprite(Node n) const { return asSprite(n) != nullptr; }
    const char* name(Node n) const { return n->get_name().c_str(); }
    bool visible(Node n) const { return n->get_visible(); }
    gameswf_ext::Matrix matrix(Node n) const { return toExt(n->get_matrix()); }
    uint8_t mouseFlag(Node n) const { return n->m_gameloft_mouse_flag; }
    uint8_t enabledByte(Node n) const { return asSprite(n)->m_enabled ? 1 : 0; }
    bool isEnabled(Node n) const { return n->is_enabled(); }
    int childCount(Node n) const { return asSprite(n)->m_display_list.size(); }
    Node child(Node n, int i) const { return asSprite(n)->m_display_list.get_character(i); }
    Node topmost(Node n, float x, float y) const {
        character* te = nullptr;
        return n->get_topmost_mouse_entity(te, x, y) ? te : nullptr;
    }
    bool canHandle(Node n) const { return n->can_handle_mouse_event(); }

    // World matrix cache.
    Node parent(Node n) const { return n->get_parent(); }
    gameswf_ext::Matrix local(Node n) const { return toExt(n->m_matrix); }
    void setLocal(Node n, const gameswf_ext::Matrix& m) const { n->m_matrix = toFork(m); }
    gameswf_ext::Matrix world(Node n) const { return toExt(n->m_gameloft_world_matrix); }
    void setWorld(Node n, const gameswf_ext::Matrix& m) const { n->m_gameloft_world_matrix = toFork(m); }
    bool dirty(Node n) const { return n->m_gameloft_world_dirty; }
    void setDirty(Node n, bool d) const { n->m_gameloft_world_dirty = d; }
};

}  // namespace

matrix gameloft_world_matrix(const character* ch) {
    ForkTree tree;
    return toFork(gameswf_ext::worldMatrix(tree, const_cast<character*>(ch)));
}

character* gameloft_sprite_topmost_mouse_entity(sprite_instance* sprite, float x, float y) {
    ForkTree tree;
    return gameswf_ext::spriteTopmostMouseEntity(tree, static_cast<character*>(sprite), x, y);
}

bool gameloft_sprite_can_handle_mouse_event(sprite_instance* sprite) {
    ForkTree tree;
    return gameswf_ext::spriteCanHandleMouseEvent(tree, static_cast<character*>(sprite));
}

void gameloft_notify_set_member(character* ch, const tu_stringi& name) {
    if (gameswf_ext::isMouseEventMemberName(name.c_str())) ch->m_gameloft_mouse_flag = 1;
}

bool gameloft_can_handle_mouse_event(character* ch) {
    ForkTree tree;
    return gameswf_ext::canHandleMouseEvent(tree, ch);
}

void gameloft_find_characters(character* root, const char* name, int flags, std::vector<character*>& out) {
    ForkTree tree;
    out.clear();
    gameswf_ext::collectCharacters(tree, root, name, flags, out);
}

void gameloft_set_cursor_matrix(character* ch, const gameswf_ext::Matrix& m) {
    ForkTree tree;
    gameswf_ext::setLocalMatrix(tree, ch, m);
}

void gameloft_set_enabled_byte(sprite_instance* sprite, bool enabled) { sprite->m_enabled = enabled; }
bool gameloft_enabled_byte(const sprite_instance* sprite) { return sprite->m_enabled; }

int gameloft_get_blend_mode(const character* ch) {
    int mode = 0;
    for (; ch; ch = ch->get_parent()) {
        if (ch->get_blend_mode() != 0) mode = ch->get_blend_mode();
    }
    return mode;
}

void gameloft_sprite_display_blend_mode(sprite_instance* sprite) {
    if (auto* handler = dynamic_cast<gameloft_blend_mode_handler*>(get_render_handler()))
        handler->gameloft_set_blend_mode(gameloft_get_blend_mode(sprite));
}

namespace {

gameloft_font_metrics_provider g_fontMetrics = nullptr;

// A font handle of the layout: the field font or an html font copy (font::copy_from with a face,
// bold +0x49 or italic +0x48). The fork has no font copies, so a copy is the fork font that the
// face names (movie_def_impl::find_font) and the bold and italic bytes the copy carries.
struct ForkLayoutFont {
    font* f = nullptr;
    bool bold = false, italic = false;
};

struct ForkLayout {
    using Font = ForkLayoutFont;
    using Glyph = glyph;
    // font::get_units_per_em 0x3b1ff1 and get_height 0x3b253d ask the platform glyph providers;
    // the fork's provider has no font entities, so the host answers for its device fonts. Without
    // an answer the original's no-provider values apply (1 and 0).
    void metrics(const Font& f, float& unitsPerEm, float& height) const {
        unitsPerEm = 1.0f;
        height = 0.0f;
        if (g_fontMetrics) g_fontMetrics(f.f->get_name().c_str(), f.bold, f.italic, &unitsPerEm, &height);
    }
    float unitsPerEm(const Font& f) const { float u, h; metrics(f, u, h); return u; }
    float height(const Font& f) const { float u, h; metrics(f, u, h); return h; }
    float kerning(const Font& f, int last, int code) const { return f.f->get_kerning_adjustment(last, code); }
    float descent(const Font& f) const { return f.f->get_descent(); }
    float leading(const Font& f) const { return f.f->get_leading(); }
    bool defineFont3(const Font& f) const { return f.f->is_define_font3(); }
    Glyph glyph() const { return Glyph(); }
    bool getGlyph(const Font& f, Glyph& g, uint16_t code, int fontSize) const {
        const bool bold = f.f->is_bold(), italic = f.f->is_italic();
        f.f->set_bold(f.bold);
        f.f->set_italic(f.italic);
        const bool found = f.f->get_glyph(&g, code, fontSize);
        f.f->set_bold(bold);
        f.f->set_italic(italic);
        return found;
    }
    float& advance(Glyph& g) const { return g.m_glyph_advance; }
    void setCode(Glyph&, uint16_t) const {}
    void setFontSize(Glyph& g, int size) const { g.m_fontsize = size; }
};

}  // namespace

void gameloft_set_font_metrics_provider(gameloft_font_metrics_provider provider) { g_fontMetrics = provider; }

// edit_text_character::format_text(bool) 0x3dbb9d with append_text 0x3da40d and align_line
// 0x3d87a1 (gameswf_ext.h), written into the fork's glyph records. The original draws the records
// in field coordinates (display_glyph_records with the identity matrix): no rect origin is added.
void gameloft_format_text(edit_text_character* edit, bool html) {
    using Record = gameswf_ext::LayoutRecord<ForkLayout>;
    ForkLayout adapter;
    gameswf_ext::LayoutField field;
    field.xMin = edit->m_def->m_rect.m_x_min;
    field.xMax = edit->m_def->m_rect.m_x_max;
    field.multiline = edit->m_def->m_multiline;
    field.align = static_cast<int>(edit->m_alignment);
    field.leftMargin = edit->m_left_margin;
    field.rightMargin = edit->m_right_margin;
    field.indent = edit->m_indent;
    field.leading = edit->m_leading;
    gameswf_ext::LayoutState state;
    state.cursor = edit->m_cursor;
    state.xCursor = edit->m_xcursor;
    state.yCursor = edit->m_ycursor;
    std::vector<Record> records;
    ForkLayoutFont fieldFont{edit->m_font.get_ptr(), false, false};
    if (fieldFont.f) {
        fieldFont.bold = fieldFont.f->is_bold();
        fieldFont.italic = fieldFont.f->is_italic();
    }
    const uint8_t color[4] = {edit->m_color.m_r, edit->m_color.m_g, edit->m_color.m_b, edit->m_color.m_a};
    movie_def_impl* md = cast_to<movie_def_impl>(edit->m_def->m_root_def);
    const auto fontOf = [&](const gameswf_ext::HtmlParse& parse, int index) {
        if (index < 0) return fieldFont;
        // Every copy chain starts at the field font, and copy_from carries its name, bold and italic
        // bytes; HtmlFont already holds what the chain changed.
        ForkLayoutFont copy = fieldFont;
        const gameswf_ext::HtmlFont& top = parse.fonts[static_cast<size_t>(index)];
        copy.bold = top.bold || fieldFont.bold;
        copy.italic = top.italic || fieldFont.italic;
        if (top.hasFace && md) {
            if (font* named = md->find_font(top.face.c_str())) copy.f = named;
        }
        return copy;
    };
    gameswf_ext::formatText(adapter, state, field, records, std::string(edit->m_text.c_str()), fieldFont,
                            fieldFont.f != nullptr, edit->m_text_height, color, html, fontOf);

    edit->m_text_glyph_records.resize(0);
    for (const Record& source : records) {
        text_glyph_record rec;
        rec.m_style.m_font = source.font.f;
        rec.m_style.m_color = rgba(source.color[0], source.color[1], source.color[2], source.color[3]);
        rec.m_style.m_x_offset = source.x;
        rec.m_style.m_y_offset = source.y;
        rec.m_style.m_text_height = source.height;
        rec.m_style.m_has_x_offset = source.hasX != 0;
        rec.m_style.m_has_y_offset = source.hasY != 0;
        // The fork renderer scales glyph shapes by m_scale (the EM square of the run's font).
        rec.m_style.m_scale = source.height / 1024.0f;
        if (source.font.f && source.font.f->is_define_font3()) rec.m_style.m_scale /= 20.0f;
        for (const glyph& g : source.glyphs) rec.m_glyphs.push_back(g);
        edit->m_text_glyph_records.push_back(rec);
    }
    edit->m_text_bounding_box.m_x_min = state.bounds.xMin;
    edit->m_text_bounding_box.m_x_max = state.bounds.xMax;
    edit->m_text_bounding_box.m_y_min = state.bounds.yMin;
    edit->m_text_bounding_box.m_y_max = state.bounds.yMax;
    edit->m_xcursor = state.xCursor;
    edit->m_ycursor = state.yCursor;
    edit->m_x = state.x;
    edit->m_y = state.y;
}

// edit_text_character::set_text(const tu_string&, bool) 0x3dbd4d.
void edit_text_character::set_text(const tu_string& new_text, bool html) {
    if (strcasecmp(m_text.c_str(), new_text.c_str()) == 0) return;
    m_text = new_text;
    if (m_def->m_max_length > 0 && m_text.length() > m_def->m_max_length) m_text.resize(m_def->m_max_length);
    format_text(html);
}

// edit_text_character::format_text(bool) 0x3dbb9d: html selects html_reader::parse over the
// definition's own flag.
void edit_text_character::format_text(bool html) {
    m_gameloft_html_override = html ? 1 : 0;
    format_text();
    m_gameloft_html_override = -1;
}

// edit_text_character::set_text_value(const tu_string&, bool) 0x3dc339.
void edit_text_character::set_text_value(const tu_string& new_text, bool html) {
    set_text(new_text, html);
    if (get_var_name().size() > 0) {
        as_object* ch = get_parent();
        tu_string path;
        tu_string var = get_var_name();
        if (as_environment::parse_path(get_var_name(), &path, &var)) ch = ch->find_target(path.c_str());
        if (ch) ch->set_member(var, new_text.c_str());
    }
}

}  // namespace gameswf

bool sprite_can_handle_mouse_event_callback(gameswf::character* ch) {
    return gameswf::gameloft_can_handle_mouse_event(ch);
}
