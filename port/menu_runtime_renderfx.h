#pragma once

// OG-230 (cluster K43, HOST_INVENTORY.md): the production RetailRenderFXHost, RenderFX's GameSWF and
// listener endpoints (menufx.cpp: Update 0x3f0041, UpdateCursor 0x3ef511, UpdateInput 0x3efced,
// SetFocus 0x3ef201, SendEvent 0x3ef139, GotoFrame 0x3ec219, SetEnabled 0x3ec271, CanHandleMouseEvent
// 0x3eca0d, GetLocalPosition 0x3eccd9) over the patched GameSWF fork (gameswf_ext.h, GAMESWF.md).
// Each method and its native owner:
//
//   orientation        gameswf::get_render_handler 0x3c5e25 vt+0xa4 get_orientation. The active handler
//                      is the menu's MenuRaster renderer, which does not override the slot, so this is
//                      render_handler::get_orientation 0x3c6428 (`movs r0, #0`). The retail
//                      render_handler_irrlicht override 0x3c9fd1 reads the Irrlicht driver's ortho
//                      orientation (+0x4bc), which the native renderer does not have. A NULL handler throws
//                      (the original dereferences it).
//   geometry           root +0x24 / +0x28 / +0x2c / +0x30 viewport and the movie definition (+0xc)
//                      +0xb4 / +0xb8 / +0xbc / +0xc0 frame rectangle: gameswf::root m_viewport_* and
//                      m_def->m_frame_size
//   rootMovie          root +0x10 (m_movie): root::get_root_movie
//   notifyMouseState   gameswf::root::notify_mouse_state
//   topmostEntity      character vt+0x60 get_topmost_mouse_entity (sprite_instance 0x3d2b99, the fork's
//                      Gameloft port)
//   worldMatrix        character::get_world_matrix (the fork's cached world matrix, OG-131)
//   isSprite           as_object vt+0x8 is(2): AS_SPRITE
//   gotoLabeledFrame   character vt+0x90 goto_labeled_frame (sprite_instance 0x3d29e5, character 0x3a7249)
//   gotoFrame          character vt+0x13c goto_frame (sprite_instance 0x3d3919, character 0x3a72ed)
//   setPlayState       character vt+0x88 set_play_state (sprite_instance 0x3d2a3d, character 0x3a7241):
//                      state 0 PLAY, 1 STOP
//   playState          character vt+0x8c get_play_state (sprite_instance 0x3d2549 +0x1a4, character
//                      0x3a7245 returns 1)
//   spriteEnabled / setSpriteEnabled   sprite_instance +0x2a4 (gameloft_enabled_byte / set_enabled_byte)
//   characterMouseFlag character +0x133 (m_gameloft_mouse_flag)
//   name               character +0x88 tu_string (get_name). Every RenderFX caller passes a live
//                      character; NULL throws (the original reads +0x88 of it).
//   setCursorMatrix    the cursor sprite's +0xe0 matrix and +0xf8 byte (gameloft_set_cursor_matrix)
//   findCharacters     RenderFX::FindCharacters 0x3ed2ad (gameloft_find_characters)
//   invokeASCallback   RenderFX::InvokeASCallback(character*, const char*) 0x3eefad
//   advance            gameswf::root::advance(float, bool) 0x3cea71, the bool RenderFX::Update passes
//   bound              (OG-392) character vt+0x120 get_bound(rect*) (character::get_bound 0x3a9779; sprite_instance
//                      0x3d2ce1): the fork's character::get_bound; NULL throws
//   parent             (OG-285) character +0x84 (weak, proxy +0x80): character::get_parent
//   findTarget         (OG-285) root::get_root_movie 0x3cdd71 -> as_object::find_target 0x3c0839, is(1) AS_CHARACTER
//   isEditText         (OG-285) as_object vt+0x8 is(0x1e): AS_EDIT_TEXT
//   setEditText        (OG-285) edit_text_character::set_text_value(const tu_string&, bool) 0x3dc339
//   textGlyphs / preloadGlyphs   (OG-285) RenderFX::PreloadGlyphs 0x3edc7d / 0x3edbd9 / 0x3ed9ed over the fork's
//                      edit text and font::get_glyph 0x3b1e41 (the installed glyph provider, menu_font.cpp)
//   clearGlyphProviders   (OG-285) glyph_provider::clear 0x3b2ddd / bitmap_glyph_provider::clear 0x3a650d: the port's
//                      provider (menu_font.cpp) keeps no face entity or glyph image between requests, so there is
//                      nothing to release (MENUS.md, OG-285: a recorded deviation, like the texture-cache store)
//   onEvent / canHandleEvent   RenderFX +0xc8 EventListener vt+0x0 / vt+0x8: the listener given at
//                      construction (retail: MenuFX::OnEvent 0x3f02a9 / MenuFX::CanHandleEvent 0x3f0275)

