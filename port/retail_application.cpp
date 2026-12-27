#include "retail_application.h"

#include "TouchScreenBase.h"
#include "menu_runtime_fx.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_menu.h"
#include "retail_minimap.h"
#include "retail_state_machine.h"
#include "retail_video_rect.h"
#include "world_host_boundary.h"
#include "world_host_hud.h"
#include "world_host_mission_flow.h"
#include "world_host_save.h"
#include "world_host_script_manager.h"
#include "retail_hud.h"

#include <stdexcept>
#include <string>

namespace {

// ASprite's statics as Application::Init 0x2d55f6 leaves them: the static initialiser's identity overwritten with
// matrix4().setTranslation(-0.375, -0.375, 0); s_global_color is untouched (NULL).
RetailSpriteGlobals applicationInitSpriteGlobals() {
    RetailSpriteGlobals globals;
    globals.applicationInit();
    return globals;
}

// A GS* menu callee whose original owner the production application does not hold.
[[noreturn]] void unowned(const char *callee, const char *owner) {
    throw std::logic_error(std::string("RetailApplicationGSMenus: ") + callee + " has no owner on the production "
                           "application: " + owner + " (port/build/reviews/OG-319/notes.md).");
}

// OG-288: these owners exist on the retail-session path (application_world.cpp ApplicationWorld binds them with bindWorldRows);
// the default path's CityRender holds its own copies until OG-290.
constexpr const char *noSession = "PlayerTest::GetPlayer 0x300dc9 is the world session's GS3DStuff Player, and no "
                                  "RetailWorldSession is bound (RetailApplicationGSMenus::bindWorldRows)";
constexpr const char *noVehicle = "the Vehicle is the world session's, and no RetailWorldSession is bound "
                                  "(RetailApplicationGSMenus::bindWorldRows)";
// OG-353: the CHudManager / SoundManager / CameraManager rows call these owners directly (bindWorldOwners).
constexpr const char *noHud = "CHudManager (Application +0x4c, Application::Init 0x2d56ae) is application_world.cpp "
                              "ApplicationWorld's, and none is bound (RetailApplicationGSMenus::bindWorldOwners)";
constexpr const char *noSound = "SoundManager::getInstance is application_world.cpp ApplicationWorld's RetailAudio, and none is "
                                "bound (RetailApplicationGSMenus::bindWorldOwners)";
constexpr const char *noCamera = "CameraManager::getInstance 0x332539 is application_world.cpp ApplicationWorld's "
                                 "RetailCameraManager, and none is bound (RetailApplicationGSMenus::bindWorldOwners)";
constexpr const char *noAchievements = "AchievementManager::s_achievementManager is the world session's, and none is "
                                       "bound (RetailApplicationGSMenus::bindWorldRows)";
constexpr const char *noDriver2D = "the IVideoDriver 2D state is application_world.cpp ApplicationWorld's, and none is bound "
                                   "(RetailApplicationGSMenus::bindVideoDriver2D)";

} // namespace

// OG-398: Application +0x4c CHudManager as Preferences reaches it without a world: the RetailHud words
// (+0x18 steering / +0x1c throttle) and the word halves of CHudManager::setSteeringMode 0x2ebd29 / setThrottleMode
// 0x2ebc9d. Their drivingHud reshow (vt+8 isVisible, then CDrivingHud::hide / show with its Player read) is the K11
// RetailWorldHud's; without a world a visible driving HUD has no Player to read, so it throws.
class RetailApplicationHud final : public RetailHudModes {
  public:
    explicit RetailApplicationHud(RetailApplication &application) : app(application) {}
    std::int32_t steeringMode() const override { return app.hud("Preferences::SampleAndSave 0x34395a").steeringMode(); }
    std::int32_t throttleMode() const override { return app.hud("Preferences::SampleAndSave 0x34396a").throttleMode(); }
    void setThrottleMode(std::int32_t mode) override {
        auto &hud = app.hud("CHudManager::setThrottleMode 0x2ebc9d");
        hud.storeThrottleMode(mode);
        reshow(hud, "CHudManager::setThrottleMode 0x2ebc9d");
    }
    void setSteeringMode(std::int32_t mode) override {
        auto &hud = app.hud("CHudManager::setSteeringMode 0x2ebd29");
        if (const auto throttle = hud.storeSteeringMode(mode)) // GOT 0x4b4344: setThrottleMode, reshow included
            setThrottleMode(*throttle);
        reshow(hud, "CHudManager::setSteeringMode 0x2ebd29");
    }

