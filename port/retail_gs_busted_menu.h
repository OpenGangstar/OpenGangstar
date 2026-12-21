#pragma once

// OG-256: the GSBustedMenu application state (ui/GSBustedMenu.cpp), the "CopBribe" offer to keep the
// weapons after an arrest. Revive::update pushes it (StateMachine::getInstance 0x2d44c5
// ->pushState<GSBustedMenu> 0x338bc9: operator new(0xc), GSBustedMenu() 0x2e1031, _pushState 0x2d65dd).
//
// vtable for GSBustedMenu 0x4a8be0 (StateBase slots, STATE_MACHINE.md), every slot read from the ELF:
//   +0x00 ~GSBustedMenu 0x2e12a9       +0x04 deleting ~GSBustedMenu 0x2e127d (vtable stores only)
//   +0x08 ctor 0x2e0fb5                +0x0c dtor 0x2e0f91
//   +0x10 pause   StateBase 0x2daca1   +0x14 resume  StateBase 0x2daca5
//   +0x18 update 0x2e11a5              +0x1c draw 0x2e0f3d (bx lr)
//   +0x20 draw2d 0x2e0f41 (bx lr)      +0x24 sleep   StateBase 0x2dacb5
//   +0x28 wakeup  StateBase 0x2dacb9   +0x2c isDrawable StateBase 0x2dacbd (true)
//   +0x30 isKindOf 0x2e0f2d (kind == 3)
// GSBustedMenu is not an IEventReceiver (no onEvent).
//
// 12 bytes: vtable, +4 the keep-weapons cost (written by ctor only), +8 the MenuManager depth at ctor.
//
// Every callee outside GSBustedMenu.cpp is a RetailGSBustedMenuHost method named after its original
// call. Verified by tests/retail_gs_failure.cpp against tests/retail_gs_failure_original.inc.

#include "StateMachine.h"

#include <cstdint>
#include <functional>

// The callees of GSBustedMenu's state methods. Each names its original call; no defaults.
class RetailGSBustedMenuHost {
  public:
    virtual ~RetailGSBustedMenuHost() = default;
    virtual void clearTouchScreen() = 0;      // Application +0x2c TouchScreenBase::clear 0x34c399
    virtual void pauseScripts() = 0;          // ScriptManager::getInstance 0x33d361 ->pause 0x33d105
    virtual void resumeScripts() = 0;         // ScriptManager::getInstance ->resume 0x33cffd
    virtual void hideHud() = 0;               // Application +0x4c CHudManager::hide 0x323d69
    virtual void showHud() = 0;               // Application +0x4c CHudManager::show 0x3235b1
    virtual std::int32_t menuDepth() = 0;     // MenuManager::getInstance 0x2e4895 ->getDepth 0x2e465d
    virtual void hideMenuTexts() = 0;         // MenuManager::hideTexts 0x2e4185
    virtual void showMenuTexts() = 0;         // MenuManager::showTexts 0x2e4161
    // MenuManager::getState("CopBribe") 0x2e4229 (one call), then Menus::Dialog::SetMessage(message) 0x2e75dd
    // and Menus::ConfirmPayment::SetPrice(price) 0x2e8529 on it.
    virtual void setBribeDialog(std::int32_t message, std::int32_t price) = 0;
    virtual void pushMenu(const char *name, bool silent) = 0; // MenuManager::push 0x2e64bd
    // MenuManager::getState("CopBribe") 0x2e4229 ->Menus::Confirm::Confirmed 0x2e7385.
    virtual bool bribeConfirmed() = 0;
    virtual std::int32_t keepWeaponsWhenBustedCost() = 0; // Application +0x50 WeaponManager 0x331a09
    virtual void lockAllWeapons() = 0;        // Application +0x50 WeaponManager::lockAllWeapons 0x3319a1
    // SoundManager::getInstance 0x2d40cd: +0x8c = 1, playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL)
    // 0x352b69, +0x8c = 0.
    virtual void playSound(std::int32_t id) = 0;
    virtual void subPlayerCash(std::int32_t amount) = 0; // PlayerTest::GetPlayer 0x300dc9 ->subCash 0x30189d
    virtual void clearPlayerContextArmor() = 0; // PlayerTest::GetPlayer: +0x1fc[+0x1ac] = 0 (setContextArmor(0))
    // StateMachine::getInstance 0x2d44c5 ->popState 0x2d63f9: the application StateMachine (OG-249). It
    // deletes this state (GSBustedMenu::dtor, ~GSBustedMenu); nothing of the state is read after it.
    virtual void popApplicationState() = 0;
};

