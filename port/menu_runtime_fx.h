#pragma once

// OG-285a: the MenuFX state stack (menufx.cpp MenuFX, MenuFX::State, MenuState.cpp) and the
// MenuManager widgets (MenuWidget.cpp, MenuManager +0x1a4 / +0x1a8) of libsanangeles.so, over the
// port's RenderFX (RetailRenderFX, retail_menu.h) and its GameSWF endpoints (RetailRenderFXHost).
//
//   MenuFX (MyMenuFX, 0xf0 bytes): RegisterState 0x3edfb9, GetState 0x3ecd89, GetCurrentState
//     0x3ecaa9, SetMenu 0x3ed3e1 (SwitchMenu 0x3ed4f1 / PushMenu 0x3ed501), PopMenu 0x3ef375, PopAll
//     0x3ed60d, SetFocusDefault 0x3ef4b9, Update 0x3f0139, GetStateHandler 0x3f01d1, OnEvent 0x3f02a9,
//     CanHandleEvent 0x3f0275.
//   MenuFX::State / MenuState: State 0x2e77d1 (name +0x8, character +0x48, saved focus +0x4c, anim
//     state +0x50), MenuState 0x2e7d99 (widget indices +0x54, depth +0x64), Show 0x2e9519, Hide
//     0x2e8655, GotFocus 0x2e86fd, OnEvent 0x2e8551, UpdateLocalization 0x2e7cfd, GetDepth 0x2e7351,
//     RenderFX::Event::GetCharacterPath 0x2e76e9.
//   MenuWidget 0x2ec3d1 (character +0x4, RenderFX +0x8, listener +0xc, visible +0x10, enabled +0x11):
//     Show 0x2ece21, Hide 0x2ecd5d, Enable 0x2ed0ad, Disable 0x2eef95, IsVisible 0x2ebe35.
//   MenuManager::setup 0x2e574d (the 32 widgets and the 23 registered states), preloadGlyphs 0x2e5e4d,
//   Menus::OptionGameSettings::Refresh 0x2e7989, Widgets::Arrows::SetPageCount 0x2ebe9d,
//   Widgets::Tutorial::IsCursorPressed 0x2ebe71.
//
// The retail state and widget subclasses override most virtual slots (the GotFocus / LostFocus /
// Notify / Update of each state, the OnEvent / UpdateLocalization of each widget). Those overrides
// are not ported: calling one throws RetailMenuError naming the original symbol and address. A slot a
// class does not override runs the ported base (Menus::Splash overrides nothing, so it runs end to end).
//
// OG-342: the script Tutorial state is ported end to end: Menus::Tutorial::Show 0x2ea435 (MenuState::Show,
// sound 0xd5; BlockingTutorial's vt+0xc too), GotFocus 0x2e9255 / LostFocus 0x2e94e5 (widget 0x17
// SetListener), Notify 0x2ea33d (a widget 0x17 message 1 is MenuManager::pop(true), sound 0xd2), and the
// widget 0x17 Widgets::Tutorial::OnEvent 0x2ee979 (press / scroll drag / "btnClose" release -> Notify(1)) and
// UpdateLocalization 0x2ef6f5 (MenuManager::getTutorialIds texts, textHeight, scroll arrows). ShowTutorial
// 0x33abb8 / HideTutorial 0x33ab78 reach it through MenuManager push / popAll / popTo, and its depth through
// MenuManager::getDepth 0x2e465d (MenuFX +0xe4) and retailMenuStateDepth(menu, "Tutorial") (MenuState::GetDepth
// 0x2e7351, +0x64 = the stack depth at its Show).
//
// OG-388: the Menus::Dialog states (Confirm 0x4a9050, ConfirmPayment 0x4a9008, CarRepair 0x4a97e8, CopBribe 0x4a97a0)
// run Menus::Confirm::GotFocus 0x2e8899 (Menus::Dialog::GotFocus 0x2e8879: MenuState::GotFocus, the vt+0x3c
// GetWidget's SetListener(this), MenuManager::clearFocus 0x2e44ed; then +0x6c = 0), Menus::Dialog::LostFocus 0x2e92b1
// (GetWidget SetListener(NULL)) and Menus::Confirm::Notify 0x2e7591 (message 1 from GetWidget: +0x6c = pressed button
// == 0xb, MenuManager::pop(true)); Menus::BlockingTutorial runs GotFocus 0x2e9229 / LostFocus 0x2e94b9 (widget 0x18
// SetListener) and Notify 0x2ea3b9 (Menus::Tutorial::Notify, then widget 0x18's message 1: pop(true), sound 0xd2). The
// widgets run Widgets::Confirm::UpdateLocalization 0x2edec1, Widgets::ConfirmPayment::UpdateLocalization 0x2edfbd
// (StringManager::formatAmount 0x34b3c5 through RetailMenuHost::formatAmount) and
// Widgets::BlockingTutorial::UpdateLocalization 0x2ef8c5.
//
// OG-392: the widget button presses reach the states through the RenderFX event path (RenderFX::UpdateCursor 0x3ef511
// / SetFocus 0x3ef201 -> RenderFX::SendEvent 0x3ef139 -> the RenderFX +0xc8 EventListener MenuFX::OnEvent 0x3f02a9 ->
// MenuFX::GetStateHandler 0x3f01d1 -> MenuState::OnEvent 0x2e8551 -> each visible listed widget's vt+0x14):
// Widgets::Dialog::OnEvent 0x2ee061 (a "<widget>.btn*" release stores the pressed button at +0x18 and notifies the
// listener with message 1: Menus::Confirm::Notify confirms / refuses and pops), Widgets::BlockingTutorial::OnEvent
// 0x2eebc5 (Widgets::Tutorial::OnEvent, then a "btnOk" release notifies message 1: Menus::BlockingTutorial::Notify pops)
// and Widgets::Volumes::OnEvent 0x2eff19 (volume drag / release / mute / page arrows, skipping focus-outs while
// MenuManager::isClearingFocus; its save tail reaches RetailMenuHost::sampleAndSavePreferences and (OG-395)
// Widgets::Volumes::UpdateLocalization 0x2ef415).
//
// OG-395: the options volume screen. MenuManager::push("OptionVolumes") (Menus::MainMenu::Notify 0x2ea5be for main-menu
// button 2, Menus::Map::Notify 0x2e794e for IGMenu button 1) runs Menus::OptionVolumes::GotFocus 0x2e8cc1
// (Widgets::Volumes::SetPlaylist 0x2ebf11, widget 7 SetListener, Menus::Options::GotFocus 0x2e8ac9 ->
// Menus::InGameMenu::GotFocus 0x2e88a9, the IGMenu button texts / title / back text / "Show4" frame,
// Widgets::BlackBox::SetState 0x2ecd0d; then Widgets::IGMenu::SetActiveButton 0x2ecc4d), LostFocus 0x2e8c95 and Notify
// 0x2eb085 (over Menus::Options::Notify 0x2eab95 and Menus::InGameMenu::Notify 0x2e7815); Menus::InGameMenu::LostFocus
// 0x2e9309 is also OptionControls' / OptionLanguage's / InfoAbout's / InfoStatistics' vt+0x18. Its widgets run
// Widgets::IGMenu::Show 0x2ed005 / Disable 0x2ef065 / OnEvent 0x2edd6d / UpdateLocalization 0x2edc7d and
// Widgets::Volumes::Show 0x2f01c5 / Hide 0x2ecd99 / UpdateLocalization 0x2ef415. The Volumes save tail reaches
// RetailMenuHost::sampleAndSavePreferences, which MenuRuntime routes to the application's preferences source.
//
// OG-398: the main menu. GSMainMenu::ctor 0x2e2ff5 pushes "MainMenu" (MenuRuntime's constructor): Menus::MainMenu
// GotFocus 0x2e87f5 (widget 0 SetListener; Widgets::MainMenu::SetButtonInfo 0x2ec181 rows 0x1025 / 0x1022 / 0x102e /
// 0x101d, Continue enabled by RetailMenuHost::saveGameExists), LostFocus 0x2e9285, Update 0x2ea699 (+0x69 the new-game
// confirm, +0x6a the exit confirm, +0x6b pause) and Notify 0x2ea479 (buttons 0..3: GSLoading with +0x68 GameContinue,
// the overwrite Confirm or GSLoading, push "OptionVolumes" 0x2ea5c0, the exit Confirm; messages 2 / 3 / 4: sound,
// "InfoAchievements", nativeOpenBrowser); Menus::Map::Notify 0x2e78ad (IGMenu button 0..3: "ServiceMissions",
// "OptionVolumes" 0x2e794e, "InfoAchievements", the quit Confirm by Mission::getState); Menus::OptionLanguage::GotFocus
// 0x2e8c15. The widgets run Widgets::MainMenu::OnEvent 0x2ef9fd / UpdateLocalization 0x2ed389 and Widgets::Language
// Show 0x2ed6a1 / OnEvent 0x2efc31 (loadPack / switchPack, MenuManager::enableAsianFont 0x2e3f61, preloadGlyphs on a
// change, MenuManager::updateLocalization 0x2e56b1 = retailMenuUpdateLocalization, the preferences save) /
// UpdateLocalization 0x2ed615. Their application callees are RetailMenuHost's OG-398 endpoints (retail_menu.h).

