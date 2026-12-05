#include "world_host_mission_flow.h"

#include "retail_achievements.h"
#include "retail_menu.h"
#include "retail_player_object.h"
#include "retail_script_vm.h"
#include "retail_weapon_manager.h"
#include "world_host_hud.h"
#include "world_session.h"

#include <stdexcept>
#include <string>
#include <utility>

// ---------------------------------------------------------------- Cash
RetailHudCash::RetailHudCash(std::int32_t a, std::int32_t b, std::int32_t c, std::int32_t d, std::int32_t e)
    : RetailHudElement(a, false), firstFrame(a), unknown68(b), unknown6c(c), unknown70(d), unknown74(e) {
    // +0x3c = a + 9; +0x40 = a; +0x44..+0x60 = a + 1 .. a + 8.
    characterFrames[0] = a + 9;
    for (std::size_t i = 1; i < characterFrames.size(); ++i)
        characterFrames[i] = a + static_cast<std::int32_t>(i) - 1;
}

void RetailHudCash::alignLeft(std::int32_t screenWidth) {
    leftAligned = true;
    x = static_cast<std::int32_t>(static_cast<std::uint32_t>(screenWidth) - static_cast<std::uint32_t>(x));
}

// ---------------------------------------------------------------- the session binding
namespace {
RetailPlayerObject &sessionPlayer(RetailWorldSession &session, const char *read) {
    // PlayerTest::GetPlayer 0x300dc9 returns PlayerTest::s_player, NULL before world-load step 9.
    const auto &player = session.player();
    if (!player)
        throw std::logic_error(std::string(read) + " before GS3DStuff::load step 9 built the Player "
                                                   "(PlayerTest::GetPlayer is NULL; the original dereferences it).");
    return *player;
}

RetailWeaponManager &sessionWeapons(RetailWorldSession &session, const char *call) {
    // Application +0x50: natively the session's step-9 RetailWeaponManager (world_session.h `weapons`).
    auto *weapons = session.weaponManager();
    if (!weapons)
        throw std::logic_error(std::string(call) + " before GS3DStuff::load step 9 built the WeaponManager.");
    return *weapons;
}
} // namespace

bool RetailWorldMissionFlowSessionBinding::inCinematic() { return session().host().inCinematic(); }
std::int32_t RetailWorldMissionFlowSessionBinding::cinematicState() { return session().host().cinematicState(); }

// ScriptManager::findScript 0x33d021: `id < +8 ? scripts[id] : NULL` (signed compare). The ScriptManager
// ctor's +8 is 0 until loadScript built the table, so every id is NULL then.
std::optional<std::int32_t> RetailWorldMissionFlowSessionBinding::scriptState(std::int32_t id) {
    auto *scripts = session().host().scripts();
    if (!scripts)
        return std::nullopt;
    const auto &vm = scripts->vm();
    if (id < 0)
        throw std::logic_error("ScriptManager::findScript 0x33d021 of a negative id reads before the Script table.");
    if (static_cast<std::size_t>(id) >= vm.scriptCount())
        return std::nullopt;
    return static_cast<std::int32_t>(vm.state(static_cast<std::uint32_t>(id)));
}

// ScriptManager::rewindRunningScripts 0x33ec05: s_fadeTime = s_fadeIntensity = -999, then
// PlayerTest::GetPlayer()->+0x1ac (read before the +8 test, 0x33ec22..0x33ec28), then the loop over the +8
// scripts: none before loadScript. Without the session's ScriptManager runtime the fade words have no
// native owner yet (RetailScriptVm holds them, initialised to -999); the Player read still happens.
void RetailWorldMissionFlowSessionBinding::rewindRunningScripts() {
    if (auto *scripts = session().host().scripts()) {
        scripts->vm().rewindRunningScripts();
        return;
    }
    (void)sessionPlayer(session(), "PlayerTest +0x1ac (ScriptManager::rewindRunningScripts 0x33ec05)").context();
}

// WantedLevelManager::getInstance 0x2dba05 (the first call constructs the session's manager) +8.
std::int32_t RetailWorldMissionFlowSessionBinding::wantedLevel() {
    return static_cast<std::int32_t>(session().host().wantedInstance().level);
}

RetailPlayerWeaponState &RetailWorldMissionFlowSessionBinding::playerWeaponWords(const char *read) {
    return sessionPlayer(session(), read).weaponState();
}

std::uint32_t RetailWorldMissionFlowSessionBinding::playerFlags240() {
    return sessionPlayer(session(), "PlayerTest +0xf0 (ScriptManager::update)").flags240();
}

