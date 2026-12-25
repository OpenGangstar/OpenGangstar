#pragma once

// OG-218 (cluster K31, HOST_INVENTORY.md): the production hosts of the mission flow objects outside
// Mission.cpp: the CHudManager +0xb4 Reward (Reward.cpp: RetailRewardHost), the ScriptManager +0x40
// Revive (Revive.cpp: RetailReviveHost) and the ScriptManager::update 0x33f511 callees of the ported
// RetailMissionManager (RetailMissionManagerHost). Each method and its native owner (MISSIONS.md "OG-218"):
//
// RetailWorldRewardHost (Reward::Reward(huds.bsprite, 13) 0x32ae69, application lifetime):
//   inCinematic            ScriptManager::isInCinematic 0x33d04d (the session's ScriptManager +0x10)
//   setAnimation / updateAnimation / animationOver
//                          Reward +0x38 AnimObject: SetAnim 0x3493d9 / Update 0x349639 (vt+0, elapsed
//                          unread) / IsAnimOver 0x349445 over huds.bsprite (RetailAnimObject)
//   setCash / showCash / hideCash
//                          Reward +0x4c Cash: SetCash 0x3279f1 / HudElement::show 0x325e0d (vt+0x10) /
//                          HudElement::hide 0x325dfd (vt+0xc) (retail_hud.h RetailHudCash)
// RetailWorldReviveHost (Revive::Revive(bool) 0x338e79's AnimObjects +4 / +8 and Cash +0x18):
//   wantedLevel            WantedLevelManager::getInstance 0x2dba05 +8 (the session's manager)
//   playerCash / setPlayerCash / subCash / richAsCroesus / lockSwitchWeapon / unlockSwitchWeapon
//                          PlayerTest +0x1a4 read, setCash 0x300ded, subCash 0x30189d (its
//                          AchievementManager::recordCashSpent 0x345b0d is the session's K13 state),
//                          isRichAsCroesus 0x300de5, lockSwitchWeapon 0x300e6d, unlockSwitchWeapon 0x300e79
//                          over the session Player's RetailPlayerWeaponState
//   clearContextArmor      PlayerTest +0x1fc[+0x1ac] = 0 (RetailPlayerObject::contextArmor[context])
//   setCash / placeCash / cash / showCash
//                          Revive +0x18 Cash: SetCash 0x3279f1, AlignLeft 0x327a4d + SetPosition(8, 152)
//                          0x3279e9, GetCash 0x3279f5, HudElement::show (vt+0x10)
//   animation / setAnimation / animationOver / updateAnimation
//                          Revive +4 cashLost / +8 cashRemaining AnimObjects (+0x10, SetAnim, IsAnimOver,
//                          Update) over CHudManager +0x20 (huds.bsprite)
//   lockAllWeapons / keepWeaponsCost
//                          Application +0x50 WeaponManager::lockAllWeapons 0x3319a1 /
//                          getKeepWeaponsWhenBustedCost 0x331a09 (the session's RetailWeaponManager)
//   switchHudWeapon        CHudManager::switchWeapon 0x3238ad (the session's K11 RetailWorldHud)
//   skipButtonVisible / hideSkipButton
//                          ScriptManager::isSkipButtonVisible 0x33d071 / hideSkipButton 0x33d195 over the
//                          ScriptManager +0x48 VirtualButton (RetailWorldScriptManagerObjects) and
//                          MenuManager::setText(3, -1, NULL) 0x2e564d
//   scriptState            ScriptManager::findScript 0x33d021 -> Script::getState 0x3390e1 (the session's
//                          RetailScriptVm; a NULL findScript throws: the original dereferences it)
//   clearTextString        MenuManager::setText(eText, (const char*)NULL, NULL) 0x2e51fd
//   pushBustedMenu         StateMachine::pushState<GSBustedMenu> 0x338bc9 (RetailWorldMissionFlowStates)
// RetailWorldMissionManagerHost (ScriptManager::update 0x33f511 / respawnFromBustedOrDie 0x33e7ed):
//   playerFlags / playerUnknown424   PlayerTest +0xf0 (flags240) / +424 (the session Player)
//   enterFailure           ScriptManager::setState(0) 0x33f1ed (OG-327: its single owner, the K29
//                          RetailWorldScriptManagerHost::setManagerState), MenuManager::popAll(false) 0x2e6461,
//                          Mission::idle 0x3365a5 (the session's Mission over its K30 host),
//                          Explosion::s_cameraShakeTimer = 0, MenuManager::setText(2, -1, NULL),
//                          MenuManager::hideDialogArrow 0x2e41a9, ScriptManager +0x38 AnimObject::SetAnim(-1),
//                          StateMachine::getInstance 0x2d44c5 ->pushState<GSFailure> 0x33e775, in that order.
//                          The single owner of the block (OG-266): the K29 RetailWorldScriptManagerHost
//                          forwards its enterFailure here (RetailScriptManagerMissionFlow)
//   rewindRunningScripts   ScriptManager::rewindRunningScripts 0x33ec05 (RetailScriptVm; no script table
//                          is ScriptManager +8 == 0, the empty loop)
//   introAnimation / introAnimationOver / updateIntroAnimation
//                          ScriptManager +0x28 AnimObject over its +0x1c ASprite (ScriptManager::setup
//                          0x33ea89; RetailWorldScriptManagerObjects); IsAnimOver is the K29 one
//                          (retailScriptManagerAnimationOver, with its animation -1 record read: OG-266)
//   updateRevive           ScriptManager +0x40: Revive::update 0x338c41, SafeDelete<Revive> 0x33e795 when
//                          it returns true. respawnFromBustedOrDie (0x33e7ed) is the slot's constructor.
//                          This host is the single owner of the +0x40 slot (OG-259); the K29
//                          RetailWorldScriptManagerHost::updateRevive forwards here (RetailScriptManagerMissionFlow).
//
// The ScriptManager::setup 0x33ea89 objects (+0x1c / +0x20 / +0x24 sprites, +0x28..+0x38 AnimObjects, +0x48
// skip VirtualButton) are owned by the K29 RetailWorldScriptManagerHost (world_host_script_manager.h, OG-259);
// the production RetailWorldScriptManagerObjects is RetailWorldScriptManagerSetupObjects, an adapter over it.
//
// RetailWorldMissionManagerHost implements RetailMissionManagerHost (retail_mission_production.h,
// RetailMissionManager::update, the vulkan city partial port of ScriptManager::update) and the K29 host's
// RetailScriptManagerMissionFlow. OG-266: enterFailure and updateRevive have one body (here; K29 forwards), the
// intro rows read the K29 objects with the K29 IsAnimOver (retailScriptManagerAnimationOver); playerFlags /
// playerUnknown424 remain one-word Player reads in both. Production should run only RetailScriptManager::update
// with K29 (OG-259 consolidation target).
//
// OG-266: StateMachine::pushState<GSFailure> 0x33e775 / <GSBustedMenu> 0x338bc9 push the ported OG-256 states
// (RetailWorldMissionFlowStateMachine below).
//
// vulkan.cpp CityRewardHost / CityReviveHost / CityMissionHost implement the same interfaces over the
// city playback; they are consolidation targets (MISSIONS.md "OG-218").