class RetailMenuManager;
// OG-562: the six MenuManager callees of GSBustedMenu (MenuManager::getInstance 0x2e4895 ->getDepth / hideTexts /
// showTexts / getState("CopBribe") + Dialog::SetMessage + ConfirmPayment::SetPrice / push / getState("CopBribe") +
// Confirm::Confirmed) answered once over an application MenuManager and its +0xbc MenuFX, for every host whose
// MenuManager is a RetailMenuManager (the world session's, CityRender's in-game MenuRuntime). The "CopBribe" state is
// then the MenuFX's Menus::CopBribe (Menus::ConfirmPayment 0x2ea221, widget 0x1c Widgets::ConfirmPayment), drawn by
// the MenuFX and answered by Widgets::Dialog::OnEvent 0x2ee061 -> Menus::Confirm::Notify 0x2e7591. The derived host
// answers the other callees and names the MenuManager it reaches. Cluster K31, as RetailGSBustedMenuHost.
// OG-596: the world session's BustedMenuStateHost (world_session.cpp: the application MenuManager) and CityRender's
// CityBustedMenuHost (vulkan.cpp: the in-game MenuRuntime's MenuManager) derive from it (WANTED.md "OG-532").
class RetailGSBustedMenuMenuManagerHost : public RetailGSBustedMenuHost {
  public:
    std::int32_t menuDepth() final;                    // MenuManager::getDepth 0x2e465d
    void hideMenuTexts() final;                        // MenuManager::hideTexts 0x2e4185 (retailMenuHideTexts)
    void showMenuTexts() final;                        // MenuManager::showTexts 0x2e4161 (retailMenuShowTexts)
    void setBribeDialog(std::int32_t message, std::int32_t price) final; // retailGSBustedMenuSetBribeDialog
    void pushMenu(const char *name, bool silent) final; // MenuManager::push 0x2e64bd
    bool bribeConfirmed() final;                       // retailGSBustedMenuBribeConfirmed

  protected:
    // MenuManager::getInstance 0x2e4895 as this host reaches it. `callee` names the original call, for a host
    // without one to throw with.
    virtual RetailMenuManager &bribeMenuManager(const char *callee) = 0;
};

// GSBustedMenu (12 bytes). GSBustedMenu() 0x2e1031: the vtable and +8 = 0 (+4 is not written: native 0).
class RetailGSBustedMenu final : public StateBase {
  public:
    // `released` runs from the destructor (the owner forgets its live state); may be empty.
    explicit RetailGSBustedMenu(RetailGSBustedMenuHost &, std::function<void()> released = {});
    ~RetailGSBustedMenu() override; // ~GSBustedMenu 0x2e12a9 / 0x2e127d: vtable stores only

    // 0x2e0fb5: TouchScreenBase::clear, ScriptManager::pause, CHudManager::hide; +8 = getDepth;
    // +4 = getKeepWeaponsWhenBustedCost; hideTexts; "CopBribe" SetMessage(0x305f), SetPrice(+4);
    // MenuManager::push("CopBribe", false).
    void ctor(const StateMachine *) override;
    // 0x2e0f91: MenuManager::showTexts, CHudManager::show, ScriptManager::resume.
    void dtor(const StateMachine *) override;
    // 0x2e11a5: nothing while getDepth > +8 (signed). Else "CopBribe" Confirmed: sound 214 and
    // subCash(+4); refused: sound 219, lockAllWeapons and the context armor cleared; then popState.
    void update(StateMachine *) override;
    void draw(const StateMachine *) override {}   // 0x2e0f3d (bx lr)
    void draw2d(const StateMachine *) override {} // 0x2e0f41 (bx lr)
    bool isKindOf(int kind) override { return kind == 3; } // 0x2e0f2d

    // Field views.
    std::int32_t cost() const { return keepCost; }    // +4
    std::int32_t depth() const { return menuDepth; }  // +8
    // Native: true once ctor(sm) ran (_pushState calls it after the push, so the machine owns the state).
    bool entered() const { return enteredFlag; }

  private:
    RetailGSBustedMenuHost &host;
    std::function<void()> releasedCallback;
    bool enteredFlag = false;
    std::int32_t keepCost = 0;  // +4
    std::int32_t menuDepth = 0; // +8
};

// StateMachine::pushState<GSBustedMenu> 0x338bc9: operator new(0xc), GSBustedMenu() 0x2e1031, _pushState
// 0x2d65dd (the state below pauses, then GSBustedMenu::ctor). Returns the pushed state (owned by the machine).
// `created` (may be empty) sees the new state before _pushState (retailPushGSFailure's contract).
RetailGSBustedMenu &retailPushGSBustedMenu(StateMachine &, RetailGSBustedMenuHost &,
                                           std::function<void()> released = {},
                                           const std::function<void(RetailGSBustedMenu &)> &created = {});

// OG-351: the "CopBribe" MenuManager calls of RetailGSBustedMenuHost over an application MenuManager, whose +0xbc
// MenuFX is RetailMenuHost::menuFXStack (the menu layer's OG-285b helpers, menu_runtime_fx.h; a host without the
// MenuFX stack throws, naming it). hideMenuTexts / showMenuTexts are retailMenuHideTexts / retailMenuShowTexts
// (menu_runtime_fx.h, OG-305) over the same MenuManager.
// GSBustedMenu::ctor 0x2e0fb5 (bl 0x2e1000 / 0x2e1008 / 0x2e1010): MenuManager::getState("CopBribe") 0x2e4229 once, then
// Menus::Dialog::SetMessage(message) 0x2e75dd and Menus::ConfirmPayment::SetPrice(price) 0x2e8529 on it.
void retailGSBustedMenuSetBribeDialog(const RetailMenuManager &, std::int32_t message, std::int32_t price);
// GSBustedMenu::update 0x2e11a5: MenuManager::getState("CopBribe") 0x2e4229 ->Menus::Confirm::Confirmed 0x2e7385
// (the byte +0x6c, tested against 0).
bool retailGSBustedMenuBribeConfirmed(const RetailMenuManager &);
