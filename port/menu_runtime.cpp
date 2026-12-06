#include "menu_runtime.h"
#include "menu_runtime_fx.h"
#include "menu_runtime_renderfx.h"
#include "menu_font.h"
#include "menu_raster.h"
#include "filesystem.h"
#include "gameswf_ext.h"
#include "retail_achievements.h"
#include "retail_hud.h"
#include "retail_libgcc.h" // retailD2iz: __aeabi_d2iz 0x2e52de / 0x2e5616 / 0x2ef7cc
#include "retail_menu.h"
#include "win32_touch.h"
#include "retail_audio.h"
#include "retail_save.h"

#include "FileSystemBase.h"
#include "IFileStream.h"
#include "StateMachine.h"
#include "TouchScreenBase.h"
#include "../core/Rect.h"

#include "base/tu_file.h"
#include "gameswf/gameswf_action.h"
#include "gameswf/gameswf_environment.h"
#include "gameswf/gameswf_player.h"
#include "gameswf/gameswf_root.h"
#include "gameswf/gameswf_sprite.h"
#include "gameswf/gameswf_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
constexpr char menuFile[] = "newmenu.swf";
constexpr unsigned volumePreviewMusic = 35;
constexpr unsigned volumePreviewEffect = 225;
constexpr int32_t screenWidth = 480, screenHeight = 320;   // Application::GetScreenDimensions

struct MenuFileOpener {
    MenuFileOpener(std::vector<unsigned char>& bytes, FileSystemBase& assets,
                   const std::map<uint16_t, std::string>& exports);
    ~MenuFileOpener();

    std::vector<unsigned char>& bytes;
    FileSystemBase& assets;
    const std::map<uint16_t, std::string>& exports;
    size_t boundCount = 0;
};

thread_local MenuFileOpener* loadingMenu = nullptr;

MenuFileOpener::MenuFileOpener(std::vector<unsigned char>& bytes, FileSystemBase& assets,
                               const std::map<uint16_t, std::string>& exports)
    : bytes(bytes), assets(assets), exports(exports)
{
    loadingMenu = this;
    gameswf::register_file_opener_callback([](const char* path) -> tu_file* {
        if (!loadingMenu || std::strcmp(path, menuFile) != 0) return nullptr;
        auto& data = loadingMenu->bytes;
        return new tu_file(tu_file::memory_buffer, static_cast<int>(data.size()), data.data());
    });
}

MenuFileOpener::~MenuFileOpener() { loadingMenu = nullptr; }

gameswf::character* findClip(gameswf::as_object& owner, const char* name)
{
    gameswf::as_value value;
    if (!owner.get_member(name, &value)) return nullptr;
    return gameswf::cast_to<gameswf::character>(value.to_object());
}

gameswf::character& clip(gameswf::as_object& owner, const char* name)
{
    auto* found = findClip(owner, name);
    if (!found) throw std::runtime_error(std::string("Missing retail menu clip ") + name);
    return *found;
}

gameswf::rect screenBounds(gameswf::character& button)
{
    gameswf::rect bounds{};
    button.get_bound(&bounds);
    if (auto* parent = button.get_parent()) parent->get_world_matrix().transform(&bounds);
    return bounds;
}

gameswf::edit_text_character* textField(gameswf::character& field)
{
    auto* text = gameswf::cast_to<gameswf::edit_text_character>(&field);
    if (!text) text = gameswf::cast_to<gameswf::edit_text_character>(findClip(field, "text"));
    return text;
}

void setText(gameswf::character& field, const char* value, bool html = false)
{
    if (auto* text = textField(field)) text->set_text_value(tu_string(value), html);
}

gameswf::character* fx(RetailFxRef ref) { return reinterpret_cast<gameswf::character*>(ref); }
RetailFxRef ref(gameswf::character* ch) { return reinterpret_cast<RetailFxRef>(ch); }
}

namespace gameswf {
bitmap_info* load_opengangstar_bitmap(Uint16 id)
{
    if (!loadingMenu) return nullptr;
    const auto name = loadingMenu->exports.find(id);
    if (name == loadingMenu->exports.end()) return nullptr;
    const std::unique_ptr<IFileStream> texture(loadingMenu->assets.openResource(name->second.c_str()));
    if (!texture) throw std::runtime_error("Could not open retail SWF bitmap " + name->second);
    auto pixels = readTexture(*texture, true);
    ++loadingMenu->boundCount;
    return makeMenuBitmap(std::move(pixels));
}
}

// RenderFX's listener (RenderFX +0xc8: MenuFX in game; on the main-menu pages, which stand in for the
// Menus::MainMenu / option states, the page logic below), MenuManager's endpoints (RetailMenuHost) and
// the MenuFX layer's GameSWF endpoints (RetailMenuFXHost, OG-285a). RenderFX's GameSWF endpoints are
// the K43 RetailMenuRenderFXHost over this root.
struct MenuRuntime::Runtime final : RetailFxEventListener, RetailMenuHost, RetailMenuFXHost {
    std::vector<unsigned char> bytes;
    MenuRaster renderer;
    gameswf::player player;
    gameswf::gc_ptr<gameswf::root> root;
    RetailMenuRenderFXHost fxHost{[this] { return root.get_ptr(); }, *this};
    RetailRenderFX renderFX{fxHost};
    RetailMenuManager menuManager{*static_cast<RetailMenuHost*>(this)};
    // MenuManager +0xbc MyMenuFX's state stack and MenuManager +0x1a4 widgets (MenuManager::setup
    // 0x2e574d, run by the constructor).
    RetailMenuFX menuFX{renderFX, fxHost, *static_cast<RetailMenuFXHost*>(this), menuManager};
    const bool* gameLoadedWord = nullptr;   // GSLoading::s_bGameLoaded (bindGameLoaded)
    RetailStringManager strings;
    gameswf::character *newGameButton = nullptr, *continueButton = nullptr;
    bool canContinue = false;
    bool newGameRequested = false, continueRequested = false;
    std::optional<RetailAchievementState> achievements;
    enum class Page { main, options, sound, language, confirmExit, game };
    Page page = Page::main;
    gameswf::character *main = nullptr, *options = nullptr, *volumes = nullptr;
    gameswf::character *optionsButton = nullptr, *soundButton = nullptr, *backButton = nullptr;
    gameswf::character *exitButton = nullptr, *confirmExit = nullptr, *yesButton = nullptr, *noButton = nullptr;
    gameswf::character *languageButton = nullptr, *languagePage = nullptr, *languageValue = nullptr;
    gameswf::character *previousLanguage = nullptr, *nextLanguage = nullptr, *applyLanguage = nullptr;
    std::vector<gameswf::character*> disabledButtons;
    std::vector<std::pair<gameswf::character*, std::string>> buttonLabels;
    bool labels = false;   // the current pack has the menu sheet (StringManager sheet 1)
    size_t languageIndex = 0;
    std::optional<RetailLanguage> languageRequested;
    bool exitRequested = false;
    std::array<gameswf::character*, 2> sliders{}, mutes{}, values{};
    std::array<gameswf::rect, 2> sliderBounds{};
    RetailAudioPreferences preferences;
    ResourceFileSystem& assets;
    RetailAudio preview;
    RetailAudio* soundManager = nullptr;  // OG-288 bindSoundManager: the application's SoundManager
    RetailPreferencesSource* preferencesSource = nullptr; // OG-395 bindPreferences: the application's Preferences
    std::optional<size_t> slider;
    std::optional<RetailFxCursor> held;   // MenuManager cursor 0 while the touch is down
    bool volumeChanged = false;
    bool persistPreferences = true;

