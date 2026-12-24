#pragma once

// OG-130: original in-game menu logic of libsanangeles.so. See MENUS.md.
//   RenderFX (menufx.cpp, the Gameloft layer between the game and GameSWF):
//     Load 0x3edde5, Update 0x3f0041, UpdateCursor 0x3ef511, UpdateInput 0x3efced, SetFocus 0x3ef201,
//     ResetFocus 0x3ef365, SendEvent 0x3ef139, GotoFrame 0x3ec219, PlayAnim 0x3ec261,
//     SetEnabled 0x3ec271, CanHandleMouseEvent 0x3eca0d, GetLocalPosition 0x3eccd9,
//     Find 0x3ed6e5 / 0x3edf1d, ClearFonts 0x3eee95, PreloadGlyphs 0x3edc7d (OG-285).
//   MenuManager (MenuManager.cpp): update 0x2e4e7d, updateWidgetVisibility 0x2e49ad, getTextId 0x2e3f31,
//     getText 0x2e3f49, setText 0x2e51fd / 0x2e564d, setMenuFXText 0x2e45c5, getDepth 0x2e465d,
//     push 0x2e64bd, pop 0x2e6371, popTo 0x2e6419, popAll 0x2e6461, switchTo 0x2e62cd,
//     initMap 0x2e7165, updateMap 0x2e6fe1, _positionMapOnPoint 0x2e6731, _scrollMap 0x2e6865,
//     _zoomMap 0x2e6db1, updateMarkers 0x2e6949, Map::getScaledSize 0x2e6565.
//   Shop (Shop.cpp): trigger 0x305e29, Update 0x305f5d.
// Everything the original reaches through another subsystem (GameSWF, the touch screen, the player,
// StringManager, sound, state machine) is a host call, so the same logic runs over the pinned GameSWF
// fork in production and over recorded endpoints in tests/retail_menu.cpp.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

class RetailMenuError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// ---------------------------------------------------------------- RenderFX

struct RetailFxObject;                 // a gameswf::character (opaque to this layer)
using RetailFxRef = RetailFxObject*;

// gameswf::matrix m_[2][3], row-major: sx, shx, tx, shy, sy, ty.
using RetailFxMatrix = std::array<float, 6>;

// RenderFX::Cursor (16 bytes): x, y, rotation, pressed.
struct RetailFxCursor {
    float x = 0, y = 0, rotation = 0;
    int32_t pressed = 0;
};
bool operator==(const RetailFxCursor& a, const RetailFxCursor& b);  // floats compare bitwise

// RenderFX::Event as SendEvent dispatches it. Types: 0 focus in, 1 focus out, 2 clicked, 3 key,
// 4 press, 5 drag, 6 release, 7 release outside, 8 roll over, 9 roll out.
struct RetailFxEvent {
    RetailFxRef character = nullptr;
    std::string name;                  // the character's tu_string name
    int32_t type = 0;
    float x = 0, y = 0, z = 0;
    int32_t pressed = 0, keys = 0, controller = 0;
    bool handled = false;
};

class RetailRenderFXHost;

// OG-692: gameswf::smart_ptr<gameswf::character>. RenderFX::Controller +0x10..+0x20 and MenuFX::State +0x48 / +0x4c are
// counted references (assignment 0x2e77a9; ref_counted::drop_ref 0x3b4c0d in Controller::~Controller 0x3ed6a9 and
// State::~State 0x2e96f5), so a character that the movie removes (a frame change, removeMovieClip) lives until the last
// of them lets it go. The host counts (addRef / dropRef) and must outlive every reference.
class RetailFxHeld {
public:
    explicit RetailFxHeld(RetailRenderFXHost& host, RetailFxRef character = nullptr) : host(&host) { *this = character; }
    ~RetailFxHeld() { *this = nullptr; }
    RetailFxHeld(const RetailFxHeld&) = delete;
    RetailFxHeld& operator=(const RetailFxHeld& other) { return *this = other.character; }
    RetailFxHeld& operator=(RetailFxRef next);
    RetailFxHeld& operator=(std::nullptr_t) { return *this = static_cast<RetailFxRef>(nullptr); }
    operator RetailFxRef() const { return character; }

private:
    RetailRenderFXHost* host;
    RetailFxRef character = nullptr;
};

// RenderFX::Controller (0x28 bytes at RenderFX +0x24 + 0x28 * index).
struct RetailFxController {
    explicit RetailFxController(RetailRenderFXHost& host)
        : focus(host), hover(host), cursorSprite(host), pressed(host), drag(host) {}
    RetailFxCursor last;               // +0x00 previous cursor
    RetailFxHeld focus;                // +0x10
    RetailFxHeld hover;                // +0x14
    RetailFxHeld cursorSprite;         // +0x18
    RetailFxHeld pressed;              // +0x1c (released button waiting for its animation)
    RetailFxHeld drag;                 // +0x20
    bool enabled = false;              // +0x24
};

// Root geometry UpdateCursor reads: root +0x24/+0x28 viewport origin, +0x2c/+0x30 viewport size,
// movie definition +0xb4/+0xb8/+0xbc/+0xc0 frame rectangle (twips).
struct RetailFxGeometry {
    int32_t viewportX = 0, viewportY = 0, viewportWidth = 0, viewportHeight = 0;
    float frameXMin = 0, frameXMax = 0, frameYMin = 0, frameYMax = 0;
};

// gameswf::rect (16 bytes): m_x_min, m_x_max, m_y_min, m_y_max (twips).
struct RetailFxRect {
    float xMin = 0, xMax = 0, yMin = 0, yMax = 0;
};

// OG-285: what RenderFX::PreloadGlyphs() 0x3edc7d reads of one edit text (edit_text_character +0x180 text, +0x1b8
// text height in twips, +0x1bc font: +0x30 name, +0x48 italic, +0x49 bold) for PreloadGlyphs(const char*, const char*,
// int, bool, bool, filter*) 0x3edbd9: the text as the unsigned shorts of decode_next_unicode_character.
struct RetailFxTextGlyphs {
    std::vector<uint16_t> codes;
    std::string font;
    float textHeight = 0;
    bool bold = false, italic = false;
};

