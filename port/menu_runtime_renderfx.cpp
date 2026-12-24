#include "menu_runtime_renderfx.h"

#include "gameswf_ext.h"

#include "gameswf/gameswf_action.h"
#include "gameswf/gameswf_environment.h"
#include "gameswf/gameswf_font.h"
#include "gameswf/gameswf_player.h"
#include "gameswf/gameswf_render.h"
#include "gameswf/gameswf_root.h"
#include "gameswf/gameswf_sprite.h"
#include "gameswf/gameswf_text.h"

#include "base/utf8.h"

#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace {
gameswf::character *fx(RetailFxRef ref) { return reinterpret_cast<gameswf::character *>(ref); }
RetailFxRef ref(gameswf::character *ch) { return reinterpret_cast<RetailFxRef>(ch); }
// as_object vt+0x8 is(2): AS_SPRITE.
gameswf::sprite_instance *sprite(RetailFxRef character) {
    auto *ch = fx(character);
    return ch && ch->is(gameswf::AS_SPRITE) ? static_cast<gameswf::sprite_instance *>(ch) : nullptr;
}
gameswf::character &live(RetailFxRef character, const char *read) {
    if (!character)
        throw std::logic_error(std::string("RetailRenderFXHost::") + read + " of a NULL character (the original "
                                                                            "dereferences it).");
    return *fx(character);
}
} // namespace

struct RetailMenuRenderFXHost::Held {
    struct Entry {
        gameswf::gc_ptr<gameswf::character> character;
        int32_t count = 0;
    };
    std::unordered_map<RetailFxRef, Entry> characters;
};

RetailMenuRenderFXHost::RetailMenuRenderFXHost(std::function<gameswf::root *()> root, RetailFxEventListener &listener)
    : root(std::move(root)), listener(listener), held(std::make_shared<Held>()) {}

void RetailMenuRenderFXHost::addRef(RetailFxRef character) {
    auto &added = live(character, "addRef");
    auto &entry = held->characters[character];
    if (!entry.count++)
        entry.character = &added;
}

void RetailMenuRenderFXHost::dropRef(RetailFxRef character) {
    const auto found = held->characters.find(character);
    if (found == held->characters.end())
        throw std::logic_error("RetailRenderFXHost::dropRef of a character without a counted reference.");
    if (--found->second.count)
        return;
    // The last reference may destroy the character and everything below it: the entry goes first.
    const gameswf::gc_ptr<gameswf::character> last(found->second.character);
    held->characters.erase(found);
}

gameswf::root &RetailMenuRenderFXHost::movie(const char *read) {
    if (auto *loaded = root ? root() : nullptr)
        return *loaded;
    throw std::logic_error(std::string("RetailRenderFXHost::") + read + " before RenderFX::Load 0x3edde5 loaded the "
                                                                        "movie (player::get_root 0x3c245d is NULL).");
}

// RenderFX::UpdateCursor 0x3ef536..0x3ef540: get_render_handler() vt+0xa4. MenuRaster's renderer does not
// override get_orientation, so the slot is the base render_handler::get_orientation 0x3c6428 (returns 0).
int32_t RetailMenuRenderFXHost::orientation() {
    if (!gameswf::get_render_handler())
        throw std::logic_error("RetailRenderFXHost::orientation: gameswf::get_render_handler 0x3c5e25 is NULL (the "
                               "original calls its vt+0xa4).");
    return 0;
}

// RenderFX::UpdateCursor 0x3ef54a..0x3ef5d8: root (+0x1c) +0x24 / +0x28 / +0x2c / +0x30 and the movie
// definition (+0xc) +0xb4 x_min / +0xb8 x_max / +0xbc y_min / +0xc0 y_max.
RetailFxGeometry RetailMenuRenderFXHost::geometry() {
    auto &r = movie("geometry");
    const auto &frame = r.m_def->m_frame_size;
    return {r.m_viewport_x0, r.m_viewport_y0, r.m_viewport_width, r.m_viewport_height,
            frame.m_x_min,   frame.m_x_max,   frame.m_y_min,       frame.m_y_max};
}

// root +0x10 (m_movie).
RetailFxRef RetailMenuRenderFXHost::rootMovie() { return ref(movie("rootMovie").get_root_movie()); }

