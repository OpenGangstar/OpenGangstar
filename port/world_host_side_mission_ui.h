#pragma once

// OG-227 (HOST_INVENTORY.md cluster K40, wave D): the production RetailSideMissionHost of the OG-120 side
// missions (retail_side_mission.h). RetailWorldSideMissionHost derives the K39 world part
// (RetailWorldSideMissionWorld, world_host_side_mission.h: the 35 world callees, `final` there) and
// implements the 31 ScriptManager / HUD / menu / StateMachine / AchievementManager / lrand48 callees here
// (world_host_side_mission_ui.cpp). Each method and its native owner:
//
//   freezeRunningScripts   ScriptManager::freezeRunningScripts(NULL, PlayerTest::AnyContext) 0x33e9c1: the
//                          session's ScriptManager (RetailSessionHost::freezeRunningScripts); AnyContext reads
//                          PlayerTest::GetPlayer() +0x1ac first (0x33ea7a)
//   unlockFrozenScripts    ScriptManager::unlockFrozenScripts 0x33ecc1 (GetPlayer() +0x1ac read first, 0x33ecc8)
//   displayOnMinimap       ScriptManager::displayOnMinimap 0x33e975: retailScriptManagerDisplayOnMinimap over
//                          the K11 CHudManager +0x88 MiniMap (RetailHud::minimap)
//   missionState           ScriptManager::getMission 0x33d08d (+0x3c) ->Mission::getState 0x335c99 (+0x1c):
//                          the session's RetailMission (NULL before ScriptManager::loadMissions throws)
//   pauseScripts           ScriptManager::pause 0x33d105: RetailScriptManager::pause (+0x4c = 1; a running
//                          +0x68 achievement timer is cleared and MenuManager widget 10 vt+8 Hide(true)); in the
//                          session the application ScriptManager it binds (RetailWorldScriptManagerInstance, OG-281)
//   resumeScripts          ScriptManager::resume 0x33cffd: RetailScriptManager::resume (+0x4c = 0)
//   message172 / message176  CHudManager +172 / +176 Message::setMessage(int, int, eText) 0x329189:
//                          RetailHudMessage::setMessage on the K11 RetailHud's message172 / message176
//   message176Text         CHudManager +176 Message::setMessage(const char*, int) 0x328e9d
//   getString              Application +0x44 StringManager::getString 0x34bb5d (RetailStringManager, resolved
//                          per call: the application binds it to the session's part, OG-281); the
//                          native NULL (an out-of-bounds read in the original) throws
//   setMenuText            MenuManager::setText(eText, const char*, NULL) 0x2e51fd (RetailMenuManager). The
//                          original caller (SideMissionManager::draw 0x34783d) passes a stack buffer that
//                          MenuManager +0x10c keeps; natively each slot's text lives in this host until the
//                          next setMenuText of the slot replaces it
//   menuText               MenuManager::getText(eText) 0x2e3f49 != NULL
//   toggleRadio            CHudManager::toggleRadioCB 0x3237bd: RetailWorldHud::toggleRadio (radioButton +0x80
//                          AnimatedButton::setAnim(on ? 43 : 42))
//   playSound              SoundManager +0x8c = 1; playEx(sound, NULL, false, 1.0f, 0, true, 1.0f, NULL)
//                          0x352b69; +0x8c = 0: the K12 RetailWorldMissionSound::play(sound, false)
//   clearTouchScreen       Application +0x2c TouchScreenBase::clear 0x34c399
//   hideHud / showHud      CHudManager::hide 0x323d69 / show 0x3235b1: the K11 RetailWorldHud
//   menuDepth              MenuManager::getDepth 0x2e465d (RetailMenuManager)
//   hideMenuTexts / showMenuTexts  MenuManager::hideTexts 0x2e4185 / showTexts 0x2e4161: MenuManager +0xbc
//                          RenderFX::SetVisible("Texts", visible) 0x3ee2ad = RenderFX::Find("Texts"), then
//                          character vt+0x144 set_visible when found: the menu layer's retailMenuHideTexts /
//                          retailMenuShowTexts (menu_runtime_fx.h, OG-305) over RetailMenuHost::menuFXStack
//   setConfirmMessage      MenuManager::getState("Confirm") 0x2e4229 (MenuFX::GetState 0x3ecd89) ->
//                          Menus::Dialog::SetMessage 0x2e75dd (OG-285b retailMenuGetState /
//                          retailMenuDialogSetMessage over RetailMenuHost::menuFXStack)
//   pushConfirm            MenuManager::push("Confirm", false) 0x2e64bd (RetailMenuManager::push)
//   confirmed              MenuManager::getState("Confirm") ->Menus::Confirm::Confirmed 0x2e7385 (+0x6c)
//                          (OG-285b retailMenuConfirmConfirmed over RetailMenuHost::menuFXStack)
//   pushFade               StateMachine::pushState<GSFade> 0x346cc1: RetailApplicationStates::pushFade (OG-285b
//                          RetailGSFade; it throws naming the push while no RetailGSMenusHost is bound)
//   pushSideMissionMenu    StateMachine::pushState<GSSideMissionMenu> 0x347a31: operator new(0x18),
//                          GSSideMissionMenu() 0x2e34b1, StateMachine::_pushState 0x2d65dd on the application
//                          StateMachine; the state is RetailGSSideMissionMenu below
//   popState               StateMachine::popState 0x2d63f9 (the application StateMachine)
//   lrand48                lrand48: the application stream (the K39 owners' RetailRandomPositionSource)
//   recordMissionCash      AchievementManager::recordMissionCash 0x345b65 (incrementStat 8 and 9)
//   recordTaxiSideMission / recordAmbulanceSideMission / recordDeliverySideMission
//                          AchievementManager 0x345a11 / 0x345a01 / 0x3459f1 (incrementStat 46 / 47 / 48):
//                          the session's K13 RetailAchievementState
//
// tests/world_host_side_mission_ui.cpp checks these against tests/world_host_side_mission_ui_original.inc
// (port/build/reviews/OG-227/og227_oracle.py).