  private:
    static void reshow(RetailHud &hud, const char *callee) {
        if (hud.drivingHudVisible())
            throw std::logic_error(std::string(callee) + ": the drivingHud reshow (CDrivingHud::show 0x3230ad's "
                                   "PlayerTest read) needs the world's K11 RetailWorldHud, and none is bound.");
    }
    RetailApplication &app;
};

// ---------------------------------------------------------------- RetailApplication
RetailApplication::RetailApplication(const RetailApplicationOwners &owners)
    : o(owners), pack(static_cast<std::int32_t>(retailLanguagePack(owners.language))),
      driverState(std::make_unique<RetailVideoDriverState>(owners.files)),
      spriteGlobalsObject(applicationInitSpriteGlobals()), loadingScreenObject(owners.files, spriteGlobalsObject),
      stringManager(owners.files),
      gs3dOrientation(driverState->orientation), applicationStates(std::make_unique<RetailApplicationStates>(machine)) {
    // Application::Init 0x2d5680..0x2d56a2: +0x44 = new StringManager; loadPack(+0x54); switchPack(+0x54);
    // loadStyles("./TextStyles.gmap") (literal 0x413db0).
    stringManager.loadPack(static_cast<unsigned>(pack));
    stringManager.switchPack(static_cast<unsigned>(pack));
    stringManager.loadStyles(retailTextStylesPath);
    // OG-285b: the GS* menu states' callees on this application's StateMachine.
    applicationStates->bindMenus(gsMenusHost);
    // Application::InitWin32 0x2d588c / 0x2d5890, after Application::Init returns.
    gs3dOrientation.initWin32();
    // OG-398: Application::Init 0x2d56b4's ScriptManager::getInstance: its +0x4e (ctor 0x33cfc6 stores 1).
    tutorialsWord = std::make_unique<RetailScriptManagerTutorialsWord>();
    hudModesObject = std::make_unique<RetailApplicationHud>(*this);
    // OG-395: the one Preferences owner over this application's owners (retail_application.h preferences()).
    preferencesObject = std::make_unique<RetailWorldPreferences>(RetailWorldPreferencesOwners{
        stringManager,
        [this]() -> RetailAudio & {
            if (gsMenusHost.worldOwnersBound() || !menuSoundManager)
                return gsMenusHost.boundAudio("RetailApplication::preferences SoundManager::getInstance");
            return *menuSoundManager;
        },
        [this]() -> RetailMenuManager & { return menuManager("MenuManager::getInstance 0x2e4895"); },
        [this]() -> RetailScriptManagerTutorials & { return *tutorialsWord; },
        [this]() -> RetailHudModes & {
            if (gsMenusHost.worldOwnersBound())
                return gsMenusHost.boundHud("RetailApplication::preferences Application +0x4c CHudManager");
            return *hudModesObject;
        },
        gs3dOrientation});
}

RetailScriptManagerTutorials &RetailApplication::scriptManagerTutorials() { return *tutorialsWord; }