class RetailRenderFXHost {
public:
    virtual ~RetailRenderFXHost() = default;
    // OG-692: gameswf::ref_counted::add_ref 0x3b4c05 / drop_ref 0x3b4c0d of a character (RetailFxHeld).
    virtual void addRef(RetailFxRef character) = 0;
    virtual void dropRef(RetailFxRef character) = 0;
    // gameswf
    virtual int32_t orientation() = 0;                                    // render_handler vt+0xa4
    virtual RetailFxGeometry geometry() = 0;
    virtual RetailFxRef rootMovie() = 0;                                  // root +0x10
    virtual void notifyMouseState(int32_t x, int32_t y, int32_t buttons) = 0;
    virtual RetailFxRef topmostEntity(RetailFxRef target, float x, float y) = 0; // character vt+0x60
    virtual RetailFxMatrix worldMatrix(RetailFxRef character) = 0;
    virtual bool isSprite(RetailFxRef character) = 0;                     // is(2)
    virtual bool gotoLabeledFrame(RetailFxRef character, const char* label) = 0; // vt+0x90
    virtual void gotoFrame(RetailFxRef character, int32_t frame) = 0;    // vt+0x13c
    virtual void setPlayState(RetailFxRef character, int32_t state) = 0;  // vt+0x88, 0 play 1 stop
    virtual int32_t playState(RetailFxRef character) = 0;                 // vt+0x8c
    virtual bool spriteEnabled(RetailFxRef sprite) = 0;                   // sprite +0x2a4
    virtual void setSpriteEnabled(RetailFxRef sprite, bool enabled) = 0;
    virtual bool characterMouseFlag(RetailFxRef character) = 0;           // character +0x133
    virtual std::string name(RetailFxRef character) = 0;                  // +0x88 tu_string
    virtual void setCursorMatrix(RetailFxRef sprite, const RetailFxMatrix& matrix) = 0; // +0xe0, +0xf8
    virtual std::vector<RetailFxRef> findCharacters(RetailFxRef root, const char* pattern, int32_t depth) = 0;
    virtual void invokeASCallback(RetailFxRef character, const char* callback) = 0;
    virtual void advance(float seconds, bool paused) = 0;                 // root::advance
    // OG-392: character vt+0x120 get_bound(rect*) (character::get_bound 0x3a9779 in the gameswf::character vtable
    // 0x4ae350; sprite_instance 0x3d2ce1, button_character_instance 0x3a7d11): the character's local bounds in
    // twips (gameswf::rect m_x_min, m_x_max, m_y_min, m_y_max). Widgets::Volumes::OnEvent 0x2eff19 reads it for a
    // "btnVolume" drag. A host without GameSWF characters keeps this explicit throw.
    virtual RetailFxRect bound(RetailFxRef)
    {
        throw RetailMenuError("RetailRenderFXHost::bound: gameswf::character vt+0x120 get_bound (character::get_bound "
                              "0x3a9779) has no owner on this host.");
    }
    // OG-479: character vt+0x12c get_current_frame (sprite_instance: m_current_frame; character: -1). Widgets::
    // Achievements::Disable 0x2ef01d and OnEvent 0x2eeda1 read it. A host without GameSWF characters keeps the throw.
    virtual int32_t currentFrame(RetailFxRef)
    {
        throw RetailMenuError("RetailRenderFXHost::currentFrame: gameswf::character vt+0x12c get_current_frame has no "
                              "owner on this host.");
    }
    // RenderFX::EventListener (RenderFX +0xc8)
    virtual void onEvent(RetailFxEvent& event) = 0;                       // vt+0x0
    virtual bool canHandleEvent(RetailFxEvent& event) = 0;                // vt+0x8
    // OG-481: EventListener vt+0x4 OnFSCommand (RenderFX::FSCommand 0x3ec399; the retail listener's is MenuFX::OnFSCommand
    // 0x3eca89 through its +0xcc thunk 0x3eca75). A host without the listener's FSCommand keeps this explicit throw.
    virtual void onFSCommand(const char*, const char*)
    {
        throw RetailMenuError("RetailRenderFXHost::onFSCommand: RenderFX +0xc8 EventListener vt+0x4 (OnFSCommand) has "
                              "no owner on this host.");
    }
    // OG-285: the endpoints of RenderFX::Find, ClearFonts and PreloadGlyphs. A host without the GameSWF characters or
    // the glyph providers keeps these explicit throws.
    virtual RetailFxRef parent(RetailFxRef)                               // character +0x84 (weak, proxy +0x80)
    {
        throw RetailMenuError("RetailRenderFXHost::parent: gameswf::character +0x84 (the weak parent RenderFX::Find "
                              "0x3ed6e5 walks) has no owner on this host.");
    }
    // root::get_root_movie 0x3cdd71 -> as_object::find_target(as_value(path)) 0x3c0839, NULL unless it is(1)
    // (AS_CHARACTER): 0x3edf6e..0x3edfa4.
    virtual RetailFxRef findTarget(const char*)
    {
        throw RetailMenuError("RetailRenderFXHost::findTarget: gameswf::as_object::find_target 0x3c0839 has no owner "
                              "on this host.");
    }
    virtual bool isEditText(RetailFxRef)                                  // as_object vt+0x8 is(0x1e)
    {
        throw RetailMenuError("RetailRenderFXHost::isEditText: gameswf::as_object vt+0x8 is(0x1e) has no owner on "
                              "this host.");
    }
    // player_context +0xc glyph_provider::clear 0x3b2ddd and +0x10 bitmap_glyph_provider::clear 0x3a650d: the face
    // entities and, when there is one, the texture_cache::reset 0x3dded9 of their glyph images.
    virtual void clearGlyphProviders()
    {
        throw RetailMenuError("RetailRenderFXHost::clearGlyphProviders: RenderFX::ClearFonts 0x3eee95 "
                              "(gameswf::glyph_provider::clear 0x3b2ddd, bitmap_glyph_provider::clear 0x3a650d) has no "
                              "owner on this host.");
    }
    virtual void setEditText(RetailFxRef, const char*, bool)              // edit_text_character::set_text_value 0x3dc339
    {
        throw RetailMenuError("RetailRenderFXHost::setEditText: gameswf::edit_text_character::set_text_value 0x3dc339 "
                              "has no owner on this host.");
    }
    virtual RetailFxTextGlyphs textGlyphs(RetailFxRef)
    {
        throw RetailMenuError("RetailRenderFXHost::textGlyphs: the edit text RenderFX::PreloadGlyphs 0x3edc7d reads has "
                              "no owner on this host.");
    }
    // RenderFX::PreloadGlyphs(unsigned short*, int, const char*, int, bool, bool, filter*) 0x3ed9ed: a new font with the
    // name / bold / italic, then font::get_glyph 0x3b1e41 of each code at `size`; the glyphs handled (the count).
    virtual int32_t preloadGlyphs(const std::vector<uint16_t>&, const char*, int32_t, bool, bool)
    {
        throw RetailMenuError("RetailRenderFXHost::preloadGlyphs: RenderFX::PreloadGlyphs 0x3ed9ed (gameswf::font::"
                              "get_glyph 0x3b1e41) has no owner on this host.");
    }
};

// RenderFX::SetInputBehavior flags (+0xc4): 1 keep focus outside, 4 hit-test the root movie,
// 8 focus only on press, 0x10 hold input while a release animation plays.
class RetailRenderFX {
public:
    explicit RetailRenderFX(RetailRenderFXHost& host)
        : controllers{RetailFxController(host), RetailFxController(host), RetailFxController(host),
                      RetailFxController(host)},
          host(host) {}

    // Load 0x3edde5's work directory: the path up to and including the last '/' or '\'.
    static std::optional<std::string> loadWorkdir(const std::string& path);

    void update(int32_t milliseconds, bool paused);          // 0x3f0041
    void updateCursor(const RetailFxCursor& cursor, int32_t index); // 0x3ef511
    void updateInput(int32_t keys, int32_t index);           // 0x3efced
    void setFocus(RetailFxRef character, int32_t index);     // 0x3ef201
    void resetFocus(int32_t index) { setFocus(nullptr, index); } // 0x3ef365
    void sendEvent(RetailFxEvent& event);                    // 0x3ef139
    // OG-481: RenderFX::FSCommand(command, arguments) 0x3ec399: the +0xc8 listener's vt+0x4 when there is one. Reached
    // from GameSWF's fscommand callback (fscommand_callback_handler 0x3ed9a9, registered by RenderFX::Initialize
    // 0x3ec900) for a "FSCommand:" getURL of the movie.
    void fsCommand(const char* command, const char* arguments);
    bool gotoFrame(RetailFxRef character, const char* label, bool play); // 0x3ec219
    bool playAnim(RetailFxRef character, const char* label) { return gotoFrame(character, label, true); }
    void setEnabled(RetailFxRef character, bool enabled);    // 0x3ec271
    bool canHandleMouseEvent(RetailFxRef character);         // 0x3eca0d
    std::array<float, 2> localPosition(RetailFxRef character, float x, float y); // 0x3eccd9
    // OG-285: Find(const char*, character*) 0x3ed6e5: each dotted component is the shallowest character under `parent`
    // (parent included) of exactly that name, the first in FindCharacters order among equals. Find(const char*)
    // 0x3edf1d: under the context (+0x20), else under the root movie, else the root movie's find_target.
    RetailFxRef find(const char* path, RetailFxRef parent);  // 0x3ed6e5
    RetailFxRef find(const char* path);                      // 0x3edf1d
    void clearFonts();                                       // 0x3eee95 (context 0: the default player_context)
    int32_t preloadGlyphs();                                 // 0x3edc7d

