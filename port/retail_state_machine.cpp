#include "retail_state_machine.h"

#include "FileSystemBase.h"
#include "IFileStream.h"

#include <cstdio>
#include <stdexcept>
#include <utility>

// ---------------------------------------------------------------- GSLoading
std::unique_ptr<RetailLoadingBackground> retailLoadLoadingBackground(FileSystemBase &files) {
    // GSLoading::ctor 0x2e2d22: operator new(0x34), ASprite::ASprite("./splash.bsprite") 0x349ac1
    // (.rodata 0x417578).
    const std::unique_ptr<IFileStream> file(files.openResource("./splash.bsprite"));
    if (!file)
        throw std::runtime_error("ASprite::ASprite(\"./splash.bsprite\") 0x349ac1: missing retail resource.");
    auto background = std::make_unique<RetailLoadingBackground>();
    background->sprite = readRetailSprite(*file);
    return background;
}

RetailGSLoading::RetailGSLoading(const RetailGSLoadingOwners &owners, std::function<void()> released)
    : o(owners), releasedCallback(std::move(released)) {}

RetailGSLoading::~RetailGSLoading() {
    if (releasedCallback)
        releasedCallback();
}

void RetailGSLoading::ctor(const StateMachine *) {
    enteredFlag = true;
    o.callees.disableTouchScreen();
    auto &screen = o.callees.screen();
    auto *background = screen.background();
    if (!background)
        background = &screen.createBackground();
    background->unknown33 = false;
    o.state.reset();
    o.callees.setText(7, 0x5000);
}

void RetailGSLoading::dtor(const StateMachine *) {
    o.callees.setText(7, -1);
    o.callees.setText(8, static_cast<const char *>(nullptr));
    o.callees.setGameLoaded(); // GSLoading::s_bGameLoaded = 1 (0x2e2cc2)
    o.callees.clearTouchScreen();
    o.callees.enableTouchScreen();
}

void RetailGSLoading::update(StateMachine *) {
    // At step 17 RetailLoadingHost::enterGame runs switchState<GS3DStuff>, which deletes this object;
    // nothing of `this` is read after the call (the step / percent words are the owner's).
    o.callees.loadingUpdate(o.state);
}

std::int32_t RetailGSLoading::progressFrame(std::int32_t percent) {
    const float frame = static_cast<float>(percent) / 5.0f + 2.0f; // .word 0x40a00000, 0x40000000
    return static_cast<std::int32_t>(frame);                       // __aeabi_f2iz (truncation)
}

void RetailGSLoading::draw(const StateMachine *) {
    auto &screen = o.callees.screen();
    auto *background = screen.background();
    if (!background)
        throw std::logic_error("GSLoading::draw 0x2e2d45 before GSLoading::ctor created m_background (original NULL).");
    screen.beginDraw();
    screen.paintFrame(*background, 0, 0, 0, 0);
    screen.paintFrame(*background, 1, 0, 0, 0);
    screen.paintFrame(*background, progressFrame(o.state.percent()), 0, 0, 0);
    screen.endDraw();
}

// ---------------------------------------------------------------- GS3DStuff
RetailGS3DStuff::RetailGS3DStuff(RetailGS3DStuffHost &h, std::function<void()> released)
    : host(h), releasedCallback(std::move(released)) {}

RetailGS3DStuff::~RetailGS3DStuff() {
    host.events().detach(4, this);
    if (releasedCallback)
        releasedCallback();
}

void RetailGS3DStuff::ctor(const StateMachine *) {
    enteredFlag = true;
    const auto ambient = host.playerAmbientSound();
    host.playAmbientSound(ambient);
    host.showHud();
    host.clearTouchScreen();
}

void RetailGS3DStuff::resume(const StateMachine *) {
    host.setLastTime(host.realTime());
    host.clearTouchScreen();
}

void RetailGS3DStuff::wakeup(const StateMachine *) {
    host.setLastTime(host.realTime());
    host.clearTouchScreen();
}

void RetailGS3DStuff::update(StateMachine *) {
    throw std::logic_error(
        "GS3DStuff::update 0x2e078d: the per-frame world update has no native owner (its first statements: "
        "Vehicle::initializeDriver 0x30a8bd of GS3DStuff::s_vehicle, SceneNodeManager::update 0x321421 "
        "(StateMachine timestamp), CameraManager::getCamera 0x331dd5, SpawnPoint::UpdateSpawnCenters 0x307101, "
        "the GameObjectManager list pass with GS3DStuff::checkForDespawn 0x2dd0c1, PlayerTest::Update 0x304ec9).");
}

void RetailGS3DStuff::draw(const StateMachine *) { host.renderLock(); }

void RetailGS3DStuff::onEvent(const RetailEvent &event, RetailEventManager &) {
    std::printf("%i\n", event.eventId());
    switch (event.eventId()) {
    case 4:
        std::puts("TOUCHSCREEN_PRESS");
        break;
    }
}

// ---------------------------------------------------------------- pushState<GS*Menu>
void RetailApplicationStates::pushInGameMenu() {
    throw std::logic_error("StateMachine::pushState<GSInGameMenu> 0x2d40ad: GSInGameMenu::GSInGameMenu 0x2e2941 is "
                           "unported (the GSInGameMenu state: ctor 0x2e28d5, update 0x2e2725, dtor 0x2e2885).");
}

void RetailApplicationStates::pushWeaponShopMenu() {
    throw std::logic_error("StateMachine::pushState<GSWeaponShopMenu> 0x305cd9: GSWeaponShopMenu::GSWeaponShopMenu "
                           "0x2e3bfd is unported (the GSWeaponShopMenu state: ctor 0x2e3c49, update 0x2e3c15, dtor "
                           "0x2e3c1d).");
}

void RetailApplicationStates::pushCarRepairMenu() {
    throw std::logic_error("StateMachine::pushState<GSCarRepairMenu> 0x305cf9: GSCarRepairMenu::GSCarRepairMenu "
                           "0x2e16c5 is unported (the GSCarRepairMenu state: ctor 0x2e1639, update 0x2e1871, dtor "
                           "0x2e1615).");
}

void RetailApplicationStates::pushCarRentalMenu() {
    throw std::logic_error("StateMachine::pushState<GSCarRentalMenu> 0x305d35: GSCarRentalMenu::GSCarRentalMenu "
                           "0x2e12dd is unported (the GSCarRentalMenu state: ctor 0x2e1329, update 0x2e12f5, dtor "
                           "0x2e12fd).");
}