    explicit Runtime(ResourceFileSystem& assets) : strings(assets), assets(assets), preview(assets) {}

    // RenderFX::EventListener: in game MenuFX::OnEvent 0x3f02a9 / CanHandleEvent 0x3f0275 (the state
    // handler of the event character, RetailMenuFX). On a main-menu page the port's pages take the
    // click events (type 2) and every event can be handled (MenuFX::State::CanHandleEvent 0x2e7341
    // returns true, and no retail state overrides it).
    void onEvent(RetailFxEvent& event) override
    {
        if (page == Page::game) {
            menuFX.onEvent(event);
            return;
        }
        if (event.type != 2) return;
        std::cout << "Clicked menu button " << event.name << ".\n" << std::flush;
        clicked(fx(event.character));
    }
    bool canHandleEvent(RetailFxEvent& event) override
    {
        return page == Page::game ? menuFX.canHandleEvent(event) : true;
    }

    // ---- RetailMenuHost (K42, OG-229): MenuManager's callees. The touch screen and the state
    // machine are the application's (bindManagerOwners); RenderFX, SoundManager, the Texts fields
    // and StringManager are this runtime's. The MenuFX state stack (MenuFX +0xd0..+0xe4) and the
    // MenuManager widgets (+0x1a4 / +0x1a8) are menuFX (OG-285a, menu_runtime_fx.h). On a main-menu
    // page the pages stand in for the Menus::MainMenu / Options states the retail GSMainMenu pushes,
    // so the stack endpoints throw there; in game they are MenuFX's.
    TouchScreenBase* touchScreen = nullptr;     // Application::GetInstance()->touchScreen (+0x2c)
    const StateMachine* stateMachine = nullptr; // MenuManager::update(StateMachine*) argument

    [[noreturn]] static void unowned(const char* method, const char* original)
    {
        throw std::logic_error(std::string("RetailMenuHost::") + method + ": " + original +
                               " has no native owner on a main-menu page (menu_runtime's pages stand in for the "
                               "Menus::MainMenu / Options states, whose overrides are not ported).");
    }
    // The MenuFX stack in game; on a main-menu page the stand-in pages own the screen.
    RetailMenuFX& stack(const char* method, const char* original)
    {
        if (page != Page::game) unowned(method, original);
        return menuFX;
    }
    RetailMenuWidget& widget(const char* method, int32_t index)
    {
        auto* found = menuFX.widget(index);
        if (!found)
            throw std::logic_error(std::string("RetailMenuHost::") + method + ": widget " + std::to_string(index) +
                                   " is outside MenuManager +0x1a4 / +0x1a8 (the original reads NULL).");
        return *found;
    }
    RetailFxRef widgetCharacter(const char* method, int32_t index, const char* original)
    {
        const auto character = widget(method, index).character;
        if (!character)
            throw std::logic_error(std::string("RetailMenuHost::") + method + ": widget " + std::to_string(index) +
                                   " has a NULL MenuWidget +0x4 character (" + original + " on NULL).");
        return character;
    }
    TouchScreenBase& screen(const char* method, const char* original)
    {
        if (!touchScreen)
            throw std::logic_error(std::string("RetailMenuHost::") + method + ": " + original +
                                   " needs Application::GetInstance()->touchScreen (+0x2c); bind it with "
                                   "MenuRuntime::bindManagerOwners.");
        return *touchScreen;
    }