    std::array<RetailFxController, 4> controllers;
    RetailFxRef context = nullptr;                           // +0x20 (SetContext)
    int32_t inputBehavior = 0;                               // +0xc4
    bool listenerPresent = true;                             // +0xc8 != nullptr

private:
    RetailRenderFXHost& host;
    RetailFxEvent characterEvent(RetailFxRef character, int32_t type, int32_t index);
};

// gameswf::matrix arithmetic RenderFX applies (set_inverse, transform, concatenate_translation,
// set_scale_rotation), in the operation order of the retail GameSWF build.
RetailFxMatrix retailFxInverse(const RetailFxMatrix& m);
std::array<float, 2> retailFxTransform(const RetailFxMatrix& m, float x, float y);
RetailFxMatrix retailFxCursorMatrix(float x, float y, float rotation);
// UpdateInput 0x3efced's search: for up, down, left and right the index of the nearest place in that direction, or -1. The
// distance counts ten times on the axis that `keys` (1 up, 2 down, 4 left, 8 right) does not name.
std::array<int32_t, 4> retailFxNearest(float focusX, float focusY, int32_t keys, const std::vector<std::array<float, 2>>& places);

// ---------------------------------------------------------------- MenuManager

// MenuManager::eText (17 slots): 0 txtCarName ... 9 txtMissionObjective (the HUD Message text) ... 16 txtWarning.
inline constexpr int32_t retailMenuTextSlots = 17;
extern const std::array<const char*, retailMenuTextSlots> retailMenuTextFields; // "Texts.txt..." paths

struct RetailMenuZone { float left, top, right, bottom; };
// MenuManager::s_cheatActivationZones (static initializer 0x2e6c59) and s_cheatActivationSequence 0x419230.
extern const std::array<RetailMenuZone, 2> retailMenuCheatZones;
extern const std::array<int32_t, 8> retailMenuCheatSequence;

// TouchScreen vt+0x40 (x, y: current position) and vt+0x44 (originX, originY) of one touch id.
struct RetailMenuTouch { int32_t id; int16_t x, y, originX, originY; };

class RetailMenuFX; // menu_runtime_fx.h: MenuManager +0xbc (OG-285a)

// OG-479: the Structs::Mission fields Menus::ServiceMissions and Widgets::Mission read (CityMissionDefinition).
struct RetailMenuMissionRecord {
    int32_t cashReward = 0;  // +4
    std::string contact;     // +12 (the widgetMission.iconNPC frame label)
    int32_t title = 0;       // +16 (Widgets::Title::SetTextId)
    int32_t location = 0;    // +20
    int32_t objective = 0;   // +28
    int32_t type = 0;        // +32
};

// OG-479: AchievementManager::Achievement (getAchievementFromID 0x344d91): +0 category, +12 description text id,
// +16 title text id, +20 flags bit 1 (2) completed.
struct RetailMenuAchievement {
    int32_t category = 0;
    int32_t description = 0;
    int32_t title = 0;
    bool completed = false;
};

// OG-481: AchievementManager::Stat (getStatFromID 0x344dc9, 0x24 bytes each): +0 flags (bit 0 listed by
// Widgets::Statistics::Show 0x2ee409), +4 format (AchievementManager::Stat::formatString 0x345605), +8 title text id,
// +0xc value (AchievementManager::Stat::getValue 0x344d8d).
struct RetailMenuStat {
    int32_t flags = 0;
    int32_t format = 0;
    int32_t title = 0;
    int32_t value = 0;
};

