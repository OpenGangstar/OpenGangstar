#include "retail_state_machine.h"

#include "FileSystemBase.h"
#include "IFileStream.h"
#include "retail_libgcc.h"

#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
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
    return retailF2iz(frame);                                      // __aeabi_f2iz 0x2e2d94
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

std::int32_t retailD2iz(double value) {
    if (value != value)
        return 0;
    if (value >= 2147483648.0)
        return std::numeric_limits<std::int32_t>::max();
    if (value <= -2147483649.0)
        return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(value); // truncation toward zero
}

void RetailGS3DStuff::update(StateMachine *sm) {
    // 0x2e079e Application::GetInstance (its +0x24 device, +0x38 EventManager, +0x60 / +0x64 physics
    // words are the host's); 0x2e07aa PhysicAttributes::s_world is read once here, used by the leaf.
    if (!sm)
        throw std::logic_error("GS3DStuff::update 0x2e078d: StateMachine::getTimeStamp 0x2d6195 on a NULL machine.");
    if (host.doorVehicleSet()) { // 0x2e07b4
        host.initializeDoorVehicleDriver();
        host.clearDoorVehicle();
    }
    host.updateScenePools(retailD2iz(sm->getTimeStamp())); // 0x2e07ce __aeabi_d2iz
    const std::uint32_t now = host.realTime();               // 0x2e07da..0x2e07e6, kept in [sp+0x1c]
    const std::uint32_t elapsed = now - host.lastTime();     // 0x2e07f2 subs: r10
    const auto elapsedInt = static_cast<std::int32_t>(elapsed);
    static_cast<void>(host.getCamera()); // 0x2e07fa (the result is unused)
    host.updateSpawnCenters(); // 0x2e07fe
    // 0x2e080c..0x2e0824: GetFirst(1); vt+0x6c Update(elapsed); +0xc next read after the call.
    for (auto *object = host.firstObject(1); object; object = object->next())
        object->update(elapsedInt);
    host.clearVehicles();  // 0x2e084e..0x2e085a
    host.clearPickables(); // 0x2e085c..0x2e0868
    // 0x2e0872..0x2e089a, 0x2e0b18..0x2e0b8e: the list-0 pass.
    auto *object = host.firstObject(0);
    while (object) {
        auto *kept = host.checkForDespawn(*object);
        while (kept && kept != object) { // 0x2e0888: a despawned object hands over the one to go on with
            object = kept;
            kept = host.checkForDespawn(*object);
        }
        if (!kept)
            break; // 0x2e0884 / 0x2e0898: NULL ends the walk
        auto *next = object->next(); // 0x2e0b18: +0xc read before the object's calls
        if (host.sceneNodeVisible(*object)) {
            if (host.objectType(*object) == 3) // 0x2e0b38: s_type[+0x24] == 3
                host.appendVehicle(*object);
            else
                object->update(elapsedInt); // 0x2e0b44 vt+0x6c
            if (host.objectFlags(*object) & 8u) // 0x2e0b48 / 0x2e0b74: lsls #0x1c
                host.appendPickable(*object);
        }
        object = next;
    }
    host.updatePlayer();    // 0x2e08a4
    host.stepWorld(elapsed); // 0x2e08a8..0x2e09b6
    host.stopPlayerBody();  // 0x2e09b8..0x2e09c6
    // (flags 0x400) && (playerTest + 4)->getVehicle(): the flags word and getVehicle are read again at
    // each of the two tests (0x2e09c8..0x2e09e2, 0x2e0a14..0x2e0a22 / 0x2e0b90..0x2e0b9c).
    const auto inVehicle = [this] { return (host.playerMovementFlags() & 0x400u) && host.playerHasVehicle(); };
    if (!inVehicle())
        host.updatePlayerSceneNode(); // 0x2e0ad2
    for (std::size_t index = 0; index < host.vehicleCount(); ++index) // 0x2e09e4..0x2e0a12
        host.stepVehicle(index);
    if (!inVehicle() && host.playerCarState() == 0) // 0x2e0a24..0x2e0a34
        host.checkVehicleProximity();                // 0x2e0c00
    host.checkPickableProximity();                   // 0x2e0a3c
    host.updateScripts(elapsedInt);                  // 0x2e0a46
    host.updateCamera(static_cast<float>(elapsed));  // 0x2e0a52 __aeabi_ui2f, 0x2e0a5a
    host.updateWantedLevel(static_cast<double>(elapsed)); // 0x2e0a6a __aeabi_ui2d, vt+0xc 0x2e0a76
    host.updateTrails();                             // 0x2e0a7e
    host.setLastTime(now);                           // 0x2e0a8c
    host.updateVisibility(elapsed);                  // 0x2e0a8e
    if (!drawable) {                                 // 0x2e0a94: byte +0x15
        if (word24 > 0) {                            // 0x2e0a9e: signed +0x18
            drawable = true;                         // 0x2e0aa2
            host.attachEvent(4, *this);              // 0x2e0ab0: EventManager::attach(4, this + 4)
        }
        word24 = static_cast<std::int32_t>(static_cast<std::uint32_t>(word24) + 1u); // 0x2e0ab8 adds #1
    }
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
RetailGSMenusHost &RetailApplicationStates::bound(const char *push) {
    if (!menus)
        throw std::logic_error(std::string("StateMachine::") + push +
                               " runs without a bound RetailGSMenusHost (RetailApplicationStates::bindMenus): the "
                               "state's ctor callees (TouchScreenBase, ScriptManager, CHudManager, MenuManager, "
                               "SoundManager, CameraManager, PlayerTest) have no owner on these application states.");
    return *menus;
}

RetailGSInGameMenu &RetailApplicationStates::pushInGameMenu() {
    return retailPushGSInGameMenu(sm, bound("pushState<GSInGameMenu> 0x2d40ad: GSInGameMenu::GSInGameMenu 0x2e2941"));
}

RetailGSShopMenu &RetailApplicationStates::pushWeaponShopMenu() {
    return retailPushGSShopMenu(
        sm, RetailGSShopMenu::Kind::weaponShop,
        bound("pushState<GSWeaponShopMenu> 0x305cd9: GSWeaponShopMenu::GSWeaponShopMenu 0x2e3bfd"));
}

RetailGSCarRepairMenu &RetailApplicationStates::pushCarRepairMenu() {
    return retailPushGSCarRepairMenu(
        sm, bound("pushState<GSCarRepairMenu> 0x305cf9: GSCarRepairMenu::GSCarRepairMenu 0x2e16c5"));
}

RetailGSShopMenu &RetailApplicationStates::pushCarRentalMenu() {
    return retailPushGSShopMenu(
        sm, RetailGSShopMenu::Kind::carRental,
        bound("pushState<GSCarRentalMenu> 0x305d35: GSCarRentalMenu::GSCarRentalMenu 0x2e12dd"));
}

RetailGSFade &RetailApplicationStates::pushFade() {
    return retailPushGSFade(sm, bound("pushState<GSFade> 0x346cc1: GSFade::GSFade 0x2e1be1"));
}
