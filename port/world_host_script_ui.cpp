#include "world_host_script_ui.h"

#include "retail_audio.h"
#include "retail_hud.h"
#include "retail_menu.h"
#include "retail_weapon_manager.h"
#include "world_host_hud.h"
#include "world_host_sound.h"
#include "world_host_wanted.h"
#include "world_session.h"

#include <stdexcept>

// OG-225 (K38): see world_host_script_ui.h. Every body is the original statement sequence over its native
// owner; the strict stops throw before any side effect.

namespace {
[[noreturn]] void unported(const char *method, const std::string &callee) {
    throw std::logic_error(std::string("RetailWorldScriptUi::") + method + ": " + callee + " has no native owner.");
}
} // namespace

// ---------------------------------------------------------------- production owners
RetailWorldHud &RetailWorldSessionScriptUiOwners::hud() { return s.hud(); }
RetailWeaponManager *RetailWorldSessionScriptUiOwners::weaponManager() { return s.weaponManager(); }
RetailWorldSound &RetailWorldSessionScriptUiOwners::sound() { return s.sound(); }
RetailAnimObject *RetailWorldSessionScriptUiOwners::introAnimation() {
    if (!anims.intro)
        throw std::logic_error("RetailWorldSessionScriptUiOwners: ScriptManager +0x28 (the K29 ScriptManager host) "
                               "is not bound.");
    return anims.intro();
}
RetailAnimObject *RetailWorldSessionScriptUiOwners::characterAnimation() {
    if (!anims.character)
        throw std::logic_error("RetailWorldSessionScriptUiOwners: ScriptManager +0x38 (the K29 ScriptManager host) "
                               "is not bound.");
    return anims.character();
}

// ---------------------------------------------------------------- part
static_assert(retailMenuTextSlots == 17, "MenuManager::eText has 17 slots (+0x10c texts)");

RetailWorldScriptUi::RetailWorldScriptUi(RetailScriptUiOwners &owners) : o(owners) {}
RetailWorldScriptUi::~RetailWorldScriptUi() = default;

// ---- Menu / text
void RetailWorldScriptUi::setTextId(std::int32_t slot, std::int32_t textId, std::int32_t *layout) {
    o.menu().setText(slot, textId, layout); // 0x2e564d (the bool result is discarded by every Script site)
}

void RetailWorldScriptUi::setTextString(std::int32_t slot, const std::string &text) {
    // Script sprintf's into its static buffer, then MenuManager::setText(slot, buffer, NULL) 0x2e51fd, which
    // keeps the pointer in +0x10c when it shows the text. The buffer this call passes stays alive while the
    // manager points to it; the previous one is released once the manager no longer does.
    auto &manager = o.menu();
    auto next = std::make_unique<std::string>(text);
    manager.setText(slot, next->c_str(), nullptr);
    if (slot < 0 || slot >= retailMenuTextSlots)
        return; // setText returned false without storing
    auto &kept = texts[static_cast<std::size_t>(slot)];
    if (manager.texts[static_cast<std::size_t>(slot)] == next->c_str())
        kept = std::move(next);
}

std::int32_t RetailWorldScriptUi::textId(std::int32_t slot) { return o.menu().getTextId(slot); } // 0x2e3f31

void RetailWorldScriptUi::setDialogArrow(bool visible) {
    // RenderFX::SetVisible 0x3ee2ad: Find(name); a found character gets vt+0x144(visible).
    auto &fx = o.menu().renderFx(); // MenuManager +0xbc
    if (const RetailFxRef arrow = fx.findText("dialogArrow"))
        fx.setTextVisible(arrow, visible);
}
void RetailWorldScriptUi::showDialogArrow() { setDialogArrow(true); }  // 0x2e41cd
void RetailWorldScriptUi::hideDialogArrow() { setDialogArrow(false); } // 0x2e41a9

std::int32_t RetailWorldScriptUi::dialogBottomLimit() { return o.menu().dialogBottom; } // MenuManager +0x1a0

void RetailWorldScriptUi::menuPopTo(const std::string &state, bool a, bool b) {
    o.menu().popTo(state.c_str(), a, b); // 0x2e6419
}
void RetailWorldScriptUi::menuPopAll(bool flag) { o.menu().popAll(flag); } // 0x2e6461
void RetailWorldScriptUi::menuPush(const std::string &state, bool flag) {
    o.menu().push(state.c_str(), flag); // 0x2e64bd
}
std::int32_t RetailWorldScriptUi::menuDepth() { return o.menu().getDepth(); } // 0x2e465d

std::int32_t RetailWorldScriptUi::menuStateDepth(const std::string &state) {
    unported("menuStateDepth", "MenuManager::getState(\"" + state +
                                   "\") 0x2e4229 -> MenuFX::GetState 0x3ecd89 (MenuFX +0xbc registered states; "
                                   "MenuState::GetDepth 0x2e7351 reads +0x64)");
}