    // MenuManager::getDepth 0x2e465d: MenuFX +0xe4, the state stack depth. Entering the game leaves
    // it empty (GSMainMenu::dtor popAll(true)); on a menu page the retail stack holds the main-menu
    // states the pages stand in for.
    int32_t depth() override
    {
        return stack("depth", "MenuFX +0xe4 (the MenuFX state stack: PushMenu 0x3ed501 / PopMenu 0x3ef375)").depth();
    }
    // MenuManager::update 0x2e4eb4 / 0x2e5010: StateMachine::getTimeStamp 0x2d6195 of the argument.
    double timeStamp() override
    {
        if (!stateMachine)
            throw std::logic_error("RetailMenuHost::timeStamp: StateMachine::getTimeStamp 0x2d6195 needs the "
                                   "MenuManager::update StateMachine; bind it with MenuRuntime::bindManagerOwners.");
        return stateMachine->getTimeStamp();
    }
    // TouchScreenBase vt+0x54 getTouchIDList 0x34cbc1 (0x2e4efa / 0x2e5146).
    std::vector<int32_t> touches() override
    {
        const TouchIDList list = screen("touches", "TouchScreenBase::getTouchIDList 0x34cbc1").getTouchIDList();
        std::vector<int32_t> ids;
        for (unsigned i = 0; i < list.count; ++i) ids.push_back(static_cast<int32_t>(list.ids[i]));
        return ids;
    }
    // TouchScreenBase vt+0x40 getTouchPoint 0x34c44d (0x2e508e: the Point2D x / y halfwords at +4 / +6)
    // and vt+0x44 getFirstTouchPoint 0x34c479 (the origin).
    RetailMenuTouch touch(int32_t id) override
    {
        auto& points = screen("touch", "TouchScreenBase::getTouchPoint 0x34c44d");
        if (id < 0 || id >= 8)
            throw std::logic_error("RetailMenuHost::touch: TouchScreenBase::getTouchPoint 0x34c44d of touch id " +
                                   std::to_string(id) + " outside the eight touch slots.");
        const Point2D<short>* current = points.getTouchPoint(id);
        const Point2D<short>* first = points.getFirstTouchPoint(id);
        if (!current || !first)
            throw std::logic_error("RetailMenuHost::touch: TouchScreenBase::getTouchPoint 0x34c44d of touch id " +
                                   std::to_string(id) + " is NULL (the original dereferences it at 0x2e509e).");
        return {id, current->x, current->y, first->x, first->y};
    }
    // TouchScreenBase vt+0x34 isRegionPressed 0x34c969 of a s_cheatActivationZones rect (0x2e5062).
    bool touchInZone(const RetailMenuZone& zone) override
    {
        const irr::core::rect<float> region(zone.left, zone.top, zone.right, zone.bottom);
        return screen("touchInZone", "TouchScreenBase::isRegionPressed 0x34c969").isRegionPressed(region);
    }
    // TouchScreenBase::clear 0x34c399 (0x2e513a).
    void clearTouches() override { screen("clearTouches", "TouchScreenBase::clear 0x34c399").clear(); }
    // RenderFX::UpdateCursor 0x3ef511 on MenuFX +0xbc's RenderFX (0x2e4f6e).
    void updateCursor(const RetailFxCursor& cursor, int32_t index) override { renderFX.updateCursor(cursor, index); }
    // MenuFX vt+0x10 MenuFX::Update 0x3f0139 (0x2e501e): RenderFX::Update, then the top state's
    // Update(int) (State vt+0x20) and the hide of every registered state whose animation stopped.
    void updateMenuFX(int32_t milliseconds) override { menuFX.update(milliseconds, false); }
    // MenuManager +0x1a8 / +0x1a4 (MenuManager::setup 0x2e574d's 32 widgets).
    int32_t widgetCount() override { return menuFX.widgetCount(); }
    bool widgetPresent(int32_t index) override { return menuFX.widget(index) != nullptr; }
    // MenuWidget::IsVisible 0x2ebe35 (+0x10).
    bool widgetVisible(int32_t index) override { return widget("widgetVisible", index).isVisible(); }
    // MenuWidget +0x4 character vt+0x148 / vt+0x8c / vt+0x144 (MenuManager::updateWidgetVisibility
    // 0x2e49e4 / 0x2e49f2 / 0x2e4a04).
    bool widgetCharacterVisible(int32_t index) override
    {
        return visible(widgetCharacter("widgetCharacterVisible", index, "vt+0x148"));
    }
    int32_t widgetCharacterPlayState(int32_t index) override
    {
        return fxHost.playState(widgetCharacter("widgetCharacterPlayState", index, "vt+0x8c"));
    }
    void hideWidgetCharacter(int32_t index) override
    {
        setVisible(widgetCharacter("hideWidgetCharacter", index, "vt+0x144"), false);
    }
    // Widgets::Tutorial::IsCursorPressed 0x2ebe71 (+0x20).
    bool tutorialCursorPressed(int32_t index) override
    {
        return retailMenuTutorialCursorPressed(widget("tutorialCursorPressed", index));
    }
    // MenuManager::getState("OptionGameSettings") 0x2e4229 -> MenuState::GetDepth 0x2e7351.
    int32_t optionSettingsDepth() override { return stateDepth("OptionGameSettings"); }
    void refreshOptionSettings() override { retailMenuRefreshOptionSettings(menuFX); } // 0x2e7989
    int32_t stateDepth(const char* name) override { return retailMenuStateDepth(menuFX, name); }
    void preloadGlyphs(bool all) override { retailMenuPreloadGlyphs(menuFX, all); } // 0x2e5e4d
    // OG-285b: MenuManager +0xbc for the GS* menu states' MenuManager callees (in game; on a main-menu
    // page the stand-in pages own the screen and it throws like the other stack endpoints).
    RetailMenuFX& menuFXStack() override { return stack("menuFXStack", "MenuManager +0xbc MenuFX"); }
    // SoundManager::playEx 0x352b69 (id, NULL, false, 1.0f, 0, true, 1.0f, NULL) inside the
    // SoundManager +0x8c bracket (0x2e5198 / 0x2e51b0, push 0x2e652c / 0x2e654a, pop 0x2e63e6 / 0x2e63fe).
    // OG-288: the application's SoundManager while one is bound (MenuRuntime::bindSoundManager), else this
    // runtime's own RetailAudio.
    void playSound(int32_t id) override
    {
        if (id < 0) throw std::out_of_range("RetailMenuHost::playSound: negative retail sound id.");
        auto& sound = soundManager ? *soundManager : preview;
        sound.setUnknown140(true);
        try {
            sound.play(static_cast<unsigned>(id), false, 1.0f, 1.0f);
        } catch (...) {
            sound.setUnknown140(false);
            throw;
        }
        sound.setUnknown140(false);
    }
    // OG-392: SoundManager::setSfxVolume 0x352bbd / setMusicVolume 0x352d29 (Widgets::Volumes::OnEvent 0x2eff19) on
    // the same SoundManager as playSound.
    void setSfxVolume(float volume) override { (soundManager ? *soundManager : preview).setSfxVolume(volume); }
    void setMusicVolume(float volume) override { (soundManager ? *soundManager : preview).setMusicVolume(volume); }
    // OG-395: Preferences::SampleAndSave 0x3438e5 (Widgets::Volumes::OnEvent's save tail) on the bound application
    // Preferences source (MenuRuntime::bindPreferences), written to this runtime's save directory; unbound, the
    // RetailMenuHost throw.
    void sampleAndSavePreferences() override
    {
        if (!preferencesSource) {
            RetailMenuHost::sampleAndSavePreferences(); // throws
            return;
        }
        sampleAndSaveRetailPreferences(assets, *preferencesSource);
    }
    // OG-395: the SoundManager reads and calls of the options volume screen (Widgets::Volumes::Show 0x2f01c5, Hide
    // 0x2ecd99, UpdateLocalization 0x2ef415; Menus::OptionVolumes::Notify 0x2eb085) on the same SoundManager.
    RetailAudio& sound() { return soundManager ? *soundManager : preview; }
    float sfxVolume() override { return sound().effectsVolume(); }  // SoundManager +0x60
    float musicVolume() override { return sound().musicVolume(); }  // SoundManager +0x5c
    bool canUseIPod() override { return sound().canUseIPod(); }      // 0x352811
    void initIPod() override { sound().initIPod(); }                 // 0x352815
    void useIPodRadio() override { sound().useIPodRadio(); }         // 0x352801
    void useBuiltInRadio() override { sound().useBuiltInRadio(); }   // 0x352805
    void setPlaylist(int32_t playlist) override { sound().setPlaylist(playlist); } // 0x35283d
    int32_t playlistCount() override { return sound().getPlaylistCount(); }        // 0x352821
    bool lowFpsMusicPlaying() override { return sound().isLowFpsMusicPlaying(); }  // 0x352cfd
    // SoundManager +0x8c = 1, playEx(id, NULL, true, 1.0f, 0, true, 1.0f, NULL) 0x352b69, +0x8c = 0.
    void playLoopedSound(int32_t id) override
    {
        if (id < 0) throw std::out_of_range("RetailMenuHost::playLoopedSound: negative retail sound id.");
        auto& audio = sound();
        audio.setUnknown140(true);
        try {
            audio.play(static_cast<unsigned>(id), true, 1.0f, 1.0f);
        } catch (...) {
            audio.setUnknown140(false);
            throw;
        }
        audio.setUnknown140(false);
    }
    // SoundManager::stop(id, -1, 0) 0x353375 -> nativeStopSoundBig.
    void stopSound(int32_t id) override
    {
        if (id < 0) throw std::out_of_range("RetailMenuHost::stopSound: negative retail sound id.");
        sound().stop(static_cast<unsigned>(id));
    }
    void pushState(const char* name) override
    {
        stack("pushState", "MenuFX::PushMenu 0x3ed501 (MenuFX vt+0x24)").pushMenu(name);
    }
    void switchState(const char* name) override
    {
        stack("switchState", "MenuFX::SwitchMenu 0x3ed4f1 (MenuFX vt+0x28)").switchMenu(name);
    }
    void popState() override { stack("popState", "MenuFX::PopMenu 0x3ef375 (MenuFX vt+0x2c)").popMenu(); }
    // MenuFX::GetCurrentState 0x3ecaa9 +0x8 (NULL with an empty stack: the original reads through it).
    std::string currentStateName() override
    {
        const auto* state = stack("currentStateName", "MenuFX::GetCurrentState 0x3ecaa9 (+0x8 name)").getCurrentState();
        if (!state)
            throw std::logic_error("RetailMenuHost::currentStateName: MenuFX::GetCurrentState 0x3ecaa9 is NULL "
                                   "(empty state stack) and the original reads its +0x8 name.");
        return state->name;
    }
    // MenuFX::GetCurrentState 0x3ecaa9 -> State vt+0x30 (MenuState::UpdateLocalization 0x2e7cfd).
    void refreshCurrentState() override
    {
        auto* state = stack("refreshCurrentState", "MenuFX::GetCurrentState 0x3ecaa9 -> MenuState::UpdateLocalization "
                                                   "0x2e7cfd (State vt+0x30)").getCurrentState();
        if (!state)
            throw std::logic_error("RetailMenuHost::refreshCurrentState: MenuFX::GetCurrentState 0x3ecaa9 is NULL "
                                   "(empty state stack) and the original calls its vt+0x30.");
        state->updateLocalization();
    }
    // RenderFX::Find 0x3edf1d resolves each dotted component through the search index
    // (FindCharacters, then an exact name); here a component is the named member of the previous
    // one, or else the first character of that exact name in display-list pre-order.
    RetailFxRef findText(const char* path) override
    {
        gameswf::character* at = root->get_root_movie();
        std::string rest = path;
        while (at && !rest.empty()) {
            const auto dot = rest.find('.');
            const std::string component = rest.substr(0, dot);
            gameswf::character* next = findClip(*at, component.c_str());
            if (!next) next = findNamed(at, component.c_str());
            at = next;
            rest = dot == std::string::npos ? std::string() : rest.substr(dot + 1);
        }
        return ref(at);
    }
    bool textVisible(RetailFxRef field) override { return fx(field)->get_visible(); }
    void setTextVisible(RetailFxRef field, bool visible) override { fx(field)->set_visible(visible); }
    // RenderFX::SetText(character*, const char*, bool) 0x3eebd1: set_text_value(text, html) on an
    // edit text.
    void setMenuText(RetailFxRef field, const char* text, bool html) override
    {
        if (auto* edit = gameswf::cast_to<gameswf::edit_text_character>(fx(field)))
            edit->set_text_value(tu_string(text), html);
    }
    std::optional<int32_t> textHeight(RetailFxRef field) override
    {
        gameswf::as_value value;
        if (!fx(field)->get_member("textHeight", &value)) return std::nullopt;
        // as_value::to_number 0x3e0ae1 then __aeabi_d2iz (retailD2iz): MenuManager::setText 0x2e52de,
        // Widgets::Tutorial::UpdateLocalization 0x2ef7cc.
        return retailD2iz(value.to_number());
    }
    std::optional<int32_t> textY(RetailFxRef field) override
    {
        gameswf::as_value value;
        if (!fx(field)->get_member("_y", &value)) return std::nullopt;
        // MenuManager::setText: to_number 0x2e5612, __aeabi_d2iz 0x2e5616, stored to +0x1a0 (dialogBottom).
        return retailD2iz(value.to_number());
    }
    void setTextY(RetailFxRef field, double y) override { fx(field)->set_member("_y", y); }
    int32_t screenHeight() override { return ::screenHeight; }
    const char* string(int32_t id) override { return strings.getString(id); }
    // OG-388: StringManager::formatAmount 0x34b3c5 of this runtime's StringManager (its current pack).
    std::string formatAmount(int32_t amount, bool html, bool currency) override
    {
        return strings.formatAmount(amount, html, currency);
    }

