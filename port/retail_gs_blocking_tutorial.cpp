#include "retail_gs_blocking_tutorial.h"

#include <utility>

namespace {
constexpr const char *blockingTutorialMenu = "BlockingTutorial"; // .rodata 0x414c84 (GOT-relative 0xfff64c3c)
} // namespace

RetailGSBlockingTutorial::RetailGSBlockingTutorial(RetailGSBlockingTutorialHost &h, std::function<void()> released)
    : host(h), releasedCallback(std::move(released)) {}

RetailGSBlockingTutorial::~RetailGSBlockingTutorial() {
    if (releasedCallback)
        releasedCallback();
}

void RetailGSBlockingTutorial::ctor(const StateMachine *) {
    enteredFlag = true;
    host.clearTouchScreen();   // 0x2e0d00
    host.pauseScripts();       // 0x2e0d08
    host.lockHud();            // 0x2e0d12
    host.popAllMenus(false);   // 0x2e0d1c (movs r1, #0)
    menuDepth = host.menuDepth(); // 0x2e0d24; str r0, [r5, #4]
    host.hideMenuTexts();      // 0x2e0d30
    host.pushMenu(blockingTutorialMenu, false); // 0x2e0d42 (movs r2, #0)
}

void RetailGSBlockingTutorial::dtor(const StateMachine *) {
    host.showMenuTexts(); // 0x2e0cd8
    host.unlockHud();     // 0x2e0ce2
    host.resumeScripts(); // 0x2e0cea
}

void RetailGSBlockingTutorial::update(StateMachine *) {
    if (menuDepth < host.menuDepth()) // cmp r4, r0; blt (signed)
        return;
    host.popApplicationState(); // deletes this state; nothing of it is read after the call
}

RetailGSBlockingTutorial &retailPushGSBlockingTutorial(StateMachine &machine, RetailGSBlockingTutorialHost &host,
                                                       std::function<void()> released,
                                                       const std::function<void(RetailGSBlockingTutorial &)> &created) {
    auto *state = new RetailGSBlockingTutorial(host, std::move(released));
    try {
        if (created)
            created(*state);
        machine._pushState(state);
    } catch (...) {
        if (!state->entered())
            delete state; // not pushed: the pause of the state below threw
        throw;
    }
    return *state;
}
