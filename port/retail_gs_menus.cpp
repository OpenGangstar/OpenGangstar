// OG-285b: GSInGameMenu, GSCarRentalMenu, GSWeaponShopMenu, GSCarRepairMenu and GSFade (retail_gs_menus.h),
// statement by statement from the ARM code of libsanangeles.so.
#include "retail_gs_menus.h"

#include "retail_state_machine.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace {
constexpr const char *mapMenu = "Map";                           // .rodata 0x40b608 (GSInGameMenu::update)
constexpr const char *blockingTutorialMenu = "BlockingTutorial"; // .rodata 0x414c84 (GSInGameMenu::dtor)
constexpr const char *carRepairMenu = "CarRepair";               // .rodata 0x415e24
constexpr std::int32_t carRepairMessage = 0x302b;
constexpr std::int32_t repairSound = 0xd4;  // 212
constexpr std::int32_t paidSound = 0xd6;    // 214
constexpr std::int32_t refusedSound = 0xdb; // 219

// (int)((double)timer - StateMachine::getTimeStamp()): __aeabi_i2d, __aeabi_dsub, __aeabi_d2iz.
std::int32_t elapse(std::int32_t timer, const StateMachine *sm) {
    return retailD2iz(static_cast<double>(timer) - sm->getTimeStamp());
}
} // namespace

std::int32_t retailGSMenuFadeRatio(std::int32_t timer, std::int32_t duration, const char *site) {
    if (duration == 0)
        throw std::logic_error(std::string(site) + ": __aeabi_idiv by a zero duration (__aeabi_idiv0).");
    // lsls r0, r3, #8; subs r0, r0, r3: timer * 255 in 32 bits.
    const auto scaled = static_cast<std::int32_t>(static_cast<std::uint32_t>(timer) * 255u);
    return scaled / duration;
}

RetailGSMenuState::RetailGSMenuState(RetailGSMenusHost &h, std::function<void()> released)
    : host(h), releasedCallback(std::move(released)) {}

RetailGSMenuState::~RetailGSMenuState() {
    if (releasedCallback)
        releasedCallback();
}

// The shared draw2d tail (0x2e158e / 0x2e1a80 / 0x2e26cc): Application +0x24 device vt+0x18,
// GetScreenDimensions, then vt+0xc8 draw2DRectangle(SColor(alpha, 0, 0, 0), rect(0, 0, w, h), NULL).
void RetailGSMenuState::fade(std::int32_t alpha) {
    host.bindVideoDriver();
    const auto size = host.screenDimensions();
    host.drawRectangle((static_cast<std::uint32_t>(alpha) & 0xffu) << 24, size[0], size[1]);
}

// ---------------------------------------------------------------- GSInGameMenu
RetailGSInGameMenu::RetailGSInGameMenu(RetailGSMenusHost &h, std::function<void()> released)
    : RetailGSMenuState(h, std::move(released)) {}

void RetailGSInGameMenu::ctor(const StateMachine *) {
    enteredFlag = true;
    depthWord = host.menuDepth();                 // 0x2e28de
    host.statics().additionMenuDepth = depthWord; // 0x2e28ec: iAdditionMenuDepth
    durationWord = timerWord = 150;               // 0x2e28f0
    phaseWord = 0;
    host.pauseScripts();                          // 0x2e2902
    host.hideMenuTexts();                         // 0x2e290a
    host.pauseAllSounds();                        // 0x2e2914
    host.lockHud();                               // 0x2e291a
    host.clearTouchScreen();                      // 0x2e2920
    host.setCameraTouchScreenInputs(false);       // 0x2e292a
}

void RetailGSInGameMenu::dtor(const StateMachine *) {
    host.showMenuTexts();                         // 0x2e288c
    host.resumeScripts();                         // 0x2e289c
    if (!host.isCurrentMenuState(blockingTutorialMenu)) // 0x2e28aa
        host.unlockHud();                         // 0x2e28b4
    host.clearTouchScreen();                      // 0x2e28ba
    host.setCameraTouchScreenInputs(true);        // 0x2e28c4
}

