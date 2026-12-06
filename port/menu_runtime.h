#pragma once

#include "texture.h"
#include "retail_text.h"

#include <memory>
#include <map>
#include <cstdint>
#include <optional>
#include <string>

class ResourceFileSystem;
class RetailAudio;
class RetailMaterialRenderer;
class RetailMaterialRendererRegistry;
struct MenuNavigation;
struct RetailHudText;
class RetailMenuHost;
class RetailMenuManager;
class RetailPreferencesSource;
class StateMachine;
class TouchScreenBase;

// The GameSWF menu runtime over newmenu.swf (MENUS.md). Input goes through the original RenderFX
// (retail_menu.h: UpdateCursor, UpdateInput, Update) over the patched fork (gameswf_ext.h); the
// MenuManager texts (setText) and the edit_text layout are the original's. MenuManager::setup's
// widgets and registered MenuFX states are the original's (menu_runtime_fx.h); on the main-menu pages
// the page logic that reacts to RenderFX click events stands in for the Menus::MainMenu / Options
// states and the widget handlers, whose overrides are not ported.
class MenuRuntime {
public:
    MenuRuntime(ResourceFileSystem& assets, const std::map<uint16_t, std::string>& exports,
                RetailLanguage language = RetailLanguage::english);
    ~MenuRuntime();
    void advance(double milliseconds);
    // A touch (MenuManager::update's cursor 0): down while pressed. Moves without a press are not
    // touches and are ignored.
    void pointer(int x, int y, bool down);
    // RenderFX::UpdateInput keys: up 1, down 2, left 4, right 8, accept 0x10.
    void navigate(const MenuNavigation& navigation, bool persistPreferences = true);
    bool takeNewGameRequest();
    bool takeContinueRequest();
    bool canContinue() const;
    bool takeExitRequest();
    std::optional<RetailLanguage> takeLanguageRequest();
    void applyLanguage(RetailLanguage language);
    Image draw(const Image& background);
    // Whether a click event left a request that the take* calls have not taken.
    bool hasPendingRequest() const;
    // The name of the character that has RenderFX controller 0's focus ("" without focus).
    std::string focusName() const;
    // The screen centre (pixels) of a visible character found by name, for touch tests.
    std::optional<std::pair<int, int>> centreOf(const char* name) const;

    // In game: every menu widget hidden (MenuManager's in-game state), the texts still live.
    void enterGame();
    // MenuManager::setText(eText, int, int*) 0x2e564d / setText(eText, const char*, int*) 0x2e51fd.
    void setText(const RetailHudText& text);
    // MenuManager::showDialogArrow 0x2e41cd / hideDialogArrow 0x2e41a9: both are
    // RenderFX::SetVisible("dialogArrow", visible) on the newmenu.swf widget.
    void setDialogArrow(bool visible);
    bool dialogArrowVisible() const;
    bool textVisible(int32_t slot) const;
    int textGlyphs(int32_t slot) const;  // glyphs the original layout produced in the slot's field
    // The in-game texts over a transparent 480 x 320 layer.
    Image drawTexts();

    // MenuManager's host (K42, OG-229): RetailMenuHost over this runtime and the owners
    // MenuManager::update 0x2e4e7d reads outside the menu. Without bindManagerOwners, the touch
    // endpoints (Application::GetInstance()->touchScreen +0x2c, the original TouchScreenBase) and
    // timeStamp (the StateMachine argument, StateMachine::getTimeStamp 0x2d6195) throw.
    void bindManagerOwners(TouchScreenBase& touchScreen, const StateMachine& machine);
    // GSLoading::s_bGameLoaded 0x4b6eec (GSLoading::isGameLoaded 0x2e2b19), which
    // Menus::OptionGameSettings::Refresh 0x2e7989 reads; unbound, that read throws. The word outlives
    // the runtime.
    void bindGameLoaded(const bool& gameLoaded);
    void bindGameLoaded(const bool&& gameLoaded) = delete;
    // OG-288: the word's owner (the world session's loader) ends before the runtime: unbound, the read throws again.
    void unbindGameLoaded();
    // OG-288: MenuManager's SoundManager::playEx (RetailMenuHost::playSound) on the application's SoundManager
    // while one is bound (the retail-session ApplicationWorld's RetailAudio); nullptr unbinds. Unbound (the main
    // menu and the default CityRender path) it plays on this runtime's own RetailAudio, which also serves the
    // volume-page preview: that second output stays until OG-290 makes the SoundManager the application's.
    void bindSoundManager(RetailAudio* soundManager);
    // OG-395: Widgets::Volumes::OnEvent 0x2eff19's save tail, Preferences::SampleAndSave 0x3438e5 of
    // Preferences::GetDefaultFilename 0x343785, on the application's one Preferences source
    // (RetailApplication::preferences) into this runtime's ResourceFileSystem save directory; nullptr unbinds.
    // Unbound, RetailMenuHost::sampleAndSavePreferences keeps its explicit throw. The source outlives the binding.
    void bindPreferences(RetailPreferencesSource* preferences);
    // OG-288: the video driver's MaterialRenderer registry (Application::Init's createMaterialRenderers and the
    // GameSWF render handler, id 27), built once by this runtime's renderer; the retail-session world borrows it
    // rather than building a second one.
    RetailMaterialRendererRegistry& materialRenderers();
    const std::shared_ptr<RetailMaterialRenderer>& gameSwfMaterialRenderer();
    // MenuManager's host (above) also owns the MenuFX state stack and the MenuManager widgets
    // (OG-285a, menu_runtime_fx.h): in game the stack endpoints are MenuFX's; on a main-menu page the
    // pages stand in for the retail main-menu states and those endpoints throw.
    RetailMenuHost& menuHost();
    // The MenuManager over menuHost() (its +0xbc RenderFX), the one setText / setDialogArrow drive.
    RetailMenuManager& menuManager();

private:
    struct Runtime;
    std::unique_ptr<Runtime> runtime;
};
