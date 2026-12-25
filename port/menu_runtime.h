#pragma once

#include "texture.h"
#include "retail_text.h"

#include <functional>
#include <memory>
#include <map>
#include <cstdint>
#include <optional>
#include <string>

class SessionUiDraws;
class ResourceFileSystem;
class RetailAudio;
class RetailMaterialRenderer;
class RetailMaterialRendererRegistry;
struct MenuNavigation;
class MenuKeyNavigation;
struct RetailHudText;
class RetailMenuHost;
class RetailMenuInGameHost;
class RetailAchievementState;
class RetailMenuManager;
class RetailPreferencesSource;
class RetailPreferencesTarget;
class StateMachine;
class TouchScreenBase;

// The GameSWF menu runtime over newmenu.swf (MENUS.md). Input goes through the original RenderFX
// (retail_menu.h: UpdateCursor, UpdateInput, Update) over the patched fork (gameswf_ext.h); the
// MenuManager texts (setText) and the edit_text layout are the original's. MenuManager::setup's
// widgets and registered MenuFX states are the original's (menu_runtime_fx.h). OG-398: the main menu is
// the original's too: the constructor runs GSMainMenu::ctor 0x2e2ff5's push("MainMenu", true), and
// Menus::MainMenu, the options states and their widgets run on the MenuFX stack (MENUS.md).
class MenuRuntime {
public:
    // `strings` is Application +0x44 (RetailApplication::strings), borrowed: it outlives the runtime.
    // `retailSession`: the world session (--retail-session) loads Continue from Gangstar2.sav, so the main
    // menu's FileStream::Exist answer is that file's (OG-183 review); otherwise the Windows checkpoint's.
    // OG-679: `applicationSound` is the application's one SoundManager (SoundManager::getInstance 0x2d40cd), borrowed: the
    // main menu starts and stops its music there, and everything the menus play goes to it, in the game too. Without it
    // (tests) the runtime plays on an own RetailAudio, without the music.
    MenuRuntime(ResourceFileSystem& assets, const std::map<uint16_t, std::string>& exports,
                RetailStringManager& strings, bool retailSession = false, RetailAudio* applicationSound = nullptr);
    ~MenuRuntime();
    void advance(double milliseconds);
    // A touch (MenuManager::update's cursor 0): down while pressed. Moves without a press are not
    // touches and are ignored.
    // OG-705: `keyTouch`: the touch of an Android key, which does not take the focus from the keys.
    void pointer(int x, int y, bool down, bool keyTouch = false);
    // One frame of the main menu's keys (keys()), before advance. The back key is ProcessKeyEvent's btnBack touch above
    // the root state (menu_runtime.cpp), or No in a question.
    void navigate(const MenuNavigation& navigation, double milliseconds = 1000.0 / 30);
    // StateMachine::switchState<GSLoading> 0x2e7479 requested by Menus::MainMenu (Notify / Update), split by
    // its +0x68 GameContinue byte: Continue (1) or New Game (0). Each take clears the request.
    bool takeNewGameRequest();
    bool takeContinueRequest();
    // Menus::MainMenu::GotFocus's FileStream::Exist answer: the Windows checkpoint exists (the CityRender
    // start), or Gangstar2.sav exists (the world session).
    bool canContinue() const;
    // Application::Quit 0x2d4cd0 / nativeExit 0x2d18c5 requested by Menus::MainMenu::Update.
    bool takeExitRequest();
    // The movie and the frame round the button that the keys are on, over the list's picture (OG-752).
    void record(SessionUiDraws& draws);
    // The same on the CPU, over `background`, for the tests and smokes.
    Image draw(const Image& background);
    // Whether a menu state left a request that the take* calls have not taken.
    bool hasPendingRequest() const;
    // The name of the character that has RenderFX controller 0's focus ("" without focus).
    std::string focusName() const;
    // The screen centre (device-screen pixels, OG-508) of a visible character found by name, for touch tests.
    std::optional<std::pair<int, int>> centreOf(const char* name) const;

    // GSMainMenu::dtor 0x2e2fc9: MenuManager::popAll(true); the texts stay live. Touches and keys then
    // reach MenuManager::update through the application's TouchScreenBase only.
    void enterGame();
    // OG-476: GSMainMenu::ctor 0x2e2ff5 after a quit to the menu (Menus::Map::Update's switchState<GSMainMenu>
    // 0x2ebc36): SaveGame::LoadAndApply with the game unloaded (the menu achievements and the Continue answer), then
    // MenuManager::push("MainMenu", true). Throws unless enterGame ran and the world's bindings have ended.
    void enterMainMenu();
    // MenuManager::setText(eText, int, int*) 0x2e564d / setText(eText, const char*, int*) 0x2e51fd. OG-539: `height`
    // is their int* (the Dialog command's layout, 0x33ad44).
    void setText(const RetailHudText& text, int32_t* height = nullptr);
    // MenuManager::showDialogArrow 0x2e41cd / hideDialogArrow 0x2e41a9: both are
    // RenderFX::SetVisible("dialogArrow", visible) on the newmenu.swf widget.
    void setDialogArrow(bool visible);
    bool dialogArrowVisible() const;
    bool textVisible(int32_t slot) const;
    int textGlyphs(int32_t slot) const;  // glyphs the original layout produced in the slot's field
    // OG-705: this menu by keyboard and gamepad. The owner gives it the keys and, in the game, puts its fingers on the
    // touch screen; navigate does the latter on the main menu. record, draw and drawTexts paint its frame.
    MenuKeyNavigation& keys();
    // The in-game texts over a transparent layer the size of the device screen (OG-508).
    Image drawTexts();