bool RetailWorldMissionFlowSessionBinding::playerUnknown424() {
    return sessionPlayer(session(), "PlayerTest +424 (ScriptManager::update)").unknown424;
}

std::int32_t &RetailWorldMissionFlowSessionBinding::playerContextArmor() {
    auto &player = sessionPlayer(session(), "PlayerTest +0x1fc[+0x1ac] (Revive::update)");
    const auto context = player.context();
    if (context < 0 || static_cast<std::size_t>(context) >= player.contextArmor.size())
        throw std::logic_error("Revive::update stores PlayerTest +0x1fc[" + std::to_string(context) +
                               "]: outside the two context armor words.");
    return player.contextArmor[static_cast<std::size_t>(context)];
}

void RetailWorldMissionFlowSessionBinding::lockAllWeapons() {
    sessionWeapons(session(), "WeaponManager::lockAllWeapons 0x3319a1").lockAllWeapons();
}

std::int32_t RetailWorldMissionFlowSessionBinding::keepWeaponsWhenBustedCost() {
    return sessionWeapons(session(), "WeaponManager::getKeepWeaponsWhenBustedCost 0x331a09")
        .getKeepWeaponsWhenBustedCost();
}

void RetailWorldMissionFlowSessionBinding::hudSwitchWeapon() { session().hud().switchWeapon(); }

void RetailWorldMissionFlowSessionBinding::recordCashSpent(std::int32_t amount) {
    session().achievementState().recordCashSpent(amount);
}

RetailMission &RetailWorldMissionFlowSessionBinding::mission() {
    auto *mission = session().host().mission();
    if (!mission)
        throw std::logic_error("ScriptManager +0x3c Mission before loadMissions (the original dereferences NULL).");
    return *mission;
}

RetailMissionHost &RetailWorldMissionFlowSessionBinding::missionHost() { return session().missionHost(); }

// The one message172 record: the session Mission's RetailMissionTextState (the Script VM's too).
RetailMissionTextState &RetailWorldMissionFlowSessionBinding::messageText() { return mission().textState(); }

float &RetailWorldMissionFlowSessionBinding::cameraShakeTimer() { return session().explosionGlobals().cameraShakeTimer; }

// PlayerTest::subCash 0x30189d: `if (+0x1a0 && amount >= 0) return;` +0x1a4 -= amount (wrapping);
// AchievementManager::recordCashSpent(amount).
void retailWorldPlayerSubCash(RetailWorldMissionFlowSession &session, std::int32_t amount) {
    auto &words = session.playerWeaponWords("PlayerTest::subCash 0x30189d");
    if (words.richAsCroesus && amount >= 0)
        return;
    words.cash = static_cast<std::int32_t>(static_cast<std::uint32_t>(words.cash) - static_cast<std::uint32_t>(amount));
    session.recordCashSpent(amount);
}

// ---------------------------------------------------------------- the application bindings
void RetailWorldMissionFlowMenuBinding::popAll(bool silent) { menu.popAll(silent); }
void RetailWorldMissionFlowMenuBinding::setText(std::int32_t slot, std::int32_t id) { (void)menu.setText(slot, id, nullptr); }
void RetailWorldMissionFlowMenuBinding::clearText(std::int32_t slot) {
    (void)menu.setText(slot, static_cast<const char *>(nullptr), nullptr);
}
// MenuManager::hideDialogArrow 0x2e41a9: RenderFX::SetVisible(MenuManager +0xbc, "dialogArrow", false).
void RetailWorldMissionFlowMenuBinding::hideDialogArrow() {
    if (!setDialogArrow)
        throw std::logic_error("unbound host: MenuManager::hideDialogArrow 0x2e41a9 without the application's "
                               "MenuRuntime::setDialogArrow (RenderFX::SetVisible(\"dialogArrow\", false)).");
    setDialogArrow(false);
}

// The ScriptManager::setup 0x33ea89 objects of the K29 host (their owner).
RetailWorldScriptManagerHost &RetailWorldScriptManagerSetupObjects::k29(const char *object) {
    if (!host)
        throw std::logic_error(std::string("unbound host: ScriptManager ") + object +
                               " (ScriptManager::setup 0x33ea89) without the K29 RetailWorldScriptManagerHost that owns it");
    return host();
}

