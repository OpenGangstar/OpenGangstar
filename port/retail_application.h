#pragma once

// OG-319: the production application owner (the original `Application`, app/Application.cpp of
// libsanangeles.so) for the slice the native port supports today. The Win32 entry point appInit 0x2d27e2
// runs Application::InitWin32 0x2d5821, which builds the platform objects and then runs Application::Init
// 0x2d5591 and SetOrientation(GetOrientation()) (0x2d588c / 0x2d5890). Application::Init, in original order
// (llvm-objdump --mcpu=arm1136jf-s; port/build/reviews/OG-319/notes.md has the full table):
//
//   InitWin32 0x2d582a  +0x28 FileSystemWin32           the application's ResourceFileSystem (lent)
//             0x2d583a  +0x2c TouchScreenWin32          the application's TouchScreenBase (lent)
//             0x2d5848  +0x30 AccelerometerWin32        not built: no native AccelerometerWin32
//   Init      0x2d5598  +0x24 device, driver / receiver the Vulkan renderer (vulkan_device.cpp), not this class
//             0x2d55f6  ASprite::s_global_transform     spriteGlobals(): Init's (-0.375, -0.375, 0) translation
//                                                       (OG-284b, retail_sprite_globals.h)
//             0x2d55fc  +0x38 EventManager              not built here: the world session's RetailEventManager
//             0x2d565a  +0x48 CControlManager           not built here: the world session's (OG-151)
//             0x2d566a  +0x40 StateMachine::getInstance stateMachine()
//             0x2d5670  +0x50 WeaponManager             not built here: the world session's (K14)
//             0x2d5680  +0x44 StringManager             strings(): StringManager() 0x34b745, loadPack(+0x54)
//                                                       0x34bb9d, switchPack(+0x54) 0x34b315,
//                                                       loadStyles("./TextStyles.gmap") 0x34bd51
//             0x2d56a8  +0x4c CHudManager               OG-398: startup_loop.cpp's application RetailHud over
//                                                       ./huds.bsprite (built after this class, before the
//                                                       menu), bound with bindHud; Preferences reads it
//                                                       through hudModes() (RetailApplicationHud)
//             0x2d56b4  ScriptManager::getInstance()->setup() 0x33ea89: the ScriptManager is the world
//                                                       session's RetailSessionHost with its setup objects
//                                                       (bindScriptManager below); OG-398: its +0x4e byte
//                                                       (ctor 0x33cfc6) is scriptManagerTutorials()
//             0x2d56c0  RegisterForUpdate / RegisterForDrawingInScene: the owners above
//             0x2d56ea  srand48, +0x58 = 60, AchievementManager load / init: startup_loop.cpp's own owners
//             0x2d5708  MenuManager::getInstance()->setup(+0x54 == 5) 0x2e574d: menu_runtime's
//                                                       MenuRuntime (constructed by startup_loop.cpp after the splash
//                                                       fade; bound here with bindMenu)
//             0x2d571c  FileManager::Init, Preferences::LoadAndApply: main.cpp (block 2's language); OG-640:
//                       enableAsianFont / preloadGlyphs of block 2, or of Init's own 0x2d57a8..0x2d57c2 when it returns
//                       false: MenuRuntime's constructor (menu_runtime.cpp); OG-647: every other block, loadPreferences()
//             0x2d573a  switchState<GSMoviePlayer> 0x2d456d: startup_loop.cpp's startup frames on stateMachine()
//             0x2d5750  s_materialRenderer = new CCustomMaterialRenderer_VERTEX_COLOR_ALPHA: not built here
//   InitWin32 0x2d588c  orientation().initWin32(): SetOrientation(GetOrientation())
//
// GSLoading::m_background 0x4b6ee8 (the ASprite GSLoading::ctor 0x2e2ce5 creates and only GSLoading::LoadingPaused
// / LoadingResumed replace) is a .bss static of the application's lifetime: loadingScreen() owns it (OG-284b), lent
// to a world session as RetailWorldSessionOwners::loadingScreen.
//
// The members are declared (so constructed) in that order. The GS* menu states' callees
// (RetailGSMenusHost, retail_gs_menus.h) are gsMenus(), bound into states() with
// RetailApplicationStates::bindMenus at construction: every callee whose original owner this application
// holds is routed to it; the others (PlayerTest, Vehicle, AchievementManager, the 2D driver, an unbound
// CHudManager / SoundManager / CameraManager (bindWorldOwners), ScriptManager or MenuManager) throw
// std::logic_error naming the original call, the owner and why it is not reachable here.