#include "retail_menu.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class RetailMenuFX;
class RetailMenuState;

// The GameSWF and application endpoints the MenuFX layer reaches beyond RetailRenderFXHost.
class RetailMenuFXHost {
public:
    virtual ~RetailMenuFXHost() = default;
    virtual RetailFxRef find(const char* path) = 0;                 // RenderFX::Find(char const*) 0x3edf1d
    virtual RetailFxRef parent(RetailFxRef character) = 0;          // character +0x84 (weak, proxy +0x80)
    virtual bool visible(RetailFxRef character) = 0;                // character vt+0x148
    virtual void setVisible(RetailFxRef character, bool visible) = 0; // character vt+0x144
    virtual bool isEditText(RetailFxRef character) = 0;             // as_object vt+0x8 is(0x1e)
    // ResStream / fopen of a retail resource; nullopt when the file is missing.
    virtual std::optional<std::vector<uint8_t>> resource(const char* name) = 0;
    virtual bool gameLoaded() = 0;                                  // GSLoading::isGameLoaded 0x2e2b19
    virtual const char* languageName() = 0;                         // StringManager::LANGUAGES[pack]
};

// MenuWidget and the Widgets:: subclasses MenuManager::setup constructs.
class RetailMenuWidget {
public:
    struct Override { int32_t slot; const char* symbol; uint32_t address; };
    struct Kind {
        const char* className;
        const char* character;          // the MenuWidget(const char*) name
        uint32_t size;                  // operator new size in setup
        std::vector<Override> overrides; // slots not ported
    };

    RetailMenuWidget(RetailMenuFX& menu, const Kind& kind);