void RetailMenuRenderFXHost::notifyMouseState(int32_t x, int32_t y, int32_t buttons) {
    movie("notifyMouseState").notify_mouse_state(x, y, buttons);
}

// character vt+0x60 get_topmost_mouse_entity(te, x, y): the entity, or NULL when it reports no hit.
RetailFxRef RetailMenuRenderFXHost::topmostEntity(RetailFxRef target, float x, float y) {
    gameswf::character *te = nullptr;
    return live(target, "topmostEntity").get_topmost_mouse_entity(te, x, y) ? ref(te) : nullptr;
}

// character::get_world_matrix: m_[0][0], m_[0][1], m_[0][2], m_[1][0], m_[1][1], m_[1][2].
RetailFxMatrix RetailMenuRenderFXHost::worldMatrix(RetailFxRef character) {
    const auto m = live(character, "worldMatrix").get_world_matrix();
    return {m.m_[0][0], m.m_[0][1], m.m_[0][2], m.m_[1][0], m.m_[1][1], m.m_[1][2]};
}

bool RetailMenuRenderFXHost::isSprite(RetailFxRef character) {
    return live(character, "isSprite").is(gameswf::AS_SPRITE);
}

// vt+0x90: sprite_instance::goto_labeled_frame 0x3d29e5; the base character::goto_labeled_frame 0x3a7249
// returns 0 (the fork's base asserts instead, so a non-sprite takes the original's result here).
bool RetailMenuRenderFXHost::gotoLabeledFrame(RetailFxRef character, const char *label) {
    live(character, "gotoLabeledFrame");
    auto *s = sprite(character);
    return s ? s->goto_labeled_frame(label) : false;
}

// vt+0x13c: sprite_instance::goto_frame 0x3d3919; character::goto_frame 0x3a72ed is empty (as the fork's).
void RetailMenuRenderFXHost::gotoFrame(RetailFxRef character, int32_t frame) {
    live(character, "gotoFrame").goto_frame(frame);
}

// vt+0x88: sprite_instance::set_play_state 0x3d2a3d; character::set_play_state 0x3a7241 is empty (as the
// fork's). The state is the raw play_state: 0 PLAY, 1 STOP.
void RetailMenuRenderFXHost::setPlayState(RetailFxRef character, int32_t state) {
    live(character, "setPlayState").set_play_state(static_cast<gameswf::character::play_state>(state));
}

// vt+0x8c: sprite_instance::get_play_state 0x3d2549 (+0x1a4); character::get_play_state 0x3a7245 returns 1
// (STOP; the fork's base asserts instead, so a non-sprite takes the original's result here).
int32_t RetailMenuRenderFXHost::playState(RetailFxRef character) {
    live(character, "playState");
    auto *s = sprite(character);
    return s ? static_cast<int32_t>(s->get_play_state()) : 1;
}

// sprite_instance +0x2a4 (RenderFX reads it only after is(2)).
bool RetailMenuRenderFXHost::spriteEnabled(RetailFxRef character) {
    auto *s = sprite(character);
    if (!s)
        throw std::logic_error("RetailRenderFXHost::spriteEnabled: sprite_instance +0x2a4 of a character that is "
                               "not a sprite (RenderFX tests is(2) first).");
    return gameswf::gameloft_enabled_byte(s);
}

void RetailMenuRenderFXHost::setSpriteEnabled(RetailFxRef character, bool enabled) {
    auto *s = sprite(character);
    if (!s)
        throw std::logic_error("RetailRenderFXHost::setSpriteEnabled: sprite_instance +0x2a4 of a character that is "
                               "not a sprite (RenderFX::SetEnabled 0x3ec271 tests is(2) first).");
    gameswf::gameloft_set_enabled_byte(s, enabled);
}

// character +0x133 (sprite_instance::notify_set_member 0x3d40f9 sets it).
bool RetailMenuRenderFXHost::characterMouseFlag(RetailFxRef character) {
    return live(character, "characterMouseFlag").m_gameloft_mouse_flag != 0;
}

// character +0x88 tu_string (RenderFX::Update 0x3f00e2..0x3f00ec: the inline buffer, or +0x94 when the
// first byte is 0xff).
std::string RetailMenuRenderFXHost::name(RetailFxRef character) {
    return live(character, "name").get_name().c_str();
}