#include "StateMachine.h"
#include "retail_gs3d_orientation.h"
#include "retail_gs_menus.h"
#include "retail_loading_screen.h"
#include "retail_sprite_globals.h"
#include "retail_text.h"

#include <array>
#include <functional>
#include <optional>
#include <utility>
#include <cstdint>
#include <memory>

class FileSystemBase;
class ResourceFileSystem;
class RetailApplicationStates; // retail_state_machine.h
class RetailAudio;         // retail_audio.h
class RetailCameraManager; // retail_camera.h
class RetailHud;           // retail_hud.h
class RetailMenuHost;
class RetailMenuManager;
class RetailWorldHud; // world_host_hud.h
class RetailHudModes; // world_host_hud.h
class RetailVideoDriver2D; // retail_video_rect.h
class RetailWorldPreferences; // world_host_save.h
class RetailWorldScriptManagerInstance;
class RetailScriptManagerTutorials;     // world_host_script_manager.h
class RetailScriptManagerTutorialsWord; // world_host_script_manager.h
class TouchScreenBase;
struct RetailVideoDriverState; // world_host_boundary.h

struct RetailApplicationOwners {
    FileSystemBase &files;        // Application +0x28 (InitWin32 0x2d5830 FileSystemWin32)
    TouchScreenBase &touchScreen; // Application +0x2c (InitWin32 0x2d5840 TouchScreenWin32)
    RetailLanguage language;      // Application +0x54 (the StringManager pack, StringManager::LANGUAGES order)
    // Application::GetScreenDimensions 0x2d483d: the video driver's screen size {width, height}.
    std::array<std::int32_t, 2> screenDimensions;
};

class RetailApplication;

// OG-288: the GS* menu callees whose original owners Application::Init builds but RetailApplication does not hold
// while the OG-284 retail-session switch exists: PlayerTest::GetPlayer 0x300dc9 and its Vehicle, and
// AchievementManager::s_achievementManager. application_world.cpp's ApplicationWorld (the switch-on path) holds them with the
// world session and binds this view (RetailApplicationGSMenus::bindWorldRows); OG-290 moves the owners into
// RetailApplication and removes the binding. Each method is the RetailGSMenusHost row of the same name. OG-353: the
// CHudManager / SoundManager / CameraManager rows are not here: RetailApplicationGSMenus calls those owners itself
// (RetailApplicationGSMenus::bindWorldOwners).
class RetailApplicationWorldRows {
  public:
    virtual ~RetailApplicationWorldRows() = default;
    virtual void stopPlayer() = 0;                         // PlayerTest::Stop 0x301a3d
    virtual RetailVehicle *playerVehicle() = 0;             // PlayerTest::getVehicle 0x301231
    virtual std::int32_t playerAmbientSound() = 0;          // PlayerTest::getAmbientSound 0x300e0d
    virtual void subPlayerCash(std::int32_t amount) = 0;    // PlayerTest::subCash 0x30189d
    virtual void stopVehicle(RetailVehicle &) = 0;          // Vehicle::Stop 0x309ead
    virtual void repairVehicle(RetailVehicle &) = 0;        // Vehicle::repair 0x30b9a5
    virtual void updateCarSounds(RetailVehicle &) = 0;      // Vehicle::UpdateCarSounds 0x30822d
    virtual void immobilizeVehicle(RetailVehicle &) = 0;    // Vehicle::immobilize 0x30a231
    virtual void mobilizeVehicle(RetailVehicle &) = 0;      // Vehicle::mobilize 0x30a3e5
    virtual void recordRepair(std::int32_t amount) = 0;     // AchievementManager::recordRepair 0x345ac5
};

// The production RetailGSMenusHost: GSInGameMenu / GSWeaponShopMenu / GSCarRepairMenu / GSCarRentalMenu /
// GSFade's callees over the application's owners.
class RetailApplicationGSMenus final : public RetailGSMenusHost {
  public:
    explicit RetailApplicationGSMenus(RetailApplication &application) : app(application) {}
    RetailApplicationGSMenus(const RetailApplicationGSMenus &) = delete;
    RetailApplicationGSMenus &operator=(const RetailApplicationGSMenus &) = delete;