    // ---- RetailMenuFXHost (OG-285a): the MenuFX layer's GameSWF and application endpoints.
    RetailFxRef find(const char* path) override { return findText(path); } // RenderFX::Find 0x3edf1d
    // character +0x84 weak parent (+0x80 proxy): character::get_parent.
    RetailFxRef parent(RetailFxRef character) override { return ref(fx(character)->get_parent()); }
    bool visible(RetailFxRef character) override { return fx(character)->get_visible(); }       // vt+0x148
    void setVisible(RetailFxRef character, bool shown) override { fx(character)->set_visible(shown); } // vt+0x144
    bool isEditText(RetailFxRef character) override // as_object vt+0x8 is(0x1e) AS_EDIT_TEXT
    {
        return gameswf::cast_to<gameswf::edit_text_character>(fx(character)) != nullptr;
    }
    // ResStream / fopen of a retail resource (the working directory is the asset root).
    std::optional<std::vector<uint8_t>> resource(const char* name) override
    {
        const std::unique_ptr<IFileStream> file(assets.openResource(name));
        if (!file) return std::nullopt;
        std::vector<uint8_t> data(static_cast<size_t>(file->size()));
        if (!data.empty() && file->read(data.data(), data.size()) != data.size())
            throw std::runtime_error(std::string("The retail resource ") + name + " is truncated.");
        return data;
    }
    // GSLoading::isGameLoaded 0x2e2b19: GSLoading::s_bGameLoaded 0x4b6eec, the word bound with
    // MenuRuntime::bindGameLoaded (the world loader's, RetailWorldLoader::gameLoadedWord).
    bool gameLoaded() override
    {
        if (!gameLoadedWord)
            throw std::logic_error("RetailMenuFXHost::gameLoaded: GSLoading::isGameLoaded 0x2e2b19 reads "
                                   "GSLoading::s_bGameLoaded 0x4b6eec; bind it with MenuRuntime::bindGameLoaded.");
        return *gameLoadedWord;
    }
    // StringManager::LANGUAGES[Application +0x44 StringManager +0x4 current pack].
    const char* languageName() override
    {
        const auto pack = strings.currentPack();
        if (pack < 0 || pack >= static_cast<int32_t>(retailLanguagePacks.size()))
            throw std::logic_error("RetailMenuFXHost::languageName: StringManager::LANGUAGES[" + std::to_string(pack) +
                                   "] is outside the six packs (no current pack).");
        return retailLanguageName(retailLanguagePacks[static_cast<size_t>(pack)]);
    }