class RetailMenuHost {
public:
    virtual ~RetailMenuHost() = default;
    virtual int32_t depth() = 0;                                // MenuFX +0xe4
    virtual double timeStamp() = 0;                             // StateMachine::getTimeStamp
    virtual std::vector<int32_t> touches() = 0;                 // TouchScreen vt+0x54 (ids)
    virtual RetailMenuTouch touch(int32_t id) = 0;              // TouchScreen vt+0x40
    virtual bool touchInZone(const RetailMenuZone& zone) = 0;   // TouchScreen vt+0x34
    virtual void clearTouches() = 0;                            // TouchScreenBase::clear
    virtual void updateCursor(const RetailFxCursor& cursor, int32_t index) = 0; // RenderFX::UpdateCursor
    virtual void updateMenuFX(int32_t milliseconds) = 0;        // MenuFX vt+0x10 (Update(int, false))
    virtual int32_t widgetCount() = 0;                          // +0x1a8
    virtual bool widgetPresent(int32_t index) = 0;              // widgets[index] != nullptr
    virtual bool widgetVisible(int32_t index) = 0;              // MenuWidget::IsVisible (+0x10)
    virtual bool widgetCharacterVisible(int32_t index) = 0;     // character vt+0x148
    virtual int32_t widgetCharacterPlayState(int32_t index) = 0;// character vt+0x8c
    virtual void hideWidgetCharacter(int32_t index) = 0;        // character vt+0x144(false)
    virtual bool tutorialCursorPressed(int32_t index) = 0;      // Widgets::Tutorial +0x20
    virtual int32_t optionSettingsDepth() = 0;                  // getState(...)->GetDepth()
    virtual void refreshOptionSettings() = 0;                   // Menus::OptionGameSettings::Refresh
    virtual void playSound(int32_t id) = 0;                     // SoundManager::playEx(id, 0, 0, 1.0, 0, 1, 1.0, 0)
    // MenuFX state stack
    virtual void pushState(const char* name) = 0;               // MenuFX vt+0x24
    virtual void switchState(const char* name) = 0;             // MenuFX vt+0x28
    virtual void popState() = 0;                                // MenuFX vt+0x2c
    virtual std::string currentStateName() = 0;                 // GetCurrentState()+8
    virtual void refreshCurrentState() = 0;                     // GetCurrentState() vt+0x30
    // texts
    virtual RetailFxRef findText(const char* path) = 0;        // RenderFX::Find
    virtual bool textVisible(RetailFxRef field) = 0;            // vt+0x148
    virtual void setTextVisible(RetailFxRef field, bool visible) = 0; // vt+0x144
    virtual void setMenuText(RetailFxRef field, const char* text, bool html) = 0; // RenderFX::SetText
    virtual std::optional<int32_t> textHeight(RetailFxRef field) = 0; // get_member("textHeight")
    virtual std::optional<int32_t> textY(RetailFxRef field) = 0;      // get_member("_y")
    virtual void setTextY(RetailFxRef field, double y) = 0;           // set_member("_y")
    virtual int32_t screenHeight() = 0;                          // Application::GetScreenDimensions
    virtual const char* string(int32_t id) = 0;                  // StringManager::getString
    // OG-388: Application +0x44 StringManager::formatAmount(amount, html, currency) 0x34b3c5 (Widgets::ConfirmPayment::
    // UpdateLocalization 0x2edfbd). A host without the StringManager keeps this explicit throw.
    virtual std::string formatAmount(int32_t, bool, bool)
    {
        throw RetailMenuError("RetailMenuHost::formatAmount: StringManager::formatAmount 0x34b3c5 (Application +0x44) "
                              "has no owner on this host.");
    }
    // OG-392: the SoundManager::getInstance 0x2d40cd callees of Widgets::Volumes::OnEvent 0x2eff19 (the "btnVolume"
    // drag and the "btnMute" release): SoundManager::setSfxVolume 0x352bbd / setMusicVolume 0x352d29. A host without
    // the SoundManager keeps these explicit throws.
    virtual void setSfxVolume(float)
    {
        throw RetailMenuError("RetailMenuHost::setSfxVolume: SoundManager::setSfxVolume 0x352bbd has no owner on this "
                              "host.");
    }
    virtual void setMusicVolume(float)
    {
        throw RetailMenuError("RetailMenuHost::setMusicVolume: SoundManager::setMusicVolume 0x352d29 has no owner on "
                              "this host.");
    }
    // OG-392: the save tail of Widgets::Volumes::OnEvent 0x2eff19 (0x2eff58..0x2eff6a): a stack Preferences
    // (Preferences::Preferences 0x343811, Persistence::Persistence 0x3432b1), Preferences::GetDefaultFilename 0x343785
    // ("%s%s" of Application +0x28 vt+0x10 and "Gangstar2.preferences") and Preferences::SampleAndSave(filename)
    // 0x3438e5 (retail_save.h retailPreferencesSampleAndSave over a RetailPreferencesSource); ~Preferences 0x3437f1
    // runs after the widget's vt+0x18. A host without the application's Preferences source keeps this explicit throw.
    // OG-395: MenuRuntime routes it to the application's one source (MenuRuntime::bindPreferences,
    // RetailApplication::preferences) and the ResourceFileSystem save directory (sampleAndSaveRetailPreferences).
    virtual void sampleAndSavePreferences()
    {
        throw RetailMenuError("RetailMenuHost::sampleAndSavePreferences: Preferences::SampleAndSave 0x3438e5 "
                              "(Preferences::GetDefaultFilename 0x343785) has no owner on this host.");
    }
    // OG-395: the other SoundManager::getInstance 0x2d40cd callees of the options volume screen (Widgets::Volumes::Show
    // 0x2f01c5, Hide 0x2ecd99, UpdateLocalization 0x2ef415; Menus::OptionVolumes::Notify 0x2eb085). A host without the
    // SoundManager keeps these explicit throws.
    [[noreturn]] static void noSoundManager(const char* callee)
    {
        throw RetailMenuError(std::string("RetailMenuHost: ") + callee + " (SoundManager::getInstance 0x2d40cd) has no "
                              "owner on this host.");
    }
    virtual float sfxVolume() { noSoundManager("SoundManager +0x60 (effects volume)"); }
    virtual float musicVolume() { noSoundManager("SoundManager +0x5c (music volume)"); }
    virtual bool canUseIPod() { noSoundManager("SoundManager::canUseIPod 0x352811"); }
    virtual void initIPod() { noSoundManager("SoundManager::initIPod 0x352815"); }
    virtual void useIPodRadio() { noSoundManager("SoundManager::useIPodRadio 0x352801"); }
    virtual void useBuiltInRadio() { noSoundManager("SoundManager::useBuiltInRadio 0x352805"); }
    virtual void setPlaylist(int32_t) { noSoundManager("SoundManager::setPlaylist 0x35283d"); }
    virtual int32_t playlistCount() { noSoundManager("SoundManager::getPlaylistCount 0x352821"); }
    virtual bool lowFpsMusicPlaying() { noSoundManager("SoundManager::isLowFpsMusicPlaying 0x352cfd"); }
    // SoundManager +0x8c = 1, playEx(id, NULL, true, 1.0f, 0, true, 1.0f, NULL) 0x352b69, +0x8c = 0 (the looped call of
    // Widgets::Volumes::Show 0x2f022a).
    virtual void playLoopedSound(int32_t) { noSoundManager("SoundManager::playEx 0x352b69 (looped)"); }
    // SoundManager::stop(id, -1, 0) 0x353375 (Widgets::Volumes::Hide 0x2ecde8).
    virtual void stopSound(int32_t) { noSoundManager("SoundManager::stop 0x353375"); }
    // OG-285a: MenuManager's entry points over the MenuFX states (menu_runtime_fx.h). A host without
    // the MenuFX layer keeps these explicit throws.
    // MenuManager::getState(name) 0x2e4229 -> MenuState::GetDepth 0x2e7351.
    virtual int32_t stateDepth(const char* name)
    {
        throw RetailMenuError(std::string("RetailMenuHost::stateDepth(\"") + name +
                              "\"): MenuManager::getState 0x2e4229 (MenuFX::GetState 0x3ecd89) -> MenuState::GetDepth "
                              "0x2e7351 has no owner on this host.");
    }
    // MenuManager::preloadGlyphs 0x2e5e4d.
    virtual void preloadGlyphs(bool)
    {
        throw RetailMenuError("RetailMenuHost::preloadGlyphs: MenuManager::preloadGlyphs 0x2e5e4d has no owner on "
                              "this host.");
    }
    // OG-398: the application callees of Menus::MainMenu (GotFocus 0x2e87f5, Notify 0x2ea479, Update 0x2ea699),
    // Menus::Map::Notify 0x2e78ad and Widgets::Language::OnEvent 0x2efc31 / Show 0x2ed6a1. A host without the owner
    // keeps these explicit throws.
    // FileStream::Exist(SaveGame::GetDefaultFilename 0x343f65) 0x34edd9.
    virtual bool saveGameExists()
    {
        throw RetailMenuError("RetailMenuHost::saveGameExists: FileStream::Exist 0x34edd9 of "
                              "SaveGame::GetDefaultFilename 0x343f65 has no owner on this host.");
    }
    // StateMachine::switchState<GSLoading> 0x2e7479 on StateMachine::getInstance (GOT 0x4b4410 / 0x4b47b8 calls).
    virtual void switchToLoading()
    {
        throw RetailMenuError("RetailMenuHost::switchToLoading: StateMachine::switchState<GSLoading> 0x2e7479 has no "
                              "owner on this host.");
    }
    // Application::Quit 0x2d4cd0 on Application::GetInstance 0x2d528d, then nativeExit 0x2d18c5.
    virtual void quitApplication()
    {
        throw RetailMenuError("RetailMenuHost::quitApplication: Application::Quit 0x2d4cd0 / nativeExit 0x2d18c5 have "
                              "no owner on this host.");
    }
    // nativeNotifyPause 0x2d1835 (the Android JNI pause notification).
    virtual void notifyPause()
    {
        throw RetailMenuError("RetailMenuHost::notifyPause: nativeNotifyPause 0x2d1835 (Android JNI) has no owner on "
                              "this host.");
    }
    // nativeOpenBrowser(url) 0x2d1869 (the Android JNI browser intent).
    virtual void openBrowser(const char* url)
    {
        throw RetailMenuError(std::string("RetailMenuHost::openBrowser(\"") + url +
                              "\"): nativeOpenBrowser 0x2d1869 (Android JNI) has no owner on this host.");
    }
    // ScriptManager::getInstance 0x33d361 -> getMission 0x33d08d -> Mission::getState 0x335c99.
    virtual int32_t missionState()
    {
        throw RetailMenuError("RetailMenuHost::missionState: ScriptManager::getMission 0x33d08d -> Mission::getState "
                              "0x335c99 has no owner on this host.");
    }
    // OG-478: the callees of Menus::Map::GotFocus 0x2e90cd / LostFocus 0x2e92f5 / Update 0x2ebb31 outside the menu.
    // ScriptManager::getInstance 0x33d361 -> getMission 0x33d08d -> Mission::getLastObjectiveText 0x335c35
    // (GotFocus 0x2e915a / 0x2e916a / 0x2e91b0).
    // OG-401: the Menus::Achievement::Update 0x2e7659 reads outside the menu: ScriptManager::isInCinematic 0x33d04d and
    // CHudManager::isAnyMessageDisplayed 0x2e7639 (Application +0x4c).
    virtual bool scriptInCinematic()
    {
        throw RetailMenuError("RetailMenuHost::scriptInCinematic: ScriptManager::isInCinematic 0x33d04d has no owner on "
                              "this host.");
    }
    virtual bool hudMessageDisplayed()
    {
        throw RetailMenuError("RetailMenuHost::hudMessageDisplayed: CHudManager::isAnyMessageDisplayed 0x2e7639 "
                              "(Application +0x4c) has no owner on this host.");
    }
    virtual int32_t lastObjectiveText()
    {
        throw RetailMenuError("RetailMenuHost::lastObjectiveText: ScriptManager::getMission 0x33d08d -> "
                              "Mission::getLastObjectiveText 0x335c35 has no owner on this host.");
    }
    // MenuManager::initMap 0x2e7165 (GotFocus 0x2e9178 / 0x2e91c2), updateMap 0x2e6fe1 and updateMarkers 0x2e6949
    // (Update 0x2ebc78 / 0x2ebc7e), cleanupMap 0x2e66b5 (LostFocus 0x2e9300: TargetMarker::getInstance()->+0x18 = 1).
    // The MenuManager map fields (+0x4..+0x40) are the host's with the Map and TargetMarker singletons and the
    // RetailMenuMapHost callees (RetailMenuMapView).
    virtual void initMap()
    {
        throw RetailMenuError("RetailMenuHost::initMap: MenuManager::initMap 0x2e7165 (the Map / TargetMarker "
                              "singletons, the player) has no owner on this host.");
    }
    virtual void updateMap()
    {
        throw RetailMenuError("RetailMenuHost::updateMap: MenuManager::updateMap 0x2e6fe1 (the Map singleton, the "
                              "touch screen) has no owner on this host.");
    }
    virtual void updateMarkers()
    {
        throw RetailMenuError("RetailMenuHost::updateMarkers: MenuManager::updateMarkers 0x2e6949 (the TargetMarker, "
                              "the MiniMap's tracked objects) has no owner on this host.");
    }
    virtual void cleanupMap()
    {
        throw RetailMenuError("RetailMenuHost::cleanupMap: MenuManager::cleanupMap 0x2e66b5 (TargetMarker::getInstance "
                              "+0x18) has no owner on this host.");
    }
    // Menus::Map::Update 0x2ebb31's confirmed quit, 0x2ebb96..0x2ebc36: the quit save unless Mission::getState() is 4
    // (SaveGame::SampleAndSave 0x344821), PlayerTest::switchContext(0, false) 0x301a75, MenuManager::setText(0..16, -1,
    // 0), enableAnims(false), popAll(false), the StateMachine::popState loop, SoundManager::endCutscene 0x352a55,
    // GS3DStuff::unload 0x2de919 and StateMachine::switchState<GSMainMenu> 0x2e3771 (through the GOT, 0x2ebc36).
    // Map::Update returns right after it (0x2ebc38).
    virtual void quitToMainMenu()
    {
        throw RetailMenuError("RetailMenuHost::quitToMainMenu: Menus::Map::Update 0x2ebb31's quit (SaveGame::"
                              "SampleAndSave, GS3DStuff::unload 0x2de919, switchState<GSMainMenu> 0x2e3771) has no "
                              "owner on this host.");
    }
    // Application +0x44 StringManager: +0x4 (the current pack), loadPack 0x34bb9d, switchPack 0x34b315.
    virtual int32_t currentPack()
    {
        throw RetailMenuError("RetailMenuHost::currentPack: StringManager +0x4 (Application +0x44) has no owner on "
                              "this host.");
    }
    virtual void loadPack(int32_t)
    {
        throw RetailMenuError("RetailMenuHost::loadPack: StringManager::loadPack 0x34bb9d (Application +0x44) has no "
                              "owner on this host.");
    }
    virtual void switchPack(int32_t)
    {
        throw RetailMenuError("RetailMenuHost::switchPack: StringManager::switchPack 0x34b315 (Application +0x44) has "
                              "no owner on this host.");
    }
    // OG-479: the callees of the pause-menu submenus (Menus::ServiceMissions, Menus::InfoAchievements,
    // Menus::OptionControls, Menus::OptionGameSettings and their widgets) outside the menu. A host without the owner
    // keeps these explicit throws.
    [[noreturn]] static void noOwner(const char* callee)
    {
        throw RetailMenuError(std::string("RetailMenuHost: ") + callee + " has no owner on this host.");
    }
    // ScriptManager::getInstance 0x33d361 ->getAvailableMissionScripts(std::vector<Script*>&) 0x33fc01 into an empty
    // vector (Menus::ServiceMissions::GotFocus 0x2e9032 / Notify 0x2eba4e): the Script identities, in table order.
    virtual std::vector<uint32_t> availableMissionScripts()
    {
        noOwner("ScriptManager::getAvailableMissionScripts 0x33fc01");
    }
    // ScriptManager::getMission 0x33d08d ->Mission::mission(Script::getMissionId 0x3390c9) 0x335c19: the
    // Structs::Mission record of a script (empty for the NULL record).
    virtual std::optional<RetailMenuMissionRecord> scriptMission(uint32_t)
    {
        noOwner("Script::getMissionId 0x3390c9 -> Mission::mission 0x335c19");
    }
    // Widgets::Mission::OnEvent 0x2ed215's start (a "btnStartMission" release with a script): Script::peekCommand(0)
    // 0x3390e5; for opcode 64 ScriptManager::findObject(name, false) and, for a found object, PlayerTest::teleportTo
    // 0x304895, GSInGameMenu::skipFadeIn 0x2e2665 and ScriptManager::missionSkipFadeOut. The menu then pops to "Map"
    // and calls finishReviveAnims.
    virtual void startMissionScript(uint32_t)
    {
        noOwner("Widgets::Mission::OnEvent 0x2ed215 (PlayerTest::teleportTo 0x304895, ScriptManager::missionSkipFadeOut)");
    }
    virtual void finishReviveAnims() { noOwner("ScriptManager::finishReviveAnims"); }
    // Application +0x4c CHudManager +0x18 / +0x1c and setSteeringMode 0x2ebd29 / setThrottleMode 0x2ebc9d
    // (Widgets::Controls::UpdateLocalization 0x2ee6ed / OnEvent 0x2efda5).
    virtual int32_t steeringMode() { noOwner("CHudManager +0x18 (steeringMode)"); }
    virtual int32_t throttleMode() { noOwner("CHudManager +0x1c (throttleMode)"); }
    virtual void setSteeringMode(int32_t) { noOwner("CHudManager::setSteeringMode 0x2ebd29"); }
    virtual void setThrottleMode(int32_t) { noOwner("CHudManager::setThrottleMode 0x2ebc9d"); }
    // ScriptManager +0x4e, "Show Tutorials" (Menus::OptionGameSettings::Notify 0x2eac65, setting 0).
    virtual bool showTutorials() { noOwner("ScriptManager +0x4e (Show Tutorials)"); }
    virtual void setShowTutorials(bool) { noOwner("ScriptManager +0x4e (Show Tutorials) store"); }
    // The cheat settings 1..7 of Menus::OptionGameSettings::Notify 0x2eac65 (pages 1..6, shown only while
    // MenuManager +0x19a cheatsUnlocked).
    virtual bool playerDamageDisabled() { noOwner("PlayerTest +0x17e (damageDisabled)"); }
    virtual void setPlayerDamageDisabled(bool) { noOwner("PlayerTest +0x17e (damageDisabled) store"); }
    virtual bool ammoUnlimited() { noOwner("WeaponManager::areAmmoUnlimited"); }
    virtual void setAmmoUnlimited(bool) { noOwner("WeaponManager::unlimitedAmmo"); }
    virtual bool richAsCroesus() { noOwner("PlayerTest::isRichAsCroesus 0x300de5"); }
    virtual void setRichAsCroesus(bool) { noOwner("PlayerTest::richAsCroesus"); }
    virtual void unlockAllWeapons() { noOwner("WeaponManager::unlockAllWeapons"); }
    virtual void lockAllWeapons() { noOwner("WeaponManager::lockAllWeapons 0x3319a1"); }
    virtual void reachRunningCommand(int32_t) { noOwner("ScriptManager::reachRunningCommand"); }
    virtual void rewindRunningScripts() { noOwner("ScriptManager::rewindRunningScripts 0x33ec05"); }
    virtual void resetGame(bool, int32_t) { noOwner("ScriptManager::resetGame"); }
    // AchievementManager::s_achievementCount 0x4bb3ec and getAchievementFromID 0x344d91 (Widgets::Achievements::
    // SetCategory 0x2ee67d / UpdateLocalization 0x2ee489).
    virtual int32_t achievementCount() { noOwner("AchievementManager::s_achievementCount 0x4bb3ec"); }
    virtual RetailMenuAchievement achievement(int32_t) { noOwner("AchievementManager::getAchievementFromID 0x344d91"); }
    // OG-481: AchievementManager::s_statCount 0x4bb3e4 and getStatFromID 0x344dc9 (Widgets::Statistics::Show 0x2ee409 /
    // UpdateLocalization 0x2ee2c1).
    virtual int32_t statCount() { noOwner("AchievementManager::s_statCount 0x4bb3e4"); }
    virtual RetailMenuStat stat(int32_t) { noOwner("AchievementManager::getStatFromID 0x344dc9"); }
    // OG-481: Menus::ServiceCorruption::GotFocus 0x2e8dc9 / Notify 0x2eb6a9 and Widgets::Corruption::UpdateLocalization
    // 0x2ef0b1: WantedLevelManager::getInstance 0x2dba05 +8 (read / store), _processWantedLevel 0x342e05, PlayerTest
    // +0x1a4 (cash) and PlayerTest::subCash 0x30189d.
    virtual int32_t wantedLevel() { noOwner("WantedLevelManager +8"); }
    virtual void setWantedLevel(int32_t) { noOwner("WantedLevelManager +8 store"); }
    virtual void processWantedLevel() { noOwner("WantedLevelManager::_processWantedLevel 0x342e05"); }
    virtual int32_t playerCash() { noOwner("PlayerTest +0x1a4 (cash)"); }
    virtual void subPlayerCash(int32_t) { noOwner("PlayerTest::subCash 0x30189d"); }
    // OG-483: the Menus::ServiceWeaponShop (Refresh 0x2e7ac5 / Update 0x2eb45d) and Menus::ServiceCarRental (Notify
    // 0x2eb761 / Update 0x2eb12d) callees, and Menus::InGameWeaponShop / InGameCarRental::Hide 0x2e86dd / 0x2e86bd.
    // WeaponManager::getWeaponLimitedTo(-1) 0x3311d1 (Application +0x50).
    virtual int32_t weaponLimitedTo() { noOwner("WeaponManager::getWeaponLimitedTo 0x3311d1"); }
    // PlayerTest +0x1ac (the context index) and +0x1fc[+0x1ac] (the context's armor word).
    virtual int32_t playerContext() { noOwner("PlayerTest +0x1ac (context)"); }
    virtual int32_t playerArmor() { noOwner("PlayerTest +0x1fc[+0x1ac] (armor)"); }
    virtual void setPlayerArmor(int32_t) { noOwner("PlayerTest +0x1fc[+0x1ac] (armor) store"); }
    // (PlayerTest +4) vt+0x50 getHealth 0x2f1475 / vt+0x4c getMaxHealth 0x2f146d, and the PlayerTest +0xe0 store.
    virtual int32_t playerHealth() { noOwner("Character vt+0x50 getHealth 0x2f1475"); }
    virtual int32_t playerMaxHealth() { noOwner("Character vt+0x4c getMaxHealth 0x2f146d"); }
    virtual void setPlayerHealth(int32_t) { noOwner("PlayerTest +0xe0 (health) store"); }
    // weapon = WeaponManager::unlockWeapon(index) 0x331665, then CHudManager::switchWeapon(weapon) 0x323d19
    // (Application +0x4c), as Menus::ServiceWeaponShop::Update 0x2eb45d calls them.
    virtual void unlockAndSwitchWeapon(int32_t)
    {
        noOwner("WeaponManager::unlockWeapon 0x331665 / CHudManager::switchWeapon 0x323d19");
    }
    // Menus::ServiceCarRental::Update 0x2eb12d's rented Vehicle: GameObjectManager::CreateGameObjectFromMetatype
    // 0x315969, the nearest free parked-car SpawnPoint of the scene octree, enable, SetPhysicInfo, GetHeight,
    // SetRotation, SetPosition, showHighlight(1), PlayerTest::setLastUsedVehicle, Vehicle::rent(true), OnSpawn, Stop.
    virtual void rentVehicle(int32_t) { noOwner("Menus::ServiceCarRental::Update 0x2eb12d (the rented Vehicle)"); }
    // StateMachine::getInstance()->popState() 0x2d63f9 (Menus::InGameWeaponShop / InGameCarRental::Hide).
    virtual void popApplicationState() { noOwner("StateMachine::popState 0x2d63f9"); }
    // launchTwitter (Menus::Infos::Notify 0x2ea7f5 button 4, Menus::Infos::Update 0x2eab21): the Android JNI intent.
    virtual void launchTwitter() { noOwner("launchTwitter (Android JNI)"); }
    // OG-285b: MenuManager +0xbc, the MenuFX the GS* menu states' MenuManager callees run on
    // (getState 0x2e4229, topSetVisible 0x2e4669, showTexts / hideTexts, Menus::Dialog::SetMessage 0x2e75dd,
    // Menus::ConfirmPayment::SetPrice 0x2e8529, Menus::Confirm::Confirmed 0x2e7385; menu_runtime_fx.h).
    virtual RetailMenuFX& menuFXStack()
    {
        throw RetailMenuError("RetailMenuHost::menuFXStack: MenuManager +0xbc (the MenuFX state stack) has no owner "
                              "on this host.");
    }
};