bool RetailApplication::loadPreferences(const ResourceFileSystem &saves) {
    struct Target final : RetailPreferencesTarget {
        RetailPreferencesTarget &to;
        explicit Target(RetailPreferencesTarget &target) : to(target) {}
        void setSteeringMode(std::int32_t mode) override { to.setSteeringMode(mode); }
        void setThrottleMode(std::int32_t mode) override { to.setThrottleMode(mode); }
        // Block 2 ran before (retail_application.h): --language may have replaced the saved pack.
        void loadPack(std::uint32_t) override {}
        void switchPack(std::uint32_t) override {}
        void enableAsianFont(bool) override {}
        void preloadGlyphs(bool) override {}
        void setScriptFlag4e(bool value) override { to.setScriptFlag4e(value); }
        void setSfxVolume(float volume) override { to.setSfxVolume(volume); }
        void setMusicVolume(float volume) override { to.setMusicVolume(volume); }
        void setOrientation(std::int32_t value) override { to.setOrientation(value); }
    } target(*preferencesObject);
    return loadRetailPreferences(saves, target).applied;
}

RetailHud &RetailApplication::hud(const char *callee) {
    if (!hudObject)
        throw std::logic_error(std::string("RetailApplication: ") + callee +
                               ": Application +0x4c CHudManager is not bound (RetailApplication::bindHud; startup_loop.cpp "
                               "builds the application RetailHud over ./huds.bsprite).");
    return *hudObject;
}

RetailApplication::~RetailApplication() = default;

void RetailApplication::bindMenu(RetailMenuManager *manager, RetailMenuHost *host) {
    if (!manager != !host)
        throw std::invalid_argument("RetailApplication::bindMenu: MenuManager and its +0xbc host are bound together.");
    menuManagerObject = manager;
    menuHostObject = host;
}

RetailMenuManager &RetailApplication::menuManager(const char *callee) {
    if (!menuManagerObject)
        throw std::logic_error(std::string("RetailApplication: ") + callee +
                               ": MenuManager::getInstance 0x2e4895 is not bound (RetailApplication::bindMenu; "
                               "startup_loop.cpp builds MenuRuntime after the splash fade).");
    return *menuManagerObject;
}

RetailMenuHost &RetailApplication::menuHost(const char *callee) {
    if (!menuHostObject)
        throw std::logic_error(std::string("RetailApplication: ") + callee +
                               ": MenuManager +0xbc (MenuFX) is not bound (RetailApplication::bindMenu).");
    return *menuHostObject;
}

RetailWorldScriptManagerInstance &RetailApplication::scriptManagerInstance(const char *callee) {
    if (!scriptManager)
        throw std::logic_error(std::string("RetailApplication: ") + callee +
                               ": ScriptManager::getInstance 0x33d361 is not bound (RetailApplication::"
                               "bindScriptManager): the ScriptManager is the world session's RetailSessionHost "
                               "one with its K29 / K31 hosts, and the production application constructs no "
                               "RetailWorldSession.");
    return *scriptManager;
}

// ---------------------------------------------------------------- RetailApplicationGSMenus
// OG-288: the rows whose owners the switch-on ApplicationWorld holds (bindWorldRows); unbound, the callee throws.
RetailApplicationWorldRows &RetailApplicationGSMenus::rows(const char *callee, const char *owner) {
    if (!worldRows)
        unowned(callee, owner);
    return *worldRows;
}

// OG-353: the CHudManager / SoundManager / CameraManager the switch-on ApplicationWorld builds (bindWorldOwners).
void RetailApplicationGSMenus::bindWorldOwners(RetailWorldHud *hudObject, RetailAudio *audioObject,
                                               RetailCameraManager *cameraObject) {
    if (!hudObject != !audioObject || !hudObject != !cameraObject)
        throw std::invalid_argument("RetailApplicationGSMenus::bindWorldOwners: CHudManager, SoundManager and "
                                    "CameraManager are bound together.");
    hudManager = hudObject;
    soundManager = audioObject;
    cameraManager = cameraObject;
}

RetailWorldHud &RetailApplicationGSMenus::hud(const char *callee) {
    if (!hudManager)
        unowned(callee, noHud);
    return *hudManager;
}

RetailAudio &RetailApplicationGSMenus::audio(const char *callee) {
    if (!soundManager)
        unowned(callee, noSound);
    return *soundManager;
}