    // ---- pages
    gameswf::character* pageWidget(Page value) const
    {
        switch (value) {
        case Page::main: return main;
        case Page::options: return options;
        case Page::sound: return volumes;
        case Page::language: return languagePage;
        case Page::confirmExit: return confirmExit;
        case Page::game: return nullptr;
        }
        return nullptr;
    }

    void enable(gameswf::character* button, bool enabled)
    {
        if (std::find(disabledButtons.begin(), disabledButtons.end(), button) != disabledButtons.end()) enabled = false;
        renderFX.setEnabled(ref(button), enabled);
    }

    void show(Page next)
    {
        if (page == Page::sound && next != Page::sound) preview.stopAll();
        page = next;
        if (page == Page::sound) {
            preview.setBusVolumes(preferences.effects, preferences.music);
            playPreview(volumePreviewMusic, true);
        }
        main->set_visible(page == Page::main || page == Page::confirmExit);
        for (auto* button : {newGameButton, optionsButton, exitButton, continueButton})
            enable(button, page == Page::main);
        options->set_visible(page == Page::options || page == Page::sound || page == Page::language);
        languagePage->set_visible(page == Page::language);
        enable(soundButton, page == Page::options);
        enable(languageButton, page == Page::options);
        volumes->set_visible(page == Page::sound);
        confirmExit->set_visible(page == Page::confirmExit);
        // MenuFX::SetMenu / PopMenu 0x3ed3e1 / 0x3ef375: RenderFX::SetContext(the state's character).
        renderFX.context = ref(pageWidget(page));
        renderFX.resetFocus(0);
        applyLabels();
    }

    void clicked(gameswf::character* button)
    {
        switch (page) {
        case Page::main:
            if (button == exitButton) show(Page::confirmExit);
            else if (button == optionsButton) show(Page::options);
            else if (button == newGameButton) newGameRequested = true;
            else if (button == continueButton && canContinue) continueRequested = true;
            break;
        case Page::confirmExit:
            if (button == noButton) show(Page::main);
            else if (button == yesButton) exitRequested = true;
            break;
        case Page::options:
            if (button == backButton) show(Page::main);
            else if (button == soundButton) show(Page::sound);
            else if (button == languageButton) show(Page::language);
            break;
        case Page::sound:
            if (button == backButton) show(Page::options);
            for (size_t i = 0; i < mutes.size(); ++i) {
                if (button == mutes[i]) changeVolume(i, 0);
            }
            if (persistPreferences) saveVolumes();
            break;
        case Page::language:
            if (button == backButton) show(Page::options);
            else if (button == previousLanguage) stepLanguage(retailLanguagePacks.size() - 1);
            else if (button == nextLanguage) stepLanguage(1);
            else if (button == applyLanguage) languageRequested = retailLanguagePacks[languageIndex];
            break;
        case Page::game: break;
        }
    }

    // Widgets::*::UpdateLocalization is not ported: the labels the pages assign are kept on the
    // button text fields while the RenderFX animations play the button timelines. The labels are
    // StringManager texts (menu sheet 1), which can hold "&nbsp;" and colour tags, so they are set
    // as html like MenuManager's texts.
    void applyLabels()
    {
        for (const auto& [button, label] : buttonLabels) {
            gameswf::as_value field;
            if (!button->get_member("text", &field)) continue;
            if (auto* text = gameswf::cast_to<gameswf::edit_text_character>(field.to_object()))
                text->set_text_value(tu_string(label.c_str()), true);
        }
    }
    // StringManager::getString of a menu sheet entry (id 0x1000 | index).
    const char* menuString(size_t index) const
    {
        const char* text = strings.getString(static_cast<int32_t>(0x1000 | index));
        if (!text) throw std::runtime_error("The selected retail language is missing menu labels.");
        return text;
    }

    void playPreview(unsigned id, bool loop)
    {
        try {
            preview.play(id, loop);
        } catch (const std::runtime_error& error) {
            std::cerr << "Could not play menu volume preview: " << error.what() << '\n';
        }
    }

    void stepLanguage(size_t step)
    {
        languageIndex = (languageIndex + step) % retailLanguagePacks.size();
        if (labels) ::setText(*languageValue, menuString(2 + languageIndex), true);
    }

    void refreshVolumes()
    {
        const std::array gains{preferences.effects, preferences.music};
        for (size_t index = 0; index < gains.size(); ++index) {
            const auto gain = gains[index];
            const auto lastFrame = std::max(0, sliders[index]->get_frame_count() - 1);
            // The retail widget uses one frame per ten percentage points.
            sliders[index]->goto_frame(std::min(static_cast<int>(gain * 10), lastFrame));
            mutes[index]->goto_labeled_frame(gain == 0 ? "off" : "on");
            mutes[index]->set_play_state(gameswf::character::STOP);
            const auto text = std::to_string(std::lround(gain * 100));
            ::setText(*values[index], text.c_str());
        }
    }

    void changeVolume(size_t index, float value)
    {
        auto& gain = index == 0 ? preferences.effects : preferences.music;
        if (gain == value) return;
        gain = value;
        preview.setBusVolumes(preferences.effects, preferences.music);
        volumeChanged = true;
        refreshVolumes();
    }

    void saveVolumes()
    {
        if (!volumeChanged) return;
        try {
            saveRetailAudioPreferences(assets, preferences);
            volumeChanged = false;
        } catch (const std::runtime_error& error) {
            std::cerr << "Could not save volume preferences: " << error.what() << '\n';
        }
    }

    gameswf::character* findNamed(gameswf::character* from, const char* name, int flags = 0) const
    {
        std::vector<gameswf::character*> all;
        gameswf::gameloft_find_characters(from, name, flags, all);
        for (auto* ch : all) {
            if (std::strcmp(ch->get_name().c_str(), name) == 0) return ch;
        }
        return nullptr;
    }
};

