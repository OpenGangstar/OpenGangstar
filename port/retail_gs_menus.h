#pragma once

// OG-285b: the in-game menu application states of libsanangeles.so (ui/GSInGameMenu.cpp,
// ui/GSWeaponShopMenu.cpp, ui/GSCarRepairMenu.cpp, ui/GSCarRentalMenu.cpp) and the GSFade state
// (ui/GSFade.cpp) that SideMissionManager::fadeInFadeOut pushes. Each is a StateBase (STATE_MACHINE.md);
// none is an IEventReceiver. The vtables, every slot read from the ELF:
//
//   slot            GSInGameMenu   GSCarRentalMenu GSCarRepairMenu GSWeaponShopMenu GSFade
//                   0x4a8d60       0x4a8c20        0x4a8c60        0x4a8f20         0x4a8ca0
//   +0x00 ~T        0x2e2ae5       0x2e1539        0x2e1a29        0x2e3e59         0x2e1db1
//   +0x04 ~T delete 0x2e2ab9       0x2e150d        0x2e19fd        0x2e3e2d         0x2e1d85
//   +0x08 ctor      0x2e28d5       0x2e1329        0x2e1639        0x2e3c49         0x2e1b99
//   +0x0c dtor      0x2e2885       0x2e12fd        0x2e1615        0x2e3c1d         0x2e1b75
//   +0x10 pause     StateBase 0x2daca1 (all)
//   +0x14 resume    StateBase 0x2daca5 (all)
//   +0x18 update    0x2e2725       0x2e12f5 (bx)   0x2e1871        0x2e3c15 (bx)    0x2e1ad9
//   +0x1c draw      0x2e2661 (bx)  0x2e12f9 (bx)   0x2e156d (bx)   0x2e3c19 (bx)    0x2e1a5d (bx)
//   +0x20 draw2d    0x2e26ad       StateBase       0x2e1571        StateBase        0x2e1a61
//   +0x24 sleep / +0x28 wakeup / +0x2c isDrawable (true): StateBase 0x2dacb5 / 0x2dacb9 / 0x2dacbd (all)
//   +0x30 isKindOf  0x2e2651 (16)  0x2e12cd (4)    0x2e155d (5)    0x2e3bed (23)    0x2e1a4d (6)
// The destructors store the vtables only.
//
// The pushes (operator new(size), T(), StateMachine::_pushState 0x2d65dd):
//   pushState<GSInGameMenu> 0x2d40ad (0x14, GSInGameMenu() 0x2e2941: +4..+0x10 = 0)
//   pushState<GSWeaponShopMenu> 0x305cd9 (4, GSWeaponShopMenu() 0x2e3bfd: the vtable only)
//   pushState<GSCarRepairMenu> 0x305cf9 (0x18, GSCarRepairMenu() 0x2e16c5: +4..+0x14 = 0)
//   pushState<GSCarRentalMenu> 0x305d35 (4, GSCarRentalMenu() 0x2e12dd: the vtable only)
//   pushState<GSFade> 0x346cc1 (0x14, GSFade() 0x2e1be1: +8 = +0xc = 0; +4 and +0x10 are not written)
//
// Every callee outside these files is a RetailGSMenusHost method named after its original call; the
// states hold only the original control flow. Verified by tests/retail_gs_menus.cpp against
// tests/retail_gs_menus_original.inc (unicorn over the original ELF).

#include "StateMachine.h"

#include <array>
#include <cstdint>
#include <functional>

class RetailMenuState; // menu_runtime_fx.h: a MenuFX::State (MenuManager::getState)
class RetailVehicle;   // retail_vehicle.h: the Vehicle of PlayerTest::getVehicle