    // OG-288: the PlayerTest / Vehicle / AchievementManager rows go through rows while bound (nullptr unbinds);
    // unbound, they throw std::logic_error naming the callee.
    void bindWorldRows(RetailApplicationWorldRows *rows) { worldRows = rows; }
    // OG-353: the application owners of the CHudManager / SoundManager / CameraManager rows, which application_world.cpp's
    // ApplicationWorld builds while the OG-284 switch exists (OG-290 moves them into RetailApplication):
    //   hud     CHudManager (Application +0x4c, Application::Init 0x2d56a8): the K11 RetailWorldHud over the
    //           application's RetailHud with bIsInCutscene, CDrivingHud::show's Player read and the control
    //           objects (CHudManager::hide 0x323d69 / show 0x3235b1 / lock 0x3235e5 / unlock 0x3235ed)
    //   audio   SoundManager::getInstance: the application's RetailAudio (pauseAllSounds 0x353349,
    //           resumeAllSounds 0x352dc9, the +0x8c-bracketed playEx 0x352b69)
    //   camera  CameraManager::getInstance 0x332539 (setTouchScreenInputs 0x331de5)
    // The three are bound together; three nullptr unbind. Unbound, those rows throw std::logic_error naming the
    // callee; a partial binding throws std::invalid_argument.
    void bindWorldOwners(RetailWorldHud *hud, RetailAudio *audio, RetailCameraManager *camera);
    // OG-361: Application +0x24's video driver as the GS* states' draw2d reaches it (device vt+0x18 getVideoDriver,
    // then draw2DRectangle vt+0xc8): the 2D state of Application::_Draw's overlays, which application_world.cpp's ApplicationWorld
    // owns while the OG-284 switch exists; nullptr unbinds. Unbound, bindVideoDriver / drawRectangle throw
    // std::logic_error; drawRectangle outside the driver's beginScene2D / endScene2D throws too.
    void bindVideoDriver2D(RetailVideoDriver2D *driver) { videoDriver2D = driver; }

    RetailGSMenuStatics &statics() override;
    void clearTouchScreen() override;
    void setDrawAll(bool drawAll) override;
    void pauseScripts() override;
    void resumeScripts() override;
    void hideHud() override;
    void showHud() override;
    void lockHud() override;
    void unlockHud() override;
    std::int32_t menuDepth() override;
    void hideMenuTexts() override;
    void showMenuTexts() override;
    void pushMenu(const char *name, bool silent) override;
    void topMenuSetVisible(bool visible) override;
    bool isCurrentMenuState(const char *name) override;
    RetailMenuState *menuState(const char *name) override;
    std::int32_t repairCost() override;
    void setDialogMessage(RetailMenuState *dialog, std::int32_t message) override;
    void setConfirmPaymentPrice(RetailMenuState *dialog, std::int32_t price) override;
    bool confirmed(RetailMenuState *confirm) override;
    void pauseAllSounds() override;
    void resumeAllSounds() override;
    void playSound(std::int32_t id, bool loop) override;
    void setCameraTouchScreenInputs(bool enabled) override;
    void stopPlayer() override;
    RetailVehicle *playerVehicle() override;
    std::int32_t playerAmbientSound() override;
    void subPlayerCash(std::int32_t amount) override;
    void stopVehicle(RetailVehicle &) override;
    void repairVehicle(RetailVehicle &) override;
    void updateCarSounds(RetailVehicle &) override;
    void immobilizeVehicle(RetailVehicle &) override;
    void mobilizeVehicle(RetailVehicle &) override;
    void recordRepair(std::int32_t amount) override;
    std::array<std::int32_t, 2> screenDimensions() override;
    void bindVideoDriver() override;
    void drawRectangle(std::uint32_t color, std::int32_t width, std::int32_t height) override;
    void popApplicationState() override;
    // OG-395: the bound CHudManager / SoundManager (bindWorldOwners) for the application's Preferences owner; unbound,
    // they throw std::logic_error naming the callee.
    RetailWorldHud &boundHud(const char *callee) { return hud(callee); }
    RetailAudio &boundAudio(const char *callee) { return audio(callee); }
    // OG-398: whether bindWorldOwners bound them (the application's Preferences owner falls back to the
    // application-lifetime CHudManager / the menu's SoundManager without a world).
    bool worldOwnersBound() const { return hudManager != nullptr; }