namespace {
// font::get_units_per_em / get_height for the menu's device fonts (menu_font.cpp).
bool menuFontMetrics(const char* name, bool bold, bool italic, float* unitsPerEm, float* height)
{
    return retailMenuFontMetrics(name, bold, italic, unitsPerEm, height);
}
}

MenuRuntime::MenuRuntime(ResourceFileSystem& assets, const std::map<uint16_t, std::string>& exports,
                         RetailLanguage language)
    : runtime(std::make_unique<Runtime>(assets))
{
    std::optional<RetailSavedState> checkpoint;
    try {
        checkpoint = readWindowsOpeningCheckpoint(assets);
        runtime->canContinue = checkpoint.has_value();
    } catch (const std::runtime_error& error) {
        std::cerr << "Could not load the Windows checkpoint: " << error.what() << '\n';
    }
    try {
        runtime->achievements = loadMenuAchievementState(assets, checkpoint ? &*checkpoint : nullptr);
        if (runtime->achievements)
            std::cout << "Restored " << runtime->achievements->completedCount() << " retail achievements.\n";
    } catch (const std::runtime_error& error) {
        std::cerr << "Could not restore saved achievements. " << error.what() << '\n';
    }
    const std::unique_ptr<IFileStream> file(assets.openResource(menuFile));
    if (!file || !file->size() || file->size() > 16 * 1024 * 1024)
        throw std::runtime_error("Could not open the retail SWF menu.");
    runtime->bytes.resize(static_cast<size_t>(file->size()));
    if (file->read(runtime->bytes.data(), runtime->bytes.size()) != runtime->bytes.size())
        throw std::runtime_error("The retail SWF menu is truncated.");
    const MenuFileOpener opener(runtime->bytes, assets, exports);
    installMenuFont(assets);
    gameswf::gameloft_set_font_metrics_provider(menuFontMetrics);
    gameswf::set_use_cache_files(false);
    runtime->root = runtime->player.load_file(menuFile);
    if (!runtime->root.get_ptr()) throw std::runtime_error("GameSWF could not load the retail menu.");
    if (opener.boundCount != exports.size())
        throw std::runtime_error("GameSWF did not bind every retail menu bitmap export.");

    runtime->root->set_display_viewport(0, 0, screenWidth, screenHeight);
    runtime->root->advance(1.f / 30);
    auto* movie = gameswf::cast_to<gameswf::sprite_instance>(runtime->root->get_root_movie());
    if (!movie) throw std::runtime_error("GameSWF did not initialize the retail menu timeline.");
    gameswf::as_value menuValue;
    if (!movie->get_member("widgetMainMenu", &menuValue) || !menuValue.to_object())
        throw std::runtime_error("GameSWF did not initialize the retail main menu widget.");
    auto* menu = menuValue.to_object();
    runtime->main = &clip(*movie, "widgetMainMenu");
    // The retail host selects a widget before drawing. The SWF itself places all screens together.
    // Texts (the MenuManager text fields) is not a widget and stays.
    for (int i = 0; auto* widget = movie->get_character(i); ++i) {
        if (std::strcmp(widget->get_name().c_str(), "Texts") != 0) widget->set_visible(widget == menu);
    }
    // MenuManager::setup 0x2e5904..0x2e5dc8: the 32 widgets (each MenuWidget constructor hides its
    // character; Widgets::MainMenu also hides widgetMainMenu.btnTwitter and .DoubleOption) and the 23
    // MenuFX::RegisterState(state, "dummy") calls. The main-menu page shows widgetMainMenu again below.
    runtime->menuFX.setup();
    for (size_t i = 0; i < 4; ++i) {
        const auto name = "btnMain" + std::to_string(i);
        gameswf::as_value button;
        if (!menu->get_member(name.c_str(), &button) || !button.to_object())
            throw std::runtime_error(std::string("The retail SWF is missing menu button ") + name);
        auto* clip = gameswf::cast_to<gameswf::character>(button.to_object());
        if (!clip) throw std::runtime_error("The retail menu button is missing its timeline.");
        if (i == 0) runtime->continueButton = clip;
        if (i == 0 && !runtime->canContinue) runtime->disabledButtons.push_back(clip);
        if (i == 1) runtime->newGameButton = clip;
        if (i == 2) runtime->optionsButton = clip;
        if (i == 3) runtime->exitButton = clip;
    }
    runtime->confirmExit = &clip(*movie, "widgetConfirm");
    runtime->yesButton = &clip(*runtime->confirmExit, "btnYes");
    runtime->noButton = &clip(*runtime->confirmExit, "btnNo");

    runtime->options = &clip(*movie, "widgetIGMenu");
    runtime->volumes = &clip(*movie, "widgetVolumes");
    auto& group = clip(*runtime->options, "groupBoutons");
    for (size_t i = 0; i < 4; ++i) {
        auto& button = clip(group, ("btnMenu" + std::to_string(i)).c_str());
        if (i == 0) runtime->soundButton = &button;
        else if (i == 2) runtime->languageButton = &button;
        else runtime->disabledButtons.push_back(&button);
    }
    runtime->backButton = &clip(*runtime->options, "btnBack");
    runtime->languagePage = &clip(*movie, "widgetLanguage");
    runtime->languageValue = &clip(*runtime->languagePage, "txtValue");
    runtime->previousLanguage = &clip(*runtime->languagePage, "btnLeft");
    runtime->nextLanguage = &clip(*runtime->languagePage, "btnRight");
    runtime->applyLanguage = &clip(*runtime->languagePage, "btnOk");
    clip(*runtime->volumes, "playlist").set_visible(false);
    for (size_t i = 0; i < runtime->sliders.size(); ++i) {
        auto& bar = clip(*runtime->volumes, i == 0 ? "barSFX" : "barMusic");
        runtime->sliders[i] = &clip(bar, "btnVolume");
        runtime->mutes[i] = &clip(bar, "btnMute");
        runtime->values[i] = &clip(bar, "txtVolume");
        runtime->sliderBounds[i] = screenBounds(*runtime->sliders[i]);
    }
    // MenuManager::setup 0x2e5dcd: setText(slot, -1, 0) for every text slot (hiding the Texts
    // fields), then hideDialogArrow 0x2e41a9 (RenderFX::SetVisible("dialogArrow", false)).
    for (int32_t slot = 0; slot < retailMenuTextSlots; ++slot) runtime->menuManager.setText(slot, -1, nullptr);
    if (const auto arrow = runtime->findText("dialogArrow")) fx(arrow)->set_visible(false);
    for (auto* button : runtime->disabledButtons) runtime->renderFX.setEnabled(ref(button), false);
    // MenuFX::MenuFX 0x3ed159 enables every controller; MenuManager::setup 0x2e58e5 sets input
    // behaviour 4 (hit-test the root movie).
    for (auto& controller : runtime->renderFX.controllers) controller.enabled = true;
    runtime->renderFX.inputBehavior = 4;
    try {
        const std::unique_ptr<IFileStream> preferences(assets.openSavedFile(retailPreferencesFilename));
        if (preferences) runtime->preferences = readRetailAudioPreferences(*preferences);
    } catch (const std::runtime_error& error) {
        std::cerr << "Could not load volume preferences: " << error.what() << '\n';
    }
    runtime->refreshVolumes();
    applyLanguage(language);
    runtime->show(Runtime::Page::main);

    std::cout << "GameSWF bound " << opener.boundCount << " retail menu bitmaps.\n";
    std::cout << "GameSWF advanced the retail main menu and found its four primary buttons.\n" << std::flush;
}