// MenuManager's map fields (+0x4..+0x40).
struct RetailMenuMap {
    int32_t viewWidth = 0, viewHeight = 0;             // +0x4, +0x8
    int32_t left = 0, top = 0, right = 0, bottom = 0;  // +0xc..+0x18
    int32_t screenOffset = 0;                          // +0x1c
    // OG-478: MenuManager::MenuManager 0x2e477c stores +0x28 = 0.5f (0x3f000000) and +0x40 = 0.01f (0x3c23d70a);
    // initMap 0x2e7165 sets neither.
    float zoom = 0, maxZoom = 0, minZoom = 0.5f;       // +0x20, +0x24, +0x28
    int32_t lastX = 0, lastY = 0;                      // +0x30, +0x34
    int32_t pinch = 0;                                 // +0x38
    int32_t mode = 0;                                  // +0x3c (getMapMode: touches last update)
    float zoomSpeed = 0.01f;                           // +0x40
};

class RetailMenuManager {
public:
    explicit RetailMenuManager(RetailMenuHost& host);

    void update();                                     // 0x2e4e7d
    bool updateWidgetVisibility();                     // 0x2e49ad: true when no widget is visible
    int32_t getTextId(int32_t slot) const;             // 0x2e3f31
    const char* getText(int32_t slot) const;           // 0x2e3f49
    bool setText(int32_t slot, const char* text, int32_t* height); // 0x2e51fd
    bool setText(int32_t slot, int32_t id, int32_t* height);       // 0x2e564d
    void setMenuFXText(RetailFxRef field, const char* text, bool html, bool shrink); // 0x2e45c5
    void push(const char* name, bool silent);          // 0x2e64bd
    void pop(bool silent);                             // 0x2e6371
    void popTo(const char* name, bool inclusive, bool silent); // 0x2e6419
    void popAll(bool silent);                          // 0x2e6461
    void switchTo(const char* name, bool silent);      // 0x2e62cd
    void consumeCursor() { ++consumedCursorCount; }    // 0x2e3f21
    // OG-280b: setTutorialIds 0x2e3e8d (str r1, [r0, #0x48]; str r2, [r0, #0x4c]) and getTutorialIds 0x2e3e95.
    void setTutorialIds(int32_t first, int32_t second) { tutorialIds = {first, second}; }
    void getTutorialIds(int32_t& first, int32_t& second) const { first = tutorialIds[0]; second = tutorialIds[1]; }
    int32_t getDepth() const { return host.depth(); }  // 0x2e465d: MenuFX (+0xbc) +0xe4 (OG-195)
    RetailMenuHost& renderFx() const { return host; }  // +0xbc (showDialogArrow's RenderFX::SetVisible)