#include "retail_gs_busted_menu.h"
#include "retail_gs_failure.h"
#include "retail_hud.h"
#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_mission_production.h"
#include "retail_sprite.h"
#include "world_host_script_manager.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

class RetailMenuManager;
class RetailWorldSession;
struct RetailPlayerWeaponState;

// ---------------------------------------------------------------- Cash (Cash.cpp)
// RetailHudCash (the Cash object, with OG-141b's Cash::update 0x327bbd / draw2d 0x327be9) is retail_hud.h's.

// ---------------------------------------------------------------- the owners
// The session rows the K31 callees read (K01 / K02 / K11 / K13 / K14 / K30). The Player rows are
// PlayerTest::GetPlayer 0x300dc9 reads: implementations throw while GetPlayer is NULL.
class RetailWorldMissionFlowSession {
  public:
    virtual ~RetailWorldMissionFlowSession() = default;
    virtual bool inCinematic() = 0;                // ScriptManager::isInCinematic 0x33d04d
    // ScriptManager::getInstance()->setState(state) 0x33f1ed (OG-327: the K29 host's setManagerState, which holds
    // the +0x10 compare).
    virtual void setScriptManagerState(std::int32_t state) = 0;
    // findScript(id) 0x33d021 -> Script::getState 0x3390e1 (+0x34); nullopt: findScript returned NULL.
    virtual std::optional<std::int32_t> scriptState(std::int32_t id) = 0;
    virtual void rewindRunningScripts() = 0;       // ScriptManager::rewindRunningScripts 0x33ec05
    virtual std::int32_t wantedLevel() = 0;        // WantedLevelManager::getInstance 0x2dba05 +8
    virtual RetailPlayerWeaponState &playerWeaponWords(const char *read) = 0; // PlayerTest +0x1a0 / +0x1a4 / +0x1f8
    virtual std::uint32_t playerFlags240() = 0;    // PlayerTest +0xf0
    virtual bool playerUnknown424() = 0;           // PlayerTest +424
    virtual std::int32_t &playerContextArmor() = 0; // PlayerTest +0x1fc[+0x1ac]
    virtual void lockAllWeapons() = 0;             // Application +0x50 WeaponManager::lockAllWeapons 0x3319a1
    virtual std::int32_t keepWeaponsWhenBustedCost() = 0; // WeaponManager::getKeepWeaponsWhenBustedCost 0x331a09
    virtual void hudSwitchWeapon() = 0;            // CHudManager::switchWeapon 0x3238ad (K11)
    virtual void recordCashSpent(std::int32_t amount) = 0; // AchievementManager::recordCashSpent 0x345b0d (K13)
    virtual RetailMission &mission() = 0;          // ScriptManager +0x3c
    virtual RetailMissionHost &missionHost() = 0;  // Mission.cpp's callees (K30)
    // CHudManager +0xac message172 requests (RetailMissionTextState, the Mission's and Script VM's record).
    virtual RetailMissionTextState &messageText() = 0;
    virtual float &cameraShakeTimer() = 0;         // Explosion::s_cameraShakeTimer
};

