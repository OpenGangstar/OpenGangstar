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
//   Init      0x2d5598  +0x24 device, driver / receiver the Vulkan renderer (vulkan.cpp), not this class
//             0x2d55f6  ASprite::s_global_transform     spriteGlobals(): Init's (-0.375, -0.375, 0) translation
//                                                       (OG-284b, retail_sprite_globals.h)
//             0x2d55fc  +0x38 EventManager              not built here: the world session's RetailEventManager
//             0x2d565a  +0x48 CControlManager           not built here: the world session's (OG-151)
//             0x2d566a  +0x40 StateMachine::getInstance stateMachine()
//             0x2d5670  +0x50 WeaponManager             not built here: the world session's (K14)
//             0x2d5680  +0x44 StringManager             strings(): StringManager() 0x34b745, loadPack(+0x54)
//                                                       0x34bb9d, switchPack(+0x54) 0x34b315,
//                                                       loadStyles("./TextStyles.gmap") 0x34bd51
//             0x2d56a8  +0x4c CHudManager               OG-398: vulkan.cpp's application RetailHud over
//                                                       ./huds.bsprite (built after this class, before the
//                                                       menu), bound with bindHud; Preferences reads it
//                                                       through hudModes() (RetailApplicationHud)
//             0x2d56b4  ScriptManager::getInstance()->setup() 0x33ea89: the ScriptManager is the world
//                                                       session's RetailSessionHost with its setup objects
//                                                       (bindScriptManager below); OG-398: its +0x4e byte
//                                                       (ctor 0x33cfc6) is scriptManagerTutorials()
//             0x2d56c0  RegisterForUpdate / RegisterForDrawingInScene: the owners above
//             0x2d56ea  srand48, +0x58 = 60, AchievementManager load / init: vulkan.cpp's own owners
//             0x2d5708  MenuManager::getInstance()->setup(+0x54 == 5) 0x2e574d: menu_runtime's
//                                                       MenuRuntime (constructed by vulkan.cpp after the splash
//                                                       fade; bound here with bindMenu)
//             0x2d571c  FileManager::Init, Preferences::LoadAndApply: main.cpp / vulkan.cpp
//             0x2d573a  switchState<GSMoviePlayer> 0x2d456d: vulkan.cpp's startup frames on stateMachine()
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
#include <cstdint>
#include <memory>

class FileSystemBase;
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
// AchievementManager::s_achievementManager. vulkan.cpp's ApplicationWorld (the switch-on path) holds them with the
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
    // OG-353: the application owners of the CHudManager / SoundManager / CameraManager rows, which vulkan.cpp's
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
    // then draw2DRectangle vt+0xc8): the 2D state of Application::_Draw's overlays, which vulkan.cpp's ApplicationWorld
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
    // OG-398: Application +0x4c CHudManager (Application::Init 0x2d56a8): vulkan.cpp's application RetailHud; nullptr
    // unbinds. Unbound, hudModes() throws.
    void bindHud(RetailHud *hud) { hudObject = hud; }
    RetailHud &hud(const char *callee);
    // OG-398: SoundManager::getInstance without a world: the menu runtime's SoundManager (MenuRuntime::soundManager,
    // bound by vulkan.cpp with the menu); nullptr unbinds.
    void bindSoundManager(RetailAudio *soundManager) { menuSoundManager = soundManager; }
    // OG-395: the application's one Preferences source / target (Preferences::SampleAndSave 0x3438e5 / LoadAndApply
    // 0x343a39, world_host_save.h) over its own owners, each resolved per call: strings() (+0x44); the SoundManager
    // and CHudManager the GS* menus bind with a world (RetailApplicationGSMenus::bindWorldOwners), else (OG-398)
    // bindSoundManager's and bindHud's (RetailApplicationHud); menuManager (bindMenu); scriptManagerTutorials()
    // (+0x4e) and orientation(). An unbound owner throws naming the read. MenuRuntime::bindPreferences hands it to
    // Widgets::Volumes::OnEvent's and Widgets::Language::OnEvent's save tails.
    RetailWorldPreferences &preferences() { return *preferencesObject; }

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
};