    // vtable slots (0 AutoHide, 4 Show, 8 Hide, 0xc Enable, 0x10 Disable, 0x14 OnEvent,
    // 0x18 UpdateLocalization)
    bool autoHide();
    void show();
    void hide(bool animate);
    void enable();
    void disable();
    void onEvent(RetailFxEvent& event);
    void updateLocalization();
    bool isVisible() const { return visible; }      // 0x2ebe35
    bool isEnabled() const { return enabled; }      // 0x2ebe3d
    void setListener(RetailMenuState* state);       // MenuWidget::SetListener 0x2ebe49 (OG-342: no Notify to an equal listener)

    // OG-395: the non-virtual Widgets::IGMenu / Widgets::BlackBox members the Menus::Options states call.
    void igMenuSetButtonInfo(int32_t button, int32_t id, bool enabled); // Widgets::IGMenu::SetButtonInfo 0x2ec115
    void igMenuSetActiveButton(int32_t button, bool force);              // Widgets::IGMenu::SetActiveButton 0x2ecc4d
    void igMenuGoToFrame(const char* label);                             // Widgets::IGMenu::GoToFrame 0x2ecb9d
    void blackBoxSetState(int32_t state);                                // Widgets::BlackBox::SetState 0x2ecd0d
    // OG-398: Widgets::MainMenu::SetButtonInfo 0x2ec181 (Menus::MainMenu::GotFocus 0x2e87f5).
    void mainMenuSetButtonInfo(int32_t button, int32_t id, bool enabled, bool show);
    // OG-478: Widgets::Objective::SetObjectiveText 0x2ebe99 (`str r1, [r0, #0x14]`; Menus::Map::GotFocus 0x2e9172 /
    // 0x2e91bc).
    void objectiveSetText(int32_t id) { setWord(0x14, id); }
    // OG-479: the setters the pause-menu submenus call.
    int32_t arrowsCurrentPage() const { return word(0x18); }                // Widgets::Arrows::GetCurrentPage 0x2ebf01
    void titleSetTextId(int32_t id) { setWord(0x14, id); }                  // Widgets::Title::SetTextId 0x2ebe6d
    void titleSetIcon(const char* icon);                                    // Widgets::Title::SetIcon 0x2ecbdd
    // Widgets::Mission::SetScript 0x2ebf05 (+0x14 the Script*): the script identity + 1 here, 0 for NULL.
    void missionSetScript(std::optional<uint32_t> script);
    void achievementsSetCategory(int32_t category);                         // Widgets::Achievements::SetCategory 0x2ee67d
    void achievementsReset();                                               // Widgets::Achievements::Reset 0x2ec3b5
    void achievementsUpdate(bool advanceFirst);                             // Widgets::Achievements::Update 0x2ebf79
    // OG-481: the Infos submenu widgets.
    void statisticsUpdate(bool advanceFirst);                               // Widgets::Statistics::Update 0x2ebfc5
    void aboutUpdate(bool advanceFirst);                                    // Widgets::About::Update 0x2ebf35
    void helpSetTextId(int32_t id) { setWord(0x14, id); }                   // Widgets::Help::SetTextId 0x2ebf31
    void helpSetIcon(const char* icon);                                     // Widgets::Help::SetIcon 0x2ecb01
    void corruptionSetWantedLevel(int32_t level) { setWord(0x14, level); }  // Widgets::Corruption::SetWantedLevel 0x2ebf25
    void gameSettingSetTitleId(int32_t id) { setWord(0x14, id); }           // Widgets::GameSetting::SetTitleId 0x2ebf29
    void gameSettingSetValueId(int32_t id) { setWord(0x18, id); }           // Widgets::GameSetting::SetValueId 0x2ebf2d
    void gameSettingSetValue(const char* value);                            // Widgets::GameSetting::SetValue 0x2ec08d
    void gameSettingSetTitle(const char* title);                            // Widgets::GameSetting::SetTitle 0x2ec0b5
    void gameSettingShowSelection();                                        // 0x2ec271
    void gameSettingHideSelection();                                        // 0x2ec21d
    void gameSettingShowButtonOk();                                         // 0x2ed5cd
    void gameSettingHideButtonOk();                                         // 0x2ec1fd
    // OG-483: the shop widgets' non-virtual members.
    void igMenuHideButtons();                                               // Widgets::IGMenu::HideButtons 0x2ec2c5
    void igMenuSetTitleText(int32_t id) { setWord(0x3c, id); }              // Widgets::IGMenu::SetTitleText 0x2ebe8d
    void shopReset();                                                       // Widgets::Shop::Reset 0x2eef25
    void shopSetItem(uint32_t index, int32_t textId, int32_t value, const char* frame, int32_t flags); // 0x2ecb21
    void shopSetAvailabilityText(int32_t id) { setWord(0x48, id); }         // Widgets::Shop::SetAvailabilityText 0x2ebf09
    int32_t shopSelectedItem() const { return word(0x44); }                 // Widgets::Shop::GetSelectedItem 0x2ebf0d
    // OG-401: the Widgets::Achievement members Menus::Achievement::SetAchievement 0x2e7d51 calls.
    void achievementSetTitle(int32_t id) { setWord(0x14, id); }             // Widgets::Achievement::SetTitle 0x2ebe79
    void achievementSetIcon(const char* icon);                              // Widgets::Achievement::SetIcon 0x2ecbbd

    // Fields beyond the base, by original offset (the class's operator new size bounds them).
    int32_t word(uint32_t offset) const;
    void setWord(uint32_t offset, int32_t value);
    uint8_t byte(uint32_t offset) const;
    void setByte(uint32_t offset, uint8_t value);