RetailCameraManager &RetailApplicationGSMenus::camera(const char *callee) {
    if (!cameraManager)
        unowned(callee, noCamera);
    return *cameraManager;
}

RetailGSMenuStatics &RetailApplicationGSMenus::statics() { return app.menuStatics(); }

// Application +0x2c TouchScreenBase::clear 0x34c399.
void RetailApplicationGSMenus::clearTouchScreen() { app.touchScreen().clear(); }

// Application::SetDrawAll 0x2d3c95: strb +0x68.
void RetailApplicationGSMenus::setDrawAll(bool drawAll) { app.setDrawAll(drawAll); }

void RetailApplicationGSMenus::pauseScripts() { app.scriptManagerInstance("ScriptManager::pause 0x33d105").pause(); }
void RetailApplicationGSMenus::resumeScripts() {
    app.scriptManagerInstance("ScriptManager::resume 0x33cffd").resume();
}

// CHudManager::hide 0x323d69 (activeHud vt+4, CDrivingHud::hide's accelerometer call) / show 0x3235b1
// (bIsInCutscene = false; activeHud vt+0) / lock 0x3235e5 / unlock 0x3235ed (+0xd0 byte) on Application +0x4c.
void RetailApplicationGSMenus::hideHud() { hud("CHudManager::hide 0x323d69").hide(); }
void RetailApplicationGSMenus::showHud() { hud("CHudManager::show 0x3235b1").show(); }
void RetailApplicationGSMenus::lockHud() { hud("CHudManager::lock 0x3235e5").lock(); }
void RetailApplicationGSMenus::unlockHud() { hud("CHudManager::unlock 0x3235ed").unlock(); }

// MenuManager::getDepth 0x2e465d: MenuFX +0xe4.
std::int32_t RetailApplicationGSMenus::menuDepth() { return app.menuManager("MenuManager::getDepth 0x2e465d").getDepth(); }
// MenuManager::hideTexts 0x2e4185 / showTexts 0x2e4161 on +0xbc.
void RetailApplicationGSMenus::hideMenuTexts() {
    retailMenuHideTexts(app.menuHost("MenuManager::hideTexts 0x2e4185").menuFXStack());
}
void RetailApplicationGSMenus::showMenuTexts() {
    retailMenuShowTexts(app.menuHost("MenuManager::showTexts 0x2e4161").menuFXStack());
}
void RetailApplicationGSMenus::pushMenu(const char *name, bool silent) {
    app.menuManager("MenuManager::push 0x2e64bd").push(name, silent);
}
void RetailApplicationGSMenus::topMenuSetVisible(bool visible) {
    retailMenuTopSetVisible(app.menuHost("MenuManager::topSetVisible 0x2e4669").menuFXStack(), visible);
}
bool RetailApplicationGSMenus::isCurrentMenuState(const char *name) {
    return retailMenuIsCurrentState(app.menuHost("MenuManager::isCurrentState 0x2e4239").menuFXStack(), name);
}
RetailMenuState *RetailApplicationGSMenus::menuState(const char *name) {
    return retailMenuGetState(app.menuHost("MenuManager::getState 0x2e4229").menuFXStack(), name);
}
// MenuManager::getRepairCost 0x2e3eb9: +0x50.
std::int32_t RetailApplicationGSMenus::repairCost() {
    return app.menuManager("MenuManager::getRepairCost 0x2e3eb9").repairCost;
}
void RetailApplicationGSMenus::setDialogMessage(RetailMenuState *dialog, std::int32_t message) {
    retailMenuDialogSetMessage(app.menuHost("Menus::Dialog::SetMessage 0x2e75dd").menuFXStack(), dialog, message);
}
// Menus::ConfirmPayment::SetPrice 0x2e8529 does not read its state (widget 0x1c of MenuManager +0x1a4).
void RetailApplicationGSMenus::setConfirmPaymentPrice(RetailMenuState *, std::int32_t price) {
    retailMenuConfirmPaymentSetPrice(app.menuHost("Menus::ConfirmPayment::SetPrice 0x2e8529").menuFXStack(), price);
}
bool RetailApplicationGSMenus::confirmed(RetailMenuState *confirm) { return retailMenuConfirmConfirmed(confirm); }