  private:
    RetailApplicationWorldRows &rows(const char *callee, const char *owner);
    RetailWorldHud &hud(const char *callee);
    RetailAudio &audio(const char *callee);
    RetailCameraManager &camera(const char *callee);
    RetailApplication &app;
    RetailApplicationWorldRows *worldRows = nullptr;
    RetailWorldHud *hudManager = nullptr;         // CHudManager (Application +0x4c)
    RetailAudio *soundManager = nullptr;          // SoundManager::getInstance
    RetailCameraManager *cameraManager = nullptr; // CameraManager::getInstance 0x332539
    RetailVideoDriver2D *videoDriver2D = nullptr; // Application +0x24 device vt+0x18 (bindVideoDriver2D)
};

// ---------------------------------------------------------------- OG-479: the Android hardware keys
// Application::appKeyPressed 0x2d4709 / appKeyReleased 0x2d45ad (wrapper.cpp appOnKeyDown / appOnKeyUp, the Android
// key codes: 4 KEYCODE_BACK, 82 KEYCODE_MENU) and Application::ProcessKeyEvent 0x2d40fd. A key press or release
// only posts an Irrlicht left-button event (device->postEventFromUser, the same touch path as a finger) at a fixed
// screen point, chosen by the top state's kind (StateMachine::states.back()->isKindOf):
//   type 1 (20, 313)  the menus' btnBack            type 2 (33, 33)  GS3DStuff's pause (the MiniMap)
//   type 3 (66, 240)  GSInGameMenu at its root       type 4           Menus::MainMenu::SetPause(true) on release
// Key 82: kind 16 (GSInGameMenu) with MenuManager::getDepth - iAdditionMenuDepth <= 1 -> type 1; kind 1
// (GS3DStuff) -> type 2. Key 4: kind 16: depth - iAdditionMenuDepth > 1 -> type 1, else type 3; kind 18
// (GSMainMenu): > 1 -> type 1, else type 4; kind 1 -> type 2; kind 23 (GSWeaponShopMenu) and kind 22 (GSUpsell)
// -> type 1; on release only, kind 21 (GSSplash) -> nativeNotifyPause. A press is dropped while bIsInCutscene or
// when it repeats the last pressed key (Application +lastPressedKey, -1 from the constructor 0x2d522a); a release
// is dropped while bIsInCutscene or under kind 19, and otherwise clears lastPressedKey.
class RetailApplicationKeyHost {
  public:
    virtual ~RetailApplicationKeyHost() = default;
    virtual bool topIsKindOf(std::int32_t kind) = 0;  // StateMachine +states.back() vt+0x30 isKindOf
    virtual std::int32_t menuDepth() = 0;              // MenuManager::getDepth (MenuFX +0xe4)
    virtual std::int32_t additionMenuDepth() = 0;      // iAdditionMenuDepth .bss 0x4b67ac
    virtual bool inCutscene() = 0;                     // bIsInCutscene .bss 0x4b67b0
    // IrrlichtDevice::postEventFromUser: SEvent MouseInputEvent LeftPressed / LeftReleased at (x, y).
    virtual void postTouch(std::int16_t x, std::int16_t y, bool pressed) = 0;
    // ProcessKeyEvent type 4's release: MenuManager::getState("MainMenu") -> Menus::MainMenu::SetPause(true) 0x2e7395.
    virtual void mainMenuSetPause() = 0;
    virtual void notifyPause() = 0;                    // nativeNotifyPause 0x2d1835 (GSSplash's release)
};

class RetailApplicationKeys {
  public:
    static constexpr std::int32_t keyBack = 4, keyMenu = 82; // Android KEYCODE_BACK / KEYCODE_MENU
    explicit RetailApplicationKeys(RetailApplicationKeyHost &host) : h(host) {}
    void pressed(std::int32_t key);                   // Application::appKeyPressed 0x2d4709
    void released(std::int32_t key);                  // Application::appKeyReleased 0x2d45ad
    void processKeyEvent(bool pressed, std::int32_t type); // Application::ProcessKeyEvent 0x2d40fd
    std::int32_t lastPressedKey() const { return lastKey; }

  private:
    void route(bool pressed, std::int32_t key);
    RetailApplicationKeyHost &h;
    std::int32_t lastKey = -1;
};