// Application-lifetime statics the states write.
struct RetailGSMenuStatics {
    std::int32_t additionMenuDepth = 0; // iAdditionMenuDepth .bss 0x4b67ac (Application::appKeyReleased reads it)
    bool skipFadeIn = false;            // GSInGameMenu::s_skipFadeIn .bss 0x4b6e68
};
// GSInGameMenu::skipFadeIn 0x2e2665: s_skipFadeIn = 1.
inline void retailGSInGameMenuSkipFadeIn(RetailGSMenuStatics &statics) { statics.skipFadeIn = true; }

// The callees of the five states. Each names its original call; no defaults.
class RetailGSMenusHost {
  public:
    virtual ~RetailGSMenusHost() = default;
    virtual RetailGSMenuStatics &statics() = 0;
    // ---- Application
    virtual void clearTouchScreen() = 0;          // Application +0x2c TouchScreenBase::clear 0x34c399
    virtual void setDrawAll(bool drawAll) = 0;    // Application::SetDrawAll 0x2d3c95
    // ---- ScriptManager::getInstance 0x33d361
    virtual void pauseScripts() = 0;              // ->pause 0x33d105
    virtual void resumeScripts() = 0;             // ->resume 0x33cffd
    // ---- Application +0x4c CHudManager
    virtual void hideHud() = 0;                   // CHudManager::hide 0x323d69
    virtual void showHud() = 0;                   // CHudManager::show 0x3235b1
    virtual void lockHud() = 0;                   // CHudManager::lock 0x3235e5
    virtual void unlockHud() = 0;                 // CHudManager::unlock 0x3235ed
    // ---- MenuManager::getInstance 0x2e4895
    virtual std::int32_t menuDepth() = 0;         // getDepth 0x2e465d
    // OG-750: the same number, asked where the original does not ask (retail_gs_menus.cpp). The test's host logs only
    // the original's calls.
    virtual std::int32_t pagesUnderMap() { return menuDepth(); }
    virtual void hideMenuTexts() = 0;             // hideTexts 0x2e4185
    virtual void showMenuTexts() = 0;             // showTexts 0x2e4161
    virtual void pushMenu(const char *name, bool silent) = 0; // push 0x2e64bd
    virtual void topMenuSetVisible(bool visible) = 0;         // topSetVisible 0x2e4669
    virtual bool isCurrentMenuState(const char *name) = 0;    // isCurrentState 0x2e4239
    virtual RetailMenuState *menuState(const char *name) = 0; // getState 0x2e4229 (NULL when unregistered)
    virtual std::int32_t repairCost() = 0;                    // getRepairCost 0x2e3eb9 (+0x50)
    virtual void setDialogMessage(RetailMenuState *dialog, std::int32_t message) = 0; // Menus::Dialog::SetMessage 0x2e75dd
    virtual void setConfirmPaymentPrice(RetailMenuState *dialog, std::int32_t price) = 0; // Menus::ConfirmPayment::SetPrice 0x2e8529
    virtual bool confirmed(RetailMenuState *confirm) = 0;    // Menus::Confirm::Confirmed 0x2e7385
    // ---- SoundManager (GOT getInstance 0x2d40cd)
    virtual void pauseAllSounds() = 0;            // pauseAllSounds 0x353349
    virtual void resumeAllSounds() = 0;           // resumeAllSounds 0x352dc9
    // +0x8c = 1, playEx(id, NULL, loop, 1.0f, 0, true, 1.0f, NULL) 0x352b69, +0x8c = 0.
    virtual void playSound(std::int32_t id, bool loop) = 0;
    // ---- CameraManager::getInstance 0x332539
    virtual void setCameraTouchScreenInputs(bool enabled) = 0; // ->setTouchScreenInputs 0x331de5
    // ---- PlayerTest::GetPlayer 0x300dc9
    virtual void stopPlayer() = 0;                     // vt+0xc PlayerTest::Stop 0x301a3d
    virtual RetailVehicle *playerVehicle() = 0;        // vt+0x1c PlayerTest::getVehicle 0x301231
    virtual std::int32_t playerAmbientSound() = 0;     // PlayerTest::getAmbientSound 0x300e0d
    virtual void subPlayerCash(std::int32_t amount) = 0; // PlayerTest::subCash 0x30189d
    // ---- Vehicle
    virtual void stopVehicle(RetailVehicle &) = 0;     // vt+0x70 Vehicle::Stop 0x309ead
    virtual void repairVehicle(RetailVehicle &) = 0;   // Vehicle::repair 0x30b9a5
    virtual void updateCarSounds(RetailVehicle &) = 0; // Vehicle::UpdateCarSounds 0x30822d
    virtual void immobilizeVehicle(RetailVehicle &) = 0; // Vehicle::immobilize 0x30a231
    virtual void mobilizeVehicle(RetailVehicle &) = 0;   // Vehicle::mobilize 0x30a3e5
    // AchievementManager::s_achievementManager ->recordRepair 0x345ac5.
    virtual void recordRepair(std::int32_t amount) = 0;
    // ---- draw2d
    virtual std::array<std::int32_t, 2> screenDimensions() = 0; // Application::GetScreenDimensions 0x2d483d
    virtual void bindVideoDriver() = 0; // Application +0x24 device vt+0x18 (getVideoDriver)
    // IVideoDriver vt+0xc8 draw2DRectangle(SColor color, rect<s32>(0, 0, width, height), NULL).
    virtual void drawRectangle(std::uint32_t color, std::int32_t width, std::int32_t height) = 0;
    // StateMachine::getInstance 0x2d44c5 ->popState 0x2d63f9 (GSCarRepairMenu / GSFade): the application
    // StateMachine (OG-249). It deletes the calling state; nothing of it is read after the call.
    virtual void popApplicationState() = 0;
};