void RetailApplicationGSMenus::pauseAllSounds() { audio("SoundManager::pauseAllSounds 0x353349").pauseAllSounds(); }
void RetailApplicationGSMenus::resumeAllSounds() {
    audio("SoundManager::resumeAllSounds 0x352dc9").resumeAllSounds();
}
// e.g. GSInGameMenu::update 0x2e27b8..0x2e27d6 / GSCarRepairMenu 0x2e1978: SoundManager::getInstance;
// strb 1, [sm, #0x8c]; playEx(id, NULL, loop, 1.0f, 0, true, 1.0f, NULL) 0x352b69; strb 0, [sm, #0x8c]. playEx's
// return value is not read.
void RetailApplicationGSMenus::playSound(std::int32_t id, bool loop) {
    auto &sm = audio("SoundManager::playEx 0x352b69");
    sm.setUnknown140(true);
    sm.play(static_cast<unsigned>(id), loop, 1.0f);
    sm.setUnknown140(false);
}
void RetailApplicationGSMenus::setCameraTouchScreenInputs(bool enabled) {
    camera("CameraManager::setTouchScreenInputs 0x331de5").setTouchScreenInputs(enabled);
}

void RetailApplicationGSMenus::stopPlayer() {
    rows("PlayerTest::Stop 0x301a3d", noSession).stopPlayer();
}
RetailVehicle *RetailApplicationGSMenus::playerVehicle() {
    return rows("PlayerTest::getVehicle 0x301231", noSession).playerVehicle();
}
std::int32_t RetailApplicationGSMenus::playerAmbientSound() {
    return rows("PlayerTest::getAmbientSound 0x300e0d", noSession).playerAmbientSound();
}
void RetailApplicationGSMenus::subPlayerCash(std::int32_t amount) {
    rows("PlayerTest::subCash 0x30189d", noSession).subPlayerCash(amount);
}
void RetailApplicationGSMenus::stopVehicle(RetailVehicle &vehicle) {
    rows("Vehicle::Stop 0x309ead", noVehicle).stopVehicle(vehicle);
}
void RetailApplicationGSMenus::repairVehicle(RetailVehicle &vehicle) {
    rows("Vehicle::repair 0x30b9a5", noVehicle).repairVehicle(vehicle);
}
void RetailApplicationGSMenus::updateCarSounds(RetailVehicle &vehicle) {
    rows("Vehicle::UpdateCarSounds 0x30822d", noVehicle).updateCarSounds(vehicle);
}
void RetailApplicationGSMenus::immobilizeVehicle(RetailVehicle &vehicle) {
    rows("Vehicle::immobilize 0x30a231", noVehicle).immobilizeVehicle(vehicle);
}
void RetailApplicationGSMenus::mobilizeVehicle(RetailVehicle &vehicle) {
    rows("Vehicle::mobilize 0x30a3e5", noVehicle).mobilizeVehicle(vehicle);
}
void RetailApplicationGSMenus::recordRepair(std::int32_t amount) {
    rows("AchievementManager::recordRepair 0x345ac5", noAchievements).recordRepair(amount);
}

// Application::GetScreenDimensions 0x2d483d.
std::array<std::int32_t, 2> RetailApplicationGSMenus::screenDimensions() { return app.screenDimensions(); }
// Application +0x24 IrrlichtDevice vt+0x18 getVideoDriver: the read of the driver the next draw is issued on.
void RetailApplicationGSMenus::bindVideoDriver() {
    if (!videoDriver2D)
        unowned("Application +0x24 IrrlichtDevice vt+0x18 getVideoDriver", noDriver2D);
}
// OG-361: IVideoDriver vt+0xc8 draw2DRectangle(SColor color, rect(0, 0, width, height), NULL) (CCommonGLDriver
// 0x2c47c9, retail_video_rect.h).
void RetailApplicationGSMenus::drawRectangle(std::uint32_t color, std::int32_t width, std::int32_t height) {
    if (!videoDriver2D)
        unowned("IVideoDriver vt+0xc8 draw2DRectangle", noDriver2D);
    videoDriver2D->draw2DRectangle(color, {0, 0, width, height}, nullptr,
                                   "GS* menu draw2d (IVideoDriver vt+0xc8 draw2DRectangle)");
}
// StateMachine::getInstance 0x2d44c5 ->popState 0x2d63f9: Application +0x40.
void RetailApplicationGSMenus::popApplicationState() { app.stateMachine().popState(); }