#include "StateMachine.h"
#include "retail_menu.h"
#include "world_host_side_mission.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

class RetailAchievementState;
class RetailApplicationStates;
class RetailMission;
class RetailStringManager;
class RetailWorldHud;
class RetailWorldMissionSound;
class RetailWorldScriptManagerInstance;
class RetailWorldSession;
class TouchScreenBase;

// The ScriptManager / PlayerTest / AchievementManager rows K40 reads from the world session (K01 / K02).
class RetailWorldSideMissionSession {
  public:
    virtual ~RetailWorldSideMissionSession() = default;
    // ScriptManager::freezeRunningScripts(NULL, PlayerTest::AnyContext) 0x33e9c1 on the session's ScriptManager:
    // AnyContext (-1) reads PlayerTest::GetPlayer() +0x1ac before the loop (throws while GetPlayer is NULL).
    virtual void freezeRunningScripts() = 0;
    // ScriptManager::unlockFrozenScripts 0x33ecc1 (GetPlayer() +0x1ac read first; throws while it is NULL).
    virtual void unlockFrozenScripts() = 0;
    virtual RetailMission *mission() = 0; // ScriptManager::getMission 0x33d08d (+0x3c; NULL before loadMissions)
    // ScriptManager::pause 0x33d105 (+0x4c = 1; +0x68 achievement timer and MenuManager widget 10) / resume
    // 0x33cffd (+0x4c = 0) on the application ScriptManager (RetailScriptManager with its host).
    virtual void pause() = 0;
    virtual void resume() = 0;
    virtual RetailAchievementState &achievements() = 0; // AchievementManager (K13)
};

// RetailWorldSideMissionSession over the production RetailWorldSession, resolved per call: host() (the
// ScriptManager's Script table and its Mission), player() (PlayerTest::GetPlayer) and achievementState().
// ScriptManager::pause / resume are the application ScriptManager's (RetailScriptManager with the K29 host):
// `scriptManager` resolves the RetailWorldScriptManagerInstance the application binds to the session
// (RetailWorldSession::bindScriptManager; unbound it throws naming the callee).
class RetailWorldSideMissionSessionBinding final : public RetailWorldSideMissionSession {
  public:
    RetailWorldSideMissionSessionBinding(std::function<RetailWorldSession &()> session,
                                         std::function<RetailWorldScriptManagerInstance &(const char *)> scriptManager)
        : session(std::move(session)), scriptManager(std::move(scriptManager)) {}
    void freezeRunningScripts() override;
    void unlockFrozenScripts() override;
    RetailMission *mission() override;
    void pause() override;
    void resume() override;
    RetailAchievementState &achievements() override;

  private:
    std::function<RetailWorldSession &()> session;
    std::function<RetailWorldScriptManagerInstance &(const char *)> scriptManager;
};

// The application and other-cluster owners of the K40 callees (borrowed; each outlives the host).
struct RetailWorldSideMissionUiOwners {
    RetailWorldSideMissionSession &session; // K01 / K02 / K13
    RetailWorldHud &hud;                    // K11: CHudManager (Application +0x4c)
    // Application +0x44 StringManager, resolved per call (the application's MenuRuntime owns it).
    std::function<RetailStringManager &()> strings;
    RetailMenuManager &menu;                // MenuManager::getInstance (+0xbc RenderFX / MenuFX: renderFx, K42)
    TouchScreenBase &touchScreen;           // Application +0x2c
    RetailWorldMissionSound &sound;         // K12: SoundManager (the +0x8c bracketed playEx)
    // StateMachine::getInstance (Application +0x40, machine()) and its pushState<GS*> (OG-285b).
    RetailApplicationStates &states;
    // SideMissionManager's statics (s_currentMission, s_step, ...): what GSSideMissionMenu reads and drives.
    RetailSideMissionManager &sideMissions;
};