// RenderFX::UpdateCursor 0x3ef64a..0x3ef662: the cursor sprite's +0xe0 matrix (six words) and +0xf8 = 1.
void RetailMenuRenderFXHost::setCursorMatrix(RetailFxRef character, const RetailFxMatrix &m) {
    gameswf::gameloft_set_cursor_matrix(&live(character, "setCursorMatrix"), {m[0], m[1], m[2], m[3], m[4], m[5]});
}

// RenderFX::FindCharacters 0x3ed2ad.
std::vector<RetailFxRef> RetailMenuRenderFXHost::findCharacters(RetailFxRef from, const char *pattern, int32_t depth) {
    std::vector<gameswf::character *> found;
    gameswf::gameloft_find_characters(fx(from), pattern, depth, found);
    std::vector<RetailFxRef> out;
    out.reserve(found.size());
    for (auto *ch : found)
        out.push_back(ref(ch));
    return out;
}

// RenderFX::InvokeASCallback(character*, const char*) 0x3eefad: NULL returns 0 (0x3eefcc). A sprite, or
// else the live parent sprite (+0x80 / +0x84 weak pointer), owns the environment (+0x1c0); the member is
// read with vt+0x20 get_member and called with no arguments, this = the character, first_arg = the
// environment's top index (+0x1c4 - 1).
void RetailMenuRenderFXHost::invokeASCallback(RetailFxRef character, const char *callback) {
    auto *ch = fx(character);
    if (!ch)
        return;
    auto *owner = sprite(character);
    if (!owner)
        owner = gameswf::cast_to<gameswf::sprite_instance>(ch->get_parent());
    if (!owner)
        return;
    gameswf::as_value function;
    if (!ch->get_member(callback, &function))
        return;
    auto *env = &owner->m_as_environment;
    gameswf::call_method(function, env, gameswf::as_value(ch), 0, env->get_top_index());
}

// RenderFX::Update 0x3f0064..0x3f0086: player::get_root, then root::advance(ms / 1000, wholeFrames)
// 0x3cea71. With the flag clear (MenuFX::Update's call, the only production one) the movie advances once by
// the elapsed time when the remainder reaches a frame; with it set, root::advance repeats whole frames while
// the remainder holds one (0x3ceb06..0x3ceb54), which is the fork's force_realtime_framerate loop.
void RetailMenuRenderFXHost::advance(float seconds, bool wholeFrames) {
    auto &r = movie("advance");
    if (!wholeFrames) {
        r.advance(seconds);
        return;
    }
    auto *player = r.m_player.get_ptr();
    if (!player)
        throw std::logic_error("RetailRenderFXHost::advance: gameswf::root::advance 0x3cea71 of a root without its "
                               "player.");
    const bool previous = player->get_force_realtime_framerate();
    player->set_force_realtime_framerate(true);
    try {
        r.advance(seconds);
    } catch (...) {
        player->set_force_realtime_framerate(previous);
        throw;
    }
    player->set_force_realtime_framerate(previous);
}

// OG-392: character vt+0x120 get_bound(rect*) (Widgets::Volumes::OnEvent 0x2effea..0x2efff8: the event character's
// local bounds, m_x_min / m_x_max / m_y_min / m_y_max).
// OG-479: vt+0x12c get_current_frame: sprite_instance m_current_frame, character -1 (as the fork's).
int32_t RetailMenuRenderFXHost::currentFrame(RetailFxRef character) {
    return live(character, "currentFrame").get_current_frame();
}

RetailFxRect RetailMenuRenderFXHost::bound(RetailFxRef character) {
    gameswf::rect bounds{};
    live(character, "bound").get_bound(&bounds);
    return {bounds.m_x_min, bounds.m_x_max, bounds.m_y_min, bounds.m_y_max};
}

// OG-285: character +0x84 weak parent (+0x80 proxy).
RetailFxRef RetailMenuRenderFXHost::parent(RetailFxRef character) {
    return ref(live(character, "parent").get_parent());
}

// OG-285: RenderFX::Find 0x3edf6e..0x3edfa4: find_target of the root movie; NULL unless it is(1).
RetailFxRef RetailMenuRenderFXHost::findTarget(const char *path) {
    auto *target = movie("findTarget").get_root_movie()->find_target(gameswf::as_value(path));
    return ref(gameswf::cast_to<gameswf::character>(target));
}

