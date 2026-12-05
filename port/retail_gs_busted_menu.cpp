#include "retail_gs_busted_menu.h"

#include <utility>

namespace {
constexpr const char *bribeMenu = "CopBribe"; // .rodata (GOT-relative 0xfff65220)
constexpr std::int32_t bribeMessage = 0x305f;
constexpr std::int32_t paidSound = 0xd6;     // 214
constexpr std::int32_t refusedSound = 0xdb;  // 219
} // namespace

RetailGSBustedMenu::RetailGSBustedMenu(RetailGSBustedMenuHost &h, std::function<void()> released)
    : host(h), releasedCallback(std::move(released)) {}

RetailGSBustedMenu::~RetailGSBustedMenu() {
    if (releasedCallback)
        releasedCallback();
}

void RetailGSBustedMenu::ctor(const StateMachine *) {
    enteredFlag = true;
    host.clearTouchScreen();
    host.pauseScripts();
    host.hideHud();
    menuDepth = host.menuDepth();
    keepCost = host.keepWeaponsWhenBustedCost();
    host.hideMenuTexts();
    host.setBribeDialog(bribeMessage, keepCost);
    host.pushMenu(bribeMenu, false);
}

void RetailGSBustedMenu::dtor(const StateMachine *) {
    host.showMenuTexts();
    host.showHud();
    host.resumeScripts();
}

void RetailGSBustedMenu::update(StateMachine *) {
    if (menuDepth < host.menuDepth()) // cmp r4, r0; bge (signed)
        return;
    if (host.bribeConfirmed()) {
        host.playSound(paidSound);
        host.subPlayerCash(keepCost);
    } else {
        host.playSound(refusedSound);
        host.lockAllWeapons();
        host.clearPlayerContextArmor();
    }
    host.popApplicationState(); // deletes this state; nothing of it is read after the call
}

RetailGSBustedMenu &retailPushGSBustedMenu(StateMachine &machine, RetailGSBustedMenuHost &host,
                                           std::function<void()> released,
                                           const std::function<void(RetailGSBustedMenu &)> &created) {
    auto *state = new RetailGSBustedMenu(host, std::move(released));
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