// RetailWorldMissionFlowSession over the production RetailWorldSession, resolved per call (the Reward
// host is application state built before the session).
class RetailWorldMissionFlowSessionBinding final : public RetailWorldMissionFlowSession {
  public:
    explicit RetailWorldMissionFlowSessionBinding(std::function<RetailWorldSession &()> session)
        : session(std::move(session)) {}
    bool inCinematic() override;
    void setScriptManagerState(std::int32_t state) override;
    std::optional<std::int32_t> scriptState(std::int32_t id) override;
    void rewindRunningScripts() override;
    std::int32_t wantedLevel() override;
    RetailPlayerWeaponState &playerWeaponWords(const char *read) override;
    std::uint32_t playerFlags240() override;
    bool playerUnknown424() override;
    std::int32_t &playerContextArmor() override;
    void lockAllWeapons() override;
    std::int32_t keepWeaponsWhenBustedCost() override;
    void hudSwitchWeapon() override;
    void recordCashSpent(std::int32_t amount) override;
    RetailMission &mission() override;
    RetailMissionHost &missionHost() override;
    RetailMissionTextState &messageText() override;
    float &cameraShakeTimer() override;

  private:
    std::function<RetailWorldSession &()> session;
};

// PlayerTest::subCash 0x30189d: `if (+0x1a0 && amount >= 0) return;` +0x1a4 -= amount (wrapping);
// AchievementManager::recordCashSpent(amount) 0x345b0d. The one body of Revive::update's and
// GSBustedMenu::update's subCash (RetailWorldReviveHost::subCash, the session's GSBustedMenu host; OG-266).
void retailWorldPlayerSubCash(RetailWorldMissionFlowSession &session, std::int32_t amount);