bool RetailMenuRenderFXHost::isEditText(RetailFxRef character) {
    return live(character, "isEditText").is(gameswf::AS_EDIT_TEXT);
}

namespace {
gameswf::edit_text_character &editText(RetailFxRef character, const char *read) {
    if (auto *edit = gameswf::cast_to<gameswf::edit_text_character>(&live(character, read)))
        return *edit;
    throw std::logic_error(std::string("RetailRenderFXHost::") + read + " of a character that is not an edit text "
                                                                        "(RenderFX tests is(0x1e) first).");
}
} // namespace

// OG-285: RenderFX::ClearFonts 0x3eee95's provider clears drop the face entities (+0x4 hash) and, with a texture cache,
// the packed glyph images, which the next get_glyph loads again. The port's provider (menu_font.cpp MenuFont) makes a new
// face and a new image for each request and holds neither, so there is nothing to release here. Deviation: it keeps the
// loaded font files and the measured line heights, which the original would read again from the same files.
void RetailMenuRenderFXHost::clearGlyphProviders() { movie("clearGlyphProviders"); }

void RetailMenuRenderFXHost::setEditText(RetailFxRef character, const char *text, bool html) {
    editText(character, "setEditText").set_text_value(tu_string(text), html);
}

// RenderFX::PreloadGlyphs() 0x3edc7d's reads, and 0x3edbd9's loop: decode_next_unicode_character until 0, each code
// stored as an unsigned short.
RetailFxTextGlyphs RetailMenuRenderFXHost::textGlyphs(RetailFxRef character) {
    auto &edit = editText(character, "textGlyphs");
    RetailFxTextGlyphs out;
    const char *at = edit.m_text.c_str();
    while (const Uint32 code = utf8::decode_next_unicode_character(&at))
        out.codes.push_back(static_cast<uint16_t>(code));
    if (out.codes.empty())
        return out;
    auto *font = edit.m_font.get_ptr();
    if (!font)
        throw std::logic_error("RetailRenderFXHost::textGlyphs: the edit text's font +0x1bc is NULL (RenderFX::"
                               "PreloadGlyphs 0x3edc7d reads its name).");
    out.font = font->get_name().c_str();
    out.textHeight = edit.m_text_height;
    out.bold = font->is_bold();
    out.italic = font->is_italic();
    return out;
}

// RenderFX::PreloadGlyphs 0x3ed9ed: a fresh font (no SWF glyph table) asks the glyph provider for every code. The
// original then packs the image into the provider's texture cache (glyph_texture_cache::get_glyph_region 0x3b3491), which
// retail always has: MenuManager::setup 0x2e589c..0x2e58ae asks RenderFX::Initialize for 512 x 512. Deviation: that store
// is not ported (GAMESWF.md: the raster caches), because the port's glyph images live in the text records that show them.
// What is left is the code path of a context without a cache (0x3edaf6 / 0x3edb3a), which retail never takes; the images
// requested here are dropped, so this preload warms nothing.
int32_t RetailMenuRenderFXHost::preloadGlyphs(const std::vector<uint16_t> &codes, const char *name, int32_t size,
                                              bool bold, bool italic) {
    auto *player = movie("preloadGlyphs").m_player.get_ptr();
    if (!player)
        throw std::logic_error("RetailRenderFXHost::preloadGlyphs: RenderFX +0x18 (the gameswf::player) is NULL.");
    gameswf::gc_ptr<gameswf::font> font(new gameswf::font(player));
    font->set_bold(bold);
    font->set_italic(italic);
    font->set_name(name);
    for (const auto code : codes) {
        gameswf::glyph glyph;
        font->get_glyph(&glyph, code, size);
    }
    return static_cast<int32_t>(codes.size());
}

void RetailMenuRenderFXHost::onEvent(RetailFxEvent &event) { listener.onEvent(event); }

bool RetailMenuRenderFXHost::canHandleEvent(RetailFxEvent &event) { return listener.canHandleEvent(event); }

void RetailMenuRenderFXHost::onFSCommand(const char *command, const char *arguments) {
    listener.onFSCommand(command, arguments);
}