// The fade overlay of GSInGameMenu / GSCarRepairMenu / GSFade::draw2d: (timer * 255) / duration
// (32-bit lsls #8, subs; __aeabi_idiv), `255 - that` for a fade from black. Drawn while alpha > 0 as
// SColor((alpha & 0xff) << 24) over (0, 0, width, height). duration 0 throws (__aeabi_idiv0).
std::int32_t retailGSMenuFadeRatio(std::int32_t timer, std::int32_t duration, const char *site);

// Shared by the states: `released` runs from the destructor (the owner forgets its live state); may be empty.
class RetailGSMenuState : public StateBase {
  public:
    ~RetailGSMenuState() override;
    // Native: true once ctor(sm) ran (_pushState calls it after the push, so the machine owns the state).
    bool entered() const { return enteredFlag; }

  protected:
    RetailGSMenuState(RetailGSMenusHost &, std::function<void()> released);
    void fade(std::int32_t alpha); // the draw2d rectangle (alpha > 0)
    RetailGSMenusHost &host;
    bool enteredFlag = false;

  private:
    std::function<void()> releasedCallback;
};

// GSInGameMenu (0x14 bytes): +4 phase, +8 timer, +0xc duration, +0x10 menu depth at ctor (OG-750: or below its Map).
class RetailGSInGameMenu final : public RetailGSMenuState {
  public:
    explicit RetailGSInGameMenu(RetailGSMenusHost &, std::function<void()> released = {});
    // 0x2e28d5: +0x10 = iAdditionMenuDepth = getDepth; +0xc = +8 = 150; +4 = 0; ScriptManager::pause,
    // hideTexts, SoundManager::pauseAllSounds, CHudManager::lock, TouchScreenBase::clear,
    // setTouchScreenInputs(false).
    void ctor(const StateMachine *) override;
    // 0x2e2885: showTexts, ScriptManager::resume, CHudManager::unlock unless isCurrentState("BlockingTutorial"),
    // TouchScreenBase::clear, setTouchScreenInputs(true).
    void dtor(const StateMachine *) override;
    // 0x2e2725: phase 0: +8 = d2iz(+8 - timestamp); at <= 0: phase 1, topSetVisible(false), push("Map", false),
    // clear, SetDrawAll(false), CHudManager::hide, clear. Phase 1: once getDepth <= +0x10: phase 2,
    // SetDrawAll(true), CHudManager::show, +0xc = +8 = 350 (+8 = 0 and s_skipFadeIn = 0 when it is set),
    // topSetVisible(true). Phase 2: +8 = d2iz(+8 - timestamp); at <= 0: resumeAllSounds, the player's
    // ambient sound (looping), clear, sm->popState() (deletes this state).
    void update(StateMachine *) override;
    void draw(const StateMachine *) override {} // 0x2e2661 (bx lr)
    // 0x2e26ad: phase 0 alpha 255 - ratio, phase 2 alpha ratio (ratio = +8 * 255 / +0xc).
    void draw2d(const StateMachine *) override;
    bool isKindOf(int kind) override { return kind == 16; } // 0x2e2651