    const Kind& kind;
    RetailFxRef character = nullptr;    // +0x4
    RetailMenuState* listener = nullptr;// +0xc
    bool visible = false;               // +0x10
    bool enabled = true;                // +0x11
    std::vector<std::pair<uint32_t, RetailFxRef>> references; // character pointers stored in fields

private:
    [[noreturn]] void unported(int32_t slot) const;
    const Override* overridden(int32_t slot) const;
    void baseShow();
    void baseHide(bool animate);
    // OG-342: Widgets::Tutorial::OnEvent 0x2ee979 / UpdateLocalization 0x2ef6f5.
    void tutorialOnEvent(RetailFxEvent& event);
    void tutorialUpdateLocalization();
    std::string tutorialPart(const char* site, const char* suffix) const;
    // OG-388: Widgets::Confirm::UpdateLocalization 0x2edec1, Widgets::ConfirmPayment::UpdateLocalization 0x2edfbd,
    // Widgets::BlockingTutorial::UpdateLocalization 0x2ef8c5 and their RenderFX::SetText(const char*, ...) 0x3eec4c /
    // StringManager::getString 0x34bb5d callees.
    void confirmUpdateLocalization();
    void confirmPaymentUpdateLocalization();
    void blockingTutorialUpdateLocalization();
    void setText(RetailFxRef field, const char* text, int32_t id, const char* site);
    void setStringText(const std::string& path, int32_t id, const char* site);
    // OG-394: StringManager::getString 0x34bb5d of an UpdateLocalization caller; an id the original reads out of
    // bounds (RetailStringManager throws) stops naming the caller.
    const char* localizedString(int32_t id, const char* site) const;
    std::string confirmPath(const char* site, const char* suffix) const;
    // OG-392: Widgets::Dialog::OnEvent 0x2ee061 (Widgets::Confirm / Widgets::ConfirmPayment), Widgets::BlockingTutorial::
    // OnEvent 0x2eebc5 and Widgets::Volumes::OnEvent 0x2eff19.
    void dialogOnEvent(RetailFxEvent& event);
    void blockingTutorialOnEvent(RetailFxEvent& event);
    void volumesOnEvent(RetailFxEvent& event);
    // OG-395: Widgets::IGMenu::ShowButtons 0x2ec33d, OnEvent 0x2edd6d, UpdateLocalization 0x2edc7d, the btnBack text of
    // Disable 0x2ef065 / OnEvent; Widgets::Volumes::Show 0x2f01c5, Hide 0x2ecd99, UpdateLocalization 0x2ef415.
    void igMenuShowButtons();
    void igMenuOnEvent(RetailFxEvent& event);
    void igMenuUpdateLocalization();
    void igMenuBackText(const char* site);
    void volumesShow();
    void volumesHide(bool animate);
    void volumesUpdateLocalization();
    // OG-398: Widgets::MainMenu::OnEvent 0x2ef9fd / UpdateLocalization 0x2ed389; Widgets::Language::OnEvent 0x2efc31 /
    // UpdateLocalization 0x2ed615 (Show 0x2ed6a1 is in show()).
    void mainMenuOnEvent(RetailFxEvent& event);
    void mainMenuUpdateLocalization();
    void languageOnEvent(RetailFxEvent& event);
    void languageUpdateLocalization();
    // OG-478: the Menus::Map widgets 2 and 4: Widgets::Objective::Show 0x2ecf79 / OnEvent 0x2ef901 / UpdateLocalization
    // 0x2edc1d and Widgets::MapLegend::Show 0x2ecf0d / OnEvent 0x2ed299 / UpdateLocalization 0x2edb61.
    void objectiveShow();
    void objectiveOnEvent(RetailFxEvent& event);
    void objectiveUpdateLocalization();
    void mapLegendShow();
    void mapLegendOnEvent(RetailFxEvent& event);
    void mapLegendUpdateLocalization();
    // OG-479
    void arrowsOnEvent(RetailFxEvent& event);
    void arrowsUpdateLocalization();
    void titleUpdateLocalization();
    void missionOnEvent(RetailFxEvent& event);
    void missionUpdateLocalization();
    void controlsOnEvent(RetailFxEvent& event);
    void controlsUpdateLocalization();
    void gameSettingOnEvent(RetailFxEvent& event);
    void gameSettingUpdateLocalization();
    void achievementsShow();
    void achievementsDisable();
    void achievementsOnEvent(RetailFxEvent& event);
    void achievementsUpdateLocalization();
    // OG-481
    void scrollOnEvent(RetailFxEvent& event, const char* button, RetailFxRef anim, int32_t frames, int32_t modulus,
                       bool empty, bool wrapNegative);
    void statisticsShow();
    void statisticsUpdateLocalization();
    void aboutShow();
    void aboutUpdateLocalization();
    void helpUpdateLocalization();
    void corruptionOnEvent(RetailFxEvent& event);
    void corruptionUpdateLocalization();
    // OG-483: Widgets::Shop::OnEvent 0x2ed17d / UpdateLocalization 0x2ed6bd, Widgets::Achievement::UpdateLocalization
    // 0x2ede5d.
    void shopOnEvent(RetailFxEvent& event);
    void shopUpdateLocalization();
    void achievementUpdateLocalization();
    // MenuManager::setMenuFXText(const char*, ...) 0x2e462c / RenderFX::SetText(const char*, ...) 0x3eec4c on a path.
    // `id` names the StringManager::getString 0x34bb5d id in the NULL-text stop.
    void setMenuFXPathText(const char* path, const char* text, int32_t id, const char* site);
    void setPathText(const char* path, const char* text, bool html, int32_t id, const char* site);
    RetailMenuFX& menu;
    std::vector<uint8_t> fields;
};

