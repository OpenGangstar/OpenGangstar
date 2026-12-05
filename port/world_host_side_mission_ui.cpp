#include "world_host_side_mission_ui.h"

#include "TouchScreenBase.h"
#include "menu_runtime_fx.h"
#include "retail_achievements.h"
#include "retail_hud.h"
#include "retail_level_object.h"
#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_player_object.h"
#include "retail_random_position.h"
#include "retail_script_vm.h"
#include "retail_text.h"
#include "world_host_hud.h"
#include "world_host_mission.h"
#include "world_session.h"

#include <string>
#include <utility>

// OG-227 (K40): the ScriptManager / HUD / menu / StateMachine / AchievementManager / lrand48 callees of
// SideMission.cpp, TaxiSideMission.cpp, AmbulanceSideMission.cpp, DeliverySideMission.cpp,
// SideMissionManager.cpp and GSSideMissionMenu.cpp over their native owners (world_host_side_mission_ui.h
// lists each). tests/world_host_side_mission_ui.cpp checks them against
// tests/world_host_side_mission_ui_original.inc (port/build/reviews/OG-227/og227_oracle.py).

namespace {
[[noreturn]] void unported(const std::string &what) { throw RetailSideMissionError(what); }

RetailPlayerObject &sessionPlayer(RetailWorldSession &session, const char *read) {
    // PlayerTest::GetPlayer 0x300dc9 returns PlayerTest::s_player, NULL before world-load step 9.
    const auto &player = session.player();
    if (!player)
        throw RetailSideMissionError(std::string(read) +
                                     " before GS3DStuff::load step 9 built the Player (PlayerTest::GetPlayer is NULL; "
                                     "the original reads its +0x1ac context word).");
    return *player;
}
} // namespace

// ---------------------------------------------------------------- MenuManager::hideTexts / showTexts
void retailMenuManagerSetTextsVisible(const RetailMenuManager &menu, bool visible) {
    // RenderFX::SetVisible(const char*, bool) 0x3ee2ad on MenuManager +0xbc: Find(path) 0x3edf1d; when found,
    // vt+0x144(visible).
    RetailMenuHost &menuFx = menu.renderFx();
    if (const RetailFxRef texts = menuFx.findText("Texts"))
        menuFx.setTextVisible(texts, visible);
}

// ---------------------------------------------------------------- the session binding
void RetailWorldSideMissionSessionBinding::freezeRunningScripts() {
    auto &s = session();
    // 0x33e9d2: context + 1 == 0 (AnyContext) reads GetPlayer() +0x1ac before the loop (0x33ea7a).
    const std::int32_t playerContext =
        sessionPlayer(s, "ScriptManager::freezeRunningScripts(NULL, AnyContext) 0x33e9c1").context();
    s.host().freezeRunningScripts(RetailScriptVm::anyContext, playerContext);
}

void RetailWorldSideMissionSessionBinding::unlockFrozenScripts() {
    auto &s = session();
    const std::int32_t playerContext = sessionPlayer(s, "ScriptManager::unlockFrozenScripts 0x33ecc1").context();
    s.host().unlockFrozenScripts(playerContext);
}

RetailMission *RetailWorldSideMissionSessionBinding::mission() { return session().host().mission(); }

RetailScriptManager &RetailWorldSideMissionSessionBinding::scriptManager() {
    throw RetailSideMissionError("ScriptManager::pause 0x33d105 / resume 0x33cffd: the world session composes no "
                                 "ScriptManager::update owner (+0x4c paused, +0x68 achievement timer: "
                                 "RetailScriptManager, retail_mission.h).");
}

RetailScriptManagerHost &RetailWorldSideMissionSessionBinding::scriptManagerHost() {
    throw RetailSideMissionError("ScriptManager::pause 0x33d105: the world session composes no RetailScriptManagerHost "
                                 "(MenuManager widget 10 Hide of the achievement timer).");
}

RetailAchievementState &RetailWorldSideMissionSessionBinding::achievements() { return session().achievementState(); }

// ---------------------------------------------------------------- ScriptManager
// ScriptManager::freezeRunningScripts(NULL, PlayerTest::AnyContext) 0x33e9c1 (SideMission::start 0x346d1d).
void RetailWorldSideMissionHost::freezeRunningScripts() { u.session.freezeRunningScripts(); }