RetailHudElement *RetailWorldScriptManagerSetupObjects::skipButton() {
    return &k29("+0x48 (skip VirtualButton)").skipButton();
}
RetailAnimObject &RetailWorldScriptManagerSetupObjects::introAnimation() {
    return k29("+0x28 (intro AnimObject)").introAnimationObject();
}
const RetailSprite *RetailWorldScriptManagerSetupObjects::introSprite() {
    return &k29("+0x1c (intro ASprite)").sprites().intro;
}
RetailAnimObject &RetailWorldScriptManagerSetupObjects::characterAnimation() {
    return k29("+0x38 (cinematicCharacterAnimation)").characterAnimation();
}

// StateMachine::getInstance 0x2d44c5 ->pushState<T>: operator new(0xc), T(), _pushState 0x2d65dd
// (retailPushGSFailure / retailPushGSBustedMenu). The record is set when the state is created, before
// _pushState, so a ctor exception (the state pushed and owned by the machine) leaves it recorded; the
// state's destructor clears it (a refused push deletes the state).
RetailWorldMissionFlowStateMachine::RetailWorldMissionFlowStateMachine(StateMachine &machine,
                                                                       RetailGSFailureHost &failureHost,
                                                                       RetailGSBustedMenuHost &bustedMenuHost)
    : sm(machine), failureHost(failureHost), bustedMenuHost(bustedMenuHost) {}

void RetailWorldMissionFlowStateMachine::pushFailure() {
    if (live->failure)
        throw std::logic_error("StateMachine::pushState<GSFailure> 0x33e775 while this owner's GSFailure is on the "
                               "application StateMachine (its host holds one GSFailure's AnimObject).");
    const auto record = live;
    (void)retailPushGSFailure(
        sm, failureHost, [record] { record->failure = nullptr; },
        [record](RetailGSFailure &state) { record->failure = &state; });
}

void RetailWorldMissionFlowStateMachine::pushBustedMenu() {
    if (live->bustedMenu)
        throw std::logic_error("StateMachine::pushState<GSBustedMenu> 0x338bc9 while this owner's GSBustedMenu is on "
                               "the application StateMachine.");
    const auto record = live;
    (void)retailPushGSBustedMenu(
        sm, bustedMenuHost, [record] { record->bustedMenu = nullptr; },
        [record](RetailGSBustedMenu &state) { record->bustedMenu = &state; });
}

// ---------------------------------------------------------------- RetailWorldRewardHost
namespace {
std::array<std::int32_t, 2> screen(const RetailWorldMissionFlowOwners &o) {
    if (!o.screenDimensions)
        throw std::invalid_argument("The K31 hosts need Application::GetScreenDimensions.");
    return o.screenDimensions();
}
} // namespace

RetailWorldRewardHost::RetailWorldRewardHost(RetailWorldMissionFlowOwners owners) : o(std::move(owners)) {
    // AnimObject() 0x349375 (Reset, +0x24 = 0.5f), +0x28 = sprite, SetAnim(-1).
    animation.setAnim(-1);
    // Cash(sprite, 75, 74, 85, 85, 72), AlignLeft 0x327a4d, SetPosition(8, 152) 0x3279e9.
    cash.alignLeft(screen(o)[0]);
    cash.setPosition(8, 152);
}

bool RetailWorldRewardHost::inCinematic() { return o.session.inCinematic(); }
void RetailWorldRewardHost::setAnimation(std::int32_t id) { animation.setAnim(id); }
// AnimObject vt+0 Update 0x349639 = UpdateFrame 0x3495b1 (the int argument is unread).
void RetailWorldRewardHost::updateAnimation(std::int32_t) { animation.update(o.hudSprite); }
bool RetailWorldRewardHost::animationOver() { return animation.isAnimOver(o.hudSprite); }
void RetailWorldRewardHost::setCash(std::int32_t amount) { cash.setCash(amount); }
void RetailWorldRewardHost::showCash() { cash.show(); }
void RetailWorldRewardHost::hideCash() { cash.hide(); }

// ---------------------------------------------------------------- RetailWorldReviveHost
RetailWorldReviveHost::RetailWorldReviveHost(RetailWorldMissionFlowOwners owners) : o(std::move(owners)) {
    (void)screen(o);
}

void RetailWorldReviveHost::construct() { parts.emplace(); }

RetailWorldReviveHost::Parts &RetailWorldReviveHost::revive(const char *callee) {
    if (!parts)
        throw std::logic_error(std::string(callee) + " without a Revive (ScriptManager +0x40 is NULL; the original "
                                                     "dereferences it).");
    return *parts;
}

RetailAnimObject &RetailWorldReviveHost::anim(Animation which, const char *callee) {
    auto &p = revive(callee);
    return which == cashLost ? p.cashLost : p.cashRemaining;
}