#include "retail_menu.h"

#include <functional>
#include <memory>

namespace gameswf {
struct root;
} // namespace gameswf

// RenderFX::EventListener (RenderFX +0xc8; RenderFX::SetEventListener). The retail listener is
// MenuFX (MenuFX::MenuFX 0x3ed159 registers its +0xcc base): OnEvent 0x3f02a9 and CanHandleEvent
// 0x3f0275 hand the event to the current state's handler (MenuFX::GetStateHandler 0x3f01d1, State
// vt+0x24 / vt+0x2c) while the state stack (+0xe4) is not empty; with an empty stack OnEvent does
// nothing and CanHandleEvent returns 1.
class RetailFxEventListener {
  public:
    virtual ~RetailFxEventListener() = default;
    virtual void onEvent(RetailFxEvent &event) = 0;       // vt+0x0
    virtual bool canHandleEvent(RetailFxEvent &event) = 0; // vt+0x8
    // OG-481: vt+0x4 OnFSCommand (MenuFX::OnFSCommand 0x3eca89: the current state's vt+0x28 while the stack is not
    // empty). A listener without it keeps this explicit throw.
    virtual void onFSCommand(const char *, const char *)
    {
        throw RetailMenuError("RenderFX::EventListener vt+0x4 (OnFSCommand) has no owner on this listener.");
    }
};

class RetailMenuRenderFXHost final : public RetailRenderFXHost {
  public:
    // root: the loaded menu movie (RenderFX +0x18 gameswf::player's root, player::get_root 0x3c245d),
    // resolved per call; NULL throws. listener: RenderFX +0xc8.
    RetailMenuRenderFXHost(std::function<gameswf::root *()> root, RetailFxEventListener &listener);

    // OG-692: one gameswf::gc_ptr per held character, so these references count along with the movie's own.
    void addRef(RetailFxRef character) override;
    void dropRef(RetailFxRef character) override;
    int32_t orientation() override;
    RetailFxGeometry geometry() override;
    RetailFxRef rootMovie() override;
    void notifyMouseState(int32_t x, int32_t y, int32_t buttons) override;
    RetailFxRef topmostEntity(RetailFxRef target, float x, float y) override;
    RetailFxMatrix worldMatrix(RetailFxRef character) override;
    bool isSprite(RetailFxRef character) override;
    bool gotoLabeledFrame(RetailFxRef character, const char *label) override;
    void gotoFrame(RetailFxRef character, int32_t frame) override;
    void setPlayState(RetailFxRef character, int32_t state) override;
    int32_t playState(RetailFxRef character) override;
    bool spriteEnabled(RetailFxRef sprite) override;
    void setSpriteEnabled(RetailFxRef sprite, bool enabled) override;
    bool characterMouseFlag(RetailFxRef character) override;
    std::string name(RetailFxRef character) override;
    void setCursorMatrix(RetailFxRef sprite, const RetailFxMatrix &matrix) override;
    std::vector<RetailFxRef> findCharacters(RetailFxRef root, const char *pattern, int32_t depth) override;
    void invokeASCallback(RetailFxRef character, const char *callback) override;
    void advance(float seconds, bool wholeFrames) override;
    RetailFxRect bound(RetailFxRef character) override;
    int32_t currentFrame(RetailFxRef character) override;
    RetailFxRef parent(RetailFxRef character) override;
    RetailFxRef findTarget(const char *path) override;
    bool isEditText(RetailFxRef character) override;
    void clearGlyphProviders() override;
    void setEditText(RetailFxRef character, const char *text, bool html) override;
    RetailFxTextGlyphs textGlyphs(RetailFxRef character) override;
    int32_t preloadGlyphs(const std::vector<uint16_t> &codes, const char *font, int32_t size, bool bold,
                          bool italic) override;
    void onEvent(RetailFxEvent &event) override;
    bool canHandleEvent(RetailFxEvent &event) override;
    void onFSCommand(const char *command, const char *arguments) override; // OG-481: the listener's vt+0x4

  private:
    gameswf::root &movie(const char *read);
    std::function<gameswf::root *()> root;
    RetailFxEventListener &listener;
    struct Held;
    std::shared_ptr<Held> held;
};
