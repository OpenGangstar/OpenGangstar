#pragma once

// OG-351: the GSBlockingTutorial application state (ui/GSBlockingTutorial.cpp), the in-game tutorial that
// pauses the scripts until the player dismisses it. Script::execute 0x33cf55's blocking ShowTutorial
// (opcode 112, 0x339dbc) pushes it after MenuManager::setTutorialIds: StateMachine::getInstance 0x2d44c5
// ->pushState<GSBlockingTutorial> 0x3391f1 (operator new(8), GSBlockingTutorial() 0x2e0c6d, _pushState
// 0x2d65dd); WantedLevelManager's wanted tutorial reaches the same push.
//
// vtable for GSBlockingTutorial 0x4a8ba0 (StateBase slots, STATE_MACHINE.md), every slot read from the ELF:
//   +0x00 ~GSBlockingTutorial 0x2e0f09    +0x04 deleting ~GSBlockingTutorial 0x2e0edd (vtable stores only)
//   +0x08 ctor 0x2e0cf5                   +0x0c dtor 0x2e0cd1
//   +0x10 pause   StateBase 0x2daca1      +0x14 resume  StateBase 0x2daca5
//   +0x18 update 0x2e0c89                 +0x1c draw    StateBase 0x2dacad
//   +0x20 draw2d  StateBase 0x2dacb1      +0x24 sleep   StateBase 0x2dacb5
//   +0x28 wakeup  StateBase 0x2dacb9      +0x2c isDrawable StateBase 0x2dacbd (true)
//   +0x30 isKindOf 0x2e0c5d (kind == 2)
// GSBlockingTutorial is not an IEventReceiver (no onEvent).
//
// 8 bytes: vtable, +4 the MenuManager depth after ctor's popAll (GSBlockingTutorial() stores 0).
//
// Every callee outside GSBlockingTutorial.cpp is a RetailGSBlockingTutorialHost method named after its
// original call. Verified by tests/retail_gs_blocking_tutorial.cpp against
// tests/retail_gs_blocking_tutorial_original.inc (port/build/reviews/OG-351/og351_oracle.py).

#include "StateMachine.h"

#include <cstdint>
#include <functional>

// The callees of GSBlockingTutorial's state methods. Each names its original call; no defaults.
class RetailGSBlockingTutorialHost {
  public:
    virtual ~RetailGSBlockingTutorialHost() = default;
    virtual void clearTouchScreen() = 0;  // Application +0x2c TouchScreenBase::clear 0x34c399
    virtual void pauseScripts() = 0;      // ScriptManager::getInstance 0x33d361 ->pause 0x33d105
    virtual void resumeScripts() = 0;     // ScriptManager::getInstance ->resume 0x33cffd
    virtual void lockHud() = 0;           // Application +0x4c CHudManager::lock 0x3235e5
    virtual void unlockHud() = 0;         // Application +0x4c CHudManager::unlock 0x3235ed
    virtual void popAllMenus(bool silent) = 0; // MenuManager::getInstance 0x2e4895 ->popAll 0x2e6461
    virtual std::int32_t menuDepth() = 0; // MenuManager::getDepth 0x2e465d
    virtual void hideMenuTexts() = 0;     // MenuManager::hideTexts 0x2e4185
    virtual void showMenuTexts() = 0;     // MenuManager::showTexts 0x2e4161
    virtual void pushMenu(const char *name, bool silent) = 0; // MenuManager::push 0x2e64bd
    // StateMachine::getInstance 0x2d44c5 (blx through the GOT, 0x2e0ca2) ->popState 0x2d63f9: the application
    // StateMachine (OG-249). It deletes this state (GSBlockingTutorial::dtor, ~GSBlockingTutorial); nothing of
    // the state is read after it.
    virtual void popApplicationState() = 0;
};

// GSBlockingTutorial (8 bytes). GSBlockingTutorial() 0x2e0c6d: the vtable and +4 = 0.
class RetailGSBlockingTutorial final : public StateBase {
  public:
    // `released` runs from the destructor (the owner forgets its live state); may be empty.
    explicit RetailGSBlockingTutorial(RetailGSBlockingTutorialHost &, std::function<void()> released = {});
    ~RetailGSBlockingTutorial() override; // ~GSBlockingTutorial 0x2e0f09 / 0x2e0edd: vtable stores only

    // 0x2e0cf5: TouchScreenBase::clear, ScriptManager::pause, CHudManager::lock, MenuManager::popAll(false);
    // +4 = getDepth; hideTexts; MenuManager::push("BlockingTutorial", false).
    void ctor(const StateMachine *) override;
    // 0x2e0cd1: MenuManager::showTexts, CHudManager::unlock, ScriptManager::resume.
    void dtor(const StateMachine *) override;
    // 0x2e0c89: popState when +4 >= getDepth (cmp r4, r0; blt: signed); nothing while a menu is above +4.
    void update(StateMachine *) override;
    bool isKindOf(int kind) override { return kind == 2; } // 0x2e0c5d

    // Field view.
    std::int32_t depth() const { return menuDepth; } // +4
    // Native: true once ctor(sm) ran (_pushState calls it after the push, so the machine owns the state).
    bool entered() const { return enteredFlag; }

  private:
    RetailGSBlockingTutorialHost &host;
    std::function<void()> releasedCallback;
    bool enteredFlag = false;
    std::int32_t menuDepth = 0; // +4
};

// StateMachine::pushState<GSBlockingTutorial> 0x3391f1: operator new(8), GSBlockingTutorial() 0x2e0c6d,
// _pushState 0x2d65dd (the state below pauses, then GSBlockingTutorial::ctor). Returns the pushed state (owned
// by the machine). `created` (may be empty) sees the new state before _pushState.
RetailGSBlockingTutorial &retailPushGSBlockingTutorial(StateMachine &, RetailGSBlockingTutorialHost &,
                                                       std::function<void()> released = {},
                                                       const std::function<void(RetailGSBlockingTutorial &)> &created = {});