MenuRuntime::~MenuRuntime()
{
    gameswf::gameloft_set_font_metrics_provider(nullptr);
}

void MenuRuntime::advance(double milliseconds)
{
    // MenuFX::Update 0x3f0139: RenderFX::Update 0x3f0041 (the movie advances, then the clicks whose
    // release animation stopped are sent), the top state's Update(int), and the hide of the
    // registered states whose "hide" animation stopped.
    runtime->menuFX.update(static_cast<int32_t>(milliseconds), false);
    runtime->applyLabels();
    if (runtime->page == Runtime::Page::sound) {
        try {
            runtime->preview.update();
        } catch (const std::runtime_error& error) {
            std::cerr << "Could not update menu volume preview: " << error.what() << '\n';
        }
    }
}

void MenuRuntime::pointer(int x, int y, bool down)
{
    if (runtime->page == Runtime::Page::game) return;
    const bool press = down && !runtime->held;
    const bool release = !down && runtime->held;
    if (!down && !release) return;
    if (runtime->page == Runtime::Page::sound) {
        // The volume sliders (Widgets::Volumes is not ported): a press on a bar drags it.
        const auto hit = [x, y](const gameswf::rect& bounds) {
            return x * 20 >= bounds.m_x_min && x * 20 <= bounds.m_x_max &&
                y * 20 >= bounds.m_y_min && y * 20 <= bounds.m_y_max;
        };
        if (press) {
            for (size_t i = 0; i < runtime->sliders.size(); ++i)
                if (hit(runtime->sliderBounds[i])) runtime->slider = i;
        }
        if (down && runtime->slider) {
            const auto& bar = runtime->sliderBounds[*runtime->slider];
            const auto ratio = std::clamp((x * 20 - bar.m_x_min) / (bar.m_x_max - bar.m_x_min), 0.f, 1.f);
            runtime->changeVolume(*runtime->slider, float(std::lround(ratio * 100)) / 100);
        }
        if (release) {
            if (runtime->slider == 0) runtime->playPreview(volumePreviewEffect, false);
            runtime->slider.reset();
            runtime->saveVolumes();
        }
    }
    // MenuManager::update 0x2e4e7d: a held touch is cursor 0 at its position, pressed; when it ends
    // the cursor keeps its last position, unpressed, for one more RenderFX::UpdateCursor.
    RetailFxCursor cursor = runtime->held.value_or(RetailFxCursor{});
    if (down) {
        cursor.x = static_cast<float>(static_cast<int16_t>(x));
        cursor.y = static_cast<float>(static_cast<int16_t>(y));
        cursor.pressed = 1;
        runtime->held = cursor;
    } else {
        cursor.pressed = 0;
        runtime->held.reset();
    }
    runtime->renderFX.updateCursor(cursor, 0);
}

void MenuRuntime::navigate(const MenuNavigation& navigation, bool persistPreferences)
{
    using Page = Runtime::Page;
    if (runtime->page == Page::game || runtime->held) return;
    runtime->persistPreferences = persistPreferences;
    if (navigation.back) {
        // The Android back key belongs to the MenuFX states, which are not ported.
        if (runtime->page == Page::confirmExit || runtime->page == Page::options)
            runtime->show(Page::main);
        else if (runtime->page == Page::sound || runtime->page == Page::language)
            runtime->show(Page::options);
        return;
    }
    int32_t keys = 0;
    if (navigation.step < 0) keys |= 1;
    if (navigation.step > 0) keys |= 2;
    if (navigation.horizontal < 0) keys |= 4;
    if (navigation.horizontal > 0) keys |= 8;
    if (navigation.accept) keys |= 0x10;
    if (!keys) return;
    auto& controller = runtime->renderFX.controllers[0];
    if (!controller.focus) {
        // A key without a focus takes MenuFX::SetFocusDefault 0x3ef4b9: the first "btn" of the
        // context (RenderFX::FindCharacters(context, "btn", 3)), or none.
        const auto buttons = runtime->fxHost.findCharacters(runtime->renderFX.context, "btn", 3);
        if (buttons.empty()) runtime->renderFX.resetFocus(0);
        else runtime->renderFX.setFocus(buttons.front(), 0);
        return;
    }
    const bool sound = runtime->page == Page::sound;
    if (sound && (keys & 0xc)) {
        // The volume bars (Widgets::Volumes is not ported): left and right on a focused mute button
        // step its bar by ten percent.
        for (size_t index = 0; index < runtime->mutes.size(); ++index) {
            if (fx(controller.focus) != runtime->mutes[index]) continue;
            const float previous = index == 0 ? runtime->preferences.effects : runtime->preferences.music;
            const auto percent = std::lround(previous * 100);
            const auto next = std::clamp(percent + ((keys & 8) ? 10L : -10L), 0L, 100L);
            runtime->changeVolume(index, static_cast<float>(next) / 100);
            if (index == 0 && runtime->preferences.effects != previous)
                runtime->playPreview(volumePreviewEffect, false);
            if (persistPreferences) runtime->saveVolumes();
            return;
        }
    }
    runtime->renderFX.updateInput(keys, 0);
}

bool MenuRuntime::takeNewGameRequest()
{
    return std::exchange(runtime->newGameRequested, false);
}

bool MenuRuntime::takeContinueRequest()
{
    return std::exchange(runtime->continueRequested, false);
}

bool MenuRuntime::canContinue() const
{
    return runtime->canContinue;
}

bool MenuRuntime::takeExitRequest()
{
    return std::exchange(runtime->exitRequested, false);
}

std::optional<RetailLanguage> MenuRuntime::takeLanguageRequest()
{
    return std::exchange(runtime->languageRequested, std::nullopt);
}