void RetailWorldScriptUi::pushBlockingTutorial() {
    o.tutorial().pushBlockingTutorial(); // StateMachine::pushState<GSBlockingTutorial> 0x3391f1
}

// ---- HUD
void RetailWorldScriptUi::hudLimitToWeapon(std::int32_t weapon) {
    // CHudManager::limitToWeapon 0x323cdd.
    auto &hud = o.hud();
    RetailWeaponManager *manager = o.weaponManager(); // Application +0x50
    if (!manager)
        throw std::logic_error("RetailWorldScriptUi::hudLimitToWeapon: Application +0x50 WeaponManager is NULL "
                               "(original NULL dereference in CHudManager::limitToWeapon 0x323cdd).");
    manager->limitToWeapon(weapon, -1); // 0x331495
    hud.switchWeapon();                 // CHudManager::switchWeapon() 0x3238ad
    const bool gray = weapon != -1;     // lsrs(((id + 1) | ~id), 31)
    hud.hud().weaponSelector.grayOut(gray);      // +0xb8 AnimatedButton::grayOut 0x326e41
    hud.hud().weaponSelectorExtra.grayOut(gray); // +0xbc
}

void RetailWorldScriptUi::hudSwitchWeapon(std::int32_t weapon) { o.hud().switchWeapon(weapon); } // 0x323d19

void RetailWorldScriptUi::hudShowSpyGauge(bool show) {
    unported("hudShowSpyGauge", std::string("CHudManager::showSpyGauge(") + (show ? "true" : "false") +
                                    ") 0x323841 (CWalkingHud::showSpyGauge 0x325951 / CDrivingHud::showSpyGauge 0x322fa1: CHudManager +0x98 "
                                    "SpyGauge show / hide and the IHud +8 bit 25)");
}

void RetailWorldScriptUi::hudSetSpyGauge(float) {
    unported("hudSetSpyGauge", "CHudManager +0x98 SpyGauge Gauge::setPercentage 0x327f91 (+0x40 = (int)(+0x38 - "
                               "+0x38 * f))");
}

void RetailWorldScriptUi::hudBlink(std::int32_t element) {
    // CHudManager::blink 0x323705: `cmp r1, #6; bhi return` then the jump table.
    if (static_cast<std::uint32_t>(element) > 6)
        return;
    if (element == 6) {
        auto &hud = o.hud().hud();
        hud.weaponSelector.blink(true, false);      // +0xb8 HudElement::blink 0x328819
        hud.weaponSelectorExtra.blink(true, false); // +0xbc
        return;
    }
    static constexpr const char *components[6] = {
        "+0x24 (AnalogStick)",
        "+0x54 and +0x28",
        "+0x50, +0x34, +0x3c, +0x38 and +0x40",
        "+0x4c",
        "+0x44 (force)",
        "+0x48 (force)",
    };
    unported("hudBlink", "CHudManager::blink(" + std::to_string(element) + ") 0x323705: HudElement::blink 0x328819 of "
                             "CHudManager " + components[element] +
                             " (RetailHud keeps those components private)");
}

void RetailWorldScriptUi::hudShow() { o.hud().show(); } // 0x3235b1

void RetailWorldScriptUi::setIntroAnimation(std::int32_t animation) {
    RetailAnimObject *intro = o.introAnimation(); // ScriptManager +0x28
    if (!intro)
        throw std::logic_error("RetailWorldScriptUi::setIntroAnimation: ScriptManager +0x28 is NULL (original NULL "
                               "dereference in AnimObject::SetAnim 0x3493d9).");
    intro->setAnim(animation);
}

void RetailWorldScriptUi::setDialogCharacterAnimation(std::int32_t animation) {
    RetailAnimObject *character = o.characterAnimation(); // ScriptManager +0x38
    if (!character)
        throw std::logic_error("RetailWorldScriptUi::setDialogCharacterAnimation: ScriptManager +0x38 is NULL "
                               "(original NULL dereference in AnimObject::SetAnim 0x3493d9).");
    character->setAnim(animation);
}

// ---- Sound
void RetailWorldScriptUi::soundStop(std::int32_t sound, std::int32_t a, std::int32_t fadeMs) {
    o.sound().stop(sound, a, fadeMs); // SoundManager::stop 0x353375
}

void RetailWorldScriptUi::soundPlayEx(std::int32_t sound, bool loop, float volume, std::int32_t, bool, float) {
    // SoundManager::playEx 0x352b69: only the id, loop and volume are read (nativePlaySoundBig(id, volume * bus,
    // loop)); the call returns 1.
    o.sound().audio().play(static_cast<unsigned>(sound), loop, volume);
}

void RetailWorldScriptUi::soundPlayPriority(std::int32_t sound, bool flag) {
    o.sound().audio().playPriority(static_cast<unsigned>(sound), flag); // 0x3537cd
}