void RetailGSInGameMenu::update(StateMachine *sm) {
    switch (phaseWord) {
    case 0:
        timerWord = elapse(timerWord, sm); // 0x2e274a..0x2e276a
        if (timerWord > 0)
            return;
        phaseWord = 1;                       // 0x2e2830
        // OG-750, a deliberate deviation (STATE_MACHINE.md "A caption closed while the pause menu opens"): a caption that the
        // ctor counted can be closed in the 150 ms before this. The original then takes its own Map for that caption: the
        // pause ends at the next update and the Map stays open over the running game.
        if (const auto under = host.pagesUnderMap(); under < depthWord)
            host.statics().additionMenuDepth = depthWord = under;
        host.topMenuSetVisible(false);       // 0x2e283a
        host.pushMenu(mapMenu, false);       // 0x2e2848
        host.clearTouchScreen();             // 0x2e2850
        host.setDrawAll(false);              // 0x2e2858
        host.hideHud();                      // 0x2e2860
        host.clearTouchScreen();             // 0x2e286a
        return;
    case 1:
        if (host.menuDepth() > depthWord)    // 0x2e27ee: cmp r0, r3; bgt (signed)
            return;
        phaseWord = 2;                       // 0x2e27fc
        host.setDrawAll(true);               // 0x2e2800
        host.showHud();                      // 0x2e2808
        durationWord = timerWord = 350;      // 0x2e2810
        if (host.statics().skipFadeIn) {     // 0x2e2818
            timerWord = 0;
            host.statics().skipFadeIn = false;
        }
        host.topMenuSetVisible(true);        // 0x2e282a
        return;
    case 2:
        timerWord = elapse(timerWord, sm); // 0x2e277a..0x2e279a
        if (timerWord > 0)
            return;
        host.resumeAllSounds();              // 0x2e27a8
        {
            const auto ambient = host.playerAmbientSound(); // 0x2e27b4
            host.playSound(ambient, true);   // 0x2e27d2 (loop r3 = 1)
        }
        host.clearTouchScreen();             // 0x2e27de
        sm->popState();                      // 0x2e27e4: the StateMachine argument; deletes this state
        return;
    default:
        return;
    }
}

void RetailGSInGameMenu::draw2d(const StateMachine *) {
    std::int32_t alpha;
    if (phaseWord == 0)
        alpha = 255 - retailGSMenuFadeRatio(timerWord, durationWord, "GSInGameMenu::draw2d 0x2e26ad");
    else if (phaseWord == 2)
        alpha = retailGSMenuFadeRatio(timerWord, durationWord, "GSInGameMenu::draw2d 0x2e26ad");
    else
        return;
    if (alpha <= 0) // 0x2e26c8: ble
        return;
    fade(alpha);
}

// ---------------------------------------------------------------- GSCarRentalMenu / GSWeaponShopMenu
RetailGSShopMenu::RetailGSShopMenu(Kind kind, RetailGSMenusHost &h, std::function<void()> released)
    : RetailGSMenuState(h, std::move(released)), shop(kind) {}

const char *RetailGSShopMenu::menuName() const {
    return shop == Kind::carRental ? "InGameCarRental" : "InGameWeaponShop";
}

void RetailGSShopMenu::ctor(const StateMachine *) {
    enteredFlag = true;
    host.stopPlayer();                      // 0x2e1336 / 0x2e3c56: GetPlayer() vt+0xc
    host.clearTouchScreen();                // 0x2e1340 / 0x2e3c60
    host.pauseScripts();                    // 0x2e1348 / 0x2e3c68
    host.hideHud();                         // 0x2e134e / 0x2e3c6e
    host.hideMenuTexts();                   // 0x2e1356 / 0x2e3c76
    host.pushMenu(menuName(), false);       // 0x2e1368 / 0x2e3c88
    host.setCameraTouchScreenInputs(false); // 0x2e1372 / 0x2e3c92
}

