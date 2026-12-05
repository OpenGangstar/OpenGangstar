#include "retail_application.h"

#include "TouchScreenBase.h"
#include "menu_runtime_fx.h"
#include "retail_menu.h"
#include "retail_state_machine.h"
#include "world_host_boundary.h"
#include "world_host_mission_flow.h"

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

constexpr const char *noSession = "PlayerTest::GetPlayer 0x300dc9 is the world session's GS3DStuff Player, and "
                                  "the production application constructs no RetailWorldSession";
constexpr const char *noVehicle = "the Vehicle is the world session's, and the production application constructs "
                                  "no RetailWorldSession";
constexpr const char *noHud = "CHudManager (Application +0x4c, Application::Init 0x2d56ae) is not built by the "
                              "production application (vulkan.cpp CityRender::hud is the city playback's)";
constexpr const char *noSound = "SoundManager::getInstance is not an application owner in production (vulkan.cpp "
                                "CityRender::audio and MenuRuntime's preview RetailAudio are per-screen)";
constexpr const char *noCamera = "CameraManager::getInstance 0x332539 is the world session's / CityRender's "
                                 "RetailCameraManager, not an application owner in production";
constexpr const char *noAchievements = "AchievementManager::s_achievementManager is vulkan.cpp CityRender's, not an "
                                       "application owner in production";
constexpr const char *noDriver2D = "the Vulkan renderer has no IVideoDriver draw2DRectangle (vt+0xc8) path for "
                                   "application states";

} // namespace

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
                               "vulkan.cpp builds MenuRuntime after the splash fade).");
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
RetailGSMenuStatics &RetailApplicationGSMenus::statics() { return app.menuStatics(); }

// Application +0x2c TouchScreenBase::clear 0x34c399.
void RetailApplicationGSMenus::clearTouchScreen() { app.touchScreen().clear(); }

// Application::SetDrawAll 0x2d3c95: strb +0x68.
void RetailApplicationGSMenus::setDrawAll(bool drawAll) { app.setDrawAll(drawAll); }

void RetailApplicationGSMenus::pauseScripts() { app.scriptManagerInstance("ScriptManager::pause 0x33d105").pause(); }
void RetailApplicationGSMenus::resumeScripts() {
    app.scriptManagerInstance("ScriptManager::resume 0x33cffd").resume();
}

void RetailApplicationGSMenus::hideHud() { unowned("CHudManager::hide 0x323d69", noHud); }
void RetailApplicationGSMenus::showHud() { unowned("CHudManager::show 0x3235b1", noHud); }
void RetailApplicationGSMenus::lockHud() { unowned("CHudManager::lock 0x3235e5", noHud); }
void RetailApplicationGSMenus::unlockHud() { unowned("CHudManager::unlock 0x3235ed", noHud); }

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

void RetailApplicationGSMenus::pauseAllSounds() { unowned("SoundManager::pauseAllSounds 0x353349", noSound); }
void RetailApplicationGSMenus::resumeAllSounds() { unowned("SoundManager::resumeAllSounds 0x352dc9", noSound); }
void RetailApplicationGSMenus::playSound(std::int32_t, bool) { unowned("SoundManager::playEx 0x352b69", noSound); }
void RetailApplicationGSMenus::setCameraTouchScreenInputs(bool) {
    unowned("CameraManager::setTouchScreenInputs 0x331de5", noCamera);
}

void RetailApplicationGSMenus::stopPlayer() { unowned("PlayerTest::Stop 0x301a3d", noSession); }
RetailVehicle *RetailApplicationGSMenus::playerVehicle() { unowned("PlayerTest::getVehicle 0x301231", noSession); }
std::int32_t RetailApplicationGSMenus::playerAmbientSound() {
    unowned("PlayerTest::getAmbientSound 0x300e0d", noSession);
}
void RetailApplicationGSMenus::subPlayerCash(std::int32_t) { unowned("PlayerTest::subCash 0x30189d", noSession); }
void RetailApplicationGSMenus::stopVehicle(RetailVehicle &) { unowned("Vehicle::Stop 0x309ead", noVehicle); }
void RetailApplicationGSMenus::repairVehicle(RetailVehicle &) { unowned("Vehicle::repair 0x30b9a5", noVehicle); }
void RetailApplicationGSMenus::updateCarSounds(RetailVehicle &) {
    unowned("Vehicle::UpdateCarSounds 0x30822d", noVehicle);
}
void RetailApplicationGSMenus::immobilizeVehicle(RetailVehicle &) {
    unowned("Vehicle::immobilize 0x30a231", noVehicle);
}
void RetailApplicationGSMenus::mobilizeVehicle(RetailVehicle &) { unowned("Vehicle::mobilize 0x30a3e5", noVehicle); }
void RetailApplicationGSMenus::recordRepair(std::int32_t) {
    unowned("AchievementManager::recordRepair 0x345ac5", noAchievements);
}

// Application::GetScreenDimensions 0x2d483d.
std::array<std::int32_t, 2> RetailApplicationGSMenus::screenDimensions() { return app.screenDimensions(); }
void RetailApplicationGSMenus::bindVideoDriver() {
    unowned("Application +0x24 IrrlichtDevice vt+0x18 getVideoDriver", noDriver2D);
}
void RetailApplicationGSMenus::drawRectangle(std::uint32_t, std::int32_t, std::int32_t) {
    unowned("IVideoDriver vt+0xc8 draw2DRectangle", noDriver2D);
}
// StateMachine::getInstance 0x2d44c5 ->popState 0x2d63f9: Application +0x40.
void RetailApplicationGSMenus::popApplicationState() { app.stateMachine().popState(); }