    // state, by original offset
    // OG-478: +0x4..+0x40, the pause-map fields RetailMenuMapView reads and writes (initMap 0x2e7165 / updateMap /
    // updateMarkers) and MenuManager::_drawMap 0x2e6ab1 reads.
    RetailMenuMap map;
    int32_t mapView = 0;                               // +0x44 (depth of the "Map" state, isInGameMenu)
    std::array<int32_t, 2> tutorialIds{-1, -1};        // +0x48 / +0x4c (the ctor 0x2e47b2 / 0x2e47b4 store -1)
    int32_t repairCost = 0;                            // +0x50
    std::array<RetailFxCursor, 4> cursors{};           // +0x68
    std::array<int32_t, 4> cursorIds{-1, -1, -1, -1};  // +0xa8
    int32_t cursorCount = 0;                           // +0xb8
    int32_t menuTimeMs = 0;                            // +0xc0
    bool allWidgetsHidden = false;                     // +0xc4 (widgetVisibility)
    // OG-388: +0xc5, 1 only inside MenuManager::clearFocus 0x2e44ed (the ctor 0x2e47f6 stores 0); read by
    // isClearingFocus 0x2e3f05 (its one caller, Widgets::Volumes::OnEvent 0x2eff8c, skips the focus-out / release of
    // a volume button while it is set: OG-392).
    bool clearingFocus = false;
    bool isClearingFocus() const { return clearingFocus; } // 0x2e3f05
    // OG-398: MenuManager::enableAsianFont 0x2e3f61: when +0x198 differs from `enabled`, +0x198 = enabled and 1; else 0.
    bool enableAsianFont(bool enabled)
    {
        if (asianFont == enabled) return false;
        asianFont = enabled;
        return true;
    }
    std::array<int32_t, retailMenuTextSlots> textIds{};         // +0xc8
    std::array<const char*, retailMenuTextSlots> texts{};       // +0x10c
    std::array<RetailFxRef, retailMenuTextSlots> textFields{};  // +0x150
    int32_t visibleTextCount = 0;                      // +0x194
    bool asianFont = false;                            // +0x198
    bool animsEnabled = true;                          // +0x199 (areAnimsEnabled 0x2e3f85; the ctor stores 1)
    bool cheatsUnlocked = false;                       // +0x19a
    bool cheatsUnlockAllowed = false;                  // +0x19b
    int32_t consumedCursorCount = 0;                   // +0x19c
    int32_t dialogBottom = -1;                         // +0x1a0 (-1 until read from txtCutsceneDialog)
    int32_t cheatSequenceIndex = 0;                    // s_currentSequenceId
    std::string htmlBuffer;                            // setMenuFXText's static buffer

private:
    RetailMenuHost& host;
};