    std::int32_t phase() const { return phaseWord; }       // +4
    std::int32_t timer() const { return timerWord; }       // +8
    std::int32_t duration() const { return durationWord; } // +0xc
    std::int32_t depth() const { return depthWord; }       // +0x10
    void setTimer(std::int32_t value) { timerWord = value; }

  private:
    std::int32_t phaseWord = 0, timerWord = 0, durationWord = 0, depthWord = 0;
};

// GSCarRentalMenu / GSWeaponShopMenu (4 bytes): ctor 0x2e1329 / 0x2e3c49: PlayerTest::Stop,
// TouchScreenBase::clear, ScriptManager::pause, CHudManager::hide, hideTexts, push(name, false),
// setTouchScreenInputs(false). dtor 0x2e12fd / 0x2e3c1d: showTexts, CHudManager::show, ScriptManager::resume,
// setTouchScreenInputs(true). update / draw are bx lr; draw2d is StateBase's. The state is popped by the
// menu's Hide (Menus::InGameCarRental::Hide 0x2e86bd / Menus::InGameWeaponShop::Hide 0x2e86dd).
class RetailGSShopMenu final : public RetailGSMenuState {
  public:
    enum class Kind { carRental, weaponShop };
    RetailGSShopMenu(Kind, RetailGSMenusHost &, std::function<void()> released = {});
    void ctor(const StateMachine *) override;
    void dtor(const StateMachine *) override;
    void update(StateMachine *) override {}     // 0x2e12f5 / 0x2e3c15 (bx lr)
    void draw(const StateMachine *) override {} // 0x2e12f9 / 0x2e3c19 (bx lr)
    bool isKindOf(int kind) override { return kind == (shop == Kind::carRental ? 4 : 23); } // 0x2e12cd / 0x2e3bed
    Kind kind() const { return shop; }
    const char *menuName() const; // "InGameCarRental" (.rodata 0x415844) / "InGameWeaponShop" (0x418720)

  private:
    Kind shop;
};

// GSCarRepairMenu (0x18 bytes): +4 phase, +8 duration, +0xc timer, +0x10 menu depth at ctor, +0x14 vehicle.
class RetailGSCarRepairMenu final : public RetailGSMenuState {
  public:
    explicit RetailGSCarRepairMenu(RetailGSMenusHost &, std::function<void()> released = {});
    // 0x2e1639: clear, ScriptManager::pause, CHudManager::hide, +0x10 = getDepth, hideTexts;
    // getState("CarRepair"): SetMessage(0x302b), SetPrice(getRepairCost()); push("CarRepair", false);
    // +0x14 = PlayerTest::getVehicle(), its Vehicle::Stop when not NULL.
    void ctor(const StateMachine *) override;
    // 0x2e1615: showTexts, CHudManager::show, ScriptManager::resume.
    void dtor(const StateMachine *) override;
    // 0x2e1871: nothing while getDepth > +0x10 (signed). Else +0xc = d2iz(+0xc - timestamp), then by phase:
    // 0: getState("CarRepair") Confirmed and a vehicle: sound 214, subCash / recordRepair(getRepairCost()),
    //    phase 1 for 250 ms; else sound 219 and popState. 1: at timer < 0, phase 2 for 1000 ms, sound 212,
    //    Vehicle::repair. 2: at timer < 0, phase 3 for 250 ms. 3: at timer < 0, popState.
    void update(StateMachine *) override;
    void draw(const StateMachine *) override {} // 0x2e156d (bx lr)
    // 0x2e1571: phase 1 alpha 255 - ratio, phase 2 alpha 255, phase 3 alpha ratio (ratio = +0xc * 255 / +8).
    void draw2d(const StateMachine *) override;
    bool isKindOf(int kind) override { return kind == 5; } // 0x2e155d