// ---------------------------------------------------------------- OG-479: the Android hardware keys
namespace {
// StateMachine::states is private and the decompiled StateMachine.h declares no accessor or friend (Application reads
// StateMachine +0x10 inline at 0x2d4732); an explicit instantiation may
// name a private member, which hands its pointer to retailStateMachineTop without changing the decompiled header.
template <class Tag, typename Tag::type member> struct RetailPrivateMember {
    friend typename Tag::type retailMemberOf(Tag) { return member; }
};
struct StateMachineStates {
    using type = StateStackPrefix StateMachine::*;
    friend type retailMemberOf(StateMachineStates);
};
template struct RetailPrivateMember<StateMachineStates, &StateMachine::states>;
} // namespace

StateBase *retailStateMachineTop(StateMachine &machine)
{
    const StateStackPrefix &states = machine.*retailMemberOf(StateMachineStates{});
    return states.size() ? states.back() : nullptr;
}

void RetailApplicationKeys::pressed(std::int32_t key)
{
    // 0x2d470e: bIsInCutscene, then lastPressedKey == key; lastPressedKey = key.
    if (h.inCutscene() || lastKey == key) return;
    lastKey = key;
    route(true, key);
}

void RetailApplicationKeys::released(std::int32_t key)
{
    // 0x2d45b2: states.back()->isKindOf(19) || bIsInCutscene; lastPressedKey = -1.
    if (h.topIsKindOf(19) || h.inCutscene()) return;
    lastKey = -1;
    if (key == keyBack && !h.topIsKindOf(16) && !h.topIsKindOf(18) && !h.topIsKindOf(1) && !h.topIsKindOf(23) &&
        !h.topIsKindOf(22) && h.topIsKindOf(21)) {
        h.notifyPause(); // GSSplash: nativeNotifyPause 0x2d1835 (release only)
        return;
    }
    route(false, key);
}

void RetailApplicationKeys::route(bool pressed, std::int32_t key)
{
    // The kind tests of appKeyPressed 0x2d4709 / appKeyReleased 0x2d45ad, in their order (the first kind that matches
    // decides, as the if / else-if chain does).
    const auto rootless = [&] { return h.menuDepth() - h.additionMenuDepth() > 1; };
    if (key == keyMenu) {
        if (h.topIsKindOf(16)) {
            if (!rootless()) processKeyEvent(pressed, 1);
        } else if (h.topIsKindOf(1)) {
            processKeyEvent(pressed, 2);
        }
    } else if (key == keyBack) {
        if (h.topIsKindOf(16)) {
            processKeyEvent(pressed, rootless() ? 1 : 3);
        } else if (h.topIsKindOf(18)) {
            processKeyEvent(pressed, rootless() ? 1 : 4);
        } else if (h.topIsKindOf(1)) {
            processKeyEvent(pressed, 2);
        } else if (h.topIsKindOf(23) || h.topIsKindOf(22)) {
            processKeyEvent(pressed, 1);
        }
    }
}

void RetailApplicationKeys::processKeyEvent(bool pressed, std::int32_t type)
{
    switch (type) {
    case 1: h.postTouch(20, 313, pressed); return;  // TYPE_KEY_BACK
    case 2: h.postTouch(33, 33, pressed); return;   // TYPE_KEY_TO_IGM
    case 3: h.postTouch(66, 240, pressed); return;  // TYPE_KEY_TO_MM
    case 4:                                          // TYPE_KEY_TO_DEVICE: the release pauses the main menu
        if (!pressed) h.mainMenuSetPause();
        return;
    default: return; // "TYPE_KEY_TO_DEVICE:postEventFromUser" with no event
    }
}