const RetailAnimObject &RetailWorldReviveHost::animationObject(Animation which) const {
    if (!parts)
        throw std::logic_error("Revive AnimObject without a Revive.");
    return which == cashLost ? parts->cashLost : parts->cashRemaining;
}

const RetailHudCash &RetailWorldReviveHost::cashObject() const {
    if (!parts)
        throw std::logic_error("Revive Cash without a Revive.");
    return parts->cash;
}

std::int32_t RetailWorldReviveHost::wantedLevel() { return o.session.wantedLevel(); }

std::int32_t RetailWorldReviveHost::playerCash() { return o.session.playerWeaponWords("PlayerTest +0x1a4 (Revive)").cash; }

void RetailWorldReviveHost::setCash(std::int32_t amount) { revive("Cash::SetCash 0x3279f1").cash.setCash(amount); }

// Revive::Revive 0x338ef8..0x338f02: Cash::AlignLeft, then Cash::SetPosition(8, 152).
void RetailWorldReviveHost::placeCash() {
    auto &cash = revive("Cash::AlignLeft 0x327a4d").cash;
    cash.alignLeft(screen(o)[0]);
    cash.setPosition(8, 152);
}

void RetailWorldReviveHost::subCash(std::int32_t amount) { retailWorldPlayerSubCash(o.session, amount); }

void RetailWorldReviveHost::setPlayerCash(std::int32_t amount) {
    retailPlayerSetCash(o.session.playerWeaponWords("PlayerTest::setCash 0x300ded"), amount);
}

void RetailWorldReviveHost::lockAllWeapons() { o.session.lockAllWeapons(); }
void RetailWorldReviveHost::clearContextArmor() { o.session.playerContextArmor() = 0; }

// ScriptManager::isSkipButtonVisible 0x33d071: `+0x48 && +0x48->isVisible()` (HudElement::isVisible vt+0x14).
bool RetailWorldReviveHost::skipButtonVisible() {
    const auto *button = o.scriptObjects.skipButton();
    return button && button->isVisible();
}

// ScriptManager::hideSkipButton 0x33d195: `if (+0x48) { +0x48->hide() (vt+0xc); setText(3, -1, NULL); }`.
void RetailWorldReviveHost::hideSkipButton() {
    if (auto *button = o.scriptObjects.skipButton()) {
        button->hide();
        o.menu.setText(3, -1);
    }
}

std::int32_t RetailWorldReviveHost::scriptState(std::int32_t script) {
    const auto state = o.session.scriptState(script);
    if (!state)
        throw std::logic_error("Script::getState 0x3390e1 of ScriptManager::findScript(" + std::to_string(script) +
                               ") 0x33d021 = NULL (the original dereferences it).");
    return *state;
}

void RetailWorldReviveHost::lockSwitchWeapon() {
    retailPlayerLockSwitchWeapon(o.session.playerWeaponWords("PlayerTest::lockSwitchWeapon 0x300e6d"));
}

void RetailWorldReviveHost::unlockSwitchWeapon() {
    retailPlayerUnlockSwitchWeapon(o.session.playerWeaponWords("PlayerTest::unlockSwitchWeapon 0x300e79"));
}

void RetailWorldReviveHost::switchHudWeapon() { o.session.hudSwitchWeapon(); }
std::int32_t RetailWorldReviveHost::cash() { return revive("Cash::GetCash 0x3279f5").cash.getCash(); }
void RetailWorldReviveHost::showCash() { revive("Cash vt+0x10 (HudElement::show)").cash.show(); }

std::int32_t RetailWorldReviveHost::animation(Animation which) { return anim(which, "AnimObject +0x10").animation; }

void RetailWorldReviveHost::setAnimation(Animation which, std::int32_t id) {
    anim(which, "AnimObject::SetAnim 0x3493d9").setAnim(id);
}

bool RetailWorldReviveHost::animationOver(Animation which) {
    return anim(which, "AnimObject::IsAnimOver 0x349445").isAnimOver(o.hudSprite);
}

// AnimObject vt+0 Update 0x349639 = UpdateFrame 0x3495b1 (elapsed unread).
void RetailWorldReviveHost::updateAnimation(Animation which, std::int32_t) {
    anim(which, "AnimObject::Update 0x349639").update(o.hudSprite);
}

void RetailWorldReviveHost::clearTextString(std::int32_t slot) { o.menu.clearText(slot); }
std::int32_t RetailWorldReviveHost::keepWeaponsCost() { return o.session.keepWeaponsWhenBustedCost(); }