// StateMachine::states.back() (StateMachine +states, private in the decompiled StateMachine): the top state, or
// NULL for an empty stack. Application::appKeyPressed / appKeyReleased read it inline (StateMachine +0x10 -4,
// 0x2d4732); the decompiled StateMachine declares no accessor or friend for it.
StateBase *retailStateMachineTop(StateMachine &machine);

// The application's owners of the key callees outside RetailApplication, resolved per call (startup_loop.cpp binds them):
//   mainMenu    whether the menu runtime shows the main menu (GSMainMenu, kind 18: the port runs it in MenuRuntime with
//               no GSMainMenu state on the StateMachine)
//   inCutscene  bIsInCutscene 0x4b67b0, the world session's word (false without a world)
//   postTouch   IrrlichtDevice::postEventFromUser's left-button event: Win32TouchInput's left-button touch at the
//               screen point
// An empty owner answers false / posts nothing.
struct RetailApplicationKeyOwners {
    std::function<bool()> mainMenu;
    std::function<bool()> inCutscene;
    std::function<void(std::int16_t, std::int16_t, bool)> postTouch;
};

class RetailApplication;

// The production RetailApplicationKeyHost: the StateMachine's top state (retailStateMachineTop), MenuManager::getDepth
// (the bound menu host) and iAdditionMenuDepth of the application, and its key owners.
class RetailApplicationKeyBinding final : public RetailApplicationKeyHost {
  public:
    explicit RetailApplicationKeyBinding(RetailApplication &application) : app(application) {}
    void bind(RetailApplicationKeyOwners owners) { o = std::move(owners); }
    bool topIsKindOf(std::int32_t kind) override;
    std::int32_t menuDepth() override;
    std::int32_t additionMenuDepth() override;
    bool inCutscene() override;
    void postTouch(std::int16_t x, std::int16_t y, bool pressed) override;
    void mainMenuSetPause() override;
    void notifyPause() override;

  private:
    RetailApplication &app;
    RetailApplicationKeyOwners o;
};

// ---------------------------------------------------------------- OG-724: the pause without the focus
// What Application::Pause 0x2d4269 and Application::Resume 0x2d4e89 reach outside RetailApplication, resolved per call
// (startup_loop.cpp binds them, STATE_MACHINE.md "Pause and resume"). pause() and resume() throw std::logic_error before
// bindPauseOwners. All are needed.
struct RetailApplicationPauseOwners {
    // GLMediaPlayer.stopAllSounds, which Gangstar.pause and GameGLSurfaceView.onWindowFocusChanged(false) call first.
    std::function<void()> stopAllSounds;
    std::function<bool()> gameLoaded;    // GSLoading::isGameLoaded 0x2e2b19 (false without a world)
    std::function<void()> sampleAndSave; // SaveGame::SampleAndSave(GetDefaultFilename()) 0x344821
    std::function<std::int32_t()> missionState; // OG-739: ScriptManager +0x3c -> Mission::getState 0x335c99
    // PlayerTest::GetPlayer 0x300dc9 -> +0xf0 (nothing without a Player), and its vt+0xc PlayerTest::Stop 0x301a3d.
    std::function<std::optional<std::uint32_t>()> playerFlags;
    std::function<void()> stopPlayer;
    std::function<void()> restartClock; // Application +0x5c, lastUpdateTime = getRealTime()
    // The top state is GSSplash (kind 21) or GSMainMenu (kind 18), which the port runs without a state of its own; and
    // SoundManager::playLowFpsMusic(29, true) 0x352ba9.
    std::function<bool()> menuMusicPlays;
    std::function<void()> playMenuMusic;
};

class RetailApplication {
  public:
    // Application::InitWin32 0x2d5821 -> Application::Init 0x2d5591 -> SetOrientation(GetOrientation()), the
    // members in that order (above). Throws when "./TextStyles.gmap" is missing or malformed (loadStyles).
    explicit RetailApplication(const RetailApplicationOwners &owners);
    ~RetailApplication();
    RetailApplication(const RetailApplication &) = delete;
    RetailApplication &operator=(const RetailApplication &) = delete;