bool RetailApplicationKeyBinding::topIsKindOf(std::int32_t kind)
{
    if (kind == 18 && o.mainMenu && o.mainMenu()) return true; // GSMainMenu: the menu runtime's main menu
    auto *top = retailStateMachineTop(app.stateMachine());
    return top && top->isKindOf(kind);
}

// MenuManager::getInstance 0x2e4895 ->getDepth 0x2e465d (MenuFX +0xe4).
std::int32_t RetailApplicationKeyBinding::menuDepth()
{
    return app.menuHost("Application::appKeyPressed MenuManager::getDepth 0x2e465d").depth();
}

std::int32_t RetailApplicationKeyBinding::additionMenuDepth() { return app.menuStatics().additionMenuDepth; }

bool RetailApplicationKeyBinding::inCutscene() { return o.inCutscene && o.inCutscene(); }

void RetailApplicationKeyBinding::postTouch(std::int16_t x, std::int16_t y, bool pressed)
{
    if (o.postTouch) o.postTouch(x, y, pressed);
}

// Menus::MainMenu::SetPause(true) 0x2e7395 makes Menus::MainMenu::Update call nativeNotifyPause 0x2d1835, which sends
// the Android activity to the background. A Windows window has no such activity: deliberately nothing (MENUS.md).
void RetailApplicationKeyBinding::mainMenuSetPause() {}

// nativeNotifyPause 0x2d1835 (GSSplash's Back release): the Android activity's background, none on Windows; nothing.
void RetailApplicationKeyBinding::notifyPause() {}

void RetailApplication::pause()
{
    if (!pauseOwners.stopAllSounds)
        throw std::logic_error("RetailApplication::pause: Application::Pause 0x2d4269 has no owners (bindPauseOwners).");
    if (pausedFlag) return;
    pausedFlag = true;
    pauseOwners.stopAllSounds();
    machine.sleep(); // vt+0x18 0x2d6305: every state's sleep, StateBase's empty one
    // No other condition: Application::Quit 0x2d4cd0 leaves the save out in Mission state 4, Pause does not.
    if (pauseOwners.gameLoaded()) pauseOwners.sampleAndSave();
}

void RetailApplication::resume()
{
    if (!pausedFlag) return;
    pausedFlag = false;
    auto &chud = hud("Application::Resume 0x2d4e89 CHudManager +0x4c");
    if (const auto flags = pauseOwners.playerFlags(); flags && !(*flags & 1u) && !chud.isLocked()) // 0x2d4eac, 0x2d4f86
        pauseOwners.stopPlayer();
    pauseOwners.restartClock();
    touchScreen().clear();
    machine.wakeup(); // vt+0x1c 0x2d61cd: GS3DStuff::wakeup 0x2dc32d, StateBase's empty one
    if (chud.minimap().element.isVisible() && !chud.isLocked()) // isMinimapVisible 0x323621, isLocked 0x3235f5
        states().pushInGameMenu();                              // 0x2d40ad
    else if (menuManagerObject && menuManagerObject->mapView != 0) // isInGameMenu 0x2e3f15; no MenuManager before the menu
        menuManagerObject->popTo("Map", false, true);              // 0x2d4f80
    if (pauseOwners.menuMusicPlays()) pauseOwners.playMenuMusic(); // GlobalResumingUpdate 0x2d4bc1
}

void RetailApplication::saveOnQuit()
{
    if (!pauseOwners.gameLoaded)
        throw std::logic_error("RetailApplication::saveOnQuit: Application::Quit 0x2d4cd0 has no owners (bindPauseOwners).");
    if (pauseOwners.gameLoaded() && pauseOwners.missionState() != 4) pauseOwners.sampleAndSave();
}