// GSSideMissionMenu (0x18 bytes: vtable 0x4a8e68, +4..+0x14 zeroed by GSSideMissionMenu() 0x2e34b1). The
// vtable's pause / resume / sleep / wakeup / isDrawable are StateBase's (0x2daca1 .. 0x2dacbd); ctor 0x2e3415,
// update 0x2e365d and dtor 0x2e33f1 are the ported RetailSideMissionMenu over the host's callees, draw
// 0x2e33cd / draw2d 0x2e33d1 are `bx lr`. `live` (optional, OG-281) is the pushing host's record of its
// live state: set here, cleared when the StateMachine deletes the state, so the host's owner can pop it
// while the host is alive (StateBase has no other liveness signal).
class RetailGSSideMissionMenu final : public StateBase {
  public:
    RetailGSSideMissionMenu(RetailSideMissionHost &host, RetailSideMissionManager &manager,
                            RetailGSSideMissionMenu **live = nullptr)
        : host(host), manager(manager), live(live) {
        if (live)
            *live = this;
    }
    ~RetailGSSideMissionMenu() override {
        if (live && *live == this)
            *live = nullptr;
    }
    RetailGSSideMissionMenu(const RetailGSSideMissionMenu &) = delete;
    RetailGSSideMissionMenu &operator=(const RetailGSSideMissionMenu &) = delete;
    void ctor(const StateMachine *) override { menu.ctor(host, manager); }
    void dtor(const StateMachine *) override { menu.dtor(host); }
    // Either branch ends in StateMachine::popState, which deletes this state (the original reads no member
    // after it: SideMissionManager::confirm 0x3477a1 is a static store).
    void update(StateMachine *) override { menu.update(host, manager); }
    void draw(const StateMachine *) override {}
    void draw2d(const StateMachine *) override {}
    bool isKindOf(int kind) override { return kind == 20; } // 0x2e33bd (no StateBase fallback)
    const RetailSideMissionMenu &fields() const { return menu; }

  private:
    RetailSideMissionHost &host;
    RetailSideMissionManager &manager;
    RetailGSSideMissionMenu **live;
    RetailSideMissionMenu menu; // +0x10 depth, +0x14 stopped vehicle
};

class RetailWorldSideMissionHost final : public RetailWorldSideMissionWorld {
  public:
    RetailWorldSideMissionHost(const RetailWorldSideMissionWorldOwners &world, const RetailWorldSideMissionUiOwners &ui)
        : RetailWorldSideMissionWorld(world), u(ui) {}

    // ---- ScriptManager
    void freezeRunningScripts() override;
    void unlockFrozenScripts() override;
    void displayOnMinimap(RetailSideMissionObject object, bool visible, bool animate) override;
    int32_t missionState() override;
    void pauseScripts() override;
    void resumeScripts() override;
    // ---- HUD and menus
    void message172(int32_t text, int32_t duration, int32_t slot) override;
    void message176(int32_t text, int32_t duration, int32_t slot) override;
    void message176Text(const std::string &text, int32_t duration) override;
    std::string getString(int32_t id) override;
    void setMenuText(int32_t slot, const std::optional<std::string> &text) override;
    bool menuText(int32_t slot) override;
    void toggleRadio(bool on) override;
    void playSound(int32_t sound) override;
    void clearTouchScreen() override;
    void hideHud() override;
    void showHud() override;
    int32_t menuDepth() override;
    void hideMenuTexts() override;
    void showMenuTexts() override;
    void setConfirmMessage(int32_t text) override;
    void pushConfirm() override;
    bool confirmed() override;
    void pushFade() override;
    void pushSideMissionMenu() override;
    void popState() override;
    int32_t lrand48() override;
    // ---- AchievementManager
    void recordMissionCash(int32_t amount) override;
    void recordTaxiSideMission() override;
    void recordDeliverySideMission() override;
    void recordAmbulanceSideMission() override;

    // The GSSideMissionMenu this host pushed that the StateMachine still holds (NULL when none).
    RetailGSSideMissionMenu *sideMissionMenu() const { return liveMenu; }

  private:
    RetailWorldSideMissionUiOwners u;
    RetailGSSideMissionMenu *liveMenu = nullptr;
    // The MenuManager +0x10c text of each eText slot this host set (see setMenuText).
    std::array<std::unique_ptr<std::string>, retailMenuTextSlots> menuTexts;
};