    FileSystemBase &files() { return o.files; }                 // +0x28
    TouchScreenBase &touchScreen() { return o.touchScreen; }    // +0x2c
    StateMachine &stateMachine() { return machine; }            // +0x40
    RetailStringManager &strings() { return stringManager; }    // +0x44
    std::int32_t languagePack() const { return pack; }          // +0x54
    std::array<std::int32_t, 2> screenDimensions() const { return o.screenDimensions; } // 0x2d483d
    // The video driver's textures, fog and orientation words (K02) and GS3DStuff's orientation statics.
    RetailVideoDriverState &driver() { return *driverState; }
    RetailGS3DOrientation &orientation() { return gs3dOrientation; }
    // ASprite::s_global_color .bss 0x4bb778 / s_global_transform .bss 0x4bb734 after Application::Init 0x2d55f6.
    RetailSpriteGlobals &spriteGlobals() { return spriteGlobalsObject; }
    // GSLoading::m_background 0x4b6ee8 and its GSLoading::draw 0x2e2d45 paint (RetailWorldSessionOwners::loadingScreen).
    RetailApplicationLoadingScreen &loadingScreen() { return loadingScreenObject; }
    // Application +0x68 (Application() 0x2d522a stores 0; SetDrawAll 0x2d3c95 writes it).
    // OG-358: the one owner of the byte; the GS* menus write it here and a world session's host (load step 13)
    // through drawAllWord() (RetailWorldSessionOwners::applicationDrawAll).
    bool drawAll() const { return drawAllFlag; }
    void setDrawAll(bool value) { drawAllFlag = value; }
    bool *drawAllWord() { return &drawAllFlag; }
    // iAdditionMenuDepth .bss 0x4b67ac / GSInGameMenu::s_skipFadeIn .bss 0x4b6e68.
    RetailGSMenuStatics &menuStatics() { return gsMenuStatics; }
    // pushState<GS*Menu> on stateMachine(), bound to gsMenus().
    RetailApplicationStates &states() { return *applicationStates; }
    RetailApplicationGSMenus &gsMenus() { return gsMenusHost; }

    // MenuManager::getInstance 0x2e4895 (its +0xbc MenuFX is host.menuFXStack()): the MenuRuntime the
    // application builds; nullptr unbinds. Unbound, the GS* menus' MenuManager rows throw.
    void bindMenu(RetailMenuManager *manager, RetailMenuHost *host);
    RetailMenuManager &menuManager(const char *callee);
    RetailMenuHost &menuHost(const char *callee);
    // ScriptManager::getInstance 0x33d361: the world session's ScriptManager instance (RetailSessionHost and
    // its K29 / K31 hosts); nullptr unbinds. Unbound, ScriptManager::pause / resume throw.
    void bindScriptManager(RetailWorldScriptManagerInstance *instance) { scriptManager = instance; }
    RetailWorldScriptManagerInstance &scriptManagerInstance(const char *callee);
    // OG-398: ScriptManager +0x4e (ctor 0x33cfc6: 1), application lifetime (ScriptManager::getInstance 0x33d361 is a
    // function-local static first built by Application::Init 0x2d56b4). A world session's K29 host forwards to it
    // (RetailWorldSessionOwners::scriptManagerTutorials).
    RetailScriptManagerTutorials &scriptManagerTutorials();
    // OG-398: Application +0x4c CHudManager (Application::Init 0x2d56a8): startup_loop.cpp's application RetailHud; nullptr
    // unbinds. Unbound, hudModes() throws.
    void bindHud(RetailHud *hud) { hudObject = hud; }
    RetailHud &hud(const char *callee);
    // OG-398: SoundManager::getInstance without a world: the menu runtime's SoundManager (MenuRuntime::soundManager,
    // bound by startup_loop.cpp with the menu); nullptr unbinds.
    void bindSoundManager(RetailAudio *soundManager) { menuSoundManager = soundManager; }
    // OG-395: the application's one Preferences source / target (Preferences::SampleAndSave 0x3438e5 / LoadAndApply
    // 0x343a39, world_host_save.h) over its own owners, each resolved per call: strings() (+0x44); the SoundManager
    // and CHudManager the GS* menus bind with a world (RetailApplicationGSMenus::bindWorldOwners), else (OG-398)
    // bindSoundManager's and bindHud's (RetailApplicationHud); menuManager (bindMenu); scriptManagerTutorials()
    // (+0x4e) and orientation(). An unbound owner throws naming the read. MenuRuntime::bindPreferences hands it to
    // Widgets::Volumes::OnEvent's and Widgets::Language::OnEvent's save tails.
    RetailWorldPreferences &preferences() { return *preferencesObject; }
    // OG-647: Application::Init 0x2d5732's Preferences::LoadAndApply on preferences(): blocks 0 / 1 the steering and
    // throttle modes, 3 the Show Tutorials option, 4 / 5 the bus volumes, 6 the orientation, each in the file's order.
    // Call it once the HUD, the menu and its SoundManager are bound. Block 2 is applied before, by main.cpp (the pack)
    // and MenuRuntime's constructor (the font and glyphs), which also reports a damaged file. Returns LoadAndApply's
    // value: false without a file or for a file cut short, whose earlier blocks stay applied.
    bool loadPreferences(const ResourceFileSystem &saves);
    // OG-479: Application::appKeyPressed / appKeyReleased (the Android Back / Menu keys) over this application's
    // StateMachine, MenuManager and iAdditionMenuDepth, and the owners bindKeyOwners gives.
    RetailApplicationKeys &keys() { return keysObject; }
    void bindKeyOwners(RetailApplicationKeyOwners owners) { keyBinding.bind(std::move(owners)); }
    // OG-724: Gangstar.pause -> nativePause 0x2d13f5 -> Application::Pause 0x2d4269, and Gangstar.resume -> nativeResume
    // 0x2d13d9 -> appRun 0x2d269d -> Application::Resume 0x2d4e89, for a window without the focus or minimised. A second
    // pause does nothing (Gangstar.isPaused), nor does a resume without one. The original always has a texture reload
    // pending in resume (nativeInit 0x2d1409 sets needInterruptReload when the surface comes back), so SoundManager::
    // resumeAllSounds 0x352dc9 is never reached and GlobalResumingUpdate 0x2d4bc1 ends with the music of the splash and
    // the main menu. The reload itself is Android's: a window keeps its textures (VULKAN_RECOVERY.md).
    void bindPauseOwners(RetailApplicationPauseOwners owners) { pauseOwners = std::move(owners); }
    void pause();
    void resume();
    bool paused() const { return pausedFlag; }
    // OG-739: the save of Application::Quit 0x2d4cda, 0x2d4dfc..0x2d4e22, for a player who closes the window: a loaded
    // game, unless the Mission's state is 4 (pause() has no such condition). The rest of Quit is startup_loop.cpp's
    // quitApplication, which runs after it.
    void saveOnQuit();