// ---------------------------------------------------------------- pause map

// Map (Map.cpp singleton) fields the menu map code reads and writes.
struct RetailMenuMapState {
    int32_t textureWidth = 0, textureHeight = 0;       // +0x0 texture vt+0xc getSize
    float rotation = 0;                                // +0x4
    float scale = 1;                                   // +0x8
    float offsetX = 0, offsetY = 0;                    // +0xc, +0x10
    int32_t viewX = 0, viewY = 0;                      // +0x14, +0x18
    std::array<int32_t, 4> source{};                   // +0x1c..+0x28 left, top, right, bottom
    float worldMinX = 0, worldMinY = 0, worldMaxX = 0, worldMaxY = 0; // +0x2c..+0x38
};

struct RetailMapMarker {                               // TargetMarker
    float heading = 0;                                 // +0xc
    int32_t x = 0, y = 0;                              // +0x10, +0x14
    bool visible = false;                              // +0x18
};

struct RetailMapVector { float x, y, z; };

class RetailMenuMapHost {
public:
    virtual ~RetailMenuMapHost() = default;
    virtual void screenDimensions(int32_t& width, int32_t& height) = 0;
    virtual RetailMapVector playerPosition() = 0;      // player +4 vt+0x30
    virtual RetailMapVector playerDirection() = 0;     // player +4 vt+0x3c
    virtual bool playerInVehicle() = 0;                // player vt+0x1c != nullptr
    virtual RetailMapVector vehiclePosition() = 0;
    virtual RetailMapVector vehicleDirection() = 0;
    virtual std::vector<RetailMenuTouch> touches() = 0;// TouchScreen vt+0x54 / vt+0x44
    virtual std::vector<std::pair<int32_t, bool>> trackedObjects() = 0; // MiniMap +0x3c list: AnimObject, +0x10
    virtual void updateTrackedFrame(int32_t object) = 0; // AnimObject::UpdateFrame
};

// Map::getScaledSize 0x2e6565.
std::array<int32_t, 2> retailMapScaledSize(const RetailMenuMapState& map);

class RetailMenuMapView {
public:
    RetailMenuMapView(RetailMenuMapHost& host, RetailMenuMapState& map, RetailMapMarker& marker)
        : host(host), map(map), marker(marker) {}
    void initMap();                                    // 0x2e7165
    void updateMap();                                  // 0x2e6fe1
    void updateMarkers();                              // 0x2e6949
    void positionMapOnPoint(float x, float y);         // 0x2e6731

    RetailMenuMap view;

private:
    struct TouchPoint { int16_t x, y; };
    void scrollMap(const TouchPoint& first);                       // 0x2e6865
    void zoomMap(const TouchPoint& first, const TouchPoint& last); // 0x2e6db1
    void publishSource();
    RetailMenuMapHost& host;
    RetailMenuMapState& map;
    RetailMapMarker& marker;
};