// MenuManager::getInstance 0x2e4895: the four MenuManager calls of the K31 callees.
class RetailWorldMissionFlowMenu {
  public:
    virtual ~RetailWorldMissionFlowMenu() = default;
    virtual void popAll(bool silent) = 0;                          // popAll 0x2e6461
    virtual void setText(std::int32_t slot, std::int32_t id) = 0;  // setText(eText, int, NULL) 0x2e564d
    virtual void clearText(std::int32_t slot) = 0;                 // setText(eText, (const char*)NULL, NULL) 0x2e51fd
    virtual void hideDialogArrow() = 0;                            // hideDialogArrow 0x2e41a9
};

// The application's MenuManager: RetailMenuManager (texts, state stack) and, for hideDialogArrow's
// RenderFX::SetVisible("dialogArrow", false) on MenuManager +0xbc, MenuRuntime::setDialogArrow (menu_runtime.cpp
// is built into the gangstar-wch executable, not opengangstar_session, so the application passes it here;
// an empty function throws).
class RetailWorldMissionFlowMenuBinding final : public RetailWorldMissionFlowMenu {
  public:
    RetailWorldMissionFlowMenuBinding(RetailMenuManager &menu, std::function<void(bool)> setDialogArrow)
        : menu(menu), setDialogArrow(std::move(setDialogArrow)) {}
    void popAll(bool silent) override;
    void setText(std::int32_t slot, std::int32_t id) override;
    void clearText(std::int32_t slot) override;
    void hideDialogArrow() override;

  private:
    RetailMenuManager &menu;
    std::function<void(bool)> setDialogArrow; // MenuRuntime::setDialogArrow
};

// The objects ScriptManager::setup 0x33ea89 builds at Application::Init 0x2d56b9 and the K31 callees reach.
class RetailWorldScriptManagerObjects {
  public:
    virtual ~RetailWorldScriptManagerObjects() = default;
    // +0x48 VirtualButton(+0x20 sprite, frame 1, EvVButton type 0x12, hand false) (setup 0x33ebb2..0x33ebbe,
    // then vt+0xc hide); NULL before setup.
    virtual RetailHudElement *skipButton() = 0;
    virtual RetailAnimObject &introAnimation() = 0;     // +0x28 (its +0x28 sprite is +0x1c)
    virtual const RetailSprite *introSprite() = 0;      // +0x1c ASprite
    virtual RetailAnimObject &characterAnimation() = 0; // +0x38 cinematicCharacterAnimation (sprite +0x24)
};

// The production RetailWorldScriptManagerObjects: the setup objects of the K29 RetailWorldScriptManagerHost
// (their owner; it builds them in ScriptManager::setup's order). The K29 host is resolved per call: it is
// built after the K31 hosts, since its +0x40 updateRevive reaches RetailWorldMissionManagerHost. An empty
// resolver throws.
class RetailWorldScriptManagerSetupObjects final : public RetailWorldScriptManagerObjects {
  public:
    explicit RetailWorldScriptManagerSetupObjects(std::function<RetailWorldScriptManagerHost &()> host)
        : host(std::move(host)) {}
    RetailHudElement *skipButton() override;            // &K29 skipButton()
    RetailAnimObject &introAnimation() override;        // K29 introAnimationObject()
    const RetailSprite *introSprite() override;         // &K29 sprites().intro
    RetailAnimObject &characterAnimation() override;    // K29 characterAnimation()

  private:
    RetailWorldScriptManagerHost &k29(const char *object);
    std::function<RetailWorldScriptManagerHost &()> host;
};

// StateMachine::getInstance 0x2d44c5 ->pushState<T>: the application state machine.
class RetailWorldMissionFlowStates {
  public:
    virtual ~RetailWorldMissionFlowStates() = default;
    virtual void pushFailure() = 0;    // pushState<GSFailure> 0x33e775
    virtual void pushBustedMenu() = 0; // pushState<GSBustedMenu> 0x338bc9
};