  private:
    RetailApplicationOwners o;
    std::int32_t pack;
    std::unique_ptr<RetailVideoDriverState> driverState; // the IVideoDriver of Application +0x24 (before Init)
    RetailSpriteGlobals spriteGlobalsObject;     // Init 0x2d55c2..0x2d55f6 (constructor: applicationInit)
    RetailApplicationLoadingScreen loadingScreenObject; // GSLoading::m_background 0x4b6ee8 (NULL until GSLoading::ctor)
    StateMachine machine;                        // +0x40
    RetailStringManager stringManager;           // +0x44
    RetailGS3DOrientation gs3dOrientation;       // GS3DStuff .data statics (InitWin32's SetOrientation)
    bool drawAllFlag = false;                    // +0x68
    RetailGSMenuStatics gsMenuStatics;
    RetailApplicationGSMenus gsMenusHost{*this};
    std::unique_ptr<RetailApplicationStates> applicationStates; // over machine
    RetailMenuManager *menuManagerObject = nullptr;
    RetailMenuHost *menuHostObject = nullptr;
    RetailWorldScriptManagerInstance *scriptManager = nullptr;
    std::unique_ptr<RetailScriptManagerTutorialsWord> tutorialsWord; // OG-398: ScriptManager +0x4e
    RetailHud *hudObject = nullptr;           // OG-398: CHudManager (bindHud)
    RetailAudio *menuSoundManager = nullptr;  // OG-398: the menu's SoundManager (bindSoundManager)
    std::unique_ptr<RetailHudModes> hudModesObject; // OG-398: RetailApplicationHud over hud()
    std::unique_ptr<RetailWorldPreferences> preferencesObject; // OG-395: over the members above
    RetailApplicationKeyBinding keyBinding{*this};             // OG-479
    RetailApplicationKeys keysObject{keyBinding};               // OG-479: +lastPressedKey
    RetailApplicationPauseOwners pauseOwners;                   // OG-724
    bool pausedFlag = false;                                    // OG-724: Gangstar.isPaused
};