// ScriptManager::unlockFrozenScripts 0x33ecc1 (SideMission::stop 0x346fd1).
void RetailWorldSideMissionHost::unlockFrozenScripts() { u.session.unlockFrozenScripts(); }

// ScriptManager::displayOnMinimap(LevelObject*, bool, bool) 0x33e975 over CHudManager +0x88.
void RetailWorldSideMissionHost::displayOnMinimap(RetailSideMissionObject value, bool visible, bool animate) {
    retailScriptManagerDisplayOnMinimap(&u.hud.hud().minimap(),
                                        object(value, "ScriptManager::displayOnMinimap 0x33e975"), visible, animate);
}

// ScriptManager::getMission 0x33d08d (ldr [sm, #0x3c]) ->Mission::getState 0x335c99 (ldr [mission, #0x1c]).
int32_t RetailWorldSideMissionHost::missionState() {
    const RetailMission *mission = u.session.mission();
    if (!mission)
        throw RetailSideMissionError("Mission::getState 0x335c99 on a NULL ScriptManager::getMission 0x33d08d (before "
                                     "ScriptManager::loadMissions; the original dereferences it).");
    return mission->getState();
}

// ScriptManager::pause 0x33d105 (GSSideMissionMenu::ctor 0x2e342c).
void RetailWorldSideMissionHost::pauseScripts() { u.session.scriptManager().pause(u.session.scriptManagerHost()); }

// ScriptManager::resume 0x33cffd (GSSideMissionMenu::dtor 0x2e340a): strb 0, [sm, #0x4c].
void RetailWorldSideMissionHost::resumeScripts() { u.session.scriptManager().resume(); }

// ---------------------------------------------------------------- HUD and menus
// CHudManager +172 Message::setMessage(int, int, MenuManager::eText) 0x329189.
void RetailWorldSideMissionHost::message172(int32_t text, int32_t duration, int32_t slot) {
    u.hud.hud().message172.setMessage(text, duration, slot);
}

// CHudManager +176 Message::setMessage(int, int, MenuManager::eText) 0x329189.
void RetailWorldSideMissionHost::message176(int32_t text, int32_t duration, int32_t slot) {
    u.hud.hud().message176.setMessage(text, duration, slot);
}

// CHudManager +176 Message::setMessage(const char*, int) 0x328e9d.
void RetailWorldSideMissionHost::message176Text(const std::string &text, int32_t duration) {
    u.hud.hud().message176.setMessage(text, duration);
}

// Application +0x44 StringManager::getString(int) 0x34bb5d.
std::string RetailWorldSideMissionHost::getString(int32_t id) {
    const char *text = u.strings.getString(id);
    if (!text)
        throw RetailSideMissionError("StringManager::getString 0x34bb5d of id " + std::to_string(id) +
                                     " reads outside the loaded string pack (the original reads out of bounds).");
    return text;
}

// MenuManager::setText(eText, const char*, NULL) 0x2e51fd.
void RetailWorldSideMissionHost::setMenuText(int32_t slot, const std::optional<std::string> &text) {
    if (!text) {
        u.menu.setText(slot, static_cast<const char *>(nullptr), nullptr);
        return;
    }
    auto value = std::make_unique<std::string>(*text);
    u.menu.setText(slot, value->c_str(), nullptr);
    // MenuManager +0x10c keeps the pointer (texts[slot]); the slot's previous text is released only after
    // setText replaced it. An out-of-range slot stores nothing (setText returns at once).
    if (slot >= 0 && slot < retailMenuTextSlots)
        menuTexts[static_cast<std::size_t>(slot)] = std::move(value);
}

// MenuManager::getText(eText) 0x2e3f49 != NULL.
bool RetailWorldSideMissionHost::menuText(int32_t slot) { return u.menu.getText(slot) != nullptr; }

// CHudManager::toggleRadioCB(bool) 0x3237bd.
void RetailWorldSideMissionHost::toggleRadio(bool on) { u.hud.toggleRadio(on); }

// SoundManager +0x8c = 1; playEx(sound, NULL, false, 1.0f, 0, true, 1.0f, NULL) 0x352b69; +0x8c = 0.
void RetailWorldSideMissionHost::playSound(int32_t sound) { u.sound.play(sound, false); }