// The production RetailWorldMissionFlowStates: StateMachine::getInstance 0x2d44c5 is the application's
// StateMachine (OG-249, retail_state_machine.h; RetailWorldSessionOwners::stateMachine). pushState<GSFailure>
// 0x33e775 / <GSBustedMenu> 0x338bc9 (operator new(0xc), T(), _pushState 0x2d65dd) are OG-256's
// retailPushGSFailure / retailPushGSBustedMenu over the states' hosts (the session's, OG-266).
//
// Ownership: the machine owns a pushed state. This object only records the live one of each kind (set when
// the state is created, before _pushState; cleared by the state's destructor), so its owner can pop the
// machine down below it (Application::Quit 0x2d4cd0). A push refused before the state's ctor ran (the pause
// of the state below threw) deletes the state, which clears the record; an exception of the state's ctor
// leaves it pushed, owned by the machine and recorded (entered()). The records outlive this object (the
// destructor callbacks hold them), but the hosts do not: the owner pops both states before destroying the
// hosts. A push while this object's state of the same kind is live throws (the host holds one state's
// objects, e.g. GSFailure's AnimObject).
class RetailWorldMissionFlowStateMachine final : public RetailWorldMissionFlowStates {
  public:
    RetailWorldMissionFlowStateMachine(StateMachine &machine, RetailGSFailureHost &failureHost,
                                       RetailGSBustedMenuHost &bustedMenuHost);
    void pushFailure() override;    // pushState<GSFailure> 0x33e775
    void pushBustedMenu() override; // pushState<GSBustedMenu> 0x338bc9

    StateMachine &machine() { return sm; }
    RetailGSFailure *failureState() const { return live->failure; }          // the live GSFailure (or NULL)
    RetailGSBustedMenu *bustedMenuState() const { return live->bustedMenu; } // the live GSBustedMenu (or NULL)

  private:
    struct Live {
        RetailGSFailure *failure = nullptr;
        RetailGSBustedMenu *bustedMenu = nullptr;
    };
    StateMachine &sm;
    RetailGSFailureHost &failureHost;
    RetailGSBustedMenuHost &bustedMenuHost;
    std::shared_ptr<Live> live = std::make_shared<Live>();
};

// The application ScriptManager (ScriptManager::getInstance 0x33d361) rows of GSFailure / GSBustedMenu that are
// not session words: its pause / resume and s_failure, its +0x40 Revive slot writer and its setup +0x20 sprite.
class RetailWorldScriptManagerInstance {
  public:
    virtual ~RetailWorldScriptManagerInstance() = default;
    virtual void pause() = 0;                     // ScriptManager::pause 0x33d105
    virtual void resume() = 0;                    // ScriptManager::resume 0x33cffd
    virtual std::int32_t failureCause() = 0;      // ScriptManager::getFailureCause 0x33d091 (s_failure)
    virtual void respawnFromBustedOrDie(bool busted) = 0; // ScriptManager::respawnFromBustedOrDie 0x33e7ed
    // ScriptManager::getCinematicsHudSprite 0x33d0a5 (`ldr r0, [r0, #0x20]`): the setup 0x33ea89 +0x20
    // ASprite (cinematics_hud.bsprite / cinematics_hud_2.bsprite).
    virtual const RetailSprite &cinematicsHudSprite() = 0;
    // OG-395: ScriptManager +0x4e (Preferences::SampleAndSave 0x343996 / LoadAndApply block 3), the K29 byte owner. An
    // instance without one throws naming the read.
    virtual RetailScriptManagerTutorials &tutorials()
    {
        throw std::logic_error("ScriptManager::getInstance 0x33d361 +0x4e: this ScriptManager instance has no K29 "
                               "RetailScriptManagerTutorials owner.");
    }
};

struct RetailWorldMissionFlowOwners {
    RetailWorldMissionFlowSession &session;   // K01 / K02 / K11 / K13 / K14 / K30
    RetailWorldMissionFlowMenu &menu;         // MenuManager (application)
    RetailWorldScriptManagerObjects &scriptObjects; // ScriptManager::setup's objects (application)
    RetailWorldMissionFlowStates &states;     // StateMachine (application)
    const RetailSprite &hudSprite;            // CHudManager +0x20 "./huds.bsprite" (Application +0x4c)
    // Application::GetScreenDimensions 0x2d483d: the video driver's screen size {width, height}.
    std::function<std::array<std::int32_t, 2>()> screenDimensions;
};