    // MenuManager's host (K42, OG-229): RetailMenuHost over this runtime and the owners
    // MenuManager::update 0x2e4e7d reads outside the menu. Without bindManagerOwners, the touch
    // endpoints (Application::GetInstance()->touchScreen +0x2c, the original TouchScreenBase) and
    // timeStamp (the StateMachine argument, StateMachine::getTimeStamp 0x2d6195) throw.
    void bindManagerOwners(TouchScreenBase& touchScreen, const StateMachine& machine);
    // GSLoading::s_bGameLoaded 0x4b6eec (GSLoading::isGameLoaded 0x2e2b19), which
    // Menus::OptionGameSettings::Refresh 0x2e7989 reads. Unbound, that read is clear on the main menu (OG-692) and throws
    // in the game. The word outlives the runtime.
    void bindGameLoaded(const bool& gameLoaded);
    void bindGameLoaded(const bool&& gameLoaded) = delete;
    // OG-288: the word's owner (the world session's loader) ends before the runtime.
    void unbindGameLoaded();
    // OG-478: the world's owners of the Menus::Map callees outside the menu (Mission::getState / getLastObjectiveText,
    // MenuManager::initMap / updateMap / updateMarkers / cleanupMap over the HUD's Map and TargetMarker, and the quit
    // to the main menu of Map::Update); nullptr unbinds. Unbound, those RetailMenuHost reads throw. The owner outlives
    // the binding.
    void bindInGame(RetailMenuInGameHost* inGame);
    // OG-478: the application-lifetime AchievementManager after a quit to the menu: the state the world leaves, read by
    // the next enterMainMenu's LoadAndApply with no reset (GSMainMenu::ctor 0x2e3014).
    void adoptAchievements(const RetailAchievementState& live);
    // The menu's AchievementManager (nullptr until a save or a quit provides one).
    const RetailAchievementState* achievements() const;
    // OG-479: AchievementManager::s_achievementManager as the application holds it (Application::Init builds it before
    // any save is read): the menu's state, made a fresh one over the retail catalogue (nothing completed) when no save or
    // quit provided one. The next world session keeps a copy of it (RetailWorldSessionOwners::achievements).
    const RetailAchievementState& achievementManager();
    // OG-288: another SoundManager for MenuManager's SoundManager::playEx (RetailMenuHost::playSound) while one is bound;
    // nullptr unbinds. OG-679: only tests bind one; the application gives its SoundManager to the constructor.
    void bindSoundManager(RetailAudio* soundManager);
    // OG-398: SoundManager::getInstance as the menu reaches it: the bound one, else the constructor's (the application's Preferences source reads and writes the bus volumes through it).
    RetailAudio& soundManager();
    // OG-395: Widgets::Volumes::OnEvent 0x2eff19's save tail, Preferences::SampleAndSave 0x3438e5 of
    // Preferences::GetDefaultFilename 0x343785, on the application's one Preferences source
    // (RetailApplication::preferences) into this runtime's ResourceFileSystem save directory; nullptr unbinds.
    // Unbound, RetailMenuHost::sampleAndSavePreferences keeps its explicit throw. The source outlives the binding.
    void bindPreferences(RetailPreferencesSource* preferences);
    // OG-479: the application's Preferences target (RetailApplication::preferences: CHudManager::setSteeringMode /
    // setThrottleMode, ScriptManager +0x4e), for Widgets::Controls::OnEvent 0x2efda5 and Menus::OptionGameSettings::
    // Notify 0x2eac65's stores; the reads go through the bound source. nullptr unbinds; unbound, those stores throw.
    void bindPreferenceTarget(RetailPreferencesTarget* target);
    // OG-481: launchTwitter 0x2d2715 (Menus::Infos::Notify 0x2ea7f5 button 4 / Menus::Infos::Update 0x2eab21 after the
    // Confirm's yes): nativeOpenBrowser 0x2d1869, the Android JNI browser intent, of the URL 0x413498. The interactive
    // application binds the Windows owner (ShellExecuteW "open"); an empty function unbinds. Unbound (smokes and tests),
    // launchTwitter throws: nothing ever opens a browser there. OG-705: "More Games!" of the main menu goes there too.
    void bindBrowser(std::function<void(const char* url)> open);
    static constexpr const char* twitterUrl =
        "http://ingameads.gameloft.com/redir/?from=GAN2&op=ANMP&game=GAN2&t=twitter"; // 0x413498
    // OG-288: the video driver's MaterialRenderer registry (Application::Init's createMaterialRenderers and the
    // GameSWF render handler, id 27), built once by this runtime's renderer; the retail-session world borrows it
    // rather than building a second one.
    RetailMaterialRendererRegistry& materialRenderers();
    const std::shared_ptr<RetailMaterialRenderer>& gameSwfMaterialRenderer();
    // MenuManager's host (above) also owns the MenuFX state stack and the MenuManager widgets
    // (OG-285a, menu_runtime_fx.h); the stack endpoints are MenuFX's.
    RetailMenuHost& menuHost();
    // The MenuManager over menuHost() (its +0xbc RenderFX), the one setText / setDialogArrow drive.
    RetailMenuManager& menuManager();

private:
    struct Runtime;
    std::unique_ptr<Runtime> runtime;
};