// MenuFX::State + MenuState and the Menus:: subclasses MenuManager::setup registers.
class RetailMenuState {
public:
    struct Override { int32_t slot; const char* symbol; uint32_t address; };
    struct Kind {
        const char* className;
        const char* name;               // the state name (+0x8)
        uint32_t size;
        std::vector<int32_t> widgets;   // +0x54 after the constructor chain
        std::vector<Override> overrides;
        bool modal = false;             // Menus::Confirm::IsModal 0x2e7349 (returns 1)
    };

    RetailMenuState(RetailMenuFX& menu, const Kind& kind);
    virtual ~RetailMenuState() = default;

    // vtable slots: virtual as in the original, which MenuFX and the widgets call through the state's
    // vtable (the oracle test records them with a subclass).
    virtual void create();                      // 0x8
    virtual void show();                        // 0xc
    virtual void hide();                        // 0x10
    virtual void gotFocus();                    // 0x14
    virtual void lostFocus();                   // 0x18
    virtual void update();                      // 0x1c
    virtual void update(int32_t milliseconds);  // 0x20
    virtual void onEvent(RetailFxEvent& event); // 0x24
    virtual void onFSCommand(const char* command, const char* arguments); // 0x28
    virtual bool canHandleEvent(RetailFxEvent& event); // 0x2c
    virtual void updateLocalization();          // 0x30
    virtual int32_t notify(const RetailMenuWidget* widget, int32_t message); // 0x34
    virtual bool isModal();                     // 0x38
    int32_t getDepth() const { return depth; } // MenuState::GetDepth 0x2e7351

    int32_t word(uint32_t offset) const;
    uint8_t byte(uint32_t offset) const;
    void setWord(uint32_t offset, int32_t value);
    void setByte(uint32_t offset, uint8_t value);

    const Kind& kind;
    std::string name;                   // +0x8
    RetailFxHeld character;             // +0x48 (OG-692: counted, as +0x4c)
    RetailFxHeld savedFocus;            // +0x4c
    int32_t animState = 0;              // +0x50: 1 shown, 2 hiding, 3 focus back, 4 focus out
    std::vector<int32_t> widgets;       // +0x54 / +0x58
    int32_t depth = 0;                  // +0x64

    // Menus::InfoHelp::InfoHelp 0x2e8031: the static 0x4b7cec, the sum of (last - first) of the six
    // help entries at 0x41a654 (computed once).
    static int32_t infoHelpPages;

private:
    [[noreturn]] void unported(int32_t slot) const;
    const Override* overridden(int32_t slot) const;
    RetailMenuWidget* widget(int32_t index, const char* site) const;
    // Menus::Tutorial and Menus::BlockingTutorial share vt+0xc Menus::Tutorial::Show 0x2ea435.
    static bool isTutorialClass(const char* className);
    // MenuState::GotFocus 0x2e86fd and the OG-395 Menus::InGameMenu / Options / OptionVolumes bodies.
    void baseGotFocus();
    void inGameMenuGotFocus();   // 0x2e88a9
    void optionsGotFocus();      // 0x2e8ac9
    void optionVolumesGotFocus(); // 0x2e8cc1
    int32_t inGameMenuNotify(const RetailMenuWidget* source, int32_t message);    // 0x2e7815
    int32_t optionsNotify(const RetailMenuWidget* source, int32_t message);       // 0x2eab95
    int32_t optionVolumesNotify(const RetailMenuWidget* source, int32_t message); // 0x2eb085
    // OG-398: Menus::MainMenu::GotFocus 0x2e87f5 / Notify 0x2ea479 / Update 0x2ea699, Menus::Map::Notify 0x2e78ad,
    // Menus::OptionLanguage::GotFocus 0x2e8c15.
    void mainMenuGotFocus();
    int32_t mainMenuNotify(const RetailMenuWidget* source, int32_t message);
    void mainMenuUpdate();
    int32_t mapNotify(const RetailMenuWidget* source, int32_t message);
    void optionLanguageGotFocus();
    // OG-478: Menus::Map::GotFocus 0x2e90cd, LostFocus 0x2e92f5 and Update 0x2ebb31.
    void mapGotFocus();
    void mapLostFocus();
    void mapUpdate();
    // OG-479: Menus::Services / ServiceMissions, Menus::Infos / InfoAchievements, Menus::OptionControls and
    // Menus::OptionGameSettings.
    void servicesGotFocus();                                                       // 0x2e8d19
    int32_t servicesNotify(const RetailMenuWidget* source, int32_t message);       // 0x2eb5d9
    void serviceMissionsGotFocus();                                                // 0x2e8fe9
    int32_t serviceMissionsNotify(const RetailMenuWidget* source, int32_t message); // 0x2eb9dd
    void infosGotFocus();                                                          // 0x2e88d5
    int32_t infosNotify(const RetailMenuWidget* source, int32_t message);          // 0x2ea7f5
    void infosUpdate();                                                            // 0x2eab21
    void infoAchievementsGotFocus();                                               // 0x2e89c1
    void infoAchievementsLostFocus();                                              // 0x2e9335
    int32_t infoAchievementsNotify(const RetailMenuWidget* source, int32_t message); // 0x2ea925
    void infoPageGotFocus(bool about);                                             // OG-481: 0x2e8991 / 0x2e8a25
    void serviceCorruptionGotFocus();                                              // OG-481: 0x2e8dc9
    // OG-483: Menus::ServiceWeaponShop / ServiceCarRental and the InGame shops over them.
    void shopGotFocus(bool rental);                                                // 0x2e8e31 / 0x2e8f0d
    void inGameShopGotFocus(bool rental);                                          // 0x2e8ed9 / 0x2e8fb5
    void shopLostFocus(bool rental);                                               // 0x2e9435 / 0x2e9461
    void weaponShopRefresh();                                                      // 0x2e7ac5
    void carRentalFill(RetailMenuWidget& shop, RetailMenuWidget* arrows);          // 0x2eb761's page fill
    int32_t weaponShopNotify(const RetailMenuWidget* source, int32_t message);     // 0x2eb921
    int32_t carRentalNotify(const RetailMenuWidget* source, int32_t message);      // 0x2eb761
    void weaponShopUpdate();                                                       // 0x2eb45d
    void carRentalUpdate();                                                        // 0x2eb12d
    float shopScale() const;                                                       // +0x68 (1.0f / 0.75f InGame)
    int32_t serviceCorruptionNotify(const RetailMenuWidget* source, int32_t message); // OG-481: 0x2eb6a9
    void infoHelpGotFocus();                                                       // OG-481: 0x2e8a55
    int32_t infoHelpNotify(const RetailMenuWidget* source, int32_t message);       // OG-481: 0x2eaa05
    void optionControlsGotFocus();                                                 // 0x2e8c65
    void optionGameSettingsGotFocus();                                             // 0x2e8b75
    void optionGameSettingsLostFocus();                                            // 0x2e93ad
    // OG-401: Menus::Achievement::Show 0x2ea2e5 (in show()), GotFocus 0x2e91fd, LostFocus 0x2e948d and Update 0x2e7659.
    void achievementUpdate();
    int32_t optionGameSettingsNotify(const RetailMenuWidget* source, int32_t message); // 0x2eac65
    RetailMenuFX& menu;
    std::vector<uint8_t> fields;
};