// ---------------------------------------------------------------- Reward (CHudManager +0xb4)
class RetailWorldRewardHost final : public RetailRewardHost, public RetailHudRewardSource {
  public:
    // Reward::Reward(huds.bsprite, 13) 0x32ae69: HudElement(sprite, -1, hand true); +0x40 = +0x44 = -1;
    // +0x3c = 13; +0x48 = +0x50 = 0; +0x38 = new AnimObject (sprite) SetAnim(-1); +0x4c = new
    // Cash(sprite, 75, 74, 85, 85, 72), AlignLeft, SetPosition(8, 152).
    explicit RetailWorldRewardHost(RetailWorldMissionFlowOwners owners);

    bool inCinematic() override;
    void setAnimation(std::int32_t id) override;
    void updateAnimation(std::int32_t elapsed) override;
    bool animationOver() override;
    void setCash(std::int32_t amount) override;
    void showCash() override;
    void hideCash() override;

    // ---- state views (Reward::draw2d 0x32adb1 draws the AnimObject and the Cash)
    RetailReward &reward() { return rewardObject; }
    const RetailAnimObject &animationObject() const { return animation; }
    const RetailHudCash &cashObject() const { return cash; }

    // ---- OG-141b RetailHudRewardSource: the CHudManager +0xb4 slots of RetailHud (RetailHud::bindReward).
    bool rewardActive() const override { return rewardObject.active; }
    const RetailAnimObject &rewardAnimation() const override { return animation; }
    const RetailHudCash &rewardCash() const override { return cash; }
    void updateReward(double elapsedMs) override { rewardObject.update(*this, elapsedMs); } // Reward::update 0x32addd

  private:
    RetailWorldMissionFlowOwners o;
    RetailReward rewardObject{13};
    RetailAnimObject animation;                 // +0x38
    RetailHudCash cash{75, 74, 85, 85, 72};     // +0x4c
};

// ---------------------------------------------------------------- Revive (ScriptManager +0x40)
class RetailWorldReviveHost final : public RetailReviveHost {
  public:
    explicit RetailWorldReviveHost(RetailWorldMissionFlowOwners owners);

    // Revive::Revive(bool) 0x338e79's allocations before its reads: new AnimObject (+4 cashLost, +8
    // cashRemaining) over CHudManager +0x20, +0xc = 0, new Cash(sprite, 75, 74, 85, 85, 73) (+0x18).
    void construct();
    // ~Revive 0x338be9: delete cashLost, cashRemaining and cash.
    void release() { parts.reset(); }
    bool constructed() const { return parts.has_value(); }
    void restore(const RetailScriptManagerKept::Revive &kept) { // OG-757
        parts.emplace(Parts{kept.cashLost, kept.cashRemaining, kept.cash});
    }

    std::int32_t wantedLevel() override;
    std::int32_t playerCash() override;
    void setCash(std::int32_t amount) override;
    void placeCash() override;
    void subCash(std::int32_t amount) override;
    void setPlayerCash(std::int32_t amount) override;
    void lockAllWeapons() override;
    void clearContextArmor() override;
    bool skipButtonVisible() override;
    void hideSkipButton() override;
    std::int32_t scriptState(std::int32_t script) override;
    void lockSwitchWeapon() override;
    void unlockSwitchWeapon() override;
    void switchHudWeapon() override;
    std::int32_t cash() override;
    void showCash() override;
    std::int32_t animation(Animation which) override;
    void setAnimation(Animation which, std::int32_t id) override;
    bool animationOver(Animation which) override;
    void updateAnimation(Animation which, std::int32_t elapsed) override;
    void clearTextString(std::int32_t slot) override;
    std::int32_t keepWeaponsCost() override;
    bool richAsCroesus() override;
    void pushBustedMenu() override;