// OG-478: the in-game owners of the Menus::Map callees outside the menu (RetailMenuHost::missionState,
// lastObjectiveText, initMap, updateMap, updateMarkers, cleanupMap and quitToMainMenu), which MenuRuntime forwards to
// while a world binds them (MenuRuntime::bindInGame). Unbound (the front end), those RetailMenuHost reads throw.
class RetailMenuInGameHost {
public:
    virtual ~RetailMenuInGameHost() = default;
    virtual int32_t missionState() = 0;      // ScriptManager::getMission 0x33d08d -> Mission::getState 0x335c99
    virtual int32_t lastObjectiveText() = 0; // Mission::getLastObjectiveText 0x335c35
    virtual void initMap() = 0;              // MenuManager::initMap 0x2e7165
    virtual void updateMap() = 0;            // MenuManager::updateMap 0x2e6fe1
    virtual void updateMarkers() = 0;        // MenuManager::updateMarkers 0x2e6949
    virtual void cleanupMap() = 0;           // MenuManager::cleanupMap 0x2e66b5
    virtual void quitToMainMenu() = 0;       // Menus::Map::Update 0x2ebb96..0x2ebc36
    // OG-479: the world callees of the pause-menu submenus (the RetailMenuHost rows of the same name). The ones a
    // world does not own yet keep the explicit throws.
    virtual std::vector<uint32_t> availableMissionScripts() = 0;                  // 0x33fc01
    virtual std::optional<RetailMenuMissionRecord> scriptMission(uint32_t script) = 0; // 0x3390c9 -> 0x335c19
    virtual int32_t achievementCount() = 0;                                        // 0x4bb3ec
    virtual RetailMenuAchievement achievement(int32_t id) = 0;                     // 0x344d91
    // OG-481: AchievementManager::s_statCount 0x4bb3e4 and getStatFromID 0x344dc9 (the world's AchievementManager).
    virtual int32_t statCount() { RetailMenuHost::noOwner("AchievementManager::s_statCount 0x4bb3e4 in this world"); }
    virtual RetailMenuStat stat(int32_t) { RetailMenuHost::noOwner("AchievementManager::getStatFromID 0x344dc9 in this world"); }
    // OG-481: the Menus::ServiceCorruption callees (RetailMenuHost rows of the same name).
    virtual int32_t wantedLevel() { RetailMenuHost::noOwner("WantedLevelManager +8 in this world"); }
    virtual void setWantedLevel(int32_t) { RetailMenuHost::noOwner("WantedLevelManager +8 store in this world"); }
    virtual void processWantedLevel() { RetailMenuHost::noOwner("WantedLevelManager::_processWantedLevel 0x342e05 in this world"); }
    virtual int32_t playerCash() { RetailMenuHost::noOwner("PlayerTest +0x1a4 (cash) in this world"); }
    virtual void subPlayerCash(int32_t) { RetailMenuHost::noOwner("PlayerTest::subCash 0x30189d in this world"); }
    // OG-483: the shop callees (RetailMenuHost rows of the same name).
    virtual int32_t weaponLimitedTo() { RetailMenuHost::noOwner("WeaponManager::getWeaponLimitedTo 0x3311d1 in this world"); }
    virtual int32_t playerContext() { RetailMenuHost::noOwner("PlayerTest +0x1ac in this world"); }
    virtual int32_t playerArmor() { RetailMenuHost::noOwner("PlayerTest +0x1fc[+0x1ac] in this world"); }
    virtual void setPlayerArmor(int32_t) { RetailMenuHost::noOwner("PlayerTest +0x1fc[+0x1ac] store in this world"); }
    virtual int32_t playerHealth() { RetailMenuHost::noOwner("Character::getHealth 0x2f1475 in this world"); }
    virtual int32_t playerMaxHealth() { RetailMenuHost::noOwner("Character::getMaxHealth 0x2f146d in this world"); }
    virtual void setPlayerHealth(int32_t) { RetailMenuHost::noOwner("PlayerTest +0xe0 store in this world"); }
    virtual void unlockAndSwitchWeapon(int32_t)
    {
        RetailMenuHost::noOwner("WeaponManager::unlockWeapon 0x331665 in this world");
    }
    virtual void rentVehicle(int32_t) { RetailMenuHost::noOwner("Menus::ServiceCarRental::Update 0x2eb12d in this world"); }
    virtual void popApplicationState() { RetailMenuHost::noOwner("StateMachine::popState 0x2d63f9 in this world"); }
    virtual void startMissionScript(uint32_t)
    {
        RetailMenuHost::noOwner("Widgets::Mission::OnEvent 0x2ed215's start (PlayerTest::teleportTo 0x304895, "
                                "GSInGameMenu::skipFadeIn 0x2e2665, ScriptManager::missionSkipFadeOut) in this world");
    }
    virtual void finishReviveAnims() { RetailMenuHost::noOwner("ScriptManager::finishReviveAnims in this world"); }
    virtual bool playerDamageDisabled() { RetailMenuHost::noOwner("PlayerTest +0x17e (damageDisabled) in this world"); }
    virtual void setPlayerDamageDisabled(bool) { RetailMenuHost::noOwner("PlayerTest +0x17e store in this world"); }
    virtual bool ammoUnlimited() { RetailMenuHost::noOwner("WeaponManager::areAmmoUnlimited in this world"); }
    virtual void setAmmoUnlimited(bool) { RetailMenuHost::noOwner("WeaponManager::unlimitedAmmo in this world"); }
    virtual bool richAsCroesus() { RetailMenuHost::noOwner("PlayerTest::isRichAsCroesus 0x300de5 in this world"); }
    virtual void setRichAsCroesus(bool) { RetailMenuHost::noOwner("PlayerTest::richAsCroesus in this world"); }
    virtual void unlockAllWeapons() { RetailMenuHost::noOwner("WeaponManager::unlockAllWeapons in this world"); }
    virtual void lockAllWeapons() { RetailMenuHost::noOwner("WeaponManager::lockAllWeapons 0x3319a1 in this world"); }
    virtual void reachRunningCommand(int32_t) { RetailMenuHost::noOwner("ScriptManager::reachRunningCommand in this world"); }
    virtual void rewindRunningScripts() { RetailMenuHost::noOwner("ScriptManager::rewindRunningScripts 0x33ec05 in this world"); }
    virtual void resetGame(bool, int32_t) { RetailMenuHost::noOwner("ScriptManager::resetGame in this world"); }
    // OG-401: the Menus::Achievement::Update 0x2e7659 callees (RetailMenuHost rows of the same name).
    virtual bool scriptInCinematic() { RetailMenuHost::noOwner("ScriptManager::isInCinematic 0x33d04d in this world"); }
    virtual bool hudMessageDisplayed()
    {
        RetailMenuHost::noOwner("CHudManager::isAnyMessageDisplayed 0x2e7639 in this world");
    }
};

// ---------------------------------------------------------------- Shop

// Shop object state (Checkpoint subclass, 0x6c bytes).
struct RetailShop {
    uint32_t flags = 0;                // LevelObject +4: bit 1 active
    int32_t radius = 0;                // +0x54 (CheckpointShop +0x58)
    int32_t id = 0;                    // +0x64 (s_numShopRental / s_numShopWeapon)
    bool triggered = false;            // +0x68
};

class RetailShopHost {
public:
    virtual ~RetailShopHost() = default;
    virtual void checkpointUpdate(int32_t elapsed) = 0;         // Checkpoint::Update 0x2f76f1
    virtual int32_t metatype() = 0;                             // LevelObject::GetMetatype
    virtual RetailMapVector shopPosition() = 0;                 // vt+0x30
    virtual bool playerClosestShopIsThis() = 0;                 // PlayerTest +0x140 == this
    virtual RetailMapVector playerPosition() = 0;               // player +4 vt+0x30
    virtual void setClosestShop() = 0;                          // PlayerTest::setClosestShop(this)
    virtual uint32_t playerFlags() = 0;                         // PlayerTest +0xf0
    virtual bool playerDriving() = 0;                           // player +4 vt+0xbc
    virtual bool playerHasVehicle() = 0;                        // player vt+0x1c
    virtual RetailMapVector vehiclePosition() = 0;
    virtual int32_t vehicleHealth() = 0;                        // vehicle vt+0x50
    virtual int32_t vehicleMaxHealth() = 0;                     // vehicle vt+0x4c
    virtual int32_t vehicleRepairPrice() = 0;                   // vehicle +0xc0
    virtual bool richAsCroesus() = 0;                           // PlayerTest::isRichAsCroesus
    virtual int32_t playerCash() = 0;                           // PlayerTest +0x1a4
    virtual void setRepairCost(int32_t cost) = 0;               // MenuManager::setRepairCost
    virtual void pushCarRentalMenu() = 0;                       // pushState<GSCarRentalMenu>
    virtual void pushWeaponShopMenu() = 0;                      // pushState<GSWeaponShopMenu>
    virtual void pushCarRepairMenu() = 0;                       // pushState<GSCarRepairMenu>
    virtual void recordShopCarRental(int32_t id) = 0;           // AchievementManager
    virtual void recordShopWeapon(int32_t id) = 0;
    virtual void scriptMessage(int32_t id) = 0;                 // ScriptManager::message
};

inline constexpr int32_t retailShopCarRentalMetatype = 0x1f;
inline constexpr int32_t retailShopCarRepairMetatype = 0x20;
inline constexpr int32_t retailShopWeaponMetatype = 0x21;

void retailShopTrigger(RetailShop& shop, RetailShopHost& host, bool triggered); // 0x305e29
void retailShopUpdate(RetailShop& shop, RetailShopHost& host, int32_t elapsed); // 0x305f5d