class RetailMenuFX {
public:
    RetailMenuFX(RetailRenderFX& renderFX, RetailRenderFXHost& fx, RetailMenuFXHost& host, RetailMenuManager& manager);
    ~RetailMenuFX();

    // MenuManager::setup 0x2e574d after RenderFX::Load / SetInputBehavior: the 32 widgets
    // (+0x1a4 resized to 32) and the 23 RegisterState(state, "dummy") calls.
    void setup();

    void registerState(std::unique_ptr<RetailMenuState> state, const char* character); // 0x3edfb9
    RetailMenuState* getState(const char* name) const;   // 0x3ecd89
    RetailMenuState* getCurrentState() const;            // 0x3ecaa9
    bool isStateInStack(const RetailMenuState* state) const; // 0x3ecac5
    void setMenu(const char* name, bool push);           // 0x3ed3e1
    void switchMenu(const char* name) { setMenu(name, false); } // 0x3ed4f1
    void pushMenu(const char* name) { setMenu(name, true); }    // 0x3ed501
    void popMenu();                                      // 0x3ef375
    void popAll();                                       // 0x3ed60d
    void setFocusDefault();                              // 0x3ef4b9
    void update(int32_t milliseconds, bool paused);      // 0x3f0139
    RetailMenuState* getStateHandler(RetailFxRef character); // 0x3f01d1
    void onEvent(RetailFxEvent& event);                  // 0x3f02a9
    bool canHandleEvent(RetailFxEvent& event);           // 0x3f0275
    void onFSCommand(const char* command, const char* arguments); // 0x3eca89 (OG-481)
    int32_t depth() const { return static_cast<int32_t>(stack.size()); } // +0xe4

    // RenderFX helpers the MenuFX layer calls.
    void gotoFrame(RetailFxRef character, int32_t frame, bool play); // RenderFX::GotoFrame 0x3ec2dd
    void setVisible(const char* path, bool visible);                 // RenderFX::SetVisible 0x3ee2ad
    std::string characterPath(RetailFxRef character);                // Event::GetCharacterPath 0x2e76e9
    // OG-395: the RenderFX path overloads (RenderFX::Find 0x3edf1d, then the character call).
    bool gotoFrame(const char* path, const char* label, bool play);  // RenderFX::GotoFrame(char const*, char const*, bool) 0x3ee1c1
    void gotoFrame(const char* path, int32_t frame, bool play);      // RenderFX::GotoFrame(char const*, int, bool) 0x3ee1a1
    void setEnabled(const char* path, bool enabled);                 // RenderFX::SetEnabled(char const*, bool) 0x3ee275
    void setFocus(const char* path, int32_t index);                  // RenderFX::SetFocus(char const*, int) 0x3ef4f5

    // MenuManager +0x1a4 / +0x1a8.
    int32_t widgetCount() const { return static_cast<int32_t>(widgets.size()); }
    RetailMenuWidget* widget(int32_t index) const;

    RetailRenderFX& renderFX;
    RetailRenderFXHost& fx;
    RetailMenuFXHost& host;
    RetailMenuManager& manager;
    std::vector<std::unique_ptr<RetailMenuWidget>> widgets; // MenuManager +0x1a4
    std::vector<std::unique_ptr<RetailMenuState>> states;   // +0xd0 / +0xd4
    std::vector<RetailMenuState*> stack;                    // +0xe0 / +0xe4
    // OG-483: MenuManager::s_CarRentalData 0x4b7168 / s_CarRentalDataCount 0x4b716c, read by MenuManager::setup
    // 0x2e574d from ./CarRentals.gmap (Structs::CarRental::Read: the name string, +4 text id, +8 price, +0xc metatype).
    // One per MenuManager here (the original statics are never freed).
    struct CarRental {
        std::string name;
        int32_t textId = 0, price = 0, metatype = 0;
    };
    std::vector<CarRental> carRentals;
    // OG-395: Widgets::Volumes::s_playlist (.data 0x4b53a4, initial -2): written by Widgets::Volumes::SetPlaylist
    // 0x2ebf11, read by Show 0x2f01c5 / Hide 0x2ecd99 / UpdateLocalization 0x2ef415. One per MenuManager here.
    int32_t volumesPlaylist = -2;
};