void MenuRuntime::applyLanguage(RetailLanguage language)
{
    // StringManager::loadPack / switchPack, then every label through getString.
    const auto pack = retailLanguagePack(language);
    runtime->strings.loadPack(pack);
    const bool labels = runtime->strings.switchPack(pack) && runtime->strings.getString(0x1000);
    if ((labels || runtime->labels) && !(labels && runtime->strings.getString(0x1036)))
        throw std::runtime_error("The selected retail language is missing menu labels.");
    runtime->labels = labels;
    runtime->buttonLabels.clear();
    if (runtime->labels) {
        const auto text = [&](size_t index) { return runtime->menuString(index); };
        const auto buttonText = [&](gameswf::character& button, size_t index) {
            runtime->buttonLabels.emplace_back(&button, text(index));
        };
        // StringManager group 1 uses the indices from MainMenu::GotFocus.
        buttonText(*runtime->continueButton, 0x25);
        buttonText(*runtime->newGameButton, 0x22);
        buttonText(*runtime->optionsButton, 0x2e);
        buttonText(*runtime->exitButton, 0x1d);
        buttonText(*runtime->yesButton, 0x29);
        buttonText(*runtime->noButton, 0x2a);
        buttonText(*runtime->backButton, 0x27);
        buttonText(*runtime->applyLanguage, 0x2b);
        auto& group = clip(*runtime->options, "groupBoutons");
        constexpr std::array<unsigned, 4> optionLabels{0x11, 0x0d, 0, 0x17};
        for (size_t i = 0; i < optionLabels.size(); ++i)
            buttonText(clip(group, ("btnMenu" + std::to_string(i)).c_str()), optionLabels[i]);
        ::setText(clip(*runtime->confirmExit, "txtMessage"), text(0x1e), true);
        ::setText(clip(*runtime->options, "txtTitle"), text(0x36), true);
        ::setText(clip(*runtime->languagePage, "txtTitle"), text(1), true);
        ::setText(clip(*runtime->volumes, "txtSFX"), text(0x13), true);
        ::setText(clip(*runtime->volumes, "txtMusic"), text(0x12), true);
        runtime->applyLabels();
    }
    runtime->languageIndex = std::find(retailLanguagePacks.begin(), retailLanguagePacks.end(), language)
        - retailLanguagePacks.begin();
    runtime->stepLanguage(0);
    if (runtime->page == Runtime::Page::language) runtime->show(Runtime::Page::options);
}

Image MenuRuntime::draw(const Image& background)
{
    return runtime->renderer.draw(*runtime->root.get_ptr(), background);
}

bool MenuRuntime::hasPendingRequest() const
{
    return runtime->newGameRequested || runtime->continueRequested || runtime->exitRequested ||
           runtime->languageRequested.has_value();
}

std::string MenuRuntime::focusName() const
{
    const auto focus = runtime->renderFX.controllers[0].focus;
    return focus ? fx(focus)->get_name().c_str() : "";
}

std::optional<std::pair<int, int>> MenuRuntime::centreOf(const char* name) const
{
    auto* found = runtime->findNamed(fx(runtime->renderFX.context), name, 1);
    if (!found || !found->get_visible()) return std::nullopt;
    const auto bounds = screenBounds(*found);
    return std::pair{static_cast<int>((bounds.m_x_min + bounds.m_x_max) / 40),
                     static_cast<int>((bounds.m_y_min + bounds.m_y_max) / 40)};
}

void MenuRuntime::enterGame()
{
    // In game no MenuFX state is pushed: every widget is hidden and RenderFX has no context. The
    // Texts clip keeps the MenuManager text fields.
    if (runtime->page == Runtime::Page::sound) runtime->preview.stopAll();
    runtime->renderFX.resetFocus(0);
    runtime->page = Runtime::Page::game;
    runtime->renderFX.context = nullptr;
    runtime->held.reset();
    auto* movie = gameswf::cast_to<gameswf::sprite_instance>(runtime->root->get_root_movie());
    for (int i = 0; auto* widget = movie->get_character(i); ++i) {
        if (std::strcmp(widget->get_name().c_str(), "Texts") != 0) widget->set_visible(false);
    }
}

void MenuRuntime::setText(const RetailHudText& text)
{
    if (text.byId) runtime->menuManager.setText(text.slot, text.id, nullptr);
    else runtime->menuManager.setText(text.slot, text.text ? text.text->c_str() : nullptr, nullptr);
}

void MenuRuntime::setDialogArrow(bool visible)
{
    if (const auto arrow = runtime->findText("dialogArrow")) fx(arrow)->set_visible(visible);
}

bool MenuRuntime::dialogArrowVisible() const
{
    const auto arrow = runtime->findText("dialogArrow");
    return arrow && fx(arrow)->get_visible();
}

bool MenuRuntime::textVisible(int32_t slot) const
{
    if (slot < 0 || slot >= retailMenuTextSlots) return false;
    const auto field = runtime->menuManager.textFields[static_cast<size_t>(slot)];
    return field && fx(field)->get_visible();
}

int MenuRuntime::textGlyphs(int32_t slot) const
{
    if (slot < 0 || slot >= retailMenuTextSlots) return 0;
    auto* edit = gameswf::cast_to<gameswf::edit_text_character>(fx(runtime->menuManager.textFields[static_cast<size_t>(slot)]));
    if (!edit) return 0;
    int glyphs = 0;
    for (int i = 0; i < edit->m_text_glyph_records.size(); ++i) glyphs += edit->m_text_glyph_records[i].m_glyphs.size();
    return glyphs;
}

Image MenuRuntime::drawTexts()
{
    return runtime->renderer.drawOverlay(*runtime->root.get_ptr(), screenWidth, screenHeight);
}

void MenuRuntime::bindManagerOwners(TouchScreenBase& touchScreen, const StateMachine& machine)
{
    runtime->touchScreen = &touchScreen;
    runtime->stateMachine = &machine;
}

void MenuRuntime::bindGameLoaded(const bool& gameLoaded)
{
    runtime->gameLoadedWord = &gameLoaded;
}

void MenuRuntime::unbindGameLoaded()
{
    runtime->gameLoadedWord = nullptr;
}

void MenuRuntime::bindSoundManager(RetailAudio* soundManager)
{
    runtime->soundManager = soundManager;
}

void MenuRuntime::bindPreferences(RetailPreferencesSource* preferences)
{
    runtime->preferencesSource = preferences;
}

RetailMaterialRendererRegistry& MenuRuntime::materialRenderers()
{
    return runtime->renderer.materialRenderers();
}

const std::shared_ptr<RetailMaterialRenderer>& MenuRuntime::gameSwfMaterialRenderer()
{
    return runtime->renderer.gameSwfMaterialRenderer();
}

RetailMenuHost& MenuRuntime::menuHost()
{
    return *runtime;
}

RetailMenuManager& MenuRuntime::menuManager()
{
    return runtime->menuManager;
}