// Application +0x2c TouchScreenBase::clear 0x34c399.
void RetailWorldSideMissionHost::clearTouchScreen() { u.touchScreen.clear(); }

// CHudManager::hide 0x323d69 / show 0x3235b1.
void RetailWorldSideMissionHost::hideHud() { u.hud.hide(); }
void RetailWorldSideMissionHost::showHud() { u.hud.show(); }

// MenuManager::getDepth 0x2e465d.
int32_t RetailWorldSideMissionHost::menuDepth() { return u.menu.getDepth(); }

// MenuManager::hideTexts 0x2e4185 / showTexts 0x2e4161.
void RetailWorldSideMissionHost::hideMenuTexts() { retailMenuManagerSetTextsVisible(u.menu, false); }
void RetailWorldSideMissionHost::showMenuTexts() { retailMenuManagerSetTextsVisible(u.menu, true); }

// MenuManager::getState("Confirm") 0x2e4229 then Menus::Dialog::SetMessage(int) 0x2e75dd.
// (OG-285b: menu_runtime_fx.h over MenuManager +0xbc, the host's MenuFX stack.)
void RetailWorldSideMissionHost::setConfirmMessage(int32_t text) {
    auto &fx = u.menu.renderFx().menuFXStack();
    retailMenuDialogSetMessage(fx, retailMenuGetState(fx, "Confirm"), text);
}

// MenuManager::push("Confirm", false) 0x2e64bd.
void RetailWorldSideMissionHost::pushConfirm() { u.menu.push("Confirm", false); }

// MenuManager::getState("Confirm") 0x2e4229 then Menus::Confirm::Confirmed 0x2e7385 (ldrb +0x6c).
bool RetailWorldSideMissionHost::confirmed() {
    return retailMenuConfirmConfirmed(retailMenuGetState(u.menu.renderFx().menuFXStack(), "Confirm"));
}

// StateMachine::pushState<GSFade> 0x346cc1 (SideMission::fadeInFadeOut 0x346ce1).
void RetailWorldSideMissionHost::pushFade() {
    unported("StateMachine::pushState<GSFade> 0x346cc1: operator new(0x14), GSFade::GSFade 0x2e1be1 (ported as "
             "RetailGSFade, retail_gs_menus.h; RetailApplicationStates::pushFade) runs without a bound "
             "RetailGSMenusHost: its ctor / update callees (ScriptManager::pause, CHudManager::hide, "
             "PlayerTest::getVehicle, Vehicle::immobilize / mobilize / UpdateCarSounds) have no production owner.");
}

// StateMachine::pushState<GSSideMissionMenu> 0x347a31: operator new(0x18), GSSideMissionMenu() 0x2e34b1,
// StateMachine::_pushState 0x2d65dd (pause of the old top, push_back, then the new state's ctor).
void RetailWorldSideMissionHost::pushSideMissionMenu() {
    u.stateMachine._pushState(new RetailGSSideMissionMenu(*this, u.sideMissions));
}

// StateMachine::popState 0x2d63f9.
void RetailWorldSideMissionHost::popState() { u.stateMachine.popState(); }

// lrand48 (SideMissionManager::setNextMissionTimer 0x3477ed).
int32_t RetailWorldSideMissionHost::lrand48() { return owners().random.lrand48(); }

// ---------------------------------------------------------------- AchievementManager
// AchievementManager::recordMissionCash 0x345b65: incrementStat(8, amount), incrementStat(9, amount).
void RetailWorldSideMissionHost::recordMissionCash(int32_t amount) { u.session.achievements().recordMissionCash(amount); }
// 0x345a11: incrementStat(46, 1).
void RetailWorldSideMissionHost::recordTaxiSideMission() { u.session.achievements().recordTaxiSideMission(); }
// 0x3459f1: incrementStat(48, 1).
void RetailWorldSideMissionHost::recordDeliverySideMission() { u.session.achievements().recordDeliverySideMission(); }
// 0x345a01: incrementStat(47, 1).
void RetailWorldSideMissionHost::recordAmbulanceSideMission() { u.session.achievements().recordAmbulanceSideMission(); }
