// Gameloft GameSWF extensions over the pinned fork (OG-131). See gameswf_ext.h and GAMESWF.md.

#include "gameswf_ext.h"

#include "gameswf/gameswf_character.h"
#include "gameswf/gameswf_movie_def.h"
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

// html_reader over the fork's text layout: each parsed run gets the original attributes (font
// copy, size, colour) and is laid out by the fork's format_plain_text, as the fork's own html path
// does for its spans.
bool gameloft_format_html_text(edit_text_character* edit, text_glyph_record& rec) {
    const uint8_t color[4] = {edit->m_color.m_r, edit->m_color.m_g, edit->m_color.m_b, edit->m_color.m_a};
    const gameswf_ext::HtmlParse parse = gameswf_ext::htmlParse(edit->m_text.c_str(), color, edit->m_text_height);
    font* fieldFont = rec.m_style.m_font;
    movie_def_impl* md = cast_to<movie_def_impl>(edit->m_def->m_root_def);
    for (const gameswf_ext::HtmlEvent& event : parse.events) {
        if (event.kind != gameswf_ext::HtmlEvent::Text) continue;  // append_image: no fork equivalent
        font* runFont = fieldFont;
        bool bold = false, italic = false;
        for (int f = event.attributes.font; f >= 0; f = parse.fonts[f].base) {
            const gameswf_ext::HtmlFont& copy = parse.fonts[f];
            bold = bold || copy.bold;
            italic = italic || copy.italic;
        }
        if (event.attributes.font >= 0 && parse.fonts[event.attributes.font].hasFace && md) {
            if (font* named = md->find_font(parse.fonts[event.attributes.font].face.c_str())) runFont = named;
        }
        if (rec.m_glyphs.size() > 0) {
            edit->m_text_glyph_records.push_back(rec);
            rec.m_glyphs.resize(0);
        }
        rec.m_style.m_font = runFont;
        rec.m_style.m_color = rgba(event.attributes.color[0], event.attributes.color[1], event.attributes.color[2],
                                   event.attributes.color[3]);
        rec.m_style.m_text_height = static_cast<float>(event.attributes.size);
        rec.m_style.m_scale = rec.m_style.m_text_height / 1024.0f;
        if (runFont->is_define_font3()) rec.m_style.m_scale /= 20.0f;
        const bool savedBold = runFont->is_bold(), savedItalic = runFont->is_italic();
        runFont->set_bold(savedBold || bold);
        runFont->set_italic(savedItalic || italic);
        edit->format_plain_text(tu_string(event.text.c_str()), rec);
        runFont->set_bold(savedBold);
        runFont->set_italic(savedItalic);
    }
    return true;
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