void RetailGSShopMenu::dtor(const StateMachine *) {
    host.showMenuTexts();                  // 0x2e1304 / 0x2e3c24
    host.showHud();                        // 0x2e130e / 0x2e3c2e
    host.resumeScripts();                  // 0x2e1316 / 0x2e3c36
    host.setCameraTouchScreenInputs(true); // 0x2e1320 / 0x2e3c40
}

// ---------------------------------------------------------------- GSCarRepairMenu
RetailGSCarRepairMenu::RetailGSCarRepairMenu(RetailGSMenusHost &h, std::function<void()> released)
    : RetailGSMenuState(h, std::move(released)) {}

void RetailGSCarRepairMenu::ctor(const StateMachine *) {
    enteredFlag = true;
    host.clearTouchScreen();                                  // 0x2e1642
    host.pauseScripts();                                      // 0x2e164a
    host.hideHud();                                           // 0x2e1654
    depthWord = host.menuDepth();                             // 0x2e165c
    host.hideMenuTexts();                                     // 0x2e1668
    auto *dialog = host.menuState(carRepairMenu);             // 0x2e1678
    host.setDialogMessage(dialog, carRepairMessage);          // 0x2e1680
    host.setConfirmPaymentPrice(dialog, host.repairCost());   // 0x2e1688 / 0x2e1690
    host.pushMenu(carRepairMenu, false);                      // 0x2e169c
    vehicleWord = host.playerVehicle();                       // 0x2e16a8: vt+0x1c
    if (vehicleWord)
        host.stopVehicle(*vehicleWord);                       // 0x2e16b4: vt+0x70
}

void RetailGSCarRepairMenu::dtor(const StateMachine *) {
    host.showMenuTexts(); // 0x2e161c
    host.showHud();       // 0x2e1626
    host.resumeScripts(); // 0x2e162e
}

void RetailGSCarRepairMenu::update(StateMachine *sm) {
    if (depthWord < host.menuDepth()) // 0x2e188e: cmp r4, r0; bge
        return;
    timerWord = elapse(timerWord, sm); // 0x2e189c..0x2e18be
    switch (phaseWord) {
    case 0:
        if (host.confirmed(host.menuState(carRepairMenu)) && vehicleWord) { // 0x2e1940 / 0x2e1944 / 0x2e194c
            host.playSound(paidSound, false);            // 0x2e1978
            host.subPlayerCash(host.repairCost());       // 0x2e1988 / 0x2e1990
            host.recordRepair(host.repairCost());        // 0x2e19a0 / 0x2e19a8
            phaseWord = 1;                               // 0x2e19ae
            durationWord = timerWord = 250;              // 0x2e19b2
            return;
        }
        host.playSound(refusedSound, false); // 0x2e19da
        host.popApplicationState();          // 0x2e18da / 0x2e18dc: deletes this state
        return;
    case 1:
        if (timerWord >= 0) // 0x2e18f2: bge
            return;
        phaseWord = 2;
        durationWord = timerWord = 1000;     // 0x2e18fe
        host.playSound(repairSound, false);  // 0x2e1924
        if (!vehicleWord)
            throw std::logic_error("GSCarRepairMenu::update 0x2e192e: Vehicle::repair 0x30b9a5 on a NULL +0x14 "
                                   "(phase 1 is entered only with a vehicle; the original dereferences it).");
        host.repairVehicle(*vehicleWord);    // 0x2e192e
        return;
    case 2:
        if (timerWord >= 0) // 0x2e18e2
            return;
        phaseWord = 3;
        durationWord = timerWord = 250; // 0x2e18ea
        return;
    case 3:
        if (timerWord >= 0) // 0x2e18d0
            return;
        host.popApplicationState(); // 0x2e18da / 0x2e18dc: deletes this state
        return;
    default:
        return;
    }
}

void RetailGSCarRepairMenu::draw2d(const StateMachine *) {
    std::int32_t alpha;
    switch (phaseWord) {
    case 1:
        alpha = 255 - retailGSMenuFadeRatio(timerWord, durationWord, "GSCarRepairMenu::draw2d 0x2e1571");
        break;
    case 2:
        fade(255); // 0x2e158c: r6 = 0xff, no ratio
        return;
    case 3:
        alpha = retailGSMenuFadeRatio(timerWord, durationWord, "GSCarRepairMenu::draw2d 0x2e1571");
        break;
    default:
        return;
    }
    if (alpha <= 0) // 0x2e15e0: ble
        return;
    fade(alpha);
}