// OG-483: the ./CarRentals.gmap records MenuManager::setup 0x2e574d reads into s_CarRentalData (RetailMenuFX::setup).
// A missing resource or a record past the end throws.
std::vector<RetailMenuFX::CarRental> retailMenuReadCarRentals(RetailMenuFXHost& host);

// MenuManager::getState(name) 0x2e4229 -> MenuState::GetDepth 0x2e7351. An unregistered name is a
// NULL state, which the original dereferences: it throws.
int32_t retailMenuStateDepth(const RetailMenuFX& menu, const char* name);
// Menus::OptionGameSettings::Refresh 0x2e7989.
void retailMenuRefreshOptionSettings(RetailMenuFX& menu);
// Widgets::Arrows::SetPageCount 0x2ebe9d.
void retailMenuArrowsSetPageCount(RetailMenuFX& menu, RetailMenuWidget& arrows, int32_t count, int32_t page, bool force);
// Widgets::Tutorial::IsCursorPressed 0x2ebe71: the byte +0x20 of the widget.
bool retailMenuTutorialCursorPressed(const RetailMenuWidget& tutorial);
// MenuManager::preloadGlyphs 0x2e5e4d.
void retailMenuPreloadGlyphs(RetailMenuFX& menu, bool all);
// OG-398: MenuManager::updateLocalization 0x2e56b1 (Widgets::Language::OnEvent's "btnOk").
void retailMenuUpdateLocalization(RetailMenuFX& menu);
// OG-388: MenuManager::clearFocus 0x2e44ed: MenuManager +0xc5 (RetailMenuManager::clearingFocus) set around
// MyMenuFX::ClearFocus 0x2e44dd (RenderFX::SetFocus(NULL, 0) 0x3ef201).
void retailMenuClearFocus(RetailMenuFX& menu);

// MenuManager::setup's tables, in slot / registration order.
const std::vector<RetailMenuWidget::Kind>& retailMenuWidgetKinds();
// The order MenuManager::setup constructs the widget slots in (0x2e5904..0x2e5b10: slot 0x1d, the
// widgetRetroEffect MenuWidget, is built right after slot 0x19).
const std::vector<int32_t>& retailMenuWidgetSetupOrder();
const std::vector<RetailMenuState::Kind>& retailMenuStateKinds();

// ---------------------------------------------------------------- OG-285b: the GS* menu callees
// MenuManager::getState(name) 0x2e4229: MenuFX::GetState 0x3ecd89 (+0xbc); NULL when none is registered.
RetailMenuState* retailMenuGetState(const RetailMenuFX& menu, const char* name);
// MenuManager::isCurrentState(name) 0x2e4239: GetState(name) == GetCurrentState() (two NULLs are equal).
bool retailMenuIsCurrentState(const RetailMenuFX& menu, const char* name);
// MenuManager::topSetVisible(visible) 0x2e4669: when getDepth() > 0, the current state's +0x48
// character vt+0x144(visible).
void retailMenuTopSetVisible(RetailMenuFX& menu, bool visible);
// MenuManager::showTexts 0x2e4161 / hideTexts 0x2e4185: RenderFX::SetVisible("Texts", true / false).
// Both read MenuManager +0xbc and tail into RenderFX::SetVisible 0x3ee2ad (RenderFX::Find 0x3edf1d, then
// the character's vt+0x144 when found); nothing else. OG-305: the port's only implementation of them.
void retailMenuShowTexts(RetailMenuFX& menu);
void retailMenuHideTexts(RetailMenuFX& menu);
// The same two for callers holding the MenuManager: its +0xbc is RetailMenuHost::menuFXStack. A host
// without the MenuFX stack throws naming MenuManager::showTexts 0x2e4161 / hideTexts 0x2e4185.
void retailMenuShowTexts(const RetailMenuManager& manager);
void retailMenuHideTexts(const RetailMenuManager& manager);
// Menus::Dialog::SetMessage(message) 0x2e75dd: this vt+0x3c GetWidget (Menus::Confirm::GetWidget 0x2e7439:
// widget 0x15 while +0x1a8 > 0x15; Menus::ConfirmPayment::GetWidget 0x2e7415 of ConfirmPayment / CarRepair /
// CopBribe: widget 0x1c while +0x1a8 > 0x1c; else NULL), then Widgets::Dialog::SetMessage 0x2ebe85 (+0x14 =
// message). A NULL state, a state whose class has no GetWidget slot, or a NULL widget throws (the original
// calls through it).
void retailMenuDialogSetMessage(RetailMenuFX& menu, RetailMenuState* dialog, int32_t message);
// Menus::ConfirmPayment::SetPrice(price) 0x2e8529: widget 0x1c while +0x1a8 > 0x1c (this is not read), then
// Widgets::ConfirmPayment::SetPrice 0x2ebe81 (+0x1c = price). A NULL widget throws.
void retailMenuConfirmPaymentSetPrice(RetailMenuFX& menu, int32_t price);
// Menus::Confirm::Confirmed 0x2e7385: the byte +0x6c of the state (a NULL state or a class without the
// field throws).
bool retailMenuConfirmConfirmed(const RetailMenuState* confirm);