    // ---- state views (Revive::draw2d 0x338b8d draws both AnimObjects and the Cash)
    const RetailAnimObject &animationObject(Animation which) const;
    const RetailHudCash &cashObject() const;

  private:
    struct Parts {
        RetailAnimObject cashLost, cashRemaining; // +4 / +8
        RetailHudCash cash{75, 74, 85, 85, 73};   // +0x18
    };
    Parts &revive(const char *callee);
    RetailAnimObject &anim(Animation which, const char *callee);
    RetailWorldMissionFlowOwners o;
    std::optional<Parts> parts;
};

// ---------------------------------------------------------------- ScriptManager::update callees
// Also the owner of the ScriptManager +0x40 slot and of the s_failure block the K29 host's updateRevive /
// enterFailure reach (RetailScriptManagerMissionFlow; the one updateRevive / enterFailure below override both
// bases).
class RetailWorldMissionManagerHost final : public RetailMissionManagerHost, public RetailScriptManagerMissionFlow {
  public:
    RetailWorldMissionManagerHost(RetailWorldMissionFlowOwners owners, RetailWorldReviveHost &reviveHost);

    std::uint32_t playerFlags() override;
    bool playerUnknown424() override;
    void enterFailure() override;
    void rewindRunningScripts() override;
    std::int32_t introAnimation() override;
    bool introAnimationOver() override;
    void updateIntroAnimation(std::int32_t elapsed) override;
    bool updateRevive(std::int32_t elapsed) override;

    // ScriptManager::respawnFromBustedOrDie(bool) 0x33e7ed (GSFailure::update 0x2e2249): SafeDelete
    // the +0x40 Revive, then +0x40 = new Revive(busted).
    void respawnFromBustedOrDie(bool busted);
    const RetailRevive *revive() const { return reviveSlot ? &*reviveSlot : nullptr; } // ScriptManager +0x40
    // OG-481: ScriptManager::finishReviveAnims 0x33d0f1: `if (+0x40) Revive::finishCashLostAnims 0x338b55` (+0x14 = 0),
    // Widgets::Mission::OnEvent 0x2ed25a's call after the mission start's popTo("Map").
    void finishReviveAnims() {
        if (reviveSlot)
            reviveSlot->finishCashLostAnims();
    }
    // OG-757: the +0x40 slot over the quit to the main menu (RetailScriptManagerKept).
    std::optional<RetailScriptManagerKept::Revive> takeRevive();
    void restoreRevive(const RetailScriptManagerKept::Revive &kept, RetailMissionTextState &text);

  private:
    void deleteRevive(); // SafeDelete<Revive> 0x33e795
    RetailWorldMissionFlowOwners o;
    RetailWorldReviveHost &reviveHost;
    std::optional<RetailRevive> reviveSlot;
};

// The production RetailWorldScriptManagerInstance: RetailScriptManager (ScriptManager::pause / resume and
// s_failure; its pause reaches the K29 host's hideAchievement), the K31 RetailWorldMissionManagerHost (+0x40)
// and the K29 RetailWorldScriptManagerHost's setup sprites. Each outlives the binding.
class RetailWorldScriptManagerInstanceBinding final : public RetailWorldScriptManagerInstance {
  public:
    RetailWorldScriptManagerInstanceBinding(RetailScriptManager &manager, RetailWorldScriptManagerHost &k29,
                                            RetailWorldMissionManagerHost &k31)
        : manager(manager), k29(k29), k31(k31) {}
    void pause() override;                     // RetailScriptManager::pause(K29)
    void resume() override;                    // RetailScriptManager::resume
    std::int32_t failureCause() override;      // RetailScriptManager::failure
    void respawnFromBustedOrDie(bool busted) override; // K31
    const RetailSprite &cinematicsHudSprite() override; // K29 sprites().cinematicsHud
    RetailScriptManagerTutorials &tutorials() override { return k29; } // OG-395: the K29 +0x4e byte

  private:
    RetailScriptManager &manager;
    RetailWorldScriptManagerHost &k29;
    RetailWorldMissionManagerHost &k31;
};