// ---------------------------------------------------------------- GSFade
RetailGSFade::RetailGSFade(RetailGSMenusHost &h, std::function<void()> released)
    : RetailGSMenuState(h, std::move(released)) {}

void RetailGSFade::ctor(const StateMachine *) {
    enteredFlag = true;
    host.clearTouchScreen();             // 0x2e1ba2
    host.pauseScripts();                 // 0x2e1baa
    host.hideHud();                      // 0x2e1bb4
    host.hideMenuTexts();                // 0x2e1bbc
    phaseWord = 0;                       // 0x2e1bc2
    durationWord = timerWord = 250;      // 0x2e1bc6
    vehicleWord = host.playerVehicle();  // 0x2e1bd2: vt+0x1c
    if (vehicleWord)
        host.immobilizeVehicle(*vehicleWord); // 0x2e1bda
}

void RetailGSFade::dtor(const StateMachine *) {
    host.showMenuTexts(); // 0x2e1b7c
    host.showHud();       // 0x2e1b86
    host.resumeScripts(); // 0x2e1b8e
}

void RetailGSFade::update(StateMachine *sm) {
    if (vehicleWord)
        host.updateCarSounds(*vehicleWord); // 0x2e1aee
    timerWord = elapse(timerWord, sm);      // 0x2e1af2..0x2e1b14
    switch (phaseWord) {
    case 0:
        if (timerWord >= 0) // 0x2e1b1a: blt
            return;
        phaseWord = 1;
        durationWord = timerWord = 250; // 0x2e1b48
        return;
    case 1:
        if (timerWord >= 0) // 0x2e1b28
            return;
        if (vehicleWord)
            host.mobilizeVehicle(*vehicleWord); // 0x2e1b32
        host.popApplicationState();             // 0x2e1b3c / 0x2e1b3e: deletes this state
        return;
    default:
        return;
    }
}

void RetailGSFade::draw2d(const StateMachine *) {
    std::int32_t alpha;
    if (phaseWord == 0)
        alpha = 255 - retailGSMenuFadeRatio(timerWord, durationWord, "GSFade::draw2d 0x2e1a61");
    else if (phaseWord == 1)
        alpha = retailGSMenuFadeRatio(timerWord, durationWord, "GSFade::draw2d 0x2e1a61");
    else
        return;
    if (alpha <= 0) // 0x2e1a7c: ble
        return;
    fade(alpha);
}

// ---------------------------------------------------------------- pushState<T>
namespace {
template <class T> T &pushed(StateMachine &machine, T *state) {
    try {
        machine._pushState(state);
    } catch (...) {
        if (!state->entered())
            delete state; // not pushed: the pause of the state below threw
        throw;
    }
    return *state;
}
} // namespace

RetailGSInGameMenu &retailPushGSInGameMenu(StateMachine &machine, RetailGSMenusHost &host,
                                           std::function<void()> released) {
    return pushed(machine, new RetailGSInGameMenu(host, std::move(released)));
}

RetailGSShopMenu &retailPushGSShopMenu(StateMachine &machine, RetailGSShopMenu::Kind kind, RetailGSMenusHost &host,
                                       std::function<void()> released) {
    return pushed(machine, new RetailGSShopMenu(kind, host, std::move(released)));
}

RetailGSCarRepairMenu &retailPushGSCarRepairMenu(StateMachine &machine, RetailGSMenusHost &host,
                                                 std::function<void()> released) {
    return pushed(machine, new RetailGSCarRepairMenu(host, std::move(released)));
}

RetailGSFade &retailPushGSFade(StateMachine &machine, RetailGSMenusHost &host, std::function<void()> released) {
    return pushed(machine, new RetailGSFade(host, std::move(released)));
}