// OG-401: Menus::Achievement::SetAchievement(achievement) 0x2e7d51 (`this`, MenuManager::getState("Achievement"), is not
// read): widget 10 while +0x1a8 > 10 (else NULL), Widgets::Achievement::SetTitle(achievement +0x10) 0x2ebe79, then
// Widgets::Achievement::SetIcon(retail_achievement_menu::icons[achievement +0].icon) 0x2ecbbd (the 8-byte {text id,
// icon} table at 0x47b1a0: "story", "discovery", "performance"; categories 3..12 read on into the next .data.rel.ro
// table, Menus::s_helpSpecializedEntries 0x47b1b8, as the original does). A NULL widget throws (SetTitle stores through
// it), and so does a category outside 0..12 (past both tables): both before any effect.
void retailMenuAchievementSetAchievement(RetailMenuFX& menu, const RetailMenuAchievement& achievement);
// OG-401: the achievement popup of ScriptManager::update 0x33f511 on the MenuManager (its +0xbc MenuFX).
//   show, 0x33f84e..0x33f8ba (after AchievementManager::popCompletedAchievement 0x345c1d, which the caller runs):
//     widget = +0x1a8 > 10 ? widget 10 : NULL; MenuManager::getState("Achievement") 0x2e4229 and
//     Menus::Achievement::SetAchievement(that, achievement); widget vt+4 Show, vt+0x18 UpdateLocalization; SoundManager
//     +0x8c = 1, playEx(0xd9, NULL, false, 1.0f, 0, true, 1.0f, NULL) 0x352b69, +0x8c = 0 (RetailMenuHost::playSound);
//     MenuManager::resetWidgetVisibility 0x2e3e7c (the byte +0xc4 = 0). ScriptManager +0x68 = 5000 is the caller's.
//   hide, 0x33f6de..0x33f6fe: widget 10 vt+8 Hide(true) (a literal true, not MenuManager::areAnimsEnabled).
// A manager without the MenuFX stack (RetailMenuHost::menuFXStack throws) stops naming "MenuManager +0x1a4
// widgets[10]" before any effect.
void retailMenuScriptShowAchievement(const RetailMenuManager& manager, const RetailMenuAchievement& achievement);
void retailMenuScriptHideAchievement(const RetailMenuManager& manager);
// The MenuFX the two above run on, resolved first so a caller can stop before its own effects (the
// AchievementManager pop); the same stop.
RetailMenuFX& retailMenuAchievementWidgetOwner(const RetailMenuManager& manager, const char* site);
// OG-522: the MenuManager +0xbc MenuFX of a ScriptManager-side caller (the achievement popup above, the script
// tutorial below), resolved before the caller's first effect. A manager without the MenuFX stack stops naming `site`,
// `what` (the MenuFX member the caller reaches) and RetailMenuHost::menuFXStack's own message.
RetailMenuFX& retailMenuManagerFX(const RetailMenuManager& manager, const char* site, const char* what);
// OG-522: the script tutorial commands of Script::executeCommand on the in-game MenuManager (the one CityRender draws).
//   ShowTutorial (case 47, 0x33abb8): the ScriptManager +0x4e "Show Tutorials" test (0x33abbc) is the caller's; then
//     MenuManager::setTutorialIds(command +8, command +4) 0x2e3e8d (`first` is +0x48, the title Widgets::Tutorial::
//     UpdateLocalization 0x2ef6f5 reads; `second` +0x4c, the body), getState("Tutorial") 0x2e4229 -> MenuState::GetDepth
//     0x2e7351; non-zero -> popAll(true) 0x2e6461 (0x33c1c2); push("Tutorial", true) 0x2e64bd. The push runs
//     Menus::Tutorial::Show 0x2ea435 (sound 0xd5 = 213), GotFocus 0x2e9255 (widget 0x17 shown, its listener) and the
//     refresh (the title and body texts). A tap on widget 0x17 is MenuManager::consumeCursor 0x2e3f21 (the menu takes it);
//     its "btnClose" release is Menus::Tutorial::Notify 0x2ea33d: pop(true), sound 0xd2 (210).
//   HideTutorial (case 48, 0x33ab78): MenuManager::getDepth 0x2e465d > 0 -> popTo("Tutorial", true, true) 0x2e6419,
//     every state above the Tutorial and the Tutorial itself (or the whole stack when no Tutorial is on it).
// Neither has a timer: Menus::Tutorial has no Update override (its vt slot is MenuState::Update 0x2e9511, bx lr). A
// manager without the MenuFX stack stops ShowTutorial before setTutorialIds; HideTutorial reads only getDepth.
void retailMenuScriptShowTutorial(RetailMenuManager& manager, int32_t first, int32_t second);
void retailMenuScriptHideTutorial(RetailMenuManager& manager);
// MenuManager::getState("Tutorial") 0x2e4229 -> MenuState::GetDepth 0x2e7351 (+0x64) on the MenuManager +0xbc MenuFX:
// the stack depth at the Tutorial's Show, 0 while it is not on the stack. The same stop as retailMenuScriptShowTutorial.
int32_t retailMenuScriptTutorialDepth(const RetailMenuManager& manager);

class RetailAchievementState;
// OG-479: AchievementManager::getAchievementFromID(id) 0x344d91 over a RetailAchievementState (+0 category, +12
// description, +16 title, +20 flags bit 1 completed); an id outside the catalogue throws.
RetailMenuAchievement retailMenuAchievement(const RetailAchievementState& state, int32_t id);
// OG-481: AchievementManager::s_statCount 0x4bb3e4 as an int, and getStatFromID(id) 0x344dc9 over a
// RetailAchievementState (+0 flags, +4 format, +8 title, +0xc value); an id outside the catalogue throws.
int32_t retailMenuStatCount(const RetailAchievementState& state);
RetailMenuStat retailMenuStat(const RetailAchievementState& state, int32_t id);
