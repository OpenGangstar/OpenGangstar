#include "menu_runtime.h"
#include "menu_runtime_fx.h"
#include "menu_runtime_renderfx.h"
#include "menu_navigation.h"
#include "menu_font.h"
#include "retail_device_screen.h"
#include "menu_raster.h"
#include "session_ui_reference.h"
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
// Application::ProcessKeyEvent type 1's posted touch: btnBack's point (20, 313).
constexpr int backTouchX = 20, backTouchY = 313;
// Application::GetScreenDimensions 0x2d483d: the device screen (OG-508, retail_device_screen.h; 569 x 320).
// MenuManager::draw 0x2e4694 sets RenderFX::SetViewport(0, 0, viewport width, height) 0x2e470a from the driver's
// viewport (the device screen), so newmenu.swf's 480 x 320 stage is shown stretched over it (root::display's
// begin_display maps the frame rectangle onto the viewport), and RenderFX::UpdateCursor maps the device's touch
// points back through the same viewport.
const int32_t screenWidth = retailProcessDeviceScreen().width, screenHeight = retailProcessDeviceScreen().height;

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

gameswf::rect screenBounds(gameswf::character& button)
{
    gameswf::rect bounds{};
    button.get_bound(&bounds);
    if (auto* parent = button.get_parent()) parent->get_world_matrix().transform(&bounds);
    return bounds;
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

// OG-481: GameSWF's fscommand callback. RenderFX::Initialize 0x3ec8f0 / 0x3ec900 registers fscommand_callback_handler
// 0x3ed9a9 once for the process; the handler reads the movie's root (+0x74, a weak reference it drops when expired,
// then reads through) and its +0x5c RenderFX, then calls RenderFX::FSCommand 0x3ec399. GameSWF passes its player's
// root movie (gameswf_action.cpp's getURL "FSCommand:" branch). The port's one menu RenderFX registers while its
// Runtime lives (FsCommandRegistration); a movie that is not its root throws, as the original reads through an
// expired root.
class FsCommandRegistration {
  public:
    // Every live menu root is listed: the original's handler finds the RenderFX through the movie's own root (character
    // +0x74 -> +0x5c), so a second MenuRuntime (MenuRuntime replaced while the old one still lives) keeps its own.
    FsCommandRegistration(const gameswf::gc_ptr<gameswf::root>& root, RetailRenderFX& renderFX)
        : rootRef(&root), target(&renderFX)
    {
        if (live().empty()) gameswf::register_fscommand_callback(&FsCommandRegistration::handler);
        live().push_back(this);
    }
    ~FsCommandRegistration()
    {
        auto& all = live();
        all.erase(std::remove(all.begin(), all.end(), this), all.end());
        if (all.empty()) gameswf::register_fscommand_callback(nullptr);
    }
    FsCommandRegistration(const FsCommandRegistration&) = delete;
    FsCommandRegistration& operator=(const FsCommandRegistration&) = delete;

  private:
    static std::vector<FsCommandRegistration*>& live()
    {
        static std::vector<FsCommandRegistration*> registrations;
        return registrations;
    }
    static void handler(gameswf::character* movie, const char* command, const char* arguments)
    {
        for (auto* self : live())
            if (self->rootRef->get_ptr() && movie == (*self->rootRef)->get_root_movie()) {
                self->target->fsCommand(command, arguments);
                return;
            }
        throw std::logic_error(std::string("fscommand_callback_handler 0x3ed9a9: \"") + (command ? command : "") +
                               "\" from a movie whose root has no RenderFX (the original reads through an expired "
                               "root).");
    }
    const gameswf::gc_ptr<gameswf::root>* rootRef = nullptr;
    RetailRenderFX* target = nullptr;
};

// RenderFX's listener (RenderFX +0xc8: MenuFX, on the main menu and in game), MenuManager's endpoints
// (RetailMenuHost) and the MenuFX layer's GameSWF endpoints (RetailMenuFXHost, OG-285a). RenderFX's GameSWF
// endpoints are the K43 RetailMenuRenderFXHost over this root.
struct MenuRuntime::Runtime final : RetailFxEventListener, RetailMenuHost, RetailMenuFXHost {
    std::vector<unsigned char> bytes;
    MenuRaster renderer;
    gameswf::player player;
    gameswf::gc_ptr<gameswf::root> root;
    RetailMenuRenderFXHost fxHost{[this] { return root.get_ptr(); }, *this};
    RetailRenderFX renderFX{fxHost};
    FsCommandRegistration fsCommandRegistration{root, renderFX}; // OG-481: RenderFX::Initialize's fscommand callback
    RetailMenuManager menuManager{*static_cast<RetailMenuHost*>(this)};
    // MenuManager +0xbc MyMenuFX's state stack and MenuManager +0x1a4 widgets (MenuManager::setup
    // 0x2e574d, run by the constructor).
    RetailMenuFX menuFX{renderFX, fxHost, *static_cast<RetailMenuFXHost*>(this), menuManager};
    MenuKeyNavigation keys{menuFX}; // OG-705
    const bool* gameLoadedWord = nullptr;   // GSLoading::s_bGameLoaded (bindGameLoaded)
    bool pointerSeen = false; // OG-705: a mouse button since the last navigate
    RetailMenuInGameHost* inGameHost = nullptr; // OG-478 bindInGame: the world's Menus::Map callees
    // OG-398: Application +0x44 StringManager, borrowed (RetailApplication::strings): MenuManager's getString and
    // Widgets::Language's loadPack / switchPack run on the application's one StringManager.
    RetailStringManager& strings;
    // The Windows checkpoint (OpenGangstar.sav) answers the main menu's FileStream::Exist(SaveGame::
    // GetDefaultFilename()) (saveGameExists below) by its existence (OG-474): the port's Continue resumes it.
    // On the world session (--retail-session) Gangstar2.sav answers it, as in the original (OG-183 review).
    bool canContinue = false;
    // OG-398: StateMachine::switchState<GSLoading> 0x2e7479 (Menus::MainMenu::Notify / Update) and
    // Application::Quit 0x2d4cd0 + nativeExit 0x2d18c5 (Menus::MainMenu::Update): the application's state machine
    // and Win32 message loop are vulkan.cpp's, which take the requests (takeContinueRequest / takeNewGameRequest /
    // takeExitRequest). Continue or New Game is Menus::MainMenu +0x68 (GameContinue 0x2e738d) at the switch.
    bool loadRequested = false, exitRequested = false;
    bool inGame = false;   // enterGame: GSMainMenu::dtor 0x2e2fc9 ran
    // ProcessKeyEvent type 1's posted btnBack touch (navigate): released at the next advance.
    bool backTouchHeld = false;
    std::optional<RetailAchievementState> achievements;
    ResourceFileSystem& assets;
    // OG-679: SoundManager::getInstance 0x2d40cd, the application's one (the constructor's argument), or without one
    // (tests) a RetailAudio of this runtime's own.
    const std::unique_ptr<RetailAudio> ownSound;
    RetailAudio& menuSound;
    RetailAudio* soundManager = nullptr;  // OG-288 bindSoundManager: a test's SoundManager
    RetailPreferencesSource* preferencesSource = nullptr; // OG-395 bindPreferences: the application's Preferences
    RetailPreferencesTarget* preferenceTarget = nullptr;  // OG-479 bindPreferenceTarget: its stores
    std::optional<RetailFxCursor> held;   // MenuManager cursor 0 while the touch is down

    // The world session (--retail-session) loads Continue from Gangstar2.sav, the CityRender start from the Windows
    // checkpoint (MenuRuntime's constructor).
    const bool retailSession;

    Runtime(ResourceFileSystem& assets, RetailStringManager& strings, bool session, RetailAudio* applicationSound)
        : strings(strings), assets(assets), ownSound(applicationSound ? nullptr : std::make_unique<RetailAudio>(assets)),
          menuSound(applicationSound ? *applicationSound : *ownSound), retailSession(session) {}

    // OG-679: GSMainMenu::ctor's Application::startSoundThread 0x2d446c (0x2e302c): the main menu's music. Without an
    // output device the menu stays silent and says so.
    void startMusic()
    {
        if (ownSound) return;
        try {
            menuSound.startSoundThread();
        } catch (const std::runtime_error& error) {
            std::cerr << "The main menu's music does not play: " << error.what() << '\n';
        }
    }

    // GSMainMenu::ctor 0x2e2ff5 (the constructor, and MenuRuntime::enterMainMenu after a quit to the menu):
    // SaveGame::LoadAndApply(SaveGame::GetDefaultFilename()) 0x2e3014 with GSLoading::s_bGameLoaded clear restores the
    // menu achievements; the main menu's FileStream::Exist 0x34edd9 of the same name (Menus::MainMenu::GotFocus
    // 0x2e881c, run by the push that follows) answers canContinue.
    void loadSavedGame()
    {
        // OG-183 review: the world session's Continue is RetailSessionHost::loadScript -> loadGame(false) 0x33ef25,
        // whose SaveGame::LoadAndApply reads Gangstar2.sav (RetailWorldScriptGame::loadAndApplySave): the original's
        // GetDefaultFilename. OG-474: the CityRender start's Continue loads the Windows checkpoint (OpenGangstar.sav,
        // loadWindowsCheckpointGame), so FileStream::Exist answers from it: one LoadAndApply refuses (empty, or a
        // block cut short) still offers Continue, which then starts the New Game of loadGame's resetGame(false, -1).
        const char* saveName = retailSession ? retailSaveFilename : windowsCheckpointFilename;
        {
            const std::unique_ptr<IFileStream> save(assets.openSavedFile(saveName));
            canContinue = save != nullptr;
        }
        // OG-476: the achievements are GSMainMenu::ctor's LoadAndApply over that same file (loadMenuAchievementSave):
        // a checkpoint the save codec refuses (a block cut short) still applies its blocks 8 / 16 up to the short
        // read. Without an OpenGangstar.sav the CityRender menu keeps reading an imported Gangstar2.sav (port-only,
        // SAVES.md "Save and menu follow-ups (OG-476)").
        // OG-478: after a quit to the menu the AchievementManager is the live one the game left (adoptAchievements):
        // LoadAndApply runs over it with no reset, as GSMainMenu::ctor does (a quit with Mission::getState() == 4
        // saves nothing, so the game's unsaved progress stays until a later save is read over it).
        try {
            const char* file = canContinue ? saveName : retailSaveFilename;
            if (achievements) (void)applyMenuAchievementSave(assets, file, *achievements);
            else achievements = loadMenuAchievementSave(assets, file);
            if (achievements)
                std::cout << "Restored " << achievements->completedCount() << " retail achievements.\n";
        } catch (const std::runtime_error& error) {
            std::cerr << "Could not restore saved achievements. " << error.what() << '\n';
        }
    }

    // OG-640: the MenuManager part of Application::Init 0x2d5720..0x2d57c2, after MenuManager::setup and before the state
    // machine starts: Preferences::LoadAndApply(GetDefaultFilename()) 0x343a39; when it returns false (no file, an empty
    // file or a block cut short) enableAsianFont(+0x54 == 5) 0x2d57b8 and preloadGlyphs(true) 0x2d57c2.
    // Deviation: on a block ID outside -1..6 the original never returns. The port goes on as for a false return, so a
    // damaged options file does not keep the game shut. OG-647: this is the one place that reports a damaged file, of any
    // kind (the original reports nothing); RetailApplication::loadPreferences then applies the other blocks.
    void applyInitPreferences()
    {
        InitPreferences target(*this);
        const auto loaded = loadRetailPreferences(assets, target);
        if (!loaded.damage.empty())
            std::cerr << "The saved options file " << retailPreferencesFilename << " is damaged: " << loaded.damage
                      << " The game starts without the damaged part. To reset the options, delete that file from the save "
                         "folder.\n" << std::flush;
        if (loaded.applied) return;
        (void)menuManager.enableAsianFont(japanesePack());
        preloadGlyphs(true);
    }
    // Preferences::LoadAndApply's block 2 (0x343c1a..0x343c4c) on this runtime's MenuManager. The other stores of the file
    // belong to owners outside the menu runtime, which this pass leaves alone:
    //   block 2 (loadPack / switchPack)   main.cpp read the pack (readRetailLanguagePreference) and the application's
    //                                     StringManager already switched to it; --language, which the original does not
    //                                     have, replaces it. enableAsianFont therefore tests that pack, not the block.
    //   blocks 0 / 1 / 3 / 4 / 5 / 6      OG-647: RetailApplication::loadPreferences, which vulkan.cpp calls right after
    //                                     this constructor.
    struct InitPreferences final : RetailPreferencesTarget {
        explicit InitPreferences(Runtime& runtime) : runtime(runtime) {}
        void loadPack(uint32_t) override {}
        void switchPack(uint32_t) override {}
        void enableAsianFont(bool) override { (void)runtime.menuManager.enableAsianFont(runtime.japanesePack()); }
        void preloadGlyphs(bool all) override { runtime.preloadGlyphs(all); }
        void setSteeringMode(int32_t) override {}
        void setThrottleMode(int32_t) override {}
        void setScriptFlag4e(bool) override {}
        void setSfxVolume(float) override {}
        void setMusicVolume(float) override {}
        void setOrientation(int32_t) override {}
        Runtime& runtime;
    };
    bool japanesePack() const { return strings.currentPack() == 5; }

    // RenderFX::EventListener: MenuFX::OnEvent 0x3f02a9 / CanHandleEvent 0x3f0275 (the state handler of the
    // event character, RetailMenuFX).
    void onEvent(RetailFxEvent& event) override { menuFX.onEvent(event); }
    bool canHandleEvent(RetailFxEvent& event) override { return menuFX.canHandleEvent(event); }
    // OG-481: EventListener vt+0x4, MenuFX::OnFSCommand 0x3eca89 (through the +0xcc thunk 0x3eca75).
    void onFSCommand(const char* command, const char* arguments) override { menuFX.onFSCommand(command, arguments); }

    // ---- RetailMenuHost (K42, OG-229): MenuManager's callees. The touch screen and the state
    // machine are the application's (bindManagerOwners); RenderFX, the Texts fields and the SoundManager
    // fallback are this runtime's, StringManager the application's. The MenuFX state stack (MenuFX
    // +0xd0..+0xe4) and the MenuManager widgets (+0x1a4 / +0x1a8) are menuFX (OG-285a, menu_runtime_fx.h); OG-398:
    // the main menu runs on that stack too (GSMainMenu::ctor's push("MainMenu", true)).
    TouchScreenBase* touchScreen = nullptr;     // Application::GetInstance()->touchScreen (+0x2c)
    const StateMachine* stateMachine = nullptr; // MenuManager::update(StateMachine*) argument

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
    // it empty (GSMainMenu::dtor popAll(true)).
    int32_t depth() override { return menuFX.depth(); }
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
    // OG-285b: MenuManager +0xbc for the GS* menu states' MenuManager callees.
    RetailMenuFX& menuFXStack() override { return menuFX; }
    // SoundManager::playEx 0x352b69 (id, NULL, false, 1.0f, 0, true, 1.0f, NULL) inside the
    // SoundManager +0x8c bracket (0x2e5198 / 0x2e51b0, push 0x2e652c / 0x2e654a, pop 0x2e63e6 / 0x2e63fe).
    // OG-679: on the application's SoundManager (sound()).
    void playSound(int32_t id) override
    {
        if (id < 0) throw std::out_of_range("RetailMenuHost::playSound: negative retail sound id.");
        auto& audio = sound();
        audio.setUnknown140(true);
        try {
            audio.play(static_cast<unsigned>(id), false, 1.0f, 1.0f);
        } catch (...) {
            audio.setUnknown140(false);
            throw;
        }
        audio.setUnknown140(false);
    }
    // OG-392: SoundManager::setSfxVolume 0x352bbd / setMusicVolume 0x352d29 (Widgets::Volumes::OnEvent 0x2eff19) on
    // the same SoundManager as playSound.
    void setSfxVolume(float volume) override { sound().setSfxVolume(volume); }
    void setMusicVolume(float volume) override { sound().setMusicVolume(volume); }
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
    RetailAudio& sound() { return soundManager ? *soundManager : menuSound; }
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
        menuFX.pushMenu(name);
    }
    void switchState(const char* name) override
    {
        menuFX.switchMenu(name);
    }
    void popState() override { menuFX.popMenu(); }
    // MenuFX::GetCurrentState 0x3ecaa9 +0x8 (NULL with an empty stack: the original reads through it).
    std::string currentStateName() override
    {
        const auto* state = menuFX.getCurrentState();
        if (!state)
            throw std::logic_error("RetailMenuHost::currentStateName: MenuFX::GetCurrentState 0x3ecaa9 is NULL "
                                   "(empty state stack) and the original reads its +0x8 name.");
        return state->name;
    }
    // MenuFX::GetCurrentState 0x3ecaa9 -> State vt+0x30 (MenuState::UpdateLocalization 0x2e7cfd).
    void refreshCurrentState() override
    {
        auto* state = menuFX.getCurrentState();
        if (!state)
            throw std::logic_error("RetailMenuHost::refreshCurrentState: MenuFX::GetCurrentState 0x3ecaa9 is NULL "
                                   "(empty state stack) and the original calls its vt+0x30.");
        state->updateLocalization();
    }
    // OG-285: RenderFX::Find 0x3edf1d (RetailRenderFX::find).
    RetailFxRef findText(const char* path) override { return renderFX.find(path); }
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
    RetailFxRef find(const char* path) override { return renderFX.find(path); } // RenderFX::Find 0x3edf1d
    RetailFxRef parent(RetailFxRef character) override { return fxHost.parent(character); } // character +0x84
    bool visible(RetailFxRef character) override { return fx(character)->get_visible(); }       // vt+0x148
    void setVisible(RetailFxRef character, bool shown) override { fx(character)->set_visible(shown); } // vt+0x144
    bool isEditText(RetailFxRef character) override { return fxHost.isEditText(character); } // vt+0x8 is(0x1e)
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
    // OG-692: on the main menu there is no world to bind it and the word is clear: it starts at 0 (.bss), and
    // GS3DStuff::unload 0x2de919 clears it (0x2deaba) before GSMainMenu::ctor.
    bool gameLoaded() override
    {
        if (!gameLoadedWord && !inGame) return false;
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

    // ---- OG-398: the application callees of Menus::MainMenu, Menus::Map::Notify and Widgets::Language.
    // FileStream::Exist(SaveGame::GetDefaultFilename 0x343f65) 0x34edd9: the port's Continue resumes the Windows
    // checkpoint (OpenGangstar.sav), not Gangstar2.sav, so its presence is the answer (SAVES.md). The world
    // session's Continue reads Gangstar2.sav, so there that file's presence is the answer (the constructor).
    bool saveGameExists() override { return canContinue; }
    // OG-478: the Menus::Map callees outside the menu, on the world bound with MenuRuntime::bindInGame.
    RetailMenuInGameHost& inGameOwner(const char* read)
    {
        if (!inGameHost)
            throw RetailMenuError(std::string("RetailMenuHost::") + read + " has no in-game owner: no world is bound "
                                  "with MenuRuntime::bindInGame.");
        return *inGameHost;
    }
    int32_t missionState() override { return inGameOwner("missionState").missionState(); }
    int32_t lastObjectiveText() override { return inGameOwner("lastObjectiveText").lastObjectiveText(); }
    // OG-401: the Menus::Achievement::Update 0x2e7659 reads: the bound world's.
    bool scriptInCinematic() override { return inGameOwner("scriptInCinematic").scriptInCinematic(); }
    bool hudMessageDisplayed() override { return inGameOwner("hudMessageDisplayed").hudMessageDisplayed(); }
    void initMap() override { inGameOwner("initMap").initMap(); }
    void updateMap() override { inGameOwner("updateMap").updateMap(); }
    void updateMarkers() override { inGameOwner("updateMarkers").updateMarkers(); }
    void cleanupMap() override { inGameOwner("cleanupMap").cleanupMap(); }
    void quitToMainMenu() override { inGameOwner("quitToMainMenu").quitToMainMenu(); }
    // OG-479: the pause-menu submenu callees. The service missions, the mission start and the cheats are the bound
    // world's; the achievements are the world's while one is bound (its K13 AchievementManager), else the menu's
    // (achievementManager); the controls and "Show Tutorials" are the application's Preferences source / target.
    std::vector<uint32_t> availableMissionScripts() override
    {
        return inGameOwner("availableMissionScripts").availableMissionScripts();
    }
    std::optional<RetailMenuMissionRecord> scriptMission(uint32_t script) override
    {
        return inGameOwner("scriptMission").scriptMission(script);
    }
    void startMissionScript(uint32_t script) override { inGameOwner("startMissionScript").startMissionScript(script); }
    void finishReviveAnims() override { inGameOwner("finishReviveAnims").finishReviveAnims(); }
    bool playerDamageDisabled() override { return inGameOwner("playerDamageDisabled").playerDamageDisabled(); }
    void setPlayerDamageDisabled(bool v) override { inGameOwner("setPlayerDamageDisabled").setPlayerDamageDisabled(v); }
    bool ammoUnlimited() override { return inGameOwner("ammoUnlimited").ammoUnlimited(); }
    void setAmmoUnlimited(bool v) override { inGameOwner("setAmmoUnlimited").setAmmoUnlimited(v); }
    bool richAsCroesus() override { return inGameOwner("richAsCroesus").richAsCroesus(); }
    void setRichAsCroesus(bool v) override { inGameOwner("setRichAsCroesus").setRichAsCroesus(v); }
    void unlockAllWeapons() override { inGameOwner("unlockAllWeapons").unlockAllWeapons(); }
    void lockAllWeapons() override { inGameOwner("lockAllWeapons").lockAllWeapons(); }
    void reachRunningCommand(int32_t c) override { inGameOwner("reachRunningCommand").reachRunningCommand(c); }
    void rewindRunningScripts() override { inGameOwner("rewindRunningScripts").rewindRunningScripts(); }
    void resetGame(bool keep, int32_t chapter) override { inGameOwner("resetGame").resetGame(keep, chapter); }
    // OG-481: launchTwitter 0x2d2715: nativeOpenBrowser 0x2d1869 (JNI NewStringUTF of the URL 0x413498,
    // CallStaticVoidMethod, DeleteLocalRef) through the bound browser owner (MenuRuntime::bindBrowser).
    std::function<void(const char*)> browser;
    void launchTwitter() override
    {
        if (!browser)
            throw RetailMenuError("launchTwitter 0x2d2715: nativeOpenBrowser 0x2d1869 (the Android browser intent) has "
                                  "no owner on this host: only the interactive application binds one "
                                  "(MenuRuntime::bindBrowser); smokes and tests never open a browser.");
        browser(MenuRuntime::twitterUrl);
    }
    // OG-705: the main menu's "More Games!" (Menus::MainMenu::Notify 0x2ea479, message 4): the same browser owner. Without
    // it the button ended the program.
    void openBrowser(const char* url) override
    {
        if (!browser) return RetailMenuHost::openBrowser(url);
        browser(url);
    }
    // OG-481: Menus::ServiceCorruption's WantedLevelManager and PlayerTest cash: the bound world's.
    int32_t wantedLevel() override { return inGameOwner("wantedLevel").wantedLevel(); }
    void setWantedLevel(int32_t level) override { inGameOwner("setWantedLevel").setWantedLevel(level); }
    void processWantedLevel() override { inGameOwner("processWantedLevel").processWantedLevel(); }
    int32_t playerCash() override { return inGameOwner("playerCash").playerCash(); }
    void subPlayerCash(int32_t amount) override { inGameOwner("subPlayerCash").subPlayerCash(amount); }
    // OG-483: the shop callees: the bound world's.
    int32_t weaponLimitedTo() override { return inGameOwner("weaponLimitedTo").weaponLimitedTo(); }
    int32_t playerContext() override { return inGameOwner("playerContext").playerContext(); }
    int32_t playerArmor() override { return inGameOwner("playerArmor").playerArmor(); }
    void setPlayerArmor(int32_t value) override { inGameOwner("setPlayerArmor").setPlayerArmor(value); }
    int32_t playerHealth() override { return inGameOwner("playerHealth").playerHealth(); }
    int32_t playerMaxHealth() override { return inGameOwner("playerMaxHealth").playerMaxHealth(); }
    void setPlayerHealth(int32_t value) override { inGameOwner("setPlayerHealth").setPlayerHealth(value); }
    void unlockAndSwitchWeapon(int32_t index) override
    {
        inGameOwner("unlockAndSwitchWeapon").unlockAndSwitchWeapon(index);
    }
    void rentVehicle(int32_t metatype) override { inGameOwner("rentVehicle").rentVehicle(metatype); }
    void popApplicationState() override { inGameOwner("popApplicationState").popApplicationState(); }
    RetailAchievementState& menuAchievements()
    {
        if (!achievements) {
            achievements.emplace(readRetailAchievements(assets));
            achievements->setGameLoaded(false); // the front end: GSLoading::s_bGameLoaded clear
        }
        return *achievements;
    }
    int32_t achievementCount() override
    {
        if (inGameHost) return inGameHost->achievementCount();
        const auto count = menuAchievements().achievementCount();
        if (count > 0x7fffffffu) throw std::length_error("AchievementManager::s_achievementCount exceeds an int.");
        return static_cast<int32_t>(count);
    }
    RetailMenuAchievement achievement(int32_t id) override
    {
        if (inGameHost) return inGameHost->achievement(id);
        return retailMenuAchievement(menuAchievements(), id);
    }
    // OG-481: AchievementManager::s_statCount 0x4bb3e4 / getStatFromID 0x344dc9: the world's while one is bound, else
    // the front end's AchievementManager.
    int32_t statCount() override
    {
        if (inGameHost) return inGameHost->statCount();
        return retailMenuStatCount(menuAchievements());
    }
    RetailMenuStat stat(int32_t id) override
    {
        if (inGameHost) return inGameHost->stat(id);
        return retailMenuStat(menuAchievements(), id);
    }
    RetailPreferencesSource& preferenceSource(const char* read)
    {
        if (!preferencesSource)
            throw RetailMenuError(std::string("RetailMenuHost::") + read + ": the application's Preferences source is "
                                  "not bound (MenuRuntime::bindPreferences).");
        return *preferencesSource;
    }
    RetailPreferencesTarget& preferencesTarget(const char* store)
    {
        if (!preferenceTarget)
            throw RetailMenuError(std::string("RetailMenuHost::") + store + ": the application's Preferences target is "
                                  "not bound (MenuRuntime::bindPreferenceTarget).");
        return *preferenceTarget;
    }
    int32_t steeringMode() override { return preferenceSource("steeringMode").steeringMode(); }   // CHudManager +0x18
    int32_t throttleMode() override { return preferenceSource("throttleMode").throttleMode(); }   // CHudManager +0x1c
    void setSteeringMode(int32_t mode) override { preferencesTarget("setSteeringMode").setSteeringMode(mode); }
    void setThrottleMode(int32_t mode) override { preferencesTarget("setThrottleMode").setThrottleMode(mode); }
    bool showTutorials() override { return preferenceSource("showTutorials").scriptFlag4e() != 0; } // ScriptManager +0x4e
    void setShowTutorials(bool value) override { preferencesTarget("setShowTutorials").setScriptFlag4e(value); }
    // StateMachine::switchState<GSLoading> 0x2e7479: the request vulkan.cpp's application loop takes (the
    // switch happens there, outside MenuManager::update, as the original's deferred switchState does).
    void switchToLoading() override { loadRequested = true; }
    // Application::Quit 0x2d4cd0 / nativeExit 0x2d18c5: the request vulkan.cpp's loop takes (PostQuitMessage,
    // then the quit sequence).
    void quitApplication() override { exitRequested = true; }
    // Application +0x44 StringManager +0x4 / loadPack 0x34bb9d / switchPack 0x34b315 (the results are not read).
    int32_t currentPack() override { return strings.currentPack(); }
    void loadPack(int32_t pack) override
    {
        if (pack < 0) throw std::out_of_range("StringManager::loadPack 0x34bb9d: negative pack.");
        (void)strings.loadPack(static_cast<unsigned>(pack));
    }
    void switchPack(int32_t pack) override
    {
        if (pack < 0) throw std::out_of_range("StringManager::switchPack 0x34b315: negative pack.");
        (void)strings.switchPack(static_cast<unsigned>(pack));
    }
    // Menus::MainMenu +0x68 (GameContinue 0x2e738d) of the registered "MainMenu" state.
    bool gameContinue()
    {
        const auto* state = menuFX.getState("MainMenu");
        if (!state) throw std::logic_error("MenuRuntime: MenuManager::getState(\"MainMenu\") is NULL.");
        return state->byte(0x68) != 0;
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
                         RetailStringManager& strings, bool retailSession, RetailAudio* applicationSound)
    : runtime(std::make_unique<Runtime>(assets, strings, retailSession, applicationSound))
{
    runtime->loadSavedGame();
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
    // OG-285: RenderFX::Load 0x3edeac: SetContext(root +0x10); RenderFX::Find searches the context first.
    runtime->renderFX.context = runtime->fxHost.rootMovie();
    // The retail host selects a widget before drawing. The SWF itself places all screens together.
    // Texts (the MenuManager text fields) is not a widget and stays.
    for (int i = 0; auto* widget = movie->get_character(i); ++i) {
        if (std::strcmp(widget->get_name().c_str(), "Texts") != 0) widget->set_visible(false);
    }
    // MenuManager::setup 0x2e5904..0x2e5dc8: the 32 widgets (each MenuWidget constructor hides its
    // character; Widgets::MainMenu also hides widgetMainMenu.btnTwitter and .DoubleOption) and the 23
    // MenuFX::RegisterState(state, "dummy") calls.
    runtime->menuFX.setup();
    // MenuManager::setup 0x2e5dcd: setText(slot, -1, 0) for every text slot (hiding the Texts
    // fields), then hideDialogArrow 0x2e41a9 (RenderFX::SetVisible("dialogArrow", false)).
    for (int32_t slot = 0; slot < retailMenuTextSlots; ++slot) runtime->menuManager.setText(slot, -1, nullptr);
    if (const auto arrow = runtime->findText("dialogArrow")) fx(arrow)->set_visible(false);
    // MenuFX::MenuFX 0x3ed159 enables every controller; MenuManager::setup 0x2e58e5 sets input
    // behaviour 4 (hit-test the root movie).
    for (auto& controller : runtime->renderFX.controllers) controller.enabled = true;
    runtime->renderFX.inputBehavior = 4;
    // OG-640: Application::Init 0x2d5720..0x2d57c2, before any menu state is pushed: preloadGlyphs empties every edit text.
    runtime->applyInitPreferences();
    // OG-398: GSMainMenu::ctor 0x2e2ff5: MenuManager::push("MainMenu" 0x413c7c, true) 0x2e64bd (Menus::MainMenu's
    // GotFocus 0x2e87f5 sets the four buttons; Continue is enabled when saveGameExists).
    runtime->menuManager.push("MainMenu", true);
    runtime->startMusic();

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
    // OG-476: GSMainMenu::update 0x2e2fa9 (the main menu's application state, before Application::_Update's
    // MenuManager::update): MenuManager::enableAnims(true) 0x2e3f79 unless areAnimsEnabled 0x2e3f85 (Menus::Map::Update's
    // quit cleared it).
    if (!runtime->inGame && !runtime->menuManager.animsEnabled) runtime->menuManager.animsEnabled = true;
    runtime->menuFX.update(static_cast<int32_t>(milliseconds), false);
    if (runtime->backTouchHeld) {
        // ProcessKeyEvent type 1's posted touch ends with the next update (navigate).
        runtime->backTouchHeld = false;
        pointer(backTouchX, backTouchY, false);
    }
    // GSMainMenu::ctor's startSoundThread: on the main menu the SoundManager streams here; in the game its players are
    // the running world's to update.
    if (!runtime->inGame && !runtime->soundManager) runtime->menuSound.update();
}

void MenuRuntime::pointer(int x, int y, bool down, bool keyTouch)
{
    if (runtime->inGame) return;
    if (down && !keyTouch) runtime->pointerSeen = true;
    const bool release = !down && runtime->held;
    if (!down && !release) return;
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

MenuKeyNavigation& MenuRuntime::keys() { return runtime->keys; }

void MenuRuntime::navigate(const MenuNavigation& navigation, double milliseconds)
{
    if (runtime->inGame) return;
    if (navigation.back && !runtime->held) {
        // Application::appKeyReleased (the Android back key) -> ProcessKeyEvent type 1: with MenuManager::getDepth
        // above 1 it posts a touch at btnBack (20, 313), released by the next advance. At the root
        // (depth 1, Menus::MainMenu) ProcessKeyEvent type 4 runs Menus::MainMenu::SetPause 0x2e7395, whose Update
        // calls nativeNotifyPause 0x2d1835 (Android: the activity goes to the background); Windows has no such
        // activity, so the root back key is not posted (MENUS.md). A question has no btnBack (OG-705).
        if (runtime->keys.takesBack()) {
            runtime->keys.back();
        } else if (runtime->menuFX.depth() > 1) {
            pointer(backTouchX, backTouchY, true, true);
            runtime->backTouchHeld = true;
        }
    }
    MenuKeyNavigation::Frame frame;
    frame.elapsedMs = milliseconds;
    frame.wait = runtime->held && !runtime->keys.fingerDown();
    frame.pointer = std::exchange(runtime->pointerSeen, false);
    for (const auto& finger : runtime->keys.step(frame))
        if (finger.id == 0) pointer(finger.x, finger.y, finger.kind != MenuKeyNavigation::Finger::up, true);
}

bool MenuRuntime::takeNewGameRequest()
{
    if (!runtime->loadRequested || runtime->gameContinue()) return false;
    runtime->loadRequested = false;
    return true;
}

bool MenuRuntime::takeContinueRequest()
{
    if (!runtime->loadRequested || !runtime->gameContinue()) return false;
    runtime->loadRequested = false;
    return true;
}

bool MenuRuntime::canContinue() const
{
    return runtime->canContinue;
}

bool MenuRuntime::takeExitRequest()
{
    return std::exchange(runtime->exitRequested, false);
}

namespace {
// OG-705: three pixels in the green of the menu's money text between two black ones, which stands out from every button.
// Its pixels are those of a 480 high picture, larger ones on a larger window.
void drawFocusFrame(SessionUiDraws& draws, const MenuKeyNavigation& keys)
{
    const auto area = keys.frame();
    if (!area) return;
    auto frame = *area; // on the device screen, which the picture may be larger than
    for (size_t side = 0; side < frame.size(); ++side)
        frame[side] *= side % 2 ? static_cast<float>(draws.height()) / static_cast<float>(screenHeight)
                                : static_cast<float>(draws.width()) / static_cast<float>(screenWidth);
    const int step = std::max(1, static_cast<int>(std::lround(draws.height() / 480.0)));
    const int left = static_cast<int>(frame[0]), top = static_cast<int>(frame[1]);
    const int right = static_cast<int>(frame[2]) + 1, bottom = static_cast<int>(frame[3]) + 1;
    for (int ring = 0; ring < 5; ++ring) {
        // From three pixels outside the button to one inside it.
        const int out = (3 - ring) * step;
        const int l = left - out, t = top - out, r = right + out, b = bottom + out;
        if (r - l < 2 * step || b - t < 2 * step) continue;
        const uint32_t color = ring == 0 || ring == 4 ? 0xff000000u : 0xffc0ff00u;
        draws.fillRectangle(l, t, r, t + step, color);
        draws.fillRectangle(l, b - step, r, b, color);
        draws.fillRectangle(l, t + step, l + step, b - step, color);
        draws.fillRectangle(r - step, t + step, r, b - step, color);
    }
}
}

void MenuRuntime::record(SessionUiDraws& draws)
{
    runtime->renderer.record(*runtime->root.get_ptr(), draws);
    drawFocusFrame(draws, runtime->keys);
}

Image MenuRuntime::draw(const Image& background)
{
    SessionUiDraws draws;
    draws.begin(background.width, background.height, std::nullopt);
    record(draws);
    auto image = background;
    sessionUiRasterize(draws, image);
    return image;
}

bool MenuRuntime::hasPendingRequest() const
{
    return runtime->loadRequested || runtime->exitRequested;
}

std::string MenuRuntime::focusName() const
{
    const RetailFxRef focus = runtime->renderFX.controllers[0].focus;
    return focus ? fx(focus)->get_name().c_str() : "";
}

std::optional<std::pair<int, int>> MenuRuntime::centreOf(const char* name) const
{
    // OG-398: MenuFX's states take the "dummy" context (MenuManager::setup's RegisterState), and MenuManager::setup's
    // input behaviour 4 hit-tests the root movie: the first shown character of that name (it and every parent
    // visible) under the root.
    std::vector<gameswf::character*> all;
    gameswf::gameloft_find_characters(runtime->root->get_root_movie(), name, 1, all);
    gameswf::character* found = nullptr;
    for (auto* ch : all) {
        if (std::strcmp(ch->get_name().c_str(), name) != 0) continue;
        bool shown = true;
        for (auto* at = ch; at && shown; at = at->get_parent()) shown = at->get_visible();
        if (shown) {
            found = ch;
            break;
        }
    }
    if (!found) return std::nullopt;
    const auto bounds = screenBounds(*found);
    // OG-508: the stage point on the display viewport (the device screen the touch points are in): the stage's
    // frame rectangle stretched over the viewport, as root::display and RenderFX::UpdateCursor map it.
    const auto& root = *runtime->root.get_ptr();
    const auto& stage = root.m_def->m_frame_size;
    const float stageWidth = stage.m_x_max - stage.m_x_min, stageHeight = stage.m_y_max - stage.m_y_min;
    if (stageWidth <= 0 || stageHeight <= 0) throw std::logic_error("MenuRuntime::centreOf: the menu stage is empty.");
    if (root.m_viewport_width * 20 == stageWidth && root.m_viewport_height * 20 == stageHeight && !root.m_viewport_x0 &&
        !root.m_viewport_y0) // the viewport is the stage (OPENGANGSTAR_OG508_LEGACY_480's 480 x 320)
        return std::pair{static_cast<int>((bounds.m_x_min + bounds.m_x_max) / 40),
                         static_cast<int>((bounds.m_y_min + bounds.m_y_max) / 40)};
    const float x = ((bounds.m_x_min + bounds.m_x_max) / 2 - stage.m_x_min) / stageWidth;
    const float y = ((bounds.m_y_min + bounds.m_y_max) / 2 - stage.m_y_min) / stageHeight;
    return std::pair{static_cast<int>(root.m_viewport_x0 + x * root.m_viewport_width),
                     static_cast<int>(root.m_viewport_y0 + y * root.m_viewport_height)};
}

void MenuRuntime::enterGame()
{
    // OG-398: GSMainMenu::dtor 0x2e2fc9: MenuManager::popAll(true) 0x2e6461 (each state's silent hide), then
    // stopSoundThread. The Texts clip keeps the MenuManager text fields.
    runtime->menuManager.popAll(true);
    MenuKeyNavigation::Frame over; // OG-705: whatever was pressed was for the main menu
    over.active = false;
    (void)runtime->keys.step(over);
    runtime->keys.releaseAll();
    runtime->pointerSeen = false;
    runtime->inGame = true;
    runtime->held.reset();
    runtime->backTouchHeld = false;
    // OG-679: Application::stopSoundThread 0x2d4440 (0x2e2fd2): every sound of the menu ends here, the button's too.
    if (!runtime->ownSound) runtime->menuSound.stopSoundThread();
}

void MenuRuntime::enterMainMenu()
{
    // OG-476: StateMachine::switchState<GSMainMenu> 0x2e3771 (Menus::Map::Update's quit to the menu, 0x2ebc36) runs
    // GSMainMenu::ctor 0x2e2ff5: TouchScreenBase::clear 0x34c399 of Application +0x2c (0x2e3000, the caller's
    // touch screen), SaveGame::LoadAndApply(SaveGame::GetDefaultFilename()) 0x2e3014 with the game unloaded
    // (loadSavedGame: the menu achievements, and the FileStream::Exist answer the push reads), MenuManager::push(
    // "MainMenu", true) 0x2e3026 (Menus::MainMenu::GotFocus 0x2e87f5) and Application::startSoundThread 0x2e302c
    // (startMusic; the SoundManager streams again in advance). A test's SoundManager binding must have ended.
    if (!runtime->inGame)
        throw std::logic_error("MenuRuntime::enterMainMenu: GSMainMenu::ctor 0x2e2ff5 runs after a quit to the menu; "
                               "the main menu is already shown.");
    if (runtime->soundManager)
        throw std::logic_error("MenuRuntime::enterMainMenu: the world's SoundManager is still bound "
                               "(ApplicationWorld::quit unbinds it before the main menu returns).");
    if (runtime->menuFX.depth() != 0)
        throw std::logic_error("MenuRuntime::enterMainMenu: Menus::Map::Update's MenuManager::popAll(false) 0x2e6461 "
                               "leaves the MenuFX stack empty before GSMainMenu::ctor.");
    runtime->loadSavedGame();
    runtime->inGame = false;
    runtime->keys.releaseAll();
    runtime->loadRequested = false;
    runtime->held.reset();
    runtime->backTouchHeld = false;
    runtime->menuManager.push("MainMenu", true);
    runtime->startMusic();
}

void MenuRuntime::setText(const RetailHudText& text, int32_t* height)
{
    if (text.byId) runtime->menuManager.setText(text.slot, text.id, height);
    else runtime->menuManager.setText(text.slot, text.text ? text.text->c_str() : nullptr, height);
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
    SessionUiDraws draws;
    draws.begin(screenWidth, screenHeight, std::nullopt);
    record(draws);
    return sessionUiRasterizeLayer(draws);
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

void MenuRuntime::bindInGame(RetailMenuInGameHost* inGame)
{
    runtime->inGameHost = inGame;
}

void MenuRuntime::adoptAchievements(const RetailAchievementState& live)
{
    // GS3DStuff::unload 0x2de919 has set GSLoading::s_bGameLoaded clear (0x2deaba) before GSMainMenu::ctor.
    runtime->achievements = live.detached(false);
}

const RetailAchievementState* MenuRuntime::achievements() const
{
    return runtime->achievements ? &*runtime->achievements : nullptr;
}

const RetailAchievementState& MenuRuntime::achievementManager()
{
    return runtime->menuAchievements();
}

void MenuRuntime::bindSoundManager(RetailAudio* soundManager)
{
    runtime->soundManager = soundManager;
}

RetailAudio& MenuRuntime::soundManager()
{
    return runtime->sound();
}

void MenuRuntime::bindBrowser(std::function<void(const char* url)> open)
{
    runtime->browser = std::move(open);
}

void MenuRuntime::bindPreferences(RetailPreferencesSource* preferences)
{
    runtime->preferencesSource = preferences;
}

void MenuRuntime::bindPreferenceTarget(RetailPreferencesTarget* target)
{
    runtime->preferenceTarget = target;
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
