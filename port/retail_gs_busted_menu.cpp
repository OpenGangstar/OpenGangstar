#include "retail_gs_busted_menu.h"

#include "menu_runtime_fx.h"
#include "retail_menu.h"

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

namespace {
// MenuManager +0xbc: the MenuFX state stack the "CopBribe" calls run on.
RetailMenuFX &bribeMenuFX(const RetailMenuManager &manager) { return manager.renderFx().menuFXStack(); }
} // namespace

void retailGSBustedMenuSetBribeDialog(const RetailMenuManager &manager, std::int32_t message, std::int32_t price) {
    auto &fx = bribeMenuFX(manager);
    auto *bribe = retailMenuGetState(fx, bribeMenu); // 0x2e1000 (one lookup for both calls)
    retailMenuDialogSetMessage(fx, bribe, message);  // 0x2e1008
    retailMenuConfirmPaymentSetPrice(fx, price);     // 0x2e1010 (Menus::ConfirmPayment::SetPrice reads no state)
}

bool retailGSBustedMenuBribeConfirmed(const RetailMenuManager &manager) {
    return retailMenuConfirmConfirmed(retailMenuGetState(bribeMenuFX(manager), bribeMenu));
}

// OG-562: GSBustedMenu's MenuManager callees over one RetailMenuManager (retail_gs_busted_menu.h).
std::int32_t RetailGSBustedMenuMenuManagerHost::menuDepth() {
    return bribeMenuManager("MenuManager::getDepth 0x2e465d").getDepth();
}

void RetailGSBustedMenuMenuManagerHost::hideMenuTexts() {
    retailMenuHideTexts(bribeMenuManager("MenuManager::hideTexts 0x2e4185"));
}

void RetailGSBustedMenuMenuManagerHost::showMenuTexts() {
    retailMenuShowTexts(bribeMenuManager("MenuManager::showTexts 0x2e4161"));
}

void RetailGSBustedMenuMenuManagerHost::setBribeDialog(std::int32_t message, std::int32_t price) {
    retailGSBustedMenuSetBribeDialog(bribeMenuManager("MenuManager::getState 0x2e4229"), message, price);
}

void RetailGSBustedMenuMenuManagerHost::pushMenu(const char *name, bool silent) {
    bribeMenuManager("MenuManager::push 0x2e64bd").push(name, silent);
}

bool RetailGSBustedMenuMenuManagerHost::bribeConfirmed() {
    return retailGSBustedMenuBribeConfirmed(bribeMenuManager("MenuManager::getState 0x2e4229"));
}