bool RetailWorldReviveHost::richAsCroesus() {
    return retailPlayerIsRichAsCroesus(o.session.playerWeaponWords("PlayerTest::isRichAsCroesus 0x300de5"));
}

void RetailWorldReviveHost::pushBustedMenu() { o.states.pushBustedMenu(); }

// ---------------------------------------------------------------- RetailWorldMissionManagerHost
RetailWorldMissionManagerHost::RetailWorldMissionManagerHost(RetailWorldMissionFlowOwners owners,
                                                             RetailWorldReviveHost &reviveHost)
    : o(std::move(owners)), reviveHost(reviveHost) {}

std::uint32_t RetailWorldMissionManagerHost::playerFlags() { return o.session.playerFlags240(); }
bool RetailWorldMissionManagerHost::playerUnknown424() { return o.session.playerUnknown424(); }

// ScriptManager::update 0x33f5ea..0x33f632, the s_failure block.
void RetailWorldMissionManagerHost::enterFailure() {
    // ScriptManager::setState(State0) 0x33f1ed returns at once when +0x10 is already 0 (0x33f204).
    if (o.session.cinematicState() != 0)
        throw std::logic_error("unbound host: ScriptManager::setState(0) 0x33f1ed from state " +
                               std::to_string(o.session.cinematicState()) + " (ScriptManager::setState is not ported)");
    o.menu.popAll(false);
    o.session.mission().idle(o.session.missionHost());
    o.session.cameraShakeTimer() = 0.0f; // Explosion::s_cameraShakeTimer = 0 (the word store of 0)
    o.menu.setText(2, -1);
    o.menu.hideDialogArrow();
    o.scriptObjects.characterAnimation().setAnim(-1);
    o.states.pushFailure();
}

void RetailWorldMissionManagerHost::rewindRunningScripts() { o.session.rewindRunningScripts(); }

std::int32_t RetailWorldMissionManagerHost::introAnimation() { return o.scriptObjects.introAnimation().animation; }

// AnimObject::IsAnimOver 0x349445 reads ASprite::GetAnimDuration of its +0x28 without a NULL test. The K29
// IsAnimOver (its animation -1 record read included; OG-266: one implementation for both hosts).
bool RetailWorldMissionManagerHost::introAnimationOver() {
    const auto *sprite = o.scriptObjects.introSprite();
    if (!sprite)
        throw std::logic_error("AnimObject::IsAnimOver 0x349445 of ScriptManager +0x28 without its +0x1c ASprite.");
    return retailScriptManagerAnimationOver(o.scriptObjects.introAnimation(), *sprite, "ScriptManager +0x28 intro");
}

// AnimObject vt+0 Update 0x349639 = UpdateFrame 0x3495b1: nothing without a sprite.
void RetailWorldMissionManagerHost::updateIntroAnimation(std::int32_t) {
    if (const auto *sprite = o.scriptObjects.introSprite())
        o.scriptObjects.introAnimation().update(*sprite);
}

// ScriptManager::update 0x33f680..0x33f69c: `if (+0x40 && +0x40->update(elapsed)) SafeDelete(+0x40)`.
bool RetailWorldMissionManagerHost::updateRevive(std::int32_t elapsed) {
    if (!reviveSlot || !reviveSlot->update(reviveHost, elapsed))
        return false;
    deleteRevive();
    return true;
}

void RetailWorldMissionManagerHost::deleteRevive() {
    reviveSlot.reset();
    reviveHost.release();
}

void RetailWorldMissionManagerHost::respawnFromBustedOrDie(bool busted) {
    deleteRevive();
    reviveHost.construct();
    try {
        reviveSlot.emplace(reviveHost, o.session.messageText(), busted);
    } catch (...) {
        reviveHost.release();
        throw;
    }
}

// ---------------------------------------------------------------- RetailWorldScriptManagerInstanceBinding
// ScriptManager::pause 0x33d105 (with the achievement widget's hide when its timer runs) and resume
// 0x33cffd: RetailScriptManager over the K29 host.
void RetailWorldScriptManagerInstanceBinding::pause() { manager.pause(k29); }
void RetailWorldScriptManagerInstanceBinding::resume() { manager.resume(); }
std::int32_t RetailWorldScriptManagerInstanceBinding::failureCause() { return manager.failure(); }
void RetailWorldScriptManagerInstanceBinding::respawnFromBustedOrDie(bool busted) { k31.respawnFromBustedOrDie(busted); }
const RetailSprite &RetailWorldScriptManagerInstanceBinding::cinematicsHudSprite() { return k29.sprites().cinematicsHud; }