    std::int32_t phase() const { return phaseWord; }       // +4
    std::int32_t duration() const { return durationWord; } // +8
    std::int32_t timer() const { return timerWord; }       // +0xc
    std::int32_t depth() const { return depthWord; }       // +0x10
    RetailVehicle *vehicle() const { return vehicleWord; } // +0x14
    void setTimer(std::int32_t value) { timerWord = value; }

  private:
    std::int32_t phaseWord = 0, durationWord = 0, timerWord = 0, depthWord = 0;
    RetailVehicle *vehicleWord = nullptr;
};

// GSFade (0x14 bytes): +4 phase, +8 duration, +0xc timer, +0x10 vehicle.
class RetailGSFade final : public RetailGSMenuState {
  public:
    explicit RetailGSFade(RetailGSMenusHost &, std::function<void()> released = {});
    // 0x2e1b99: clear, ScriptManager::pause, CHudManager::hide, hideTexts; +4 = 0, +0xc = +8 = 250;
    // +0x10 = PlayerTest::getVehicle(), Vehicle::immobilize when not NULL.
    void ctor(const StateMachine *) override;
    // 0x2e1b75: showTexts, CHudManager::show, ScriptManager::resume.
    void dtor(const StateMachine *) override;
    // 0x2e1ad9: Vehicle::UpdateCarSounds when +0x10; +0xc = d2iz(+0xc - timestamp); phase 0 at timer < 0:
    // phase 1 for 250 ms; phase 1 at timer < 0: Vehicle::mobilize when +0x10, popState.
    void update(StateMachine *) override;
    void draw(const StateMachine *) override {} // 0x2e1a5d (bx lr)
    // 0x2e1a61: phase 0 alpha 255 - ratio, phase 1 alpha ratio (ratio = +0xc * 255 / +8).
    void draw2d(const StateMachine *) override;
    bool isKindOf(int kind) override { return kind == 6; } // 0x2e1a4d

    std::int32_t phase() const { return phaseWord; }       // +4
    std::int32_t duration() const { return durationWord; } // +8
    std::int32_t timer() const { return timerWord; }       // +0xc
    RetailVehicle *vehicle() const { return vehicleWord; } // +0x10
    void setTimer(std::int32_t value) { timerWord = value; }

  private:
    // +4 / +0x10 are not written by GSFade() (native 0); ctor writes both.
    std::int32_t phaseWord = 0, durationWord = 0, timerWord = 0;
    RetailVehicle *vehicleWord = nullptr;
};

// StateMachine::pushState<T>: new T(host), StateMachine::_pushState 0x2d65dd (the state below pauses, then
// T::ctor). Returns the pushed state (owned by the machine). A throw before the push deletes the state.
RetailGSInGameMenu &retailPushGSInGameMenu(StateMachine &, RetailGSMenusHost &, std::function<void()> released = {});
RetailGSShopMenu &retailPushGSShopMenu(StateMachine &, RetailGSShopMenu::Kind, RetailGSMenusHost &,
                                       std::function<void()> released = {});
RetailGSCarRepairMenu &retailPushGSCarRepairMenu(StateMachine &, RetailGSMenusHost &,
                                                 std::function<void()> released = {});
RetailGSFade &retailPushGSFade(StateMachine &, RetailGSMenusHost &, std::function<void()> released = {});
